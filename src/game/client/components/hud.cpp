#include "reiv_island_transition.h"
// Игровой HUD: Dynamic Island, таймеры, FPS, счёт и игровые уведомления.

/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "hud.h"

#include <base/color.h>
#include <base/hash.h>
#include <base/io.h>
#include <base/time.h>

#include <engine/client/ui_layer.h>
#include <engine/console.h>
#include <engine/demo.h>
#include <engine/font_icons.h>
#include <engine/graphics.h>
#include <engine/input.h>
#include <engine/keys.h>
#include <engine/map.h>
#include <engine/shared/config.h>
#include <engine/storage.h>
#include <engine/textrender.h>

#include <generated/client_data.h>
#include <generated/protocol.h>

#include <game/client/animstate.h>
#include <game/client/components/binds.h>
#include <game/client/components/camera.h>
#include <game/client/components/controls.h>
#include <game/client/components/scoreboard.h>
#include <game/client/components/sounds.h>
#include <game/client/components/voting.h>
#include <game/client/gameclient.h>
#include <game/client/lineinput.h>
#include <game/client/prediction/entities/character.h>
#include <game/client/reiv_bay.h>
#include <game/client/reiv_style.h>
#include <game/client/ui_animation.h>
#include <game/client/ui_visibility.h>
#include <game/layers.h>
#include <game/localization.h>

#include <cmath>
#include <cstdio>
#include <cstring>

CHud::CHud()
{
	m_FPSTextContainerIndex.Reset();
	m_DDRaceEffectsTextContainerIndex.Reset();
	m_PlayerAngleTextContainerIndex.Reset();
	m_PlayerPrevAngle = -INFINITY;

	for(int i = 0; i < 2; i++)
	{
		m_aPlayerSpeedTextContainers[i].Reset();
		m_aPlayerPrevSpeed[i] = -INFINITY;
		m_aPlayerPositionContainers[i].Reset();
		m_aPlayerPrevPosition[i] = -INFINITY;
	}
}

void CHud::ResetHudContainers()
{
	for(auto &ScoreInfo : m_aScoreInfo)
	{
		TextRender()->DeleteTextContainer(ScoreInfo.m_OptionalNameTextContainerIndex);
		TextRender()->DeleteTextContainer(ScoreInfo.m_TextRankContainerIndex);
		TextRender()->DeleteTextContainer(ScoreInfo.m_TextScoreContainerIndex);
		Graphics()->DeleteQuadContainer(ScoreInfo.m_RoundRectQuadContainerIndex);

		ScoreInfo.Reset();
	}

	TextRender()->DeleteTextContainer(m_FPSTextContainerIndex);
	TextRender()->DeleteTextContainer(m_DDRaceEffectsTextContainerIndex);
	TextRender()->DeleteTextContainer(m_IslandRaceDigits);
	m_IslandRaceDigitFont = 0.0f;
	TextRender()->DeleteTextContainer(m_PlayerAngleTextContainerIndex);
	m_PlayerPrevAngle = -INFINITY;
	for(int i = 0; i < 2; i++)
	{
		TextRender()->DeleteTextContainer(m_aPlayerSpeedTextContainers[i]);
		m_aPlayerPrevSpeed[i] = -INFINITY;
		TextRender()->DeleteTextContainer(m_aPlayerPositionContainers[i]);
		m_aPlayerPrevPosition[i] = -INFINITY;
	}
}

void CHud::OnWindowResize()
{
	ResetHudContainers();
}

void CHud::OnReset()
{
	ResetRivals();
	m_TimeCpDiff = 0.0f;
	m_IslandFriendsReady = false;
	m_IslandWidth = 0.0f;
	m_IslandRaceTimerVisibility = 0.0f;
	m_IslandRaceTimerCentis = 0;
	m_IslandRunningStartTick = m_IslandFinishedStartTick = -1;
	m_IslandSplit = m_IslandRaceDiff = m_IslandTimerBaseWidth = m_IslandTimerExtraWidth = 0.0f;
	m_IslandTab = 0.0f;
	m_RecordingIndicatorAlpha = 0.0f;
	m_IslandVoteReveal = m_IslandYes = m_IslandNo = 0.0f;
	m_IslandVoteStarted = 0;
	m_IslandSpectatorId = -1;
	m_IslandSpectatorAt = 0;
	m_IslandHeight = 16.0f;
	m_IslandEnteredAt = 0;
	m_IslandVisibility = 0.0f;
	m_IslandStart = ReivStyle::VIOLET;
	m_IslandMiddle = ReivStyle::BLUE;
	m_IslandEnd = ReivStyle::MINT;
	m_IslandSplit = 0.0f;
	m_IslandFps = 0;
	m_IslandFpsFrames = 0;
	m_IslandFpsSample = 0.0f;
	m_IslandFpsTarget = 0.0f;
	m_IslandNotices.clear();
	ReivIsland::Fraction = 0;
	ReivIsland::Rest = {};
	m_IslandNoticeAt = 0;
	m_IslandHaveScore = false;
	for(bool &Online : m_aIslandFriends)
		Online = false;
	m_DDRaceTime = 0;
	m_FinishTimeLastReceivedTick = 0;
	m_TimeCpLastReceivedTick = 0;
	m_ShowFinishTime = false;
	m_aPlayerRecord[0] = -1.0f;
	m_aPlayerRecord[1] = -1.0f;
	m_aPlayerSpeed[0] = 0;
	m_aPlayerSpeed[1] = 0;
	m_aLastPlayerSpeedChange[0] = ESpeedChange::NONE;
	m_aLastPlayerSpeedChange[1] = ESpeedChange::NONE;
	m_LastSpectatorCountTick = 0;

	ResetHudContainers();
}

void CHud::OnInit()
{
	if(IOHANDLE File = Storage()->OpenFile("reiv-combat-v1.txt", IOFLAG_READ, IStorage::TYPE_SAVE))
	{
		char aData[192] = {};
		const unsigned Size = io_read(File, aData, sizeof(aData) - 1);
		io_close(File);
		auto &Main = m_aCombatCounters[0].m_Lifetime;
		auto &Dummy = m_aCombatCounters[1].m_Lifetime;
		unsigned long long aValues[7] = {};
		if(Size < sizeof(aData) - 1 && std::sscanf(aData, "%llu %llu %llu %llu %llu %llu %llu",
						       &aValues[0], &aValues[1], &aValues[2], &aValues[3], &aValues[4], &aValues[5], &aValues[6]) >= 6)
		{
			Main = {aValues[0], aValues[1], aValues[2]};
			Dummy = {aValues[3], aValues[4], aValues[5]};
		}
	}
	OnReset();

	Graphics()->SetColor(1.0, 1.0, 1.0, 1.0);

	m_HudQuadContainerIndex = Graphics()->CreateQuadContainer(false);
	Graphics()->QuadsSetSubset(0, 0, 1, 1);
	PrepareAmmoHealthAndArmorQuads();

	// all cursors for the different weapons
	for(int i = 0; i < NUM_WEAPONS; ++i)
	{
		float ScaleX, ScaleY;
		Graphics()->GetSpriteScale(g_pData->m_Weapons.m_aId[i].m_pSpriteCursor, ScaleX, ScaleY);
		m_aCursorOffset[i] = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 64.f * ScaleX, 64.f * ScaleY);
	}

	// the flags
	m_FlagOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 8.f, 16.f);

	PreparePlayerStateQuads();

	Graphics()->QuadContainerUpload(m_HudQuadContainerIndex);
}

void CHud::RenderGameTimer()
{
	float Half = m_Width / 2.0f;

	if(!(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_SUDDENDEATH))
	{
		char aBuf[32];
		int Time = 0;
		if(GameClient()->m_Snap.m_pGameInfoObj->m_TimeLimit && (GameClient()->m_Snap.m_pGameInfoObj->m_WarmupTimer <= 0))
		{
			Time = GameClient()->m_Snap.m_pGameInfoObj->m_TimeLimit * 60 - ((Client()->GameTick(g_Config.m_ClDummy) - GameClient()->m_Snap.m_pGameInfoObj->m_RoundStartTick) / Client()->GameTickSpeed());

			if(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER)
				Time = 0;
		}
		else if(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_RACETIME)
		{
			// The Warmup timer is negative in this case to make sure that incompatible clients will not see a warmup timer
			Time = (Client()->GameTick(g_Config.m_ClDummy) + GameClient()->m_Snap.m_pGameInfoObj->m_WarmupTimer) / Client()->GameTickSpeed();
		}
		else
		{
			Time = (Client()->GameTick(g_Config.m_ClDummy) - GameClient()->m_Snap.m_pGameInfoObj->m_RoundStartTick) / Client()->GameTickSpeed();
		}

		str_time((int64_t)Time * 100, ETimeFormat::DAYS, aBuf, sizeof(aBuf));
		float FontSize = 10.0f;
		static float s_TextWidthM = TextRender()->TextWidth(FontSize, "00:00", -1, -1.0f);
		static float s_TextWidthH = TextRender()->TextWidth(FontSize, "00:00:00", -1, -1.0f);
		static float s_TextWidth0D = TextRender()->TextWidth(FontSize, "0d 00:00:00", -1, -1.0f);
		static float s_TextWidth00D = TextRender()->TextWidth(FontSize, "00d 00:00:00", -1, -1.0f);
		static float s_TextWidth000D = TextRender()->TextWidth(FontSize, "000d 00:00:00", -1, -1.0f);
		float w = Time >= 3600 * 24 * 100 ? s_TextWidth000D : (Time >= 3600 * 24 * 10 ? s_TextWidth00D : (Time >= 3600 * 24 ? s_TextWidth0D : (Time >= 3600 ? s_TextWidthH : s_TextWidthM)));
		// last 60 sec red, last 10 sec blink
		if(GameClient()->m_Snap.m_pGameInfoObj->m_TimeLimit && Time <= 60 && (GameClient()->m_Snap.m_pGameInfoObj->m_WarmupTimer <= 0))
		{
			float Alpha = Time <= 10 && (2 * time() / time_freq()) % 2 ? 0.5f : 1.0f;
			TextRender()->TextColor(1.0f, 0.25f, 0.25f, Alpha);
		}
		TextRender()->Text(Half - w / 2, 2, FontSize, aBuf, -1.0f);
		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 1.0f);
	}
}

void CHud::RenderPauseNotification()
{
	if(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_PAUSED &&
		!(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER))
	{
		const char *pText = Localize("Game paused");
		float FontSize = 20.0f;
		float w = TextRender()->TextWidth(FontSize, pText, -1, -1.0f);
		TextRender()->Text(150.0f * Graphics()->ScreenAspect() + -w / 2.0f, 50.0f, FontSize, pText, -1.0f);
	}
}

void CHud::RenderSuddenDeath()
{
	if(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_SUDDENDEATH)
	{
		float Half = m_Width / 2.0f;
		const char *pText = Localize("Sudden Death");
		float FontSize = 12.0f;
		float w = TextRender()->TextWidth(FontSize, pText, -1, -1.0f);
		TextRender()->Text(Half - w / 2, 2, FontSize, pText, -1.0f);
	}
}

void CHud::RenderScoreHud()
{
	// render small score hud
	if(!(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER))
	{
		float StartY = 229.0f; // the height of this display is 56, so EndY is 285

		const float ScoreSingleBoxHeight = 18.0f;

		bool ForceScoreInfoInit = !m_aScoreInfo[0].m_Initialized || !m_aScoreInfo[1].m_Initialized;
		m_aScoreInfo[0].m_Initialized = m_aScoreInfo[1].m_Initialized = true;

		if(GameClient()->IsTeamPlay() && GameClient()->m_Snap.m_pGameDataObj)
		{
			char aScoreTeam[2][16];
			str_format(aScoreTeam[TEAM_RED], sizeof(aScoreTeam[TEAM_RED]), "%d", GameClient()->m_Snap.m_pGameDataObj->m_TeamscoreRed);
			str_format(aScoreTeam[TEAM_BLUE], sizeof(aScoreTeam[TEAM_BLUE]), "%d", GameClient()->m_Snap.m_pGameDataObj->m_TeamscoreBlue);

			bool aRecreateTeamScore[2] = {str_comp(aScoreTeam[0], m_aScoreInfo[0].m_aScoreText) != 0, str_comp(aScoreTeam[1], m_aScoreInfo[1].m_aScoreText) != 0};

			const int aFlagCarrier[2] = {
				GameClient()->m_Snap.m_pGameDataObj->m_FlagCarrierRed,
				GameClient()->m_Snap.m_pGameDataObj->m_FlagCarrierBlue};

			bool RecreateRect = ForceScoreInfoInit;
			for(int t = 0; t < 2; t++)
			{
				if(aRecreateTeamScore[t])
				{
					m_aScoreInfo[t].m_ScoreTextWidth = TextRender()->TextWidth(14.0f, aScoreTeam[t == 0 ? TEAM_RED : TEAM_BLUE], -1, -1.0f);
					str_copy(m_aScoreInfo[t].m_aScoreText, aScoreTeam[t == 0 ? TEAM_RED : TEAM_BLUE]);
					RecreateRect = true;
				}
			}

			static float s_TextWidth100 = TextRender()->TextWidth(14.0f, "100", -1, -1.0f);
			float ScoreWidthMax = std::max({m_aScoreInfo[0].m_ScoreTextWidth, m_aScoreInfo[1].m_ScoreTextWidth, s_TextWidth100});
			float Split = 3.0f;
			float ImageSize = (GameClient()->m_Snap.m_pGameInfoObj->m_GameFlags & GAMEFLAG_FLAGS) ? 16.0f : Split;
			for(int t = 0; t < 2; t++)
			{
				// draw box
				if(RecreateRect)
				{
					Graphics()->DeleteQuadContainer(m_aScoreInfo[t].m_RoundRectQuadContainerIndex);

					if(t == 0)
						Graphics()->SetColor(0.975f, 0.17f, 0.17f, 0.3f);
					else
						Graphics()->SetColor(0.17f, 0.46f, 0.975f, 0.3f);
					m_aScoreInfo[t].m_RoundRectQuadContainerIndex = Graphics()->CreateRectQuadContainer(m_Width - ScoreWidthMax - ImageSize - 2 * Split, StartY + t * 20, ScoreWidthMax + ImageSize + 2 * Split, ScoreSingleBoxHeight, 5.0f, IGraphics::CORNER_L);
				}
				Graphics()->TextureClear();
				Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
				if(g_Config.m_ClReivMenus)
				{
					const CUIRect Team{m_Width - ScoreWidthMax - ImageSize - 2 * Split - 4, StartY + t * 20, ScoreWidthMax + ImageSize + 2 * Split + 4, ScoreSingleBoxHeight};
					ReivStyle::Bay::Panel(Team, 1, 5);
					Team.Draw((t ? ReivStyle::BLUE : ColorRGBA(0xFF8075)).WithAlpha(0.18f), IGraphics::CORNER_ALL, 5);
				}
				else if(m_aScoreInfo[t].m_RoundRectQuadContainerIndex != -1)
					Graphics()->RenderQuadContainer(m_aScoreInfo[t].m_RoundRectQuadContainerIndex, -1);

				// draw score
				if(aRecreateTeamScore[t])
				{
					CTextCursor Cursor;
					Cursor.SetPosition(vec2(m_Width - ScoreWidthMax + (ScoreWidthMax - m_aScoreInfo[t].m_ScoreTextWidth) / 2 - Split, StartY + t * 20 + (18.f - 14.f) / 2.f));
					Cursor.m_FontSize = 14.0f;
					TextRender()->RecreateTextContainer(m_aScoreInfo[t].m_TextScoreContainerIndex, &Cursor, aScoreTeam[t]);
				}
				if(m_aScoreInfo[t].m_TextScoreContainerIndex.Valid())
				{
					ColorRGBA TColor(1.f, 1.f, 1.f, 1.f);
					ColorRGBA TOutlineColor(0.f, 0.f, 0.f, 0.3f);
					TextRender()->RenderTextContainer(m_aScoreInfo[t].m_TextScoreContainerIndex, TColor, TOutlineColor);
				}

				if(GameClient()->m_Snap.m_pGameInfoObj->m_GameFlags & GAMEFLAG_FLAGS)
				{
					int BlinkTimer = (GameClient()->m_aFlagDropTick[t] != 0 &&
								 (Client()->GameTick(g_Config.m_ClDummy) - GameClient()->m_aFlagDropTick[t]) / Client()->GameTickSpeed() >= 25) ?
								 10 :
								 20;
					if(aFlagCarrier[t] == FLAG_ATSTAND || (aFlagCarrier[t] == FLAG_TAKEN && ((Client()->GameTick(g_Config.m_ClDummy) / BlinkTimer) & 1)))
					{
						// draw flag
						Graphics()->TextureSet(t == 0 ? GameClient()->m_GameSkin.m_SpriteFlagRed : GameClient()->m_GameSkin.m_SpriteFlagBlue);
						Graphics()->SetColor(1.f, 1.f, 1.f, 1.f);
						Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_FlagOffset, m_Width - ScoreWidthMax - ImageSize, StartY + 1.0f + t * 20);
					}
					else if(aFlagCarrier[t] >= 0)
					{
						// draw name of the flag holder
						int Id = aFlagCarrier[t] % MAX_CLIENTS;
						const char *pName = GameClient()->ReivDisplayName(Id);
						if(str_comp(pName, m_aScoreInfo[t].m_aPlayerNameText) != 0 || RecreateRect)
						{
							str_copy(m_aScoreInfo[t].m_aPlayerNameText, pName);

							float w = TextRender()->TextWidth(8.0f, pName, -1, -1.0f);

							CTextCursor Cursor;
							Cursor.SetPosition(vec2(std::min(m_Width - w - 1.0f, m_Width - ScoreWidthMax - ImageSize - 2 * Split), StartY + (t + 1) * 20.0f - 2.0f));
							Cursor.m_FontSize = 8.0f;
							TextRender()->RecreateTextContainer(m_aScoreInfo[t].m_OptionalNameTextContainerIndex, &Cursor, pName);
						}

						if(m_aScoreInfo[t].m_OptionalNameTextContainerIndex.Valid())
						{
							ColorRGBA TColor(1.f, 1.f, 1.f, 1.f);
							ColorRGBA TOutlineColor(0.f, 0.f, 0.f, 0.3f);
							TextRender()->RenderTextContainer(m_aScoreInfo[t].m_OptionalNameTextContainerIndex, TColor, TOutlineColor);
						}

						// draw tee of the flag holder
						CTeeRenderInfo TeeInfo = GameClient()->m_aClients[Id].m_RenderInfo;
						TeeInfo.m_Size = ScoreSingleBoxHeight;

						RenderTools()->RenderIdleTeeAtCenter(&TeeInfo, vec2(m_Width - ScoreWidthMax - TeeInfo.m_Size / 2 - Split, StartY + (t * 20) + ScoreSingleBoxHeight / 2.0f));
					}
				}
				StartY += 8.0f;
			}
		}
		else
		{
			int Local = -1;
			int aPos[2] = {1, 2};
			const CNetObj_PlayerInfo *apPlayerInfo[2] = {nullptr, nullptr};
			int i = 0;
			for(int t = 0; t < 2 && i < MAX_CLIENTS && GameClient()->m_Snap.m_apInfoByScore[i]; ++i)
			{
				if(GameClient()->m_Snap.m_apInfoByScore[i]->m_Team != TEAM_SPECTATORS)
				{
					apPlayerInfo[t] = GameClient()->m_Snap.m_apInfoByScore[i];
					if(apPlayerInfo[t]->m_ClientId == GameClient()->m_Snap.m_LocalClientId)
						Local = t;
					++t;
				}
			}
			// search local player info if not a spectator, nor within top2 scores
			if(Local == -1 && GameClient()->m_Snap.m_pLocalInfo && GameClient()->m_Snap.m_pLocalInfo->m_Team != TEAM_SPECTATORS)
			{
				for(; i < MAX_CLIENTS && GameClient()->m_Snap.m_apInfoByScore[i]; ++i)
				{
					if(GameClient()->m_Snap.m_apInfoByScore[i]->m_Team != TEAM_SPECTATORS)
						++aPos[1];
					if(GameClient()->m_Snap.m_apInfoByScore[i]->m_ClientId == GameClient()->m_Snap.m_LocalClientId)
					{
						apPlayerInfo[1] = GameClient()->m_Snap.m_apInfoByScore[i];
						Local = 1;
						break;
					}
				}
			}
			char aScore[2][16];
			for(int t = 0; t < 2; ++t)
			{
				if(apPlayerInfo[t])
				{
					if(Client()->IsSixup() && GameClient()->m_Snap.m_pGameInfoObj->m_GameFlags & protocol7::GAMEFLAG_RACE)
					{
						str_time(absolute(static_cast<int64_t>(apPlayerInfo[t]->m_Score)) / 10, ETimeFormat::MINS_CENTISECS, aScore[t], sizeof(aScore[t]));
					}
					else if(GameClient()->m_GameInfo.m_TimeScore)
					{
						const CGameClient::CClientData &ClientData = GameClient()->m_aClients[apPlayerInfo[t]->m_ClientId];
						if(GameClient()->m_ReceivedDDNetPlayerFinishTimes && ClientData.m_FinishTimeSeconds != FinishTime::NOT_FINISHED_MILLIS)
						{
							const int64_t TimeMillis = static_cast<int64_t>(ClientData.m_FinishTimeSeconds) * 1000 + ClientData.m_FinishTimeMillis % 1000;
							str_time(TimeMillis / 10, ETimeFormat::HOURS, aScore[t], sizeof(aScore[t]));
						}
						else if(apPlayerInfo[t]->m_Score != FinishTime::NOT_FINISHED_TIMESCORE)
						{
							str_time(absolute(static_cast<int64_t>(apPlayerInfo[t]->m_Score)) * 100, ETimeFormat::HOURS, aScore[t], sizeof(aScore[t]));
						}
						else
						{
							aScore[t][0] = 0;
						}
					}
					else
					{
						str_format(aScore[t], sizeof(aScore[t]), "%d", apPlayerInfo[t]->m_Score);
					}
				}
				else
				{
					aScore[t][0] = 0;
				}
			}

			if(g_Config.m_ClReivMenus)
			{
				constexpr float EdgeInset = 9.0f;
				const float RowHeight = 21;
				const float Width = 112;
				const float X = m_Width - Width - EdgeInset;
				const int Rows = (apPlayerInfo[0] != nullptr) + (apPlayerInfo[1] != nullptr);
				if(!Rows)
					return;
				const float Y = m_Height - EdgeInset - Rows * RowHeight - 4;
				const CUIRect Board{X, Y, Width, Rows * RowHeight + 4};
				Graphics()->TextureClear();
				ReivStyle::Bay::Panel(Board, 1, 6);
				m_CombatCounterBottom = Y - 4;
				int DisplayRow = 0;
				for(int Index = 0; Index < 2; ++Index)
				{
					if(!apPlayerInfo[Index])
						continue;
					const int Id = apPlayerInfo[Index]->m_ClientId;
					if(Id < 0 || Id >= MAX_CLIENTS)
						continue;
					const CUIRect Card{X + 2, Y + 2 + DisplayRow++ * RowHeight, Width - 4, RowHeight};
					const bool Local = Id == GameClient()->m_Snap.m_LocalClientId;
					Graphics()->TextureClear();
					if(Local)
						Card.Draw(ColorRGBA(0x29404F), IGraphics::CORNER_ALL, 4);
					TextRender()->TextColor(Local ? ReivStyle::Bay::Accent : ReivStyle::MUTED);
					char aRank[16];
					str_format(aRank, sizeof(aRank), "%d.", aPos[Index]);
					TextRender()->Text(X + 5, Card.y + 7, 6.5f, aRank, -1);
					TextRender()->TextColor(TextRender()->DefaultTextColor());
					CTeeRenderInfo Tee = GameClient()->m_aClients[Id].m_RenderInfo;
					Tee.m_Size = 15.0f;
					RenderTools()->RenderIdleTeeAtCenter(&Tee, vec2(X + 26, Card.Center().y));
					const char *pName = GameClient()->ReivDisplayName(Id);
					CTextCursor NameCursor;
					const float ScoreWidth = TextRender()->TextWidth(7.0f, aScore[Index]);
					const float ScoreFont = 7 * std::min(1.0f, 42.0f / std::max(ScoreWidth, 1.0f));
					const float ScoreX = X + Width - 7 - TextRender()->TextWidth(ScoreFont, aScore[Index]);
					NameCursor.SetPosition({X + 36, Card.y + 7});
					NameCursor.m_FontSize = 6.5f;
					NameCursor.m_LineWidth = ScoreX - X - 39;
					NameCursor.m_MaxLines = 1;
					NameCursor.m_Flags = TEXTFLAG_RENDER | TEXTFLAG_ELLIPSIS_AT_END;
					TextRender()->TextEx(&NameCursor, pName);
					TextRender()->TextColor(Local ? ReivStyle::Bay::Accent : ReivStyle::TEXT);
					TextRender()->Text(ScoreX, Card.Center().y - ScoreFont / 2, ScoreFont, aScore[Index], -1);
					TextRender()->TextColor(TextRender()->DefaultTextColor());
				}
				return;
			}
			bool RecreateScores = str_comp(aScore[0], m_aScoreInfo[0].m_aScoreText) != 0 || str_comp(aScore[1], m_aScoreInfo[1].m_aScoreText) != 0 || m_LastLocalClientId != GameClient()->m_Snap.m_LocalClientId;
			m_LastLocalClientId = GameClient()->m_Snap.m_LocalClientId;

			bool RecreateRect = ForceScoreInfoInit;
			for(int t = 0; t < 2; t++)
			{
				if(RecreateScores)
				{
					m_aScoreInfo[t].m_ScoreTextWidth = TextRender()->TextWidth(14.0f, aScore[t], -1, -1.0f);
					str_copy(m_aScoreInfo[t].m_aScoreText, aScore[t]);
					RecreateRect = true;
				}

				if(apPlayerInfo[t])
				{
					int Id = apPlayerInfo[t]->m_ClientId;
					if(Id >= 0 && Id < MAX_CLIENTS)
					{
						const char *pName = GameClient()->ReivDisplayName(Id);
						if(str_comp(pName, m_aScoreInfo[t].m_aPlayerNameText) != 0)
							RecreateRect = true;
					}
				}
				else
				{
					if(m_aScoreInfo[t].m_aPlayerNameText[0] != 0)
						RecreateRect = true;
				}

				char aBuf[16];
				str_format(aBuf, sizeof(aBuf), "%d.", aPos[t]);
				if(str_comp(aBuf, m_aScoreInfo[t].m_aRankText) != 0)
					RecreateRect = true;
			}

			static float s_TextWidth10 = TextRender()->TextWidth(14.0f, "10", -1, -1.0f);
			float ScoreWidthMax = std::max({m_aScoreInfo[0].m_ScoreTextWidth, m_aScoreInfo[1].m_ScoreTextWidth, s_TextWidth10});
			float Split = 3.0f, ImageSize = 16.0f, PosSize = 16.0f;

			for(int t = 0; t < 2; t++)
			{
				// draw box
				if(RecreateRect)
				{
					Graphics()->DeleteQuadContainer(m_aScoreInfo[t].m_RoundRectQuadContainerIndex);

					if(t == Local)
						Graphics()->SetColor(1.0f, 1.0f, 1.0f, 0.25f);
					else
						Graphics()->SetColor(0.0f, 0.0f, 0.0f, 0.25f);
					m_aScoreInfo[t].m_RoundRectQuadContainerIndex = Graphics()->CreateRectQuadContainer(m_Width - ScoreWidthMax - ImageSize - 2 * Split - PosSize, StartY + t * 20, ScoreWidthMax + ImageSize + 2 * Split + PosSize, ScoreSingleBoxHeight, 5.0f, IGraphics::CORNER_L);
				}
				Graphics()->TextureClear();
				Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
				if(m_aScoreInfo[t].m_RoundRectQuadContainerIndex != -1)
					Graphics()->RenderQuadContainer(m_aScoreInfo[t].m_RoundRectQuadContainerIndex, -1);

				if(RecreateScores)
				{
					CTextCursor Cursor;
					Cursor.SetPosition(vec2(m_Width - ScoreWidthMax + (ScoreWidthMax - m_aScoreInfo[t].m_ScoreTextWidth) - Split, StartY + t * 20 + (18.f - 14.f) / 2.f));
					Cursor.m_FontSize = 14.0f;
					TextRender()->RecreateTextContainer(m_aScoreInfo[t].m_TextScoreContainerIndex, &Cursor, aScore[t]);
				}
				// draw score
				if(m_aScoreInfo[t].m_TextScoreContainerIndex.Valid())
				{
					ColorRGBA TColor(1.f, 1.f, 1.f, 1.f);
					ColorRGBA TOutlineColor(0.f, 0.f, 0.f, 0.3f);
					TextRender()->RenderTextContainer(m_aScoreInfo[t].m_TextScoreContainerIndex, TColor, TOutlineColor);
				}

				if(apPlayerInfo[t])
				{
					// draw name
					int Id = apPlayerInfo[t]->m_ClientId;
					if(Id >= 0 && Id < MAX_CLIENTS)
					{
						const char *pName = GameClient()->ReivDisplayName(Id);
						if(RecreateRect)
						{
							str_copy(m_aScoreInfo[t].m_aPlayerNameText, pName);

							CTextCursor Cursor;
							Cursor.SetPosition(vec2(std::min(m_Width - TextRender()->TextWidth(8.0f, pName) - 1.0f, m_Width - ScoreWidthMax - ImageSize - 2 * Split - PosSize), StartY + (t + 1) * 20.0f - 2.0f));
							Cursor.m_FontSize = 8.0f;
							TextRender()->RecreateTextContainer(m_aScoreInfo[t].m_OptionalNameTextContainerIndex, &Cursor, pName);
						}

						if(m_aScoreInfo[t].m_OptionalNameTextContainerIndex.Valid())
						{
							ColorRGBA TColor(1.f, 1.f, 1.f, 1.f);
							ColorRGBA TOutlineColor(0.f, 0.f, 0.f, 0.3f);
							TextRender()->RenderTextContainer(m_aScoreInfo[t].m_OptionalNameTextContainerIndex, TColor, TOutlineColor);
						}

						// draw tee
						CTeeRenderInfo TeeInfo = GameClient()->m_aClients[Id].m_RenderInfo;
						TeeInfo.m_Size = ScoreSingleBoxHeight;

						RenderTools()->RenderIdleTeeAtCenter(&TeeInfo, vec2(m_Width - ScoreWidthMax - TeeInfo.m_Size / 2 - Split, StartY + (t * 20) + ScoreSingleBoxHeight / 2.0f));
					}
				}
				else
				{
					m_aScoreInfo[t].m_aPlayerNameText[0] = 0;
				}

				// draw position
				char aBuf[16];
				str_format(aBuf, sizeof(aBuf), "%d.", aPos[t]);
				if(RecreateRect)
				{
					str_copy(m_aScoreInfo[t].m_aRankText, aBuf);

					CTextCursor Cursor;
					Cursor.SetPosition(vec2(m_Width - ScoreWidthMax - ImageSize - Split - PosSize, StartY + t * 20 + (18.f - 10.f) / 2.f));
					Cursor.m_FontSize = 10.0f;
					TextRender()->RecreateTextContainer(m_aScoreInfo[t].m_TextRankContainerIndex, &Cursor, aBuf);
				}
				if(m_aScoreInfo[t].m_TextRankContainerIndex.Valid())
				{
					ColorRGBA TColor(1.f, 1.f, 1.f, 1.f);
					ColorRGBA TOutlineColor(0.f, 0.f, 0.f, 0.3f);
					TextRender()->RenderTextContainer(m_aScoreInfo[t].m_TextRankContainerIndex, TColor, TOutlineColor);
				}

				StartY += 8.0f;
			}
		}
	}
}

void CHud::RenderWarmupTimer()
{
	if(GameClient()->m_Snap.m_pGameInfoObj->m_WarmupTimer <= 0 ||
		(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_RACETIME) != 0)
	{
		return;
	}

	const float FontSize = 20.0f;
	const char *pTitle = Localize("Warmup");
	TextRender()->Text(150.0f * Graphics()->ScreenAspect() - TextRender()->TextWidth(FontSize, pTitle) / 2.0f, 50.0f, FontSize, pTitle);

	const int Seconds = GameClient()->m_Snap.m_pGameInfoObj->m_WarmupTimer / Client()->GameTickSpeed();
	char aWarmupTime[16];
	float TextWidth;
	if(Seconds < 5)
	{
		str_format(aWarmupTime, sizeof(aWarmupTime), "%d.%d", Seconds, (GameClient()->m_Snap.m_pGameInfoObj->m_WarmupTimer * 10 / Client()->GameTickSpeed()) % 10);
		TextWidth = TextRender()->TextWidth(FontSize, "0.0"); // Calculate width with fixed string to avoid slight changes when using aWarmupTime
	}
	else
	{
		str_format(aWarmupTime, sizeof(aWarmupTime), "%d", Seconds);
		TextWidth = TextRender()->TextWidth(FontSize, aWarmupTime);
	}
	TextRender()->Text(150.0f * Graphics()->ScreenAspect() - TextWidth / 2.0f, 75.0f, FontSize, aWarmupTime);
}

void CHud::RenderTextInfo()
{
	int Showfps = g_Config.m_ClShowfps;
#if defined(CONF_VIDEORECORDER)
	if(IVideo::Current())
		Showfps = 0;
#endif
	if(Showfps)
	{
		char aBuf[16];
		const int FramesPerSecond = round_to_int(1.0f / Client()->FrameTimeAverage());
		str_format(aBuf, sizeof(aBuf), "%d", FramesPerSecond);

		static float s_TextWidth0 = TextRender()->TextWidth(12.f, "0", -1, -1.0f);
		static float s_TextWidth00 = TextRender()->TextWidth(12.f, "00", -1, -1.0f);
		static float s_TextWidth000 = TextRender()->TextWidth(12.f, "000", -1, -1.0f);
		static float s_TextWidth0000 = TextRender()->TextWidth(12.f, "0000", -1, -1.0f);
		static float s_TextWidth00000 = TextRender()->TextWidth(12.f, "00000", -1, -1.0f);
		static const float s_aTextWidth[5] = {s_TextWidth0, s_TextWidth00, s_TextWidth000, s_TextWidth0000, s_TextWidth00000};

		int DigitIndex = GetDigitsIndex(FramesPerSecond, 4);

		CTextCursor Cursor;
		Cursor.SetPosition(vec2(m_Width - 10 - s_aTextWidth[DigitIndex], 5));
		Cursor.m_FontSize = 12.0f;
		auto OldFlags = TextRender()->GetRenderFlags();
		TextRender()->SetRenderFlags(OldFlags | TEXT_RENDER_FLAG_ONE_TIME_USE);
		if(m_FPSTextContainerIndex.Valid())
			TextRender()->RecreateTextContainerSoft(m_FPSTextContainerIndex, &Cursor, aBuf);
		else
			TextRender()->CreateTextContainer(m_FPSTextContainerIndex, &Cursor, "0");
		TextRender()->SetRenderFlags(OldFlags);
		if(m_FPSTextContainerIndex.Valid())
		{
			TextRender()->RenderTextContainer(m_FPSTextContainerIndex, TextRender()->DefaultTextColor(), TextRender()->DefaultTextOutlineColor());
		}
	}
	if(g_Config.m_ClShowpred && Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		char aBuf[64];
		str_format(aBuf, sizeof(aBuf), "%d", Client()->GetPredictionTime());
		TextRender()->Text(m_Width - 10 - TextRender()->TextWidth(12, aBuf, -1, -1.0f), Showfps ? 20 : 5, 12, aBuf, -1.0f);
	}
}

void CHud::NotifyReivUpdate()
{
	if(!m_IslandNotices.empty() && m_IslandNotices.front().m_ReivUpdate)
		return;
	if(m_IslandNotices.size() >= 32)
		m_IslandNotices.pop_back();
	m_IslandNotices.emplace_front().m_ReivUpdate = true;
	m_IslandNoticeAt = 0;
}

void CHud::QueueIslandPetLevelNotice(int Level)
{
	if(Level > 0 && m_IslandNotices.size() < 32)
		m_IslandNotices.emplace_back().m_PetLevel = Level;
}

void CHud::QueueIslandNotice(const char *pName, int Streak)
{
	const int64_t Now = time_get();
	const bool KillNotice = Streak != 0;
	for(auto It = m_IslandNotices.rbegin(); It != m_IslandNotices.rend(); ++It)
	{
		if(It->m_CombatDuration || It->m_ReivUpdate || It->m_FriendRequest || It->m_PetLevel || (It->m_Streak != 0) != KillNotice)
			continue;
		str_copy(It->m_aName, pName);
		It->m_Streak = Streak;
		It->m_ScoreDelta = 0;
		It->m_At = Now;
		if(&*It == &m_IslandNotices.front())
			m_IslandNoticeAt = Now;
		return;
	}
	if(m_IslandNotices.size() >= 32)
		return;
	SIslandNotice &Notice = m_IslandNotices.emplace_back();
	str_copy(Notice.m_aName, pName);
	Notice.m_Streak = Streak;
	Notice.m_At = Now;
}

// Выбор содержимого Dynamic Island, расчёт размеров и отрисовка.
void CHud::RenderIslandRaceDigits(const char *pTime, float Font, float X, float Y, float Width, float Alpha)
{
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	// Match the text renderer's pixel scale, including animated UI layers.
	const vec2 Scale = Graphics()->ScreenSize() / Graphics()->GetScreen().Size() / UiLayer::Scale;
	const bool MetricsChanged = m_IslandRaceDigitFont != Font || m_IslandRaceDigitScale != Scale;
	if(MetricsChanged)
	{
		m_IslandRaceDigitFont = Font;
		m_IslandRaceDigitScale = Scale;
		m_aIslandRaceGlyphWidths.fill(-1.0f);
	}
	if(!m_IslandRaceDigits.Valid() || MetricsChanged || str_comp(m_aIslandRaceDigits, pTime) != 0)
	{
		str_copy(m_aIslandRaceDigits, pTime);
		TextRender()->DeleteTextContainer(m_IslandRaceDigits);
		const auto Flags = TextRender()->GetRenderFlags();
		TextRender()->SetRenderFlags(TEXT_RENDER_FLAG_NO_AUTOMATIC_QUAD_UPLOAD | TEXT_RENDER_FLAG_NO_PIXEL_ALIGNMENT);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
		float Next = 0.0f;
		for(const char *pDigit = pTime; *pDigit; ++pDigit)
		{
			// The timer uses only ten digits and two separators. Measure each
			// once per font/scale instead of creating a temporary text container
			// for every character on every centisecond update.
			const int Index = *pDigit >= '0' && *pDigit <= '9' ? *pDigit - '0' : *pDigit == ':' ? 10 : *pDigit == '.' ? 11 : -1;
			float Glyph;
			if(Index < 0)
				Glyph = TextRender()->TextWidth(Font, pDigit, 1);
			else
			{
				float &CachedWidth = m_aIslandRaceGlyphWidths[Index];
				if(CachedWidth < 0.0f)
					CachedWidth = TextRender()->TextWidth(Font, pDigit, 1);
				Glyph = CachedWidth;
			}
			const float Cell = *pDigit == ':' || *pDigit == '.' ? Font * 0.34f : Font * 0.73f;
			CTextCursor Cursor;
			Cursor.SetPosition(vec2(Next + (Cell - Glyph) * 0.5f, 0.0f));
			Cursor.m_FontSize = Font;
			TextRender()->CreateOrAppendTextContainer(m_IslandRaceDigits, &Cursor, pDigit, 1);
			Next += Cell;
		}
		if(m_IslandRaceDigits.Valid())
			TextRender()->UploadTextContainer(m_IslandRaceDigits);
		TextRender()->SetRenderFlags(Flags);
		m_IslandRaceDigitWidth = Next;
	}
	if(m_IslandRaceDigits.Valid())
		TextRender()->RenderTextContainer(m_IslandRaceDigits, ColorRGBA(1.0f, 1.0f, 1.0f, Alpha),
			ColorRGBA(1.0f, 1.0f, 1.0f, 0.16f * Alpha), X + (Width - m_IslandRaceDigitWidth) * 0.5f, Y);
}

void CHud::RenderRecordingIndicators()
{
	const bool Visible = GameClient()->m_Scoreboard.IsActive() && !GameClient()->m_Menus.IsActive();
	const float Frame = std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f);
	m_RecordingIndicatorAlpha = UiAnimation::Visibility(m_RecordingIndicatorAlpha, Visible, Frame);
	if(m_RecordingIndicatorAlpha < 0.01f)
		return;
	const int aRecorders[] = {RECORDER_AUTO, RECORDER_MANUAL};
	const char *apLabels[] = {"AUTO", "REC"};
	const bool aShown[] = {
		g_Config.m_ClIslandAuto && GameClient()->DemoRecorder(RECORDER_AUTO)->IsRecording(),
		g_Config.m_ClIslandManual && GameClient()->DemoRecorder(RECORDER_MANUAL)->IsRecording(),
	};
	const int Rows = aShown[0] + aShown[1];
	if(!Rows)
		return;
	const float Alpha = m_RecordingIndicatorAlpha;
	const CUIRect Panel{m_Width - 70.0f + (1.0f - Alpha) * 5.0f, 7.0f, 64.0f, 5.0f + Rows * 10.0f};
	float Y = Panel.y + 2.5f;
	TextRender()->TextColor(ReivStyle::TEXT.WithAlpha(Alpha));
	for(int Index = 0; Index < 2; ++Index)
	{
		if(!aShown[Index])
			continue;
		char aTime[24], aLabel[48];
		str_time(100LL * GameClient()->DemoRecorder(aRecorders[Index])->Length(), ETimeFormat::HOURS, aTime, sizeof(aTime));
		str_format(aLabel, sizeof(aLabel), "%s  %s", apLabels[Index], aTime);
		ReivStyle::DrawIslandRecordingDot(Graphics(), {Panel.x + 6.0f, Y + 4.0f}, 0.75f, time_get(), Alpha);
		TextRender()->Text(Panel.x + 11.0f, Y, 7.5f, aLabel, -1.0f);
		Y += 10.0f;
	}
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CHud::RenderStatusIsland()
{
	const auto Now = time_get();
	if(!g_Config.m_ClStatusIsland || GameClient()->m_Menus.IsActive())
		return;
	const float Frame = std::clamp(Client()->RenderFrameTime(), 0.0001f, 0.1f);
	if(!m_IslandEnteredAt)
		m_IslandEnteredAt = Now;
	if(Client()->RenderFrameTime() > 0.0f)
	{
		m_IslandFpsSample += Client()->RenderFrameTime();
		++m_IslandFpsFrames;
		if(m_IslandFpsSample >= 0.10f)
		{
			const float SampleFps = m_IslandFpsFrames / m_IslandFpsSample;
			// Подхватываем новые пики сразу, одиночные просадки отпускаем медленнее.
			m_IslandFpsTarget = std::max(SampleFps, mix(m_IslandFpsTarget, SampleFps,
									UiAnimation::Approach(m_IslandFpsSample, 2.0f)));
			m_IslandFpsFrames = 0;
			m_IslandFpsSample = 0.0f;
		}
	}
	m_IslandFps = m_IslandFps == 0.0f ? m_IslandFpsTarget :
					    mix(m_IslandFps, m_IslandFpsTarget, UiAnimation::Approach(Frame, 2.5f));
	for(int Id = 0; Id < MAX_CLIENTS; ++Id)
	{
		const auto &Player = GameClient()->m_aClients[Id];
		const bool Online = Id != GameClient()->m_aLocalIds[0] && Id != GameClient()->m_aLocalIds[1] && GameClient()->m_Snap.m_apPlayerInfos[Id] && Player.m_Friend;
		if(m_IslandFriendsReady && Online && !m_aIslandFriends[Id])
		{
			QueueIslandNotice(Player.m_aName, 0);
		}
		m_aIslandFriends[Id] = Online;
	}
	m_IslandFriendsReady = true;
	if(const auto *pLocal = GameClient()->m_Snap.m_pLocalInfo; GameClient()->m_GameInfo.m_PredictFNG && pLocal)
	{
		const int Score = pLocal->m_Score;
		if(m_IslandHaveScore && Score > m_IslandObservedScore)
		{
			SIslandNotice *pCandidate = nullptr;
			for(auto &Notice : m_IslandNotices)
			{
				if(Notice.m_Streak && !Notice.m_ScoreDelta && Now - Notice.m_At <= time_freq() / 2)
				{
					if(pCandidate)
					{
						pCandidate = nullptr;
						break;
					}
					pCandidate = &Notice;
				}
			}
			if(pCandidate)
				pCandidate->m_ScoreDelta = Score - m_IslandObservedScore;
		}
		m_IslandObservedScore = Score;
		m_IslandHaveScore = true;
	}
	const int NoticeDuration = !m_IslandNotices.empty() && m_IslandNotices.front().m_CombatDuration ?
					   m_IslandNotices.front().m_CombatDuration :
					   g_Config.m_ClIslandDuration;
	if(m_IslandNoticeAt && Now - m_IslandNoticeAt >= NoticeDuration * time_freq())
	{
		if(!m_IslandNotices.empty())
			m_IslandNotices.pop_front();
		m_IslandNoticeAt = 0;
	}

	char aText[128]{};
	const char *pIcon = "\uF017";
	const ColorRGBA Color(1.0f, 1.0f, 1.0f, 1.0f);
	char aPing[24]{};
	int Ping = 0;
	const int Tick = Client()->GameTick(g_Config.m_ClDummy);
	const int Rate = Client()->GameTickSpeed();
	if(Client()->State() == IClient::STATE_ONLINE && !GameClient()->m_Menus.IsActive() && m_IslandNotices.size() < 32)
	{
		QueueIslandPetLevelNotice(GameClient()->m_LocalProfile.Sync().TakePetLevelUpNotice());
		std::string Name = GameClient()->m_LocalProfile.Sync().TakeFriendRequestNotice();
		const bool Messenger = Name.empty();
		if(Messenger)
			Name = GameClient()->m_Menus.TakeMessengerNotice();
		if(!Name.empty())
		{
			auto &Notice = m_IslandNotices.emplace_back();
			Notice.m_FriendRequest = true;
			Notice.m_Messenger = Messenger;
			str_copy(Notice.m_aName, Name.c_str());
			Notice.m_At = Now;
		}
	}
	const bool Lost = Client()->State() != IClient::STATE_DEMOPLAYBACK && Client()->ConnectionProblems();
	const auto *pInfo = GameClient()->m_Snap.m_pGameInfoObj;
	const auto &SpecInfo = GameClient()->m_Snap.m_SpecInfo;
	const int SpectatorId = SpecInfo.m_Active ? SpecInfo.m_SpectatorId : -1;
	if(m_IslandSpectatorId != SpectatorId)
	{
		m_IslandSpectatorId = SpectatorId;
		m_IslandSpectatorAt = Now;
	}
	const bool Following = SpectatorId >= 0 && SpectatorId < MAX_CLIENTS;
	const bool Finished = !SpecInfo.m_Active && m_ShowFinishTime && m_DDRaceTime && Tick - m_FinishTimeLastReceivedTick < Rate * g_Config.m_ClIslandDuration;
	const int64_t StartTick = pInfo ? -static_cast<int64_t>(pInfo->m_WarmupTimer) : -1;
	const bool Running = !Finished && pInfo && (Following || (StartTick != m_IslandFinishedStartTick && !SpecInfo.m_Active && GameClient()->m_Snap.m_pLocalCharacter)) &&
			     (pInfo->m_GameStateFlags & GAMESTATEFLAG_RACETIME);
	if(Running)
	{
		m_IslandRaceTimerCentis = std::max<int64_t>(0, 100LL * (Tick + pInfo->m_WarmupTimer) / std::max(1, Rate));
		if(!Following)
			m_IslandRunningStartTick = StartTick;
	}
	const bool Idle = g_Config.m_ClShowfps != 0;
	const int IdleFps = round_to_int(m_IslandFps);
	char aFps[24]{};
	const char *pReivNotice = GameClient()->m_Menus.OnlineNoticeIslandText();
	if(Finished && !Lost && !(pReivNotice && *pReivNotice) &&
		(m_IslandNotices.empty() || !m_IslandNotices.front().m_ReivUpdate))
	{
		str_copy(aText, Localize("Map finished"));
		pIcon = "\uF091";
	}
	else if(Lost)
	{
		str_copy(aText, Localize("Connection lost"));
	}
	else if(pReivNotice && *pReivNotice)
	{
		str_copy(aText, pReivNotice);
		pIcon = "\uF019";
	}
	else if(!(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusNotice) && !m_IslandNotices.empty())
	{
		if(!m_IslandNoticeAt)
			m_IslandNoticeAt = Now;
		const auto &Notice = m_IslandNotices.front();
		if(Notice.m_CombatDuration)
		{
			str_copy(aText, Notice.m_aCombatText);
			pIcon = "\uF54C";
		}
		else if(Notice.m_ReivUpdate)
		{
			str_copy(aText, Localize("Reiv update available"));
			pIcon = "\uF019";
		}
		else if(Notice.m_PetLevel)
		{
			str_format(aText, sizeof(aText), Localize("Pet reached level %d"), Notice.m_PetLevel);
			pIcon = "\uF005";
		}
		else if(Notice.m_FriendRequest)
		{
			str_format(aText, sizeof(aText), Notice.m_Messenger ? Localize("New message from %s") : Localize("Friend request from %s"), Notice.m_aName);
			pIcon = Notice.m_Messenger ? "\uF4AD" : "\uF234";
		}
		else if(Notice.m_Streak)
		{
			const char *pVictim = Notice.m_aName;
			if(Notice.m_Streak > 0)
				str_format(aText, sizeof(aText), "%s  ×%d", pVictim, Notice.m_Streak);
			else
				str_format(aText, sizeof(aText), "%s · %s", Localize("Kill"), pVictim);
			if(Notice.m_ScoreDelta > 0)
			{
				char aPoints[24];
				str_format(aPoints, sizeof(aPoints), " +%d", Notice.m_ScoreDelta);
				str_append(aText, aPoints);
			}
			pIcon = "\uF54C";
		}
		else
		{
			str_format(aText, sizeof(aText), "%s   %s", Localize("Online"), Notice.m_aName);
			pIcon = "\uF234";
		}
	}
	if(g_Config.m_ClIslandPing)
	{
		const int LivePing = Client()->LivePing();
		Ping = LivePing >= 0 ? LivePing : (GameClient()->m_Snap.m_pLocalInfo ? GameClient()->m_Snap.m_pLocalInfo->m_Latency : 0);
		str_format(aPing, sizeof(aPing), "%d ms", Ping);
	}
	if(Idle)
		str_format(aFps, sizeof(aFps), "%d FPS", IdleFps);
	const bool Scoreboard = GameClient()->m_Scoreboard.IsActive();
	const char *pClock = "";
	m_IslandTab = UiAnimation::Visibility(m_IslandTab, Scoreboard, Frame);
	const float MenuT = std::clamp((Now - GameClient()->m_Menus.IslandMenuClosed()) / (0.20f * time_freq()), 0.0f, 1.0f);
	const float MenuMorph = UiAnimation::Enabled() && GameClient()->m_Menus.MenuOpenedFromIsland() ? 1.0f - UiAnimation::EaseIn(MenuT) : 0.0f;
	const auto &Voting = GameClient()->m_Voting;
	const bool VoteValid = g_Config.m_ClIslandVote && Voting.IsVoting() && Voting.SecondsLeft() >= 0;
	const bool ShowVote = VoteValid && (!Voting.TakenChoice() || Scoreboard || g_Config.m_ClIslandVoteAfter);
	m_IslandRaceTimerVisibility = UiAnimation::Visibility(m_IslandRaceTimerVisibility, Running || Finished, Frame);
	if(Finished)
		m_IslandRaceTimerCentis = m_DDRaceTime;
	const bool SpectatorNotice = Following && Now - m_IslandSpectatorAt < g_Config.m_ClIslandDuration * time_freq();
	const bool HasNotice = Lost || Running || Finished || aText[0] || VoteValid || SpectatorNotice;
	if(g_Config.m_ClIslandClock)
	{
		static int64_t s_Second = -1;
		static bool s_WithSeconds = false;
		static char s_aClock[16];
		const int64_t Second = time_timestamp();
		const bool WithSeconds = g_Config.m_ClIslandSeconds != 0;
		if(Second != s_Second || WithSeconds != s_WithSeconds)
		{
			s_Second = Second;
			s_WithSeconds = WithSeconds;
			str_timestamp_ex(Second, s_aClock, sizeof(s_aClock), WithSeconds ? "%H:%M:%S" : "%H:%M");
		}
		pClock = s_aClock;
	}
	const float Telemetry = aText[0] ? 0.0f : SpectatorNotice ? m_IslandTab :
								    1.0f;
	const bool HasTelemetry = aText[0] || pClock[0] || Idle || aPing[0];
	static UiAnimation::CFloat s_Yes, s_No, s_Width, s_Height, s_Base, s_Extra;
	const auto MotionTime = time_get_nanoseconds();
	if(m_IslandVoteStarted != Voting.StartedAt())
	{
		m_IslandVoteStarted = Voting.StartedAt();
		m_IslandYes = m_IslandNo = 0.0f;
	}
	const float Total = std::max(1, Voting.Total());
	m_IslandYes = s_Yes.Update(MotionTime, Voting.Yes() / Total, UiAnimation::TAB);
	m_IslandNo = s_No.Update(MotionTime, Voting.No() / Total, UiAnimation::TAB);
	m_IslandVoteReveal = UiAnimation::Visibility(m_IslandVoteReveal, ShowVote, Frame);
	const bool Show = HasNotice || HasTelemetry || Scoreboard || !HasTelemetry;
	m_IslandVisibility = UiAnimation::Visibility(m_IslandVisibility, Show, Frame);
	if(m_IslandVisibility < 0.01f && MenuMorph < 0.01f)
		return;
	const float Y = mix(-21.0f, static_cast<float>(g_Config.m_ClIslandTopOffset), m_IslandVisibility);
	const float IslandScale = g_Config.m_ClIslandSize / 100.0f;
	const float Font = (Lost ? 10.0f : ReivStyle::ISLAND_FONT) * IslandScale;
	const float Gap = 7.0f * IslandScale;
	const char *apText[] = {pClock, aText, aPing, aFps, "", ""};
	const float aReveal[] = {Telemetry, 1.0f, Telemetry, Telemetry, m_IslandTab, m_IslandTab};
	float Width = 30.0f * IslandScale;
	float aWidths[6]{};
	for(int Index = 0; Index < 6; ++Index)
	{
		if(!*apText[Index] || aReveal[Index] <= 0.01f)
			continue;
		const char *pSlot = Index == 0 ? (g_Config.m_ClIslandSeconds ? "88:88:88" : "88:88") : apText[Index];
		aWidths[Index] = TextRender()->TextWidth(Font, pSlot) + (Index >= 4 ? 8.0f * IslandScale : 0.0f);
		Width += (aWidths[Index] + Gap) * aReveal[Index];
	}
	char aVote[256]{};
	if(m_IslandVoteReveal > 0.01f)
	{
		const auto AppendVoteDetail = [&](const char *pText) {
			if(!pText[0])
				return;
			if(aVote[0])
				str_append(aVote, "  ·  ");
			str_append(aVote, pText);
		};
		const auto Truncate = [](char (&aOut)[64], const char *pText, int Limit) {
			str_utf8_truncate(aOut, sizeof(aOut), pText, Limit);
			if(str_comp(aOut, pText) != 0)
				str_append(aOut, "...");
		};
		char aShort[64];
		if(g_Config.m_ClIslandVoteCaller)
		{
			Truncate(aShort, Voting.VoteCaller(), 16);
			AppendVoteDetail(aShort);
		}
		if(g_Config.m_ClIslandVoteAction)
		{
			const char *pAction = Voting.VoteDescription();
			if(str_startswith_nocase(pAction, "Kick '") || str_startswith_nocase(pAction, "Ban '"))
			{
				char aTarget[64];
				str_copy(aTarget, strchr(pAction, '\'') + 1);
				if(char *pEnd = strrchr(aTarget, '\''))
					*pEnd = '\0';
				Truncate(aShort, aTarget, 10);
				char aAction[96];
				str_format(aAction, sizeof(aAction), "%s %s", str_startswith_nocase(pAction, "Kick") ? Localize("Kick") : Localize("Ban"), aShort);
				AppendVoteDetail(aAction);
			}
			else
				AppendVoteDetail(pAction);
		}
		if(g_Config.m_ClIslandVoteReason)
		{
			Truncate(aShort, Voting.VoteReason(), 26);
			AppendVoteDetail(aShort);
		}
		if(!aVote[0])
			str_copy(aVote, Localize("Vote"));
		const float VoteWidth = std::min(m_Width - 14.0f, TextRender()->TextWidth(6.5f * IslandScale, aVote) +
									  (g_Config.m_ClIslandVotePercent ? 61.0f : 16.0f) * IslandScale);
		Width = mix(Width, std::max(Width, VoteWidth), m_IslandVoteReveal);
	}
	if(Lost)
		Width = std::max(Width + 24.0f * IslandScale, 155.0f * IslandScale);
	const float TargetWidth = std::min({Width, 210.0f * IslandScale, m_Width - 6.0f});
	// TAB and vote widths already contain an eased reveal. Follow them without a second delay.
	const bool Revealing = (Telemetry > 0 && Telemetry < 1) || (m_IslandVoteReveal > 0 && m_IslandVoteReveal < 1);
	static bool s_FollowWidth = false;
	if(Revealing || s_FollowWidth || m_IslandWidth <= 0)
		s_Width = {};
	s_FollowWidth = Revealing;
	m_IslandWidth = s_Width.Update(MotionTime, TargetWidth, UiAnimation::TAB);
	const bool RecentCheckpoint = Running && m_TimeCpLastReceivedTick > 0 && m_TimeCpLastReceivedTick >= -pInfo->m_WarmupTimer &&
				      Tick - m_TimeCpLastReceivedTick < 4 * Rate;
	const float Diff = Finished ? m_FinishTimeDiff : RecentCheckpoint ? m_TimeCpDiff :
									    0.0f;
	if(Diff != 0.0f)
		m_IslandRaceDiff = Diff;
	m_IslandSplit = UiAnimation::Visibility(m_IslandSplit, Diff != 0.0f, Frame);
	char aSplit[48]{};
	const float TimerFont = ReivStyle::ISLAND_FONT * IslandScale;
	const float SplitFont = TimerFont * 0.94f;
	if(m_IslandSplit > 0.005f)
	{
		char aSeconds[24];
		int Length = str_format(aSeconds, sizeof(aSeconds), "%.2f", std::abs(m_IslandRaceDiff));
		while(Length > 0 && aSeconds[Length - 1] == '0')
			aSeconds[--Length] = '\0';
		if(Length > 0 && aSeconds[Length - 1] == '.')
			aSeconds[--Length] = '\0';
		str_format(aSplit, sizeof(aSplit), "%c%s %s", m_IslandRaceDiff < 0.0f ? '-' : '+', aSeconds, Localize("s"));
	}
	char aRaceTime[32];
	const int64_t TimerCentis = m_IslandRaceTimerCentis;
	if(TimerCentis < 360000)
		str_format(aRaceTime, sizeof(aRaceTime), "%02d:%02d.%02d", static_cast<int>(TimerCentis / 6000),
			static_cast<int>(TimerCentis / 100 % 60), static_cast<int>(TimerCentis % 100));
	else
		str_time(TimerCentis, ETimeFormat::HOURS_CENTISECS, aRaceTime, sizeof(aRaceTime));
	const float TimerBaseGoal = (TimerCentis >= 360000 ? 71.0f : 55.0f) * IslandScale;
	m_IslandTimerBaseWidth = s_Base.Update(MotionTime, TimerBaseGoal, UiAnimation::TAB);
	const float SplitGoal = aSplit[0] ? (TextRender()->TextWidth(SplitFont, aSplit) + 13.0f * IslandScale) : 0.0f;
	if(SplitGoal > 0.0f)
		m_IslandTimerExtraWidth = s_Extra.Update(MotionTime, SplitGoal, UiAnimation::TAB);
	else
		m_IslandTimerExtraWidth = 0.0f;
	const float TimerWidth = m_IslandTimerBaseWidth + m_IslandTimerExtraWidth * m_IslandSplit;
	const float TimerGap = 7.0f * IslandScale;
	const float TimerReveal = m_IslandRaceTimerVisibility;
	const float TimerExtension = (TimerWidth + TimerGap) * TimerReveal;
	const float DisplayWidth = std::min(m_IslandWidth, std::max(1.0f, m_Width - 6.0f - TimerExtension));
	const float X = (m_Width - DisplayWidth - TimerExtension) * 0.5f;
	m_IslandHeight = s_Height.Update(MotionTime, (Lost ? 28.0f : ReivStyle::ISLAND_HEIGHT) * IslandScale, UiAnimation::TAB);
	const float Height = m_IslandHeight + m_IslandVoteReveal * ReivStyle::ISLAND_VOTE_HEIGHT * IslandScale;
	const float Opacity = g_Config.m_ClIslandOpacity / 100.0f * m_IslandVisibility;
	ReivIsland::Rest = {X, Y, DisplayWidth, Height};
	if(g_Config.m_ClReivMenus && MenuMorph > 0 && ReivIsland::Expanded.w > 0)
	{
		ReivIsland::Draw(ReivIsland::From * MenuMorph, 1);
		return;
	}
	ReivIsland::Fraction = 0;
	const bool CosmeticNotice = !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusNotice) && !m_IslandNotices.empty();
	const bool Kill = CosmeticNotice && m_IslandNotices.front().m_Streak;
	const bool FriendRequest = CosmeticNotice && m_IslandNotices.front().m_FriendRequest;
	const bool Friend = CosmeticNotice && !Kill && !m_IslandNotices.front().m_ReivUpdate;
	ColorRGBA Target{};
	bool Colored = true;
	if(Finished)
		Target = ReivStyle::IslandColor(g_Config.m_ClIslandFinishColor, DefaultConfig::ClIslandFinishColor, ReivStyle::ISLAND_FINISH_COLOR);
	else if(Lost)
		Target = ReivStyle::IslandColor(g_Config.m_ClIslandConnectionColor, DefaultConfig::ClIslandConnectionColor, ReivStyle::ISLAND_CONNECTION_COLOR);
	else if(pReivNotice && *pReivNotice)
		Target = ReivStyle::BLUE;
	else if(Kill)
		Target = ReivStyle::IslandColor(g_Config.m_ClIslandKillColor, DefaultConfig::ClIslandKillColor, ReivStyle::ISLAND_KILL_COLOR);
	else if(FriendRequest)
		Target = ReivStyle::IslandColor(g_Config.m_ClIslandFriendRequestColor, DefaultConfig::ClIslandFriendRequestColor, ReivStyle::MINT);
	else if(Friend)
		Target = ReivStyle::IslandColor(g_Config.m_ClIslandFriendColor, DefaultConfig::ClIslandFriendColor, ReivStyle::ISLAND_FRIEND_COLOR);
	else if(ShowVote)
		Target = ReivStyle::IslandColor(g_Config.m_ClIslandVoteColor, DefaultConfig::ClIslandVoteColor, ReivStyle::ISLAND_VOTE_COLOR);
	else if(Running)
		Target = ReivStyle::IslandColor(g_Config.m_ClIslandRaceColor, DefaultConfig::ClIslandRaceColor, ReivStyle::ISLAND_RACE_COLOR);
	else
		Colored = false;
	const float ColorBlend = UiAnimation::Approach(std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f), 9.0f);
	m_IslandStart = ReivStyle::MixColor(m_IslandStart, Colored ? Target : ReivStyle::VIOLET, ColorBlend);
	m_IslandMiddle = ReivStyle::MixColor(m_IslandMiddle, Colored ? ColorRGBA(Target.r * 0.32f, Target.g * 0.32f, Target.b * 0.32f) : ReivStyle::BLUE, ColorBlend);
	m_IslandEnd = ReivStyle::MixColor(m_IslandEnd, Colored ? Target : ReivStyle::MINT, ColorBlend);
	const auto Snowflake = g_Config.m_ClIslandSnow && !Graphics()->IsConfigModernAPI() ? GameClient()->m_Effects.WeatherSprite(1) : IGraphics::CTextureHandle{};
	const auto DrawIsland = [&](float Left, float TopY, float W, float H, int SnowSeed, float Reveal = 1.0f) {
		const CUIRect Body{Left, TopY, W, H};
		const float Radius = ReivStyle::Bay::IslandRadius(Body);
		if(SnowSeed == 1)
			ReivStyle::Bay::Island(Graphics(), Body, Radius, Opacity * Reveal, true);
		else
			ReivStyle::Bay::Island(Graphics(), Body, Radius, Opacity * Reveal, g_Config.m_ClReivIslandMinimal,
				m_IslandStart, m_IslandMiddle, m_IslandEnd);
		if(g_Config.m_ClIslandSnow)
			ReivStyle::DrawIslandSnow(Graphics(), Body, Radius, IslandScale, Opacity * Reveal * (1.0f - MenuMorph), Now, Snowflake, SnowSeed);
	};
	const float Px = Graphics()->ScreenWidth() / std::max(1.0f, m_Width);
	const float Py = Graphics()->ScreenHeight() / std::max(1.0f, m_Height);
	const float LabelY = Y + (m_IslandHeight - Font) * 0.5f;
	if(TimerExtension * Px >= 1.0f)
	{
		const float TimerHeight = m_IslandHeight;
		const float Edge = X + DisplayWidth;
		const float TimerX = Edge + TimerExtension - TimerWidth;
		const float Visible = std::clamp((TimerReveal - 0.28f) / 0.72f, 0.0f, 1.0f);
		const float Fade = Visible;
		const int ClipLeft = std::clamp(round_to_int(Edge * Px), 0, Graphics()->ScreenWidth());
		Graphics()->ClipEnable(ClipLeft, 0, Graphics()->ScreenWidth() - ClipLeft, Graphics()->ScreenHeight());
		DrawIsland(TimerX, Y, TimerWidth, TimerHeight, 1, Fade);
		TextRender()->TextOutlineColor(ColorRGBA(Color.r, Color.g, Color.b, 0.16f));
		const float TextReveal = Fade * m_IslandVisibility * std::clamp((TimerReveal - 0.45f) / 0.42f, 0.0f, 1.0f);
		RenderIslandRaceDigits(aRaceTime, TimerFont, TimerX, Y + (TimerHeight - TimerFont) * 0.5f, m_IslandTimerBaseWidth, TextReveal);
		if(aSplit[0])
		{
			const ColorRGBA SplitColor = m_IslandRaceDiff < 0.0f ? ReivStyle::MINT : ColorRGBA(1.0f, 0.62f, 0.66f);
			TextRender()->TextColor(SplitColor.WithMultipliedAlpha(m_IslandSplit * m_IslandSplit * TextReveal));
			TextRender()->Text(TimerX + m_IslandTimerBaseWidth, Y + (TimerHeight - SplitFont) * 0.5f, SplitFont, aSplit, -1.0f);
		}
		Graphics()->ClipDisable();
	}
	DrawIsland(X, Y, DisplayWidth, Height, 0);
	Graphics()->ClipEnable(static_cast<int>(X * Px), static_cast<int>(Y * Py), static_cast<int>(DisplayWidth * Px), static_cast<int>(Height * Py));
	const ReivStyle::SIslandSegment aSegments[] = {
		{pClock, Color, false}, {aText, Color, false},
		{aPing, CRenderTools::GetPingTextColor(Ping), false}, {aFps, ReivStyle::IslandFpsColor(IdleFps), false},
		{"", Color, false}, {"", Color, false}};
	if(aText[0] && !Lost)
	{
		ReivIsland::Notice(TextRender(), {X, Y, DisplayWidth, m_IslandHeight}, Font, IslandScale, pIcon, aText,
			Colored ? Target : ReivStyle::Bay::Accent, Opacity);
	}
	else
		ReivStyle::DrawIslandLabels(Graphics(), TextRender(), {X, LabelY}, Font, IslandScale, pIcon, aSegments, aWidths, aReveal, Now, DisplayWidth, m_IslandVoteReveal);
	if(m_IslandVoteReveal > 0.01f)
		ReivStyle::DrawIslandVote(Graphics(), TextRender(), X + 8.0f * IslandScale, Y + m_IslandHeight + 0.5f * IslandScale,
			std::max(0.0f, DisplayWidth - 16.0f * IslandScale), IslandScale, m_IslandVoteReveal, m_IslandYes, m_IslandNo,
			aVote, g_Config.m_ClIslandVotePercent);

	Graphics()->ClipDisable();
	TextRender()->TextOutlineColor(TextRender()->DefaultTextOutlineColor());
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CHud::RenderConnectionWarning()
{
	if(Client()->ConnectionProblems())
	{
		const char *pText = Localize("Connection Problems…");
		float w = TextRender()->TextWidth(24, pText, -1, -1.0f);
		TextRender()->Text(150 * Graphics()->ScreenAspect() - w / 2, 50, 24, pText, -1.0f);
	}
}

void CHud::RenderTeambalanceWarning()
{
	// render prompt about team-balance
	bool Flash = time() / (time_freq() / 2) % 2 == 0;
	if(GameClient()->IsTeamPlay())
	{
		int TeamDiff = GameClient()->m_Snap.m_aTeamSize[TEAM_RED] - GameClient()->m_Snap.m_aTeamSize[TEAM_BLUE];
		if(g_Config.m_ClWarningTeambalance && (TeamDiff >= 2 || TeamDiff <= -2))
		{
			const char *pText = Localize("Please balance teams!");
			if(Flash)
				TextRender()->TextColor(1, 1, 0.5f, 1);
			else
				TextRender()->TextColor(0.7f, 0.7f, 0.2f, 1.0f);
			TextRender()->Text(5, 50, 6, pText, -1.0f);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
	}
}

void CHud::RenderCursor()
{
	int CurWeapon = 0;
	vec2 TargetPos;
	float Alpha = 1.0f;

	const vec2 Center = GameClient()->m_Camera.m_Center;
	CScreenRect ScreenRect = Graphics()->MapScreenToWorld(Center.x, Center.y, 100.0f, 100.0f, 100.0f, 0, 0, Graphics()->ScreenAspect(), 1.0f);
	Graphics()->MapScreen(ScreenRect);

	if(Client()->State() != IClient::STATE_DEMOPLAYBACK && GameClient()->m_Snap.m_pLocalCharacter)
	{
		// Render local cursor
		CurWeapon = std::max(0, GameClient()->m_aClients[GameClient()->m_Snap.m_LocalClientId].m_Predicted.m_ActiveWeapon);
		TargetPos = GameClient()->m_Controls.m_aTargetPos[g_Config.m_ClDummy];
	}
	else
	{
		// Render spec cursor
		if(!g_Config.m_ClSpecCursor || !GameClient()->m_CursorInfo.IsAvailable())
			return;

		bool RenderSpecCursor = (GameClient()->m_Snap.m_SpecInfo.m_Active && GameClient()->m_Snap.m_SpecInfo.m_SpectatorId != SPEC_FREEVIEW) || Client()->State() == IClient::STATE_DEMOPLAYBACK;

		if(!RenderSpecCursor)
			return;

		// Calculate factor to keep cursor on screen
		const vec2 HalfSize = Center - ScreenRect.m_TopLeft;
		const vec2 ScreenPos = (GameClient()->m_CursorInfo.WorldTarget() - Center) / GameClient()->m_Camera.m_Zoom;
		const float ClampFactor = std::max({
			1.0f,
			absolute(ScreenPos.x / HalfSize.x),
			absolute(ScreenPos.y / HalfSize.y),
		});

		CurWeapon = std::max(0, GameClient()->m_CursorInfo.Weapon() % NUM_WEAPONS);
		TargetPos = ScreenPos / ClampFactor + Center;
		if(ClampFactor != 1.0f)
			Alpha /= 2.0f;
	}

	Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);
	Graphics()->TextureSet(GameClient()->m_GameSkin.m_aSpriteWeaponCursors[CurWeapon]);
	Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_aCursorOffset[CurWeapon], TargetPos.x, TargetPos.y);
}

void CHud::PrepareAmmoHealthAndArmorQuads()
{
	float x = 5;
	float y = 5;
	IGraphics::CQuadItem Array[10];

	// ammo of the different weapons
	for(int i = 0; i < NUM_WEAPONS; ++i)
	{
		// 0.6
		for(int n = 0; n < 10; n++)
			Array[n] = IGraphics::CQuadItem(x + n * 12, y, 10, 10);

		m_aAmmoOffset[i] = Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

		// 0.7
		if(i == WEAPON_GRENADE)
		{
			// special case for 0.7 grenade
			for(int n = 0; n < 10; n++)
				Array[n] = IGraphics::CQuadItem(1 + x + n * 12, y, 10, 10);
		}
		else
		{
			for(int n = 0; n < 10; n++)
				Array[n] = IGraphics::CQuadItem(x + n * 12, y, 12, 12);
		}

		Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);
	}

	// health
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y, 10, 10);
	m_HealthOffset = Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// 0.7
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y, 12, 12);
	Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// empty health
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y, 10, 10);
	m_EmptyHealthOffset = Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// 0.7
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y, 12, 12);
	Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// armor meter
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y + 12, 10, 10);
	m_ArmorOffset = Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// 0.7
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y + 12, 12, 12);
	Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// empty armor meter
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y + 12, 10, 10);
	m_EmptyArmorOffset = Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// 0.7
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y + 12, 12, 12);
	Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);
}

void CHud::RenderAmmoHealthAndArmor(const CNetObj_Character *pCharacter)
{
	if(!pCharacter)
		return;

	bool IsSixupGameSkin = GameClient()->m_GameSkin.IsSixup();
	int QuadOffsetSixup = (IsSixupGameSkin ? 10 : 0);

	if(GameClient()->m_GameInfo.m_HudAmmo)
	{
		// ammo display
		float AmmoOffsetY = GameClient()->m_GameInfo.m_HudHealthArmor ? 24 : 0;
		int CurWeapon = pCharacter->m_Weapon % NUM_WEAPONS;
		// 0.7 only
		if(CurWeapon == WEAPON_NINJA)
		{
			if(!GameClient()->m_GameInfo.m_HudDDRace && Client()->IsSixup())
			{
				const int Max = g_pData->m_Weapons.m_Ninja.m_Duration * Client()->GameTickSpeed() / 1000;
				float NinjaProgress = std::clamp(pCharacter->m_AmmoCount - Client()->GameTick(g_Config.m_ClDummy), 0, Max) / (float)Max;
				RenderNinjaBarPos(5 + 10 * 12, 5, 6.f, 24.f, NinjaProgress);
			}
		}
		else if(CurWeapon >= 0 && GameClient()->m_GameSkin.m_aSpriteWeaponProjectiles[CurWeapon].IsValid())
		{
			Graphics()->TextureSet(GameClient()->m_GameSkin.m_aSpriteWeaponProjectiles[CurWeapon]);
			if(AmmoOffsetY > 0)
			{
				Graphics()->RenderQuadContainerEx(m_HudQuadContainerIndex, m_aAmmoOffset[CurWeapon] + QuadOffsetSixup, std::clamp(pCharacter->m_AmmoCount, 0, 10), 0, AmmoOffsetY);
			}
			else
			{
				Graphics()->RenderQuadContainer(m_HudQuadContainerIndex, m_aAmmoOffset[CurWeapon] + QuadOffsetSixup, std::clamp(pCharacter->m_AmmoCount, 0, 10));
			}
		}
	}

	if(GameClient()->m_GameInfo.m_HudHealthArmor)
	{
		// health display
		const int DisplayHealth = std::min(pCharacter->m_Health, 10);
		Graphics()->TextureSet(GameClient()->m_GameSkin.m_SpriteHealthFull);
		Graphics()->RenderQuadContainer(m_HudQuadContainerIndex, m_HealthOffset + QuadOffsetSixup, DisplayHealth);
		Graphics()->TextureSet(GameClient()->m_GameSkin.m_SpriteHealthEmpty);
		Graphics()->RenderQuadContainer(m_HudQuadContainerIndex, m_EmptyHealthOffset + QuadOffsetSixup + DisplayHealth, 10 - DisplayHealth);

		// armor display
		const int DisplayArmor = std::min(pCharacter->m_Armor, 10);
		Graphics()->TextureSet(GameClient()->m_GameSkin.m_SpriteArmorFull);
		Graphics()->RenderQuadContainer(m_HudQuadContainerIndex, m_ArmorOffset + QuadOffsetSixup, DisplayArmor);
		Graphics()->TextureSet(GameClient()->m_GameSkin.m_SpriteArmorEmpty);
		Graphics()->RenderQuadContainer(m_HudQuadContainerIndex, m_ArmorOffset + QuadOffsetSixup + DisplayArmor, 10 - DisplayArmor);
	}
}

void CHud::PreparePlayerStateQuads()
{
	float x = 5;
	float y = 5 + 24;
	IGraphics::CQuadItem Array[10];

	// Quads for displaying the available and used jumps
	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y, 12, 12);
	m_AirjumpOffset = Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	for(int i = 0; i < 10; ++i)
		Array[i] = IGraphics::CQuadItem(x + i * 12, y, 12, 12);
	m_AirjumpEmptyOffset = Graphics()->QuadContainerAddQuads(m_HudQuadContainerIndex, Array, 10);

	// Quads for displaying weapons
	for(int Weapon = 0; Weapon < NUM_WEAPONS; ++Weapon)
	{
		const CDataWeaponspec &WeaponSpec = g_pData->m_Weapons.m_aId[Weapon];
		float ScaleX, ScaleY;
		Graphics()->GetSpriteScale(WeaponSpec.m_pSpriteBody, ScaleX, ScaleY);
		constexpr float HudWeaponScale = 0.25f;
		float Width = WeaponSpec.m_VisualSize * ScaleX * HudWeaponScale;
		float Height = WeaponSpec.m_VisualSize * ScaleY * HudWeaponScale;
		m_aWeaponOffset[Weapon] = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, Width, Height);
	}

	// Quads for displaying capabilities
	m_EndlessJumpOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_EndlessHookOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_JetpackOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_TeleportGrenadeOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_TeleportGunOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_TeleportLaserOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);

	// Quads for displaying prohibited capabilities
	m_SoloOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_CollisionDisabledOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_HookHitDisabledOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_HammerHitDisabledOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_GunHitDisabledOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_ShotgunHitDisabledOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_GrenadeHitDisabledOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_LaserHitDisabledOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);

	// Quads for displaying freeze status
	m_DeepFrozenOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_LiveFrozenOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);

	// Quads for displaying dummy actions
	m_DummyHammerOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_DummyCopyOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);

	// Quads for displaying team modes
	m_PracticeModeOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_LockModeOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
	m_Team0ModeOffset = Graphics()->QuadContainerAddSprite(m_HudQuadContainerIndex, 0.f, 0.f, 12.f, 12.f);
}

void CHud::RenderPlayerState(const int ClientId)
{
	Graphics()->SetColor(1.f, 1.f, 1.f, 1.f);

	// pCharacter contains the predicted character for local players or the last snap for players who are spectated
	CCharacterCore *pCharacter = &GameClient()->m_aClients[ClientId].m_Predicted;
	CNetObj_Character *pPlayer = &GameClient()->m_aClients[ClientId].m_RenderCur;
	int TotalJumpsToDisplay = 0;
	if(g_Config.m_ClShowhudJumpsIndicator)
	{
		int AvailableJumpsToDisplay;
		if(GameClient()->m_Snap.m_aCharacters[ClientId].m_HasExtendedDisplayInfo)
		{
			const bool Grounded = Collision()->IsOnGround(vec2(pPlayer->m_X, pPlayer->m_Y), CCharacterCore::PhysicalSize());
			int UsedJumps = pCharacter->m_JumpedTotal;
			if(pCharacter->m_Jumps > 1)
			{
				UsedJumps += !Grounded;
			}
			else if(pCharacter->m_Jumps == 1)
			{
				// If the player has only one jump, each jump is the last one
				UsedJumps = pPlayer->m_Jumped & 2;
			}
			else if(pCharacter->m_Jumps == -1)
			{
				// The player has only one ground jump
				UsedJumps = !Grounded;
			}

			if(pCharacter->m_EndlessJump && UsedJumps >= absolute(pCharacter->m_Jumps))
			{
				UsedJumps = absolute(pCharacter->m_Jumps) - 1;
			}

			int UnusedJumps = absolute(pCharacter->m_Jumps) - UsedJumps;
			if(!(pPlayer->m_Jumped & 2) && UnusedJumps <= 0)
			{
				// In some edge cases when the player just got another number of jumps, UnusedJumps is not correct
				UnusedJumps = 1;
			}
			TotalJumpsToDisplay = std::clamp(absolute(pCharacter->m_Jumps), 0, 10);
			AvailableJumpsToDisplay = std::clamp(UnusedJumps, 0, TotalJumpsToDisplay);
		}
		else
		{
			TotalJumpsToDisplay = AvailableJumpsToDisplay = std::clamp(absolute(GameClient()->m_Snap.m_aCharacters[ClientId].m_ExtendedData.m_Jumps), 0, 10);
		}

		// render available and used jumps
		int JumpsOffsetY = ((GameClient()->m_GameInfo.m_HudHealthArmor && g_Config.m_ClShowhudHealthAmmo ? 24 : 0) +
				    (GameClient()->m_GameInfo.m_HudAmmo && g_Config.m_ClShowhudHealthAmmo ? 12 : 0));
		if(JumpsOffsetY > 0)
		{
			Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudAirjump);
			Graphics()->RenderQuadContainerEx(m_HudQuadContainerIndex, m_AirjumpOffset, AvailableJumpsToDisplay, 0, JumpsOffsetY);
			Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudAirjumpEmpty);
			Graphics()->RenderQuadContainerEx(m_HudQuadContainerIndex, m_AirjumpEmptyOffset + AvailableJumpsToDisplay, TotalJumpsToDisplay - AvailableJumpsToDisplay, 0, JumpsOffsetY);
		}
		else
		{
			Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudAirjump);
			Graphics()->RenderQuadContainer(m_HudQuadContainerIndex, m_AirjumpOffset, AvailableJumpsToDisplay);
			Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudAirjumpEmpty);
			Graphics()->RenderQuadContainer(m_HudQuadContainerIndex, m_AirjumpEmptyOffset + AvailableJumpsToDisplay, TotalJumpsToDisplay - AvailableJumpsToDisplay);
		}
	}

	float x = 5 + 12;
	float y = (5 + 12 + (GameClient()->m_GameInfo.m_HudHealthArmor && g_Config.m_ClShowhudHealthAmmo ? 24 : 0) +
		   (GameClient()->m_GameInfo.m_HudAmmo && g_Config.m_ClShowhudHealthAmmo ? 12 : 0));

	// render weapons
	{
		constexpr float aWeaponWidth[NUM_WEAPONS] = {16, 12, 12, 12, 12, 12};
		constexpr float aWeaponInitialOffset[NUM_WEAPONS] = {-3, -4, -1, -1, -2, -4};
		bool InitialOffsetAdded = false;
		for(int Weapon = 0; Weapon < NUM_WEAPONS; ++Weapon)
		{
			if(!pCharacter->m_aWeapons[Weapon].m_Got)
				continue;
			if(!InitialOffsetAdded)
			{
				x += aWeaponInitialOffset[Weapon];
				InitialOffsetAdded = true;
			}
			if(pPlayer->m_Weapon != Weapon)
				Graphics()->SetColor(1.0f, 1.0f, 1.0f, 0.4f);
			Graphics()->QuadsSetRotation(pi * 7 / 4);
			Graphics()->TextureSet(GameClient()->m_GameSkin.m_aSpritePickupWeapons[Weapon]);
			Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_aWeaponOffset[Weapon], x, y);
			Graphics()->QuadsSetRotation(0);
			Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
			x += aWeaponWidth[Weapon];
		}
		if(pCharacter->m_aWeapons[WEAPON_NINJA].m_Got)
		{
			const int Max = g_pData->m_Weapons.m_Ninja.m_Duration * Client()->GameTickSpeed() / 1000;
			float NinjaProgress = std::clamp(pCharacter->m_Ninja.m_ActivationTick + g_pData->m_Weapons.m_Ninja.m_Duration * Client()->GameTickSpeed() / 1000 - Client()->GameTick(g_Config.m_ClDummy), 0, Max) / (float)Max;
			if(NinjaProgress > 0.0f && GameClient()->m_Snap.m_aCharacters[ClientId].m_HasExtendedDisplayInfo)
			{
				RenderNinjaBarPos(x, y - 12, 6.f, 24.f, NinjaProgress);
			}
		}
	}

	// render capabilities
	x = 5;
	y += 12;
	if(TotalJumpsToDisplay > 0)
	{
		y += 12;
	}
	bool HasCapabilities = false;
	if(pCharacter->m_EndlessJump)
	{
		HasCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudEndlessJump);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_EndlessJumpOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_EndlessHook)
	{
		HasCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudEndlessHook);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_EndlessHookOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_Jetpack)
	{
		HasCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudJetpack);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_JetpackOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_HasTelegunGun && pCharacter->m_aWeapons[WEAPON_GUN].m_Got)
	{
		HasCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudTeleportGun);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_TeleportGunOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_HasTelegunGrenade && pCharacter->m_aWeapons[WEAPON_GRENADE].m_Got)
	{
		HasCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudTeleportGrenade);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_TeleportGrenadeOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_HasTelegunLaser && pCharacter->m_aWeapons[WEAPON_LASER].m_Got)
	{
		HasCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudTeleportLaser);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_TeleportLaserOffset, x, y);
	}

	// render prohibited capabilities
	x = 5;
	if(HasCapabilities)
	{
		y += 12;
	}
	bool HasProhibitedCapabilities = false;
	if(pCharacter->m_Solo)
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudSolo);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_SoloOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_CollisionDisabled)
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudCollisionDisabled);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_CollisionDisabledOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_HookHitDisabled)
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudHookHitDisabled);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_HookHitDisabledOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_HammerHitDisabled)
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudHammerHitDisabled);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_HammerHitDisabledOffset, x, y);
		x += 12;
	}
	if((pCharacter->m_GrenadeHitDisabled && pCharacter->m_HasTelegunGun && pCharacter->m_aWeapons[WEAPON_GUN].m_Got))
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudGunHitDisabled);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_LaserHitDisabledOffset, x, y);
		x += 12;
	}
	if((pCharacter->m_ShotgunHitDisabled && pCharacter->m_aWeapons[WEAPON_SHOTGUN].m_Got))
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudShotgunHitDisabled);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_ShotgunHitDisabledOffset, x, y);
		x += 12;
	}
	if((pCharacter->m_GrenadeHitDisabled && pCharacter->m_aWeapons[WEAPON_GRENADE].m_Got))
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudGrenadeHitDisabled);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_GrenadeHitDisabledOffset, x, y);
		x += 12;
	}
	if((pCharacter->m_LaserHitDisabled && pCharacter->m_aWeapons[WEAPON_LASER].m_Got))
	{
		HasProhibitedCapabilities = true;
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudLaserHitDisabled);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_LaserHitDisabledOffset, x, y);
	}

	// render dummy actions and freeze state
	x = 5;
	if(HasProhibitedCapabilities)
	{
		y += 12;
	}
	if(GameClient()->m_Snap.m_aCharacters[ClientId].m_HasExtendedDisplayInfo && GameClient()->m_Snap.m_aCharacters[ClientId].m_ExtendedData.m_Flags & CHARACTERFLAG_LOCK_MODE)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudLockMode);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_LockModeOffset, x, y);
		x += 12;
	}
	if(GameClient()->m_Snap.m_aCharacters[ClientId].m_HasExtendedDisplayInfo && GameClient()->m_Snap.m_aCharacters[ClientId].m_ExtendedData.m_Flags & CHARACTERFLAG_PRACTICE_MODE)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudPracticeMode);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_PracticeModeOffset, x, y);
		x += 12;
	}
	if(GameClient()->m_Snap.m_aCharacters[ClientId].m_HasExtendedDisplayInfo && GameClient()->m_Snap.m_aCharacters[ClientId].m_ExtendedData.m_Flags & CHARACTERFLAG_TEAM0_MODE)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudTeam0Mode);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_Team0ModeOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_DeepFrozen)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudDeepFrozen);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_DeepFrozenOffset, x, y);
		x += 12;
	}
	if(pCharacter->m_LiveFrozen)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudLiveFrozen);
		Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_LiveFrozenOffset, x, y);
	}
}

void CHud::RenderNinjaBarPos(const float x, float y, const float Width, const float Height, float Progress, const float Alpha)
{
	Progress = std::clamp(Progress, 0.0f, 1.0f);

	// what percentage of the end pieces is used for the progress indicator and how much is the rest
	// half of the ends are used for the progress display
	const float RestPct = 0.5f;
	const float ProgPct = 0.5f;

	const float EndHeight = Width; // to keep the correct scale - the width of the sprite is as long as the height
	const float BarWidth = Width;
	const float WholeBarHeight = Height;
	const float MiddleBarHeight = WholeBarHeight - (EndHeight * 2.0f);
	const float EndProgressHeight = EndHeight * ProgPct;
	const float EndRestHeight = EndHeight * RestPct;
	const float ProgressBarHeight = WholeBarHeight - (EndProgressHeight * 2.0f);
	const float EndProgressProportion = EndProgressHeight / ProgressBarHeight;
	const float MiddleProgressProportion = MiddleBarHeight / ProgressBarHeight;

	// beginning piece
	float BeginningPieceProgress = 1;
	if(Progress <= 1)
	{
		if(Progress <= (EndProgressProportion + MiddleProgressProportion))
		{
			BeginningPieceProgress = 0;
		}
		else
		{
			BeginningPieceProgress = (Progress - EndProgressProportion - MiddleProgressProportion) / EndProgressProportion;
		}
	}
	// empty
	Graphics()->WrapClamp();
	Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudNinjaBarEmptyRight);
	Graphics()->QuadsBegin();
	Graphics()->SetColor(1.f, 1.f, 1.f, Alpha);
	// Subset: btm_r, top_r, top_m, btm_m | it is mirrored on the horizontal axe and rotated 90 degrees counterclockwise
	Graphics()->QuadsSetSubsetFree(1, 1, 1, 0, ProgPct - ProgPct * (1.0f - BeginningPieceProgress), 0, ProgPct - ProgPct * (1.0f - BeginningPieceProgress), 1);
	IGraphics::CQuadItem QuadEmptyBeginning(x, y, BarWidth, EndRestHeight + EndProgressHeight * (1.0f - BeginningPieceProgress));
	Graphics()->QuadsDrawTL(&QuadEmptyBeginning, 1);
	Graphics()->QuadsEnd();
	// full
	if(BeginningPieceProgress > 0.0f)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudNinjaBarFullLeft);
		Graphics()->QuadsBegin();
		Graphics()->SetColor(1.f, 1.f, 1.f, Alpha);
		// Subset: btm_m, top_m, top_r, btm_r | it is rotated 90 degrees clockwise
		Graphics()->QuadsSetSubsetFree(RestPct + ProgPct * (1.0f - BeginningPieceProgress), 1, RestPct + ProgPct * (1.0f - BeginningPieceProgress), 0, 1, 0, 1, 1);
		IGraphics::CQuadItem QuadFullBeginning(x, y + (EndRestHeight + EndProgressHeight * (1.0f - BeginningPieceProgress)), BarWidth, EndProgressHeight * BeginningPieceProgress);
		Graphics()->QuadsDrawTL(&QuadFullBeginning, 1);
		Graphics()->QuadsEnd();
	}

	// middle piece
	y += EndHeight;

	float MiddlePieceProgress = 1;
	if(Progress <= EndProgressProportion + MiddleProgressProportion)
	{
		if(Progress <= EndProgressProportion)
		{
			MiddlePieceProgress = 0;
		}
		else
		{
			MiddlePieceProgress = (Progress - EndProgressProportion) / MiddleProgressProportion;
		}
	}

	const float FullMiddleBarHeight = MiddleBarHeight * MiddlePieceProgress;
	const float EmptyMiddleBarHeight = MiddleBarHeight - FullMiddleBarHeight;

	// empty ninja bar
	if(EmptyMiddleBarHeight > 0.0f)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudNinjaBarEmpty);
		Graphics()->QuadsBegin();
		Graphics()->SetColor(1.f, 1.f, 1.f, Alpha);
		// select the middle portion of the sprite so we don't get edge bleeding
		if(EmptyMiddleBarHeight <= EndHeight)
		{
			// prevent pixel puree, select only a small slice
			// Subset: btm_r, top_r, top_m, btm_m | it is mirrored on the horizontal axe and rotated 90 degrees counterclockwise
			Graphics()->QuadsSetSubsetFree(1, 1, 1, 0, 1.0f - (EmptyMiddleBarHeight / EndHeight), 0, 1.0f - (EmptyMiddleBarHeight / EndHeight), 1);
		}
		else
		{
			// Subset: btm_r, top_r, top_l, btm_l | it is mirrored on the horizontal axe and rotated 90 degrees counterclockwise
			Graphics()->QuadsSetSubsetFree(1, 1, 1, 0, 0, 0, 0, 1);
		}
		IGraphics::CQuadItem QuadEmpty(x, y, BarWidth, EmptyMiddleBarHeight);
		Graphics()->QuadsDrawTL(&QuadEmpty, 1);
		Graphics()->QuadsEnd();
	}

	// full ninja bar
	Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudNinjaBarFull);
	Graphics()->QuadsBegin();
	Graphics()->SetColor(1.f, 1.f, 1.f, Alpha);
	// select the middle portion of the sprite so we don't get edge bleeding
	if(FullMiddleBarHeight <= EndHeight)
	{
		// prevent pixel puree, select only a small slice
		// Subset: btm_m, top_m, top_r, btm_r | it is rotated 90 degrees clockwise
		Graphics()->QuadsSetSubsetFree(1.0f - (FullMiddleBarHeight / EndHeight), 1, 1.0f - (FullMiddleBarHeight / EndHeight), 0, 1, 0, 1, 1);
	}
	else
	{
		// Subset: btm_l, top_l, top_r, btm_r | it is rotated 90 degrees clockwise
		Graphics()->QuadsSetSubsetFree(0, 1, 0, 0, 1, 0, 1, 1);
	}
	IGraphics::CQuadItem QuadFull(x, y + EmptyMiddleBarHeight, BarWidth, FullMiddleBarHeight);
	Graphics()->QuadsDrawTL(&QuadFull, 1);
	Graphics()->QuadsEnd();

	// ending piece
	y += MiddleBarHeight;
	float EndingPieceProgress = 1;
	if(Progress <= EndProgressProportion)
	{
		EndingPieceProgress = Progress / EndProgressProportion;
	}
	// empty
	if(EndingPieceProgress < 1.0f)
	{
		Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudNinjaBarEmptyRight);
		Graphics()->QuadsBegin();
		Graphics()->SetColor(1.f, 1.f, 1.f, Alpha);
		// Subset: btm_l, top_l, top_m, btm_m | it is rotated 90 degrees clockwise
		Graphics()->QuadsSetSubsetFree(0, 1, 0, 0, ProgPct - ProgPct * EndingPieceProgress, 0, ProgPct - ProgPct * EndingPieceProgress, 1);
		IGraphics::CQuadItem QuadEmptyEnding(x, y, BarWidth, EndProgressHeight * (1.0f - EndingPieceProgress));
		Graphics()->QuadsDrawTL(&QuadEmptyEnding, 1);
		Graphics()->QuadsEnd();
	}
	// full
	Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudNinjaBarFullLeft);
	Graphics()->QuadsBegin();
	Graphics()->SetColor(1.f, 1.f, 1.f, Alpha);
	// Subset: btm_m, top_m, top_l, btm_l | it is mirrored on the horizontal axe and rotated 90 degrees counterclockwise
	Graphics()->QuadsSetSubsetFree(RestPct + ProgPct * EndingPieceProgress, 1, RestPct + ProgPct * EndingPieceProgress, 0, 0, 0, 0, 1);
	IGraphics::CQuadItem QuadFullEnding(x, y + (EndProgressHeight * (1.0f - EndingPieceProgress)), BarWidth, EndRestHeight + EndProgressHeight * EndingPieceProgress);
	Graphics()->QuadsDrawTL(&QuadFullEnding, 1);
	Graphics()->QuadsEnd();

	Graphics()->QuadsSetSubset(0, 0, 1, 1);
	Graphics()->SetColor(1.f, 1.f, 1.f, 1.f);
	Graphics()->WrapNormal();
}

void CHud::RenderSpectatorCount()
{
	if(!g_Config.m_ClShowhudSpectatorCount)
	{
		return;
	}

	int Count = 0;
	if(Client()->IsSixup())
	{
		for(int i = 0; i < MAX_CLIENTS; i++)
		{
			if(i == GameClient()->m_aLocalIds[0] || (GameClient()->Client()->DummyConnected() && i == GameClient()->m_aLocalIds[1]))
				continue;

			if(Client()->m_TranslationContext.m_aClients[i].m_PlayerFlags7 & protocol7::PLAYERFLAG_WATCHING)
			{
				Count++;
			}
		}
	}
	else
	{
		const CNetObj_SpectatorCount *pSpectatorCount = GameClient()->m_Snap.m_pSpectatorCount;
		if(!pSpectatorCount)
		{
			m_LastSpectatorCountTick = Client()->GameTick(g_Config.m_ClDummy);
			return;
		}
		Count = pSpectatorCount->m_NumSpectators;
	}

	if(Count == 0)
	{
		m_LastSpectatorCountTick = Client()->GameTick(g_Config.m_ClDummy);
		return;
	}

	// 1 second delay
	if(Client()->GameTick(g_Config.m_ClDummy) < m_LastSpectatorCountTick + Client()->GameTickSpeed())
		return;

	char aBuf[16];
	str_format(aBuf, sizeof(aBuf), "%d", Count);

	const float Fontsize = 6.0f;
	const float BoxHeight = 14.f;
	const float BoxWidth = 13.f + TextRender()->TextWidth(Fontsize, aBuf);

	float StartX = m_Width - BoxWidth;
	float StartY = 285.0f - BoxHeight - 4; // 4 units distance to the next display;
	if(g_Config.m_ClShowhudPlayerPosition || g_Config.m_ClShowhudPlayerSpeed || g_Config.m_ClShowhudPlayerAngle)
	{
		StartY -= 4;
	}
	StartY -= GetMovementInformationBoxHeight();

	if(g_Config.m_ClShowhudScore)
	{
		StartY -= 56;
	}

	if(g_Config.m_ClShowhudDummyActions && !(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER) && Client()->DummyConnected())
	{
		StartY = StartY - 29.0f - 4; // dummy actions height and padding
	}

	Graphics()->DrawRect(StartX, StartY, BoxWidth, BoxHeight, ColorRGBA(0.0f, 0.0f, 0.0f, 0.4f), IGraphics::CORNER_L, 5.0f);

	float y = StartY + BoxHeight / 3;
	float x = StartX + 2;

	TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
	TextRender()->Text(x, y, Fontsize, FontIcon::EYE, -1.0f);
	TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
	TextRender()->Text(x + Fontsize + 3.f, y, Fontsize, aBuf, -1.0f);
}

void CHud::RenderDummyActions()
{
	if(!g_Config.m_ClShowhudDummyActions || (GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER) || !Client()->DummyConnected())
	{
		return;
	}
	if(g_Config.m_ClReivMenus)
	{
		const CUIRect Panel{m_Width - 47, m_CombatCounterBottom - 17, 38, 17};
		Graphics()->TextureClear();
		ReivStyle::Bay::Panel(Panel, 1, 5);
		static IGraphics::CTextureHandle s_Copy, s_Hammer;
		static bool s_Loaded = false;
		if(!s_Loaded)
		{
			s_Copy = Graphics()->LoadTexture("reiv-hud/dummy-copy.png", IStorage::TYPE_ALL);
			s_Hammer = Graphics()->LoadTexture("reiv-hud/dummy-hammer.png", IStorage::TYPE_ALL);
			s_Loaded = true;
		}
		const auto Icon = [&](const CUIRect &Slot, IGraphics::CTextureHandle Texture, bool Active) {
			if(!Texture.IsValid())
				return;
			Graphics()->TextureSet(Texture);
			Graphics()->QuadsBegin();
			Graphics()->SetColor(1.0f, 1.0f, 1.0f, Active ? 1.0f : 0.55f);
			IGraphics::CQuadItem Quad(Slot.Center().x, Slot.Center().y, 11.0f, 11.0f);
			Graphics()->QuadsDraw(&Quad, 1);
			Graphics()->QuadsEnd();
		};
		CUIRect Copy, Hammer;
		Panel.Margin(1.0f, &Copy);
		Copy.VSplitMid(&Copy, &Hammer, 1);
		if(g_Config.m_ClDummyCopyMoves)
			Copy.Draw(ColorRGBA(0x285661), IGraphics::CORNER_ALL, 4);
		if(g_Config.m_ClDummyHammer)
			Hammer.Draw(ColorRGBA(0x285661), IGraphics::CORNER_ALL, 4);
		Icon(Copy, s_Copy, g_Config.m_ClDummyCopyMoves);
		Icon(Hammer, s_Hammer, g_Config.m_ClDummyHammer);
		Graphics()->TextureClear();
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		return;
	}
	// render small dummy actions hud
	const float BoxHeight = 29.0f;
	const float BoxWidth = 16.0f;

	float StartX = m_Width - BoxWidth;
	float StartY = 285.0f - BoxHeight - 4; // 4 units distance to the next display;
	if(g_Config.m_ClShowhudPlayerPosition || g_Config.m_ClShowhudPlayerSpeed || g_Config.m_ClShowhudPlayerAngle)
	{
		StartY -= 4;
	}
	StartY -= GetMovementInformationBoxHeight();

	if(g_Config.m_ClShowhudScore)
	{
		StartY -= 56;
	}

	Graphics()->DrawRect(StartX, StartY, BoxWidth, BoxHeight, ColorRGBA(0.0f, 0.0f, 0.0f, 0.4f), IGraphics::CORNER_L, 5.0f);

	float y = StartY + 2;
	float x = StartX + 2;
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 0.4f);
	if(g_Config.m_ClDummyHammer)
	{
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
	}
	Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudDummyHammer);
	Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_DummyHammerOffset, x, y);
	y += 13;
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 0.4f);
	if(g_Config.m_ClDummyCopyMoves)
	{
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
	}
	Graphics()->TextureSet(GameClient()->m_HudSkin.m_SpriteHudDummyCopy);
	Graphics()->RenderQuadContainerAsSprite(m_HudQuadContainerIndex, m_DummyCopyOffset, x, y);
}

inline int CHud::GetDigitsIndex(int Value, int Max)
{
	if(Value < 0)
	{
		Value *= -1;
	}
	int DigitsIndex = std::log10((Value ? Value : 1));
	if(DigitsIndex > Max)
	{
		DigitsIndex = Max;
	}
	if(DigitsIndex < 0)
	{
		DigitsIndex = 0;
	}
	return DigitsIndex;
}

inline float CHud::GetMovementInformationBoxHeight()
{
	if(GameClient()->m_Snap.m_SpecInfo.m_Active && (GameClient()->m_Snap.m_SpecInfo.m_SpectatorId == SPEC_FREEVIEW || GameClient()->m_aClients[GameClient()->m_Snap.m_SpecInfo.m_SpectatorId].m_SpecCharPresent))
		return g_Config.m_ClShowhudPlayerPosition ? 3.0f * MOVEMENT_INFORMATION_LINE_HEIGHT + 2.0f : 0.0f;
	float BoxHeight = 3.0f * MOVEMENT_INFORMATION_LINE_HEIGHT * (g_Config.m_ClShowhudPlayerPosition + g_Config.m_ClShowhudPlayerSpeed) + 2.0f * MOVEMENT_INFORMATION_LINE_HEIGHT * g_Config.m_ClShowhudPlayerAngle;
	if(g_Config.m_ClShowhudPlayerPosition || g_Config.m_ClShowhudPlayerSpeed || g_Config.m_ClShowhudPlayerAngle)
	{
		BoxHeight += 2.0f;
	}
	return BoxHeight;
}

void CHud::UpdateMovementInformationTextContainer(STextContainerIndex &TextContainer, float FontSize, float Value, float &PrevValue)
{
	Value = std::round(Value * 100.0f) / 100.0f; // Round to 2dp
	if(TextContainer.Valid() && PrevValue == Value)
		return;
	PrevValue = Value;

	char aBuf[128];
	str_format(aBuf, sizeof(aBuf), "%.2f", Value);

	CTextCursor Cursor;
	Cursor.m_FontSize = FontSize;
	TextRender()->RecreateTextContainer(TextContainer, &Cursor, aBuf);
}

void CHud::RenderMovementInformationTextContainer(STextContainerIndex &TextContainer, const ColorRGBA &Color, float X, float Y)
{
	if(TextContainer.Valid())
	{
		TextRender()->RenderTextContainer(TextContainer, Color, TextRender()->DefaultTextOutlineColor(), X - TextRender()->GetBoundingBoxTextContainer(TextContainer).m_W, Y);
	}
}

CHud::CMovementInformation CHud::GetMovementInformation(int ClientId, int Conn) const
{
	CMovementInformation Out;
	if(ClientId == SPEC_FREEVIEW)
	{
		Out.m_Pos = GameClient()->m_Camera.m_Center / 32.0f;
	}
	else if(GameClient()->m_aClients[ClientId].m_SpecCharPresent)
	{
		Out.m_Pos = GameClient()->m_aClients[ClientId].m_SpecChar / 32.0f;
	}
	else
	{
		const CNetObj_Character *pPrevChar = &GameClient()->m_Snap.m_aCharacters[ClientId].m_Prev;
		const CNetObj_Character *pCurChar = &GameClient()->m_Snap.m_aCharacters[ClientId].m_Cur;
		const float IntraTick = Client()->IntraGameTick(Conn);

		// To make the player position relative to blocks we need to divide by the block size
		Out.m_Pos = mix(vec2(pPrevChar->m_X, pPrevChar->m_Y), vec2(pCurChar->m_X, pCurChar->m_Y), IntraTick) / 32.0f;

		const vec2 Vel = mix(vec2(pPrevChar->m_VelX, pPrevChar->m_VelY), vec2(pCurChar->m_VelX, pCurChar->m_VelY), IntraTick);

		float VelspeedX = Vel.x / 256.0f * Client()->GameTickSpeed();
		if(Vel.x >= -1.0f && Vel.x <= 1.0f)
		{
			VelspeedX = 0.0f;
		}
		float VelspeedY = Vel.y / 256.0f * Client()->GameTickSpeed();
		if(Vel.y >= -128.0f && Vel.y <= 128.0f)
		{
			VelspeedY = 0.0f;
		}
		// We show the speed in Blocks per Second (Bps) and therefore have to divide by the block size
		Out.m_Speed.x = VelspeedX / 32.0f;
		float VelspeedLength = length(vec2(Vel.x, Vel.y) / 256.0f) * Client()->GameTickSpeed();
		// Todo: Use Velramp tuning of each individual player
		// Since these tuning parameters are almost never changed, the default values are sufficient in most cases
		float Ramp = VelocityRamp(VelspeedLength, GameClient()->m_aTuning[Conn].m_VelrampStart, GameClient()->m_aTuning[Conn].m_VelrampRange, GameClient()->m_aTuning[Conn].m_VelrampCurvature);
		Out.m_Speed.x *= Ramp;
		Out.m_Speed.y = VelspeedY / 32.0f;

		float Angle = GameClient()->m_Players.GetPlayerTargetAngle(pPrevChar, pCurChar, ClientId, IntraTick);
		if(Angle < 0.0f)
		{
			Angle += 2.0f * pi;
		}
		Out.m_Angle = Angle * 180.0f / pi;
	}
	return Out;
}

void CHud::RenderMovementInformation()
{
	const int ClientId = GameClient()->m_Snap.m_SpecInfo.m_Active ? GameClient()->m_Snap.m_SpecInfo.m_SpectatorId : GameClient()->m_Snap.m_LocalClientId;
	const bool PosOnly = ClientId == SPEC_FREEVIEW || (GameClient()->m_aClients[ClientId].m_SpecCharPresent);
	// Draw the information depending on settings: Position, speed and target angle
	// This display is only to present the available information from the last snapshot, not to interpolate or predict
	if(!g_Config.m_ClShowhudPlayerPosition && (PosOnly || (!g_Config.m_ClShowhudPlayerSpeed && !g_Config.m_ClShowhudPlayerAngle)))
	{
		return;
	}
	const float LineSpacer = 1.0f; // above and below each entry
	const float Fontsize = 6.0f;

	float BoxHeight = GetMovementInformationBoxHeight();
	const float BoxWidth = 62.0f;

	float StartX = m_Width - BoxWidth;
	float StartY = 285.0f - BoxHeight - 4.0f; // 4 units distance to the next display;
	if(g_Config.m_ClShowhudScore)
	{
		StartY -= 56.0f;
	}

	Graphics()->DrawRect(StartX, StartY, BoxWidth, BoxHeight, ColorRGBA(0.0f, 0.0f, 0.0f, 0.4f), IGraphics::CORNER_L, 5.0f);

	const CMovementInformation Info = GetMovementInformation(ClientId, g_Config.m_ClDummy);

	float y = StartY + LineSpacer * 2.0f;
	const float LeftX = StartX + 2.0f;
	const float RightX = m_Width - 2.0f;

	if(g_Config.m_ClShowhudPlayerPosition)
	{
		TextRender()->Text(LeftX, y, Fontsize, Localize("Position:"), -1.0f);
		y += MOVEMENT_INFORMATION_LINE_HEIGHT;

		TextRender()->Text(LeftX, y, Fontsize, "X:", -1.0f);
		UpdateMovementInformationTextContainer(m_aPlayerPositionContainers[0], Fontsize, Info.m_Pos.x, m_aPlayerPrevPosition[0]);
		RenderMovementInformationTextContainer(m_aPlayerPositionContainers[0], TextRender()->DefaultTextColor(), RightX, y);
		y += MOVEMENT_INFORMATION_LINE_HEIGHT;

		TextRender()->Text(LeftX, y, Fontsize, "Y:", -1.0f);
		UpdateMovementInformationTextContainer(m_aPlayerPositionContainers[1], Fontsize, Info.m_Pos.y, m_aPlayerPrevPosition[1]);
		RenderMovementInformationTextContainer(m_aPlayerPositionContainers[1], TextRender()->DefaultTextColor(), RightX, y);
		y += MOVEMENT_INFORMATION_LINE_HEIGHT;
	}

	if(PosOnly)
		return;

	if(g_Config.m_ClShowhudPlayerSpeed)
	{
		TextRender()->Text(LeftX, y, Fontsize, Localize("Speed:"), -1.0f);
		y += MOVEMENT_INFORMATION_LINE_HEIGHT;

		const char aaCoordinates[][4] = {"X:", "Y:"};
		for(int i = 0; i < 2; i++)
		{
			ColorRGBA Color(1.0f, 1.0f, 1.0f, 1.0f);
			if(m_aLastPlayerSpeedChange[i] == ESpeedChange::INCREASE)
				Color = ColorRGBA(0.0f, 1.0f, 0.0f, 1.0f);
			if(m_aLastPlayerSpeedChange[i] == ESpeedChange::DECREASE)
				Color = ColorRGBA(1.0f, 0.5f, 0.5f, 1.0f);
			TextRender()->Text(LeftX, y, Fontsize, aaCoordinates[i], -1.0f);
			UpdateMovementInformationTextContainer(m_aPlayerSpeedTextContainers[i], Fontsize, i == 0 ? Info.m_Speed.x : Info.m_Speed.y, m_aPlayerPrevSpeed[i]);
			RenderMovementInformationTextContainer(m_aPlayerSpeedTextContainers[i], Color, RightX, y);
			y += MOVEMENT_INFORMATION_LINE_HEIGHT;
		}

		TextRender()->TextColor(1.0f, 1.0f, 1.0f, 1.0f);
	}

	if(g_Config.m_ClShowhudPlayerAngle)
	{
		TextRender()->Text(LeftX, y, Fontsize, Localize("Angle:"), -1.0f);
		y += MOVEMENT_INFORMATION_LINE_HEIGHT;

		UpdateMovementInformationTextContainer(m_PlayerAngleTextContainerIndex, Fontsize, Info.m_Angle, m_PlayerPrevAngle);
		RenderMovementInformationTextContainer(m_PlayerAngleTextContainerIndex, TextRender()->DefaultTextColor(), RightX, y);
	}
}

void CHud::RenderSpectatorHud()
{
	if(!g_Config.m_ClShowhudSpectator)
		return;

	// draw the text
	char aBuf[128];
	if(GameClient()->m_MultiView.IsActivated())
	{
		str_copy(aBuf, Localize("Multi-View"));
	}
	else if(GameClient()->m_Snap.m_SpecInfo.m_SpectatorId != SPEC_FREEVIEW)
	{
		const auto &Player = GameClient()->m_aClients[GameClient()->m_Snap.m_SpecInfo.m_SpectatorId];
		if(g_Config.m_ClShowIds)
			str_format(aBuf, sizeof(aBuf), Localize("Following %d: %s", "Spectating"), Player.ClientId(), Player.m_aName);
		else
			str_format(aBuf, sizeof(aBuf), Localize("Following %s", "Spectating"), Player.m_aName);
	}
	else
	{
		str_copy(aBuf, Localize("Free-View"));
	}
	const float LabelWidth = TextRender()->TextWidth(7.0f, aBuf);
	const float Width = LabelWidth + 16.0f;
	const float X = (m_Width - Width) * 0.5f;
	Graphics()->DrawRect(X, m_Height - 16.0f, Width, 12.0f, ColorRGBA(0.04f, 0.05f, 0.07f, 0.55f), IGraphics::CORNER_ALL, 6.0f);
	TextRender()->Text(X + 8.0f, m_Height - 13.5f, 7.0f, aBuf, -1.0f);

	// draw the camera info
	if(Client()->State() != IClient::STATE_DEMOPLAYBACK && GameClient()->m_Camera.SpectatingPlayer() && GameClient()->m_Camera.CanUseAutoSpecCamera() && g_Config.m_ClSpecAutoSync)
	{
		bool AutoSpecCameraEnabled = GameClient()->m_Camera.m_AutoSpecCamera;
		const char *pLabelText = Localize("AUTO", "Spectating Camera Mode Icon");
		const float TextWidth = TextRender()->TextWidth(6.0f, pLabelText);

		constexpr float RightMargin = 4.0f;
		constexpr float IconWidth = 6.0f;
		constexpr float Padding = 3.0f;
		const float TagWidth = IconWidth + TextWidth + Padding * 3.0f;
		const float TagX = m_Width - RightMargin - TagWidth;
		Graphics()->DrawRect(TagX, m_Height - 12.0f, TagWidth, 10.0f, ColorRGBA(1.0f, 1.0f, 1.0f, AutoSpecCameraEnabled ? 0.50f : 0.10f), IGraphics::CORNER_ALL, 2.5f);
		TextRender()->TextColor(1, 1, 1, AutoSpecCameraEnabled ? 1.0f : 0.65f);
		TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
		TextRender()->Text(TagX + Padding, m_Height - 10.0f, 6.0f, FontIcon::CAMERA, -1.0f);
		TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
		TextRender()->Text(TagX + Padding + IconWidth + Padding, m_Height - 10.0f, 6.0f, pLabelText, -1.0f);
		TextRender()->TextColor(1, 1, 1, 1);
	}
}

void CHud::RenderLocalTime(float x)
{
	if(!g_Config.m_ClShowLocalTimeAlways && !GameClient()->m_Scoreboard.IsActive())
		return;

	// draw the box
	Graphics()->DrawRect(x - 30.0f, 0.0f, 25.0f, 12.5f, ColorRGBA(0.0f, 0.0f, 0.0f, 0.4f), IGraphics::CORNER_B, 3.75f);

	// draw the text
	char aTimeStr[6];
	str_timestamp_format(aTimeStr, sizeof(aTimeStr), "%H:%M");
	TextRender()->Text(x - 25.0f, (12.5f - 5.f) / 2.f, 5.0f, aTimeStr, -1.0f);
}

void CHud::OnNewSnapshot()
{
	const int64_t Now = time_get();
	for(int Connection = 0; Connection < NUM_DUMMIES; ++Connection)
	{
		const int LocalId = GameClient()->m_aLocalIds[Connection];
		if(in_range(LocalId, MAX_CLIENTS - 1) && GameClient()->m_Snap.m_aCharacters[LocalId].m_Active)
		{
			if(!m_aLifeStarted[Connection])
				m_aLifeStarted[Connection] = Now;
		}
		else
			m_aLifeStarted[Connection] = 0;
		for(int Id = 0; Id < MAX_CLIENTS; ++Id)
			if(!GameClient()->m_aClients[Id].m_Active)
				m_aaRivals[Connection][Id] = {};
	}

	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;
	if(!GameClient()->m_Snap.m_pGameInfoObj)
		return;

	int ClientId = -1;
	if(GameClient()->m_Snap.m_pLocalCharacter && !GameClient()->m_Snap.m_SpecInfo.m_Active && !(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER))
		ClientId = GameClient()->m_Snap.m_LocalClientId;
	else if(GameClient()->m_Snap.m_SpecInfo.m_Active)
		ClientId = GameClient()->m_Snap.m_SpecInfo.m_SpectatorId;

	if(ClientId == -1)
		return;

	const CNetObj_Character *pPrevChar = &GameClient()->m_Snap.m_aCharacters[ClientId].m_Prev;
	const CNetObj_Character *pCurChar = &GameClient()->m_Snap.m_aCharacters[ClientId].m_Cur;
	const float IntraTick = Client()->IntraGameTick(g_Config.m_ClDummy);
	ivec2 Vel = mix(ivec2(pPrevChar->m_VelX, pPrevChar->m_VelY), ivec2(pCurChar->m_VelX, pCurChar->m_VelY), IntraTick);

	CCharacter *pChar = GameClient()->m_PredictedWorld.GetCharacterById(ClientId);
	if(pChar && pChar->IsGrounded())
		Vel.y = 0;

	int aVels[2] = {Vel.x, Vel.y};

	for(int i = 0; i < 2; i++)
	{
		int AbsVel = abs(aVels[i]);
		if(AbsVel > m_aPlayerSpeed[i])
		{
			m_aLastPlayerSpeedChange[i] = ESpeedChange::INCREASE;
		}
		if(AbsVel < m_aPlayerSpeed[i])
		{
			m_aLastPlayerSpeedChange[i] = ESpeedChange::DECREASE;
		}
		if(AbsVel < 2)
		{
			m_aLastPlayerSpeedChange[i] = ESpeedChange::NONE;
		}
		m_aPlayerSpeed[i] = AbsVel;
	}
}

void CHud::OnRender()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	if(!GameClient()->m_Snap.m_pGameInfoObj)
		return;

	m_Width = 300.0f * Graphics()->ScreenAspect();
	m_Height = 300.0f;
	Graphics()->MapScreenToSize(m_Width, m_Height);

#if defined(CONF_VIDEORECORDER)
	if((IVideo::Current() && g_Config.m_ClVideoShowhud) || (!IVideo::Current() && g_Config.m_ClShowhud))
#else
	if(g_Config.m_ClShowhud)
#endif
	{
		if(GameClient()->m_Snap.m_pLocalCharacter && !GameClient()->m_Snap.m_SpecInfo.m_Active && !(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER))
		{
			if(g_Config.m_ClShowhudHealthAmmo)
			{
				RenderAmmoHealthAndArmor(GameClient()->m_Snap.m_pLocalCharacter);
			}
			if(GameClient()->m_Snap.m_aCharacters[GameClient()->m_Snap.m_LocalClientId].m_HasExtendedData && g_Config.m_ClShowhudDDRace && GameClient()->m_GameInfo.m_HudDDRace)
			{
				RenderPlayerState(GameClient()->m_Snap.m_LocalClientId);
			}
			RenderSpectatorCount();
			RenderMovementInformation();
		}
		else if(GameClient()->m_Snap.m_SpecInfo.m_Active)
		{
			int SpectatorId = GameClient()->m_Snap.m_SpecInfo.m_SpectatorId;
			if(SpectatorId != SPEC_FREEVIEW && g_Config.m_ClShowhudHealthAmmo)
			{
				RenderAmmoHealthAndArmor(&GameClient()->m_Snap.m_aCharacters[SpectatorId].m_Cur);
			}
			if(SpectatorId != SPEC_FREEVIEW &&
				GameClient()->m_Snap.m_aCharacters[SpectatorId].m_HasExtendedData &&
				g_Config.m_ClShowhudDDRace &&
				(!GameClient()->m_MultiView.IsActivated() || GameClient()->m_MultiView.ShowHud()) &&
				GameClient()->m_GameInfo.m_HudDDRace)
			{
				RenderPlayerState(SpectatorId);
			}
			RenderMovementInformation();
			RenderSpectatorHud();
		}

		RenderStatusIsland();
		RenderRecordingIndicators();
		if(!g_Config.m_ClReivMenus || !GameClient()->m_Scoreboard.IsActive())
		{
			m_CombatCounterBottom = 226.0f;
			if(g_Config.m_ClShowhudScore)
				RenderScoreHud();
			if(g_Config.m_ClReivMenus)
			{
				const float Movement = GetMovementInformationBoxHeight();
				if(Movement > 0)
					m_CombatCounterBottom = std::min(m_CombatCounterBottom, 277.0f - Movement - (g_Config.m_ClShowhudScore ? 56 : 0));
				else if(!g_Config.m_ClShowhudScore)
					m_CombatCounterBottom = m_Height - 9;
			}
			RenderDummyActions();
			RenderCombatCounters();
		}
		RenderFrozenTees();
		if(!g_Config.m_ClStatusIsland)
		{
			if(g_Config.m_ClShowhudTimer && GameClient()->m_Snap.m_pGameInfoObj)
			{
				RenderGameTimer();
				RenderWarmupTimer();
			}
			RenderDDRaceEffects();
			RenderTextInfo();
			RenderConnectionWarning();
			RenderLocalTime((m_Width / 7) * 3);
		}

		if(!g_Config.m_ClStatusIsland || !g_Config.m_ClIslandVote)
			GameClient()->m_Voting.Render();
		if(g_Config.m_ClShowRecord)
			RenderRecord();
	}
	RenderCursor();
}

void CHud::OnConsoleInit()
{
	Console()->Register("reiv_combat_reset", "?i[session]", CFGFLAG_CLIENT, ConResetCombatCounters, this, "Reset map counters (pass 1 to also reset session counters)");
}

void CHud::ConResetCombatCounters(IConsole::IResult *pResult, void *pUser)
{
	auto &Hud = *static_cast<CHud *>(pUser);
	Hud.OnMapLoad();
	if(pResult->NumArguments() && pResult->GetInteger(0))
		for(auto &Counter : Hud.m_aCombatCounters)
			Counter.m_Session = {};
}

void CHud::OnMapLoad()
{
	for(auto &Counter : m_aCombatCounters)
		Counter.m_Map = {};
}

void CHud::OnStateChange(int NewState, int OldState)
{
	if(OldState == IClient::STATE_ONLINE && NewState != IClient::STATE_ONLINE)
		SaveCombatCounters();
}

void CHud::OnShutdown()
{
	SaveCombatCounters();
}

void CHud::RecordCombatCounter(int Connection, bool Kill, bool Suicide)
{
	auto &Counter = m_aCombatCounters[Connection];
	for(auto *pScope : {&Counter.m_Map, &Counter.m_Session, &Counter.m_Lifetime})
	{
		if(Kill)
			++pScope->m_Kills;
		else if(Suicide)
			++pScope->m_Suicides;
		else
			++pScope->m_Deaths;
	}
	m_CombatCountersDirty = true;
}

void CHud::SaveCombatCounters()
{
	if(!m_CombatCountersDirty)
		return;
	IOHANDLE File = Storage()->OpenFile("reiv-combat-v1.tmp", IOFLAG_WRITE, IStorage::TYPE_SAVE);
	if(!File)
		return;
	char aData[192];
	const auto &Main = m_aCombatCounters[0].m_Lifetime;
	const auto &Dummy = m_aCombatCounters[1].m_Lifetime;
	const int Size = str_format(aData, sizeof(aData), "%" PRIu64 " %" PRIu64 " %" PRIu64 "\n%" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n",
		Main.m_Kills, Main.m_Deaths, Main.m_Suicides, Dummy.m_Kills, Dummy.m_Deaths, Dummy.m_Suicides, uint64_t{0});
	const bool Written = io_write(File, aData, Size) == static_cast<unsigned>(Size) && io_flush(File) == 0;
	const bool Closed = io_close(File) == 0;
	if(Written && Closed && Storage()->RenameFile("reiv-combat-v1.tmp", "reiv-combat-v1.txt", IStorage::TYPE_SAVE))
		m_CombatCountersDirty = false;
}

void CHud::ResetRivals()
{
	if(!m_IslandNotices.empty() && m_IslandNotices.front().m_CombatDuration)
		m_IslandNoticeAt = 0;
	std::erase_if(m_IslandNotices, [](const SIslandNotice &Notice) { return Notice.m_CombatDuration != 0; });
	for(auto &aRivals : m_aaRivals)
		for(auto &Rival : aRivals)
			Rival = {};
	for(int Connection = 0; Connection < NUM_DUMMIES; ++Connection)
	{
		m_aLifeStarted[Connection] = 0;
		m_aLifeStreak[Connection] = 0;
	}
	m_CombatCard = {};
}

CHud::CRival &CHud::RivalFor(int Connection, int ClientId)
{
	auto &Rival = m_aaRivals[Connection][ClientId];
	const auto &Player = GameClient()->m_aClients[ClientId];
	if(str_comp(Rival.m_aName, Player.m_aName) != 0 || str_comp(Rival.m_aClan, Player.m_aClan) != 0)
	{
		Rival = {};
		str_copy(Rival.m_aName, Player.m_aName);
		str_copy(Rival.m_aClan, Player.m_aClan);
	}
	return Rival;
}

bool CHud::NemesisBadge(int ClientId, char *pText, int Size) const
{
	if(!g_Config.m_ClNemesisThreshold || !in_range(ClientId, MAX_CLIENTS - 1))
		return false;
	const auto &Rival = m_aaRivals[g_Config.m_ClDummy][ClientId];
	const auto &Player = GameClient()->m_aClients[ClientId];
	if(!Player.m_Active || Rival.m_Unanswered < g_Config.m_ClNemesisThreshold ||
		str_comp(Rival.m_aName, Player.m_aName) || str_comp(Rival.m_aClan, Player.m_aClan))
		return false;
	const char *apIcons[] = {"★", "◆", "✕"};
	str_format(pText, Size, "%s %d–%d", apIcons[g_Config.m_ClNemesisIcon], Rival.m_Kills, Rival.m_Deaths);
	return true;
}

void CHud::QueueCombatIsland(const char *pText, int Duration)
{
	if(m_IslandNotices.size() >= 32)
		return;
	auto &Notice = m_IslandNotices.emplace_back();
	Notice.m_CombatDuration = Duration;
	str_copy(Notice.m_aCombatText, pText);
	str_utf8_fix_truncation(Notice.m_aCombatText);
	Notice.m_At = time_get();
}

void CHud::RecordCombatEvent(int Connection, int Opponent, int Weapon, bool Kill, bool Suicide, int Spike, float Distance, bool TrackRival)
{
	const int64_t Now = time_get();
	CRival *pRival = in_range(Opponent, MAX_CLIENTS - 1) && GameClient()->m_aClients[Opponent].m_Active ?
				 &RivalFor(Connection, Opponent) :
				 nullptr;
	const char *pName = pRival ? GameClient()->ReivDisplayName(Opponent) : Suicide ? Localize("Suicide") :
											 Localize("Map or unknown cause");
	if(Kill)
	{
		++m_aLifeStreak[Connection];
		if(!pRival)
			return;
		++pRival->m_Kills;
		pRival->m_Unanswered = 0;
		return;
	}
	else
	{
		const int Life = m_aLifeStarted[Connection] ? static_cast<int>((Now - m_aLifeStarted[Connection]) / time_freq()) : -1;
		const int Streak = m_aLifeStreak[Connection];
		m_aLifeStreak[Connection] = 0;
		m_aLifeStarted[Connection] = 0;
		bool NewNemesis = false;
		if(pRival && TrackRival)
		{
			++pRival->m_Deaths;
			++pRival->m_Unanswered;
			NewNemesis = g_Config.m_ClNemesisThreshold && pRival->m_Unanswered == g_Config.m_ClNemesisThreshold;
			if(NewNemesis)
			{
				char aMessage[128];
				str_format(aMessage, sizeof(aMessage), "%s · %s", Localize("Nemesis"), pName);
				if(g_Config.m_ClStatusIsland)
					QueueCombatIsland(aMessage);
			}
		}
		if(!g_Config.m_ClDeathRecap || Connection != g_Config.m_ClDummy)
			return;
		const char *apWeapons[] = {Localize("Hammer"), Localize("Gun"), Localize("Shotgun"), Localize("Grenade"), Localize("Laser"), Localize("Ninja")};
		const char *pCause = Suicide                                                        ? Localize("Suicide") :
				     Weapon >= 0 && Weapon < static_cast<int>(std::size(apWeapons)) ? apWeapons[Weapon] :
												      Localize("Map or unknown cause");
		const char *apSpikes[] = {Localize("Gold spike"), Localize("Green spike"), Localize("Red spike"), Localize("Blue spike"), Localize("Purple spike"), Localize("Spike")};
		if(Spike >= 0 && Spike < static_cast<int>(std::size(apSpikes)))
			pCause = apSpikes[Spike];
		m_CombatCard = {};
		m_CombatCard.m_Time = Now;
		str_copy(m_CombatCard.m_aTitle, Localize("Death recap"));
		str_copy(m_CombatCard.m_aName, pRival ? pName : pCause);
		if(pRival)
			str_format(m_CombatCard.m_aDetails, sizeof(m_CombatCard.m_aDetails), "%s · %s: %d", pCause, Localize("Streak"), Streak);
		else
			str_format(m_CombatCard.m_aDetails, sizeof(m_CombatCard.m_aDetails), "%s: %d", Localize("Streak"), Streak);
		const auto Add = [&](const char *pFormat, auto... Args) {
			char aExtra[48];
			str_format(aExtra, sizeof(aExtra), pFormat, Args...);
			str_append(m_CombatCard.m_aDetails, aExtra);
		};
		if(Life >= 0)
			Add(" · %d:%02d", Life / 60, Life % 60);
		if(pRival && TrackRival)
			Add(" · %d–%d", pRival->m_Kills, pRival->m_Deaths);
		if(Distance >= 0.0f)
			Add(" · %.1f %s", Distance, Localize("tiles"));
	}
	if(pRival)
	{
		m_CombatCard.m_SkinClient = Opponent;
		str_copy(m_CombatCard.m_aSkinName, pRival->m_aName);
		str_copy(m_CombatCard.m_aSkinClan, pRival->m_aClan);
	}
}

bool CHud::DeathRecapActive() const
{
	return g_Config.m_ClDeathRecap && m_CombatCard.m_Time && Client()->State() == IClient::STATE_ONLINE &&
	       time_get() - m_CombatCard.m_Time < g_Config.m_ClDeathRecapSeconds * time_freq();
}

void CHud::DrawCombatCard(const CUIRect &Bounds)
{
	if(!DeathRecapActive())
		return;
	const float Alpha = 1.0f;
	const float Scale = std::min(g_Config.m_ClDeathRecapSize / 100.0f, Bounds.h / 39.0f);
	const CUIRect Card{Bounds.x, Bounds.y, Bounds.w, 39.0f * Scale};
	Graphics()->TextureClear();
	ReivStyle::DrawPanel(Card, Alpha * 0.88f, 5.0f);
	const auto Color = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClDeathRecapColor));
	float TextX = Card.x + 7.0f * Scale;
	const int Id = m_CombatCard.m_SkinClient;
	if(in_range(Id, MAX_CLIENTS - 1))
	{
		const auto &Player = GameClient()->m_aClients[Id];
		if(Player.m_Active && !str_comp(Player.m_aName, m_CombatCard.m_aSkinName) && !str_comp(Player.m_aClan, m_CombatCard.m_aSkinClan))
		{
			auto Tee = Player.m_RenderInfo;
			Tee.m_Size = 26.0f * Scale;
			RenderTools()->RenderIdleTeeAtCenter(&Tee, vec2(Card.x + 17.0f * Scale, Card.Center().y), Alpha);
			TextX += 26.0f * Scale;
		}
	}
	const auto Line = [&](const char *pText, float Offset, float Font, ColorRGBA Tint) {
		TextRender()->TextColor(Tint.WithAlpha(Alpha));
		CTextCursor Cursor;
		Cursor.SetPosition(vec2(TextX, Card.y + Offset * Scale));
		Cursor.m_FontSize = Font * Scale;
		Cursor.m_LineWidth = std::max(1.0f, Card.x + Card.w - TextX - 4.0f);
		Cursor.m_Flags = TEXTFLAG_RENDER | TEXTFLAG_ELLIPSIS_AT_END;
		TextRender()->TextEx(&Cursor, pText, -1);
	};
	Line(m_CombatCard.m_aTitle, 4.0f, 7.0f, Color);
	Line(m_CombatCard.m_aName, 13.0f, 10.0f, ReivStyle::TEXT);
	Line(m_CombatCard.m_aDetails, 26.0f, 6.5f, ReivStyle::MUTED);
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CHud::RenderFrozenTees()
{
	if(!g_Config.m_ClFrozenTeesHud || Client()->State() != IClient::STATE_ONLINE)
		return;

	const auto &Snap = GameClient()->m_Snap;
	const int Local = Snap.m_LocalClientId;
	if(!in_range(Local, MAX_CLIENTS - 1) || !Snap.m_aCharacters[Local].m_Active || Snap.m_SpecInfo.m_Active)
		return;
	const int Tick = Client()->GameTick(g_Config.m_ClDummy);
	const vec2 Position = GameClient()->m_aClients[Local].m_RenderPos;
	int Nearby = 0;
	for(int Id = 0; Id < MAX_CLIENTS; ++Id)
	{
		if(Id == Local || !Snap.m_aCharacters[Id].m_Active ||
			distance(GameClient()->m_aClients[Id].m_RenderPos, Position) > 480.0f)
			continue;
		const auto &Player = GameClient()->m_aClients[Id];
		if(!Player.m_DeepFrozen && !Player.m_LiveFrozen && Player.m_FreezeEnd <= Tick)
			return;
		++Nearby;
	}
	const auto &Self = GameClient()->m_aClients[Local];
	if(!Nearby || Self.m_DeepFrozen || Self.m_LiveFrozen || Self.m_FreezeEnd > Tick)
		return;
	TextRender()->TextColor(color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClFrozenLastColor)));
	TextRender()->Text(9.0f, 63.0f, 10.0f, g_Config.m_ClFrozenLastText, -1.0f);
	TextRender()->TextColor(TextRender()->DefaultTextColor());
}

void CHud::RenderCombatCounters()
{
	const int Mode = g_Config.m_ClCombatCounter;
	if(!Mode || Client()->State() != IClient::STATE_ONLINE)
		return;

	constexpr float Font = 6.5f;
	constexpr float Padding = 5.0f;
	uint64_t Kills = 0, Deaths = 0;
	for(const auto &Counter : m_aCombatCounters)
	{
		const auto &Counts = Mode == 1 ? Counter.m_Map : Mode == 2 ? Counter.m_Session :
									     Counter.m_Lifetime;
		Kills += Counts.m_Kills;
		Deaths += Counts.m_Deaths + (g_Config.m_ClCombatCounterSuicides ? Counts.m_Suicides : 0);
	}
	if(g_Config.m_ClReivMenus)
	{
		const bool Dummy = Client()->DummyConnected() && g_Config.m_ClShowhudDummyActions &&
				   !(GameClient()->m_Snap.m_pGameInfoObj->m_GameStateFlags & GAMESTATEFLAG_GAMEOVER);
		char aKills[32], aDeaths[32];
		str_format(aKills, sizeof(aKills), "%" PRIu64, Kills);
		str_format(aDeaths, sizeof(aDeaths), "%" PRIu64, Deaths);
		const float Left = std::max(35.0f, TextRender()->TextWidth(Font, aKills) + 20);
		const float Width = Left + std::max(35.0f, TextRender()->TextWidth(Font, aDeaths) + 20);
		const CUIRect Stats{m_Width - Width - (Dummy ? 51 : 9), m_CombatCounterBottom - 17, Width, 17};
		Graphics()->TextureClear();
		ReivStyle::Bay::Panel(Stats, 1, 5);
		const auto Counter = [&](float X, const char *pIcon, ColorRGBA Color, const char *pCount) {
			TextRender()->SetFontPreset(EFontPreset::ICON_FONT);
			TextRender()->TextColor(Color);
			TextRender()->Text(X + 5, Stats.y + 5, Font, pIcon, -1);
			TextRender()->SetFontPreset(EFontPreset::DEFAULT_FONT);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
			TextRender()->Text(X + 15, Stats.y + 5, Font, pCount, -1);
		};
		Counter(Stats.x, "\uF05B", ReivStyle::Bay::Accent, aKills);
		Counter(Stats.x + Left, "\uF54C", ColorRGBA(0xFF998A), aDeaths);
		return;
	}
	char aText[96];
	str_format(aText, sizeof(aText), "K %" PRIu64 "  /  D %" PRIu64, Kills, Deaths);
	const float Width = TextRender()->TextWidth(Font, aText) + Padding * 2.0f;
	const CUIRect Panel{m_Width - Width - 9.0f, m_CombatCounterBottom - Font - Padding * 2.0f, Width, Font + Padding * 2.0f};
	Graphics()->TextureClear();
	ReivStyle::DrawPanel(Panel, 0.82f, 5.0f);
	TextRender()->Text(Panel.x + Padding, Panel.y + Padding, Font, aText, -1.0f);
}

void CHud::OnConfirmedKill(int Victim)
{
	const uint64_t MultiKill = GameClient()->m_LocalProfile.CurrentMultiKill();
	QueueIslandNotice(GameClient()->m_aClients[Victim].m_aName,
		MultiKill ? static_cast<int>(std::min<uint64_t>(MultiKill, 2147483647)) : -1);
}

void CHud::OnMessage(int MsgType, void *pRawMsg)
{
	if(MsgType == NETMSGTYPE_SV_DDRACETIME || MsgType == NETMSGTYPE_SV_DDRACETIMELEGACY)
	{
		CNetMsg_Sv_DDRaceTime *pMsg = (CNetMsg_Sv_DDRaceTime *)pRawMsg;

		m_DDRaceTime = pMsg->m_Time;

		m_ShowFinishTime = pMsg->m_Finish != 0;
		if(m_ShowFinishTime)
			GameClient()->m_Pet.Celebrate();

		if(!m_ShowFinishTime)
		{
			m_TimeCpDiff = (float)pMsg->m_Check / 100;
			m_TimeCpLastReceivedTick = Client()->GameTick(g_Config.m_ClDummy);
		}
		else
		{
			m_IslandFinishedStartTick = m_IslandRunningStartTick;
			m_FinishTimeDiff = (float)pMsg->m_Check / 100;
			m_FinishTimeLastReceivedTick = Client()->GameTick(g_Config.m_ClDummy);
		}
	}
	else if(MsgType == NETMSGTYPE_SV_RECORD || MsgType == NETMSGTYPE_SV_RECORDLEGACY)
	{
		CNetMsg_Sv_Record *pMsg = (CNetMsg_Sv_Record *)pRawMsg;

		// NETMSGTYPE_SV_RACETIME on old race servers
		if(MsgType == NETMSGTYPE_SV_RECORDLEGACY && GameClient()->m_GameInfo.m_DDRaceRecordMessage)
		{
			m_DDRaceTime = pMsg->m_ServerTimeBest; // First value: m_Time

			m_FinishTimeLastReceivedTick = Client()->GameTick(g_Config.m_ClDummy);

			if(pMsg->m_PlayerTimeBest) // Second value: m_Check
			{
				m_TimeCpDiff = (float)pMsg->m_PlayerTimeBest / 100;
				m_TimeCpLastReceivedTick = Client()->GameTick(g_Config.m_ClDummy);
			}
		}
		else if(MsgType == NETMSGTYPE_SV_RECORD || GameClient()->m_GameInfo.m_RaceRecordMessage)
		{
			// ignore m_ServerTimeBest, it's handled by the game client
			m_aPlayerRecord[g_Config.m_ClDummy] = (float)pMsg->m_PlayerTimeBest / 100;
		}
	}
}

void CHud::RenderDDRaceEffects()
{
	if(m_DDRaceTime)
	{
		char aBuf[64];
		char aTime[32];
		if(m_ShowFinishTime && m_FinishTimeLastReceivedTick + Client()->GameTickSpeed() * 6 > Client()->GameTick(g_Config.m_ClDummy))
		{
			str_time(m_DDRaceTime, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
			str_format(aBuf, sizeof(aBuf), "Finish time: %s", aTime);

			// calculate alpha (4 sec 1 than get lower the next 2 sec)
			float Alpha = 1.0f;
			if(m_FinishTimeLastReceivedTick + Client()->GameTickSpeed() * 4 < Client()->GameTick(g_Config.m_ClDummy) && m_FinishTimeLastReceivedTick + Client()->GameTickSpeed() * 6 > Client()->GameTick(g_Config.m_ClDummy))
			{
				// lower the alpha slowly to blend text out
				Alpha = ((float)(m_FinishTimeLastReceivedTick + Client()->GameTickSpeed() * 6) - (float)Client()->GameTick(g_Config.m_ClDummy)) / (float)(Client()->GameTickSpeed() * 2);
			}

			TextRender()->TextColor(1, 1, 1, Alpha);
			CTextCursor Cursor;
			Cursor.SetPosition(vec2(150 * Graphics()->ScreenAspect() - TextRender()->TextWidth(12, aBuf) / 2, 20));
			Cursor.m_FontSize = 12.0f;
			TextRender()->RecreateTextContainer(m_DDRaceEffectsTextContainerIndex, &Cursor, aBuf);
			if(m_FinishTimeDiff != 0.0f && m_DDRaceEffectsTextContainerIndex.Valid())
			{
				if(m_FinishTimeDiff < 0)
				{
					str_time_float(-m_FinishTimeDiff, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
					str_format(aBuf, sizeof(aBuf), "-%s", aTime);
					TextRender()->TextColor(0.5f, 1.0f, 0.5f, Alpha); // green
				}
				else
				{
					str_time_float(m_FinishTimeDiff, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
					str_format(aBuf, sizeof(aBuf), "+%s", aTime);
					TextRender()->TextColor(1.0f, 0.5f, 0.5f, Alpha); // red
				}
				CTextCursor DiffCursor;
				DiffCursor.SetPosition(vec2(150 * Graphics()->ScreenAspect() - TextRender()->TextWidth(10, aBuf) / 2, 34));
				DiffCursor.m_FontSize = 10.0f;
				TextRender()->AppendTextContainer(m_DDRaceEffectsTextContainerIndex, &DiffCursor, aBuf);
			}
			if(m_DDRaceEffectsTextContainerIndex.Valid())
			{
				auto OutlineColor = TextRender()->DefaultTextOutlineColor();
				OutlineColor.a *= Alpha;
				TextRender()->RenderTextContainer(m_DDRaceEffectsTextContainerIndex, TextRender()->DefaultTextColor(), OutlineColor);
			}
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
		else if(g_Config.m_ClShowhudTimeCpDiff && !m_ShowFinishTime && m_TimeCpLastReceivedTick + Client()->GameTickSpeed() * 6 > Client()->GameTick(g_Config.m_ClDummy))
		{
			if(m_TimeCpDiff < 0)
			{
				str_time_float(-m_TimeCpDiff, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
				str_format(aBuf, sizeof(aBuf), "-%s", aTime);
			}
			else
			{
				str_time_float(m_TimeCpDiff, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
				str_format(aBuf, sizeof(aBuf), "+%s", aTime);
			}

			// calculate alpha (4 sec 1 than get lower the next 2 sec)
			float Alpha = 1.0f;
			if(m_TimeCpLastReceivedTick + Client()->GameTickSpeed() * 4 < Client()->GameTick(g_Config.m_ClDummy) && m_TimeCpLastReceivedTick + Client()->GameTickSpeed() * 6 > Client()->GameTick(g_Config.m_ClDummy))
			{
				// lower the alpha slowly to blend text out
				Alpha = ((float)(m_TimeCpLastReceivedTick + Client()->GameTickSpeed() * 6) - (float)Client()->GameTick(g_Config.m_ClDummy)) / (float)(Client()->GameTickSpeed() * 2);
			}

			if(m_TimeCpDiff > 0)
				TextRender()->TextColor(1.0f, 0.5f, 0.5f, Alpha); // red
			else if(m_TimeCpDiff < 0)
				TextRender()->TextColor(0.5f, 1.0f, 0.5f, Alpha); // green
			else if(!m_TimeCpDiff)
				TextRender()->TextColor(1, 1, 1, Alpha); // white

			CTextCursor Cursor;
			Cursor.SetPosition(vec2(150 * Graphics()->ScreenAspect() - TextRender()->TextWidth(10, aBuf) / 2, 20));
			Cursor.m_FontSize = 10.0f;
			TextRender()->RecreateTextContainer(m_DDRaceEffectsTextContainerIndex, &Cursor, aBuf);

			if(m_DDRaceEffectsTextContainerIndex.Valid())
			{
				auto OutlineColor = TextRender()->DefaultTextOutlineColor();
				OutlineColor.a *= Alpha;
				TextRender()->RenderTextContainer(m_DDRaceEffectsTextContainerIndex, TextRender()->DefaultTextColor(), OutlineColor);
			}
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
	}
}

void CHud::RenderRecord()
{
	if(GameClient()->m_MapBestTimeSeconds != FinishTime::UNSET && GameClient()->m_MapBestTimeSeconds != FinishTime::NOT_FINISHED_MILLIS)
	{
		char aBuf[64];
		TextRender()->Text(5, 75, 6, Localize("Server best:"), -1.0f);
		char aTime[32];
		int64_t TimeCentiseconds = static_cast<int64_t>(GameClient()->m_MapBestTimeSeconds) * 100 + static_cast<int64_t>(GameClient()->m_MapBestTimeMillis) / 10;
		str_time(TimeCentiseconds, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
		str_format(aBuf, sizeof(aBuf), "%s%s", GameClient()->m_MapBestTimeSeconds > 3600 ? "" : "   ", aTime);
		TextRender()->Text(53, 75, 6, aBuf, -1.0f);
	}

	if(GameClient()->m_ReceivedDDNetPlayerFinishTimes)
	{
		const int PlayerTimeSeconds = GameClient()->m_aClients[GameClient()->m_aLocalIds[g_Config.m_ClDummy]].m_FinishTimeSeconds;
		if(PlayerTimeSeconds != FinishTime::NOT_FINISHED_MILLIS)
		{
			char aBuf[64];
			TextRender()->Text(5, 82, 6, Localize("Personal best:"), -1.0f);
			char aTime[32];
			const int PlayerTimeMillis = GameClient()->m_aClients[GameClient()->m_aLocalIds[g_Config.m_ClDummy]].m_FinishTimeMillis;
			int64_t TimeCentiseconds = static_cast<int64_t>(PlayerTimeSeconds) * 100 + static_cast<int64_t>(PlayerTimeMillis) / 10;
			str_time(TimeCentiseconds, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
			str_format(aBuf, sizeof(aBuf), "%s%s", PlayerTimeSeconds > 3600 ? "" : "   ", aTime);
			TextRender()->Text(53, 82, 6, aBuf, -1.0f);
		}
	}
	else
	{
		const float PlayerRecord = m_aPlayerRecord[g_Config.m_ClDummy];
		if(PlayerRecord > 0.0f)
		{
			char aBuf[64];
			TextRender()->Text(5, 82, 6, Localize("Personal best:"), -1.0f);
			char aTime[32];
			str_time_float(PlayerRecord, ETimeFormat::HOURS_CENTISECS, aTime, sizeof(aTime));
			str_format(aBuf, sizeof(aBuf), "%s%s", PlayerRecord > 3600 ? "" : "   ", aTime);
			TextRender()->Text(53, 82, 6, aBuf, -1.0f);
		}
	}
}
