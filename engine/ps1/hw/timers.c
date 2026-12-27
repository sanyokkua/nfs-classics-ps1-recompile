/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "timers.h"

/* mode bits */
#define SYNC 0x0001u
#define SYNC_MODE(mode) ((mode) >> 1 & 3)
#define TO_TARGET 0x0008u /* back to 0 after the target instead of after FFFFh */
#define IRQ_TARGET 0x0010u
#define IRQ_FFFF 0x0020u
#define REPEAT 0x0040u
#define TOGGLE 0x0080u
#define EXTERNAL 0x0100u /* timer 0: dot clock, timer 1: horizontal blanks */
#define DIVIDE 0x0200u   /* timer 2: CPU clock / 8 */
#define NO_REQUEST 0x0400u
#define AT_TARGET 0x0800u
#define AT_FFFF 0x1000u
#define WRITABLE 0x03FFu

/* Where the documentation is silent or disagrees with itself: the choice made, 1 or 0. */
enum {
    SYNC_AT_BLANK_END = 1,     /* sync modes 1 and 3 act when the blank ends; 0: when it begins */
    VALUE_WRITE_REARMS = 1,    /* writing the value allows a one-shot timer another interrupt; 0: only the mode does */
    MODE_WRITE_CLEARS_REACHED = 0,
    MODE_WRITE_RESTARTS_DIVIDER = 0
};

static int external(const PsxTimers *t, int n) { return n < 2 && t->timer[n].mode & EXTERNAL; }

static int paused(const PsxTimers *t, int n)
{
    const PsxTimer *c = &t->timer[n];
    int blank = n ? t->vblank : t->hblank, sync = SYNC_MODE(c->mode);
    if (!(c->mode & SYNC)) return 0;
    if (n == 2) return sync == 0 || sync == 3;
    return sync == 0 ? blank : sync == 1 ? 0 : sync == 2 ? !blank : !c->released;
}

/* ---- counting: these return 1 when an interrupt is due ---- */

static int compare(PsxTimer *c)
{
    unsigned enabled = 0;
    if (c->value == c->target) {
        c->reached |= AT_TARGET;
        enabled |= c->mode & IRQ_TARGET;
        c->wrap = (c->mode & TO_TARGET) != 0;
    }
    if (c->value == 0xFFFF) {
        c->reached |= AT_FFFF;
        enabled |= c->mode & IRQ_FFFF;
    }
    return enabled && !c->spent;
}

/* Clock ticks from the value to the next time it is goal, 1-10000h. */
static int64_t distance(const PsxTimer *c, uint16_t goal) { return (uint16_t)(goal - c->value - 1) + 1; }

/* Counts to the next value worth a comparison, or as far as the ticks last; takes the ticks used off *ticks. */
static int count(PsxTimer *c, int64_t *ticks)
{
    int64_t target = distance(c, c->target), top = distance(c, 0xFFFF), step = target < top ? target : top;
    if (c->mode & TO_TARGET && c->target == 0 && c->value == 0) { /* cannot leave 0, reaches it again each tick */
        --*ticks;
        return compare(c);
    }
    if (*ticks < step) {
        c->value = (uint16_t)(c->value + *ticks);
        *ticks = 0;
        return 0;
    }
    c->value = (uint16_t)(c->value + step);
    *ticks -= step;
    return compare(c);
}

/* The next stretch of CPU cycles for a counter that is not paused; takes the cycles used off *cycles. */
static int stretch(PsxTimer *c, int outside, int divide, int *phase, int64_t *cycles)
{
    if (c->wrap || c->hold) {
        int due = 0;
        if (c->wrap) {
            c->value = 0;
            c->wrap = 0;
            c->hold = c->target != 0; /* 0 is seen for two cycles: a target of T repeats every T + 2 */
        } else {
            c->hold = 0;
            due = c->check && compare(c);
            c->check = 0;
        }
        --*cycles;
        *phase = (*phase + 1) & 7;
        return due;
    }
    if (outside) {
        *cycles = 0;
        return 0;
    }
    if (!divide) return count(c, cycles);

    int64_t ticks = (*phase + *cycles) / 8, left = ticks;
    if (!ticks) {
        *phase += (int)*cycles;
        *cycles = 0;
        return 0;
    }
    int due = count(c, &left);
    *cycles -= (ticks - left) * 8 - *phase;
    *phase = 0;
    return due;
}

/* 1 if the counter has just reached its target and going round to it again changes nothing. */
static int idle_laps(const PsxTimer *c)
{
    unsigned irq = c->mode & (c->target == 0xFFFF ? IRQ_TARGET | IRQ_FFFF : IRQ_TARGET);
    return c->wrap && c->value == c->target && c->reached & AT_TARGET && (!irq || c->spent);
}

static void interrupt(PsxTimers *t, int n)
{
    PsxTimer *c = &t->timer[n];
    c->spent = !(c->mode & REPEAT);
    if (c->mode & TOGGLE) {
        c->request ^= 1;
        if (t->irq) t->irq(t->user, n, c->request);
    } else if (t->irq) {
        t->irq(t->user, n, 1);
        t->irq(t->user, n, 0);
    }
}

/* ---- time ---- */

void psx_timers_run(PsxTimers *t, int64_t cycles)
{
    while (cycles > 0) {
        /* All three go to the next interrupt together, so that interrupts of different timers keep their order. */
        int64_t step = psx_timers_next(t);
        if (step > cycles) step = cycles;
        for (int n = 0; n < 3; n++) {
            PsxTimer *c = &t->timer[n];
            int phase = t->phase, divide = n == 2 && c->mode & DIVIDE;
            if (paused(t, n)) continue;
            for (int64_t left = step; left > 0;) {
                if (idle_laps(c) && !external(t, n) && (!divide || phase == 0)) {
                    left %= divide ? 8 * (c->target ? c->target : 1) : c->target + 2;
                    if (!left) break;
                }
                if (stretch(c, external(t, n), divide, &phase, &left)) interrupt(t, n);
            }
        }
        t->phase = (uint8_t)((t->phase + step) & 7);
        cycles -= step;
    }
}

int64_t psx_timers_next(const PsxTimers *t)
{
    int64_t next = INT64_MAX;
    for (int n = 0; n < 3; n++) {
        PsxTimer c = t->timer[n];
        const int64_t plenty = 1 << 24; /* more than one round at CPU/8 */
        int64_t left = plenty;
        int phase = t->phase;
        if (paused(t, n) || c.spent || !(c.mode & (IRQ_TARGET | IRQ_FFFF))) continue;
        /* At most: the wait after a write, the target, the way back to 0 (2), FFFFh, the target again. */
        for (int i = 0; i < 8 && left > 0; i++) {
            if (!stretch(&c, external(t, n), n == 2 && c.mode & DIVIDE, &phase, &left)) continue;
            if (plenty - left < next) next = plenty - left;
            break;
        }
    }
    return next;
}

/* Ticks of the dot clock or the horizontal blank. They are longer than the two CPU cycles a wait can take, so a wait
 * that the CPU cycles have not finished yet is over at the next tick. */
static void outside_ticks(PsxTimers *t, int n, int64_t ticks)
{
    PsxTimer *c = &t->timer[n];
    if (!external(t, n) || paused(t, n)) return;
    while (ticks > 0) {
        if (idle_laps(c)) {
            ticks %= c->target ? c->target : 1;
            if (!ticks) return;
        }
        if (c->hold && c->check && compare(c)) interrupt(t, n);
        c->hold = c->check = 0;
        if (c->wrap) c->value = 0;
        c->wrap = 0;
        if (count(c, &ticks)) interrupt(t, n);
    }
}

void psx_timers_dots(PsxTimers *t, int64_t dots) { outside_ticks(t, 0, dots); }

static void to_zero(PsxTimer *c) { c->value = 0, c->wrap = c->hold = c->check = 0; }

static void blank_edge(PsxTimer *c, int level)
{
    int sync = SYNC_MODE(c->mode), acts = level != SYNC_AT_BLANK_END;
    if (!(c->mode & SYNC)) return;
    if (sync == 2 || (sync == 1 && acts)) to_zero(c);
    if (sync == 3 && acts) c->released = 1;
}

void psx_timers_hblank(PsxTimers *t, int level)
{
    level = level != 0;
    if (level == t->hblank) return;
    t->hblank = (uint8_t)level;
    blank_edge(&t->timer[0], level);
    if (level) outside_ticks(t, 1, 1);
}

void psx_timers_vblank(PsxTimers *t, int level)
{
    level = level != 0;
    if (level == t->vblank) return;
    t->vblank = (uint8_t)level;
    blank_edge(&t->timer[1], level);
}

/* ---- registers ---- */

void psx_timers_reset(PsxTimers *t)
{
    PsxTimers zero = {.irq = t->irq, .user = t->user};
    *t = zero;
}

uint32_t psx_timers_peek(const PsxTimers *t, uint32_t address)
{
    unsigned n = address >> 4 & 3;
    if (n == 3) return 0;
    const PsxTimer *c = &t->timer[n];
    switch (address & 15) {
    case 0: return c->value;
    case 4: return c->mode | c->reached | (c->request ? 0 : NO_REQUEST);
    case 8: return c->target;
    }
    return 0;
}

uint16_t psx_timers_read(PsxTimers *t, uint32_t address)
{
    uint16_t v = (uint16_t)psx_timers_peek(t, address);
    if ((address & 15) == 4 && (address >> 4 & 3) != 3) t->timer[address >> 4 & 3].reached = 0;
    return v;
}

void psx_timers_write(PsxTimers *t, uint32_t address, uint16_t value)
{
    int n = (int)(address >> 4 & 3);
    if (n == 3) return;
    PsxTimer *c = &t->timer[n];
    switch (address & 15) {
    case 0:
        to_zero(c);
        c->value = value;
        c->hold = c->check = 1;
        if (VALUE_WRITE_REARMS) c->spent = 0;
        break;
    case 4:
        to_zero(c);
        c->mode = value & WRITABLE;
        c->hold = 1;
        c->spent = c->released = 0;
        if (MODE_WRITE_CLEARS_REACHED) c->reached = 0;
        if (MODE_WRITE_RESTARTS_DIVIDER && n == 2) t->phase = 0;
        if (c->request && t->irq) t->irq(t->user, n, 0);
        c->request = 0;
        break;
    case 8:
        c->target = value;
        break;
    }
}
