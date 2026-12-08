#include <exec/types.h>
#include <exec/memory.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>
#include "hw.h"
#include "video.h"
#include "blitter.h"
#include "render3d.h"
#include "tank_game.h"
#include "tank_floor.h"
#include "tank_keys.h"
#include "tank_sound.h"

#include "tank_model.h"
#include "tank_tri_clip.h"
#include "tank_fast3d.h"
#include "tank_blit_queue.h"
#include "tank_wargames_font.h"

/* Colour 0 is the empty sky/checker square; colour 1 is the mid-grey fill. */
#define TANK_GRADIENT_STEPS VIDEO_GRADIENT_STEPS
#define TANK_DEPTH 3
#define DASHBOARD_DEPTH 2

typedef struct FrameRateStats {
    ULONG previous_ticks;
    UWORD refresh_hz;
    /* Frames per second times ten, preserving useful A500 variation. */
    UWORD lowest;
    UWORD highest;
    ULONG samples;
    UWORD active;
} FrameRateStats;

/* This uses the same CIA field counter as gameplay timing.  It is only a
 * post-run aggregate: no E-clock reads, no timer.device calls and no extra
 * interrupts are introduced into the rendering path. */
typedef struct TankRenderProfile {
    ULONG floor_cpu, floor_wait;
    ULONG atlas_cpu, atlas_wait;
    ULONG composite_wait, effects_cpu, hud_wait, status_cpu;
    ULONG game_cpu, swap_wait;
    ULONG render_total, frame_total;
    ULONG peak_floor_cpu, peak_floor_wait;
    ULONG peak_atlas_cpu, peak_atlas_wait, peak_composite_wait;
    ULONG peak_hud_wait, peak_status_cpu, peak_render_total;
    ULONG peak_game_cpu, peak_swap_wait, peak_frame_total;
    ULONG samples, game_samples, swap_samples, frame_samples;
    UWORD floor_jobs, atlas_jobs, composite_jobs, hud_jobs;
} TankRenderProfile;

static const View3D view = {TANK_VIEW_WIDTH,TANK_VIEW_HEIGHT,
                             TANK_VIEW_WIDTH/2,TANK_HORIZON-TANK_VIEW_TOP,
                             TANK_FOCAL,16};

#define DASHBOARD_ROWS 86
#define DASHBOARD_TOP (DEMO_HEIGHT-DASHBOARD_ROWS)
#define DASHBOARD_BODY_BYTES (DASHBOARD_ROWS*DASHBOARD_DEPTH*DEMO_ROW_BYTES)
#define TANK_SCORE_FILE "tank_score.dat"
#define TANK_SCORE_MAGIC 0x54414e4bUL
#define TANK_SCORE_MASK 0x5a5a5a5aUL

/* The status strip belongs to each display buffer.  Redraw only when its
 * text changes: the bitmap font is intentionally CPU-rendered and is much
 * more expensive than the three integer comparisons below. */
static ULONG status_score[2];
static ULONG status_high_score[2];
static UWORD status_level[2];
static UWORD status_valid[2];

typedef struct TankHighScoreFile {
    ULONG magic;
    ULONG score;
    ULONG check;
} TankHighScoreFile;

/* This tiny file is deliberately independent of machine state.  The check
 * rejects a partial write or an unrelated file without needing DOS calls in
 * the direct-display loop. */
static ULONG load_high_score(void)
{
    TankHighScoreFile record;
    FILE *file;

    file=fopen(TANK_SCORE_FILE,"rb");
    if (file == 0)
        return 0;
    if (fread(&record,1,sizeof(record),file) != sizeof(record) ||
        record.magic != TANK_SCORE_MAGIC ||
        record.check != (record.magic ^ record.score ^ TANK_SCORE_MASK)) {
        fclose(file);
        return 0;
    }
    fclose(file);
    return record.score;
}

static BOOL save_high_score(ULONG score)
{
    TankHighScoreFile record;
    FILE *file;

    record.magic=TANK_SCORE_MAGIC;
    record.score=score;
    record.check=record.magic ^ record.score ^ TANK_SCORE_MASK;
    file=fopen(TANK_SCORE_FILE,"wb");
    if (file == 0)
        return FALSE;
    if (fwrite(&record,1,sizeof(record),file) != sizeof(record)) {
        fclose(file);
        return FALSE;
    }
    fclose(file);
    return TRUE;
}

static void score_digits(char *text, ULONG score)
{
    UWORD digit;
    UWORD i;

    if (score > 999999UL)
        score=999999UL;
    for (i=0; i<6; ++i) {
        digit=(UWORD)(score % 10UL);
        text[5-i]=(char)('0'+digit);
        score/=10UL;
    }
    text[6]=0;
}

/* The game owns CIA-A while it polls the keyboard.  Read the free-running
 * TOD field counter directly, rather than entering timer.device once per
 * frame while task switching is forbidden. */
static void frame_rate_start(FrameRateStats *stats, TankBlitQueue *queue)
{
    if (stats == 0 || queue == 0)
        return;
    stats->previous_ticks=TankBlitQueueClock(queue);
    stats->refresh_hz=TankBlitQueueClockRate(queue);
    if (stats->refresh_hz == 0)
        stats->refresh_hz=50;
    stats->lowest=0;
    stats->highest=0;
    stats->samples=0;
    stats->active=1;
}

static void frame_rate_sample(FrameRateStats *stats, TankBlitQueue *queue)
{
    ULONG now;
    ULONG ticks;
    UWORD fps;

    if (stats == 0 || queue == 0 || !stats->active)
        return;
    now=TankBlitQueueClock(queue);
    ticks=(now-stats->previous_ticks)&0x00ffffffUL;
    /* Match the game-time guard for a transient backwards 8520 TOD read. */
    if (ticks > 0x007fffffUL)
        return;
    stats->previous_ticks=now;
    if (ticks == 0)
        return;
    fps=(UWORD)(((ULONG)stats->refresh_hz*10UL+(ticks>>1))/ticks);
    if (fps == 0)
        fps=1;
    if (stats->samples == 0 || fps < stats->lowest)
        stats->lowest=fps;
    if (stats->samples == 0 || fps > stats->highest)
        stats->highest=fps;
    ++stats->samples;
}

static ULONG profile_delta(ULONG end, ULONG start)
{
    ULONG elapsed;

    elapsed=(end-start)&0x00ffffffUL;
    return elapsed > 0x007fffffUL ? 0 : elapsed;
}

static ULONG profile_elapsed(TankBlitQueue *queue, ULONG start)
{
    return profile_delta(TankBlitQueueClock(queue),start);
}

static void profile_jobs(UWORD *maximum, const TankBlitQueue *queue)
{
    if (maximum != 0 && queue != 0 && queue->submitted_count > *maximum)
        *maximum=queue->submitted_count;
}

static void profile_peak(ULONG *peak, ULONG ticks)
{
    if (peak != 0 && ticks > *peak)
        *peak=ticks;
}

static ULONG profile_milliseconds(ULONG ticks, ULONG samples, UWORD rate)
{
    if (samples == 0 || rate == 0)
        return 0;
    return (ticks*1000UL)/(samples*rate);
}

/* The generated dashboard ILBM is deliberately uncompressed and has a
 * fixed two-plane 320x86 BODY.  Read it before display takeover: DOS file
 * I/O may Wait(), so it must never run while Forbid()/Disable() are held. */
static BOOL load_dashboard(UBYTE *body)
{
    FILE *file;
    UWORD row;
    UWORD plane;
    ULONG offset;

    if (body == 0) return FALSE;
    file = fopen("tank_dashboard.iff", "rb");
    if (file == 0) return FALSE;
    /* FORM/ILBM + BMHD + CMAP + BODY header in our generated asset. */
    if (fseek(file,68L,0) != 0) { fclose(file); return FALSE; }
    for (row = 0; row < DASHBOARD_ROWS; ++row)
        for (plane = 0; plane < DASHBOARD_DEPTH; ++plane) {
            offset=((ULONG)row*DASHBOARD_DEPTH+plane)*DEMO_ROW_BYTES;
            if (fread(body+offset,1,DEMO_ROW_BYTES,file) !=
                DEMO_ROW_BYTES) {
                fclose(file);
                return FALSE;
            }
        }
    fclose(file);
    return TRUE;
}

static void install_dashboard(DemoVideo *video, const UBYTE *body)
{
    UWORD row;
    UWORD plane;
    ULONG source_offset;
    ULONG target_offset;

    if (video == 0 || body == 0) return;
    for (row=0; row<DASHBOARD_ROWS; ++row)
        for (plane=0; plane<DASHBOARD_DEPTH; ++plane) {
            source_offset=((ULONG)row*DASHBOARD_DEPTH+plane)*DEMO_ROW_BYTES;
            target_offset=(ULONG)(DASHBOARD_TOP+row)*DEMO_ROW_BYTES;
            memcpy(video->planes[plane]+target_offset,
                   body+source_offset,DEMO_ROW_BYTES);
            memcpy(video->display_planes[plane]+target_offset,
                   body+source_offset,DEMO_ROW_BYTES);
        }
}

static const VideoGradient tank_gradient[TANK_GRADIENT_STEPS] = {
    /* 24 Copper steps: deep blue through a warm sunset to yellow above
     * the row-84 horizon.  The upper rows remain available for later UI.
     * Deliberately no cyan/light blue. */
    /* Pen 1 is white throughout the title band and playfield. */
    {4,0x002,0xfff}, {8,0x003,0xfff}, {12,0x004,0xfff},
    {16,0x005,0xfff}, {20,0x006,0xfff}, {24,0x106,0xfff},
    {28,0x206,0xfff}, {32,0x306,0xfff}, {36,0x406,0xfff},
    {40,0x506,0xfff}, {44,0x606,0xfff}, {48,0x706,0xfff},
    {52,0x806,0xfff}, {56,0x906,0xfff}, {60,0xa05,0xfff},
    {64,0xb04,0xfff}, {68,0xc03,0xfff}, {72,0xd02,0xfff},
    {76,0xf12,0xfff}, {79,0xf32,0xfff}, {81,0xf62,0xfff},
    {82,0xf82,0xfff}, {83,0xfa2,0xfff}, {TANK_HORIZON,0xff0,0xfff},
    /* Grey floor background with a bright-white grid/checker pen. */
    {TANK_HORIZON+1,0x000,0xfff}, {TANK_HORIZON+3,0x000,0xfff},
    {TANK_HORIZON+5,0x000,0xfff}, {TANK_HORIZON+7,0x111,0xfff},
    {TANK_HORIZON+11,0x111,0xfff}, {TANK_HORIZON+15,0x222,0xfff},
    {TANK_HORIZON+19,0x222,0xfff}, {TANK_HORIZON+23,0x333,0xfff},
    {TANK_HORIZON+27,0x333,0xfff}, {TANK_HORIZON+31,0x444,0xfff},
    {TANK_HORIZON+35,0x444,0xfff}, {TANK_HORIZON+39,0x555,0xfff},
    {TANK_HORIZON+43,0x555,0xfff}, {TANK_HORIZON+47,0x666,0xfff},
    {TANK_HORIZON+51,0x666,0xfff}, {TANK_HORIZON+55,0x777,0xfff},
    {TANK_HORIZON+59,0x777,0xfff}, {TANK_HORIZON+63,0x888,0xfff},
    {TANK_HORIZON+67,0x888,0xfff}, {TANK_HORIZON+71,0x999,0xfff},
    {TANK_HORIZON+75,0x999,0xfff}, {TANK_HORIZON+79,0xaaa,0xfff},
    {TANK_VIEW_BOTTOM-1,0xaaa,0xfff},
    /* Change all colours at the exact gameplay/dashboard bitmap boundary. */
    {DASHBOARD_TOP,0x000,0x030}
};

static void tank_palette(DemoVideo *video)
{
    static const UWORD colours[8] = {
        /* Pen 1 is the title/status ink before the first Copper WAIT.
           The playfield gradient changes it back to grey below row 24. */
        0x000, 0xfff, 0x004, 0x009,
        0x400, 0x900, 0x040, 0x090
    };
    volatile UWORD *copper;
    UWORD i, reg;
    /* Patch the existing colour moves once; no extra planes or Copper work. */
    copper = video->copper;
    for (i = 0; i+1 < video->copper_words; i += 2) {
        reg = copper[i];
        if (reg == 0xffff) break;
        if (reg >= COLOR00 && reg <= COLOR00+14 && !(reg & 1))
            copper[i+1] = colours[(reg-COLOR00)/2];
    }
    /* These writes execute only below the final Copper gradient row. */
    VideoSetDashboardPalette(video,0x000,0x777,0xbbb,0xfff);
}

static void tank_wire_palette(DemoVideo *video)
{
    volatile UWORD *copper;
    UWORD i;

    /* Rebuild all palette state first. This prevents a prior performance
       pass from leaving a modified colour move in the dashboard region. */
    tank_palette(video);
    VideoSetGradient(video,tank_gradient,TANK_GRADIENT_STEPS);
    VideoSetDashboardPalette(video,0x000,0x777,0xbbb,0xfff);
    /* Performance mode displays only plane 0 in the playfield.  Force pen
     * 1 green, so the floor, objects, shells and HUD use two colours total.
     * Do not scan the whole Copper list: the dashboard has its own palette
     * moves after the final gradient wait. */
    copper = video->copper;
    for (i=0; i+1<video->gradient_offset; i+=2)
        if (copper[i] == COLOR00 + 2)
            copper[i+1] = 0x0f0;
    /* All but the final gradient row are part of the game view.  The last
       one is the Copper hand-off to the two-plane dashboard. */
    for (i=0; i+1<TANK_GRADIENT_STEPS; ++i)
        copper[video->gradient_offset+i*6+5] = 0x0f0;
    VideoSetDashboardPalette(video,0x000,0x777,0xbbb,0xfff);
}

/* Align an individual text field for the byte-oriented font clear. */
static void clear_status_field(DemoVideo *video, WORD x, WORD y,
                               UWORD width)
{
    WORD first;
    WORD last;

    first=(WORD)(x&~7);
    last=(WORD)((x+(WORD)width+7)&~7);
    TankWargamesClear(video->planes,TANK_DEPTH,first,y,
                       (UWORD)(last-first),TANK_WARGAMES_HEIGHT);
}

/* The status strip is outside the 3D clear.  Its labels are static once a
 * back buffer has been initialized; score changes repaint only six digits,
 * avoiding a large CPU bitmap-font spike at every kill. */
static void draw_status(DemoVideo *video, const TankGame *game,
                        ULONG high_score, UWORD buffer)
{
    char score[7];
    char high[7];
    char level[8];
    UWORD score_label_width;
    UWORD high_label_width;
    UWORD digits_width;
    UWORD level_width;
    WORD y;
    WORD level_x;
    WORD score_x;
    WORD score_value_x;
    WORD high_x;
    WORD high_value_x;
    WORD gap_left;
    WORD gap_right;

    if (video == 0 || game == 0 || buffer > 1) return;
    if (status_valid[buffer] && status_score[buffer] == game->score &&
        status_high_score[buffer] == high_score &&
        status_level[buffer] == game->level)
        return;
    /* Keep this in the reserved top frame rather than in the 3D viewport.
       The former NTSC placement started at source row 16 and reached row 26,
       which is the first row cleared by the 3D frame; the last glyph row
       therefore vanished every frame.  Row 15..25 is wholly outside the
       32..287 by 26..169 game rectangle on both PAL and NTSC. */
    y=(WORD)(TANK_VIEW_TOP-TANK_WARGAMES_HEIGHT);
    score_digits(score,game->score);
    score_digits(high,high_score);
    score_x=(WORD)(TANK_VIEW_LEFT+4);
    score_label_width=TankWargamesWidth("SCORE ");
    high_label_width=TankWargamesWidth("HI ");
    /* All score fields reserve the widest six-digit text.  Fixed positions
       keep labels and the level tag stable when narrow glyphs replace wide
       ones, and make a small, aligned clear sufficient for an update. */
    digits_width=TankWargamesWidth("000000");
    score_value_x=(WORD)(score_x+score_label_width);
    high_x=(WORD)(TANK_VIEW_RIGHT-high_label_width-digits_width-4);
    high_value_x=(WORD)(high_x+high_label_width);
    strcpy(level,"LEVEL 1");
    level[6]=(char)('0'+game->level);
    level_width=TankWargamesWidth(level);
    gap_left=(WORD)(score_value_x+digits_width+4);
    gap_right=(WORD)(high_x-4);
    level_x=(WORD)(gap_left+(gap_right-gap_left-level_width)/2);

    if (!status_valid[buffer]) {
        TankWargamesClear(video->planes,TANK_DEPTH,TANK_VIEW_LEFT,y,
                           TANK_VIEW_WIDTH,TANK_WARGAMES_HEIGHT);
        TankWargamesDraw(video->planes,TANK_DEPTH,score_x,y,"SCORE ",1);
        TankWargamesDraw(video->planes,TANK_DEPTH,high_x,y,"HI ",1);
        TankWargamesDraw(video->planes,TANK_DEPTH,score_value_x,y,score,1);
        TankWargamesDraw(video->planes,TANK_DEPTH,high_value_x,y,high,1);
        if (gap_right-gap_left >= (WORD)level_width)
            TankWargamesDraw(video->planes,TANK_DEPTH,level_x,y,level,1);
    } else {
        if (status_score[buffer] != game->score) {
            clear_status_field(video,score_value_x,y,digits_width);
            TankWargamesDraw(video->planes,TANK_DEPTH,score_value_x,y,
                              score,1);
        }
        if (status_high_score[buffer] != high_score) {
            clear_status_field(video,high_value_x,y,digits_width);
            TankWargamesDraw(video->planes,TANK_DEPTH,high_value_x,y,
                              high,1);
        }
        if (status_level[buffer] != game->level &&
            gap_right-gap_left >= (WORD)level_width) {
            clear_status_field(video,level_x,y,level_width);
            TankWargamesDraw(video->planes,TANK_DEPTH,level_x,y,level,1);
        }
    }
    status_score[buffer]=game->score;
    status_high_score[buffer]=high_score;
    status_level[buffer]=game->level;
    status_valid[buffer]=1;
}

#define SCENE_SOURCE_FACES (18*TANK_ENEMIES+TANK_BUILDINGS+6*TANK_SHOTS+TANK_PICKUPS+5*TANK_OBJECTIVES)
/* A clipped building quad can be split around its face centre into four
 * triangles, rather than two edge-spanning triangles. */
#define SCENE_FACES (2*(TANK_TRI_CLIP_MAX-2)*(SCENE_SOURCE_FACES+2*TANK_BUILDINGS))
#define TANK_SCENE_OBJECTS (TANK_BUILDINGS+TANK_ENEMIES+TANK_SHOTS+TANK_PICKUPS+TANK_OBJECTIVES)
/* The distant LOD omits each tank's upper detail.  Keep it beyond the
 * normal 560..800-unit stand-off range so component colours remain visible. */
#define TANK_SIMPLE_DISTANCE 840
#define SHELL_CUBE_DISTANCE 260
#define TANK_EDGE_CACHE_FACES 256
#define TANK_EXPLOSION_SOURCES (TANK_ENEMIES+TANK_BUILDINGS+TANK_OBJECTIVES)
#define TANK_STIPPLE_NONE 0
#define TANK_STIPPLE_85 1
#define TANK_STIPPLE_70 2
#define TANK_STIPPLE_50 3
#define TANK_STIPPLE_30 4
#define TANK_STIPPLE_15 5
/* Tank hull radius plus a small projection safety margin. */
#define TANK_VIEW_CULL_RADIUS 64

static LONG shift_toward_zero(LONG value, UWORD bits)
{
    if (value < 0)
        return -((-value) >> bits);
    return value >> bits;
}

typedef struct SceneFace {
    WORD xy[8];
    LONG depth;
    UWORD pen;
    UWORD stipple;
    UBYTE count;
    BlitWordRect screen_bounds;
    BlitWordRect atlas_bounds;
} SceneFace;

/* Faces are still sorted within an object.  When object rectangles do not
 * meet on screen, rendering those sorted groups by object depth avoids the
 * much larger all-face quicksort. */
typedef struct SceneObject {
    UWORD first_face;
    UWORD face_count;
    LONG depth_sum;
    LONG depth;
    WORD min_x;
    WORD max_x;
    WORD min_y;
    WORD max_y;
} SceneObject;

typedef struct FloorGridCache {
    LONG x, z;
    UWORD angle;
    UWORD filled;
    UWORD valid;
} FloorGridCache;

typedef struct TankWork {
    TankGame game;
    ULONG high_score;
    TankRenderProfile profile;
    Frame3D frame;
    TankGrid floor_grid[2];
    FloorGridCache floor_cache[2];
    UWORD floor_grid_current;
    TankKeys keys;
    TankSound sound;
    WORD top[2], bottom[2];
    WORD floor_top[2];
    UWORD filled_floor, tab_held;
    UWORD dots_floor, f_held;
    UWORD performance_mode, performance_held;
    UWORD buildings_wireframe, b_held;
    WORD dashboard_speed[2];
    UWORD dashboard_health[2], dashboard_reload[2];
    UWORD dashboard_valid[2];
    WORD dashboard_radar_x[2][TANK_ENEMIES];
    WORD dashboard_radar_y[2][TANK_ENEMIES];
    WORD dashboard_pickup_x[2][TANK_PICKUPS];
    WORD dashboard_pickup_y[2][TANK_PICKUPS];
    WORD dashboard_objective_x[2][TANK_OBJECTIVES];
    WORD dashboard_objective_y[2][TANK_OBJECTIVES];
    UBYTE dashboard_objective_type[2][TANK_OBJECTIVES];
    /* One small Chip-RAM seed source per immutable command list.  The
     * filled-floor OR job reads this while its list runs, so the CPU must
     * never reuse it for the next frame. */
    UWORD *floor_seed[2];
    UBYTE floor_seeds[TANK_FLOOR_ROWS];
    TankCachedLine floor_edge_cache[TANK_GRID_LINES];
    /* Scratch storage belongs in the Fast RAM work block.  Keeping these
     * arrays off the small SAS/C task stack avoids overwriting allocator
     * metadata when an explosion is drawn. */
    WORD explosion_x[TANK_EXPLOSION_SOURCES][64];
    WORD explosion_y[TANK_EXPLOSION_SOURCES][64];
    UBYTE explosion_pen[TANK_EXPLOSION_SOURCES][64];
    UWORD explosion_count[TANK_EXPLOSION_SOURCES];
    SceneFace face[SCENE_FACES];
    UWORD face_order[SCENE_FACES];
    UWORD face_order_temp[SCENE_FACES];
    SceneObject object[TANK_SCENE_OBJECTS];
    UWORD object_order[TANK_SCENE_OBJECTS];
    /* The worst-case clipped-face count is large.  This array used to be
     * an 8K+ automatic in the packed-face path, which could overrun the
     * normal SAS/C CLI stack and corrupt Exec's memory-list headers. */
    BlitWordRect atlas_strip[SCENE_FACES];
    TankBlitQueue blit_queue;
    /* Creation-order cache covers walls, enemy tanks, shells and clipped
     * triangles. Endpoint comparison makes slot reuse self-invalidating. */
    TankCachedLine edge_cache[TANK_EDGE_CACHE_FACES][4];
    UWORD face_count;
    UWORD object_count;
    UWORD active_object;
    WORD camera_sine;
    WORD camera_cosine;
    WORD scene_top;
    WORD scene_bottom;
} TankWork;

static BOOL allocate_floor_seeds(TankWork *work)
{
    UWORD slot;

    for (slot=0; slot<2; ++slot) {
        work->floor_seed[slot]=(UWORD *)AllocMem(
            (ULONG)TANK_FLOOR_ROWS*sizeof(UWORD),MEMF_CHIP|MEMF_CLEAR);
        if (work->floor_seed[slot] == 0) {
            while (slot) {
                --slot;
                FreeMem(work->floor_seed[slot],
                        (ULONG)TANK_FLOOR_ROWS*sizeof(UWORD));
                work->floor_seed[slot]=0;
            }
            return FALSE;
        }
    }
    return TRUE;
}

static void free_floor_seeds(TankWork *work)
{
    UWORD slot;
    if (work == 0) return;
    for (slot=0; slot<2; ++slot)
        if (work->floor_seed[slot]) {
            FreeMem(work->floor_seed[slot],
                    (ULONG)TANK_FLOOR_ROWS*sizeof(UWORD));
            work->floor_seed[slot]=0;
        }
}

/* All gameplay objects share the player's fixed-height, yaw-only camera for
 * a frame.  Cache its two lookup values instead of looking them up per
 * object, shell, or explosion origin. */
static void tank_camera(TankWork *work, WORD x, WORD y, WORD z, Vec3D *point)
{
    TankCameraPrepared(&work->game,x,y,z,work->camera_sine,
                       work->camera_cosine,point);
}

/* The fast projector works in the compact viewport's local coordinates.
 * Keep all raster destinations in the native 320-pixel bitmap coordinates. */
static BOOL tank_project_point(const Vec3D *point, Point3D *screen)
{
    if (!TankProjectPoint(point,&view,screen))
        return FALSE;
    screen->x=(WORD)(screen->x+TANK_VIEW_LEFT);
    screen->y=(WORD)(screen->y+TANK_VIEW_TOP);
    return TRUE;
}

static void tank_offset_frame(Frame3D *frame)
{
    UWORD vertex;

    for (vertex=0; vertex<frame->mesh->vertex_count; ++vertex)
        if (frame->projected[vertex]) {
            frame->screen[vertex].x=(WORD)(frame->screen[vertex].x+
                                             TANK_VIEW_LEFT);
            frame->screen[vertex].y=(WORD)(frame->screen[vertex].y+
                                             TANK_VIEW_TOP);
        }
}

/* Reject a full tank before its vertex cache, projection and face setup.
 * The horizontal view is approximately |x| <= z.  The old 192-unit margin
 * admitted an invisible tank for a large part of its approach. */
static BOOL tank_object_outside_view(const Vec3D *translation)
{
    if (translation->z + TANK_VIEW_CULL_RADIUS < 16 ||
        translation->z - TANK_VIEW_CULL_RADIUS > 900 ||
        translation->x > translation->z + TANK_VIEW_CULL_RADIUS ||
        -translation->x > translation->z + TANK_VIEW_CULL_RADIUS)
        return TRUE;
    return FALSE;
}

static BOOL add_scene_face(TankWork *work, const WORD *xy, UWORD count,
                           LONG depth, UWORD pen, UWORD stipple)
{
    SceneFace *dest;
    SceneObject *object;
    LONG area;
    UWORD index;
    UWORD previous;
    WORD min_x;
    WORD max_x;
    WORD min_y;
    WORD max_y;

    if (count < 3 || count > 4 || work->face_count >= SCENE_FACES)
        return FALSE;
    dest = &work->face[work->face_count];
    area = 0;
    min_x = max_x = xy[0];
    min_y = max_y = xy[1];
    previous = count - 1;
    for (index = 0; index < count; ++index) {
        area += (LONG)xy[previous * 2] * xy[index * 2 + 1]
              - (LONG)xy[index * 2] * xy[previous * 2 + 1];
        if (xy[index*2] < min_x) min_x = xy[index*2];
        if (xy[index*2] > max_x) max_x = xy[index*2];
        if (xy[index*2+1] < min_y) min_y = xy[index*2+1];
        if (xy[index*2+1] > max_y) max_y = xy[index*2+1];
        dest->xy[index*2] = xy[index*2];
        dest->xy[index*2+1] = xy[index*2+1];
        previous = index;
    }
    if (area <= 0)
        return TRUE;
    if (min_x < TANK_VIEW_LEFT || max_x >= TANK_VIEW_RIGHT ||
        min_y < TANK_VIEW_TOP || max_y >= TANK_VIEW_BOTTOM)
        return FALSE;

    index = work->face_count;
    dest->depth = depth;
    dest->pen = pen;
    dest->stipple = stipple;
    dest->count = (UBYTE)count;
    dest->screen_bounds.first_word = (UWORD)min_x >> 4;
    dest->screen_bounds.width_words = ((UWORD)max_x >> 4) -
                                      dest->screen_bounds.first_word + 1;
    dest->screen_bounds.top = (UWORD)min_y;
    dest->screen_bounds.height = (UWORD)(max_y-min_y+1);
    if (min_y < work->scene_top) work->scene_top = min_y;
    if (max_y > work->scene_bottom) work->scene_bottom = max_y;
    if (work->active_object < TANK_SCENE_OBJECTS) {
        object = &work->object[work->active_object];
        ++object->face_count;
        object->depth_sum += depth;
        if (min_x < object->min_x) object->min_x = min_x;
        if (max_x > object->max_x) object->max_x = max_x;
        if (min_y < object->min_y) object->min_y = min_y;
        if (max_y > object->max_y) object->max_y = max_y;
    }
    work->face_order[index] = index;
    ++work->face_count;
    return TRUE;
}

static void scene_object_begin(TankWork *work)
{
    SceneObject *object;

    work->active_object = work->object_count;
    if (work->active_object >= TANK_SCENE_OBJECTS)
        return;
    object = &work->object[work->active_object];
    object->first_face = work->face_count;
    object->face_count = 0;
    object->depth_sum = 0;
    object->depth = 0;
    object->min_x = 320;
    object->max_x = -1;
    object->min_y = TANK_VIEW_BOTTOM;
    object->max_y = -1;
}

static void scene_object_finish(TankWork *work)
{
    SceneObject *object;

    if (work->active_object >= TANK_SCENE_OBJECTS)
        return;
    object = &work->object[work->active_object];
    if (object->face_count) {
        object->depth = object->depth_sum / object->face_count;
        ++work->object_count;
    }
    work->active_object = TANK_SCENE_OBJECTS;
}

static void sort_faces(TankWork *work, WORD first, WORD last)
{
    WORD low;
    WORD high;
    UWORD temporary;
    LONG pivot;

    low = first;
    high = last;
    pivot = work->face[work->face_order[(first + last) / 2]].depth;
    do {
        while (work->face[work->face_order[low]].depth > pivot)
            ++low;
        while (work->face[work->face_order[high]].depth < pivot)
            --high;
        if (low <= high) {
            temporary = work->face_order[low];
            work->face_order[low] = work->face_order[high];
            work->face_order[high] = temporary;
            ++low;
            --high;
        }
    } while (low <= high);
    if (first < high)
        sort_faces(work, first, high);
    if (low < last)
        sort_faces(work, low, last);
}

static BOOL scene_objects_overlap(const SceneObject *first,
                                  const SceneObject *second)
{
    if (first->max_x < second->min_x || second->max_x < first->min_x)
        return FALSE;
    if (first->max_y < second->min_y || second->max_y < first->min_y)
        return FALSE;
    return TRUE;
}

static void sort_scene_objects(TankWork *work)
{
    UWORD i;
    UWORD j;
    UWORD value;

    for (i = 0; i < work->object_count; ++i)
        work->object_order[i] = i;
    for (i = 1; i < work->object_count; ++i) {
        value = work->object_order[i];
        j = i;
        while (j && work->object[work->object_order[j-1]].depth <
                    work->object[value].depth) {
            work->object_order[j] = work->object_order[j-1];
            --j;
        }
        work->object_order[j] = value;
    }
}

static void order_scene_faces(TankWork *work)
{
    UWORD first;
    UWORD second;
    UWORD object;
    UWORD face;
    UWORD output;
    SceneObject *entry;

    for (first = 0; first < work->object_count; ++first)
        for (second = (UWORD)(first + 1); second < work->object_count;
             ++second)
            if (scene_objects_overlap(&work->object[first],
                                      &work->object[second])) {
                sort_faces(work, 0, (WORD)(work->face_count - 1));
                return;
            }

    for (object = 0; object < work->object_count; ++object) {
        entry = &work->object[object];
        if (entry->face_count > 1)
            sort_faces(work, (WORD)entry->first_face,
                       (WORD)(entry->first_face + entry->face_count - 1));
    }
    sort_scene_objects(work);
    output = 0;
    for (object = 0; object < work->object_count; ++object) {
        entry = &work->object[work->object_order[object]];
        for (face = 0; face < entry->face_count; ++face)
            work->face_order_temp[output++] =
                work->face_order[entry->first_face + face];
    }
    for (face = 0; face < output; ++face)
        work->face_order[face] = work->face_order_temp[face];
}

static BOOL add_scene_triangle(TankWork *work, const TankTri *triangle,
                               UWORD stipple)
{
    return add_scene_face(work, triangle->xy, 3, triangle->depth,
                          triangle->pen, stipple);
}

static BOOL add_visible_face(TankWork *work, const Face3D *source,
                             const Frame3D *frame, UWORD stipple)
{
    WORD xy[8];
    LONG depth;
    UWORD index;
    UWORD vertex;

    depth = 0;
    for (index = 0; index < source->count; ++index) {
        vertex = source->vertex[index];
        xy[index * 2] = frame->screen[vertex].x;
        xy[index * 2 + 1] = frame->screen[vertex].y;
        depth += frame->camera[vertex].z;
    }
    depth /= source->count;
    return add_scene_face(work, xy, source->count, depth, source->pen,
                          stipple);
}

static BOOL add_camera_triangle(TankWork *work, const Vec3D *a,
                                const Vec3D *b, const Vec3D *c, UWORD pen,
                                UWORD stipple)
{
    TankTri triangles[TANK_TRI_CLIP_MAX - 2];
    UWORD triangle_count;
    UWORD triangle;

    if (!TankClipTriangle(a, b, c, &view, pen, triangles,
                          TANK_TRI_CLIP_MAX - 2, &triangle_count))
        return FALSE;
    for (triangle = 0; triangle < triangle_count; ++triangle) {
        triangles[triangle].xy[0]=(WORD)(triangles[triangle].xy[0]+TANK_VIEW_LEFT);
        triangles[triangle].xy[2]=(WORD)(triangles[triangle].xy[2]+TANK_VIEW_LEFT);
        triangles[triangle].xy[4]=(WORD)(triangles[triangle].xy[4]+TANK_VIEW_LEFT);
        triangles[triangle].xy[1]=(WORD)(triangles[triangle].xy[1]+TANK_VIEW_TOP);
        triangles[triangle].xy[3]=(WORD)(triangles[triangle].xy[3]+TANK_VIEW_TOP);
        triangles[triangle].xy[5]=(WORD)(triangles[triangle].xy[5]+TANK_VIEW_TOP);
        if (!add_scene_triangle(work, &triangles[triangle],stipple))
            return FALSE;
    }
    return TRUE;
}

/* Optional game-specific culler for upright, yaw-only models.  Walls use
 * only the ground-plane X/Z normal; horizontal surfaces retain the Y test.
 * Other games continue to use the full culling path in render3d.c. */
static BOOL tank_face_faces_camera(const Frame3D *frame, const Face3D *face)
{
    const Vec3D *a;
    const Vec3D *b;
    const Vec3D *c;
    LONG abx;
    LONG aby;
    LONG abz;
    LONG acx;
    LONG acy;
    LONG acz;
    LONG nx;
    LONG nz;
    LONG facing;

    a = &frame->camera[face->vertex[0]];
    b = &frame->camera[face->vertex[1]];
    c = &frame->camera[face->vertex[2]];
    abx = b->x - a->x;
    aby = b->y - a->y;
    abz = b->z - a->z;
    acx = c->x - a->x;
    acy = c->y - a->y;
    acz = c->z - a->z;

    /* A horizontal face has one shared height.  Its normal is Y-only. */
    if (a->y == b->y && a->y == c->y) {
        facing = (abz * acx - abx * acz) * a->y;
        return facing < 0;
    }

    nx = aby * acz - abz * acy;
    nz = abx * acy - aby * acx;
    facing = nx * a->x + nz * a->z;
    return facing < 0;
}

static BOOL add_prepared_face(TankWork *work, const Face3D *source,
                              UWORD midpoint_split, UWORD stipple)
{
    UWORD vertex;
    UWORD triangle;
    BOOL projected;
    Vec3D midpoint;
    LONG midpoint_x;
    LONG midpoint_y;
    LONG midpoint_z;

    if (!tank_face_faces_camera(&work->frame, source))
        return TRUE;
    projected = TRUE;
    for (vertex = 0; vertex < source->count; ++vertex)
        if (!work->frame.projected[source->vertex[vertex]])
            projected = FALSE;
    if (projected)
        return add_visible_face(work, source, &work->frame,stipple);
    if (midpoint_split && source->count == 4) {
        /* The transformed face centre is exact for an upright planar quad.
         * Its four short fan triangles clip to much smaller blit bounds than
         * the original diagonal split when a building meets a screen edge. */
        midpoint_x = midpoint_y = midpoint_z = 0;
        for (vertex = 0; vertex < 4; ++vertex) {
            midpoint_x += work->frame.camera[source->vertex[vertex]].x;
            midpoint_y += work->frame.camera[source->vertex[vertex]].y;
            midpoint_z += work->frame.camera[source->vertex[vertex]].z;
        }
        midpoint.x = (WORD)shift_toward_zero(midpoint_x,2);
        midpoint.y = (WORD)shift_toward_zero(midpoint_y,2);
        midpoint.z = (WORD)shift_toward_zero(midpoint_z,2);
        for (vertex = 0; vertex < 4; ++vertex) {
            triangle = (vertex + 1) & 3;
            if (!add_camera_triangle(work,
                    &work->frame.camera[source->vertex[vertex]],
                    &work->frame.camera[source->vertex[triangle]],
                    &midpoint, source->pen,stipple))
                return FALSE;
        }
        return TRUE;
    }
    for (triangle = 1; triangle + 1 < source->count; ++triangle)
        if (!add_camera_triangle(work,
                &work->frame.camera[source->vertex[0]],
                &work->frame.camera[source->vertex[triangle]],
                &work->frame.camera[source->vertex[triangle + 1]],
                source->pen,stipple))
            return FALSE;
    return TRUE;
}

/* Each tank-game mesh is one or more upright cuboids with consecutive face
 * groups: bottom/top, z-/z+, x-/x+.  Select a sole candidate per opposite
 * pair before face assembly; the final culler handles edge-on candidates. */
static BOOL add_cuboid_faces(TankWork *work, const Mesh3D *mesh,
                             UWORD cuboid_count, LONG camera_x,
                             LONG camera_y, LONG camera_z)
{
    UWORD cuboid;
    UWORD base;
    UWORD face_index;

    for (cuboid = 0; cuboid < cuboid_count; ++cuboid) {
        base = cuboid * 6;
        face_index = camera_y >= 0 ? base + 1 : base;
        if (!add_prepared_face(work, &mesh->faces[face_index],0,
                               TANK_STIPPLE_NONE))
            return FALSE;
        face_index = camera_z >= 0 ? base + 3 : base + 2;
        if (!add_prepared_face(work, &mesh->faces[face_index],0,
                               TANK_STIPPLE_NONE))
            return FALSE;
        face_index = camera_x >= 0 ? base + 5 : base + 4;
        if (!add_prepared_face(work, &mesh->faces[face_index],0,
                               TANK_STIPPLE_NONE))
            return FALSE;
    }
    return TRUE;
}

/* A pyramid does not have cuboid-style opposite face pairs: depending on
 * viewpoint, several sloping facets may be visible together.  Submit its
 * complete small face list; the existing yaw-only culler retains only the
 * outward-facing triangles before they enter the common atlas batch. */
static BOOL add_pyramid_faces(TankWork *work, const Mesh3D *mesh)
{
    UWORD face_index;

    for (face_index=0; face_index<mesh->face_count; ++face_index)
        if (!add_prepared_face(work,&mesh->faces[face_index],0,
                               TANK_STIPPLE_NONE))
            return FALSE;
    return TRUE;
}

/* A gate is solid until its first impact. Each surviving hit lowers the
 * density once; the fifth impact removes it and starts its debris burst. */
static UWORD wall_damage_stipple(UWORD hits_remaining)
{
    if (hits_remaining >= TANK_WALL_HITS) return TANK_STIPPLE_NONE;
    if (hits_remaining == 4) return TANK_STIPPLE_85;
    if (hits_remaining == 3) return TANK_STIPPLE_70;
    if (hits_remaining == 2) return TANK_STIPPLE_50;
    return TANK_STIPPLE_30;
}

static BOOL add_wall_faces(TankWork *work, const Mesh3D *mesh,
                           UWORD stipple, BOOL destructible)
{
    Face3D face;
    UWORD face_index;
    UWORD vertex;
    UWORD face_stipple;
    WORD min_y;
    WORD max_y;

    for (face_index=0; face_index<mesh->face_count; ++face_index) {
        face=mesh->faces[face_index];
        face_stipple=stipple;
        /* Very sparse faces cannot convey useful shape below four scanlines.
         * Do this after projection so denser phases stay available. */
        if (face_stipple >= TANK_STIPPLE_30) {
            min_y=32767;
            max_y=-32767;
            for (vertex=0; vertex<face.count; ++vertex) {
                if (!work->frame.projected[face.vertex[vertex]]) break;
                if (work->frame.screen[face.vertex[vertex]].y < min_y)
                    min_y=work->frame.screen[face.vertex[vertex]].y;
                if (work->frame.screen[face.vertex[vertex]].y > max_y)
                    max_y=work->frame.screen[face.vertex[vertex]].y;
            }
            if (vertex == face.count && max_y-min_y < 4)
                continue;
        }
        if (!tank_face_faces_camera(&work->frame,&face))
            for (vertex=0; vertex<face.count; ++vertex)
                face.vertex[vertex]=mesh->faces[face_index].vertex[
                    face.count-1-vertex];
        if (destructible)
            /* Destructible gates are solid red initially, then the same red
               becomes progressively sparse after each hit. */
            face.pen=4;
        /* A single wall uses the hit-selected stipple without animation. */
        if (!add_prepared_face(work,&face,1,face_stipple)) return FALSE;
    }
    return TRUE;
}

static BOOL add_object(TankWork *work, const Mesh3D *mesh,
                       WORD x, WORD y, WORD z, UWORD angle,
                       UWORD wall_stipple, BOOL wall_destructible)
{
    Vec3D translation;
    WORD sine;
    WORD cosine;
    LONG camera_x;
    LONG camera_z;

    tank_camera(work, x, y, z, &translation);
    if (tank_object_outside_view(&translation))
        return TRUE;
    if (mesh == &TankMesh && translation.z > TANK_SIMPLE_DISTANCE)
        mesh = &TankFarMesh;
    else if (mesh == &TankFutureMesh && translation.z > TANK_SIMPLE_DISTANCE)
        mesh = &TankFutureFarMesh;
    angle = (angle - work->game.angle) & M3D_ANGLE_MASK;
    sine = M3DSin(angle);
    cosine = M3DCos(angle);
    if (!TankPrepareYaw(mesh, &translation, angle,
                        sine, cosine, &view,
                        &work->frame))
        return FALSE;
    tank_offset_frame(&work->frame);
    if (mesh == &TankWallMesh)
        return add_wall_faces(work,mesh,wall_stipple,wall_destructible);
    if (mesh == &TankFutureMesh || mesh == &TankFutureFarMesh ||
        mesh == &TankJammerMesh || mesh == &TankRelayMesh)
        return add_pyramid_faces(work,mesh);
    /* Camera position in the classic shell/cuboid local X/Z coordinates. */
    camera_x = -(LONG)cosine * translation.x +
               (LONG)sine * translation.z;
    camera_z = -(LONG)sine * translation.x -
               (LONG)cosine * translation.z;
    return add_cuboid_faces(work, mesh, mesh == &TankMesh ? 3 : 1, camera_x,
                            -(LONG)translation.y, camera_z);
}

/* SceneFace carries a numeric pattern selector.  New patterns can be added
 * here without encoding rendering state into either the pen or queue job. */
static const UBYTE *stipple_source(const DemoVideo *video, UWORD pattern)
{
    if (video == 0) return 0;
    if (pattern == TANK_STIPPLE_85) return video->stipple85;
    if (pattern == TANK_STIPPLE_70) return video->stipple70;
    if (pattern == TANK_STIPPLE_50) return video->stipple;
    if (pattern == TANK_STIPPLE_30) return video->stipple2;
    if (pattern == TANK_STIPPLE_15) return video->stipple15;
    return 0;
}

static BOOL add_shell(TankWork *work, const TankShot *shot)
{
    Vec3D point;
    Point3D screen;
    Vec3D fragment_point;
    Point3D fragment_screen;
    WORD xy[8];

    tank_camera(work, (WORD)shift_toward_zero(shot->x,4), 22,
                (WORD)shift_toward_zero(shot->z,4), &point);
    if (point.z > SHELL_CUBE_DISTANCE) {
        if (!tank_project_point(&point, &screen))
            return TRUE;
        if (screen.x < TANK_VIEW_LEFT+3 || screen.x >= TANK_VIEW_RIGHT-3 ||
            screen.y < TANK_VIEW_TOP+3 || screen.y >= TANK_VIEW_BOTTOM-3)
            return TRUE;
        xy[0] = screen.x;
        xy[1] = (WORD)(screen.y - 3);
        xy[2] = (WORD)(screen.x + 3);
        xy[3] = screen.y;
        xy[4] = screen.x;
        xy[5] = (WORD)(screen.y + 3);
        xy[6] = (WORD)(screen.x - 3);
        xy[7] = screen.y;
        return add_scene_face(work, xy, 4, point.z, 7,TANK_STIPPLE_NONE);
    }
    return add_object(work, &TankShellMesh,
                      (WORD)shift_toward_zero(shot->x,4),22,
                      (WORD)shift_toward_zero(shot->z,4),0,0,FALSE);
}

/* Pickups are one clipped, perspective-scaled world-space triangle each.
 * They enter the same face list, atlas packing and final queue as tanks. */
static BOOL add_pickup(TankWork *work, const TankPickup *pickup)
{
    Vec3D centre;
    Vec3D top;
    Vec3D right;
    Vec3D left;
    WORD width;
    WORD sine;
    UWORD pen;

    if (pickup == 0 || !pickup->active) return TRUE;
    tank_camera(work,(WORD)shift_toward_zero(pickup->x,4),12,
                (WORD)shift_toward_zero(pickup->z,4),&centre);
    if (centre.z < 8)
        return TRUE;
    sine=M3DSin(pickup->spin);
    if (sine < 0) sine=-sine;
    /* These are camera-space world units, not screen pixels: perspective
     * therefore makes a nearby rotating marker visibly larger. */
    width=(WORD)(8+shift_toward_zero((LONG)sine*10,14));
    pen=pickup->type == TANK_PICKUP_SHIELD ? 3 :
        (pickup->type == TANK_PICKUP_HEALTH ? 7 : 5);
    top=right=left=centre;
    top.y=(WORD)(top.y+24);
    right.x=(WORD)(right.x+width); right.y=(WORD)(right.y-9);
    left.x=(WORD)(left.x-width); left.y=(WORD)(left.y-9);
    return add_camera_triangle(work,&top,&right,&left,pen,TANK_STIPPLE_NONE);
}

/* Diamond mission markers share the queued triangle path.  The cache is
 * larger and cycles its three pickup colours, so it cannot be mistaken for
 * a normal timed triangle. */
static BOOL add_diamond_objective(TankWork *work,
                                  const TankObjective *objective,
                                  UWORD pen, WORD base_width)
{
    Vec3D centre;
    Vec3D top;
    Vec3D right;
    Vec3D bottom;
    Vec3D left;
    WORD width;
    WORD sine;

    tank_camera(work,(WORD)shift_toward_zero(objective->x,4),16,
                (WORD)shift_toward_zero(objective->z,4),&centre);
    if (centre.z < 8)
        return TRUE;
    sine=M3DSin(objective->spin);
    if (sine < 0) sine=-sine;
    width=(WORD)(base_width+shift_toward_zero((LONG)sine*7,14));
    top=right=bottom=left=centre;
    top.y=(WORD)(top.y+base_width+17);
    right.x=(WORD)(right.x+width);
    bottom.y=(WORD)(bottom.y-base_width-11);
    left.x=(WORD)(left.x-width);
    if (!add_camera_triangle(work,&top,&right,&bottom,pen,TANK_STIPPLE_NONE))
        return FALSE;
    return add_camera_triangle(work,&top,&bottom,&left,pen,TANK_STIPPLE_NONE);
}

static UWORD super_cache_pen(const TankObjective *objective)
{
    UWORD phase;

    phase=(objective->spin >> 7) & 3;
    if (phase == 0) return 3;       /* blue: shield */
    if (phase == 1) return 5;       /* red: rapid fire */
    if (phase == 2) return 7;       /* green: armour */
    return 5;
}

/* Mission markers use the same bounded scene path as pickups.  Beacons and
 * extraction are triangles; supplies are persistent diamonds; jammer/relay
 * hardware is a tiny fixed pylon whose silhouette reads at distance. */
static BOOL add_objective(TankWork *work, const TankObjective *objective)
{
    TankPickup marker;

    if (objective == 0 || !objective->active) return TRUE;
    if (objective->type == TANK_OBJECTIVE_SUPPLY)
        return add_diamond_objective(work,objective,1,9);
    if (objective->type == TANK_OBJECTIVE_SUPER)
        return add_diamond_objective(work,objective,
                                     super_cache_pen(objective),13);
    if (objective->type == TANK_OBJECTIVE_JAMMER)
        return add_object(work,&TankJammerMesh,
                          (WORD)shift_toward_zero(objective->x,4),0,
                          (WORD)shift_toward_zero(objective->z,4),
                          objective->spin,0,FALSE);
    if (objective->type == TANK_OBJECTIVE_RELAY ||
        objective->type == TANK_OBJECTIVE_CORE)
        return add_object(work,&TankRelayMesh,
                          (WORD)shift_toward_zero(objective->x,4),0,
                          (WORD)shift_toward_zero(objective->z,4),
                          objective->spin,0,FALSE);
    marker.x=objective->x;
    marker.z=objective->z;
    marker.spin=objective->spin;
    marker.respawn=marker.lifetime=0;
    marker.type=TANK_PICKUP_HEALTH;
    marker.active=1;
    return add_pickup(work,&marker);
}
static BOOL line(UBYTE *plane, TankWork *w, UWORD buffer,
                 WORD x0, WORD y0, WORD x1, WORD y1)
{
    if (y0 < w->top[buffer]) w->top[buffer] = y0;
    if (y1 < w->top[buffer]) w->top[buffer] = y1;
    if (y0 > w->bottom[buffer]) w->bottom[buffer] = y0;
    if (y1 > w->bottom[buffer]) w->bottom[buffer] = y1;
    return TankBlitQueueSolidLine(&w->blit_queue,plane,40,
                                  x0,y0,x1,y1);
}

static void pixel(DemoVideo *video, TankWork *work, UWORD buffer,
                  WORD x, WORD y, UWORD pen, UWORD performance_mode)
{
    UBYTE mask;
    UBYTE *address;
    ULONG offset;

    if (x < TANK_VIEW_LEFT || x >= TANK_VIEW_RIGHT ||
        y < TANK_VIEW_TOP || y >= TANK_VIEW_BOTTOM)
        return;
    if (y < work->top[buffer]) work->top[buffer] = y;
    if (y > work->bottom[buffer]) work->bottom[buffer] = y;
    if (y < work->floor_top[buffer]) work->floor_top[buffer] = y;
    mask = (UBYTE)(0x80 >> (x & 7));
    offset=40L*y+(x>>3);
    address=video->planes[0]+offset;
    if (pen&1) *address|=mask;
    else *address&=(UBYTE)~mask;
    if (!performance_mode) {
        address=video->planes[1]+offset;
        if (pen&2) *address|=mask;
        else *address&=(UBYTE)~mask;
        address=video->planes[2]+offset;
        if (pen&4) *address|=mask;
        else *address&=(UBYTE)~mask;
    }
}

static BOOL draw_wire_object(DemoVideo *video, TankWork *work, UWORD buffer,
                             const Mesh3D *mesh, WORD x, WORD y, WORD z,
                             UWORD angle)
{
    Vec3D translation;
    const Face3D *face;
    UBYTE edge_drawn[R3D_MAX_VERTICES][R3D_MAX_VERTICES / 8];
    UWORD index;
    UWORD face_index;
    UWORD vertex;
    UWORD previous;
    UBYTE a;
    UBYTE b;
    UBYTE temp;
    WORD sine;
    WORD cosine;

    tank_camera(work, x, y, z, &translation);
    if (tank_object_outside_view(&translation))
        return TRUE;
    angle = (angle - work->game.angle) & M3D_ANGLE_MASK;
    sine = M3DSin(angle);
    cosine = M3DCos(angle);
    if (!TankPrepareYaw(mesh, &translation, angle,
                        sine, cosine, &view,
                        &work->frame))
        return FALSE;
    tank_offset_frame(&work->frame);

    if (work->performance_mode || mesh == &TankWallMesh) {
        /* Performance mode has an explicit unique-edge list.  Drawing it
         * directly avoids all face culling and duplicate-edge bookkeeping. */
        for (index = 0; index < mesh->edge_count; ++index) {
            a = mesh->edges[index].a;
            b = mesh->edges[index].b;
            if (work->frame.projected[a] && work->frame.projected[b] &&
                !line(video->planes[0],work,buffer,
                      work->frame.screen[a].x, work->frame.screen[a].y,
                      work->frame.screen[b].x, work->frame.screen[b].y))
                return FALSE;
            if (!work->performance_mode && work->frame.projected[a] &&
                work->frame.projected[b]) {
                if (work->frame.screen[a].y < work->floor_top[buffer])
                    work->floor_top[buffer]=work->frame.screen[a].y;
                if (work->frame.screen[b].y < work->floor_top[buffer])
                    work->floor_top[buffer]=work->frame.screen[b].y;
                if (!line(video->planes[1],work,buffer,
                          work->frame.screen[a].x,work->frame.screen[a].y,
                          work->frame.screen[b].x,work->frame.screen[b].y))
                    return FALSE;
            }
        }
        return TRUE;
    }

    /* Retain only edges surrounding a face that faces the camera.  The small
     * vertex-pair bitmap suppresses a shared visible edge without searching
     * the mesh edge list, keeping this cheaper than its saved line blits. */
    for (index = 0; index < R3D_MAX_VERTICES; ++index)
        for (vertex = 0; vertex < R3D_MAX_VERTICES / 8; ++vertex)
            edge_drawn[index][vertex] = 0;
    for (face_index = 0; face_index < mesh->face_count; ++face_index) {
        face = &mesh->faces[face_index];
        if (!tank_face_faces_camera(&work->frame, face))
            continue;
        previous = face->count - 1;
        for (vertex = 0; vertex < face->count; ++vertex) {
            a = face->vertex[previous];
            b = face->vertex[vertex];
            if (a > b) {
                temp = a; a = b; b = temp;
            }
            if (work->frame.projected[a] && work->frame.projected[b] &&
                !(edge_drawn[a][b >> 3] & (1 << (b & 7)))) {
                edge_drawn[a][b >> 3] |= (1 << (b & 7));
                if (!line(video->planes[0],work,buffer,
                          work->frame.screen[a].x,work->frame.screen[a].y,
                          work->frame.screen[b].x,work->frame.screen[b].y))
                    return FALSE;
                if (!work->performance_mode) {
                    /* These light-green wires also occupy plane 1.  Extend
                     * its normal floor-clear range into the sky when needed. */
                    if (work->frame.screen[a].y < work->floor_top[buffer])
                        work->floor_top[buffer] = work->frame.screen[a].y;
                    if (work->frame.screen[b].y < work->floor_top[buffer])
                        work->floor_top[buffer] = work->frame.screen[b].y;
                    if (!line(video->planes[1],work,buffer,
                              work->frame.screen[a].x,
                              work->frame.screen[a].y,
                              work->frame.screen[b].x,
                              work->frame.screen[b].y))
                        return FALSE;
                }
            }
            previous = vertex;
        }
    }
    return TRUE;
}

static BOOL draw_wire_shell(DemoVideo *video, TankWork *work, UWORD buffer,
                            const TankShot *shot)
{
    Vec3D point;
    Point3D screen;

    tank_camera(work, (WORD)shift_toward_zero(shot->x,4), 22,
                (WORD)shift_toward_zero(shot->z,4), &point);
    if (point.z > SHELL_CUBE_DISTANCE) {
        if (!tank_project_point(&point, &screen))
            return TRUE;
        if (screen.x < TANK_VIEW_LEFT+3 || screen.x >= TANK_VIEW_RIGHT-3 ||
            screen.y < TANK_VIEW_TOP+3 || screen.y >= TANK_VIEW_BOTTOM-3)
            return TRUE;
        if (!line(video->planes[0],work,buffer,
                  screen.x,(WORD)(screen.y-3),
                  (WORD)(screen.x+3),screen.y) ||
            !line(video->planes[0],work,buffer,
                  (WORD)(screen.x+3),screen.y,
                  screen.x,(WORD)(screen.y+3)) ||
            !line(video->planes[0],work,buffer,
                  screen.x,(WORD)(screen.y+3),
                  (WORD)(screen.x-3),screen.y) ||
            !line(video->planes[0],work,buffer,
                  (WORD)(screen.x-3),screen.y,
                  screen.x,(WORD)(screen.y-3)))
            return FALSE;
        return TRUE;
    }
    return draw_wire_object(video,work,buffer,&TankShellMesh,
                            (WORD)shift_toward_zero(shot->x,4),22,
                            (WORD)shift_toward_zero(shot->z,4),0);
}

static void prepare_explosion(TankWork *work, WORD world_x, WORD world_y,
                              WORD world_z, UWORD remaining,
                              UWORD duration, UWORD source,
                              UWORD fragments)
{
    Vec3D fragment_point;
    Point3D fragment_screen;
    WORD x;
    WORD y;
    WORD rise;
    WORD dx;
    WORD dy;
    WORD radius[8];
    UWORD fragment;
    UWORD age;
    UWORD radius_index;
    UWORD visible_count;
    UWORD angle;
    UWORD index;
    ULONG base_q12;
    ULONG accumulated;

    work->explosion_count[source]=0;
    if (!remaining || duration == 0)
        return;

    age=remaining < duration ? (UWORD)(duration-remaining) : 0;
    /* The old phase>>4 advanced only once per 320 ms, leaving identical
     * pixels on many fast frames.  Q12 radii preserve its two-second spread
     * but advance at pixel resolution directly from elapsed milliseconds.
     * Factor 41/4096 is approximately 1/100. */
    base_q12=(ULONG)age*41UL;
    accumulated=base_q12+base_q12+2048UL;
    for (index=0; index<8; ++index) {
        radius[index]=(WORD)(accumulated>>12);
        accumulated+=base_q12;
    }
    rise=(WORD)(((ULONG)age*13UL)>>12);

    /* Project the common explosion origin and prepare every fragment while
     * the preceding scene blit is still active. */
    tank_camera(work, world_x, (WORD)(world_y + rise), world_z,
                &fragment_point);
    if (!tank_project_point(&fragment_point,&fragment_screen))
        return;
    visible_count = 0;
    for (fragment = 0; fragment < fragments; ++fragment) {
        angle = (fragment * 73 + fragment * fragment * 13) & M3D_ANGLE_MASK;
        radius_index=(UWORD)((fragment*37+11)&7);
        dx = (WORD)shift_toward_zero(
            (LONG)M3DSin(angle)*radius[radius_index],14);
        dy = (WORD)shift_toward_zero(
            (LONG)M3DCos(angle)*radius[radius_index],14);
        x = (WORD)(fragment_screen.x+dx);
        y = (WORD)(fragment_screen.y+dy);
        if (x < TANK_VIEW_LEFT || x >= TANK_VIEW_RIGHT ||
            y < TANK_VIEW_TOP || y >= TANK_VIEW_BOTTOM)
            continue;
        work->explosion_x[source][visible_count]=x;
        work->explosion_y[source][visible_count]=y;
        work->explosion_pen[source][visible_count]=
            (UBYTE)((fragment & 3)==1 ? 3 :
                    ((fragment & 3)==2 ? 2 : 1));
        ++visible_count;
    }
    work->explosion_count[source]=visible_count;
}

/* Walls and objective towers use the same direct-pixel debris path as tanks.
 * They are prepared while the atlas batch is active, then plotted only after
 * the final composite batch completes, so CPU and Blitter never contend for
 * the same display bytes. */
static void prepare_explosions(TankWork *work, const TankGame *game)
{
    UWORD i;

    for (i=0; i<TankEnemyCount(game); ++i)
        prepare_explosion(work,
            (WORD)shift_toward_zero(game->enemy[i].x,4),14,
            (WORD)shift_toward_zero(game->enemy[i].z,4),
            game->enemy[i].explode,TANK_EXPLOSION_MILLISECONDS,i,64);
    for (; i<TANK_ENEMIES; ++i)
        work->explosion_count[i]=0;
    for (i=0; i<TANK_BUILDINGS; ++i)
        prepare_explosion(work,TankBuildings[i].x,17,TankBuildings[i].z,
            game->wall_explode[i],TANK_WALL_EXPLOSION_MILLISECONDS,
            (UWORD)(TANK_ENEMIES+i),48);
    for (i=0; i<TANK_OBJECTIVES; ++i)
        prepare_explosion(work,
            (WORD)shift_toward_zero(game->objective[i].x,4),14,
            (WORD)shift_toward_zero(game->objective[i].z,4),
            game->objective_explode[i],TANK_EXPLOSION_MILLISECONDS,
            (UWORD)(TANK_ENEMIES+TANK_BUILDINGS+i),64);
}

static void draw_prepared_explosion(DemoVideo *video, TankWork *work,
                                    UWORD buffer, UWORD source,
                                    UWORD performance_mode)
{
    UWORD fragment;

    if (work->explosion_count[source] == 0)
        return;
    for (fragment=0; fragment<work->explosion_count[source]; ++fragment)
        pixel(video,work,buffer,work->explosion_x[source][fragment],
              work->explosion_y[source][fragment],
              work->explosion_pen[source][fragment],
              performance_mode);
}
/* The floor batch owns plane 0 until every queued boundary, seed and fill
 * completes.  The job entries contain all live coordinates, so Fast-RAM
 * scene preparation can proceed while the blitter consumes this list. */
static BOOL queue_floor_line(TankWork *work, UBYTE *plane,
                             const TankGridLine *g, UWORD index,
                             UWORD filled)
{
    if (!filled)
        return TankBlitQueueSolidLine(&work->blit_queue,plane,40,
                                      g->x0,g->y0,g->x1,g->y1);
    return TankBlitQueueLine(&work->blit_queue,
                             &work->floor_edge_cache[index],
                             plane,40,g->x0,g->y0,g->x1,g->y1,0,0,
                             BLIT_FILL_KEEP_TOP);
}

static BOOL queue_floor_batch(DemoVideo *video, TankWork *work,
                              UWORD list_slot)
{
    BlitWordRect bounds;
    TankGrid *grid;
    FloorGridCache *cache;
    TankGame floor_game;
    UWORD i;
    UWORD filled;
    UWORD *seed_words;

    TankBlitQueueReset(&work->blit_queue);
    bounds.first_word=TANK_VIEW_LEFT>>4;
    bounds.top=TANK_VIEW_TOP;
    bounds.width_words=TANK_VIEW_WIDTH>>4;
    bounds.height=TANK_VIEW_HEIGHT;
    /* Planes 1 and 2 are cleared once as performance mode starts, then
       the one-plane playfield needs only its plane-0 frame-start clear. */
    for (i=0; i<(work->performance_mode ? 1 : TANK_DEPTH); ++i)
        if (!TankBlitQueueClearRect(&work->blit_queue,video->planes[i],40,
                                    &bounds))
            return FALSE;
    if (work->dots_floor)
        return TRUE;

    filled=(UWORD)(work->filled_floor && !work->performance_mode);
    grid=&work->floor_grid[work->floor_grid_current];
    cache=&work->floor_cache[work->floor_grid_current];
    floor_game=work->game;
    /* Keep the seed parity in the same quantized coordinate system as the
     * cached line geometry. */
    if (cache->valid) {
        floor_game.x=cache->x;
        floor_game.z=cache->z;
        floor_game.angle=cache->angle;
    }
    for (i=0; i<grid->count; ++i)
        if (!queue_floor_line(work,video->planes[0],&grid->line[i],i,filled))
            return FALSE;
    if (filled) {
        TankFloorSeeds(work->floor_seeds,&floor_game);
        /* This source belongs to the command-list slot rather than the
         * shared atlas mask. The CPU may therefore prepare the next frame
         * while this list still reads its own seed words. */
        seed_words=work->floor_seed[list_slot];
        if (seed_words == 0)
            return FALSE;
        for (i=0; i<TANK_FLOOR_ROWS; ++i)
            seed_words[i]=(UWORD)work->floor_seeds[i];
        if (!TankBlitQueueOrWords(&work->blit_queue,seed_words,
                                  video->planes[0]+40L*TANK_FLOOR_TOP+
                                  ((TANK_VIEW_RIGHT-16)>>3),
                                  40,TANK_FLOOR_ROWS))
            return FALSE;
        bounds.first_word=TANK_VIEW_LEFT>>4;
        bounds.top=TANK_FLOOR_TOP;
        bounds.width_words=TANK_VIEW_WIDTH>>4;
        bounds.height=TANK_FLOOR_ROWS;
        if (!TankBlitQueueAreaFill(&work->blit_queue,video->planes[0],40,
                                   &bounds))
            return FALSE;
    }
    return TRUE;
}

/* The first phase deliberately starts as soon as the floor list is ready.
 * Its long clears and grid fill then overlap the Fast-RAM scene transforms. */
static BOOL start_floor_batch(DemoVideo *video, TankWork *work,
                              UWORD list_slot)
{
    if (!queue_floor_batch(video,work,list_slot))
        return FALSE;
    return TankBlitQueueStart(&work->blit_queue);
}

/* The perspective grid must follow every camera update.  The cache still
 * avoids duplicate preparation when the game state did not change. */
static void floor_grid_key(const TankGame *game, LONG *x, LONG *z,
                           UWORD *angle)
{
    *x=game->x;
    *z=game->z;
    *angle=game->angle;
}

static UWORD floor_grid_matches(const FloorGridCache *cache,
                                LONG x, LONG z, UWORD angle, UWORD filled)
{
    return cache->valid && cache->x == x && cache->z == z &&
           cache->angle == angle && cache->filled == filled;
}

/* Each floor grid is immutable once selected for a submitted batch.  The
 * other Fast-RAM slot can therefore be prepared while the packed atlas runs
 * without touching a job the interrupt dispatcher is consuming. */
static void prepare_floor_grid(TankWork *work, UWORD slot)
{
    FloorGridCache *cache;
    TankGame floor_game;
    LONG x;
    LONG z;
    UWORD angle;
    UWORD filled;

    if (work->dots_floor)
        return;
    filled=(UWORD)(work->filled_floor && !work->performance_mode);
    floor_grid_key(&work->game,&x,&z,&angle);
    cache=&work->floor_cache[slot];
    if (floor_grid_matches(cache,x,z,angle,filled))
        return;
    floor_game=work->game;
    floor_game.x=x;
    floor_game.z=z;
    floor_game.angle=angle;
    if (filled)
        TankFloorPrepareFill(&work->floor_grid[slot],&floor_game);
    else
        TankFloorPrepare(&work->floor_grid[slot],&floor_game);
    cache->x=x;
    cache->z=z;
    cache->angle=angle;
    cache->filled=filled;
    cache->valid=1;
}

static void select_floor_grid(TankWork *work)
{
    LONG x;
    LONG z;
    UWORD angle;
    UWORD filled;
    UWORD other;

    if (work->dots_floor)
        return;
    filled=(UWORD)(work->filled_floor && !work->performance_mode);
    floor_grid_key(&work->game,&x,&z,&angle);
    other=(UWORD)(work->floor_grid_current^1);
    if (floor_grid_matches(&work->floor_cache[work->floor_grid_current],
                           x,z,angle,filled))
        return;
    if (floor_grid_matches(&work->floor_cache[other],x,z,angle,filled)) {
        work->floor_grid_current=other;
        return;
    }
    prepare_floor_grid(work,work->floor_grid_current);
}

/* Atlas placement is independent of painter order. Pack the tallest faces
 * first, then the widest, to reduce shelf count and the fill jobs it causes.
 * face_order itself remains untouched for the final visible compositing. */
static void prepare_atlas_order(TankWork *work)
{
    SceneFace *best_face;
    SceneFace *candidate;
    UWORD i;
    UWORD j;
    UWORD best;
    UWORD temporary;

    for (i=0; i<work->face_count; ++i)
        work->face_order_temp[i]=work->face_order[i];
    for (i=0; i<work->face_count; ++i) {
        best=i;
        best_face=&work->face[work->face_order_temp[best]];
        for (j=(UWORD)(i+1); j<work->face_count; ++j) {
            candidate=&work->face[work->face_order_temp[j]];
            if (candidate->screen_bounds.height > best_face->screen_bounds.height ||
                (candidate->screen_bounds.height == best_face->screen_bounds.height &&
                 candidate->screen_bounds.width_words >
                 best_face->screen_bounds.width_words)) {
                best=j;
                best_face=candidate;
            }
        }
        if (best != i) {
            temporary=work->face_order_temp[i];
            work->face_order_temp[i]=work->face_order_temp[best];
            work->face_order_temp[best]=temporary;
        }
    }
}

/* Build every visible face in an isolated mask-atlas rectangle, fill only
 * its occupied shelves, then restore normal painter-order output. */
static BOOL queue_packed_faces(DemoVideo *video, TankWork *work)
{
    SceneFace *face;
    TankCachedLine temporary_cache;
    TankCachedLine *line_cache;
    UWORD cursor_word;
    UWORD cursor_y;
    UWORD row_height;
    UWORD i;
    UWORD j;
    UWORD strip_count;
    WORD shift_x;
    WORD shift_y;
    UWORD face_slot;

    cursor_word = 0;
    cursor_y = 0;
    row_height = 0;
    strip_count = 0;
    /* Clearing this full mask used to start a synchronous blit here, then
     * made QueueStart wait for it.  Put it first in the atlas batch so the
     * clear overlaps the Fast-RAM work below. */
    /* The mask is a full 320x256 plane and is never displayed.  Use the
     * dashboard-height rows as atlas scratch too; limiting this to the
     * 170-row playfield forced large nearby tanks into the synchronous
     * per-face fallback. */
    if (!TankBlitQueueClear(&work->blit_queue,video->mask,40,DEMO_HEIGHT))
        return FALSE;
    prepare_atlas_order(work);
    for (i = 0; i < work->face_count; ++i) {
        face = &work->face[work->face_order_temp[i]];
        /* One empty 16-pixel word separates neighbours in a shelf.  The
         * descending fill sees a clean zero region even at narrow tips. */
        if (cursor_word &&
            cursor_word + 1 + face->screen_bounds.width_words > 20) {
            if (strip_count >= SCENE_FACES)
                return FALSE;
            work->atlas_strip[strip_count].first_word = 0;
            work->atlas_strip[strip_count].top = cursor_y;
            work->atlas_strip[strip_count].width_words = cursor_word;
            work->atlas_strip[strip_count].height = row_height;
            ++strip_count;
            cursor_word = 0;
            cursor_y += row_height;
            row_height = 0;
        }
        if (cursor_word)
            ++cursor_word;
        if (cursor_y + face->screen_bounds.height > DEMO_HEIGHT)
            return FALSE;
        face->atlas_bounds.first_word = cursor_word;
        face->atlas_bounds.top = cursor_y;
        face->atlas_bounds.width_words = face->screen_bounds.width_words;
        face->atlas_bounds.height = face->screen_bounds.height;
        cursor_word += face->atlas_bounds.width_words;
        if (face->atlas_bounds.height > row_height)
            row_height = face->atlas_bounds.height;
        face_slot=(UWORD)(face-work->face);
        shift_x = (WORD)(((WORD)face->atlas_bounds.first_word -
                          (WORD)face->screen_bounds.first_word) * 16);
        shift_y = (WORD)(face->atlas_bounds.top - face->screen_bounds.top);
        for (j = 0; j < face->count; ++j) {
            UWORD previous;
            previous = j ? j - 1 : face->count - 1;
            if (face_slot < TANK_EDGE_CACHE_FACES)
                line_cache=&work->edge_cache[face_slot][j];
            else {
                memset(&temporary_cache,0,sizeof(temporary_cache));
                line_cache=&temporary_cache;
            }
            if (!TankBlitQueueLine(&work->blit_queue,line_cache,
                                   video->mask,40,
                                   face->xy[previous*2],
                                   face->xy[previous*2+1],
                                   face->xy[j*2],face->xy[j*2+1],
                                   shift_x,shift_y,BLIT_FILL_SKIP_TOP))
                return FALSE;
        }
        TankKeysPoll(&work->keys);
    }
    if (cursor_word == 0 || row_height == 0 || strip_count >= SCENE_FACES)
        return FALSE;
    work->atlas_strip[strip_count].first_word = 0;
    work->atlas_strip[strip_count].top = cursor_y;
    work->atlas_strip[strip_count].width_words = cursor_word;
    work->atlas_strip[strip_count].height = row_height;
    ++strip_count;
    /* The interrupt dispatcher changes mode after the final edge and fills
     * each occupied shelf without returning to the main renderer. */
    for (i = 0; i < strip_count; ++i)
        if (!TankBlitQueueAreaFill(&work->blit_queue,video->mask,40,
                                   &work->atlas_strip[i]))
            return FALSE;
    return TRUE;
}

/* A very close object can require more atlas rows than one mask contains.
 * Keep that exceptional case in one interrupt-driven dependency chain.
 * Each polygon uses only its screen bounds, and the next mask clear cannot
 * begin until the previous polygon has been composited in painter order. */
static BOOL queue_queued_faces(DemoVideo *video, TankWork *work)
{
    SceneFace *face;
    TankCachedLine temporary_cache;
    TankCachedLine *line_cache;
    UWORD i;
    UWORD j;
    UWORD previous;
    UWORD face_slot;
    UWORD jobs_needed;

    for (i=0; i<work->face_count; ++i) {
        face=&work->face[work->face_order[i]];
        jobs_needed=(UWORD)(face->count+5);
        if ((ULONG)TankBlitQueueBuildCount(&work->blit_queue)+jobs_needed >
            TANK_BLIT_QUEUE_CAPACITY)
            return FALSE;
        /* Reuse the screen-sized mask in strict painter order.  Each face's
         * clear, edges, fill and composite finish in the IRQ chain before
         * the following face clears that same mask rectangle. */
        if (!TankBlitQueueClearRect(&work->blit_queue,video->mask,40,
                                    &face->screen_bounds))
            return FALSE;
        face_slot=(UWORD)(face-work->face);
        for (j=0; j<face->count; ++j) {
            previous=j ? (UWORD)(j-1) : (UWORD)(face->count-1);
            if (face_slot < TANK_EDGE_CACHE_FACES)
                line_cache=&work->edge_cache[face_slot][j];
            else {
                memset(&temporary_cache,0,sizeof(temporary_cache));
                line_cache=&temporary_cache;
            }
            if (!TankBlitQueueLine(&work->blit_queue,line_cache,
                                   video->mask,40,
                                   face->xy[previous*2],
                                   face->xy[previous*2+1],
                                   face->xy[j*2],face->xy[j*2+1],
                                   0,0,BLIT_FILL_SKIP_TOP))
                return FALSE;
        }
        if (!TankBlitQueueAreaFill(&work->blit_queue,video->mask,40,
                                   &face->screen_bounds) ||
            !TankBlitQueueMaskPenAt(&work->blit_queue,video->planes,
                                    TANK_DEPTH,40,video->mask,40,
                                    stipple_source(video,face->stipple),
                                    &face->screen_bounds,
                                    &face->screen_bounds,
                                    face->pen,face->stipple))
            return FALSE;
        TankKeysPoll(&work->keys);
    }
    return TRUE;
}
static BOOL queue_hud_line(TankWork *work, UBYTE *plane,
                           WORD x0, WORD y0, WORD x1, WORD y1)
{
    return TankBlitQueueSolidLine(&work->blit_queue,plane,40,
                                  x0,y0,x1,y1);
}

static BOOL queue_hud(DemoVideo *video, TankWork *work)
{
    TankGame *g;
    UWORD i;
    WORD x;
    WORD hud_y;
    WORD play_top;

    g=&work->game;
    /* NTSC displays source rows 16..255 so that all 86 dashboard rows
     * remain visible.  Keep the upper status marks at the same visible
     * position by moving them below the cropped sky. */
    hud_y=(WORD)(TANK_VIEW_TOP+3+video->source_row_offset);
    play_top=(WORD)(TANK_VIEW_TOP+video->source_row_offset);
    if (!queue_hud_line(work,video->planes[0],150,TANK_HORIZON,156,TANK_HORIZON) ||
        !queue_hud_line(work,video->planes[0],164,TANK_HORIZON,170,TANK_HORIZON) ||
        !queue_hud_line(work,video->planes[0],160,TANK_HORIZON-10,160,TANK_HORIZON-4) ||
        !queue_hud_line(work,video->planes[0],160,TANK_HORIZON+4,160,TANK_HORIZON+10))
        return FALSE;
    for (i=0; i<g->enemy[0].health; ++i) {
        /* Three eight-pixel pips plus their gaps must remain inside the
         * cleared/redrawn 256-pixel playfield.  The old x=276 origin put
         * pips two and three at x=288 and x=300, beyond its right edge. */
        x=(WORD)(TANK_VIEW_RIGHT-40+i*12);
        if (!queue_hud_line(work,video->planes[0],x,hud_y,x+7,hud_y) ||
            !queue_hud_line(work,video->planes[0],x,hud_y+1,x+7,hud_y+1) ||
            !queue_hud_line(work,video->planes[0],x,hud_y+2,x+7,hud_y+2))
            return FALSE;
    }
    if (TankEnemyCount(g) == 2)
        for (i=0; i<g->enemy[1].health; ++i) {
            x=(WORD)(TANK_VIEW_RIGHT-40+i*12);
            if (!queue_hud_line(work,video->planes[0],x,hud_y+8,x+7,hud_y+8) ||
                !queue_hud_line(work,video->planes[0],x,hud_y+9,x+7,hud_y+9))
                return FALSE;
        }
    for (i=0; i<g->level; ++i)
        if (!queue_hud_line(work,video->planes[0],(WORD)(132+i*8),hud_y,
                            (WORD)(137+i*8),hud_y))
            return FALSE;
    if (g->flash || !g->health) {
        if (!queue_hud_line(work,video->planes[0],TANK_VIEW_LEFT,play_top,
                            TANK_VIEW_RIGHT-1,play_top) ||
            !queue_hud_line(work,video->planes[0],TANK_VIEW_LEFT,
                            TANK_VIEW_BOTTOM-1,TANK_VIEW_RIGHT-1,
                            TANK_VIEW_BOTTOM-1) ||
            !queue_hud_line(work,video->planes[0],TANK_VIEW_LEFT,play_top,
                            TANK_VIEW_LEFT,TANK_VIEW_BOTTOM-1) ||
            !queue_hud_line(work,video->planes[0],TANK_VIEW_RIGHT-1,play_top,
                            TANK_VIEW_RIGHT-1,TANK_VIEW_BOTTOM-1))
            return FALSE;
    }
    /* A pulsing diamond around the fixed sight is the shield's only visual
       cost: four very short final-batch lines, no world geometry. */
    if (g->shield && (g->shield & 0x0100)) {
        if (!queue_hud_line(work,video->planes[0],154,TANK_HORIZON-8,
                            160,TANK_HORIZON-14) ||
            !queue_hud_line(work,video->planes[0],160,TANK_HORIZON-14,
                            166,TANK_HORIZON-8) ||
            !queue_hud_line(work,video->planes[0],166,TANK_HORIZON-8,
                            160,TANK_HORIZON-2) ||
            !queue_hud_line(work,video->planes[0],160,TANK_HORIZON-2,
                            154,TANK_HORIZON-8))
            return FALSE;
    }
    if (!g->health) {
        if (!queue_hud_line(work,video->planes[0],140,44,180,84) ||
            !queue_hud_line(work,video->planes[0],140,84,180,44))
            return FALSE;
    }
    return TRUE;
}

static BOOL queue_packed_composites(DemoVideo *video, TankWork *work)
{
    SceneFace *face;
    UWORD i;

    for (i = 0; i < work->face_count; ++i) {
        face = &work->face[work->face_order[i]];
        if (!TankBlitQueueMaskPenAt(&work->blit_queue,video->planes,
                                    TANK_DEPTH,40,video->mask,40,
                                    stipple_source(video,face->stipple),
                                    &face->atlas_bounds,
                                    &face->screen_bounds,
                                face->pen,face->stipple))
            return FALSE;
        TankKeysPoll(&work->keys);
    }
    return TRUE;
}

/* A small, world-anchored field of dots.  The pattern is deliberately
 * sparse: it shows translation and yaw without the blitter work of the
 * checkerboard.  Its cell origin follows the player in coarse 128-unit
 * steps, so the dots remain fixed in the world between cell crossings. */
static void draw_floor_dots(DemoVideo *video, const TankGame *game)
{
    Vec3D point;
    Point3D screen;
    LONG player_x;
    LONG player_z;
    LONG base_x;
    LONG base_z;
    LONG world_x;
    LONG world_z;
    WORD sine;
    WORD cosine;
    WORD column;
    WORD row;
    UWORD pattern;
    UBYTE mask;
    ULONG offset;

    player_x = shift_toward_zero(game->x,4);
    player_z = shift_toward_zero(game->z,4);
    base_x = shift_toward_zero(player_x,7) * 128;
    base_z = shift_toward_zero(player_z,7) * 128;
    sine = M3DSin(game->angle);
    cosine = M3DCos(game->angle);
    for (row = -2; row <= 2; ++row) {
        for (column = -2; column <= 2; ++column) {
            pattern = (UWORD)((column + 2) * 37 + (row + 2) * 19);
            world_x = base_x + (LONG)column * 128 + (pattern & 31) - 16;
            world_z = base_z + (LONG)row * 128 + ((pattern >> 2) & 31) - 16;
            point.x = (WORD)shift_toward_zero(
                (world_x-player_x)*cosine-(world_z-player_z)*sine,14);
            point.z = (WORD)shift_toward_zero(
                (world_x-player_x)*sine+(world_z-player_z)*cosine,14);
            point.y = -24;
            if (point.z < 32 || point.z > 640 ||
            !tank_project_point(&point,&screen) ||
                screen.x < TANK_VIEW_LEFT || screen.x >= TANK_VIEW_RIGHT ||
                screen.y < TANK_FLOOR_TOP ||
                screen.y >= TANK_VIEW_BOTTOM)
                continue;
            mask = (UBYTE)(0x80 >> (screen.x & 7));
            offset = 40L * screen.y + (screen.x >> 3);
            /* White is pen 1.  Keeping the floor on plane 0 also leaves
             * the two colour planes free for real object colours. */
            video->planes[0][offset] |= mask;
        }
    }
}

static void dashboard_xor(DemoVideo *v, WORD x, WORD y)
{
    UBYTE m;
    if (x < 0 || x >= 320 || y < DASHBOARD_TOP || y >= 256) return;
    m = (UBYTE)(0x80 >> (x & 7));
    v->planes[0][40L*y+(x>>3)] ^= m;
    v->planes[1][40L*y+(x>>3)] ^= m;
}

static void dashboard_needle(DemoVideo *v, LONG speed)
{
    WORD x0, y0, x1, y1, dx, dy, sx, sy, e, q, needle_turn;
    UWORD angle;
    /* The input is in the game's native speed units.  This avoids losing
     * needle movement to the former 28-position display quantisation.
     * The yaw table has 1024 positions: 16384 forward units map to +256
     * (90 degrees), while 13104 reverse units map to -170 (about 60).
     */
    if (speed >= 0) {
        if (speed > 16384L) speed = 16384L;
        needle_turn = (WORD)(speed >> 6);
    } else {
        if (speed < -13104L) speed = -13104L;
        needle_turn = (WORD)-((-speed + 38L) / 77L);
    }
    angle = (UWORD)needle_turn & M3D_ANGLE_MASK;
    x0 = 60; y0 = 213;
    x1 = (WORD)(x0 + shift_toward_zero((LONG)M3DSin(angle)*20,14));
    y1 = (WORD)(y0 - shift_toward_zero((LONG)M3DCos(angle)*20,14));
    dx = x1 > x0 ? x1-x0 : x0-x1; sx = x0 < x1 ? 1 : -1;
    dy = y1 > y0 ? y0-y1 : y1-y0; sy = y0 < y1 ? 1 : -1; e = dx+dy;
    for (;;) { dashboard_xor(v,x0,y0); if (x0==x1 && y0==y1) break;
        q=2*e; if (q>=dy) { e+=dy; x0+=sx; } if (q<=dx) { e+=dx; y0+=sy; } }
}

static void dashboard_pip(DemoVideo *v, UWORD pip)
{
    WORD x;
    WORD y;
    for (y=0; y<5; ++y)
        for (x=0; x<7; ++x)
            dashboard_xor(v,(WORD)(238+pip*22+x),(WORD)(232+y));
}

static void dashboard_ready(DemoVideo *v)
{
    WORD x;
    WORD y;
    for (y=0; y<8; ++y)
        for (x=0; x<20; ++x)
            dashboard_xor(v,(WORD)(254+x),(WORD)(194+y));
}

static void dashboard_blip(DemoVideo *v, WORD x, WORD y)
{
    if (y < DASHBOARD_TOP)
        return;
    dashboard_xor(v,x,y);
    dashboard_xor(v,(WORD)(x+1),y);
}

/* The dashboard deliberately remains two-plane greyscale.  These compact
 * shapes distinguish the three coloured world pickups on its white radar:
 * point = shield, cross = armour, square = rapid reload. */
static void dashboard_pickup_blip(DemoVideo *v, WORD x, WORD y, UBYTE type)
{
    if (y < DASHBOARD_TOP)
        return;
    dashboard_xor(v,x,y);
    if (type == TANK_PICKUP_SHIELD)
        return;
    dashboard_xor(v,(WORD)(x+1),y);
    if (type == TANK_PICKUP_HEALTH) {
        dashboard_xor(v,x,(WORD)(y-1));
        dashboard_xor(v,x,(WORD)(y+1));
    } else {
        dashboard_xor(v,x,(WORD)(y+1));
        dashboard_xor(v,(WORD)(x+1),(WORD)(y+1));
    }
}

/* Objective shapes remain legible on the two-plane radar: a beacon is a
 * point, supplies/exits a small square, a Super Cache a five-dot glyph, the
 * jammer a horizontal emitter, and relays/core a cross.  These are XOR redraws. */
static void dashboard_objective_blip(DemoVideo *v, WORD x, WORD y, UBYTE type)
{
    if (y < DASHBOARD_TOP)
        return;
    dashboard_xor(v,x,y);
    if (type == TANK_OBJECTIVE_BEACON)
        return;
    if (type == TANK_OBJECTIVE_JAMMER) {
        dashboard_xor(v,(WORD)(x-1),y);
        dashboard_xor(v,(WORD)(x+1),y);
        return;
    }
    if (type == TANK_OBJECTIVE_SUPER) {
        /* Four points around a centre distinguish the cache from supplies,
         * exits and the ordinary pickup radar glyphs. */
        dashboard_xor(v,(WORD)(x-1),y);
        dashboard_xor(v,(WORD)(x+1),y);
        dashboard_xor(v,x,(WORD)(y-1));
        dashboard_xor(v,x,(WORD)(y+1));
        return;
    }
    dashboard_xor(v,(WORD)(x+1),y);
    if (type == TANK_OBJECTIVE_SUPPLY || type == TANK_OBJECTIVE_EXIT) {
        dashboard_xor(v,x,(WORD)(y+1));
        dashboard_xor(v,(WORD)(x+1),(WORD)(y+1));
        return;
    }
    dashboard_xor(v,x,(WORD)(y-1));
    dashboard_xor(v,x,(WORD)(y+1));
}
static void dashboard_update(DemoVideo *v, TankWork *w, UWORD buffer)
{
    LONG speed;
    WORD x;
    WORD y;
    WORD dx;
    WORD dz;
    WORD rx;
    WORD rz;
    WORD sn;
    WORD cs;
    WORD radar_x[TANK_ENEMIES];
    WORD radar_y[TANK_ENEMIES];
    WORD pickup_x[TANK_PICKUPS];
    WORD pickup_y[TANK_PICKUPS];
    WORD objective_x[TANK_OBJECTIVES];
    WORD objective_y[TANK_OBJECTIVES];
    UWORD i;
    UWORD ready;
    UWORD old_health;
    UWORD new_health;
    UWORD first;
    UWORD last;
    UWORD valid;

    speed=w->game.speed;
    ready=w->game.reload_delay == 0;
    new_health=w->game.health;
    sn=M3DSin(w->game.angle); cs=M3DCos(w->game.angle);
    for (i=0;i<TANK_ENEMIES;++i) {
        radar_x[i]=0;
        radar_y[i]=-1;
        if (!w->game.enemy[i].health) continue;
        /* The jammer leaves a short, repeating radar sweep.  The jammer
         * marker itself is still plotted below, so the countermeasure has a
         * visible cause rather than looking like a rendering fault. */
        if (TankRadarJammed(&w->game) && w->game.radar_sweep >= 180)
            continue;
        dx=(WORD)shift_toward_zero(
            w->game.enemy[i].x-w->game.x,4);
        dz=(WORD)shift_toward_zero(
            w->game.enemy[i].z-w->game.z,4);
        rx=(WORD)shift_toward_zero((LONG)dx*cs-(LONG)dz*sn,14);
        rz=(WORD)shift_toward_zero((LONG)dx*sn+(LONG)dz*cs,14);
        if (rx*rx+rz*rz > 1500L*1500) continue;
        x=(WORD)(160+rx*26/1500); y=(WORD)(213-rz*26/1500);
        radar_x[i]=x;
        radar_y[i]=y;
    }
    for (i=0; i<TANK_PICKUPS; ++i) {
        pickup_x[i]=0;
        pickup_y[i]=-1;
        if (!w->game.pickup[i].active) continue;
        dx=(WORD)shift_toward_zero(w->game.pickup[i].x-w->game.x,4);
        dz=(WORD)shift_toward_zero(w->game.pickup[i].z-w->game.z,4);
        rx=(WORD)shift_toward_zero((LONG)dx*cs-(LONG)dz*sn,14);
        rz=(WORD)shift_toward_zero((LONG)dx*sn+(LONG)dz*cs,14);
        if (rx*rx+rz*rz > 1500L*1500) continue;
        pickup_x[i]=(WORD)(160+rx*26/1500);
        pickup_y[i]=(WORD)(213-rz*26/1500);
    }
    for (i=0; i<TANK_OBJECTIVES; ++i) {
        objective_x[i]=0;
        objective_y[i]=-1;
        if (!w->game.objective[i].active) continue;
        dx=(WORD)shift_toward_zero(w->game.objective[i].x-w->game.x,4);
        dz=(WORD)shift_toward_zero(w->game.objective[i].z-w->game.z,4);
        rx=(WORD)shift_toward_zero((LONG)dx*cs-(LONG)dz*sn,14);
        rz=(WORD)shift_toward_zero((LONG)dx*sn+(LONG)dz*cs,14);
        if (rx*rx+rz*rz > 1500L*1500) continue;
        objective_x[i]=(WORD)(160+rx*26/1500);
        objective_y[i]=(WORD)(213-rz*26/1500);
    }

    valid=w->dashboard_valid[buffer];
    if (!valid || w->dashboard_speed[buffer] != (WORD)speed) {
        if (valid) dashboard_needle(v,w->dashboard_speed[buffer]);
        dashboard_needle(v,speed);
    }
    old_health=valid ? w->dashboard_health[buffer] : 0;
    if (old_health != new_health) {
        first=old_health < new_health ? old_health : new_health;
        last=old_health > new_health ? old_health : new_health;
        for (i=first; i<last; ++i)
            dashboard_pip(v,i);
    }
    if ((!valid && ready) ||
        (valid && w->dashboard_reload[buffer] != ready))
        dashboard_ready(v);
    for (i=0; i<TANK_ENEMIES; ++i) {
        if (!valid || w->dashboard_radar_x[buffer][i] != radar_x[i] ||
            w->dashboard_radar_y[buffer][i] != radar_y[i]) {
            if (valid)
                dashboard_blip(v,w->dashboard_radar_x[buffer][i],
                               w->dashboard_radar_y[buffer][i]);
            dashboard_blip(v,radar_x[i],radar_y[i]);
        }
        w->dashboard_radar_x[buffer][i]=radar_x[i];
        w->dashboard_radar_y[buffer][i]=radar_y[i];
    }
    for (i=0; i<TANK_PICKUPS; ++i) {
        if (!valid || w->dashboard_pickup_x[buffer][i] != pickup_x[i] ||
            w->dashboard_pickup_y[buffer][i] != pickup_y[i]) {
            if (valid)
                dashboard_pickup_blip(v,w->dashboard_pickup_x[buffer][i],
                                      w->dashboard_pickup_y[buffer][i],
                                      w->game.pickup[i].type);
            dashboard_pickup_blip(v,pickup_x[i],pickup_y[i],
                                  w->game.pickup[i].type);
        }
        w->dashboard_pickup_x[buffer][i]=pickup_x[i];
        w->dashboard_pickup_y[buffer][i]=pickup_y[i];
    }
    for (i=0; i<TANK_OBJECTIVES; ++i) {
        if (!valid || w->dashboard_objective_x[buffer][i] != objective_x[i] ||
            w->dashboard_objective_y[buffer][i] != objective_y[i]) {
            if (valid)
                dashboard_objective_blip(v,w->dashboard_objective_x[buffer][i],
                                         w->dashboard_objective_y[buffer][i],
                                         w->dashboard_objective_type[buffer][i]);
            dashboard_objective_blip(v,objective_x[i],objective_y[i],
                                     w->game.objective[i].type);
        }
        w->dashboard_objective_x[buffer][i]=objective_x[i];
        w->dashboard_objective_y[buffer][i]=objective_y[i];
        w->dashboard_objective_type[buffer][i]=w->game.objective[i].type;
    }
    w->dashboard_speed[buffer]=(WORD)speed;
    w->dashboard_health[buffer]=new_health;
    w->dashboard_reload[buffer]=ready;
    w->dashboard_valid[buffer]=1;
}

static void draw_stars(UBYTE *plane, const TankGame *game)
{
    static const UWORD star_x[20] = {7,23,41,58,79,94,113,129,146,163,181,197,214,232,249,267,281,298,312,319};
    static const UBYTE star_y[20] = {8,31,17,29,12,35,25,33,19,36,7,30,28,14,32,22,34,10,35,27};
    UWORD i;
    WORD x;
    for (i = 0; i < 20; ++i) {
        /* The stars live only in the compact playfield.  The side artwork
         * is static, so it must never receive a frame-buffer pixel write. */
        x = (WORD)(star_x[i] - ((ULONG)game->angle * 5 >> 1));
        while (x < 0) x += TANK_VIEW_WIDTH;
        while (x >= TANK_VIEW_WIDTH) x -= TANK_VIEW_WIDTH;
        x = (WORD)(x + TANK_VIEW_LEFT);
        plane[40L*(star_y[i]+TANK_VIEW_TOP) + (x >> 3)] |=
            (UBYTE)(0x80 >> (x & 7));
    }
}

/* Hull shape communicates behaviour: cuboid classic/sentry tanks are direct
 * and deliberate; the wedge is the future, raider and command brain. */
static const Mesh3D *enemy_tank_mesh(const TankGame *game, UWORD enemy)
{
    UWORD type;
    type=enemy < TANK_ENEMIES ? game->enemy[enemy].type : 0;
    if (!type) type=TankEnemyType(game,enemy);
    return type == TANK_ENEMY_FUTURE || type == TANK_ENEMY_RAIDER ||
           type == TANK_ENEMY_COMMAND ? &TankFutureMesh : &TankMesh;
}

/* CPU-only solid-scene preparation.  It is deliberately separate from
 * raster output so it can run while a long clear blit is active. */
static BOOL prepare_scene_faces(TankWork *w)
{
    TankGame *g;
    UWORD i;

    g=&w->game;
    w->face_count=0;
    w->object_count=0;
    w->active_object=TANK_SCENE_OBJECTS;
    w->scene_top=TANK_VIEW_BOTTOM;
    w->scene_bottom=-1;
    if (!w->buildings_wireframe)
        for (i=0; i<TANK_BUILDINGS; ++i) {
            if (!TankWallActive(i)) continue;
            scene_object_begin(w);
            if (!add_object(w,&TankWallMesh,TankBuildings[i].x,0,
                            TankBuildings[i].z,TankBuildings[i].angle,
                            (TankWallDestructible(i) ?
                             wall_damage_stipple(TankWallHealth(i)) :
                             TANK_STIPPLE_NONE),
                            TankWallDestructible(i))) {
                scene_object_finish(w);
                return FALSE;
            }
            scene_object_finish(w);
            TankKeysPoll(&w->keys);
        }
    for (i=0; i<TankEnemyCount(g); ++i)
        if (g->enemy[i].health) {
            scene_object_begin(w);
            if (!add_object(w,enemy_tank_mesh(g,i),
                            (WORD)shift_toward_zero(g->enemy[i].x,4),0,
                            (WORD)shift_toward_zero(g->enemy[i].z,4),
                            g->enemy[i].angle,0,FALSE)) {
                scene_object_finish(w);
                return FALSE;
            }
            scene_object_finish(w);
        }
    for (i=0; i<TANK_SHOTS; ++i)
        if (g->shot[i].life) {
            scene_object_begin(w);
            if (!add_shell(w,&g->shot[i])) {
                scene_object_finish(w);
                return FALSE;
            }
            scene_object_finish(w);
        }
    for (i=0; i<TANK_PICKUPS; ++i)
        if (g->pickup[i].active) {
            scene_object_begin(w);
            if (!add_pickup(w,&g->pickup[i])) {
                scene_object_finish(w);
                return FALSE;
            }
            scene_object_finish(w);
        }
    for (i=0; i<TANK_OBJECTIVES; ++i)
        if (g->objective[i].active) {
            scene_object_begin(w);
            if (!add_objective(w,&g->objective[i])) {
                scene_object_finish(w);
                return FALSE;
            }
            scene_object_finish(w);
        }
    if (w->face_count>1)
        order_scene_faces(w);
    return TRUE;
}

/* Render the back buffer in deliberately short phases.  The A500 wins when
 * a long Blitter phase is started before the CPU work that does not depend
 * on it, rather than when every job is recorded before the first DMA cycle.
 *
 * Floor phase:  clears/floor while the CPU transforms and orders faces.
 * Atlas phase:  fills the private mask while the CPU prepares next-frame
 *               floor data, explosion positions and dashboard data.
 * Final phase:  composites faces.  Direct particle pixels follow only once
 *               these display-plane writes have completed. */
/* Build the last overlay list while an earlier phase owns the Blitter.  It
 * is deliberately not started until CPU particles are present underneath it. */
static BOOL queue_final_overlay(DemoVideo *video, TankWork *work,
                                UWORD buffer)
{
    UWORD i;

    TankBlitQueueReset(&work->blit_queue);
    if (!work->performance_mode && work->buildings_wireframe)
        for (i=0; i<TANK_BUILDINGS; ++i) {
            if (!TankWallActive(i)) continue;
            if (!draw_wire_object(video,work,buffer,&TankWallMesh,
                                  TankBuildings[i].x,0,TankBuildings[i].z,
                                  TankBuildings[i].angle))
                return FALSE;
        }
    return queue_hud(video,work);
}

/* The command lists are producer/consumer double buffered in Fast RAM.
 * The atlas itself stays single buffered: its clear/fill list completes
 * before the other list composites it, so no extra Chip RAM is required. */
static BOOL draw_frame_phased(DemoVideo *video, TankWork *work,
                              UWORD list_slot, UWORD buffer)
{
    TankGame *g;
    TankRenderProfile *profile;
    ULONG render_start;
    ULONG phase_start;
    ULONG cpu_done;
    ULONG profile_ticks;
    UWORD i;
    UWORD mark;
    UWORD packed;
    UWORD atlas_ready;
    UWORD composite_ready;
    UWORD final_ready;
    UWORD floor_slot;
    UWORD atlas_slot;
    UWORD final_slot;

    if (video == 0 || work == 0)
        return FALSE;
    floor_slot=(UWORD)(list_slot&1);
    atlas_slot=(UWORD)(floor_slot^1);
    g=&work->game;
    profile=&work->profile;
    render_start=TankBlitQueueClock(&work->blit_queue);
    work->camera_sine=M3DSin(g->angle);
    work->camera_cosine=M3DCos(g->angle);
    phase_start=TankBlitQueueClock(&work->blit_queue);
    select_floor_grid(work);
    if (!TankBlitQueueSelectBuild(&work->blit_queue,floor_slot) ||
        !start_floor_batch(video,work,floor_slot))
        return FALSE;
    profile_jobs(&profile->floor_jobs,&work->blit_queue);

    /* Build the atlas list while the floor list is consumed. */
    if (!work->performance_mode && !prepare_scene_faces(work))
        return FALSE;
    work->top[buffer]=TANK_VIEW_BOTTOM;
    work->bottom[buffer]=-1;
    work->floor_top[buffer]=work->performance_mode ? TANK_VIEW_TOP :
                                                     TANK_HORIZON+1;
    if (!work->performance_mode && work->scene_bottom >= work->scene_top) {
        work->top[buffer]=work->scene_top;
        work->bottom[buffer]=work->scene_bottom;
        if (work->scene_top < work->floor_top[buffer])
            work->floor_top[buffer]=work->scene_top;
    }

    packed=0;
    atlas_ready=0;
    composite_ready=0;
    final_ready=0;
    final_slot=floor_slot;
    if (!TankBlitQueueSelectBuild(&work->blit_queue,atlas_slot))
        return FALSE;
    TankBlitQueueReset(&work->blit_queue);
    if (work->performance_mode) {
        for (i=0; i<TANK_BUILDINGS; ++i) {
            if (!TankWallActive(i)) continue;
            if (!draw_wire_object(video,work,buffer,&TankWallMesh,
                                  TankBuildings[i].x,0,TankBuildings[i].z,
                                  TankBuildings[i].angle))
                return FALSE;
        }
        for (i=0; i<TankEnemyCount(g); ++i)
            if (g->enemy[i].health &&
                !draw_wire_object(video,work,buffer,enemy_tank_mesh(g,i),
                                  (WORD)shift_toward_zero(g->enemy[i].x,4),0,
                                  (WORD)shift_toward_zero(g->enemy[i].z,4),
                                  g->enemy[i].angle))
                return FALSE;
        for (i=0; i<TANK_SHOTS; ++i)
            if (g->shot[i].life &&
                !draw_wire_shell(video,work,buffer,&g->shot[i]))
                return FALSE;
        atlas_ready=TankBlitQueueBuildCount(&work->blit_queue);
    } else if (work->face_count) {
        mark=TankBlitQueueBuildCount(&work->blit_queue);
        if (queue_packed_faces(video,work))
            packed=1;
        else {
            TankBlitQueueRewind(&work->blit_queue,mark);
            if (!queue_queued_faces(video,work))
                return FALSE;
        }
        atlas_ready=TankBlitQueueBuildCount(&work->blit_queue);
    }
    cpu_done=TankBlitQueueClock(&work->blit_queue);
    TankBlitQueueWait(&work->blit_queue);
    profile_ticks=profile_delta(cpu_done,phase_start);
    profile->floor_cpu+=profile_ticks;
    profile_peak(&profile->peak_floor_cpu,profile_ticks);
    profile_ticks=profile_elapsed(&work->blit_queue,cpu_done);
    profile->floor_wait+=profile_ticks;
    profile_peak(&profile->peak_floor_wait,profile_ticks);

    /* The floor clear is complete before direct CPU pixel effects touch it. */
    phase_start=TankBlitQueueClock(&work->blit_queue);
    draw_stars(video->planes[0],g);
    if (work->dots_floor)
        draw_floor_dots(video,g);
    profile->effects_cpu+=profile_elapsed(&work->blit_queue,phase_start);

    if (atlas_ready) {
        phase_start=TankBlitQueueClock(&work->blit_queue);
        if (!TankBlitQueueSelectBuild(&work->blit_queue,atlas_slot) ||
            !TankBlitQueueStart(&work->blit_queue))
            return FALSE;
        profile_jobs(&profile->atlas_jobs,&work->blit_queue);

        /* No atlas command touches the dashboard or the next floor source. */
        dashboard_update(video,work,buffer);
        prepare_floor_grid(work,(UWORD)(work->floor_grid_current^1));
        prepare_explosions(work,g);

        if (packed) {
            if (!TankBlitQueueSelectBuild(&work->blit_queue,floor_slot))
                return FALSE;
            TankBlitQueueReset(&work->blit_queue);
            if (!queue_packed_composites(video,work))
                return FALSE;
            composite_ready=TankBlitQueueBuildCount(&work->blit_queue);
        } else {
            if (!TankBlitQueueSelectBuild(&work->blit_queue,floor_slot))
                return FALSE;
            if (!queue_final_overlay(video,work,buffer))
                return FALSE;
            final_ready=TankBlitQueueBuildCount(&work->blit_queue);
            final_slot=floor_slot;
        }
        cpu_done=TankBlitQueueClock(&work->blit_queue);
        TankBlitQueueWait(&work->blit_queue);
        profile_ticks=profile_delta(cpu_done,phase_start);
        profile->atlas_cpu+=profile_ticks;
        profile_peak(&profile->peak_atlas_cpu,profile_ticks);
        profile_ticks=profile_elapsed(&work->blit_queue,cpu_done);
        profile->atlas_wait+=profile_ticks;
        profile_peak(&profile->peak_atlas_wait,profile_ticks);

        if (composite_ready) {
            phase_start=TankBlitQueueClock(&work->blit_queue);
            if (!TankBlitQueueSelectBuild(&work->blit_queue,floor_slot) ||
                !TankBlitQueueStart(&work->blit_queue))
                return FALSE;
            profile_jobs(&profile->composite_jobs,&work->blit_queue);
            if (!TankBlitQueueSelectBuild(&work->blit_queue,atlas_slot))
                return FALSE;
            if (!queue_final_overlay(video,work,buffer))
                return FALSE;
            final_ready=TankBlitQueueBuildCount(&work->blit_queue);
            final_slot=atlas_slot;
            TankBlitQueueWait(&work->blit_queue);
            profile_ticks=profile_elapsed(&work->blit_queue,phase_start);
            profile->composite_wait+=profile_ticks;
            profile_peak(&profile->peak_composite_wait,profile_ticks);
        }
    } else {
        dashboard_update(video,work,buffer);
        prepare_floor_grid(work,(UWORD)(work->floor_grid_current^1));
        prepare_explosions(work,g);
    }

    phase_start=TankBlitQueueClock(&work->blit_queue);
    for (i=0; i<TANK_EXPLOSION_SOURCES; ++i)
        draw_prepared_explosion(video,work,buffer,i,work->performance_mode);
    profile->effects_cpu+=profile_elapsed(&work->blit_queue,phase_start);

    if (!final_ready) {
        if (!TankBlitQueueSelectBuild(&work->blit_queue,floor_slot) ||
            !queue_final_overlay(video,work,buffer))
            return FALSE;
        final_ready=TankBlitQueueBuildCount(&work->blit_queue);
        final_slot=floor_slot;
    }
    phase_start=TankBlitQueueClock(&work->blit_queue);
    if (!TankBlitQueueSelectBuild(&work->blit_queue,final_slot) ||
        !final_ready || !TankBlitQueueStart(&work->blit_queue))
        return FALSE;
    profile_jobs(&profile->hud_jobs,&work->blit_queue);
    TankBlitQueueWait(&work->blit_queue);
    profile_ticks=profile_elapsed(&work->blit_queue,phase_start);
    profile->hud_wait+=profile_ticks;
    profile_peak(&profile->peak_hud_wait,profile_ticks);
    phase_start=TankBlitQueueClock(&work->blit_queue);
    /* The status bitmap is only eleven rows high. Repaint it after every
     * queued display write, rather than trusting its old-buffer cache: a
     * missed/overlapping clear must never make SCORE, HI or LEVEL flicker. */
    status_valid[buffer]=0;
    draw_status(video,g,work->high_score,buffer);
    profile_ticks=profile_elapsed(&work->blit_queue,phase_start);
    profile->status_cpu+=profile_ticks;
    profile_peak(&profile->peak_status_cpu,profile_ticks);
    profile_ticks=profile_elapsed(&work->blit_queue,render_start);
    profile->render_total+=profile_ticks;
    profile_peak(&profile->peak_render_total,profile_ticks);
    ++profile->samples;
    return TRUE;
}

/* Convert CIAA's display-refresh counter into elapsed milliseconds. The
 * retained numerator gives NTSC's 16.666... ms refreshes an exact long-term
 * 1000 ms per second, while PAL remains exactly 20 ms per refresh. */
static UWORD elapsed_milliseconds(TankBlitQueue *queue, ULONG *last,
                                  ULONG *remainder)
{
    ULONG now;
    ULONG ticks;
    UWORD total;
    UWORD rate;

    now=TankBlitQueueClock(queue);
    /* CIAA TOD is a 24-bit field counter. */
    ticks=(now-*last)&0x00ffffffUL;
    /* Some 8520 revisions can expose a transient backwards TOD value while
       its middle byte carries.  Reject that single sample and retain the
       previous baseline; a real 24-bit wrap still produces a small delta. */
    if (ticks>0x007fffffUL)
        return 0;
    *last=now;
    rate=TankBlitQueueClockRate(queue);
    /* Bound a debugger or disk pause, while preserving a full second of
     * catch-up for normal low-frame-rate play. */
    if (ticks > rate)
        ticks=rate;
    if (rate == 50)
        return (UWORD)(ticks*20);
    /* NTSC: total remains below 60060, so this is one small 16-bit divide
     * per rendered frame, not a long arithmetic helper on the A500. */
    total=(UWORD)(*remainder+ticks*1000L);
    *remainder=(ULONG)(total-(total/60)*60);
    return (UWORD)(total/60);
}
int main(void)
{
    /* This holds Copper and Chip-RAM ownership pointers for the whole run.
       Keep it out of SAS/C's small task stack: a rendering-path stack
       overrun must not be able to retarget the display or VideoClose(). */
    static DemoVideo video;
    static FrameRateStats frame_rate;
    TankWork *w;
    UBYTE *dashboard_body;
    UWORD buffer, list_slot, kills, input, elapsed_ms;
    UWORD dashboard_loaded, high_score_dirty;
    ULONG tick_last;
    ULONG tick_remainder;
    ULONG frame_start;
    ULONG game_start;
    ULONG swap_start;
    ULONG profile_ticks;
    int result;
    if (!M3DInitFast())
        puts("Fast-RAM trig table unavailable; using built-in table.");
    TankFast3DInit();

    w = (TankWork *)AllocMem(sizeof(TankWork),MEMF_FAST|MEMF_CLEAR);
    if (!w) w = (TankWork *)AllocMem(sizeof(TankWork),MEMF_PUBLIC|MEMF_CLEAR);
    if (!w) {
        TankFast3DClose();
        M3DCloseFast();
        puts("Unable to allocate tank workspace.");
        return 20;
    }
    printf("Tank workspace: %lu bytes in %s RAM; Fast RAM free: %lu bytes\n",
           (ULONG)sizeof(TankWork),
           (TypeOfMem(w) & MEMF_CHIP) ? "Chip" : "Fast",
           AvailMem(MEMF_FAST));
    /* The queue has not been initialized yet and is much larger than the
       dashboard BODY.  Reuse it as startup-only file storage; QueueOpen
       clears the same memory after the BODY has been copied to Chip RAM. */
    dashboard_body=(UBYTE *)&w->blit_queue;
    TankReset(&w->game);
    w->high_score=load_high_score();
    high_score_dirty=0;
    /* Build yaw geometry in Fast RAM before direct display takeover. */
    TankFast3DCacheMesh(&TankMesh);
    TankFast3DCacheMesh(&TankFarMesh);
    TankFast3DCacheMesh(&TankFutureMesh);
    TankFast3DCacheMesh(&TankFutureFarMesh);
    TankFast3DCacheMesh(&TankWallMesh);
    TankFast3DCacheMesh(&TankShellMesh);
    w->top[0] = w->top[1] = TANK_VIEW_BOTTOM;
    w->bottom[0] = w->bottom[1] = -1;
    w->floor_top[0] = w->floor_top[1] = TANK_HORIZON + 1;
    w->filled_floor = 1;
    w->dots_floor = 0;
    w->buildings_wireframe = 0;
    puts("TANK: cursor keys drive/turn; Space fires. Escape or left mouse exits.");
    puts("Three hits destroy a tank. Release then press Space to restart.");
    puts("Ten missions mix hunts, rescues, breach gates, jammer pylons and relays.");
    puts("Classic tanks are deliberate; wedge tanks think and reload faster.");
    puts("F switches checkerboard / sparse dots. Tab switches checkerboard / line grid.");
    puts("P switches performance mode.");
    puts("B switches buildings between solid and wireframe.");
    puts("Disable emulated joystick keyboard capture.");
    if (!TankSoundOpen(&w->sound))
        puts("PCM sound files unavailable; continuing silently.");
    dashboard_loaded=(sizeof(w->blit_queue)>=DASHBOARD_BODY_BYTES) ?
        load_dashboard(dashboard_body) : FALSE;
    if (!dashboard_loaded)
        puts("Dashboard IFF unavailable; continuing without dashboard art.");
    else
        puts("Dashboard IFF loaded.");
    if (!VideoOpenBufferedDepth(&video, TANK_DEPTH)) {
        VideoClose(&video);
        TankSoundClose(&w->sound);
        TankFast3DClose();
        M3DCloseFast();
        FreeMem(w,sizeof(TankWork));
        puts("Unable to allocate tank display.");
        return 20;
    }
    if (!allocate_floor_seeds(w)) {
        VideoClose(&video);
        TankSoundClose(&w->sound);
        TankFast3DClose();
        M3DCloseFast();
        FreeMem(w,sizeof(TankWork));
        puts("Unable to allocate floor batch sources.");
        return 20;
    }
    /* Destructible maze gates use five one-bit density sources rather than
       display planes, keeping their animated transparency inexpensive. */
    if (!VideoMakeStipple(&video)) {
        VideoClose(&video);
        TankSoundClose(&w->sound);
        TankFast3DClose();
        M3DCloseFast();
        free_floor_seeds(w);
        FreeMem(w,sizeof(TankWork));
        puts("Unable to allocate gate dither.");
        return 20;
    }
    VideoWaitVBlank(&video);
    tank_palette(&video);
    VideoSetGradient(&video,tank_gradient,TANK_GRADIENT_STEPS);
    VideoSetDashboardPalette(&video,0x000,0x777,0xbbb,0xfff);
    if (dashboard_loaded)
        install_dashboard(&video,dashboard_body);
    buffer = 0;
    result = 0;
    TankKeysOpen(&w->keys);
    if (!TankBlitQueueOpen(&w->blit_queue)) {
        TankKeysClose(&w->keys);
        VideoClose(&video);
        TankSoundClose(&w->sound);
        TankFast3DClose();
        M3DCloseFast();
        free_floor_seeds(w);
        FreeMem(w,sizeof(TankWork));
        puts("Unable to install blitter dispatcher.");
        return 20;
    }
    VideoEnableInterrupts(&video);
    frame_rate_start(&frame_rate,&w->blit_queue);
    tick_last=TankBlitQueueClock(&w->blit_queue);
    tick_remainder=0;
    list_slot=0;
    if (!draw_frame_phased(&video,w,list_slot,buffer))
        result=20;
    else {
        swap_start=TankBlitQueueClock(&w->blit_queue);
        VideoSwapBuffers(&video);
        profile_ticks=profile_elapsed(&w->blit_queue,swap_start);
        w->profile.swap_wait+=profile_ticks;
        profile_peak(&w->profile.peak_swap_wait,profile_ticks);
        ++w->profile.swap_samples;
        buffer^=1;
        frame_rate_sample(&frame_rate,&w->blit_queue);
    }
    while (!result) {
        frame_start=TankBlitQueueClock(&w->blit_queue);
        input=TankKeysPoll(&w->keys);
        if (input & TANK_QUIT) break;
        if ((input & TANK_FLOOR_TOGGLE) && !w->tab_held)
            w->filled_floor^=1;
        w->tab_held=(input&TANK_FLOOR_TOGGLE)!=0;
        if ((input & TANK_FLOOR_DOTS_TOGGLE) && !w->f_held)
            w->dots_floor^=1;
        w->f_held=(input&TANK_FLOOR_DOTS_TOGGLE)!=0;
        if ((input & TANK_BUILDINGS_TOGGLE) && !w->b_held)
            w->buildings_wireframe^=1;
        w->b_held=(input&TANK_BUILDINGS_TOGGLE)!=0;
        if ((input & TANK_PERFORMANCE_TOGGLE) && !w->performance_held) {
            w->performance_mode^=1;
            VideoSetDepth(&video,TANK_DEPTH);
            if (w->performance_mode) {
                TankBlitQueueWait(&w->blit_queue);
                BlitFillRect(video.planes[1],40,0,0,320,DASHBOARD_TOP,0);
                BlitFillRect(video.display_planes[1],40,0,0,320,
                             DASHBOARD_TOP,0);
                BlitClearPlane(video.planes[2],40,DEMO_HEIGHT);
                BlitClearPlane(video.display_planes[2],40,DEMO_HEIGHT);
                BlitWait();
                tank_wire_palette(&video);
                VideoSetDashboardPalette(&video,0x000,0x777,0xbbb,0xfff);
            } else {
                tank_palette(&video);
                VideoSetGradient(&video,tank_gradient,TANK_GRADIENT_STEPS);
                VideoSetDashboardPalette(&video,0x000,0x777,0xbbb,0xfff);
            }
        }
        w->performance_held=(input&TANK_PERFORMANCE_TOGGLE)!=0;
        elapsed_ms=elapsed_milliseconds(&w->blit_queue,&tick_last,
                                        &tick_remainder);
        game_start=TankBlitQueueClock(&w->blit_queue);
        TankUpdate(&w->game,input,elapsed_ms);
        if (w->game.score > w->high_score) {
            w->high_score=w->game.score;
            high_score_dirty=1;
        }
        TankSoundUpdate(&w->sound,&w->game,w->game.sound_events,elapsed_ms);
        w->game.sound_events=0;
        profile_ticks=profile_elapsed(&w->blit_queue,game_start);
        w->profile.game_cpu+=profile_ticks;
        profile_peak(&w->profile.peak_game_cpu,profile_ticks);
        ++w->profile.game_samples;
        list_slot^=1;
        if (!draw_frame_phased(&video,w,list_slot,buffer)) {
            result=20;
            break;
        }
        swap_start=TankBlitQueueClock(&w->blit_queue);
        VideoSwapBuffers(&video);
        profile_ticks=profile_elapsed(&w->blit_queue,swap_start);
        w->profile.swap_wait+=profile_ticks;
        profile_peak(&w->profile.peak_swap_wait,profile_ticks);
        ++w->profile.swap_samples;
        profile_ticks=profile_elapsed(&w->blit_queue,frame_start);
        w->profile.frame_total+=profile_ticks;
        profile_peak(&w->profile.peak_frame_total,profile_ticks);
        ++w->profile.frame_samples;
        buffer^=1;
        frame_rate_sample(&frame_rate,&w->blit_queue);
        if (w->keys.held & TANK_QUIT) break;
        if (!(CIAAPRA & CIAF_LMB)) break;
    }
    while (TankKeysPoll(&w->keys) || !(CIAAPRA & CIAF_LMB)) { }
    TankBlitQueueWait(&w->blit_queue);
    /* Once the last queued blit is complete, close the interrupt/free
       window before restoring the OS BLIT vector. */
    VideoDisableInterrupts(&video);
    TankBlitQueueClose(&w->blit_queue);
    TankKeysClose(&w->keys);
    TankSoundClose(&w->sound);
    kills = w->game.kills;
    VideoClose(&video);
    /* VideoClose restores interrupt delivery and task scheduling.  Do not
       invoke DOS/stdio while the custom display owns the machine. */
    TankFast3DClose();
    M3DCloseFast();
    if (high_score_dirty && !save_high_score(w->high_score))
        puts("Unable to save high score.");
    printf("Score: %lu  High score: %lu\n",w->game.score,w->high_score);
    printf("Blitter queue high-water: %u / %u jobs\n",
           TankBlitQueuePeakCount(&w->blit_queue),TANK_BLIT_QUEUE_CAPACITY);
    if (w->profile.samples)
        printf("Render profile (%lu frames; avg ms): floor CPU %lu, wait %lu; "
               "atlas CPU %lu, wait %lu; composite %lu; effects %lu; HUD %lu; status %lu\n",
               w->profile.samples,
               profile_milliseconds(w->profile.floor_cpu,w->profile.samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.floor_wait,w->profile.samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.atlas_cpu,w->profile.samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.atlas_wait,w->profile.samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.composite_wait,
                                    w->profile.samples,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.effects_cpu,w->profile.samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.hud_wait,w->profile.samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.status_cpu,w->profile.samples,
                                    frame_rate.refresh_hz));
    if (w->profile.samples)
        printf("Render peaks (ms): floor CPU %lu, wait %lu; atlas CPU %lu, wait %lu; composite %lu; HUD %lu; status %lu; render %lu\n",
               profile_milliseconds(w->profile.peak_floor_cpu,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_floor_wait,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_atlas_cpu,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_atlas_wait,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_composite_wait,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_hud_wait,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_status_cpu,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_render_total,1,frame_rate.refresh_hz));
    if (w->profile.game_samples)
        printf("Game update (avg): %lu ms; buffer swap (avg): %lu ms\n",
               profile_milliseconds(w->profile.game_cpu,
                                    w->profile.game_samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.swap_wait,
                                    w->profile.swap_samples,
                                    frame_rate.refresh_hz));
    if (w->profile.frame_samples)
        printf("Frame peak: total %lu ms; game update %lu ms; buffer swap %lu ms\n",
               profile_milliseconds(w->profile.peak_frame_total,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_game_cpu,1,frame_rate.refresh_hz),
               profile_milliseconds(w->profile.peak_swap_wait,1,frame_rate.refresh_hz));
    if (w->profile.frame_samples)
        printf("Frame accounting (avg): total %lu ms; render %lu ms; "
               "update %lu ms; swap %lu ms\n",
               profile_milliseconds(w->profile.frame_total,
                                    w->profile.frame_samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.render_total,
                                    w->profile.samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.game_cpu,
                                    w->profile.game_samples,
                                    frame_rate.refresh_hz),
               profile_milliseconds(w->profile.swap_wait,
                                    w->profile.swap_samples,
                                    frame_rate.refresh_hz));
    if (w->profile.samples)
        printf("Render phase jobs (max): floor %u, atlas %u, composite %u, HUD %u\n",
               w->profile.floor_jobs,w->profile.atlas_jobs,
               w->profile.composite_jobs,w->profile.hud_jobs);
    free_floor_seeds(w);
    FreeMem(w,sizeof(TankWork));
    printf("Tanks destroyed this round: %u\n",kills);
    if (frame_rate.samples)
        printf("Frame rate: %u.%u-%u.%u fps (%lu frames sampled)\n",
               frame_rate.lowest/10,frame_rate.lowest%10,
               frame_rate.highest/10,frame_rate.highest%10,
               frame_rate.samples);
    if (result) puts("Tank frame preparation or rendering failed.");
    return result;
}



























