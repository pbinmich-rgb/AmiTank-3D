/* CPU-only tests. No display takeover or custom-register access. */
#include <stdio.h>
#include "render3d.h"

static int test_math(void)
{
    Mat3D m;
    Vec3D p, t, out;
    UWORD a;

    if (M3DSin(0) != 0 || M3DSin(64) != M3D_ONE ||
        M3DSin(128) != 0 || M3DSin(192) != -M3D_ONE)
        return 101;
    for (a = 0; a < 256; ++a)
        if (M3DSin((UBYTE)(a + 128)) != -M3DSin((UBYTE)a) ||
            M3DCos((UBYTE)a) != M3DSin((UBYTE)(a + 64)))
            return 102;

    p.x = 1; p.y = 2; p.z = 3;
    t.x = 10; t.y = 20; t.z = 30;
    M3DRotation(&m, 0, 0, 0);
    if (!M3DTransform(&m, &p, &t, &out) ||
        out.x != 11 || out.y != 22 || out.z != 33)
        return 103;
    t.x = t.y = t.z = 0;
    M3DRotation(&m, 64, 0, 0);
    if (!M3DTransform(&m, &p, &t, &out) ||
        out.x != 1 || out.y != -3 || out.z != 2)
        return 104;
    M3DRotation(&m, 0, 64, 0);
    if (!M3DTransform(&m, &p, &t, &out) ||
        out.x != 3 || out.y != 2 || out.z != -1)
        return 105;
    M3DRotation(&m, 0, 0, 64);
    if (!M3DTransform(&m, &p, &t, &p) ||
        p.x != -2 || p.y != 1 || p.z != 3)
        return 106;
    p.x = 1024;
    out.x = out.y = out.z = 123;
    if (M3DTransform(&m, &p, &t, &out) ||
        out.x != 123 || out.y != 123 || out.z != 123)
        return 107;
    return 0;
}

static int test_projection(void)
{
    View3D view;
    Vec3D point;
    Point3D out;

    view.width = 320; view.height = 256;
    view.center_x = 160; view.center_y = 128;
    view.focal_length = 128; view.near_z = 16;
    point.x = 32; point.y = 16; point.z = 128;
    if (!M3DProject(&point, &view, &out) || out.x != 192 || out.y != 112)
        return 201;
    point.z = 15;
    if (M3DProject(&point, &view, &out) || out.x != 192 || out.y != 112)
        return 202;
    point.z = -1;
    if (M3DProject(&point, &view, &out))
        return 203;
    point.z = 16; point.x = 1000;
    if (M3DProject(&point, &view, &out))
        return 204;
    point.x = 0; view.focal_length = 0;
    if (M3DProject(&point, &view, &out))
        return 205;
    return 0;
}

static int test_face_order(void)
{
    static const Vec3D vertices[] = {
        {-10,-10,0}, {-10,10,0}, {10,10,0},
        {-10,-10,16}, {-10,10,16}, {10,10,16}
    };
    static const Face3D faces[] = {
        {3,1,{0,1,2}}, {3,2,{3,4,5}}, {3,3,{2,1,0}}
    };
    static const UBYTE order[] = {0,1};
    static const UBYTE invalid[] = {3};
    Mesh3D mesh;
    Frame3D frame;
    Mat3D m;
    Vec3D t;
    View3D view;

    mesh.vertices = vertices; mesh.vertex_count = 6;
    mesh.edges = 0; mesh.edge_count = 0;
    mesh.faces = faces; mesh.face_count = 3;
    t.x = t.y = 0; t.z = 128;
    view.width = 320; view.height = 256;
    view.center_x = 160; view.center_y = 128;
    view.focal_length = 128; view.near_z = 16;
    M3DRotation(&m, 0, 0, 0);
    if (!R3DPrepare(&mesh, &m, &t, &view, 0, 0, &frame) ||
        frame.visible_count != 2 || frame.face_order[0] != 1 ||
        frame.face_order[1] != 0)
        return 301;
    /* Explicit lists override sorting/backface work; caller owns ordering. */
    if (!R3DPrepare(&mesh, &m, &t, &view, order, 2, &frame) ||
        frame.visible_count != 2 || frame.face_order[0] != 0 ||
        frame.face_order[1] != 1)
        return 302;
    if (R3DPrepare(&mesh, &m, &t, &view, invalid, 1, &frame) || frame.mesh != 0)
        return 303;
    t.z = 8;
    if (!R3DPrepare(&mesh, &m, &t, &view, 0, 0, &frame) ||
        frame.visible_count != 1 || frame.face_order[0] != 1)
        return 304;
    t.x = 1000; t.z = 128;
    if (!R3DPrepare(&mesh, &m, &t, &view, 0, 0, &frame) ||
        frame.visible_count != 0)
        return 305;
    mesh.vertex_count = R3D_MAX_VERTICES + 1;
    if (R3DPrepare(&mesh, &m, &t, &view, 0, 0, &frame) || frame.mesh != 0)
        return 306;
    return 0;
}

int main(void)
{
    int result;

    result = test_math();
    if (!result) result = test_projection();
    if (!result) result = test_face_order();
    if (result) {
        printf("3D test failed: %d\n", result);
        return 20;
    }
    puts("3D math and face-order tests passed.");
    return 0;
}
