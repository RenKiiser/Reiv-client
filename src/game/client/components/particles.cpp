// Обновление и отрисовка частиц.

/* (c) Magnus Auvinen. See licence.txt in the root of the distribution for more information. */
/* If you are missing that file, acquire a complete release at teeworlds.com.                */
#include "particles.h"

#include <base/dbg.h>
#include <base/math.h>
#include <base/time.h>

#include <engine/demo.h>
#include <engine/graphics.h>
#include <engine/image.h>
#include <engine/shared/config.h>

#include <generated/client_data.h>

#include <game/client/gameclient.h>

CParticles::CParticles()
{
	CParticles::OnReset();
	m_RenderTrail.m_pParts = this;
	m_RenderTrailExtra.m_pParts = this;
	m_RenderExplosions.m_pParts = this;
	m_RenderExtra.m_pParts = this;
	m_RenderGeneral.m_pParts = this;
}

void CParticles::OnReset()
{
	// reset particles
	for(int i = 0; i < MAX_PARTICLES; i++)
	{
		m_aParticles[i].m_PrevPart = i - 1;
		m_aParticles[i].m_NextPart = i + 1;
	}

	m_aParticles[0].m_PrevPart = 0;
	m_aParticles[MAX_PARTICLES - 1].m_NextPart = -1;
	m_FirstFree = 0;

	std::fill(std::begin(m_aFirstPart), std::end(m_aFirstPart), -1);
}

void CParticles::Add(int Group, CParticle *pPart, float TimePassed)
{
	if(GameClient()->IsWorldPaused() || GameClient()->IsDemoPlaybackPaused())
	{
		return;
	}

	if(m_FirstFree == -1)
		return;

	// remove from the free list
	int Id = m_FirstFree;
	m_FirstFree = m_aParticles[Id].m_NextPart;
	if(m_FirstFree != -1)
		m_aParticles[m_FirstFree].m_PrevPart = -1;

	// copy data
	m_aParticles[Id] = *pPart;

	// insert to the group list
	m_aParticles[Id].m_PrevPart = -1;
	m_aParticles[Id].m_NextPart = m_aFirstPart[Group];
	if(m_aFirstPart[Group] != -1)
		m_aParticles[m_aFirstPart[Group]].m_PrevPart = Id;
	m_aFirstPart[Group] = Id;

	// set some parameters
	m_aParticles[Id].m_Life = TimePassed;
}

void CParticles::Update(float TimePassed)
{
	if(TimePassed <= 0.0f)
		return;

	m_FrictionFraction += TimePassed;

	if(m_FrictionFraction > 2.0f) // safety measure
		m_FrictionFraction = 0;

	int FrictionCount = 0;
	while(m_FrictionFraction > 0.05f)
	{
		FrictionCount++;
		m_FrictionFraction -= 0.05f;
	}

	for(int &FirstPart : m_aFirstPart)
	{
		int i = FirstPart;
		while(i != -1)
		{
			int Next = m_aParticles[i].m_NextPart;
			m_aParticles[i].m_Vel.y += m_aParticles[i].m_Gravity * TimePassed;

			for(int f = 0; f < FrictionCount; f++) // apply friction
				m_aParticles[i].m_Vel *= m_aParticles[i].m_Friction;

			// move the point
			vec2 Vel = m_aParticles[i].m_Vel * TimePassed;
			if(m_aParticles[i].m_Collides)
			{
				Collision()->MovePoint(&m_aParticles[i].m_Pos, &Vel, random_float(0.1f, 1.0f), nullptr);
			}
			else
			{
				m_aParticles[i].m_Pos += Vel;
			}
			m_aParticles[i].m_Vel = Vel * (1.0f / TimePassed);

			m_aParticles[i].m_Life += TimePassed;
			m_aParticles[i].m_Rot += TimePassed * m_aParticles[i].m_Rotspeed;

			// check particle death
			if(m_aParticles[i].m_Life > m_aParticles[i].m_LifeSpan)
			{
				// remove it from the group list
				if(m_aParticles[i].m_PrevPart != -1)
					m_aParticles[m_aParticles[i].m_PrevPart].m_NextPart = m_aParticles[i].m_NextPart;
				else
					FirstPart = m_aParticles[i].m_NextPart;

				if(m_aParticles[i].m_NextPart != -1)
					m_aParticles[m_aParticles[i].m_NextPart].m_PrevPart = m_aParticles[i].m_PrevPart;

				// insert to the free list
				if(m_FirstFree != -1)
					m_aParticles[m_FirstFree].m_PrevPart = i;
				m_aParticles[i].m_PrevPart = -1;
				m_aParticles[i].m_NextPart = m_FirstFree;
				m_FirstFree = i;
			}

			i = Next;
		}
	}
}

void CParticles::OnRender()
{
	if(Client()->State() != IClient::STATE_ONLINE && Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;

	set_new_tick();
	const int64_t Now = time();
	Update((float)((Now - m_LastRenderTime) / (double)time_freq()) * GameClient()->GetAnimationPlaybackSpeed());
	m_LastRenderTime = Now;
}

void CParticles::OnInit()
{
	constexpr int GlowWidth = 48;
	CImageInfo Glow;
	Glow.m_Format = CImageInfo::FORMAT_RGBA;
	Glow.m_Width = GlowWidth;
	Glow.m_Height = GlowWidth;
	Glow.Allocate();
	for(int Y = 0; Y < GlowWidth; ++Y)
	{
		for(int X = 0; X < GlowWidth; ++X)
		{
			const vec2 Pos((X + 0.5f) * 2.0f / GlowWidth - 1.0f, (Y + 0.5f) * 2.0f / GlowWidth - 1.0f);
			const float Falloff = std::max(0.0f, 1.0f - dot(Pos, Pos));
			const int Index = (Y * GlowWidth + X) * 4;
			Glow.m_pData[Index] = 255;
			Glow.m_pData[Index + 1] = 255;
			Glow.m_pData[Index + 2] = 255;
			Glow.m_pData[Index + 3] = static_cast<uint8_t>(255.0f * Falloff * Falloff * Falloff);
		}
	}
	m_ReivGlowTexture = Graphics()->LoadTextureRawMove(Glow, 0, "Reiv particle glow");
	Graphics()->QuadsSetRotation(0);
	Graphics()->SetColor(1.f, 1.f, 1.f, 1.f);

	m_ParticleQuadContainerIndex = Graphics()->CreateQuadContainer(false);

	for(int i = 0; i <= (SPRITE_PART9 - SPRITE_PART_SLICE); ++i)
	{
		Graphics()->QuadsSetSubset(0, 0, 1, 1);
		Graphics()->QuadContainerAddSprite(m_ParticleQuadContainerIndex, 1.f);
	}
	Graphics()->QuadContainerUpload(m_ParticleQuadContainerIndex);

	m_ExtraParticleQuadContainerIndex = Graphics()->CreateQuadContainer(false);

	for(int i = 0; i <= (SPRITE_PART_SPARKLE - SPRITE_PART_SNOWFLAKE); ++i)
	{
		Graphics()->QuadsSetSubset(0, 0, 1, 1);
		Graphics()->QuadContainerAddSprite(m_ExtraParticleQuadContainerIndex, 1.f);
	}

	Graphics()->QuadContainerUpload(m_ExtraParticleQuadContainerIndex);
}

void CParticles::OnShutdown()
{
	Graphics()->UnloadTexture(&m_ReivGlowTexture);
}

bool CParticles::ParticleIsVisibleOnScreen(const vec2 &CurPos, float CurSize) const
{
	CScreenRect ScreenRect = Graphics()->GetScreen();

	// for simplicity assume the worst case rotation, that increases the bounding box around the particle by its diagonal
	const float SqrtOf2 = std::sqrt(2);
	CurSize = SqrtOf2 * CurSize;

	// always uses the mid of the particle
	float SizeHalf = CurSize / 2;
	ScreenRect.Expand(SizeHalf);

	return ScreenRect.Inside(CurPos);
}

void CParticles::RenderGroup(int Group)
{
	if(m_aFirstPart[Group] == -1)
		return;

	IGraphics::CTextureHandle *aParticles = GameClient()->m_ParticlesSkin.m_aSpriteParticles;
	int FirstParticleOffset = SPRITE_PART_SLICE;
	int ParticleQuadContainerIndex = m_ParticleQuadContainerIndex;
	if(Group == GROUP_EXTRA || Group == GROUP_TRAIL_EXTRA)
	{
		aParticles = GameClient()->m_ExtrasSkin.m_aSpriteParticles;
		FirstParticleOffset = SPRITE_PART_SNOWFLAKE;
		ParticleQuadContainerIndex = m_ExtraParticleQuadContainerIndex;
	}

	if(Group == GROUP_GENERAL && g_Config.m_ClReivBloom && !(g_Config.m_ClReivFocus && g_Config.m_ClReivFocusEffects) && m_ReivGlowTexture.IsValid() && m_aFirstPart[Group] != -1)
	{
		Graphics()->BlendAdditive();
		Graphics()->TextureSet(m_ReivGlowTexture);
		Graphics()->QuadsBegin();
		for(int Index = m_aFirstPart[Group]; Index != -1; Index = m_aParticles[Index].m_NextPart)
		{
			const CParticle &Particle = m_aParticles[Index];
			if(!Particle.m_Glow)
				continue;
			const float Progress = Particle.m_Life / Particle.m_LifeSpan;
			const float Size = mix(Particle.m_StartSize, Particle.m_EndSize, Progress) * 3.2f;
			const float Alpha = Particle.m_UseAlphaFading ? mix(Particle.m_StartAlpha, Particle.m_EndAlpha, Progress) : Particle.m_Color.a;
			if(Alpha * 0.16f * 255.0f + 0.5f < 1.0f || !ParticleIsVisibleOnScreen(Particle.m_Pos, Size))
				continue;
			Graphics()->SetColor(Particle.m_Color.r, Particle.m_Color.g, Particle.m_Color.b, Alpha * 0.16f);
			IGraphics::CQuadItem Quad(Particle.m_Pos.x, Particle.m_Pos.y, Size, Size);
			Graphics()->QuadsDraw(&Quad, 1);
		}
		Graphics()->QuadsEnd();
		Graphics()->BlendNormal();
	}

	// don't use the buffer methods here, else the old renderer gets many draw calls
	if(Graphics()->IsQuadContainerBufferingEnabled())
	{
		int i = m_aFirstPart[Group];

		static IGraphics::SRenderSpriteInfo s_aParticleRenderInfo[MAX_PARTICLES];

		int CurParticleRenderCount = 0;

		// batching makes sense for stuff like ninja particles
		ColorRGBA LastColor;
		int LastQuadOffset = 0;
		int LastAlphaByte = -1;

		while(i != -1)
		{
			int QuadOffset = m_aParticles[i].m_Spr;
			float a = m_aParticles[i].m_Life / m_aParticles[i].m_LifeSpan;
			vec2 p = m_aParticles[i].m_Pos;
			float Size = mix(m_aParticles[i].m_StartSize, m_aParticles[i].m_EndSize, a);
			float Alpha = m_aParticles[i].m_Color.a;
			if(m_aParticles[i].m_UseAlphaFading)
			{
				Alpha = mix(m_aParticles[i].m_StartAlpha, m_aParticles[i].m_EndAlpha, a);
			}

			// the current position, respecting the size, is inside the viewport, render it, else ignore
			if(Alpha * 255.0f + 0.5f >= 1.0f && ParticleIsVisibleOnScreen(p, Size))
			{
				// Match the graphics backend's 8-bit vertex color conversion.
				// Adjacent particles with the same rendered alpha can share a batch.
				const int AlphaByte = static_cast<int>(std::clamp(Alpha, 0.0f, 1.0f) * 255.0f + 0.5f);
				if(CurParticleRenderCount == 0 || (size_t)CurParticleRenderCount == GRAPHICS_MAX_PARTICLES_RENDER_COUNT || LastColor.r != m_aParticles[i].m_Color.r || LastColor.g != m_aParticles[i].m_Color.g || LastColor.b != m_aParticles[i].m_Color.b || LastAlphaByte != AlphaByte || LastQuadOffset != QuadOffset)
				{
					if(CurParticleRenderCount > 0)
					{
						dbg_assert(LastQuadOffset >= FirstParticleOffset, "Invalid particle offsets: %d < %d", LastQuadOffset, FirstParticleOffset);
						Graphics()->TextureSet(aParticles[LastQuadOffset - FirstParticleOffset]);
						Graphics()->RenderQuadContainerAsSpriteMultiple(ParticleQuadContainerIndex, LastQuadOffset - FirstParticleOffset, CurParticleRenderCount, s_aParticleRenderInfo);
						CurParticleRenderCount = 0;
					}
					LastQuadOffset = QuadOffset;

					Graphics()->SetColor(
						m_aParticles[i].m_Color.r,
						m_aParticles[i].m_Color.g,
						m_aParticles[i].m_Color.b,
						Alpha);

					LastColor.r = m_aParticles[i].m_Color.r;
					LastColor.g = m_aParticles[i].m_Color.g;
					LastColor.b = m_aParticles[i].m_Color.b;
					LastAlphaByte = AlphaByte;
				}

				s_aParticleRenderInfo[CurParticleRenderCount].m_Pos[0] = p.x;
				s_aParticleRenderInfo[CurParticleRenderCount].m_Pos[1] = p.y;
				s_aParticleRenderInfo[CurParticleRenderCount].m_Scale = Size;
				s_aParticleRenderInfo[CurParticleRenderCount].m_Rotation = m_aParticles[i].m_Rot;

				++CurParticleRenderCount;
			}

			i = m_aParticles[i].m_NextPart;
		}

		if(CurParticleRenderCount > 0)
		{
			dbg_assert(LastQuadOffset >= FirstParticleOffset, "Invalid particle offsets: %d < %d", LastQuadOffset, FirstParticleOffset);
			Graphics()->TextureSet(aParticles[LastQuadOffset - FirstParticleOffset]);
			Graphics()->RenderQuadContainerAsSpriteMultiple(ParticleQuadContainerIndex, LastQuadOffset - FirstParticleOffset, CurParticleRenderCount, s_aParticleRenderInfo);
		}
	}
	else
	{
		int i = m_aFirstPart[Group];

		Graphics()->WrapClamp();
		int LastQuadOffset = -1;

		while(i != -1)
		{
			float a = m_aParticles[i].m_Life / m_aParticles[i].m_LifeSpan;
			vec2 p = m_aParticles[i].m_Pos;
			float Size = mix(m_aParticles[i].m_StartSize, m_aParticles[i].m_EndSize, a);
			float Alpha = m_aParticles[i].m_Color.a;
			if(m_aParticles[i].m_UseAlphaFading)
			{
				Alpha = mix(m_aParticles[i].m_StartAlpha, m_aParticles[i].m_EndAlpha, a);
			}

			// the current position, respecting the size, is inside the viewport, render it, else ignore
			if(Alpha * 255.0f + 0.5f >= 1.0f && ParticleIsVisibleOnScreen(p, Size))
			{
				// Vertex colors and rotations are baked into each quad. Only a
				// texture change requires flushing the legacy renderer's batch.
				const int QuadOffset = m_aParticles[i].m_Spr;
				if(QuadOffset != LastQuadOffset)
				{
					if(LastQuadOffset != -1)
						Graphics()->QuadsEnd();
					Graphics()->TextureSet(aParticles[QuadOffset - FirstParticleOffset]);
					Graphics()->QuadsBegin();
					LastQuadOffset = QuadOffset;
				}

				Graphics()->QuadsSetRotation(m_aParticles[i].m_Rot);

				Graphics()->SetColor(
					m_aParticles[i].m_Color.r,
					m_aParticles[i].m_Color.g,
					m_aParticles[i].m_Color.b,
					Alpha);

				IGraphics::CQuadItem QuadItem(p.x, p.y, Size, Size);
				Graphics()->QuadsDraw(&QuadItem, 1);
			}

			i = m_aParticles[i].m_NextPart;
		}
		if(LastQuadOffset != -1)
			Graphics()->QuadsEnd();
		Graphics()->WrapNormal();
	}
}
