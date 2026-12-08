#include <exec/memory.h>
#include <proto/exec.h>
#include "tank_fast3d.h"

#define TANK_RECIP_SHIFT 19
#define TANK_RECIP_HALF (1L << (TANK_RECIP_SHIFT - 1))
#define TANK_RECIP_MIN_Z 16
#define TANK_RECIP_MAX_Z 1100
#define TANK_ASM_PROJ_SHIFT 12
#define TANK_ASM_PROJ_MIN_Z 24
#define TANK_ASM_FOCAL 160

/* BSS tables are a fallback; TankFast3DInit moves the active copies into
 * Fast RAM so the projection loop never depends on load-segment placement. */
typedef struct TankProjectionTables {
    UWORD reciprocal[TANK_RECIP_MAX_Z + 1];
    UWORD projection_scale[TANK_RECIP_MAX_Z + 1];
} TankProjectionTables;
static TankProjectionTables fallback_tables;
static TankProjectionTables *fast_tables;
static UWORD *reciprocal = fallback_tables.reciprocal;
static UWORD *projection_scale = fallback_tables.projection_scale;

#define TANK_YAW_CACHE_SLOTS 6
typedef struct TankYawCache {
    const Mesh3D *mesh;
    Vec3D *vertex;
} TankYawCache;
static TankYawCache yaw_cache[TANK_YAW_CACHE_SLOTS];

static WORD yaw_round_q14(LONG value)
{
    if (value < 0)
        return (WORD)-(((-value) + 8192) >> 14);
    return (WORD)((value + 8192) >> 14);
}

static const Vec3D *cached_yaw_vertices(const Mesh3D *mesh, UWORD yaw)
{
    TankYawCache *cache;
    Vec3D *vertex;
    UWORD slot;
    UWORD angle;
    UWORD index;
    WORD sine;
    WORD cosine;
    ULONG bytes;

    if (mesh == 0 || mesh->vertices == 0 ||
        mesh->vertex_count > R3D_MAX_VERTICES)
        return 0;
    cache = 0;
    for (slot = 0; slot < TANK_YAW_CACHE_SLOTS; ++slot)
        if (yaw_cache[slot].mesh == mesh) {
            cache = &yaw_cache[slot];
            break;
        }
    if (cache == 0) {
        for (slot = 0; slot < TANK_YAW_CACHE_SLOTS; ++slot)
            if (yaw_cache[slot].mesh == 0) {
                cache = &yaw_cache[slot];
                break;
            }
        if (cache == 0)
            return 0;
        bytes = (ULONG)M3D_ANGLE_UNITS * mesh->vertex_count * sizeof(Vec3D);
        vertex = (Vec3D *)AllocMem(bytes,MEMF_FAST);
        if (vertex == 0)
            return 0;
        cache->mesh = mesh;
        cache->vertex = vertex;
        for (angle = 0; angle < M3D_ANGLE_UNITS; ++angle) {
            sine = M3DSin(angle);
            cosine = M3DCos(angle);
            for (index = 0; index < mesh->vertex_count; ++index) {
                vertex->x = yaw_round_q14(
                    (LONG)mesh->vertices[index].x * cosine +
                    (LONG)mesh->vertices[index].z * sine);
                vertex->y = mesh->vertices[index].y;
                vertex->z = yaw_round_q14(
                    (LONG)mesh->vertices[index].z * cosine -
                    (LONG)mesh->vertices[index].x * sine);
                ++vertex;
            }
        }
    }
    return cache->vertex + (ULONG)yaw * mesh->vertex_count;
}

void TankFast3DCacheMesh(const Mesh3D *mesh)
{
    (void)cached_yaw_vertices(mesh,0);
}

void TankFast3DInit(void)
{
    UWORD z;

    if (fast_tables == 0) {
        fast_tables = (TankProjectionTables *)AllocMem(
            sizeof(TankProjectionTables),MEMF_FAST | MEMF_CLEAR);
        if (fast_tables != 0) {
            reciprocal = fast_tables->reciprocal;
            projection_scale = fast_tables->projection_scale;
        } else {
            reciprocal = fallback_tables.reciprocal;
            projection_scale = fallback_tables.projection_scale;
        }
    }
    for (z = 0; z < TANK_RECIP_MIN_Z; ++z) {
        reciprocal[z] = 0;
        projection_scale[z] = 0;
    }
    for (z = TANK_RECIP_MIN_Z; z <= TANK_RECIP_MAX_Z; ++z) {
        reciprocal[z] = (UWORD)(((1L << TANK_RECIP_SHIFT) + z / 2) / z);
        projection_scale[z] = z < TANK_ASM_PROJ_MIN_Z ? 0 :
            (UWORD)(((LONG)TANK_ASM_FOCAL * reciprocal[z] + 64) >> 7);
    }
}

void TankFast3DClose(void)
{
    UWORD slot;
    ULONG bytes;

    for (slot = 0; slot < TANK_YAW_CACHE_SLOTS; ++slot) {
        if (yaw_cache[slot].vertex != 0) {
        bytes = (ULONG)M3D_ANGLE_UNITS * yaw_cache[slot].mesh->vertex_count *
                    sizeof(Vec3D);
            FreeMem(yaw_cache[slot].vertex,bytes);
            yaw_cache[slot].vertex = 0;
            yaw_cache[slot].mesh = 0;
        }
    }
    if (fast_tables != 0) {
        FreeMem(fast_tables,sizeof(TankProjectionTables));
        fast_tables = 0;
        reciprocal = fallback_tables.reciprocal;
        projection_scale = fallback_tables.projection_scale;
    }
}

static LONG shift_recip(LONG value)
{
    if (value < 0)
        return -((-value + TANK_RECIP_HALF) >> TANK_RECIP_SHIFT);
    return (value + TANK_RECIP_HALF) >> TANK_RECIP_SHIFT;
}

BOOL TankProjectPoint(const Vec3D *point, const View3D *view,
                      Point3D *screen)
{
    LONG x;
    LONG y;
    LONG scale;

    if (point->z < (WORD)view->near_z)
        return FALSE;
    if ((UWORD)point->z > TANK_RECIP_MAX_Z)
        return M3DProject(point, view, screen);
    scale = (LONG)view->focal_length * reciprocal[(UWORD)point->z];
    x = view->center_x + shift_recip((LONG)point->x * scale);
    y = view->center_y - shift_recip((LONG)point->y * scale);
    if (x < 0 || x >= view->width || y < 0 || y >= view->height)
        return FALSE;
    screen->x = (WORD)x;
    screen->y = (WORD)y;
    return TRUE;
}

BOOL TankPrepareYaw(const Mesh3D *mesh, const Vec3D *translation,
                    UWORD yaw, WORD sine, WORD cosine, const View3D *view,
                    Frame3D *frame)
{
    UWORD index;
    UWORD projected;
    TankAsmProject project;
    TankAsmMeshProject mesh_project;
    const Vec3D *rotated;

    if (mesh == 0 || translation == 0 || view == 0 || frame == 0 ||
        mesh->vertices == 0 || mesh->vertex_count > R3D_MAX_VERTICES)
        return FALSE;
    project.translation = translation;
    project.view = view;
    project.scale = projection_scale;
    rotated = cached_yaw_vertices(mesh,yaw);
    /* The normal tank path has pre-yawed Fast-RAM vertices.  Project a
     * complete mesh with one assembly entry rather than paying a C/asm
     * transition and register save for every vertex.  Out-of-table depths
     * retain the established C projection fallback. */
    if (rotated != 0 && view->focal_length == TANK_ASM_FOCAL) {
        project.screen=frame->screen;
        mesh_project.local=rotated;
        mesh_project.project=&project;
        mesh_project.camera=frame->camera;
        mesh_project.screen=frame->screen;
        mesh_project.projected=frame->projected;
        mesh_project.count=mesh->vertex_count;
        TankFastAsmProjectMesh(&mesh_project);
        for (index=0; index<mesh->vertex_count; ++index)
            if (frame->projected[index] == 2)
                frame->projected[index]=(UBYTE)TankProjectPoint(
                    &frame->camera[index],view,&frame->screen[index]);
    } else {
    for (index = 0; index < mesh->vertex_count; ++index) {
        project.screen = &frame->screen[index];
        if (view->focal_length == TANK_ASM_FOCAL) {
            projected = TankFastAsmYawProjectVertex(
                cosine, sine, &mesh->vertices[index], &project,
                &frame->camera[index]);
            if (projected == 2)
                projected = (UWORD)TankProjectPoint(&frame->camera[index],
                                                     view, &frame->screen[index]);
            frame->projected[index] = (UBYTE)projected;
        } else {
            TankFastAsmYawVertex(cosine, sine, &mesh->vertices[index],
                                 translation, &frame->camera[index]);
            frame->projected[index] = (UBYTE)TankProjectPoint(
                &frame->camera[index], view, &frame->screen[index]);
        }
    }
    }
    frame->mesh = mesh;
    frame->width = view->width;
    frame->height = view->height;
    frame->visible_count = 0;
    return TRUE;
}
