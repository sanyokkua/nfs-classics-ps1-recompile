/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The motion decoder against the rules of the hardware documentation, blocks worked out by hand, the exact transform,
 * and large steps of time against small ones. */
#include "../hw/mdec.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, faults;
static PsxMdec m;

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %llX, expected %llX\n", line, what, (long long)got, (long long)want);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))
#define PUT(w) psx_mdec_command(&m, w)
#define READ psx_mdec_read(&m)
#define STATUS psx_mdec_status(&m)
#define LONG psx_mdec_run(&m, 1000000)
#define COMMAND(depth) (1u << 29 | (uint32_t)(depth) << 27)
enum { BITS4, BITS8, BITS24, BITS15 };
enum { SIGNED = 1 << 26, MASK = 1 << 25, END = 0xFE00 };
#define EMPTY 0x80000000u
#define FULL 0x40000000u
#define BUSY 0x20000000u
#define ASKS 0x10000000u  /* for data in */
#define OFFERS 0x08000000u /* data out */
#define BLOCK (STATUS >> 16 & 7)
#define CODE(high, level) ((uint16_t)((high) << 10 | ((level) & 0x3FF)))

static uint32_t seed = 1;
static uint32_t any(void) { return seed = seed * 1664525u + 1013904223u, seed >> 8; }

/* The standard matrix by its rule: s1-s7 with a sign for each column. */
static int16_t matrix(int u, int x)
{
    static const int s[8] = {0x5A82, 0x7D8A, 0x7641, 0x6A6D, 0x5A82, 0x471C, 0x30FB, 0x18F8};
    int a = (2 * x + 1) * u % 32; /* the angle, in 16ths of a half turn */
    int sign = a > 8 && a < 24 ? -1 : 1, b = a > 16 ? 32 - a : a;
    if (b > 8) b = 16 - b;
    int v = u ? s[b] : s[0];
    return (int16_t)(sign < 0 ? -v - 1 : v); /* the table holds the inverted bits */
}

static void tables(void)
{
    PUT(0x40000001);
    for (int i = 0; i < 32; i++) PUT(i % 16 ? 0x10101010 : 0x10101002); /* 2, then 16 */
    PUT(0x60000000);
    for (int i = 0; i < 64; i += 2)
        PUT((uint16_t)matrix(i / 8, i % 8) | (uint32_t)(uint16_t)matrix(i / 8, i % 8 + 1) << 16);
}

static void ready(void) { psx_mdec_reset(&m), tables(), psx_mdec_control(&m, 0x60000000); }

static int decode(uint32_t format, const uint16_t *codes, int count, uint32_t *out)
{
    PUT(format & 0x1E000000);
    return psx_mdec_decode(&m, codes, count, out, 192);
}

static void registers(void)
{
    memset(&m, 0xFF, sizeof m);
    psx_mdec_reset(&m);
    EQ(STATUS, 0x80040000), EQ(psx_mdec_has(&m), 0), EQ(psx_mdec_can_take(&m), 1), EQ(READ, 0);
    for (uint32_t c = 0; c < 8; c += c ? 1 : 4) { /* no function: bits 25-28 and 0-15 show in the status */
        PUT(c << 29 | 0x1A001234), EQ(STATUS, 0x86841234);
    }
    PUT(0x00000000), EQ(STATUS, 0x80040000);

    PUT(0x40000000), EQ(STATUS, 0xA004000F), EQ(psx_mdec_can_take(&m), 16);
    for (int i = 0; i < 16; i++) PUT(0x03020100u + 0x04040404u * (uint32_t)i);
    EQ(STATUS, 0x8004FFFF), EQ(psx_mdec_can_take(&m), 1);
    for (int i = 0; i < 64; i++) EQ(m.quant[0][i], i), EQ(m.quant[1][i], 0);
    PUT(0x40000001), EQ(psx_mdec_can_take(&m), 32);
    for (int i = 0; i < 32; i++) PUT(0x01010101u * (uint32_t)i);
    EQ(m.quant[0][63], 15), EQ(m.quant[1][0], 16), EQ(m.quant[1][63], 31), EQ(STATUS & BUSY, 0);
    PUT(0x60000000), EQ(STATUS, 0xA004001F);
    for (int i = 0; i < 32; i++) PUT(0x80017FFF);
    EQ(m.scale[0], 0x7FFF), EQ(m.scale[63], -0x7FFF), EQ(STATUS & BUSY, 0);

    ready();
    PUT(COMMAND(BITS15) | MASK | SIGNED | 40), EQ(STATUS, EMPTY | BUSY | ASKS | 0x07840027);
    EQ(psx_mdec_can_take(&m), 32);
    PUT(0xFE00FE00), EQ(STATUS & 0xFFFF, 0x26), EQ(psx_mdec_can_take(&m), 31);
    psx_mdec_control(&m, 0), EQ(STATUS & ASKS, 0);
    psx_mdec_control(&m, 0x40000000), EQ(STATUS & ASKS, ASKS);
    psx_mdec_control(&m, 0x80000000); /* aborts; the tables stay */
    EQ(STATUS, 0x80040000), EQ(m.quant[0][1], 16), EQ(m.scale[0], 0x5A82), EQ(psx_mdec_can_take(&m), 1);
    PUT(COMMAND(BITS8)), EQ(STATUS & (BUSY | 0xFFFF), 0xFFFF); /* no parameters */
}

/* Every pixel of a block that is all one value, for the first code and scale given. */
static int flat(uint16_t code, uint32_t format)
{
    uint32_t out[192];
    const uint16_t codes[2] = {code, END};
    EQ(decode(format, codes, 2, out), 16);
    for (int i = 1; i < 16; i++) EQ(out[i], out[0]);
    EQ(out[0], (out[0] & 0xFF) * 0x01010101u);
    return (int)(out[0] & 0xFF);
}

static void blocks(void)
{
    uint32_t out[192];
    ready();
    /* 100: 400 halves, made odd 399; * 5A82h>>3 >> 7 >> 4 = 564; * 5A82h>>4 >> 7 = 6380; + 128 >> 8 = 25 */
    EQ(flat(CODE(1, 100), COMMAND(BITS8)), 0x99), EQ(flat(CODE(1, 100), COMMAND(BITS8) | SIGNED), 25);
    EQ(flat(CODE(63, 100), COMMAND(BITS8)), 0x99); /* the scale does not count for the first one */
    EQ(flat(CODE(0, 100), COMMAND(BITS8)), 0x99);  /* scale 0: level * 2, the same as with the table's 2 */
    EQ(flat(CODE(1, 0), COMMAND(BITS8)), 0x80);
    EQ(flat(CODE(1, -512), COMMAND(BITS8)), 0), EQ(flat(CODE(1, 511), COMMAND(BITS8)), 0xFF);
    EQ(flat(CODE(1, -512), COMMAND(BITS8) | SIGNED), 0x80), EQ(flat(CODE(1, 511), COMMAND(BITS8) | SIGNED), 0x7F);

    /* 4 bits: rounded, not cut. 25 + 8 >> 4 = 2; the top does not wrap */
    const uint16_t some[2] = {CODE(1, 100), END}, high[2] = {CODE(1, 511), END};
    EQ(decode(COMMAND(BITS4), some, 2, out), 8), EQ(out[0], 0xAAAAAAAA), EQ(out[7], 0xAAAAAAAA);
    EQ(decode(COMMAND(BITS4) | SIGNED, some, 2, out), 8), EQ(out[0], 0x22222222);
    EQ(decode(COMMAND(BITS4), high, 2, out), 8), EQ(out[0], 0xFFFFFFFF);

    /* One coefficient, level 8 * 16 * scale 8 / 8 = 128: 256 halves, made odd 255. First index is horizontal. */
    static const int8_t wave[8] = {22, 19, 12, 4, -4, -13, -19, -22};
    uint16_t one[4] = {CODE(8, 0), CODE(0, 8), END, END};
    EQ(decode(COMMAND(BITS8) | SIGNED, one, 3, out), 16);
    for (int i = 0; i < 64; i++) EQ((int8_t)(out[i / 4] >> i % 4 * 8), wave[i % 8]);
    one[1] = CODE(1, 8); /* the second index is vertical; every value within one of the same */
    EQ(decode(COMMAND(BITS8) | SIGNED, one, 3, out), 16);
    for (int i = 0; i < 64; i++) EQ(abs((int8_t)(out[i / 4] >> i % 4 * 8) - wave[i / 8]) <= 1, 1);

    /* Scale 0: no table and no zigzag. Index 8 is then the first of the second row: vertical. Level 32 * 2 = 64. */
    const uint16_t raw[3] = {CODE(0, 0), CODE(7, 32), END};
    EQ(decode(COMMAND(BITS8) | SIGNED, raw, 3, out), 16);
    EQ(out[0], out[1]), EQ(out[0], 0x0B0B0B0B), EQ((int8_t)out[14] < -9, 1);

    /* The end: index 63 ends a block without a code; a run beyond it ends it too; padding is skipped before a block. */
    const uint16_t ends[] = {END, END, CODE(1, 100), CODE(62, 0), CODE(1, 100), CODE(60, 0), CODE(5, 300), END,
                             CODE(1, 100), END};
    EQ(decode(COMMAND(BITS8), ends, 10, out), 48);
    for (int i = 0; i < 48; i++) EQ(out[i], 0x99999999);
    EQ(decode(COMMAND(BITS8), ends, 9, out), 32);              /* the third has no end */
    EQ(psx_mdec_decode(&m, ends, 10, out, 47), 32);            /* whole blocks only */
}

static void colours(void)
{
    /* Cr 40: 10. R 359 * 10 >> 5 = 112 eighths; G -183 * 10 >> 5 = -58 eighths; B none. Y and Cb 0. */
    uint16_t codes[12] = {CODE(1, 40), END, CODE(1, 0), END, CODE(1, 0), END, CODE(1, 0), END, CODE(1, 0), END, CODE(1, 0), END};
    uint32_t out[192];
    EQ(decode(COMMAND(BITS24), codes, 12, out), 192);
    EQ(out[0], 0x8E80798E), EQ(out[1], 0x798E8079), EQ(out[2], 0x80798E80), EQ(out[191], 0x80798E80);
    EQ(decode(COMMAND(BITS24) | SIGNED, codes, 12, out), 192), EQ(out[0], 0x0E00F90E);
    EQ(decode(COMMAND(BITS15), codes, 12, out), 128), EQ(out[0], 0x41F241F2), EQ(out[127], 0x41F241F2);
    EQ(decode(COMMAND(BITS15) | MASK, codes, 12, out), 128), EQ(out[0], 0xC1F2C1F2);
    EQ(decode(COMMAND(BITS15) | SIGNED, codes, 12, out), 128), EQ(out[0], 0x03E203E2);
    codes[0] = codes[2] = CODE(1, 0);
    for (int i = 0; i < 4; i++) codes[4 + i * 2] = CODE(1, i * 100); /* order of the blocks: Y1, Y2, Y3, Y4 */
    EQ(decode(COMMAND(BITS24), codes, 12, out), 192);
    EQ(out[0], 0x80808080), EQ(out[48], 0x99999999), EQ(out[96], 0xB2B2B2B2), EQ(out[144], 0xCBCBCBCB);
    codes[10] = CODE(1, 511);
    EQ(decode(COMMAND(BITS15), codes, 12, out), 128), EQ(out[96], 0x7FFF7FFF);

    /* Each luminance block takes its quarter of the colour: Cr brighter at the left. */
    const uint16_t half[14] = {CODE(8, 0), CODE(0, 8), END, END, CODE(1, 0), END, CODE(1, 0), END,
                               CODE(1, 0), END, CODE(1, 0), END, CODE(1, 0), END};
    EQ(decode(COMMAND(BITS24) | SIGNED, half, 14, out), 192);
    EQ(out[0] & 0xFF, 31), EQ(out[1] >> 16 & 0xFF, 27), EQ((int8_t)out[48], -6), EQ(out[96], out[0]), EQ(out[144], out[48]);
}

/* Random blocks against the transform with real numbers. */
static void exact(void)
{
    static double wave[8][8];
    int far = 0;
    for (int u = 0; u < 8; u++)
        for (int x = 0; x < 8; x++) {
            wave[u][x] = cos((2 * x + 1) * u * 3.14159265358979 / 16) * (u ? 0.5 : sqrt(0.125));
            EQ(fabs(matrix(u, x) / 65536.0 - wave[u][x]) < 0.0001, 1);
        }
    for (int round = 0; round < 400; round++) {
        uint16_t codes[66];
        uint32_t out[16];
        double in[64] = {0};
        int count = 0;
        codes[count++] = CODE(0, 0); /* scale 0, so that index = row * 8 + column */
        for (int k = 0, run; (k += 1 + (run = (int)(any() % 20))) < 64;) {
            int level = (int)(any() % 41) - 20;
            codes[count++] = CODE(run, level);
            in[k] = level * 2 - (level > 0 ? 0.5 : level < 0 ? -0.5 : 0);
        }
        codes[count++] = END;
        EQ(decode(COMMAND(BITS8) | SIGNED, codes, count, out), 16);
        for (int i = 0; i < 64; i++) {
            double sum = 0;
            for (int j = 0; j < 64; j++) sum += in[j] * wave[j % 8][i % 8] * wave[j / 8][i / 8];
            double want = sum < -128 ? -128 : sum > 127 ? 127 : sum;
            far += fabs((int8_t)(out[i / 4] >> i % 4 * 8) - want) > 0.8;
        }
    }
    EQ(far, 0);
}

/* What the published step-by-step log of the hardware shows, with a stream of our own: one word a block. */
static void pipeline(void)
{
    ready();
    PUT(COMMAND(BITS15) | 64);
    for (int i = 0; i < 31; i++) PUT(0xFE000400);
    LONG;
    EQ(STATUS, EMPTY | BUSY | ASKS | 0x06040020); /* nothing is decoded before the 32nd word */
    PUT(0xFE000400);
    EQ(psx_mdec_has(&m), 0), EQ(STATUS & (FULL | ASKS), FULL), EQ(psx_mdec_can_take(&m), 0);
    PUT(0x12345678), EQ(STATUS & 0xFFFF, 31); /* lost */
    LONG;
    EQ(psx_mdec_has(&m), 32), EQ(STATUS & (EMPTY | OFFERS), OFFERS), EQ(BLOCK, 1); /* Y1 is out, Y2 waits */
    for (int i = 0; i < 14; i++) EQ(READ, 0x42104210);
    LONG, EQ(BLOCK, 1), EQ(psx_mdec_has(&m), 18);
    READ, EQ(psx_mdec_has(&m), 17 + 32), EQ(BLOCK, 2); /* Y2 follows after 15 reads */
    int reads = 15;
    for (; psx_mdec_has(&m); reads++) {
        int left = 640 - reads;
        if (left < 49) EQ(psx_mdec_has(&m), left), EQ(STATUS & OFFERS, left > 25 ? OFFERS : 0);
        /* Cr and Cb of the sixth wait until Y4 of the fifth has used the old ones */
        if (left < 55) EQ(BLOCK, left > 49 ? 3 : left > 41 ? 4 : 0);
        READ, LONG;
    }
    EQ(reads, 640), EQ(STATUS, EMPTY | BUSY | ASKS | 0x0600001F), EQ(READ, 0);

    for (int i = 0; i < 32; i++) PUT(0xFE000400);
    EQ(psx_mdec_can_take(&m), 1), EQ(STATUS & 0xFFFF, 0xFFFF); /* the next command, kept until this one is done */
    PUT(0xFE00FE00), EQ(m.is_held, 0);
    PUT(COMMAND(BITS8) | 1), EQ(psx_mdec_can_take(&m), 0);
    for (LONG; psx_mdec_has(&m) > 1; READ, LONG) EQ(STATUS & (OFFERS | BUSY), OFFERS | BUSY);
    EQ(STATUS & (EMPTY | OFFERS | BUSY), BUSY); /* the end of a command: no request for the last word */
    READ, EQ(STATUS, EMPTY | BUSY | ASKS | 0x02040000);
    PUT(0xFE000400), LONG, EQ(psx_mdec_has(&m), 16);
    while (psx_mdec_has(&m)) EQ(READ, 0x80808080);
    EQ(STATUS, EMPTY | 0x0204FFFF);

    PUT(COMMAND(BITS8) | 1), PUT(CODE(1, 5)), LONG; /* a block without its end is dropped, the unit does not hang */
    EQ(STATUS, EMPTY | 0x0204FFFF);
    PUT(COMMAND(BITS15) | 2), PUT(0xFE000400), PUT(0xFE000400), LONG, EQ(STATUS, EMPTY | 0x0600FFFF);

    ready(); /* small blocks collect to more than one transfer of 32 words */
    PUT(COMMAND(BITS4) | 32);
    for (int i = 0; i < 32; i++) PUT(0xFE000400);
    LONG, EQ(psx_mdec_has(&m), 48);
}

/* The same work with the time cut differently, and without time. */
static void steps(void)
{
    static uint16_t codes[4096];
    static uint32_t plain[60000];
    ready();
    for (int depth = 0; depth < 4; depth++) {
        int count = 0, words, got = 0;
        while (count < 4000) {
            codes[count++] = CODE(any() % 16, any());
            for (int n = (int)(any() % 12); n; n--) codes[count++] = CODE(any() % 6, (int)(any() % 64) - 32);
            for (int n = 1 + (int)(any() % 2); n; n--) codes[count++] = END;
        }
        count &= ~1;
        psx_mdec_control(&m, 0xE0000000);
        PUT((uint32_t)depth << 27);
        words = psx_mdec_decode(&m, codes, count, plain, 60000);
        EQ(words > 1000, 1);
        PsxMdec other = m;
        PUT(COMMAND(depth) | (uint32_t)count / 2), psx_mdec_command(&other, COMMAND(depth) | (uint32_t)count / 2);
        int sent = 0, differ = 0;
        for (int turn = 0; turn < 20000 && (got < words || sent < count); turn++) {
            int64_t time = any() % 4000;
            psx_mdec_run(&m, time);
            for (int64_t t = time, s; t > 0; t -= s) s = 1 + any() % 300, s = s > t ? t : s, psx_mdec_run(&other, s);
            if (any() % 3 && sent < count && psx_mdec_can_take(&m)) {
                for (int n = psx_mdec_can_take(&m); n; n--, sent += 2) {
                    uint32_t word = codes[sent] | (uint32_t)codes[sent + 1] << 16;
                    PUT(word), psx_mdec_command(&other, word);
                }
            }
            if (any() % 3)
                for (int n = (int)(any() % 40); n && psx_mdec_has(&m); n--, got++) {
                    uint32_t word = READ;
                    differ += word != plain[got] || word != psx_mdec_read(&other);
                }
            differ += STATUS != psx_mdec_status(&other) || memcmp(&m, &other, sizeof m) != 0;
        }
        EQ(got, words), EQ(sent, count), EQ(differ, 0);
    }
}

/* Anything at all: for the sanitizers. */
static void noise(void)
{
    static uint16_t codes[3000];
    static uint32_t out[4000];
    psx_mdec_reset(&m);
    for (int i = 0; i < 400000; i++) {
        uint32_t what = any() % 64, word = any() ^ any() << 16;
        if (!what && any() % 40 == 0) psx_mdec_control(&m, word);
        else if (what < 20) PUT(m.command ? word : (1 + any() % 3) << 29 | (word & 0x1E0001FF));
        else if (what < 50) READ;
        else psx_mdec_run(&m, word % 5000);
    }
    for (int round = 0; round < 60; round++) {
        for (int i = 0; i < 3000; i++) codes[i] = (uint16_t)any();
        for (int i = 0; i < 64; i++) m.scale[i] = (int16_t)(round & 1 ? any() : 0x8000);
        m.format = any() & 15;
        int n = psx_mdec_decode(&m, codes, 3000, out, 4000);
        EQ(n >= 0 && n <= 4000, 1);
    }
}

int main(void)
{
    registers(), blocks(), colours(), exact(), pipeline(), steps(), noise();
    printf("mdec: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
