/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hooks around recompiled functions of Need for Speed III: Hot Pursuit (SLUS-00620); listed in recomp.json "hooks". */
#include "psx_rec.h"
#include "psx_hw.h"
#include "psx_bios.h"
#include "rec_funcs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define RAMW(a) (*(int32_t *)(psx_ram + ((a) & 0x1FFFFF)))

/* Fast loading (2026-12-08). 0x800da1f4 reads from an open file (a0 file, a1 buffer, a2 bytes) and waits for the drive;
 * a race load (Start on the last menu to the first race step) spends most of its time in it (838 calls, 538 of 655
 * fields). The drive reads data faster only inside it; XA music keeps its speed. nfs3_fast_load: the factor, 1 = real
 * (settings row; tests: NFSC_FAST_LOAD=<factor>). */
int nfs3_fast_load = 1;

void f_800da1f4(void)
{
    static int env_read, tr;
    if (!env_read) {
        env_read = 1;
        if (getenv("NFSC_FAST_LOAD")) nfs3_fast_load = atoi(getenv("NFSC_FAST_LOAD"));
        tr = getenv("NFSC_TRACE_READS") != NULL;   /* tests: each read, with its fields */
    }
    const uint64_t f0 = hw_fields;
    const uint32_t a0 = R.r[4], a1 = R.r[5], a2 = R.r[6];
    hw_set_cd_speed(nfs3_fast_load);
    rec_800da1f4();
    hw_set_cd_speed(1);
    if (tr) {   /* with a checksum of the bytes read (FNV-1a) */
        uint32_t h = 2166136261u;
        for (uint32_t i = 0; i < a2 && i < 0x200000; i++) h = (h ^ psx_ram[(a1 + i) & 0x1FFFFF]) * 16777619u;
        fprintf(stderr, "read: fields %llu..%llu file %u buffer %08x bytes %u -> %d sum %08x\n", (unsigned long long)f0,
                (unsigned long long)hw_fields, a0, a1, a2, (int)R.r[2], h);
    }
}

/* Race timing (measured 2026-12-05): the race loop 0x8009c4e8 runs the simulation step 0x8009bf24 until the processed
 * step 0x801083e0 reaches the target 0x801083dc (= 2 x the 32 Hz timer tick 0x80125ff4, so 64 steps a second), then
 * draws one picture with 0x800992f8. The ticks are counted by 0x8009cbb8 (root-counter interrupt chain), which also
 * advances 0x80125e14. A picture costs about 640,000 emulated cycles, more than a field (566,121): the original draws
 * 53-58 pictures a second in a race, bound by the emulated CPU and GPU. */
#define TICK      0x80125ff4u
#define STEP_DONE 0x801083e0u
static int in_race;
static int trace = -1;
static int steps;

#ifdef PSX_READTRACE
/* Debug builds (-DPSX_READTRACE): NFSC_RT=<step> lists the RAM words step <step> (counted from boot) changed that the
 * picture after it reads (the state a blended picture must blend), as "rt addr before after". */
int psx_rt_on;
uint8_t psx_rt_map[0x200000 / 4];
static uint8_t rt_pre[0x200000], rt_post[0x200000];
static int rt_step = -1;
#endif

/* ---------------- 60 fps: one blended picture per field ----------------
 * Inside the race only, the emulated CPU runs 4x and the GPU draws 8x faster, so a picture fits in a field; the hook on
 * the picture draws exactly one per field and waits in emulated time for the next field when this one has its picture
 * (as NFS II, play-test round 3). What the picture shows is placed by time alone (the NFS1 method): the sim time shown
 * is the field's display time (its end) minus a fixed lag, converted to a step position with the timer ticks' times
 * (step p belongs to tick ceil(p/2), the odd one half a tick earlier). Nothing pulls the position towards the newest
 * step, so the shown time advances by exactly one field per field. The car and camera state of the two steps around
 * it is blended into RAM for the picture and the true values are put back after it; the simulation never reads it. */
int nfs3_fps60 = 0;

static int speed_on;
static void race_speed(int on)
{
    speed_on = on != 0;
    psx_cpi4 = on ? 1 : 4;
    hw_set_gpu_speed(on ? 3 : 0);
}

static void policy_reset(void);
void nfs3_set_fps60(int on)
{
    nfs3_fps60 = on;
    policy_reset();
    if (in_race) race_speed(on);
}

/* Widescreen (16:9), the NFS II way: for the race picture only, the camera matrix's camera-space X row is scaled by 3/4
 * and put back after it, so the projection, culling and clipping all see one camera with a view 4/3 wider, and
 * hw_set_wide_frames widens the output. Settings row; tests: NFSC_WIDESCREEN=1. */
int nfs3_widescreen = 0;
#define WS_ROW 0x800f7ab4u   /* camera matrix 0x800f7ab4..d4 (3x3, 16.16), row 0 (checked: 2026-12-05) */
static int32_t ws_saved[3];

void nfs3_set_widescreen(int on)
{
    nfs3_widescreen = on;
    if (in_race) hw_set_wide_frames(on);
}

/* The race picture, widened when widescreen is on. */
static void draw(void)
{
    const int ws = nfs3_widescreen && in_race;
    if (ws)
        for (int k = 0; k < 3; k++) {
            ws_saved[k] = RAMW(WS_ROW + 4 * k);
            RAMW(WS_ROW + 4 * k) = (int32_t)hw_wide_x(ws_saved[k], nfs3_widescreen);
        }
    rec_800992f8();
    if (ws)
        for (int k = 0; k < 3; k++) RAMW(WS_ROW + 4 * k) = ws_saved[k];
}

/* Widescreen HUD (2026-12-08). A race picture goes to the GPU as two linked lists: the 3D view (first packet a 9-word
 * drawing environment, then the sky and the scene) and the 2D on top (first packet a 6-word drawing environment; it
 * goes out at the start of the next picture, over the buffer drawn before). The 2D list holds only the HUD, in three
 * sections: the minimap's lines (a drawing area the size of the map box), the tachometer's needle and dial (a box the
 * size of the dial), then the rest over the whole screen (time, laps, speed, gear, frames, position, the pause menu).
 * Seen in all four views (bumper, near and far chase, hood; Triangle changes view): there is no cockpit or mirror.
 * With widescreen on, every packet of the 2D list is marked, so the hardware renderer draws the HUD at its 4:3 shape
 * and place. Found by listing pictures' packets with widescreen off and on (NFSC_LIST_LOG): the 2D list is the same,
 * every 3D packet differs. NFSC_TRACE_HUD=1 prints the lists marked. Open: the renderer narrows around each section's
 * drawing area, so the map's and the dial's content (small areas) sit right of their frames (PORTING-nfs3 section 9). */
struct hud_walk { int first, hud, mode, marked; };
static void hud_packet(uint32_t addr, unsigned n, void *user)
{
    struct hud_walk *w = user;
    if (!n || !w->hud) return;
    if (w->first) {   /* the first packet decides: a 6-word drawing environment opens the 2D list */
        w->first = 0;
        w->hud = n == 6 && (uint32_t)RAMW(addr + 4) >> 24 == 0xE3;
        if (!w->hud) return;
    }
    hw_hud_mark_packet(addr, n, w->mode);
    w->marked++;
}
static void hud_list(uint32_t madr)
{
    hw_hud_clear();
    if (!in_race || !nfs3_widescreen) return;
    struct hud_walk w = { 1, 1, nfs3_widescreen, 0 };
    hw_gpu_list_walk(madr, hud_packet, &w);
    static int tr = -1;
    if (tr < 0) tr = getenv("NFSC_TRACE_HUD") != NULL;
    if (tr) fprintf(stderr, "hud: field %llu list %06x marked %d\n", (unsigned long long)hw_fields, madr, w.marked);
}

/* State a picture reads that a step changes (read-trace, NFSC_RT, 2026-12-05). Cars: the list of record pointers at
 * 0x800f95cc (null-terminated, at most 20); per record the position (16.16) +0x98..+0xa0, the orientation matrix
 * (3x3, 16.16) +0xe4..+0x104 and its previous-step copy +0x1c8..+0x1e8. Camera: position 0x800f7a9c..a4, matrix
 * 0x800f7ab4..d4, and a second position triple 0x800f5fc4..cc. */
enum { kCars = 20, kHist = 8 };
#define CAR_LIST 0x800f95ccu
static const uint16_t car_off[] = { 0x98, 0x9c, 0xa0,
                                    0xe4, 0xe8, 0xec, 0xf0, 0xf4, 0xf8, 0xfc, 0x100, 0x104,
                                    0x1c8, 0x1cc, 0x1d0, 0x1d4, 0x1d8, 0x1dc, 0x1e0, 0x1e4, 0x1e8 };
enum { kCarWords = sizeof car_off / sizeof car_off[0] };
static const uint32_t cam_w[] = { 0x800f7a9cu, 0x800f7aa0u, 0x800f7aa4u,
                                  0x800f7ab4u, 0x800f7ab8u, 0x800f7abcu, 0x800f7ac0u, 0x800f7ac4u, 0x800f7ac8u,
                                  0x800f7accu, 0x800f7ad0u, 0x800f7ad4u,
                                  0x800f5fc4u, 0x800f5fc8u, 0x800f5fccu };
enum { kCamWords = sizeof cam_w / sizeof cam_w[0] };

/* Other words the picture reads but never writes that change between steps (read-trace of an alpha 0 / alpha 1 pair,
 * 2026-12-08): per car +0xbc, +0x3e4, +0x42c, +0x440, +0x858, +0x85c, and 0x801083b8 (a step count) and 0x80123468.
 * They are not blended (the nearer step's value is shown). */
static const uint16_t car_aux_off[] = { 0xbc, 0x3e4, 0x42c, 0x440, 0x858, 0x85c };
static const uint32_t aux_w[] = { 0x801083b8u, 0x80123468u };
enum { kAuxCar = sizeof car_aux_off / sizeof car_aux_off[0], kAux = sizeof aux_w / sizeof aux_w[0] };
typedef struct {
    int step;                       /* the processed step (0x801083e0) after it */
    uint32_t car_ptr[kCars];
    int32_t car[kCars][kCarWords];
    int32_t cam[kCamWords];
    int32_t cam_car, cam_mode;      /* the car the camera follows (0x800f7a88) and its view mode (0x800f7a90) */
    int32_t car_aux[kCars][kAuxCar], aux[kAux];   /* discrete state the picture reads (shown at the nearer step) */
} Snap;
static Snap hist[kHist];
#define CAM_CAR  0x800f7a88u
#define CAM_MODE 0x800f7a90u

static void snap_take(Snap *s, int step)
{
    s->step = step;
    for (int i = 0; i < kCars; i++) {
        const uint32_t p = (uint32_t)RAMW(CAR_LIST + 4 * i);
        s->car_ptr[i] = (p >> 24) == 0x80 ? p : 0;
        if (!s->car_ptr[i]) break;
        for (int k = 0; k < kCarWords; k++) s->car[i][k] = RAMW(p + car_off[k]);
        for (int k = 0; k < kAuxCar; k++) s->car_aux[i][k] = RAMW(p + car_aux_off[k]);
    }
    for (int k = 0; k < kAux; k++) s->aux[k] = RAMW(aux_w[k]);
    for (int k = 0; k < kCamWords; k++) s->cam[k] = RAMW(cam_w[k]);
    s->cam_car = RAMW(CAM_CAR);
    s->cam_mode = RAMW(CAM_MODE);
}

static void snap_put(const Snap *s)
{
    for (int i = 0; i < kCars && s->car_ptr[i]; i++) {
        for (int k = 0; k < kCarWords; k++) RAMW(s->car_ptr[i] + car_off[k]) = s->car[i][k];
        for (int k = 0; k < kAuxCar; k++) RAMW(s->car_ptr[i] + car_aux_off[k]) = s->car_aux[i][k];
    }
    for (int k = 0; k < kAux; k++) RAMW(aux_w[k]) = s->aux[k];
    for (int k = 0; k < kCamWords; k++) RAMW(cam_w[k]) = s->cam[k];
}

static int32_t lerp(int32_t a, int32_t b, int q16) { return a + (int32_t)(((int64_t)(b - a) * q16) >> 16); }
static int far(int32_t a, int32_t b, int32_t lim) { int64_t d = (int64_t)b - a; return d > lim || d < -lim; }

/* A 3x3 matrix (16.16) blended between two rotations: rows lerped, then made orthogonal again (Gram-Schmidt, row 0
 * first) with each row's length lerped from the two steps' lengths, so the blend is a rotation like its ends (a plain
 * lerp shrinks it by cos(angle / 2)). Only when both ends are orthogonal (rows within 1 % of perpendicular): a matrix
 * that carries a deliberate skew is lerped as it is. */
static int orthogonal(const int32_t *m)
{
    for (int r = 0; r < 3; r++)
        for (int t = r + 1; t < 3; t++) {
            double d = 0, n1 = 0, n2 = 0;
            for (int c = 0; c < 3; c++) {
                d += (double)m[3 * r + c] * m[3 * t + c];
                n1 += (double)m[3 * r + c] * m[3 * r + c];
                n2 += (double)m[3 * t + c] * m[3 * t + c];
            }
            if (n1 <= 0 || n2 <= 0 || fabs(d) > 0.01 * sqrt(n1 * n2)) return 0;
        }
    return 1;
}
static void mat_blend(int32_t *out, const int32_t *a, const int32_t *b, int q16)
{
    for (int k = 0; k < 9; k++) out[k] = lerp(a[k], b[k], q16);
    if (!orthogonal(a) || !orthogonal(b)) return;
    const double q = q16 / 65536.0;
    double v[3][3];
    for (int r = 0; r < 3; r++) {
        double la = 0, lb = 0;
        for (int c = 0; c < 3; c++) {
            la += (double)a[3 * r + c] * a[3 * r + c];
            lb += (double)b[3 * r + c] * b[3 * r + c];
            v[r][c] = out[3 * r + c];
        }
        for (int t = 0; t < r; t++) {   /* remove the parts along the rows before it (already unit length) */
            double d = 0;
            for (int c = 0; c < 3; c++) d += v[r][c] * v[t][c];
            for (int c = 0; c < 3; c++) v[r][c] -= d * v[t][c];
        }
        double n = 0;
        for (int c = 0; c < 3; c++) n += v[r][c] * v[r][c];
        if (n <= 0) return;   /* degenerate (never seen): keep the plain lerp */
        n = sqrt(n);
        for (int c = 0; c < 3; c++) v[r][c] /= n;
        const double len = sqrt(la) + (sqrt(lb) - sqrt(la)) * q;
        for (int c = 0; c < 3; c++) out[3 * r + c] = (int32_t)lrint(v[r][c] * len);
        for (int c = 0; c < 3; c++) v[r][c] = out[3 * r + c] / len;   /* the rounded row, unit length, for the next */
    }
}

/* One record's words blended: every word lerped, then each 3x3 matrix (mats: the index of its first word) blended
 * as a rotation. */
static void group_blend(int32_t *out, const int32_t *a, const int32_t *b, int n, int q16, const int *mats, int nmats)
{
    for (int k = 0; k < n; k++) out[k] = lerp(a[k], b[k], q16);
    for (int m = 0; m < nmats; m++) mat_blend(out + mats[m], a + mats[m], b + mats[m], q16);
}

/* A cut between two steps: the record moved more than 8 m or turned more than a quarter (crash reset, respawn) in one
 * step. Words 0..2 position, 3..11 the matrix. */
static int cut_between(const int32_t *p, const int32_t *q)
{
    int cut = far(p[0], q[0], 0x80000) || far(p[1], q[1], 0x80000) || far(p[2], q[2], 0x80000);
    for (int k = 3; k < 12; k++) cut |= far(p[k], q[k], 0x4000);
    return cut;
}

/* Write the state shown between steps a and b (q16 = 0..65536) into RAM: positions lerped, matrices blended as
 * rotations, each record (a car, the camera) as one group, all or nothing. Reset on cuts: a record that is not in
 * both steps or jumped (cut_between) is shown at the nearer of the two steps, never blended and never at the newest
 * step; when the camera jumped, changed its view mode (Triangle, the FINED and arrest scenes) or the car it follows,
 * or the car it follows jumped, the whole picture is shown at the nearer step (*whole_out 1). Returns the number of cut
 * records. */
static const int car_mats[] = { 3, 12 }, cam_mats[] = { 3 };
static int aux_on = 1;   /* tests: NFSC_FPS60_AUX=0 leaves them at the newest step (the 2026-12-05 state) */
static int blend_put(const Snap *a, const Snap *b, int q16, int *whole_out)
{
    int cuts = 0, whole = 0;
    const int near16 = q16 < 0x8000 ? 0 : 0x10000;
    if (a->cam_car != b->cam_car || a->cam_mode != b->cam_mode || cut_between(a->cam, b->cam)) whole = 1;
    for (int pass = 0; pass < 2; pass++) {   /* pass 0 finds whether the followed car jumped */
        for (int i = 0; i < kCars && b->car_ptr[i]; i++) {
            int j = 0;
            while (j < kCars && a->car_ptr[j] && a->car_ptr[j] != b->car_ptr[i]) j++;
            const int in_a = j < kCars && a->car_ptr[j] == b->car_ptr[i];
            const int cut = !in_a || cut_between(a->car[j], b->car[i]);
            if (pass == 0) {
                if (cut && (int32_t)b->car_ptr[i] == b->cam_car) whole = 1;
                continue;
            }
            int32_t v[kCarWords];
            if (!in_a) memcpy(v, b->car[i], sizeof v);   /* new in step b: as b has it */
            else group_blend(v, a->car[j], b->car[i], kCarWords, cut || whole ? near16 : q16, car_mats, 2);
            for (int k = 0; k < kCarWords; k++) RAMW(b->car_ptr[i] + car_off[k]) = v[k];
            if (in_a && aux_on)
                for (int k = 0; k < kAuxCar; k++)
                    RAMW(b->car_ptr[i] + car_aux_off[k]) = near16 ? b->car_aux[i][k] : a->car_aux[j][k];
            cuts += cut;
        }
    }
    int32_t c[kCamWords];
    group_blend(c, a->cam, b->cam, kCamWords, whole ? near16 : q16, cam_mats, 1);
    for (int k = 0; k < kCamWords; k++) RAMW(cam_w[k]) = c[k];
    if (aux_on)
        for (int k = 0; k < kAux; k++) RAMW(aux_w[k]) = near16 ? b->aux[k] : a->aux[k];
    *whole_out = whole;
    return cuts + whole;
}

/* Timer ticks: the emulated time of the newest tick and the tick period (averaged), for the step timeline. */
static int64_t tick_cyc;
static double tick_period = 1058400;
static int32_t tick_last = -1;
static int hist_n;

void f_8009c4e8(void)
{
    static int env_read;
    if (!env_read) {
        env_read = 1;
        trace = getenv("NFSC_TRACE_FPS60") != NULL;
        if (getenv("NFSC_FPS60")) nfs3_fps60 = atoi(getenv("NFSC_FPS60"));
        if (getenv("NFSC_WIDESCREEN")) nfs3_widescreen = atoi(getenv("NFSC_WIDESCREEN"));
    }
    static int hud_hooked;
    if (!hud_hooked++) hw_set_gpu_list_hook(hud_list);
    in_race = 1;
    hist_n = 0;
    policy_reset();
    race_speed(nfs3_fps60);
    hw_set_wide_frames(nfs3_widescreen);
    rec_8009c4e8();
    hw_set_wide_frames(0);
    race_speed(0);
    in_race = 0;
}

void f_8009cbb8(void)
{
    const int32_t t0 = RAMW(TICK);
    rec_8009cbb8();
    const int32_t t = RAMW(TICK);
    if (t == t0) return;
    /* The tick's interrupt is taken at the next event poll, so the raw time is late by a varying amount (measured:
     * the shown position then moved 0.97-1.18 steps per field instead of 1.07). The tick times follow a line instead:
     * predicted from the last one and the period, corrected by an eighth of each error. */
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
    if (trace && in_race) fprintf(stderr, "fps60: tick %d cycles %lld field %llu\n", t, (long long)R.cycles,
                                  (unsigned long long)hw_fields);
}

/* The step position (in steps, fractional) at emulated time c: tick k ends step 2k. */
static double step_pos_at(int64_t c)
{
    return 2.0 * tick_last + 2.0 * (double)(c - tick_cyc) / (double)tick_period;
}

/* Tests: NFSC_STEPDUMP="n,n,...:dir" writes RAM before and after race steps n (counted from the start of the run) to
 * dir/pre_<n>.bin and dir/step_<n>.bin, for state compares between settings at equal steps (as NFS II). */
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

void f_8009bf24(void)
{
    step_dump("pre", steps + 1);
#ifdef PSX_READTRACE
    if (rt_step < 0) rt_step = getenv("NFSC_RT") ? atoi(getenv("NFSC_RT")) : 0;
    if (rt_step > 0 && steps + 1 == rt_step) memcpy(rt_pre, psx_ram, sizeof rt_pre);
#endif
    const int64_t c0 = R.cycles;
    rec_8009bf24();
    steps++;
    step_dump("step", steps);
#ifdef PSX_READTRACE
    if (rt_step > 0 && steps == rt_step) memcpy(rt_post, psx_ram, sizeof rt_post);
#endif
    const int p = RAMW(STEP_DONE) + 1;   /* the loop counts the step after it returns */
    if (in_race && nfs3_fps60) { snap_take(&hist[p & (kHist - 1)], p); hist_n++; } else hist_n = 0;
    if (trace && in_race)
        fprintf(stderr, "fps60: step %d done %d target %d tick %d cycles %lld..%lld field %llu\n", steps, p,
                RAMW(0x801083dc), RAMW(TICK), (long long)c0, (long long)R.cycles, (unsigned long long)hw_fields);
}

static unsigned pics, held, unblended, skips, back_skips, mids;
static double last_shown = -1e9;   /* the sim position (steps) of the last race picture drawn */

/* Tests: NFSC_FPS60_LOCKLOSS=<percent> leaves out the 120 fps second picture in that share of fields (a fixed
 * pseudo-random pattern), as when the 120 Hz display lock is lost for a field, so that path runs headless. Late fields:
 * the runtime's NFSC_FORCE_LATE. */
static int lockloss_test(void)
{
    static int pct = -1;
    if (pct < 0) pct = getenv("NFSC_FPS60_LOCKLOSS") ? atoi(getenv("NFSC_FPS60_LOCKLOSS")) : 0;
    return pct > 0 && ((uint32_t)((hw_fields + 7919u) * 2654435761u) >> 8) % 100 < (uint32_t)pct;
}

/* Late host (play-test 2026-12-08, P3-1). Until 2026-12-08 a late field drew the newest step in the middle of the
 * series lagged by 3 steps (one picture 3 steps ahead, the next back): 141 out-of-line pictures in 1,400 fields with
 * 10 % of the fields late (headless, forced), 679 in 11,521 fields windowed at the play-test settings. Now the runtime's
 * frame-rate plan (psx_hw.h hw_field_plan) decides each field: the mode in force (120, 60 or Original pacing: the CPU
 * and GPU at their real speed, every picture the game draws, unblended) and the pictures to draw (0 when the host is
 * late at 60: the last picture stays, never a picture from another time; no second picture while the step stands
 * still, as in the pause menu). The lag stays 3.6 steps while the 120 row is selected, whatever the mode in force: it
 * never switches per field with the lock (that moved the shown time 0.6 steps back and forth, 29 switches in the
 * play-settings run). No picture is drawn behind the one before it (after Original pacing the lagged series waits,
 * repeating, until it passes the last picture shown). */
static void policy_reset(void) { last_shown = -1e9; }

/* The plan of this field (race only), with the CPU/GPU speed-up switched to its mode. */
static HwFieldPlan field_plan(void)
{
    const HwFieldPlan p = hw_field_plan(nfs3_fps60, RAMW(STEP_DONE));
    if ((p.mode > 0) != speed_on) {
        race_speed(p.mode > 0);
        if (trace) fprintf(stderr, "fps60: mode %d field %llu\n", p.mode, (unsigned long long)hw_fields);
    }
    return p;
}

static Snap now;   /* the true state while a blended picture is drawn */

/* The sim position (steps) of a picture shown at emulated time shown_at, lag steps behind. */
static double pos_at(int64_t shown_at, double lag, int fixed)
{
    if (fixed >= 0) return RAMW(STEP_DONE) - 1 + fixed / 65536.0;
    return step_pos_at(shown_at) - lag;
}

/* Blend the car and camera state at sim position pos into RAM; 1 when blended (snap_put(&now) after the picture puts
 * the true state back). *shown: the position the picture really shows (the nearer step on a cut). */
static int blend_at(double pos, double *shown)
{
    const int newest = RAMW(STEP_DONE);
    int i = (int)(pos < 0 ? pos - 1 : pos), q16 = (int)((pos - i) * 65536.0);
    if (i + 1 > newest) { i = newest - 1; q16 = 0x10000; held++; }   /* not computed yet: the newest step (behind pos) */
    if (i < newest - (kHist - 2)) { i = newest - (kHist - 2); q16 = 0; }
    const Snap *a = &hist[i & (kHist - 1)], *b = &hist[(i + 1) & (kHist - 1)];
    const int ok = a->step == i && b->step == i + 1;
    int cuts = 0, whole = 0;
    if (ok) {
        snap_take(&now, newest);
        cuts = blend_put(a, b, q16, &whole);
    } else unblended++;
    *shown = ok ? i + q16 / 65536.0 : newest;
    if (whole) *shown = i + (q16 < 0x8000 ? 0 : 1);   /* a whole-picture cut shows the nearer step */
    pics++;
    if (trace)
        fprintf(stderr, "fps60: picture field %llu newest %d pos %.3f (step %d alpha %.3f) shown %.3f slack %.3f cuts %d "
                "held %u unblended %u cam %d %d %d\n", (unsigned long long)hw_fields, newest, pos, i, q16 / 65536.0,
                *shown, newest - (pos + 1), cuts, held, unblended, RAMW(cam_w[0]), RAMW(cam_w[1]), RAMW(cam_w[2]));
    return ok;
}

/* Tests: NFSC_PICDUMP=<from>[-<to>]:<prefix> writes RAM as the picture sees it to <prefix>.<field>; 1 when the
 * picture was drawn here (read-trace builds). */
static int pic_dump(int ok)
{
    static const char *pd = (const char *)1;
    static uint64_t pd_from, pd_to;
    if (pd == (const char *)1) {
        pd = getenv("NFSC_PICDUMP");
        if (pd) {
            char *e;
            pd_from = pd_to = strtoull(pd, &e, 10);
            if (*e == '-') pd_to = strtoull(e + 1, NULL, 10);
        }
    }
    if (!pd || hw_fields < pd_from || hw_fields > pd_to) return 0;
    char path[1024];
    snprintf(path, sizeof path, "%s.%llu", strchr(pd, ':') + 1, (unsigned long long)hw_fields);
    FILE *f = fopen(path, "wb");
    if (f) { fwrite(psx_ram, 1, sizeof psx_ram, f); fwrite(psx_scratch, 1, sizeof psx_scratch, f); fclose(f); }
#ifdef PSX_READTRACE
    memset(psx_rt_map, 0, sizeof psx_rt_map);   /* and, in read-trace builds, <path>.map: the words it reads */
    psx_rt_on = 1;
    draw();
    psx_rt_on = 0;
    char mp[1024];
    snprintf(mp, sizeof mp, "%s.map", path);
    if ((f = fopen(mp, "wb"))) { fwrite(psx_rt_map, 1, sizeof psx_rt_map, f); fclose(f); }
    if (ok) snap_put(&now);
    return 1;
#else
    (void)ok;
    return 0;
#endif
}

/* Draw the picture at sim position pos, unless it would go back behind the last picture drawn: then nothing is drawn
 * (the last picture stays). A position more than the history (6 steps) behind is a new timeline (the tick clock
 * restarted): it is taken. */
static void picture_at(double pos)
{
    if (pos < last_shown - 1e-3 && last_shown - pos < kHist - 2) {
        back_skips++;
        if (trace) fprintf(stderr, "fps60: repeat picture field %llu newest %d pos %.3f behind %.3f\n",
                           (unsigned long long)hw_fields, RAMW(STEP_DONE), pos, last_shown);
        return;
    }
    double shown;
    const int ok = blend_at(pos, &shown);
    last_shown = shown;
    if (pic_dump(ok)) return;
    draw();
    hw_picture_tag(shown, ok && shown != (int)shown ? HW_PIC_BLEND : HW_PIC_REAL);
    if (ok) snap_put(&now);
}

/* The picture as the game has it (Original pacing): the newest step. */
static void picture_original(void)
{
    if (trace && in_race)
        fprintf(stderr, "fps60: original picture field %llu newest %d cam %d %d %d\n", (unsigned long long)hw_fields,
                RAMW(STEP_DONE), RAMW(cam_w[0]), RAMW(cam_w[1]), RAMW(cam_w[2]));
    draw();
    if (in_race) {
        last_shown = RAMW(STEP_DONE);
        hw_picture_tag(last_shown, HW_PIC_REAL);
    }
}

void f_800992f8(void)
{
#ifdef PSX_READTRACE
    if (rt_step > 0 && steps == rt_step) {
        memset(psx_rt_map, 0, sizeof psx_rt_map);
        psx_rt_on = 1;
        rec_800992f8();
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
    static double lag_env = -2;
    if (fixed == -2) fixed = getenv("NFSC_FPS60_ALPHA") ? (int)(atof(getenv("NFSC_FPS60_ALPHA")) * 65536.0) : -1;
    if (lag_env == -2) {
        lag_env = getenv("NFSC_FPS60_LAG") ? atof(getenv("NFSC_FPS60_LAG")) : -1;
        if (getenv("NFSC_FPS60_AUX")) aux_on = atoi(getenv("NFSC_FPS60_AUX"));
    }
    HwFieldPlan p = { HW_FR_ORIGINAL, 1 };
    if (nfs3_fps60 && in_race) p = field_plan();
    if (!(p.mode && hist_n >= 3 && tick_last >= 0)) {   /* Original pacing (or not enough history yet) */
        picture_original();
        return;
    }

    /* One picture per field (two at 120 fps), drawn at the start of its field. */
    static uint64_t last_field = ~0ull;
    if (last_field == hw_fields) {
        const uint64_t f0 = hw_fields;
        while (hw_fields == f0) {
            R.cycles += 256;
            PSX_POLL();
        }
        p = field_plan();   /* the new field's plan */
    }
    last_field = hw_fields;
    if (!p.mode) {   /* just fell back to Original pacing: this field's picture as the game has it */
        picture_original();
        return;
    }
    if (!p.pictures) {   /* host behind: no picture this field (repeat), never the newest step in the lagged series */
        skips++;
        if (trace) fprintf(stderr, "fps60: skip picture field %llu newest %d (late)\n", (unsigned long long)hw_fields,
                           RAMW(STEP_DONE));
        return;
    }

    /* 120 fps: the picture function flips to the picture drawn before it (its HUD list goes out at the start of the
     * next call), so the screen shows each picture one render later. The first picture of a field is shown at the
     * field's end; hw_present_mid hands the picture on display (the field before's second one) to the field's first
     * refresh; the second picture, shown at the middle of the next field, is placed half a field later. That is half
     * a field (0.53 steps) further ahead of the newest step, so the lag is 3.6 steps at 120 fps (3.0 left 0.10 steps),
     * for every picture while 120 is selected, with or without the second picture. */
    const double lag = lag_env >= 0 ? lag_env : nfs3_fps60 == 2 ? 3.6 : 3.0;
    const int64_t shown_at = hw_field_end_cycles + 566121;      /* the end of this field */
    uint32_t args[4];
    memcpy(args, &R.r[4], sizeof args);
    const uint32_t ra = R.r[31];
    picture_at(pos_at(shown_at, lag, fixed));
    if (p.pictures >= 2 && !lockloss_test() && hw_present_mid()) {
        memcpy(&R.r[4], args, sizeof args);   /* the same arguments (a0 picks the picture path) */
        R.r[31] = ra;
        mids++;
        picture_at(pos_at(shown_at + 566121 / 2, lag, fixed));
    }
}

/* Tests: NFSC_SKIP_INTRO=<pad bits, hex> sets the intro skip at start (headless runs have no settings rows). */
__attribute__((constructor)) static void skip_intro_env(void)
{
    if (getenv("NFSC_SKIP_INTRO")) hw_set_intro_skip((uint16_t)strtoul(getenv("NFSC_SKIP_INTRO"), NULL, 16));
}

/* The race view's camera setup (2026-12-08): 0x800729dc(a0 player, a1 view record, a2 mode) copies the camera position
 * 0x800f7a9c into the view record (+0..+8), may move it away from walls (0x80071874, by the track), finds the camera's
 * track slice (0x8006a428) and builds the view matrix (+0xc..) from the camera matrix 0x800f7ab4 (or the followed
 * car's for mode 1) with the picture's aspect, and the translation (+0x30..). Tests: NFSC_TRACE_VIEW=1 prints its
 * input and output per call. */
void f_800729dc(void)
{
    static int tr = -1;
    if (tr < 0) tr = getenv("NFSC_TRACE_VIEW") != NULL;
    const uint32_t v = R.r[5], vmode = R.r[6], pl = R.r[4];
    rec_800729dc();
    if (tr && in_race)
        fprintf(stderr, "view: field %llu player %u mode %u cam %d %d %d -> pos %d %d %d m %d %d %d %d %d %d %d %d %d\n",
                (unsigned long long)hw_fields, pl, vmode, RAMW(cam_w[0]), RAMW(cam_w[1]), RAMW(cam_w[2]), RAMW(v),
                RAMW(v + 4), RAMW(v + 8), RAMW(v + 12), RAMW(v + 16), RAMW(v + 20), RAMW(v + 24), RAMW(v + 28),
                RAMW(v + 32), RAMW(v + 36), RAMW(v + 40), RAMW(v + 44));
}

/* Precise vertices: near polygons (road, walls, fences) are cut into smaller ones by 0x800b1168 and 0x800b3c18. They take
 * the corners to view space enlarged four times, halve the edges there (0x800b084c) and project the new corners. */
void f_800b1168(void) { hw_precise_enlarged(4, rec_800b1168); }
void f_800b3c18(void) { hw_precise_enlarged(4, rec_800b3c18); }
