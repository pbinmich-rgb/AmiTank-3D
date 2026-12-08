#include <exec/types.h>
#include <proto/exec.h>

#include "hw.h"
#include "video.h"
#include "blitter.h"

static void draw_background(DemoVideo *v)
{
    /*
     * First rendering operation after VideoOpen's MEMF_CLEAR allocations.
     * Accumulate two pairs of boundaries into plane 0, then fill once.
     * Plane 1 stays zero here. No clears or scratch-mask copies are needed.
     */
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  72, 224, 16, 255, BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  112, 224, 128, 255, BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  208, 224, 192, 255, BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  248, 224, 304, 255, BLIT_FILL_KEEP_TOP);
    BlitFillRows(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT,
                  224, DEMO_HEIGHT - 224);
}

static void draw_demo(DemoVideo *v)
{
    static const WORD triangle[] = {
        160, 30,
        280, 210,
        40,  210
    };

    static const WORD diamond[] = {
        160, 55,
        245, 128,
        160, 200,
        75,  128
    };

    static const WORD inset[] = {
        160, 92,
        196, 128,
        160, 164,
        124, 128
    };

    static const WORD concave[] = {
        16, 164, 64, 164, 64, 182,
        38, 182, 38, 222, 16, 222
    };

    UWORD y;

    draw_background(v);

    /*
     * Rectangle fills exercise masked first/last words and produce
     * palette colors 1 and 2.
     */
    BlitFillRect(v->planes[0], DEMO_ROW_BYTES,
                 18, 18, 72, 34, 1);

    BlitFillRect(v->planes[1], DEMO_ROW_BYTES,
                 230, 18, 72, 34, 1);

    /* Line fan: good for visually checking every blitter octant. */
    for (y = 48; y < 224; y += 16) {
        BlitLinePen(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES,
                    160, 128, 8, (WORD)y, 1);
        BlitLinePen(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES,
                    160, 128, 311, (WORD)y, 2);
    }

    /* Painter order: later filled polygons replace earlier colors. */
    BlitPolygonFill(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES, DEMO_HEIGHT,
                     v->mask, triangle, 3, 3);
    BlitPolygonFill(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES, DEMO_HEIGHT,
                     v->mask, diamond, 4, 2);
    BlitPolygonFill(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES, DEMO_HEIGHT,
                     v->mask, inset, 4, 0);
    BlitPolygonFill(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES, DEMO_HEIGHT,
                     v->mask, concave, 6, 1);

    BlitPolygonOutline(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES,
                       triangle, 3, 1);
    BlitPolygonOutline(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES,
                       diamond, 4, 3);

    BlitWait();
}

int main(void)
{
    DemoVideo video;

    if (!VideoOpen(&video))
        return 20;

    draw_demo(&video);

    /*
     * Left mouse button is active low on CIA-A PRA bit 6.
     * No Intuition input handling is used.
     */
    while (CIAAPRA & CIAF_LMB) {
    }

    while (!(CIAAPRA & CIAF_LMB)) {
    }

    BlitWait();
    VideoClose(&video);

    return 0;
}
