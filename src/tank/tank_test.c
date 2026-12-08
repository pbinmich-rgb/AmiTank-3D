#include <stdio.h>
#include "tank_game.h"
#include "tank_floor.h"
#include "tank_keys.h"
#include "tank_model.h"

static TankGrid grid, shifted;
static Frame3D frame;
static const View3D view = {320,256,160,112,160,16};
static TankGame game;
static UBYTE seeds[TANK_FLOOR_ROWS+2], shifted_seeds[TANK_FLOOR_ROWS];

static LONG reference_floor(LONG n, LONG d)
{
    LONG q;
    q = n/d;
    if (n < 0 && n%d) --q;
    return q;
}

static BOOL check_seeds(const TankGame *g)
{
    LONG px, pz, nx, nz, dy, denominator, qx, qz;
    WORD sn, cs;
    UWORD i;
    px = g->x/16; pz = g->z/16;
    sn = M3DSin(g->angle)/64; cs = M3DCos(g->angle)/64;
    seeds[0] = seeds[TANK_FLOOR_ROWS+1] = 0x5a;
    TankFloorSeeds(&seeds[1],g);
    if (seeds[0] != 0x5a || seeds[TANK_FLOOR_ROWS+1] != 0x5a) return FALSE;
    for (i = 0; i < TANK_FLOOR_ROWS; ++i) {
        /* Independent division-based oracle at x=319.5+epsilon. */
        dy = TANK_FLOOR_TOP-TANK_HORIZON+i;
        denominator = 65536L*dy;
        nx = px*512*dy+24L*((LONG)sn*320+(LONG)cs*319)-(cs < 0 ? 1 : 0);
        nz = pz*512*dy+24L*((LONG)cs*320-(LONG)sn*319)-(sn > 0 ? 1 : 0);
        qx = reference_floor(nx,denominator); qz = reference_floor(nz,denominator);
        if (seeds[i+1] != (UBYTE)((qx+qz) & 1)) return FALSE;
    }
    return TRUE;
}

static UBYTE serial_byte(UWORD raw)
{
    return (UBYTE)~(((raw << 1) | (raw >> 7)) & 255);
}

int main(void)
{
    UWORD i, angle, held, found_x, found_z;
    UWORD old_angle;
    TankGridLine *line, *other;
    Mat3D rotation;
    Vec3D translation;
    Vec3D p;
    TankReset(&game);
    if (game.health != 3 || game.level != 1 || TankShotSpeed(&game) != 5 || TankEnemyCount(&game) != 1 ||
        game.enemy[0].health != 3 || game.enemy[0].z != 7680)
        return 10;
    TankTick(&game,TANK_UP);
    if (game.x || game.z != 5 || game.speed != 5) return 11;
    for (i = 0; i < 15; ++i) TankTick(&game,TANK_UP);
    if (game.speed != 40) return 11;
    for (i = 0; i < 16; ++i) TankTick(&game,TANK_DOWN);
    if (game.speed) return 11;
    TankReset(&game);
    TankCamera(&game,0,24,103,&p);
    if (p.x || p.y || p.z != 103) return 12;
    TankReset(&game);
    game.angle = 128;
    TankTick(&game,TANK_UP);
    if (game.x != 5 || game.z || game.speed != 5) return 13;
    TankReset(&game);
    for (i = 0; i < 180 && !game.kills; ++i) TankTick(&game,TANK_FIRE);
    if (game.kills != 1 || game.enemy[0].health || !game.enemy[0].respawn ||
        !(game.sound_events & TANK_SOUND_SHOT) || !(game.sound_events & TANK_SOUND_HIT) ||
        !game.enemy[0].explode) return 14;
    for (i = 0; i < 100; ++i) TankTick(&game,0);
    if (game.enemy[0].health != 3) return 15;
    TankReset(&game);
    for (i = 0; i < 500 && game.health; ++i) TankTick(&game,0);
    if (game.health) return 16;
    TankTick(&game,TANK_FIRE);
    if (game.health != 3 || game.kills) return 17;
    TankReset(&game);
    game.x = 16000; game.angle = 128;
    TankTick(&game,TANK_UP);
    if (game.x != 16000) return 18;

    TankReset(&game);
    TankFloorPrepare(&grid,&game);
    found_x = found_z = 0;
    for (i = 0; i < grid.count; ++i) {
        line = &grid.line[i];
        if (line->x0 == 160 && line->x1 == 160) found_x = 1;
        if (line->y0 == 142 && line->y1 == 142) found_z = 1;
    }
    if (!found_x || !found_z) return 20;
    for (angle = 0; angle < M3D_ANGLE_UNITS; ++angle) {
        game.angle = angle;
        game.x = -12345; game.z = 6789;
        TankFloorPrepare(&grid,&game);
        if (!grid.count || grid.count > TANK_GRID_LINES) return 21;
        if (!check_seeds(&game)) return 25;
        game.x += 2048; game.z -= 4096;
        TankFloorSeeds(shifted_seeds,&game);
        for (i = 0; i < TANK_FLOOR_ROWS; ++i)
            if (shifted_seeds[i] != (seeds[i+1] ^ 1)) return 26;
        TankFloorPrepare(&shifted,&game);
        if (grid.count != shifted.count) return 22;
        for (i = 0; i < grid.count; ++i) {
            line = &grid.line[i]; other = &shifted.line[i];
            if (line->x0 < 0 || line->x0 > 319 ||
                line->x1 < 0 || line->x1 > 319 ||
                line->y0 < 118 || line->y0 > 255 ||
                line->y1 < 118 || line->y1 > 255) return 23;
            if (line->x0 != other->x0 || line->x1 != other->x1 ||
                line->y0 != other->y0 || line->y1 != other->y1) return 24;
        }
        TankFloorPrepareFill(&grid,&game);
        if (!grid.count || grid.count > TANK_GRID_LINES) return 27;
        for (i = 0; i < grid.count; ++i) {
            line = &grid.line[i];
            if (line->x0 < 0 || line->x0 > 318 ||
                line->x1 < 0 || line->x1 > 318 ||
                line->y0 < TANK_FLOOR_TOP || line->y1 > 255 ||
                line->y0 > line->y1) return 28;
        }
        game.x = 16000; game.z = -16000;
        if (!check_seeds(&game)) return 25;
        game.x = -16000; game.z = 16000;
        if (!check_seeds(&game)) return 25;
    }
    held = TankKeyDecode(0,serial_byte(0x4c));
    held = TankKeyDecode(held,serial_byte(0x4f));
    held = TankKeyDecode(held,serial_byte(0x40));
    if (held != (TANK_UP|TANK_LEFT|TANK_FIRE)) return 30;
    held = TankKeyDecode(held,serial_byte(0xcc));
    if (held != (TANK_LEFT|TANK_FIRE)) return 31;
    held = TankKeyDecode(held,serial_byte(0xc0));
    held = TankKeyDecode(held,serial_byte(0xcf));
    if (held) return 32;
    held = TankKeyDecode(0,serial_byte(0x4d));
    held = TankKeyDecode(held,serial_byte(0x4e));
    held = TankKeyDecode(held,serial_byte(0x45));
    if (held != (TANK_DOWN|TANK_RIGHT|TANK_QUIT)) return 33;
    if (TankKeyDecode(held,serial_byte(0xf9))) return 34;
    held = TankKeyDecode(held,serial_byte(0x42));
    if (!(held & TANK_FLOOR_TOGGLE)) return 35;
    held = TankKeyDecode(held,serial_byte(0xc2));
    if (held & TANK_FLOOR_TOGGLE) return 36;
    held = TankKeyDecode(0,serial_byte(0x23));
    if (!(held & TANK_FLOOR_DOTS_TOGGLE)) return 37;
    held = TankKeyDecode(held,serial_byte(0xa3));
    if (held & TANK_FLOOR_DOTS_TOGGLE) return 38;
    held = TankKeyDecode(0,serial_byte(0x35));
    if (!(held & TANK_BUILDINGS_TOGGLE)) return 39;
    held = TankKeyDecode(held,serial_byte(0xb5));
    if (held & TANK_BUILDINGS_TOGGLE) return 40;

    translation.x = 0; translation.y = -24; translation.z = 220;
    for (angle = 0; angle < M3D_ANGLE_UNITS; ++angle) {
        M3DRotation(&rotation,0,angle,0);
        if (!R3DPrepare(&TankMesh,&rotation,&translation,&view,0,0,&frame))
            return 41;
        if (!frame.visible_count) return 42;
        for (i = 1; i < frame.visible_count; ++i)
            if (frame.face_depth[i-1] < frame.face_depth[i]) return 43;
    }
    if (!TankBlocked(0,680L*16,32) || TankBlocked(0,0,32)) return 50;
    if (!TankPathBlocked(0,620L*16,0,740L*16,0) ||
        TankPathBlocked(0,0,0,480L*16,0)) return 51;
    TankReset(&game);
    game.x = 0; game.z = 663L*16; /* wall radius stops the next step */
    TankTick(&game,TANK_UP);
    if (game.z != 663L*16) return 52;
    TankReset(&game);
    game.shot[0].x = 0; game.shot[0].z = 663L*16;
    game.shot[0].vz = 192; game.shot[0].life = 20;
    game.shot[0].wall_time = TANK_SIMULATION_MILLISECONDS;
    TankTick(&game,0);
    if (game.shot[0].life) return 53;
    TankReset(&game);
    game.x = 100L*16;
    for (i = 0; i < 9; ++i) TankTick(&game,0);
    if (game.enemy[0].aim_x != 0 || game.enemy[0].angle != 256) return 54;
    TankTick(&game,0);
    if (game.enemy[0].aim_x != 0) return 55;
    /* Level one retains its initial target for 1.6 seconds instead of
     * tracking a moving player on every 200 ms planner pass. */
    for (i = 10; i < 79; ++i) TankTick(&game,0);
    if (game.enemy[0].aim_x != 0) return 63;
    TankTick(&game,0);
    if (game.enemy[0].aim_x != game.x) return 64;
    /* Planning is now expressed as a 200 ms interval.  Force a plan, then
     * verify that its continuous 50 Hz turn changes the heading. */
    game.enemy[0].think_delay = 0;
    old_angle = game.enemy[0].angle;
    TankTick(&game,0);
    if (game.enemy[0].angle == old_angle) return 57;
    TankReset(&game);
    game.x = -160L*16; game.z = 500L*16;
    game.enemy[0].x = -160L*16; game.enemy[0].z = 0; game.enemy[0].angle = 0;
    game.enemy[0].aim_delay = 0; game.enemy[0].reload_delay = 60000;
    for (i = 0; i < 1600; ++i) {
        TankTick(&game,0);
        if (TankBlocked(game.enemy[0].x,game.enemy[0].z,44)) return 58;
        if (!game.enemy[0].detour && game.enemy[0].z > 260L*16) break;
    }
    if (i == 1600) return 59;
    TankReset(&game);
    /* Level one is a one-tank hunt. Its optional Super Cache starts locked
     * behind three destructible walls. */
    if (TankMission(&game) != TANK_MISSION_HUNT ||
        !TankWallDestructible(0) || !TankWallDestructible(1) ||
        !TankWallDestructible(2) || TankWallDestructible(3) ||
        !game.objective[0].active ||
        game.objective[0].type != TANK_OBJECTIVE_SUPER) return 60;
    game.x=game.objective[0].x;
    game.z=game.objective[0].z;
    TankTick(&game,0);
    if (!game.objective[0].active || game.shield || game.rapid_reload)
        return 61;
    /* The optional cache must open after one cache wall falls, even on the
     * BREACH mission where its separate scenery gate is still standing. */
    TankReset(&game);
    game.level=3;
    game.level_transition=TANK_SIMULATION_MILLISECONDS;
    TankTick(&game,0);
    for (i=0; i<TANK_WALL_HITS; ++i) {
        game.shot[0].life=TANK_SIMULATION_MILLISECONDS;
        game.shot[0].wall_time=TANK_SIMULATION_MILLISECONDS;
        game.shot[0].wall_building=0;
        game.shot[0].owner=0;
        TankTick(&game,0);
    }
    if (TankWallActive(0)) return 65;
    game.x=game.objective[1].x;
    game.z=game.objective[1].z;
    TankTick(&game,0);
    if (game.objective[1].active || !game.shield || !game.rapid_reload)
        return 66;
    puts("Tank, floor, controls, campaign objectives and sound-event tests passed.");
    return 0;
}
