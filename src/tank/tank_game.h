#ifndef TANK_GAME_H
#define TANK_GAME_H
#include "math3d.h"

#define TANK_SHOTS 8
#define TANK_ENEMIES 2
#define TANK_CACHE_WALLS 4
#define TANK_SCENERY_WALLS 4
/* The cache enclosure is always present; each level may add four ordinary
 * scenery walls without letting the optional Super Cache appear unguarded. */
#define TANK_BUILDINGS (TANK_CACHE_WALLS+TANK_SCENERY_WALLS)
#define TANK_PICKUPS 3
#define TANK_OBJECTIVES 3
#define TANK_WALLS TANK_BUILDINGS
#define TANK_LEVELS 10
#define TANK_KILLS_PER_LEVEL 3
#define TANK_SIMULATION_MILLISECONDS 20
#define TANK_EXPLOSION_MILLISECONDS 6000
#define TANK_WALL_EXPLOSION_MILLISECONDS 2600
#define TANK_UP 1
#define TANK_DOWN 2
#define TANK_LEFT 4
#define TANK_RIGHT 8
#define TANK_FIRE 16
#define TANK_SOUND_SHOT 1
#define TANK_SOUND_HIT 2
#define TANK_SOUND_EXPLODE 4
#define TANK_SOUND_PICKUP_SPAWN 8
#define TANK_SOUND_PICKUP_COLLECT 16
#define TANK_SOUND_FUTURE_SHOT 32
#define TANK_MISSION_HUNT 0
#define TANK_MISSION_BREACH 1
#define TANK_MISSION_RESCUE 2
#define TANK_MISSION_JAMMER 3
#define TANK_MISSION_EXTRACT 4
#define TANK_MISSION_SUPPLY 5
#define TANK_MISSION_FORTRESS 6
#define TANK_MISSION_RELAY 7
#define TANK_MISSION_COMPLETE 8
#define TANK_OBJECTIVE_BEACON 1
#define TANK_OBJECTIVE_SUPPLY 2
#define TANK_OBJECTIVE_JAMMER 3
#define TANK_OBJECTIVE_EXIT 4
#define TANK_OBJECTIVE_RELAY 5
#define TANK_OBJECTIVE_CORE 6
#define TANK_OBJECTIVE_SUPER 7
#define TANK_ENEMY_CLASSIC 1
#define TANK_ENEMY_FUTURE 2
#define TANK_ENEMY_SENTRY 3
#define TANK_ENEMY_RAIDER 4
#define TANK_ENEMY_COMMAND 5
#define TANK_WALL_HITS 5
#define TANK_NO_WALL 255
#define TANK_PICKUP_SHIELD 1
#define TANK_PICKUP_HEALTH 2
#define TANK_PICKUP_RAPID 3
#define TANK_SCORE_ENEMY_HIT 100UL
#define TANK_SCORE_ENEMY_DESTROY 1000UL
#define TANK_SCORE_WALL_HIT 50UL
#define TANK_SCORE_WALL_DESTROY 500UL
#define TANK_SCORE_PICKUP 250UL
#define TANK_SCORE_LEVEL_COMPLETE 1000UL
#define TANK_SCORE_SUPER 2500UL

typedef struct TankPickup {
    LONG x, z;
    UWORD spin, respawn, lifetime;
    UBYTE type, active;
} TankPickup;

/* Objectives are deliberately fixed and sparse.  They share the normal
 * projected triangle/mesh path, but do not add a general-purpose entity
 * system or an unbounded rendering workload. */
typedef struct TankObjective {
    LONG x, z;
    UWORD spin;
    UWORD health;
    UBYTE type;
    UBYTE active;
} TankObjective;

typedef struct TankBuilding {
    WORD x, z, half;
    UWORD angle;
    UBYTE destructible;
} TankBuilding;
typedef struct TankWall { WORD x0, z0, x1, z1; } TankWall;
/* The selected mission writes its low-cost single-wall layout here. Rendering,
 * collision and enemy routing therefore share one battlefield definition. */
extern TankBuilding TankBuildings[TANK_BUILDINGS];
extern TankWall TankWalls[TANK_WALLS];

typedef struct TankShot {
    LONG x, z;
    LONG move_x_fraction, move_z_fraction; /* Q8 sub-unit position */
    WORD vx, vz;
    UWORD life;                 /* remaining lifetime in milliseconds */
    UWORD wall_time;            /* milliseconds to first static-wall hit */
    UBYTE owner;                /* 0 player, 1..TANK_ENEMIES enemy */
    UBYTE wall_building;        /* building reached at wall_time, if any */
} TankShot;

typedef struct TankEnemy {
    LONG x, z;
    LONG move_x_fraction, move_z_fraction;
    LONG speed_fraction;       /* Q8 speed remainder */
    LONG turn_fraction;        /* Q8 angle remainder */
    UWORD angle;
    WORD speed;
    UWORD health, reload_delay, respawn, explode;
    LONG aim_x, aim_z, nav_x, nav_z;
    UWORD aim_delay, turn_delay, detour;
    UWORD think_delay;
    WORD steering;
    UWORD throttle, fire_intent;
    UBYTE type;
} TankEnemy;

typedef struct TankGame {
    LONG x, z;
    LONG move_x_fraction, move_z_fraction;
    LONG speed_fraction;       /* Q8 speed remainder */
    UWORD angle;
    WORD speed;
    WORD turn_speed;
    LONG turn_fraction;        /* Q8 of the old 1/128-angle accumulator */
    UWORD health, reload_delay, enemy_reload_delay, flash, fire_held;
    UWORD shield, rapid_reload;
    UWORD kills, level, level_kills, level_transition, mission;
    UWORD objective_goal, objective_progress, radar_sweep;
    ULONG score;
    UWORD wall_explode[TANK_BUILDINGS];
    /* Tower debris lives independently of its now-inactive objective. */
    UWORD objective_explode[TANK_OBJECTIVES];
    UWORD sound_events;              /* consumed by the Paula sound host */
    TankEnemy enemy[TANK_ENEMIES];
    TankShot shot[TANK_SHOTS];
    TankPickup pickup[TANK_PICKUPS];
    TankObjective objective[TANK_OBJECTIVES];
} TankGame;

void TankReset(TankGame *g);
void TankUpdate(TankGame *g, UWORD input, UWORD elapsed_milliseconds);
/* One legacy 20 ms update, retained for the standalone tests. */
void TankTick(TankGame *g, UWORD input);
UWORD TankEnemyCount(const TankGame *g);
UWORD TankAimDelay(const TankGame *g);
UWORD TankTurnDelay(const TankGame *g);
UWORD TankShotSpeed(const TankGame *g);
UWORD TankMission(const TankGame *g);
UWORD TankEnemyType(const TankGame *g, UWORD enemy);
UWORD TankRadarJammed(const TankGame *g);
UWORD TankWallActive(UWORD building);
UWORD TankWallDestructible(UWORD building);
UWORD TankWallHealth(UWORD building);
const char *TankLevelTitle(const TankGame *g);
BOOL TankBlocked(LONG x, LONG z, WORD radius);
BOOL TankPathBlocked(LONG x0, LONG z0, LONG x1, LONG z1, WORD radius);
void TankCamera(const TankGame *g, WORD x, WORD y, WORD z, Vec3D *p);
/* Rendering supplies the already-looked-up player yaw once per frame. */
void TankCameraPrepared(const TankGame *g, WORD x, WORD y, WORD z,
                        WORD sine, WORD cosine, Vec3D *p);
#endif




