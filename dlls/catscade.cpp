/***
 *  Resonance Catscade - cascade entities, tuning cvars and console commands
 *
 *  catscade_spawner     releases cats into the chamber (replaces the sample cart)
 *  catscade_controller  watches for criticality and fires the original cascade
 *  env_cat_disturbance  a loud noise the cats can hear; trigger it from map events
 ***/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "monsters.h"
#include "schedule.h"
#include "soundent.h"
#include "catscade.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

// ---------------------------------------------------------------------------
// Tuning cvars
// ---------------------------------------------------------------------------
cvar_t cat_debug = {"cat_debug", "0"};                     // 1 = criticality HUD, 2 = + startle meters
cvar_t cat_hearing = {"cat_hearing", "1.0"};               // multiplier on how far sounds carry
cvar_t cat_sound_gain = {"cat_sound_gain", "0.15"};        // startle/sec per unit of (V/d)^2
cvar_t cat_max_gain = {"cat_max_gain", "0.35"};            // max startle from sounds per think
cvar_t cat_min_dist = {"cat_min_dist", "32"};              // distance floor for the inverse square
cvar_t cat_near_gain = {"cat_near_gain", "1.2"};           // startle/sec with the player nose to nose
cvar_t cat_personal_space = {"cat_personal_space", "160"}; // player closer than this is unsettling
cvar_t cat_touch_startle = {"cat_touch_startle", "0.8"};   // bumped into, or petted when nervous
cvar_t cat_panic_threshold = {"cat_panic_threshold", "1.0"};
cvar_t cat_calm_threshold = {"cat_calm_threshold", "0.4"}; // panic ends below this
cvar_t cat_calm_rate = {"cat_calm_rate", "0.10"};          // startle lost per second
cvar_t cat_panic_calm_rate = {"cat_panic_calm_rate", "0.05"};
cvar_t cat_max_startle = {"cat_max_startle", "2.0"};
cvar_t cat_yowl_volume = {"cat_yowl_volume", "384"};       // AI loudness of a yowl
cvar_t cat_yowl_duration = {"cat_yowl_duration", "0.5"};
cvar_t cat_yowl_min = {"cat_yowl_min", "1.2"};             // seconds between yowls while panicking
cvar_t cat_yowl_max = {"cat_yowl_max", "3.0"};
cvar_t cat_panic_speedup = {"cat_panic_speedup", "0.75"};  // up to +75% speed at max fright
cvar_t cat_flee_min = {"cat_flee_min", "192"};
cvar_t cat_flee_max = {"cat_flee_max", "512"};
cvar_t cat_wander_min = {"cat_wander_min", "96"};
cvar_t cat_wander_max = {"cat_wander_max", "512"};
cvar_t cat_pet_calm = {"cat_pet_calm", "0.3"};
cvar_t cat_pet_tolerance = {"cat_pet_tolerance", "0.3"};   // won't be petted above this startle

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
CCat* Catscade_NextCat(CCat* pPrevious)
{
	CBaseEntity* pEnt = pPrevious;
	while ((pEnt = UTIL_FindEntityByClassname(pEnt, "monster_cat")) != nullptr)
	{
		if (!(pEnt->pev->flags & FL_KILLME))
			return static_cast<CCat*>(pEnt);
	}
	return nullptr;
}

int Catscade_CountCats(int* pPanicked, float* pMeanStartle)
{
	int total = 0;
	int panicked = 0;
	float sum = 0.0f;

	for (CCat* pCat = Catscade_NextCat(nullptr); pCat; pCat = Catscade_NextCat(pCat))
	{
		total++;
		if (pCat->IsPanicked())
			panicked++;
		sum += pCat->StartleLevel();
	}

	if (pPanicked)
		*pPanicked = panicked;
	if (pMeanStartle)
		*pMeanStartle = total ? sum / total : 0.0f;
	return total;
}

bool Catscade_SpawnCat(const Vector& spot, float yaw, string_t model, int skin)
{
	// Lift the test point so a spot on the floor doesn't start solid.
	const Vector test = spot + Vector(0, 0, 20);

	TraceResult tr;
	UTIL_TraceHull(test, test + Vector(0, 0, 1), dont_ignore_monsters, head_hull, nullptr, &tr);
	if (tr.fStartSolid || tr.fAllSolid)
		return false;

	edict_t* pent = CREATE_NAMED_ENTITY(MAKE_STRING("monster_cat"));
	if (FNullEnt(pent))
		return false;

	entvars_t* pevCat = VARS(pent);
	pevCat->origin = test; // drops to the floor when the monster starts
	pevCat->angles = Vector(0, yaw, 0);
	pevCat->model = model; // 0 = default model
	pevCat->skin = skin;

	DispatchSpawn(pent);
	return true;
}

// ---------------------------------------------------------------------------
// Console commands (need sv_cheats 1 in spirit, not enforced)
// ---------------------------------------------------------------------------

// cat_spawn [n]  - release n cats in front of you (default 1, max 32)
static void Cmd_CatSpawn()
{
	CBaseEntity* pPlayer = UTIL_PlayerByIndex(1);
	if (!pPlayer)
		return;

	int count = CMD_ARGC() > 1 ? atoi(CMD_ARGV(1)) : 1;
	if (count < 1)
		count = 1;
	if (count > 32)
		count = 32;

	UTIL_MakeVectors(Vector(0, pPlayer->pev->v_angle.y, 0));
	const Vector forward = gpGlobals->v_forward;
	const Vector right = gpGlobals->v_right;

	int spawned = 0;
	for (int i = 0; i < count * 4 && spawned < count; i++)
	{
		const float fwd = 96.0f + 40.0f * (i / 5);
		const float side = (i % 5 - 2) * 40.0f;
		const Vector spot = pPlayer->pev->origin + forward * fwd + right * side;

		// Only where the player could see it (not through walls).
		TraceResult tr;
		UTIL_TraceLine(pPlayer->pev->origin, spot, ignore_monsters, pPlayer->edict(), &tr);
		if (tr.flFraction < 1.0f)
			continue;

		if (Catscade_SpawnCat(spot - Vector(0, 0, 20), RANDOM_FLOAT(0.0f, 360.0f), 0, 0))
			spawned++;
	}

	ALERT(at_console, "cat_spawn: released %d cat(s)\n", spawned);
}

// cat_startle [amount]  - frighten every cat
static void Cmd_CatStartle()
{
	CBaseEntity* pPlayer = UTIL_PlayerByIndex(1);
	const float amount = CMD_ARGC() > 1 ? (float)atof(CMD_ARGV(1)) : cat_panic_threshold.value + 0.2f;

	for (CCat* pCat = Catscade_NextCat(nullptr); pCat; pCat = Catscade_NextCat(pCat))
		pCat->Startle(amount, pPlayer ? pPlayer->pev->origin : pCat->pev->origin);
}

// cat_calm  - everyone take a deep breath
static void Cmd_CatCalm()
{
	for (CCat* pCat = Catscade_NextCat(nullptr); pCat; pCat = Catscade_NextCat(pCat))
		pCat->Calm();
}

// cat_vanish  - teleport every cat away
static void Cmd_CatVanish()
{
	for (CCat* pCat = Catscade_NextCat(nullptr); pCat; pCat = Catscade_NextCat(pCat))
		pCat->ScheduleTeleport(gpGlobals->time + RANDOM_FLOAT(0.0f, 1.0f));
}

// cat_status  - print counts to the console
static void Cmd_CatStatus()
{
	int panicked = 0;
	float mean = 0.0f;
	const int total = Catscade_CountCats(&panicked, &mean);
	ALERT(at_console, "cats: %d  panicked: %d  mean startle: %.2f\n", total, panicked, mean);
}

void Catscade_RegisterCvars()
{
	CVAR_REGISTER(&cat_debug);
	CVAR_REGISTER(&cat_hearing);
	CVAR_REGISTER(&cat_sound_gain);
	CVAR_REGISTER(&cat_max_gain);
	CVAR_REGISTER(&cat_min_dist);
	CVAR_REGISTER(&cat_near_gain);
	CVAR_REGISTER(&cat_personal_space);
	CVAR_REGISTER(&cat_touch_startle);
	CVAR_REGISTER(&cat_panic_threshold);
	CVAR_REGISTER(&cat_calm_threshold);
	CVAR_REGISTER(&cat_calm_rate);
	CVAR_REGISTER(&cat_panic_calm_rate);
	CVAR_REGISTER(&cat_max_startle);
	CVAR_REGISTER(&cat_yowl_volume);
	CVAR_REGISTER(&cat_yowl_duration);
	CVAR_REGISTER(&cat_yowl_min);
	CVAR_REGISTER(&cat_yowl_max);
	CVAR_REGISTER(&cat_panic_speedup);
	CVAR_REGISTER(&cat_flee_min);
	CVAR_REGISTER(&cat_flee_max);
	CVAR_REGISTER(&cat_wander_min);
	CVAR_REGISTER(&cat_wander_max);
	CVAR_REGISTER(&cat_pet_calm);
	CVAR_REGISTER(&cat_pet_tolerance);

	g_engfuncs.pfnAddServerCommand("cat_spawn", Cmd_CatSpawn);
	g_engfuncs.pfnAddServerCommand("cat_startle", Cmd_CatStartle);
	g_engfuncs.pfnAddServerCommand("cat_calm", Cmd_CatCalm);
	g_engfuncs.pfnAddServerCommand("cat_vanish", Cmd_CatVanish);
	g_engfuncs.pfnAddServerCommand("cat_status", Cmd_CatStatus);
}

// ===========================================================================
// catscade_spawner
//
// Trigger it to start releasing cats: an initial burst, then one at a time,
// getting quicker, until maxcats have been released. USE_OFF stops it.
// ===========================================================================
#define SF_CATSPAWNER_START_ON 1

class CCatSpawner : public CPointEntity
{
public:
	bool KeyValue(KeyValueData* pkvd) override;
	void Spawn() override;
	void Precache() override;
	void Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value) override;
	void EXPORT ReleaseThink();

	bool Save(CSave& save) override;
	bool Restore(CRestore& restore) override;
	static TYPEDESCRIPTION m_SaveData[];

private:
	bool ReleaseOne();

	int m_iInitial = 3;           // cats in the first burst
	int m_iMaxCats = 24;          // total cats this spawner will release
	float m_flInterval = 6.0f;    // seconds between releases at the start
	float m_flAccel = 0.95f;      // interval multiplier per release (< 1 speeds up)
	float m_flMinInterval = 1.5f; // fastest release rate
	float m_flRadius = 48.0f;     // scatter radius around the spawner
	int m_iSkins = 1;             // pick a random skin from 0..skins-1
	string_t m_iszCatModel = 0;   // blank = monster_cat default

	int m_iActive = 0;
	int m_iBurstPending = 0;
	int m_iReleased = 0;
	float m_flCurrentInterval = 6.0f;
};

LINK_ENTITY_TO_CLASS(catscade_spawner, CCatSpawner);

TYPEDESCRIPTION CCatSpawner::m_SaveData[] =
{
	DEFINE_FIELD(CCatSpawner, m_iInitial, FIELD_INTEGER),
	DEFINE_FIELD(CCatSpawner, m_iMaxCats, FIELD_INTEGER),
	DEFINE_FIELD(CCatSpawner, m_flInterval, FIELD_FLOAT),
	DEFINE_FIELD(CCatSpawner, m_flAccel, FIELD_FLOAT),
	DEFINE_FIELD(CCatSpawner, m_flMinInterval, FIELD_FLOAT),
	DEFINE_FIELD(CCatSpawner, m_flRadius, FIELD_FLOAT),
	DEFINE_FIELD(CCatSpawner, m_iSkins, FIELD_INTEGER),
	DEFINE_FIELD(CCatSpawner, m_iszCatModel, FIELD_STRING),
	DEFINE_FIELD(CCatSpawner, m_iActive, FIELD_INTEGER),
	DEFINE_FIELD(CCatSpawner, m_iBurstPending, FIELD_INTEGER),
	DEFINE_FIELD(CCatSpawner, m_iReleased, FIELD_INTEGER),
	DEFINE_FIELD(CCatSpawner, m_flCurrentInterval, FIELD_FLOAT),
};

IMPLEMENT_SAVERESTORE(CCatSpawner, CPointEntity);

bool CCatSpawner::KeyValue(KeyValueData* pkvd)
{
	if (FStrEq(pkvd->szKeyName, "initial"))
		m_iInitial = atoi(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "maxcats"))
		m_iMaxCats = atoi(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "interval"))
		m_flInterval = (float)atof(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "accel"))
		m_flAccel = (float)atof(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "mininterval"))
		m_flMinInterval = (float)atof(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "radius"))
		m_flRadius = (float)atof(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "skins"))
		m_iSkins = atoi(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "catmodel"))
		m_iszCatModel = ALLOC_STRING(pkvd->szValue);
	else
		return CPointEntity::KeyValue(pkvd);

	return true;
}

void CCatSpawner::Precache()
{
	// The default cat assets are precached by the world (see README),
	// so only a custom model needs precaching here.
	if (!FStringNull(m_iszCatModel))
		PRECACHE_MODEL((char*)STRING(m_iszCatModel));
}

void CCatSpawner::Spawn()
{
	CPointEntity::Spawn();
	Precache();

	if (m_iInitial < 0)
		m_iInitial = 0;
	if (m_iMaxCats < 1)
		m_iMaxCats = 1;
	if (m_flInterval < 0.1f)
		m_flInterval = 0.1f;
	if (m_flMinInterval < 0.1f)
		m_flMinInterval = 0.1f;
	if (m_flAccel <= 0.0f)
		m_flAccel = 1.0f;
	if (m_iSkins < 1)
		m_iSkins = 1;

	m_flCurrentInterval = m_flInterval;
	SetThink(&CCatSpawner::ReleaseThink);

	if (pev->spawnflags & SF_CATSPAWNER_START_ON)
	{
		m_iActive = 1;
		m_iBurstPending = 1;
		pev->nextthink = gpGlobals->time + 1.0f;
	}
}

void CCatSpawner::Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value)
{
	if (useType == USE_OFF)
	{
		m_iActive = 0;
		pev->nextthink = 0;
		return;
	}

	// Anything else switches it on. Re-triggering while running does nothing,
	// so a map event that fires twice won't accidentally stop the cats.
	if (m_iActive || m_iReleased >= m_iMaxCats)
		return;

	m_iActive = 1;
	m_iBurstPending = 1;
	pev->nextthink = gpGlobals->time + 0.1f;
}

bool CCatSpawner::ReleaseOne()
{
	const int skin = m_iSkins > 1 ? RANDOM_LONG(0, m_iSkins - 1) : 0;

	for (int i = 0; i < 8; i++)
	{
		const float a = RANDOM_FLOAT(0.0f, 2.0f * 3.14159265f);
		const float r = RANDOM_FLOAT(0.0f, m_flRadius);
		const Vector spot = pev->origin + Vector(cosf(a) * r, sinf(a) * r, 0.0f);

		if (Catscade_SpawnCat(spot, RANDOM_FLOAT(0.0f, 360.0f), m_iszCatModel, skin))
			return true;
	}
	return false; // crowded; try again next time
}

void CCatSpawner::ReleaseThink()
{
	if (!m_iActive)
		return;

	const int burst = m_iBurstPending ? m_iInitial : 1;
	m_iBurstPending = 0;

	for (int i = 0; i < burst; i++)
	{
		if (m_iReleased >= m_iMaxCats || Catscade_CountCats(nullptr, nullptr) >= m_iMaxCats)
			break;
		if (ReleaseOne())
			m_iReleased++;
	}

	if (m_iReleased >= m_iMaxCats)
	{
		m_iActive = 0;
		return;
	}

	m_flCurrentInterval *= m_flAccel;
	if (m_flCurrentInterval < m_flMinInterval)
		m_flCurrentInterval = m_flMinInterval;

	pev->nextthink = gpGlobals->time + m_flCurrentInterval * RANDOM_FLOAT(0.75f, 1.25f);
}

// ===========================================================================
// catscade_controller
//
// Counts panicking cats. When at least 'critical' are panicking at once for
// 'sustain' seconds, the cascade goes critical: every cat loses it, 'target'
// fires (point it at whatever the original cascade trigger fired), and after
// 'vanishdelay' seconds the cats teleport away.
// 'warntarget' fires once when 'warn' cats are panicking: use it for an
// alarm, or for Kleiner getting nervous.
// ===========================================================================
#define SF_CATCONTROLLER_START_OFF 1

enum
{
	CATSCADE_SUBCRITICAL = 0,
	CATSCADE_WARNED,
	CATSCADE_CRITICAL,
};

class CCatscadeController : public CPointEntity
{
public:
	bool KeyValue(KeyValueData* pkvd) override;
	void Spawn() override;
	void Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value) override;
	void EXPORT MonitorThink();

	bool Save(CSave& save) override;
	bool Restore(CRestore& restore) override;
	static TYPEDESCRIPTION m_SaveData[];

private:
	void GoCritical();
	void Report(int total, int panicked, float mean);

	int m_iCritical = 8;
	float m_flSustain = 2.0f;
	int m_iWarn = 4;
	string_t m_iszWarnTarget = 0;
	float m_flVanishDelay = 4.0f;

	int m_iActive = 1;
	int m_iState = CATSCADE_SUBCRITICAL;
	float m_flCriticalSince = 0.0f;
	float m_flNextReport = 0.0f;
};

LINK_ENTITY_TO_CLASS(catscade_controller, CCatscadeController);

TYPEDESCRIPTION CCatscadeController::m_SaveData[] =
{
	DEFINE_FIELD(CCatscadeController, m_iCritical, FIELD_INTEGER),
	DEFINE_FIELD(CCatscadeController, m_flSustain, FIELD_FLOAT),
	DEFINE_FIELD(CCatscadeController, m_iWarn, FIELD_INTEGER),
	DEFINE_FIELD(CCatscadeController, m_iszWarnTarget, FIELD_STRING),
	DEFINE_FIELD(CCatscadeController, m_flVanishDelay, FIELD_FLOAT),
	DEFINE_FIELD(CCatscadeController, m_iActive, FIELD_INTEGER),
	DEFINE_FIELD(CCatscadeController, m_iState, FIELD_INTEGER),
	DEFINE_FIELD(CCatscadeController, m_flCriticalSince, FIELD_TIME),
};

IMPLEMENT_SAVERESTORE(CCatscadeController, CPointEntity);

bool CCatscadeController::KeyValue(KeyValueData* pkvd)
{
	if (FStrEq(pkvd->szKeyName, "critical"))
		m_iCritical = atoi(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "sustain"))
		m_flSustain = (float)atof(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "warn"))
		m_iWarn = atoi(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "warntarget"))
		m_iszWarnTarget = ALLOC_STRING(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "vanishdelay"))
		m_flVanishDelay = (float)atof(pkvd->szValue);
	else
		return CPointEntity::KeyValue(pkvd);

	return true;
}

void CCatscadeController::Spawn()
{
	CPointEntity::Spawn();

	if (m_iCritical < 1)
		m_iCritical = 1;
	if (m_flSustain < 0.0f)
		m_flSustain = 0.0f;

	m_iActive = (pev->spawnflags & SF_CATCONTROLLER_START_OFF) ? 0 : 1;
	SetThink(&CCatscadeController::MonitorThink);
	pev->nextthink = gpGlobals->time + 0.5f;
}

void CCatscadeController::Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value)
{
	// USE_OFF disarms; anything else arms.
	m_iActive = (useType == USE_OFF) ? 0 : 1;
}

void CCatscadeController::MonitorThink()
{
	pev->nextthink = gpGlobals->time + 0.2f;

	int panicked = 0;
	float mean = 0.0f;
	const int total = Catscade_CountCats(&panicked, &mean);

	if (cat_debug.value >= 1.0f)
		Report(total, panicked, mean);

	if (!m_iActive || m_iState == CATSCADE_CRITICAL)
		return;

	if (m_iState == CATSCADE_SUBCRITICAL && m_iWarn > 0 && panicked >= m_iWarn)
	{
		m_iState = CATSCADE_WARNED;
		if (!FStringNull(m_iszWarnTarget))
			FireTargets(STRING(m_iszWarnTarget), this, this, USE_TOGGLE, 0);
	}

	if (panicked >= m_iCritical)
	{
		if (m_flCriticalSince <= 0.0f)
			m_flCriticalSince = gpGlobals->time;
		else if (gpGlobals->time - m_flCriticalSince >= m_flSustain)
			GoCritical();
	}
	else
	{
		m_flCriticalSince = 0.0f;
	}
}

void CCatscadeController::GoCritical()
{
	m_iState = CATSCADE_CRITICAL;
	ALERT(at_console, "*** RESONANCE CATSCADE ***\n");

	// Full-blown catscade: every cat loses it, fleeing outward from here.
	for (CCat* pCat = Catscade_NextCat(nullptr); pCat; pCat = Catscade_NextCat(pCat))
	{
		pCat->Startle(cat_max_startle.value, pev->origin);
		if (m_flVanishDelay > 0.0f)
			pCat->ScheduleTeleport(gpGlobals->time + m_flVanishDelay + RANDOM_FLOAT(0.0f, 1.5f));
	}

	// Fire the original cascade sequence. Use the player as activator in case
	// anything downstream cares who started it.
	CBaseEntity* pActivator = UTIL_PlayerByIndex(1);
	SUB_UseTargets(pActivator ? pActivator : this, USE_TOGGLE, 0);
}

void CCatscadeController::Report(int total, int panicked, float mean)
{
	if (gpGlobals->time < m_flNextReport)
		return;
	m_flNextReport = gpGlobals->time + 0.5f;

	const char* state = "subcritical";
	if (!m_iActive)
		state = "disarmed";
	else if (m_iState == CATSCADE_CRITICAL)
		state = "*** CRITICAL ***";
	else if (m_flCriticalSince > 0.0f)
		state = "CRITICAL MASS - holding";
	else if (m_iState == CATSCADE_WARNED)
		state = "WARNING";

	char buf[160];
	snprintf(buf, sizeof(buf), "CATSCADE MONITOR\ncats %d  panicked %d/%d\nmean startle %.2f\n%s",
		total, panicked, m_iCritical, mean, state);
	UTIL_ClientPrintAll(HUD_PRINTCENTER, buf);
}

// ===========================================================================
// env_cat_disturbance
//
// A noise the cats can hear, for map events that should spook them
// (alarms, machinery spinning up, the scientists shouting...).
// ===========================================================================
class CCatDisturbance : public CPointEntity
{
public:
	bool KeyValue(KeyValueData* pkvd) override;
	void Spawn() override;
	void Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value) override;

	bool Save(CSave& save) override;
	bool Restore(CRestore& restore) override;
	static TYPEDESCRIPTION m_SaveData[];

private:
	int m_iVolume = 512;
	float m_flDuration = 0.3f;
};

LINK_ENTITY_TO_CLASS(env_cat_disturbance, CCatDisturbance);

TYPEDESCRIPTION CCatDisturbance::m_SaveData[] =
{
	DEFINE_FIELD(CCatDisturbance, m_iVolume, FIELD_INTEGER),
	DEFINE_FIELD(CCatDisturbance, m_flDuration, FIELD_FLOAT),
};

IMPLEMENT_SAVERESTORE(CCatDisturbance, CPointEntity);

bool CCatDisturbance::KeyValue(KeyValueData* pkvd)
{
	if (FStrEq(pkvd->szKeyName, "volume"))
		m_iVolume = atoi(pkvd->szValue);
	else if (FStrEq(pkvd->szKeyName, "duration"))
		m_flDuration = (float)atof(pkvd->szValue);
	else
		return CPointEntity::KeyValue(pkvd);

	return true;
}

void CCatDisturbance::Spawn()
{
	CPointEntity::Spawn();
	if (m_iVolume < 1)
		m_iVolume = 1;
	if (m_flDuration < 0.1f)
		m_flDuration = 0.1f;
}

void CCatDisturbance::Use(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value)
{
	CSoundEnt::InsertSound(bits_SOUND_COMBAT, pev->origin, m_iVolume, m_flDuration);
}
