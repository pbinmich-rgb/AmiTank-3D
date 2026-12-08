#include <string.h>
#include "tank_game.h"

#define ARENA 16000L
#define PLAYER_TOP_SPEED 16384
#define PLAYER_BOOST_TOP_SPEED 32760
#define PLAYER_REVERSE_SPEED -13104
#define PLAYER_ACCEL 110
#define PLAYER_DRAG 64
#define PLAYER_TURN_ACCEL 24
#define PLAYER_TURN_BRAKE 40
#define PLAYER_TURN_MAX_SPEED 640
#define PLAYER_WALL_RADIUS 16
#define TANK_RELOAD_DELAY 3000
#define TANK_PICKUP_DURATION 10000
#define TANK_SUPER_DURATION 60000
#define TANK_SHIELD_DURATION 20000
#define TANK_PICKUP_LIFETIME 12000
#define TANK_PICKUP_RESPAWN_MINIMUM 18000
#define TANK_PICKUP_RESPAWN_RANGE 16384
#define TANK_PICKUP_RADIUS2 (48L*48L)
/* Pickups remain comfortably inside the visible/routable arena rather than
 * landing against the absolute world boundary.  Values are Q4 coordinates. */
#define PICKUP_EDGE_MARGIN 1600L
#define ENEMY_THINK_MILLISECONDS 200
#define TANK_LEVEL_TRANSITION_MILLISECONDS 2000
#define SHELL_WALL_RADIUS 6

/* The campaign introduces behaviour before raw numbers.  Classic tanks are
 * direct and deliberate; the wedge/future tanks earn their extra rate of
 * fire through smarter stand-off decisions, not through a hidden cheat. */
static const UWORD aim_period[TANK_LEVELS] =
    {1600,1500,1400,1300,1200,1100,1000,900,800,700};
/* Yaw units per 20 ms for a classic tank. */
static const UWORD turn_period[TANK_LEVELS] =
    {2,2,3,3,4,4,5,5,6,6};
static const WORD enemy_top_speed[TANK_LEVELS] =
    {8192,8704,9216,9728,10240,10752,11264,11776,12288,12768};
static const WORD enemy_acceleration[TANK_LEVELS] =
    {48,50,54,58,62,66,70,74,78,82};
/* Classic tanks retain a heavy shell cadence.  Future tanks use their own
 * 2.25-second base below, always set at the instant they fire. */
static const UWORD classic_reload_period[TANK_LEVELS] =
    {3600,3500,3400,3300,3200,3100,3000,3000,3000,3000};
/* Pre-squared stand-off distances (1000 down to 720 world units) avoid a
 * multiply in the 5 Hz planner.  Keeping the fight at stand-off range also
 * avoids the worst close-tank polygon cost on a stock A500. */
static const LONG enemy_stop_distance2[TANK_LEVELS] = {
    1000000L,921600L,846400L,774400L,705600L,640000L,577600L,
    518400L,490000L,462400L
};
/* World units per 50 Hz frame: deliberately dodgeable at level 1. */
static const UWORD shot_speed[TANK_LEVELS] = {5,5,6,6,7,7,8,8,9,9};
static const char *level_title[TANK_LEVELS] = {
    "SUPER CACHE", "LOST SIGNAL", "BROKEN GATE", "CROSSFIRE",
    "RADAR BLACKOUT", "GAUNTLET", "PANIC ZONE", "SCAVENGER WAR",
    "FORTRESS LINE", "LAST RELAY"
};
static const UBYTE level_enemy_count[TANK_LEVELS] =
    {1,1,1,2,1,2,2,2,2,1};
static const UBYTE level_enemy_type[TANK_LEVELS][TANK_ENEMIES] = {
    {TANK_ENEMY_CLASSIC,TANK_ENEMY_CLASSIC},
    {TANK_ENEMY_CLASSIC,TANK_ENEMY_CLASSIC},
    {TANK_ENEMY_CLASSIC,TANK_ENEMY_CLASSIC},
    {TANK_ENEMY_CLASSIC,TANK_ENEMY_FUTURE},
    {TANK_ENEMY_FUTURE,TANK_ENEMY_FUTURE},
    {TANK_ENEMY_CLASSIC,TANK_ENEMY_FUTURE},
    {TANK_ENEMY_CLASSIC,TANK_ENEMY_RAIDER},
    {TANK_ENEMY_RAIDER,TANK_ENEMY_FUTURE},
    {TANK_ENEMY_SENTRY,TANK_ENEMY_FUTURE},
    {TANK_ENEMY_COMMAND,TANK_ENEMY_COMMAND}
};
static const UBYTE level_mission[TANK_LEVELS] = {
    TANK_MISSION_HUNT, TANK_MISSION_RESCUE, TANK_MISSION_BREACH,
    TANK_MISSION_RESCUE, TANK_MISSION_JAMMER, TANK_MISSION_EXTRACT,
    TANK_MISSION_RESCUE, TANK_MISSION_SUPPLY, TANK_MISSION_FORTRESS,
    TANK_MISSION_RELAY
};
/* Level seven keeps two required beacons; its third fixed objective slot is
 * now the optional Super Cache shared by every campaign level. */
static const UBYTE level_goal[TANK_LEVELS] = {1,1,1,2,1,1,2,2,1,3};
static UWORD random_state = 0x4d35;
static UWORD random_word(void) { random_state=(UWORD)(random_state*109+89); return random_state; }
/* This one-game global mirrors the selected battlefield.  It keeps the
 * existing zero-argument collision/routing hot paths unchanged. */
static UWORD wall_health[TANK_BUILDINGS] = {1,1,1,1};
static BOOL enemy_is_future(const TankEnemy *enemy);

/* Scores are deliberately simple ULONG arithmetic.  Gameplay code changes
 * the current run only; persistent high-score storage belongs to the DOS-safe
 * setup/shutdown side of tank_main.c. */
static void add_score(TankGame *g, ULONG points)
{
    if (g->score > 0xffffffffUL-points)
        g->score=0xffffffffUL;
    else
        g->score+=points;
}

static UWORD pickup_respawn_delay(void)
{
    return (UWORD)(TANK_PICKUP_RESPAWN_MINIMUM +
                   (random_word() & (TANK_PICKUP_RESPAWN_RANGE-1)));
}

static void reset_pickups(TankGame *g)
{
    static const UWORD first_spawn[TANK_PICKUPS] = {6000,20000,34000};
    UWORD i;
    for (i=0; i<TANK_PICKUPS; ++i) {
        g->pickup[i].x=0;
        g->pickup[i].z=0;
        g->pickup[i].spin=(UWORD)(i*256);
        g->pickup[i].respawn=first_spawn[i];
        g->pickup[i].lifetime=0;
        g->pickup[i].type=(UBYTE)(i+1);
        g->pickup[i].active=0;
    }
}

/* Exact C89 signed division by a power of two without invoking DIVS or a
 * 32-bit division helper.  Negating first preserves truncation toward zero
 * for negative world coordinates.  Runtime values never approach LONG_MIN. */
static LONG shift_toward_zero(LONG value, UWORD bits)
{
    if (value < 0)
        return -((-value) >> bits);
    return value >> bits;
}

/* Q8 ratio of this substep to the original 20 ms tuning interval.  One
 * division per bounded substep replaces dozens of per-rate divisions. */
static UWORD time_scale(UWORD milliseconds)
{
    return (UWORD)(((ULONG)milliseconds << 8) /
                   TANK_SIMULATION_MILLISECONDS);
}

static WORD scaled_rate(WORD rate, UWORD scale)
{
    return (WORD)shift_toward_zero((LONG)rate * scale,8);
}

static LONG scaled_motion(WORD trig, WORD speed, UWORD scale)
{
    LONG base_q8;
    base_q8=shift_toward_zero((LONG)trig*speed,14);
    return shift_toward_zero(base_q8*scale,8);
}

static LONG take_q8(LONG *fraction, LONG amount)
{
    LONG whole;
    *fraction += amount;
    whole=shift_toward_zero(*fraction,8);
    *fraction-=whole*256L;
    return whole;
}

/* Each level changes the battlefield with individual single-face walls.
 * Yaw 0 is horizontal; yaw 256 (one quarter of 1024) is vertical. */
static const TankBuilding battlefield[TANK_LEVELS][TANK_SCENERY_WALLS] = {
    {{0}},                                                    /* Super Cache */
    {{320,780,40,256,0}},                                    /* Signal */
    {{0,600,56,0,1},{-400,850,40,256,0}},                   /* Gate */
    {{-440,660,40,256,0},{440,860,40,0,0}},                 /* Crossfire */
    {{420,820,48,0,0}},                                      /* Blackout */
    {{0}},                                                    /* Gauntlet */
    {{-440,720,40,0,0},{440,900,40,256,0}},                  /* Panic */
    {{-440,650,40,256,0},{440,900,40,0,0}},                  /* Scavenger */
    {{-400,740,40,0,0},{400,740,40,0,0},{0,900,56,256,0}},  /* Fortress */
    {{-360,760,40,256,0},{360,760,40,256,0}}                 /* Relay */
};
/* Three red 45-degree faces plus one permanent green edge form a loose
 * diamond around the Super Cache.  select_battlefield() translates these
 * four local walls to that level's cache rather than duplicating the layout
 * in every campaign row. */
static const TankBuilding cache_enclosure[TANK_CACHE_WALLS] = {
    {35,-35,50,896,1}, {35,35,50,640,1}, {-35,35,50,384,1},
    {-35,-35,50,128,0}
};
/* Objective positions are whole-world coordinates scaled once here.  The
 * active cap is three, so radar and scene submission remain bounded even in
 * the rescue levels. */
static const TankObjective level_objectives[TANK_LEVELS][TANK_OBJECTIVES] = {
    {{0,760L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{-180L*16,800L*16,0,1,TANK_OBJECTIVE_BEACON,1},
      {0,600L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{0,760L*16,0,1,TANK_OBJECTIVE_SUPPLY,1},
      {320L*16,720L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{-360L*16,700L*16,0,1,TANK_OBJECTIVE_BEACON,1},
      {360L*16,880L*16,256,1,TANK_OBJECTIVE_BEACON,1},
      {0,780L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{0,860L*16,0,5,TANK_OBJECTIVE_JAMMER,1},
      {-300L*16,700L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{0,920L*16,0,1,TANK_OBJECTIVE_EXIT,1},
      {0,760L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{-360L*16,680L*16,0,1,TANK_OBJECTIVE_BEACON,1},
      {340L*16,850L*16,256,1,TANK_OBJECTIVE_BEACON,1},
      {0,760L*16,512,1,TANK_OBJECTIVE_SUPER,1}},
    {{-300L*16,820L*16,0,1,TANK_OBJECTIVE_SUPPLY,1},
      {320L*16,900L*16,256,1,TANK_OBJECTIVE_SUPPLY,1},
      {0,720L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{0,900L*16,0,6,TANK_OBJECTIVE_CORE,1},
      {0,700L*16,0,1,TANK_OBJECTIVE_SUPER,1}},
    {{-240L*16,820L*16,0,4,TANK_OBJECTIVE_RELAY,1},
      {240L*16,820L*16,512,4,TANK_OBJECTIVE_RELAY,1},
      {0,720L*16,0,1,TANK_OBJECTIVE_SUPER,1}}
};
/* Keep level one's layout as the static initializer so collision-only test
 * programs remain valid even before they call TankReset(). */
TankBuilding TankBuildings[TANK_BUILDINGS] = {
    {35,725,50,896,1}, {35,795,50,640,1}, {-35,795,50,384,1},
    {-35,725,50,128,0}
};
TankWall TankWalls[TANK_WALLS] = {
    {0,690,70,760}, {70,760,0,830}, {0,830,-70,760},
    {-70,760,0,690}
};

/* Round an exact Q14 yaw product only while selecting a level. This enables
 * the Super Cache's three diagonal faces without a per-frame cost. */
static WORD wall_yaw_offset(WORD half, WORD trig)
{
    LONG value;

    value=(LONG)half*trig;
    if (value < 0) return (WORD)-((-value+8192L) >> 14);
    return (WORD)((value+8192L) >> 14);
}

/* A level's collision lines are derived from its rendered wall origins.
 * Keeping that derivation here prevents a visually moved wall from leaving
 * an invisible collision box or an obsolete enemy-routing obstacle. */
static void select_battlefield(UWORD level)
{
    UWORD i;
    UWORD objective;
    WORD half;
    WORD dx;
    WORD dz;
    WORD cache_x;
    WORD cache_z;

    if (level == 0) level=1;
    if (level > TANK_LEVELS) level=TANK_LEVELS;
    cache_x=0;
    cache_z=760;
    for (objective=0; objective<TANK_OBJECTIVES; ++objective)
        if (level_objectives[level-1][objective].type ==
            TANK_OBJECTIVE_SUPER) {
            cache_x=(WORD)(level_objectives[level-1][objective].x/16L);
            cache_z=(WORD)(level_objectives[level-1][objective].z/16L);
            break;
        }
    for (i=0; i<TANK_CACHE_WALLS; ++i) {
        TankBuildings[i]=cache_enclosure[i];
        TankBuildings[i].x=(WORD)(TankBuildings[i].x+cache_x);
        TankBuildings[i].z=(WORD)(TankBuildings[i].z+cache_z);
    }
    for (i=0; i<TANK_SCENERY_WALLS; ++i)
        TankBuildings[TANK_CACHE_WALLS+i]=battlefield[level-1][i];
    for (i=0; i<TANK_BUILDINGS; ++i) {
        half=TankBuildings[i].half;
        dx=wall_yaw_offset(half,M3DCos(TankBuildings[i].angle));
        dz=wall_yaw_offset(half,M3DSin(TankBuildings[i].angle));
        TankWalls[i].x0=(WORD)(TankBuildings[i].x-dx);
        TankWalls[i].z0=(WORD)(TankBuildings[i].z+dz);
        TankWalls[i].x1=(WORD)(TankBuildings[i].x+dx);
        TankWalls[i].z1=(WORD)(TankBuildings[i].z-dz);
    }
}

static UWORD mission_for_level(UWORD level)
{
    if (level == 0) level=1;
    if (level > TANK_LEVELS) level=TANK_LEVELS;
    return level_mission[level-1];
}

static void configure_level(TankGame *g)
{
    UWORD i;

    select_battlefield(g->level);
    g->mission=mission_for_level(g->level);
    g->objective_goal=level_goal[g->level-1];
    g->objective_progress=0;
    g->radar_sweep=0;
    for (i=0; i<TANK_BUILDINGS; ++i)
        wall_health[i]=(TankBuildings[i].half &&
                        TankBuildings[i].destructible) ?
                       TANK_WALL_HITS : 0;
    memset(g->wall_explode,0,sizeof(g->wall_explode));
    memset(g->objective_explode,0,sizeof(g->objective_explode));
    for (i=0; i<TANK_OBJECTIVES; ++i)
        g->objective[i]=level_objectives[g->level-1][i];
    reset_pickups(g);
}

static LONG bounded(LONG n)
{
    if (n < -ARENA) return -ARENA;
    if (n > ARENA) return ARENA;
    return n;
}

static LONG bounded_pickup(LONG n)
{
    if (n < -ARENA+PICKUP_EDGE_MARGIN) return -ARENA+PICKUP_EDGE_MARGIN;
    if (n > ARENA-PICKUP_EDGE_MARGIN) return ARENA-PICKUP_EDGE_MARGIN;
    return n;
}

static LONG distance2(LONG x, LONG z)
{
    x = shift_toward_zero(x,4);
    z = shift_toward_zero(z,4);
    return x*x+z*z;
}

/* Pickups appear well clear of the player, in an open part of the current
 * arena.  This is an occasional event, so eight collision tests are cheaper
 * than keeping a permanent spawn map or per-frame placement work. */
static BOOL place_pickup(TankGame *g, TankPickup *pickup)
{
    UWORD attempt;
    UWORD angle;
    UWORD distance;

    for (attempt=0; attempt<8; ++attempt) {
        angle=(UWORD)(random_word() & M3D_ANGLE_MASK);
        distance=(UWORD)(360+(random_word() & 0x01ff));
        pickup->x=bounded_pickup(g->x+shift_toward_zero(
            (LONG)M3DSin(angle)*distance,10));
        pickup->z=bounded_pickup(g->z+shift_toward_zero(
            (LONG)M3DCos(angle)*distance,10));
        if (!TankBlocked(pickup->x,pickup->z,18)) {
            pickup->active=1;
            pickup->lifetime=TANK_PICKUP_LIFETIME;
            return TRUE;
        }
    }
    pickup->respawn=pickup_respawn_delay();
    return FALSE;
}

UWORD TankEnemyCount(const TankGame *g)
{
    UWORD level;
    if (g == 0 || g->level == 0) return level_enemy_count[0];
    level=g->level;
    if (level > TANK_LEVELS) level=TANK_LEVELS;
    return level_enemy_count[level-1];
}

UWORD TankAimDelay(const TankGame *g)
{
    return aim_period[g->level-1];
}

UWORD TankTurnDelay(const TankGame *g)
{
    return turn_period[g->level-1];
}

UWORD TankShotSpeed(const TankGame *g)
{
    return shot_speed[g->level-1];
}

UWORD TankMission(const TankGame *g)
{
    return g ? g->mission : TANK_MISSION_HUNT;
}

UWORD TankEnemyType(const TankGame *g, UWORD enemy)
{
    UWORD level;
    if (g == 0 || enemy >= TANK_ENEMIES) return TANK_ENEMY_CLASSIC;
    level=g->level;
    if (level == 0) level=1;
    if (level > TANK_LEVELS) level=TANK_LEVELS;
    return level_enemy_type[level-1][enemy];
}

UWORD TankRadarJammed(const TankGame *g)
{
    UWORD i;
    if (g == 0) return FALSE;
    for (i=0; i<TANK_OBJECTIVES; ++i)
        if (g->objective[i].active &&
            g->objective[i].type == TANK_OBJECTIVE_JAMMER)
            return TRUE;
    return FALSE;
}

UWORD TankWallActive(UWORD building)
{
    return building < TANK_BUILDINGS && TankBuildings[building].half != 0 &&
           (!TankBuildings[building].destructible || wall_health[building]);
}

UWORD TankWallDestructible(UWORD building)
{
    return building < TANK_BUILDINGS && TankBuildings[building].half != 0 &&
           TankBuildings[building].destructible;
}

UWORD TankWallHealth(UWORD building)
{
    return building < TANK_BUILDINGS ? wall_health[building] : 0;
}

const char *TankLevelTitle(const TankGame *g)
{
    UWORD level;

    if (g == 0 || g->level == 0) return level_title[0];
    level=g->level;
    if (level > TANK_LEVELS) level=TANK_LEVELS;
    return level_title[level-1];
}

BOOL TankBlocked(LONG x, LONG z, WORD radius)
{
    UWORD i;
    LONG x0, x1, z0, z1, pad, diagonal_pad, swap;
    LONG dx, dz, along, across, fixed, low, high;
    pad = (LONG)(radius + 2) * 16;
    for (i = 0; i < TANK_WALLS; ++i) {
        if (!TankWallActive(i)) continue;
        x0 = (LONG)TankWalls[i].x0*16; x1 = (LONG)TankWalls[i].x1*16;
        z0 = (LONG)TankWalls[i].z0*16; z1 = (LONG)TankWalls[i].z1*16;
        dx=x1-x0; dz=z1-z0;
        if (dx && dz && (dx == dz || dx == -dz)) {
            /* The cache diamond is made from +/-45 degree segments.  In
             * x+z/x-z space its distance and extent tests are additions,
             * comparisons and shifts only--no divide or general line math. */
            diagonal_pad=pad;
            /* A sealed cache needs a small visual stand-off from its thin
             * diagonal walls. Once any red side is destroyed, remove that
             * extra margin immediately: otherwise the two adjacent walls
             * extend their collision ends into the visibly open breach. */
            if (i < TANK_CACHE_WALLS && radius >= PLAYER_WALL_RADIUS &&
                wall_health[0] && wall_health[1] && wall_health[2])
                diagonal_pad+=16L*16L;
            if (dx == dz) {
                fixed=x0-z0; across=x-z;
                along=x+z; low=x0+z0; high=x1+z1;
            } else {
                fixed=x0+z0; across=x+z;
                along=x-z; low=x0-z0; high=x1-z1;
            }
            if (low > high) { swap=low; low=high; high=swap; }
            if (across >= fixed-(diagonal_pad<<1) &&
                across <= fixed+(diagonal_pad<<1) &&
                along >= low-(diagonal_pad<<1) &&
                along <= high+(diagonal_pad<<1))
                return TRUE;
            continue;
        }
        if (x0 > x1) { swap=x0; x0=x1; x1=swap; }
        if (z0 > z1) { swap=z0; z0=z1; z1=swap; }
        if (x >= x0-pad && x <= x1+pad &&
            z >= z0-pad && z <= z1+pad) return TRUE;
    }
    return FALSE;
}

static BOOL path_box_blocked(LONG x0, LONG z0, LONG x1, LONG z1,
                             LONG left, LONG right, LONG low, LONG high)
{
    LONG dx, dz, a, b, c, d;
    if ((x0 < left && x1 < left) || (x0 > right && x1 > right) ||
        (z0 < low && z1 < low) || (z0 > high && z1 > high)) return FALSE;
    dx=x1-x0; dz=z1-z0;
    a=(left-x0)*dz-(low-z0)*dx;
    b=(right-x0)*dz-(low-z0)*dx;
    c=(right-x0)*dz-(high-z0)*dx;
    d=(left-x0)*dz-(high-z0)*dx;
    if ((a>0 && b>0 && c>0 && d>0) ||
        (a<0 && b<0 && c<0 && d<0)) return FALSE;
    return TRUE;
}

static BOOL path_building_blocked(LONG x0, LONG z0, LONG x1, LONG z1,
                                  UWORD building, WORD radius)
{
    LONG left, right, low, high, pad, swap;

    if (!TankWallActive(building)) return FALSE;
    x0=shift_toward_zero(x0,4); z0=shift_toward_zero(z0,4);
    x1=shift_toward_zero(x1,4); z1=shift_toward_zero(z1,4);
    pad=radius+2;
    left=TankWalls[building].x0; right=TankWalls[building].x1;
    low=TankWalls[building].z0; high=TankWalls[building].z1;
    if (left>right) { swap=left; left=right; right=swap; }
    if (low>high) { swap=low; low=high; high=swap; }
    return path_box_blocked(x0,z0,x1,z1,left-pad,right+pad,
                            low-pad,high+pad);
}

BOOL TankPathBlocked(LONG x0, LONG z0, LONG x1, LONG z1, WORD radius)
{
    UWORD i;
    /* Work in whole world units so the cross products remain inside a
     * signed 32-bit LONG across the full arena. */
    x0=shift_toward_zero(x0,4); z0=shift_toward_zero(z0,4);
    x1=shift_toward_zero(x1,4); z1=shift_toward_zero(z1,4);
    for (i=0; i<TANK_BUILDINGS; ++i)
        if (path_building_blocked(x0*16,z0*16,x1*16,z1*16,i,radius))
            return TRUE;
    return FALSE;
}

static LONG route_cost(LONG x, LONG z)
{
    if (x < 0) x = -x;
    if (z < 0) z = -z;
    return x+z;
}

static void route(TankGame *g, TankEnemy *enemy)
{
    LONG best;
    LONG trial;
    LONG extent;
    LONG left;
    LONG right;
    LONG low;
    LONG high;
    LONG swap;
    LONG candidate_x;
    LONG candidate_z;
    UWORD i;
    UWORD corner;

    enemy->nav_x = enemy->aim_x; enemy->nav_z = enemy->aim_z;
    enemy->detour = TankPathBlocked(enemy->x,enemy->z,enemy->aim_x,enemy->aim_z,44);
    if (!enemy->detour) return;

    /* A single visible clearance corner replaces the former all-pairs
     * Dijkstra graph. It is deliberately less clever: on a complicated
     * wall approach the tank may pause and choose another corner next think.
     * The search is fixed at four candidates per wall. */
    best=0x3fffffffL;
    extent = 64L*16;
    for (i = 0; i < TANK_WALLS; ++i) {
        if (!TankWallActive(i)) continue;
        left=(LONG)TankWalls[i].x0*16; right=(LONG)TankWalls[i].x1*16;
        low=(LONG)TankWalls[i].z0*16; high=(LONG)TankWalls[i].z1*16;
        if (left>right) { swap=left; left=right; right=swap; }
        if (low>high) { swap=low; low=high; high=swap; }
        for (corner = 0; corner < 4; ++corner) {
            candidate_x=(corner & 1) ? right+extent : left-extent;
            candidate_z=(corner & 2) ? high+extent : low-extent;
            if (TankBlocked(candidate_x,candidate_z,44) ||
                TankPathBlocked(enemy->x,enemy->z,
                                candidate_x,candidate_z,44))
                continue;
            trial=route_cost(candidate_x-enemy->x,candidate_z-enemy->z)+
                  route_cost(enemy->aim_x-candidate_x,
                             enemy->aim_z-candidate_z);
            if (trial < best) {
                best=trial;
                enemy->nav_x=candidate_x;
                enemy->nav_z=candidate_z;
            }
        }
    }
    if (best == 0x3fffffffL) {
        enemy->nav_x=enemy->x;
        enemy->nav_z=enemy->z;
    }
}

static BOOL enemy_space(const TankGame *g, const TankEnemy *self, LONG x, LONG z)
{
    UWORD i;
    if (TankBlocked(x,z,44) || distance2(x-g->x,z-g->z) <= 3600) return FALSE;
    for (i = 0; i < TankEnemyCount(g); ++i)
        if (&g->enemy[i] != self && g->enemy[i].health &&
            distance2(x-g->enemy[i].x,z-g->enemy[i].z) <= 7744) return FALSE;
    return TRUE;
}

static BOOL enemy_is_future(const TankEnemy *enemy)
{
    return enemy->type == TANK_ENEMY_FUTURE ||
           enemy->type == TANK_ENEMY_RAIDER ||
           enemy->type == TANK_ENEMY_COMMAND;
}

static UWORD enemy_reload_period(const TankGame *g, const TankEnemy *enemy)
{
    if (enemy->type == TANK_ENEMY_COMMAND) return 2000;
    if (enemy->type == TANK_ENEMY_FUTURE) return 2250;
    if (enemy->type == TANK_ENEMY_RAIDER) return 2500;
    if (enemy->type == TANK_ENEMY_SENTRY) return 3200;
    return classic_reload_period[g->level-1];
}

static UWORD enemy_aim_period(const TankGame *g, const TankEnemy *enemy)
{
    UWORD period;
    period=TankAimDelay(g);
    if (enemy_is_future(enemy)) period=(UWORD)(period-(period>>2));
    if (enemy->type == TANK_ENEMY_SENTRY) period=(UWORD)(period-(period>>3));
    return period ? period : 1;
}

static UWORD enemy_turn_rate(const TankGame *g, const TankEnemy *enemy)
{
    UWORD rate;
    rate=TankTurnDelay(g);
    if (enemy_is_future(enemy)) rate=(UWORD)(rate+2);
    if (enemy->type == TANK_ENEMY_SENTRY) rate=(UWORD)(rate+1);
    return rate;
}

static void spawn_enemy(TankGame *g, UWORD which)
{
    TankEnemy *enemy;
    UWORD attempt;
    UWORD distance;
    UWORD angle;

    enemy = &g->enemy[which];
    enemy->type=(UBYTE)TankEnemyType(g,which);
    for (attempt = 0; attempt < 16; ++attempt) {
        angle = (UWORD)(random_word() & M3D_ANGLE_MASK);
        distance = (UWORD)(420 + (random_word() & 0x03ff));
        enemy->x = g->x + shift_toward_zero(
            (LONG)M3DSin(angle) * distance,10);
        enemy->z = g->z + shift_toward_zero(
            (LONG)M3DCos(angle) * distance,10);
        if (enemy->x >= -ARENA && enemy->x <= ARENA &&
            enemy->z >= -ARENA && enemy->z <= ARENA &&
            enemy_space(g, enemy, enemy->x, enemy->z))
            break;
    }
    if (attempt == 16) {
        enemy->x = which ? -12000 : 12000;
        enemy->z = which ? -12000 : 12000;
    }
    enemy->angle = (g->angle + 512 + which * 384) & M3D_ANGLE_MASK;
    enemy->speed = 0;
    enemy->speed_fraction=0;
    enemy->turn_fraction=0;
    enemy->move_x_fraction=enemy->move_z_fraction=0;
    enemy->explode = 0;
    enemy->health = enemy->type == TANK_ENEMY_COMMAND ? 6 : 3;
    enemy->reload_delay = enemy_reload_period(g,enemy);
    enemy->aim_x = g->x;
    enemy->aim_z = g->z;
    enemy->aim_delay = enemy_aim_period(g,enemy);
    enemy->turn_delay = 0;
    enemy->think_delay = ENEMY_THINK_MILLISECONDS;
    enemy->steering = 0; enemy->throttle = 0; enemy->fire_intent = 0;
    route(g, enemy);
}
static void reset_enemies(TankGame *g)
{
    UWORD i;
    for (i = 0; i < TANK_ENEMIES; ++i) { g->enemy[i].health = 0; g->enemy[i].respawn = 0; }
    for (i = 0; i < TankEnemyCount(g); ++i) spawn_enemy(g,i);
}

/* A lost tank restarts the player and opposition, not the battlefield.
 * In particular, breached cache walls and a collected Super Cache remain
 * resolved until configure_level() deliberately installs the next level. */
static void restart_life(TankGame *g)
{
    g->x=0;
    g->z=0;
    g->move_x_fraction=0;
    g->move_z_fraction=0;
    g->speed_fraction=0;
    g->angle=0;
    g->speed=0;
    g->turn_speed=0;
    g->turn_fraction=0;
    g->health=3;
    g->reload_delay=0;
    g->enemy_reload_delay=0;
    g->flash=0;
    g->shield=0;
    g->rapid_reload=0;
    memset(g->shot,0,sizeof(g->shot));
    reset_enemies(g);
}

void TankReset(TankGame *g)
{
    memset(g,0,sizeof(*g));
    g->health = 3; g->level = 1;
    configure_level(g);
    reset_enemies(g);
}

/* A shell follows one immutable straight line.  Find its first static-wall
 * crossing once, at fire time, with a seven-step binary search. */
static UWORD shell_wall_time(TankShot *shot)
{
    UWORD low, high, middle, i, best, hit;
    LONG end_x, end_z, final_x, final_z;

    shot->wall_building=TANK_NO_WALL;
    final_x=shot->x+(LONG)shot->vx*(shot->life/TANK_SIMULATION_MILLISECONDS);
    final_z=shot->z+(LONG)shot->vz*(shot->life/TANK_SIMULATION_MILLISECONDS);
    best=0;
    for (i=0; i<TANK_BUILDINGS; ++i) {
        if (!path_building_blocked(shot->x,shot->z,final_x,final_z,i,0))
            continue;
        low=1; high=(UWORD)(shot->life/TANK_SIMULATION_MILLISECONDS);
        while (low<high) {
            middle=(UWORD)((low+high)>>1);
            end_x=shot->x+(LONG)shot->vx*middle;
            end_z=shot->z+(LONG)shot->vz*middle;
            if (path_building_blocked(shot->x,shot->z,end_x,end_z,i,0))
                high=middle;
            else
                low=(UWORD)(middle+1);
        }
        hit=low;
        if (best == 0 || hit < best) {
            best=hit;
            shot->wall_building=(UBYTE)i;
        }
    }
    return (UWORD)(best*TANK_SIMULATION_MILLISECONDS);
}

static BOOL shoot(TankGame *g, UBYTE owner)
{
    UWORD i;
    UWORD angle;
    TankShot *shot;

    angle = owner ? g->enemy[owner-1].angle : g->angle;
    for (i = 0; i < TANK_SHOTS; ++i) {
        shot = &g->shot[i];
        if (shot->life)
            continue;
        shot->vx = (WORD)shift_toward_zero(
            (LONG)M3DSin(angle)*TankShotSpeed(g),10);
        shot->vz = (WORD)shift_toward_zero(
            (LONG)M3DCos(angle)*TankShotSpeed(g),10);
        if (owner) {
            shot->x = g->enemy[owner-1].x + shot->vx * 3L;
            shot->z = g->enemy[owner-1].z + shot->vz * 3L;
        } else {
            shot->x = g->x + shot->vx * 3L;
            shot->z = g->z + shot->vz * 3L;
        }
        shot->life = 2000;
        shot->move_x_fraction=shot->move_z_fraction=0;
        shot->owner = owner;
        shot->wall_building=TANK_NO_WALL;
        shot->wall_time = shell_wall_time(shot);
        /* Every future-role hull has the laser voice; classic and sentry
         * hulls retain the heavy shell sound regardless of level number. */
        if (owner && enemy_is_future(&g->enemy[owner-1]))
            g->sound_events |= TANK_SOUND_FUTURE_SHOT;
        else
            g->sound_events |= TANK_SOUND_SHOT;
        return TRUE;
    }
    return FALSE;
}
/* All gameplay timers are stored in milliseconds. The frame driver derives
 * elapsed time from CIAA's PAL/NTSC display-refresh counter. */
static BOOL time_elapsed(UWORD *delay, UWORD milliseconds)
{
    if (*delay > milliseconds) {
        *delay -= milliseconds;
        return FALSE;
    }
    *delay = 0;
    return TRUE;
}

static void update_pickups(TankGame *g, UWORD milliseconds)
{
    TankPickup *pickup;
    UWORD i;

    time_elapsed(&g->shield,milliseconds);
    time_elapsed(&g->rapid_reload,milliseconds);
    for (i=0; i<TANK_PICKUPS; ++i) {
        pickup=&g->pickup[i];
        pickup->spin=(UWORD)((pickup->spin+(milliseconds>>2))&M3D_ANGLE_MASK);
        if (!pickup->active) {
            if (time_elapsed(&pickup->respawn,milliseconds)) {
                if (place_pickup(g,pickup))
                    g->sound_events |= TANK_SOUND_PICKUP_SPAWN;
            }
            continue;
        }
        if (time_elapsed(&pickup->lifetime,milliseconds)) {
            pickup->active=0;
            pickup->respawn=pickup_respawn_delay();
            continue;
        }
        if (distance2(g->x-pickup->x,g->z-pickup->z) > TANK_PICKUP_RADIUS2)
            continue;
        pickup->active=0;
        pickup->lifetime=0;
        pickup->respawn=pickup_respawn_delay();
        g->sound_events |= TANK_SOUND_PICKUP_COLLECT;
        add_score(g,TANK_SCORE_PICKUP);
        if (pickup->type == TANK_PICKUP_SHIELD)
            g->shield=TANK_SHIELD_DURATION;
        else if (pickup->type == TANK_PICKUP_HEALTH) {
            if (g->health < 3) ++g->health;
        } else {
            g->rapid_reload=TANK_PICKUP_DURATION;
            g->reload_delay=0;
        }
    }
}

static void begin_next_level(TankGame *g)
{
    if (g->mission == TANK_MISSION_COMPLETE || g->level_transition)
        return;
    if (g->level >= TANK_LEVELS) {
        add_score(g,10000UL);
        g->mission=TANK_MISSION_COMPLETE;
        g->objective_goal=0;
        return;
    }
    add_score(g,TANK_SCORE_LEVEL_COMPLETE*(ULONG)g->level);
    ++g->level;
    g->level_kills=0;
    /* Restore the three-hit armour exactly when the campaign first becomes
     * a two-on-one fight, rather than on a merely numbered level. */
    if (g->level == 4)
        g->health=3;
    g->level_transition=TANK_LEVEL_TRANSITION_MILLISECONDS;
}

static void damage_wall(TankGame *g, UWORD building)
{
    if (g->mission == TANK_MISSION_COMPLETE || g->level_transition ||
        building >= TANK_BUILDINGS ||
        !TankWallDestructible(building) || wall_health[building] == 0)
        return;
    add_score(g,TANK_SCORE_WALL_HIT);
    --wall_health[building];
    g->sound_events |= TANK_SOUND_HIT;
    if (wall_health[building] != 0)
        return;
    /* The wall disappears from collision and rendering at once, while its
       independent timer leaves a short, visible debris burst in its place. */
    g->wall_explode[building]=TANK_WALL_EXPLOSION_MILLISECONDS;
    g->sound_events |= TANK_SOUND_EXPLODE;
    add_score(g,TANK_SCORE_WALL_DESTROY*(ULONG)g->level);
}

static BOOL destructible_walls_remaining(void)
{
    UWORD i;
    for (i=0; i<TANK_BUILDINGS; ++i)
        if (TankWallDestructible(i) && wall_health[i]) return TRUE;
    return FALSE;
}

/* Cache walls always occupy slots zero through two.  A cache is unlocked by
 * destroying any one of those three red sides; scenery-wall damage and a
 * level's broader BREACH requirement are intentionally irrelevant. */
static BOOL super_cache_locked(void)
{
    return TankWallActive(0) && TankWallActive(1) && TankWallActive(2);
}

static BOOL relays_remaining(const TankGame *g)
{
    UWORD i;
    for (i=0; i<TANK_OBJECTIVES; ++i)
        if (g->objective[i].active &&
            g->objective[i].type == TANK_OBJECTIVE_RELAY)
            return TRUE;
    return FALSE;
}

static BOOL sentries_remaining(const TankGame *g)
{
    UWORD i;
    for (i=0; i<TankEnemyCount(g); ++i)
        if (g->enemy[i].health && g->enemy[i].type == TANK_ENEMY_SENTRY)
            return TRUE;
    return FALSE;
}

static void complete_objective(TankGame *g, TankObjective *objective)
{
    UWORD i;

    /* Jammer, relay, and core objectives share the tower meshes.  Preserve
     * their world position after deactivation so their debris can use the
     * normal tank-sized timed explosion path. */
    if (objective->type == TANK_OBJECTIVE_JAMMER ||
        objective->type == TANK_OBJECTIVE_RELAY ||
        objective->type == TANK_OBJECTIVE_CORE) {
        for (i=0; i<TANK_OBJECTIVES; ++i)
            if (&g->objective[i] == objective) {
                g->objective_explode[i]=TANK_EXPLOSION_MILLISECONDS;
                g->sound_events |= TANK_SOUND_EXPLODE;
                break;
            }
    }
    objective->active=0;
    if (objective->type == TANK_OBJECTIVE_SUPER) {
        /* The cache is an optional breach reward.  It must not satisfy the
         * extraction objective, but its reward is strong enough to matter. */
        g->health=3;
        g->shield=TANK_SUPER_DURATION;
        g->rapid_reload=TANK_SUPER_DURATION;
        g->reload_delay=0;
        add_score(g,TANK_SCORE_SUPER);
        g->sound_events |= TANK_SOUND_PICKUP_COLLECT;
        return;
    }
    if (g->objective_progress < 999) ++g->objective_progress;
    add_score(g,objective->type == TANK_OBJECTIVE_BEACON ? 500UL :
                (objective->type == TANK_OBJECTIVE_SUPPLY ? 1000UL :
                 1500UL));
    g->sound_events |= TANK_SOUND_PICKUP_COLLECT;
    if (g->objective_progress >= g->objective_goal)
        begin_next_level(g);
}
static void update_objectives(TankGame *g, UWORD milliseconds)
{
    TankObjective *objective;
    UWORD i, j, attempt, angle, distance;

    g->radar_sweep=(UWORD)((g->radar_sweep+milliseconds)%1000);
    if (g->mission == TANK_MISSION_COMPLETE || g->level_transition)
        return;
    for (i=0; i<TANK_OBJECTIVES; ++i) {
        objective=&g->objective[i];
        if (!objective->active) continue;
        objective->spin=(UWORD)((objective->spin+(milliseconds>>2)) &
                                 M3D_ANGLE_MASK);
        if (objective->type != TANK_OBJECTIVE_BEACON &&
            objective->type != TANK_OBJECTIVE_SUPPLY &&
            objective->type != TANK_OBJECTIVE_EXIT &&
            objective->type != TANK_OBJECTIVE_SUPER)
            continue;
        if (objective->type == TANK_OBJECTIVE_SUPER &&
            super_cache_locked())
            continue;
        if (g->mission == TANK_MISSION_BREACH &&
            objective->type != TANK_OBJECTIVE_SUPER &&
            destructible_walls_remaining())
            continue;
        if (distance2(g->x-objective->x,g->z-objective->z) <=
            TANK_PICKUP_RADIUS2)
            complete_objective(g,objective);
    }
    /* A raider does not create a new pathfinding class.  It merely heads for
     * the existing supply marker; if it reaches one first, the core is moved
     * to another clear location.  The player loses time, not the mission. */
    for (i=0; i<TankEnemyCount(g); ++i) {
        if (!g->enemy[i].health || g->enemy[i].type != TANK_ENEMY_RAIDER)
            continue;
        for (j=0; j<TANK_OBJECTIVES; ++j) {
            objective=&g->objective[j];
            if (!objective->active ||
                objective->type != TANK_OBJECTIVE_SUPPLY ||
                distance2(g->enemy[i].x-objective->x,
                          g->enemy[i].z-objective->z) > TANK_PICKUP_RADIUS2)
                continue;
            for (attempt=0; attempt<4; ++attempt) {
                angle=(UWORD)(random_word() & M3D_ANGLE_MASK);
                distance=(UWORD)(640+(random_word() & 0x01ff));
                objective->x=bounded_pickup(g->x+shift_toward_zero(
                    (LONG)M3DSin(angle)*distance,10));
                objective->z=bounded_pickup(g->z+shift_toward_zero(
                    (LONG)M3DCos(angle)*distance,10));
                if (!TankBlocked(objective->x,objective->z,18)) break;
            }
            objective->spin=(UWORD)(random_word() & M3D_ANGLE_MASK);
            g->sound_events |= TANK_SOUND_PICKUP_SPAWN;
            break;
        }
    }
}

static BOOL damage_objective(TankGame *g, LONG x, LONG z)
{
    TankObjective *objective;
    UWORD i;

    for (i=0; i<TANK_OBJECTIVES; ++i) {
        objective=&g->objective[i];
        if (!objective->active ||
            (objective->type != TANK_OBJECTIVE_JAMMER &&
             objective->type != TANK_OBJECTIVE_RELAY &&
             objective->type != TANK_OBJECTIVE_CORE))
            continue;
        if (distance2(x-objective->x,z-objective->z) > 44L*44L)
            continue;
        if (objective->type == TANK_OBJECTIVE_CORE && sentries_remaining(g)) {
            g->sound_events |= TANK_SOUND_HIT;
            return TRUE;
        }
        if (objective->health) --objective->health;
        g->sound_events |= TANK_SOUND_HIT;
        if (!objective->health)
            complete_objective(g,objective);
        return TRUE;
    }
    return FALSE;
}

static TankObjective *raider_supply(TankGame *g, TankEnemy *enemy)
{
    TankObjective *best;
    LONG best_distance;
    LONG trial;
    UWORD i;

    best=0;
    best_distance=0;
    for (i=0; i<TANK_OBJECTIVES; ++i) {
        if (!g->objective[i].active ||
            g->objective[i].type != TANK_OBJECTIVE_SUPPLY)
            continue;
        trial=distance2(g->objective[i].x-enemy->x,
                        g->objective[i].z-enemy->z);
        if (best == 0 || trial < best_distance) {
            best=&g->objective[i];
            best_distance=trial;
        }
    }
    return best;
}

static void think_enemy(TankGame *g, TankEnemy *enemy)
{
    LONG dx, dz, side, ahead, d, enter_band, leave_band;
    TankObjective *supply;
    /* Snapshot the player's position only on the level-scaled timer.  The
     * former unconditional 200 ms update bypassed aim_period completely and
     * made level one track the player with near-perfect pursuit. */
    if (time_elapsed(&enemy->aim_delay,ENEMY_THINK_MILLISECONDS)) {
        enemy->aim_x = g->x;
        enemy->aim_z = g->z;
        enemy->aim_delay = enemy_aim_period(g,enemy);
        supply=enemy->type == TANK_ENEMY_RAIDER ?
               raider_supply(g,enemy) : 0;
        if (supply != 0) {
            enemy->nav_x=supply->x;
            enemy->nav_z=supply->z;
            enemy->detour=FALSE;
        } else if (enemy->type != TANK_ENEMY_SENTRY)
            route(g,enemy);
    }
    /* Reassess after reaching a simple detour corner. This lets the
     * low-cost router negotiate the next single wall without a path graph. */
    if (enemy->detour &&
        route_cost(enemy->nav_x-enemy->x,enemy->nav_z-enemy->z) < 48L*16)
        route(g,enemy);
    dx = shift_toward_zero(enemy->nav_x-enemy->x,4);
    dz = shift_toward_zero(enemy->nav_z-enemy->z,4);
    side = dx*M3DCos(enemy->angle)-dz*M3DSin(enemy->angle);
    ahead = dx*M3DSin(enemy->angle)+dz*M3DCos(enemy->angle);
    /* Turn from the error relative to the current heading, rather than from
     * one small fixed world-space threshold.  The separate enter/leave bands
     * stop the 5 Hz planner from repeatedly reversing the steering sign when
    * a tank is already nearly pointed at its next route point. */
    if (ahead <= 0) {
        /* A target directly behind is the ambiguous case.  Pick the shorter
         * direction once, then keep turning that way until the target enters
         * the forward half-plane.  Re-picking from the changing side value
         * here was the remaining Dalek-like left/right wobble. */
        if (enemy->steering == 0)
            enemy->steering = side >= 0 ? 1 : -1;
    } else {
        /* At the level-one 44 degrees/second turn rate, a five-Hz planner
         * crosses nearly nine degrees per decision.  The former 3.6/0.9
         * degree bands guaranteed an overshoot.  These 14/7 degree bands
         * give the vehicle a stable heading corridor. */
        enter_band = ahead >> 2;
        leave_band = ahead >> 3;
        if (enemy->steering > 0) {
            /* Release before a reversal.  A direct +1 to -1 flip is the
             * left/right wobble seen when a 5 Hz decision overshoots. */
            if (side < leave_band) enemy->steering = 0;
        } else if (enemy->steering < 0) {
            if (side > -leave_band) enemy->steering = 0;
        } else if (side > enter_band) {
            enemy->steering = 1;
        } else if (side < -enter_band) {
            enemy->steering = -1;
        }
    }
    d = dx*dx+dz*dz;
    /* The planner updates only five times per second.  Let the tank carry
     * momentum through a practical 27-degree turn instead of pulsing its
     * throttle in the old 7-degree cone between planner updates. */
    enemy->throttle = enemy->type != TANK_ENEMY_SENTRY &&
                      (d > enemy_stop_distance2[g->level-1] ||
                       (enemy->detour && d > 16)) &&
                       ahead > 0 && side < (ahead>>1) &&
                       side > -(ahead>>1);
    dx = shift_toward_zero(enemy->aim_x-enemy->x,4);
    dz = shift_toward_zero(enemy->aim_z-enemy->z,4);
    side = dx*M3DCos(enemy->angle)-dz*M3DSin(enemy->angle);
    ahead = dx*M3DSin(enemy->angle)+dz*M3DCos(enemy->angle);
    /* A narrower, cheaper cone makes marginal long-range enemy shots less
     * frequent.  The old +/-ahead/20 window was roughly 5%; this is 3.125%. */
    enemy->fire_intent = ahead > 0 && side > -(ahead>>5) &&
                         side < (ahead>>5);
}

static void tick_enemy(TankGame *g, UWORD which, UWORD milliseconds,
                       UWORD scale)
{
    TankEnemy *enemy;
    LONG nx, nz;
    WORD top_speed;
    WORD acceleration;
    enemy = &g->enemy[which];
    if (!enemy->health) {
        time_elapsed(&enemy->explode,milliseconds);
        /* The completed command wave remains destroyed.  This also avoids
         * restarting a victory transition with a new enemy in its old slot. */
        if (g->mission != TANK_MISSION_COMPLETE &&
            time_elapsed(&enemy->respawn,milliseconds))
            spawn_enemy(g,which);
        return;
    }
    if (time_elapsed(&enemy->think_delay,milliseconds)) {
        think_enemy(g,enemy);
        enemy->think_delay = ENEMY_THINK_MILLISECONDS;
    }
    if (enemy->steering)
        enemy->turn_fraction+=(LONG)enemy->steering*
                              enemy_turn_rate(g,enemy)*scale;
    while (enemy->turn_fraction >= 256) {
        ++enemy->angle; enemy->turn_fraction-=256;
    }
    while (enemy->turn_fraction <= -256) {
        --enemy->angle; enemy->turn_fraction+=256;
    }
    enemy->angle&=M3D_ANGLE_MASK;
    top_speed=enemy_top_speed[g->level-1];
    acceleration=enemy_acceleration[g->level-1];
    if (enemy_is_future(enemy)) {
        top_speed+=(top_speed>>3);
        acceleration+=(acceleration>>2);
    }
    if (enemy->type == TANK_ENEMY_RAIDER) {
        top_speed+=(top_speed>>3);
        acceleration+=(acceleration>>2);
    }
    if (enemy->throttle && enemy->speed < top_speed) {
        enemy->speed += scaled_rate(acceleration,scale);
        if (enemy->speed > top_speed) enemy->speed = top_speed;
    } else if (!enemy->throttle && enemy->speed > 0) {
        enemy->speed -= scaled_rate(acceleration,scale);
        /* Without this clamp the final braking tick goes negative, briefly
         * driving the enemy backwards before its next 5 Hz decision. */
        if (enemy->speed < 0) enemy->speed = 0;
    }
    if (enemy->speed) {
        nx = bounded(enemy->x+take_q8(&enemy->move_x_fraction,
                     scaled_motion(M3DSin(enemy->angle),enemy->speed,scale)));
        nz = bounded(enemy->z+take_q8(&enemy->move_z_fraction,
                     scaled_motion(M3DCos(enemy->angle),enemy->speed,scale)));
        if (enemy_space(g,enemy,nx,nz)) { enemy->x = nx; enemy->z = nz; }
        else enemy->speed = 0;
    }
    if (time_elapsed(&enemy->reload_delay,milliseconds) && !g->enemy_reload_delay && enemy->fire_intent) {
        if (shoot(g, (UBYTE)(which + 1))) {
            enemy->reload_delay = enemy_reload_period(g,enemy);
            /* Keep two visible enemies from producing one indistinguishable
             * simultaneous blast, without changing either tank's own real
             * reload time. */
            g->enemy_reload_delay = 600;
        }
    }
}

static void player_kill(TankGame *g, UWORD which)
{
    g->enemy[which].health = 0;
    g->enemy[which].speed = 0;
    g->enemy[which].explode = TANK_EXPLOSION_MILLISECONDS;
    g->sound_events |= TANK_SOUND_EXPLODE;
    add_score(g,TANK_SCORE_ENEMY_DESTROY*(ULONG)g->level);
    if (g->kills < 999) ++g->kills;
    if (g->mission == TANK_MISSION_HUNT) {
        ++g->level_kills;
        if (g->objective_progress < 999) ++g->objective_progress;
        if (g->objective_progress >= g->objective_goal) {
            begin_next_level(g);
            g->enemy[which].respawn=g->level_transition;
            return;
        }
    } else if (g->mission == TANK_MISSION_RELAY &&
               g->enemy[which].type == TANK_ENEMY_COMMAND &&
               !relays_remaining(g)) {
        if (g->objective_progress < 999) ++g->objective_progress;
        if (g->objective_progress >= g->objective_goal) {
            begin_next_level(g);
            g->enemy[which].respawn=60000;
            return;
        }
    }
    if (g->mission == TANK_MISSION_FORTRESS &&
        g->enemy[which].type == TANK_ENEMY_SENTRY) {
        /* Fortress sentries stay down, opening the core for a deliberate
         * objective shot rather than immediately respawning as pressure. */
        g->enemy[which].respawn=60000;
        return;
    }
    g->enemy[which].respawn = 2000;
}

static void turn_player(TankGame *g, UWORD input, UWORD scale)
{
    if ((input & TANK_LEFT) && !(input & TANK_RIGHT)) {
        g->turn_speed -= scaled_rate(PLAYER_TURN_ACCEL,scale);
        if (g->turn_speed < -PLAYER_TURN_MAX_SPEED)
            g->turn_speed = -PLAYER_TURN_MAX_SPEED;
    } else if ((input & TANK_RIGHT) && !(input & TANK_LEFT)) {
        g->turn_speed += scaled_rate(PLAYER_TURN_ACCEL,scale);
        if (g->turn_speed > PLAYER_TURN_MAX_SPEED)
            g->turn_speed = PLAYER_TURN_MAX_SPEED;
    } else if (g->turn_speed > 0) {
        g->turn_speed -= scaled_rate(PLAYER_TURN_BRAKE,scale);
        if (g->turn_speed < 0)
            g->turn_speed = 0;
    } else if (g->turn_speed < 0) {
        g->turn_speed += scaled_rate(PLAYER_TURN_BRAKE,scale);
        if (g->turn_speed > 0)
            g->turn_speed = 0;
    }

    g->turn_fraction += (LONG)g->turn_speed*scale;
    while (g->turn_fraction >= 32768L) {
        ++g->angle;
        g->turn_fraction -= 32768L;
    }
    while (g->turn_fraction <= -32768L) {
        --g->angle;
        g->turn_fraction += 32768L;
    }
    g->angle &= M3D_ANGLE_MASK;
}

static void tank_step(TankGame *g, UWORD input, UWORD milliseconds)
{
    LONG nx, nz;
    WORD movement;
    UWORD i, j;
    UBYTE hit_wall;
    TankShot *shot;
    UWORD scale;
    scale=time_scale(milliseconds);
    for (i=0; i<TANK_BUILDINGS; ++i)
        time_elapsed(&g->wall_explode[i],milliseconds);
    for (i=0; i<TANK_OBJECTIVES; ++i)
        time_elapsed(&g->objective_explode[i],milliseconds);
    if (!g->health) {
        g->speed = 0;
        if ((input & TANK_FIRE) && !g->fire_held) {
            restart_life(g);
            g->fire_held = 1;
        }
        else g->fire_held = (input & TANK_FIRE) != 0;
        return;
    }
    time_elapsed(&g->flash,milliseconds);
    time_elapsed(&g->reload_delay,milliseconds);
    time_elapsed(&g->enemy_reload_delay,milliseconds);
    update_pickups(g,milliseconds);
    update_objectives(g,milliseconds);
    if (g->level_transition &&
        time_elapsed(&g->level_transition,milliseconds)) {
        /* Reposition all active tanks together: no old-route target or
         * shell can survive into a battlefield with different walls. */
        configure_level(g);
        memset(g->shot,0,sizeof(g->shot));
        reset_enemies(g);
    }
    turn_player(g,input,scale);
    movement = 0;
    if ((input & TANK_UP) && !(input & TANK_DOWN)) movement = 1;
    else if ((input & TANK_DOWN) && !(input & TANK_UP)) movement = -1;
    if (movement > 0) {
        if (g->speed < PLAYER_TOP_SPEED)
            g->speed += scaled_rate(PLAYER_ACCEL,scale);
    } else if (movement < 0) {
        if (g->speed > PLAYER_REVERSE_SPEED)
            g->speed -= scaled_rate(PLAYER_ACCEL,scale);
    } else if (g->speed > 0) {
        g->speed -= scaled_rate(PLAYER_DRAG,scale);
        if (g->speed < 0) g->speed = 0;
    } else if (g->speed < 0) {
        g->speed += scaled_rate(PLAYER_DRAG,scale);
        if (g->speed > 0) g->speed = 0;
    }
    if (g->speed > PLAYER_TOP_SPEED)
        g->speed=PLAYER_TOP_SPEED;
    if (g->speed) {
        nx = bounded(g->x+take_q8(&g->move_x_fraction,
                     scaled_motion(M3DSin(g->angle),g->speed,scale)));
        nz = bounded(g->z+take_q8(&g->move_z_fraction,
                     scaled_motion(M3DCos(g->angle),g->speed,scale)));
        if (!TankBlocked(nx,nz,PLAYER_WALL_RADIUS)) {
            for (i = 0; i < TankEnemyCount(g); ++i)
                if (g->enemy[i].health && distance2(nx-g->enemy[i].x,nz-g->enemy[i].z) <= 3600) break;
            if (i == TankEnemyCount(g)) { g->x = nx; g->z = nz; }
            else g->speed = 0;
        } else g->speed = 0;
    }
    if (input & TANK_FIRE) {
        if (!g->fire_held && !g->reload_delay) {
            if (shoot(g, 0))
                g->reload_delay = g->rapid_reload ? TANK_RELOAD_DELAY/3 :
                                                    TANK_RELOAD_DELAY;
        }
        g->fire_held = 1;
    } else {
        g->fire_held = 0;
    }
    for (i = 0; i < TankEnemyCount(g); ++i)
        tick_enemy(g,i,milliseconds,scale);
    for (i = 0; i < TANK_SHOTS; ++i) {
        shot = &g->shot[i];
        if (!shot->life) continue;
        time_elapsed(&shot->life,milliseconds);
        if (shot->wall_time && time_elapsed(&shot->wall_time,milliseconds)) {
            if (!shot->owner)
                damage_wall(g,shot->wall_building);
            shot->life = 0; g->sound_events |= TANK_SOUND_HIT; continue;
        }
        nx=shot->x+take_q8(&shot->move_x_fraction,
                           (LONG)shot->vx*scale);
        nz=shot->z+take_q8(&shot->move_z_fraction,
                           (LONG)shot->vz*scale);
        hit_wall=TANK_NO_WALL;
        for (j=0; j<TANK_BUILDINGS; ++j) {
            if (path_building_blocked(shot->x,shot->z,nx,nz,j,
                                      SHELL_WALL_RADIUS)) {
                hit_wall=(UBYTE)j;
                break;
            }
        }
        if (hit_wall != TANK_NO_WALL) {
            if (!shot->owner)
                damage_wall(g,hit_wall);
            shot->life=0;
            g->sound_events |= TANK_SOUND_HIT;
            continue;
        }
        shot->x = nx; shot->z = nz;
        if (shot->owner) {
            if (g->health && distance2(shot->x-g->x,shot->z-g->z) < 22L*22) {
                shot->life=0;
                g->flash=g->shield ? 80 : 200;
                if (!g->shield) --g->health;
                g->sound_events |= TANK_SOUND_HIT;
            }
        } else {
            if (damage_objective(g,shot->x,shot->z)) {
                shot->life=0;
                continue;
            }
            for (j = 0; j < TankEnemyCount(g); ++j)
                if (g->enemy[j].health && distance2(shot->x-g->enemy[j].x,shot->z-g->enemy[j].z) < 32L*32) {
                    shot->life = 0; g->sound_events |= TANK_SOUND_HIT;
                    if (g->enemy[j].type == TANK_ENEMY_COMMAND &&
                        relays_remaining(g))
                        break;
                    add_score(g,TANK_SCORE_ENEMY_HIT);
                    --g->enemy[j].health;
                    if (!g->enemy[j].health) player_kill(g,j);
                    break;
                }
        }
    }
}

void TankUpdate(TankGame *g, UWORD input, UWORD elapsed_milliseconds)
{
    UWORD step;
    /* Limit collision travel to 50 ms without tying the number of updates
     * to a nominal frame rate.  Even a one-second render stall costs twenty
     * bounded collision steps rather than fifty fixed game ticks. */
    while (elapsed_milliseconds) {
        step=elapsed_milliseconds > 50 ? 50 : elapsed_milliseconds;
        tank_step(g,input,step);
        elapsed_milliseconds=(UWORD)(elapsed_milliseconds-step);
    }
}

void TankTick(TankGame *g, UWORD input)
{
    TankUpdate(g,input,TANK_SIMULATION_MILLISECONDS);
}

void TankCamera(const TankGame *g, WORD x, WORD y, WORD z, Vec3D *p)
{
    TankCameraPrepared(g,x,y,z,M3DSin(g->angle),M3DCos(g->angle),p);
}

void TankCameraPrepared(const TankGame *g, WORD x, WORD y, WORD z,
                        WORD sine, WORD cosine, Vec3D *p)
{
    LONG dx;
    LONG dz;

    dx = (LONG)x-shift_toward_zero(g->x,4);
    dz = (LONG)z-shift_toward_zero(g->z,4);
    p->x = (WORD)shift_toward_zero(dx*cosine-dz*sine,14);
    p->z = (WORD)shift_toward_zero(dx*sine+dz*cosine,14);
    p->y = y-24;
}














