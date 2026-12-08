#ifndef TANK_FAST3D_H
#define TANK_FAST3D_H

#include "render3d.h"

/* Tank-only upright/yaw transform and reciprocal-depth projection. */
void TankFast3DInit(void);
void TankFast3DClose(void);
/* Prime an optional Fast-RAM cache before display takeover. */
void TankFast3DCacheMesh(const Mesh3D *mesh);
typedef struct TankAsmProject {
    const Vec3D *translation;
    const View3D *view;
    Point3D *screen;
    const UWORD *scale;
} TankAsmProject;
/* One descriptor lets the cached-yaw assembly path walk a complete mesh.
 * All pointers name contiguous arrays; count is a bounded Mesh3D vertex
 * count.  Keep this layout word-aligned for the 68000 assembler. */
typedef struct TankAsmMeshProject {
    const Vec3D *local;
    const TankAsmProject *project;
    Vec3D *camera;
    Point3D *screen;
    UBYTE *projected;
    UWORD count;
} TankAsmMeshProject;
extern void __asm TankFastAsmYawPair(register __d0 WORD cosine,
                                     register __d1 WORD sine,
                                     register __d2 WORD x,
                                     register __d3 WORD z,
                                     register __a0 LONG *camera_x,
                                     register __a1 LONG *camera_z);
extern void __asm TankFastAsmYawVertex(register __d0 WORD cosine,
                                       register __d1 WORD sine,
                                       register __a0 const Vec3D *local,
                                       register __a1 const Vec3D *translation,
                                       register __a2 Vec3D *camera);
extern UWORD __asm TankFastAsmYawProjectVertex(register __d0 WORD cosine,
                                                register __d1 WORD sine,
                                                register __a0 const Vec3D *local,
                                                register __a1 TankAsmProject *project,
                                                register __a2 Vec3D *camera);
/* Keep the same D0/D1/A0/A1/A2 ABI as the proven yaw/project entry point.
 * D0/D1 are unused for cached vertices. */
extern UWORD __asm TankFastAsmProjectVertex(register __d0 WORD unused0,
                                             register __d1 WORD unused1,
                                             register __a0 const Vec3D *local,
                                             register __a1 TankAsmProject *project,
                                             register __a2 Vec3D *camera);
/* Cached-yaw bulk path: one C/assembly transition per mesh, returning a
 * projection status byte per vertex (0 outside, 1 projected, 2 C fallback). */
extern void __asm TankFastAsmProjectMesh(register __a0
                                         const TankAsmMeshProject *mesh);
BOOL TankProjectPoint(const Vec3D *point, const View3D *view,
                      Point3D *screen);
BOOL TankPrepareYaw(const Mesh3D *mesh, const Vec3D *translation,
                    UWORD yaw, WORD sine, WORD cosine, const View3D *view,
                    Frame3D *frame);

#endif
