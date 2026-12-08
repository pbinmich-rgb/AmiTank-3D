/* Run on the Amiga, linked with src/blitter.c and src/video.c. */
#include <stdio.h>
#include <string.h>
#include "blitter.h"
#include "video.h"

static UWORD pixel(const UBYTE *plane, UWORD stride, UWORD x, UWORD y)
{
    return (plane[(ULONG)y * stride + (x >> 3)] >> (7 - (x & 7))) & 1;
}

static int test_lines(DemoVideo *v)
{
    static const WORD delta[] = {
        72,24, 24,72, -24,72, -72,24,
        -72,-24, -24,-72, 24,-72, 72,-24,
        72,0, 0,72, -72,0, 0,-72, 0,0
    };
    UWORD i;
    UWORD x;
    UWORD y;
    UWORD count;
    WORD ex;
    WORD ey;

    for (i = 0; i < 13; ++i) {
        ex = 160 + delta[i * 2];
        ey = 128 + delta[i * 2 + 1];
        BlitClearPlane(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT);
        BlitLinePlane(v->planes[0], DEMO_ROW_BYTES,
                       160, 128, ex, ey, 1, BLIT_LINE_NORMAL, 0);
        BlitWait();
        if (!pixel(v->planes[0], DEMO_ROW_BYTES, 160, 128) ||
            !pixel(v->planes[0], DEMO_ROW_BYTES, ex, ey))
            return 100 + i;
        count = 0;
        for (y = 0; y < DEMO_HEIGHT; ++y)
            for (x = 0; x < DEMO_WIDTH; ++x)
                count += pixel(v->planes[0], DEMO_ROW_BYTES, x, y);
        if (count != (i == 12 ? 1 : 73))
            return 120 + i;
        /* XOR the same line: every bit must return to zero. */
        BlitLinePlane(v->planes[0], DEMO_ROW_BYTES,
                       160, 128, ex, ey, 1, BLIT_LINE_XOR, 0);
        BlitWait();
        for (x = 0; x < DEMO_PLANE_BYTES; ++x)
            if (v->planes[0][x] != 0)
                return 140 + i;
    }
    return 0;
}

static int test_pens(DemoVideo *v)
{
    static const WORD rect[] = {31,20, 80,20, 80,60, 31,60};
    UWORD pen;
    UWORD p;
    UWORD x;
    UWORD y;
    UWORD expected;
    UBYTE background;

    for (pen = 0; pen < 4; ++pen) {
        BlitWait();
        memset(v->planes[0], 0xAA, (size_t)DEMO_PLANE_BYTES);
        memset(v->planes[1], 0x55, (size_t)DEMO_PLANE_BYTES);
        memset(v->mask, 0xFF, (size_t)DEMO_PLANE_BYTES);
        if (!BlitPolygonFill(v->planes, DEMO_DEPTH, DEMO_ROW_BYTES,
                              DEMO_HEIGHT, v->mask, rect, 4, pen))
            return 200;
        for (p = 0; p < DEMO_DEPTH; ++p) {
            background = p ? 0x55 : 0xAA;
            for (y = 0; y < DEMO_HEIGHT; ++y) {
                for (x = 0; x < DEMO_WIDTH; ++x) {
                    expected = (background >> (7 - (x & 7))) & 1;
                    if (x >= 31 && x <= 80 && y > 20 && y <= 60)
                        expected = (pen >> p) & 1;
                    if (pixel(v->planes[p], DEMO_ROW_BYTES, x, y) != expected)
                        return 210 + pen;
                }
            }
        }
    }
    return 0;
}

static int test_masks(DemoVideo *v)
{
    static const WORD shapes[][16] = {
        {160,30, 280,210, 40,210},
        {40,30, 280,30, 160,210},
        {160,55, 245,128, 160,200, 75,128},
        {16,164, 64,164, 64,182, 38,182, 38,222, 16,222},
        {18,18, 19,18, 19,19, 18,19},
        {30,30, 30,30, 60,30, 60,60, 30,60},
        {10,10, 100,10, 200,10},
        {0,0, 319,0, 319,255, 0,255}
    };
    static const UWORD counts[] = {3,3,4,6,4,5,3,4};
    BlitWordRect bounds;
    WORD reverse[16];
    UWORD s;
    UWORD i;
    UWORD x;
    UWORD y;
    UWORD parity;

    for (s = 0; s < 8; ++s) {
        memset(v->mask, 0, (size_t)DEMO_PLANE_BYTES);
        if (!BlitPolygonMask(v->mask, DEMO_ROW_BYTES, DEMO_HEIGHT,
                              shapes[s], counts[s], &bounds))
            return 300 + s;
        for (y = 0; y < DEMO_HEIGHT; ++y) {
            parity = 0;
            for (x = 0; x < DEMO_WIDTH; ++x)
                parity ^= pixel(v->mask, DEMO_ROW_BYTES, x, y);
            if (parity)
                return 310 + s;
        }
        BlitAreaFill(v->mask, DEMO_ROW_BYTES, &bounds);
        BlitWait();
        memcpy(v->planes[0], v->mask, (size_t)DEMO_PLANE_BYTES);

        for (i = 0; i < counts[s]; ++i) {
            reverse[i * 2] = shapes[s][(counts[s] - 1 - i) * 2];
            reverse[i * 2 + 1] = shapes[s][(counts[s] - 1 - i) * 2 + 1];
        }
        memset(v->mask, 0, (size_t)DEMO_PLANE_BYTES);
        if (!BlitPolygonMask(v->mask, DEMO_ROW_BYTES, DEMO_HEIGHT,
                              reverse, counts[s], &bounds))
            return 320 + s;
        BlitAreaFill(v->mask, DEMO_ROW_BYTES, &bounds);
        BlitWait();
        if (memcmp(v->planes[0], v->mask, (size_t)DEMO_PLANE_BYTES))
            return 330 + s;
        /* Check concave cutout and the nonempty arm independently. */
        if (s == 3 && (!pixel(v->mask, DEMO_ROW_BYTES, 24, 200) ||
                       pixel(v->mask, DEMO_ROW_BYTES, 50, 200)))
            return 340;
    }
    return 0;
}

static int test_full_width(DemoVideo *v)
{
    BlitWordRect bounds;
    UWORD i;
    UWORD p;
    UBYTE expected;

    /* Reuse the larger demo allocations as a 1024-pixel-wide bitmap. */
    memset(v->planes[0], 0, (size_t)DEMO_PLANE_BYTES);
    BlitFillPlane(v->planes[0], 128, 2, 1);
    BlitWait();
    for (i = 0; i < DEMO_PLANE_BYTES; ++i)
        if (v->planes[0][i] != (i < 256 ? 0xFF : 0))
            return 400;
    BlitFillRect(v->planes[0], 128, 0, 0, 1024, 2, 0);
    BlitWait();
    for (i = 0; i < DEMO_PLANE_BYTES; ++i)
        if (v->planes[0][i] != 0)
            return 401;

    memset(v->mask, 0, (size_t)DEMO_PLANE_BYTES);
    v->mask[0] = v->mask[128] = 0x80;
    v->mask[127] = v->mask[255] = 1;
    bounds.first_word = 0;
    bounds.top = 0;
    bounds.width_words = 64;
    bounds.height = 2;
    BlitAreaFill(v->mask, 128, &bounds);
    BlitWait();
    for (i = 0; i < DEMO_PLANE_BYTES; ++i)
        if (v->mask[i] != (i < 256 ? 0xFF : 0))
            return 402;

    memset(v->planes[1], 0xFF, (size_t)DEMO_PLANE_BYTES);
    BlitMaskPen(v->planes, 2, 128, v->mask, &bounds, 1);
    for (p = 0; p < 2; ++p) {
        for (i = 0; i < DEMO_PLANE_BYTES; ++i) {
            expected = ((i < 256) != (p != 0)) ? 0xFF : 0;
            if (v->planes[p][i] != expected)
                return 403;
        }
    }
    return 0;
}

static int test_invalid(DemoVideo *v)
{
    static const WORD bad[] = {-1,20, 80,20, 80,60};
    static const WORD good[] = {20,20, 80,20, 80,60};
    UWORD i;

    memset(v->planes[0], 0xAA, (size_t)DEMO_PLANE_BYTES);
    memset(v->planes[1], 0x55, (size_t)DEMO_PLANE_BYTES);
    memset(v->mask, 0xCC, (size_t)DEMO_PLANE_BYTES);
    if (BlitPolygonFill(v->planes, 2, DEMO_ROW_BYTES, DEMO_HEIGHT,
                        v->mask, bad, 3, 1) ||
        BlitPolygonFill(v->planes, 2, DEMO_ROW_BYTES, DEMO_HEIGHT,
                        v->mask, good, 2, 1) ||
        BlitPolygonFill(v->planes, 2, DEMO_ROW_BYTES, DEMO_HEIGHT,
                        v->planes[0], good, 3, 1))
        return 500;
    BlitWait();
    for (i = 0; i < DEMO_PLANE_BYTES; ++i)
        if (v->planes[0][i] != 0xAA || v->planes[1][i] != 0x55 ||
            v->mask[i] != 0xCC)
            return 501;
    return 0;
}

static int test_fill_lines(DemoVideo *v)
{
    static const WORD ends[] = {
        232,152, 184,200, 136,200, 88,152,
        88,104, 136,56, 184,56, 232,104
    };
    UWORD i;
    UWORD x;
    UWORD y;
    UWORD count;
    WORD ex;
    WORD ey;
    WORD top;
    WORD bottom;

    for (i = 0; i < 8; ++i) {
        ex = ends[i * 2];
        ey = ends[i * 2 + 1];
        top = ey < 128 ? ey : 128;
        bottom = ey > 128 ? ey : 128;
        BlitClearPlane(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT);
        BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                      160, 128, ex, ey, BLIT_FILL_KEEP_TOP);
        BlitWait();
        for (y = 0; y < DEMO_HEIGHT; ++y) {
            count = 0;
            for (x = 0; x < DEMO_WIDTH; ++x)
                count += pixel(v->planes[0], DEMO_ROW_BYTES, x, y);
            if (count != (UWORD)(y >= top && y <= bottom))
                return 600 + i;
        }
        /* Reversed endpoints must XOR the normalized line away. */
        BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                      ex, ey, 160, 128, BLIT_FILL_KEEP_TOP);
        BlitWait();
        for (x = 0; x < DEMO_PLANE_BYTES; ++x)
            if (v->planes[0][x])
                return 610 + i;
        BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                      160, 128, ex, ey, BLIT_FILL_SKIP_TOP);
        for (y = 0; y < DEMO_HEIGHT; ++y) {
            count = 0;
            for (x = 0; x < DEMO_WIDTH; ++x)
                count += pixel(v->planes[0], DEMO_ROW_BYTES, x, y);
            if (count != (UWORD)(y > top && y <= bottom))
                return 620 + i;
        }
    }
    return 0;
}

static int test_fill_rows(DemoVideo *v)
{
    UWORD x;
    UWORD y;
    UWORD i;
    UWORD expected;

    memset(v->planes[0], 0, (size_t)DEMO_PLANE_BYTES);
    memset(v->planes[1], 0xA5, (size_t)DEMO_PLANE_BYTES);
    memset(v->mask, 0x3C, (size_t)DEMO_PLANE_BYTES);
    /* Four independent lines, deliberately submitted out of x order. */
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  100, 40, 100, 80, BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  20, 40, 20, 80, BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  140, 40, 140, 80, BLIT_FILL_KEEP_TOP);
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  60, 40, 60, 80, BLIT_FILL_KEEP_TOP);
    if (!BlitFillRows(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT, 50, 20))
        return 630;
    BlitWait();

    /* Invalid requests must preserve the successful result. */
    if (BlitFillRows(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT, 50, 0) ||
        BlitFillRows(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT, 250, 7) ||
        BlitFillRows(v->planes[0], DEMO_ROW_BYTES, DEMO_HEIGHT, 65535U, 1) ||
        BlitFillRows(v->planes[0], 41, DEMO_HEIGHT, 50, 20))
        return 631;
    BlitFillLine(v->planes[0], DEMO_ROW_BYTES,
                  -1, 40, 60, 80, BLIT_FILL_SKIP_TOP);
    BlitWait();

    for (y = 0; y < DEMO_HEIGHT; ++y) {
        for (x = 0; x < DEMO_WIDTH; ++x) {
            expected = 0;
            if (y >= 40 && y <= 80)
                expected = x == 20 || x == 60 || x == 100 || x == 140;
            if (y >= 50 && y < 70)
                expected = (x >= 20 && x <= 60) || (x >= 100 && x <= 140);
            if (pixel(v->planes[0], DEMO_ROW_BYTES, x, y) != expected)
                return 632;
        }
    }
    for (i = 0; i < DEMO_PLANE_BYTES; ++i)
        if (v->planes[1][i] != 0xA5 || v->mask[i] != 0x3C)
            return 633;         /* Deeper plane and scratch untouched. */

    /* One final raster row, then the hardware's encoded 1024-row limit. */
    memset(v->mask, 0, (size_t)DEMO_PLANE_BYTES);
    for (i = 0; i < 1024; ++i) {
        v->mask[i * 2] = 0x80;
        v->mask[i * 2 + 1] = 1;
    }
    if (!BlitFillRows(v->mask, 2, 1024, 1023, 1))
        return 634;
    BlitWait();
    if (v->mask[2046] != 0xFF || v->mask[2047] != 0xFF ||
        v->mask[2044] != 0x80 || v->mask[2045] != 1)
        return 635;
    v->mask[2046] = 0x80;
    v->mask[2047] = 1;
    if (!BlitFillRows(v->mask, 2, 1024, 0, 1024))
        return 636;
    BlitWait();
    for (i = 0; i < DEMO_PLANE_BYTES; ++i)
        if (v->mask[i] != (i < 2048 ? 0xFF : 0))
            return 637;
    return 0;
}

int main(void)
{
    DemoVideo video;
    int result;

    if (!VideoOpen(&video)) {
        puts("Unable to allocate test display.");
        return 20;
    }
    result = test_lines(&video);
    if (!result) result = test_pens(&video);
    if (!result) result = test_masks(&video);
    if (!result) result = test_full_width(&video);
    if (!result) result = test_invalid(&video);
    if (!result) result = test_fill_lines(&video);
    if (!result) result = test_fill_rows(&video);
    BlitWait();
    VideoClose(&video);
    /* Never call stdio while the OS is disabled. */
    if (result) {
        printf("Blitter test failed: %d\n", result);
        return 20;
    }
    puts("Blitter tests passed.");
    return 0;
}
