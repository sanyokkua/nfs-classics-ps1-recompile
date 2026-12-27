/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The console's GPU against the rules of the hardware documentation, with values worked out by hand or measured. */
#include "../hw/gpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Log { /* what the callbacks told */
    int64_t now;
    int irq, vblank, hblank, irqs, vblanks, hblanks, fields, dots, line_dots;
    int64_t last_vblank, last_field, last_hblank;
    uint64_t mark; /* of everything, with its time */
} Log;

static int checks, faults;
static PsxGpu g, twin;
static Log seen, other;

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %lld (%llXh), expected %lld (%llXh)\n", line, what, (long long)got, (long long)got & 0xFFFFFFFF,
           (long long)want, (long long)want & 0xFFFFFFFF);
}
static void near(int line, const char *what, int64_t got, int64_t want, int64_t off) {
    equal(line, what, got, llabs(got - want) <= off ? got : want); }
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))
#define NEAR(what, want, off) near(__LINE__, #what, (int64_t)(what), (int64_t)(want), off)

enum { GP0 = 0x1F801810, GP1 = 0x1F801814 };
#define STAT (psx_gpu_peek(&g, GP1))
#define BIT(n) (STAT >> (n) & 1)
#define P(x, y) (((uint32_t)(y) & 0xFFFF) << 16 | ((uint32_t)(x) & 0xFFFF))
#define SEND(...) send((const uint32_t[]){__VA_ARGS__}, (int)(sizeof(const uint32_t[]){__VA_ARGS__} / 4))
#define DRAW(...) (SEND(__VA_ARGS__), finish())
#define DOT(x, y) g.vram[y][x]

static void note(Log *l, int what, int value) {
    l->mark = (l->mark * 31 + (uint64_t)(what * 1000 + value)) * 1099511628211u + (uint64_t)l->now; }
static void on_irq(void *u, int level) { Log *l = u; l->irq = level, l->irqs += level, note(l, 1, level); }
static void on_vblank(void *u, int level)
{
    Log *l = u;
    l->vblank = level, l->vblanks += level, note(l, 2, level);
    if (level) l->last_vblank = l->now;
}
static void on_hblank(void *u, int level)
{
    Log *l = u;
    l->hblank = level, l->hblanks += level, note(l, 3, level);
    if (level) l->last_hblank = l->now, l->line_dots = l->dots, l->dots = 0;
}
static void on_dots(void *u, int count) { ((Log *)u)->dots += count; }
static void on_field(void *u) { Log *l = u; l->fields++, l->last_field = l->now, note(l, 4, 0); }

static void run_one(PsxGpu *p, Log *l, int64_t n) /* so that the callbacks know the time */
{
    while (n > 0) {
        int64_t step = psx_gpu_next(p);
        if (step > n) step = n;
        l->now += step, n -= step;
        psx_gpu_run(p, step);
    }
}
static void run(int64_t n) { run_one(&g, &seen, n); }
static void gp1(uint32_t w) { psx_gpu_write(&g, GP1, w); }
static void send(const uint32_t *w, int n) { while (n--) psx_gpu_write(&g, GP0, *w++); }
static int64_t finish(void) /* until bit 26; the time that took */
{
    int64_t from = seen.now;
    while (!BIT(26) && seen.now - from < 40000000) run(psx_gpu_next(&g) < 5 ? psx_gpu_next(&g) : 5);
    return seen.now - from;
}
static int64_t until(int bit, unsigned level) /* time until a status bit has the level */
{
    int64_t from = seen.now;
    while (BIT(bit) != level && seen.now - from < 40000000) run(1);
    return seen.now - from;
}

static void connect(PsxGpu *p, Log *l)
{
    p->irq = on_irq, p->vblank = on_vblank, p->hblank = on_hblank, p->dots = on_dots, p->field = on_field, p->user = l;
}

static void power(void)
{
    memset(&seen, 0, sizeof seen);
    connect(&g, &seen);
    psx_gpu_speed(&g, 0), psx_gpu_want_dots(&g, 0);
    psx_gpu_reset(&g);
}
static void reset(void) /* and the whole video memory is the drawing area */
{
    power();
    SEND(0xE1000400, 0xE3000000, 0xE4000000 | 1023 | 511 << 10);
}
static void paint(int x, int y, int w, int h, uint16_t c)
{
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) DOT(i & 1023, j & 511) = c;
}
static int count(int x, int y, int w, int h, uint16_t c) /* pixels that are not c */
{
    int n = 0;
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) n += DOT(i & 1023, j & 511) != c;
    return n;
}
static uint32_t dice(uint32_t n)
{
    static uint32_t seed = 12345;
    seed = seed * 1664525 + 1013904223;
    return (seed >> 8) % n;
}

/* ==== Registers ==== */

static void registers(void)
{
    memset(&g, 0xFF, sizeof g);
    power();
    EQ(STAT, 0x14802000), EQ(seen.mark, 0), EQ(DOT(1023, 511), 0), EQ(g.in_vblank, 1), EQ(g.in_hblank, 1);
    EQ(psx_gpu_read(&g, GP1), 0x14802000), EQ(psx_gpu_read(&g, GP0), 0);

    SEND(0xE1FFFFFF), EQ(STAT & 0xFFFF, 0x27FF);          /* bit 15 only with GP1(09h) */
    gp1(0x09000001), EQ(BIT(15), 1), gp1(0x09000000), EQ(BIT(15), 0);
    SEND(0xE1000000, 0xE6000003), EQ(STAT & 0x1FFF, 0x1800), SEND(0xE6000001), EQ(STAT & 0x1FFF, 0x800);
    gp1(0x03000000), EQ(BIT(23), 0), gp1(0x03000001), EQ(BIT(23), 1);
    gp1(0x08000001), EQ(STAT >> 16 & 0x7F, 0x02), gp1(0x08000002), EQ(STAT >> 16 & 0x7F, 0x04);
    gp1(0x08000004), EQ(STAT >> 16 & 0x7F, 0x08), gp1(0x08000008), EQ(STAT >> 16 & 0x7F, 0x10);
    gp1(0x08000010), EQ(STAT >> 16 & 0x7F, 0x20), gp1(0x08000020), EQ(STAT >> 16 & 0x7F, 0x40);
    gp1(0x08000040), EQ(STAT >> 16 & 0x7F, 0x01), gp1(0x08000080), EQ(BIT(14), 1), gp1(0x08000000);

    SEND(0x1F000000), EQ(BIT(24), 1), EQ(seen.irq, 1), EQ(seen.irqs, 1), SEND(0x1F000000), EQ(seen.irqs, 1);
    gp1(0x02000000), EQ(BIT(24), 0), EQ(seen.irq, 0);
    for (uint32_t d = 0; d < 4; d++) gp1(0x04000000 | d), EQ(STAT >> 29 & 3, d), EQ(BIT(25), d == 1 || d == 2);

    /* GP1(10h) */
    SEND(0xE20ABCDE, 0xE3014CA3, 0xE4012345, 0xE53FFFFF);
    gp1(0x10000002), EQ(psx_gpu_read(&g, GP0), 0xABCDE), EQ(psx_gpu_read(&g, GP0), 0xABCDE);
    gp1(0x10000003), EQ(psx_gpu_read(&g, GP0), 0x14CA3), gp1(0x11000004), EQ(psx_gpu_read(&g, GP0), 0x12345);
    gp1(0x50000005), EQ(psx_gpu_read(&g, GP0), 0x3FFFFF);
    gp1(0x10000002), EQ(psx_gpu_read(&g, GP0), 0x3ABCDE); /* the upper bits stay */
    gp1(0x10000006), EQ(psx_gpu_read(&g, GP0), 0x3ABCDE), gp1(0x30000007), EQ(psx_gpu_read(&g, GP0), 0x3ABCDE);
    gp1(0x9FFFFFF7), EQ(psx_gpu_read(&g, GP0), 2), gp1(0x10000008), EQ(psx_gpu_read(&g, GP0), 0);
    SEND(0xE2000001), EQ(psx_gpu_read(&g, GP0), 0);

    /* not commands */
    uint32_t before = STAT;
    gp1(0x40000000), gp1(0x80000000), gp1(0xC3000000), gp1(0x23000000), gp1(0x3F000000), gp1(0x0A000001), EQ(STAT, before);
    SEND(0x00123456, 0x04FFFFFF, 0x1E000000, 0xE0000000, 0xE7FFFFFF, 0xEFFFFFFF, 0x03000000), EQ(STAT, before);

    /* GP1(00h) keeps the picture memory; the screen blanks at once */
    DOT(5, 5) = 77, run(100000), EQ(seen.vblank, 0), gp1(0x00000000);
    EQ(STAT, 0x14802000), EQ(DOT(5, 5), 77), EQ(seen.vblank, 1), EQ(g.setting[0] | g.setting[1] | g.setting[2] | g.setting[3], 0);
    int64_t fresh = seen.now;
    int vblanks = seen.vblanks;
    run(2000), gp1(0x00000000), EQ(seen.vblanks, vblanks), fresh = seen.now;
    while (seen.vblanks == vblanks) run(1);
    NEAR(seen.now - fresh, 257 * 3412.5 * 33868800 / 53693175, 1);
}

/* ==== Polygons ==== */

static int covered(const int v[6], int x, int y) /* by the rule: left and upper edges belong to it, right and lower do not */
{
    int64_t area = (int64_t)(v[2] - v[0]) * (v[5] - v[1]) - (int64_t)(v[4] - v[0]) * (v[3] - v[1]);
    if (!area) return 0;
    for (int i = 0; i < 3; i++) {
        int a = i * 2, b = (area > 0 ? i + 1 : i + 2) % 3 * 2, dx = v[b] - v[a], dy = v[b + 1] - v[a + 1];
        int64_t side = (int64_t)dx * (y - v[a + 1]) - (int64_t)dy * (x - v[a]);
        if (side < 0 || (side == 0 && !(dy < 0 || (dy == 0 && dx > 0)))) return 0;
    }
    return 1;
}

static void coverage(void)
{
    reset();
    for (int n = 0; n < 400; n++) {
        int size = n < 200 ? 24 : 90, v[6], bad = 0;
        for (int i = 0; i < 6; i++) v[i] = (int)dice((uint32_t)size);
        paint(0, 0, 96, 96, 0);
        DRAW(0x20FFFFFF, P(v[0], v[1]), P(v[2], v[3]), P(v[4], v[5]));
        for (int y = 0; y < 96; y++) for (int x = 0; x < 96; x++) bad += covered(v, x, y) != (DOT(x, y) == 0x7FFF);
        EQ(bad, 0);
    }
    /* A quad covers what its triangles 1,2,3 and 2,3,4 do, and nothing twice */
    paint(0, 0, 96, 96, 0), SEND(0xE1000420), DRAW(0x2A080808, P(10, 10), P(50, 10), P(10, 50), P(50, 50));
    EQ(count(10, 10, 40, 40, 0x0421), 0), EQ(count(0, 0, 96, 96, 0), 1600);
    /* Measured on the console, a quad's edges: 48,48 to 176,32 and 176,32 to 208,160 */
    reset(), DRAW(0x28FFFFFF, P(48, 48), P(176, 32), P(64, 144), P(208, 160));
    EQ(DOT(167, 33), 0), EQ(DOT(168, 33), 0x7FFF), EQ(DOT(176, 33), 0x7FFF), EQ(DOT(177, 33), 0), EQ(DOT(111, 40), 0),
        EQ(DOT(112, 40), 0x7FFF);
    EQ(DOT(198, 159), 0), EQ(DOT(199, 159), 0x7FFF), EQ(DOT(207, 159), 0x7FFF), EQ(DOT(208, 159), 0);
}

static int shows(uint32_t a, uint32_t b, uint32_t c) /* a flat triangle, is anything of it drawn? */
{
    paint(0, 0, 1024, 512, 0), DRAW(0x20FFFFFF, a, b, c);
    return count(0, 0, 1024, 512, 0) != 0;
}

static void polygon_limits(void)
{
    reset();
    EQ(shows(P(0, 0), P(1023, 0), P(0, 20)), 1), EQ(shows(P(-1, 0), P(1023, 0), P(0, 20)), 0);
    EQ(shows(P(0, 0), P(0, 511), P(20, 0)), 1), EQ(shows(P(0, -1), P(0, 511), P(20, 0)), 0);
    EQ(shows(P(5, 5), P(5, 5), P(5, 5)), 0), EQ(shows(P(5, 5), P(50, 5), P(20, 5)), 0);
    EQ(shows(P(0xF800, 0), P(0xF80A, 0), P(0xF800, 0xF80A)), 1);   /* bits 11-15 do not count */
    EQ(DOT(9, 0), 0x7FFF);
    /* of a quad each half alone */
    paint(0, 0, 1024, 512, 0), DRAW(0x28FFFFFF, P(-600, 0), P(10, 0), P(10, 40), P(500, 20)), EQ(DOT(100, 20) == 0x7FFF, 1);
    EQ(count(0, 0, 10, 50, 0x7FFF) < 500, 1);
    paint(0, 0, 1024, 512, 0), DRAW(0x28FFFFFF, P(-1000, 0), P(100, 0), P(20, 40), P(500, 20));
    EQ(DOT(100, 20), 0x7FFF), EQ(DOT(5, 5), 0);
    /* drawing area, both corners in it, and offset */
    paint(0, 0, 1024, 512, 0), SEND(0xE3000000 | 10 | 12 << 10, 0xE4000000 | 19 | 14 << 10, 0xE5000000 | 5 | (0x7FF & -3) << 11);
    DRAW(0x20FFFFFF, P(0, 0), P(200, 0), P(0, 200)), EQ(count(10, 12, 10, 3, 0x7FFF), 0), EQ(count(0, 0, 300, 300, 0), 30);
    paint(0, 0, 1024, 512, 0), SEND(0xE3000000, 0xE4000000 | 1023 | 511 << 10), DRAW(0x60FFFFFF, P(0, 3), P(2, 1)),
        EQ(DOT(5, 0), 0x7FFF), EQ(DOT(7, 0), 0);
    SEND(0xE3000000 | 20, 0xE4000000 | 19 | 511 << 10), paint(0, 0, 64, 64, 0), DRAW(0x60FFFFFF, P(0, 3), P(50, 50)),
        EQ(count(0, 0, 64, 64, 0), 0);
}

static void interpolation(void)
{
    /* Measured on the console: rows of quads w pixels wide, one line high, u from 0 to 1: the texel changes at the first
     * x with x * floor(4096 / w) + 2048 >= 4096 */
    reset();
    paint(512, 0, 1, 1, 0x001F), paint(513, 0, 1, 1, 0x03E0), SEND(0xE1000508);
    for (int w = 1; w < 256; w++) {
        int change = (2048 + 4096 / w - 1) / (4096 / w), bad = 0;
        DRAW(0x2D000000, P(0, 1), 0, P(w, 1), 0x05080001, P(0, 2), 0, P(w, 2), 1);
        for (int x = 0; x < w; x++) bad += DOT(x, 1) != (x < change ? 0x001F : 0x03E0);
        EQ(bad, 0);
        if (w == 240) EQ(DOT(120, 1), 0x001F), EQ(DOT(121, 1), 0x03E0);
        if (w == 254) EQ(DOT(127, 1), 0x001F), EQ(DOT(128, 1), 0x03E0);
    }
    /* Measured: a shaded triangle, 24,720 pixels; here six of them */
    reset(), DRAW(0x300000FF, P(40, 223), 0xFF00, P(280, 223), 0xFF0000, P(160, 16));
    EQ(DOT(160, 17), 31 << 10), EQ(DOT(41, 222), 31), EQ(DOT(279, 222), 31 << 5), EQ(DOT(160, 16), 0),
        EQ(DOT(103, 116), 15 | 16 << 10);
    EQ(DOT(110, 116), 14 | 1 << 5 | 16 << 10);
    /* The order of the corners does not matter */
    reset();
    static const uint8_t ORDER[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    static uint16_t first[80][80];
    SEND(0xE1000600);
    for (int n = 0; n < 60; n++) {
        uint32_t at[3], colour[3];
        for (int i = 0; i < 3; i++) at[i] = P(dice(80), dice(80)), colour[i] = dice(0x1000000);
        for (int k = 0; k < 6; k++) {
            const uint8_t *o = ORDER[k];
            paint(0, 0, 80, 80, 0), DRAW(0x30000000 | colour[o[0]], at[o[0]], colour[o[1]], at[o[1]], colour[o[2]], at[o[2]]);
            for (int y = 0; y < 80; y++) {
                if (!k) memcpy(first[y], g.vram[y], sizeof first[y]);
                else EQ(memcmp(first[y], g.vram[y], sizeof first[y]), 0);
            }
        }
    }
}

/* ==== Colours ==== */

static void colours(void)
{
    static const int OFFSET[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
    /* Blending: every pair of 5-bit values, in each colour */
    reset();
    for (int mode = 0; mode < 4; mode++) {
        int bad = 0;
        SEND(0xE1000400 | (uint32_t)mode << 5);
        for (int f = 0; f < 32; f++) {
            for (int b = 0; b < 32; b++) DOT(b, 0) = (uint16_t)(b | (31 - b) << 5 | b << 10);
            DRAW(0x62000000 | (uint32_t)(f * 8 | f * 8 << 8 | (31 - f) * 8 << 16), P(0, 0), P(32, 1));
            for (int b = 0; b < 32; b++) {
                int back[3] = {b, 31 - b, b}, front[3] = {f, f, 31 - f}, want = 0;
                for (int i = 0; i < 3; i++) {
                    int v = mode == 0 ? (back[i] + front[i]) / 2 : mode == 1 ? back[i] + front[i] :
                            mode == 2 ? back[i] - front[i] : back[i] + front[i] / 4;
                    want |= (v < 0 ? 0 : v > 31 ? 31 : v) << i * 5;
                }
                bad += DOT(b, 0) != want;
            }
        }
        EQ(bad, 0);
    }
    /* Dithering: shaded or modulated polygons and all lines, not flat polygons, raw textures or rectangles */
    reset(), SEND(0xE1000600);
    for (int c = 0; c < 256; c += 5) {
        int bad = 0;
        uint32_t w = (uint32_t)c * 0x010101;
        DRAW(0x30000000 | w, P(0, 0), w, P(16, 0), w, P(0, 16));
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            int v = c + OFFSET[y & 3][x & 3];
            v = (v < 0 ? 0 : v > 255 ? 255 : v) >> 3, bad += DOT(x, y) != (v | v << 5 | v << 10);
        }
        EQ(bad, 0);
    }
    DRAW(0x20040404, P(0, 0), P(16, 0), P(0, 16)), EQ(count(0, 0, 8, 8, 0), 0);
    DRAW(0x60040404, P(0, 0), P(16, 16)), EQ(count(0, 0, 8, 8, 0), 0);
    DRAW(0x40070707, P(0, 0), P(15, 0)), EQ(DOT(0, 0), 0), EQ(DOT(3, 0), 0x0421);
    /* Modulation: texel * colour / 16, then dithering */
    paint(512, 0, 256, 256, 0x8000 | 20 | 10 << 5 | 31 << 10);
    SEND(0xE1000400), DRAW(0x24FF8040, P(0, 0), 0, P(16, 0), 0x01080000, P(0, 16), 0),
        EQ(DOT(1, 1), 0x8000 | 10 | 10 << 5 | 31 << 10);
    SEND(0xE1000600), DRAW(0x24FF8047, P(0, 0), 0, P(16, 0), 0x01080000, P(0, 16), 0); /* red 20 * 47h / 16 = 88 */
    EQ(DOT(0, 0) & 31, 84 >> 3), EQ(DOT(1, 0) & 31, 88 >> 3), EQ(DOT(1, 1) & 31, 86 >> 3);
    DRAW(0x25FF8047, P(0, 0), 0, P(16, 0), 0x01080000, P(0, 16), 0), EQ(DOT(0, 0), 0x8000 | 20 | 10 << 5 | 31 << 10);
    SEND(0xE1000708), DRAW(0x64000047, P(0, 0), 0, P(8, 8)), EQ(count(0, 0, 8, 8, 0x8000 | 11), 0);
}

static void mask_bits(void)
{
    reset(), paint(0, 0, 64, 64, 0x8001), SEND(0xE6000002);
    DRAW(0x60FFFFFF, P(0, 0), P(8, 8)), DRAW(0x20FFFFFF, P(0, 0), P(8, 0), P(0, 8)), DRAW(0x40FFFFFF, P(0, 0), P(8, 8)),
        EQ(count(0, 0, 64, 64, 0x8001), 0);
    DRAW(0x02FFFFFF, P(16, 0), P(16, 4)), EQ(count(16, 0, 16, 4, 0x7FFF), 0);                /* a fill does not look */
    SEND(0xE6000001), DRAW(0x60FFFFFF, P(0, 0), P(8, 8)), EQ(count(0, 0, 8, 8, 0xFFFF), 0);  /* set */
    DRAW(0x02FFFFFF, P(16, 0), P(16, 4)), EQ(count(16, 0, 16, 4, 0x7FFF), 0);                /* nor set */
    DRAW(0xA0000000, P(0, 0), P(2, 1), 0x00020001), EQ(DOT(0, 0), 0x8001), EQ(DOT(1, 0), 0x8002);
    SEND(0xE6000003), DRAW(0xA0000000, P(0, 0), P(2, 1), 0x00040003), EQ(DOT(0, 0), 0x8001);
    paint(40, 0, 8, 8, 5), DRAW(0x80000000, P(40, 0), P(0, 0), P(8, 8)), EQ(DOT(0, 0), 0x8001);
    DRAW(0x80000000, P(40, 0), P(100, 0), P(8, 8)), EQ(count(100, 0, 8, 8, 0x8005), 0);
}

/* ==== Textures ==== */

static void textures(void)
{
    /* 4 bits: page 320,256; palette at 48,300 */
    reset();
    for (int i = 0; i < 16; i++) DOT(48 + i, 300) = (uint16_t)(0x100 + i);
    paint(320, 256, 64, 256, 0x3210), DOT(320, 256) = 0xBA98;
    const uint32_t clut = (3u | 300u << 6) << 16;
    DRAW(0xE1000415, 0x65000000, P(0, 0), clut, P(16, 2));
    for (int i = 0; i < 16; i++) EQ(DOT(i, 0), i < 4 ? 0x108 + i : 0x100 + i % 4), EQ(DOT(i, 1), 0x100 + i % 4);
    DRAW(0x2D000000, P(0, 8), clut, P(16, 8), 0x00150010, P(0, 24), 0x1000, P(16, 24), 0x1010), EQ(DOT(3, 8), 0x10B),
        EQ(DOT(15, 23), 0x103);
    /* transparent is the colour 0000h, not the index 0 */
    DOT(49, 300) = 0, SEND(0x01000000), paint(0, 0, 16, 2, 9), DRAW(0x65000000, P(0, 0), clut, P(16, 2));
    EQ(DOT(4, 0), 0x100), EQ(DOT(5, 0), 9), EQ(DOT(6, 0), 0x102);
    /* 8 bits, and the palette runs over the right side */
    DRAW(0xE1000495), paint(320, 256, 128, 1, 0xFF01), DOT(1008 + 1, 7) = 0x111, DOT((1008 + 255) & 1023, 7) = 0x222;
    DRAW(0x65000000, P(0, 0), (63u | 7u << 6) << 16, P(4, 1)), EQ(DOT(0, 0), 0x111), EQ(DOT(1, 0), 0x222), EQ(DOT(2, 0), 0x111);
    /* 15 bits; 3 is the same as 2; a page runs over the right side in the same row */
    for (uint32_t depth = 2; depth < 4; depth++) {
        paint(0, 0, 256, 1, 0x55), paint(960, 0, 64, 1, 0x66), DRAW(0xE100040F | depth << 7),
            DRAW(0x65000000, P(0, 100), 0, P(255, 1));
        EQ(count(0, 100, 64, 1, 0x66), 0), EQ(count(64, 100, 191, 1, 0x55), 0);
    }
    /* semi-transparent only where bit 15 is set */
    DOT(512, 0) = 0x8000 | 10, DOT(513, 0) = 10, paint(0, 0, 2, 1, 20), DRAW(0xE1000528, 0x67000000, P(0, 0), 0, P(2, 1));
    EQ(DOT(0, 0), 0x8000 | 30), EQ(DOT(1, 0), 10), DRAW(0x65000000, P(0, 0), 0, P(2, 1)), EQ(DOT(0, 0), 0x800A);
    /* window: (u and not mask * 8) or (offset and mask) * 8 */
    for (int i = 0; i < 256; i++) DOT(512 + i, 40) = (uint16_t)(i + 1);
    for (int n = 0; n < 40; n++) {
        unsigned m = dice(32), o = dice(32), bad = 0;
        SEND(0xE2000000 | m | o << 10), DRAW(0x65000000, P(0, 200), 40 << 8, P(256, 1));
        for (unsigned u = 0; u < 256; u++) bad += DOT(u, 200) != ((u & ~(m * 8)) | (o & m) * 8) + 1;
        DRAW(0x2D000000, P(0, 201), 40 << 8, P(255, 201), (0x108u << 16) | 40 << 8 | 255, P(0, 202), 40 << 8, P(255, 202),
            40 << 8 | 255);
        for (unsigned u = 0; u < 255; u++) bad += DOT(u, 201) != ((u & ~(m * 8)) | (o & m) * 8) + 1;
        EQ(bad, 0);
    }
    /* a textured polygon leaves its page behind, but not dithering, drawing to the display, flips */
    SEND(0xE1003600), DRAW(0x25000000, P(0, 0), 0, P(1, 0), 0xFFFF0000, P(0, 1), 0), EQ(g.mode, 0x3FFF);
    SEND(0xE1000000), DRAW(0x25000000, P(0, 0), 0, P(1, 0), 0xFFFF0000, P(0, 1), 0), EQ(g.mode, 0x9FF);
    DRAW(0x37000000, P(0, 0), 0, 0, P(1, 0), 0x00120000, 0, P(0, 1), 0), EQ(g.mode, 0x12);
    /* a polygon's u and v are 8 bits also between the corners */
    SEND(0xE2000000);
    DRAW(0x25000000, P(0, 210), 40 << 8 | 250, P(6, 210), 0x01080000 | 40 << 8 | 255, P(0, 216), 40 << 8 | 250),
        EQ(DOT(0, 210), 251), EQ(DOT(1, 210), 252);
}

static void rectangles(void)
{
    reset();
    static const int SIDE[4] = {0, 1, 8, 16};
    for (uint32_t s = 1; s < 4; s++) {
        paint(0, 0, 40, 40, 0), DRAW(0x60FFFFFF | s << 27, P(3, 4)), EQ(count(0, 0, 40, 40, 0), SIDE[s] * SIDE[s]);
        EQ(count(3, 4, SIDE[s], SIDE[s], 0x7FFF), 0);
    }
    const uint32_t sizes[][3] = {{0, 5, 0}, {0x400, 5, 0}, {5, 0, 0}, {5, 0x200, 0}, {0x401, 1, 1}, {0x7FF, 1, 1023},
        {1023, 511, 1023 * 511}, {3, 2, 6}};
    for (int i = 0; i < 8; i++) paint(0, 0, 1024, 512, 0), DRAW(0x60FFFFFF, P(0, 0), P(sizes[i][0], sizes[i][1])),
        EQ(count(0, 0, 1024, 512, 0), sizes[i][2]);
    /* u wraps at 256; odd starts take the wrong texel once in each part of the cache (documented examples) */
    for (int i = 0; i < 256; i++) DOT(512 + i, 0) = (uint16_t)(i + 1);
    SEND(0xE1000508), DRAW(0x65000000, P(0, 100), 254, P(4, 1)), EQ(DOT(1, 100), 256), EQ(DOT(2, 100), 1);
    static const int ODD15[] = {9, 10, 11, 11, 13, 14, 15, 15};
    DRAW(0x65000000, P(0, 100), 9, P(8, 1));
    for (int i = 0; i < 8; i++) EQ(DOT(i, 100), ODD15[i] + 1);
    DRAW(0xE3000003, 0x65000000, P(0, 101), 9, P(8, 1), 0xE3000000); /* cut off at the left: the same pairs */
    for (int i = 3; i < 8; i++) EQ(DOT(i, 101), ODD15[i] + 1);
    for (int i = 0; i < 16; i++) DOT(0 + i, 300) = (uint16_t)(i + 1);
    for (int i = 0; i < 64; i++) DOT(640 + i,
        0) = (uint16_t)(i % 4 == 0 ? 0x3210 : i % 4 == 1 ? 0x7654 : i % 4 == 2 ? 0xBA98 : 0xFEDC);
    SEND(0xE100040A, 0xE200001F), DRAW(0x65000000, P(0, 102), (300u << 6) << 16 | 1, P(10, 1)); /* a window of 8 texels */
    static const int ODD4[] = {1, 2, 3, 4, 5, 6, 7, 8, 1, 2};
    for (int i = 0; i < 10; i++) EQ(DOT(i, 102), ODD4[i] + 1);
    /* flips: u or 1, going down; v going down */
    SEND(0xE2000000, 0xE1001508), DRAW(0x65000000, P(0, 103), 8, P(8, 1));
    for (int i = 0; i < 8; i++) EQ(DOT(i, 103), 9 - i + 1);
    for (int i = 0; i < 8; i++) DOT(512, i) = (uint16_t)(100 + i);
    SEND(0xE1002508), DRAW(0x65000000, P(0, 110), 5 << 8, P(1, 6));
    for (int i = 0; i < 6; i++) EQ(DOT(0, 110 + i), 105 - i);
    /* The palette in the cache: a changed one is seen after GP0(01h) or another palette */
    reset(), paint(640, 0, 16, 16, 0x1111), DOT(1, 300) = 7, DOT(1, 301) = 8, SEND(0xE100040A);
    const uint32_t a = (300u << 6) << 16, b = (301u << 6) << 16;
    DRAW(0x65000000, P(0, 0), a, P(1, 1)), EQ(DOT(0, 0), 7), DOT(1, 300) = 9;
    DRAW(0x65000000, P(0, 0), a, P(1, 1)), EQ(DOT(0, 0), 7), DRAW(0x01000000, 0x65000000, P(0, 0), a, P(1, 1)), EQ(DOT(0, 0), 9);
    DOT(1, 300) = 10, DRAW(0x65000000, P(0, 0), b, P(1, 1)), DRAW(0x65000000, P(0, 0), a, P(1, 1)), EQ(DOT(0, 0), 10);
    /* 8 bits with A, 4 bits with B, 8 bits with A: only colours 0-15 are read again */
    DOT(17, 300) = 20, SEND(0xE100048A, 0x01000000), paint(704, 0, 8, 8, 0x1101);
    SEND(0xE100048B), DRAW(0x65000000, P(0, 0), a, P(2, 1)), EQ(DOT(0, 0), 10), EQ(DOT(1, 0), 20);
    DOT(1, 300) = 11, DOT(17, 300) = 21, DRAW(0xE100040B, 0x65000000, P(0, 0), b, P(2, 1), 0xE100048B, 0x65000000, P(0, 0), a,
        P(2, 1));
    EQ(DOT(0, 0), 11), EQ(DOT(1, 0), 20);
}

/* ==== Lines ==== */

static void lines(void)
{
    reset();
    /* measured: 16,24 to 96,25 goes down at x 56; 16,32 to 96,34 at 36 and 76; steep ones change after the middle */
    DRAW(0x40FFFFFF, P(16, 24), P(96, 25)), EQ(DOT(55, 24), 0x7FFF), EQ(DOT(56, 24), 0), EQ(DOT(56, 25), 0x7FFF),
        EQ(DOT(96, 25), 0x7FFF), EQ(DOT(97, 25), 0);
    DRAW(0x40FFFFFF, P(96, 34), P(16, 32)), EQ(DOT(35, 32), 0x7FFF), EQ(DOT(36, 33), 0x7FFF), EQ(DOT(75, 33), 0x7FFF),
        EQ(DOT(76, 34), 0x7FFF);
    DRAW(0x40FFFFFF, P(118, 16), P(119, 96)), EQ(DOT(118, 56), 0x7FFF), EQ(DOT(119, 57), 0x7FFF), EQ(DOT(119, 96), 0x7FFF);
    DRAW(0x40FFFFFF, P(150, 96), P(155, 16)), EQ(count(150, 16, 6, 81, 0), 81);
    paint(0, 0, 300, 100, 0), DRAW(0x40FFFFFF, P(7, 7), P(7, 7)), EQ(count(0, 0, 300, 100, 0), 1), EQ(DOT(7, 7), 0x7FFF);
    DRAW(0x50FF0000, P(9, 9), 0x000000FF, P(9, 9)), EQ(DOT(9, 9), 31 << 10);
    /* measured colours: black to red over 24 pixels */
    static const uint8_t RED[25] = {0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 29, 30, 31};
    DRAW(0x50000000, P(16, 50), 0xFF, P(40, 50));
    for (int i = 0; i < 25; i++) EQ(DOT(16 + i, 50), RED[i]);
    /* a poly-line draws shared corners twice (measured) */
    reset(), paint(0, 0, 64, 64, 0x7FFF), DRAW(0x4A0000AA, P(8, 8), P(40, 8), P(40, 40), P(8, 8), 0x55555555);
    EQ(DOT(20, 8), 26 | 15 << 5 | 15 << 10), EQ(DOT(8, 8), 23 | 7 << 5 | 7 << 10), EQ(DOT(40, 8), 23 | 7 << 5 | 7 << 10),
        EQ(BIT(26), 1);
    /* the end may stand where a colour would, any word of the form 5xxx5xxx */
    paint(0, 0, 64, 64, 0), SEND(0x58FFFFFF, P(0, 0), 0xFFFFFF, P(5, 0), 0xFFFFFF), finish(), EQ(BIT(26), 0),
        DRAW(P(5, 5), 0x5ABC5DEF);
    EQ(BIT(26), 1), EQ(count(0, 0, 64, 64, 0), 11);
    /* limits */
    paint(0, 0, 1024, 512, 0), DRAW(0x40FFFFFF, P(-1, 0), P(1023, 0)), DRAW(0x40FFFFFF, P(0, -300), P(0, 300)),
        EQ(count(0, 0, 1024, 512, 0), 0);
    DRAW(0x40FFFFFF, P(0, -100), P(0, 400)), EQ(count(0, 0, 1024, 512, 0), 401);
}

/* ==== Transfers ==== */

static void transfers(void)
{
    /* fill: 16 pixel steps, wraps, nothing for 0, 400h is 0 but 3F1h is all */
    reset(), DRAW(0x02102030, P(0x1F, 510), P(1, 4)), EQ(count(16, 510, 16, 4, 6 | 4 << 5 | 2 << 10), 0),
        EQ(count(0, 0, 1024, 512, 0), 64);
    DRAW(0x02FFFFFF, P(0, 0), P(0x400, 8)), DRAW(0x02FFFFFF, P(0, 0), P(8, 0)), DRAW(0x02FFFFFF, P(0, 0), P(8, 512)),
        EQ(count(0, 0, 1024, 512, 0), 64);
    DRAW(0x02FFFFFF, P(1008, 100), P(0x3F1, 1)), EQ(count(0, 100, 1024, 1, 0x7FFF), 0);
    /* up and down, over both edges, odd number of pixels */
    reset(), SEND(0xA0000000, P(1022, 511), P(3, 3), 0x00020001, 0x00040003, 0x00060005, 0x00080007), EQ(BIT(26), 0),
        run(200), SEND(0xE1000009);
    finish(), EQ(DOT(1022, 511), 1), EQ(DOT(0, 511), 3), EQ(DOT(1022, 0), 4), EQ(DOT(0, 1), 9), EQ(DOT(1, 1), 0),
        EQ(g.mode, 0x400), EQ(BIT(26), 1);
    DOT(1, 1) = 0x1234, SEND(0xC0000000, P(1022, 511), P(3, 3)), EQ(BIT(27), 0), run(100), EQ(BIT(27), 1), EQ(BIT(26), 0),
        EQ(BIT(28), 1);
    SEND(0x02FFFFFF, P(0, 0), P(16, 1)), EQ(BIT(28), 0); /* waits until all is read */
    static const uint32_t WORDS[5] = {0x00020001, 0x00040003, 0x00060005, 0x00080007, 0x12340009};
    for (int i = 0; i < 5; i++) EQ(BIT(27), 1), EQ(psx_gpu_peek(&g, GP0), WORDS[i]), EQ(psx_gpu_read(&g, GP0), WORDS[i]);
    EQ(BIT(27), 0), EQ(psx_gpu_read(&g, GP0), 0x12340009), EQ(DOT(0, 0), 0x7FFF);
    /* a size of 0 is the largest, one above the mask starts again */
    finish(), SEND(0xC0000000, 0, 0), EQ(g.move_left, 1024 * 512), gp1(0x01000000), EQ(BIT(27), 0), EQ(BIT(26), 1);
    SEND(0xC0000000, 0, 0xFFFFFFFF), EQ((g.move_left + 1) / 2, 261377), gp1(0x01000000), SEND(0xC0000000, 0, P(1025, 513)),
        EQ(g.move_left, 1), gp1(0x01000000);
    /* GP1(01h) ends an upload: what came stays, the next word is a command */
    reset(), SEND(0xA0000000, P(0, 0), P(8, 8), 0x00020001), run(500), gp1(0x01000000), SEND(0xE1000005), EQ(g.mode, 5),
        EQ(DOT(1, 0), 2), EQ(DOT(2, 0), 0);
    /* and a command without all its words */
    SEND(0x28FFFFFF, P(0, 0)), EQ(BIT(28), 0), gp1(0x01000000), EQ(BIT(28), 1), SEND(0xE1000006), EQ(g.mode, 6);

    /* copies onto themselves, in pieces of 128 pixels */
    reset();
    for (int i = 0; i < 400; i++) DOT(i, 0) = (uint16_t)(i + 1);
    DRAW(0x80000000, P(0, 0), P(3, 0), P(300, 1));
    EQ(DOT(3, 0), 1), EQ(DOT(130, 0), 128), EQ(DOT(131, 0), 126), EQ(DOT(133, 0), 128), EQ(DOT(134, 0), 132),
        EQ(DOT(303, 0), 304);
    for (int i = 0; i < 400; i++) DOT(i, 0) = (uint16_t)(i + 1);
    DRAW(0x80000000, P(3, 0), P(0, 0), P(300, 1)), EQ(DOT(0, 0), 4), EQ(DOT(299, 0), 303), EQ(DOT(300, 0), 301);
    for (int j = 0; j < 5; j++) DOT(0, 100 + j) = (uint16_t)(j + 1);
    DRAW(0x80000000, P(0, 100), P(0, 101), P(1, 4)), EQ(DOT(0, 104), 1), EQ(DOT(0, 101), 1);
    DOT(1023, 511) = 70, DOT(0, 511) = 71, DOT(1023, 0) = 72, DOT(0, 0) = 73,
        DRAW(0x9FFFFFFF, P(1023, 511), P(0x1C, 0x3FE), P(2, 2));
    EQ(DOT(28, 510), 70), EQ(DOT(29, 510), 71), EQ(DOT(28, 511), 72), EQ(DOT(29, 511), 73);
}

/* ==== FIFO, status bits, DMA ==== */

static int word_that_ends_request(void) /* bit 25 with GP1(04h)=1 */
{
    for (int n = 1; n < 40; n++) {
        SEND(0xE1000400);
        if (!BIT(25)) return n;
    }
    return 0;
}
#define BIG P(0, 0), P(200, 0), P(0, 200)

static void fifo(void)
{
    static const uint32_t KIND[4] = {0x28000000, 0x38000000, 0x2C000000, 0x3C000000};
    static const int FALLS[4] = {5, 3, 2, 1};
    reset(), gp1(0x04000001), EQ(BIT(25), 1);
    SEND(0x20FFFFFF, BIG), run(1000), EQ(word_that_ends_request(), 10), finish(); /* documented: the 10th or 11th */
    SEND(0x02FFFFFF, 0, P(1008, 500)), run(100), EQ(word_that_ends_request(), 10), finish();
    for (int k = 0; k < 4; k++) {
        SEND(KIND[k]);
        for (int i = 1, n = k == 0 ? 5 : k == 1 ? 8 : k == 2 ? 9 : 12; i < n; i++) {
            int size = 1 + (k & 1) + (k >> 1), corner = i / size, what = i % size, place = k & 1 ? 1 : 0;
            if (!(k & 1)) corner = (i - 1) / size, what = (i - 1) % size;
            SEND(what == place ? P(corner & 1 ? 200 : 0, corner & 2 ? 200 : 0) : 0);
        }
        run(600), EQ(word_that_ends_request(), FALLS[k]), finish();
    }
    SEND(0xC0000000, 0, P(64, 1)), run(100), EQ(word_that_ends_request(), 9);
    while (BIT(27)) psx_gpu_read(&g, GP0);
    EQ(BIT(26), 1);

    /* some take no space, but the area still changes in order */
    SEND(0x02FFFFFF, 0, P(1008, 500)), run(100);
    for (int i = 0; i < 100; i++) SEND(0x00000000, 0xE7000000);
    for (int i = 0; i < 8; i++) SEND(0xE3000000 | (uint32_t)i, 0xE4000000 | 1023 | 511 << 10);
    EQ(g.queue_spaced, 0), EQ(BIT(25), 1), SEND(0xE1000400), EQ(g.setting[1], 0), finish(), EQ(g.setting[1], 7);
    reset(), SEND(0x02000000, 0, P(1008, 500), 0x60FFFFFF, P(0, 0), P(8, 1), 0xE3000004, 0x60FFFFFF, P(0, 1), P(8, 1)), finish();
    EQ(count(0, 0, 8, 1, 0x7FFF), 0), EQ(count(0, 1, 4, 1, 0), 0), EQ(count(4, 1, 4, 1, 0x7FFF), 0);

    /* a full FIFO: nothing is lost here, and the time is kept */
    reset(), SEND(0x02000000, 0, P(1008, 500));
    for (int i = 0; i < 100; i++) SEND(0x68FFFFFF, P(i, 0));
    EQ(g.overflows > 0, 1);
    int64_t all = finish();
    EQ(count(0, 0, 100, 1, 0x7FFF), 0), NEAR(all, 30 + 500 * 5 + 504000 * 7 / 100 + 100 * 87, 30), EQ(BIT(26), 1);
    SEND(0xC0000000, 0, P(64, 64)), run(100); /* while an image waits for the CPU, words can be lost */
    for (int i = 0; i < 100; i++) SEND(0x68FFFFFF, P(i, 1));
    while (BIT(27)) psx_gpu_read(&g, GP0);
    finish(), EQ(BIT(26) || g.have, 1);
}

static void request(void) /* bit 28: when it comes back (documented, from the last word on) */
{
    reset(), gp1(0x04000002);
    SEND(0x20FFFFFF), EQ(BIT(28), 0), EQ(BIT(26), 0), SEND(P(0, 0), P(200, 0)), run(5000), EQ(BIT(28), 0), EQ(BIT(25), 0);
    SEND(P(0, 200)), NEAR(until(28, 1), 35, 5), EQ(BIT(26), 0), EQ(BIT(25), 1), finish();
    SEND(0x30FFFFFF, P(0, 0), 0, P(200, 0), 0, P(0, 200)), NEAR(until(28, 1), 165, 10), finish();
    SEND(0x24FFFFFF, P(0, 0), 0, P(200, 0), 0, P(0, 200), 0), NEAR(until(28, 1), 130, 10), finish();
    SEND(0x34FFFFFF, P(0, 0), 0, 0, P(200, 0), 0, 0, P(0, 200), 0), NEAR(until(28, 1), 265, 10), finish();
    /* a quad: when its first triangle is drawn, which takes as long as a single one */
    SEND(0x20FFFFFF, BIG);
    int64_t one = finish();
    SEND(0x28FFFFFF, BIG, P(200, 200)), EQ(until(28, 1), one), EQ(BIT(26), 0), EQ(finish() > one / 2, 1);
    SEND(0x28FFFFFF, BIG), run(one * 2), EQ(BIT(28), 0), EQ(BIT(26), 0), EQ(DOT(1, 1), 0x7FFF), SEND(P(200, 200)),
        EQ(BIT(28), 1), EQ(BIT(26), 0), finish();
    /* lines */
    SEND(0x40FFFFFF, P(0, 0), P(200, 0)), NEAR(until(28, 1), 15, 5), finish(), SEND(0x50FFFFFF, P(0, 0), 0, P(200, 0)),
        NEAR(until(28, 1), 80, 5), finish();
    SEND(0x50FFFFFF, P(0, 0), 0, P(0, 0)), NEAR(until(28, 1), 120, 5), finish();
    SEND(0x48FFFFFF, P(0, 0), P(200, 0), P(200, 100), P(0, 100)), run(3000), EQ(BIT(28), 0), EQ(BIT(26), 0), SEND(0x55555555),
        EQ(BIT(28), 1), EQ(BIT(26), 1);
    SEND(0x48FFFFFF, P(0, 0), P(200, 0), P(200, 100), P(0, 100), 0x55555555), EQ(BIT(28), 0), run(300), EQ(BIT(28), 0);
    until(28, 1), EQ(BIT(26), 0), EQ(finish() > 100, 1);
    /* the others: soon, or at once; a header that is not complete does not hold it */
    SEND(0x60FFFFFF, P(0, 0), P(200, 200)), NEAR(until(28, 1), 10, 3), EQ(BIT(26), 0), finish(),
        SEND(0x02FFFFFF, 0, P(200, 200)), NEAR(until(28, 1), 10, 3), finish();
    SEND(0x80FFFFFF, 0, P(0, 100), P(200, 100)), EQ(BIT(28), 1), EQ(BIT(26), 0), finish(), SEND(0x60FFFFFF), EQ(BIT(28), 1),
        EQ(BIT(26), 0), SEND(0, 0), finish();
    /* the command word is enough also behind another command */
    SEND(0x02FFFFFF, 0, P(1008, 500)), run(100), EQ(BIT(28), 1), SEND(0x20FFFFFF), EQ(BIT(28), 0), SEND(BIG), EQ(BIT(28), 0),
        run(20000), EQ(BIT(28), 0), finish();
    /* an upload waiting for data */
    SEND(0xA0000000, 0, P(64, 64)), run(1000), EQ(BIT(26), 0), EQ(BIT(28), 1), EQ(BIT(25), 1), gp1(0x01000000);
}

static void dma(void)
{
    reset();
    for (uint32_t d = 0; d < 4; d++) gp1(0x04000000 | d), EQ(psx_gpu_dma_ready(&g, 1), d == 1 || d == 2 ? 16 : 0),
        EQ(psx_gpu_dma_ready(&g, 0), 0);
    /* a list behind a drawing triangle: one node of 4 words gets in, then it waits */
    gp1(0x04000002), SEND(0x20FFFFFF, BIG), EQ(psx_gpu_dma_ready(&g, 1), 0), run(100), EQ(psx_gpu_dma_ready(&g, 1), 16);
    psx_gpu_dma_write(&g, 0xE1000400), EQ(psx_gpu_dma_ready(&g, 1) > 0, 1); /* one word leaves room for the next node */
    psx_gpu_dma_write(&g, 0x68FFFFFF), psx_gpu_dma_write(&g, P(300, 300)), EQ(psx_gpu_dma_ready(&g, 1), 0), finish(),
        EQ(DOT(300, 300), 0x7FFF);
    gp1(0x04000001), SEND(0x20FFFFFF, BIG), run(100);
    for (int i = 0; i < 9; i++) psx_gpu_dma_write(&g, 0xE1000400);
    EQ(psx_gpu_dma_ready(&g, 1), 8), psx_gpu_dma_write(&g, 0xE1000400), EQ(psx_gpu_dma_ready(&g, 1), 0), finish();
    /* images in blocks of 16 words, against the measured time: 0.87 and 1.09 cycles a pixel */
    for (int down = 0; down < 2; down++) {
        int blocks = 0;
        SEND(down ? 0xC0000000 : 0xA0000000, 0, P(256, 64)), gp1(down ? 0x04000003 : 0x04000002);
        int64_t from = seen.now;
        while (blocks < 512 && seen.now - from < 100000) {
            if (psx_gpu_dma_ready(&g, !down) < 16) {
                run(1);
                continue;
            }
            for (int i = 0; i < 16; i++) {
                uint32_t w = (uint32_t)(blocks * 16 + i) * 0x00010001;
                if (down) checks++, faults += psx_gpu_dma_read(&g) != w;
                else psx_gpu_dma_write(&g, w);
            }
            blocks++;
        }
        finish(), EQ(blocks, 512), EQ(g.overflows, 0);
        NEAR(seen.now - from, down ? 40 + 64 * 2 + 16384 * 109 / 100 : 80 + 64 + 16384 * 87 / 100, 100);
    }
}

/* ==== Time of the commands: the documentation's table, v2 chip ==== */

static int64_t took(void) { return finish(); }

static void command_times(void)
{
    reset();
    /* a right triangle of 100 rows covers 5050 pixels */
    const uint32_t a = P(0, 0), b = P(101, 0), c = P(0, 100);
    SEND(0x20FFFFFF, a, b, c), NEAR(took(), 50 + 200 + 5100 * .52, 60);
    SEND(0x22FFFFFF, a, b, c), NEAR(took(), 50 + 500 + 5100 * .78, 60);
    SEND(0x30FFFFFF, a, 0, b, 0, c), NEAR(took(), 200 + 200 + 5100 * 1.01, 60);
    SEND(0x32FFFFFF, a, 0, b, 0, c), NEAR(took(), 200 + 300 + 5100 * 1.04, 60);
    SEND(0x60FFFFFF, a, P(100, 100)), NEAR(took(), 50 + 200 + 5300, 5), SEND(0x62FFFFFF, a, P(100, 100)),
        NEAR(took(), 50 + 800 + 7800, 5);
    SEND(0x28FFFFFF, a, P(100, 0), c, P(100, 100)), NEAR(took(), 50 + 500 + 5300, 30);
    SEND(0x38FFFFFF, a, 0, P(100, 0), 0, c, 0, P(100, 100)), NEAR(took(), 335 + 300 + 10200, 30);
    SEND(0xE6000002, 0x60FFFFFF, a, P(100, 100)), NEAR(took(), 50 + 800 + 7800, 5),
        SEND(0xE6000001, 0x60FFFFFF, a, P(100, 100)), NEAR(took(), 50 + 200 + 5300, 5);
    SEND(0xE6000000);
    /* textures of 1 to 1: nothing in the cache, then everything (64 x 64 texels of 4 bits fit) */
    static const int WIDE[3] = {64, 64, 32}, HIGH[3] = {64, 32, 32};
    static const int FRESH[3] = {121, 188, 303}, SETUP[3] = {50, 300, 50};
    for (int depth = 0; depth < 3; depth++) {
        int w = WIDE[depth], h = HIGH[depth];
        SEND(0xE1000408 | (uint32_t)depth << 7, 0x01000000);
        SEND(0x65FFFFFF, a, 0, P(w, h)), NEAR(took(), SETUP[depth] + h * 2 + w * h * FRESH[depth] / 100, 20 + w * h / 10);
        SEND(0x65FFFFFF, a, 0, P(w, h)), NEAR(took(), 50 + h * 2 + w * h * 53 / 100, 5);
        SEND(0x65FFFFFF, a, 0, P(w * 2, h)), took(), SEND(0x65FFFFFF, a, 0, P(w * 2, h)); /* twice as wide: pushes itself out */
        NEAR(took(), 50 + h * 2 + w * 2 * h * FRESH[depth] / 100, 20 + w * h / 5);
        /* any transfer empties the texture cache, not the palette's */
        SEND(0x65FFFFFF, a, 0, P(w, h)), took(), SEND(0x80000000, P(0, 400), P(0, 401), P(1, 1)), finish();
        SEND(0x65FFFFFF, a, 0, P(w, h)), NEAR(took(), 50 + h * 2 + w * h * FRESH[depth] / 100, 20 + w * h / 10);
    }
    SEND(0x01000000, 0x3CFFFFFF, a, 0, 0xFFFFFF, P(16, 0), 0x00080010, 0xFFFFFF, P(0, 16), 0x1000, 0xFFFFFF, P(16, 16),
        0x1010), NEAR(took(), 750, 60);
    /* lines */
    SEND(0x40FFFFFF, P(0, 0), P(199, 0)), NEAR(took(), 60 + 204, 3), SEND(0x40FFFFFF, P(0, 0), P(200, 100)),
        NEAR(took(), 60 + 201 * 3.09, 10);
    SEND(0x42FFFFFF, P(0, 0), P(200, 100)), NEAR(took(), 60 + 201 * 4.35, 10), SEND(0x40FFFFFF, P(0, 0), P(0, 199)),
        NEAR(took(), 60 + 200 * 4.86, 10);
    SEND(0x40FFFFFF, P(0, 0), P(63, 63)), NEAR(took(), 345, 30);
    SEND(0x48FFFFFF, P(0, 0), P(24, 0), P(48, 0), P(72, 0), P(96, 0), P(120, 0), P(144, 0), P(168, 0), P(192, 0), 0x55555555),
        NEAR(took(), 390, 40);
    SEND(0x58FFFFFF, P(0, 0), 0, P(24, 0), 0, P(48, 0), 0, P(72, 0), 0, P(96, 0), 0, P(120, 0), 0, P(144, 0));
    SEND(0, P(168, 0), 0, P(192, 0), 0x55555555), NEAR(took(), 760, 60);
    /* fill, copy */
    SEND(0x02FFFFFF, 0, P(320, 240)), NEAR(took(), 30 + 240 * 5 + 76800 * .07, 5), SEND(0x80FFFFFF, 0, P(512, 0), P(128, 64)),
        NEAR(took(), 80 + 64 * 24 + 8192 * 1.11, 5);
    SEND(0x80FFFFFF, 0, P(512, 0), P(129, 64)), NEAR(took(), 80 + 128 * 24 + 129 * 64 * 1.11, 5);
    /* outside: the setup and about a cycle a row; nothing: the setup, but not less than the least time */
    SEND(0xE4000000 | 99 | 99 << 10, 0x60FFFFFF, P(200, 0), P(16, 200)), NEAR(took(), 250, 5), SEND(0x60FFFFFF, a, P(0, 200)),
        NEAR(took(), 250, 5);
    SEND(0x60FFFFFF, a, P(9, 0)), NEAR(took(), 87, 3), SEND(0x68FFFFFF, a), NEAR(took(), 87, 3);
    /* the switch */
    SEND(0xE4000000 | 1023 | 511 << 10), psx_gpu_speed(&g, 2), SEND(0x60FFFFFF, a, P(100, 100)), NEAR(took(), 5550 / 4, 3),
        psx_gpu_speed(&g, 16);
    SEND(0x60FFFFFF, a, P(100, 100)), NEAR(took(), 0, 1);
    /* GP1(01h) ends a command's time */
    psx_gpu_speed(&g, 0), SEND(0x60FFFFFF, a, P(100, 100)), EQ(BIT(26), 0), gp1(0x01000000), EQ(BIT(26), 1);
}

/* ==== The beam ==== */

static int64_t next_vblank(void)
{
    int64_t from = seen.now;
    int n = seen.vblanks;
    while (seen.vblanks == n && seen.now - from < 4000000) run(psx_gpu_next(&g));
    return seen.now - from;
}
static int lines_to_vblank(void) /* counted in horizontal blanks; -1: none for a long time */
{
    int n = seen.hblanks;
    return next_vblank() >= 4000000 ? -1 : seen.hblanks - n;
}
static void to_line(int line) { while (g.scanline != line) run(psx_gpu_next(&g)); }

static void beam_times(void)
{
    /* 1000 fields; cycles by hand from 53.693175 and 53.203425 MHz: lines * clocks * 33868800 / clock */
    static const struct { uint32_t mode; double lines, clocks, clock; } KIND[] = {
        {0, 263, 3412.5, 53693175}, {8, 314, 3405, 53203425}, {0x20, 262.5, 3412.5, 53693175}, {0x24, 262.5, 3412.5, 53693175},
        {0x2C, 312.5, 3405, 53203425}, {4, 263, 3412.5, 53693175}, {0x41, 263, 3412.5, 53693175}};
    for (int k = 0; k < 7; k++) {
        power(), gp1(0x08000000 | KIND[k].mode), next_vblank(), next_vblank();
        int64_t from = seen.now, hblanks = seen.hblanks, fields = seen.fields;
        for (int i = 0; i < 1000; i++) next_vblank();
        NEAR(seen.now - from, 1000 * KIND[k].lines * KIND[k].clocks * 33868800 / KIND[k].clock, 1),
            EQ(seen.hblanks - hblanks, 1000 * KIND[k].lines);
        EQ(seen.fields - fields, 1000), EQ(seen.last_field, seen.last_vblank);
    }
    /* dots a line (measured with timer 0), and the horizontal blank */
    static const uint32_t MODE[5] = {0, 1, 0x40, 2, 3};
    static const int DOTS[2][5] = {{341, 426, 487, 682, 853}, {340, 426, 486, 681, 851}};
    for (uint32_t p = 0; p < 2; p++) for (int w = 0; w < 5; w++) {
        power(), gp1(0x08000000 | p << 3 | MODE[w]), psx_gpu_want_dots(&g, 1), run(20000);
        for (int i = 0; i < 20; i++) run(2200), EQ(seen.line_dots, DOTS[p][w]);
        psx_gpu_want_dots(&g, 0), seen.dots = 0, run(3000), EQ(seen.dots, 0);
    }
    power(), run(9000);
    while (!seen.hblank) run(1);
    int64_t start = seen.last_hblank;
    while (seen.hblank) run(1);
    NEAR(seen.now - start, 2152.5 - 2560 * 33868800. / 53693175, 2);
    /* no width or an end past the line: no blank; a start past the line: an endless one; the vertical one goes on */
    static const uint32_t RANGE[3] = {0x300 | 0x300 << 12, 0x260 | 0xE00 << 12, 0xE00 | 0xC60 << 12};
    for (int i = 0; i < 3; i++) {
        power(), gp1(0x06000000 | RANGE[i]), run(600000);
        int n = seen.hblanks;
        run(600000), EQ(seen.hblanks, n), EQ(seen.hblank, i == 2 && n), EQ(seen.vblanks, 2), EQ(g.in_hblank, i == 2);
    }
}

static void vertical_range(void)
{
#define RANGE_Y(y1, y2) gp1(0x07000000 | (uint32_t)(y1) | (uint32_t)(y2) << 10)
    power(), next_vblank(), EQ(lines_to_vblank(), 263);
    to_line(100), RANGE_Y(16, 50), EQ(lines_to_vblank(), 263 - 100 + 50);         /* the end moved above the beam: next frame */
    RANGE_Y(16, 256), next_vblank(), to_line(100), RANGE_Y(16, 200), EQ(lines_to_vblank(), 100);
    RANGE_Y(16, 230), EQ(lines_to_vblank(), 263 + 30);                            /* in the blank: not again in this frame */
    next_vblank(), to_line(10), RANGE_Y(5, 230), EQ(lines_to_vblank() > 263, 1);  /* the blank lasts the whole frame */
    RANGE_Y(16, 0x106), next_vblank(), EQ(lines_to_vblank(), 263), RANGE_Y(16, 0x107), EQ(lines_to_vblank(), -1);
    RANGE_Y(20, 20), EQ(lines_to_vblank(), -1), RANGE_Y(0x10, 0x300), EQ(lines_to_vblank(), -1);
    int fields = seen.fields;
    run(263 * 21525), NEAR(seen.fields - fields, 10, 1);                          /* the host still gets its fields */
    RANGE_Y(16, 0x106), gp1(0x08000024), next_vblank(), EQ(lines_to_vblank(), -1), RANGE_Y(16, 0x105), next_vblank(),
        next_vblank();
    int two = lines_to_vblank();
    EQ(two + lines_to_vblank(), 525);
    /* PAL, moved in the blank and back 4 lines later: no blank more */
    power(), gp1(0x08000008), RANGE_Y(27, 267), next_vblank(), next_vblank(), to_line(278), RANGE_Y(43, 283), to_line(282),
        RANGE_Y(27, 267), EQ(lines_to_vblank(), 314 - 282 + 267);
    /* reset: bit 31 starts to change 18 lines after it */
    power(), run(150000), gp1(0x00000000);
    int n = seen.hblanks;
    while (!BIT(31)) run(1);
    NEAR(seen.hblanks - n, 18, 1);
}

static void bit_31(void)
{
    /* 240 lines: the row shown; an odd start turns it round; outside the picture the start's lowest bit */
    for (uint32_t y = 0; y < 2; y++) for (uint32_t mode = 0; mode < 0x40; mode += 0x20) {
        power(), gp1(0x05000000 | y << 10), gp1(0x08000000 | mode), next_vblank(), EQ(BIT(31), y);
        for (int line = 16; line < 256; line += 1 + (int)dice(20)) to_line(line), EQ(BIT(31), (y + (uint32_t)line - 16) & 1);
        to_line(258), EQ(BIT(31), y);
    }
    /* 480 lines, measured: lines from the vertical blank on until bits 31 and 13 change, in both fields */
    static const struct { uint32_t mode; int y1, y2, length, rise31, fall13, rise13;
        } KIND[2] = {{0x24, 16, 256, 263, 23, 6, 5}, {0x2C, 39, 293, 313, 59, 19, 18}};
    for (int k = 0; k < 2; k++) {
        power(), gp1(0x08000000 | KIND[k].mode), RANGE_Y(KIND[k].y1, KIND[k].y2), next_vblank(), next_vblank(), next_vblank();
        if (!BIT(13)) next_vblank();
        for (int f = 0; f < 6; f++) {
            int odd = f & 1, from = g.scanline, bad = 0, n = 0, blanks = seen.vblanks;
            for (; seen.vblanks == blanks; n++) {
                bad += BIT(31) != (!odd && n >= KIND[k].rise31),
                    bad += BIT(13) != (odd ? n >= KIND[k].rise13 : n < KIND[k].fall13);
                int line = g.scanline;
                while (g.scanline == line) run(psx_gpu_next(&g));
            }
            EQ(from, KIND[k].y2), EQ(n, KIND[k].length - odd), EQ(bad, 0);
        }
    }
}

static void interlace_switch(void)
{
    /* The type of the frame in which it was switched off is kept; the frame of the switch on gets it. */
    power(), to_line(50), EQ(BIT(13), 1), gp1(0x08000024), to_line(100), EQ(BIT(31), 0), to_line(5), to_line(100),
        EQ(BIT(31), 1), EQ(BIT(13), 0);
    gp1(0x08000000), EQ(BIT(13), 0), EQ(lines_to_vblank(), 156), EQ(lines_to_vblank(), 263), to_line(70), gp1(0x08000024),
        to_line(100), EQ(BIT(31), 1);
    to_line(5), to_line(100), EQ(BIT(31), 0), EQ(BIT(13), 1);
    /* Too late in the frame: the line counter runs on to 1023 (documented example, PAL) */
    for (int kept = 0; kept < 2; kept++) {
        power(), gp1(0x0800002C), RANGE_Y(39, 293), to_line(5), to_line(100);
        if (BIT(13) != (unsigned)kept) to_line(5), to_line(100);
        EQ(BIT(13), kept), to_line(309), gp1(0x08000008), to_line(312);
        gp1(0x0800002C), EQ(g.stretch, kept || g.beam * 2 < (int64_t)6810 * 451584 ? 1024 : 314);
        int n = seen.hblanks;
        next_vblank(), NEAR(seen.hblanks - n, 1024 - 312 + 293, 1);
    }
    /* still later the frame ends as it would have */
    power(), gp1(0x08000008), RANGE_Y(39, 293), next_vblank(), to_line(313), run(100), gp1(0x0800002C),
        EQ(lines_to_vblank(), 1 + 293);
    power(), next_vblank(), to_line(262), run(100), gp1(0x08000024), EQ(lines_to_vblank(), 1 + 256), power();
    /* 480 lines without drawing to the display: the rows of bit 31 are left out, in half the time */
    reset(), gp1(0x08000024);
    for (int f = 0; f < 2; f++) for (int y = 0; y < 2; y++) {
        to_line(3), gp1(0x05000000 | (uint32_t)y << 10), paint(0, 0, 64, 64, 0), to_line(30);
        unsigned skip = BIT(31);
        SEND(0xE1000000, 0x60FFFFFF, P(0, 0), P(8, 8), 0x20FFFFFF, P(8, 0), P(16, 0), P(8, 8), 0x02FFFFFF, P(16, 0), P(16, 8),
            0x40FFFFFF, P(40, 0), P(40, 7));
        finish();
        for (int row = 0; row < 8; row++) for (int x = 0; x <= 40; x += 8) if (x != 32) EQ(DOT(x, row) != 0,
            (row & 1) != (int)skip);
        SEND(0xE1000400, 0x60FFFFFF, P(0, 0), P(8, 8)), finish(), EQ(count(0, 0, 8, 8, 0x7FFF), 0);
        SEND(0x60FFFFFF, P(0, 0), P(200, 100));
        int64_t all = finish();
        SEND(0xE1000000, 0x60FFFFFF, P(0, 0), P(200, 100)), NEAR(finish(), all / 2, 100);
    }
    gp1(0x08000020), paint(0, 0, 16, 16, 0), DRAW(0x60FFFFFF, P(0, 0), P(8, 8)), EQ(count(0, 0, 8, 8, 0x7FFF), 0);
        /* only with 480 lines */
}

static void picture(void)
{
    PsxGpuPicture p;
    power(), psx_gpu_scanout(&g, &p);
    EQ(p.x | p.y | p.deep | p.interlaced | p.tall | p.field | p.pal, 0), EQ(p.width, 256), EQ(p.height, 240),
        EQ(p.blanked, 1), EQ(p.clocks, 10);
    static const struct { uint32_t mode; int range, width; } KIND[] = {{1, 2560, 320}, {0x40, 2555, 364}, {0x40, 2556, 368},
        {2, 2560, 512}, {3, 2560, 640},
                                                                      {0x43, 2688, 384}, {1, 0, 0}, {1, 8, 0}, {1, 16, 4}};
    for (int i = 0; i < 9; i++) {
        gp1(0x08000000 | KIND[i].mode), gp1(0x06000000 | 0x260 | (uint32_t)(0x260 + KIND[i].range) << 12),
            psx_gpu_scanout(&g, &p);
        EQ(p.width, KIND[i].width), EQ(p.x1, 0x260), EQ(p.dot1, 0x260 / p.clocks);
    }
    gp1(0x0800003D), gp1(0x05000000 | 320 | 255 << 10), gp1(0x03000000), RANGE_Y(35, 291), psx_gpu_scanout(&g, &p);
    EQ(p.x, 320), EQ(p.y, 255), EQ(p.height, 512), EQ(p.tall, 1), EQ(p.interlaced, 1), EQ(p.pal, 1), EQ(p.deep, 1),
        EQ(p.blanked, 0), EQ(p.y2, 291);
    /* a flip in the middle of a field is seen at once */
    to_line(5), to_line(100), EQ(p.field != g.short_frame, g.short_frame), gp1(0x05000000), psx_gpu_scanout(&g, &p),
        EQ(p.y, 0), EQ(p.field, g.short_frame);
}

/* ==== The same history with the time cut differently gives the same result ==== */

static uint32_t any_word(void)
{
    static const uint8_t OP[] = {0, 1, 2, 3, 0x1F, 0x20, 0x26, 0x28, 0x2C, 0x30, 0x36, 0x38, 0x3E, 0x40, 0x4A, 0x50, 0x5A,
        0x60, 0x66, 0x6D, 0x74, 0x7F, 0x80, 0xA0, 0xC0, 0xE1, 0xE2, 0xE5, 0xE6, 0xE4};
    switch (dice(6)) {
    case 0: return dice(0x10000) << 16 | dice(0x10000);
    case 1: return 0x55555555;
    case 2: case 3: return P(dice(300), dice(200));
    }
    return (uint32_t)OP[dice(sizeof OP)] << 24 | dice(0x1000000);
}

static void cutting(void)
{
    memset(&g, 0, sizeof g), memset(&twin, 0, sizeof twin);
    power(), memset(&other, 0, sizeof other), connect(&twin, &other), psx_gpu_reset(&twin);
    psx_gpu_want_dots(&g, 1), psx_gpu_want_dots(&twin, 1);
    for (int i = 0; i < 120000 && faults < 20; i++) {
        uint32_t what = dice(100), v = any_word();
        if (what < 60) psx_gpu_write(&g, GP0, v), psx_gpu_write(&twin, GP0, v);
        else if (what < 66) {
            static const uint8_t OP[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 8, 8, 9, 0x10, 4, 5};
            uint32_t op = OP[dice(sizeof OP)];
            if (op == 0 && dice(4)) op = 1;
            v = op << 24 | (op == 7 ? dice(60) | (200 + dice(120)) << 10 :
                            op == 6 ? (500 + dice(300)) | (2800 + dice(700)) << 12 : dice(0x1000000));
            gp1(v), psx_gpu_write(&twin, GP1, v);
        } else if (what < 80) {
            EQ(psx_gpu_read(&g, GP0), psx_gpu_read(&twin, GP0)), EQ(psx_gpu_read(&g, GP1), psx_gpu_read(&twin, GP1));
            EQ(psx_gpu_dma_ready(&g, 1), psx_gpu_dma_ready(&twin, 1)), EQ(psx_gpu_next(&g), psx_gpu_next(&twin));
        } else {
            int64_t n = dice(what < 97 ? 300 : 60000), left = n;
            run(n);
            while (left > 0) {
                int64_t step = 1 + dice(dice(4) ? 50 : 5000);
                if (step > left) step = left;
                left -= step, run_one(&twin, &other, step);
            }
            EQ(seen.mark, other.mark), EQ(seen.dots, other.dots), EQ(g.busy, twin.busy);
        }
        EQ(g.queue_spaced <= g.queue_count && g.queue_count <= PSX_GPU_QUEUE && g.busy >= 0 && g.have <= 12, 1);
    }
    twin.user = g.user;
    EQ(memcmp(&g, &twin, sizeof g), 0), EQ(seen.fields > 100, 1);
    /* From event to event, and nothing happens before the time psx_gpu_next tells; then all of it in one call. */
    memcpy(&twin, &g, sizeof g), twin.user = &other;
    int64_t all = 0;
    for (int i = 0; i < 20000; i++) {
        int64_t step = psx_gpu_next(&g);
        uint64_t mark = seen.mark;
        psx_gpu_run(&g, step - 1), checks++, faults += seen.mark != mark, psx_gpu_run(&g, 1), all += step;
    }
    psx_gpu_run(&twin, all), twin.user = g.user, EQ(memcmp(&g, &twin, sizeof g), 0);
}

int main(void)
{
    registers();
    coverage();
    polygon_limits();
    interpolation();
    colours();
    mask_bits();
    textures();
    rectangles();
    lines();
    transfers();
    fifo();
    request();
    dma();
    command_times();
    beam_times();
    vertical_range();
    bit_31();
    interlace_switch();
    picture();
    cutting();
    printf("gpu: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
