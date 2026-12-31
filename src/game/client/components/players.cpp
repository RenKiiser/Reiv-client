/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */

#include "players.h"

#include <base/color.h>
#include <base/dbg.h>
#include <base/math.h>
#include <base/str.h>
#include <base/time.h>

#include <engine/client/enums.h>
#include <engine/demo.h>
#include <engine/graphics.h>
#include <engine/shared/config.h>
#include <engine/textrender.h>

#include <generated/client_data.h>
#include <generated/client_data7.h>
#include <generated/protocol.h>

#include <game/client/animstate.h>
#include <game/client/components/controls.h>
#include <game/client/components/effects.h>
#include <game/client/components/flow.h>
#include <game/client/components/skins.h>
#include <game/client/components/sounds.h>
#include <game/client/gameclient.h>
#include <game/client/reiv_style.h>
#include <game/collision.h>
#include <game/gamecore.h>
#include <game/localization.h>
#include <game/mapitems.h>

#include <array>
#include <optional>

static float CalculateHandAngle(vec2 Dir, float AngleOffset)
{
	const float Angle = angle(Dir);
	if(Dir.x < 0.0f)
	{
		return Angle - AngleOffset;
	}
	else
	{
		return Angle + AngleOffset;
	}
}

static vec2 CalculateHandPosition(vec2 CenterPos, vec2 Dir, vec2 PostRotOffset)
{
	vec2 DirY = vec2(-Dir.y, Dir.x);
	if(Dir.x < 0.0f)
	{
		DirY = -DirY;
	}
	return CenterPos + Dir + Dir * PostRotOffset.x + DirY * PostRotOffset.y;
}

void CPlayers::RenderHand(const CTeeRenderInfo *pInfo, vec2 CenterPos, vec2 Dir, float AngleOffset, vec2 PostRotOffset, float Alpha)
{
	const vec2 HandPos = CalculateHandPosition(CenterPos, Dir, PostRotOffset);
	const float HandAngle = CalculateHandAngle(Dir, AngleOffset);
	if(pInfo->m_aSixup[g_Config.m_ClDummy].PartTexture(protocol7::SKINPART_HANDS).IsValid())
	{
		RenderHand7(pInfo, HandPos, HandAngle, Alpha);
	}
	else
	{
		RenderHand6(pInfo, HandPos, HandAngle, Alpha);
	}
}

void CPlayers::RenderHand7(const CTeeRenderInfo *pInfo, vec2 HandPos, float HandAngle, float Alpha)
{
	// in-game hand size is 15 when tee size is 64
	const float BaseSize = 15.0f * (pInfo->m_Size / 64.0f);
	IGraphics::CQuadItem QuadOutline(HandPos.x, HandPos.y, 2 * BaseSize, 2 * BaseSize);
	IGraphics::CQuadItem QuadHand = QuadOutline;

	Graphics()->TextureSet(pInfo->m_aSixup[g_Config.m_ClDummy].PartTexture(protocol7::SKINPART_HANDS));
	Graphics()->QuadsBegin();
	Graphics()->SetColor(pInfo->m_aSixup[g_Config.m_ClDummy].m_aColors[protocol7::SKINPART_HANDS].WithAlpha(Alpha));
	Graphics()->QuadsSetRotation(HandAngle);
	Graphics()->SelectSprite7(client_data7::SPRITE_TEE_HAND_OUTLINE);
	Graphics()->QuadsDraw(&QuadOutline, 1);
	Graphics()->SelectSprite7(client_data7::SPRITE_TEE_HAND);
	Graphics()->QuadsDraw(&QuadHand, 1);
	Graphics()->QuadsEnd();
}

void CPlayers::RenderHand6(const CTeeRenderInfo *pInfo, vec2 HandPos, float HandAngle, float Alpha)
{
	const CSkin::CSkinTextures *pSkinTextures = pInfo->m_CustomColoredSkin ? &pInfo->m_ColorableRenderSkin : &pInfo->m_OriginalRenderSkin;

	Graphics()->SetColor(pInfo->m_ColorBody.WithAlpha(Alpha));
	Graphics()->QuadsSetRotation(HandAngle);
	Graphics()->TextureSet(pSkinTextures->m_HandsOutline);
	Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, NUM_WEAPONS * 2, HandPos.x, HandPos.y);
	Graphics()->TextureSet(pSkinTextures->m_Hands);
	Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, NUM_WEAPONS * 2 + 1, HandPos.x, HandPos.y);
}

float CPlayers::GetPlayerTargetAngle(
	const CNetObj_Character *pPrevChar,
	const CNetObj_Character *pPlayerChar,
	int ClientId,
	float Intra)
{
	if(GameClient()->PredictDummy() && GameClient()->m_aLocalIds[!g_Config.m_ClDummy] == ClientId)
	{
		const CNetObj_PlayerInput &Input = g_Config.m_ClDummyHammer ? GameClient()->m_HammerInput : GameClient()->m_DummyInput;
		return angle(vec2(Input.m_TargetX, Input.m_TargetY));
	}

	// with dummy copy, use the same angle as local player
	if((GameClient()->m_Snap.m_LocalClientId == ClientId || (GameClient()->PredictDummy() && g_Config.m_ClDummyCopyMoves && GameClient()->m_aLocalIds[!g_Config.m_ClDummy] == ClientId)) &&
		!GameClient()->m_Snap.m_SpecInfo.m_Active && Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		// calculate what would be sent to the server from our current input
		vec2 Direction = normalize(vec2((int)GameClient()->m_Controls.m_aMousePos[g_Config.m_ClDummy].x, (int)GameClient()->m_Controls.m_aMousePos[g_Config.m_ClDummy].y));

		// fix direction if mouse is exactly in the center
		if(Direction == vec2(0.0f, 0.0f))
			Direction = vec2(1.0f, 0.0f);

		return angle(Direction);
	}

	// using unpredicted angle when rendering other players in-game
	if(ClientId >= 0)
		Intra = Client()->IntraGameTick(g_Config.m_ClDummy);

	if(ClientId >= 0 && GameClient()->m_Snap.m_aCharacters[ClientId].m_HasExtendedDisplayInfo)
	{
		const CNetObj_DDNetCharacter *pExtendedData = &GameClient()->m_Snap.m_aCharacters[ClientId].m_ExtendedData;
		const CNetObj_DDNetCharacter *pPrevExtendedData = GameClient()->m_Snap.m_aCharacters[ClientId].m_pPrevExtendedData;
		if(pPrevExtendedData)
		{
			float MixX = mix((float)pPrevExtendedData->m_TargetX, (float)pExtendedData->m_TargetX, Intra);
			float MixY = mix((float)pPrevExtendedData->m_TargetY, (float)pExtendedData->m_TargetY, Intra);
			return angle(vec2(MixX, MixY));
		}
		else
		{
			return angle(vec2(pExtendedData->m_TargetX, pExtendedData->m_TargetY));
		}
	}
	else
	{
		// If the player moves their weapon through top, then change
		// the end angle by 2*Pi, so that the mix function will use the
		// short path and not the long one.
		if(pPlayerChar->m_Angle > (256.0f * pi) && pPrevChar->m_Angle < 0)
		{
			return mix((float)pPrevChar->m_Angle, (float)(pPlayerChar->m_Angle - 256.0f * 2 * pi), Intra) / 256.0f;
		}
		else if(pPlayerChar->m_Angle < 0 && pPrevChar->m_Angle > (256.0f * pi))
		{
			return mix((float)pPrevChar->m_Angle, (float)(pPlayerChar->m_Angle + 256.0f * 2 * pi), Intra) / 256.0f;
		}
		else
		{
			return mix((float)pPrevChar->m_Angle, (float)pPlayerChar->m_Angle, Intra) / 256.0f;
		}
	}
}

void CPlayers::RenderHookCollLine(
	const CScreenRect &ScreenRect,
	const CNetObj_Character *pPrevChar,
	const CNetObj_Character *pPlayerChar,
	int ClientId)
{
	CNetObj_Character Prev;
	CNetObj_Character Player;
	Prev = *pPrevChar;
	Player = *pPlayerChar;

	dbg_assert(in_range(ClientId, MAX_CLIENTS - 1), "invalid client id (%d)", ClientId);

	if(!GameClient()->m_GameInfo.m_AllowHookColl)
		return;

	bool Local = GameClient()->m_Snap.m_LocalClientId == ClientId;

#if defined(CONF_VIDEORECORDER)
	if(IVideo::Current() && !g_Config.m_ClVideoShowHookCollOther && !Local)
		return;
#endif

	bool Aim = (Player.m_PlayerFlags & PLAYERFLAG_AIM);
	if(!Client()->ServerCapAnyPlayerFlag())
	{
		for(int i = 0; i < NUM_DUMMIES; i++)
		{
			if(ClientId == GameClient()->m_aLocalIds[i])
			{
				Aim = GameClient()->m_Controls.m_aShowHookColl[i];
				break;
			}
		}
	}

	if(GameClient()->PredictDummy() && g_Config.m_ClDummyCopyMoves && GameClient()->m_aLocalIds[!g_Config.m_ClDummy] == ClientId)
		Aim = false; // don't use unpredicted with copy moves

	bool AlwaysRenderHookColl = (Local ? g_Config.m_ClShowHookCollOwn : g_Config.m_ClShowHookCollOther) == 2;
	bool RenderHookCollPlayer = Aim && (Local ? g_Config.m_ClShowHookCollOwn : g_Config.m_ClShowHookCollOther) > 0;
	if(Local && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		RenderHookCollPlayer = GameClient()->m_Controls.m_aShowHookColl[g_Config.m_ClDummy] && g_Config.m_ClShowHookCollOwn > 0;

	if(GameClient()->PredictDummy() && g_Config.m_ClDummyCopyMoves &&
		GameClient()->m_aLocalIds[!g_Config.m_ClDummy] == ClientId && GameClient()->m_Controls.m_aShowHookColl[g_Config.m_ClDummy] &&
		Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		RenderHookCollPlayer = g_Config.m_ClShowHookCollOther > 0;
	}

	if(!AlwaysRenderHookColl && !RenderHookCollPlayer)
		return;

	float Intra = GameClient()->m_aClients[ClientId].m_IsPredicted ? Client()->PredIntraGameTick(g_Config.m_ClDummy) : Client()->IntraGameTick(g_Config.m_ClDummy);
	float Angle = GetPlayerTargetAngle(&Prev, &Player, ClientId, Intra);

	vec2 Position = GameClient()->m_aClients[ClientId].m_RenderPos;
	vec2 Direction = direction(Angle);

	// When the other player isn't predicted, we don't know their tunes.
	// Use our own tunes instead. This is wrong, but a good heuristic.
	const CCharacterCore &PlayerCore = GameClient()->m_aClients[ClientId].m_IsPredicted ? GameClient()->m_aClients[ClientId].m_Predicted : GameClient()->m_aClients[GameClient()->m_aLocalIds[g_Config.m_ClDummy]].m_Predicted;
	float HookLength = PlayerCore.m_Tuning.m_HookLength;
	float HookFireSpeed = PlayerCore.m_Tuning.m_HookFireSpeed;

	// Check, if the player is outside the screen-rect
	// If the map contains hook teleports, we are out of luck since we don't know if it will enter the screen at any point.
	if(!Collision()->HasHookTeleIns())
	{
		const float MaxHookReach = HookLength + HookFireSpeed;

		if(Position.x < ScreenRect.m_TopLeft.x - (Direction.x >= 0 ? MaxHookReach : 0) ||
			Position.x > ScreenRect.m_BottomRight.x + (Direction.x <= 0 ? MaxHookReach : 0) ||
			Position.y < ScreenRect.m_TopLeft.y - (Direction.y >= 0 ? MaxHookReach : 0) ||
			Position.y > ScreenRect.m_BottomRight.y + (Direction.y <= 0 ? MaxHookReach : 0))
		{
			return;
		}
	}

	static constexpr float HOOK_START_DISTANCE = CCharacterCore::PhysicalSize() * 1.5f;

	// janky physics
	if(HookLength < HOOK_START_DISTANCE || HookFireSpeed <= 0.0f)
		return;

	vec2 QuantizedDirection = Direction;
	vec2 StartOffset = Direction * HOOK_START_DISTANCE;
	vec2 BasePos = Position;
	vec2 LineStartPos = BasePos + StartOffset;
	vec2 SegmentStartPos = LineStartPos;

	ColorRGBA HookCollColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClHookCollColorNoColl));
	std::vector<IGraphics::CLineItem> vLineSegments;

	const int MaxHookTicks = 5 * Client()->GameTickSpeed(); // calculating above 5 seconds is very expensive and unlikely to happen

	auto AddHookPlayerSegment = [&](const vec2 &StartPos, const vec2 &EndPos, const vec2 &HookablePlayerPosition, const vec2 &HitPos) {
		HookCollColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClHookCollColorTeeColl));

		// stop hookline at player circle so it looks better
		vec2 aIntersections[2];
		int NumIntersections = intersect_line_circle(StartPos, EndPos, HookablePlayerPosition, CCharacterCore::PhysicalSize() * 1.45f / 2.0f, aIntersections);
		if(NumIntersections == 2)
		{
			if(distance(Position, aIntersections[0]) < distance(Position, aIntersections[1]))
				vLineSegments.emplace_back(StartPos, aIntersections[0]);
			else
				vLineSegments.emplace_back(StartPos, aIntersections[1]);
		}
		else if(NumIntersections == 1)
		{
			vLineSegments.emplace_back(StartPos, aIntersections[0]);
		}
		else
		{
			vLineSegments.emplace_back(StartPos, HitPos);
		}
	};

	// simulate the hook into the future
	int HookTick;
	bool HookEnteredTelehook = false;
	std::optional<IGraphics::CLineItem> HookTipLineSegment;
	for(HookTick = 0; HookTick < MaxHookTicks; ++HookTick)
	{
		int Tele;
		vec2 HitPos, IntersectedPlayerPosition;
		vec2 SegmentEndPos = SegmentStartPos + QuantizedDirection * HookFireSpeed;

		// check if a hook would enter retracting state in this tick
		if(distance(BasePos, SegmentEndPos) > HookLength)
		{
			// check if the retracting hook hits a player
			if(!HookEnteredTelehook)
			{
				vec2 RetractingHookEndPos = BasePos + normalize(SegmentEndPos - BasePos) * HookLength;
				// you can't hook a player, if the hook is behind solids, however you miss the solids as well
				int Hit = Collision()->IntersectLineTeleHook(SegmentStartPos, RetractingHookEndPos, &HitPos, nullptr, &Tele);

				if(GameClient()->IntersectCharacter(SegmentStartPos, HitPos, RetractingHookEndPos, ClientId, &IntersectedPlayerPosition) != -1)
				{
					AddHookPlayerSegment(LineStartPos, SegmentEndPos, IntersectedPlayerPosition, RetractingHookEndPos);
					break;
				}

				// Retracting hooks don't go through hook teleporters
				if(Hit && Hit != TILE_TELEINHOOK)
				{
					// The hook misses the player, but also misses the solid
					vLineSegments.emplace_back(LineStartPos, SegmentStartPos);

					// The player hook misses due to a solid
					HookTipLineSegment = IGraphics::CLineItem(SegmentStartPos, HitPos);
					break;
				}

				// we are missing the player, the solid hookline stopped already, but we want this extra line segment
				// the player-hooking-hook is only longer, if we didn't go through a tele hook
				HookTipLineSegment = IGraphics::CLineItem(SegmentStartPos, RetractingHookEndPos);
			}

			// the line is too long here, and the hook retracts, use old position
			vLineSegments.emplace_back(LineStartPos, SegmentStartPos);
			break;
		}

		// check for map collisions
		int Hit = Collision()->IntersectLineTeleHook(SegmentStartPos, SegmentEndPos, &HitPos, nullptr, &Tele);

		// check if we intersect a player
		if(GameClient()->IntersectCharacter(SegmentStartPos, HitPos, SegmentEndPos, ClientId, &IntersectedPlayerPosition) != -1)
		{
			AddHookPlayerSegment(LineStartPos, HitPos, IntersectedPlayerPosition, SegmentEndPos);
			break;
		}

		// we hit nothing, continue calculating segments
		if(!Hit)
		{
			SegmentStartPos = SegmentEndPos;
			SegmentStartPos.x = round_to_int(SegmentStartPos.x);
			SegmentStartPos.y = round_to_int(SegmentStartPos.y);

			// direction is always the same after the first tick quantization
			if(HookTick == 0)
			{
				QuantizedDirection.x = round_to_int(QuantizedDirection.x * 256.0f) / 256.0f;
				QuantizedDirection.y = round_to_int(QuantizedDirection.y * 256.0f) / 256.0f;
			}
			continue;
		}

		// we hit a solid / hook stopper
		if(Hit != TILE_TELEINHOOK)
		{
			if(Hit != TILE_NOHOOK)
				HookCollColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClHookCollColorHookableColl));
			vLineSegments.emplace_back(LineStartPos, HitPos);
			break;
		}

		// we are hitting TILE_TELEINHOOK
		vLineSegments.emplace_back(LineStartPos, HitPos);
		HookEnteredTelehook = true;

		// check tele outs
		const std::vector<vec2> &vTeleOuts = Collision()->TeleOuts(Tele - 1);
		if(vTeleOuts.empty())
		{
			// the hook gets stuck, this is a feature or a bug
			HookCollColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClHookCollColorHookableColl));
			break;
		}
		else if(vTeleOuts.size() > 1)
		{
			// we don't know which teleout the hook takes, just invert the color
			HookCollColor = color_invert(color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClHookCollColorTeeColl)));
			break;
		}

		// go through one teleout, update positions and continue
		BasePos = vTeleOuts[0];
		LineStartPos = BasePos; // make the line start in the teleporter to prevent a gap
		SegmentStartPos = BasePos + Direction * HOOK_START_DISTANCE;
		SegmentStartPos.x = round_to_int(SegmentStartPos.x);
		SegmentStartPos.y = round_to_int(SegmentStartPos.y);

		// direction is always the same after the first tick quantization
		if(HookTick == 0)
		{
			QuantizedDirection.x = round_to_int(QuantizedDirection.x * 256.0f) / 256.0f;
			QuantizedDirection.y = round_to_int(QuantizedDirection.y * 256.0f) / 256.0f;
		}
	}

	// The hook line is too expensive to calculate and didn't hit anything before, just set a straight line
	if(HookTick >= MaxHookTicks && vLineSegments.empty())
	{
		// we simply don't know if we hit anything or not
		HookCollColor = color_invert(color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClHookCollColorTeeColl)));
		vLineSegments.emplace_back(LineStartPos, BasePos + QuantizedDirection * HookLength);
	}

	// add a line from the player to the start position to prevent a visual gap
	vLineSegments.emplace_back(Position, Position + StartOffset);

	if(AlwaysRenderHookColl && RenderHookCollPlayer)
	{
		// invert the hook coll colors when using cl_show_hook_coll_always and +showhookcoll is pressed
		HookCollColor = color_invert(HookCollColor);
	}

	// Render hook coll line
	const int HookCollSize = Local ? g_Config.m_ClHookCollSize : g_Config.m_ClHookCollSizeOther;

	float Alpha = GameClient()->IsOtherTeam(ClientId) ? g_Config.m_ClShowOthersAlpha / 100.0f : 1.0f;
	Alpha *= (float)g_Config.m_ClHookCollAlpha / 100;
	if(Alpha <= 0.0f)
		return;
	ColorRGBA HookCollTipColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClHookCollTipColor, true));

	Graphics()->TextureClear();
	if(HookCollSize > 0)
	{
		std::vector<IGraphics::CFreeformItem> vLineQuadSegments;
		vLineQuadSegments.reserve(vLineSegments.size());

		float LineWidth = 0.5f + (float)(HookCollSize - 1) * 0.25f;
		const vec2 PerpToAngle = normalize(vec2(Direction.y, -Direction.x)) * GameClient()->m_Camera.m_Zoom;

		auto ConvertLineSegments = [&](const IGraphics::CLineItem &LineSegment) {
			vec2 DrawInitPos(LineSegment.m_X0, LineSegment.m_Y0);
			vec2 DrawFinishPos(LineSegment.m_X1, LineSegment.m_Y1);
			vec2 Pos0 = DrawFinishPos + PerpToAngle * -LineWidth;
			vec2 Pos1 = DrawFinishPos + PerpToAngle * LineWidth;
			vec2 Pos2 = DrawInitPos + PerpToAngle * -LineWidth;
			vec2 Pos3 = DrawInitPos + PerpToAngle * LineWidth;
			vLineQuadSegments.emplace_back(Pos0.x, Pos0.y, Pos1.x, Pos1.y, Pos2.x, Pos2.y, Pos3.x, Pos3.y);
		};

		for(const auto &LineSegment : vLineSegments)
		{
			ConvertLineSegments(LineSegment);
		}

		vLineSegments.clear();

		Graphics()->QuadsBegin();
		Graphics()->SetColor(HookCollColor.WithAlpha(Alpha));
		Graphics()->QuadsDrawFreeform(vLineQuadSegments.data(), vLineQuadSegments.size());
		if(HookTipLineSegment.has_value() && HookCollTipColor.a > 0.0f)
		{
			vLineQuadSegments.clear();
			ConvertLineSegments(HookTipLineSegment.value());
			Graphics()->SetColor(HookCollTipColor.WithMultipliedAlpha(Alpha));
			Graphics()->QuadsDrawFreeform(vLineQuadSegments.data(), vLineQuadSegments.size());
		}
		Graphics()->QuadsEnd();
	}
	else
	{
		Graphics()->LinesBegin();
		Graphics()->SetColor(HookCollColor.WithAlpha(Alpha));
		Graphics()->LinesDraw(vLineSegments.data(), vLineSegments.size());
		if(HookTipLineSegment.has_value() && HookCollTipColor.a > 0.0f)
		{
			Graphics()->SetColor(HookCollTipColor.WithMultipliedAlpha(Alpha));
			Graphics()->LinesDraw(&HookTipLineSegment.value(), 1);
		}
		Graphics()->LinesEnd();
	}
}

void CPlayers::RenderHook(
	const CScreenRect &ScreenRect,
	const CNetObj_Character *pPrevChar,
	const CNetObj_Character *pPlayerChar,
	const CTeeRenderInfo *pRenderInfo,
	int ClientId,
	float Intra)
{
	if(pPlayerChar->m_HookState <= 0)
		return;

	CNetObj_Character Prev;
	CNetObj_Character Player;
	Prev = *pPrevChar;
	Player = *pPlayerChar;

	CTeeRenderInfo RenderInfo = *pRenderInfo;

	// don't render hooks to not active character cores
	if(pPlayerChar->m_HookedPlayer != -1 && !GameClient()->m_Snap.m_aCharacters[pPlayerChar->m_HookedPlayer].m_Active)
		return;

	if(ClientId >= 0)
		Intra = GameClient()->m_aClients[ClientId].m_IsPredicted ? Client()->PredIntraGameTick(g_Config.m_ClDummy) : Client()->IntraGameTick(g_Config.m_ClDummy);

	bool OtherTeam = GameClient()->IsOtherTeam(ClientId);
	float Alpha = (OtherTeam || ClientId < 0) ? g_Config.m_ClShowOthersAlpha / 100.0f : 1.0f;
	if(ClientId == -2) // ghost
		Alpha = g_Config.m_ClRaceGhostAlpha / 100.0f;

	RenderInfo.m_Size = 64.0f;

	vec2 Position;
	if(in_range(ClientId, MAX_CLIENTS - 1))
		Position = GameClient()->m_aClients[ClientId].m_RenderPos;
	else
		Position = mix(vec2(Prev.m_X, Prev.m_Y), vec2(Player.m_X, Player.m_Y), Intra);

	// draw hook
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
	if(ClientId < 0)
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 0.5f);

	vec2 Pos = Position;
	vec2 HookPos;

	if(in_range(pPlayerChar->m_HookedPlayer, MAX_CLIENTS - 1))
		HookPos = GameClient()->m_aClients[pPlayerChar->m_HookedPlayer].m_RenderPos;
	else
		HookPos = mix(vec2(Prev.m_HookX, Prev.m_HookY), vec2(Player.m_HookX, Player.m_HookY), Intra);

	if((Pos.x < ScreenRect.m_TopLeft.x && HookPos.x < ScreenRect.m_TopLeft.x) ||
		(Pos.x > ScreenRect.m_BottomRight.x && HookPos.x > ScreenRect.m_BottomRight.x) ||
		(Pos.y < ScreenRect.m_TopLeft.y && HookPos.y < ScreenRect.m_TopLeft.y) ||
		(Pos.y > ScreenRect.m_BottomRight.y && HookPos.y > ScreenRect.m_BottomRight.y))
		return;

	float d = distance(Pos, HookPos);
	vec2 Dir = normalize(Pos - HookPos);

	const float HookAngle = angle(Dir) + pi;
	Graphics()->TextureSet(GameClient()->m_GameSkin.m_SpriteHookHead);
	Graphics()->QuadsSetRotation(HookAngle);
	// render head
	int QuadOffset = NUM_WEAPONS * 2 + 2;
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);
	Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, QuadOffset, HookPos.x, HookPos.y);

	const int Style = g_Config.m_ClReivHookStyle;
	if(Style && d > 0.1f && Graphics()->IsConfigModernAPI() && Graphics()->IsQuadBufferingEnabled())
	{
		const float Time = (time_get() % (time_freq() * 30)) / static_cast<float>(time_freq()) * g_Config.m_ClReivHookSpeed / 100.0f;
		const float Width = g_Config.m_ClReivHookWidth;
		const float Phase = std::fmod(Time * 0.67f, 1.0f);
		const auto Color = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClReivHookColor));
		const vec2 Cross = vec2(-Dir.y, Dir.x) * Width;
		const float U = -24.0f - (Style - 1) * 2.0f + Phase * 0.19f;
		Graphics()->QuadsSetRotation(0);
		Graphics()->TextureClear();
		Graphics()->QuadsBegin();
		Graphics()->SetColor(Color.WithAlpha(Alpha));
		Graphics()->QuadsSetSubsetFree(U, 0.0f, U, 1.0f, U + 0.8f, 0.0f, U + 0.8f, 1.0f);
		const IGraphics::CFreeformItem Ribbon(HookPos - Cross, HookPos + Cross, Pos - Cross, Pos + Cross);
		Graphics()->QuadsDrawFreeform(&Ribbon, 1);
		if(Player.m_HookState == HOOK_GRABBED)
		{
			const float Radius = Width * (Player.m_HookedPlayer >= 0 ? 1.7f : 2.3f);
			const float V = Player.m_HookedPlayer >= 0 ? -38.0f : -36.0f;
			Graphics()->QuadsSetSubset(V, 0.0f, V + 1.0f, 1.0f);
			Graphics()->QuadsSetRotation(Time * 4.0f);
			IGraphics::CQuadItem Knot(HookPos.x, HookPos.y, Radius * 2.0f, Radius * 2.0f);
			Graphics()->QuadsDraw(&Knot, 1);
		}
		Graphics()->QuadsEnd();
	}
	else
	{
		// render chain
		++QuadOffset;
		static IGraphics::SRenderSpriteInfo s_aHookChainRenderInfo[1024];
		int HookChainCount = 0;
		// The chain sprite is 24x16; a 16-unit margin covers every rotation.
		// Retain the original link limit even if the preceding links are culled.
		CScreenRect ChainScreen = Graphics()->GetScreen();
		ChainScreen.Expand(16.0f);
		for(float f = 24; f < d && f <= 24.0f * std::size(s_aHookChainRenderInfo); f += 24)
		{
			const vec2 p = HookPos + Dir * f;
			if(!ChainScreen.Inside(p))
				continue;
			s_aHookChainRenderInfo[HookChainCount].m_Pos[0] = p.x;
			s_aHookChainRenderInfo[HookChainCount].m_Pos[1] = p.y;
			s_aHookChainRenderInfo[HookChainCount].m_Scale = 1;
			s_aHookChainRenderInfo[HookChainCount].m_Rotation = HookAngle;
			++HookChainCount;
		}
		if(HookChainCount > 0)
		{
			Graphics()->TextureSet(GameClient()->m_GameSkin.m_SpriteHookChain);
			Graphics()->RenderQuadContainerAsSpriteMultiple(m_WeaponEmoteQuadContainerIndex, QuadOffset, HookChainCount, s_aHookChainRenderInfo);
		}
	}
	Graphics()->QuadsSetRotation(0);
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);

	RenderHand(&RenderInfo, Position, normalize(HookPos - Pos), -pi / 2, vec2(20, 0), Alpha);
}

void CPlayers::ApplyFreezeColors(int ClientId, CTeeRenderInfo &Info)
{
	const auto &Player = GameClient()->m_aClients[ClientId];
	const bool Frozen = Player.m_DeepFrozen || Player.m_LiveFrozen || (Info.m_TeeRenderFlags & TEE_EFFECT_FROZEN);
	auto &Blend = m_aVisual[ClientId].m_FreezeBlend;
	const float Delta = -std::expm1(-14.0f * std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f));
	Blend = mix(Blend, Frozen && g_Config.m_ClFreezeColorSelf ? 1.0f : 0.0f, Delta);
	if(Blend < 0.002f)
		return;

	if(Frozen && g_Config.m_ClFreezeSkin[0])
	{
		if(const CSkin *pSkin = GameClient()->m_Skins.Find(g_Config.m_ClFreezeSkin))
		{
			Info.Apply(pSkin);
			Info.m_aSixup[g_Config.m_ClDummy].Reset();
		}
	}
	const float Light = 1.0f - g_Config.m_ClFreezeColorSelfShade / 100.0f;
	const auto Tint = [&](ColorRGBA Original, unsigned Packed) {
		const ColorRGBA Color = color_cast<ColorRGBA>(ColorHSLA(Packed));
		return ColorRGBA(mix(Original.r, Color.r * Light, Blend),
			mix(Original.g, Color.g * Light, Blend), mix(Original.b, Color.b * Light, Blend), Original.a);
	};
	Info.m_ColorBody = Tint(Info.m_ColorBody, g_Config.m_ClFreezeColorSelfBody);
	Info.m_ColorFeet = Tint(Info.m_ColorFeet, g_Config.m_ClFreezeColorSelfFeet);
	auto &Sixup = Info.m_aSixup[g_Config.m_ClDummy];
	Sixup.m_aColors[protocol7::SKINPART_BODY] = Tint(Sixup.m_aColors[protocol7::SKINPART_BODY], g_Config.m_ClFreezeColorSelfBody);
	Sixup.m_aColors[protocol7::SKINPART_FEET] = Tint(Sixup.m_aColors[protocol7::SKINPART_FEET], g_Config.m_ClFreezeColorSelfFeet);
	Info.m_FreezeOutline = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClFreezeColorSelfOutline)).WithAlpha(Blend * g_Config.m_ClFreezeOutlineOpacity / 100.0f);
	Info.m_FreezeOpacity = mix(1.0f, g_Config.m_ClFreezeColorSelfOpacity / 100.0f, Blend);
}

void CPlayers::RenderHookTimer(int ClientId, vec2 Position)
{
	const int Mode = g_Config.m_ClVanillaTimerBars ? 3 : g_Config.m_ClHookTimer;
	const auto &Snap = GameClient()->m_Snap;
	if(!Mode || ClientId < 0 || ClientId != Snap.m_LocalClientId || Snap.m_SpecInfo.m_Active ||
		Client()->State() != IClient::STATE_ONLINE)
		return;

	const auto &Character = Snap.m_aCharacters[ClientId];
	const auto &Core = Character.m_Cur;
	const auto &Player = GameClient()->m_aClients[ClientId];
	// Ground hooks have no automatic release. Without extended state we
	// cannot distinguish a finite player hook from endless drag.
	if(!Character.m_HasExtendedData || Core.m_HookState != HOOK_GRABBED ||
		!in_range(Core.m_HookedPlayer, MAX_CLIENTS - 1) ||
		Player.m_EndlessHook || Player.m_Super || (Client()->IsSixup() && Core.m_HookTick == 0))
		return;

	const int Speed = Client()->GameTickSpeed();
	const int Remaining = HOOK_PLAYER_RELEASE_TICK - Core.m_HookTick;
	if(Remaining <= 0)
		return;
	const float Duration = GameClient()->m_aTuning[g_Config.m_ClDummy].m_HookDuration;
	const int InitialTick = HookInitialTick(Duration);
	const float Fraction = std::clamp(Remaining / static_cast<float>(std::max(1, HOOK_PLAYER_RELEASE_TICK - InitialTick)), 0.0f, 1.0f);
	const bool Warn = g_Config.m_ClHookTimerWarning && Remaining <= Speed / 4;
	const ColorRGBA Color = color_cast<ColorRGBA>(ColorHSLA(Warn ? g_Config.m_ClHookTimerWarningColor : g_Config.m_ClHookTimerColor));
	const float Scale = g_Config.m_ClHookTimerSize / 100.0f;
	if(g_Config.m_ClHookTimerAtTarget && Snap.m_aCharacters[Core.m_HookedPlayer].m_Active)
		Position = GameClient()->m_aClients[Core.m_HookedPlayer].m_RenderPos;

	if(Mode == 2)
	{
		char aTime[32];
		str_format(aTime, sizeof(aTime), "%.1f", std::ceil(Remaining * 10.0f / Speed) / 10.0f);
		const float Font = g_Config.m_ClHookTimerFont * Scale;
		TextRender()->TextColor(Color);
		TextRender()->Text(Position.x - TextRender()->TextWidth(Font, aTime) / 2.0f, Position.y - 33.0f * Scale, Font, aTime, -1.0f);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}
	else if(Mode == 3)
	{
		const float Width = g_Config.m_ClHookTimerLength * Scale;
		const float Height = g_Config.m_ClHookTimerThickness * Scale;
		const float FreezeScale = g_Config.m_ClFreezeTimerSize / 100.0f;
		const float Y = Position.y + 32.0f + (g_Config.m_ClVanillaTimerBars ? 18.0f : g_Config.m_ClFreezeTimerOffset + (g_Config.m_ClFreezeTimerThickness + g_Config.m_ClFreezeTimerFont) * FreezeScale + 3.0f);
		if(g_Config.m_ClVanillaTimerBars)
		{
			GameClient()->m_FreezeBars.RenderFreezeBarPos(Position.x - 32.0f, Y, 64.0f, 16.0f, Fraction);
			return;
		}
		const CUIRect Bar{Position.x - Width / 2.0f, Y, Width, Height};
		Bar.Draw(ColorRGBA(0.06f, 0.08f, 0.14f, 0.72f), IGraphics::CORNER_ALL, Height / 2.0f);
		CUIRect Fill;
		Bar.VSplitLeft(Bar.w * Fraction, &Fill, nullptr);
		Fill.Draw(Color, IGraphics::CORNER_ALL, Height / 2.0f);
		char aTime[32];
		str_format(aTime, sizeof(aTime), "%.1f", std::ceil(Remaining * 10.0f / Speed) / 10.0f);
		const float Font = g_Config.m_ClHookTimerFont * Scale;
		TextRender()->TextColor(Color);
		TextRender()->Text(Position.x - TextRender()->TextWidth(Font, aTime) / 2.0f, Y + Height, Font, aTime, -1.0f);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}
	else
	{
		constexpr int Segments = 32;
		// Fixed segment boundaries never change. Only the last partial
		// segment of the progress overlay needs trigonometry each frame.
		static const auto s_aDirections = [] {
			std::array<vec2, Segments + 1> aDirections;
			for(int Index = 0; Index <= Segments; ++Index)
				aDirections[Index] = direction(2.0f * pi * (Index / static_cast<float>(Segments)) - pi / 2.0f);
			return aDirections;
		}();
		const float Outer = 22.0f * Scale;
		const float Inner = 19.0f * Scale;
		Graphics()->TextureClear();
		Graphics()->QuadsBegin();
		for(int Index = 0; Index < Segments; ++Index)
		{
			const float Start = Index / static_cast<float>(Segments);
			const float End = (Index + 1) / static_cast<float>(Segments);
			const vec2 A = s_aDirections[Index];
			const auto DrawArc = [&](vec2 B, ColorRGBA Tint) {
				const IGraphics::CFreeformItem Arc(Position + A * Outer, Position + B * Outer,
					Position + A * Inner, Position + B * Inner);
				Graphics()->SetColor(Tint);
				Graphics()->QuadsDrawFreeform(&Arc, 1);
			};
			DrawArc(s_aDirections[Index + 1], ColorRGBA(0.06f, 0.08f, 0.14f, 0.72f));
			if(Start < Fraction)
			{
				const vec2 B = Fraction >= End ? s_aDirections[Index + 1] : direction(2.0f * pi * Fraction - pi / 2.0f);
				DrawArc(B, Color);
			}
		}
		Graphics()->QuadsEnd();
	}
}

void CPlayers::RenderFreezeTimer(int ClientId, vec2 Position, float Alpha, float Seconds, float Progress)
{
	const int Mode = g_Config.m_ClFreezeTimer;
	if(!Mode || ClientId < 0 || ClientId >= MAX_CLIENTS)
		return;
	const bool Self = ClientId == GameClient()->m_aLocalIds[0] || ClientId == GameClient()->m_aLocalIds[1];
	if(Self ? !g_Config.m_ClFreezeTimerSelf :
		  !g_Config.m_ClFreezeTimerOthers || (g_Config.m_ClFreezeTimerTeam && GameClient()->IsOtherTeam(ClientId)))
		return;

	const float Scale = g_Config.m_ClFreezeTimerSize / 100.0f;
	const float Thickness = g_Config.m_ClFreezeTimerThickness * Scale;
	Position.y += g_Config.m_ClFreezeTimerOffset;
	Alpha *= g_Config.m_ClFreezeTimerOpacity / 100.0f;
	const ColorRGBA StartColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClFreezeTimerStart));
	const ColorRGBA EndColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClFreezeTimerEnd));
	const bool NearThaw = Seconds <= 0.8f;
	ColorRGBA TimerColor = NearThaw ? EndColor : StartColor;
	if(g_Config.m_ClFreezeTimerGradient)
		TimerColor = ColorRGBA(mix(EndColor.r, StartColor.r, Progress),
			mix(EndColor.g, StartColor.g, Progress), mix(EndColor.b, StartColor.b, Progress));
	if(NearThaw && g_Config.m_ClFreezeTimerWarning)
		Alpha *= 0.75f + 0.25f * std::cos(Seconds * 8.0f * pi);
	const ColorRGBA Color = TimerColor.WithAlpha(Alpha);

	if(Mode == 1 || Mode == 4)
	{
		constexpr int Segments = 36;
		// Preserve the original arithmetic at both ends (which can round
		// differently) while caching all fixed unit vectors.
		static const auto s_aStarts = [] {
			std::array<vec2, Segments> aStarts;
			for(int Segment = 0; Segment < Segments; ++Segment)
				aStarts[Segment] = direction(2.0f * pi * Segment / Segments - pi / 2.0f);
			return aStarts;
		}();
		static const auto s_aEnds = [] {
			std::array<vec2, Segments> aEnds;
			for(int Segment = 0; Segment < Segments; ++Segment)
				aEnds[Segment] = direction(2.0f * pi * ((Segment + 1.0f) / Segments) - pi / 2.0f);
			return aEnds;
		}();
		const float Outer = 25.0f * Scale;
		const float Inner = Outer - Thickness;
		const auto Ring = [&](float Amount, ColorRGBA Tint) {
			IGraphics::CFreeformItem aArcs[Segments];
			int Count = 0;
			for(int Segment = 0; Segment < Segments && Segment < Amount * Segments; ++Segment)
			{
				const float Stop = (Segment + 1.0f) / Segments;
				const vec2 U = s_aStarts[Segment];
				const vec2 V = Amount >= Stop ? s_aEnds[Segment] : direction(2.0f * pi * Amount - pi / 2.0f);
				aArcs[Count++] = IGraphics::CFreeformItem(Position + U * Outer, Position + V * Outer,
					Position + U * Inner, Position + V * Inner);
			}
			if(Count > 0)
			{
				Graphics()->SetColor(Tint);
				Graphics()->QuadsDrawFreeform(aArcs, Count);
			}
		};
		Graphics()->TextureClear();
		Graphics()->QuadsBegin();
		Ring(1.0f, ColorRGBA(0.06f, 0.08f, 0.14f, Alpha * 0.65f));
		Ring(Progress, Color);
		Graphics()->QuadsEnd();
	}
	if(Mode == 2)
	{
		const float Width = g_Config.m_ClFreezeTimerLength * Scale;
		const CUIRect Bar{Position.x - Width / 2.0f, Position.y + 32.0f, Width, Thickness};
		Bar.Draw(ColorRGBA(0.06f, 0.08f, 0.14f, Alpha * 0.65f), IGraphics::CORNER_ALL, Thickness / 2.0f);
		const CUIRect Fill{Bar.x, Bar.y, Bar.w * Progress, Bar.h};
		Fill.Draw(Color, IGraphics::CORNER_ALL, Thickness / 2.0f);
	}
	if(Mode >= 2)
	{
		char aText[32];
		if(g_Config.m_ClFreezeTimerTenths)
			str_format(aText, sizeof(aText), "%.1f", std::ceil(Seconds * 10.0f) / 10.0f);
		else
			str_format(aText, sizeof(aText), "%.0f", std::ceil(Seconds));
		const float Font = g_Config.m_ClFreezeTimerFont * Scale;
		const float IndicatorTop = Mode == 2 ? Position.y + 32.0f + Thickness + Font : Position.y - 29.0f * Scale;
		TextRender()->TextColor(Color);
		TextRender()->Text(Position.x - TextRender()->TextWidth(Font, aText) / 2.0f,
			IndicatorTop - Font, Font, aText, -1.0f);
		TextRender()->TextColor(TextRender()->DefaultTextColor());
	}
}

void CPlayers::RenderPlayer(
	const CScreenRect &ScreenRect,
	const CNetObj_Character *pPrevChar,
	const CNetObj_Character *pPlayerChar,
	const CTeeRenderInfo *pRenderInfo,
	int ClientId,
	float Intra)
{
	CNetObj_Character Prev;
	CNetObj_Character Player;
	Prev = *pPrevChar;
	Player = *pPlayerChar;

	vec2 Position;
	if(in_range(ClientId, MAX_CLIENTS - 1))
		Position = GameClient()->m_aClients[ClientId].m_RenderPos;
	else
		Position = mix(vec2(Prev.m_X, Prev.m_Y), vec2(Player.m_X, Player.m_Y), Intra);

	if(!ScreenRect.Inside(Position))
		return;

	CTeeRenderInfo RenderInfo = *pRenderInfo;

	const bool Paused = GameClient()->IsWorldPaused() || GameClient()->IsDemoPlaybackPaused();
	bool Local = GameClient()->m_Snap.m_LocalClientId == ClientId;
	bool OtherTeam = GameClient()->IsOtherTeam(ClientId);
	float Alpha = (OtherTeam || ClientId < 0) ? g_Config.m_ClShowOthersAlpha / 100.0f : 1.0f;
	if(ClientId == -2) // ghost
		Alpha = g_Config.m_ClRaceGhostAlpha / 100.0f;
	// TODO: snd_game_volume_others
	const float Volume = 1.0f;

	// set size
	RenderInfo.m_Size = 64.0f;
	const bool Festive = ClientId >= 0 && (Local ? g_Config.m_ClReivHatLocal : g_Config.m_ClReivHatOthers);
	auto &Sixup = RenderInfo.m_aSixup[g_Config.m_ClDummy];
	const bool IsSixupSkin = Sixup.PartTexture(protocol7::SKINPART_BODY).IsValid();
	const auto Hat = GameClient()->m_Skins7.XmasHatTexture();
	if(Festive && IsSixupSkin && Hat.IsValid())
	{
		Sixup.m_HatTexture = Hat;
		Sixup.m_HatSpriteIndex = ClientId % 4;
		Sixup.m_HatFacing = g_Config.m_ClReivHatDirection;
		Sixup.m_HatYOffset = 2.5f;
	}

	if(ClientId >= 0)
		Intra = GameClient()->m_aClients[ClientId].m_IsPredicted ? Client()->PredIntraGameTick(g_Config.m_ClDummy) : Client()->IntraGameTick(g_Config.m_ClDummy);

	static float s_LastGameTickTime = Client()->GameTickTime(g_Config.m_ClDummy);
	static float s_LastPredIntraTick = Client()->PredIntraGameTick(g_Config.m_ClDummy);
	if(!Paused)
	{
		s_LastGameTickTime = Client()->GameTickTime(g_Config.m_ClDummy);
		s_LastPredIntraTick = Client()->PredIntraGameTick(g_Config.m_ClDummy);
	}

	bool PredictLocalWeapons = false;
	float AttackTime = (Client()->PrevGameTick(g_Config.m_ClDummy) - Player.m_AttackTick) / (float)Client()->GameTickSpeed() + Client()->GameTickTime(g_Config.m_ClDummy);
	float LastAttackTime = (Client()->PrevGameTick(g_Config.m_ClDummy) - Player.m_AttackTick) / (float)Client()->GameTickSpeed() + s_LastGameTickTime;
	if(ClientId >= 0 && GameClient()->m_aClients[ClientId].m_IsPredictedLocal && GameClient()->AntiPingGunfire())
	{
		PredictLocalWeapons = true;
		AttackTime = (Client()->PredIntraGameTick(g_Config.m_ClDummy) + (Client()->PredGameTick(g_Config.m_ClDummy) - 1 - Player.m_AttackTick)) / (float)Client()->GameTickSpeed();
		LastAttackTime = (s_LastPredIntraTick + (Client()->PredGameTick(g_Config.m_ClDummy) - 1 - Player.m_AttackTick)) / (float)Client()->GameTickSpeed();
	}
	float AttackTicksPassed = AttackTime * (float)Client()->GameTickSpeed();

	float Angle = GetPlayerTargetAngle(&Prev, &Player, ClientId, Intra);

	vec2 Direction = direction(Angle);
	vec2 Vel = mix(vec2(Prev.m_VelX / 256.0f, Prev.m_VelY / 256.0f), vec2(Player.m_VelX / 256.0f, Player.m_VelY / 256.0f), Intra);

	GameClient()->m_Flow.Add(Position, Vel * 100.0f, 10.0f);

	RenderInfo.m_GotAirJump = Player.m_Jumped & 2 ? false : true;

	RenderInfo.m_FeetFlipped = false;

	bool Stationary = Player.m_VelX <= 1 && Player.m_VelX >= -1;
	bool InAir = !Collision()->CheckPoint(Player.m_X, Player.m_Y + 16);
	if(ClientId >= 0 && !InAir && (g_Config.m_ClReivParticles || g_Config.m_ClReivElastic) &&
		Prev.m_VelY > 512 && Collision()->CheckPoint(Prev.m_X, Prev.m_Y + 16) == false)
	{
		const int Tick = Client()->GameTick(g_Config.m_ClDummy);
		if(m_aLastLandingTick[ClientId] != Tick)
		{
			m_aLastLandingTick[ClientId] = Tick;
			if(g_Config.m_ClReivParticles && !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects))
				GameClient()->m_Effects.LandingDust(Position, Alpha, Prev.m_VelY / 256.0f);
		}
	}
	bool Running = Player.m_VelX >= 5000 || Player.m_VelX <= -5000;
	bool WantOtherDir = (Player.m_Direction == -1 && Vel.x > 0) || (Player.m_Direction == 1 && Vel.x < 0);
	bool Inactive = ClientId >= 0 && (GameClient()->m_aClients[ClientId].m_Afk || GameClient()->m_aClients[ClientId].m_Paused);

	// Cache the poses that always use time zero. Copy them before adding
	// per-player weapon animations so the shared poses stay immutable.
	static const CAnimState s_BasePose = [] {
		CAnimState Pose;
		Pose.Set(&g_pData->m_aAnimations[ANIM_BASE], 0.0f);
		return Pose;
	}();
	const auto FixedPose = [](int Animation) {
		CAnimState Pose = s_BasePose;
		Pose.Add(&g_pData->m_aAnimations[Animation], 0.0f, 1.0f);
		return Pose;
	};

	CAnimState State = s_BasePose;
	if(InAir)
	{
		static const CAnimState s_InAirPose = FixedPose(ANIM_INAIR);
		State = s_InAirPose;
	}
	else if(Stationary)
	{
		if(Inactive)
		{
			static const CAnimState s_SitLeftPose = FixedPose(ANIM_SIT_LEFT);
			static const CAnimState s_SitRightPose = FixedPose(ANIM_SIT_RIGHT);
			State = Direction.x < 0.0f ? s_SitLeftPose : s_SitRightPose;
			RenderInfo.m_FeetFlipped = true;
		}
		else
		{
			State = *CAnimState::GetIdle();
		}
	}
	else if(!WantOtherDir)
	{
		// Only evaluate the selected walking/running phase.
		const float CycleLength = Running ? 200.0f : 100.0f;
		float CycleTime = std::fmod(Position.x, CycleLength) / CycleLength;
		// Don't do a moon walk outside the left border.
		if(CycleTime < 0.0f)
			CycleTime += 1.0f;
		const int Animation = Running ? (Player.m_VelX < 0 ? ANIM_RUN_LEFT : ANIM_RUN_RIGHT) : ANIM_WALK;
		State.Add(&g_pData->m_aAnimations[Animation], CycleTime, 1.0f);
	}

	const float HammerAnimationTimeScale = 5.0f;
	if(Player.m_Weapon == WEAPON_HAMMER)
		State.Add(&g_pData->m_aAnimations[ANIM_HAMMER_SWING], std::clamp(LastAttackTime * HammerAnimationTimeScale, 0.0f, 1.0f), 1.0f);
	if(Player.m_Weapon == WEAPON_NINJA)
		State.Add(&g_pData->m_aAnimations[ANIM_NINJA_SWING], std::clamp(LastAttackTime * 2.0f, 0.0f, 1.0f), 1.0f);

	// do skidding
	if(!InAir && WantOtherDir && length(Vel * 50) > 500.0f)
		GameClient()->m_Effects.SkidTrail(Position, Vel, Player.m_Direction, Alpha, Volume);

	// draw gun
	if(Player.m_Weapon >= 0)
	{
		if(!(RenderInfo.m_TeeRenderFlags & TEE_NO_WEAPON))
		{
			Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);

			// normal weapons
			int CurrentWeapon = std::clamp(Player.m_Weapon, 0, NUM_WEAPONS - 1);
			Graphics()->TextureSet(GameClient()->m_GameSkin.m_aSpriteWeapons[CurrentWeapon]);
			int QuadOffset = CurrentWeapon * 2 + (Direction.x < 0.0f ? 1 : 0);

			float Recoil = 0.0f;
			vec2 WeaponPosition;
			bool IsSit = Inactive && !InAir && Stationary;

			if(Player.m_Weapon == WEAPON_HAMMER)
			{
				if(g_Config.m_ClReivHammerAim)
				{
					WeaponPosition = Position + vec2(State.GetAttach()->m_X, State.GetAttach()->m_Y);
					WeaponPosition.y += g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsety;
					if(Direction.x < 0.0f)
						WeaponPosition.x -= g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsetx;
					if(IsSit)
						WeaponPosition.y += 3.0f;
					float Rotation = -pi / 2.0f + Angle;
					Rotation += State.GetAttach()->m_Angle * (Direction.x < 0.0f ? -1.0f : 1.0f) * pi * 2.0f;
					if(Direction.x < 0.0f)
						Rotation += pi;
					Graphics()->QuadsSetRotation(Rotation);
				}
				else
				{
					WeaponPosition = Position + vec2(State.GetAttach()->m_X, State.GetAttach()->m_Y);
					WeaponPosition.y += g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsety;
					if(Direction.x < 0.0f)
						WeaponPosition.x -= g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsetx;
					if(IsSit)
						WeaponPosition.y += 3.0f;
					if(!Inactive || LastAttackTime * HammerAnimationTimeScale < 1.0f)
					{
						if(Direction.x < 0)
							Graphics()->QuadsSetRotation(-pi / 2.0f - State.GetAttach()->m_Angle * pi * 2.0f);
						else
							Graphics()->QuadsSetRotation(-pi / 2.0f + State.GetAttach()->m_Angle * pi * 2.0f);
					}
					else
						Graphics()->QuadsSetRotation(Direction.x < 0.0f ? 100.0f : 500.0f);
				}

				const bool Local = ClientId >= 0 && ClientId == GameClient()->m_Snap.m_LocalClientId;
				const float HammerScale = Local ? g_Config.m_ClReivHammerSize / 100.0f : 1.0f;
				if(Local)
					WeaponPosition += Direction * static_cast<float>(g_Config.m_ClReivHammerOffset);
				Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, QuadOffset, WeaponPosition.x, WeaponPosition.y, HammerScale, HammerScale);
			}
			else if(Player.m_Weapon == WEAPON_NINJA)
			{
				WeaponPosition = Position;
				WeaponPosition.y += g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsety;
				if(IsSit)
					WeaponPosition.y += 3.0f;

				if(Direction.x < 0.0f)
				{
					Graphics()->QuadsSetRotation(-pi / 2 - State.GetAttach()->m_Angle * pi * 2.0f);
					WeaponPosition.x -= g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsetx;
					GameClient()->m_Effects.PowerupShine(WeaponPosition + vec2(32.0f, 0.0f), vec2(32.0f, 12.0f), Alpha);
				}
				else
				{
					Graphics()->QuadsSetRotation(-pi / 2 + State.GetAttach()->m_Angle * pi * 2.0f);
					GameClient()->m_Effects.PowerupShine(WeaponPosition - vec2(32.0f, 0.0f), vec2(32.0f, 12.0f), Alpha);
				}
				Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, QuadOffset, WeaponPosition.x, WeaponPosition.y);

				// HADOKEN
				if(AttackTime <= 1.0f / 6.0f && g_pData->m_Weapons.m_aId[CurrentWeapon].m_NumSpriteMuzzles)
				{
					int IteX = rand() % g_pData->m_Weapons.m_aId[CurrentWeapon].m_NumSpriteMuzzles;
					static int s_LastIteX = IteX;
					if(Paused)
					{
						IteX = s_LastIteX;
					}
					else
					{
						s_LastIteX = IteX;
					}
					if(g_pData->m_Weapons.m_aId[CurrentWeapon].m_aSpriteMuzzles[IteX])
					{
						vec2 HadokenDirection;
						if(PredictLocalWeapons || ClientId < 0)
							HadokenDirection = vec2(pPlayerChar->m_X, pPlayerChar->m_Y) - vec2(pPrevChar->m_X, pPrevChar->m_Y);
						else
							HadokenDirection = vec2(GameClient()->m_Snap.m_aCharacters[ClientId].m_Cur.m_X, GameClient()->m_Snap.m_aCharacters[ClientId].m_Cur.m_Y) - vec2(GameClient()->m_Snap.m_aCharacters[ClientId].m_Prev.m_X, GameClient()->m_Snap.m_aCharacters[ClientId].m_Prev.m_Y);
						float HadokenAngle = 0.0f;
						if(absolute(HadokenDirection.x) > 0.0001f || absolute(HadokenDirection.y) > 0.0001f)
						{
							HadokenDirection = normalize(HadokenDirection);
							HadokenAngle = angle(HadokenDirection);
						}
						else
						{
							HadokenDirection = vec2(1.0f, 0.0f);
						}
						Graphics()->QuadsSetRotation(HadokenAngle);
						QuadOffset = IteX * 2;
						WeaponPosition = Position;
						float OffsetX = g_pData->m_Weapons.m_aId[CurrentWeapon].m_Muzzleoffsetx;
						WeaponPosition -= HadokenDirection * OffsetX;
						Graphics()->TextureSet(GameClient()->m_GameSkin.m_aaSpriteWeaponsMuzzles[CurrentWeapon][IteX]);
						Graphics()->RenderQuadContainerAsSprite(m_aWeaponSpriteMuzzleQuadContainerIndex[CurrentWeapon], QuadOffset, WeaponPosition.x, WeaponPosition.y);
					}
				}
			}
			else
			{
				// TODO: should be an animation
				Recoil = 0.0f;
				float a = AttackTicksPassed / 5.0f;
				if(a < 1.0f)
					Recoil = std::sin(a * pi);
				WeaponPosition = Position + Direction * g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsetx - Direction * Recoil * 10.0f;
				WeaponPosition.y += g_pData->m_Weapons.m_aId[CurrentWeapon].m_Offsety;
				if(IsSit)
					WeaponPosition.y += 3.0f;
				if(Player.m_Weapon == WEAPON_GUN && g_Config.m_ClOldGunPosition)
					WeaponPosition.y -= 8.0f;
				Graphics()->QuadsSetRotation(State.GetAttach()->m_Angle * pi * 2.0f + Angle);
				Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, QuadOffset, WeaponPosition.x, WeaponPosition.y);
			}

			if(Player.m_Weapon == WEAPON_GUN || Player.m_Weapon == WEAPON_SHOTGUN)
			{
				// check if we're firing stuff
				if(g_pData->m_Weapons.m_aId[CurrentWeapon].m_NumSpriteMuzzles) // prev.attackticks)
				{
					float AlphaMuzzle = 0.0f;
					if(AttackTicksPassed < g_pData->m_Weapons.m_aId[CurrentWeapon].m_Muzzleduration + 3.0f)
					{
						float t = AttackTicksPassed / g_pData->m_Weapons.m_aId[CurrentWeapon].m_Muzzleduration;
						AlphaMuzzle = mix(2.0f, 0.0f, std::clamp(t, 0.0f, 1.0f));
					}

					int IteX = rand() % g_pData->m_Weapons.m_aId[CurrentWeapon].m_NumSpriteMuzzles;
					static int s_LastIteX = IteX;
					if(Paused)
					{
						IteX = s_LastIteX;
					}
					else
					{
						s_LastIteX = IteX;
					}
					if(AlphaMuzzle > 0.0f && g_pData->m_Weapons.m_aId[CurrentWeapon].m_aSpriteMuzzles[IteX])
					{
						float OffsetY = -g_pData->m_Weapons.m_aId[CurrentWeapon].m_Muzzleoffsety;
						QuadOffset = IteX * 2 + (Direction.x < 0.0f ? 1 : 0);
						if(Direction.x < 0.0f)
							OffsetY = -OffsetY;

						vec2 DirectionY(-Direction.y, Direction.x);
						vec2 MuzzlePos = WeaponPosition + Direction * g_pData->m_Weapons.m_aId[CurrentWeapon].m_Muzzleoffsetx + DirectionY * OffsetY;
						Graphics()->TextureSet(GameClient()->m_GameSkin.m_aaSpriteWeaponsMuzzles[CurrentWeapon][IteX]);
						Graphics()->RenderQuadContainerAsSprite(m_aWeaponSpriteMuzzleQuadContainerIndex[CurrentWeapon], QuadOffset, MuzzlePos.x, MuzzlePos.y);
					}
				}
			}
			Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
			Graphics()->QuadsSetRotation(0.0f);

			switch(Player.m_Weapon)
			{
			case WEAPON_GUN: RenderHand(&RenderInfo, WeaponPosition, Direction, -3.0f * pi / 4.0f, vec2(-15.0f, 4.0f), Alpha); break;
			case WEAPON_SHOTGUN: RenderHand(&RenderInfo, WeaponPosition, Direction, -pi / 2.0f, vec2(-5.0f, 4.0f), Alpha); break;
			case WEAPON_GRENADE: RenderHand(&RenderInfo, WeaponPosition, Direction, -pi / 2.0f, vec2(-4.0f, 7.0f), Alpha); break;
			}
		}
	}

	// render the "shadow" tee
	if(g_Config.m_ClUnpredictedShadow == 3 || (Local && g_Config.m_ClUnpredictedShadow == 1) || (!Local && g_Config.m_ClUnpredictedShadow == 2))
	{
		vec2 ShadowPosition = Position;
		if(ClientId >= 0)
			ShadowPosition = mix(
				vec2(GameClient()->m_Snap.m_aCharacters[ClientId].m_Prev.m_X, GameClient()->m_Snap.m_aCharacters[ClientId].m_Prev.m_Y),
				vec2(GameClient()->m_Snap.m_aCharacters[ClientId].m_Cur.m_X, GameClient()->m_Snap.m_aCharacters[ClientId].m_Cur.m_Y),
				Client()->IntraGameTick(g_Config.m_ClDummy));

		RenderTools()->RenderTee(&State, &RenderInfo, Player.m_Emote, Direction, ShadowPosition, g_Config.m_ClUnpredictedShadowAlpha / 100.f); // render ghost
	}

	int Emote = Player.m_Emote;
	vec2 VisualDir = Direction;
	const auto Now = time_get();
	const float Tick = static_cast<float>(time_freq());
	if(ClientId >= 0)
	{
		auto &Visual = m_aVisual[ClientId];
		const bool IdleEnabled = g_Config.m_ClReivIdle && !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects);
		const bool Activity = !Visual.m_IdleSince || InAir || !Stationary || distance(Visual.m_LastMotion, Position) > 2.0f ||
				      Player.m_AttackTick != Visual.m_AttackTick || std::abs(Player.m_Angle - Visual.m_Angle) > 8 || Player.m_HookState != HOOK_IDLE;
		if(!IdleEnabled || Activity)
		{
			Visual.m_IdleSince = IdleEnabled ? Now : 0;
			Visual.m_NextIdleAnimation = IdleEnabled ? Now + time_freq() * (15 + rand() % 16) : 0;
			Visual.m_IdleAnimationAt = 0;
			Visual.m_LastMotion = Position;
			Visual.m_AttackTick = Player.m_AttackTick;
			Visual.m_Angle = Player.m_Angle;
		}
		else if(Now >= Visual.m_NextIdleAnimation)
		{
			int Animation = rand() % (Visual.m_PreviousIdleAnimation < 0 ? 6 : 5);
			if(Animation >= Visual.m_PreviousIdleAnimation && Visual.m_PreviousIdleAnimation >= 0)
				++Animation;
			Visual.m_IdleAnimation = Visual.m_PreviousIdleAnimation = Animation;
			Visual.m_IdleAnimationAt = Now;
			Visual.m_IdlePoseTime = 0.0f;
			Visual.m_NextIdleAnimation = Now + time_freq() * (10 + rand() % 11);
		}
		constexpr float aDuration[] = {2.8f, 1.4f, 2.7f, 2.0f, 2.6f, 3.1f};
		const float Duration = aDuration[Visual.m_IdleAnimation];
		if(Visual.m_IdleAnimationAt)
			Visual.m_IdlePoseTime = std::min(Duration, (Now - Visual.m_IdleAnimationAt) / Tick);
		const bool Playing = Visual.m_IdleAnimationAt && Visual.m_IdlePoseTime < Duration;
		const float Blend = -std::expm1(-11.0f * std::clamp(Client()->RenderFrameTime(), 0.0f, 0.06f));
		Visual.m_IdleAnimationBlend = mix(Visual.m_IdleAnimationBlend, Playing ? 1.0f : 0.0f, Blend);
		if(Visual.m_IdleAnimationBlend > 0.01f && Emote == EMOTE_NORMAL)
		{
			const float Phase = Visual.m_IdlePoseTime / Duration;
			const float Ramp = std::clamp(std::min(Phase * 5.0f, (1.0f - Phase) * 4.0f), 0.0f, 1.0f);
			const float Amount = Ramp * Ramp * (3.0f - 2.0f * Ramp) * Visual.m_IdleAnimationBlend;
			vec2 Gaze = Direction;
			switch(Visual.m_IdleAnimation)
			{
			case 0: // Look left and right.
				Gaze = vec2(std::sin(2.0f * pi * Phase), -0.16f);
				break;
			case 1: // Two brief blinks.
				if(Amount > 0.25f && ((Phase > 0.27f && Phase < 0.38f) || (Phase > 0.53f && Phase < 0.64f)))
					Emote = EMOTE_BLINK;
				break;
			case 2: // Yawn and settle.
				if(Amount > 0.52f)
					Emote = Phase < 0.57f ? EMOTE_SURPRISE : EMOTE_BLINK;
				Position.y += 1.6f * Amount * std::sin(2.0f * pi * Phase);
				Gaze = vec2(Direction.x * 0.6f, -0.40f);
				break;
			case 3: // Look down and nod.
				Gaze = vec2(Direction.x * 0.4f, 0.8f);
				Position.y += 1.4f * Amount * (1.0f - std::cos(4.0f * pi * Phase));
				break;
			case 4: // Look up and stretch.
				Gaze = vec2(Direction.x * 0.36f, -1.0f);
				Position.y -= 2.5f * Amount;
				break;
			case 5: // Doze, then peek.
				if(Amount > 0.52f && Phase < 0.71f)
					Emote = EMOTE_BLINK;
				Gaze = vec2(Direction.x * 0.6f, 0.55f);
				Position.y += 1.8f * Amount;
				break;
			}
			const vec2 Look = mix(Direction, Gaze, Amount * 0.82f);
			VisualDir = Look / std::max(0.01f, length(Look));
		}
	}
	if(g_Config.m_ClReivElastic && ClientId >= 0 && !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects))
	{
		const float Strength = g_Config.m_ClReivElasticStrength / 100.0f;
		const int SinceLanding = Client()->GameTick(g_Config.m_ClDummy) - m_aLastLandingTick[ClientId];
		const float Landing = m_aLastLandingTick[ClientId] > 0 && SinceLanding >= 0 ?
					      std::max(0.0f, 0.4f - SinceLanding * 2.0f / Client()->GameTickSpeed()) :
					      0.0f;
		const float Vertical = (InAir ? std::clamp(std::abs(Vel.y) / 18.0f, 0.0f, 0.30f) : 0.0f) - Landing;
		const float Horizontal = std::clamp(std::abs(Player.m_VelX - Prev.m_VelX) / 6000.0f, 0.0f, 0.25f);
		auto &Visual = m_aVisual[ClientId];
		const float Blend = -std::expm1(-19.0f * std::clamp(Client()->RenderFrameTime(), 0.0f, 0.06f));
		Visual.m_StretchY = mix(Visual.m_StretchY, Vertical - Horizontal, Blend);
		Visual.m_StretchX = mix(Visual.m_StretchX, Horizontal - Vertical * 0.65f, Blend);
		const float ScaleY = 1.0f + Strength * Visual.m_StretchY;
		const float ScaleX = 1.0f + Strength * Visual.m_StretchX;
		const auto Screen = Graphics()->GetScreen();
		Graphics()->MapScreen({Position + (Screen.m_TopLeft - Position) / vec2(ScaleX, ScaleY),
			Position + (Screen.m_BottomRight - Position) / vec2(ScaleX, ScaleY)});
		RenderTools()->RenderTee(&State, &RenderInfo, Emote, VisualDir, Position, Alpha);
		Graphics()->MapScreen(Screen);
	}
	else
		RenderTools()->RenderTee(&State, &RenderInfo, Emote, VisualDir, Position, Alpha);

	if(Festive && !IsSixupSkin && Hat.IsValid())
	{
		const vec2 HatPos = Position + vec2(State.GetBody()->m_X, State.GetBody()->m_Y - 2.5f);
		Graphics()->TextureSet(Hat);
		Graphics()->QuadsBegin();
		Graphics()->QuadsSetRotation(g_Config.m_ClReivHatDirection == 0 ? State.GetBody()->m_Angle * pi * 2.0f : 0.0f);
		Graphics()->SetColor(ColorRGBA(1.0f, 1.0f, 1.0f, Alpha));
		Graphics()->SelectSprite7(client_data7::SPRITE_TEE_HATS_TOP1, (g_Config.m_ClReivHatDirection == 0 ? VisualDir.x < 0.0f : g_Config.m_ClReivHatDirection == 2) ? IGraphics::SPRITE_FLAG_FLIP_X : 0);
		IGraphics::CQuadItem Cap(HatPos.x, HatPos.y, 64.0f, 64.0f);
		Graphics()->QuadsDraw(&Cap, 1);
		Graphics()->QuadsSetRotation(0);
		Graphics()->QuadsEnd();
	}

	float TeeAnimScale, TeeBaseSize;
	CRenderTools::GetRenderTeeAnimScaleAndBaseSize(&RenderInfo, TeeAnimScale, TeeBaseSize);
	vec2 BodyPos = Position + vec2(State.GetBody()->m_X, State.GetBody()->m_Y) * TeeAnimScale;
	if(RenderInfo.m_TeeRenderFlags & TEE_EFFECT_FROZEN)
	{
		GameClient()->m_Effects.FreezingFlakes(BodyPos, vec2(32, 32), Alpha);
	}
	if(RenderInfo.m_TeeRenderFlags & TEE_EFFECT_SPARKLE)
	{
		GameClient()->m_Effects.SparkleTrail(BodyPos, Alpha);
	}

	if(ClientId < 0)
		return;

	int QuadOffsetToEmoticon = NUM_WEAPONS * 2 + 2 + 2;
	if((Player.m_PlayerFlags & PLAYERFLAG_CHATTING) && !GameClient()->m_aClients[ClientId].m_Afk)
	{
		int CurEmoticon = (SPRITE_DOTDOT - SPRITE_OOP);
		Graphics()->TextureSet(GameClient()->m_EmoticonsSkin.m_aSpriteEmoticons[CurEmoticon]);
		int QuadOffset = QuadOffsetToEmoticon + CurEmoticon;
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);
		Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, QuadOffset, Position.x + 24.f, Position.y - 40.f);

		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		Graphics()->QuadsSetRotation(0);
	}

	if(g_Config.m_ClAfkEmote && !g_Config.m_ClAfkIndicator && GameClient()->m_aClients[ClientId].m_Afk && ClientId != GameClient()->m_aLocalIds[!g_Config.m_ClDummy])
	{
		int CurEmoticon = (SPRITE_ZZZ - SPRITE_OOP);
		Graphics()->TextureSet(GameClient()->m_EmoticonsSkin.m_aSpriteEmoticons[CurEmoticon]);
		int QuadOffset = QuadOffsetToEmoticon + CurEmoticon;
		Graphics()->SetColor(1.0f, 1.0f, 1.0f, Alpha);
		Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, QuadOffset, Position.x + 24.f, Position.y - 40.f);

		Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
		Graphics()->QuadsSetRotation(0);
	}

	if(g_Config.m_ClShowEmotes && !GameClient()->m_aClients[ClientId].m_EmoticonIgnore && GameClient()->m_aClients[ClientId].m_EmoticonStartTick != -1)
	{
		float SinceStart = (Client()->GameTick(g_Config.m_ClDummy) - GameClient()->m_aClients[ClientId].m_EmoticonStartTick) + (Client()->IntraGameTickSincePrev(g_Config.m_ClDummy) - GameClient()->m_aClients[ClientId].m_EmoticonStartFraction);
		float FromEnd = (2 * Client()->GameTickSpeed()) - SinceStart;

		if(0 <= SinceStart && FromEnd > 0)
		{
			float a = 1;

			if(FromEnd < Client()->GameTickSpeed() / 5)
				a = FromEnd / (Client()->GameTickSpeed() / 5.0f);

			float h = 1;
			if(SinceStart < Client()->GameTickSpeed() / 10)
				h = SinceStart / (Client()->GameTickSpeed() / 10.0f);

			float Wiggle = 0;
			if(SinceStart < Client()->GameTickSpeed() / 5)
				Wiggle = SinceStart / (Client()->GameTickSpeed() / 5.0f);

			float WiggleAngle = std::sin(2 * pi * Wiggle);

			Graphics()->QuadsSetRotation(pi / 6 * WiggleAngle);

			Graphics()->SetColor(1.0f, 1.0f, 1.0f, a * Alpha);
			// client_datas::emoticon is an offset from the first emoticon
			int QuadOffset = QuadOffsetToEmoticon + GameClient()->m_aClients[ClientId].m_Emoticon;
			Graphics()->TextureSet(GameClient()->m_EmoticonsSkin.m_aSpriteEmoticons[GameClient()->m_aClients[ClientId].m_Emoticon]);
			Graphics()->RenderQuadContainerAsSprite(m_WeaponEmoteQuadContainerIndex, QuadOffset, Position.x, Position.y - 23.f - 32.f * h, 1.f, (64.f * h) / 64.f);

			Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
			Graphics()->QuadsSetRotation(0);
		}
	}
}

inline bool CPlayers::IsPlayerInfoAvailable(int ClientId) const
{
	return GameClient()->m_Snap.m_aCharacters[ClientId].m_Active &&
	       GameClient()->m_Snap.m_apPrevPlayerInfos[ClientId] != nullptr &&
	       GameClient()->m_Snap.m_apPlayerInfos[ClientId] != nullptr;
}

void CPlayers::OnRender()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	const CScreenRect TrailScreen = Graphics()->GetScreen();
	const int64_t TrailNow = time_get();
	const int ControlledId = GameClient()->m_Snap.m_LocalClientId;
	if(Client()->DummyConnected())
	{
		const int InactiveId = GameClient()->m_aLocalIds[!g_Config.m_ClDummy];
		if(InactiveId != ControlledId)
			RenderDecorations(TrailScreen, TrailNow, InactiveId, false);
	}
	RenderDecorations(TrailScreen, TrailNow, ControlledId, true);

	// update render info for ninja
	std::optional<CTeeRenderInfo> aRenderInfo[MAX_CLIENTS];
	const bool IsTeamPlay = GameClient()->IsTeamPlay();
	for(int i = 0; i < MAX_CLIENTS; ++i)
	{
		if(!IsPlayerInfoAvailable(i))
		{
			m_aVisual[i].m_FreezeBlend = 0.0f;
			continue;
		}
		auto &Info = aRenderInfo[i].emplace(GameClient()->m_aClients[i].m_RenderInfo);
		Info.m_TeeRenderFlags = 0;

		// predict freeze skin only for local players
		bool Frozen = false;
		if(i == GameClient()->m_aLocalIds[0] || i == GameClient()->m_aLocalIds[1])
		{
			if(GameClient()->m_aClients[i].m_Predicted.m_FreezeEnd != 0)
				Info.m_TeeRenderFlags |= TEE_EFFECT_FROZEN | TEE_NO_WEAPON;
			if(GameClient()->m_aClients[i].m_Predicted.m_LiveFrozen)
				Info.m_TeeRenderFlags |= TEE_EFFECT_FROZEN;
			if(GameClient()->m_aClients[i].m_Predicted.m_Invincible)
				Info.m_TeeRenderFlags |= TEE_EFFECT_SPARKLE;

			Frozen = GameClient()->m_aClients[i].m_Predicted.m_FreezeEnd != 0;
		}
		else
		{
			if(GameClient()->m_aClients[i].m_FreezeEnd != 0)
				Info.m_TeeRenderFlags |= TEE_EFFECT_FROZEN | TEE_NO_WEAPON;
			if(GameClient()->m_aClients[i].m_LiveFrozen)
				Info.m_TeeRenderFlags |= TEE_EFFECT_FROZEN;
			if(GameClient()->m_aClients[i].m_Invincible)
				Info.m_TeeRenderFlags |= TEE_EFFECT_SPARKLE;

			Frozen = GameClient()->m_Snap.m_aCharacters[i].m_HasExtendedData && GameClient()->m_Snap.m_aCharacters[i].m_ExtendedData.m_FreezeEnd != 0;
		}

		const auto ApplyNinjaSkin = [&] {
			Info.m_aSixup[g_Config.m_ClDummy].Reset();
			Info.ApplySkin(NinjaTeeRenderInfo()->TeeRenderInfo());
			Info.m_CustomColoredSkin = IsTeamPlay;
			if(!IsTeamPlay)
			{
				Info.m_ColorBody = ColorRGBA(1, 1, 1);
				Info.m_ColorFeet = ColorRGBA(1, 1, 1);
			}
		};
		const bool NinjaWeapon = GameClient()->m_aClients[i].m_RenderCur.m_Weapon == WEAPON_NINJA &&
					 (!Frozen || (GameClient()->m_Snap.m_aCharacters[i].m_ExtendedData.m_Flags & CHARACTERFLAG_WEAPON_NINJA));
		if(g_Config.m_ClShowNinja && NinjaWeapon)
			ApplyNinjaSkin();

		ApplyFreezeColors(i, Info);
		if(g_Config.m_ClShowNinja && !NinjaWeapon && Frozen && !GameClient()->m_GameInfo.m_NoSkinChangeForFrozen && !g_Config.m_ClFreezeColorSelf)
			ApplyNinjaSkin();
	}

	// get screen edges to avoid rendering offscreen
	CScreenRect ScreenRect = Graphics()->GetScreen();
	// expand the edges to prevent popping in/out onscreen
	//
	// it is assumed that the tee, all its weapons, and emotes fit into a 200x200 box centered on the tee
	// this may need to be changed or calculated differently in the future
	constexpr float PlayerBorderBuffer = 100.0f;
	ScreenRect.Expand(PlayerBorderBuffer);

	// render everyone else's hook, then our own
	const int LocalClientId = GameClient()->m_Snap.m_LocalClientId;
	for(int ClientId = 0; ClientId < MAX_CLIENTS; ClientId++)
	{
		if(ClientId == LocalClientId || !aRenderInfo[ClientId])
		{
			continue;
		}
		RenderHook(ScreenRect, &GameClient()->m_aClients[ClientId].m_RenderPrev, &GameClient()->m_aClients[ClientId].m_RenderCur, &*aRenderInfo[ClientId], ClientId);
	}
	if(LocalClientId != -1 && aRenderInfo[LocalClientId])
	{
		const CGameClient::CClientData *pLocalClientData = &GameClient()->m_aClients[LocalClientId];
		RenderHook(ScreenRect, &pLocalClientData->m_RenderPrev, &pLocalClientData->m_RenderCur, &*aRenderInfo[LocalClientId], LocalClientId);
	}

	// render spectating players
	for(const auto &Client : GameClient()->m_aClients)
	{
		if(!Client.m_SpecCharPresent)
		{
			continue;
		}

		const int ClientId = Client.ClientId();
		float Alpha = (GameClient()->IsOtherTeam(ClientId) || ClientId < 0) ? g_Config.m_ClShowOthersAlpha / 100.f : 1.f;
		if(ClientId == -2) // ghost
		{
			Alpha = g_Config.m_ClRaceGhostAlpha / 100.f;
		}
		if(!ScreenRect.Inside(Client.m_SpecChar))
			continue;
		RenderTools()->RenderTee(CAnimState::GetIdle(), &SpectatorTeeRenderInfo()->TeeRenderInfo(), EMOTE_BLINK, vec2(1, 0), Client.m_SpecChar, Alpha);
	}

	// render everyone else's tee, then either our own or the tee we are spectating.
	const int RenderLastId = (GameClient()->m_Snap.m_SpecInfo.m_SpectatorId != SPEC_FREEVIEW && GameClient()->m_Snap.m_SpecInfo.m_Active) ? GameClient()->m_Snap.m_SpecInfo.m_SpectatorId : LocalClientId;

	for(int ClientId = 0; ClientId < MAX_CLIENTS; ClientId++)
	{
		if(ClientId == RenderLastId || !aRenderInfo[ClientId])
		{
			continue;
		}

		RenderHookCollLine(ScreenRect, &GameClient()->m_aClients[ClientId].m_RenderPrev, &GameClient()->m_aClients[ClientId].m_RenderCur, ClientId);
		RenderPlayer(ScreenRect, &GameClient()->m_aClients[ClientId].m_RenderPrev, &GameClient()->m_aClients[ClientId].m_RenderCur, &*aRenderInfo[ClientId], ClientId);
	}
	if(RenderLastId != -1 && aRenderInfo[RenderLastId])
	{
		const CGameClient::CClientData *pClientData = &GameClient()->m_aClients[RenderLastId];
		RenderHookCollLine(ScreenRect, &pClientData->m_RenderPrev, &pClientData->m_RenderCur, RenderLastId);
		RenderPlayer(ScreenRect, &pClientData->m_RenderPrev, &pClientData->m_RenderCur, &*aRenderInfo[RenderLastId], RenderLastId);
	}
}

void CPlayers::RenderDecorations(const CScreenRect &Screen, int64_t Now, int Id, bool Controlled)
{
	if(Id < 0 || Id >= MAX_CLIENTS)
		return;
	auto &Visual = m_aVisual[Id];
	auto &Last = Visual.m_aTrail[Visual.m_TrailHead];
	const bool Hidden = !g_Config.m_ClReivTrails || (g_Config.m_ClReivFocus && g_Config.m_ClReivFocusTrails);
	if(Hidden || !IsPlayerInfoAvailable(Id))
	{
		Last.m_Time = 0;
		return;
	}
	const float Lifetime = std::max(1.0f, g_Config.m_ClReivTrailsTime * (time_freq() / 1000.0f));
	const vec2 Position = Controlled ? GameClient()->m_aClients[Id].m_RenderPos : Visual.m_TrailHeadPosition;
	if(Controlled)
	{
		if(Visual.m_TrailStoppedAt)
		{
			Visual.m_aTrail = {};
			Visual.m_TrailStoppedAt = 0;
		}
		if(!Last.m_Time || distance(Last.m_Pos, Position) > 160.0f)
		{
			Visual.m_aTrail = {};
			Last = {Position, Now};
			Visual.m_TrailHeadPosition = Position;
		}
		const float Frame = std::clamp(Client()->RenderFrameTime(), 0.0f, 0.06f);
		Visual.m_TrailHeadPosition = mix(Visual.m_TrailHeadPosition, Position, -std::expm1(-27.0f * Frame));
		if(Now - Last.m_Time > time_freq() / 36 && distance(Last.m_Pos, Visual.m_TrailHeadPosition) > 1.5f)
		{
			Visual.m_TrailHead = (Visual.m_TrailHead + 1) % std::size(Visual.m_aTrail);
			Visual.m_aTrail[Visual.m_TrailHead] = {Visual.m_TrailHeadPosition, Now};
		}
	}
	else
	{
		if(!Last.m_Time)
			return;
		if(!Visual.m_TrailStoppedAt)
			Visual.m_TrailStoppedAt = Now;
		if(Now - Visual.m_TrailStoppedAt >= Lifetime)
			return;
	}
	if(!Screen.Inside(Position))
		return;

	const float Fade = Controlled ? 1.0f : 1.0f - (Now - Visual.m_TrailStoppedAt) / Lifetime;
	const float Alpha = Fade * g_Config.m_ClReivTrailsAlpha / 100.0f *
			    (GameClient()->IsOtherTeam(Id) ? g_Config.m_ClShowOthersAlpha / 100.0f : 1.0f);
	// The graphics backend rounds vertex alpha to 8 bits.
	if(Alpha * 255.0f + 0.5f < 1.0f)
		return;

	const int Style = g_Config.m_ClReivTrailsStyle == 2 ? 0 : g_Config.m_ClReivTrailsStyle;
	const bool Smoke = Style == 1;
	const bool Stars = Style == 3;
	const bool Procedural = Smoke && Graphics()->IsConfigModernAPI();
	if((Smoke && !Procedural) || Stars)
	{
		const auto Texture = Smoke ? GameClient()->m_ParticlesSkin.m_SpriteParticleSmoke : GameClient()->m_ExtrasSkin.m_SpriteParticleSparkle;
		if(!Texture.IsValid())
			return;
		Graphics()->TextureSet(Texture);
	}
	else
		Graphics()->TextureClear();

	const auto Start = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClReivTrailColor));
	const auto End = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClReivTrailEndColor));
	struct SRibbonPoint
	{
		vec2 m_Position{}, m_Edge{};
		ColorRGBA m_Color{};
		float m_Width = 0.0f;
	};
	std::array<SRibbonPoint, std::tuple_size_v<decltype(Visual.m_aTrail)> + 1> aRibbon;
	aRibbon[0] = {Position, {}, Start.WithAlpha(Alpha), static_cast<float>(g_Config.m_ClReivTrailsWidth)};
	int NumPoints = 1;
	Graphics()->QuadsBegin();
	if(Procedural)
		Graphics()->QuadsSetSubset(-308.98f, 96.02f, -308.02f, 96.98f);
	for(int Index = 0; Index < g_Config.m_ClReivTrailsLength; ++Index)
	{
		const auto &Point = Visual.m_aTrail[(Visual.m_TrailHead + std::size(Visual.m_aTrail) - Index) % std::size(Visual.m_aTrail)];
		const float Age = (Now - Point.m_Time) / Lifetime;
		if(!Point.m_Time || Age >= 1.0f)
			break;
		const float Tail = static_cast<float>(Index) / std::max(1, g_Config.m_ClReivTrailsLength - 1);
		const float Fade = std::clamp(std::min(1.0f - Age, 1.0f - Tail), 0.0f, 1.0f);
		const auto Color = ReivStyle::MixColor(Start, End, std::max(Age, Tail)).WithAlpha(Alpha * Fade * Fade);
		const float Size = g_Config.m_ClReivTrailsWidth * (1.0f - Age * 0.75f);
		if(Style == 0)
		{
			if(distance(Point.m_Pos, aRibbon[NumPoints - 1].m_Position) > 0.45f)
				aRibbon[NumPoints++] = {Point.m_Pos, {}, Color, Size};
			continue;
		}
		if(Color.a * 255.0f + 0.5f < 1.0f)
			continue;
		const float Phase = static_cast<float>(Point.m_Time % (37 * time_freq())) / time_freq() * 8.0f;
		const float Drift = Smoke ? 15.0f * Age : 0.0f;
		const vec2 At = Point.m_Pos + vec2(std::sin(Phase) * Size * 0.42f, -Drift);
		const float Radius = Size * (Smoke ? 1.40f + Age * 0.85f : Stars ? 0.67f + 0.40f * std::abs(std::sin(Phase)) :
										   0.45f);
		// Expand by the square's maximum rotated half-diagonal, not just
		// its center, to keep visible smoke/sparkles at the screen edge.
		CScreenRect ParticleScreen = Screen;
		ParticleScreen.Expand(Radius * 1.415f);
		if(!ParticleScreen.Inside(At))
			continue;
		Graphics()->SetColor(Color);
		Graphics()->QuadsSetRotation(Smoke || Stars ? Phase : 0.0f);
		const IGraphics::CQuadItem Item(At.x - Radius, At.y - Radius, Radius * 2.0f, Radius * 2.0f);
		Graphics()->QuadsDrawTL(&Item, 1);
	}
	if(Style == 0 && NumPoints >= 2)
	{
		// Soften the sampled centerline. Consecutive sections share each miter
		// cross-section, including the gradient, so turns have no visible seams.
		vec2 Previous = aRibbon[0].m_Position;
		for(int I = 1; I + 1 < NumPoints; ++I)
		{
			const vec2 Current = aRibbon[I].m_Position;
			aRibbon[I].m_Position = (Previous + Current * 2.0f + aRibbon[I + 1].m_Position) * 0.25f;
			Previous = Current;
		}
		vec2 LastNormal(0.0f, 1.0f);
		for(int I = 0; I < NumPoints; ++I)
		{
			const vec2 A = aRibbon[I].m_Position - aRibbon[std::max(0, I - 1)].m_Position;
			const vec2 B = aRibbon[std::min(I + 1, NumPoints - 1)].m_Position - aRibbon[I].m_Position;
			const vec2 Incoming = length(A) > 0.01f ? normalize(A) : normalize(B);
			const vec2 Outgoing = length(B) > 0.01f ? normalize(B) : Incoming;
			const vec2 Tangent = Incoming + Outgoing;
			const vec2 Normal = length(Tangent) > 0.25f ? normalize(vec2(-Tangent.y, Tangent.x)) : LastNormal;
			LastNormal = I > 0 && dot(LastNormal, Normal) < 0.0f ? -Normal : Normal;
			const float Miter = 1.0f / std::max(0.77f, std::abs(dot(LastNormal, vec2(-Outgoing.y, Outgoing.x))));
			aRibbon[I].m_Edge = LastNormal * (aRibbon[I].m_Width * Miter);
		}
		const float Glow = g_Config.m_ClReivTrailsGlow / 100.0f;
		const float Outer = 1.0f + 1.25f * Glow;
		for(int I = 1; I < NumPoints; ++I)
		{
			const auto &A = aRibbon[I - 1];
			const auto &B = aRibbon[I];
			if(std::max(A.m_Color.a, B.m_Color.a) * 255.0f + 0.5f < 1.0f)
				continue;
			// Test the entire outer band, including the miter and glow.
			// Do not remove points before smoothing: that would change turns.
			const vec2 ExtentA(std::abs(A.m_Edge.x) * Outer, std::abs(A.m_Edge.y) * Outer);
			const vec2 ExtentB(std::abs(B.m_Edge.x) * Outer, std::abs(B.m_Edge.y) * Outer);
			if((A.m_Position.x + ExtentA.x < Screen.m_TopLeft.x && B.m_Position.x + ExtentB.x < Screen.m_TopLeft.x) ||
				(A.m_Position.x - ExtentA.x > Screen.m_BottomRight.x && B.m_Position.x - ExtentB.x > Screen.m_BottomRight.x) ||
				(A.m_Position.y + ExtentA.y < Screen.m_TopLeft.y && B.m_Position.y + ExtentB.y < Screen.m_TopLeft.y) ||
				(A.m_Position.y - ExtentA.y > Screen.m_BottomRight.y && B.m_Position.y - ExtentB.y > Screen.m_BottomRight.y))
				continue;
			const auto Band = [&](float Left, float Right, float LeftAlpha, float RightAlpha) {
				Graphics()->SetColor4(A.m_Color.WithMultipliedAlpha(LeftAlpha), A.m_Color.WithMultipliedAlpha(RightAlpha),
					B.m_Color.WithMultipliedAlpha(RightAlpha), B.m_Color.WithMultipliedAlpha(LeftAlpha));
				const IGraphics::CFreeformItem Shape(A.m_Position + A.m_Edge * Left, A.m_Position + A.m_Edge * Right,
					B.m_Position + B.m_Edge * Left, B.m_Position + B.m_Edge * Right);
				Graphics()->QuadsDrawFreeform(&Shape, 1);
			};
			Band(-Outer, -0.62f, 0.0f, 1.0f);
			Band(-0.62f, 0.62f, 1.0f, 1.0f);
			Band(0.62f, Outer, 1.0f, 0.0f);
		}
	}
	Graphics()->QuadsEnd();
	Graphics()->QuadsSetSubset(0.0f, 0.0f, 1.0f, 1.0f);
	Graphics()->QuadsSetRotation(0.0f);
	Graphics()->TextureClear();
}

void CPlayers::RenderWorldOverlays()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;
	const CScreenRect ScreenRect = Graphics()->GetScreen();
	const int LocalClientId = GameClient()->m_Snap.m_LocalClientId;
	if(g_Config.m_ClChatBubbles && !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusChat))
	{
		for(int Id = 0; Id < MAX_CLIENTS; ++Id)
		{
			const auto &Tee = GameClient()->m_aClients[Id];
			if(IsPlayerInfoAvailable(Id) && ScreenRect.Inside(Tee.m_RenderPos))
				GameClient()->m_Chat.RenderBubble(Id, Tee.m_RenderPos, GameClient()->IsOtherTeam(Id) ? g_Config.m_ClShowOthersAlpha / 100.0f : 1.0f);
		}
	}
	if(LocalClientId < 0 || !IsPlayerInfoAvailable(LocalClientId) || GameClient()->m_Snap.m_SpecInfo.m_Active)
		return;
	const auto &Local = GameClient()->m_aClients[LocalClientId];
	if(!g_Config.m_ClTeeRadar || !GameClient()->m_GameInfo.m_Race || GameClient()->m_GameInfo.m_PredictFNG || !GameClient()->m_Camera.ZoomAllowed() || Client()->State() == IClient::STATE_DEMOPLAYBACK)
		return;

	const CScreenRect Visible = Graphics()->GetScreen();
	const float Size = g_Config.m_ClTeeRadarSize;
	const float RadarOpacity = g_Config.m_ClTeeRadarOpacity / 100.0f;
	const float Blend = 1.0f - std::exp(-18.0f * std::clamp(Client()->RenderFrameTime(), 0.0f, 0.1f));
	for(int Id = 0; Id < MAX_CLIENTS; ++Id)
	{
		const auto &Tee = GameClient()->m_aClients[Id];
		auto &Marker = m_aRadarMarkers[Id];
		const bool Located = Id != LocalClientId && IsPlayerInfoAvailable(Id) && Tee.m_Team == Local.m_Team;
		if(Located)
		{
			Marker.m_Position = Tee.m_RenderPos;
			Marker.m_Icon = Tee.m_RenderInfo;
			Marker.m_Frozen = Tee.m_FreezeEnd > 0 || Tee.m_DeepFrozen || Tee.m_LiveFrozen;
		}
		Marker.m_Visibility = mix(Marker.m_Visibility, Located && !Visible.Inside(Marker.m_Position) ? 1.0f : 0.0f, Blend);
		if(Marker.m_Visibility < 0.01f)
			continue;
		const float Alpha = Marker.m_Visibility * RadarOpacity;
		const vec2 Delta = Marker.m_Position - Local.m_RenderPos;
		const float Distance = length(Delta);
		if(Distance < 1.0f)
			continue;
		const vec2 Direction = Delta / Distance;
		vec2 Pos = Local.m_RenderPos + Direction * g_Config.m_ClTeeRadarOffset;
		const vec2 Margin(std::min(Size, Visible.Width() / 2.0f), std::min(Size + 12.0f, Visible.Height() / 2.0f));
		const vec2 Min = Visible.m_TopLeft + Margin;
		const vec2 Max = Visible.m_BottomRight - Margin;
		Pos.x = std::clamp(Pos.x, Min.x, std::max(Min.x, Max.x));
		Pos.y = std::clamp(Pos.y, Min.y, std::max(Min.y, Max.y));
		if(Marker.m_Frozen)
			Graphics()->DrawRect(Pos.x - Size * 0.58f, Pos.y - Size * 0.58f, Size * 1.16f, Size * 1.16f, ColorRGBA(0.24f, 0.68f, 1.0f, 0.40f * Alpha), IGraphics::CORNER_ALL, Size * 0.58f);
		if(g_Config.m_ClTeeRadarIcons)
		{
			CTeeRenderInfo Icon = Marker.m_Icon;
			Icon.m_Size = Size;
			RenderTools()->RenderTee(CAnimState::GetIdle(), &Icon, EMOTE_NORMAL, Direction, Pos, Alpha);
		}
		else
		{
			const vec2 Side(-Direction.y, Direction.x);
			const vec2 Tip = Pos + Direction * (Size * 0.5f);
			const vec2 Base = Pos - Direction * (Size * 0.3f);
			const IGraphics::CFreeformItem Arrow(Tip, Base + Side * (Size * 0.32f), Base - Side * (Size * 0.32f), Base - Side * (Size * 0.32f));
			Graphics()->TextureClear();
			Graphics()->QuadsBegin();
			Graphics()->SetColor(0.90f, 0.95f, 1.0f, Alpha);
			Graphics()->QuadsDrawFreeform(&Arrow, 1);
			Graphics()->QuadsEnd();
		}
		if(g_Config.m_ClTeeRadarDistance)
		{
			char aDistance[24];
			str_format(aDistance, sizeof(aDistance), "%.1f", Distance / 32.0f);
			const float Width = TextRender()->TextWidth(10.0f, aDistance, -1, -1.0f);
			TextRender()->TextColor(1.0f, 1.0f, 1.0f, Alpha);
			TextRender()->Text(Pos.x - Width / 2.0f, Pos.y + Size * 0.55f, 10.0f, aDistance, -1.0f);
			TextRender()->TextColor(TextRender()->DefaultTextColor());
		}
	}
	Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
}

void CPlayers::CreateNinjaTeeRenderInfo()
{
	CTeeRenderInfo NinjaTeeRenderInfo;
	NinjaTeeRenderInfo.m_Size = 64.0f;
	CSkinDescriptor NinjaSkinDescriptor;
	NinjaSkinDescriptor.m_Flags |= CSkinDescriptor::FLAG_SIX;
	str_copy(NinjaSkinDescriptor.m_aSkinName, "x_ninja");
	m_pNinjaTeeRenderInfo = GameClient()->CreateManagedTeeRenderInfo(NinjaTeeRenderInfo, NinjaSkinDescriptor);
}

void CPlayers::CreateSpectatorTeeRenderInfo()
{
	CTeeRenderInfo SpectatorTeeRenderInfo;
	SpectatorTeeRenderInfo.m_Size = 64.0f;
	CSkinDescriptor SpectatorSkinDescriptor;
	SpectatorSkinDescriptor.m_Flags |= CSkinDescriptor::FLAG_SIX;
	str_copy(SpectatorSkinDescriptor.m_aSkinName, "x_spec");
	m_pSpectatorTeeRenderInfo = GameClient()->CreateManagedTeeRenderInfo(SpectatorTeeRenderInfo, SpectatorSkinDescriptor);
}

void CPlayers::OnReset()
{
	for(auto &Visual : m_aVisual)
		Visual = {};
	for(auto &Marker : m_aRadarMarkers)
		Marker = {};
}

void CPlayers::OnInit()
{
	m_WeaponEmoteQuadContainerIndex = Graphics()->CreateQuadContainer(false);

	Graphics()->SetColor(1.f, 1.f, 1.f, 1.f);

	for(int i = 0; i < NUM_WEAPONS; ++i)
	{
		float ScaleX, ScaleY;
		Graphics()->GetSpriteScale(g_pData->m_Weapons.m_aId[i].m_pSpriteBody, ScaleX, ScaleY);
		Graphics()->QuadsSetSubset(0, 0, 1, 1);
		Graphics()->QuadContainerAddSprite(m_WeaponEmoteQuadContainerIndex, g_pData->m_Weapons.m_aId[i].m_VisualSize * ScaleX, g_pData->m_Weapons.m_aId[i].m_VisualSize * ScaleY);
		Graphics()->QuadsSetSubset(0, 1, 1, 0);
		Graphics()->QuadContainerAddSprite(m_WeaponEmoteQuadContainerIndex, g_pData->m_Weapons.m_aId[i].m_VisualSize * ScaleX, g_pData->m_Weapons.m_aId[i].m_VisualSize * ScaleY);
	}
	float ScaleX, ScaleY;

	// at the end the hand
	Graphics()->QuadsSetSubset(0, 0, 1, 1);
	Graphics()->QuadContainerAddSprite(m_WeaponEmoteQuadContainerIndex, 20.f);
	Graphics()->QuadsSetSubset(0, 0, 1, 1);
	Graphics()->QuadContainerAddSprite(m_WeaponEmoteQuadContainerIndex, 20.f);

	Graphics()->QuadsSetSubset(0, 0, 1, 1);
	Graphics()->QuadContainerAddSprite(m_WeaponEmoteQuadContainerIndex, -12.f, -8.f, 24.f, 16.f);
	Graphics()->QuadsSetSubset(0, 0, 1, 1);
	Graphics()->QuadContainerAddSprite(m_WeaponEmoteQuadContainerIndex, -12.f, -8.f, 24.f, 16.f);

	for(int i = 0; i < NUM_EMOTICONS; ++i)
	{
		Graphics()->QuadsSetSubset(0, 0, 1, 1);
		Graphics()->QuadContainerAddSprite(m_WeaponEmoteQuadContainerIndex, 64.f);
	}
	Graphics()->QuadContainerUpload(m_WeaponEmoteQuadContainerIndex);

	for(int i = 0; i < NUM_WEAPONS; ++i)
	{
		m_aWeaponSpriteMuzzleQuadContainerIndex[i] = Graphics()->CreateQuadContainer(false);
		for(int n = 0; n < g_pData->m_Weapons.m_aId[i].m_NumSpriteMuzzles; ++n)
		{
			if(g_pData->m_Weapons.m_aId[i].m_aSpriteMuzzles[n])
			{
				if(i == WEAPON_GUN || i == WEAPON_SHOTGUN)
				{
					// TODO: hardcoded for now to get the same particle size as before
					Graphics()->GetSpriteScaleImpl(96, 64, ScaleX, ScaleY);
				}
				else
				{
					Graphics()->GetSpriteScale(g_pData->m_Weapons.m_aId[i].m_aSpriteMuzzles[n], ScaleX, ScaleY);
				}
			}

			float SWidth = (g_pData->m_Weapons.m_aId[i].m_VisualSize * ScaleX) * (4.0f / 3.0f);
			float SHeight = g_pData->m_Weapons.m_aId[i].m_VisualSize * ScaleY;

			Graphics()->QuadsSetSubset(0, 0, 1, 1);
			if(WEAPON_NINJA == i)
				Graphics()->QuadContainerAddSprite(m_aWeaponSpriteMuzzleQuadContainerIndex[i], 160.f * ScaleX, 160.f * ScaleY);
			else
				Graphics()->QuadContainerAddSprite(m_aWeaponSpriteMuzzleQuadContainerIndex[i], SWidth, SHeight);

			Graphics()->QuadsSetSubset(0, 1, 1, 0);
			if(WEAPON_NINJA == i)
				Graphics()->QuadContainerAddSprite(m_aWeaponSpriteMuzzleQuadContainerIndex[i], 160.f * ScaleX, 160.f * ScaleY);
			else
				Graphics()->QuadContainerAddSprite(m_aWeaponSpriteMuzzleQuadContainerIndex[i], SWidth, SHeight);
		}
		Graphics()->QuadContainerUpload(m_aWeaponSpriteMuzzleQuadContainerIndex[i]);
	}

	Graphics()->QuadsSetSubset(0.f, 0.f, 1.f, 1.f);
	Graphics()->QuadsSetRotation(0.f);

	CreateNinjaTeeRenderInfo();
	CreateSpectatorTeeRenderInfo();
}
