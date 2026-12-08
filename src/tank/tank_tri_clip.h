#ifndef TANK_TRI_CLIP_H
#define TANK_TRI_CLIP_H
#include "math3d.h"
#define TANK_TRI_CLIP_MAX 8
typedef struct TankTri { WORD xy[6]; UWORD pen; LONG depth; } TankTri;
BOOL TankClipTriangle(const Vec3D *a,const Vec3D *b,const Vec3D *c,const View3D *view,UWORD pen,TankTri *out,UWORD cap,UWORD *count);
#endif