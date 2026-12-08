#include <stdio.h>
#include "tank_tri_clip.h"

static BOOL TrianglesAreInside(const TankTri *triangles, UWORD triangle_count,
                               const View3D *view)
{
    UWORD triangle;
    UWORD coordinate;

    for (triangle = 0; triangle < triangle_count; ++triangle) {
        for (coordinate = 0; coordinate < 6; coordinate += 2) {
            if (triangles[triangle].xy[coordinate] < 0 ||
                triangles[triangle].xy[coordinate] >= view->width ||
                triangles[triangle].xy[coordinate + 1] < 0 ||
                triangles[triangle].xy[coordinate + 1] >= view->height) {
                return FALSE;
            }
        }
    }
    return TRUE;
}

static BOOL TestTriangle(const Vec3D *a, const Vec3D *b, const Vec3D *c,
                         const View3D *view)
{
    TankTri triangles[TANK_TRI_CLIP_MAX - 2];
    UWORD triangle_count;

    if (!TankClipTriangle(a, b, c, view, 7, triangles,
                          TANK_TRI_CLIP_MAX - 2, &triangle_count)) {
        return FALSE;
    }
    if (triangle_count == 0) {
        return FALSE;
    }
    return TrianglesAreInside(triangles, triangle_count, view);
}

int main(void)
{
    View3D view = { 320, 171, 160, 112, 160, 16 };
    Vec3D visible_a = { -20, -10, 100 };
    Vec3D visible_b = { 20, -10, 100 };
    Vec3D visible_c = { 0, 20, 100 };
    Vec3D near_a = { -80, 0, 8 };
    Vec3D near_b = { 80, 0, 80 };
    Vec3D near_c = { 0, 80, 80 };
    Vec3D left_a = { -200, -10, 100 };
    Vec3D left_b = { 20, -10, 100 };
    Vec3D left_c = { 0, 20, 100 };
    Vec3D right_a = { 200, -10, 100 };
    Vec3D right_b = { -20, -10, 100 };
    Vec3D right_c = { 0, 20, 100 };
    Vec3D top_a = { -20, 200, 100 };
    Vec3D top_b = { 20, 0, 100 };
    Vec3D top_c = { 0, 20, 100 };
    Vec3D bottom_a = { -20, -80, 100 };
    Vec3D bottom_b = { 20, 0, 100 };
    Vec3D bottom_c = { 0, 20, 100 };

    if (!TestTriangle(&visible_a, &visible_b, &visible_c, &view)) return 10;
    if (!TestTriangle(&near_a, &near_b, &near_c, &view)) return 11;
    if (!TestTriangle(&left_a, &left_b, &left_c, &view)) return 12;
    if (!TestTriangle(&right_a, &right_b, &right_c, &view)) return 13;
    if (!TestTriangle(&top_a, &top_b, &top_c, &view)) return 14;
    if (!TestTriangle(&bottom_a, &bottom_b, &bottom_c, &view)) return 15;

    puts("Triangle clipping tests passed.");
    return 0;
}
