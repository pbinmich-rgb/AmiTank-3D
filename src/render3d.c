#include "render3d.h"
#include "blitter.h"

static BOOL valid_mesh(const Mesh3D *mesh)
{
    UWORD i, j;

    if (mesh == 0 || mesh->vertices == 0 || mesh->vertex_count == 0 ||
        mesh->vertex_count > R3D_MAX_VERTICES ||
        mesh->edge_count > R3D_MAX_EDGES || mesh->face_count > R3D_MAX_FACES ||
        (mesh->edge_count && mesh->edges == 0) ||
        (mesh->face_count && mesh->faces == 0))
        return FALSE;
    for (i = 0; i < mesh->edge_count; ++i)
        if (mesh->edges[i].a >= mesh->vertex_count ||
            mesh->edges[i].b >= mesh->vertex_count)
            return FALSE;
    for (i = 0; i < mesh->face_count; ++i) {
        if (mesh->faces[i].count < 3 ||
            mesh->faces[i].count > R3D_FACE_VERTICES)
            return FALSE;
        for (j = 0; j < mesh->faces[i].count; ++j)
            if (mesh->faces[i].vertex[j] >= mesh->vertex_count)
                return FALSE;
    }
    return TRUE;
}

BOOL R3DPrepare(const Mesh3D *mesh, const Mat3D *rotation,
                 const Vec3D *translation, const View3D *view,
                 const UBYTE *order, UWORD order_count, Frame3D *frame)
{
    UWORD i, j, k, n, index;
    UWORD a, b;
    LONG area, z;
    BOOL visible;
    const Face3D *face;

    if (frame == 0)
        return FALSE;
    frame->mesh = 0;
    frame->visible_count = 0;
    if (!valid_mesh(mesh) || rotation == 0 || translation == 0 || view == 0 ||
        view->width == 0 || view->width > 1024 ||
        view->height == 0 || view->height > 1024 ||
        view->center_x < 0 || (UWORD)view->center_x >= view->width ||
        view->center_y < 0 || (UWORD)view->center_y >= view->height ||
        view->focal_length == 0 || view->focal_length > 1024 ||
        view->near_z == 0 || view->near_z > 32767 ||
        order_count > R3D_MAX_FACES || (order == 0 && order_count != 0))
        return FALSE;
    if (order != 0)
        for (i = 0; i < order_count; ++i)
            if (order[i] >= mesh->face_count)
                return FALSE;

    for (i = 0; i < mesh->vertex_count; ++i) {
        if (!M3DTransform(rotation, &mesh->vertices[i], translation,
                           &frame->camera[i]))
            return FALSE;
        frame->projected[i] = (UBYTE)M3DProject(&frame->camera[i], view,
                                                &frame->screen[i]);
    }
    frame->width = view->width;
    frame->height = view->height;
    n = order != 0 ? order_count : mesh->face_count;
    for (i = 0; i < n; ++i) {
        index = order != 0 ? order[i] : i;
        face = &mesh->faces[index];
        visible = TRUE;
        for (j = 0; j < face->count; ++j)
            if (!frame->projected[face->vertex[j]])
                visible = FALSE;
        if (!visible)
            continue;

        area = 0;
        z = 0;
        if (order == 0) {
            k = face->count - 1;
            for (j = 0; j < face->count; ++j) {
                a = face->vertex[k];
                b = face->vertex[j];
                area += (LONG)frame->screen[a].x * frame->screen[b].y
                      - (LONG)frame->screen[b].x * frame->screen[a].y;
                z += frame->camera[b].z;
                k = j;
            }
            if (area <= 0)
                continue;
            z /= face->count;
        }
        /* Stable insertion sort; precomputed lists retain supplied order. */
        j = frame->visible_count;
        if (order == 0) {
            while (j > 0 && frame->face_depth[j - 1] < z) {
                frame->face_order[j] = frame->face_order[j - 1];
                frame->face_depth[j] = frame->face_depth[j - 1];
                --j;
            }
        }
        frame->face_order[j] = (UBYTE)index;
        frame->face_depth[j] = z;
        ++frame->visible_count;
    }
    frame->mesh = mesh;
    return TRUE;
}

static BOOL valid_target(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                          const Frame3D *frame)
{
    UWORD p;

    if (planes == 0 || depth == 0 || depth > 8 || frame == 0 ||
        frame->mesh == 0 || bytes_per_row == 0 || bytes_per_row > 128 ||
        (bytes_per_row & 1) || frame->width > bytes_per_row * 8)
        return FALSE;
    for (p = 0; p < depth; ++p)
        if (planes[p] == 0 || ((ULONG)planes[p] & 1))
            return FALSE;
    return TRUE;
}

BOOL R3DWireframe(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
                   const Frame3D *frame, UWORD pen)
{
    UWORD i, a, b;

    if (!valid_target(planes, depth, bytes_per_row, frame))
        return FALSE;
    for (i = 0; i < frame->mesh->edge_count; ++i) {
        a = frame->mesh->edges[i].a;
        b = frame->mesh->edges[i].b;
        if (frame->projected[a] && frame->projected[b])
            BlitLinePen(planes, depth, bytes_per_row,
                         frame->screen[a].x, frame->screen[a].y,
                         frame->screen[b].x, frame->screen[b].y, pen);
    }
    BlitWait();
    return TRUE;
}

BOOL R3DSolid(UBYTE **planes, UWORD depth, UWORD bytes_per_row,
               UBYTE *mask, const Frame3D *frame)
{
    UWORD i, j, p;
    WORD xy[R3D_FACE_VERTICES * 2];
    const Face3D *face;

    if (!valid_target(planes, depth, bytes_per_row, frame) ||
        mask == 0 || ((ULONG)mask & 1))
        return FALSE;
    for (p = 0; p < depth; ++p)
        if (planes[p] == mask)
            return FALSE;
    for (i = 0; i < frame->visible_count; ++i) {
        face = &frame->mesh->faces[frame->face_order[i]];
        for (j = 0; j < face->count; ++j) {
            xy[j * 2] = frame->screen[face->vertex[j]].x;
            xy[j * 2 + 1] = frame->screen[face->vertex[j]].y;
        }
        if (!BlitPolygonFill(planes, depth, bytes_per_row, frame->height,
                              mask, xy, face->count, face->pen))
            return FALSE;
    }
    BlitWait();
    return TRUE;
}
