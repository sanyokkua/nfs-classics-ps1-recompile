/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The kit's timers (engine/ps1/hw/timers.c) in the place of Beetle's timer.c: the calls its GPU and hw.c make.
 * Built instead of timer.c with -DNFSC_OWN_TIMERS=ON, until play has shown them equal. */
#include "engine/ps1/hw/timers.h"
#include "mednafen/psx/psx.h"
#include "mednafen/psx/irq.h"
#include "mednafen/psx/gpu.h"
#include "mednafen/psx/timer.h"

static PsxTimers timers;
static int32_t last;            /* the time up to which they have run */

static void request(void *user, int timer, int level) { (void)user; IRQ_Assert(IRQ_TIMER_0 + timer, level != 0); }

static int32_t run_to(int32_t ts)
{
    if (ts > last) psx_timers_run(&timers, ts - last);
    last = ts;
    const int64_t next = psx_timers_next(&timers);
    return ts + (int32_t)(next < 1 ? 1 : next > 1 << 20 ? 1 << 20 : next);
}

int32_t TIMER_Update(const int32_t ts) { return run_to(ts); }
void TIMER_ResetTS(void) { last = 0; }
void TIMER_Power(void) { last = 0; timers.irq = request; psx_timers_reset(&timers); }
void TIMER_AddDotClocks(uint32_t count) { psx_timers_dots(&timers, count); }
void TIMER_SetVBlank(bool level) { psx_timers_vblank(&timers, level); }
void TIMER_SetHRetrace(bool level) { psx_timers_hblank(&timers, level); }
void TIMER_ClockHRetrace(void) { }      /* psx_timers_hblank counts the beginning itself */
bool TIMER_DotClockActive(void) { return psx_timers_peek(&timers, 0x1F801104) & 0x100; }

uint16_t TIMER_Read(const int32_t ts, uint32_t address)
{
    run_to(ts);
    return psx_timers_read(&timers, address);
}

void TIMER_Write(const int32_t ts, uint32_t address, uint16_t value)
{
    run_to(ts);
    psx_timers_write(&timers, address, value);
    GPU_WakeFromIdle(true);         /* counter 0 may count dots from now on */
    PSX_SetEventNT(PSX_EVENT_TIMER, run_to(ts));
}
