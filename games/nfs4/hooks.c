/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hooks around recompiled functions of Need for Speed: High Stakes (SLUS-00826); listed in recomp.json "hooks". */
#include "psx_rec.h"
#include "psx_hw.h"
#include "rec_funcs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* Fast loading (2026-12-08): the race load 0x800a4d1c (from the track choice to the countdown; 1,496 fields at the real
 * drive speed) and the race set-up 0x800a4a0c run with CD data reads nfs4_fast_load times faster (1 = real; XA and CD
 * audio keep their speed). Settings row; tests: NFSC_FAST_LOAD=<factor>. */
int nfs4_fast_load = 1;
static void fast_load(void (*fn)(void))
{
    static int env_read;
    if (!env_read) {
        env_read = 1;
        if (getenv("NFSC_FAST_LOAD")) nfs4_fast_load = atoi(getenv("NFSC_FAST_LOAD"));
    }
    hw_set_cd_speed(nfs4_fast_load);
    fn();
    hw_set_cd_speed(1);
}
void f_800a4d1c(void) { fast_load(rec_800a4d1c); }
void f_800a4a0c(void) { fast_load(rec_800a4a0c); }

/* Entry point of NFS4.EXE. The game's own pad driver (0x80105ad4) times the pad's answers with root counter 2, which
 * it never sets up: on a console the BIOS has written the counters' modes at boot, so they run. Beetle's counters
 * count only after a mode write and the HLE BIOS writes none, so counter 2 stayed 0 and the driver waited forever
 * (2026-12-06). Writing mode 0 (free-running, system clock) to the three counters, as the boot leaves them, fixes it. */
void f_800e4c38(void)
{
    psx_w16(0x1f801104, 0);
    psx_w16(0x1f801114, 0);
    psx_w16(0x1f801124, 0);
    rec_800e4c38();
}


#define RAMW(a) (*(int32_t *)(psx_ram + ((a) & 0x1FFFFF)))

/* Race timing (measured 2026-12-06): the race loop 0x800b7a20 runs the simulation step 0x800b754c while steps are due
 * (catch-up), then draws one picture with 0x800b4170. The step count 0x8011f368 (+1 per step) follows the 128 Hz timer
 * tick 0x8013ef8c (root counter 2, counted by 0x800f4c84): step p is due at tick 2p + K (K fixed in a race), so 64
 * steps a second. A picture costs about 400,000-460,000 emulated cycles, less than a field (566,121): the original
 * draws one picture per step, 64 a second, so on a 60 Hz screen one in 15 is never shown (the motion jumps). */
#define TICK     0x8013ef8cu
#define SIM      0x8011f368u
static int trace = -1;
static int in_race, steps;

#ifdef PSX_READTRACE
/* Debug builds (-DPSX_READTRACE): NFSC_RT=<step> lists the RAM words step <step> (counted from boot) changed that the
 * picture after it reads (the state a blended picture must blend), as "rt addr before after"; "after" is RAM at the
 * picture's start, as the race loop also works between the step and the picture. */
int psx_rt_on;
uint8_t psx_rt_map[0x200000 / 4];
static uint8_t rt_pre[0x200000], rt_post[0x200000];
static int rt_step = -1;
#endif

/* ---------------- 60 fps: one blended picture per field ----------------
 * As NFS III: inside the race only, the emulated CPU runs 4x and the GPU draws 8x faster, so a picture fits in a
 * field; the hook on the picture draws exactly one per field and waits in emulated time for the next field when this
 * one has its picture. What it shows is placed by time alone: the field's display time (its end) minus a fixed lag,
 * converted to a step position with the timer ticks' times (step p is due at tick 2p + K). The car and camera state of
 * the two steps around it is blended into RAM for the picture and the true values are put back after it; the
 * simulation never reads it. */
int nfs4_fps60 = 0;

static void race_speed(int on)
{
    psx_cpi4 = on ? 1 : 4;
    hw_set_gpu_speed(on ? 3 : 0);
}

void nfs4_set_fps60(int on)
{
    nfs4_fps60 = on;
    if (in_race) race_speed(on);
}

/* Widescreen (1 16:9, 2 16:10): the view builder's camera is widened for the race picture (f_80085a2c) and
 * hw_set_wide_frames widens the output. Settings row; tests: NFSC_WIDESCREEN=1|2. */
int nfs4_widescreen = 0;

void nfs4_set_widescreen(int on)
{
    nfs4_widescreen = on;
    if (in_race) hw_set_wide_frames(on);
}

/* Widescreen HUD (2026-12-08). A race picture is several GPU lists: first the 2D lists, each opened by a 6-word
 * environment packet (E3 E4 E5 E1 E2 E6): the minimap's contents (drawing area a 45x48 box, bottom right), the HUD
 * (whole buffer: timer, gear and km/h, the tachometer's frame, the music box, the minimap's frame), the tachometer's
 * dial and needle (a 28x28 box), two empty ones; then the scene (9-word environment, every packet differs between 4:3
 * and wide; found with NFSC_LIST_LOG, the 2D lists are the same). Every packet of a 2D list is marked: the hardware
 * renderer draws it narrowed to its 4:3 shape and place. It narrows around the drawing area's centre, so a boxed list
 * gets its area's left edge moved out until the box is centred on the buffer (only for the GPU, put back at the next
 * list): the left side clips nothing there (the minimap's map and the dial start at the box's left edge), the right
 * edge, which clips, stays. */
static uint32_t hud_env_at, hud_env_word;
static void hud_packet(uint32_t addr, unsigned n, void *user)
{
    (void)user;
    if (n) hw_hud_mark_packet(addr, n, nfs4_widescreen);
}
static void hud_list(uint32_t madr)
{
    hw_hud_clear();
    if (hud_env_at) { RAMW(hud_env_at) = (int32_t)hud_env_word; hud_env_at = 0; }
    if (!in_race || !nfs4_widescreen) return;
    uint32_t a = (uint32_t)RAMW(madr) & 0xFFFFFF;   /* the list's first packet after its ordering-table entry */
    for (int guard = 0; guard < 4 && a != 0xFFFFFF && ((uint32_t)RAMW(a) >> 24) == 0; guard++)
        a = (uint32_t)RAMW(a) & 0xFFFFFF;
    if (a == 0xFFFFFF || ((uint32_t)RAMW(a) >> 24) != 6 || ((uint32_t)RAMW(a + 4) >> 24) != 0xE3) return;
    const uint32_t e3 = (uint32_t)RAMW(a + 4), e4 = (uint32_t)RAMW(a + 8);
    const int left = (int)(e3 & 0x3FF), right = (int)(e4 & 0x3FF), buf = left - left % 320;
    if (right - left < 319) {   /* a box: centre it on the buffer (2 * centre = left + right + 1) */
        const int nl = 2 * (buf + 160) - 1 - right;
        if (nl >= buf && nl < left) {
            hud_env_at = a + 4;
            hud_env_word = e3;
            RAMW(a + 4) = (int32_t)((e3 & ~0x3FFu) | (uint32_t)nl);
        }
    }
    hw_gpu_list_walk(madr, hud_packet, NULL);
}

static int in_picture;
/* The picture's argument (a0, 2026-12-08): 0 draws the race; not 0 draws the pause panel over it (the pause loop),
 * setting a flag at gp+0xe84 that makes the next race call return at once, drawing nothing. Every call of the
 * picture from the hooks passes the game's own argument again: a second call in a field (120 fps) used to inherit a0
 * from whatever the first call left in the register, so the pause panel was drawn over the running race in almost
 * every picture (headless, 6,996 of 7,001 race fields) and then the next field's race picture was skipped. */
static uint32_t pic_arg;
static void draw(void)
{
    in_picture = 1;
    R.r[4] = pic_arg;
    rec_800b4170();
    in_picture = 0;
}

/* State a picture reads that a step changes (read-trace, NFSC_RT, 2026-12-06, chase and bumper views, steering).
 * Cars: the list of record pointers at 0x80110ca0 (null-terminated, at most 27); per record (0x8f0 bytes) the position
 * (16.16) +0xa0..+0xa8 and the orientation matrix (3x3, 16.16) +0xf0..+0x110. Camera: position 0x80110578..80,
 * matrix 0x801105a0..c0. */
enum { kCars = 27, kHist = 8 };
#define CAR_LIST 0x80110ca0u
static const uint16_t car_off[] = { 0xa0, 0xa4, 0xa8,
                                    0xf0, 0xf4, 0xf8, 0xfc, 0x100, 0x104, 0x108, 0x10c, 0x110 };
enum { kCarWords = sizeof car_off / sizeof car_off[0] };
static const uint32_t cam_w[] = { 0x80110578u, 0x8011057cu, 0x80110580u,
                                  0x801105a0u, 0x801105a4u, 0x801105a8u, 0x801105acu, 0x801105b0u, 0x801105b4u,
                                  0x801105b8u, 0x801105bcu, 0x801105c0u };
enum { kCamWords = sizeof cam_w / sizeof cam_w[0] };
/* Camera state the picture reads but does not blend (2026-12-08, Hot Pursuit police stop on Landstrasse, write and
 * read traces): 0x801105e4 is the camera mode: the view in bits 0-7 (0x04 chase, 0x5a the view after Triangle, 0x79 the
 * police-stop scene, 0x20 before the start), a count in bits 8-15 that runs down by one each step after a view change
 * (not a cut: masked off), a flag in bit 27; 0x8013f140 is 1 while the car is held by the police. The picture itself computes the camera matrix
 * (0x801105a0..c0, written by almost every picture) from the position and this mode, so a lagged camera position drawn
 * with the newest mode gave a view from nowhere (one picture looking into the sky at the end of the stop). */
static const uint32_t mode_w[] = { 0x801105e4u, 0x8013f140u };
static const uint32_t mode_mask[] = { 0xffff00ffu, 0xffffffffu };
enum { kModeWords = sizeof mode_w / sizeof mode_w[0] };

typedef struct {
    int step;
    uint32_t car_ptr[kCars];
    int32_t car[kCars][kCarWords];
    int32_t cam[kCamWords];
    int32_t mode[kModeWords];
} Snap;
static Snap hist[kHist];
static double shown_pos = -1e9, last_raw;   /* the step position of the last race picture; the raw time then */
static Snap now;
static int blending;           /* a blended picture is being drawn (the view builder checks it) */
static double last_fwd[3];     /* the main view's forward row of the last race picture */
static int have_fwd;

static void snap_take(Snap *s, int step)
{
    s->step = step;
    for (int i = 0; i < kCars; i++) {
        const uint32_t p = (uint32_t)RAMW(CAR_LIST + 4 * i);
        s->car_ptr[i] = (p >> 24) == 0x80 ? p : 0;
        if (!s->car_ptr[i]) break;
        for (int k = 0; k < kCarWords; k++) s->car[i][k] = RAMW(p + car_off[k]);
    }
    for (int k = 0; k < kCamWords; k++) s->cam[k] = RAMW(cam_w[k]);
    for (int k = 0; k < kModeWords; k++) s->mode[k] = (int32_t)((uint32_t)RAMW(mode_w[k]) & mode_mask[k]);
}

static void snap_put(const Snap *s)
{
    for (int i = 0; i < kCars && s->car_ptr[i]; i++)
        for (int k = 0; k < kCarWords; k++) RAMW(s->car_ptr[i] + car_off[k]) = s->car[i][k];
    for (int k = 0; k < kCamWords; k++) RAMW(cam_w[k]) = s->cam[k];
}

static int32_t lerp(int32_t a, int32_t b, int q16) { return a + (int32_t)(((int64_t)(b - a) * q16) >> 16); }
static int far(int32_t a, int32_t b, int32_t lim) { int64_t d = (int64_t)b - a; return d > lim || d < -lim; }

/* A cut between steps a and b (and the newest step n): no blend at all, the picture shows the newest step as the game
 * has it. 1: the camera mode or the police hold differs between a, b and n; 2: the car list differs between a and b
 * (a car added or removed); 3: the camera moved more than 3 m in one step (measured 2026-12-08: the chase camera moves
 * at most 1.11 m a step at 160+ km/h over a 7,000-step Hot Pursuit race; the race-start and police-stop cuts move 6.7,
 * 27 and 60 m; the old limit, 8 m, missed the 6.7 m one) or its matrix turned more than a quarter. */
static int cut_kind(const Snap *a, const Snap *b, const Snap *n)
{
    for (int k = 0; k < kModeWords; k++)
        if (a->mode[k] != b->mode[k] || b->mode[k] != n->mode[k]) return 1;
    for (int i = 0; i < kCars; i++) {
        if (a->car_ptr[i] != b->car_ptr[i]) return 2;
        if (!a->car_ptr[i]) break;
    }
    const double dx = (double)b->cam[0] - a->cam[0], dy = (double)b->cam[1] - a->cam[1], dz = (double)b->cam[2] - a->cam[2];
    if (dx * dx + dy * dy + dz * dz > 3.0 * 65536 * 3.0 * 65536) return 3;
    for (int k = 3; k < 12; k++) if (far(a->cam[k], b->cam[k], 0x4000)) return 3;
    return 0;
}

/* Write the blend of a and b (q16 = 0..65536) into RAM (cut_kind() is 0). A car that moved more than 8 m or turned
 * more than a quarter in one step (reset) is left as the newest step has it. */
static int blend_put(const Snap *a, const Snap *b, int q16)
{
    int cuts = 0;
    for (int i = 0; i < kCars && b->car_ptr[i]; i++) {
        int j = 0;
        while (j < kCars && a->car_ptr[j] && a->car_ptr[j] != b->car_ptr[i]) j++;
        if (j == kCars || a->car_ptr[j] != b->car_ptr[i]) { cuts++; continue; }
        const int32_t *p = a->car[j], *q = b->car[i];
        int cut = far(p[0], q[0], 0x80000) || far(p[1], q[1], 0x80000) || far(p[2], q[2], 0x80000);
        for (int k = 3; k < 12; k++) cut |= far(p[k], q[k], 0x4000);
        if (cut) { cuts++; continue; }
        for (int k = 0; k < kCarWords; k++) RAMW(b->car_ptr[i] + car_off[k]) = lerp(p[k], q[k], q16);
    }
    int cut = far(a->cam[0], b->cam[0], 0x80000) || far(a->cam[1], b->cam[1], 0x80000) || far(a->cam[2], b->cam[2], 0x80000);
    for (int k = 3; k < 12; k++) cut |= far(a->cam[k], b->cam[k], 0x4000);
    if (cut) return cuts + 1;
    for (int k = 0; k < kCamWords; k++) RAMW(cam_w[k]) = lerp(a->cam[k], b->cam[k], q16);
    return cuts;
}

/* Timer ticks: the emulated time of the newest tick (on a line, see f_800f4c84), the period, and K (step p is due at
 * tick 2p + K, see f_800b754c). */
static int64_t tick_cyc;
static double tick_period = 264600;   /* 33,868,800 / 128 */
static int32_t tick_last = -1, k_due = INT32_MIN;
static int32_t due_ring[32];
static unsigned due_n;
static int hist_n;

/* The race loop (third-party name Sim_MainGameLoop). */
void f_800b7a20(void)
{
    static int env_read;
    if (!env_read) {
        env_read = 1;
        trace = getenv("NFSC_TRACE_FPS60") ? atoi(getenv("NFSC_TRACE_FPS60")) : 0;
        if (getenv("NFSC_FPS60")) nfs4_fps60 = atoi(getenv("NFSC_FPS60"));
        if (getenv("NFSC_WIDESCREEN")) nfs4_widescreen = atoi(getenv("NFSC_WIDESCREEN"));
    }
    static int hud_hooked;
    if (!hud_hooked++) hw_set_gpu_list_hook(hud_list);
    in_race = 1;
    hist_n = 0;
    shown_pos = -1e9;
    have_fwd = 0;
    k_due = INT32_MIN;
    due_n = 0;
    race_speed(nfs4_fps60);
    hw_set_wide_frames(nfs4_widescreen);
    rec_800b7a20();
    hw_set_wide_frames(0);
    race_speed(0);
    in_race = 0;
}

/* The tick counter (root counter 2's callback, 128 a second). */
void f_800f4c84(void)
{
    const int32_t t0 = RAMW(TICK);
    rec_800f4c84();
    const int32_t t = RAMW(TICK);
    if (t == t0) return;
    /* The interrupt is taken at the next event poll, so the raw time is late by a varying amount: the tick times
     * follow a line (predicted from the last one and the period, corrected by an eighth of each error; NFS III). */
    static double est;
    const double raw = (double)R.cycles;
    if (tick_last >= 0 && t == tick_last + 1 && fabs(raw - (est + tick_period)) < tick_period / 2) {
        const double err = raw - (est + tick_period);
        est += tick_period + err / 8;
        tick_period += err / 64;
    } else {
        est = raw;   /* first tick, or a jump (pause, load) */
    }
    tick_last = t;
    tick_cyc = (int64_t)est;
    if (trace > 1 && in_race) fprintf(stderr, "fps60: tick %d cycles %lld field %llu\n", t, (long long)R.cycles,
                                      (unsigned long long)hw_fields);
}

/* The step position (in steps, fractional) at emulated time c. */
static double step_pos_at(int64_t c)
{
    return ((double)tick_last + (double)(c - tick_cyc) / tick_period - (double)k_due) / 2.0;
}

/* Tests: NFSC_STEPDUMP="n,n,...:dir" writes RAM before and after race steps n (counted from boot) to dir/pre_<n>.bin
 * and dir/step_<n>.bin, for state compares between settings at equal steps (as NFS II/III). */
static void step_dump(const char *what, int n)
{
    static const char *e = (const char *)1;
    if (e == (const char *)1) e = getenv("NFSC_STEPDUMP");
    const char *dir = e ? strchr(e, ':') : NULL;
    if (!dir) return;
    char key[24], list[512], path[1024];
    snprintf(key, sizeof key, ",%d,", n);
    snprintf(list, sizeof list, ",%.*s,", (int)(dir - e), e);
    if (!strstr(list, key)) return;
    snprintf(path, sizeof path, "%s/%s_%d.bin", dir + 1, what, n);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(psx_ram, 1, sizeof psx_ram, f); fclose(f); }
}

/* The simulation step (64 a second). */
void f_800b754c(void)
{
    step_dump("pre", steps + 1);
#ifdef PSX_READTRACE
    if (rt_step < 0) rt_step = getenv("NFSC_RT") ? atoi(getenv("NFSC_RT")) : 0;
    if (rt_step > 0 && steps + 1 == rt_step) memcpy(rt_pre, psx_ram, sizeof rt_pre);
#endif
    const int64_t c0 = R.cycles;
    /* K: the largest tick - 2p over the last 32 steps (a step never runs before it is due; a late one gives less).
     * Over the whole race it would keep values from the countdown, where the step count stands still. */
    if (in_race) {
        due_ring[due_n++ & 31] = RAMW(TICK) - 2 * (RAMW(SIM) + 1);
        k_due = INT32_MIN;
        for (unsigned k = 0; k < (due_n < 32 ? due_n : 32); k++) if (due_ring[k] > k_due) k_due = due_ring[k];
    }
    rec_800b754c();
    steps++;
    step_dump("step", steps);
    const int p = RAMW(SIM);
    if (in_race && nfs4_fps60) { snap_take(&hist[p & (kHist - 1)], p); hist_n++; } else hist_n = 0;
    if (trace > 1 && in_race)
        fprintf(stderr, "cars %08x %08x %08x %08x %08x | %08x\n", RAMW(0x80110ca0), RAMW(0x80110ca4),
                RAMW(0x80110ca8), RAMW(0x80110cac), RAMW(0x80110cb0), RAMW(0x80110d0c));
    if (trace && in_race)
        fprintf(stderr, "fps60: step %d sim %d tick %d K %d cycles %lld..%lld field %llu\n", steps, p, RAMW(TICK),
                k_due, (long long)c0, (long long)R.cycles, (unsigned long long)hw_fields);
}


/* Draw the race picture with cars and camera blended for emulated time `when` (minus `lag` steps).
 * After a cut (cut_kind), a failed confidence check (f_80085a2c) or an Original picture (the frame-rate plan's
 * fallback) the newest step was shown, `lag` steps ahead of the blend's place. The pictures after it go on from there
 * at half speed until they are back at the lag (about 6 steps, 0.1 s), so the shown time never runs backwards. */
static unsigned pics, held, unblended, cut_pics[4], conf_fails, recovering;
static void picture_at(int64_t when, double lag, int fixed)
{
    const int newest = RAMW(SIM);
    const double raw = step_pos_at(when);
    double pos = raw - lag;
    if (shown_pos > pos) {
        const double slow = shown_pos + 0.5 * (raw - last_raw);
        if (slow > pos) { pos = slow; recovering++; }
    }
    last_raw = raw;
    if (fixed >= 0) pos = newest - 1 + fixed / 65536.0;
    int i = (int)(pos < 0 ? pos - 1 : pos), q16 = (int)((pos - i) * 65536.0);
    if (i + 1 > newest) { i = newest - 1; q16 = 0x10000; held++; }   /* not computed yet: the newest step */
    if (i < newest - (kHist - 2)) { i = newest - (kHist - 2); q16 = 0; }
    const Snap *a = &hist[i & (kHist - 1)], *b = &hist[(i + 1) & (kHist - 1)];
    int ok = a->step == i && b->step == i + 1;
    int cuts = 0, kind = 0;
    if (ok) {
        snap_take(&now, newest);
        if ((kind = cut_kind(a, b, &now)) != 0) {
            cut_pics[kind]++;
            ok = 0;
            if (trace && kind == 1)
                fprintf(stderr, "fps60: mode cut %08x %08x | %08x %08x | %08x %08x\n", a->mode[0], a->mode[1], b->mode[0],
                        b->mode[1], now.mode[0], now.mode[1]);
        }
        else cuts = blend_put(a, b, q16);
    } else unblended++;
    pics++;
    if (trace)
        fprintf(stderr, "fps60: picture field %llu newest %d pos %.3f (step %d alpha %.3f) slack %.3f cuts %d cut %d held %u "
                "unblended %u cutpics %u/%u/%u recovering %u conf %u cam %d %d %d\n", (unsigned long long)hw_fields,
                newest, pos, i, q16 / 65536.0, newest - (pos + 1), cuts, kind, held, unblended, cut_pics[1], cut_pics[2],
                cut_pics[3], recovering, conf_fails, RAMW(cam_w[0]), RAMW(cam_w[1]), RAMW(cam_w[2]));
    blending = ok;
    draw();
    const double shown = blending ? i + q16 / 65536.0 : newest;   /* the confidence check may have cleared it */
    hw_picture_tag(shown, blending && q16 < 0x10000 ? HW_PIC_BLEND : HW_PIC_REAL);
    shown_pos = shown;
    blending = 0;
    if (ok) snap_put(&now);
}

/* The view builder (third-party name Camera_GetViewInfo), run inside the picture only (checked 2026-12-06: every
 * call of a race came from the picture). It fills a view (pointer in a1; the race's main view is 0x8011823c):
 * position +0..+8; rotation rows (16.16) +0xc camera-space X, +0x18 Y (scaled by 0xdc00/0x10000 for the screen's
 * aspect), +0x24 Z; translation +0x30..+0x38 (row . -position); the transposed matrix +0x3c..+0x5c, used by the
 * renderer; and the transpose without the Y scale +0x60..+0x80.
 * Widescreen: the X row, its translation and column 0 of both transposes are scaled by 3/4, so projection, culling
 * and clipping all see one camera with a view 4/3 wider (checked on screen: geometry at both sides drawn). */
void f_80085a2c(void)
{
    const uint32_t v = R.r[5];
    uint32_t args[4];
    memcpy(args, &R.r[4], sizeof args);
    rec_80085a2c();
    /* Confidence check (2026-12-08): the main view of a blended picture must turn less than 30 degrees from the last
     * picture's (real turns: at most 7.4 degrees a picture in a Hot Pursuit race, spins and crashes included; only
     * cuts turn more). Otherwise the picture is not drawn from the blend: the newest step's state is put back and the
     * view built again from it (the pictures after it go on from the newest step, see picture_at). */
    if (in_picture && v == 0x8011823cu) {
        double f[3], n = 0;
        for (int k = 0; k < 3; k++) { f[k] = RAMW(v + 0x24 + 4 * k); n += f[k] * f[k]; }
        n = n > 0 ? sqrt(n) : 1;
        for (int k = 0; k < 3; k++) f[k] /= n;
        const double dot = f[0] * last_fwd[0] + f[1] * last_fwd[1] + f[2] * last_fwd[2];
        if (blending && have_fwd && dot < 0.8660254) {   /* cos 30 degrees */
            snap_put(&now);
            blending = 0;
            conf_fails++;
            if (trace) fprintf(stderr, "fps60: confidence failed field %llu (turn %.1f degrees): newest step\n",
                               (unsigned long long)hw_fields, acos(dot < -1 ? -1 : dot) * 57.29578);
            memcpy(&R.r[4], args, sizeof args);
            rec_80085a2c();
            n = 0;
            for (int k = 0; k < 3; k++) { f[k] = RAMW(v + 0x24 + 4 * k); n += f[k] * f[k]; }
            n = n > 0 ? sqrt(n) : 1;
            for (int k = 0; k < 3; k++) f[k] /= n;
        }
        memcpy(last_fwd, f, sizeof f);
        have_fwd = 1;
    }
    if (nfs4_widescreen && in_picture) {
        static const uint16_t x_off[] = { 0x0c, 0x10, 0x14, 0x30, 0x3c, 0x48, 0x54, 0x60, 0x6c, 0x78 };
        for (unsigned k = 0; k < sizeof x_off / sizeof x_off[0]; k++)
            RAMW(v + x_off[k]) = (int32_t)hw_wide_x(RAMW(v + x_off[k]), nfs4_widescreen);
    }
    if (trace > 2) {
        fprintf(stderr, "view %08x in_picture %d field %llu:", v, in_picture, (unsigned long long)hw_fields);
        for (int k = 0; k < 33; k++) fprintf(stderr, " %d", RAMW(v + 4 * k));
        fprintf(stderr, "\n");
    }
}

/* The race picture (frame render: both views in split screen). */
void f_800b4170(void)
{
    pic_arg = R.r[4];
#ifdef PSX_READTRACE
    if (rt_step > 0 && steps == rt_step) {
        memcpy(rt_post, psx_ram, sizeof rt_post);   /* RAM as the picture finds it (the loop works between the two) */
        memset(psx_rt_map, 0, sizeof psx_rt_map);
        psx_rt_on = 1;
        rec_800b4170();
        psx_rt_on = 0;
        for (uint32_t w = 0; w < sizeof psx_rt_map; w++) {
            uint32_t b, a2;
            memcpy(&b, rt_pre + w * 4, 4); memcpy(&a2, rt_post + w * 4, 4);
            if ((psx_rt_map[w] & 4) && b != a2) fprintf(stderr, "rt %08x %08x %08x\n", 0x80000000u + w * 4, b, a2);
        }
        rt_step = 0;
        return;
    }
#endif
    static int fixed = -2;
    static double lag = -1;
    if (fixed == -2) fixed = getenv("NFSC_FPS60_ALPHA") ? (int)(atof(getenv("NFSC_FPS60_ALPHA")) * 65536.0) : -1;
    /* The lag (steps): the smallest that never asked for a step not yet computed, 2026-12-09, headless, Test Drive and
     * Hot Pursuit races on Landstrasse: pictures held at the newest step at 60 fps over 4,000-7,000 race fields:
     * lag 1.5: 1,235 and 2,390; 2: 1 and 0; 2.5: 0 and 0; 3: 0 and 0 (120 fps: 8-9 at 2-3, all after cuts). 2.5 steps
     * is 39 ms (3 was 47 ms). */
    if (lag < 0) lag = getenv("NFSC_FPS60_LAG") ? atof(getenv("NFSC_FPS60_LAG")) : 2.5;
    /* The runtime's frame-rate plan (one late policy for every game): the mode in force may be below the row (no
     * 120 Hz lock, or the host was late too often). Original: the game's own picture. */
    HwFieldPlan pl = { 0, 1 };
    if (nfs4_fps60 && in_race && !pic_arg) {
        pl = hw_field_plan(nfs4_fps60, RAMW(SIM));
        race_speed(pl.mode != HW_FR_ORIGINAL);
    }
    /* The pause panel (pic_arg not 0) and everything before the blend has history: the game's own picture, once. */
    if (pl.mode == HW_FR_ORIGINAL || !in_race || pic_arg || hist_n < 3 || tick_last < 0 || k_due == INT32_MIN) {
        if (trace && in_race)
            fprintf(stderr, "fps60: original picture field %llu newest %d arg %u mode %d cam %d %d %d\n",
                    (unsigned long long)hw_fields, RAMW(SIM), pic_arg, pl.mode, RAMW(cam_w[0]), RAMW(cam_w[1]),
                    RAMW(cam_w[2]));
        draw();
        if (in_race && !pic_arg) {
            shown_pos = RAMW(SIM);
            hw_picture_tag(shown_pos, HW_PIC_REAL);
        }
        return;
    }

    /* One picture per field, drawn at the start of its field. */
    static uint64_t last_field = ~0ull;
    if (last_field == hw_fields) {
        const uint64_t f0 = hw_fields;
        while (hw_fields == f0) {
            R.cycles += 256;
            PSX_POLL();
        }
    }
    last_field = hw_fields;
    pl = hw_field_plan(nfs4_fps60, RAMW(SIM));   /* this field's plan (the field may have changed while waiting) */

    /* 120 fps: a second picture in the field, handed to the screen by hw_present_mid after the first; the two are
     * placed half a field apart, the second where the 60 fps picture is (each is shown one render later on screen, the
     * same for both: the spacing stays even). The lag is the same in every mode and field.
     * Host late (pl.pictures 0): the race loop needs its picture, so it is drawn blended at the same lag as always
     * (never the newest step unblended, which was a picture 3 steps ahead of its neighbours). */
    const int64_t shown_at = hw_field_end_cycles + 566121;      /* the end of this field */
    const int two = pl.pictures == 2;
    picture_at(two ? shown_at - 566121 / 2 : shown_at, lag, fixed);
    if (two && hw_present_mid()) picture_at(shown_at, lag, fixed);
}

/* Precise vertices: near polygons (road, walls, fences) are cut into smaller ones by 0x800c6970 and 0x800ca380. They take
 * the corners to view space enlarged four times, halve the edges there (0x800c6014) and project the new corners. */
void f_800c6970(void) { hw_precise_enlarged(4, rec_800c6970); }
void f_800ca380(void) { hw_precise_enlarged(4, rec_800ca380); }
