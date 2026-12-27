/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The sound chip against the rules of the hardware documentation, with values worked out by hand. */
#include "../hw/spu.h"
#include <stdio.h>
#include <string.h>

static int checks, faults;
static PsxSpu s, twin;
static int rises, level_now;
static int16_t cd[2], out[2];

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %lld (%llXh), expected %lld (%llXh)\n", line, what, (long long)got, (long long)got & 0xFFFFFFFF,
           (long long)want, (long long)want & 0xFFFFFFFF);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))

enum { MVOLL = 0x1F801D80, MVOLR = 0x1F801D82, EVOLL = 0x1F801D84, KON = 0x1F801D88, KOF = 0x1F801D8C, PMON = 0x1F801D90,
       NON = 0x1F801D94, EON = 0x1F801D98, ENDX = 0x1F801D9C, ESA = 0x1F801DA2, IRQA = 0x1F801DA4, TSA = 0x1F801DA6,
       DATA = 0x1F801DA8, ATTR = 0x1F801DAA, RAM_CTRL = 0x1F801DAC, STATX = 0x1F801DAE, AVOLL = 0x1F801DB0,
       MVOLXL = 0x1F801DB8, REVERB = 0x1F801DC0 };
#define VOLL(n) (0x1F801C00u + (n) * 16u)
#define PITCH(n) (VOLL(n) + 4)
#define SSA(n) (VOLL(n) + 6)
#define ADSR1(n) (VOLL(n) + 8)
#define ADSR2(n) (VOLL(n) + 10)
#define ENVX(n) (VOLL(n) + 12)
#define LSAX(n) (VOLL(n) + 14)
#define VOLXL(n) (0x1F801E00u + (n) * 4u)
#define GET(a) psx_spu_read(&s, a)
#define LEVEL(a) (int16_t) GET(a)
#define PUT(a, v) psx_spu_write(&s, a, (uint16_t)(v))
#define HOLD 0x7F /* a rate that never steps */
#define FAST_THEN_HOLD(n) (PUT(ADSR1(n), 0x000F), PUT(ADSR2(n), HOLD << 6)) /* up at once, stays near the top */

static void run(int n)
{
    while (n-- > 0) psx_spu_sample(&s, cd, out);
}

static void line(void *user, int level)
{
    (void)user;
    rises += level && !level_now;
    level_now = level;
}

static void reset(void)
{
    s.irq = line, s.user = &s;
    psx_spu_reset(&s);
    rises = level_now = cd[0] = cd[1] = 0;
    PUT(ATTR, 0xC000);
}

/* A block at a byte address, all its samples from the same byte. */
static void block(uint32_t at, int filter, int shift, int flags, int byte)
{
    s.ram[at / 2] = (uint16_t)(flags << 8 | filter << 4 | shift);
    for (int i = 1; i < 8; i++) s.ram[at / 2 + (uint32_t)i] = (uint16_t)(byte * 0x101);
}

/* Keys voice n on and stops before the first step of its attack. */
static void key_on(unsigned n, uint32_t at)
{
    PUT(SSA(n), at / 8);
    if (s.time & 1) run(1);
    PUT(KON + n / 16 * 2, 1 << n % 16), run(6);
}

static void registers(void)
{
    memset(&s, 0xFF, sizeof s);
    reset();
    EQ(s.irq == line && s.user == &s, 1), EQ(rises, 0);
    EQ(GET(RAM_CTRL), 4), EQ(GET(STATX), 0), EQ(GET(ENDX), 0), EQ(s.ram[0x3FFFF], 0);
    for (uint32_t a = 0x1F801C00; a < 0x1F801E80; a += 2) {
        if (a == ENDX || a == ENDX + 2 || a == STATX || a == ATTR || a == MVOLXL || a == MVOLXL + 2) continue;
        PUT(a, a * 7);
        if (a >= VOLXL(0) && a < VOLXL(24)) EQ(GET(a), 0); /* read only */
        else EQ(GET(a), a * 7 & 0xFFFF);
        EQ(psx_spu_peek(&s, a), GET(a));
    }
    reset(), PUT(KON, 5), run(9), EQ(GET(KON), 5), EQ(GET(ENDX), 0);
}

/* The samples of the next blocks as the voice decodes them. */
static void decoded(int lineno, const int *want, int count)
{
    PsxSpuVoice *v = &s.voice[0];
    for (int i = 0, half = v->half; i < count;) {
        run(1);
        if (v->half == half) continue;
        half = v->half;
        for (int k = 0; k < 4 && i < count; k++, i++)
            equal(lineno, "a decoded sample", v->sample[(v->first + v->ahead - 4 + k) & 15], want[i]);
    }
}
#define DECODED(...) decoded(__LINE__, (const int[]){__VA_ARGS__}, sizeof(const int[]){__VA_ARGS__} / sizeof(int))

/* Until the first read of the note the voice goes on with what it did before, so old and older are set just then. */
static void start_after(int old, int older, int address)
{
    PUT(PITCH(0), 0x1000), PUT(SSA(0), address), PUT(KON, 1), run(2);
    s.voice[0].old = (int16_t)old, s.voice[0].older = (int16_t)older, run(1);
}
static void start_decoder(void) { start_after(0, 0, 0x200); }

static void adpcm(void)
{
    /* Filter 0: the nibble times 1000h, shifted; the low nibble comes first */
    reset(), block(0x1000, 0, 0, 0, 0x81), start_decoder(), DECODED(4096, -32768, 4096, -32768);
    reset(), block(0x1000, 0, 12, 0, 0xF7), start_decoder(), DECODED(7, -1, 7, -1);
    for (int shift = 13; shift < 16; shift++)
        reset(), block(0x1000, 0, shift, 0, 0x8F), start_decoder(), DECODED(-128, -128);
    reset(), block(0x1000, 0, 13, 0, 0x71), start_decoder(), DECODED(0, 0);
    reset(), block(0x1000, 0, 9, 0, 0x8F), start_decoder(), DECODED(-8, -64);

    /* The other filters after 4096, 4096, with nibbles of 0, so that only the prediction is seen */
    static const int want[16][3] = {{0, 0, 0}, {3840, 3600, 3375}, {4032, 3917, 0}, {2752, 694, 0}, {3968, 3724, 0}};
    for (int f = 0; f < 16; f++) {
        reset(), block(0x1000, f, 12, 0, 0), start_after(4096, 4096, 0x200); /* kept by the key on */
        decoded(__LINE__, want[f], f == 1 ? 3 : 2);
    }
    /* 4096 * 60 = 245760, / 32 = 7680, / 2 = 3840; 3600 * 60 / 32 = 6750 -> 3375; 3375 * 60 / 32 = 6328.1 -> 3164 */
    reset(), block(0x1000, 0, 0, 0, 0x11), block(0x1010, 1, 12, 0, 0), start_decoder();
    DECODED(4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096,
            4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 4096, 3840, 3600, 3375, 3164);
    /* Below zero everything is rounded down: -3 * 60 / 32 = -5.6 -> -6 -> -3 */
    reset(), block(0x1000, 1, 12, 0, 0), start_after(-3, 0, 0x200), DECODED(-3, -3);
    /* 28672, then 28672 * 60 / 64 = 26880 more: limited, and the limited value goes on */
    reset(), block(0x1000, 1, 0, 0, 0x07), start_decoder(), DECODED(28672, 26880, 32767, 30719);
    reset(), block(0x1000, 1, 0, 0, 0x88), start_decoder(), DECODED(-32768, -32768, -32768);
}

static void key_timing(void)
{
    /* The look is every second sample; the attack's first step 6 samples after it, ENDX 4 samples before that */
    for (int late = 0; late < 2; late++) {
        reset(), run(late), s.ended = 3, PUT(KON, 1);
        run(2 + late), EQ(GET(ENDX), 3), run(1), EQ(GET(ENDX), 2);
        run(3), EQ(GET(ENVX(0)), 0), run(1), EQ(GET(ENVX(0)), 0x3800);
    }
    /* The first sample heard is made of the block's samples 2 to 5, the next of 3 to 6. Only sample 3 is not 0:
     * 4096 * 59B3h >> 14 = 5740, / 2 = 2870, * 3800h >> 15 = 1255; then 4096 * 12C7h >> 14 = 1201, 600, * 7000h: 525 */
    reset(), s.ram[0x801] = 0x1000, PUT(PITCH(0), 0x1000), PUT(ADSR1(0), 0), key_on(0, 0x1000);
    run(1), EQ(s.voice[0].out, 0), run(1), EQ(s.voice[0].out, 1255), run(1), EQ(s.voice[0].out, 525);
    run(1), EQ(s.voice[0].out, 0);

    /* Only the last write to a register before a look counts, separately for each of the four registers */
    reset(), PUT(KON, 2), PUT(KON, 4), PUT(KON + 2, 1), run(7), EQ(GET(ENVX(1)), 0), EQ(GET(ENVX(2)), 0x3800);
    EQ(GET(ENVX(16)), 0x3800);
    reset(), PUT(KON + 2, 0xFF00), run(7); /* no voices there */
    for (unsigned n = 0; n < 24; n++) EQ(GET(ENVX(n)), 0);
    /* Both at one look: on. Off at the next look is lost, at the one after it works */
    reset(), PUT(ADSR1(0), 0x7C00), PUT(KOF, 1), PUT(KON, 1), run(7), EQ(s.voice[0].phase, 1);
    reset(), PUT(KON, 1), run(1), PUT(KOF, 1), run(8), EQ(s.voice[0].phase == 4, 0);
    reset(), PUT(KON, 1), run(3), PUT(KOF, 1), run(8), EQ(s.voice[0].phase, 4), EQ(GET(ENVX(0)), 0);
    /* A level written before the attack is lost */
    reset(), PUT(ADSR1(0), 0x7F00), PUT(KON, 1), run(4), PUT(ENVX(0), 0x1234), run(5), EQ(GET(ENVX(0)), 0);
    PUT(ENVX(0), 0x1234), run(5), EQ(GET(ENVX(0)), 0x1234);
    /* Switching the chip off ends the voices for good, and a key on without it is silent */
    PUT(ATTR, 0x4000), run(1), PUT(ATTR, 0xC000), EQ(GET(ENVX(0)), 0), PUT(ENVX(0), 0x1234), run(1), EQ(GET(ENVX(0)), 0);
    PUT(ATTR, 0x4000), s.ended = 1, PUT(KON, 1), run(8), EQ(GET(ENDX), 0), PUT(ATTR, 0xC000), run(8), EQ(GET(ENVX(0)), 0);
}

static void loops(void)
{
    /* When a halfword is read: j samples after the first step of the attack, (j + 1) * pitch / 1000h >= 4 * G - 8 */
    for (int pitch = 0x100; pitch <= 0x2000; pitch *= 2) {
        reset(), PUT(PITCH(0), pitch), key_on(0, 0x1000);
        for (int j = 0, g = 3; g < 30; j++) {
            run(1);
            int due = (j + 1) * pitch / 0x1000 >= 4 * g - 8, read = (int)(s.voice[0].block - 0x1000) / 16 * 7 + s.voice[0].half;
            EQ(read, g + due), g += due;
        }
    }
    reset(), PUT(PITCH(0), 0x100), key_on(0, 0x1000);
    run(319), EQ(s.voice[0].block, 0x1000), run(1), EQ(s.voice[0].block, 0x1010);

    /* Three blocks: the loop starts at the second. ENDX comes with the last halfword, 16 samples before the block's end */
    reset(), block(0x1010, 0, 0, 4, 0), block(0x1020, 0, 0, 3, 0);
    FAST_THEN_HOLD(0), PUT(PITCH(0), 0x1000), key_on(0, 0x1000);
    EQ(GET(LSAX(0)), 0), run(28 - 8), EQ(GET(LSAX(0)), 0x202);
    run(28 * 2 + 24 - 8 - 20 - 1), EQ(GET(ENDX), 0), run(1), EQ(GET(ENDX), 1), PUT(ENDX, 0xFFFF), EQ(GET(ENDX), 0);
    run(4), EQ(s.voice[0].block, 0x1010), EQ(GET(ENVX(0)) != 0, 1);
    run(28 * 2), EQ(s.voice[0].block, 0x1010), EQ(GET(ENDX), 1);

    /* End without repeat: silent from then on, also when a level is written; the reading goes on at the loop address */
    reset(), block(0x1000, 0, 0, 1, 0), PUT(PITCH(0), 0x1000), FAST_THEN_HOLD(0), key_on(0, 0x1000);
    run(15), EQ(GET(ENVX(0)) != 0, 1), run(1), EQ(GET(ENVX(0)), 0), EQ(GET(ENDX), 1), PUT(ENVX(0), 0x4000), run(1);
    EQ(GET(ENVX(0)), 0), run(3), EQ(s.voice[0].block, 0);
    /* It is silent already in the sample in which its last halfword is read */
    reset(), block(0x1000, 0, 0, 1, 0x11), PUT(PITCH(0), 0x1000), FAST_THEN_HOLD(0), key_on(0, 0x1000);
    run(15), EQ(s.voice[0].out != 0, 1), run(1), EQ(s.voice[0].out, 0);
    /* Repeat without end is nothing */
    reset(), block(0x1000, 0, 0, 2, 0), PUT(PITCH(0), 0x1000), key_on(0, 0x1000), run(20);
    EQ(GET(ENDX), 0), EQ(s.voice[0].block, 0x1010);

    /* A written loop address stays, until the next key on: writes before its third sample of reading do not count */
    reset(), block(0x1000, 0, 0, 7, 0), PUT(PITCH(0), 0x1000), PUT(SSA(0), 0x200), PUT(KON, 1);
    run(4), PUT(LSAX(0), 0x300), run(1), EQ(GET(LSAX(0)), 0x200), PUT(LSAX(0), 0x300), run(21), EQ(GET(LSAX(0)), 0x300);
    EQ(s.voice[0].block, 0x1800);

    /* Address bit 0: the last 12 samples of the block, the first four with the header found in its middle */
    reset(), block(0x1000, 0, 8, 0, 0x11), s.ram[0x804] = 0x0004, start_after(0, 0, 0x201);
    DECODED(256, 256, 256, 256, 16, 16, 16, 16, 16, 16, 16, 16, 0);
}

/* The levels after each sample */
static void levels(int lineno, uint32_t a, const int *want, int count)
{
    for (int i = 0; i < count; i++) run(1), equal(lineno, "a level", (int16_t)GET(a), want[i]);
}
#define LEVELS(a, ...) levels(__LINE__, a, (const int[]){__VA_ARGS__}, sizeof(const int[]){__VA_ARGS__} / sizeof(int))

static int samples_until(uint32_t a, int level)
{
    int n = 0;
    while ((int16_t)GET(a) != level && n < 3000000) run(1), n++;
    return n;
}

static void envelopes(void)
{
    /* +3800h a sample; the decay by half: 32767 * -16384 / 32768 = -16383.5, rounded down; sustain level 1000h */
    reset(), PUT(ADSR1(0), 0x0001), PUT(ADSR2(0), HOLD << 6), key_on(0, 0x1000);
    LEVELS(ENVX(0), 0x3800, 0x7000, 0x7FFF, 0x3FFF, 0x1FFF, 0x0FFF, 0x0FFF, 0x0FFF);
    /* Release, linear, -4000h: one sample on the wrong side of zero, then 0 */
    PUT(ENVX(0), 0x2222), PUT(ADSR2(0), HOLD << 6);
    if (s.time & 1) run(1);
    PUT(KOF, 1), LEVELS(ENVX(0), -0x1DDE, 0, 0), EQ(s.voice[0].phase, 4);
    PUT(ENVX(0), 0x7000), LEVELS(ENVX(0), 0x3000, -0x1000, 0); /* a level written later is released again */
    PUT(ADSR2(0), 0x1F), PUT(ENVX(0), 0x7000), LEVELS(ENVX(0), 0x7000, 0x7000), PUT(ENVX(0), -5), LEVELS(ENVX(0), 0);
    PUT(ADSR2(0), 0x20), PUT(ENVX(0), 0x4000), LEVELS(ENVX(0), 0x2000, 0x1000, 0x800); /* exponential */

    /* Linear attack: the period 1 << (shift - 11), the step 7-4 << (11 - shift); shifts from 26 on have one period */
    static const struct { int rate, period, step; } attack[] = {{0x04, 1, 7 << 10}, {0x2B, 1, 4 << 1}, {0x2C, 1, 7}, {0x30, 2, 7},
        {0x31, 2, 6}, {0x36, 4, 5}, {0x40, 32, 7}, {0x43, 32, 4}, {0x44, 64, 7}};
    for (unsigned i = 0; i < sizeof attack / sizeof attack[0]; i++) {
        int steps = (32767 + attack[i].step - 1) / attack[i].step, period = attack[i].period;
        reset(), PUT(ADSR1(0), attack[i].rate << 8 | 15), key_on(0, 0x1000);
        int first = (int)((uint32_t)(period / 2 - (int)s.time) & (uint32_t)(period - 1)) + 1;
        EQ(samples_until(ENVX(0), 0x7FFF), first + (steps - 1) * period);
    }
    for (int rate = 26 * 4; rate < 0x7F; rate++) {
        reset(), PUT(ADSR1(0), rate << 8), key_on(0, 0x1000);
        EQ(samples_until(ENVX(0), 7 - (rate & 3)), 0x4000 + 1 - 6), run(0x7FFF), EQ(GET(ENVX(0)), 7 - (rate & 3));
        run(1), EQ(GET(ENVX(0)), 2 * (7 - (rate & 3)));
    }
    reset(), PUT(ADSR1(0), 0x7F00), key_on(0, 0x1000), run(100000), EQ(GET(ENVX(0)), 0);

    /* Exponential attack: from 6000h on a quarter of the step, half of it every second sample at shift 10, or four times
     * the period; at shifts 30 and 31 every 32 and 64 samples */
    reset(), PUT(ADSR1(0), 0x8400), key_on(0, 0x1000), LEVELS(ENVX(0), 0x1C00, 0x3800, 0x5400, 0x7000, 0x7700, 0x7E00, 0x7FFF);
    static const struct { int rate, period, step; } slow[] = {{0x28, 2, 7}, {0x2C, 4, 7}, {0x30, 8, 7}, {0x78, 32, 7},
        {0x7C, 64, 7}, {0x7E, 64, 5}, {0x24, 1, 7}};
    for (unsigned i = 0; i < sizeof slow / sizeof slow[0]; i++) {
        reset(), PUT(ADSR1(0), 0x8000 | slow[i].rate << 8), key_on(0, 0x1000), run(1), PUT(ENVX(0), 0x6000);
        run(slow[i].period * 10), EQ(GET(ENVX(0)), 0x6000 + 10 * slow[i].step);
    }

    /* The change to the sustain looks at bits 11-14 only, before the step, and not at a level of 7FFFh */
    reset(), PUT(ADSR1(0), 0x00F5), PUT(ADSR2(0), HOLD << 6), key_on(0, 0x1000), run(4), EQ(s.voice[0].phase, 2);
    PUT(ENVX(0), 0x3000), run(1), EQ(s.voice[0].phase, 2), PUT(ENVX(0), 0xAFFF), run(1), EQ(s.voice[0].phase, 3);
    reset(), PUT(ADSR1(0), 0x000F), PUT(ADSR2(0), HOLD << 6), key_on(0, 0x1000), run(3), EQ(GET(ENVX(0)), 0x7FFF);
    LEVELS(ENVX(0), 0x3FFF, 0x3FFF);
    /* Sustain upwards and downwards */
    PUT(ADSR2(0), 0x0000), LEVELS(ENVX(0), 0x77FF, 0x7FFF, 0x7FFF), PUT(ADSR2(0), 0x40C0), LEVELS(ENVX(0), 0x57FF, 0x2FFF);
    PUT(ADSR2(0), 0xC000), PUT(ENVX(0), 0x4000), LEVELS(ENVX(0), 0x2000, 0x1000);

    /* All voices of one rate step together */
    reset(), PUT(ADSR1(0), 0x4400), PUT(ADSR1(1), 0x4400), key_on(0, 0x1000), run(13), key_on(1, 0x1000);
    for (int i = 0; i < 300; i++) {
        int a = GET(ENVX(0)), b = GET(ENVX(1));
        run(1), EQ(GET(ENVX(0)) - a, GET(ENVX(1)) - b);
    }
}

static void volumes(void)
{
    reset(), PUT(VOLL(5), 0x3FFF), PUT(VOLL(5) + 2, 0x4000), PUT(MVOLL, 0x1234), EQ(GET(VOLXL(5)), 0);
    run(1), EQ(GET(VOLXL(5)), 0x7FFE), EQ(LEVEL(VOLXL(5) + 2), -0x8000), EQ(GET(MVOLXL), 0x2468);

    static const uint32_t where[2][2] = {{VOLL(1), VOLXL(1)}, {MVOLR, MVOLXL + 2}};
    for (int i = 0; i < 2; i++) {
        uint32_t reg = where[i][0], now = where[i][1];
#define FROM(v) (PUT(reg, (v) >> 1 & 0x7FFF), run(1))
        reset(), FROM(0x1000), PUT(reg, 0x8000), LEVELS(now, 0x4800, 0x7FFF, 0x7FFF);       /* up */
        FROM(-0x4000), PUT(reg, 0x8000), LEVELS(now, -0x800, 0x3000);                       /* through zero */
        FROM(0x7000), PUT(reg, 0xA000), LEVELS(now, 0x3000, -0x1000, 0, 0);                 /* down */
        FROM(-0x7000), PUT(reg, 0xA000), LEVELS(now, 0);
        FROM(0x1000), PUT(reg, 0x9000), LEVELS(now, -0x3000, -0x7000, -0x8000, -0x8000);    /* inverted: up is down */
        FROM(-0x7000), PUT(reg, 0xB000), LEVELS(now, -0x3800, 0, 0);                        /* and down is up */
        FROM(0x7000), PUT(reg, 0xB000), LEVELS(now, 0);
        FROM(0x4000), PUT(reg, 0xE000), LEVELS(now, 0x2000, 0x1000);                        /* exponential */
        FROM(-0x4000), PUT(reg, 0xE07F), LEVELS(now, 0);
        FROM(-0x6000), PUT(reg, 0xD000), LEVELS(now, -0x8000);                              /* 6000h itself is still fast */
        FROM(-0x6002), PUT(reg, 0xD000), LEVELS(now, -0x7002);
        FROM(0x4000), PUT(reg, 0x907F), run(100), EQ(GET(now), 0x4000);                     /* never */
        /* Exponential, inverted, downwards stops short of zero; the measured table */
        static const uint16_t stops[][2] = {{0, 0xFFFF}, {0x10, 0xFFE1}, {0x20, 0xFE01}, {0x28, 0xF801}, {0x2C, 0xF001},
            {0x2D, 0xEDB7}, {0x2E, 0xEAAB}, {0x2F, 0xE667}, {0x30, 0xF001}, {0x34, 0xF001}};
        for (unsigned k = 0; k < sizeof stops / sizeof stops[0]; k++)
            FROM(-0x8000), PUT(reg, 0xF000 | stops[k][0]), run(60000), EQ(GET(now), stops[k][1]);
#undef FROM
    }
}

static void mixer(void)
{
    /* 1000h * 7FFFh >> 14 = 8191, / 2 = 4095; * 7FFEh >> 15 = 4094. The sum's rounding is down */
    reset(), PUT(MVOLL, 0x3FFF), PUT(MVOLR, 0x4000), PUT(AVOLL, 0x7FFF), PUT(AVOLL + 2, 0x7FFF), run(1);
    cd[0] = cd[1] = 0x1000, run(1), EQ(out[0], 0), PUT(ATTR, 0xC001), run(1), EQ(out[0], 4094), EQ(out[1], -4095);
    PUT(ATTR, 0x0001), run(1), EQ(out[0], 4094); /* also while the chip is off or muted */

    /* The way to the reverb needs both bits: 4095 is its input */
    PUT(ATTR, 4), run(1), EQ(s.echo_in[0][s.echo_in_at], 0), PUT(ATTR, 5), run(1), EQ(s.echo_in[0][s.echo_in_at], 4095);
    PUT(ATTR, 1), run(1), EQ(s.echo_in[0][s.echo_in_at], 0);

    /* A steady voice: 1201 + 5740 + 1217 - 1 = 8157, / 2 = 4078; * 7FFFh >> 15 = 4077; * 7FFEh >> 14 = 8153, 4076; 4075 */
    reset(), block(0x1000, 0, 0, 7, 0x11), PUT(MVOLL, 0x3FFF);
    for (unsigned n = 0; n < 24; n++) PUT(VOLL(n), 0x3FFF), PUT(SSA(n), 0x200), PUT(ADSR1(n), 0x7F0F);
    PUT(KON, 1), run(20), PUT(ENVX(0), 0x7FFF), PUT(ADSR2(0), HOLD << 6), run(1), EQ(s.voice[0].out, 4077), EQ(out[0], 4075);
    EQ(out[1], 0), PUT(ATTR, 0x8000), run(1), EQ(out[0], 0), EQ(s.voice[0].phase >= 2, 1);
    /* 24 voices are limited once, before the main volume */
    PUT(ATTR, 0xC000), PUT(KON, 0xFFFF), PUT(KON + 2, 0xFF), PUT(MVOLL, 0x2000), run(20);
    for (unsigned n = 0; n < 24; n++) PUT(ENVX(n), 0x7FFE);
    run(1), EQ(out[0], 16383);
}

static void noise(void)
{
    reset(), PUT(ATTR, 0xFC00);
    static const int first[] = {1, 3, 7, 0xF, 0x1F, 0x3F, 0x7F, 0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFE};
    for (unsigned i = 0; i < 12; i++) run(1), EQ(s.noise, first[i]);
    int period = 0;
    do run(1), period++; while (s.noise != 0xFFE && period < 70000);
    EQ(period, 65535);
    /* 4 to 7 clocks in 20000h >> shift samples; at shift 14 at these of 8 samples */
    static const char *const at[4] = {"10101010", "11101010", "11101110", "11111110"};
    for (int step = 0; step < 4; step++) {
        reset(), PUT(ATTR, 0xC000 | 14 << 10 | step << 8);
        for (int i = 0; i < 24; i++) {
            int before = s.noise;
            run(1), EQ(s.noise != before, at[step][i % 8] == '1');
        }
        reset(), PUT(ATTR, 0xC000 | 5 << 10 | step << 8);
        int clocks = 0;
        for (int i = 0; i < 0x1000 * 3; i++) {
            int before = s.noise;
            run(1), clocks += s.noise != before;
        }
        EQ(clocks, 3 * (4 + step));
    }
    /* A voice with noise: (level * envelope) >> 15, whatever its pitch and samples are */
    reset(), PUT(ATTR, 0xC000), PUT(NON, 2), FAST_THEN_HOLD(1), key_on(1, 0x1000), run(10), s.noise = 0x8001;
    PUT(ENVX(1), 0x4000), PUT(ADSR2(1), HOLD << 6), run(1), EQ(s.voice[1].out, -16384);
}

static void modulation(void)
{
#define STEP(want) \
    (from = s.voice[1].counter, s.voice[1].ahead = 8, run(1), EQ((s.voice[1].counter - from) & 0xFFF, (want) & 0xFFF))
    int from;
    reset(), block(0x1000, 0, 0, 7, 0x11), PUT(PMON, 3), PUT(PITCH(1), 0x1001), PUT(SSA(1), 0x200), run(8);
    STEP(0x1001); /* a silent voice before it changes nothing */
    PUT(ADSR1(0), 0x7F0F), key_on(0, 0x1000), run(10), PUT(PITCH(1), 0x1000), PUT(ENVX(0), 0x7FFF), PUT(ADSR2(0), HOLD << 6);
    STEP(4605); /* 4077: 4096 * (32768 + 4077, even) >> 15 = 4605.5 */
    PUT(ENVX(0), 0), PUT(PITCH(1), 0xFFFF), STEP(0x3FFF), PUT(PMON, 0), PUT(PITCH(1), 0x4000), STEP(0x3FFF);
    /* A pitch above 7FFFh counts as negative: -4000h * factor, cut to 16 bits, is still above the limit */
    PUT(PMON, 2), PUT(PITCH(1), 0xC000), STEP(0x3FFF);
}

/* One step of the left side as the measured formula has it, on memory that holds different numbers everywhere. */
static int sat(int64_t v) { return (int)((v >>= 1) < -32768 ? -32768 : v > 32767 ? 32767 : v); }
#define P(a, b) ((int64_t)(a) * (b) >> 14)

static uint32_t state = 1;
static uint32_t dice(uint32_t sides)
{
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return state % sides;
}

static void reverb_formula(void)
{
    /* The registers in their order; the addresses are far from each other, so that their order in time does not matter */
    enum { D1, D2, IIR, C1, C2, C3, C4, WALL, A1, A2, SAME, SAME_R, L1, L1_R, L2, L2_R, DSAME, DSAME_R, DIFF, DIFF_R, L3, L3_R,
           L4, L4_R, DDIFF, DDIFF_R, M1, M1_R, M2, M2_R, IN, IN_R };
    for (int round = 0; round < 400; round++) {
        int16_t r[32];
        reset(), PUT(ATTR, 0xC080), PUT(ESA, 0xE000);
        for (int i = 0; i < 32; i++) {
            int address = i == D1 || i == D2 || (i >= SAME && i < IN);
            r[i] = (int16_t)(address ? (i + 1) * 0x40 + (int)dice(8) : dice(6) ? (int)dice(0x10000) - 0x8000 : -0x8000);
            if (i < 2) r[i] = (int16_t)(1 + dice(8));
            PUT(REVERB + (uint32_t)i * 2, r[i]);
        }
        for (int i = 0x38000; i < 0x40000; i++) s.ram[i] = (uint16_t)dice(0x10000);
        const int16_t *m = (const int16_t *)&s.ram[0x38000];
#define M(i) m[(i) * 4]
        int same = sat(P(M(r[DSAME]), r[WALL])), diff = sat(P(M(r[DDIFF_R]), r[WALL]));
        int before = m[r[SAME] * 4 - 1], other = m[r[DIFF] * 4 - 1], k = (0x8000 - r[IIR]) & ~1;
        int64_t keep = P(before, k), keep2 = P(other, k);
        if (r[IIR] == -0x8000) keep = before == -0x8000 ? 0 : -keep, keep2 = other == -0x8000 ? 0 : -keep2;
        same = sat(P(same, r[IIR]) + keep), diff = sat(P(diff, r[IIR]) + keep2);
        int neg1 = r[A1] == -0x8000 ? 0x7FFF : -r[A1], neg2 = r[A2] == -0x8000 ? 0x7FFF : -r[A2];
        int a = M(r[M1] - r[D1]), b = M(r[M2] - r[D2]);
        int one = sat(P(M(r[L1]), r[C1]) + P(M(r[L2]), r[C2]) + P(M(r[L3]), r[C3]) + P(M(r[L4]), r[C4]) + P(a, neg1));
        int two = sat(P(one, r[A1]) + a * 2 + P(b, neg2)), result = sat(P(two, r[A2]) + b * 2);
        run(1);
        EQ(M(r[SAME]), same), EQ(M(r[DIFF]), diff), EQ(M(r[M1]), one), EQ(M(r[M2]), two);
        EQ(s.echo_out[0][s.echo_out_at], result), EQ(s.echo, 0x70000), run(1), EQ(s.echo, 0x70002);
#undef M
    }
}

static void reverb(void)
{
    static const int16_t taps[20] = {-1, 2, -0xA, 0x23, -0x67, 0x10A, -0x268, 0x534, -0xB90, 0x2806,
                                     0x2806, -0xB90, 0x534, -0x268, 0x10A, -0x67, 0x23, -0xA, 2, -1};
    /* Input, same-side reflection, comb 4 steps later, both all-pass filters without volume, 4 steps each. An impulse
     * between two steps of the left side meets only the middle weight of the filter: 4000h * 7FFFh -> 3FFFh, 1FFFh at
     * the reverb; * vLIN -8000h = -1FFFh; that stays through 7FFFh three times, rounded down. Then 12 steps later the
     * output filter: every weight, and the value itself in the middle. 19 + 24 + 19 samples. */
    reset(), PUT(ATTR, 0xC085), PUT(ESA, 0xF000), PUT(AVOLL, 0x7FFF), PUT(EVOLL, 0x4000), PUT(MVOLL, 0x4000);
    static const struct { int reg, value; } set[] = {{0, 1}, {1, 1}, {2, 0x7FFF}, {3, 0x7FFF}, {10, 0x40}, {12, 0x3F}, {18, 0x20},
        {26, 0x80}, {28, 0xC0}, {30, 0x8000}, {11, 0x140}, {19, 0x120}, {27, 0x180}, {29, 0x1C0}};
    for (unsigned i = 0; i < sizeof set / sizeof set[0]; i++) PUT(REVERB + (uint32_t)set[i].reg * 2, set[i].value);
    run(101), cd[0] = 0x4000, run(1), cd[0] = 0;
    for (int n = 1; n < 200; n++) {
        int at = n - 19 - 24, wet = 0;
        if (at == 19) wet = -0x1FFF;
        else if (at >= 0 && at < 40 && at % 2 == 0) wet = -0x1FFF * taps[at / 2] >> 13 >> 1;
        run(1);
        EQ(out[0], -(wet * 0x4000 >> 14 >> 1)); /* the main volume of -8000h inverts it */
        EQ(out[1], 0);
    }
    /* Without the master bit nothing is written, but what is there is heard */
    reset(), PUT(ESA, 0xF000), PUT(EVOLL, 0x7FFF), PUT(MVOLL, 0x4000), PUT(REVERB + 0x38, 1), PUT(REVERB + 0x3C, 0x7FFF);
    for (int i = 0x3C000; i < 0x40000; i++) s.ram[i] = 0x1000;
    run(100), EQ(out[0] < -4000, 1), EQ(s.ram[0x3C010], 0x1000);
    /* The buffer address goes round, and stands still without a valid memory size */
    reset(), PUT(ESA, 0xFFFF), EQ(s.echo, 0x7FFF8), run(2), EQ(s.echo, 0x7FFFA), run(6), EQ(s.echo, 0x7FFF8);
    PUT(RAM_CTRL, 0), run(9), EQ(s.echo, 0x7FFF8);
}

static void captures(void)
{
    reset(), block(0x1000, 0, 0, 7, 0x11);
    PUT(SSA(1), 0x200), PUT(SSA(3), 0x200), PUT(ADSR1(1), 0x7F0F), PUT(ADSR1(3), 0x7F0F), PUT(KON, 10), run(20);
    PUT(ENVX(1), 0x4000), PUT(ENVX(3), 0x2000), cd[0] = 0x123, cd[1] = -0x456, run(1);
    EQ(s.ram[20], 0x123), EQ(s.ram[0x200 + 20], (uint16_t)-0x456), EQ(s.ram[0x400 + 20], 2039), EQ(s.ram[0x600 + 20], 1019);
    EQ(s.ram[21], 0), EQ(s.ram[19], 0);
    reset(), run(255), EQ(GET(STATX) & 0x800, 0), run(1), EQ(GET(STATX) & 0x800, 0x800), run(256), EQ(GET(STATX) & 0x800, 0);
    cd[0] = 7, run(1), EQ(s.ram[0], 7);
    PUT(RAM_CTRL, 0), run(600), EQ(GET(STATX) & 0x800, 0), EQ(s.capture, 2);
}

static void acknowledge(void) { PUT(ATTR, 0xC000), PUT(ATTR, 0xC040); }

static void interrupts(void)
{
    /* The capture buffers: once in 512 samples */
    reset(), PUT(TSA, 0x8000), PUT(IRQA, 0x90), PUT(ATTR, 0xC040), run(64), EQ(rises, 0), run(1), EQ(rises, 1), EQ(level_now, 1);
    EQ(GET(STATX) & 0x40, 0x40), run(512), EQ(rises, 1), acknowledge(), EQ(level_now, 0), EQ(GET(STATX) & 0x40, 0x40);
    run(1), EQ(GET(STATX) & 0x40, 0); /* the status shows it one sample later */
    run(510), EQ(rises, 1), run(1), EQ(rises, 2);
    PUT(ATTR, 0x4040), EQ(level_now, 0), run(600), EQ(rises, 2); /* bit 15 off acknowledges too */

    /* A voice: the start of a block for as long as it is read, the second half while samples 12-15 are */
    for (int half = 0; half < 2; half++) {
        reset(), PUT(TSA, 0x8000), PUT(IRQA, 0x202 + half), PUT(ATTR, 0xC040), PUT(PITCH(0), 0x1000), key_on(0, 0x1000);
        int hits = 0, first = -1;
        for (int j = 0; j < 60; j++) {
            run(1);
            if (!level_now) continue;
            if (hits++ == 0) first = j;
            acknowledge();
        }
        EQ(first, (half ? 7 + 3 : 7) * 4 - 8 - 1), EQ(hits, half ? 4 : 28);
    }
    reset(), PUT(TSA, 0x8000), PUT(IRQA, 0x200), PUT(ATTR, 0xC040), PUT(SSA(0), 0x200), PUT(KON, 1), run(2), EQ(rises, 0);
    run(1), EQ(rises, 1); /* the first look at the header, 4 samples before the attack, also at pitch 0 */

    /* The transfer address: when it is set to it, when it arrives, after each acknowledge */
    reset(), PUT(IRQA, 0x1000), PUT(ATTR, 0xC040), PUT(TSA, 0x1000), EQ(rises, 1), acknowledge(), EQ(rises, 2);
    PUT(TSA, 0x0FFF), acknowledge(), EQ(rises, 2), psx_spu_dma_write(&s, 0), EQ(rises, 2), psx_spu_dma_write(&s, 0), EQ(rises, 3);
    PUT(TSA, 0x0FFF), acknowledge(), PUT(DATA, 1), PUT(DATA, 2), PUT(DATA, 3), PUT(ATTR, 0xC050), run(1), EQ(rises, 3);
    PUT(DATA, 4), PUT(ATTR, 0xC050), run(1), EQ(rises, 4);
    /* A DMA read is 32 halfwords ahead */
    reset(), PUT(IRQA, 0x1008), PUT(TSA, 0x1000), PUT(ATTR, 0xC070), run(1), EQ(rises, 0), run(1), EQ(rises, 1);

    /* The reverb: also at an address where nothing is written because bit 7 is off */
    reset(), PUT(TSA, 0x8000), PUT(ESA, 0xF000), PUT(REVERB + 0x38, 0x100), PUT(REVERB + 0x3A, 0x300), PUT(IRQA, 0xF100);
    PUT(ATTR, 0xC040), run(1), EQ(rises, 1);
    s.irq = 0, acknowledge(), run(2);
}

static void transfers(void)
{
    /* By hand: the halfwords wait for the mode, 24 go in one sample, more than 32 are lost */
    reset(), PUT(TSA, 0x300);
    for (int i = 0; i < 40; i++) PUT(DATA, 0x100 + i);
    run(3), EQ(s.ram[0xC00], 0), PUT(ATTR, 0xC010), EQ(GET(STATX), 0), run(1), EQ(GET(STATX), 0x410), EQ(s.ram[0xC17], 0x117);
    EQ(s.ram[0xC18], 0), run(1), EQ(GET(STATX), 0x10), EQ(s.ram[0xC1F], 0x11F), EQ(s.ram[0xC20], 0), EQ(GET(TSA), 0x300);
    EQ(GET(DATA), 0x127);
    /* Written after the mode they wait, until the mode is written again; the address goes on */
    PUT(DATA, 0x222), run(2), EQ(s.ram[0xC20], 0), PUT(ATTR, 0xC010), run(1), EQ(s.ram[0xC20], 0x222);
    /* The stop mode does not stop them; a DMA mode throws them away */
    PUT(DATA, 0x333), PUT(ATTR, 0xC010), PUT(ATTR, 0xC000), run(1), EQ(s.ram[0xC21], 0x333);
    PUT(DATA, 0x444), PUT(ATTR, 0xC020), PUT(DATA, 0x555), PUT(ATTR, 0xC010), run(2), EQ(s.ram[0xC22], 0);

    /* DMA: the low half first */
    reset(), PUT(TSA, 0x400), PUT(ATTR, 0xC020), run(1), EQ(GET(STATX), 0x2A0);
    for (uint32_t i = 0; i < 100; i++) psx_spu_dma_write(&s, i * 0x10001 + 0x70000);
    EQ(s.ram[0x1000], 0), EQ(s.ram[0x1001], 7), EQ(s.ram[0x10C6], 99), EQ(s.ram[0x10C7], 106);
    PUT(ATTR, 0xC000), run(1), EQ(GET(STATX), 0), PUT(TSA, 0x400), PUT(ATTR, 0xC030), run(1), EQ(GET(STATX), 0x30);
    run(1), EQ(GET(STATX), 0x1B0);
    for (uint32_t i = 0; i < 100; i++) EQ(psx_spu_dma_read(&s), i * 0x10001 + 0x70000);
    /* Round the end of the memory */
    PUT(ATTR, 0xC020), PUT(TSA, 0xFFFF), psx_spu_dma_write(&s, 0x20001), psx_spu_dma_write(&s, 0x40003);
    psx_spu_dma_write(&s, 0x60005), EQ(s.ram[0x3FFFF], 4), EQ(s.ram[0], 5), EQ(s.ram[1], 6);
    /* The low bits of ATTR show a sample later */
    reset(), PUT(ATTR, 0xC00F), EQ(GET(STATX), 0), run(1), EQ(GET(STATX), 0xF);
}

/* Anything into any register: nothing breaks, and the same calls give the same result. */
static void anything(void)
{
    reset();
    for (int i = 0; i < 0x40000; i++) s.ram[i] = (uint16_t)dice(0x10000);
    twin = s;
    for (int i = 0; i < 300000; i++) {
        uint32_t a = 0x1F801C00 + dice(0x400), what = dice(16), v = dice(4) ? dice(0x10000) : dice(2) * 0xFFFF;
        int16_t in[2] = {(int16_t)dice(0x10000), (int16_t)dice(0x10000)}, second[2];
        if (what < 8) {
            if ((a & 0x3FE) == 0x1AA) v |= dice(4) ? 0xC000 : 0;
            psx_spu_write(&s, a, (uint16_t)v), psx_spu_write(&twin, a, (uint16_t)v);
        } else if (what < 9) {
            psx_spu_dma_write(&s, v * 77), psx_spu_dma_write(&twin, v * 77);
        } else if (what < 10) {
            uint32_t word = psx_spu_dma_read(&s);
            if (word != psx_spu_dma_read(&twin)) EQ(0, 1);
        } else {
            psx_spu_sample(&s, in, out), psx_spu_sample(&twin, in, second);
            if (out[0] != second[0] || out[1] != second[1]) EQ(0, 1);
            for (int n = 0; n < 24; n++)
                if (s.voice[n].ahead > 12 || (!s.voice[n].wait && s.voice[n].ahead < 4)) EQ(s.voice[n].ahead, 4);
        }
        if (faults > 20) return;
    }
    EQ(memcmp(&s, &twin, sizeof s), 0);
}

int main(void)
{
    registers();
    adpcm();
    key_timing();
    loops();
    envelopes();
    volumes();
    mixer();
    noise();
    modulation();
    reverb_formula();
    reverb();
    captures();
    interrupts();
    transfers();
    anything();
    printf("spu: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
