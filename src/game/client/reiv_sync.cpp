// Обмен данными с API Reiv: профиль, статистика, друзья и каталог игроков.

#include "reiv_sync.h"

#include "local_profile.h"

#include <base/hash.h>
#include <base/hash_ctxt.h>
#include <base/io.h>
#include <base/net.h>
#include <base/secure.h>
#include <base/str.h>
#include <base/time.h>

#include <engine/client.h>
#include <engine/external/json-parser/json.h>
#include <engine/http.h>
#include <engine/shared/config.h>
#include <engine/shared/jsonwriter.h>
#include <engine/storage.h>

#include <game/version.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <string_view>
#include <thread>

#if defined(CONF_FAMILY_WINDOWS)
// Windows types must be declared before the crypto headers.
// clang-format off
#include <windows.h>
#include <wincrypt.h>
// clang-format on
#endif

namespace
{
	void Uuid(char (&aId)[37])
	{
		unsigned char a[16];
		secure_random_fill(a, sizeof(a));
		a[6] = (a[6] & 15) | 64;
		a[8] = (a[8] & 63) | 128;
		str_format(aId, sizeof(aId), "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
			a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9], a[10], a[11], a[12], a[13], a[14], a[15]);
	}
	void String(CJsonWriter &Json, const char *pKey, const char *pValue)
	{
		Json.WriteAttribute(pKey);
		Json.WriteStrValue(pValue);
	}
	void Int(CJsonWriter &Json, const char *pKey, int Value)
	{
		Json.WriteAttribute(pKey);
		Json.WriteIntValue(Value);
	}
	CReivSync::SPetProfile ParsePetProfile(const json_value &Pet)
	{
		CReivSync::SPetProfile Result;
		const auto Number = [&](const char *pKey) {
			return Pet[pKey].type == json_integer ? std::max<int64_t>(0, Pet[pKey].u.integer) : int64_t{0};
		};
		Result.m_Level = std::min<int64_t>(Number("level"), 1000000);
		Result.m_Xp = Number("xp");
		Result.m_LevelStart = Number("level_start");
		Result.m_NextLevel = Number("next_level");
		Result.m_Body = Number("body") & 0xffffff;
		Result.m_Feet = Number("feet") & 0xffffff;
		Result.m_CustomColors = Pet["custom_colors"].type == json_boolean && Pet["custom_colors"].u.boolean;
		Result.m_Visible = Pet["visible"].type == json_boolean && Pet["visible"].u.boolean;
		if(Pet["name"].type == json_string)
			Result.m_Name = static_cast<const char *>(Pet["name"]);
		if(Pet["skin"].type == json_string)
			Result.m_Skin = static_cast<const char *>(Pet["skin"]);
		return Result;
	}

	const char *Env(const char *pKey, const char *pFallback = "")
	{
		const char *pValue = std::getenv(pKey);
		return pValue && *pValue ? pValue : pFallback;
	}
	bool Write(IStorage *pStorage, const std::string &Path, const void *pData, unsigned Size, const void *pTail = nullptr, unsigned TailSize = 0)
	{
		const auto Tmp = Path + ".tmp";
		IOHANDLE File = pStorage->OpenFile(Tmp.c_str(), IOFLAG_WRITE, IStorage::TYPE_SAVE);
		if(!File)
			return false;
		const bool Saved = io_write(File, pData, Size) == Size && (!TailSize || io_write(File, pTail, TailSize) == TailSize) && io_sync(File) == 0;
		const bool Closed = io_close(File) == 0;
		return Saved && Closed && pStorage->RenameFile(Tmp.c_str(), Path.c_str(), IStorage::TYPE_SAVE);
	}
}

void CReivSync::UpdatePetProfile(SPetProfile Pet)
{
	// The first valid response establishes the baseline for this account.
	if(m_PetProfile.m_Level > 0 && Pet.m_Level > m_PetProfile.m_Level)
		m_PetLevelUpNotice = Pet.m_Level;
	m_PetProfile = std::move(Pet);
}

CReivSync::~CReivSync()
{
	CloseSteamFlow();
}

namespace
{
	// The original endpoint remains a local state namespace so queued events and
	// Windows credentials survive the move to the same database on a new address.
	constexpr const char *LEGACY_STORE_SCOPE = "https://interruptedly-kernelless-elmo.ngrok-free.dev";
	constexpr const char *PUBLIC_REIV_ORIGIN = "https://141.147.13.224";

	const char *StateScope(const std::string &Origin)
	{
		return Origin == PUBLIC_REIV_ORIGIN ? LEGACY_STORE_SCOPE : Origin.c_str();
	}
}

std::string CReivSync::ResolveOrigin(const char *pConfiguredOrigin)
{
	std::string Origin = Env("RISE_API_URL", pConfiguredOrigin);
	while(!Origin.empty() && Origin.back() == '/')
		Origin.pop_back();
	if(Origin == LEGACY_STORE_SCOPE)
		Origin = PUBLIC_REIV_ORIGIN;
	if(Origin.size() > 180 || Origin.find_first_of("@?#\\\r\n\t ") != std::string::npos ||
		(Origin.rfind("https://", 0) != 0 && Origin != "http://127.0.0.1:18765"))
		return {};
	return Origin;
}

void CReivSync::Init(IStorage *pStorage, CLocalProfile *pProfile, const char *pDefaultOrigin)
{
	*this = CReivSync{};
	m_Origin = ResolveOrigin(pDefaultOrigin);
	if(m_Origin.empty())
	{
		m_Status = "Invalid Reiv API address";
		return;
	}
	m_BuildId = Env("RISE_BUILD_ID");
	m_Version = Env("RISE_BUILD_VERSION");
	if(IOHANDLE File = pStorage->OpenFile("rise-release.json", IOFLAG_READ, IStorage::TYPE_ALL))
	{
		char aManifest[2048];
		const unsigned Size = io_read(File, aManifest, sizeof(aManifest));
		io_close(File);
		if(Size < sizeof(aManifest))
		{
			std::unique_ptr<json_value, decltype(&json_value_free)> Manifest(json_parse(aManifest, Size), json_value_free);
			if(Manifest && (*Manifest)["build_id"].type == json_string && (*Manifest)["version"].type == json_string)
			{
				if(m_BuildId.empty())
					m_BuildId = static_cast<const char *>((*Manifest)["build_id"]);
				if(m_Version.empty())
					m_Version = static_cast<const char *>((*Manifest)["version"]);
				const auto &Commit = (*Manifest)["git_commit"];
				if(Commit.type == json_string)
				{
					const std::string_view Hash(static_cast<const char *>(Commit));
					const std::string_view Local(GIT_SHORTREV_HASH ? GIT_SHORTREV_HASH : "");
					m_BuildSourceMatches = !Local.empty() && Hash.starts_with(Local);
				}
			}
		}
	}
	if(IOHANDLE Executable = io_current_exe())
	{
		SHA256_CTX Context;
		sha256_init(&Context);
		unsigned char aData[32768];
		while(const unsigned Read = io_read(Executable, aData, sizeof(aData)))
			sha256_update(&Context, aData, Read);
		char aDigest[SHA256_MAXSTRSIZE];
		sha256_str(sha256_finish(&Context), aDigest, sizeof(aDigest));
		m_BuildSha256 = aDigest;
		io_close(Executable);
	}
	m_pStorage = pStorage;
	m_pProfile = pProfile;
	char aScope[SHA256_MAXSTRSIZE];
	const char *pScope = StateScope(m_Origin);
	sha256_str(sha256(pScope, str_length(pScope)), aScope, sizeof(aScope));
	m_File = std::string("rise-sync-") + aScope + "-" + pProfile->Id();
	if(g_Config.m_ClReivIdentity)
		m_File += g_Config.m_ClReivIdentity == 3 ? ".steam" : g_Config.m_ClReivIdentity == 2 ? ".google" :
												       ".discord";
	Load();
	LoadPlaytimeCache();
	if(!g_Config.m_ClReivIdentity)
		LoadLegacyCredentials();
	if(!m_StorageError)
		m_Force = ScheduleLifecycleSync();
	if(IOHANDLE File = m_pStorage->OpenFile("rise-recent-servers.txt", IOFLAG_READ, IStorage::TYPE_SAVE))
	{
		char aBuffer[4097];
		const unsigned Size = io_read(File, aBuffer, sizeof(aBuffer) - 1);
		io_close(File);
		aBuffer[Size] = '\0';
		const char *pCurrent = aBuffer;
		while(*pCurrent && m_vRecentServers.size() < 32)
		{
			const char *pEnd = str_find(pCurrent, "\n");
			if(!pEnd)
				break;
			const std::string Address(pCurrent, pEnd);
			NETADDR Parsed;
			if(net_addr_from_str(&Parsed, Address.c_str()) == 0)
				m_vRecentServers.push_back(Address);
			pCurrent = pEnd + 1;
		}
	}
}

void CReivSync::LoadLegacyCredentials()
{
#if defined(CONF_FAMILY_WINDOWS)
	const auto Path = m_File + ".credentials";
	std::string Scope = StateScope(m_Origin);
	DATA_BLOB Entropy{static_cast<DWORD>(Scope.size()), reinterpret_cast<BYTE *>(Scope.data())};
	if(IOHANDLE File = m_pStorage->OpenFile(Path.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE))
	{
		unsigned char aData[4096];
		const unsigned Size = io_read(File, aData, sizeof(aData));
		io_close(File);
		DATA_BLOB Input{Size, aData}, Output{};
		if(Size < sizeof(aData) && CryptUnprotectData(&Input, nullptr, &Entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Output))
		{
			const char *pPlain = reinterpret_cast<const char *>(Output.pbData);
			const auto *pSeparator = static_cast<const char *>(std::memchr(pPlain, 0, Output.cbData));
			if(pSeparator)
			{
				m_Username.assign(pPlain, pSeparator);
				m_Password.assign(pSeparator + 1, pPlain + Output.cbData);
			}
			SecureZeroMemory(Output.pbData, Output.cbData);
			LocalFree(Output.pbData);
		}
	}
#endif
}

void CReivSync::Load()
{
	IOHANDLE File = m_pStorage->OpenFile((m_File + ".queue").c_str(), IOFLAG_READ, IStorage::TYPE_SAVE);
	if(!File)
		return;
	const int64_t Size = io_length(File);
	SState State;
	if(Size >= static_cast<int64_t>(sizeof(State)) && Size <= 64 * 1024 * 1024 &&
		(Size - sizeof(State)) % sizeof(SEvent) == 0 && io_read(File, &State, sizeof(State)) == sizeof(State) && State.m_Version == 1)
	{
		m_vQueue.resize((Size - sizeof(State)) / sizeof(SEvent));
		const unsigned Bytes = m_vQueue.size() * sizeof(SEvent);
		if(io_read(File, m_vQueue.data(), Bytes) == Bytes && State.m_BatchCount <= 80 && State.m_BatchCount <= m_vQueue.size())
		{
			m_State = State;
			io_close(File);
			Seal();
			return;
		}
	}
	io_close(File);
	m_vQueue.clear();
	m_StorageError = true;
	m_Status = "Reiv statistics queue could not be read";
}

bool CReivSync::Save()
{
	if(m_QueueCheckpoint.valid())
		m_Dirty |= !m_QueueCheckpoint.get();
	if(!m_pStorage || m_StorageError)
		return false;
	if(!m_Dirty)
		return true;
	m_Dirty = !Write(m_pStorage, m_File + ".queue", &m_State, sizeof(m_State), m_vQueue.data(), m_vQueue.size() * sizeof(SEvent));
	if(m_Dirty)
		m_Status = "Could not save Reiv statistics queue";
	return !m_Dirty;
}

namespace
{
	struct SPlaytimeCache
	{
		char m_aAccount[9]{};
		std::array<uint64_t, 6> m_aModeSeconds{};
		uint64_t m_TotalSeconds = 0;
	};
}

void CReivSync::LoadPlaytimeCache()
{
	m_HaveServerPlaytime = false;
	m_aModeSeconds.fill(0);
	m_ServerPlaytimeSeconds = 0;
	if(!m_State.m_aPublicId[0])
		return;
	IOHANDLE File = m_pStorage->OpenFile((m_File + ".playtime").c_str(), IOFLAG_READ, IStorage::TYPE_SAVE);
	if(!File)
		return;
	SPlaytimeCache Cache{};
	const bool Valid = io_length(File) == sizeof(Cache) && io_read(File, &Cache, sizeof(Cache)) == sizeof(Cache) &&
			   std::equal(std::begin(Cache.m_aAccount), std::end(Cache.m_aAccount), std::begin(m_State.m_aPublicId));
	io_close(File);
	if(!Valid)
		return;
	m_aModeSeconds = Cache.m_aModeSeconds;
	m_ServerPlaytimeSeconds = Cache.m_TotalSeconds;
	m_HaveServerPlaytime = true;
}

void CReivSync::SavePlaytimeCache() const
{
	SPlaytimeCache Cache{};
	str_copy(Cache.m_aAccount, m_State.m_aPublicId);
	Cache.m_aModeSeconds = m_aModeSeconds;
	Cache.m_TotalSeconds = m_ServerPlaytimeSeconds;
	Write(m_pStorage, m_File + ".playtime", &Cache, sizeof(Cache));
}

void CReivSync::Seal()
{
	if(m_State.m_Active.m_Seconds > 0)
		m_vQueue.push_back(m_State.m_Active);
	m_State.m_Active = {};
	m_Dirty = true;
}

void CReivSync::UseGuestProfile()
{
	m_SteamLinked = m_DiscordLinked = m_SteamPlaytimeRequested = false;
	const bool SteamPending = m_SteamLoginRequested || m_SteamSocket || m_Request == ERequest::STEAM_FINISH;
	m_SteamLoginRequested = false;
	if(SteamPending)
	{
		CloseSteamFlow();
		m_DiscordUrl.clear();
		if(m_pRequest && (m_Request == ERequest::STEAM_START || m_Request == ERequest::STEAM_FINISH))
		{
			m_pRequest->Abort();
			m_pRequest.reset();
			m_Request = ERequest::NONE;
		}
	}
	if(!g_Config.m_ClReivIdentity || !m_pStorage || m_StorageError)
		return;
	Seal();
	if(!Save())
		return;
	IStorage *pStorage = m_pStorage;
	CLocalProfile *pProfile = m_pProfile;
	Shutdown();
	g_Config.m_ClReivIdentity = 0;
	Init(pStorage, pProfile, g_Config.m_ClReivApiUrl);
}

void CReivSync::Bind(const char *pAddress, int Mode)
{
	if(!m_pStorage || m_StorageError)
		return;
	auto &Event = m_State.m_Active;
	// An empty event has no server or mode. Sealing it would flush the queue to disk on every menu frame.
	if(Event.m_aId[0] && (Event.m_Seconds >= 1800 || Event.m_Mode != Mode || str_comp(Event.m_aServer, pAddress) != 0))
		Seal();
	if(*pAddress && !Event.m_aId[0])
	{
		Uuid(Event.m_aId);
		str_copy(Event.m_aServer, pAddress);
		Event.m_Mode = Mode;
		Event.m_Start = time_timestamp();
	}
}

void CReivSync::Time(int Seconds)
{
	if(m_State.m_Active.m_aId[0] && Seconds > 0)
	{
		m_State.m_Active.m_Seconds += std::min(Seconds, 86400 - m_State.m_Active.m_Seconds);
		m_Dirty = true;
	}
}

void CReivSync::Combat(bool Kill, bool Death, int Streak, int Multi)
{
	auto &Event = m_State.m_Active;
	if(Event.m_aId[0])
	{
		Event.m_Kills = std::min(100000, Event.m_Kills + Kill);
		Event.m_Deaths = std::min(100000, Event.m_Deaths + Death);
		Event.m_Streak = std::max(Event.m_Streak, std::min(Streak, Event.m_Kills));
		Event.m_SessionStreak = std::max(Event.m_SessionStreak, Streak);
		Event.m_Multi = std::max(Event.m_Multi, Multi);
		m_Dirty = true;
	}
}

void CReivSync::Chat()
{
	if(m_State.m_Active.m_aId[0])
	{
		++m_State.m_Active.m_Chat;
		m_Dirty = true;
	}
}

void CReivSync::Life(int64_t Seconds)
{
	if(m_State.m_Active.m_aId[0])
	{
		auto &Event = m_State.m_Active;
		Event.m_LifeSeconds = std::min<int64_t>(86400, Event.m_LifeSeconds + Seconds);
		++Event.m_Lives;
		m_Dirty = true;
	}
}

void CReivSync::Spike(int Kind)
{
	if(m_State.m_Active.m_aId[0] && Kind >= 0 && Kind < 7)
	{
		++m_State.m_Active.m_aSpikes[Kind];
		m_Dirty = true;
	}
}

void CReivSync::Shot()
{
	if(m_State.m_Active.m_aId[0])
	{
		auto &Value = m_State.m_Active.m_Shots;
		Value = std::min(Value + 1, 1000000);
		m_Dirty = true;
	}
}

void CReivSync::Hit()
{
	if(m_State.m_Active.m_aId[0])
	{
		auto &Event = m_State.m_Active;
		Event.m_Hits = std::min(Event.m_Hits + 1, Event.m_Shots);
		m_Dirty = true;
	}
}

void CReivSync::Race(int Millis)
{
	if(m_State.m_Active.m_aId[0])
	{
		auto &Value = m_State.m_Active.m_Race;
		Value = std::max(Value, std::min(Millis, 86400000));
		++m_State.m_Active.m_Finishes;
		m_Dirty = true;
		const int64_t Now = time_timestamp();
		if(Now < m_FinishSyncBlockedUntil)
			return;
		for(size_t Index = 0; Index + 1 < m_aFinishSyncTimes.size(); ++Index)
			m_aFinishSyncTimes[Index] = m_aFinishSyncTimes[Index + 1];
		m_aFinishSyncTimes.back() = Now;
		m_Force = true;
		if(m_aFinishSyncTimes.front() >= Now - 30)
		{
			m_FinishSyncBlockedUntil = Now + 5 * 60;
			m_aFinishSyncTimes.fill(0);
		}
	}
}

void CReivSync::Ask(IHttp *pHttp, ERequest Request, const char *pPath, const std::string *pBody)
{
	const std::string Url = m_Origin + pPath;
	auto p = pBody ? HttpPostJson(Url.c_str(), pBody->c_str()) : HttpGet(Url.c_str());
	p->Sensitive();
	p->FailOnErrorStatus(false);
	p->MaxResponseSize(1024 * 1024);
	p->Timeout(CTimeout{4000, 15000, 500, 5});
	if(!m_Token.empty() && Request != ERequest::AUTH && Request != ERequest::CHALLENGE && Request != ERequest::DISCORD_CLAIM_CHALLENGE)
		p->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
	m_Request = Request;
	m_pRequest = std::move(p);
	pHttp->Run(m_pRequest);
}

void CReivSync::Backoff(int64_t Minimum)
{
	unsigned Jitter;
	secure_random_fill(&Jitter, sizeof(Jitter));
	const int Failures = m_Failures++;
	const int64_t Delay = Failures == 0 ? 0 : std::min(30, 1 << std::min(Failures - 1, 5));
	const int64_t Spread = Failures > 1 || Minimum > 0 ? Jitter % 2 : 0;
	m_RetryAt = time_timestamp() + std::max(Delay, std::min<int64_t>(Minimum, 31536000)) + Spread;
	m_NextSocial = m_RetryAt;
	m_Status = "Reiv API unavailable; retry scheduled";
}

void CReivSync::SynchronizeNow()
{
	if(!m_pStorage || m_StorageError)
		return;
	m_Force = true;
	m_Blocked = false;
	m_SteamPlaytimeRequested = m_SteamLinked;
	m_Status = "Reiv synchronization requested";
}

void CReivSync::SendBatch(IHttp *pHttp)
{
	if(!m_State.m_BatchCount)
	{
		Seal();
		if(m_vQueue.empty())
		{
			if(m_Force)
			{
				m_ConfirmEmpty = true;
				Ask(pHttp, ERequest::PROFILE, "/v1/profile");
				return;
			}
			m_State.m_LastSync = time_timestamp();
			m_Dirty = true;
			Save();
			return;
		}
		m_Force = false;
		Uuid(m_State.m_aBatchId);
		m_State.m_ExtendedBatch = m_ExtendedEvents;
		m_State.m_BatchCount = std::min<size_t>(50, m_vQueue.size());
		m_Dirty = true;
	}
	if(!Save())
		return;
	CJsonStringWriter Json;
	Json.BeginObject();
	String(Json, "batch_id", m_State.m_aBatchId);
	Json.WriteAttribute("events");
	Json.BeginArray();
	static const char *apModes[] = {"fng", "ddrace", "block", "other", "gores", "pvp"};
	for(unsigned i = 0; i < m_State.m_BatchCount; ++i)
	{
		const auto &E = m_vQueue[i];
		const auto Start = static_cast<std::time_t>(E.m_Start);
		const std::tm *pUtc = std::gmtime(&Start);
		char aDate[40]{};
		if(!pUtc || !std::strftime(aDate, sizeof(aDate), "%Y-%m-%dT%H:%M:%SZ", pUtc) || E.m_Mode < 0 || E.m_Mode >= 6)
		{
			m_Blocked = true;
			m_Status = "Invalid entry in Reiv statistics queue";
			return;
		}
		Json.BeginObject();
		String(Json, "event_id", E.m_aId);
		String(Json, "server", E.m_aServer);
		String(Json, "mode", apModes[E.m_Mode]);
		String(Json, "started_at", aDate);
		Int(Json, "seconds", E.m_Seconds);
		Int(Json, "kills", E.m_Kills);
		Int(Json, "deaths", E.m_Deaths);
		Int(Json, "laser_shots", E.m_Shots);
		Int(Json, "laser_hits", E.m_Hits);
		Int(Json, "best_kill_streak", E.m_Streak);
		Int(Json, "longest_race_ms", E.m_Race);
		if(m_State.m_ExtendedBatch)
		{
			Json.WriteAttribute("extra_stats");
			Json.BeginObject();
			Int(Json, "best_multi_kill", E.m_Multi);
			Int(Json, "session_best_kill_streak", E.m_SessionStreak);
			Int(Json, "chat_messages", E.m_Chat);
			Int(Json, "life_seconds", E.m_LifeSeconds);
			Int(Json, "completed_lives", E.m_Lives);
			Int(Json, "race_finishes", E.m_Finishes);
			Json.WriteAttribute("spike_kills");
			Json.BeginArray();
			for(int Count : E.m_aSpikes)
				Json.WriteIntValue(Count);
			Json.EndArray();
			Json.EndObject();
		}
		Json.EndObject();
	}
	Json.EndArray();
	Json.EndObject();
	const auto Body = Json.GetOutputString();
	if(Body.size() <= 65536)
		Ask(pHttp, ERequest::SYNC, "/v1/sync", &Body);
}

void CReivSync::Handle(IHttp *pHttp)
{
	const auto p = std::move(m_pRequest);
	const auto Request = m_Request;
	m_Request = ERequest::NONE;
	if((Request == ERequest::STEAM_START || Request == ERequest::STEAM_FINISH) &&
		(p->State() != EHttpState::DONE || p->StatusCode() != 200))
	{
		CloseSteamFlow();
		if(p->State() == EHttpState::DONE && p->StatusCode() == 409)
			m_Status = "Steam or Reiv account already linked";
		else if(Request == ERequest::STEAM_START && p->State() == EHttpState::DONE &&
			(p->StatusCode() == 404 || p->StatusCode() == 503))
			m_Status = "Steam sign-in is not configured";
		else
			m_Status = m_SteamLinkFlow ? "Steam account could not be linked" : "Steam sign-in failed";
		return;
	}
	if(p->State() != EHttpState::DONE)
	{
		Backoff();
		if(Request == ERequest::DISCORD_LOGIN || Request == ERequest::DISCORD_STATUS)
		{
			m_DiscordAwaiting = false;
			m_Status = "Discord linking is unavailable";
		}
		return;
	}
	const int Code = p->StatusCode();
	if(Code == 403)
	{
		std::unique_ptr<json_value, decltype(&json_value_free)> Error(p->ResultJson(), json_value_free);
		if(Error)
		{
			const auto &Detail = (*Error)["detail"];
			const auto &Until = Detail["expires_at"];
			if(Detail["code"].type == json_string && str_comp(Detail["code"].u.string.ptr, "device_banned") == 0 &&
				(Until.type == json_null || (Until.type == json_integer && Until.u.integer > time_timestamp())))
			{
				m_DeviceBanUntil = Until.type == json_null ? 0 : Until.u.integer;
				m_Blocked = true;
				return;
			}
		}
	}
	if(Code == 429 || Code >= 500)
	{
		Backoff(Code == 429 ? std::max<int64_t>(60, p->RetryAfterSeconds().value_or(0)) : 0);
		return;
	}
	if(Request == ERequest::SOCIAL && Code != 200 && Code != 401)
	{
		if(m_SocialActionInFlight)
			m_SocialAction.clear();
		m_SocialActionInFlight = false;
		if(!m_SocialAction.empty())
			m_NextSocial = 0;
		if(m_SocialAction.empty())
			m_SocialTarget.clear();
		m_NextSocial = time_timestamp() + 15;
		return;
	}
	if(Request == ERequest::LOGOUT && (Code == 204 || Code == 401))
	{
		m_Token.clear();
		m_Status = "Signed out of Reiv";
		return;
	}
	if(Code == 401 && Request == ERequest::DEVICE_AUTH && m_Linking)
	{
		m_Token.clear();
		m_Linking = false;
		Backoff();
		return;
	}
	if(Code == 401 && Request != ERequest::AUTH && Request != ERequest::DEVICE_AUTH && Request != ERequest::CHALLENGE)
	{
		m_Token.clear();
		m_RetryAt = time_timestamp();
		return;
	}
	if(Request == ERequest::NICKNAME && (Code == 404 || Code == 405 || Code == 422))
	{
		m_NicknameUpdate = false;
		m_Status = "Reiv nickname update is unavailable";
		return;
	}
	if(Code != 200 && (Request == ERequest::DISCORD_LINK || Request == ERequest::DISCORD_LOGIN || Request == ERequest::DISCORD_STATUS || Request == ERequest::DISCORD_CLAIM_CHALLENGE || Request == ERequest::DISCORD_CLAIM))
	{
		m_DiscordAwaiting = false;
		m_Status = "Discord linking is unavailable";
		return;
	}
	if(Code != 200)
	{
		if(Request == ERequest::CHALLENGE && Code == 403)
			m_BuildVerified = false;
		if(Request == ERequest::SYNC || Request == ERequest::PROFILE || Request == ERequest::AWARDS || Request == ERequest::NICKNAME)
		{
			m_NextStatsAttempt = time_timestamp() + 300;
			m_Status = "Reiv statistics delayed";
			return;
		}
		m_Blocked = true;
		m_Status = Code == 403 && Request == ERequest::CHALLENGE ? "Reiv build is not authorized" : Code == 401 ? "Reiv sign-in was rejected" :
															  "Reiv API rejected the request; queued statistics retained";
		return;
	}
	std::unique_ptr<json_value, decltype(&json_value_free)> Root(p->ResultJson(), json_value_free);
	if(!Root)
	{
		Backoff();
		return;
	}
	const auto &J = *Root;
	m_Failures = 0;
	m_RetryAt = 0;
	if(Request == ERequest::STEAM_PLAYTIME)
	{
		const char *pPlaytime = J["playtime"];
		if(pPlaytime && str_comp(pPlaytime, "imported") == 0)
		{
			m_Status = "Steam playtime synchronized";
			Ask(pHttp, ERequest::PROFILE, "/v1/profile");
		}
		else if(pPlaytime && str_comp(pPlaytime, "recent") != 0)
			m_Status = "Steam playtime unavailable";
		return;
	}
	if(Request == ERequest::STEAM_START)
	{
		if(!m_SteamSocket || J["url"].type != json_string || J["state"].type != json_string || J["challenge_id"].type != json_string)
		{
			CloseSteamFlow();
			m_Status = "Invalid Steam sign-in response";
			return;
		}
		const std::string Url = static_cast<const char *>(J["url"]);
		m_SteamState = static_cast<const char *>(J["state"]);
		m_SteamChallenge = static_cast<const char *>(J["challenge_id"]);
		if(Url.rfind("https://steamcommunity.com/openid/login?", 0) != 0 || Url.size() > 2048 ||
			Url.find_first_of("\r\n") != std::string::npos || m_SteamState.size() != 43 || m_SteamChallenge.size() != 36)
		{
			CloseSteamFlow();
			m_Status = "Invalid Steam sign-in response";
			return;
		}
		m_DiscordUrl = Url;
		m_Status = m_SteamLinkFlow ? "Complete Steam linking in your browser" : "Complete Steam sign-in in your browser";
		return;
	}
	if(Request == ERequest::DISCORD_LINK || Request == ERequest::DISCORD_LOGIN)
	{
		if(J["url"].type != json_string)
		{
			m_Status = "Invalid Discord authorization response";
			return;
		}
		const std::string Url = static_cast<const char *>(J["url"]);
		if(Url.rfind("https://discord.com/oauth2/authorize?", 0) != 0 || Url.size() > 2048 || Url.find_first_of("\r\n") != std::string::npos)
		{
			m_Status = "Invalid Discord authorization URL";
			return;
		}
		m_DiscordUrl = Url;
		m_DiscordAwaiting = true;
		m_DiscordPollAt = time_timestamp() + 3;
		m_DiscordDeadline = time_timestamp() + 300;
		m_Status = "Complete Discord authorization in your browser";
	}
	else if(Request == ERequest::DISCORD_STATUS)
	{
		if(m_DiscordLoginFlow && J["status"].type == json_string && str_comp(J["status"], "ready") == 0)
		{
			m_DiscordAwaiting = false;
			CJsonStringWriter Json;
			Json.BeginObject();
			String(Json, "build_id", m_BuildId.c_str());
			if(!m_BuildSha256.empty())
				String(Json, "sha256", m_BuildSha256.c_str());
			String(Json, "version", m_Version.c_str());
			String(Json, "purpose", "login");
			Json.EndObject();
			const auto Body = Json.GetOutputString();
			Ask(pHttp, ERequest::DISCORD_CLAIM_CHALLENGE, "/v1/auth/challenge", &Body);
		}
		else if(J["status"].type == json_string && str_comp(J["status"], "linked") == 0)
		{
			m_DiscordAwaiting = false;
			m_DiscordLinked = true;
			m_Status = "Discord account linked";
			Ask(pHttp, ERequest::PROFILE, "/v1/profile");
		}
		else if(J["status"].type != json_string || str_comp(J["status"], "pending") != 0)
		{
			m_DiscordAwaiting = false;
			m_Status = "Discord authorization ended";
		}
		else
			m_DiscordPollAt = time_timestamp() + 3;
	}
	else if(Request == ERequest::DISCORD_CLAIM_CHALLENGE)
	{
		if(J["challenge_id"].type != json_string)
		{
			m_Status = "Discord device challenge failed";
			return;
		}
		m_BuildVerified = J["build_verified"].type == json_boolean && J["build_verified"].u.boolean != 0;
		const char *pNonce = J["challenge_id"];
		char aPublic[129], aSignature[129];
		if(str_length(pNonce) != 36 || !m_pProfile->SignSyncChallenge(m_pStorage, pNonce, aPublic, aSignature))
		{
			m_Status = "Could not sign Discord device challenge";
			return;
		}
		CJsonStringWriter Json;
		Json.BeginObject();
		String(Json, "challenge_id", pNonce);
		String(Json, "public_key", aPublic);
		String(Json, "signature", aSignature);
		Json.EndObject();
		const auto Body = Json.GetOutputString();
		Ask(pHttp, ERequest::DISCORD_CLAIM, "/v1/auth/discord/login-claim", &Body);
	}
	else if(Request == ERequest::DISCORD_CLAIM || Request == ERequest::STEAM_FINISH)
	{
		const bool Steam = Request == ERequest::STEAM_FINISH;
		if(Steam && m_SteamLinkFlow)
		{
			if(J["linked"].type != json_boolean || !J["linked"].u.boolean)
			{
				m_Status = "Steam account could not be linked";
				return;
			}
			m_SteamLinked = true;
			const char *pPlaytime = J["playtime"];
			m_Status = pPlaytime && str_comp(pPlaytime, "imported") == 0 ?
					   "Steam linked and playtime imported" :
					   "Steam account linked";
			Ask(pHttp, ERequest::PROFILE, "/v1/profile");
			return;
		}
		if(J["public_id"].type != json_string || J["access_token"].type != json_string || J["expires_in"].type != json_integer || J["expires_in"].u.integer <= 0)
		{
			m_Status = Steam ? "Invalid Steam session" : "Invalid Discord session";
			return;
		}
		const std::string Id = static_cast<const char *>(J["public_id"]);
		if(Id.size() != 8 || Id.find_first_not_of("0123456789") != std::string::npos)
		{
			m_Status = Steam ? "Invalid Steam profile ID" : "Invalid Discord profile ID";
			return;
		}
		Seal();
		if(!Save())
			return;
		m_File += Steam ? ".steam" : ".discord";
		m_State = {};
		m_vQueue.clear();
		m_Dirty = false;
		Load();
		if(m_StorageError || (m_State.m_aPublicId[0] && Id != m_State.m_aPublicId))
		{
			m_Blocked = true;
			m_Status = Steam ? "Steam profile differs from the saved profile" : "Discord profile differs from the saved profile";
			return;
		}
		// Requests and cached data from the guest session must not appear in the Discord account.
		if(m_pSocialWatch)
			m_pSocialWatch->Abort();
		if(m_pDirectory)
			m_pDirectory->Abort();
		m_pSocialWatch.reset();
		m_pDirectory.reset();
		ClearSocialPlayers();
		m_vIncomingFriendIds.clear();
		m_vFriendRequestNotices.clear();
		m_FriendNicknames.clear();
		m_vDirectoryPlayers.clear();
		m_vAwards.clear();
		m_vBadges.clear();
		m_Bio.clear();
		m_FriendBio.clear();
		m_PendingBio.reset();
		m_PendingPetName.reset();
		m_PetProfile = {};
		m_PetLevelUpNotice = 0;
		m_NextPetProgress = 0;
		m_FriendPetProfile = {};
		m_PendingBadgeLayout.reset();
		m_BadgeLayout.clear();
		m_ImportedMaps.clear();
		m_CachedLocalMapCount.reset();
		m_FriendMaps.clear();
		m_FriendStatsId.clear();
		m_SocialRevision.clear();
		m_SocialAction.clear();
		m_SocialTarget.clear();
		m_SocialActionInFlight = false;
		m_SocialWatchEnabled = false;
		m_HaveProfile = false;
		m_SteamLinked = Steam;
		m_DiscordLinked = !Steam;
		m_HaveServerPlaytime = false;
		m_HaveBadgeMetrics = false;
		m_FriendHaveBadgeMetrics = false;
		m_LastSocial = 0;
		m_NextSocial = 0;
		m_NextSocialWatch = 0;
		g_Config.m_ClReivIdentity = Steam ? 3 : 1;
		m_DisplayPublicId.clear();
		str_copy(m_State.m_aPublicId, Id.c_str());
		LoadPlaytimeCache();
		m_Token = static_cast<const char *>(J["access_token"]);
		m_Expires = time_timestamp() + J["expires_in"].u.integer;
		m_Dirty = true;
		if(Save())
			Ask(pHttp, ERequest::PROFILE, "/v1/profile");
	}
	else if(Request == ERequest::SOCIAL)
	{
		if(J["players"].type != json_array)
		{
			m_NextSocial = time_timestamp() + 15;
			return;
		}
		m_LastSocial = time_timestamp();
		if(J["badge_layout"].type == json_string)
		{
			m_BadgeLayout = static_cast<const char *>(J["badge_layout"]);
			if(m_PendingBadgeLayout && *m_PendingBadgeLayout == m_BadgeLayout)
				m_PendingBadgeLayout.reset();
		}
		if(J["profile_bio"].type == json_string)
		{
			m_Bio = static_cast<const char *>(J["profile_bio"]);
			if(m_PendingBio && *m_PendingBio == m_Bio)
				m_PendingBio.reset();
		}
		m_FriendStatsId.clear();
		m_FriendMaps.clear();
		m_FriendBadgeMetrics = {};
		m_FriendHaveBadgeMetrics = false;
		m_FriendBio.clear();
		m_FriendBadgeLayout.clear();
		m_FriendLastServer.clear();
		m_FriendTopServer.clear();
		m_FriendMessages = m_FriendStreak = m_FriendBestStreak = -1;
		m_vFriendBadges.clear();
		m_aFriendModeSeconds.fill(0);
		m_aFriendDaily.fill(-1.0);
		m_FriendDaily = -1.0;
		m_aFriendModes = {};
		m_aFriendModeSeconds = {};
		m_FriendMaps.clear();
		if(m_PendingPetName && J["pet_saved"].type == json_string)
		{
			m_PetProfile.m_Name = static_cast<const char *>(J["pet_saved"]);
			if(*m_PendingPetName == m_PetProfile.m_Name)
				m_PendingPetName.reset();
		}
		if(J["pet"].type == json_object)
		{
			const auto Pet = ParsePetProfile(J["pet"]);
			if(Pet.m_Level > 0)
				UpdatePetProfile(Pet);
		}
		const auto &Friend = J["friend_profile"];
		m_FriendPetProfile = ParsePetProfile(Friend["pet"]);
		if(Friend["public_id"].type == json_string)
		{
			m_FriendStatsId = static_cast<const char *>(Friend["public_id"]);
			if(Friend["profile_bio"].type == json_string)
				m_FriendBio = static_cast<const char *>(Friend["profile_bio"]);
			if(Friend["badge_layout"].type == json_string)
				m_FriendBadgeLayout = static_cast<const char *>(Friend["badge_layout"]);
			const auto &Overview = Friend["rise_overview"];
			const auto Number = [&](const char *pKey) -> int64_t {
				return Overview[pKey].type == json_integer ? Overview[pKey].u.integer : -1;
			};
			m_FriendMessages = Number("messages");
			m_FriendStreak = Number("streak");
			m_FriendBestStreak = Number("best_streak");
			if(Overview["last_server"].type == json_string)
				m_FriendLastServer = static_cast<const char *>(Overview["last_server"]);
			if(Overview["top_server"].type == json_string)
				m_FriendTopServer = static_cast<const char *>(Overview["top_server"]);
			const auto &Metrics = Friend["rise_badge_metrics"];
			m_FriendHaveBadgeMetrics = Metrics.type == json_object;
			if(m_FriendHaveBadgeMetrics)
				m_FriendBadgeMetrics = {Metrics["created"].u.integer, Metrics["seconds"].u.integer, Metrics["finishes"].u.integer};
			const auto &Badges = Friend["badges"];
			if(Badges.type == json_array)
				for(unsigned Index = 0; Index < Badges.u.array.length; ++Index)
					if(Badges[Index].type == json_string)
						m_vFriendBadges.emplace_back(static_cast<const char *>(Badges[Index]));
			const auto Numeric = [](const json_value &Value) {
				return Value.type == json_integer ? static_cast<double>(Value.u.integer) :
				       Value.type == json_double  ? Value.u.dbl :
								    -1.0;
			};
			const auto &Daily = Friend["daily_playtime"];
			m_FriendDaily = Numeric(Daily["seconds"]);
			const auto &Stats = Friend["client_reported_stats"];
			static constexpr const char *apModes[] = {"fng", "ddrace", "block", "other", "gores", "pvp"};
			for(size_t Mode = 0; Mode < std::size(apModes); ++Mode)
			{
				m_aFriendDaily[Mode] = Numeric(Daily["modes"][apModes[Mode]]);
				if(Stats.type == json_array)
					for(unsigned i = 0; i < Stats.u.array.length; ++i)
						if(Stats[i]["mode"].type == json_string && str_comp(Stats[i]["mode"], apModes[Mode]) == 0)
						{
							const auto &Row = Stats[i];
							const auto Count = [&](const char *pField) -> uint64_t {
								const auto &Value = Row[pField];
								return Value.type == json_integer && Value.u.integer >= 0 ? Value.u.integer : 0;
							};
							auto &ModeStats = m_aFriendModes[Mode];
							ModeStats.m_Kills = Count("kills");
							ModeStats.m_Deaths = Count("deaths");
							ModeStats.m_BestStreak = Count("best_kill_streak");
							ModeStats.m_Multi = Count("best_multi_kill");
							ModeStats.m_LifeSeconds = Count("life_seconds");
							ModeStats.m_Lives = Count("completed_lives");
							ModeStats.m_Hits = Count("laser_hits");
							ModeStats.m_Shots = Count("laser_shots");
							ModeStats.m_Finishes = Count("race_finishes");
							if(Row["favorite_server"].type == json_string)
								ModeStats.m_FavoriteServer = static_cast<const char *>(Row["favorite_server"]);
							const auto &Spikes = Row["spike_kills"];
							if(Spikes.type == json_array)
								for(unsigned Index = 0; Index < Spikes.u.array.length && Index < ModeStats.m_aSpikes.size(); ++Index)
									if(Spikes[Index].type == json_integer && Spikes[Index].u.integer >= 0)
										ModeStats.m_aSpikes[Index] = Spikes[Index].u.integer;
							const double Seconds = Numeric(Stats[i]["seconds"]);
							if(Seconds >= 0.0 && Seconds <= 630720000.0)
								m_aFriendModeSeconds[Mode] = static_cast<uint64_t>(Seconds);
						}
			}
			const auto &Maps = Friend["ddstats_import"]["maps"];
			if(Maps.type == json_array)
				for(unsigned i = 0; i < Maps.u.array.length; ++i)
					if(Maps[i].type == json_string)
						m_FriendMaps.emplace(static_cast<const char *>(Maps[i]));
		}
		m_vOnlineServers.clear();
		const auto &OnlineServers = J["online_servers"];
		if(OnlineServers.type == json_array)
			for(unsigned Index = 0; Index < OnlineServers.u.array.length; ++Index)
				if(OnlineServers[Index].type == json_string)
					m_vOnlineServers.emplace_back(static_cast<const char *>(OnlineServers[Index]));
		std::vector<std::string> vIncomingIds;
		ClearServerPeers();
		const auto &Peers = J["server_peers"];
		if(J["peer_server"].type == json_string && m_PresenceAddress == static_cast<const char *>(J["peer_server"]) && Peers.type == json_array)
		{
			for(unsigned Index = 0; Index < std::min(Peers.u.array.length, 128u); ++Index)
			{
				const auto &Peer = Peers[Index];
				if(Peer["game_name"].type != json_string)
					continue;
				const auto Counter = [&](const char *pKey) -> uint64_t {
					const auto &Value = Peer[pKey];
					return Value.type == json_integer && Value.u.integer > 0 ? Value.u.integer : 0;
				};
				m_vServerPeers.push_back({static_cast<const char *>(Peer["game_name"]),
					Peer["connection_lost"].type == json_boolean && Peer["connection_lost"].u.boolean != 0,
					Counter("shots"), Counter("hits"), Counter("kills"), Counter("deaths")});
				auto &Entry = m_vServerPeers.back();
				if(Peer["id"].type == json_string)
					Entry.m_Id = static_cast<const char *>(Peer["id"]);
				if(Peer["dummy_name"].type == json_string)
					Entry.m_DummyName = static_cast<const char *>(Peer["dummy_name"]);
				const auto &Pet = Peer["pet"];
				if(Pet["visible"].type == json_boolean && Pet["visible"].u.boolean && Pet["skin"].type == json_string)
				{
					const auto Value = [&](const char *pKey, int Default, int Min, int Max) {
						return Pet[pKey].type == json_integer ? static_cast<int>(std::clamp<int64_t>(Pet[pKey].u.integer, Min, Max)) : Default;
					};
					Entry.m_PetVisible = true;
					Entry.m_PetSkin = static_cast<const char *>(Pet["skin"]);
					Entry.m_PetSize = Value("size", 60, 10, 200);
					Entry.m_PetAlpha = Value("alpha", 90, 10, 100);
					Entry.m_PetDistance = Value("distance", 64, 16, 256);
					Entry.m_PetAction = Value("action", -1, -1, 5);
					Entry.m_PetActionTick = Value("tick", 0, 0, std::numeric_limits<int>::max());
					Entry.m_PetFinishTick = Value("finish_tick", 0, 0, std::numeric_limits<int>::max());
					Entry.m_PetBody = Value("body", 0, 0, 0xffffff);
					Entry.m_PetFeet = Value("feet", 0, 0, 0xffffff);
					Entry.m_PetCustomColors = Pet["custom_colors"].type == json_boolean && Pet["custom_colors"].u.boolean;
				}
			}
		}
		RebuildServerPeerIndex();
		ClearSocialPlayers();
		const json_value &Players = J["players"];
		if(Players.type == json_array)
		{
			for(unsigned Index = 0; Index < Players.u.array.length; ++Index)
			{
				const auto &Player = Players[Index];
				if(Player["id"].type != json_string || Player["name"].type != json_string || Player["relation"].type != json_string)
					continue;
				const auto FriendStat = [&](const char *pKey) -> int64_t {
					const auto &Value = Player[pKey];
					if(Value.type != json_integer || Value.u.integer < 0)
						return -1;
					return Value.u.integer;
				};
				m_vSocialPlayers.push_back({static_cast<const char *>(Player["id"]), static_cast<const char *>(Player["name"]),
					static_cast<const char *>(Player["relation"]), static_cast<const char *>(Player["address"]),
					static_cast<const char *>(Player["server"]), Player["online"].type == json_boolean && Player["online"].u.boolean != 0,
					FriendStat("points"), FriendStat("seconds"), FriendStat("maps"),
					Player["rise_badge"].type == json_boolean && Player["rise_badge"].u.boolean != 0});
				auto &Entry = m_vSocialPlayers.back();
				if(Entry.m_Relation == "incoming")
				{
					vIncomingIds.push_back(Entry.m_Id);
					if(m_vFriendRequestNotices.size() < 32 && std::find(m_vIncomingFriendIds.begin(), m_vIncomingFriendIds.end(), Entry.m_Id) == m_vIncomingFriendIds.end())
						m_vFriendRequestNotices.emplace_back(FriendDisplayName(Entry.m_Id.c_str(), Entry.m_Name.c_str()));
				}
				Entry.m_Recent = Player["recent"].type == json_boolean && Player["recent"].u.boolean != 0;
				Entry.m_RecentCount = Player["recent_count"].type == json_integer ? std::clamp<int64_t>(Player["recent_count"].u.integer, 0, 100) : Entry.m_Recent ? 1 :
																						     0;
				if(Player["clan"].type == json_string)
					Entry.m_Clan = static_cast<const char *>(Player["clan"]);
				const auto &Appearance = Player["appearance"];
				if(Appearance["skin"].type == json_string)
					Entry.m_Skin = static_cast<const char *>(Appearance["skin"]);
				Entry.m_Created = FriendStat("created");
				Entry.m_LastSeen = FriendStat("last_seen");
				Entry.m_CustomSkinColors = Appearance["custom"].type == json_boolean && Appearance["custom"].u.boolean != 0;
				Entry.m_SkinBody = Appearance["body"].type == json_integer ? Appearance["body"].u.integer : 0;
				Entry.m_SkinFeet = Appearance["feet"].type == json_integer ? Appearance["feet"].u.integer : 0;
			}
		}
		RebuildVerifiedFriendIndex();
		if(Players.type == json_array)
			m_vIncomingFriendIds = std::move(vIncomingIds);
		if(m_SocialActionInFlight)
			m_SocialAction.clear();
		m_SocialActionInFlight = false;
		if(!m_SocialAction.empty())
			m_NextSocial = 0;
		if(m_SocialAction.empty())
			m_SocialTarget.clear();
	}
	else if(Request == ERequest::CHALLENGE)
	{
		if(J["challenge_id"].type != json_string)
		{
			Backoff();
			return;
		}
		m_BuildVerified = J["build_verified"].type == json_boolean && J["build_verified"].u.boolean != 0;
		const char *pNonce = J["challenge_id"];
		CJsonStringWriter Json;
		Json.BeginObject();
		String(Json, "challenge_id", pNonce);
		const bool LegacyLogin = !m_Username.empty() && !m_Linking;
		if(LegacyLogin)
		{
			String(Json, "username", m_Username.c_str());
			String(Json, "password", m_Password.c_str());
		}
		else
		{
			char aPublic[129], aSignature[129];
			if(str_length(pNonce) != 36 || !m_pProfile->SignSyncChallenge(m_pStorage, pNonce, aPublic, aSignature))
			{
				m_Blocked = true;
				m_Status = "Could not sign Reiv profile challenge";
				return;
			}
			String(Json, "public_key", aPublic);
			String(Json, "signature", aSignature);
			String(Json, "nickname", m_Nickname.empty() ? "nameless tee" : m_Nickname.c_str());
			if(g_Config.m_ClReivIdentity)
				String(Json, "identity", g_Config.m_ClReivIdentity == 3 ? "steam" : g_Config.m_ClReivIdentity == 2 ? "google" :
																     "discord");
		}
		Json.EndObject();
		auto Body = Json.GetOutputString();
		Ask(pHttp, LegacyLogin ? ERequest::AUTH : ERequest::DEVICE_AUTH,
			LegacyLogin ? "/v1/auth/login" : "/v1/auth/device/session", &Body);
		std::fill(Body.begin(), Body.end(), '\0');
	}
	else if(Request == ERequest::AUTH || Request == ERequest::DEVICE_AUTH)
	{
		const std::string Id = static_cast<const char *>(J["public_id"]);
		if(Id.size() != 8 || Id.find_first_not_of("0123456789") != std::string::npos ||
			J["access_token"].type != json_string || J["expires_in"].type != json_integer || J["expires_in"].u.integer <= 0)
		{
			Backoff();
			return;
		}
		if(m_State.m_aPublicId[0] && Id != m_State.m_aPublicId)
		{
			m_Blocked = true;
			m_Status = "This local Reiv profile belongs to a different account";
			return;
		}
		m_DisplayPublicId.clear();
		str_copy(m_State.m_aPublicId, Id.c_str());
		m_Token = static_cast<const char *>(J["access_token"]);
		m_Expires = time_timestamp() + J["expires_in"].u.integer;

		m_Dirty = true;
		if(!Save())
			return;
		if(Request == ERequest::AUTH)
		{
			m_Linking = true;
			CJsonStringWriter Json;
			Json.BeginObject();
			String(Json, "build_id", m_BuildId.c_str());
			if(!m_BuildSha256.empty())
				String(Json, "sha256", m_BuildSha256.c_str());
			String(Json, "version", m_Version.c_str());
			String(Json, "purpose", "login");
			Json.EndObject();
			const auto Body = Json.GetOutputString();
			Ask(pHttp, ERequest::CHALLENGE, "/v1/auth/challenge", &Body);
			return;
		}
		if(m_Linking)
		{
			m_Linking = false;
			m_Username.clear();
			std::fill(m_Password.begin(), m_Password.end(), '\0');
			m_Password.clear();
			m_pStorage->RemoveFile((m_File + ".credentials").c_str(), IStorage::TYPE_SAVE);
		}
		m_Status = "Connected to Reiv";
		Ask(pHttp, ERequest::PROFILE, "/v1/profile");
	}
	else if(Request == ERequest::PROFILE)
	{
		if(J["public_id"].type != json_string || str_comp(J["public_id"], m_State.m_aPublicId) != 0 ||
			J["rise_points"].type != json_integer || J["badges"].type != json_array ||
			J["client_reported_stats"].type != json_array ||
			(J["ddstats_import"].type != json_object && J["ddstats_import"].type != json_null))
		{
			Backoff();
			return;
		}
		m_DisplayPublicId.clear();
		if(J["display_id"].type == json_string)
		{
			const std::string Id = static_cast<const char *>(J["display_id"]);
			if(Id.size() == 8 && Id.find_first_not_of("0123456789") == std::string::npos)
				m_DisplayPublicId = Id;
		}
		m_ServerNickname = static_cast<const char *>(J["nickname"]);
		const auto &Providers = J["linked_providers"];
		if(Providers.type == json_object)
		{
			m_SteamLinked = Providers["steam"].type == json_boolean && Providers["steam"].u.boolean;
			m_DiscordLinked = Providers["discord"].type == json_boolean && Providers["discord"].u.boolean;
		}
		m_NicknameUpdate = false;
		m_ExtendedEvents = false;
		m_SocialWatchEnabled = false;
		const auto &Capabilities = J["capabilities"];
		if(Capabilities.type == json_array)
			for(unsigned i = 0; i < Capabilities.u.array.length; ++i)
			{
				if(Capabilities[i].type != json_string)
					continue;
				m_NicknameUpdate |= str_comp(Capabilities[i], "nickname_update") == 0;
				m_ExtendedEvents |= str_comp(Capabilities[i], "extra_stats_v1") == 0;
				m_SocialWatchEnabled |= str_comp(Capabilities[i], "social_watch_v1") == 0;
			}
		if(m_ConfirmEmpty)
		{
			m_ConfirmEmpty = false;
			m_Force = false;
			m_State.m_LastSync = time_timestamp();
			m_Dirty = true;
			Save();
		}
		const auto &Stats = J["client_reported_stats"];
		m_HaveServerPlaytime = Stats.type == json_array;
		m_aModeSeconds.fill(0);
		const auto &Daily = J["daily_playtime"];
		const auto Average = [](const json_value &Field) {
			if(Field.type == json_double && Field.u.dbl >= 0.0 && Field.u.dbl <= 86400.0)
				return Field.u.dbl;
			if(Field.type == json_integer && Field.u.integer >= 0 && Field.u.integer <= 86400)
				return static_cast<double>(Field.u.integer);
			return -1.0;
		};
		m_DailySeconds = Average(Daily["seconds"]);
		const auto &Imported = J["ddstats_import"];
		const auto &ImportedPoints = Imported["ddnet_points"];
		m_ImportedDDNetPoints = ImportedPoints.type == json_integer && ImportedPoints.u.integer >= 0 ? ImportedPoints.u.integer : 0;
		m_ImportedMaps.clear();
		m_CachedLocalMapCount.reset();
		const auto &Maps = Imported["maps"];
		if(Maps.type == json_array)
			for(unsigned Index = 0; Index < Maps.u.array.length; ++Index)
				if(Maps[Index].type == json_string)
					m_ImportedMaps.emplace(static_cast<const char *>(Maps[Index]));
		static constexpr const char *apModes[] = {"fng", "ddrace", "block", "other", "gores", "pvp"};
		static_assert(std::size(apModes) == CLocalProfile::NUM_MODES);
		for(size_t Mode = 0; Mode < std::size(apModes); ++Mode)
			m_aDailyModeSeconds[Mode] = Average(Daily["modes"][apModes[Mode]]);
		if(m_HaveServerPlaytime)
			for(unsigned Index = 0; Index < Stats.u.array.length; ++Index)
			{
				const auto &Entry = Stats[Index];
				if(Entry["mode"].type != json_string || Entry["seconds"].type != json_integer || Entry["seconds"].u.integer < 0)
					continue;
				for(size_t Mode = 0; Mode < std::size(apModes); ++Mode)
					if(str_comp(Entry["mode"], apModes[Mode]) == 0)
						m_aModeSeconds[Mode] = Entry["seconds"].u.integer;
			}
		m_Points = J["rise_points"].u.integer;
		const auto &Metrics = J["rise_badge_metrics"];
		const auto Pet = ParsePetProfile(J["pet"]);
		if(Pet.m_Level > 0)
			UpdatePetProfile(Pet);
		m_BadgeMetrics = {};
		m_HaveBadgeMetrics = Metrics.type == json_object;
		if(m_HaveBadgeMetrics)
			m_BadgeMetrics = {Metrics["created"].u.integer, Metrics["seconds"].u.integer, Metrics["finishes"].u.integer};
		m_vBadges.clear();
		const auto &Badges = J["badges"];
		for(unsigned i = 0; i < Badges.u.array.length; ++i)
			if(Badges[i].type == json_string)
				m_vBadges.emplace_back(static_cast<const char *>(Badges[i]));
		if(m_HaveServerPlaytime)
		{
			m_ServerPlaytimeSeconds = 0;
			for(uint64_t Seconds : m_aModeSeconds)
				m_ServerPlaytimeSeconds += Seconds;
			if(Metrics["seconds"].type == json_integer && Metrics["seconds"].u.integer >= 0)
				m_ServerPlaytimeSeconds = Metrics["seconds"].u.integer;
			SavePlaytimeCache();
		}
		m_HaveProfile = true;
		m_NextProfileRefresh = time_timestamp() + 60;
		m_vAwards.clear();
		m_Offset = 0;
		Ask(pHttp, ERequest::AWARDS, "/v1/profile/awards?offset=0");
	}
	else if(Request == ERequest::NICKNAME)
	{
		if(J["nickname"].type == json_string)
			m_ServerNickname = static_cast<const char *>(J["nickname"]);
		else
			Backoff();
	}
	else if(Request == ERequest::AWARDS)
	{
		if(J.type != json_array)
		{
			Backoff();
			return;
		}
		for(unsigned i = 0; i < J.u.array.length; ++i)
			if(J[i]["map_name"].type == json_string && J[i]["points"].type == json_integer && J[i]["created_at"].type == json_string)
				m_vAwards.push_back({static_cast<const char *>(J[i]["map_name"]), static_cast<int>(J[i]["points"].u.integer), static_cast<const char *>(J[i]["created_at"])});
		if(J.u.array.length == 50 && m_Offset < 100000)
		{
			m_Offset += 50;
			const auto Path = "/v1/profile/awards?offset=" + std::to_string(m_Offset);
			Ask(pHttp, ERequest::AWARDS, Path.c_str());
		}
	}
	else if(Request == ERequest::SYNC)
	{
		if(J["accepted"].type != json_integer || J["replayed"].type != json_boolean ||
			J["accepted"].u.integer < 0 || J["accepted"].u.integer > m_State.m_BatchCount)
		{
			Backoff();
			return;
		}
		m_vQueue.erase(m_vQueue.begin(), m_vQueue.begin() + m_State.m_BatchCount);
		m_State.m_BatchCount = 0;
		m_State.m_aBatchId[0] = '\0';
		if(m_vQueue.empty())
			m_State.m_LastSync = time_timestamp();
		m_Dirty = true;
		if(Save() && m_vQueue.empty())
			Ask(pHttp, ERequest::PROFILE, "/v1/profile");
	}
}

void CReivSync::ClearServerPeers()
{
	m_ServerPeerIndex.clear();
	m_vServerPeers.clear();
}

void CReivSync::RebuildServerPeerIndex()
{
	m_ServerPeerIndex.clear();
	for(int Index = 0; Index < static_cast<int>(m_vServerPeers.size()); ++Index)
	{
		const auto &Peer = m_vServerPeers[Index];
		const auto AddName = [&](const std::string &Name) {
			auto [It, Inserted] = m_ServerPeerIndex.try_emplace(Name, Index);
			// Main/dummy names from the same peer are not ambiguous.
			if(!Inserted && It->second != Index)
				It->second = -1;
		};
		AddName(Peer.m_GameName);
		if(!Peer.m_DummyName.empty())
			AddName(Peer.m_DummyName);
	}
}

const CReivSync::SServerPeer *CReivSync::FindServerPeer(const char *pName) const
{
	const auto It = m_ServerPeerIndex.find(pName);
	if(It == m_ServerPeerIndex.end() || It->second < 0)
		return nullptr;
	return &m_vServerPeers[It->second];
}

void CReivSync::ClearSocialPlayers()
{
	m_VerifiedFriendIndex.clear();
	m_vSocialPlayers.clear();
}

void CReivSync::RebuildVerifiedFriendIndex()
{
	m_VerifiedFriendIndex.clear();
	for(const auto &Friend : m_vSocialPlayers)
	{
		NETADDR Address;
		if(Friend.m_ReivBadge && Friend.m_Online && Friend.m_Relation == "friend" &&
			net_addr_from_str(&Address, Friend.m_Address.c_str()) == 0)
			m_VerifiedFriendIndex.emplace(Friend.m_Name.c_str(), Address);
	}
}

bool CReivSync::HasUniqueVerifiedFriend(const char *pName, const NETADDR &ServerAddress) const
{
	const auto [Begin, End] = m_VerifiedFriendIndex.equal_range(pName);
	bool Found = false;
	for(auto It = Begin; It != End; ++It)
	{
		if(net_addr_comp(&It->second, &ServerAddress) != 0)
			continue;
		if(Found)
			return false;
		Found = true;
	}
	return Found;
}

void CReivSync::SetPresence(const char *pAddress, const char *pName, const char *pGameName, const char *pDummyName, bool ConnectionLost, bool PetActive)
{
	m_PetActive = PetActive;
	if(m_GameConnectionLost != ConnectionLost)
		m_NextSocial = 0;
	m_GameConnectionLost = ConnectionLost;
	if(m_PresenceAddress == pAddress && m_PresenceName == pName &&
		m_PresenceGameName == pGameName && m_PresenceDummyName == pDummyName)
		return;
	const bool ChangedServer = m_PresenceAddress != pAddress;
	if(ChangedServer)
	{
		ClearServerPeers();
		m_PetAction = -1;
		m_PetActionTick = 0;
		m_PetFinishTick = 0;
	}
	m_PresenceAddress = pAddress;
	m_PresenceName = pName;
	m_PresenceGameName = pGameName;
	m_PresenceDummyName = pDummyName;
	m_NextSocial = 0;
	if(ChangedServer && *pAddress)
	{
		std::erase(m_vRecentServers, m_PresenceAddress);
		m_vRecentServers.insert(m_vRecentServers.begin(), m_PresenceAddress);
		if(m_vRecentServers.size() > 32)
			m_vRecentServers.pop_back();
		m_RecentServersDirty = true;
	}
}

void CReivSync::ViewFriendProfile(const char *pId)
{
	if(m_ViewedFriend == pId)
		return;
	m_ViewedFriend = pId;
	m_NextSocial = 0;
}

void CReivSync::SearchPlayers(const char *pQuery)
{
	if(m_DirectoryQuery == pQuery)
		return;
	m_DirectoryQuery = pQuery;
	m_DirectoryReady = m_DirectoryFailed = m_DirectoryMore = false;
	m_vDirectoryPlayers.clear();
	if(m_pDirectory)
	{
		m_pDirectory->Abort();
		m_pDirectory.reset();
	}
}

size_t CReivSync::CompletedMapCount(size_t LocalCount)
{
	if(m_CachedLocalMapCount != LocalCount)
	{
		m_CombinedMapCount = LocalCount;
		for(const auto &Map : m_ImportedMaps)
			m_CombinedMapCount += !m_pProfile->HasCreditedMap(Map.c_str());
		m_CachedLocalMapCount = LocalCount;
	}
	return m_CombinedMapCount;
}

void CReivSync::TickDirectory(IHttp *pHttp)
{
	if(m_DirectoryQuery.empty() || m_Token.empty() || time_timestamp() >= m_Expires)
		return;
	if(m_pDirectory)
	{
		if(!m_pDirectory->Done())
			return;
		std::unique_ptr<json_value, decltype(&json_value_free)> Root(
			m_pDirectory->State() == EHttpState::DONE && m_pDirectory->StatusCode() == 200 ?
				m_pDirectory->ResultJson() :
				nullptr,
			json_value_free);
		m_pDirectory.reset();
		m_DirectoryFailed = !Root || (*Root)["players"].type != json_array;
		m_DirectoryReady = !m_DirectoryFailed;
		if(!m_DirectoryReady)
			return;
		const auto &Players = (*Root)["players"];
		for(unsigned i = 0; i < Players.u.array.length; ++i)
		{
			const auto &Player = Players[i];
			if(Player["id"].type != json_string || Player["name"].type != json_string)
				continue;
			SSocialPlayer &Entry = m_vDirectoryPlayers.emplace_back();
			Entry.m_Id = static_cast<const char *>(Player["id"]);
			Entry.m_Name = static_cast<const char *>(Player["name"]);
			Entry.m_Relation = "result";
			const auto &Appearance = Player["appearance"];
			if(Appearance["skin"].type == json_string)
				Entry.m_Skin = static_cast<const char *>(Appearance["skin"]);
			Entry.m_CustomSkinColors = Appearance["custom"].type == json_boolean && Appearance["custom"].u.boolean != 0;
			Entry.m_SkinBody = Appearance["body"].type == json_integer ? Appearance["body"].u.integer : 0;
			Entry.m_SkinFeet = Appearance["feet"].type == json_integer ? Appearance["feet"].u.integer : 0;
		}
		const auto &More = (*Root)["more"];
		m_DirectoryMore = More.type == json_boolean && More.u.boolean;
		return;
	}
	if(m_DirectoryReady || m_DirectoryFailed)
		return;
	CJsonStringWriter Json;
	Json.BeginObject();
	String(Json, "search", m_DirectoryQuery.c_str());
	Json.EndObject();
	m_pDirectory = HttpPostJson((m_Origin + "/v1/social/directory").c_str(), Json.GetOutputString().c_str());
	m_pDirectory->Sensitive();
	m_pDirectory->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
	m_pDirectory->Timeout(CTimeout{3000, 8000, 0, 0});
	m_pDirectory->MaxResponseSize(32768);
	pHttp->Run(m_pDirectory);
}

void CReivSync::SocialAction(const char *pAction, const char *pTarget)
{
	if(!m_SocialAction.empty())
		return;
	m_SocialAction = pAction;
	m_SocialTarget = pTarget;
	m_NextSocial = 0;
}

void CReivSync::TickSocialWatch(IHttp *pHttp)
{
	const int64_t Now = time_timestamp();
	if(!m_SocialWatchEnabled || m_Token.empty() || Now >= m_Expires)
	{
		if(m_pSocialWatch)
			m_pSocialWatch->Abort();
		m_pSocialWatch.reset();
		m_SocialRevision.clear();
		return;
	}
	if(m_pSocialWatch)
	{
		if(!m_pSocialWatch->Done())
			return;
		const auto Request = std::move(m_pSocialWatch);
		std::unique_ptr<json_value, decltype(&json_value_free)> Reply(
			Request->State() == EHttpState::DONE ? Request->ResultJson() : nullptr, json_value_free);
		const char *pRevision = Reply && (*Reply)["revision"].type == json_string ? static_cast<const char *>((*Reply)["revision"]) : "";
		const std::string Revision(pRevision);
		if(Revision.size() == 32 && Revision.find_first_not_of("0123456789abcdef") == std::string::npos)
		{
			if(m_SocialRevision != Revision)
				m_NextSocial = 0;
			m_SocialRevision = Revision;
		}
		else
			m_NextSocialWatch = Now + 5;
	}
	if(Now >= m_NextSocialWatch)
	{
		m_pSocialWatch = HttpGet((m_Origin + "/v1/social/watch?since=" + m_SocialRevision).c_str());
		m_pSocialWatch->Sensitive();
		m_pSocialWatch->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
		m_pSocialWatch->MaxResponseSize(1024);
		m_pSocialWatch->Timeout(CTimeout{3000, 17000, 0, 0});
		pHttp->Run(m_pSocialWatch);
	}
}

void CReivSync::PumpDiscordBrowser(IClient *pClient)
{
	const std::string Url = TakeDiscordUrl();
	if(!Url.empty() && !pClient->ViewLink(Url.c_str()))
	{
		CloseSteamFlow();
		DiscordBrowserFailed();
	}
}

void CReivSync::TickCrashReports(IHttp *pHttp)
{
	const auto Now = time_timestamp();
	if(!m_pStorage || m_Origin.empty() || m_Token.empty() || Now >= m_Expires)
		return;
	if(m_pCrashReport)
	{
		if(!m_pCrashReport->Done())
			return;
		const int Code = m_pCrashReport->State() == EHttpState::DONE ? m_pCrashReport->StatusCode() : 0;
		if(Code == 200)
			Write(m_pStorage, m_CrashReportMarker, "1", 1);
		m_pCrashReport.reset();
		m_NextCrashScan = Now + (Code == 200 ? 3 : Code == 429 ? 3600 :
									 60);
		return;
	}
	if(Now < m_NextCrashScan)
		return;
	m_NextCrashScan = Now + 3600;
	struct SCandidate
	{
		std::string m_Name;
		int64_t m_Modified;
	};
	std::vector<SCandidate> vFiles;
	m_pStorage->ListDirectoryInfo(IStorage::TYPE_SAVE, "dumps", [](const CFsFileInfo *pInfo, int Directory, int, void *pUser) {
		const char *pName = pInfo->m_pName;
		if(!Directory && str_startswith(pName, GAME_NAME "_") &&
			((str_startswith(pName, GAME_NAME "_assert_log_") && str_endswith(pName, ".txt")) ||
				(str_find(pName, "_crash_log_") && str_endswith(pName, ".RTP"))))
			static_cast<std::vector<SCandidate> *>(pUser)->push_back({pName, pInfo->m_TimeModified});
		return 0; }, &vFiles);
	std::sort(vFiles.begin(), vFiles.end(), [](const SCandidate &Left, const SCandidate &Right) {
		return Left.m_Modified > Right.m_Modified;
	});
	for(const auto &File : vFiles)
	{
		if(File.m_Modified < Now - 30 * 86400)
			break;
		const auto Path = "dumps/" + File.m_Name;
		const auto Marker = Path + ".sent";
		if(m_pStorage->FileExists(Marker.c_str(), IStorage::TYPE_SAVE))
			continue;
		IOHANDLE Input = m_pStorage->OpenFile(Path.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE);
		if(!Input)
			continue;
		const long Size = io_length(Input);
		std::string Data;
		if(Size > 0 && Size <= 256 * 1024)
		{
			Data.resize(Size);
			if(io_read(Input, Data.data(), Data.size()) != Data.size())
				Data.clear();
		}
		io_close(Input);
		const bool Exception = Data.size() == 12 && Data.compare(0, 8, "RISECR1\n") == 0;
		std::string Source;
		int Line = 0;
		char aExceptionCode[9]{};
		if(Exception)
		{
			const auto *pCode = reinterpret_cast<const unsigned char *>(Data.data() + 8);
			str_format(aExceptionCode, sizeof(aExceptionCode), "%02x%02x%02x%02x", pCode[0], pCode[1], pCode[2], pCode[3]);
		}
		else
		{
			if(!str_endswith(File.m_Name.c_str(), ".txt"))
				continue;
			const size_t Entry = Data.rfind(" E assert: ");
			if(Entry == std::string::npos)
				continue;
			const size_t Separator = Data.find("): ", Entry + 11);
			if(Separator == std::string::npos)
				continue;
			const size_t LineStart = Data.rfind('(', Separator);
			if(LineStart == std::string::npos || LineStart < Entry + 11)
				continue;
			const auto Number = std::from_chars(Data.data() + LineStart + 1, Data.data() + Separator, Line);
			if(Number.ec != std::errc{} || Number.ptr != Data.data() + Separator || Line < 1 || Line > 100000)
				continue;
			Source = Data.substr(Entry + 11, LineStart - Entry - 11);
			std::replace(Source.begin(), Source.end(), '\\', '/');
			const auto Root = Source.rfind("/src/");
			if(Root != std::string::npos)
				Source.erase(0, Root + 1);
			if(Source.rfind("src/", 0) != 0 || Source.size() > 160 || Source.find("..") != std::string::npos ||
				Source.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_/.-") != std::string::npos)
				continue;
		}
		char aId[SHA256_MAXSTRSIZE];
		const auto Identity = File.m_Name + "|" + std::to_string(File.m_Modified);
		sha256_str(sha256(Identity.data(), Identity.size()), aId, sizeof(aId));
		CJsonStringWriter Json;
		Json.BeginObject();
		String(Json, "report_id", aId);
		String(Json, "category", Exception ? "exception" : "assertion");
		if(Exception)
			String(Json, "exception_code", aExceptionCode);
		else
		{
			String(Json, "source", Source.c_str());
			Int(Json, "line", Line);
		}
		Json.EndObject();
		auto pRequest = HttpPostJson((m_Origin + "/v1/crash-reports").c_str(), Json.GetOutputString().c_str());
		pRequest->FailOnErrorStatus(false);
		pRequest->Sensitive();
		pRequest->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
		pRequest->MaxResponseSize(4096);
		pRequest->Timeout(CTimeout{5000, 10000, 0, 0});
		m_CrashReportMarker = Marker;
		m_pCrashReport = std::move(pRequest);
		pHttp->Run(m_pCrashReport);
		break;
	}
}

void CReivSync::CloseSteamFlow()
{
	if(m_SteamPeer)
		net_tcp_close(std::exchange(m_SteamPeer, nullptr));
	if(m_SteamSocket)
		net_tcp_close(std::exchange(m_SteamSocket, nullptr));
	m_SteamState.clear();
	m_SteamChallenge.clear();
	m_SteamIncoming.clear();
}

void CReivSync::TickSteam(IHttp *pHttp)
{
	const int64_t Now = time_timestamp();
	if(m_SteamSocket && Now >= m_SteamDeadline)
	{
		CloseSteamFlow();
		m_Status = "Steam sign-in expired";
	}
	if(m_SteamLoginRequested && !m_SteamSocket && !m_Token.empty() && Now < m_Expires)
	{
		m_SteamLoginRequested = false;
		if(g_Config.m_ClReivIdentity || m_DiscordAwaiting)
			return;
		NETADDR Address{};
		net_addr_from_str(&Address, "127.0.0.1");
		for(int Attempt = 0; Attempt < 8 && !m_SteamSocket; ++Attempt)
		{
			uint16_t Random;
			secure_random_fill(&Random, sizeof(Random));
			Address.port = 49152 + Random % 16384;
			m_SteamSocket = net_tcp_create(Address);
		}
		if(!m_SteamSocket || net_set_non_blocking(m_SteamSocket) != 0 || net_tcp_listen(m_SteamSocket, 4) != 0)
		{
			CloseSteamFlow();
			m_Status = "Could not open the Steam sign-in listener";
			return;
		}
		m_SteamDeadline = Now + 300;
		const std::string Body = "{\"port\":" + std::to_string(Address.port) +
					 (m_SteamLinkFlow ? ",\"link\":true}" : "}");
		Ask(pHttp, ERequest::STEAM_START, "/v1/auth/steam/start", &Body);
		return;
	}
	if(!m_SteamSocket || m_SteamState.empty() || m_Token.empty() || Now >= m_Expires)
		return;
	if(m_SteamPeer && Now >= m_SteamPeerDeadline)
	{
		net_tcp_close(std::exchange(m_SteamPeer, nullptr));
		m_SteamIncoming.clear();
	}
	if(!m_SteamPeer)
	{
		NETADDR Peer{};
		if(net_tcp_accept(m_SteamSocket, &m_SteamPeer, &Peer) < 0 || !m_SteamPeer)
			return;
		if(net_set_non_blocking(m_SteamPeer) != 0)
		{
			net_tcp_close(std::exchange(m_SteamPeer, nullptr));
			return;
		}
		m_SteamPeerDeadline = Now + 5;
	}
	char aChunk[2048];
	const int Read = net_tcp_recv(m_SteamPeer, aChunk, sizeof(aChunk));
	if(Read < 0 && net_would_block())
		return;
	if(Read > 0)
		m_SteamIncoming.append(aChunk, Read);
	const size_t LineEnd = m_SteamIncoming.find("\r\n");
	if(Read > 0 && m_SteamIncoming.size() <= 8192 && m_SteamIncoming.find("\r\n\r\n") == std::string::npos)
		return;

	std::string Code;
	bool StateMatches = false;
	if(m_SteamIncoming.size() <= 8192 && LineEnd != std::string::npos)
	{
		std::string_view Line(m_SteamIncoming.data(), LineEnd);
		constexpr std::string_view Prefix = "GET /reiv-steam?";
		if(Line.starts_with(Prefix))
		{
			Line.remove_prefix(Prefix.size());
			Line = Line.substr(0, Line.find(' '));
			while(!Line.empty())
			{
				const auto End = Line.find('&');
				const auto Item = Line.substr(0, End);
				if(Item.starts_with("state="))
					StateMatches = Item.substr(6) == m_SteamState;
				else if(Item.starts_with("code="))
					Code = Item.substr(5);
				if(End == std::string_view::npos)
					break;
				Line.remove_prefix(End + 1);
			}
		}
	}
	const bool Valid = StateMatches && !Code.empty() && Code.size() <= 2048;
	const char *pResponse = Valid ?
					"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nCache-Control: no-store\r\nConnection: close\r\n\r\nReturn to Reiv to finish signing in." :
					"HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain\r\nCache-Control: no-store\r\nConnection: close\r\n\r\nThis Steam sign-in request could not be matched.";
	net_tcp_send(m_SteamPeer, pResponse, str_length(pResponse));
	net_tcp_close(std::exchange(m_SteamPeer, nullptr));
	m_SteamIncoming.clear();
	if(!StateMatches)
		return;

	const std::string State = m_SteamState;
	const std::string Challenge = m_SteamChallenge;
	CloseSteamFlow();
	char aPublic[129], aSignature[129];
	if(!Valid || !m_pProfile->SignSyncChallenge(m_pStorage, Challenge.c_str(), aPublic, aSignature))
	{
		m_Status = "Steam sign-in canceled or incomplete";
		return;
	}
	CJsonStringWriter Json;
	Json.BeginObject();
	String(Json, "code", Code.c_str());
	String(Json, "state", State.c_str());
	String(Json, "public_key", aPublic);
	String(Json, "signature", aSignature);
	Json.EndObject();
	const auto Body = Json.GetOutputString();
	Ask(pHttp, ERequest::STEAM_FINISH, "/v1/auth/steam/finish", &Body);
}

namespace
{
	using CCloudSettings = std::map<std::string, std::string>;

	bool IsCloudSetting(std::string_view Name, int Flags)
	{
		if((Flags & (CFGFLAG_SAVE | CFGFLAG_CLIENT)) != (CFGFLAG_SAVE | CFGFLAG_CLIENT) || (Flags & CFGFLAG_SERVER))
			return false;
		if(Name.starts_with("cl_bind_wheel_"))
			return false;
		for(const std::string_view Fragment : {"password", "token", "secret", "rcon", "auth", "_url", "ghost", "fifo"})
			if(Name.find(Fragment) != std::string_view::npos)
				return false;
		for(const std::string_view Local : {"player_name", "dummy_name", "steam_name", "bindaddr", "logfile", "gfx_gpu_name",
			    "cl_run_on_join", "cl_reiv_war_import", "cl_reiv_identity", "cl_reiv_account_choice", "cl_reiv_server_address",
			    "cl_reiv_server_name", "cl_reiv_server_map", "ui_server_address", "br_filter_serveraddress"})
			if(Name == Local)
				return false;
		return true;
	}

	template<typename T, typename TMin, typename TMax>
	void CloudSetting(CCloudSettings &Settings, const CCloudSettings *pApply, const char *pName, int Flags, T &Value, TMin Min, TMax Max)
	{
		if(!IsCloudSetting(pName, Flags))
			return;
		if(pApply)
		{
			const auto It = pApply->find(pName);
			if(It != pApply->end())
			{
				T Parsed{};
				const auto &Text = It->second;
				const auto Result = std::from_chars(Text.data(), Text.data() + Text.size(), Parsed);
				if(Result.ec == std::errc() && Result.ptr == Text.data() + Text.size())
				{
					Parsed = std::max(Parsed, static_cast<T>(Min));
					if(Max != 0)
						Parsed = std::min(Parsed, static_cast<T>(Max));
					Value = Parsed;
				}
			}
		}
		Settings.emplace(pName, std::to_string(Value));
	}

	template<size_t N>
	void CloudSetting(CCloudSettings &Settings, const CCloudSettings *pApply, const char *pName, int Flags, char (&aValue)[N])
	{
		if(!IsCloudSetting(pName, Flags))
			return;
		if(pApply)
		{
			const auto It = pApply->find(pName);
			if(It != pApply->end() && It->second.size() < N && str_utf8_check(It->second.c_str()))
				str_copy(aValue, It->second.c_str());
		}
		Settings.emplace(pName, aValue);
	}

	CCloudSettings CurrentCloudSettings(const CCloudSettings *pApply = nullptr)
	{
		CCloudSettings Settings;
#define MACRO_CONFIG_INT(Name, ScriptName, Def, Min, Max, Flags, Desc) CloudSetting(Settings, pApply, #ScriptName, Flags, g_Config.m_##Name, Min, Max);
#define MACRO_CONFIG_COL(Name, ScriptName, Def, Flags, Desc) CloudSetting(Settings, pApply, #ScriptName, Flags, g_Config.m_##Name, 0, 0);
#define MACRO_CONFIG_STR(Name, ScriptName, Len, Def, Flags, Desc) CloudSetting(Settings, pApply, #ScriptName, Flags, g_Config.m_##Name);
#include <engine/shared/config_variables.h>
#undef MACRO_CONFIG_INT
#undef MACRO_CONFIG_COL
#undef MACRO_CONFIG_STR
		return Settings;
	}

	CCloudSettings ReadCloudSettings(const json_value &Json)
	{
		CCloudSettings Settings;
		if(Json.type == json_object)
			for(unsigned Index = 0; Index < Json.u.object.length; ++Index)
			{
				const auto &Entry = Json.u.object.values[Index];
				if(Entry.value->type == json_string && Entry.value->u.string.length <= 4096 &&
					static_cast<unsigned>(str_length(Entry.value->u.string.ptr)) == Entry.value->u.string.length &&
					std::string_view(Entry.value->u.string.ptr).find_first_of("\r\n") == std::string_view::npos)
					Settings.emplace(Entry.name, Entry.value->u.string.ptr);
			}
		return Settings;
	}

	std::string WriteCloudSettings(const CCloudSettings &Settings)
	{
		CJsonStringWriter Json;
		Json.BeginObject();
		for(const auto &[Key, Value] : Settings)
			String(Json, Key.c_str(), Value.c_str());
		Json.EndObject();
		return Json.GetOutputString();
	}
}

void CReivSync::TickSettings(IHttp *pHttp, bool Flush)
{
	const int64_t Now = time_timestamp();
	if(!m_pStorage || m_StorageError || !g_Config.m_ClReivAccountChoice || m_Token.empty() || Now >= m_Expires || !m_State.m_aPublicId[0])
		return;
	const std::string Path = m_File + ".settings-" + m_State.m_aPublicId;
	if(Path != m_SettingsPath)
	{
		if(m_pSettingsRequest)
			m_pSettingsRequest->Abort();
		m_pSettingsRequest.reset();
		const bool FirstAccount = m_SettingsPath.empty();
		m_SettingsPath = Path;
		m_SettingsBaseline.clear();
		m_SettingsLoaded = false;
		m_NextSettingsCheck = m_NextSettingsPull = 0;
		if(IOHANDLE File = FirstAccount ? m_pStorage->OpenFile(Path.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE) : nullptr)
		{
			const auto Size = io_length(File);
			if(Size > 0 && Size <= 256 * 1024)
			{
				std::string Buffer(Size, '\0');
				if(io_read(File, Buffer.data(), Size) == Size)
				{
					std::unique_ptr<json_value, decltype(&json_value_free)> Root(json_parse(Buffer.data(), Buffer.size()), json_value_free);
					if(Root && Root->type == json_object)
					{
						m_SettingsBaseline = ReadCloudSettings(*Root);
						m_SettingsLoaded = true;
					}
				}
			}
			io_close(File);
		}
	}
	if(m_pSettingsRequest)
	{
		if(!m_pSettingsRequest->Done())
			return;
		auto Request = std::move(m_pSettingsRequest);
		if(Request->State() != EHttpState::DONE || Request->StatusCode() != 200)
		{
			m_NextSettingsCheck = Now + 5;
			return;
		}
		std::unique_ptr<json_value, decltype(&json_value_free)> Root(Request->ResultJson(), json_value_free);
		if(!Root || Root->type != json_object)
			return;
		const auto Current = CurrentCloudSettings();
		auto Remote = ReadCloudSettings(*Root);
		CCloudSettings Apply;
		for(const auto &[Key, Value] : Remote)
		{
			const auto Local = Current.find(Key);
			const auto Sent = m_SettingsSent.find(Key);
			if(Local != Current.end() && Sent != m_SettingsSent.end() && Local->second == Sent->second)
				Apply.emplace(Key, Value);
		}
		if(!Flush)
			CurrentCloudSettings(&Apply);
		else
			for(const auto &[Key, Value] : Apply)
				Remote[Key] = Current.at(Key); // Local config was already saved during shutdown.
		m_SettingsBaseline = std::move(Remote);
		m_SettingsLoaded = true;
		const std::string Saved = WriteCloudSettings(m_SettingsBaseline);
		Write(m_pStorage, Path, Saved.data(), Saved.size());
		m_NextSettingsPull = Now + 30;
	}
	if(!Flush && Now < m_NextSettingsCheck)
		return;
	m_NextSettingsCheck = Now + 1;
	auto Current = CurrentCloudSettings();
	CCloudSettings Changes;
	if(m_SettingsLoaded)
		for(const auto &[Key, Value] : Current)
		{
			const auto Original = m_SettingsBaseline.find(Key);
			if(Original == m_SettingsBaseline.end() || Original->second != Value)
				Changes.emplace(Key, Value);
		}
	if(Changes.empty() && m_SettingsLoaded && Now < m_NextSettingsPull)
		return;
	m_SettingsSent = std::move(Current);
	const std::string Body = WriteCloudSettings(Changes);
	auto Request = HttpPostJson((m_Origin + "/v1/profile/settings").c_str(), Body.c_str());
	Request->Sensitive();
	Request->FailOnErrorStatus(false);
	Request->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
	Request->MaxResponseSize(256 * 1024);
	Request->Timeout(CTimeout{2000, 5000, 0, 0});
	m_pSettingsRequest = std::move(Request);
	pHttp->Run(m_pSettingsRequest);
}

void CReivSync::Tick(IHttp *pHttp, const char *pNickname)
{
	TickSettings(pHttp);
	TickCrashReports(pHttp);
	TickSocialWatch(pHttp);
	TickDirectory(pHttp);
	if(m_LastSocial && time_timestamp() - m_LastSocial > 45)
	{
		for(auto &Player : m_vSocialPlayers)
		{
			Player.m_Online = false;
			Player.m_Address.clear();
			Player.m_Server.clear();
		}
		ClearServerPeers();
		m_VerifiedFriendIndex.clear();
		m_LastSocial = 0;
	}
	if(!m_pStorage || m_StorageError)
		return;
	// Keep routine disk flushes off the frame thread. Explicit commits serialize with this write.
	if(m_QueueCheckpoint.valid() && m_QueueCheckpoint.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
		m_Dirty |= !m_QueueCheckpoint.get();
	const auto Monotonic = time_get();
	if(m_Dirty && !m_QueueCheckpoint.valid() && Monotonic >= m_NextQueueCheckpoint)
	{
		m_NextQueueCheckpoint = Monotonic + 5 * time_freq();
#if defined(CONF_FAMILY_WINDOWS)
		try
		{
			m_QueueCheckpoint = std::async(std::launch::async, [pStorage = m_pStorage, Path = m_File + ".queue", State = m_State, Queue = m_vQueue] {
				return Write(pStorage, Path, &State, sizeof(State), Queue.data(), Queue.size() * sizeof(SEvent));
			});
			m_Dirty = false;
		}
		catch(const std::system_error &)
		{
			m_Status = "Could not start Reiv statistics checkpoint";
		}
#else
		m_QueueCheckpoint = std::async(std::launch::async, [pStorage = m_pStorage, Path = m_File + ".queue", State = m_State, Queue = m_vQueue] {
			return Write(pStorage, Path, &State, sizeof(State), Queue.data(), Queue.size() * sizeof(SEvent));
		});
		m_Dirty = false;
#endif
	}

	m_Nickname = pNickname;
	if(m_RecentServersDirty)
	{
		std::string Recent;
		for(const auto &Address : m_vRecentServers)
			Recent += Address + "\n";
		m_RecentServersDirty = !Write(m_pStorage, "rise-recent-servers.txt", Recent.data(), Recent.size());
	}
	if(m_pRequest)
	{
		if(m_pRequest->Done())
			Handle(pHttp);
		return;
	}
	TickSteam(pHttp);
	if(m_pRequest)
		return;
	const int64_t Now = time_timestamp();
	if(!m_Token.empty() && Now < m_Expires && !m_Linking && Now >= m_NextSocial && Now >= m_RetryAt && !m_Blocked &&
		!m_DiscordLoginRequested && !m_DiscordLinkRequested && !m_DiscordAwaiting)
	{
		m_NextSocial = Now + (g_Config.m_ClReivMenus ? 5 : 3);
		CJsonStringWriter Json;
		Json.BeginObject();
		String(Json, "address", m_PresenceAddress.c_str());
		String(Json, "game_name", m_PresenceGameName.empty() ? pNickname : m_PresenceGameName.c_str());
		String(Json, "dummy_name", m_PresenceDummyName.c_str());
		if(m_PendingBio)
			String(Json, "profile_bio", m_PendingBio->c_str());
		if(m_PendingBadgeLayout)
			String(Json, "badge_layout", m_PendingBadgeLayout->c_str());
		if(m_PendingPetName)
		{
			Json.WriteAttribute("pet");
			Json.BeginObject();
			String(Json, "name", m_PendingPetName->c_str());
			String(Json, "skin", g_Config.m_ClReivPetSkin[0] ? g_Config.m_ClReivPetSkin : "twinbop");
			Json.WriteAttribute("custom_colors");
			Json.WriteBoolValue(g_Config.m_ClReivPetCustomColor != 0);
			Json.WriteAttribute("visible");
			Json.WriteBoolValue(g_Config.m_ClReivPetShow != 0);
			Int(Json, "body", g_Config.m_ClReivPetBodyColor & 0xffffff);
			Int(Json, "feet", g_Config.m_ClReivPetFeetColor & 0xffffff);
			Json.EndObject();
		}
		Json.WriteAttribute("game_connection_lost");
		Json.WriteBoolValue(m_GameConnectionLost);
		Json.WriteAttribute("pet_active");
		Json.WriteBoolValue(m_PetActive);
		if(g_Config.m_ClReivPetShow && Now >= m_NextPetProgress)
		{
			Json.WriteAttribute("pet_progress");
			Json.WriteBoolValue(true);
			m_NextPetProgress = Now + 60;
		}
		String(Json, "skin", g_Config.m_ClPlayerSkin);
		if(!m_PresenceAddress.empty() && g_Config.m_ClReivPetShow)
		{
			Json.WriteAttribute("pet_session");
			Json.BeginObject();
			String(Json, "skin", g_Config.m_ClReivPetSkin[0] ? g_Config.m_ClReivPetSkin : "twinbop");
			Json.WriteAttribute("visible");
			Json.WriteBoolValue(true);
			Json.WriteAttribute("custom_colors");
			Json.WriteBoolValue(g_Config.m_ClReivPetCustomColor != 0);
			Int(Json, "body", g_Config.m_ClReivPetBodyColor & 0xffffff);
			Int(Json, "feet", g_Config.m_ClReivPetFeetColor & 0xffffff);
			Int(Json, "size", std::clamp(g_Config.m_ClReivPetSize, 10, 200));
			Int(Json, "alpha", g_Config.m_ClReivPetAlpha);
			Int(Json, "distance", g_Config.m_ClReivPetDistance);
			Int(Json, "action", m_PetAction);
			Int(Json, "tick", m_PetActionTick);
			Int(Json, "finish_tick", m_PetFinishTick);
			Json.EndObject();
		}
		String(Json, "clan", g_Config.m_PlayerClan);
		Json.WriteAttribute("skin_custom");
		Json.WriteBoolValue(g_Config.m_ClPlayerUseCustomColor != 0);
		Int(Json, "skin_body", g_Config.m_ClPlayerColorBody & 0xffffff);
		Int(Json, "skin_feet", g_Config.m_ClPlayerColorFeet & 0xffffff);
		String(Json, "server", m_PresenceName.c_str());
		String(Json, "view_profile", m_ViewedFriend.c_str());
		m_SocialActionInFlight = !m_SocialAction.empty();
		String(Json, "action", m_SocialAction.c_str());
		String(Json, "target", m_SocialTarget.c_str());
		Json.EndObject();
		const auto Body = Json.GetOutputString();
		Ask(pHttp, ERequest::SOCIAL, "/v1/social", &Body);
	}
	if(m_pRequest)
		return;
	if(m_Blocked || Now < m_RetryAt)
		return;
	if(!m_Token.empty() && Now < m_Expires && !m_Linking && m_DiscordLoginRequested && !g_Config.m_ClReivIdentity)
	{
		m_DiscordLoginRequested = false;
		m_Status = "Opening browser...";
		m_DiscordLoginFlow = true;
		const std::string Body = "{}";
		Ask(pHttp, ERequest::DISCORD_LOGIN, "/v1/auth/discord/login", &Body);
		return;
	}
	if(!m_Token.empty() && Now < m_Expires && !m_Linking && m_DiscordLinkRequested)
	{
		m_DiscordLinkRequested = false;
		m_DiscordLoginFlow = false;
		const std::string Body = "{}";
		Ask(pHttp, ERequest::DISCORD_LINK, "/v1/auth/discord/link", &Body);
		return;
	}
	if(m_DiscordAwaiting && Now >= m_DiscordDeadline)
	{
		m_DiscordAwaiting = false;
		m_Status = "Discord authorization expired";
	}
	if(m_DiscordAwaiting && Now >= m_DiscordPollAt && !m_Token.empty() && Now < m_Expires)
	{
		Ask(pHttp, ERequest::DISCORD_STATUS, "/v1/auth/discord/link-status");
		return;
	}
	if(m_SteamPlaytimeRequested && m_SteamLinked && !ProviderFlowBusy() && !m_Token.empty() && Now < m_Expires && !m_Linking)
	{
		m_SteamPlaytimeRequested = false;
		const std::string Body = "{}";
		Ask(pHttp, ERequest::STEAM_PLAYTIME, "/v1/auth/steam/playtime", &Body);
		return;
	}
	if(m_Token.empty() || Now >= m_Expires || m_Linking)
	{
		if(m_Token.empty() || Now >= m_Expires)
		{
			m_Token.clear();
			m_Linking = false;
		}
		if(m_BuildId.empty() || m_Version.empty())
		{
			m_Status = "Reiv build metadata is missing";
			return;
		}
		CJsonStringWriter Json;
		Json.BeginObject();
		String(Json, "build_id", m_BuildId.c_str());
		if(!m_BuildSha256.empty())
			String(Json, "sha256", m_BuildSha256.c_str());
		String(Json, "version", m_Version.c_str());
		String(Json, "purpose", "login");
		Json.EndObject();
		const auto Body = Json.GetOutputString();
		Ask(pHttp, ERequest::CHALLENGE, "/v1/auth/challenge", &Body);
	}
	else if(Now >= m_NextStatsAttempt && (m_Force || m_State.m_BatchCount ||
						     Now - m_State.m_LastSync >= (m_PresenceAddress.empty() && m_vQueue.empty() ? 300 : 60)))
	{
		if(m_NicknameUpdate && !m_Nickname.empty() && m_Nickname != m_ServerNickname)
		{
			CJsonStringWriter Json;
			Json.BeginObject();
			String(Json, "nickname", m_Nickname.c_str());
			Json.EndObject();
			const auto Body = Json.GetOutputString();
			Ask(pHttp, ERequest::NICKNAME, "/v1/profile/nickname", &Body);
		}
		else
			SendBatch(pHttp);
	}
	else if(Now >= m_NextProfileRefresh)
		Ask(pHttp, ERequest::PROFILE, "/v1/profile");
}

bool CReivSync::ScheduleLifecycleSync()
{
	if(!m_pStorage || m_StorageError)
		return false;
	const auto Path = m_File + ".lifecycle";
	if(IOHANDLE File = m_pStorage->OpenFile(Path.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE))
	{
		if(io_read(File, &m_LifecycleThrottle, sizeof(m_LifecycleThrottle)) != sizeof(m_LifecycleThrottle))
			m_LifecycleThrottle = {};
		io_close(File);
	}
	const int64_t Now = time_timestamp();
	auto &Throttle = m_LifecycleThrottle;
	if(Throttle.m_BlockedUntil > Now + 5 * 60 ||
		std::any_of(Throttle.m_aTriggers.begin(), Throttle.m_aTriggers.end(), [Now](int64_t Value) { return Value > Now; }))
		Throttle = {};
	if(Now < Throttle.m_BlockedUntil)
		return false;
	for(size_t Index = 0; Index + 1 < Throttle.m_aTriggers.size(); ++Index)
		Throttle.m_aTriggers[Index] = Throttle.m_aTriggers[Index + 1];
	Throttle.m_aTriggers.back() = Now;
	if(Throttle.m_aTriggers.front() >= Now - 30)
	{
		Throttle.m_BlockedUntil = Now + 5 * 60;
		Throttle.m_aTriggers.fill(0);
	}
	return Write(m_pStorage, Path, &Throttle, sizeof(Throttle));
}

void CReivSync::SendOffline(IHttp *pHttp)
{
	if(!m_SocialWatchEnabled || m_Token.empty() || time_timestamp() >= m_Expires)
		return;
	auto Request = HttpPostJson((m_Origin + "/v1/social/offline").c_str(), "{}");
	Request->Sensitive();
	Request->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
	Request->Timeout(CTimeout{350, 500, 0, 0});
	std::shared_ptr<IHttpRequest> pOffline = std::move(Request);
	pHttp->Run(pOffline);
	const auto Deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
	while(!pOffline->Done() && std::chrono::steady_clock::now() < Deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	if(!pOffline->Done())
		pOffline->Abort();
}

void CReivSync::FlushOnExit(IHttp *pHttp)
{
	if(m_pSocialWatch)
		m_pSocialWatch->Abort();
	if(!m_pStorage || m_StorageError)
		return;
	TickSettings(pHttp, true);
	const auto SettingsDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
	while(m_pSettingsRequest && std::chrono::steady_clock::now() < SettingsDeadline)
	{
		if(m_pSettingsRequest->Done())
			TickSettings(pHttp, true);
		else
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	Seal();
	if(!Save() || !ScheduleLifecycleSync() || m_vQueue.empty())
	{
		SendOffline(pHttp);
		return;
	}

	// Keep a failed or unfinished batch in the durable queue for the next run.
	const auto Deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1200);
	while(!m_vQueue.empty() && std::chrono::steady_clock::now() < Deadline &&
		!m_Blocked && !m_Token.empty() && time_timestamp() < m_Expires && time_timestamp() >= m_RetryAt)
	{
		if(!m_pRequest)
			SendBatch(pHttp);
		else if(m_pRequest->Done())
			Handle(pHttp);
		else
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	Save();
	SendOffline(pHttp);
}

void CReivSync::Shutdown()
{
	if(m_pSettingsRequest)
		m_pSettingsRequest->Abort();
	m_pSettingsRequest.reset();
	if(m_pCrashReport)
		m_pCrashReport->Abort();
	if(m_pDirectory)
		m_pDirectory->Abort();
	if(m_pSocialWatch)
		m_pSocialWatch->Abort();
	if(m_pRequest)
		m_pRequest->Abort();
	Seal();
	Save();
	std::fill(m_Password.begin(), m_Password.end(), '\0');
}

const char *CReivSync::CloudGhostAccount() const
{
	return !m_Origin.empty() && !m_Token.empty() && m_Expires > time_timestamp() ? m_State.m_aPublicId : "";
}

std::shared_ptr<IHttpRequest> CReivSync::GhostRequest(const std::string &Path, const unsigned char *pData, size_t Size) const
{
	if(!CloudGhostAccount()[0])
		return nullptr;
	const std::string Url = m_Origin + "/v1/ghosts" + Path;
	std::shared_ptr<IHttpRequest> pRequest = pData ? HttpPost(Url.c_str(), pData, Size) : HttpGet(Url.c_str());
	pRequest->Sensitive();
	pRequest->FailOnErrorStatus(false);
	pRequest->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
	pRequest->Timeout(CTimeout{4000, 15000, 500, 5});
	pRequest->MaxResponseSize(2 * 1024 * 1024);
	return pRequest;
}

std::shared_ptr<IHttpRequest> CReivSync::MessengerRequest(const std::string &Path, const std::string *pBody) const
{
	if(!CloudGhostAccount()[0])
		return nullptr;
	const std::string Url = m_Origin + "/v1/messenger" + Path;
	std::shared_ptr<IHttpRequest> pRequest = pBody ? HttpPostJson(Url.c_str(), pBody->c_str()) : HttpGet(Url.c_str());
	pRequest->Sensitive();
	pRequest->FailOnErrorStatus(false);
	pRequest->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
	pRequest->Timeout(CTimeout{4000, 15000, 500, 5});
	pRequest->MaxResponseSize(512 * 1024);
	return pRequest;
}

std::shared_ptr<IHttpRequest> CReivSync::GameChatRequest(const std::string &Path, const std::string *pBody) const
{
	if(!CloudGhostAccount()[0])
		return nullptr;
	const std::string Url = m_Origin + "/v1/game-chat" + Path;
	std::shared_ptr<IHttpRequest> pRequest = pBody ? HttpPostJson(Url.c_str(), pBody->c_str()) : HttpGet(Url.c_str());
	pRequest->Sensitive();
	pRequest->FailOnErrorStatus(false);
	pRequest->HeaderString("Authorization", ("Bearer " + m_Token).c_str());
	pRequest->Timeout(CTimeout{1500, 5000, 250, 3});
	pRequest->MaxResponseSize(16384);
	return pRequest;
}

const char *CReivSync::FriendDisplayName(const char *pId, const char *pName)
{
	if(!m_pStorage || str_length(pId) != 8 || std::string_view(pId).find_first_not_of("0123456789") != std::string_view::npos)
		return pName;
	auto [It, Inserted] = m_FriendNicknames.try_emplace(std::string(m_State.m_aPublicId) + ":" + pId);
	if(Inserted)
	{
		const std::string Path = m_File + ".nickname-" + m_State.m_aPublicId + "-" + pId;
		if(auto File = m_pStorage->OpenFile(Path.c_str(), IOFLAG_READ, IStorage::TYPE_SAVE))
		{
			char aName[65]{};
			io_read(File, aName, sizeof(aName) - 1);
			io_close(File);
			if(str_utf8_check(aName))
				It->second = aName;
		}
	}
	return It->second.empty() ? pName : It->second.c_str();
}

bool CReivSync::SetFriendNickname(const char *pId, const char *pNickname)
{
	if(!m_pStorage || str_length(pId) != 8 || std::string_view(pId).find_first_not_of("0123456789") != std::string_view::npos)
		return false;
	const char *pName = str_utf8_skip_whitespaces(pNickname);
	if(str_length(pName) > 64 || !str_utf8_check(pName))
		return false;
	const std::string Path = m_File + ".nickname-" + m_State.m_aPublicId + "-" + pId;
	if(!Write(m_pStorage, Path, pName, str_length(pName)))
		return false;
	m_FriendNicknames[std::string(m_State.m_aPublicId) + ":" + pId] = pName;
	return true;
}

std::string CReivSync::TakeFriendRequestNotice()
{
	if(m_vFriendRequestNotices.empty())
		return {};
	std::string Name = std::move(m_vFriendRequestNotices.front());
	m_vFriendRequestNotices.erase(m_vFriendRequestNotices.begin());
	return Name;
}

int CReivSync::IncomingFriendRequestCount() const
{
	int Count = 0;
	for(const auto &Player : m_vSocialPlayers)
		if(Player.m_Relation == "incoming")
			++Count;
	return Count;
}
