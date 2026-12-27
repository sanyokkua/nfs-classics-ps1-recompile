/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The GTE against values worked out by hand from the hardware documentation (the sums are in the comments). */
#include "../cpu/gte.h"
#include <stdio.h>
#include <string.h>

static int checks, faults;
static PsxGte g;

static void equal(int line, const char *what, uint32_t got, uint32_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %08X, expected %08X\n", line, what, got, want);
}
#define EQ(what, want) equal(__LINE__, #what, (uint32_t)(what), (uint32_t)(want))
#define D(reg) psx_gte_read_data(&g, reg)
#define C(reg) psx_gte_read_ctrl(&g, reg)
#define SETD(reg, v) psx_gte_write_data(&g, reg, (uint32_t)(v))
#define SETC(reg, v) psx_gte_write_ctrl(&g, reg, (uint32_t)(v))
#define RUN(op) psx_gte_command(&g, op)
#define EQ3(first, a, b, c) (EQ(D(first), a), EQ(D((first) + 1), b), EQ(D((first) + 2), c))
#define FLAG C(31)
#define SF (1u << 19)
#define LM (1u << 10)
#define MX(n) ((uint32_t)(n) << 17)
#define V(n) ((uint32_t)(n) << 15)
#define CV(n) ((uint32_t)(n) << 13)
enum { RT = 0, TR = 5, LLM = 8, BK = 13, LCM = 16, FC = 21 };

static void reset(void) { memset(&g, 0, sizeof g); }
static uint32_t pair(int lo, int hi) { return ((uint32_t)lo & 0xFFFF) | (uint32_t)hi << 16; }
static void matrix(int base, int a, int b, int c, int d, int e, int f, int h, int i, int j)
{
    SETC(base, pair(a, b));
    SETC(base + 1, pair(c, d));
    SETC(base + 2, pair(e, f));
    SETC(base + 3, pair(h, i));
    SETC(base + 4, j);
}
static void identity(int base) { matrix(base, 0x1000, 0, 0, 0, 0x1000, 0, 0, 0, 0x1000); }
static void vertex(int n, int x, int y, int z) { SETD(2 * n, pair(x, y)), SETD(2 * n + 1, z); }
static void set3c(int base, int a, int b, int c) { SETC(base, a), SETC(base + 1, b), SETC(base + 2, c); }
static void set_ir(int a, int b, int c) { SETD(9, a), SETD(10, b), SETD(11, c); }

static void registers(void)
{
    reset();
    static const int signed16[] = {1, 3, 5, 8, 9, 10, 11}, unsigned16[] = {7, 16, 17, 18, 19};
    static const int whole[] = {0, 2, 4, 6, 12, 13, 14, 20, 21, 22, 23, 24, 25, 26, 27, 30};
    for (int i = 0; i < 7; i++) SETD(signed16[i], 0x12008900), EQ(D(signed16[i]), 0xFFFF8900);
    for (int i = 0; i < 5; i++) SETD(unsigned16[i], 0x12348900), EQ(D(unsigned16[i]), 0x8900);
    for (int i = 0; i < 16; i++) SETD(whole[i], 0x89ABCDEF), EQ(D(whole[i]), 0x89ABCDEF);
    for (int r = 0; r < 31; r++) {
        int half = r == 4 || r == 12 || r == 20 || r == 26 || r == 27 || r == 29 || r == 30; /* 26 is H */
        SETC(r, 0x1234ABCD);
        EQ(C(r), half ? 0xFFFFABCD : 0x1234ABCD);
    }

    SETC(31, 0xFFFFFFFF), EQ(FLAG, 0xFFFFF000);
    SETC(31, 0x80000FFF), EQ(FLAG, 0); /* the error bit cannot be written */
    SETC(31, 0x00781000), EQ(FLAG, 0x00781000); /* bits 22-19 and 12 are no errors */
    SETC(31, 0x00800000), EQ(FLAG, 0x80800000);
    SETC(31, 0x00002000), EQ(FLAG, 0x80002000);

    /* Only SXYP moves the FIFO, and it reads as SXY2. */
    SETD(12, 1), SETD(13, 2), SETD(14, 3);
    EQ3(12, 1, 2, 3), EQ(D(15), 3);
    SETD(15, 4);
    EQ3(12, 2, 3, 4), EQ(D(15), 4);

    SETD(28, 0xFFFF8000 | 3 << 10 | 2 << 5 | 1);
    EQ3(9, 0x80, 0x100, 0x180), EQ(D(28), 0x0C41), EQ(D(29), 0x0C41);
    set_ir(-1, 0x7F, 0x1000);
    EQ(D(29), 0x1F << 10);
    SETD(29, 0), EQ(D(11), 0x1000); /* ORGB is read-only */

    static const uint32_t leading[][2] = {{0, 32}, {1, 31}, {0x7FFFFFFF, 1}, {0x80000000, 1}, {0xC0000000, 2},
                                          {0xFFFFFFFF, 32}, {0x00010000, 15}};
    for (int i = 0; i < 7; i++) SETD(30, leading[i][0]), EQ(D(31), leading[i][1]);
    SETD(31, 5), EQ(D(31), 15); /* LZCR is read-only */
}

/* H / SZ, seen through MAC0 = quotient * DQA + DQB. */
static uint32_t quotient(int h, int sz)
{
    reset();
    SETC(26, h), SETC(TR + 2, sz), SETC(27, 1);
    RUN(SF | 0x01);
    return D(24);
}

static void division(void)
{
    /* 1/1: d=8000h, u=200h, d=10000h, d=20000h; 8000h * 20000h >> 16 = 10000h */
    EQ(quotient(1, 1), 0x10000), EQ(FLAG, 0);
    EQ(quotient(0, 1), 0), EQ(FLAG, 0);
    EQ(quotient(2, 1), 0x1FFFF), EQ(FLAG, 0x80020000); /* H >= 2 SZ overflows */
    EQ(quotient(0, 0), 0x1FFFF), EQ(FLAG, 0x80020000);
    /* 200/1000: d=64000, u=262, d=65572, d=67109; (12800 * 67109 + 8000h) >> 16 = 13107 */
    EQ(quotient(200, 1000), 13107), EQ(FLAG, 0);
    /* FFFFh/FFFFh: last table entry, u=101h, d=65281, d=65536: one less than the true 10000h */
    EQ(quotient(0xFFFF, 0xFFFF), 0xFFFF), EQ(FLAG, 0x00400000);
    /* 20000h limited to 1FFFFh without the overflow flag */
    EQ(quotient(0xFE3F, 0x7F20), 0x1FFFF), EQ(FLAG, 0);
    EQ(quotient(0xF015, 0x780B), 0x1FFFF), EQ(FLAG, 0);
}

static struct { uint32_t sxy; float x, y, z; } seen[4];
static int seen_count;
static void see(uint32_t sxy, float x, float y, float z)
{
    if (seen_count < 4) {
        seen[seen_count].sxy = sxy, seen[seen_count].x = x;
        seen[seen_count].y = y, seen[seen_count].z = z;
    }
    seen_count++;
}

static void camera(void) /* 320x240, H 200, 1000 units away */
{
    reset();
    identity(RT);
    SETC(TR + 2, 1000), SETC(24, 160 << 16), SETC(25, 120 << 16), SETC(26, 200), SETC(28, 0x800000);
    vertex(0, 100, -50, 0);
    vertex(2, -100, 50, 1000);
}

static void projection(void)
{
    /* x: 100 * 13107 + 160.0 = 11796460 = 179.9997; y: -50 * 13107 + 120.0 = 7208970 = 110.0002 */
    camera();
    SETD(19, 7);
    EQ(RUN(0x0180001), 15);
    EQ(D(14), pair(179, 110)), EQ3(25, 100, -50, 1000), EQ3(9, 100, -50, 1000);
    EQ(D(18), 7), EQ(D(19), 1000), EQ(D(24), 0x800000), EQ(D(8), 0x800), EQ(FLAG, 0);

    /* V2: 200/2000 is 6554; x: 160.0 - 655400 = 149.9994, y: 120.0 + 327700 = 125.0003 */
    camera();
    EQ(RUN(0x0280030), 23);
    EQ3(12, pair(179, 110), pair(160, 120), pair(149, 125));
    EQ(D(16), 0), EQ3(17, 1000, 1000, 2000), EQ(D(8), 0x800), EQ(FLAG, 0);

    /* Command 00h is RTPS too. */
    camera();
    EQ(RUN(SF), 16), EQ(D(14), pair(179, 110));

    /* SXY limits: 7FFFh and -8000h pixels */
    camera();
    vertex(0, 0, 0, 0), SETC(24, 0x7FFF0000), SETC(25, 0x80000000);
    RUN(SF | 0x01);
    EQ(D(14), pair(0x3FF, -0x400)), EQ(FLAG, 0x80006000);

    /* MAC0 leaves 32 bits (10000h + 7FFFFFFFh), SX follows the full sum, not the wrapped one */
    camera();
    vertex(0, 1, 0, 0), SETC(TR + 2, 1), SETC(26, 1), SETC(24, 0x7FFFFFFF);
    RUN(SF | 0x01);
    EQ(D(14), pair(0x3FF, 120)), EQ(FLAG, 0x80014000);

    /* IR0 limits; its flag is no error */
    camera();
    SETC(28, 0x7FFFFFFF), RUN(SF | 0x01), EQ(D(8), 0x1000), EQ(FLAG, 0x1000);
    SETC(28, -1), RUN(SF | 0x01), EQ(D(8), 0), EQ(D(24), -1), EQ(FLAG, 0x1000);

    /* sf=0: MAC3 = 1000000h limits IR3, but the flag looks at MAC3 >> 12 = 1000h */
    reset(), identity(RT), vertex(0, 0, 0, 0x1000);
    RUN(0x01);
    EQ(D(27), 0x1000000), EQ(D(11), 0x7FFF), EQ(D(19), 0x1000), EQ(FLAG, 0);
    /* lm=1: IR3 = 0 for -1 without its flag; SZ and the division have theirs */
    vertex(0, 0, 0, -1);
    RUN(SF | LM | 0x01);
    EQ(D(27), -1), EQ(D(11), 0), EQ(D(19), 0), EQ(FLAG, 0x80060000);
}

static int near(float a, float b) { return a - b < 1e-5f && b - a < 1e-5f; }

static void features(void)
{
    /* 3/4 of 100 / 5 from the centre: 175 and 110, where the hardware's quotient is a little low (SXY 174) */
    camera();
    g.wide = 0xC000, g.precise = see, seen_count = 0;
    RUN(SF | 0x01);
    EQ(D(14), pair(174, 110)), EQ(D(9), 100), EQ(FLAG, 0), EQ(seen_count, 1);
    EQ(seen[0].sxy, D(14)), EQ(near(seen[0].x, 175), 1), EQ(near(seen[0].y, 110), 1);
    EQ(seen[0].z == 1000.0f, 1);

    /* Left and right of the centre */
    for (int side = -1; side <= 1; side += 2) {
        camera();
        vertex(0, side, 0, 0), SETC(24, 0);
        g.wide = 0x8000, g.precise = see, seen_count = 0;
        RUN(SF | 0x01);
        EQ(near(seen[0].x, side * 0.1f), 1), EQ(D(14), pair(side < 0 ? -1 : 0, 120));
    }

    /* Three vertices, each with its own word; limited like SXY */
    camera();
    g.precise = see, seen_count = 0;
    RUN(SF | 0x30);
    EQ(seen_count, 3);
    for (int i = 0; i < 3; i++) EQ(seen[i].sxy, D(12 + i));
    EQ(near(seen[2].x, 150), 1), EQ(seen[2].z == 2000.0f, 1);
    SETC(24, 0x7FFF0000), SETC(25, 0x80000000), seen_count = 0;
    RUN(SF | 0x01);
    EQ(seen[0].x == 1023.0f, 1), EQ(seen[0].y == -1024.0f, 1);
}

static void screen(void)
{
    reset();
    SETD(12, pair(0, 0)), SETD(13, pair(10, 0)), SETD(14, pair(0, 20));
    EQ(RUN(0x1400006), 8), EQ(D(24), 200), EQ(FLAG, 0);
    SETD(13, pair(0, 20)), SETD(14, pair(10, 0)), RUN(0x1400006), EQ(D(24), -200);
    /* FFFFh squared = FFFE0001h needs 33 bits */
    SETD(12, pair(-0x8000, -0x8000)), SETD(13, pair(0x7FFF, -0x8000)), SETD(14, pair(-0x8000, 0x7FFF));
    RUN(0x1400006), EQ(D(24), 0xFFFE0001), EQ(FLAG, 0x80010000);

    /* 555h * 600 = 819000, / 4096 = 199.9; 400h * 650 / 4096 = 162.5 */
    SETD(16, 50), SETD(17, 100), SETD(18, 200), SETD(19, 300), SETC(29, 0x555), SETC(30, 0x400);
    EQ(RUN(0x158002D), 5), EQ(D(24), 819000), EQ(D(7), 199), EQ(FLAG, 0);
    EQ(RUN(0x168002E), 6), EQ(D(24), 665600), EQ(D(7), 162), EQ(FLAG, 0);
    SETC(29, -1), RUN(0x2D), EQ(D(24), -600), EQ(D(7), 0), EQ(FLAG, 0x80040000);
    /* 7FFFh * 65600 = 2149515200 is past 31 bits, and OTZ follows the full product */
    SETD(17, 65535), SETD(18, 65), SETD(19, 0), SETC(29, 0x7FFF);
    RUN(0x2D), EQ(D(24), 2149515200u), EQ(D(7), 0xFFFF), EQ(FLAG, 0x80050000);
}

static void vectors(void)
{
    /* Rows (1 2 3)(4 5 6)(7 8 9) / 16 times (16 32 48) = 14, 32, 50 */
    static const int base[3] = {RT, LLM, LCM};
    for (int mx = 0; mx < 3; mx++) {
        for (int v = 0; v < 4; v++) {
            reset();
            matrix(base[mx], 0x100, 0x200, 0x300, 0x400, 0x500, 0x600, 0x700, 0x800, 0x900);
            if (v == 3) set_ir(16, 32, 48);
            else vertex(v, 16, 32, 48);
            EQ(RUN(SF | MX(mx) | V(v) | CV(3) | 0x12), 8);
            EQ3(25, 14, 32, 50), EQ3(9, 14, 32, 50), EQ(FLAG, 0);
        }
    }
    reset();
    matrix(RT, 0x100, 0x200, 0x300, 0x400, 0x500, 0x600, 0x700, 0x800, 0x900);
    vertex(0, 16, 32, 48), set3c(TR, 1000, -1000, 5), set3c(BK, 1, 2, 3);
    RUN(SF | LM | CV(0) | 0x12), EQ3(25, 1014, -968, 55), EQ3(9, 1014, 0, 55), EQ(FLAG, 0x80800000);
    RUN(SF | CV(1) | 0x12), EQ3(25, 15, 34, 53);

    /* Far colour: only the last two products (13, 28, 43) come out, but the lost sum 7FFFFFFF000h + 1000h leaves
     * 44 bits (MAC1 positive) and wraps to a value IR1 cannot hold */
    set3c(FC, 0x7FFFFFFF, 0, 0);
    RUN(SF | CV(2) | 0x12), EQ3(25, 13, 28, 43), EQ3(9, 13, 28, 43), EQ(FLAG, 0xC1000000);

    /* Matrix 3: row 1 = (-R*16, R*16, IR0), then RT13 and RT22 three times each */
    SETD(6, 0x10), SETD(8, 0x200);
    RUN(MX(3) | CV(3) | 0x12);
    EQ3(25, 0x100 * 16 + 0x200 * 48, 0x300 * 96, 0x500 * 96), EQ3(9, 28672, 0x7FFF, 0x7FFF), EQ(FLAG, 0x80C00000);

    /* Each partial sum is checked: 2^43 wraps to -2^43, minus 1000h wraps back */
    reset();
    matrix(RT, 0x1000, -0x1000, 0, 0, 0, 0, 0, 0, 0), SETC(TR, 0x7FFFFFFF), vertex(0, 1, 1, 0);
    RUN(SF | 0x12), EQ3(25, 0x7FFFFFFF, 0, 0), EQ(D(9), 0x7FFF), EQ(FLAG, 0xC9000000);

    reset();
    set_ir(0x100, -0x200, 0x7FFF);
    EQ(RUN(0x28), 5), EQ3(25, 0x10000, 0x40000, 0x3FFF0001), EQ3(9, 0x7FFF, 0x7FFF, 0x7FFF), EQ(FLAG, 0x81C00000);
    set_ir(0x100, -0x200, 0x7FFF);
    RUN(SF | 0x28), EQ3(25, 16, 64, 0x3FFF0), EQ3(9, 16, 64, 0x7FFF), EQ(FLAG, 0x00400000);

    /* (4 5 6) x (1 2 3) = (5*3-6*2, 6*1-4*3, 4*2-5*1) */
    matrix(RT, 4, 0, 0, 0, 5, 0, 0, 0, 6), set_ir(1, 2, 3);
    EQ(RUN(0x170000C), 6), EQ3(25, 3, -6, 3), EQ3(9, 3, -6, 3), EQ(FLAG, 0);
}

static void lights(void) /* identity matrices, colour 20h 40h 80h with code 2Ch, half way to far colour 200h */
{
    reset();
    identity(LLM), identity(LCM);
    SETD(6, 0x2C804020), SETD(8, 0x800), set3c(FC, 0x200, 0x200, 0x200);
    vertex(0, 0x100, 0x200, 0x300), vertex(1, 0x1000, 0x1000, 0x1000), vertex(2, 0, 0, 0);
}

static void colors(void)
{
    /* NCS: light + background 10h, / 16 */
    lights();
    SETC(BK, 0x10);
    EQ(RUN(0x0C8041E), 14), EQ3(25, 0x110, 0x200, 0x300), EQ(D(22), 0x2C302011), EQ(FLAG, 0);
    /* NCT: V2's -100h is cut to 0 by lm=1 (IR1 flag), 1000h / 16 is cut to FFh (green flag) */
    lights();
    SETC(BK, 0x10), vertex(1, 0x400, 0x500, 0x600), vertex(2, -0x100, 0x1000, 0);
    EQ(RUN(0x0D80420), 30), EQ3(20, 0x2C302011, 0x2C605041, 0x2C00FF01);
    /* Colour * light: 20h, 80h, 180h */
    lights();
    EQ(RUN(0x108041B), 17), EQ3(25, 0x20, 0x80, 0x180), EQ3(9, 0x20, 0x80, 0x180), EQ(D(22), 0x2C180802), EQ(FLAG, 0);
    lights();
    EQ(RUN(0x118043F), 39), EQ3(20, 0x2C180802, 0x2C804020, 0x2C000000), EQ(FLAG, 0);
    /* ... and half way to 200h: 110h, 140h, 1C0h */
    lights();
    EQ(RUN(0x0E80413), 19), EQ3(25, 0x110, 0x140, 0x1C0), EQ(D(22), 0x2C1C1411), EQ(FLAG, 0);
    lights();
    EQ(RUN(0x0F80416), 44), EQ3(20, 0x2C1C1411, 0x2C503020, 0x2C101010), EQ(FLAG, 0);

    /* The same from IR instead of a normal */
    lights();
    set_ir(0x100, 0x200, 0x300), EQ(RUN(0x138041C), 11), EQ(D(22), 0x2C180802);
    set_ir(0x100, 0x200, 0x300), EQ(RUN(0x1280414), 13), EQ(D(22), 0x2C1C1411);
    set_ir(0x100, 0x200, 0x300), EQ(RUN(0x0680029), 8), EQ(D(22), 0x2C1C1411);
    set_ir(0x100, 0x200, 0x300), EQ(RUN(0x0980011), 8), EQ3(25, 0x180, 0x200, 0x280), EQ(D(22), 0x2C282018);

    /* DPCS: 200h, 400h, 800h half way to 200h. DPCT: the same for the three FIFO colours, with RGBC's code */
    EQ(RUN(0x0780010), 8), EQ3(25, 0x200, 0x300, 0x500), EQ(D(22), 0x2C503020);
    SETD(20, 0x00804020), SETD(21, 0), SETD(22, 0x00202020);
    EQ(RUN(0x0F8002A), 17), EQ3(20, 0x2C503020, 0x2C101010, 0x2C202020), EQ(FLAG, 0);
    /* The difference to the far colour may be negative even with lm=1 */
    set3c(FC, 0, 0, 0);
    RUN(SF | LM | 0x10), EQ(D(22), 0x2C402010), EQ(FLAG, 0);

    set_ir(0x100, -0x200, 0x300);
    EQ(RUN(SF | 0x3D), 5), EQ3(25, 0x80, -0x100, 0x180), EQ(D(22), 0x2C180008), EQ(FLAG, 0x00100000);
    set_ir(0x100, -0x200, 0x300), SETD(25, 0x10), SETD(26, 0x200), SETD(27, 0);
    EQ(RUN(SF | 0x3E), 5), EQ3(25, 0x90, 0x100, 0x180), EQ(D(22), 0x2C181009), EQ(FLAG, 0);
    /* 7FFFFFFF000h + 1000000h leaves 44 bits; MAC1 looks negative, so IR1 and red go to their minimum */
    set_ir(0x1000, 0, 0), SETD(8, 0x1000), SETD(25, 0x7FFFFFFF), SETD(26, 0), SETD(27, 0);
    RUN(SF | 0x3E), EQ(D(25), 0x80000FFF), EQ(D(9), -0x8000), EQ(D(22), 0x2C000000), EQ(FLAG, 0xC1200000);
}

int main(void)
{
    registers();
    division();
    projection();
    features();
    screen();
    vectors();
    colors();
    printf("gte: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
