#ifndef AMIGADEV_MATH3D_H
#define AMIGADEV_MATH3D_H

#include <exec/types.h>

#define M3D_ONE 16384
#define M3D_MODEL_LIMIT 1023
#define M3D_TRANSLATION_LIMIT 8191

typedef struct Vec3D {
    WORD x, y, z;
} Vec3D;

typedef struct Mat3D {
    WORD m[3][3];               /* Signed Q14 coefficients. */
} Mat3D;

typedef struct View3D {
    UWORD width, height;
    WORD center_x, center_y;
    UWORD focal_length;
    UWORD near_z;
} View3D;

typedef struct Point3D {
    WORD x, y;
} Point3D;

/* 1024 angle units per turn. World axes: x right, y up, z away. */
#define M3D_ANGLE_UNITS 1024
#define M3D_ANGLE_MASK (M3D_ANGLE_UNITS - 1)
WORD M3DSin(UWORD angle);
WORD M3DCos(UWORD angle);
/* Optional 1024-entry sine table in Fast RAM; ordinary callers may ignore
 * failure and continue using the built-in quarter-wave table. */
BOOL M3DInitFast(void);
void M3DCloseFast(void);
/* Apply X, then Y, then Z rotation. No runtime floating point. */
void M3DRotation(Mat3D *matrix, UWORD ax, UWORD ay, UWORD az);

/*
 * Input components <= 1023 in magnitude; translation <= 8191.
 * Matrix must come from M3DRotation (or valid Q14 rotation coefficients).
 * In-place input/output is allowed; output unchanged on FALSE.
 */
BOOL M3DTransform(const Mat3D *matrix, const Vec3D *point,
                   const Vec3D *translation, Vec3D *result);

/*
 * Returns FALSE behind the near plane or outside the viewport.
 * No clipping: caller rejects or clips primitives with invalid vertices.
 * Focal length 1..1024; viewport <= 1024x1024; near_z 1..32767.
 */
BOOL M3DProject(const Vec3D *point, const View3D *view, Point3D *result);

#endif
