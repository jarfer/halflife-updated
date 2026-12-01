/***
 *  Resonance Catscade - monster_cat
 *
 *  A cat that drifts away from the player and around the edges of the room.
 *  Noise, closeness and being bumped all add to its "startle" level. Past a
 *  threshold it panics: it bolts, yowls, and keeps yowling until it calms down.
 *  The yowls startle nearby cats in turn. With few cats the panic dies out;
 *  with enough cats in the room it sustains itself. That's the catscade.
 *
 *  Kleiner's Law of Feline Alarm: a sound of loudness V heard at distance d
 *  startles a cat in proportion to (V / d)^2. Inverse square, as the good
 *  doctor always insisted.
 *
 *  No cats are harmed: they take no damage, and when the cascade peaks they
 *  teleport away to somewhere calmer.
 ***/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "monsters.h"
#include "schedule.h"
#include "soundent.h"
#include "catscade.h"

#include <cmath>

LINK_ENTITY_TO_CLASS(monster_cat, CCat);

// ---------------------------------------------------------------------------
// Placeholder assets. Swap these when the real cats arrive.
// ---------------------------------------------------------------------------
#define CAT_DEFAULT_MODEL "models/houndeye.mdl" // -> "models/cat.mdl"

static const char* pCatYowlSounds[] =
{
	"houndeye/he_alert1.wav", // -> "cat/yowl1.wav"
	"houndeye/he_alert2.wav", // -> "cat/yowl2.wav"
	"houndeye/he_alert3.wav", // -> "cat/yowl3.wav"
};

static const char* pCatPurrSounds[] =
{
	"houndeye/he_idle1.wav", // -> "cat/purr1.wav"
	"houndeye/he_idle2.wav", // -> "cat/purr2.wav"
};

#define CAT_TELEPORT_SOUND "debris/beamstart7.wav"
#define CAT_DEBUG_BEAM "sprites/laserbeam.spr"

static int g_iCatBeamSprite = 0;
static const float CAT_PI = 3.14159265f;

static float CatClamp(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

// ---------------------------------------------------------------------------
// Schedules
// ---------------------------------------------------------------------------
enum
{
	TASK_CAT_FIND_WANDER_ROUTE = LAST_COMMON_TASK + 1,
	TASK_CAT_FIND_FLEE_ROUTE,
};

// Amble somewhere (usually towards a wall), then sit for a while.
Task_t tlCatWander[] =
{
	{TASK_STOP_MOVING, 0.0f},
	{TASK_CAT_FIND_WANDER_ROUTE, 0.0f},
	{TASK_WALK_PATH, 0.0f},
	{TASK_WAIT_FOR_MOVEMENT, 0.0f},
	{TASK_STOP_MOVING, 0.0f},
	{TASK_SET_ACTIVITY, (float)ACT_IDLE},
	{TASK_WAIT, 1.5f},
	{TASK_WAIT_RANDOM, 6.0f},
};

Schedule_t slCatWander[] =
{
	{tlCatWander, ARRAYSIZE(tlCatWander), bits_COND_SPECIAL1, 0, "CatWander"},
};

// Bolt away from whatever scared us. Not interruptible: a panicking cat commits.
Task_t tlCatFlee[] =
{
	{TASK_CAT_FIND_FLEE_ROUTE, 0.0f},
	{TASK_RUN_PATH, 0.0f},
	{TASK_WAIT_FOR_MOVEMENT, 0.0f},
};

Schedule_t slCatFlee[] =
{
	{tlCatFlee, ARRAYSIZE(tlCatFlee), 0, 0, "CatFlee"},
};

// Short pause when a route can't be found (the stock fail schedule waits too long).
Task_t tlCatFail[] =
{
	{TASK_STOP_MOVING, 0.0f},
	{TASK_SET_ACTIVITY, (float)ACT_IDLE},
	{TASK_WAIT, 0.5f},
};

Schedule_t slCatFail[] =
{
	{tlCatFail, ARRAYSIZE(tlCatFail), bits_COND_SPECIAL1, 0, "CatFail"},
};

DEFINE_CUSTOM_SCHEDULES(CCat)
{
	slCatWander,
	slCatFlee,
	slCatFail,
};

IMPLEMENT_CUSTOM_SCHEDULES(CCat, CBaseMonster);

// ---------------------------------------------------------------------------
// Save / restore
// ---------------------------------------------------------------------------
TYPEDESCRIPTION CCat::m_SaveData[] =
{
	DEFINE_FIELD(CCat, m_flStartle, FIELD_FLOAT),
	DEFINE_FIELD(CCat, m_iPanicked, FIELD_INTEGER),
	DEFINE_FIELD(CCat, m_vecStartleFrom, FIELD_POSITION_VECTOR),
	DEFINE_FIELD(CCat, m_flNextYowl, FIELD_TIME),
	DEFINE_FIELD(CCat, m_flTeleportTime, FIELD_TIME),
};

IMPLEMENT_SAVERESTORE(CCat, CBaseMonster);

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------
void CCat::Precache()
{
	if (FStringNull(pev->model))
		pev->model = MAKE_STRING(CAT_DEFAULT_MODEL);

	PRECACHE_MODEL((char*)STRING(pev->model));
	PRECACHE_SOUND_ARRAY(pCatYowlSounds);
	PRECACHE_SOUND_ARRAY(pCatPurrSounds);
	PRECACHE_SOUND((char*)CAT_TELEPORT_SOUND);
	g_iCatBeamSprite = PRECACHE_MODEL((char*)CAT_DEBUG_BEAM);
}

void CCat::Spawn()
{
	Precache();

	SET_MODEL(ENT(pev), STRING(pev->model));
	UTIL_SetSize(pev, Vector(-12, -12, 0), Vector(12, 12, 24));

	pev->solid = SOLID_SLIDEBOX;
	pev->movetype = MOVETYPE_STEP;
	m_bloodColor = DONT_BLEED;
	pev->health = 20;
	pev->view_ofs = Vector(0, 0, 16);
	m_flFieldOfView = 0.5f;
	m_MonsterState = MONSTERSTATE_NONE;

	m_flStartle = 0.0f;
	m_iPanicked = 0;
	m_vecStartleFrom = pev->origin;
	m_flNextYowl = 0.0f;
	m_flTeleportTime = 0.0f;
	m_flLastThink = gpGlobals->time;
	m_vecLastYowlOrigin = g_vecZero;
	m_flLastYowlTime = -100.0f;
	m_flNextTouchStartle = 0.0f;
	m_flNextPet = 0.0f;
	m_flNextDebugDraw = 0.0f;

	MonsterInit();

	// No cats are harmed in the making of this cascade.
	pev->takedamage = DAMAGE_NO;

	SetTouch(&CCat::CatTouch);
	SetUse(&CCat::CatUse);
}

int CCat::Classify()
{
	// Nobody fights the cats, and the cats fight nobody.
	return CLASS_NONE;
}

void CCat::SetYawSpeed()
{
	pev->yaw_speed = m_iPanicked ? 400 : 120;
}

// ---------------------------------------------------------------------------
// Senses
// ---------------------------------------------------------------------------

// Returns startle gained this think from AI sounds (footsteps, yowls,
// env_cat_disturbance, gunfire...). Reports the loudest source.
float CCat::HearDisturbances(float dt, Vector& vecLoudest)
{
	const int heardTypes = bits_SOUND_COMBAT | bits_SOUND_PLAYER | bits_SOUND_DANGER | bits_SOUND_WORLD;
	const float minDist = cat_min_dist.value > 1.0f ? cat_min_dist.value : 1.0f;
	const Vector ear = EarPosition();

	float total = 0.0f;
	float best = 0.0f;
	int guard = 0;

	int iSound = CSoundEnt::ActiveList();
	while (iSound != SOUNDLIST_EMPTY && guard++ < 256)
	{
		CSound* pSound = CSoundEnt::SoundPointerForIndex(iSound);
		if (!pSound)
			break;
		iSound = pSound->m_iNext;

		if (pSound->m_iVolume <= 0 || !(pSound->m_iType & heardTypes))
			continue;

		// Don't scare ourselves with our own yowl.
		if (gpGlobals->time - m_flLastYowlTime < 1.0f &&
			(pSound->m_vecOrigin - m_vecLastYowlOrigin).Length() < 8.0f)
			continue;

		const float dist = (pSound->m_vecOrigin - ear).Length();
		if (dist > pSound->m_iVolume * cat_hearing.value)
			continue;

		// Kleiner's Law of Feline Alarm
		const float d = dist < minDist ? minDist : dist;
		float intensity = pSound->m_iVolume / d;
		intensity *= intensity;

		const float gain = cat_sound_gain.value * intensity * dt;
		total += gain;
		if (gain > best)
		{
			best = gain;
			vecLoudest = pSound->m_vecOrigin;
		}
	}

	return CatClamp(total, 0.0f, cat_max_gain.value);
}

// Returns startle gained this think from the player being too close.
float CCat::SensePlayer(float dt, Vector& vecPlayer)
{
	CBaseEntity* pPlayer = UTIL_PlayerByIndex(1);
	if (!pPlayer || !pPlayer->IsAlive() || (pPlayer->pev->flags & FL_NOTARGET))
		return 0.0f;

	const float space = cat_personal_space.value;
	const float dist = (pPlayer->pev->origin - pev->origin).Length();
	if (space <= 0.0f || dist >= space)
		return 0.0f;

	vecPlayer = pPlayer->pev->origin;
	const float closeness = 1.0f - dist / space; // 0 at the edge, 1 nose to nose
	return cat_near_gain.value * closeness * closeness * dt;
}

void CCat::Startle(float amount, const Vector& vecFrom)
{
	if (amount <= 0.0f)
		return;

	m_flStartle = CatClamp(m_flStartle + amount, 0.0f, cat_max_startle.value);
	m_vecStartleFrom = vecFrom;
}

void CCat::Calm()
{
	m_flStartle = 0.0f;
	m_iPanicked = 0;
}

// ---------------------------------------------------------------------------
// Per-think update (runs every AI think, before schedule selection)
// ---------------------------------------------------------------------------
void CCat::PrescheduleThink()
{
	if (m_flTeleportTime > 0.0f && gpGlobals->time >= m_flTeleportTime)
	{
		TeleportAway();
		return;
	}

	float dt = gpGlobals->time - m_flLastThink;
	m_flLastThink = gpGlobals->time;
	if (dt <= 0.0f || dt > 0.5f)
		dt = 0.1f;

	if (m_MonsterState != MONSTERSTATE_SCRIPT)
	{
		Vector vecSound = pev->origin;
		Vector vecPlayer = pev->origin;
		// (not called 'near': windows.h #defines that away)
		const float heardGain = HearDisturbances(dt, vecSound);
		const float closeGain = SensePlayer(dt, vecPlayer);

		if (heardGain + closeGain > 0.0f)
			Startle(heardGain + closeGain, heardGain >= closeGain ? vecSound : vecPlayer);

		// Calm down over time. A panicking cat calms more slowly.
		const float calmRate = m_iPanicked ? cat_panic_calm_rate.value : cat_calm_rate.value;
		m_flStartle = CatClamp(m_flStartle - calmRate * dt, 0.0f, cat_max_startle.value);

		UpdatePanicState();
		ApplyPanicSpeed();
	}

	DrawStartleMeter();
}

void CCat::UpdatePanicState()
{
	if (!m_iPanicked)
	{
		if (m_flStartle >= cat_panic_threshold.value)
		{
			m_iPanicked = 1;
			Yowl();
			m_flNextYowl = gpGlobals->time + RANDOM_FLOAT(cat_yowl_min.value, cat_yowl_max.value);
			SetConditions(bits_COND_SPECIAL1); // break out of wandering right now
		}
		return;
	}

	if (m_flStartle <= cat_calm_threshold.value)
	{
		m_iPanicked = 0; // current flee finishes, then back to wandering
		return;
	}

	// Still panicking: keep yowling. This is what keeps the chain reaction going.
	if (gpGlobals->time >= m_flNextYowl)
	{
		Yowl();
		m_flNextYowl = gpGlobals->time + RANDOM_FLOAT(cat_yowl_min.value, cat_yowl_max.value);
	}
}

// Panicked cats play their movement animation faster, which makes them move
// faster (monster speed = sequence ground speed * framerate).
void CCat::ApplyPanicSpeed()
{
	if (m_Activity != ACT_RUN && m_Activity != ACT_WALK)
		return;

	float boost = 0.0f;
	if (m_iPanicked && cat_max_startle.value > 0.0f)
		boost = cat_panic_speedup.value * CatClamp(m_flStartle / cat_max_startle.value, 0.0f, 1.0f);

	pev->framerate = 1.0f + boost;
}

void CCat::Yowl()
{
	EMIT_SOUND_DYN(ENT(pev), CHAN_VOICE, RANDOM_SOUND_ARRAY(pCatYowlSounds), 1.0f, ATTN_NORM, 0, RANDOM_LONG(95, 112));

	// The AI-audible part: other cats hear this through the sound system.
	CSoundEnt::InsertSound(bits_SOUND_COMBAT, pev->origin, (int)cat_yowl_volume.value, cat_yowl_duration.value);

	m_vecLastYowlOrigin = pev->origin;
	m_flLastYowlTime = gpGlobals->time;
}

// ---------------------------------------------------------------------------
// Schedules and tasks
// ---------------------------------------------------------------------------
Schedule_t* CCat::GetSchedule()
{
	if (m_MonsterState == MONSTERSTATE_SCRIPT || m_MonsterState == MONSTERSTATE_DEAD || m_MonsterState == MONSTERSTATE_PRONE)
		return CBaseMonster::GetSchedule();

	ClearConditions(bits_COND_SPECIAL1);

	if (m_iPanicked)
		return slCatFlee;

	return slCatWander;
}

Schedule_t* CCat::GetScheduleOfType(int Type)
{
	if (Type == SCHED_FAIL)
		return slCatFail;

	return CBaseMonster::GetScheduleOfType(Type);
}

void CCat::StartTask(Task_t* pTask)
{
	switch (pTask->iTask)
	{
	case TASK_CAT_FIND_WANDER_ROUTE:
		if (FindWanderRoute())
			TaskComplete();
		else
			TaskFail();
		break;

	case TASK_CAT_FIND_FLEE_ROUTE:
		if (FindFleeRoute())
			TaskComplete();
		else
			TaskFail();
		break;

	default:
		CBaseMonster::StartTask(pTask);
		break;
	}
}

// Head off along 'yaw' for up to 'range' units, stopping short of any wall.
// Stopping just short of walls is what makes cats collect around the edges.
bool CCat::TryRouteToward(float yaw, float range, Activity act, float waitTime)
{
	const float rad = yaw * (CAT_PI / 180.0f);
	const Vector dir(cosf(rad), sinf(rad), 0.0f);
	const Vector start = pev->origin + Vector(0, 0, 12);

	TraceResult tr;
	UTIL_TraceLine(start, start + dir * range, ignore_monsters, ENT(pev), &tr);

	const float dist = range * tr.flFraction - 20.0f;
	if (dist < 40.0f)
		return false;

	return MoveToLocation(act, waitTime, pev->origin + dir * dist);
}

bool CCat::FindWanderRoute()
{
	// Prefer to drift away from the player if they're nearby.
	bool haveAway = false;
	float awayYaw = 0.0f;

	CBaseEntity* pPlayer = UTIL_PlayerByIndex(1);
	if (pPlayer && !(pPlayer->pev->flags & FL_NOTARGET))
	{
		Vector away = pev->origin - pPlayer->pev->origin;
		away.z = 0;
		if (away.Length() > 1.0f && away.Length() < 512.0f)
		{
			haveAway = true;
			awayYaw = UTIL_VecToYaw(away);
		}
	}

	for (int i = 0; i < 8; i++)
	{
		const float yaw = haveAway && i < 6
			? awayYaw + RANDOM_FLOAT(-100.0f, 100.0f)
			: RANDOM_FLOAT(0.0f, 360.0f);
		const float range = RANDOM_FLOAT(cat_wander_min.value, cat_wander_max.value);

		if (TryRouteToward(yaw, range, ACT_WALK, 2.0f))
			return true;
	}
	return false;
}

bool CCat::FindFleeRoute()
{
	Vector away = pev->origin - m_vecStartleFrom;
	away.z = 0;
	const float baseYaw = away.Length() > 1.0f ? UTIL_VecToYaw(away) : RANDOM_FLOAT(0.0f, 360.0f);

	// The more frightened, the further it runs.
	const float fear = cat_max_startle.value > 0.0f ? CatClamp(m_flStartle / cat_max_startle.value, 0.0f, 1.0f) : 1.0f;
	const float range = cat_flee_min.value + (cat_flee_max.value - cat_flee_min.value) * fear;

	for (int i = 0; i < 10; i++)
	{
		const float spread = 40.0f + i * 15.0f; // widen the search each attempt
		const float yaw = baseYaw + RANDOM_FLOAT(-spread, spread);
		if (TryRouteToward(yaw, range, ACT_RUN, 1.0f))
			return true;
	}
	return false;
}

// ---------------------------------------------------------------------------
// Interaction
// ---------------------------------------------------------------------------
void CCat::CatTouch(CBaseEntity* pOther)
{
	if (!pOther || !pOther->IsPlayer() || gpGlobals->time < m_flNextTouchStartle)
		return;

	m_flNextTouchStartle = gpGlobals->time + 0.5f;
	Startle(cat_touch_startle.value, pOther->pev->origin);
}

// +use on a cat: pet it. A relaxed cat purrs and calms down.
// A nervous cat does not want to be petted, thank you.
void CCat::CatUse(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value)
{
	if (!pActivator || !pActivator->IsPlayer() || gpGlobals->time < m_flNextPet)
		return;

	m_flNextPet = gpGlobals->time + 1.0f;

	if (m_iPanicked || m_flStartle > cat_pet_tolerance.value)
	{
		Startle(cat_touch_startle.value, pActivator->pev->origin);
		return;
	}

	m_flStartle = CatClamp(m_flStartle - cat_pet_calm.value, 0.0f, cat_max_startle.value);
	EMIT_SOUND(ENT(pev), CHAN_VOICE, RANDOM_SOUND_ARRAY(pCatPurrSounds), 0.8f, ATTN_NORM);
}

// ---------------------------------------------------------------------------
// Exit, stage left
// ---------------------------------------------------------------------------
void CCat::TeleportAway()
{
	MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, pev->origin);
	WRITE_BYTE(TE_TELEPORT);
	WRITE_COORD(pev->origin.x);
	WRITE_COORD(pev->origin.y);
	WRITE_COORD(pev->origin.z + 12);
	MESSAGE_END();

	// Ambient (positional) so it keeps playing after the cat is gone.
	UTIL_EmitAmbientSound(ENT(pev), pev->origin, CAT_TELEPORT_SOUND, 0.7f, ATTN_NORM, 0, PITCH_NORM);
	UTIL_Remove(this);
}

// ---------------------------------------------------------------------------
// Debug: cat_debug 2 draws a startle meter above each cat
// (green = relaxed, red = panicking).
// ---------------------------------------------------------------------------
void CCat::DrawStartleMeter()
{
	if (cat_debug.value < 2.0f || !g_iCatBeamSprite || gpGlobals->time < m_flNextDebugDraw)
		return;

	m_flNextDebugDraw = gpGlobals->time + 0.2f;

	const float frac = cat_max_startle.value > 0.0f ? CatClamp(m_flStartle / cat_max_startle.value, 0.0f, 1.0f) : 0.0f;
	const Vector base = pev->origin + Vector(0, 0, 30);
	const Vector top = base + Vector(0, 0, 4 + 60 * frac);
	const int r = m_iPanicked ? 255 : (int)(255 * frac);
	const int g = m_iPanicked ? 0 : (int)(255 * (1.0f - frac));

	MESSAGE_BEGIN(MSG_BROADCAST, SVC_TEMPENTITY);
	WRITE_BYTE(TE_BEAMPOINTS);
	WRITE_COORD(base.x);
	WRITE_COORD(base.y);
	WRITE_COORD(base.z);
	WRITE_COORD(top.x);
	WRITE_COORD(top.y);
	WRITE_COORD(top.z);
	WRITE_SHORT(g_iCatBeamSprite);
	WRITE_BYTE(0);                     // start frame
	WRITE_BYTE(0);                     // frame rate
	WRITE_BYTE(2);                     // life, 0.1s units
	WRITE_BYTE(m_iPanicked ? 30 : 15); // width
	WRITE_BYTE(0);                     // noise
	WRITE_BYTE(r);
	WRITE_BYTE(g);
	WRITE_BYTE(0);
	WRITE_BYTE(200); // brightness
	WRITE_BYTE(0);   // scroll speed
	MESSAGE_END();
}
