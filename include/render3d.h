#ifndef AMIGADEV_RENDER3D_H
#define AMIGADEV_RENDER3D_H

#include "math3d.h"

#define R3D_MAX_VERTICES 32
#define R3D_MAX_EDGES 64
#define R3D_MAX_FACES 32
#define R3D_FACE_VERTICES 8

typedef struct Edge3D {
    UBYTE a, b;
} Edge3D;

typedef struct Face3D {
    UBYTE count, pen;
    UBYTE vertex[R3D_FACE_VERTICES];
} Face3D;

typedef struct Mesh3D {
    const Vec3D *vertices;
    UWORD vertex_count;
    const Edge3D *edges;
    UWORD edge_count;
    const Face3D *faces;
    UWORD face_count;
} Mesh3D;

/* CPU-only workspace: allocate once, preferably in Fast RAM. */
typedef struct Frame3D {
    const Mesh3D *mesh;
    UWORD width, height;
    Vec3D camera[R3D_MAX_VERTICES];
    Point3D screen[R3D_MAX_VERTICES];
    UBYTE projected[R3D_MAX_VERTICES];
    UBYTE face_order[R3D_MAX_FACES];
    LONG face_depth[R3D_MAX_FACES];
    UWORD visible_count;
} Frame3D;

/*
 * Prepare performs no hardware access or allocation. Planar faces must
 * use outward winding (front faces project clockwise on the y-down screen).
 * With order == NULL, backfaces are culled and remaining faces sorted by
 * mean camera z, farthest first. With order != NULL, the caller supplies
 * an already culled, far-to-near list of order_count face indices.
 * Faces/edges with ANY unprojectable vertex are omitted, not clipped.
 * This small painter renderer does not resolve intersecting polygons or
 * order separate objects. A failed prepare invalidates the frame.
 */
BOOL R3DPrepare(const Mesh3D *mesh, const Mat3D *rotation,
                 const Vec3D *translation, const View3D *view,
                 const UBYTE *order, UWORD order_count, Frame3D *frame);

/* Draw into clipped-size Chip RAM planes matching the prepared viewport. */
BOOL R3DWireframe(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                   const Frame3D *frame, UWORD pen);
BOOL R3DSolid(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
               UBYTE *mask, const Frame3D *frame);

#endif
