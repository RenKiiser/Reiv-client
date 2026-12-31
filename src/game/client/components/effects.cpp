// Запуск визуальных эффектов по игровым событиям.

/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */

#include "effects.h"

#include <base/time.h>

#include <engine/demo.h>
#include <engine/shared/config.h>
#include <engine/storage.h>

#include <generated/client_data.h>

#include <game/client/components/damageind.h>
#include <game/client/components/flow.h>
#include <game/client/components/particles.h>
#include <game/client/components/sounds.h>
#include <game/client/gameclient.h>
#include <game/client/reiv_style.h>
#include <game/collision.h>

#include <limits>

CEffects::CEffects()
{
	m_Add5hz = false;
	m_Add50hz = false;
	m_Add100hz = false;
}

void CEffects::AirJump(vec2 Pos, float Alpha, float Volume)
{
	if(g_Config.m_ClReivJumpEffects && !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects))
	{
		if(g_Config.m_ClReivJumpOpacity && Alpha > 0.0f && m_vJumpRings.size() < 256)
			m_vJumpRings.push_back({Pos, Alpha, 0.0f});
	}
	else
	{
		CParticle p;
		p.SetDefault();
		p.m_Spr = SPRITE_PART_AIRJUMP;
		p.m_Pos = Pos + vec2(-6.0f, 16.0f);
		p.m_Vel = vec2(0.0f, -200.0f);
		p.m_LifeSpan = 0.5f;
		p.m_StartSize = 48.0f;
		p.m_EndSize = 0.0f;
		p.m_Rot = random_angle();
		p.m_Rotspeed = pi * 2.0f;
		p.m_Gravity = 500.0f;
		p.m_Friction = 0.7f;
		p.m_FlowAffected = 0.0f;
		p.m_Color.a = Alpha;
		p.m_StartAlpha = Alpha;
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);

		p.m_Pos = Pos + vec2(6.0f, 16.0f);
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
	}

	if(g_Config.m_SndGame)
		GameClient()->m_Sounds.PlayAt(CSounds::CHN_WORLD, SOUND_PLAYER_AIRJUMP, Volume, Pos);
}

void CEffects::DamageIndicator(vec2 Pos, vec2 Dir, float Alpha)
{
	GameClient()->m_DamageInd.Create(Pos, Dir, Alpha);
}

void CEffects::PowerupShine(vec2 Pos, vec2 Size, float Alpha)
{
	if(!m_Add50hz)
		return;

	CParticle p;
	p.SetDefault();
	p.m_Spr = SPRITE_PART_SLICE;
	p.m_Pos = Pos + vec2(random_float(-0.5f, 0.5f), random_float(-0.5f, 0.5f)) * Size;
	p.m_Vel = vec2(0.0f, 0.0f);
	p.m_LifeSpan = 0.5f;
	p.m_StartSize = 16.0f;
	p.m_EndSize = 0.0f;
	p.m_Rot = random_angle();
	p.m_Rotspeed = pi * 2.0f;
	p.m_Gravity = 500.0f;
	p.m_Friction = 0.9f;
	p.m_FlowAffected = 0.0f;
	p.m_Color.a = Alpha;
	p.m_StartAlpha = Alpha;
	GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
}

void CEffects::FreezingFlakes(vec2 Pos, vec2 Size, float Alpha)
{
	if(!m_Add5hz)
		return;

	CParticle p;
	p.SetDefault();
	p.m_Spr = SPRITE_PART_SNOWFLAKE;
	p.m_Pos = Pos + vec2(random_float(-0.5f, 0.5f), random_float(-0.5f, 0.5f)) * Size;
	p.m_Vel = vec2(0.0f, 0.0f);
	p.m_LifeSpan = 1.5f;
	p.m_StartSize = random_float(0.5f, 1.5f) * 16.0f;
	p.m_EndSize = p.m_StartSize * 0.5f;
	p.m_UseAlphaFading = true;
	p.m_StartAlpha = 1.0f;
	p.m_EndAlpha = 0.0f;
	p.m_Rot = random_angle();
	p.m_Rotspeed = pi;
	p.m_Gravity = random_float(250.0f);
	p.m_Friction = 0.9f;
	p.m_FlowAffected = 0.0f;
	p.m_Collides = false;
	p.m_Color.a = Alpha;
	p.m_StartAlpha = Alpha;
	GameClient()->m_Particles.Add(CParticles::GROUP_EXTRA, &p);
}

void CEffects::SparkleTrail(vec2 Pos, float Alpha)
{
	if(!m_Add50hz)
		return;

	CParticle p;
	p.SetDefault();
	p.m_Spr = SPRITE_PART_SPARKLE;
	p.m_Pos = Pos + random_direction() * random_float(40.0f);
	p.m_Vel = vec2(0.0f, 0.0f);
	p.m_LifeSpan = 0.5f;
	p.m_StartSize = 0.0f;
	p.m_EndSize = random_float(20.0f, 30.0f);
	p.m_UseAlphaFading = true;
	p.m_StartAlpha = Alpha;
	p.m_EndAlpha = std::min(0.2f, Alpha);
	p.m_Collides = false;
	GameClient()->m_Particles.Add(CParticles::GROUP_TRAIL_EXTRA, &p);
}

void CEffects::LandingDust(vec2 Pos, float Alpha, float FallSpeed)
{
	const float Impact = std::clamp((FallSpeed - 5.0f) / 19.0f, 0.0f, 1.0f);
	if(Impact <= 0.0f)
		return;
	const int Count = 3 + static_cast<int>(std::round(15.0f * Impact));
	for(int Index = 0; Index < Count; ++Index)
	{
		const float Offset = random_float(-1.0f, 1.0f);
		CParticle Dust;
		Dust.SetDefault();
		Dust.m_Spr = SPRITE_PART_SMOKE;
		Dust.m_Pos = Pos + vec2(Offset * 12.0f, 14.0f);
		Dust.m_Vel = vec2(Offset * random_float(35.0f, 100.0f), -random_float(18.0f, 65.0f));
		Dust.m_LifeSpan = random_float(0.20f, 0.42f);
		const float Scale = mix(0.45f, 1.4f, Impact);
		Dust.m_StartSize = Scale * random_float(4.0f, 7.0f);
		Dust.m_EndSize = Scale * random_float(10.0f, 16.0f);
		Dust.m_Friction = 0.85f;
		Dust.m_StartAlpha = Alpha * 0.38f;
		Dust.m_EndAlpha = 0.0f;
		Dust.m_UseAlphaFading = true;
		Dust.m_Color = ColorRGBA(0.69f, 0.73f, 0.82f, Dust.m_StartAlpha);
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &Dust);
	}
}

void CEffects::SmokeTrail(vec2 Pos, vec2 Vel, float Alpha, float TimePassed)
{
	if(!m_Add50hz && TimePassed < 0.001f)
		return;

	CParticle p;
	p.SetDefault();
	p.m_Spr = SPRITE_PART_SMOKE;
	p.m_Pos = Pos;
	p.m_Vel = Vel + random_direction() * 50.0f;
	p.m_LifeSpan = random_float(0.5f, 1.0f);
	p.m_StartSize = random_float(12.0f, 20.0f);
	p.m_EndSize = 0.0f;
	p.m_Friction = 0.7f;
	p.m_Gravity = random_float(-500.0f);
	p.m_Color.a = Alpha;
	p.m_StartAlpha = Alpha;
	GameClient()->m_Particles.Add(CParticles::GROUP_PROJECTILE_TRAIL, &p, TimePassed);
}

void CEffects::SkidTrail(vec2 Pos, vec2 Vel, int Direction, float Alpha, float Volume)
{
	if(m_Add100hz)
	{
		CParticle p;
		p.SetDefault();
		p.m_Spr = SPRITE_PART_SMOKE;
		p.m_Pos = Pos + vec2(-Direction * 6.0f, 12.0f);
		p.m_Vel = vec2(-Direction * 100.0f * length(Vel), -50.0f) + random_direction() * 50.0f;
		p.m_LifeSpan = random_float(0.5f, 1.0f);
		p.m_StartSize = random_float(24.0f, 36.0f);
		p.m_EndSize = 0.0f;
		p.m_Friction = 0.7f;
		p.m_Gravity = random_float(-500.0f);
		p.m_Color = ColorRGBA(0.75f, 0.75f, 0.75f, Alpha);
		p.m_StartAlpha = Alpha;
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
	}
	if(g_Config.m_SndGame)
	{
		int64_t Now = time();
		if(Now - m_SkidSoundTimer > time_freq() / 10)
		{
			m_SkidSoundTimer = Now;
			GameClient()->m_Sounds.PlayAt(CSounds::CHN_WORLD, SOUND_PLAYER_SKID, Volume, Pos);
		}
	}
}

void CEffects::BulletTrail(vec2 Pos, float Alpha, float TimePassed)
{
	if(!m_Add100hz && TimePassed < 0.001f)
		return;

	CParticle p;
	p.SetDefault();
	p.m_Spr = SPRITE_PART_BALL;
	p.m_Pos = Pos;
	p.m_LifeSpan = random_float(0.25f, 0.5f);
	p.m_StartSize = 8.0f;
	p.m_EndSize = 0.0f;
	p.m_Friction = 0.7f;
	p.m_Color.a *= Alpha;
	p.m_StartAlpha = Alpha;
	GameClient()->m_Particles.Add(CParticles::GROUP_PROJECTILE_TRAIL, &p, TimePassed);
}

void CEffects::ReivBurst(vec2 Pos, float Alpha, int Count, float Speed, float Spread)
{
	for(int Index = 0; Index < Count; ++Index)
	{
		const float Azimuth = random_angle();
		const float Z = random_float(-1.0f, 1.0f);
		const float Radius = std::sqrt(1.0f - Z * Z);
		const vec2 Dir = direction(Azimuth) * Radius;
		const float Depth = mix(0.65f, 1.35f, 0.5f * (Z + 1.0f));
		CParticle Orb;
		Orb.SetDefault();
		Orb.m_Spr = SPRITE_PART_BALL;
		Orb.m_Pos = Pos + Dir * Spread;
		Orb.m_Vel = Dir * Speed * random_float(0.45f, 1.0f) + vec2(0.0f, -22.0f);
		Orb.m_LifeSpan = random_float(0.22f, 0.46f);
		Orb.m_StartSize = random_float(3.5f, 7.5f) * Depth;
		Orb.m_EndSize = 0.6f * Depth;
		Orb.m_Friction = 0.89f;
		Orb.m_Collides = false;
		Orb.m_FlowAffected = 0.0f;
		Orb.m_StartAlpha = Alpha * random_float(0.48f, 0.8f);
		Orb.m_EndAlpha = 0.0f;
		Orb.m_UseAlphaFading = true;
		Orb.m_Glow = true;
		Orb.m_Color = ColorRGBA(mix(0.38f, 0.64f, 1.0f - Radius), mix(0.57f, 0.92f, Radius), 0.98f, Orb.m_StartAlpha);
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &Orb);
	}
}

namespace
{
	ColorRGBA EffectGradient(float T)
	{
		const ColorRGBA A = T < 0.5f ? ColorRGBA(0.68f, 0.27f, 1.0f) : ColorRGBA(0.14f, 0.61f, 1.0f);
		const ColorRGBA B = T < 0.5f ? ColorRGBA(0.14f, 0.61f, 1.0f) : ColorRGBA(0.05f, 1.0f, 0.84f);
		const float Blend = T < 0.5f ? 2.0f * T : 2.0f * T - 1.0f;
		return ColorRGBA(mix(A.r, B.r, Blend), mix(A.g, B.g, Blend), mix(A.b, B.b, Blend));
	}
}

void CEffects::RenderJumpRings()
{
	if(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects)
	{
		m_vJumpRings.clear();
		return;
	}
	const bool Demo = Client()->State() == IClient::STATE_DEMOPLAYBACK;
	if(!Demo && Client()->State() != IClient::STATE_ONLINE)
	{
		m_vJumpRings.clear();
		return;
	}
	constexpr float Lifetime = 0.34f;
	const float Step = Client()->RenderFrameTime() * GameClient()->GetAnimationPlaybackSpeed();
	for(auto &Effect : m_vJumpRings)
		Effect.m_Age += Step;
	std::erase_if(m_vJumpRings, [](const SJumpRing &Effect) { return Effect.m_Age >= Lifetime; });
	if(m_vJumpRings.empty())
		return;
	const CScreenRect PreviousScreen = Graphics()->GetScreen();
	const auto &Camera = GameClient()->m_Camera;
	Graphics()->MapScreen(Graphics()->MapScreenToWorld(Camera.m_Center.x, Camera.m_Center.y,
		100.0f, 100.0f, 100.0f, 0.0f, 0.0f, Graphics()->ScreenAspect(), Camera.m_Zoom));
	Graphics()->TextureClear();
	Graphics()->QuadsBegin();
	for(const auto &Effect : m_vJumpRings)
	{
		const float T = Effect.m_Age / Lifetime;
		const float Alpha = Effect.m_Alpha * (1.0f - T * T) * g_Config.m_ClReivJumpOpacity / 100.0f;
		for(int Ring = 0; Ring < 3; ++Ring)
		{
			const vec2 Center = Effect.m_Pos + vec2(0.0f, 21.0f + 10.0f * Ring + 13.0f * T);
			const vec2 Radius(37.0f - Ring * 8.5f + 10.0f * T, 5.0f + 2.0f * T);
			auto Point = [&](int Segment, float Offset) {
				const vec2 Dir = direction(2.0f * pi * (Segment % 48) / 48.0f);
				return Center + vec2(Dir.x * (Radius.x + Offset), Dir.y * (Radius.y + Offset));
			};
			for(int Segment = 0; Segment < 48; ++Segment)
			{
				const float Phase = (std::cos(2.0f * pi * (Segment + 0.5f) / 48.0f) + 1.0f) * 0.5f;
				const auto Color = g_Config.m_ClReivJumpCustom ? color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClReivJumpColor)) : EffectGradient(Phase);
				const float Width = 1.45f - 0.6f * T;
				Graphics()->SetColor(Color.WithAlpha(Alpha));
				const IGraphics::CFreeformItem Line(Point(Segment, -Width), Point(Segment, Width),
					Point(Segment + 1, -Width), Point(Segment + 1, Width));
				Graphics()->QuadsDrawFreeform(&Line, 1);
			}
		}
	}
	Graphics()->QuadsEnd();
	Graphics()->MapScreen(PreviousScreen);
}

void CEffects::PlayerSpawn(vec2 Pos, float Alpha, float Volume)
{
	FluidWave(Pos, Alpha);
	if(g_Config.m_ClReivSpawnEffects && !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects))
	{
		const vec2 Center = Pos + vec2(0.0f, 12.0f);
		for(int Index = 0; Index < 32; ++Index)
		{
			const vec2 Dir = direction(2.0f * pi * Index / 32.0f);
			CParticle Particle;
			Particle.SetDefault();
			Particle.m_Spr = SPRITE_PART_BALL;
			Particle.m_Pos = Center + vec2(Dir.x * 22.0f, Dir.y * 5.0f);
			Particle.m_Vel = vec2(Dir.x * random_float(20.0f, 65.0f), random_float(-130.0f, -55.0f));
			Particle.m_LifeSpan = random_float(0.27f, 0.43f);
			Particle.m_StartSize = random_float(4.0f, 9.0f);
			Particle.m_EndSize = 1.0f;
			Particle.m_Friction = 0.91f;
			Particle.m_Collides = false;
			Particle.m_FlowAffected = 0.0f;
			Particle.m_UseAlphaFading = true;
			Particle.m_StartAlpha = Alpha * random_float(0.82f, 1.0f);
			Particle.m_EndAlpha = 0.0f;
			Particle.m_Glow = true;
			Particle.m_Color = EffectGradient((Dir.x + 1.0f) * 0.5f).WithAlpha(Particle.m_StartAlpha);
			GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &Particle);
		}
	}
	else
	{
		for(int i = 0; i < 32; i++)
		{
			CParticle p;
			p.SetDefault();
			p.m_Spr = SPRITE_PART_SHELL;
			p.m_Pos = Pos;
			p.m_Vel = random_direction() * (std::pow(random_float(), 3) * 600.0f);
			p.m_LifeSpan = random_float(0.3f, 0.6f);
			p.m_StartSize = random_float(64.0f, 96.0f);
			p.m_EndSize = 0.0f;
			p.m_Rot = random_angle();
			p.m_Rotspeed = random_float();
			p.m_Gravity = random_float(-400.0f);
			p.m_Friction = 0.7f;
			p.m_Color = ColorRGBA(0xb5 / 255.0f, 0x50 / 255.0f, 0xcb / 255.0f, Alpha);
			p.m_StartAlpha = Alpha;
			GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
		}
	}
	if(g_Config.m_SndGame)
		GameClient()->m_Sounds.PlayAt(CSounds::CHN_WORLD, SOUND_PLAYER_SPAWN, Volume, Pos);
}

void CEffects::PlayerDeath(vec2 Pos, int ClientId, float Alpha)
{
	FluidWave(Pos, Alpha);
	if(!g_Config.m_ClReivDeathParticles || g_Config.m_ClReivDeathOpacity == 0)
		return;
	Alpha *= g_Config.m_ClReivDeathOpacity / 100.0f;

	ColorRGBA BloodColor(1.0f, 1.0f, 1.0f);

	if(ClientId >= 0)
	{
		// Use m_RenderInfo.m_CustomColoredSkin instead of m_UseCustomColor
		// m_UseCustomColor says if the player's skin has a custom color (value sent from the client side)

		// m_RenderInfo.m_CustomColoredSkin Defines if in the context of the game the color is being customized,
		// Using this value if the game is teams (red and blue), this value will be true even if the skin is with the normal color.
		// And will use the team body color to create player death effect instead of tee color
		if(GameClient()->Client()->IsSixup())
		{
			if(GameClient()->m_aClients[ClientId].m_RenderInfo.m_aSixup[g_Config.m_ClDummy].m_aUseCustomColors[protocol7::SKINPART_BODY])
			{
				BloodColor = GameClient()->m_aClients[ClientId].m_RenderInfo.m_aSixup[g_Config.m_ClDummy].m_aColors[protocol7::SKINPART_BODY];
			}
			else
			{
				BloodColor = GameClient()->m_aClients[ClientId].m_RenderInfo.m_aSixup[g_Config.m_ClDummy].m_BloodColor;
			}
		}
		else
		{
			if(GameClient()->m_aClients[ClientId].m_RenderInfo.m_CustomColoredSkin)
			{
				BloodColor = GameClient()->m_aClients[ClientId].m_RenderInfo.m_ColorBody;
			}
			else
			{
				BloodColor = GameClient()->m_aClients[ClientId].m_RenderInfo.m_BloodColor;
			}
		}
	}

	for(int i = 0; i < g_Config.m_ClReivDeathCount; i++)
	{
		CParticle p;
		p.SetDefault();
		p.m_Spr = g_Config.m_ClReivParticles ? SPRITE_PART_SLICE : SPRITE_PART_SPLAT01 + (rand() % 3);
		p.m_Pos = Pos;
		p.m_Vel = random_direction() * (random_float(0.1f, 1.1f) * 900.0f);
		p.m_LifeSpan = random_float(0.3f, 0.6f);
		p.m_Glow = g_Config.m_ClReivParticles != 0;
		p.m_StartSize = g_Config.m_ClReivParticles ? random_float(4.0f, 13.0f) : random_float(24.0f, 40.0f);
		p.m_StartSize *= g_Config.m_ClReivDeathSize / 100.0f;
		p.m_EndSize = 0.0f;
		p.m_Rot = random_angle();
		p.m_Rotspeed = random_float(-0.5f, 0.5f) * pi;
		p.m_Gravity = 800.0f;
		p.m_Friction = 0.8f;
		p.m_Color = BloodColor.Multiply(random_float(0.75f, 1.0f)).WithAlpha(0.75f * Alpha);
		p.m_StartAlpha = Alpha;
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
	}
}

void CEffects::Confetti(vec2 Pos, float Alpha)
{
	ColorRGBA Red(1.0f, 0.4f, 0.4f);
	ColorRGBA Green(0.4f, 1.0f, 0.4f);
	ColorRGBA Blue(0.4f, 0.4f, 1.0f);
	ColorRGBA Yellow(1.0f, 1.0f, 0.4f);
	ColorRGBA Cyan(0.4f, 1.0f, 1.0f);
	ColorRGBA Magenta(1.0f, 0.4f, 1.0f);

	ColorRGBA aConfettiColors[] = {Red, Green, Blue, Yellow, Cyan, Magenta};

	// powerful confettis
	for(int i = 0; i < 32; i++)
	{
		CParticle p;
		p.SetDefault();
		p.m_Spr = SPRITE_PART_SPLAT01 + (rand() % 3);
		p.m_Pos = Pos;
		p.m_Vel = direction(-0.5f * pi + random_float(-0.2f, 0.2f)) * random_float(0.01f, 1.0f) * 2000.0f;
		p.m_LifeSpan = random_float(1.0f, 1.2f);
		p.m_StartSize = random_float(12.0f, 24.0f);
		p.m_EndSize = 0.0f;
		p.m_Rot = random_angle();
		p.m_Rotspeed = random_float(-0.5f, 0.5f) * pi;
		p.m_Gravity = -700.0f;
		p.m_Friction = 0.6f;
		ColorRGBA c = aConfettiColors[(rand() % std::size(aConfettiColors))];
		p.m_Color = c.WithMultipliedAlpha(0.75f * Alpha);
		p.m_StartAlpha = Alpha;
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
	}

	// broader confettis
	for(int i = 0; i < 32; i++)
	{
		CParticle p;
		p.SetDefault();
		p.m_Spr = SPRITE_PART_SPLAT01 + (rand() % 3);
		p.m_Pos = Pos;
		p.m_Vel = direction(-0.5f * pi + random_float(-0.8f, 0.8f)) * random_float(0.01f, 1.0f) * 1500.0f;
		p.m_LifeSpan = random_float(0.8f, 1.0f);
		p.m_StartSize = random_float(12.0f, 24.0f);
		p.m_EndSize = 0.0f;
		p.m_Rot = random_angle();
		p.m_Rotspeed = random_float(-0.5f, 0.5f) * pi;
		p.m_Gravity = -700.0f;
		p.m_Friction = 0.6f;
		ColorRGBA c = aConfettiColors[(rand() % std::size(aConfettiColors))];
		p.m_Color = c.WithMultipliedAlpha(0.75f * Alpha);
		p.m_StartAlpha = Alpha;
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
	}
}

void CEffects::Explosion(vec2 Pos, float Alpha)
{
	if(Alpha > 0.0f)
		DisturbWeather(Pos);
	FluidWave(Pos, Alpha);
	// add to flow
	for(int y = -8; y <= 8; y++)
		for(int x = -8; x <= 8; x++)
		{
			if(x == 0 && y == 0)
				continue;

			float a = 1 - (length(vec2(x, y)) / length(vec2(8.0f, 8.0f)));
			GameClient()->m_Flow.Add(Pos + vec2(x, y) * 16.0f, normalize(vec2(x, y)) * 5000.0f * a, 10.0f);
		}

	// add the explosion
	CParticle p;
	p.SetDefault();
	p.m_Spr = SPRITE_PART_EXPL01;
	p.m_Pos = Pos;
	p.m_LifeSpan = 0.4f;
	p.m_StartSize = 150.0f;
	p.m_EndSize = 0.0f;
	p.m_Rot = random_angle();
	p.m_Color.a = Alpha;
	p.m_StartAlpha = Alpha;
	GameClient()->m_Particles.Add(CParticles::GROUP_EXPLOSIONS, &p);

	// Nudge position slightly to edge of closest tile so the
	// smoke doesn't get stuck inside the tile.
	if(Collision()->CheckPoint(Pos))
	{
		const vec2 DistanceToTopLeft = Pos - vec2(round_truncate(Pos.x / 32), round_truncate(Pos.y / 32)) * 32;

		vec2 CheckOffset;
		CheckOffset.x = (DistanceToTopLeft.x > 16.0f ? 32.0f : -1.0f);
		CheckOffset.y = (DistanceToTopLeft.y > 16.0f ? 32.0f : -1.0f);
		CheckOffset -= DistanceToTopLeft;

		for(vec2 Mask : {vec2(1.0f, 0.0f), vec2(0.0f, 1.0f), vec2(1.0f, 1.0f)})
		{
			const vec2 NewPos = Pos + CheckOffset * Mask;
			if(!Collision()->CheckPoint(NewPos))
			{
				Pos = NewPos;
				break;
			}
		}
	}

	// add the smoke
	for(int i = 0; i < 24; i++)
	{
		p.SetDefault();
		p.m_Spr = SPRITE_PART_SMOKE;
		p.m_Pos = Pos;
		p.m_Vel = random_direction() * (random_float(1.0f, 1.2f) * 1000.0f);
		p.m_LifeSpan = random_float(0.5f, 0.9f);
		p.m_StartSize = random_float(32.0f, 40.0f);
		p.m_EndSize = 0.0f;
		p.m_Gravity = random_float(-800.0f);
		p.m_Friction = 0.4f;
		p.m_Color = ColorRGBA(1.0f, 1.0f, 1.0f).Multiply(random_float(0.5f, 0.75f)).WithAlpha(Alpha);
		p.m_StartAlpha = p.m_Color.a;
		GameClient()->m_Particles.Add(CParticles::GROUP_GENERAL, &p);
	}
}

void CEffects::HammerHit(vec2 Pos, float Alpha, float Volume)
{
	const int LocalId = GameClient()->m_aLocalIds[g_Config.m_ClDummy];
	if(LocalId >= 0 && GameClient()->m_Snap.m_aCharacters[LocalId].m_Active &&
		distance(GameClient()->m_aClients[LocalId].m_RenderPos, Pos) < 58.0f)
		GameClient()->m_Pet.Startle(Pos);
	// add the explosion
	CParticle p;
	p.SetDefault();
	p.m_Spr = SPRITE_PART_HIT01;
	p.m_Pos = Pos;
	p.m_LifeSpan = 0.3f;
	p.m_StartSize = 120.0f;
	p.m_EndSize = 0.0f;
	p.m_Rot = random_angle();
	p.m_Color.a = Alpha;
	p.m_StartAlpha = Alpha;
	GameClient()->m_Particles.Add(CParticles::GROUP_EXPLOSIONS, &p);
	if(g_Config.m_SndGame)
		GameClient()->m_Sounds.PlayAt(CSounds::CHN_WORLD, SOUND_HAMMER_HIT, Volume, Pos);
}

void CEffects::OnRender()
{
	const float Speed = GameClient()->GetAnimationPlaybackSpeed();
	const int64_t Now = time();
	auto UpdateClock = [&](bool &Add, int64_t &LastUpdate, int Frequency) {
		Add = (Now - LastUpdate) / (float)time_freq() * Speed > 1.0f / Frequency;
		if(Add)
			LastUpdate = Now;
	};
	UpdateClock(m_Add5hz, m_LastUpdate5hz, 5);
	UpdateClock(m_Add50hz, m_LastUpdate50hz, 50);
	UpdateClock(m_Add100hz, m_LastUpdate100hz, 100);

	if(m_Add50hz)
		GameClient()->m_Flow.Update();
}

void CEffects::FluidWave(vec2 Pos, float Alpha)
{
	if(!g_Config.m_ClReivFluid || (g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects))
		return;
	m_aFluidWaves[m_NextWave] = {Pos, time_get(), Alpha};
	m_NextWave = (m_NextWave + 1) % m_aFluidWaves.size();
}

void CEffects::RenderAtmosphere()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;
	const auto Screen = Graphics()->GetScreen();
	const auto Now = time_get();
	const bool Focus = g_Config.m_ClReivFocus;
	auto *pGraphics = Graphics();
	if(!g_Config.m_ClReivFluid || (Focus && g_Config.m_ClReivFocusEffects) || !pGraphics->IsConfigModernAPI() || !pGraphics->IsQuadBufferingEnabled())
		return;
	const float Duration = time_freq() * static_cast<float>(g_Config.m_ClReivFluidTime);
	const float Style = g_Config.m_ClReivFluidStyle / 3.0f;
	bool Drawing = false;
	for(const auto &Wave : m_aFluidWaves)
	{
		if(!Wave.m_At)
			continue;
		const float T = (Now - Wave.m_At) * 1000.0f / Duration;
		if(T >= 1.0f)
			continue;
		const float Radius = g_Config.m_ClReivFluidRadius * (0.25f + 0.75f * std::min(1.0f, T * g_Config.m_ClReivFluidSpeed / 100.0f));
		// The expanding ring can be visible even if its center is offscreen.
		CScreenRect WaveScreen = Screen;
		WaveScreen.Expand(Radius);
		if(!WaveScreen.Inside(Wave.m_Pos))
			continue;
		const float Strength = Wave.m_Alpha * g_Config.m_ClReivFluidStrength / 100.0f;
		// Age and strength are encoded as 8-bit vertex colors. These
		// extremes produce zero fragment alpha in the fluid shader.
		if(Strength * 255.0f + 0.5f < 1.0f || T * 255.0f + 0.5f >= 255.0f)
			continue;
		if(!Drawing)
		{
			pGraphics->TextureClear();
			pGraphics->QuadsBegin();
			pGraphics->QuadsSetSubset(-14.0f, 0.0f, -13.0f, 1.0f);
			Drawing = true;
		}
		// Colors are stored per vertex, so all waves share one batch.
		pGraphics->SetColor(T, Style, 0.0f, Strength);
		const IGraphics::CQuadItem Quad(Wave.m_Pos.x - Radius, Wave.m_Pos.y - Radius, Radius * 2.0f, Radius * 2.0f);
		pGraphics->QuadsDrawTL(&Quad, 1);
	}
	if(Drawing)
		pGraphics->QuadsEnd();
}

void CEffects::RenderWeather(bool Foreground)
{
	if((Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK) ||
		!g_Config.m_ClReivWeather || (g_Config.m_ClReivFocus && g_Config.m_ClReivFocusWeather))
	{
		m_vWeather.clear();
		m_vWeatherGround.clear();
		m_WeatherAccumulator = 0.0f;
		return;
	}
	const int Style = g_Config.m_ClReivWeatherStyle == 2 ? 0 : g_Config.m_ClReivWeatherStyle;
	// The procedural weather mask is provided by the untextured modern shader.
	// Keep an actual sprite atlas for the legacy OpenGL renderer, which has no
	// untextured shader path for these reserved UV coordinates.
	const bool ShaderWeather = Graphics()->IsConfigModernAPI();
	const bool Rain = Style == 0 || Style == 5;
	const float GroundLifetime = g_Config.m_ClReivWeatherGroundTime * 0.001f;
	if(Foreground && !Rain)
		return;

	const auto &Camera = GameClient()->m_Camera;
	const auto Screen = Graphics()->MapScreenToWorld(Camera.m_Center.x, Camera.m_Center.y,
		100.0f, 100.0f, 100.0f, 0.0f, 0.0f, Graphics()->ScreenAspect(), Camera.m_Zoom);
	auto SpawnBounds = Screen;
	SpawnBounds.Expand(280.0f);
	const bool Initial = (m_vWeather.empty() && m_vWeatherGround.empty()) || m_WeatherStyle != Style;
	const float Wind = g_Config.m_ClReivWeatherWind * 1.6f;
	const float Speed = g_Config.m_ClReivWeatherSpeed / 100.0f;
	if(!Foreground)
	{
		if(m_WeatherStyle != Style)
		{
			m_WeatherStyle = Style;
			m_vWeather.clear();
			m_vWeatherGround.clear();
		}
		const size_t ParticleBudget = g_Config.m_ClReivWeatherCount;
		if(m_vWeatherGround.size() > ParticleBudget)
			m_vWeatherGround.resize(ParticleBudget);
		const size_t OldWeatherSize = m_vWeather.size();
		m_vWeather.resize(ParticleBudget);
		for(size_t i = OldWeatherSize; i < m_vWeather.size(); ++i)
			m_vWeather[i].m_SpawnDelay = random_float(0.0f, 1.5f);
		if(!GameClient()->IsWorldPaused() && !GameClient()->IsDemoPlaybackPaused())
			m_WeatherAccumulator += std::clamp(Client()->RenderFrameTime(), 0.0f, 0.065f);
		constexpr float Step = 1.0f / 60.0f;
		const float aFall[] = {520, 47, 0, 20, 72, 620, 25, 360};
		const auto GroundKey = [](vec2 Pos) -> int64_t {
			const int X = static_cast<int>(std::floor(Pos.x / 8.0f));
			const int Y = static_cast<int>(std::floor(Pos.y / 32.0f));
			return static_cast<int64_t>(Y) * 4294967296LL + static_cast<unsigned>(X);
		};
		const int LocalId = GameClient()->m_Snap.m_LocalClientId;
		const bool HasPlayer = LocalId >= 0 && GameClient()->m_Snap.m_aCharacters[LocalId].m_Active;
		const vec2 Player = HasPlayer ? GameClient()->m_aClients[LocalId].m_RenderPos : vec2(0, 0);
		struct SBody
		{
			vec2 m_Pos;
			int m_Id;
		};
		std::array<SBody, MAX_CLIENTS> aBodies;
		int BodyCount = 0;
		// Character collision is sampled only when the fixed-step simulation advances.
		for(int Id = 0; m_WeatherAccumulator >= Step && Id < MAX_CLIENTS; ++Id)
		{
			const auto &Tee = GameClient()->m_aClients[Id];
			if(GameClient()->m_Snap.m_aCharacters[Id].m_Active && SpawnBounds.Inside(Tee.m_RenderPos))
				aBodies[BodyCount++] = {Tee.m_RenderPos, Id};
		}
		// Use the original linear scan for small crowds. For larger crowds, restrict
		// each particle to nearby X coordinates instead of scanning every tee.
		const bool SortedBodies = BodyCount > 8;
		const auto BodiesEnd = aBodies.begin() + BodyCount;
		if(SortedBodies)
			std::sort(aBodies.begin(), BodiesEnd, [](const SBody &A, const SBody &B) { return A.m_Pos.x < B.m_Pos.x; });
		const auto CollideTee = [&](SWeatherParticle &Particle, vec2 &Next) {
			if(BodyCount == 0)
				return;
			const auto First = SortedBodies ? std::lower_bound(aBodies.begin(), BodiesEnd, Particle.m_Position.x,
				[](const SBody &Body, float X) { return X - Body.m_Pos.x > 90.0f; }) :
										aBodies.begin();
			const vec2 StepVector = Next - Particle.m_Position;
			const float StepLength = std::max(0.01f, dot(StepVector, StepVector));
			const SBody *pHit = nullptr;
			vec2 HitContact;
			float HitDistanceSquared = 0.0f;
			for(auto It = First; It != BodiesEnd; ++It)
			{
				const vec2 Relative = Particle.m_Position - It->m_Pos;
				if(SortedBodies && Relative.x < -90.0f)
					break;
				if(std::abs(Relative.x) > 90.0f || std::abs(Relative.y) > 90.0f || (pHit && It->m_Id > pHit->m_Id))
					continue;
				const float At = std::clamp(-dot(Relative, StepVector) / StepLength, 0.0f, 1.0f);
				const vec2 Contact = Relative + StepVector * At;
				const float DistanceSquared = dot(Contact, Contact);
				if(DistanceSquared >= 27.0f * 27.0f)
					continue;
				if(Rain)
				{
					Particle.m_Life = 0.0f;
					return;
				}
				// Non-rain particles must still bounce off the first matching client ID.
				pHit = &*It;
				HitContact = Contact;
				HitDistanceSquared = DistanceSquared;
				if(!SortedBodies)
					break;
			}
			if(pHit)
			{
				const vec2 Normal = HitDistanceSquared > 0.01f ? HitContact / std::sqrt(HitDistanceSquared) : vec2(0, -1);
				Next = pHit->m_Pos + Normal * 27.2f;
				const float Into = dot(Particle.m_Velocity, Normal);
				if(Into < 0.0f)
					Particle.m_Velocity -= Normal * (Into * 1.3f);
				Particle.m_Velocity += Normal * 16.0f;
				Particle.m_Ballistic = true;
			}
		};
		while(m_WeatherAccumulator >= Step)
		{
			m_WeatherAccumulator -= Step;
			struct SPile
			{
				int64_t m_Surface;
				int m_Count;
				float m_Elapsed;
			};
			// The two particle pools can contribute at most 2000 surface keys in one step.
			std::array<SPile, 4096> aPiles{};
			const auto PileFor = [&](int64_t Surface) -> SPile & {
				const auto Key = static_cast<uint64_t>(Surface);
				const auto Hash = (Key ^ (Key >> 32)) * UINT64_C(11400714819323198485);
				size_t Index = Hash >> 52;
				while(aPiles[Index].m_Count && aPiles[Index].m_Surface != Surface)
					Index = (Index + 1) % aPiles.size();
				aPiles[Index].m_Surface = Surface;
				return aPiles[Index];
			};
			for(auto &Particle : m_vWeatherGround)
			{
				if(Particle.m_GroundTime >= 0.0f)
				{
					Particle.m_LandingAge = std::min(0.15f, Particle.m_LandingAge + Step);
					Particle.m_GroundTime += Step;
					const vec2 Away = Particle.m_Position - Player;
					if(Particle.m_Reacts && HasPlayer && dot(Away, Away) < 24.0f * 24.0f && Particle.m_Age > 0.3f)
					{
						Particle.m_GroundTime = -1.0f;
						Particle.m_Life = Particle.m_Age + 4.0f;
						Particle.m_Reacts = false;
						Particle.m_Velocity = vec2(Away.x < 0.0f ? -27.0f : 27.0f, -31.0f);
					}
				}
				else
				{
					Particle.m_Velocity.y += 310.0f * Step;
					Particle.m_Velocity.x = mix(Particle.m_Velocity.x, Wind * 0.20f, -std::expm1(-3.9f * Step));
					vec2 Next = Particle.m_Position + Particle.m_Velocity * Step;
					CollideTee(Particle, Next);
					vec2 Before;
					if(Collision()->IntersectLine(Particle.m_Position, Next, nullptr, &Before))
					{
						Particle.m_Position = Before;
						if(Particle.m_Velocity.y > 0.0f && Collision()->CheckPoint(Before + vec2(0, 3)))
						{
							Particle.m_Surface = GroundKey(Before + vec2(0, 8));
							Particle.m_GroundTime = 0.0f;
							Particle.m_Life = std::numeric_limits<float>::infinity();
						}
						else
						{
							Particle.m_Velocity.x *= -0.35f;
							if(Particle.m_Velocity.y < 0.0f)
								Particle.m_Velocity.y = 0.0f;
						}
					}
					else
						Particle.m_Position = Next;
				}
				Particle.m_Age += Step;
				if(Particle.m_GroundTime >= 0.0f)
				{
					auto &Pile = PileFor(Particle.m_Surface);
					++Pile.m_Count;
					Pile.m_Elapsed = std::max(Pile.m_Elapsed, Particle.m_GroundTime);
				}
			}
			std::erase_if(m_vWeatherGround, [&](const auto &Particle) {
				return Particle.m_Age >= Particle.m_Life ||
				       (Particle.m_GroundTime >= 0.0f && PileFor(Particle.m_Surface).m_Elapsed >= GroundLifetime);
			});
			for(auto &Settled : m_vWeatherGround)
				if(Settled.m_GroundTime >= 0.0f)
					Settled.m_GroundTime = PileFor(Settled.m_Surface).m_Elapsed;
			const size_t GroundBeforeLandings = m_vWeatherGround.size();
			for(auto &Particle : m_vWeather)
			{
				if(Particle.m_Age >= Particle.m_Life || !SpawnBounds.Inside(Particle.m_Position))
				{
					if(Particle.m_SpawnDelay > 0.0f)
					{
						Particle.m_SpawnDelay = std::max(0.0f, Particle.m_SpawnDelay - Step);
						continue;
					}
					Particle = {};
					for(int Attempt = 0; Attempt < 8; ++Attempt)
					{
						Particle.m_Position = vec2(random_float(SpawnBounds.m_TopLeft.x, SpawnBounds.m_BottomRight.x),
							random_float(SpawnBounds.m_TopLeft.y, SpawnBounds.m_BottomRight.y));
						if(Rain || !Collision()->CheckPoint(Particle.m_Position))
							break;
					}
					if(!Rain && Collision()->CheckPoint(Particle.m_Position))
						continue;
					Particle.m_Reacts = random_float() < 0.33f;
					Particle.m_BirthFade = Initial ? 0.0f : random_float(0.32f, 0.95f);
					Particle.m_Foreground = Rain && random_float() < 0.32f;
					Particle.m_Velocity = vec2(random_float(-24.0f, 24.0f) + (Style == 3 || Style == 6 ? 110.0f : Style == 7 ? -145.0f :
																		   0.0f),
						aFall[Style] * random_float(0.62f, 1.30f));
					Particle.m_Size = Rain ? (Particle.m_Foreground ? random_float(23.0f, 43.0f) : random_float(8.0f, 21.0f)) :
								 random_float(7.0f, 21.0f);
					Particle.m_Angle = random_float(2.0f * pi);
					Particle.m_Spin = random_float(-2.2f, 2.2f);
					Particle.m_Life = random_float(3.0f, 12.0f);
					Particle.m_Age = 0.0f;
					continue;
				}
				Particle.m_Age += Step;
				const float Sway = Rain ? 0.0f : 20.0f * std::sin(Particle.m_Age * 2.0f + Particle.m_Angle);
				if(Particle.m_Ballistic)
					Particle.m_Velocity.y = std::min(Particle.m_Velocity.y + 310.0f * Step, aFall[Style]);
				if(Particle.m_Ballistic || Wind != 0.0f)
					Particle.m_Velocity.x *= std::exp(-(Particle.m_Ballistic ? 4.8f : 2.6f) * Step);
				vec2 Next = Particle.m_Position + (Particle.m_Velocity + vec2(Wind + Sway, 0)) * (Step * (Particle.m_Ballistic ? 1.0f : Speed));
				CollideTee(Particle, Next);
				vec2 Before;
				const bool CrossesCell = !Rain && (static_cast<int>(std::floor(Particle.m_Position.x / 32.0f)) != static_cast<int>(std::floor(Next.x / 32.0f)) ||
							 static_cast<int>(std::floor(Particle.m_Position.y / 32.0f)) != static_cast<int>(std::floor(Next.y / 32.0f)));
				if(!Rain && (CrossesCell || Collision()->CheckPoint(Next)) &&
					Collision()->IntersectLine(Particle.m_Position, Next, nullptr, &Before))
				{
					Particle.m_Position = Before;
					const bool Floor = Next.y > Before.y && Collision()->CheckPoint(Before + vec2(0, 3));
					const float Side = Next.x >= Before.x ? 1.0f : -1.0f;
					const bool Wall = !Floor && Collision()->CheckPoint(Before + vec2(Side * 3.0f, 0.0f));
					if(Floor)
					{
						auto Settled = Particle;
						Settled.m_LandingOffset = 0.0f;
						Settled.m_LandingAge = 0.0f;
						Settled.m_Surface = GroundKey(Before + vec2(0, 8));
						auto &Pile = PileFor(Settled.m_Surface);
						if(Pile.m_Elapsed >= GroundLifetime)
						{
							Pile.m_Count = 0;
							Pile.m_Elapsed = 0.0f;
						}
						const vec2 Higher = Before - vec2(0, 3.5f * std::log1p(static_cast<float>(Pile.m_Count++)));
						if(!Collision()->CheckPoint(Higher))
						{
							Settled.m_Position = Higher;
							Settled.m_LandingOffset = Before.y - Higher.y;
						}
						Settled.m_LandingAge = 0.0f;
						Settled.m_GroundTime = Pile.m_Elapsed;
						Settled.m_Life = std::numeric_limits<float>::infinity();
						if(m_vWeatherGround.size() < ParticleBudget)
						{
							m_vWeatherGround.push_back(Settled);
							Particle.m_Life = -1.0f;
						}
						else
							Particle.m_Life = 0.0f;
					}
					else
					{
						if(Wall)
							Particle.m_Velocity.x = -Side * (54.0f + std::abs(Wind));
						if(Particle.m_Velocity.y < 0.0f && Collision()->CheckPoint(Before - vec2(0, 3)))
							Particle.m_Velocity.y = 0.0f;
						Particle.m_Ballistic = true;
						const vec2 Drop = Before + vec2(Wall ? -Side * 4.0f : 0.0f, 3.0f);
						if(!Collision()->IntersectLine(Before, Drop, nullptr, nullptr))
							Particle.m_Position = Drop;
					}
				}
				else
				{
					Particle.m_Position = Next;
					Particle.m_Angle += Step * Particle.m_Spin;
				}
			}
			if(m_vWeatherGround.size() != GroundBeforeLandings)
				std::erase_if(m_vWeather, [](const auto &Particle) { return Particle.m_Life < 0.0f; });
		}
	}
	const float Opacity = g_Config.m_ClReivWeatherAlpha * g_Config.m_ClReivWeatherIntensity / 10000.0f;
	const auto LeafColor = color_cast<ColorRGBA>(ColorHSLA(g_Config.m_ClReivWeatherLeafColor));
	const ColorRGBA aColors[] = {{0.72f, 0.84f, 1.0f}, {1, 1, 1}, {1, 1, 1}, {0.85f, 0.91f, 1},
		LeafColor, {0.70f, 0.79f, 1}, {0.95f, 0.76f, 0.50f}, {0.78f, 0.71f, 1}};
	const auto Previous = Graphics()->GetScreen();
	const auto Sprite = ShaderWeather ? IGraphics::CTextureHandle{} : WeatherSprite(Style);
	if(!ShaderWeather && !Sprite.IsValid())
		return;
	Graphics()->MapScreen(Screen);
	if(ShaderWeather)
		Graphics()->TextureClear();
	else
		Graphics()->TextureSet(Sprite);
	Graphics()->QuadsBegin();
	if(ShaderWeather)
		ReivStyle::SetParticleMaterial(Graphics(), Style);
	const float GroundFadeDuration = std::max(0.0001f, std::min(GroundLifetime, 0.33f));
	const auto DrawParticles = [&](const auto &vParticles) {
		for(const auto &Particle : vParticles)
		{
			if(Particle.m_Foreground != Foreground || Particle.m_Age >= Particle.m_Life)
				continue;
			const bool Settled = Particle.m_GroundTime >= 0.0f;
			const float LandingBlend = std::clamp(Particle.m_LandingAge / 0.15f, 0.0f, 1.0f);
			vec2 DrawPosition = Particle.m_Position;
			if(Settled)
			{
				if(Particle.m_LandingOffset > 0.0f)
					DrawPosition.y += Particle.m_LandingOffset * (1.0f - LandingBlend);
			}
			else
			{
				const float Sway = Rain ? 0.0f : 20.0f * std::sin(Particle.m_Age * 2.0f + Particle.m_Angle);
				const vec2 Ahead = Particle.m_Position + (Particle.m_Velocity + vec2(Wind + Sway, 0)) * ((Particle.m_Ballistic ? 1.0f : Speed) * m_WeatherAccumulator);
				if(Rain || !Collision()->CheckPoint(Ahead))
					DrawPosition = Ahead;
			}
			// The back layer remains occluded by solid gameplay tiles even when the map draws their art in the background pass.
			if(!Screen.Inside(DrawPosition) || (Rain && !Foreground && Collision()->CheckPoint(DrawPosition)))
				continue;
			const float GroundFade = Settled ? mix(1.0f, std::clamp((GroundLifetime - Particle.m_GroundTime) / GroundFadeDuration, 0.0f, 1.0f), LandingBlend) : 1.0f;
			const float BirthFade = Particle.m_Age / std::max(0.03f, Particle.m_BirthFade);
			const float Fade = std::min({1.0f, BirthFade, (Particle.m_Life - Particle.m_Age) * 4.0f, GroundFade});
			const float Alpha = Opacity * Fade;
			// Vertex colors are stored as 8-bit values; a fully transparent quad
			// cannot contribute to the weather effect.
			if(Alpha * 255.0f + 0.5f < 1.0f)
				continue;
			const float Size = Particle.m_Size;
			const float Angle = Rain ? -std::atan2(Wind + Particle.m_Velocity.x, Particle.m_Velocity.y) : Particle.m_Angle;
			Graphics()->QuadsSetRotation(Angle);
			Graphics()->SetColor(aColors[Style].WithAlpha(Alpha));
			IGraphics::CQuadItem Quad(DrawPosition.x, DrawPosition.y, Size, Size);
			Graphics()->QuadsDraw(&Quad, 1);
		}
	};
	DrawParticles(m_vWeather);
	if(!Foreground)
		DrawParticles(m_vWeatherGround);
	Graphics()->QuadsEnd();
	Graphics()->QuadsSetSubset(0.0f, 0.0f, 1.0f, 1.0f);
	Graphics()->QuadsSetRotation(0.0f);
	Graphics()->TextureClear();
	Graphics()->MapScreen(Previous);
}

void CEffects::DisturbWeather(vec2 Pos)
{
	if(!g_Config.m_ClReivWeather)
		return;
	constexpr float Inner = 28.0f, Outer = 112.0f;
	const auto Scatter = [&](auto &vParticles) {
		for(auto &Particle : vParticles)
		{
			const vec2 Offset = Particle.m_Position - Pos;
			const float D = length(Offset);
			if(D >= Outer)
				continue;
			if(D < Inner && random_float() < 0.72f)
				Particle.m_Life = 0.0f;
			else
			{
				if(Particle.m_GroundTime >= 0.0f)
					Particle.m_Life = Particle.m_Age + 4.0f;
				Particle.m_GroundTime = -1.0f;
				Particle.m_Ballistic = true;
				Particle.m_Velocity += Offset / std::max(D, 1.0f) * ((1.0f - D / Outer) * 270.0f) + vec2(0, -95);
			}
		}
	};
	Scatter(m_vWeather);
	Scatter(m_vWeatherGround);
}

void CEffects::OnShutdown()
{
	for(auto &Sprite : m_aWeatherSprites)
		Graphics()->UnloadTexture(&Sprite);
}

IGraphics::CTextureHandle CEffects::WeatherSprite(int Style)
{
	if(!m_WeatherTextureAttempted)
	{
		m_WeatherTextureAttempted = true;
		CImageInfo Atlas;
		if(Graphics()->LoadPng(Atlas, "reiv-weather.png", IStorage::TYPE_ALL))
		{
			const int Count = static_cast<int>(m_aWeatherSprites.size());
			if(Atlas.m_Width % Count == 0 && Atlas.m_Width >= Count)
			{
				const int Width = Atlas.m_Width / Count;
				for(int Index = 0; Index < Count; ++Index)
				{
					CImageInfo Sprite;
					Sprite.m_Width = Width;
					Sprite.m_Height = Atlas.m_Height;
					Sprite.m_Format = Atlas.m_Format;
					Sprite.Allocate();
					Sprite.CopyRectFrom(Atlas, Index * Width, 0, Width, Sprite.m_Height, 0, 0);
					m_aWeatherSprites[Index] = Graphics()->LoadTextureRawMove(Sprite, 0, "reiv-weather.png");
				}
			}
			Atlas.Free();
		}
	}
	return m_aWeatherSprites[Style];
}
