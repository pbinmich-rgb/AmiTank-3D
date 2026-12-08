#include "tank_tri_clip.h"

typedef struct ClipPoint3D {
    LONG x;
    LONG y;
    LONG z;
} ClipPoint3D;

typedef struct ClipPoint2D {
    LONG x;
    LONG y;
} ClipPoint2D;

static UWORD ClipNear(ClipPoint3D *points, UWORD point_count, LONG near_z)
{
    ClipPoint3D output[TANK_TRI_CLIP_MAX];
    ClipPoint3D a;
    ClipPoint3D b;
    ClipPoint3D intersection;
    UWORD index;
    UWORD output_count;
    BOOL a_inside;
    BOOL b_inside;

    if (point_count > TANK_TRI_CLIP_MAX)
        return 0;
    output_count = 0;

    for (index = 0; index < point_count; ++index) {
        a = points[index];
        b = points[(index + 1) % point_count];
        a_inside = (a.z >= near_z);
        b_inside = (b.z >= near_z);

        if (a_inside) {
            if (output_count >= TANK_TRI_CLIP_MAX)
                return 0;
            output[output_count] = a;
            ++output_count;
        }

        if (a_inside != b_inside) {
            if (output_count >= TANK_TRI_CLIP_MAX)
                return 0;
            intersection.z = near_z;
            intersection.x = a.x + (b.x - a.x) * (near_z - a.z) / (b.z - a.z);
            intersection.y = a.y + (b.y - a.y) * (near_z - a.z) / (b.z - a.z);
            output[output_count] = intersection;
            ++output_count;
        }
    }

    for (index = 0; index < output_count; ++index) {
        points[index] = output[index];
    }

    return output_count;
}

static LONG SideValue(const ClipPoint2D *point, LONG edge, UWORD side)
{
    if (side == 0) {
        return point->x - edge;
    }
    if (side == 1) {
        return edge - point->x;
    }
    if (side == 2) {
        return point->y - edge;
    }
    return edge - point->y;
}

static UWORD ClipSide(ClipPoint2D *points, UWORD point_count, LONG edge, UWORD side)
{
    ClipPoint2D output[TANK_TRI_CLIP_MAX];
    ClipPoint2D a;
    ClipPoint2D b;
    ClipPoint2D intersection;
    LONG a_value;
    LONG b_value;
    UWORD index;
    UWORD output_count;
    BOOL a_inside;
    BOOL b_inside;

    if (point_count > TANK_TRI_CLIP_MAX)
        return 0;
    output_count = 0;

    for (index = 0; index < point_count; ++index) {
        a = points[index];
        b = points[(index + 1) % point_count];
        a_value = SideValue(&a, edge, side);
        b_value = SideValue(&b, edge, side);
        a_inside = (a_value >= 0);
        b_inside = (b_value >= 0);

        if (a_inside) {
            if (output_count >= TANK_TRI_CLIP_MAX)
                return 0;
            output[output_count] = a;
            ++output_count;
        }

        if (a_inside != b_inside) {
            if (output_count >= TANK_TRI_CLIP_MAX)
                return 0;
            if (side < 2) {
                intersection.x = edge;
                intersection.y = a.y + (b.y - a.y) * (edge - a.x) / (b.x - a.x);
            } else {
                intersection.y = edge;
                intersection.x = a.x + (b.x - a.x) * (edge - a.y) / (b.y - a.y);
            }
            output[output_count] = intersection;
            ++output_count;
        }
    }

    for (index = 0; index < output_count; ++index) {
        points[index] = output[index];
    }

    return output_count;
}

BOOL TankClipTriangle(const Vec3D *a, const Vec3D *b, const Vec3D *c,
                      const View3D *view, UWORD pen, TankTri *output,
                      UWORD output_capacity, UWORD *output_count)
{
    ClipPoint3D points3[TANK_TRI_CLIP_MAX];
    ClipPoint2D points2[TANK_TRI_CLIP_MAX];
    UWORD point_count;
    UWORD index;
    UWORD triangle;
    LONG depth;

    if (a == 0 || b == 0 || c == 0 || view == 0 || output == 0 || output_count == 0) {
        return FALSE;
    }
    if (output_capacity == 0 || view->near_z <= 0 || view->focal_length <= 0) {
        return FALSE;
    }
    if (view->width <= 0 || view->height <= 0) {
        return FALSE;
    }

    *output_count = 0;

    points3[0].x = a->x;
    points3[0].y = a->y;
    points3[0].z = a->z;
    points3[1].x = b->x;
    points3[1].y = b->y;
    points3[1].z = b->z;
    points3[2].x = c->x;
    points3[2].y = c->y;
    points3[2].z = c->z;

    point_count = ClipNear(points3, 3, view->near_z);
    if (point_count < 3) {
        return TRUE;
    }

    depth = 0;
    for (index = 0; index < point_count; ++index) {
        points2[index].x = view->center_x + points3[index].x * view->focal_length / points3[index].z;
        points2[index].y = view->center_y - points3[index].y * view->focal_length / points3[index].z;
        depth += points3[index].z;
    }
    depth /= point_count;

    point_count = ClipSide(points2, point_count, 0, 0);
    point_count = ClipSide(points2, point_count, view->width - 1, 1);
    point_count = ClipSide(points2, point_count, 0, 2);
    point_count = ClipSide(points2, point_count, view->height - 1, 3);

    if (point_count < 3) {
        return TRUE;
    }

    for (triangle = 1; triangle + 1 < point_count; ++triangle) {
        if (*output_count >= output_capacity) {
            return FALSE;
        }

        output[*output_count].xy[0] = (WORD)points2[0].x;
        output[*output_count].xy[1] = (WORD)points2[0].y;
        output[*output_count].xy[2] = (WORD)points2[triangle].x;
        output[*output_count].xy[3] = (WORD)points2[triangle].y;
        output[*output_count].xy[4] = (WORD)points2[triangle + 1].x;
        output[*output_count].xy[5] = (WORD)points2[triangle + 1].y;
        output[*output_count].pen = pen;
        output[*output_count].depth = depth;
        *output_count = *output_count + 1;
    }

    return TRUE;
}
