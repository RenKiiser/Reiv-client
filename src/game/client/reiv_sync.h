#ifndef GAME_CLIENT_REIV_SYNC_H
#define GAME_CLIENT_REIV_SYNC_H

#include <base/hash.h>
#include <base/net.h>

#include <array>
#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class CLocalProfile;
class IHttp;
class IHttpRequest;
class IStorage;

class CReivSync
{
	struct SEvent
	{
		char m_aId[37]{};
		char m_aServer[128]{};
		int64_t m_Start = 0;
		int m_Mode = 0;
		int m_Seconds = 0, m_Kills = 0, m_Deaths = 0, m_Shots = 0, m_Hits = 0, m_Streak = 0, m_Race = 0;
		int m_Multi = 0, m_SessionStreak = 0, m_Chat = 0, m_LifeSeconds = 0, m_Lives = 0, m_Finishes = 0;
		int m_aSpikes[7]{};
	};
	struct SState
	{
		unsigned m_Version = 1;
		int64_t m_LastSync = 0;
		char m_aPublicId[9]{};
		char m_aBatchId[37]{};
		unsigned m_BatchCount = 0;
		bool m_ExtendedBatch = false;
		SEvent m_Active;
	};
	enum class ERequest
	{
		NONE,
		CHALLENGE,
		AUTH,
		DEVICE_AUTH,
		PROFILE,
		AWARDS,
		SYNC,
		NICKNAME,
		LOGOUT,
		SOCIAL,
		DISCORD_LINK,
		DISCORD_LOGIN,
		DISCORD_STATUS,
		DISCORD_CLAIM_CHALLENGE,
		DISCORD_CLAIM,
		STEAM_START,
		STEAM_FINISH,
		STEAM_PLAYTIME
	};
	SState m_State;
	std::vector<SEvent> m_vQueue;
	std::shared_ptr<IHttpRequest> m_pRequest;
	ERequest m_Request = ERequest::NONE;
	IStorage *m_pStorage = nullptr;
	CLocalProfile *m_pProfile = nullptr;
	std::unordered_map<std::string, std::string> m_FriendNicknames;
	std::string m_Origin, m_BuildId, m_Version, m_Username, m_Password, m_Nickname, m_ServerNickname, m_Token, m_File;
	int64_t m_Expires = 0, m_RetryAt = 0, m_NextStatsAttempt = 0;
	int m_Failures = 0, m_Offset = 0;
	bool m_Linking = false, m_Dirty = false, m_Force = false, m_Blocked = false;
	bool m_HaveProfile = false, m_StorageError = false, m_NicknameUpdate = false, m_ConfirmEmpty = false, m_ExtendedEvents = false;
	bool m_BuildVerified = false;
	bool m_BuildSourceMatches = true;
	bool m_DiscordLinkRequested = false, m_DiscordLoginRequested = false, m_DiscordLoginFlow = false, m_DiscordAwaiting = false;
	int64_t m_DiscordPollAt = 0, m_DiscordDeadline = 0;
	std::string m_DiscordUrl;
	NETSOCKET m_SteamSocket = nullptr, m_SteamPeer = nullptr;
	std::string m_SteamState, m_SteamChallenge, m_SteamIncoming;
	int64_t m_SteamDeadline = 0, m_SteamPeerDeadline = 0;
	bool m_SteamLoginRequested = false, m_SteamLinkFlow = false;
	bool m_SteamLinked = false, m_DiscordLinked = false, m_SteamPlaytimeRequested = false;
	void CloseSteamFlow();
	void TickSteam(IHttp *pHttp);
	using CSettings = std::map<std::string, std::string>;
	CSettings m_SettingsBaseline, m_SettingsSent;
	std::shared_ptr<IHttpRequest> m_pSettingsRequest;
	std::string m_SettingsPath;
	int64_t m_NextSettingsCheck = 0, m_NextSettingsPull = 0;
	bool m_SettingsLoaded = false;
	int64_t m_NextProfileRefresh = 0;

	void TickSettings(IHttp *pHttp, bool Flush = false);
	int64_t m_NextSocial = 0, m_LastSocial = 0;
	int64_t m_NextPetProgress = 0;
	std::array<int64_t, 4> m_aFinishSyncTimes{};
	int64_t m_FinishSyncBlockedUntil = 0;
	struct SLifecycleThrottle
	{
		std::array<int64_t, 4> m_aTriggers{};
		int64_t m_BlockedUntil = 0;
	};
	SLifecycleThrottle m_LifecycleThrottle;
	bool ScheduleLifecycleSync();
	bool m_SocialWatchEnabled = false;
	bool m_SocialActionInFlight = false;
	std::shared_ptr<IHttpRequest> m_pSocialWatch;
	std::string m_SocialRevision;
	int64_t m_NextSocialWatch = 0;
	void TickSocialWatch(IHttp *pHttp);
	void SendOffline(IHttp *pHttp);
	void TickCrashReports(IHttp *pHttp);
	std::shared_ptr<IHttpRequest> m_pCrashReport;
	std::string m_CrashReportMarker;
	int64_t m_NextCrashScan = 0;
	std::string m_BuildSha256;
	std::string m_PresenceAddress, m_PresenceName, m_SocialAction, m_SocialTarget, m_ViewedFriend;
	std::string m_PresenceGameName, m_PresenceDummyName;
	bool m_RecentServersDirty = false;
	int64_t m_NextQueueCheckpoint = 0;
	std::future<bool> m_QueueCheckpoint;
	bool m_GameConnectionLost = false;
	bool m_PetActive = false;
	std::vector<std::string> m_vRecentServers;

public:
	struct SBadgeMetrics
	{
		int64_t m_Created = 0;
		int64_t m_Seconds = 0;
		int64_t m_Finishes = 0;
	};
	struct SServerPeer
	{
		std::string m_GameName;
		bool m_ConnectionLost = false;
		uint64_t m_Shots = 0, m_Hits = 0, m_Kills = 0, m_Deaths = 0;
		std::string m_Id, m_PetSkin, m_DummyName;
		int m_PetSize = 60, m_PetAlpha = 90, m_PetDistance = 64;
		int m_PetAction = -1, m_PetActionTick = 0;
		int m_PetFinishTick = 0;
		int m_PetBody = 0, m_PetFeet = 0;
		bool m_PetVisible = false, m_PetCustomColors = false;
	};
	struct SSocialPlayer
	{
		std::string m_Id, m_Name, m_Relation, m_Address, m_Server;
		bool m_Online = false;
		int64_t m_Points = -1, m_Seconds = -1, m_Maps = -1;
		bool m_ReivBadge = false;
		bool m_Recent = false;
		int m_RecentCount = 0;
		std::string m_Clan;
		std::string m_Skin;
		int64_t m_Created = 0;
		int64_t m_LastSeen = 0;
		bool m_CustomSkinColors = false;
		int m_SkinBody = 0, m_SkinFeet = 0;
	};
	struct SPetProfile
	{
		std::string m_Name, m_Skin;
		int m_Level = 0;
		int64_t m_Xp = 0, m_LevelStart = 0, m_NextLevel = 0;
		int m_Body = 0, m_Feet = 0;
		bool m_Visible = false, m_CustomColors = false;
	};

private:
	SPetProfile m_PetProfile, m_FriendPetProfile;
	int m_PetLevelUpNotice = 0;
	void UpdatePetProfile(SPetProfile Pet);
	std::optional<std::string> m_PendingPetName;
	int m_PetAction = -1, m_PetActionTick = 0;
	int m_PetFinishTick = 0;
	std::vector<SSocialPlayer> m_vSocialPlayers, m_vDirectoryPlayers;
	std::vector<SServerPeer> m_vServerPeers;
	// Owned keys and vector indices avoid dangling references when presence is refreshed.
	std::map<std::string, int, std::less<>> m_ServerPeerIndex;
	std::multimap<std::string, NETADDR, std::less<>> m_VerifiedFriendIndex;
	void ClearServerPeers();
	void RebuildServerPeerIndex();
	void ClearSocialPlayers();
	void RebuildVerifiedFriendIndex();
	std::vector<std::string> m_vIncomingFriendIds, m_vFriendRequestNotices;
	std::shared_ptr<IHttpRequest> m_pDirectory;
	std::string m_DirectoryQuery;
	bool m_DirectoryReady = false, m_DirectoryFailed = false, m_DirectoryMore = false;
	void TickDirectory(IHttp *pHttp);

public:
	struct SFriendMode
	{
		uint64_t m_Kills{}, m_Deaths{}, m_BestStreak{}, m_Multi{}, m_LifeSeconds{}, m_Lives{}, m_Shots{}, m_Hits{}, m_Finishes{};
		std::array<uint64_t, 7> m_aSpikes{};
		std::string m_FavoriteServer;
	};

private:
	std::string m_FriendStatsId, m_DisplayPublicId;
	std::array<SFriendMode, 6> m_aFriendModes{};
	std::array<uint64_t, 6> m_aFriendModeSeconds{};
	std::array<double, 6> m_aFriendDaily{};
	std::unordered_set<std::string> m_FriendMaps;
	double m_FriendDaily = -1.0;
	std::vector<std::string> m_vOnlineServers;
	std::array<uint64_t, 6> m_aModeSeconds{};
	uint64_t m_ServerPlaytimeSeconds = 0;
	void LoadPlaytimeCache();
	void SavePlaytimeCache() const;
	bool m_HaveServerPlaytime = false;
	bool m_HaveBadgeMetrics = false, m_FriendHaveBadgeMetrics = false;
	double m_DailySeconds = -1.0;
	std::array<double, 6> m_aDailyModeSeconds{};
	int m_ImportedDDNetPoints = 0;
	std::unordered_set<std::string> m_ImportedMaps;
	std::optional<size_t> m_CachedLocalMapCount;
	size_t m_CombinedMapCount = 0;
	int m_Points = 0;
	std::string m_Status = "Reiv account is offline";
	int64_t m_DeviceBanUntil = -1;
	std::vector<std::string> m_vBadges;
	std::vector<std::string> m_vFriendBadges;
	std::string m_Bio, m_FriendBio;
	std::optional<std::string> m_PendingBio, m_PendingBadgeLayout;
	std::string m_BadgeLayout, m_FriendBadgeLayout, m_FriendLastServer, m_FriendTopServer;
	int64_t m_FriendMessages = -1, m_FriendStreak = -1, m_FriendBestStreak = -1;
	SBadgeMetrics m_BadgeMetrics, m_FriendBadgeMetrics;
	struct SAward
	{
		std::string m_Map;
		int m_Points;
		std::string m_Date;
	};
	std::vector<SAward> m_vAwards;

	bool Save();
	void Load();
	void LoadLegacyCredentials();
	void Seal();
	void Ask(IHttp *pHttp, ERequest Request, const char *pPath, const std::string *pBody = nullptr);
	void Backoff(int64_t Minimum = 0);
	void Handle(IHttp *pHttp);
	void SendBatch(IHttp *pHttp);

public:
	CReivSync() = default;
	CReivSync &operator=(CReivSync &&) = default;
	~CReivSync();
	static std::string ResolveOrigin(const char *pConfiguredOrigin);
	void Init(IStorage *pStorage, CLocalProfile *pProfile, const char *pDefaultOrigin);
	void Tick(IHttp *pHttp, const char *pNickname);
	void Bind(const char *pAddress, int Mode);
	void Time(int Seconds);
	void Combat(bool Kill, bool Death, int Streak, int Multi);
	void Chat();
	void Life(int64_t Seconds);
	void Spike(int Kind);
	void Shot();
	void Hit();
	void Race(int Millis);
	void SynchronizeNow();
	void FlushOnExit(IHttp *pHttp);
	void Shutdown();
	const char *CloudGhostAccount() const;
	std::shared_ptr<IHttpRequest> GhostRequest(const std::string &Path, const unsigned char *pData = nullptr, size_t Size = 0) const;
	std::shared_ptr<IHttpRequest> MessengerRequest(const std::string &Path, const std::string *pBody = nullptr) const;
	std::shared_ptr<IHttpRequest> GameChatRequest(const std::string &Path, const std::string *pBody = nullptr) const;
	const char *PublicId() const { return m_DisplayPublicId.empty() ? m_State.m_aPublicId : m_DisplayPublicId.c_str(); }
	const char *Status() const { return m_Status.c_str(); }
	int64_t DeviceBanUntil() const { return m_DeviceBanUntil; }
	bool BuildVerified() const { return m_BuildVerified && m_BuildSourceMatches; }
	bool SteamLinked() const { return m_SteamLinked; }
	bool DiscordLinked() const { return m_DiscordLinked; }
	bool ProviderFlowBusy() const
	{
		return m_SteamLoginRequested || m_SteamSocket || m_DiscordAwaiting || m_DiscordLoginRequested ||
		       m_DiscordLinkRequested || m_Request == ERequest::DISCORD_LOGIN || m_Request == ERequest::DISCORD_LINK ||
		       m_Request == ERequest::DISCORD_CLAIM_CHALLENGE || m_Request == ERequest::DISCORD_CLAIM ||
		       m_Request == ERequest::STEAM_START || m_Request == ERequest::STEAM_FINISH;
	}
	void RequestDiscordLink()
	{
		if(!m_DiscordLinked && !ProviderFlowBusy())
			m_DiscordLinkRequested = true;
	}
	void RequestSteamLogin(bool Link = false)
	{
		if(!ProviderFlowBusy() && (!Link || !m_SteamLinked))
		{
			m_SteamLinkFlow = Link;
			m_SteamLoginRequested = true;
			m_RetryAt = 0;
		}
	}
	void RequestDiscordLogin()
	{
		if(ProviderFlowBusy())
			return;
		m_DiscordLoginRequested = true;
		m_RetryAt = 0;
		if(!m_Blocked)
			m_Status = "Connecting to Reiv for Discord sign-in";
	}
	const char *DiscordButtonLabel() const
	{
		if(m_DiscordAwaiting)
			return "Waiting for authorization in browser";
		if(m_Request == ERequest::DISCORD_LOGIN || (m_DiscordLoginRequested && !m_Blocked && !m_RetryAt && !m_StorageError && !m_BuildId.empty()))
			return "Opening browser...";
		if(m_Status == "Could not open the browser" || m_Status.find("Discord") != std::string::npos || m_DiscordLoginRequested)
			return "Retry Discord sign-in";
		return "Sign in with Discord";
	}
	void DiscordBrowserFailed()
	{
		m_DiscordAwaiting = false;
		m_Status = "Could not open the browser";
	}
	void PumpDiscordBrowser(class IClient *pClient);

	void UseGuestProfile();
	std::string TakeDiscordUrl() { return std::exchange(m_DiscordUrl, std::string{}); }
	void SetPresence(const char *pAddress, const char *pName, const char *pGameName, const char *pDummyName, bool ConnectionLost, bool PetActive);
	const char *FriendDisplayName(const char *pId, const char *pName);
	bool SetFriendNickname(const char *pId, const char *pNickname);
	const auto &ServerPeers() const { return m_vServerPeers; }
	const SServerPeer *FindServerPeer(const char *pName) const;
	bool HasUniqueVerifiedFriend(const char *pName, const NETADDR &ServerAddress) const;
	void SearchPlayers(const char *pQuery);
	const auto &DirectoryPlayers() const { return m_vDirectoryPlayers; }
	bool DirectoryReady() const { return m_DirectoryReady; }
	bool DirectoryFailed() const { return m_DirectoryFailed; }
	bool DirectoryMore() const { return m_DirectoryMore; }
	void ViewFriendProfile(const char *pId);
	bool HaveFriendStats(const char *pId) const { return m_FriendStatsId == pId; }
	const SFriendMode &FriendMode(int Mode) const { return m_aFriendModes[Mode]; }
	uint64_t FriendModeSeconds(int Mode) const { return m_aFriendModeSeconds[Mode]; }
	double FriendDaily(int Mode = -1) const { return Mode < 0 ? m_FriendDaily : m_aFriendDaily[Mode]; }
	size_t FriendImportedMapCount() const { return m_FriendMaps.size(); }
	size_t CompletedMapCount(size_t LocalCount);
	bool FriendFinished(const char *pMap) const { return m_FriendMaps.contains(pMap); }
	void SocialAction(const char *pAction, const char *pTarget);
	bool FriendInvitePending(const std::string &Id) const { return m_SocialAction == "invite" && m_SocialTarget == Id; }
	const auto &OnlineServers() const { return m_vOnlineServers; }
	std::string TakeFriendRequestNotice();
	int TakePetLevelUpNotice()
	{
		const int Level = m_PetLevelUpNotice;
		m_PetLevelUpNotice = 0;
		return Level;
	}
	const auto &SocialPlayers() const { return m_vSocialPlayers; }
	int IncomingFriendRequestCount() const;
	const auto &RecentServers() const { return m_vRecentServers; }
	bool HaveProfile() const { return m_HaveProfile; }
	bool HaveServerPlaytime() const { return m_HaveServerPlaytime; }
	uint64_t ServerPlaytimeSeconds() const { return m_ServerPlaytimeSeconds; }
	bool HaveBadgeMetrics(bool Friend = false) const { return Friend ? m_FriendHaveBadgeMetrics : m_HaveBadgeMetrics; }
	uint64_t ModeSeconds(int Mode) const { return m_aModeSeconds[Mode]; }
	double DailySeconds() const { return m_DailySeconds; }
	double DailyModeSeconds(int Mode) const { return m_aDailyModeSeconds[Mode]; }
	int ImportedDDNetPoints() const { return m_ImportedDDNetPoints; }
	const auto &ImportedMaps() const { return m_ImportedMaps; }
	bool HasImportedMap(const char *pMap) const { return m_ImportedMaps.contains(pMap); }
	int Points() const { return m_Points; }
	const auto &Badges(bool Friend = false) const { return Friend ? m_vFriendBadges : m_vBadges; }
	const std::string &ProfileBio(bool Friend = false) const { return Friend ? m_FriendBio : m_PendingBio ? *m_PendingBio :
														m_Bio; }
	const SPetProfile &PetProfile(bool Friend = false) const { return Friend ? m_FriendPetProfile : m_PetProfile; }
	bool PetSavePending() const { return m_PendingPetName.has_value(); }
	void SavePetName(const char *pName)
	{
		m_PendingPetName = pName;
		m_NextSocial = 0;
	}
	void SetPetAction(int Action, int Tick)
	{
		m_PetAction = Action;
		m_PetActionTick = Tick;
		m_NextSocial = 0;
	}
	void SetPetFinishTick(int Tick)
	{
		m_PetFinishTick = Tick;
		m_NextSocial = 0;
	}
	void SaveProfileBio(const char *pBio)
	{
		m_PendingBio = pBio;
		m_NextSocial = 0;
	}
	const std::string &ProfileBadgeLayout(bool Friend) const { return Friend ? m_FriendBadgeLayout : m_PendingBadgeLayout ? *m_PendingBadgeLayout :
																m_BadgeLayout; }
	void SaveBadgeLayout(const std::string &Layout)
	{
		m_PendingBadgeLayout = Layout;
		m_NextSocial = 0;
	}
	const std::string &FriendLastServer() const { return m_FriendLastServer; }
	const std::string &FriendTopServer() const { return m_FriendTopServer; }
	int64_t FriendMessages() const { return m_FriendMessages; }
	int64_t FriendStreak() const { return m_FriendStreak; }
	int64_t FriendBestStreak() const { return m_FriendBestStreak; }
	const auto &BadgeMetrics(bool Friend = false) const { return Friend ? m_FriendBadgeMetrics : m_BadgeMetrics; }
	const auto &Awards() const { return m_vAwards; }
};

#endif
