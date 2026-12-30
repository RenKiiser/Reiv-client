// Локальная статистика, история игры и хранение профиля.

#include "local_profile.h"

#include <base/fs.h>
#include <base/str.h>
#include <base/time.h>

#include <engine/shared/config.h>
#include <engine/storage.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <ctime>
#include <memory>
#include <string_view>
#include <vector>

#if defined(CONF_FAMILY_WINDOWS)
#include <base/io.h>
#include <base/secure.h>

// Windows types must be declared before the crypto headers.
// clang-format off
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
// clang-format on

#include <array>
#include <cstring>

namespace
{
	constexpr char PROFILE_FILE[] = "local-profile.key";
	constexpr char IMPORT_FILE[] = "ddnet-profile-backup.ddp";

	struct SPrivateKey
	{
		std::array<unsigned char, sizeof(BCRYPT_ECCKEY_BLOB) + 96> m_Bytes{};
		~SPrivateKey() { SecureZeroMemory(m_Bytes.data(), m_Bytes.size()); }
	};

	struct SAlgorithm
	{
		BCRYPT_ALG_HANDLE m_Handle = nullptr;
		~SAlgorithm()
		{
			if(m_Handle)
				BCryptCloseAlgorithmProvider(m_Handle, 0);
		}
	};

	struct SKey
	{
		BCRYPT_KEY_HANDLE m_Handle = nullptr;
		~SKey()
		{
			if(m_Handle)
				BCryptDestroyKey(m_Handle);
		}
	};

	template<size_t StatsSize>
	struct SBackup
	{
		std::array<unsigned char, 8> m_Magic{{'D', 'D', 'P', 'R', 'O', 'F', '0', '2'}};
		std::array<unsigned char, 16> m_Salt{};
		std::array<unsigned char, 12> m_Nonce{};
		std::array<unsigned char, sizeof(SPrivateKey::m_Bytes) + StatsSize> m_Ciphertext{};
		std::array<unsigned char, 16> m_Tag{};
	};

	bool ReadFile(IStorage *pStorage, const char *pPath, void *pBuffer, unsigned Capacity, unsigned &Size)
	{
		IOHANDLE File = pStorage->OpenFile(pPath, IOFLAG_READ, IStorage::TYPE_SAVE);
		if(!File)
			return false;
		Size = io_read(File, pBuffer, Capacity);
		char Extra;
		const bool Complete = io_read(File, &Extra, 1) == 0;
		const bool Closed = io_close(File) == 0;
		return Complete && Closed && Size != 0;
	}

	bool WriteFileStaged(IStorage *pStorage, const char *pPath, const char *pTemp, const void *pData, unsigned Size)
	{
		IOHANDLE File = pStorage->OpenFile(pTemp, IOFLAG_WRITE, IStorage::TYPE_SAVE);
		if(!File)
			return false;
		const bool Saved = io_write(File, pData, Size) == Size && io_flush(File) == 0;
		const bool Closed = io_close(File) == 0;
		if(Saved && Closed && pStorage->RenameFile(pTemp, pPath, IStorage::TYPE_SAVE))
			return true;
		pStorage->RemoveFile(pTemp, IStorage::TYPE_SAVE);
		return false;
	}

	bool LoadPrivate(IStorage *pStorage, SPrivateKey &Key)
	{
		std::array<unsigned char, 4096> aSealed{};
		unsigned Size;
		if(!ReadFile(pStorage, PROFILE_FILE, aSealed.data(), aSealed.size(), Size))
			return false;
		DATA_BLOB Input{Size, aSealed.data()}, Output{};
		if(!CryptUnprotectData(&Input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Output))
			return false;
		const bool Valid = Output.cbData == Key.m_Bytes.size();
		if(Valid)
			std::memcpy(Key.m_Bytes.data(), Output.pbData, Output.cbData);
		SecureZeroMemory(Output.pbData, Output.cbData);
		LocalFree(Output.pbData);
		return Valid;
	}

	bool SavePrivate(IStorage *pStorage, SPrivateKey &Key)
	{
		DATA_BLOB Input{static_cast<DWORD>(Key.m_Bytes.size()), Key.m_Bytes.data()}, Output{};
		if(!CryptProtectData(&Input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Output))
			return false;
		const bool Saved = WriteFileStaged(pStorage, PROFILE_FILE, "local-profile.key.tmp", Output.pbData, Output.cbData);
		LocalFree(Output.pbData);
		return Saved;
	}

	bool OpenSignAlgorithm(SAlgorithm &Algorithm)
	{
		return BCryptOpenAlgorithmProvider(&Algorithm.m_Handle, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) >= 0;
	}

	bool Generate(SPrivateKey &Private)
	{
		SAlgorithm Algorithm;
		SKey Key;
		ULONG Written = 0;
		return OpenSignAlgorithm(Algorithm) &&
		       BCryptGenerateKeyPair(Algorithm.m_Handle, &Key.m_Handle, 256, 0) >= 0 &&
		       BCryptFinalizeKeyPair(Key.m_Handle, 0) >= 0 &&
		       BCryptExportKey(Key.m_Handle, nullptr, BCRYPT_ECCPRIVATE_BLOB, Private.m_Bytes.data(), Private.m_Bytes.size(), &Written, 0) >= 0 &&
		       Written == Private.m_Bytes.size();
	}

	bool Fingerprint(SPrivateKey &Private, char (&aId)[SHA256_MAXSTRSIZE])
	{
		SAlgorithm Algorithm;
		SKey Key;
		if(!OpenSignAlgorithm(Algorithm) ||
			BCryptImportKeyPair(Algorithm.m_Handle, nullptr, BCRYPT_ECCPRIVATE_BLOB, &Key.m_Handle, Private.m_Bytes.data(), Private.m_Bytes.size(), 0) < 0)
			return false;
		std::array<unsigned char, sizeof(BCRYPT_ECCKEY_BLOB) + 64> aPublic{};
		ULONG Written = 0;
		if(BCryptExportKey(Key.m_Handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, aPublic.data(), aPublic.size(), &Written, 0) < 0 || Written != aPublic.size())
			return false;
		// The profile ID is independent of the platform-specific key blob header.
		sha256_str(sha256(aPublic.data() + sizeof(BCRYPT_ECCKEY_BLOB), 64), aId, sizeof(aId));
		return true;
	}

	template<size_t StatsSize>
	bool CryptBackup(SBackup<StatsSize> &Backup, SPrivateKey &Private, void *pStats, const char *pPassword, bool Encrypt)
	{
		const ULONG PasswordSize = static_cast<ULONG>(std::strlen(pPassword));
		if(PasswordSize < 12)
			return false;
		SAlgorithm Pbkdf, Aes;
		if(BCryptOpenAlgorithmProvider(&Pbkdf.m_Handle, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0 ||
			BCryptOpenAlgorithmProvider(&Aes.m_Handle, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0 ||
			BCryptSetProperty(Aes.m_Handle, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t *>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0) < 0)
			return false;
		std::array<unsigned char, 32> aSecret{};
		using FPbkdf2 = NTSTATUS(WINAPI *)(BCRYPT_ALG_HANDLE, PUCHAR, ULONG, PUCHAR, ULONG, ULONGLONG, PUCHAR, ULONG, ULONG);
		const HMODULE Bcrypt = GetModuleHandleW(L"bcrypt.dll");
		const auto pDerive = Bcrypt ? reinterpret_cast<FPbkdf2>(GetProcAddress(Bcrypt, "BCryptDeriveKeyPBKDF2")) : nullptr;
		const bool Derived = pDerive && pDerive(Pbkdf.m_Handle, reinterpret_cast<PUCHAR>(const_cast<char *>(pPassword)), PasswordSize,
							Backup.m_Salt.data(), Backup.m_Salt.size(), 600000, aSecret.data(), aSecret.size(), 0) >= 0;
		SKey Key;
		const bool KeyOk = Derived && BCryptGenerateSymmetricKey(Aes.m_Handle, &Key.m_Handle, nullptr, 0, aSecret.data(), aSecret.size(), 0) >= 0;
		SecureZeroMemory(aSecret.data(), aSecret.size());
		if(!KeyOk)
			return false;
		BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO Auth;
		BCRYPT_INIT_AUTH_MODE_INFO(Auth);
		Auth.pbNonce = Backup.m_Nonce.data();
		Auth.cbNonce = Backup.m_Nonce.size();
		Auth.pbTag = Backup.m_Tag.data();
		Auth.cbTag = Backup.m_Tag.size();
		Auth.pbAuthData = Backup.m_Magic.data();
		Auth.cbAuthData = Backup.m_Magic.size();
		ULONG Written = 0;
		std::vector<unsigned char> aPlain(sizeof(SPrivateKey::m_Bytes) + StatsSize);
		if(Encrypt)
		{
			std::memcpy(aPlain.data(), Private.m_Bytes.data(), Private.m_Bytes.size());
			std::memcpy(aPlain.data() + Private.m_Bytes.size(), pStats, StatsSize);
		}
		const auto Status = Encrypt ?
					    BCryptEncrypt(Key.m_Handle, aPlain.data(), aPlain.size(), &Auth, nullptr, 0, Backup.m_Ciphertext.data(), Backup.m_Ciphertext.size(), &Written, 0) :
					    BCryptDecrypt(Key.m_Handle, Backup.m_Ciphertext.data(), Backup.m_Ciphertext.size(), &Auth, nullptr, 0, aPlain.data(), aPlain.size(), &Written, 0);
		const bool Valid = Status >= 0 && Written == aPlain.size();
		if(Valid && !Encrypt)
		{
			std::memcpy(Private.m_Bytes.data(), aPlain.data(), Private.m_Bytes.size());
			std::memcpy(pStats, aPlain.data() + Private.m_Bytes.size(), StatsSize);
		}
		SecureZeroMemory(aPlain.data(), aPlain.size());
		return Valid;
	}
}
#endif

bool CLocalProfile::SignSyncChallenge(IStorage *pStorage, const char *pNonce, char (&aPublic)[129], char (&aSignature)[129]) const
{
#if defined(CONF_FAMILY_WINDOWS)
	SPrivateKey Private;
	SAlgorithm Algorithm;
	SKey Key;
	if(!LoadPrivate(pStorage, Private) || !OpenSignAlgorithm(Algorithm) ||
		BCryptImportKeyPair(Algorithm.m_Handle, nullptr, BCRYPT_ECCPRIVATE_BLOB, &Key.m_Handle, Private.m_Bytes.data(), Private.m_Bytes.size(), 0) < 0)
		return false;
	std::array<unsigned char, sizeof(BCRYPT_ECCKEY_BLOB) + 64> aBlob{};
	ULONG Written = 0;
	if(BCryptExportKey(Key.m_Handle, nullptr, BCRYPT_ECCPUBLIC_BLOB, aBlob.data(), aBlob.size(), &Written, 0) < 0 || Written != aBlob.size())
		return false;
	auto *pPublic = aBlob.data() + sizeof(BCRYPT_ECCKEY_BLOB);
	char aFingerprint[SHA256_MAXSTRSIZE];
	sha256_str(sha256(pPublic, 64), aFingerprint, sizeof(aFingerprint));
	if(str_comp(aFingerprint, m_aId) != 0)
		return false;
	char aChallenge[64];
	str_format(aChallenge, sizeof(aChallenge), "Rise profile v1\n%s", pNonce);
	auto Hash = sha256(aChallenge, str_length(aChallenge));
	unsigned char aProof[64];
	if(BCryptSignHash(Key.m_Handle, nullptr, Hash.data, sizeof(Hash.data), aProof, sizeof(aProof), &Written, 0) < 0 || Written != sizeof(aProof))
		return false;
	const auto Hex = [](const unsigned char *pData, char (&aOut)[129]) {
		constexpr char DIGITS[] = "0123456789abcdef";
		for(int i = 0; i < 64; ++i)
		{
			aOut[2 * i] = DIGITS[pData[i] >> 4];
			aOut[2 * i + 1] = DIGITS[pData[i] & 15];
		}
		aOut[128] = '\0';
	};
	Hex(pPublic, aPublic);
	Hex(aProof, aSignature);
	return true;
#else
	return false;
#endif
}

bool CLocalProfile::Initialize(IStorage *pStorage)
{
#if defined(CONF_FAMILY_WINDOWS)
	SPrivateKey Key;
	const bool Existing = pStorage->FileExists(PROFILE_FILE, IStorage::TYPE_SAVE);
	if(!(Existing ? LoadPrivate(pStorage, Key) : Generate(Key) && SavePrivate(pStorage, Key)) || !Fingerprint(Key, m_aId))
		return false;
	LoadStats(pStorage);
	if(!m_Stats.m_CreatedAt)
	{
		char aPath[IO_MAX_PATH_LENGTH];
		pStorage->GetCompletePath(IStorage::TYPE_SAVE, PROFILE_FILE, aPath, sizeof(aPath));
		time_t Created = 0, Modified = 0;
		m_Stats.m_CreatedAt = fs_file_time(aPath, &Created, &Modified) == 0 && Created > 0 ? static_cast<int64_t>(Created) : time_timestamp();
		m_Dirty = true;
		SaveStats(pStorage);
	}
	return true;
#else
	return false;
#endif
}

bool CLocalProfile::Export(IStorage *pStorage, const char *pPassword) const
{
#if defined(CONF_FAMILY_WINDOWS)
	if(pStorage->FileExists(IMPORT_FILE, IStorage::TYPE_SAVE))
		return false;
	SPrivateKey Key;
	if(!LoadPrivate(pStorage, Key))
		return false;
	auto pBackup = std::make_unique<SBackup<sizeof(SStats)>>();
	auto pStats = std::make_unique<SStats>(m_Stats);
	auto &Backup = *pBackup;
	secure_random_fill(Backup.m_Salt.data(), Backup.m_Salt.size());
	secure_random_fill(Backup.m_Nonce.data(), Backup.m_Nonce.size());
	return CryptBackup(Backup, Key, pStats.get(), pPassword, true) &&
	       WriteFileStaged(pStorage, IMPORT_FILE, "ddnet-profile-backup.tmp", &Backup, sizeof(Backup));
#else
	return false;
#endif
}

bool CLocalProfile::Import(IStorage *pStorage, const char *pPassword)
{
#if defined(CONF_FAMILY_WINDOWS)
	auto pBackup = std::make_unique<SBackup<sizeof(SStats)>>();
	auto pStats = std::make_unique<SStats>();
	auto &Backup = *pBackup;
	auto &Stats = *pStats;
	const auto Magic = Backup.m_Magic;
	unsigned Size;
	SPrivateKey Key;
	char aId[SHA256_MAXSTRSIZE];
	if(!ReadFile(pStorage, IMPORT_FILE, &Backup, sizeof(Backup), Size) || Backup.m_Magic != Magic)
		return false;
	if(Size == sizeof(Backup))
	{
		if(!CryptBackup(Backup, Key, &Stats, pPassword, false))
			return false;
	}
	else
	{
		const auto ReadLegacy = [&]<size_t LegacySize>() {
			auto pLegacy = std::make_unique<SBackup<LegacySize>>();
			if(Size != sizeof(*pLegacy))
				return false;
			std::memcpy(pLegacy.get(), &Backup, sizeof(*pLegacy));
			return CryptBackup(*pLegacy, Key, &Stats, pPassword, false);
		};
		if(!ReadLegacy.template operator()<offsetof(SStats, m_aHistory)>() &&
			!ReadLegacy.template operator()<offsetof(SStats, m_LastActiveDay)>() &&
			!ReadLegacy.template operator()<offsetof(SStats, m_aFngSpikeKills)>() &&
			!ReadLegacy.template operator()<offsetof(SStats, m_aAdditionalModeSeconds)>() &&
			!ReadLegacy.template operator()<offsetof(SStats, m_CreatedAt)>() &&
			!ReadLegacy.template operator()<offsetof(SStats, m_aAwards)>() &&
			!ReadLegacy.template operator()<offsetof(SStats, m_aMapFinishes)>())
			return false;
	}
	if(!Fingerprint(Key, aId))
		return false;
	// Keep a protected copy of the previous identity before replacing it.
	if(pStorage->FileExists(PROFILE_FILE, IStorage::TYPE_SAVE))
	{
		std::array<unsigned char, 4096> aPrevious{};
		unsigned PreviousSize;
		if(!ReadFile(pStorage, PROFILE_FILE, aPrevious.data(), aPrevious.size(), PreviousSize) ||
			!WriteFileStaged(pStorage, "local-profile.previous", "local-profile.previous.tmp", aPrevious.data(), PreviousSize))
			return false;
	}
	if(!SavePrivate(pStorage, Key))
		return false;
	SaveStats(pStorage);
	m_Sync.Shutdown();
	str_copy(m_aId, aId);
	m_Sync.Init(pStorage, this, g_Config.m_ClReivApiUrl);
	for(auto &Entry : Stats.m_aServers)
		Entry.m_aName[sizeof(Entry.m_aName) - 1] = 0;
	for(auto &aServers : Stats.m_aaModeServers)
		for(auto &Entry : aServers)
			Entry.m_aName[sizeof(Entry.m_aName) - 1] = 0;
	Stats.m_aLastGoresMap[sizeof(Stats.m_aLastGoresMap) - 1] = 0;
	m_Stats = Stats;
	m_MapFinishIndexValid = false;
	if(!m_Stats.m_CreatedAt)
		m_Stats.m_CreatedAt = time_timestamp();
	ResetCombat();
	m_LastTick = 0;
	m_Dirty = true;
	SaveStats(pStorage);
	return true;
#else
	return false;
#endif
}

void CLocalProfile::LoadStats(IStorage *pStorage)
{
	m_Stats = SStats{};
	m_MapFinishIndexValid = false;
	m_Dirty = false;
	m_LastTick = 0;
#if defined(CONF_FAMILY_WINDOWS)
	char aPath[128];
	str_format(aPath, sizeof(aPath), "profile-%s.stats", m_aId);
	str_append(aPath, ".sealed");
	std::vector<unsigned char> aSealed(sizeof(SStats) + 2048);
	unsigned Size;
	if(!ReadFile(pStorage, aPath, aSealed.data(), aSealed.size(), Size))
	{
		if(pStorage->FileExists(aPath, IStorage::TYPE_SAVE))
			return;
		str_format(aPath, sizeof(aPath), "profile-%s.stats", m_aId);
		if(!ReadFile(pStorage, aPath, aSealed.data(), sizeof(m_Stats), Size) || (Size != sizeof(m_Stats) && Size != offsetof(SStats, m_aHistory) && Size != offsetof(SStats, m_LastActiveDay) && Size != offsetof(SStats, m_aFngSpikeKills) && Size != offsetof(SStats, m_aAdditionalModeSeconds) && Size != offsetof(SStats, m_CreatedAt) && Size != offsetof(SStats, m_aAwards) && Size != offsetof(SStats, m_aMapFinishes)))
			return;
		std::memcpy(&m_Stats, aSealed.data(), Size);
		for(auto &Entry : m_Stats.m_aServers)
			Entry.m_aName[sizeof(Entry.m_aName) - 1] = 0;
		for(auto &aServers : m_Stats.m_aaModeServers)
			for(auto &Entry : aServers)
				Entry.m_aName[sizeof(Entry.m_aName) - 1] = 0;
		m_Stats.m_aLastGoresMap[sizeof(m_Stats.m_aLastGoresMap) - 1] = 0;
		m_Dirty = true;
		SaveStats(pStorage);
		return;
	}
	DATA_BLOB Entropy{static_cast<DWORD>(str_length(m_aId)), reinterpret_cast<BYTE *>(m_aId)};
	DATA_BLOB Input{Size, aSealed.data()}, Output{};
	if(!CryptUnprotectData(&Input, nullptr, &Entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Output))
		return;
	if(Output.cbData == sizeof(m_Stats) || Output.cbData == offsetof(SStats, m_aHistory) || Output.cbData == offsetof(SStats, m_LastActiveDay) || Output.cbData == offsetof(SStats, m_aFngSpikeKills) || Output.cbData == offsetof(SStats, m_aAdditionalModeSeconds) || Output.cbData == offsetof(SStats, m_CreatedAt) || Output.cbData == offsetof(SStats, m_aAwards) || Output.cbData == offsetof(SStats, m_aMapFinishes))
	{
		std::memcpy(&m_Stats, Output.pbData, Output.cbData);
		for(auto &Entry : m_Stats.m_aServers)
			Entry.m_aName[sizeof(Entry.m_aName) - 1] = 0;
		for(auto &aServers : m_Stats.m_aaModeServers)
			for(auto &Entry : aServers)
				Entry.m_aName[sizeof(Entry.m_aName) - 1] = 0;
		m_Stats.m_aLastGoresMap[sizeof(m_Stats.m_aLastGoresMap) - 1] = 0;
	}
	LocalFree(Output.pbData);
#endif
}

void CLocalProfile::SaveStats(IStorage *pStorage)
{
#if defined(CONF_FAMILY_WINDOWS)
	if(!m_Dirty || !m_aId[0])
		return;
	char aPath[128], aTemp[128];
	str_format(aPath, sizeof(aPath), "profile-%s.stats", m_aId);
	str_format(aTemp, sizeof(aTemp), "profile-%s.stats.tmp", m_aId);
	DATA_BLOB Entropy{static_cast<DWORD>(str_length(m_aId)), reinterpret_cast<BYTE *>(m_aId)};
	DATA_BLOB Input{sizeof(m_Stats), reinterpret_cast<BYTE *>(&m_Stats)}, Output{};
	if(!CryptProtectData(&Input, nullptr, &Entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &Output))
		return;
	str_append(aPath, ".sealed");
	if(WriteFileStaged(pStorage, aPath, aTemp, Output.pbData, Output.cbData))
		m_Dirty = false;
	LocalFree(Output.pbData);
#endif
}

int64_t CLocalProfile::CalendarDay(int64_t UnixTime)
{
	using namespace std::chrono;
	const auto Timestamp = static_cast<std::time_t>(UnixTime);
	const std::tm *pLocal = std::localtime(&Timestamp);
	if(!pLocal)
		return 0;
	const year_month_day Date{year{pLocal->tm_year + 1900}, month{static_cast<unsigned>(pLocal->tm_mon + 1)}, day{static_cast<unsigned>(pLocal->tm_mday)}};
	return sys_days{Date}.time_since_epoch().count();
}

const CLocalProfile::SDailyStats &CLocalProfile::History(int64_t Day) const
{
	static const SDailyStats s_Empty{};
	if(Day <= 0)
		return s_Empty;
	const auto &Entry = m_Stats.m_aHistory[Day % HISTORY_DAYS];
	return Entry.m_Day == Day ? Entry : s_Empty;
}

CLocalProfile::SDailyStats &CLocalProfile::CurrentDay()
{
	const auto Day = std::max<int64_t>(0, CalendarDay(time_timestamp()));
	auto &Entry = m_Stats.m_aHistory[Day % HISTORY_DAYS];
	if(Entry.m_Day != Day)
		Entry = SDailyStats{Day};
	if(!m_Stats.m_HistoryStart)
	{
		m_Stats.m_HistoryStart = Day;
		// Preserve recent awards from older profiles, including earlier today.
		for(const auto &Award : m_Stats.m_aAwards)
		{
			if(!Award.m_At || Award.m_ReivPoints <= 0)
				continue;
			const auto When = CalendarDay(Award.m_At);
			if(When <= 0 || When > Day || Day - When >= HISTORY_DAYS)
				continue;
			auto &Slot = m_Stats.m_aHistory[When % HISTORY_DAYS];
			Slot.m_Day = When;
			Slot.m_Points += Award.m_ReivPoints;
		}
	}
	return Entry;
}

uint64_t CLocalProfile::ActiveStreak() const
{
	const int64_t Day = CalendarDay(time_timestamp());
	return Day == m_Stats.m_LastActiveDay || Day == m_Stats.m_LastActiveDay + 1 ? m_Stats.m_ActiveStreak : 0;
}

void CLocalProfile::RecordActiveDay(IStorage *pStorage)
{
	// Convert the local date to a day ordinal, so DST does not affect adjacency.
	const int64_t Day = CalendarDay(time_timestamp());
	if(!m_aId[0] || Day <= m_Stats.m_LastActiveDay)
		return;
	m_Stats.m_ActiveStreak = Day == m_Stats.m_LastActiveDay + 1 ? m_Stats.m_ActiveStreak + 1 : 1;
	m_Stats.m_LastActiveDay = Day;
	m_Stats.m_BestActiveStreak = std::max(m_Stats.m_BestActiveStreak, m_Stats.m_ActiveStreak);
	m_Dirty = true;
	SaveStats(pStorage);
}

CLocalProfile::EMode CLocalProfile::ClassifyMode(const char *pGameType, const char *pCommunity)
{
	if(str_find_nocase(pGameType, "fng"))
		return FNG;
	if(str_find_nocase(pGameType, "block"))
		return BLOCK;
	if(str_comp_nocase(pCommunity, "kog") == 0 || str_find_nocase(pGameType, "gores") || str_comp_nocase(pGameType, "kog") == 0)
		return GORES;
	if(str_find_nocase(pGameType, "insta") || str_find_nocase(pGameType, "catch") ||
		str_comp_nocase(pGameType, "DM") == 0 || str_comp_nocase(pGameType, "TDM") == 0 ||
		str_comp_nocase(pGameType, "CTF") == 0 || str_comp_nocase(pGameType, "iCTF") == 0)
		return PVP;
	if(str_comp_nocase(pCommunity, "ddnet") == 0 || str_find_nocase(pGameType, "race"))
		return DDRACE;
	return OTHER;
}

void CLocalProfile::SetGameMode(const char *pGameType, const char *pCommunity)
{
	const EMode Mode = ClassifyMode(pGameType, pCommunity);
	if(Mode != m_Mode)
	{
		ResetCombat();
		m_Mode = Mode;
		m_LastTick = time_get();
	}
}

void CLocalProfile::UpdateTime(IStorage *pStorage, const char *pServer)
{
#if defined(CONF_FAMILY_WINDOWS)
	if(!m_aId[0])
		return;
	if(!pServer)
	{
		m_LastTick = 0;
		ResetCombat();
		SaveStats(pStorage);
		return;
	}
	const auto Mode = m_Mode;
	const auto Now = time_get();
	if(!m_LastTick)
		m_LastTick = Now;
	const auto Seconds = (Now - m_LastTick) / time_freq();
	if(Seconds <= 0)
		return;
	m_LastTick += Seconds * time_freq();
	m_Stats.m_Seconds += Seconds;
	CurrentDay().m_aSeconds[Mode] += static_cast<uint32_t>(Seconds);
	m_Sync.Time(static_cast<int>(std::min<int64_t>(Seconds, 86400)));
	if(Mode < GORES)
		m_Stats.m_aModeSeconds[Mode] += Seconds;
	else
		m_Stats.m_aAdditionalModeSeconds[Mode - GORES] += Seconds;
	m_Dirty = true;
	if(*pServer)
	{
		char aRecordedName[sizeof(SServerTime::m_aName)];
		str_copy(aRecordedName, pServer);
		const char *pSeparator = str_find(aRecordedName, " — ");
		const int ServerLength = pSeparator ? pSeparator - aRecordedName : str_length(aRecordedName);
		const auto RecordServer = [&](auto &aServers) {
			for(auto &Entry : aServers)
			{
				const char *pOldSeparator = str_find(Entry.m_aName, " — ");
				const int OldLength = pOldSeparator ? pOldSeparator - Entry.m_aName : str_length(Entry.m_aName);
				const bool SameServer = ServerLength == OldLength && str_comp_num(Entry.m_aName, aRecordedName, ServerLength) == 0;
				if(!Entry.m_aName[0] || SameServer)
				{
					str_copy(Entry.m_aName, aRecordedName);
					Entry.m_Seconds += Seconds;
					break;
				}
			}
		};
		RecordServer(m_Stats.m_aServers);
		RecordServer(m_Stats.m_aaModeServers[Mode]);
	}
	if(Now - m_LastSave >= 30 * time_freq())
	{
		m_LastSave = Now;
		SaveStats(pStorage);
	}
#endif
}

void CLocalProfile::RecordKill(bool Kill, bool Death)
{
	if(m_aId[0] && (Kill || Death))
	{
		m_Stats.m_Kills += Kill;
		m_Stats.m_Deaths += Death;
		auto &Combat = m_Stats.m_aCombat[m_Mode];
		Combat.m_Kills += Kill;
		if(Kill)
			++CurrentDay().m_aKills[m_Mode];
		Combat.m_Deaths += Death;
		if(Death)
			ResetKillStreak();
		else if(Kill)
		{
			++m_CurrentStreak;
			const int64_t Now = time_get();
			m_CurrentMultiKill = m_LastKillAt && Now - m_LastKillAt < 10 * time_freq() ? m_CurrentMultiKill + 1 : 1;
			m_LastKillAt = Now;
			auto &Best = m_Stats.m_aBestMultiKill[m_Mode];
			Best = std::max(Best, m_CurrentMultiKill);
			m_Stats.m_BestStreak = std::max(m_Stats.m_BestStreak, m_CurrentStreak);
			Combat.m_BestStreak = std::max(Combat.m_BestStreak, m_CurrentStreak);
		}
		m_Sync.Combat(Kill, Death, static_cast<int>(std::min<uint64_t>(m_CurrentStreak, 100000)),
			static_cast<int>(std::min<uint64_t>(m_CurrentMultiKill, 100000)));
		m_Dirty = true;
	}
}

const char *CLocalProfile::MostPlayedServer(uint64_t &Seconds) const
{
	const auto ServerName = [](std::string_view Entry) {
		return Entry.substr(0, Entry.rfind(" — "));
	};
	const SServerTime *pBest = nullptr;
	Seconds = 0;
	for(const auto &Server : m_Stats.m_aServers)
	{
		if(!Server.m_Seconds)
			continue;
		const auto Name = ServerName(Server.m_aName);
		uint64_t Total = 0;
		for(const auto &Entry : m_Stats.m_aServers)
			if(Entry.m_Seconds && ServerName(Entry.m_aName) == Name)
				Total += Entry.m_Seconds;
		if(Total > Seconds || (Total == Seconds && pBest && Server.m_Seconds > pBest->m_Seconds))
		{
			pBest = &Server;
			Seconds = Total;
		}
	}
	return pBest ? pBest->m_aName : "";
}

void CLocalProfile::RecordMapFinish(IStorage *pStorage, const char *pMap, int Points)
{
	if(!m_aId[0] || !pMap[0] || Points < 0)
		return;
	const SHA256_DIGEST Hash = sha256(pMap, str_length(pMap));
	if(HasCreditedMap(Hash))
		return;
	for(auto &Finish : m_Stats.m_aMapFinishes)
	{
		if(Finish.m_Points != 0)
			continue;
		Finish.m_NameHash = Hash;
		// Zero is reserved for an unused entry in existing profiles.
		Finish.m_Points = Points > 0 ? Points : -1;
		m_MapFinishIndexValid = false;
		if(Points > 0)
			RecordPointAward(pStorage, pMap, Points, true);
		else
		{
			m_Dirty = true;
			SaveStats(pStorage);
		}
		return;
	}
}

bool CLocalProfile::HasCreditedMap(const char *pMap) const
{
	return HasCreditedMap(sha256(pMap, str_length(pMap)));
}

namespace
{
	bool MapHashLess(const SHA256_DIGEST &Left, const SHA256_DIGEST &Right)
	{
		return sha256_comp(Left, Right) < 0;
	}
}

void CLocalProfile::UpdateMapFinishIndex() const
{
	if(m_MapFinishIndexValid)
		return;
	m_vMapFinishHashes.clear();
	m_MapFinishPoints = 0;
	for(const auto &Finish : m_Stats.m_aMapFinishes)
	{
		if(Finish.m_Points == 0)
			break;
		m_vMapFinishHashes.push_back(Finish.m_NameHash);
		m_MapFinishPoints += std::max(0, Finish.m_Points);
	}
	std::sort(m_vMapFinishHashes.begin(), m_vMapFinishHashes.end(), MapHashLess);
	m_MapFinishIndexValid = true;
}

bool CLocalProfile::HasCreditedMap(const SHA256_DIGEST &Hash) const
{
	UpdateMapFinishIndex();
	return std::binary_search(m_vMapFinishHashes.begin(), m_vMapFinishHashes.end(), Hash, MapHashLess);
}

uint64_t CLocalProfile::MapPoints() const
{
	UpdateMapFinishIndex();
	return m_MapFinishPoints;
}

size_t CLocalProfile::MapFinishCount() const
{
	UpdateMapFinishIndex();
	return m_vMapFinishHashes.size();
}

const CLocalProfile::SPointAward *CLocalProfile::PointAward(size_t NewestFirst) const
{
	if(NewestFirst >= std::size(m_Stats.m_aAwards) || !m_Stats.m_aAwards[NewestFirst].m_At)
		return nullptr;
	return &m_Stats.m_aAwards[NewestFirst];
}

void CLocalProfile::RecordPointAward(IStorage *pStorage, const char *pMap, int Points, bool Reiv)
{
	if(!m_aId[0] || !pMap[0] || Points <= 0)
		return;
	const int64_t Now = time_timestamp();
	SPointAward &Latest = m_Stats.m_aAwards[0];
	if(!Latest.m_At || Now < Latest.m_At || Now - Latest.m_At > 30 || str_comp(Latest.m_aMap, pMap) != 0 ||
		(Reiv ? Latest.m_ReivPoints : Latest.m_DDNetPoints))
	{
		std::move_backward(std::begin(m_Stats.m_aAwards), std::end(m_Stats.m_aAwards) - 1, std::end(m_Stats.m_aAwards));
		Latest = SPointAward{};
		str_copy(Latest.m_aMap, pMap);
		Latest.m_At = Now;
	}
	if(Reiv)
		CurrentDay().m_Points += Points;
	(Reiv ? Latest.m_ReivPoints : Latest.m_DDNetPoints) = Points;
	m_Dirty = true;
	SaveStats(pStorage);
}

void CLocalProfile::RecordLaserShot()
{
	if(!m_aId[0])
		return;
	++m_Stats.m_LaserShots;
	m_Sync.Shot();
	m_Dirty = true;
}

void CLocalProfile::RecordLaserHit()
{
	if(m_aId[0])
	{
		++m_Stats.m_LaserHits;
		m_Sync.Hit();
		m_Dirty = true;
	}
}

void CLocalProfile::RecordChatMessage()
{
	if(m_aId[0])
	{
		++m_Stats.m_ChatMessages;
		m_Sync.Chat();
		m_Dirty = true;
	}
}

void CLocalProfile::ObserveLife(bool Alive, bool Spectating)
{
	if(!m_aId[0] || (m_Mode != FNG && m_Mode != BLOCK && m_Mode != PVP))
		return;
	if(Spectating)
	{
		ResetCombat();
		return;
	}
	const auto Now = time_get();
	if(Alive && !m_LifeStarted)
		m_LifeStarted = Now;
	else if(!Alive && m_LifeStarted)
	{
		auto &Combat = m_Stats.m_aCombat[m_Mode];
		const int64_t Seconds = (Now - m_LifeStarted) / time_freq();
		Combat.m_LifeSeconds += Seconds;
		m_Sync.Life(Seconds);
		++Combat.m_CompletedLives;
		ResetCombat();
		m_Dirty = true;
	}
}

const char *CLocalProfile::MostPlayedServer(EMode Mode) const
{
	const auto &aServers = m_Stats.m_aaModeServers[Mode];
	const auto *pBest = std::max_element(std::begin(aServers), std::end(aServers), [](const auto &Left, const auto &Right) {
		return Left.m_Seconds < Right.m_Seconds;
	});
	return pBest->m_Seconds ? pBest->m_aName : "";
}

void CLocalProfile::RecordRace(IStorage *pStorage, const char *pMap, int Millis)
{
	if(!m_aId[0] || !*pMap || Millis <= 0)
		return;
	m_Sync.Race(Millis);
	if(m_Mode == DDRACE && static_cast<uint64_t>(Millis) > m_Stats.m_LongestRaceMillis)
		m_Stats.m_LongestRaceMillis = Millis;
	else if(m_Mode == GORES)
	{
		str_copy(m_Stats.m_aLastGoresMap, pMap);
		m_Dirty = true;
		const auto Hash = sha256(pMap, str_length(pMap));
		for(auto &Finish : m_Stats.m_aGoresFinishes)
		{
			if(Finish == Hash)
			{
				SaveStats(pStorage);
				return;
			}
			if(Finish == SHA256_DIGEST{})
			{
				Finish = Hash;
				m_Dirty = true;
				SaveStats(pStorage);
				return;
			}
		}
		return;
	}
	else
		return;
	m_Dirty = true;
	SaveStats(pStorage);
}

size_t CLocalProfile::GoresFinishCount() const
{
	return std::find(std::begin(m_Stats.m_aGoresFinishes), std::end(m_Stats.m_aGoresFinishes), SHA256_DIGEST{}) - std::begin(m_Stats.m_aGoresFinishes);
}

void CLocalProfile::RecordFngSpikeKill(ESpike Spike)
{
	if(!m_aId[0])
		return;
	++m_Stats.m_aFngSpikeKills[Spike];
	m_Sync.Spike(Spike);
	m_Dirty = true;
}
