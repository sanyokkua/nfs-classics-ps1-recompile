/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The PlayStation without its CPU (runtime/psx_hw.h) on top of the vendored Beetle PSX devices: the event list,
 * time conversion, the I/O map, frame and audio output, pads and memory cards, and the GTE entry points.
 * The event list and the I/O decode follow Beetle PSX's libretro.c (GPL-2.0-or-later).
 *
 * Time: Beetle devices count in int32 timestamps that start at 0 each frame. ts_base is the CPU cycle of
 * timestamp 0, so ts = cycles - ts_base. At each frame end (the GPU's PSX_RequestMLExit() near vblank) every device
 * is brought to that timestamp, their counters are rebased (*_ResetTS) and ts_base moves forward with them, so
 * timestamps stay below ~1.2 million. */
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

#include "psx_hw.h"
#include "psx_rec.h"
#include "bios/psx_bios_hooks.h"

#include "mednafen/psx/psx.h"
#include "mednafen/psx/cdc.h"
#include "mednafen/psx/dma.h"
#include "mednafen/psx/frontio.h"
#include "mednafen/psx/gpu.h"
#include "mednafen/psx/gte.h"
#include "mednafen/psx/irq.h"
#include "mednafen/psx/mdec.h"
#include "mednafen/psx/sio.h"
#include "mednafen/psx/spu.h"
#include "mednafen/psx/timer.h"
#include "mednafen/cdrom/cdromif.h"
#include <streams/file_stream.h>

#define SURFACE_W 700          /* widest scanout line (640-dot mode plus overscan), as Beetle's frontend */
#define SURFACE_H 480          /* NTSC interlaced */
#define CARD_SAVE_DELAY ((int64_t)PSX_CPU_HZ * 2)   /* write a card file after 2 s without new writes */

/* ---- state shared with the vendored code ---- */
PS_CDC *PSX_CDC;
FrontIO *PSX_FIO;
MultiAccessSizeMem *MainRAM;

extern enum dither_mode psx_gpu_dither_mode;   /* beetle_env.c */

static int irq_line;
static bool cpu_halted;
static CDIF *disc;
static MDFN_Surface *surface;
static int32_t line_widths[SURFACE_H];
static EmulateSpecStruct espec;
static uint8_t pad_data[40];   /* FrontIO's input record (frontio.c): buttons, then uint32 axis magnitudes */
static int pad_type = -1;      /* the device in port 0: 0 gamepad, 1 dualshock, 2 negcon */
static uint32_t sys_control[9];
static uint32_t biu;
static int pending_shift = -1;
static int dither_on = 1;
static char *card_path[2];
uint64_t hw_display_flips;
uint64_t hw_fields;
int64_t hw_field_end_cycles;
static uint64_t card_dirty[2];
static int64_t card_quiet[2];
static volatile int card_bios_dirty[2];   /* the HLE BIOS edited the card image in place */

/* The HLE BIOS's card functions write the same 128 KB image the SIO card device owns; this marks it for saving. */
static void card_bios_flush(int port, uint32_t offset, uint32_t size)
{
    (void)offset; (void)size;
    if (port >= 0 && port < 2) card_bios_dirty[port] = 1;
}

/* ---- time ---- */
static int64_t ts_base;          /* CPU cycle of Beetle timestamp 0 */
static int32_t done_ts;          /* every event up to here has run */
static bool frame_done;          /* the GPU asked for the frame to end */

/* ---- event list (libretro.c): sorted by time between two sentinels ---- */
typedef struct Event { int which; int32_t time; struct Event *prev, *next; } Event;
static Event events[PSX_EVENT__COUNT];
static uint32_t virtual_events;   /* devices with nothing to do: the CPU need not stop for them */

static void event_reset(void)
{
    virtual_events = 0;
    for (int i = 0; i < PSX_EVENT__COUNT; i++) {
        events[i].which = i;
        events[i].time = i == PSX_EVENT__SYNFIRST ? INT32_MIN : i == PSX_EVENT__SYNLAST ? INT32_MAX : PSX_EVENT_MAXTS;
        events[i].prev = i > 0 ? &events[i - 1] : NULL;
        events[i].next = i < PSX_EVENT__COUNT - 1 ? &events[i + 1] : NULL;
    }
}

static int32_t first_real_event(void)
{
    Event *e = events[PSX_EVENT__SYNFIRST].next;
    while (virtual_events & (1u << e->which)) e = e->next;
    return e->time;
}

/* Moves an event; among equal times it goes after the earlier ones when moving earlier and before the later
 * ones when moving later, as in libretro.c, so devices run in the same order. */
void PSX_SetEventNT(const int type, const int32_t t)
{
    Event *e = &events[type], *fe = e;
    if (t == e->time) return;
    if (t >= e->prev->time && t <= e->next->time) { e->time = t; return; }
    e->prev->next = e->next;
    e->next->prev = e->prev;
    if (t < e->time) {
        do fe = fe->prev; while (t < fe->time);
        e->prev = fe; e->next = fe->next;            /* after fe */
    } else {
        do fe = fe->next; while (t > fe->time);
        e->prev = fe->prev; e->next = fe;            /* before fe */
    }
    e->prev->next = e;
    e->next->prev = e;
    e->time = t;
}

bool PSX_AnyEventVirtual(void) { return virtual_events != 0; }

void PSX_EventVirtual(const int type, bool virt)
{
    if (virt) virtual_events |= 1u << type;
    else virtual_events &= ~(1u << type);
}

/* Every event at or before done_ts has already run when the CPU side touches a device, so only the devices'
 * own catch-up remains (the from_cpu walk in libretro.c finds nothing to do here). */
void PSX_WakeVirtual(bool from_cpu)
{
    (void)from_cpu;
    if (!virtual_events) return;
    DMA_WakeVirtual();   /* DMA first: its update carries the GPU's state along */
    GPU_WakeVirtual();
}

int32_t CPU_LastEventCheckTS(void) { return done_ts; }

void PSX_RequestMLExit(void) { frame_done = true; }
void PSX_SetDMACycleSteal(unsigned stealage) { (void)stealage; }   /* the recompiled CPU has no bus timing */

void ForceEventUpdates(const int32_t ts)
{
    PSX_SetEventNT(PSX_EVENT_GPU, GPU_Update(ts));
    PSX_SetEventNT(PSX_EVENT_CDC, PS_CDC_Update(PSX_CDC, ts));
    PSX_SetEventNT(PSX_EVENT_TIMER, TIMER_Update(ts));
    PSX_SetEventNT(PSX_EVENT_DMA, DMA_Update(ts));
    PSX_SetEventNT(PSX_EVENT_FIO, FrontIO_Update(PSX_FIO, ts));
}

static void run_event(Event *e)
{
    const bool virt = (virtual_events >> e->which) & 1;
    int32_t nt;
    switch (e->which) {
    case PSX_EVENT_GPU:   nt = virt ? GPU_VirtualAdvance(e->time) : GPU_Update(e->time); break;
    case PSX_EVENT_CDC:   nt = PS_CDC_Update(PSX_CDC, e->time); break;
    case PSX_EVENT_TIMER: nt = TIMER_Update(e->time); break;
    case PSX_EVENT_DMA:   nt = virt ? DMA_VirtualAdvance(e->time) : DMA_Update(e->time); break;
    case PSX_EVENT_FIO:   nt = FrontIO_Update(PSX_FIO, e->time); break;
    default: abort();
    }
    PSX_SetEventNT(e->which, nt);
}

/* PRNG of libretro.c, for the devices' randomised details. */
static struct { uint32_t x, y, z, c; uint64_t lcgo; } prng;
uint32_t PSX_GetRandU32(uint32_t mina, uint32_t maxa)
{
    const uint32_t range_m1 = maxa - mina;
    uint32_t mask = range_m1, tmp;
    mask |= mask >> 1; mask |= mask >> 2; mask |= mask >> 4; mask |= mask >> 8; mask |= mask >> 16;
    do {
        uint64_t t = 4294584393ULL * prng.z + prng.c;
        prng.x = 314527869 * prng.x + 1234567;
        prng.y ^= prng.y << 5; prng.y ^= prng.y >> 7; prng.y ^= prng.y << 22;
        prng.c = (uint32_t)(t >> 32);
        prng.z = (uint32_t)t;
        prng.lcgo = 19073486328125ULL * prng.lcgo + 1;
        tmp = ((prng.x + prng.y + prng.z) ^ (uint32_t)(prng.lcgo >> 16)) & mask;
    } while (tmp > range_m1);
    return tmp + mina;
}

/* ---- CPU hooks called by the devices ---- */
void CPU_AssertIRQ(unsigned which, bool asserted) { if (which == 0) irq_line = asserted; }
void CPU_SetHalt(bool status) { cpu_halted = status; }

/* ---- intro movies (2026-12-08) ----
 * A movie is playing while the game writes MDEC commands (0x1F801820): every movie frame starts with one. With the
 * intro skip on, the game's own skip button (hw_set_intro_skip) is pressed for 4 fields in every 8 while a movie plays (NFS II ignores presses of 2-3 fields),
 * until the first time no movie has played for 20 seconds after one did (the boot movies are over: the title screen;
 * NFS5 starts its INTRO movie 628 fields after the EA logo).
 * Later movies (attract mode, endings) play as usual. */
static uint64_t mdec_field;   /* field of the last MDEC command, + 1 (0: none yet) */
static uint16_t intro_bits;
static int intro_over;
void hw_set_intro_skip(uint16_t buttons) { intro_bits = buttons; }
static uint16_t intro_skip(void)
{
    static int env = -1;   /* tests: NFSC_INTRO_SKIP=<hex buttons> (overrides the game's setting) */
    if (env < 0) {
        const char *e = getenv("NFSC_INTRO_SKIP");
        env = e != NULL;
        if (e) intro_bits = (uint16_t)strtoul(e, NULL, 16);
    }
    if (!intro_bits || intro_over || !mdec_field) return 0;
    if (hw_fields > mdec_field + 1200) {
        intro_over = 1;
        fprintf(stderr, "[psx_hw] intro movies over at field %llu\n", (unsigned long long)hw_fields);
        return 0;
    }
    return hw_fields < mdec_field + 30 && (hw_fields & 7) < 4 ? intro_bits : 0;
}

/* ---- frame end ---- */
static void start_frame(void)
{
    uint16_t b = host_pad_buttons(0) | intro_skip();
    uint8_t a[4] = { 0x80, 0x80, 0x80, 0x80 };
    int type = host_pad_analog(0, a);
    if (type != pad_type) {        /* plug in the controller the Controls page asks for (the game sees its new id) */
        static const char *const names[3] = { "gamepad", "dualshock", "negcon" };
        memset(pad_data, 0, sizeof pad_data);
        FrontIO_SetInput(PSX_FIO, 0, names[type], pad_data);
        pad_type = type;
        fprintf(stderr, "[psx_hw] port 1: %s\n", names[type]);
    }
    memset(pad_data, 0, sizeof pad_data);
    /* A NeGcon has no L2, R2 or L1 buttons (its L, I and II are analog, from the triggers and L1 in host_pad_analog);
     * a gamepad's triggers also set L2/R2, which a game would read as buttons a real NeGcon never sends. */
    if (type == 2) b &= (uint16_t)~0x0700;
    pad_data[0] = (uint8_t)b;
    pad_data[1] = (uint8_t)(b >> 8);
    /* An axis is two magnitudes, toward + and toward -, 0..32767 each (frontio.c UpdateInput). */
    #define PUT_AXIS(off, v) do { int d_ = (int)(v) - 128; uint32_t p_ = d_ > 0 ? (uint32_t)(d_ * 32767 / 127) : 0, \
        n_ = d_ < 0 ? (uint32_t)(-d_ * 32767 / 128) : 0; memcpy(pad_data + (off), &p_, 4); memcpy(pad_data + (off) + 4, &n_, 4); } while (0)
    #define PUT_MAG(off, v) do { uint32_t m_ = (uint32_t)(v) * 32767 / 255; memcpy(pad_data + (off), &m_, 4); } while (0)
    if (type == 1) {               /* a: right X, right Y, left X, left Y */
        PUT_AXIS(4, a[0]); PUT_AXIS(12, a[1]); PUT_AXIS(20, a[2]); PUT_AXIS(28, a[3]);   /* frontio axes[0] = right stick (sent first) */
    } else if (type == 2) {        /* a: twist, I, II, L */
        PUT_AXIS(4, a[0]); PUT_MAG(12, a[1]); PUT_MAG(16, a[2]); PUT_MAG(20, a[3]);
    }
    FrontIO_UpdateInput(PSX_FIO);
    memset(&espec, 0, sizeof espec);
    espec.surface = surface;
    espec.LineWidths = line_widths;
    line_widths[0] = ~0;
    frame_done = false;   /* an end requested while the last one was being wrapped up belongs to it */
    {   /* drawing on Beetle's GPU thread, with band lanes on the fast cores (tests: NFSC_GPU_LANES=0 draws inline) */
        static int lanes = -2;
        if (lanes == -2) lanes = getenv("NFSC_GPU_LANES") ? atoi(getenv("NFSC_GPU_LANES")) : -1;
        GPU_ThreadSelect(lanes);
    }
    GPU_StartFrame(&espec);
}

static bool alloc_surface(void)
{
    unsigned s = GPU_get_upscale_shift();
    MDFN_Surface_Delete(surface);
    surface = MDFN_Surface_New(SURFACE_W << s, SURFACE_H << s, SURFACE_W << s);
    GPU_InvalidateScanoutCache();
    return surface != NULL;
}

static void apply_dither(void)
{
    psx_gpu_dither_mode = dither_on ? DITHER_NATIVE : DITHER_OFF;
    GPU_set_dither_upscale_shift(dither_on ? GPU_get_upscale_shift() : 0);
}

static void save_cards(int64_t elapsed, bool now)
{
    for (int i = 0; i < 2; i++) {
        uint64_t dc;
        if (!card_path[i]) continue;
        dc = FrontIO_GetMemcardDirtyCount(PSX_FIO, (unsigned)i);
        if (dc > card_dirty[i]) { card_dirty[i] = dc; card_quiet[i] = 0; }
        if (card_bios_dirty[i]) { card_bios_dirty[i] = 0; if (!card_dirty[i]) card_dirty[i] = 1; card_quiet[i] = 0; }
        if (!card_dirty[i]) continue;
        card_quiet[i] += elapsed;
        if (now || card_quiet[i] >= CARD_SAVE_DELAY) {
            /* forced: HLE BIOS writes do not raise the device's own dirty count, so an unforced save skipped them */
            FrontIO_SaveMemcardToPath(PSX_FIO, (unsigned)i, card_path[i], true);
            card_dirty[i] = 0;
        }
    }
}

static HwGpuShadow gpu_shadow;   /* hw_set_gpu_shadow */

static void end_frame(int32_t ts)
{
    const unsigned s = GPU_get_upscale_shift();
    const int32_t w = line_widths[0], h = espec.DisplayRect.h;

    ForceEventUpdates(ts);
    GPU_ThreadFrameEnd();
    GPU_PortRescanDisplay();
    if (gpu_shadow.field_end) gpu_shadow.field_end();
    hw_fields++;
    hw_field_end_cycles = ts_base + ts;
    if (w > 0 && w <= SURFACE_W && h > 0 && h <= SURFACE_H) {
        /* Only the game's display range: the line also holds the overscan border (black on a TV, often stray VRAM
         * columns here). */
        int32_t x0, vw;
        GPU_get_display_hrange(&x0, &vw);
        if (x0 + vw > w) { x0 = 0; vw = w; }
        hw_handover(0);
        host_video_frame(surface->pixels + (size_t)(espec.DisplayRect.y << s) * surface->pitchinpix + (x0 << s),
                         vw << s, h << s, surface->pitchinpix);
    }
    if (IntermediateBufferPos) host_audio_samples(&IntermediateBuffer[0][0], (int)IntermediateBufferPos);
    IntermediateBufferPos = 0;

    PS_CDC_ResetTS(PSX_CDC);
    TIMER_ResetTS();
    DMA_ResetTS();
    GPU_ResetTS();
    FrontIO_ResetTS(PSX_FIO);
    for (int i = PSX_EVENT__SYNFIRST + 1; i < PSX_EVENT__SYNLAST; i++) events[i].time -= ts;
    ts_base += ts;
    done_ts -= ts;

    save_cards(ts, false);
    if (pending_shift >= 0 && pending_shift != (int)s) {
        if (GPU_Rescale((uint8_t)pending_shift) && alloc_surface()) apply_dither();
        else fprintf(stderr, "[psx_hw] upscale x%d failed\n", 1 << pending_shift);
    }
    pending_shift = -1;
    start_frame();
}

/* Runs every event due at or before ts (and ends frames on the way); returns ts in the frame it ends in. */
static int32_t run_until(int32_t ts)
{
    for (;;) {
        Event *e = events[PSX_EVENT__SYNFIRST].next;
        if (frame_done) {          /* rebase: the new frame starts at done_ts */
            const int32_t at = done_ts;
            end_frame(at);
            ts -= at;
            continue;
        }
        if (e->time > ts) break;
        done_ts = e->time;
        run_event(e);
    }
    if (ts > done_ts) done_ts = ts;
    return ts;
}

/* While DMA holds the CPU (CPU_SetHalt), the CPU runs no code: the hardware runs on until it lets go, and the
 * CPU's clock moves with it. */
static void run_while_halted(void)
{
    const int64_t start = ts_base + done_ts;
    while (cpu_halted) {
        if (ts_base + done_ts - start > 10 * (PSX_CPU_HZ / 60)) {
            fprintf(stderr, "[psx_hw] DMA halt did not end within 10 frames; letting the CPU run\n");
            break;
        }
        run_until(events[PSX_EVENT__SYNFIRST].next->time);
    }
    if (ts_base + done_ts > R.cycles) R.cycles = ts_base + done_ts;
}

/* Catches the hardware up to the CPU: runs every event due at or before `cycles`; returns the timestamp of
 * `cycles`. A long jump is taken in steps well inside the int32 timestamps (a frame ends in every step). The
 * hardware never runs backwards: a cycle count behind it is taken as the hardware's own time. */
static int32_t sync(int64_t cycles)
{
    const int32_t step = PSX_CPU_HZ / 2;
    for (;;) {
        const int64_t t = cycles - ts_base;
        if (t <= done_ts) return run_until(done_ts);
        if (t <= done_ts + step) return run_until((int32_t)t);
        run_until(done_ts + step);
    }
}

int64_t hw_update(int64_t cycles)
{
    sync(cycles);
    if (cpu_halted) run_while_halted();
    return ts_base + first_real_event();
}

int hw_irq_line(void) { return irq_line; }

/* ---- I/O map (libretro.c PSX_MemReadN, PSX_MemWriteN) ---- */
static const uint32_t sys_control_mask[9] = { 0x00ffffff, 0x00ffffff, 0xffffffff, 0x2f1fffff, 0xffffffff,
                                              0x2f1fffff, 0x2f1fffff, 0xffffffff, 0x0003ffff };
static const uint32_t sys_control_or[9] = { 0x1f000000, 0x1f000000 };

static uint32_t io_read(int32_t ts, uint32_t a, int size)
{
    if (a >= 0x1F801000 && a <= 0x1F802FFF) {
        if (a >= 0x1F801C00 && a <= 0x1F801FFF)
            return size == 4 ? SPU_Read(ts, a) | ((uint32_t)SPU_Read(ts, a | 2) << 16) : SPU_Read(ts, a & ~1u);
        if (a >= 0x1F801800 && a <= 0x1F80180F) return PS_CDC_Read(PSX_CDC, ts, a & 3);
        if (a >= 0x1F801810 && a <= 0x1F801817) return GPU_Read(ts, a);
        if (a >= 0x1F801820 && a <= 0x1F801827) return MDEC_Read(ts, a);
        if (a >= 0x1F801000 && a <= 0x1F801023) {
            unsigned i = (a & 0x1F) >> 2;
            return (sys_control[i] | sys_control_or[i]) >> ((a & 3) * 8);
        }
        if (a >= 0x1F801040 && a <= 0x1F80104F) return FrontIO_Read(PSX_FIO, ts, a);
        if (a >= 0x1F801050 && a <= 0x1F80105F) return SIO_Read(ts, a);
        if (a >= 0x1F801070 && a <= 0x1F801077) return IRQ_Read(a);
        if (a >= 0x1F801080 && a <= 0x1F8010FF) return DMA_Read(ts, a);
        if (a >= 0x1F801100 && a <= 0x1F80113F) return TIMER_Read(ts, a);
        return 0;
    }
    if (a >= 0x1F000000 && a <= 0x1F7FFFFF) return ~0u;   /* expansion 1: nothing fitted */
    if (a == 0xFFFE0130) return biu;
    return 0;                                             /* BIOS ROM (none: HLE BIOS) and unmapped */
}

static void io_write(int32_t ts, uint32_t a, uint32_t v, int size)
{
    if (a < 0x1F801000 || a > 0x1F802FFF) {
        if (a == 0xFFFE0130) biu = v;
        return;                                           /* expansion, BIOS ROM, unmapped */
    }
    if (a >= 0x1F801C00 && a <= 0x1F801FFF) {
        if (size == 4) { SPU_Write(ts, a, (uint16_t)v); SPU_Write(ts, a | 2, (uint16_t)(v >> 16)); }
        else SPU_Write(ts, a & ~1u, (uint16_t)v);
    }
    else if (a >= 0x1F801800 && a <= 0x1F80180F) PS_CDC_Write(PSX_CDC, ts, a & 3, (uint8_t)v);
    else if (a >= 0x1F801810 && a <= 0x1F801817) {
        /* GP1(05h) "start of display area": the game shows a new frame (counted for frame-rate measurements) */
        if ((a & 7) == 4 && (v >> 24) == 0x05) hw_display_flips++;
        GPU_Write(ts, a, v);
    }
    else if (a >= 0x1F801820 && a <= 0x1F801827) {
        if (a == 0x1F801820) {   /* a movie is playing (intro skip) */
            static int tr = -1;   /* tests: NFSC_TRACE_MDEC=1 logs where each run of movie fields starts */
            if (tr < 0) tr = getenv("NFSC_TRACE_MDEC") != NULL;
            if (tr && hw_fields + 1 > mdec_field + 60)
                fprintf(stderr, "[psx_hw] movie at field %llu\n", (unsigned long long)hw_fields);
            mdec_field = hw_fields + 1;
        }
        MDEC_Write(ts, a, v);
    }
    else if (a >= 0x1F801000 && a <= 0x1F801023) {
        unsigned i = (a & 0x1F) >> 2;
        sys_control[i] = (v << ((a & 3) * 8)) & sys_control_mask[i];
    }
    else if (a >= 0x1F801040 && a <= 0x1F80104F) FrontIO_Write(PSX_FIO, ts, a, v);
    else if (a >= 0x1F801050 && a <= 0x1F80105F) SIO_Write(ts, a, v);
    else if (a >= 0x1F801070 && a <= 0x1F801077) IRQ_Write(a, v);
    else if (a >= 0x1F801080 && a <= 0x1F8010FF) DMA_Write(ts, a, v);
    else if (a >= 0x1F801100 && a <= 0x1F80113F) {
        if (getenv("NFSC_TRACE_TIMER")) fprintf(stderr, "timer write %08x = %04x\n", a, v & 0xFFFF);
        TIMER_Write(ts, a, (uint16_t)v);
    }
}

uint32_t hw_read(uint32_t phys, int size, int64_t cycles)
{
    uint32_t v = io_read(sync(cycles), phys, size);
    if (frame_done) run_until(done_ts);
    return size == 1 ? (v & 0xFF) : size == 2 ? (v & 0xFFFF) : v;
}

void hw_write(uint32_t phys, uint32_t v, int size, int64_t cycles)
{
    io_write(sync(cycles), phys, size == 1 ? (v & 0xFF) : size == 2 ? (v & 0xFFFF) : v, size);
    if (cpu_halted) run_while_halted();
    if (frame_done) run_until(done_ts);
}

/* ---- GTE ---- */
uint32_t hw_gte_read_data(int reg) { return GTE_ReadDR((unsigned)reg); }
uint32_t hw_gte_read_ctrl(int reg) { return GTE_ReadCR((unsigned)reg); }
void hw_gte_write_data(int reg, uint32_t v) { GTE_WriteDR((unsigned)reg, v); }
void hw_gte_write_ctrl(int reg, uint32_t v) { GTE_WriteCR((unsigned)reg, v); }
/* GTE_Instruction returns the cycles after the issuing one until the result is ready. */
int hw_gte_command(uint32_t op, int64_t cycles) { (void)cycles; return GTE_Instruction(op) + 1; }

/* ---- settings ---- */
static int shift_for(int factor)
{
    int s = 0;
    if (factor < 1) factor = 1;
    if (factor > 8) factor = 8;
    while ((2 << s) <= factor) s++;
    return s;   /* 1 -> 0, 2..3 -> 1, 4..7 -> 2, 8 -> 3 */
}

void hw_set_upscale(int factor)   /* applied at the next frame end */
{
    if (gpu_shadow.set_upscale) gpu_shadow.set_upscale(factor);
    else pending_shift = shift_for(factor);
}
void hw_set_dither(int on)
{
    if (gpu_shadow.set_dither) gpu_shadow.set_dither(on);
    else { dither_on = on != 0; apply_dither(); }
}
const uint16_t *hw_gpu_vram(void) { return GPU_get_upscale_shift() ? NULL : GPU_get_vram(); }
int hw_precise_wanted(void)
{
    return gpu_shadow.precise_vertex && (!gpu_shadow.precise_wanted || gpu_shadow.precise_wanted());
}
void hw_precise_vertex(uint32_t word, float x, float y, float w)
{
    if (gpu_shadow.precise_vertex) gpu_shadow.precise_vertex(word, x, y, w);
}
void hw_set_gpu_shadow(const HwGpuShadow *shadow)
{
    extern void (*GPU_ShadowWrite)(int port, uint32_t value, uint32_t addr);   /* gpu.c */
    static const HwGpuShadow none;
    extern void (*GTE_PreciseVertex)(uint32_t value, float x, float y, float z);   /* gte.c */
    gpu_shadow = shadow ? *shadow : none;
    GPU_ShadowWrite = gpu_shadow.write;
    GTE_PreciseVertex = gpu_shadow.precise_vertex;   /* the GTE's own projections (RTPS/RTPT) */
}

/* ---- setup ---- */
/* Licence region of the disc (sector 4), as libretro.c does when SYSTEM.CNF names no serial. */
static const char *disc_scex(CDIF *cd)
{
    uint8_t raw[2352 + 96];
    char text[0x49];
    int n = 0;
    if (!CDIF_ReadRawSector(cd, raw, 4, -1)) return NULL;
    for (int i = 0; i < 0x48; i++) {
        uint8_t c = raw[24 + i];   /* Mode 2 Form 1 user data */
        if (c > 0x20 && c < 0x80) text[n++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    text[n] = 0;
    if (!strstr(text, "licensedby")) return NULL;
    if (strstr(text, "america")) return "SCEA";
    if (strstr(text, "europe")) return "SCEE";
    if (strstr(text, "japan") || strstr(text, "sonycomputerentertainmentinc.")) return "SCEI";
    return NULL;
}

void hw_set_whole_pictures(int on) { gpu_whole_pictures = on ? 1 : 0; }

volatile int hw_host_late;
/* tests: NFSC_FORCE_LATE=<n>[:<from>-<to>] makes every n-th field late (fields from..to only), headless too, so the
 * late path can be proven without a slow Mac (deterministic: by field number). */
static int forced_late(void)
{
    static int n = -1;
    static unsigned long long from, to = ~0ull;
    if (n < 0) {
        const char *e = getenv("NFSC_FORCE_LATE");
        n = e ? atoi(e) : 0;
        if (e && strchr(e, ':')) sscanf(strchr(e, ':') + 1, "%llu-%llu", &from, &to);
    }
    return n > 0 && hw_fields >= from && hw_fields <= to && hw_fields % (unsigned)n == 0;
}
int hw_running_late(void) { return hw_host_late || (gpu_shadow.busy && gpu_shadow.busy()) || forced_late(); }

__attribute__((weak)) int host_mid_wanted(void) { return 0; }
__attribute__((weak)) void host_video_mid(void) {}
__attribute__((weak)) uint64_t host_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
uint64_t hw_mid_pictures;
/* The hardware renderer only: the software renderer's picture is scanned out line by line during the field. */
int hw_mid_wanted(void)
{
    static int force = -1;   /* tests: NFSC_MID_FORCE=1 (headless counts, a 60 Hz display) */
    if (force < 0) force = getenv("NFSC_MID_FORCE") != NULL;
    return force || (gpu_shadow.field_end && host_mid_wanted());
}

/* ---- picture labels and the hand-over trace (NFSC_TRACE_PICTURES=1) ---- */
static double tag_step[2] = { -1, -1 };   /* [0] the newest picture drawn, [1] the one before */
static int tag_kind[2];
static uint64_t flips_at_handover, handovers;
int hw_handover_fresh;
static HwFieldPlan plan_now = { 0, 1 };
void hw_picture_tag(double step, int kind)
{
    tag_step[1] = tag_step[0]; tag_kind[1] = tag_kind[0];
    tag_step[0] = step; tag_kind[0] = kind;
}
int hw_handover(int mid)
{
    const int fresh = mid || hw_display_flips != flips_at_handover;
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_PICTURES") != NULL;
    handovers++;
    if (trace) {
        static const char kinds[] = "-RB";
        fprintf(stderr, "pic %llu t %.3f field %llu %s new %d flips %llu tag %.3f %c prev %.3f %c mode %d n %d late %d\n",
                (unsigned long long)handovers, host_now_ns() / 1e6, (unsigned long long)hw_fields, mid ? "mid" : "end",
                fresh, (unsigned long long)(hw_display_flips - flips_at_handover), tag_step[0],
                kinds[tag_kind[0] >= 0 && tag_kind[0] <= 2 ? tag_kind[0] : 0], tag_step[1],
                kinds[tag_kind[1] >= 0 && tag_kind[1] <= 2 ? tag_kind[1] : 0], plan_now.mode, plan_now.pictures,
                hw_running_late());
    }
    flips_at_handover = hw_display_flips;
    hw_handover_fresh = fresh;
    return fresh;
}
uint64_t hw_handover_id(void) { return handovers; }

/* ---- the frame-rate policy (psx_hw.h hw_field_plan) ---- */
enum { WINDOW = 60, DROP_AT = 8, HOLD0 = 120, HOLD_MAX = 1920, CALM = 1800 };
static struct {
    int want, cap, mode;            /* the row, the highest mode the late policy allows now, the mode in force */
    uint64_t field, hold_until, recovered_at;
    int hold;                       /* fields the next drop holds the lower mode */
    uint8_t late[WINDOW];           /* late flags of the last running fields (by field number) */
    int late_n, seen;
    int32_t step;                   /* the game's newest step, and the field it last changed in */
    uint64_t step_field;
} fp = { .want = -1, .cap = 2, .field = ~0ull, .hold = HOLD0 };

static const char *mode_name(int m) { return m == 2 ? "120 fps" : m == 1 ? "60 fps" : "Original"; }
static void ring_clear(void) { memset(fp.late, 0, sizeof fp.late); fp.late_n = fp.seen = 0; }

/* tests: NFSC_FRAME_RATE_SCRIPT="field:mode,field:mode,..." overrides the row (0, 1, 2) from those fields on: switching
 * in a race, headless too */
static int scripted_want(int want)
{
    static const char *s = (const char *)1;
    if (s == (const char *)1) s = getenv("NFSC_FRAME_RATE_SCRIPT");
    for (const char *p = s; p && *p;) {
        char *e;
        const unsigned long long f = strtoull(p, &e, 10);
        if (*e != ':' || f > hw_fields) break;
        want = (int)strtol(e + 1, &e, 10);
        p = *e == ',' ? e + 1 : e;
    }
    return want;
}

HwFieldPlan hw_field_plan(int want, int32_t step)
{
    if (fp.field == hw_fields) return plan_now;
    fp.field = hw_fields;
    want = scripted_want(want);
    want = want < 0 ? 0 : want > 2 ? 2 : want;
    if (want != fp.want) {   /* the row changed: start clean */
        if (fp.want >= 0) fprintf(stderr, "[hw] frame rate: row %s (field %llu)\n", mode_name(want), (unsigned long long)hw_fields);
        fp.want = want; fp.cap = 2; fp.hold = HOLD0; fp.hold_until = 0; ring_clear();
    }
    /* the race runs: the step advanced in the last 4 fields */
    if (step != fp.step) { fp.step = step; fp.step_field = hw_fields; }
    const int running = step >= 0 && hw_fields - fp.step_field <= 4;
    const int late = hw_running_late();
    const int able = want == 2 && !hw_mid_wanted() ? 1 : want;   /* 120 needs the 120 Hz lock (else it is 60) */
    if (fp.mode >= 1 && running) {
        const int i = (int)(hw_fields % WINDOW);
        fp.late_n += late - fp.late[i];
        fp.late[i] = (uint8_t)late;
        if (fp.seen < WINDOW) fp.seen++;
    }
    int mode = able < fp.cap ? able : fp.cap;
    if (mode >= 1 && mode == fp.mode && running && fp.late_n >= DROP_AT) {
        /* late in DROP_AT of the last 60 fields: one mode down, held for a while; held longer if it keeps happening */
        if (fp.recovered_at && hw_fields - fp.recovered_at < CALM) fp.hold = fp.hold * 2 > HOLD_MAX ? HOLD_MAX : fp.hold * 2;
        else fp.hold = HOLD0;
        fp.cap = mode - 1;
        fp.hold_until = hw_fields + (uint64_t)fp.hold;
        fprintf(stderr, "[hw] frame rate: %s -> %s (late in %d of %d fields; next try in %.0f s) field %llu\n",
                mode_name(mode), mode_name(fp.cap), fp.late_n, fp.seen, fp.hold / 59.83, (unsigned long long)hw_fields);
        ring_clear();
        mode = fp.cap;
    } else if (fp.cap < able && fp.cap < 2 && hw_fields >= fp.hold_until && running && fp.seen >= WINDOW && fp.late_n <= 1) {
        fp.cap++;
        fp.recovered_at = hw_fields;
        fprintf(stderr, "[hw] frame rate: back to %s field %llu\n", mode_name(able < fp.cap ? able : fp.cap),
                (unsigned long long)hw_fields);
        ring_clear();
        mode = able < fp.cap ? able : fp.cap;
    } else if (mode == 0 && running && fp.cap < able) {
        /* Original by the fallback: its lateness still counts for the way back */
        const int i = (int)(hw_fields % WINDOW);
        fp.late_n += late - fp.late[i];
        fp.late[i] = (uint8_t)late;
        if (fp.seen < WINDOW) fp.seen++;
    }
    if (mode != fp.mode) ring_clear();
    fp.mode = mode;
    plan_now.mode = mode;
    plan_now.pictures = mode == 0 ? 1 : !running ? 1 : late ? mode - 1 : mode;
    return plan_now;
}
HwFieldPlan hw_field_plan_now(void) { return plan_now; }

int hw_present_mid(void)
{
    if (!hw_mid_wanted()) return 0;
    if (fp.field == hw_fields && plan_now.pictures < 2) return 0;   /* the plan says one picture in this field */
    if (gpu_shadow.field_end) gpu_shadow.field_end();   /* the display as it is now: drawn, copied out, published */
    hw_handover(1);
    if (gpu_shadow.field_end) host_video_mid();
    hw_mid_pictures++;
    return 1;
}


void hw_set_gpu_speed(int shift)
{
    extern unsigned psx_gpu_overclock_shift;
    psx_gpu_overclock_shift = shift >= 0 && shift <= 3 ? (unsigned)shift : 0;
}

static int gte_wide, wide_frames;
void hw_set_widescreen(int mode)
{
    extern uint8_t widescreen_hack, widescreen_hack_aspect_ratio_setting;
    gte_wide = mode == HW_WIDE_16_9 || mode == HW_WIDE_16_10 ? mode : HW_WIDE_OFF;
    widescreen_hack = gte_wide ? 1 : 0;
    /* projected X times 0.75 (16:9, Beetle's entry 1) or 5/6 (16:10, entry 7, added for this port) */
    widescreen_hack_aspect_ratio_setting = gte_wide == HW_WIDE_16_10 ? 7 : 1;
}

void hw_set_wide_frames(int mode) { wide_frames = mode == HW_WIDE_16_9 || mode == HW_WIDE_16_10 ? mode : HW_WIDE_OFF; }

int hw_widescreen(void) { return gte_wide ? gte_wide : wide_frames; }

/* ---- widescreen 2D placement (2026-12-08) ----
 * A game marks the GPU packets of its HUD (and other 2D) when a linked-list transfer starts; the hardware renderer
 * draws a marked packet's X narrowed around the screen centre (hw_wide_x), so the 2D keeps its 4:3 shape and place on
 * a widened picture. Marks are per RAM word (each word of the packet), with the mode in force. */
static uint8_t hud_mark[0x200000 / 4];
static void (*list_hook)(uint32_t madr);
static void list_start(uint32_t madr)
{
    static long log_from = -2, log_to;
    if (log_from == -2) {   /* tests: NFSC_LIST_LOG=<field>:<field> lists every packet of the lists started then */
        log_from = -1;
        if (getenv("NFSC_LIST_LOG")) sscanf(getenv("NFSC_LIST_LOG"), "%ld:%ld", &log_from, &log_to);
    }
    if (log_from >= 0 && (long)hw_fields >= log_from && (long)hw_fields <= log_to) {
        uint32_t a = madr & 0x1FFFFC;
        fprintf(stderr, "list field %llu madr %06x\n", (unsigned long long)hw_fields, a);
        for (int k = 0; k < 1 << 20 && a != 0xFFFFFC && a != 0x1FFFFC; k++) {
            uint32_t tag, w[3] = { 0, 0, 0 };
            memcpy(&tag, psx_ram + a, 4);
            const unsigned n = tag >> 24;
            for (unsigned i = 0; i < n && i < 3; i++) memcpy(&w[i], psx_ram + ((a + 4 + 4 * i) & 0x1FFFFC), 4);
            fprintf(stderr, "pk %06x %u %08x %08x %08x\n", a, n, w[0], w[1], w[2]);
            a = tag & 0x1FFFFC;
        }
    }
    if (list_hook) list_hook(madr);
}
void hw_set_gpu_list_hook(void (*fn)(uint32_t madr))
{
    extern void (*DMA_GpuListStart)(uint32_t madr);   /* dma.c */
    list_hook = fn;
    DMA_GpuListStart = list_start;
}
int hw_gpu_list_walk(uint32_t madr, void (*fn)(uint32_t addr, unsigned words, void *user), void *user)
{
    uint32_t a = madr & 0x1FFFFC;
    int k = 0;
    for (; k < 1 << 20 && a != 0xFFFFFC && a != 0x1FFFFC; k++) {
        uint32_t tag;
        memcpy(&tag, psx_ram + a, 4);
        fn(a, tag >> 24, user);
        a = tag & 0x1FFFFC;
    }
    return k;
}
static uint32_t *marked_at; static unsigned *marked_n, marked_cnt, marked_cap;
void hw_hud_mark_packet(uint32_t addr, unsigned words, int mode)
{
    for (unsigned i = 0; i <= words; i++) hud_mark[(((addr & 0x1FFFFC) >> 2) + i) & 0x7FFFF] = (uint8_t)mode;
    if (!mode) return;
    if (marked_cnt == marked_cap) {
        marked_cap = marked_cap ? marked_cap * 2 : 1024;
        marked_at = realloc(marked_at, marked_cap * sizeof *marked_at);
        marked_n = realloc(marked_n, marked_cap * sizeof *marked_n);
    }
    marked_at[marked_cnt] = addr; marked_n[marked_cnt++] = words;
}
void hw_hud_clear(void)
{
    for (unsigned k = 0; k < marked_cnt; k++)
        for (unsigned i = 0; i <= marked_n[k]; i++) hud_mark[(((marked_at[k] & 0x1FFFFC) >> 2) + i) & 0x7FFFF] = 0;
    marked_cnt = 0;
}
int hw_hud_marked(uint32_t addr) { return addr < 0x200000 ? hud_mark[addr >> 2] : 0; }
static int16_t hud_keep[16];
static int hud_keep_n;
void hw_set_hud_keep(const int16_t *ranges, int pairs)
{
    hud_keep_n = ranges && pairs > 0 ? (pairs < 8 ? pairs : 8) : 0;
    if (hud_keep_n) memcpy(hud_keep, ranges, (size_t)hud_keep_n * 2 * sizeof *hud_keep);
}
int hw_hud_keep(const int16_t **ranges) { *ranges = hud_keep; return hud_keep_n; }

void hw_set_cd_speed(int factor)
{
    extern unsigned cd_2x_speedup;
    cd_2x_speedup = factor >= 1 && factor <= 16 ? (unsigned)factor : 1;
}

int hw_init(const HwConfig *cfg)
{
    {   /* experiment: GPU rasterizer speed-up (Beetle's overclock shift) */
        extern unsigned psx_gpu_overclock_shift;
        const char *oc = getenv("NFSC_GPU_OC");
        psx_gpu_overclock_shift = oc ? (unsigned)atoi(oc) : 0;
    }
    /* Whole pictures: the game flips mid-field (it never waits for vblank), which tears on a real console too.
     * NFSC_TEARING=1 shows the original tearing. */
    hw_set_whole_pictures(!(getenv("NFSC_TEARING") && atoi(getenv("NFSC_TEARING"))));
    bool ok = false, cards[8] = { false }, taps[2] = { false };

    if (getenv("NFSC_LIST_LOG")) {
        extern void (*DMA_GpuListStart)(uint32_t madr);
        DMA_GpuListStart = list_start;
    }
    MainRAM = MultiAccessSizeMem_Attach(psx_ram, sizeof psx_ram);
    if (!MainRAM) return -1;

    disc = cfg->disc_path ? CDIF_Open(&ok, cfg->disc_path, false, false) : NULL;
    if (cfg->disc_path && !ok) { fprintf(stderr, "[psx_hw] cannot use disc %s\n", cfg->disc_path); return -1; }

    SPU_Init();
    GTE_Init();
    if (!GPU_Init(false, 0, 239, (uint8_t)shift_for(cfg->upscale))) { fprintf(stderr, "[psx_hw] no memory for VRAM\n"); return -1; }
    if (!alloc_surface()) { fprintf(stderr, "[psx_hw] no memory for the frame\n"); return -1; }
    dither_on = cfg->dither != 0;
    apply_dither();

    PSX_CDC = (PS_CDC *)calloc(1, sizeof *PSX_CDC);
    if (!PSX_CDC) return -1;
    PS_CDC_Init(PSX_CDC);

    for (int i = 0; i < 2; i++) cards[i] = cfg->memcard_path[i] != NULL;
    PSX_FIO = FrontIO_New(cards, taps);
    if (!PSX_FIO) return -1;
    FrontIO_SetInput(PSX_FIO, 0, "gamepad", pad_data);
    pad_type = 0;

    /* power on (libretro.c PSX_Power), without the RAM clear: the CPU side owns RAM */
    prng.x = 123456789; prng.y = 987654321; prng.z = 43219876; prng.c = 6543217; prng.lcgo = 0xDEADBEEFCAFEBABEULL;
    memset(sys_control, 0, sizeof sys_control);
    ts_base = 0;
    done_ts = 0;
    event_reset();
    TIMER_Power();
    DMA_Power();
    FrontIO_Power(PSX_FIO);
    SIO_Power();
    MDEC_Power();
    PS_CDC_Power(PSX_CDC);
    GPU_Power();       /* PS_CDC_Power powers the SPU */
    GTE_Power();
    IRQ_Power();
    ForceEventUpdates(0);
    PS_CDC_SetDisc(PSX_CDC, disc == NULL, disc, disc ? disc_scex(disc) : NULL);

    for (int i = 0; i < 2; i++) {
        free(card_path[i]);
        card_path[i] = cfg->memcard_path[i] ? strdup(cfg->memcard_path[i]) : NULL;
        if (!card_path[i]) continue;
        /* a missing card file becomes a blank formatted card, written out at once */
        bool existed = filestream_exists(card_path[i]);
        FrontIO_LoadMemcardFromPath(PSX_FIO, (unsigned)i, card_path[i], true);
        if (!existed) FrontIO_SaveMemcardToPath(PSX_FIO, (unsigned)i, card_path[i], true);
        card_dirty[i] = 0;
        card_quiet[i] = 0;
        InputDevice *dev = FrontIO_GetMemcardDevice(PSX_FIO, (unsigned)i);
        bios_card_attach(i, dev ? dev->vt->GetNVData(dev) : NULL, card_bios_flush);
    }
    start_frame();
    return 0;
}

void hw_flush_cards(void)
{
    if (PSX_FIO) save_cards(0, true);
}

void hw_shutdown(void)
{
    if (PSX_FIO) save_cards(0, true);
    for (int i = 0; i < 2; i++) { free(card_path[i]); card_path[i] = NULL; }
    if (PSX_FIO) { FrontIO_Free(PSX_FIO); PSX_FIO = NULL; }
    if (PSX_CDC) { PS_CDC_Destroy(PSX_CDC); free(PSX_CDC); PSX_CDC = NULL; }
    if (disc) { CDIF_Close(disc); disc = NULL; }
    GPU_Destroy();
    SPU_Kill();
    MDFN_Surface_Delete(surface);
    surface = NULL;
    free(MainRAM);
    MainRAM = NULL;
}
