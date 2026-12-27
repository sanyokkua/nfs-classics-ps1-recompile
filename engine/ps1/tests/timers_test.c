/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The root counters against the rules of the hardware documentation, and large steps against single ones. */
#include "../hw/timers.h"
#include <stdio.h>
#include <string.h>

static int checks, faults;
static PsxTimers t;

/* What irq was called with: the number of calls, of rises, and a hash that depends on the order. */
typedef struct { uint32_t calls, rises, hash; int level[3]; } Log;
static Log seen;

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %llX, expected %llX\n", line, what, (long long)got, (long long)want);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))
#define VALUE(n) (0x1F801100u + (n) * 16u)
#define MODE(n) (0x1F801104u + (n) * 16u)
#define TARGET(n) (0x1F801108u + (n) * 16u)
#define GET(a) psx_timers_peek(&t, a)
#define READ(a) psx_timers_read(&t, a)
#define PUT(a, v) psx_timers_write(&t, a, (uint16_t)(v))
#define RUN(n) psx_timers_run(&t, n)
#define DOTS(n) psx_timers_dots(&t, n)
#define NEXT psx_timers_next(&t)
enum { SYNC = 1, ZRET = 8, CMP = 0x10, OVFL = 0x20, REPT = 0x40, LEVL = 0x80, EXTC = 0x100, DIV8 = 0x200,
       INTF = 0x400, EQUF = 0x800, OVFF = 0x1000 };
#define S(mode) (SYNC | (mode) << 1)

static void line(void *user, int timer, int level)
{
    Log *l = user;
    l->calls++;
    l->rises += level && !l->level[timer];
    l->level[timer] = level;
    l->hash = l->hash * 16777619u + (uint32_t)(timer * 2 + level + 1);
}

static void reset(void)
{
    memset(&seen, 0, sizeof seen);
    t.irq = line, t.user = &seen;
    psx_timers_reset(&t);
}
static void start(int n, int target, int mode) { reset(), PUT(TARGET(n), target), PUT(MODE(n), mode); }

static void registers(void)
{
    memset(&t, 0xFF, sizeof t);
    reset();
    EQ(t.irq == line && t.user == &seen, 1);
    for (unsigned n = 0; n < 3; n++) {
        EQ(GET(VALUE(n)), 0), EQ(GET(TARGET(n)), 0), EQ(GET(MODE(n)), INTF);
        PUT(TARGET(n), 0x1234), PUT(MODE(n), 0xFFFF);
        EQ(GET(MODE(n)), 0x7FF); /* 10 is set by writing; 11 and 12 cannot be written; 13-15 are zero */
        PUT(VALUE(n), 0xABCD);
        EQ(GET(VALUE(n)), 0xABCD), EQ(GET(TARGET(n)), 0x1234);
        PUT(MODE(n), 0), EQ(GET(VALUE(n)), 0); /* a write to the mode clears the value */
    }
    PUT(0x1F801130, 5), PUT(0x1F80110C, 5);
    EQ(READ(0x1F801130), 0), EQ(READ(0x1F801134), 0), EQ(READ(0x1F80110C), 0);
    EQ(seen.calls, 0), EQ(NEXT, INT64_MAX);
}

static void sequence(int lineno, unsigned n, int step, const int *want, int count)
{
    for (int i = 0; i < count; i++, RUN(step)) equal(lineno, "the value in the sequence", GET(VALUE(n)), want[i]);
}
#define SEQUENCE(n, step, ...) \
    sequence(__LINE__, n, step, (const int[]){__VA_ARGS__}, sizeof(const int[]){__VA_ARGS__} / sizeof(int))

static void counting(void)
{
    for (unsigned n = 0; n < 3; n++) {
        start((int)n, 1, ZRET), SEQUENCE(n, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1); /* the example of the documentation */
        start((int)n, 3, ZRET), SEQUENCE(n, 1, 0, 0, 1, 2, 3, 0, 0, 1, 2, 3, 0, 0);
        start((int)n, 3, 0), SEQUENCE(n, 1, 0, 0, 1, 2, 3, 4, 5); /* without bit 3 the target is passed */
        PUT(VALUE(n), 0xFFFE), SEQUENCE(n, 1, 0xFFFE, 0xFFFE, 0xFFFF, 0, 1, 2);
        /* Above the target: once round through FFFFh first */
        start((int)n, 3, ZRET), PUT(VALUE(n), 0xFFFD), SEQUENCE(n, 1, 0xFFFD, 0xFFFD, 0xFFFE, 0xFFFF, 0, 1, 2, 3, 0, 0, 1);
        start((int)n, 3, ZRET), PUT(VALUE(n), 3), SEQUENCE(n, 1, 3, 3, 0, 0, 1);
    }

    /* The measured log: a target of 10 shows 0 twice as long as 1-10, and never 11 */
    int64_t shown[12] = {0};
    start(2, 10, ZRET);
    for (int i = 0; i < 12000; i++, RUN(1)) shown[GET(VALUE(2)) < 11 ? GET(VALUE(2)) : 11]++;
    EQ(shown[0], 2000), EQ(shown[11], 0);
    for (int i = 1; i <= 10; i++) EQ(shown[i], 1000);

    /* CPU/8: the tick comes every eighth cycle whenever the timer was started; 1011 cycles are 126 or 127 ticks */
    start(2, 0, DIV8), RUN(7), EQ(GET(VALUE(2)), 0), RUN(1), EQ(GET(VALUE(2)), 1), RUN(1003), EQ(GET(VALUE(2)), 126);
    reset(), RUN(5), PUT(MODE(2), DIV8), RUN(2), EQ(GET(VALUE(2)), 0), RUN(1), EQ(GET(VALUE(2)), 1);
    RUN(1008), EQ(GET(VALUE(2)), 127);
    start(2, 21168, DIV8 | ZRET | CMP | REPT);
    for (int i = 0; i < 5; i++) EQ(NEXT, 169344), RUN(169344), EQ(seen.rises, i + 1); /* exactly 5 ms */
    start(2, 2, DIV8 | ZRET), SEQUENCE(2, 8, 0, 1, 2, 1, 2);
    RUN(1), EQ(GET(VALUE(2)), 1), start(2, 2, DIV8 | ZRET), RUN(17), EQ(GET(VALUE(2)), 0);
    /* Bit 9 is nothing to timers 0 and 1, bit 8 nothing to timer 2 */
    start(0, 0, DIV8), RUN(11), EQ(GET(VALUE(0)), 10);
    start(1, 0, DIV8), RUN(11), EQ(GET(VALUE(1)), 10);
    start(2, 0, EXTC), RUN(11), EQ(GET(VALUE(2)), 10);

    /* Free running wraps every 10000h */
    start(0, 0, OVFL | REPT), RUN(NEXT), EQ(GET(VALUE(0)), 0xFFFF), EQ(NEXT, 0x10000);
    start(2, 0, OVFL | REPT | DIV8), RUN(NEXT), EQ(NEXT, 0x80000);
    /* Large steps: period 102, starting one cycle after a reset */
    start(1, 100, ZRET), RUN(102000001), EQ(GET(VALUE(1)), 0), RUN(1), EQ(GET(VALUE(1)), 1);
    start(1, 0, 0), RUN(65536000001), EQ(GET(VALUE(1)), 0), RUN(5), EQ(GET(VALUE(1)), 5);
}

static void reached(void)
{
    start(0, 5, 0), RUN(5), EQ(GET(MODE(0)), INTF), RUN(1);
    EQ(GET(MODE(0)), INTF | EQUF), EQ(GET(MODE(0)), INTF | EQUF);
    EQ(READ(MODE(0)), INTF | EQUF), EQ(READ(MODE(0)), INTF); /* cleared by reading */
    RUN(0xFFFF - 6), EQ(GET(MODE(0)), INTF), RUN(1), EQ(READ(MODE(0)), INTF | OVFF);
    RUN(0x10000), EQ(READ(MODE(0)), INTF | OVFF | EQUF);
    start(0, 5, ZRET), RUN(1000000), EQ(READ(MODE(0)), ZRET | INTF | EQUF); /* never at FFFFh */
    EQ(READ(VALUE(0)) <= 5, 1), EQ(READ(TARGET(0)), 5);
}

static void interrupts(void)
{
    /* Pulse, repeated: at the target, then every T + 2; bit 10 stays set */
    start(1, 5, ZRET | CMP | REPT), EQ(NEXT, 6), RUN(5), EQ(seen.calls, 0), RUN(1), EQ(seen.calls, 2), EQ(seen.rises, 1);
    EQ(NEXT, 7), EQ(GET(MODE(1)) & INTF, INTF), RUN(70), EQ(seen.rises, 11), EQ(seen.level[1], 0);
    /* One-shot: once, the counter runs on, a write to the mode allows another */
    start(1, 5, ZRET | CMP), RUN(1000), EQ(seen.rises, 1), EQ(NEXT, INT64_MAX), EQ(GET(MODE(1)) & EQUF, EQUF);
    PUT(MODE(1), ZRET | CMP), EQ(NEXT, 6), RUN(1000), EQ(seen.rises, 2);
    PUT(VALUE(1), 0), EQ(NEXT, 6), RUN(1000), EQ(seen.rises, 3); /* so does one to the value */
    /* One-shot with both conditions: only the first */
    start(1, 5, CMP | OVFL), RUN(200000), EQ(seen.rises, 1);
    start(1, 5, CMP | OVFL | REPT), RUN(6 + 0x20000), EQ(seen.rises, 5);
    start(1, 5, OVFL | REPT), EQ(NEXT, 0x10000), RUN(0x10000), EQ(seen.rises, 1);
    start(1, 0xFFFF, CMP | OVFL | REPT), RUN(0x10000), EQ(seen.rises, 1); /* both at once are one */
    start(1, 5, OVFL | REPT | ZRET), EQ(NEXT, INT64_MAX), RUN(1000000), EQ(seen.calls, 0); /* FFFFh is never reached */
    start(1, 5, REPT | ZRET), EQ(NEXT, INT64_MAX), RUN(1000), EQ(seen.calls, 0);

    /* Toggle, repeated: every second one is a request */
    start(2, 5, ZRET | CMP | REPT | LEVL), RUN(6), EQ(seen.level[2], 1), EQ(GET(MODE(2)) & INTF, 0);
    RUN(7), EQ(seen.level[2], 0), EQ(GET(MODE(2)) & INTF, INTF), RUN(14), EQ(seen.calls, 4), EQ(seen.rises, 2);
    /* Toggle, one-shot: stays active until the mode is written */
    start(2, 5, ZRET | CMP | LEVL), RUN(1000), EQ(seen.calls, 1), EQ(GET(MODE(2)) & INTF, 0);
    PUT(MODE(2), ZRET | CMP | LEVL), EQ(seen.calls, 2), EQ(seen.level[2], 0), EQ(GET(MODE(2)) & INTF, INTF);

    /* A written value is compared after its two cycles */
    start(0, 9, CMP), PUT(VALUE(0), 9), EQ(seen.calls, 0), EQ(NEXT, 1), RUN(1), EQ(seen.rises, 1);
    /* Target 0 repeats every T + 2 = 2 cycles */
    start(0, 0, ZRET | CMP | REPT), RUN(2), EQ(seen.rises, 1), RUN(10), EQ(seen.rises, 6), EQ(GET(VALUE(0)), 0);

    /* Two timers in one step: in the order of time, and by number at the same time */
    start(0, 9, ZRET | CMP), PUT(TARGET(2), 5), PUT(MODE(2), CMP), RUN(100);
    uint32_t hash = seen.hash;
    reset(), line(&seen, 2, 1), line(&seen, 2, 0), line(&seen, 0, 1), line(&seen, 0, 0), EQ(hash, seen.hash);

    start(0, 5, CMP), t.irq = 0, RUN(100), PUT(MODE(0), 0), EQ(GET(MODE(0)), INTF | EQUF);
}

static void synchronization(void)
{
    static void (*const blank[2])(PsxTimers *, int) = {psx_timers_hblank, psx_timers_vblank};
    for (unsigned n = 0; n < 2; n++) {
        start((int)n, 0, S(0)), RUN(11), EQ(GET(VALUE(n)), 10); /* 0: pause during the blank */
        blank[n](&t, 1), RUN(100), EQ(GET(VALUE(n)), 10), EQ(NEXT, INT64_MAX);
        blank[n](&t, 0), RUN(5), EQ(GET(VALUE(n)), 15);

        start((int)n, 0, S(1)), RUN(11), blank[n](&t, 1), RUN(5), EQ(GET(VALUE(n)), 15); /* 1: to 0 at its end */
        blank[n](&t, 0), EQ(GET(VALUE(n)), 0), RUN(5), EQ(GET(VALUE(n)), 5);
        blank[n](&t, 0), EQ(GET(VALUE(n)), 5); /* no change of the blank, no reset */

        start((int)n, 0, S(2)), RUN(100), EQ(GET(VALUE(n)), 0); /* 2: only during the blank, 0 outside */
        blank[n](&t, 1), RUN(20), EQ(GET(VALUE(n)), 20), blank[n](&t, 0), RUN(20), EQ(GET(VALUE(n)), 0);

        start((int)n, 0, S(3)), RUN(100), blank[n](&t, 1), RUN(9), EQ(GET(VALUE(n)), 0); /* 3: wait for one blank */
        blank[n](&t, 0), RUN(11), EQ(GET(VALUE(n)), 10);
        blank[n](&t, 1), RUN(5), blank[n](&t, 0), RUN(5), EQ(GET(VALUE(n)), 20);
        PUT(MODE(n), S(3)), RUN(50), EQ(GET(VALUE(n)), 0); /* the mode written again waits again */

        blank[!n](&t, 1), blank[!n](&t, 0), RUN(50), EQ(GET(VALUE(n)), 0); /* the other blank is not looked at */
        start((int)n, 0, 2 << 1), blank[n](&t, 1), blank[n](&t, 0), RUN(11), EQ(GET(VALUE(n)), 10); /* bit 0 off */
    }
    for (int mode = 0; mode < 4; mode++) {
        int stopped = mode == 0 || mode == 3;
        start(2, 50, S(mode) | CMP), EQ(NEXT == INT64_MAX, stopped);
        psx_timers_hblank(&t, 1), psx_timers_vblank(&t, 1), psx_timers_hblank(&t, 0), psx_timers_vblank(&t, 0);
        RUN(101), EQ(GET(VALUE(2)), stopped ? 0 : 100);
        PUT(VALUE(2), 7), RUN(101), EQ(GET(VALUE(2)), stopped ? 7 : 107);
    }
}

static void outside_clocks(void)
{
    start(0, 0, EXTC), RUN(1000), EQ(GET(VALUE(0)), 0), DOTS(1000), EQ(GET(VALUE(0)), 1000);
    start(0, 0, 0), DOTS(1000), EQ(GET(VALUE(0)), 0);
    start(0, 0, EXTC | S(0)), DOTS(10), psx_timers_hblank(&t, 1), DOTS(10), EQ(GET(VALUE(0)), 10);
    start(0, 100, EXTC | ZRET | CMP | REPT), EQ(NEXT, INT64_MAX);
    DOTS(100), EQ(GET(VALUE(0)), 100), EQ(seen.rises, 1), RUN(1), EQ(GET(VALUE(0)), 0);
    DOTS(1000000), EQ(seen.rises, 10001);
    start(0, 7, EXTC | ZRET), DOTS(7000000003), EQ(GET(VALUE(0)), 3), EQ(GET(MODE(0)) & EQUF, EQUF);
    start(0, 0, EXTC | ZRET | CMP | REPT), DOTS(5), EQ(seen.rises, 5);

    /* Timer 1 counts the beginnings of the horizontal blank */
    start(1, 263, EXTC | CMP);
    psx_timers_hblank(&t, 1), EQ(GET(VALUE(1)), 1), psx_timers_hblank(&t, 1), psx_timers_hblank(&t, 0);
    EQ(GET(VALUE(1)), 1), RUN(1000), DOTS(1000), EQ(GET(VALUE(1)), 1);
    for (int i = 1; i < 263; i++) EQ(seen.calls, 0), psx_timers_hblank(&t, 1), psx_timers_hblank(&t, 0);
    EQ(GET(VALUE(1)), 263), EQ(seen.rises, 1);
    start(1, 0, EXTC | S(0)), psx_timers_vblank(&t, 1), psx_timers_hblank(&t, 1), EQ(GET(VALUE(1)), 0);
}

static uint32_t state = 1;
static uint32_t dice(uint32_t sides)
{
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return state % sides;
}

/* The same history twice, once in the largest steps and once in single ones. */
static void large_against_single(void)
{
    static const uint32_t addresses[] = {0, 4, 4, 4, 8, 8};
    for (int round = 0; round < 3000; round++) {
        PsxTimers big = {0}, one;
        Log big_log = {0}, one_log = {0};
        big.irq = line, one = big, big.user = &big_log, one.user = &one_log;
        for (int event = 0; event < 40; event++) {
            uint32_t a = 0x1F801100 + dice(3) * 16 + addresses[dice(6)], what = dice(10);
            uint16_t v = (uint16_t)(dice(3) ? dice((a & 15) == 4 ? 0x400 : 12) : dice(2) ? dice(0x10000) : 0xFFFF - dice(9));
            int64_t n = dice(3) ? dice(40) : dice(20) ? dice(3000) : dice(200000);
            if (what < 4) {
                psx_timers_write(&big, a, v), psx_timers_write(&one, a, v);
            } else if (what < 5) {
                EQ(psx_timers_read(&big, a), psx_timers_read(&one, a));
            } else if (what < 6) {
                psx_timers_hblank(&big, v & 1), psx_timers_hblank(&one, v & 1);
            } else if (what < 7) {
                psx_timers_vblank(&big, v & 1), psx_timers_vblank(&one, v & 1);
            } else if (what < 8) {
                psx_timers_dots(&big, n);
                while (n-- > 0) psx_timers_dots(&one, 1);
            } else {
                int64_t next = psx_timers_next(&big), first = INT64_MAX;
                uint32_t calls = one_log.calls;
                psx_timers_run(&big, n);
                for (int64_t i = 1; i <= n; i++) {
                    psx_timers_run(&one, 1);
                    if (one_log.calls != calls && first == INT64_MAX) first = i;
                }
                EQ(first, next <= n ? next : INT64_MAX);
            }
            EQ(memcmp(big.timer, one.timer, sizeof big.timer), 0);
            EQ(big.phase, one.phase);
            EQ(memcmp(&big_log, &one_log, sizeof big_log), 0);
        }
        if (faults > 20) return;
    }
}

int main(void)
{
    registers();
    counting();
    reached();
    interrupts();
    synchronization();
    outside_clocks();
    large_against_single();
    printf("timers: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
