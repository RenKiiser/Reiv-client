#ifndef GAME_CLIENT_LOCAL_PROFILE_H
#define GAME_CLIENT_LOCAL_PROFILE_H

#include "reiv_sync.h"

#include <base/hash.h>

#include <cstdint>
#include <vector>

class IStorage;

class CLocalProfile
{
public:
	enum EMode
	{
		FNG,
		DDRACE,
		BLOCK,
		OTHER,
		GORES,
		PVP,
		NUM_MODES
	};
	static EMode ClassifyMode(const char *pGameType, const char *pCommunity);
	enum ESpike
	{
		GOLD,
		GREEN,
		RED,
		BLUE,
		PURPLE,
		NORMAL,
		UNKNOWN,
		NUM_SPIKES
	};
	struct SDailyStats
	{
		int64_t m_Day = 0;
		uint32_t m_aSeconds[NUM_MODES]{};
		uint32_t m_aKills[NUM_MODES]{};
		uint32_t m_Points = 0;
	};
	static constexpr int HISTORY_DAYS = 30;
	static int64_t CalendarDay(int64_t Timestamp);
	const SDailyStats &History(int64_t Day) const;
	struct SCombatStats
	{
		uint64_t m_Kills = 0;
		uint64_t m_Deaths = 0;
		uint64_t m_BestStreak = 0;
		uint64_t m_LifeSeconds = 0;
		uint64_t m_CompletedLives = 0;
	};
	struct SPointAward
	{
		char m_aMap[128]{};
		int m_DDNetPoints = 0;
		int m_ReivPoints = 0;
		int64_t m_At = 0;
	};

private:
	char m_aId[SHA256_MAXSTRSIZE]{};
	struct SServerTime
	{
		char m_aName[96]{};
		uint64_t m_Seconds = 0;
	};
	struct SStats
	{
		uint64_t m_Seconds = 0;
		uint64_t m_Kills = 0;
		uint64_t m_Deaths = 0;
		SServerTime m_aServers[128]{};
		struct SMapFinish
		{
			SHA256_DIGEST m_NameHash{};
			int m_Points = 0;
		};
		SMapFinish m_aMapFinishes[8192]{};
		SPointAward m_aAwards[256]{};
		int64_t m_CreatedAt = 0;
		uint64_t m_aModeSeconds[4]{};
		uint64_t m_LaserShots = 0;
		uint64_t m_LaserHits = 0;
		uint64_t m_BestStreak = 0;
		uint64_t m_ChatMessages = 0;
		uint64_t m_aAdditionalModeSeconds[2]{};
		SCombatStats m_aCombat[NUM_MODES]{};
		uint64_t m_LongestRaceMillis = 0;
		SHA256_DIGEST m_aGoresFinishes[4096]{};
		uint64_t m_aFngSpikeKills[NUM_SPIKES]{};
		int64_t m_LastActiveDay = 0;
		uint64_t m_ActiveStreak = 0;
		uint64_t m_BestActiveStreak = 0;
		uint64_t m_aBestMultiKill[NUM_MODES]{};
		char m_aLastGoresMap[128]{};
		SServerTime m_aaModeServers[NUM_MODES][128]{};
		SDailyStats m_aHistory[HISTORY_DAYS]{};
		int64_t m_HistoryStart = 0;
	};
	SDailyStats &CurrentDay();
	SStats m_Stats{};
	// Derived from the occupied prefix of m_aMapFinishes; not part of the on-disk profile.
	mutable std::vector<SHA256_DIGEST> m_vMapFinishHashes;
	mutable uint64_t m_MapFinishPoints = 0;
	mutable bool m_MapFinishIndexValid = false;
	void UpdateMapFinishIndex() const;
	CReivSync m_Sync;
	int64_t m_LastTick = 0;
	int64_t m_LastSave = 0;
	bool m_Dirty = false;
	uint64_t m_CurrentStreak = 0;
	uint64_t m_CurrentMultiKill = 0;
	int64_t m_LastKillAt = 0;
	int64_t m_LifeStarted = 0;
	EMode m_Mode = OTHER;
	void LoadStats(IStorage *pStorage);

public:
	CReivSync &Sync() { return m_Sync; }
	const CReivSync &Sync() const { return m_Sync; }
	int Mode() const { return m_Mode; }
	bool SignSyncChallenge(IStorage *pStorage, const char *pNonce, char (&aPublic)[129], char (&aSignature)[129]) const;
	const char *Id() const { return m_aId; }
	unsigned PublicNumber() const
	{
		if(!m_aId[0])
			return 0;
		unsigned Code = 0;
		for(int Index = 0; Index < 8; ++Index)
			Code = Code * 16 + (m_aId[Index] <= '9' ? m_aId[Index] - '0' : m_aId[Index] - 'a' + 10);
		return Code % 100000000;
	}
	bool Initialize(IStorage *pStorage);
	void UpdateTime(IStorage *pStorage, const char *pServer);
	void SetGameMode(const char *pGameType, const char *pCommunity);
	void ObserveLife(bool Alive, bool Spectating);
	void RecordRace(IStorage *pStorage, const char *pMap, int Millis);
	size_t GoresFinishCount() const;
	uint64_t LongestRaceMillis() const { return m_Stats.m_LongestRaceMillis; }
	const SCombatStats &Combat(EMode Mode) const { return m_Stats.m_aCombat[Mode]; }
	void RecordLaserShot();
	void RecordLaserHit();
	void RecordChatMessage();
	void ResetCombat()
	{
		ResetKillStreak();
		m_LifeStarted = 0;
	}
	int64_t HistoryStart() const { return m_Stats.m_HistoryStart; }
	int64_t CreatedAt() const { return m_Stats.m_CreatedAt; }
	uint64_t ModeSeconds(EMode Mode) const { return Mode < GORES ? m_Stats.m_aModeSeconds[Mode] : m_Stats.m_aAdditionalModeSeconds[Mode - GORES]; }
	uint64_t LaserShots() const { return m_Stats.m_LaserShots; }
	uint64_t LaserHits() const { return m_Stats.m_LaserHits; }
	uint64_t BestStreak() const { return m_Stats.m_BestStreak; }
	uint64_t ChatMessages() const { return m_Stats.m_ChatMessages; }
	void RecordKill(bool Kill, bool Death);
	void RecordFngSpikeKill(ESpike Spike);
	void ResetKillStreak()
	{
		m_CurrentStreak = m_CurrentMultiKill = 0;
		m_LastKillAt = 0;
	}
	uint64_t CurrentKillStreak(EMode Mode) const { return m_Mode == Mode ? m_CurrentStreak : 0; }
	uint64_t FngSpikeKills(ESpike Spike) const { return m_Stats.m_aFngSpikeKills[Spike]; }
	void SaveStats(IStorage *pStorage);
	uint64_t Seconds() const { return m_Stats.m_Seconds; }
	uint64_t Kills() const { return m_Stats.m_Kills; }
	uint64_t Deaths() const { return m_Stats.m_Deaths; }
	const char *MostPlayedServer(uint64_t &Seconds) const;
	const char *MostPlayedServer(EMode Mode) const;
	const char *LastGoresMap() const { return m_Stats.m_aLastGoresMap; }
	uint64_t CurrentMultiKill() const { return m_CurrentMultiKill; }
	uint64_t BestMultiKill(EMode Mode) const { return m_Stats.m_aBestMultiKill[Mode]; }
	uint64_t ActiveStreak() const;
	uint64_t BestActiveStreak() const { return m_Stats.m_BestActiveStreak; }
	void RecordActiveDay(IStorage *pStorage);
	void RecordMapFinish(IStorage *pStorage, const char *pMap, int Points);
	bool HasCreditedMap(const char *pMap) const;
	uint64_t MapPoints() const;
	size_t MapFinishCount() const;
	bool HasCreditedMap(const SHA256_DIGEST &Hash) const;
	const SPointAward *PointAward(size_t NewestFirst) const;
	void RecordPointAward(IStorage *pStorage, const char *pMap, int Points, bool Reiv);
	bool Export(IStorage *pStorage, const char *pPassword) const;
	bool Import(IStorage *pStorage, const char *pPassword);
};

#endif
