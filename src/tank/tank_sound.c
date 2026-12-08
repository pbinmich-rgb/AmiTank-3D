#include <exec/memory.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>

#include "hw.h"
#include "tank_game.h"
#include "tank_sound.h"

#define FIRE_BYTES 2800
#define FUTURE_FIRE_BYTES 2800
#define HIT_BYTES 1600
#define EXPLOSION_BYTES 6000
#define ENGINE_BYTES 29344
#define PICKUP_SPAWN_BYTES 960
#define PICKUP_COLLECT_BYTES 960
#define ENEMY_ENGINE_REFRESH 200
#define ENEMY_ENGINE_RANGE 1792
#define ENEMY_ENGINE_MIN_VOLUME 4

#define FIRE_FILE "sounds/tank_fire.pcm"
#define FUTURE_FIRE_FILE "sounds/tank_future_fire.pcm"
#define HIT_FILE "sounds/tank_hit.pcm"
#define EXPLOSION_FILE "sounds/tank_explode.pcm"
#define ENGINE_FILE "sounds/tank_engine_loop.pcm"
#define PICKUP_SPAWN_FILE "sounds/tank_pickup_spawn.pcm"
#define PICKUP_COLLECT_FILE "sounds/tank_pickup_collect.pcm"

static BOOL load_sample(UBYTE **data, UWORD bytes, const char *path)
{
    FILE *file;
    size_t count;

    *data = (UBYTE *)AllocMem(bytes, MEMF_CHIP);
    if (*data == 0)
        return FALSE;
    file = fopen(path, "rb");
    if (file == 0) {
        FreeMem(*data, bytes);
        *data = 0;
        return FALSE;
    }
    count = fread(*data, 1, bytes, file);
    fclose(file);
    if (count != bytes) {
        FreeMem(*data, bytes);
        *data = 0;
        return FALSE;
    }
    return TRUE;
}

static void play(UWORD channel, UBYTE *data, UWORD bytes,
                 UWORD period, UWORD volume)
{
    UWORD base;
    UWORD dma;

    base = (UWORD)(AUD0LCH + channel * 0x10);
    dma = (UWORD)(DMAF_AUD0 << channel);
    HW16(DMACON) = dma;
    hw_set_ptr(base, base + 2, data);
    HW16(base + 4) = bytes / 2;
    HW16(base + 6) = period;
    HW16(base + 8) = volume;
    HW16(DMACON) = (UWORD)(DMAF_SETCLR | dma);
}

BOOL TankSoundOpen(TankSound *sound)
{
    if (sound == 0)
        return FALSE;
    memset(sound, 0, sizeof(*sound));
    if (!load_sample(&sound->fire_data, FIRE_BYTES, FIRE_FILE) ||
        !load_sample(&sound->hit_data, HIT_BYTES, HIT_FILE) ||
        !load_sample(&sound->explosion_data, EXPLOSION_BYTES,
                     EXPLOSION_FILE) ||
        !load_sample(&sound->engine_data, ENGINE_BYTES, ENGINE_FILE) ||
        !load_sample(&sound->pickup_spawn_data, PICKUP_SPAWN_BYTES,
                     PICKUP_SPAWN_FILE) ||
        !load_sample(&sound->pickup_collect_data, PICKUP_COLLECT_BYTES,
                     PICKUP_COLLECT_FILE)) {
        TankSoundClose(sound);
        return FALSE;
    }
    /* The alternate weapon must never make the entire sound system silent.
       On a tight 512 KB machine, fall back to the normal shot if its asset
       is missing or cannot obtain Chip RAM. */
    if (!load_sample(&sound->future_fire_data, FUTURE_FIRE_BYTES,
                     FUTURE_FIRE_FILE))
        sound->future_fire_data=sound->fire_data;
    sound->enemy_engine_selected=TANK_ENEMIES;
    return TRUE;
}

static void tick_engine(TankSound *sound, WORD speed)
{
    UWORD magnitude;
    UWORD period;
    UWORD volume;

    magnitude = speed < 0 ? (UWORD)-speed : (UWORD)speed;
    /* The engine idles at standstill and rises in pitch as the tank moves. */
    period = (UWORD)(600 - magnitude * 5);
    if (period < 300)
        period = 300;
    volume = (UWORD)(10 + magnitude / 3);
    if (volume > 32)
        volume = 32;
    if (!sound->engine_running) {
        play(3, sound->engine_data, ENGINE_BYTES, period, volume);
        sound->engine_running = 1;
    } else {
        HW16(AUD0PER + 0x30) = period;
        HW16(AUD0VOL + 0x30) = volume;
    }
}

/* Signed Q4 world coordinates need truncation toward zero, not an
 * implementation-defined negative right shift. */
static LONG shift_toward_zero(LONG value, UWORD bits)
{
    if (value < 0)
        return -((-value) >> bits);
    return value >> bits;
}

static LONG abs_long(LONG value)
{
    return value < 0 ? -value : value;
}

/* The radar-space transform is deliberately refreshed at five Hz.  It uses
 * only lookup-table sine/cosine, shifts, adds and octant comparisons:
 * range is a Manhattan approximation and panning avoids a division. */
static void prepare_enemy_engine(TankSound *sound, const TankGame *game)
{
    LONG dx;
    LONG dz;
    LONG rx;
    LONG rz;
    LONG ax;
    LONG az;
    LONG range;
    LONG best_range;
    WORD sine;
    WORD cosine;
    WORD speed;
    UWORD i;
    UWORD volume;
    UWORD near_volume;
    UWORD far_volume;

    sound->enemy_engine_selected=TANK_ENEMIES;
    if (game == 0)
        return;
    sine=M3DSin(game->angle);
    cosine=M3DCos(game->angle);
    best_range=ENEMY_ENGINE_RANGE;
    for (i=0; i<TANK_ENEMIES; ++i) {
        if (!game->enemy[i].health)
            continue;
        dx=shift_toward_zero(game->enemy[i].x-game->x,4);
        dz=shift_toward_zero(game->enemy[i].z-game->z,4);
        rx=shift_toward_zero(dx*cosine-dz*sine,14);
        rz=shift_toward_zero(dx*sine+dz*cosine,14);
        ax=abs_long(rx);
        az=abs_long(rz);
        range=ax+az;
        if (range >= best_range)
            continue;
        best_range=range;
        sound->enemy_engine_selected=(UBYTE)i;
        /* Quantized panning is cheap and stable: hard, strong, mild, centre. */
        volume=(UWORD)(30-(range >> 6));
        if (volume < ENEMY_ENGINE_MIN_VOLUME) {
            sound->enemy_engine_selected=TANK_ENEMIES;
            continue;
        }
        if (ax >= az+az) {
            near_volume=volume;
            far_volume=(UWORD)(volume >> 3);
        } else if (ax >= az) {
            near_volume=(UWORD)(volume-(volume >> 3));
            far_volume=(UWORD)(volume >> 2);
        } else if (ax >= (az >> 1)) {
            near_volume=(UWORD)((volume >> 1)+(volume >> 2));
            far_volume=(UWORD)(volume >> 2);
        } else {
            near_volume=far_volume=(UWORD)(volume >> 1);
        }
        if (rx < 0) {
            sound->enemy_engine_left=near_volume;
            sound->enemy_engine_right=far_volume;
        } else {
            sound->enemy_engine_left=far_volume;
            sound->enemy_engine_right=near_volume;
        }
        speed=(WORD)shift_toward_zero(game->enemy[i].speed,8);
        sound->enemy_engine_period=(UWORD)(600-(speed < 0 ? -speed : speed)*5);
        if (sound->enemy_engine_period < 300)
            sound->enemy_engine_period=300;
    }
}

static void tick_enemy_engine(TankSound *sound, const TankGame *game,
                              UWORD elapsed_milliseconds)
{
    UWORD effects_busy;

    if (sound->enemy_engine_refresh > elapsed_milliseconds)
        sound->enemy_engine_refresh-=elapsed_milliseconds;
    else {
        sound->enemy_engine_refresh=ENEMY_ENGINE_REFRESH;
        prepare_enemy_engine(sound,game);
    }
    effects_busy=(UWORD)(sound->fire_time || sound->hit_time ||
                          sound->pickup_collect_time ||
                          sound->pickup_spawn_time);
    if (effects_busy) {
        if (sound->enemy_engine_running) {
            /* Stop only the half of the loop not owned by the active effect. */
            if (!sound->fire_time && !sound->pickup_collect_time)
                HW16(DMACON)=DMAF_AUD0;
            if (!sound->hit_time && !sound->pickup_spawn_time)
                HW16(DMACON)=DMAF_AUD1;
        }
        sound->enemy_engine_running=0;
        return;
    }
    if (sound->enemy_engine_selected >= TANK_ENEMIES) {
        if (sound->enemy_engine_running)
            HW16(DMACON)=DMAF_AUD0 | DMAF_AUD1;
        sound->enemy_engine_running=0;
        return;
    }
    if (!sound->enemy_engine_running) {
        play(0,sound->engine_data,ENGINE_BYTES,sound->enemy_engine_period,
             sound->enemy_engine_left);
        play(1,sound->engine_data,ENGINE_BYTES,sound->enemy_engine_period,
             sound->enemy_engine_right);
        sound->enemy_engine_running=1;
    } else {
        HW16(AUD0PER)=sound->enemy_engine_period;
        HW16(AUD0VOL)=sound->enemy_engine_left;
        HW16(AUD0PER+0x10)=sound->enemy_engine_period;
        HW16(AUD0VOL+0x10)=sound->enemy_engine_right;
    }
}
void TankSoundUpdate(TankSound *sound, const TankGame *game, UWORD events,
                     UWORD elapsed_milliseconds)
{
    if (sound == 0 || game == 0 || sound->fire_data == 0 ||
        sound->future_fire_data == 0 || sound->hit_data == 0 ||
        sound->explosion_data == 0 || sound->engine_data == 0 ||
        sound->pickup_spawn_data == 0 || sound->pickup_collect_data == 0)
        return;
    tick_engine(sound,(WORD)shift_toward_zero(game->speed,8));
    if (sound->fire_time) {
        if (elapsed_milliseconds >= sound->fire_time) {
            sound->fire_time = 0;
            HW16(DMACON) = DMAF_AUD0;
        } else {
            sound->fire_time -= elapsed_milliseconds;
        }
    }
    if ((events & TANK_SOUND_FUTURE_SHOT) && !sound->fire_time) {
        /* The source is 8 kHz; twice its native Paula period halves pitch. */
        play(0, sound->future_fire_data, FUTURE_FIRE_BYTES, 888, 58);
        /* The three echoes are contained in the sample; stop before DMA
           reaches the mandatory hardware loop. */
        sound->fire_time = 800;
    } else if ((events & TANK_SOUND_SHOT) && !sound->fire_time) {
        play(0, sound->fire_data, FIRE_BYTES, 448, 54);
        /* Stop before the Paula DMA reaches this sample's loop point. */
        sound->fire_time = 340;
    }
    if (sound->pickup_collect_time) {
        if (elapsed_milliseconds >= sound->pickup_collect_time) {
            sound->pickup_collect_time=0;
            HW16(DMACON)=DMAF_AUD0;
        } else sound->pickup_collect_time-=elapsed_milliseconds;
    }
    if ((events & TANK_SOUND_PICKUP_COLLECT) && !sound->fire_time &&
        !sound->pickup_collect_time) {
        play(0,sound->pickup_collect_data,PICKUP_COLLECT_BYTES,520,44);
        sound->pickup_collect_time=170;
    }
    if (sound->hit_time) {
        if (elapsed_milliseconds >= sound->hit_time) {
            sound->hit_time = 0;
            HW16(DMACON) = DMAF_AUD1;
        } else {
            sound->hit_time -= elapsed_milliseconds;
        }
    }
    if ((events & TANK_SOUND_HIT) && !sound->hit_time) {
        play(1, sound->hit_data, HIT_BYTES, 448, 46);
        /* This short impact sample would otherwise loop audibly. */
        sound->hit_time = 200;
    }
    if (sound->pickup_spawn_time) {
        if (elapsed_milliseconds >= sound->pickup_spawn_time) {
            sound->pickup_spawn_time=0;
            HW16(DMACON)=DMAF_AUD1;
        } else sound->pickup_spawn_time-=elapsed_milliseconds;
    }
    if ((events & TANK_SOUND_PICKUP_SPAWN) && !sound->hit_time &&
        !sound->pickup_spawn_time) {
        play(1,sound->pickup_spawn_data,PICKUP_SPAWN_BYTES,300,32);
        sound->pickup_spawn_time=170;
    }
    if (sound->explosion_time) {
        if (elapsed_milliseconds >= sound->explosion_time) {
            sound->explosion_time = 0;
            HW16(DMACON) = DMAF_AUD2;
        } else {
            sound->explosion_time -= elapsed_milliseconds;
            HW16(AUD0VOL + 0x20) =
                (UWORD)(8 + (sound->explosion_time >> 4));
        }
    }
    if ((events & TANK_SOUND_EXPLODE) && !sound->explosion_time) {
        play(2, sound->explosion_data, EXPLOSION_BYTES, 448, 60);
        sound->explosion_time = 740;
    }
    /* Effects have priority over the 0/1 stereo engine loop. */
    tick_enemy_engine(sound,game,elapsed_milliseconds);
}

void TankSoundClose(TankSound *sound)
{
    if (sound == 0)
        return;
    HW16(DMACON) = DMAF_AUD0 | DMAF_AUD1 | DMAF_AUD2 | DMAF_AUD3;
    if (sound->fire_data != 0)
        FreeMem(sound->fire_data, FIRE_BYTES);
    if (sound->future_fire_data != 0 &&
        sound->future_fire_data != sound->fire_data)
        FreeMem(sound->future_fire_data, FUTURE_FIRE_BYTES);
    if (sound->hit_data != 0)
        FreeMem(sound->hit_data, HIT_BYTES);
    if (sound->explosion_data != 0)
        FreeMem(sound->explosion_data, EXPLOSION_BYTES);
    if (sound->engine_data != 0)
        FreeMem(sound->engine_data, ENGINE_BYTES);
    if (sound->pickup_spawn_data != 0)
        FreeMem(sound->pickup_spawn_data, PICKUP_SPAWN_BYTES);
    if (sound->pickup_collect_data != 0)
        FreeMem(sound->pickup_collect_data, PICKUP_COLLECT_BYTES);
    memset(sound, 0, sizeof(*sound));
}


