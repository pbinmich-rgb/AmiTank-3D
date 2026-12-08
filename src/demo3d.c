#include <exec/memory.h>
#include <proto/exec.h>
#include <stdio.h>
#include "hw.h"
#include "video.h"
#include "blitter.h"
#include "render3d.h"

static const Vec3D cube_vertices[] = {
    {-36,-36,-36}, {36,-36,-36}, {36,36,-36}, {-36,36,-36},
    {-36,-36,36}, {36,-36,36}, {36,36,36}, {-36,36,36}
};
static const Edge3D cube_edges[] = {
    {0,1}, {1,2}, {2,3}, {3,0}, {4,5}, {5,6}, {6,7}, {7,4},
    {0,4}, {1,5}, {2,6}, {3,7}
};
static const Face3D cube_faces[] = {
    {4,1,{0,3,2,1}}, {4,1,{4,5,6,7}},
    {4,2,{0,4,7,3}}, {4,2,{1,2,6,5}},
    {4,3,{0,1,5,4}}, {4,3,{3,7,6,2}}
};
static const Mesh3D cube = {
    cube_vertices, 8, cube_edges, 12, cube_faces, 6
};

static void background(DemoVideo *v)
{
    /* Initialize each physical buffer once; only plane 0 is used here. */
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  72,224,16,255,BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  112,224,128,255,BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  208,224,192,255,BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  248,224,304,255,BLIT_FILL_KEEP_TOP);
    BlitFillRows(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT, 224, 32);
}

int main(void)
{
    DemoVideo video;
    Frame3D *frame;
    Mat3D rotation;
    Vec3D translation;
    View3D view;
    UWORD angle;
    UWORD initialized;
    int result;

    /* CPU workspace prefers expansion RAM; no frame-loop allocations. */
    frame = (Frame3D *)AllocMem(sizeof(Frame3D), MEMF_FAST | MEMF_CLEAR);
    if (frame == 0)
        frame = (Frame3D *)AllocMem(sizeof(Frame3D), MEMF_PUBLIC | MEMF_CLEAR);
    if (frame == 0) {
        puts("Unable to allocate 3D workspace.");
        return 20;
    }
    if (!VideoOpenBuffered(&video)) {
        FreeMem(frame, sizeof(Frame3D));
        puts("Unable to allocate double-buffered display.");
        return 20;
    }
    view.width = DEMO_WIDTH;
    view.height = DEMO_HEIGHT;
    view.center_y = 128;
    view.focal_length = 112;
    view.near_z = 16;
    translation.y = 0;
    angle = 0;
    initialized = 0;
    result = 0;

    do {
        if (initialized < 2) {
            background(&video);
            ++initialized;
        } else {
            /* Cubes remain inside rows 40..215 for this complete cycle.
             * Preserve the initialized floor and its blank upper planes. */
            BlitFillRect(video.planes[0], DEMO_ROW_BYTES, 0,40,320,176,0);
            BlitFillRect(video.planes[1], DEMO_ROW_BYTES, 0,40,320,176,0);
        }
        M3DRotation(&rotation, angle, (angle * 2) & M3D_ANGLE_MASK,
                    (angle * 3) & M3D_ANGLE_MASK);
        translation.x = M3DSin(angle) / 4096;
        translation.z = 180 + M3DCos(angle) / 1024;

        view.center_x = 80;
        if (!R3DPrepare(&cube, &rotation, &translation, &view, 0, 0, frame) ||
            !R3DWireframe(video.planes, DEMO_DEPTH, DEMO_ROW_BYTES, frame, 3)) {
            result = 20;
            break;
        }
        view.center_x = 240;
        if (!R3DPrepare(&cube, &rotation, &translation, &view, 0, 0, frame) ||
            !R3DSolid(video.planes, DEMO_DEPTH, DEMO_ROW_BYTES, video.mask, frame)) {
            result = 20;
            break;
        }
        VideoSwapBuffers(&video);
        angle = (angle + 2) & M3D_ANGLE_MASK;
    } while (CIAAPRA & CIAF_LMB);

    while (!(CIAAPRA & CIAF_LMB)) {
    }
    BlitWait();
    VideoClose(&video);
    FreeMem(frame, sizeof(Frame3D));
    if (result)
        puts("3D frame preparation or drawing failed.");
    return result;
}
