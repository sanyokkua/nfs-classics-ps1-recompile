/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's three root counters (timers), 1F801100h-1F80112Fh.
 * Written from hardware documentation. Time comes only from the calls below, so the same calls always give the same
 * result, and one call with a large count is the same as many calls with small ones. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PsxTimer {
    uint16_t value, target;
    uint16_t mode;     /* bits 0-9 as written */
    uint16_t reached;  /* mode bits 11 (target) and 12 (FFFFh) */
    uint8_t request;   /* 1 while the interrupt line is active (mode bit 10 is the inverse); toggle mode only */
    uint8_t spent;     /* one-shot: the interrupt has happened */
    uint8_t released;  /* synchronization mode 3: the blank has been seen, the counter runs */
    uint8_t wrap;      /* the target was reached: 0 follows one CPU cycle later */
    uint8_t hold;      /* the value stays for one CPU cycle more */
    uint8_t check;     /* after the hold, compare the value that was written */
} PsxTimer;

typedef struct PsxTimers {
    PsxTimer timer[3];
    uint8_t phase; /* CPU cycles since the last CPU/8 tick, 0-7; never stops */
    uint8_t hblank, vblank;

    /* The interrupt request line of timer n, may be null. Pulse mode: called twice at once, level 1 then 0, for each
     * interrupt. Toggle mode: called with the new level at each change, also with 0 when a write to the mode ends
     * the request. The interrupt controller takes the change from 0 to 1. Must not call the functions below. */
    void (*irq)(void *user, int timer, int level);
    void *user;
} PsxTimers;

/* Everything to 0 except irq and user; irq is not called. */
void psx_timers_reset(PsxTimers *t);

void psx_timers_run(PsxTimers *t, int64_t cycles); /* CPU cycles (33.8688 MHz) pass */
void psx_timers_dots(PsxTimers *t, int64_t dots);  /* dot clocks pass (counted by the GPU side) */
void psx_timers_hblank(PsxTimers *t, int level);   /* the horizontal blank begins (1) or ends (0) */
void psx_timers_vblank(PsxTimers *t, int level);   /* the vertical blank begins (1) or ends (0) */

/* address: 1F801100h + timer * 10h + 0 (value), 4 (mode) or 8 (target); anything else reads 0 and ignores writes.
 * Reading the mode clears its reached bits (11 and 12); peek does not. */
uint16_t psx_timers_read(PsxTimers *t, uint32_t address);
uint32_t psx_timers_peek(const PsxTimers *t, uint32_t address);
void psx_timers_write(PsxTimers *t, uint32_t address, uint16_t value);

/* CPU cycles (at least 1) until psx_timers_run next calls irq, if no other call comes between; INT64_MAX for never.
 * In toggle mode that includes the calls that end a request. */
int64_t psx_timers_next(const PsxTimers *t);

#ifdef __cplusplus
}
#endif
