/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PlayStation hardware (everything but the CPU core): GPU, SPU, CD-ROM, MDEC, timers, DMA, IRQ controller, SIO
 * (pads, memory cards) and the GTE. Implemented in runtime/hw/ on top of vendored Beetle PSX (Mednafen) code.
 *
 * Time: the CPU side owns R.cycles (int64, CPU cycles at 33.8688 MHz since boot). Every call passes the current
 * cycle count; the hardware converts it to its own timestamps.
 * RAM: the CPU side owns psx_ram[] (2 MB) and psx_scratch[]; DMA reads/writes psx_ram directly. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSX_CPU_HZ 33868800

typedef struct HwConfig {
    const char *disc_path;      /* .cue or .bin (raw 2352-byte sectors) */
    const char *memcard_path[2];/* raw 128 KB card images; NULL = no card in that slot */
    int upscale;                /* GPU internal resolution multiplier 1..8 (software renderer) */
    int dither;                 /* 0 off (true colour), 1 as on hardware */
} HwConfig;

int  hw_init(const HwConfig *cfg);    /* 0 on success; prints the reason on failure */
void hw_shutdown(void);
void hw_flush_cards(void);   /* write card files that have unsaved changes now (game thread; used on quit) */
void hw_set_upscale(int factor);      /* may be called between frames */
void hw_set_dither(int on);
/* Intro skip: while a movie plays before the title screen, press these pad buttons (the game's own skip) now and
 * then; 0 = off. Any time. */
void hw_set_intro_skip(uint16_t buttons);
extern uint16_t hw_test_buttons;     /* tests: held in addition to the player's */
void hw_set_cd_speed(int factor);    /* CD data reads at factor x the 2x drive (1 = real); XA/CD audio keep 1 */
/* Widescreen modes. A camera whose X row (or projected X) is scaled by hw_wide_x has a view as wide as the mode; the
 * frames are then shown at that aspect. 16:9 is 3/4, 16:10 is 5/6 (= (4/3) / (16/10)). */
enum { HW_WIDE_OFF = 0, HW_WIDE_16_9 = 1, HW_WIDE_16_10 = 2 };
static inline int64_t hw_wide_x(int64_t v, int mode)
{
    return mode == HW_WIDE_16_9 ? v * 3 / 4 : mode == HW_WIDE_16_10 ? v * 5 / 6 : v;
}
/* GTE widescreen: projected X is scaled by hw_wide_x around the screen centre, so a 4:3 frame shown wide has a wider
 * view. Changes GTE results the game can read: a game turns it on only where that is proven harmless. */
void hw_set_widescreen(int mode);
/* Whole pictures: a field in which the game flipped (GP1(05h)) is read again at its end from the buffer shown last,
 * so a game that flips mid-field shows no tear line. */
void hw_set_whole_pictures(int on);
void hw_set_gpu_speed(int shift);    /* GPU drawing 2^shift times faster (0 = real); for extra renders */
int  hw_widescreen(void);            /* the mode frames made now are shown at (HW_WIDE_*) */
void hw_set_wide_frames(int mode);   /* frames made while on are shown wide, without the GTE hack (a game that narrows
                                        its own camera, e.g. NFS II) */

/* Widescreen 2D placement. hw_set_gpu_list_hook: fn(madr) runs when a GPU linked-list transfer starts, before any
 * word is read (the game classifies its packets there). hw_gpu_list_walk calls fn(addr, words) for each packet of a
 * list (an ordering-table entry has 0 words). hw_hud_mark_packet marks a packet (its tag and words) with a HW_WIDE_*
 * mode, 0 unmarks: the hardware renderer draws a marked packet's X narrowed by hw_wide_x around the drawing area's
 * centre, so it keeps its 4:3 shape and place. mode | HW_HUD_EDGE: edge fill, for a cockpit that must reach the
 * screen's edges: the middle 60 % of each half is narrowed, the outer 40 % stretched to the edge (hw_set_hud_keep). The software
 * renderer draws marked packets unchanged. Tests: NFSC_LIST_LOG=<field>:<field> lists the packets. */
enum { HW_HUD_EDGE = 4 };
void hw_set_gpu_list_hook(void (*fn)(uint32_t madr));
int  hw_gpu_list_walk(uint32_t madr, void (*fn)(uint32_t addr, unsigned words, void *user), void *user);
void hw_hud_mark_packet(uint32_t addr, unsigned words, int mode);
void hw_hud_clear(void);   /* unmark every packet marked so far */
/* Edge fill's shape: x ranges (pairs lo, hi: picture pixels from the picture's centre, negative = left) drawn at the
 * 4:3 scale, like the narrowed 2D; the rest of each half is stretched evenly so the half still reaches the screen's
 * edge. Default (pairs = 0): one range, the middle 60 % of each half. A game gives its own when a round detail lies in
 * the outer part (NFS1's dashboard vents). At most 8 pairs; ranges of one half must not overlap. Any time. */
void hw_set_hud_keep(const int16_t *ranges, int pairs);
int  hw_hud_keep(const int16_t **ranges);   /* the pairs in force (0: the default) */
int  hw_hud_marked(uint32_t addr);

/* A second GPU that draws the shown picture (the hardware renderer): it gets every GP0/GP1 word, and the internal
 * resolution and dither settings go to it instead of the software renderer (which then stays at 1x and keeps VRAM for
 * the CPU's reads). field_end runs at each field end, before host_video_frame. NULL: none. Set before the game runs. */
typedef struct HwGpuShadow {
    void (*write)(int port, uint32_t value, uint32_t addr);   /* port 0 GP0, 1 GP1; addr: RAM address of a DMA word, else ~0 */
    void (*field_end)(void);
    void (*set_upscale)(int factor);
    void (*set_dither)(int on);
    void (*precise_vertex)(uint32_t word, float x, float y, float w);   /* NULL: precise vertices off */
    int (*precise_wanted)(void);   /* 0: precise_vertex would drop them now (skip the work) */
    int (*busy)(void);             /* 1: the last field end waited for the host GPU (it is behind the display) */
} HwGpuShadow;
void hw_set_gpu_shadow(const HwGpuShadow *shadow);
/* 1 when the emulation is behind real time (the host set hw_host_late: the last field ended more than 4 ms after its
 * time) or the last field end waited long for the host GPU (the hardware renderer is slower than the display).
 * Games with a Frame Rate row use hw_field_plan instead (it applies one late policy for all). Tests:
 * NFSC_FORCE_LATE=<n>[:<from>-<to>] makes every n-th field late (by field number, so headless runs stay repeatable). */
int hw_running_late(void);
/* 120 fps: a game that renders and flips a second picture inside one field calls hw_present_mid() after the first one.
 * When the display shows two refreshes per field (120 Hz, locked), the picture on display now goes to the screen one
 * refresh before the field's own picture and the call returns 1 (it does not wait for the presenter); otherwise it
 * does nothing and returns 0 (render one picture per field). It also returns 0 when this field's hw_field_plan said
 * fewer than 2 pictures. hw_mid_wanted(): 1 when the display is locked at 120 Hz (NFSC_MID_FORCE=1: always, tests). */
int hw_mid_wanted(void);
int hw_present_mid(void);

/* ---- Frame-rate policy for 60/120 fps, the same in every game (2026-12-08) ----
 * A game with a Frame Rate row asks once per field, before it draws its race picture:
 *     HwFieldPlan p = hw_field_plan(row, step);
 * row: the Frame Rate row (0 Original, 1 60 fps, 2 120 fps). step: the game's newest simulation step (any counter that
 * advances by one each step), or -1 outside a race. While the step has not advanced for 4 fields (pause menu, cut-scene
 * holds) the race counts as not running. Repeated calls in one field return the same plan.
 * p.mode: the mode in force, HW_FR_ORIGINAL (draw as the game does: no in-between pictures, no lag), HW_FR_60 or
 *   HW_FR_120. Base everything mode-dependent on it (blending on/off, the lag, CPU/GPU speed-ups); keep one constant lag
 *   per mode. It is below the row when 120 Hz is not available (120 -> 60), and by the late policy:
 *   host late (hw_running_late) in 8 of the last 60 running fields -> one mode down (120 -> 60 -> Original), held for
 *   2 s; back up one mode after the hold when the last 60 fields had at most 1 late; held twice as long (up to 32 s)
 *   when it drops again within 30 s of coming back. Every change is logged ("[hw] frame rate: ...").
 * p.pictures: pictures to draw in this field.
 *   0: the host is late (60 fps): draw no new picture, the one on screen stays. Never draw the newest step unblended
 *      instead (that is a picture ahead of its neighbours). If leaving the picture out is unsafe for a game, draw it
 *      blended at the same lag.
 *   1: one picture (Original: as the game does; 60 fps; 120 fps when late or the race is not running).
 *   2: 120 fps: two, the second after hw_present_mid().
 * Tests: NFSC_FRAME_RATE_SCRIPT="field:row,field:row,..." overrides the row from those fields on (switching in a race,
 * headless too). */
enum { HW_FR_ORIGINAL = 0, HW_FR_60 = 1, HW_FR_120 = 2 };
typedef struct HwFieldPlan { int mode, pictures; } HwFieldPlan;
HwFieldPlan hw_field_plan(int row, int32_t step);
HwFieldPlan hw_field_plan_now(void);   /* the plan of the last call (any thread) */
/* Present trace: NFSC_TRACE_PICTURES=1 logs one "pic" line per picture handed to the presenter (field end or mid-field)
 * and, windowed, one "present" line when it is presented and a "shown" line when the display showed it.
 * hw_picture_tag(step, kind): call right after drawing each picture; step = the simulation step it shows (fractional for
 * an in-between picture: 1234.5 is halfway from step 1234 to 1235), kind HW_PIC_REAL or HW_PIC_BLEND. The "pic" line
 * carries the last two tags ("tag", "prev"): a game whose screen shows each picture one render later reads "prev".
 * tools/present_stats.py summarises a log (pictures per second, intervals, holds, out-of-line steps, mode changes). */
enum { HW_PIC_REAL = 1, HW_PIC_BLEND = 2 };
void hw_picture_tag(double step, int kind);
/* The host: 1 when the picture handed over now is new (the game flipped since the last hand-over, or a mid picture);
 * called by the hardware layer right before host_video_frame / host_video_mid; hw_handover_id() numbers them. */
int hw_handover(int mid);
uint64_t hw_handover_id(void);
extern int hw_handover_fresh;   /* hw_handover's last result */
extern uint64_t hw_mid_pictures;   /* mid-field pictures presented so far */
extern volatile int hw_host_late;   /* set by the host's pacing after each field */
/* Precise vertices (PGXP): a game's projector hooks give the exact screen position (x, y, before the drawing offset)
 * and depth (w > 0, any scale) of a vertex word (y << 16 | x as it goes into primitives). hw_precise_wanted() is 0
 * when nothing uses them (skip the work). */
/* The software GPU's VRAM (1024 x 512 x 16-bit), finished drawing; NULL when it is not at 1x. Game thread. */
const uint16_t *hw_gpu_vram(void);
int  hw_precise_wanted(void);
void hw_precise_vertex(uint32_t word, float x, float y, float w);
/* What the GTE itself projects comes in through this one. */
void hw_precise_projected(uint32_t word, float x, float y, float w);
/* Runs fn, whose projections have a depth `scale` times that of the rest of the scene (a game that cuts near polygons
 * enlarges them first, for exactness). Corners of one polygon come from both: without this its texture bends. */
void hw_precise_enlarged(float scale, void (*fn)(void));

/* I/O for physical addresses outside RAM and scratchpad (0x1F000000 expansion, 0x1F801000 registers, 0x1FC00000
 * BIOS ROM, 0xFFFE0130 cache control). size is 1, 2 or 4. */
uint32_t hw_read(uint32_t phys, int size, int64_t cycles);
void     hw_write(uint32_t phys, uint32_t v, int size, int64_t cycles);

/* Run every hardware event due at or before `cycles`. Returns the cycle of the next pending event. */
int64_t hw_update(int64_t cycles);

/* The CPU's hardware interrupt input (COP0 Cause bit 10): (I_STAT & I_MASK) != 0. */
int hw_irq_line(void);

/* GTE (COP2). */
uint32_t hw_gte_read_data(int reg);
uint32_t hw_gte_read_ctrl(int reg);
void     hw_gte_write_data(int reg, uint32_t v);
void     hw_gte_write_ctrl(int reg, uint32_t v);
int      hw_gte_command(uint32_t op, int64_t cycles);   /* returns the command's cycle cost */

/* Diagnostics: GP1(05h) display-start writes so far (one per frame the game shows). */
extern uint64_t hw_display_flips;
/* Fields (vblanks) shown so far. */
extern uint64_t hw_fields;
/* Emulated time (CPU cycles) at which the field being handed to the host ended: what the host paces by. The CPU clock
 * can be far ahead of it when the hardware catches up many fields at once (the 1 s CD spin-up wait at boot). */
extern int64_t hw_field_end_cycles;

/* Implemented by the host (window/audio/input), called by the hardware. */
/* A finished field: XRGB8888 pixels, w x h, pitch in pixels; called once per vblank. */
void host_video_frame(const uint32_t *pixels, int w, int h, int pitch_px);
/* 44100 Hz stereo samples produced by the SPU (CD-XA and CD audio mixed in). */
void host_audio_samples(const int16_t *stereo, int frames);
/* 120 fps (hw_present_mid). Optional: weak defaults in hw.c do nothing. host_mid_wanted: 1 when a picture in the middle
 * of the field would reach the screen on its own refresh (a steady 120 Hz lock). host_video_mid: hand over the hardware
 * renderer's picture just published; it does not wait for the presenter. host_now_ns: the host clock of the traces
 * (mach_absolute_time in ns). */
int  host_mid_wanted(void);
void host_video_mid(void);
uint64_t host_now_ns(void);
/* Digital pad state for port 0/1: PlayStation button bits, active high
 * (bit 0 Select, 3 Start, 4 Up, 5 Right, 6 Down, 7 Left, 8 L2, 9 R2, 10 L1, 11 R1, 12 Triangle, 13 Circle,
 * 14 Cross, 15 Square). */
uint16_t host_pad_buttons(int port);
/* The controller type plugged into port 0/1 and its analog bytes (0..255):
 *   0 digital pad (id 0x41): a is not used;
 *   1 analog pad (DualShock in analog mode, id 0x73): a = right X, right Y, left X, left Y (0x80 centre; right and down
 *     are high);
 *   2 NeGcon (id 0x23): a = twist (0x80 centre, right high), I, II, L (0 released, 255 fully pressed). */
int host_pad_analog(int port, uint8_t a[4]);

#ifdef __cplusplus
}
#endif
