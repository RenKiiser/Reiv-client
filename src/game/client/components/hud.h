/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#ifndef GAME_CLIENT_COMPONENTS_HUD_H
#define GAME_CLIENT_COMPONENTS_HUD_H
#include <engine/client.h>
#include <engine/console.h>
#include <engine/shared/protocol.h>
#include <engine/textrender.h>

#include <generated/protocol.h>

#include <game/client/component.h>
#include <game/client/ui_rect.h>

#include <array>
#include <deque>

struct SScoreInfo
{
	SScoreInfo()
	{
		Reset();
	}

	void Reset()
	{
		m_TextRankContainerIndex.Reset();
		m_TextScoreContainerIndex.Reset();
		m_RoundRectQuadContainerIndex = -1;
		m_OptionalNameTextContainerIndex.Reset();
		m_aScoreText[0] = 0;
		m_aRankText[0] = 0;
		m_aPlayerNameText[0] = 0;
		m_ScoreTextWidth = 0.f;
		m_Initialized = false;
	}

	STextContainerIndex m_TextRankContainerIndex;
	STextContainerIndex m_TextScoreContainerIndex;
	float m_ScoreTextWidth;
	char m_aScoreText[16];
	char m_aRankText[16];
	char m_aPlayerNameText[MAX_NAME_LENGTH];
	int m_RoundRectQuadContainerIndex;
	STextContainerIndex m_OptionalNameTextContainerIndex;

	bool m_Initialized;
};

class CHud : public CComponent
{
	float m_Width, m_Height;

	int m_HudQuadContainerIndex;
	SScoreInfo m_aScoreInfo[2];
	STextContainerIndex m_FPSTextContainerIndex;
	STextContainerIndex m_DDRaceEffectsTextContainerIndex;
	STextContainerIndex m_PlayerAngleTextContainerIndex;
	float m_PlayerPrevAngle;
	STextContainerIndex m_aPlayerSpeedTextContainers[2];
	float m_aPlayerPrevSpeed[2];
	int m_aPlayerSpeed[2];
	enum class ESpeedChange
	{
		NONE,
		INCREASE,
		DECREASE
	};
	ESpeedChange m_aLastPlayerSpeedChange[2];
	STextContainerIndex m_aPlayerPositionContainers[2];
	float m_aPlayerPrevPosition[2];

	void RenderCursor();

	void RenderTextInfo();
	void RenderConnectionWarning();
	void RenderStatusIsland();
	void RenderRecordingIndicators();
	void RenderIslandRaceDigits(const char *pTime, float Font, float X, float Y, float Width, float Alpha);
	bool m_aIslandFriends[MAX_CLIENTS]{};
	bool m_IslandFriendsReady = false;
	float m_IslandTab = 0.0f;
	float m_RecordingIndicatorAlpha = 0.0f;
	float m_ReivScoreWidth = 68.0f;
	float m_IslandWidth = 0.0f;
	float m_IslandHeight = 16.0f;
	float m_IslandRaceTimerVisibility = 0.0f;
	int64_t m_IslandRaceTimerCentis = 0;
	int64_t m_IslandRunningStartTick = -1;
	int64_t m_IslandFinishedStartTick = -1;
	STextContainerIndex m_IslandRaceDigits;
	char m_aIslandRaceDigits[32]{};
	float m_IslandRaceDigitFont = 0.0f, m_IslandRaceDigitWidth = 0.0f;
	vec2 m_IslandRaceDigitScale{};
	std::array<float, 12> m_aIslandRaceGlyphWidths{};
	int64_t m_IslandEnteredAt = 0;
	float m_IslandVisibility = 0.0f;
	ColorRGBA m_IslandStart, m_IslandMiddle, m_IslandEnd;
	float m_IslandSplit = 0.0f;
	float m_IslandRaceDiff = 0.0f;
	float m_IslandTimerBaseWidth = 0.0f;
	float m_IslandTimerExtraWidth = 0.0f;
	float m_IslandVoteReveal = 0.0f;
	float m_IslandYes = 0.0f;
	float m_IslandNo = 0.0f;
	int64_t m_IslandVoteStarted = 0;
	int m_IslandSpectatorId = -1;
	int64_t m_IslandSpectatorAt = 0;
	float m_IslandFps = 0.0f;
	float m_IslandFpsTarget = 0.0f;
	int m_IslandFpsFrames = 0;
	float m_IslandFpsSample = 0.0f;
	struct SIslandNotice
	{
		char m_aName[64]{};
		int m_CombatDuration = 0;
		char m_aCombatText[192]{};
		int m_Streak = 0;
		int m_ScoreDelta = 0;
		int m_PetLevel = 0;
		bool m_ReivUpdate = false;
		bool m_FriendRequest = false;
		bool m_Messenger = false;
		int64_t m_At = 0;
	};
	std::deque<SIslandNotice> m_IslandNotices;
	int64_t m_IslandNoticeAt = 0;
	int m_IslandObservedScore = 0;
	bool m_IslandHaveScore = false;
	void QueueIslandNotice(const char *pName, int Streak);
	void QueueIslandPetLevelNotice(int Level);
	void RenderTeambalanceWarning();

	void PrepareAmmoHealthAndArmorQuads();
	void RenderAmmoHealthAndArmor(const CNetObj_Character *pCharacter);

	void PreparePlayerStateQuads();
	void RenderPlayerState(int ClientId);

	int m_LastSpectatorCountTick;
	void RenderSpectatorCount();
	void RenderDummyActions();
	void RenderMovementInformation();

	void UpdateMovementInformationTextContainer(STextContainerIndex &TextContainer, float FontSize, float Value, float &PrevValue);
	void RenderMovementInformationTextContainer(STextContainerIndex &TextContainer, const ColorRGBA &Color, float X, float Y);

	class CMovementInformation
	{
	public:
		vec2 m_Pos;
		vec2 m_Speed;
		float m_Angle = 0.0f;
	};
	class CMovementInformation GetMovementInformation(int ClientId, int Conn) const;

	void RenderGameTimer();
	void RenderPauseNotification();
	void RenderSuddenDeath();

	struct CCombatCounts
	{
		uint64_t m_Kills = 0;
		uint64_t m_Deaths = 0;
		uint64_t m_Suicides = 0;
	};
	struct CCombatCounterState
	{
		CCombatCounts m_Map;
		CCombatCounts m_Session;
		CCombatCounts m_Lifetime;
	};
	CCombatCounterState m_aCombatCounters[NUM_DUMMIES] = {};
	bool m_CombatCountersDirty = false;
	static void ConResetCombatCounters(IConsole::IResult *pResult, void *pUser);
	void SaveCombatCounters();
	void RenderCombatCounters();
	struct CRival
	{
		char m_aName[MAX_NAME_LENGTH] = {};
		char m_aClan[MAX_CLAN_LENGTH] = {};
		int m_Kills = 0, m_Deaths = 0, m_Unanswered = 0;
	};
	CRival m_aaRivals[NUM_DUMMIES][MAX_CLIENTS] = {};
	int64_t m_aLifeStarted[NUM_DUMMIES] = {};
	int m_aLifeStreak[NUM_DUMMIES] = {};
	float m_CombatCounterBottom = 226.0f;
	struct CCombatCard
	{
		char m_aTitle[64] = {}, m_aName[96] = {}, m_aDetails[128] = {};
		int m_SkinClient = -1;
		char m_aSkinName[MAX_NAME_LENGTH] = {};
		char m_aSkinClan[MAX_CLAN_LENGTH] = {};
		int64_t m_Time = 0;
	};
	CCombatCard m_CombatCard;
	void QueueCombatIsland(const char *pText, int Duration = 3);
	CRival &RivalFor(int Connection, int ClientId);
	void RenderFrozenTees();
	void RenderScoreHud();
	int m_LastLocalClientId = -1;

	void RenderSpectatorHud();
	void RenderWarmupTimer();
	void RenderLocalTime(float x);

	static constexpr float MOVEMENT_INFORMATION_LINE_HEIGHT = 8.0f;

public:
	void NotifyReivUpdate();
	float IslandWidth() const { return m_IslandWidth; }
	bool IslandVisible() const { return m_IslandVisibility > 0.5f; }
	float IslandHeight() const { return m_IslandHeight; }
	CHud();
	int Sizeof() const override { return sizeof(*this); }

	void ResetHudContainers();
	void OnWindowResize() override;
	void OnReset() override;
	void OnRender() override;
	void OnInit() override;
	void OnNewSnapshot() override;

	// DDRace

	void OnMessage(int MsgType, void *pRawMsg) override;
	void OnConfirmedKill(int Victim);
	void RecordCombatCounter(int Connection, bool Kill, bool Suicide);
	void RecordCombatEvent(int Connection, int Opponent, int Weapon, bool Kill, bool Suicide, int Spike, float Distance, bool TrackRival = true);
	void ResetRivals();
	bool DeathRecapActive() const;
	void DrawCombatCard(const CUIRect &Bounds);
	bool NemesisBadge(int ClientId, char *pText, int Size) const;
	void OnConsoleInit() override;
	void OnMapLoad() override;
	void OnStateChange(int NewState, int OldState) override;
	void OnShutdown() override;
	void RenderNinjaBarPos(float x, float y, float Width, float Height, float Progress, float Alpha = 1.0f);

private:
	void RenderRecord();
	void RenderDDRaceEffects();
	float m_TimeCpDiff;
	float m_aPlayerRecord[NUM_DUMMIES];
	float m_FinishTimeDiff;
	int m_DDRaceTime;
	int m_FinishTimeLastReceivedTick;
	int m_TimeCpLastReceivedTick;
	bool m_ShowFinishTime;

	inline float GetMovementInformationBoxHeight();
	inline int GetDigitsIndex(int Value, int Max);

	// Quad Offsets
	int m_aAmmoOffset[NUM_WEAPONS];
	int m_HealthOffset;
	int m_EmptyHealthOffset;
	int m_ArmorOffset;
	int m_EmptyArmorOffset;
	int m_aCursorOffset[NUM_WEAPONS];
	int m_FlagOffset;
	int m_AirjumpOffset;
	int m_AirjumpEmptyOffset;
	int m_aWeaponOffset[NUM_WEAPONS];
	int m_EndlessJumpOffset;
	int m_EndlessHookOffset;
	int m_JetpackOffset;
	int m_TeleportGrenadeOffset;
	int m_TeleportGunOffset;
	int m_TeleportLaserOffset;
	int m_SoloOffset;
	int m_CollisionDisabledOffset;
	int m_HookHitDisabledOffset;
	int m_HammerHitDisabledOffset;
	int m_GunHitDisabledOffset;
	int m_ShotgunHitDisabledOffset;
	int m_GrenadeHitDisabledOffset;
	int m_LaserHitDisabledOffset;
	int m_DeepFrozenOffset;
	int m_LiveFrozenOffset;
	int m_DummyHammerOffset;
	int m_DummyCopyOffset;
	int m_PracticeModeOffset;
	int m_Team0ModeOffset;
	int m_LockModeOffset;
};

#endif
