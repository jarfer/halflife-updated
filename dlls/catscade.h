/***
 *  Resonance Catscade - shared declarations
 *
 *  Include after the usual SDK headers:
 *      extdll.h, util.h, cbase.h, monsters.h, schedule.h
 ***/

#pragma once

// ---------------------------------------------------------------------------
// Tuning cvars. Change them live from the console while testing.
// Defaults and descriptions live in catscade.cpp and the README.
// ---------------------------------------------------------------------------
extern cvar_t cat_debug;
extern cvar_t cat_hearing;
extern cvar_t cat_sound_gain;
extern cvar_t cat_max_gain;
extern cvar_t cat_min_dist;
extern cvar_t cat_near_gain;
extern cvar_t cat_personal_space;
extern cvar_t cat_touch_startle;
extern cvar_t cat_panic_threshold;
extern cvar_t cat_calm_threshold;
extern cvar_t cat_calm_rate;
extern cvar_t cat_panic_calm_rate;
extern cvar_t cat_max_startle;
extern cvar_t cat_yowl_volume;
extern cvar_t cat_yowl_duration;
extern cvar_t cat_yowl_min;
extern cvar_t cat_yowl_max;
extern cvar_t cat_panic_speedup;
extern cvar_t cat_flee_min;
extern cvar_t cat_flee_max;
extern cvar_t cat_wander_min;
extern cvar_t cat_wander_max;
extern cvar_t cat_pet_calm;
extern cvar_t cat_pet_tolerance;

// Call once from GameDLLInit() in game.cpp
void Catscade_RegisterCvars();

class CCat;

// Spawns a monster_cat near 'spot' if there is room. model may be 0 for the default.
bool Catscade_SpawnCat(const Vector& spot, float yaw, string_t model, int skin);

// Iterate live cats:  for (CCat* c = Catscade_NextCat(nullptr); c; c = Catscade_NextCat(c))
CCat* Catscade_NextCat(CCat* pPrevious);

// Counts live cats. Optionally reports how many are panicking and the mean startle level.
int Catscade_CountCats(int* pPanicked, float* pMeanStartle);

// ---------------------------------------------------------------------------
// monster_cat
// ---------------------------------------------------------------------------
class CCat : public CBaseMonster
{
public:
	void Spawn() override;
	void Precache() override;
	int Classify() override;
	void SetYawSpeed() override;
	int ObjectCaps() override { return CBaseMonster::ObjectCaps() | FCAP_IMPULSE_USE; }

	Schedule_t* GetSchedule() override;
	Schedule_t* GetScheduleOfType(int Type) override;
	void StartTask(Task_t* pTask) override;
	void PrescheduleThink() override;

	bool Save(CSave& save) override;
	bool Restore(CRestore& restore) override;
	static TYPEDESCRIPTION m_SaveData[];

	void EXPORT CatTouch(CBaseEntity* pOther);
	void EXPORT CatUse(CBaseEntity* pActivator, CBaseEntity* pCaller, USE_TYPE useType, float value);

	// --- API used by the controller, console commands and other entities ---
	void Startle(float amount, const Vector& vecFrom);
	void Calm();
	void ScheduleTeleport(float flTime) { m_flTeleportTime = flTime; }
	void TeleportAway();
	bool IsPanicked() const { return m_iPanicked != 0; }
	float StartleLevel() const { return m_flStartle; }

	CUSTOM_SCHEDULES;

private:
	float HearDisturbances(float dt, Vector& vecLoudest);
	float SensePlayer(float dt, Vector& vecPlayer);
	void UpdatePanicState();
	void ApplyPanicSpeed();
	void Yowl();
	void DrawStartleMeter();

	bool TryRouteToward(float yaw, float range, Activity act, float waitTime);
	bool FindWanderRoute();
	bool FindFleeRoute();

	// saved
	float m_flStartle;        // 0 = relaxed, >= cat_panic_threshold = panicking
	int m_iPanicked;          // int rather than bool for save/restore portability
	Vector m_vecStartleFrom;  // where the last big fright came from
	float m_flNextYowl;
	float m_flTeleportTime;   // 0 = not scheduled

	// transient
	float m_flLastThink;
	Vector m_vecLastYowlOrigin;
	float m_flLastYowlTime;
	float m_flNextTouchStartle;
	float m_flNextPet;
	float m_flNextDebugDraw;
};
