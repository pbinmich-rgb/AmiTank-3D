#include <exec/memory.h>
#include <proto/exec.h>
#include "math3d.h"

/* Quarter wave, generated offline as round(sin(i*pi/128) * 16384). */
static const WORD quarter_sine[65] = {
    0, 402, 804, 1205, 1606, 2006, 2404, 2801,
    3196, 3590, 3981, 4370, 4756, 5139, 5520, 5897,
    6270, 6639, 7005, 7366, 7723, 8076, 8423, 8765,
    9102, 9434, 9760, 10080, 10394, 10702, 11003, 11297,
    11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395,
    13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986,
    16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379,
    16384
};

static WORD *fast_sine;

/* The compact built-in wave holds 256-step turn positions.  Interpolate the
 * three positions between them while building the 1024-step Fast-RAM table. */
static WORD quarter_value(UWORD offset)
{
    WORD a;
    UWORD fraction;

    fraction = offset & 3;
    if (!fraction)
        return quarter_sine[offset >> 2];
    a = quarter_sine[offset >> 2];
    return (WORD)(a + ((quarter_sine[(offset >> 2) + 1] - a) *
                       fraction + 2) / 4);
}

static WORD sine_rom(UWORD angle)
{
    UWORD quadrant;
    UWORD offset;
    WORD value;

    angle &= M3D_ANGLE_MASK;
    quadrant = angle >> 8;
    offset = angle & 255;
    value = quarter_value((quadrant & 1) ? 256 - offset : offset);
    return (quadrant & 2) ? -value : value;
}

BOOL M3DInitFast(void)
{
    UWORD angle;

    if (fast_sine != 0)
        return TRUE;
    fast_sine = (WORD *)AllocMem((ULONG)M3D_ANGLE_UNITS * sizeof(WORD),MEMF_FAST);
    if (fast_sine == 0)
        return FALSE;
    for (angle = 0; angle < M3D_ANGLE_UNITS; ++angle)
        fast_sine[angle] = sine_rom(angle);
    return TRUE;
}

void M3DCloseFast(void)
{
    if (fast_sine != 0) {
        FreeMem(fast_sine,(ULONG)M3D_ANGLE_UNITS * sizeof(WORD));
        fast_sine = 0;
    }
}

static WORD round_q14(LONG value)
{
    if (value < 0)
        return (WORD)(-((-value + 8192L) >> 14));
    return (WORD)((value + 8192L) >> 14);
}

static WORD qmul(WORD a, WORD b)
{
    return round_q14((LONG)a * b);
}

WORD M3DSin(UWORD angle)
{
    angle &= M3D_ANGLE_MASK;
    if (fast_sine != 0)
        return fast_sine[angle];
    return sine_rom(angle);
}

WORD M3DCos(UWORD angle)
{
    return M3DSin(angle + M3D_ANGLE_UNITS / 4);
}

void M3DRotation(Mat3D *matrix, UWORD ax, UWORD ay, UWORD az)
{
    WORD sx, cx, sy, cy, sz, cz;
    WORD sysx, sycx;

    sx = M3DSin(ax); cx = M3DCos(ax);
    sy = M3DSin(ay); cy = M3DCos(ay);
    sz = M3DSin(az); cz = M3DCos(az);
    sysx = qmul(sy, sx);
    sycx = qmul(sy, cx);

    matrix->m[0][0] = qmul(cz, cy);
    matrix->m[0][1] = qmul(cz, sysx) - qmul(sz, cx);
    matrix->m[0][2] = qmul(cz, sycx) + qmul(sz, sx);
    matrix->m[1][0] = qmul(sz, cy);
    matrix->m[1][1] = qmul(sz, sysx) + qmul(cz, cx);
    matrix->m[1][2] = qmul(sz, sycx) - qmul(cz, sx);
    matrix->m[2][0] = -sy;
    matrix->m[2][1] = qmul(cy, sx);
    matrix->m[2][2] = qmul(cy, cx);
}

BOOL M3DTransform(const Mat3D *matrix, const Vec3D *point,
                   const Vec3D *translation, Vec3D *result)
{
    LONG x, y, z;

    if (matrix == 0 || point == 0 || translation == 0 || result == 0)
        return FALSE;
    if (point->x < -M3D_MODEL_LIMIT || point->x > M3D_MODEL_LIMIT ||
        point->y < -M3D_MODEL_LIMIT || point->y > M3D_MODEL_LIMIT ||
        point->z < -M3D_MODEL_LIMIT || point->z > M3D_MODEL_LIMIT ||
        translation->x < -M3D_TRANSLATION_LIMIT ||
        translation->x > M3D_TRANSLATION_LIMIT ||
        translation->y < -M3D_TRANSLATION_LIMIT ||
        translation->y > M3D_TRANSLATION_LIMIT ||
        translation->z < -M3D_TRANSLATION_LIMIT ||
        translation->z > M3D_TRANSLATION_LIMIT)
        return FALSE;

    x = (LONG)matrix->m[0][0] * point->x +
        (LONG)matrix->m[0][1] * point->y +
        (LONG)matrix->m[0][2] * point->z;
    y = (LONG)matrix->m[1][0] * point->x +
        (LONG)matrix->m[1][1] * point->y +
        (LONG)matrix->m[1][2] * point->z;
    z = (LONG)matrix->m[2][0] * point->x +
        (LONG)matrix->m[2][1] * point->y +
        (LONG)matrix->m[2][2] * point->z;
    x = (LONG)round_q14(x) + translation->x;
    y = (LONG)round_q14(y) + translation->y;
    z = (LONG)round_q14(z) + translation->z;
    result->x = (WORD)x;
    result->y = (WORD)y;
    result->z = (WORD)z;
    return TRUE;
}

BOOL M3DProject(const Vec3D *point, const View3D *view, Point3D *result)
{
    LONG x, y;

    if (point == 0 || view == 0 || result == 0 ||
        view->width == 0 || view->width > 1024 ||
        view->height == 0 || view->height > 1024 ||
        view->center_x < 0 || (UWORD)view->center_x >= view->width ||
        view->center_y < 0 || (UWORD)view->center_y >= view->height ||
        view->focal_length == 0 || view->focal_length > 1024 ||
        view->near_z == 0 || view->near_z > 32767 ||
        point->z < (WORD)view->near_z)
        return FALSE;

    x = view->center_x + (LONG)point->x * view->focal_length / point->z;
    y = view->center_y - (LONG)point->y * view->focal_length / point->z;
    if (x < 0 || x >= view->width || y < 0 || y >= view->height)
        return FALSE;
    result->x = (WORD)x;
    result->y = (WORD)y;
    return TRUE;
}
