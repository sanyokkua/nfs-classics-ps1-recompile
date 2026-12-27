/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hooks around recompiled functions of Need for Speed (SLUS-00204); listed in recomp.json "hooks". */
#include "psx_rec.h"
#include "psx_hw.h"
#include "psx_bios.h"
#include "rec_funcs.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* Fast loading. 0x800142a8 loads one file: it starts a CD read and busy-waits for the read callback
 * (flag 0x800dbea8); a race load spends about 65 % of its time in that wait. Faster CD reads everywhere make the game
 * report disc errors, so the drive is only faster while a file loads, and only 2x: at 3x and more the game's
 * CdlGetlocL finds the drive already paused (header not valid, error 80h) and retries (5 errors at 3x, 7 at 4x, boot
 * fails at 8x; 0 at 2x; measured 2026-12-04). A faster emulated CPU during loads saves under 0.5 s: the wait is the
 * drive. nfs1_fast_load: 1 = real speed, else the factor (set by the settings row). */
int nfs1_fast_load = 1;

/* Widescreen. 0x8001819c is the race: it loops sim steps and draws until the race ends. The GTE widescreen hack is on
 * only inside it, so menus and loading screens keep their 4:3 layout. nfs1_widescreen is set by the settings row;
 * a change takes effect at the next frame of a race. */
int nfs1_widescreen = 0;
static int in_race;
static int mirror_pass;   /* the cockpit's rear-view mirror is being drawn (f_8001a484) */

void nfs1_set_widescreen(int on)
{
    nfs1_widescreen = on;
    if (in_race) { hw_set_widescreen(mirror_pass ? 0 : on); hw_set_wide_frames(on); }
}

/* Widescreen HUD (2026-12-08). A race picture is one GPU list; its packets come in sections, each opened by a
 * drawing-environment packet (first word E3h, drawing area): 1 the sky, 2 the 3D view, 3 on the 2D. From section 3:
 * in the cockpit view a 9-word environment packet opens the rear-view mirror (a small 3D view, top right: a 60x23
 * box at x 260-319, y 47-69), then come the car interior (32x32 textured tiles over the whole width, the mirror's
 * frame, the gauge needles), then the HUD (the first 12-word textured gouraud quad, 3Ch, is the HUD's first digit; the
 * chase view starts there), the minimap and the lap record in sections of their own. With widescreen on, the hardware
 * renderer draws the HUD narrowed to its 4:3 shape and place, and the car interior with edge fill (round gauges in
 * the middle, the outer part stretched to the screen's edges).
 * The mirror (its box, its picture and its frame: the one interior packet whose box holds the mirror's box) is
 * narrowed to its 4:3 place and shape like the HUD, and its picture is projected without the widescreen narrowing
 * (f_8001a484), so it fills its frame. Before (2026-12-08 play-test) the mirror was edge-filled: the frame reached the
 * right edge, the picture stayed in its unmoved box, and the main view showed through the left fifth of the frame.
 * Found by listing one picture's packets with widescreen off and on (NFSC_LIST_LOG): from section 3 on the packets
 * are the same; before it, every 3D packet differs. Single view only (split screen keeps the stretch). */
#define RAMW(a) (*(int32_t *)(psx_ram + ((a) & 0x1FFFFCu)))
struct hud_walk { int env, mirror, hud, mode, edge, narrow, frame, ox, oy, box, bx0, by0, bx1, by1, keep; };

/* The screen box of a polygon or sprite packet (coordinates as in the packet), 0 for other packets. */
static int packet_box(uint32_t addr, unsigned n, int *x0, int *y0, int *x1, int *y1)
{
    const uint32_t c = (uint32_t)RAMW(addr + 4) >> 24;
    int xs[4], ys[4], nv = 0;
    if (c >= 0x20 && c < 0x40) {
        const int quad = c & 8, tex = c & 4, sh = c & 0x10;
        unsigned k = 1;
        for (int v = 0; v < (quad ? 4 : 3); v++) {
            if (sh && v) k++;
            if (k >= n) return 0;
            const uint32_t p = (uint32_t)RAMW(addr + 4 + 4 * k);
            xs[nv] = (int)(p << 21) >> 21;
            ys[nv++] = (int)((p >> 16) << 21) >> 21;
            k += tex ? 2 : 1;
        }
    } else if (c >= 0x60 && c < 0x80 && n >= 2) {
        const uint32_t p = (uint32_t)RAMW(addr + 8);
        int w = 1, h = 1;
        if ((c & 0x18) == 0x10) w = h = 8;
        else if ((c & 0x18) == 0x18) w = h = 16;
        else if ((c & 0x18) == 0) {
            const unsigned k = c & 4 ? 3 : 2;
            if (k >= n) return 0;
            const uint32_t wh = (uint32_t)RAMW(addr + 4 + 4 * k);
            w = (int)(wh & 0xFFFF);
            h = (int)(wh >> 16);
        }
        xs[0] = (int)(p << 21) >> 21;
        ys[0] = (int)((p >> 16) << 21) >> 21;
        xs[1] = xs[0] + w;
        ys[1] = ys[0] + h;
        nv = 2;
    }
    if (!nv) return 0;
    *x0 = *x1 = xs[0];
    *y0 = *y1 = ys[0];
    for (int i = 1; i < nv; i++) {
        if (xs[i] < *x0) *x0 = xs[i];
        if (xs[i] > *x1) *x1 = xs[i];
        if (ys[i] < *y0) *y0 = ys[i];
        if (ys[i] > *y1) *y1 = ys[i];
    }
    return 1;
}

/* The mirror's frame reaches 7 pixels past the screen's right edge, where the 4:3 picture cuts it and the mirror's
 * box ends (x 319). Narrowed to its 4:3 place, that part would show beside the box with the main view inside it: the
 * frame (a textured quad, 2Ch-2Fh, edges along the axes) is cut at the box's right edge, its texture with it. Only
 * the packet in this picture's list changes (the game writes it again for each picture). */
static void clip_frame(uint32_t addr, unsigned n, int limit)
{
    if (n != 9 || ((uint32_t)RAMW(addr + 4) >> 24 & 0xFC) != 0x2C) return;
    int x[4], u[4], x0 = 1 << 30, x1 = -(1 << 30), u0 = 0, u1 = 0;
    for (int v = 0; v < 4; v++) {
        x[v] = (int)((uint32_t)RAMW(addr + 8 + 8 * v) << 21) >> 21;
        u[v] = (int)((uint32_t)RAMW(addr + 12 + 8 * v) & 0xFF);
        if (x[v] < x0) { x0 = x[v]; u0 = u[v]; }
        if (x[v] > x1) { x1 = x[v]; u1 = u[v]; }
    }
    if (x1 <= limit || x1 == x0) return;
    for (int v = 0; v < 4; v++)
        if (x[v] > limit) {
            const uint32_t pa = addr + 8 + 8 * v, ta = addr + 12 + 8 * v;
            const int nu = u[v] - ((x[v] - limit) * (u1 - u0) + (x1 - x0) / 2) / (x1 - x0);
            RAMW(pa) = (int32_t)(((uint32_t)RAMW(pa) & 0xFFFF0000u) | (uint32_t)(limit & 0x7FF));
            RAMW(ta) = (int32_t)(((uint32_t)RAMW(ta) & 0xFFFFFF00u) | (uint32_t)(nu & 0xFF));
        }
}

static void hud_packet(uint32_t addr, unsigned n, void *user)
{
    struct hud_walk *w = user;
    const uint32_t w0 = (uint32_t)RAMW(addr + 4);
    if (n >= 3 && w0 >> 24 == 0xE3) {   /* the mirror's 9-word environment does not count as a section */
        const uint32_t w1 = (uint32_t)RAMW(addr + 8);
        w->mirror = n == 9;
        if (!w->mirror) {
            w->env++;
            w->ox = (int)(w0 & 0x3FF);          /* drawing area's top left: the picture buffer's origin */
            w->oy = (int)(w0 >> 10 & 0x1FF);
        } else {                                /* the mirror's box, in picture coordinates */
            w->box = 1;
            w->bx0 = (int)(w0 & 0x3FF) - w->ox;
            w->by0 = (int)(w0 >> 10 & 0x1FF) - w->oy;
            w->bx1 = (int)(w1 & 0x3FF) - w->ox;
            w->by1 = (int)(w1 >> 10 & 0x1FF) - w->oy;
        }
    }
    if (!w->hud && !w->mirror && w->env >= 3 && n == 12 && w0 >> 24 == 0x3C) w->hud = 1;
    if (!n) return;
    int frame = 0, x0, y0, x1, y1;
    if (w->box && !w->mirror && w->env >= 3 && !w->hud && packet_box(addr, n, &x0, &y0, &x1, &y1))
        frame = x0 <= w->bx0 && x1 >= w->bx1 && y0 <= w->by0 && y1 >= w->by1 && x1 - x0 < 2 * (w->bx1 - w->bx0 + 1);
    if (frame) clip_frame(addr, n, w->bx1 + 1);
    /* Over the dash tiles (32 wide), a piece inside the kept middle (the wheel's halves, needles) is narrowed whole:
     * the wheel's right half reaches into the stretched band of nfs1_keep and would be widened. */
    const int over = w->keep && !frame && w->env >= 3 && !w->hud && !w->mirror && packet_box(addr, n, &x0, &y0, &x1, &y1) &&
                     x1 - x0 != 32 && x0 >= 160 - 96 && x1 <= 160 + 96;
    if (w->mirror || frame || over) { hw_hud_mark_packet(addr, n, w->mode); w->narrow++; w->frame += frame; }
    else if (w->env >= 3 && !w->hud) { hw_hud_mark_packet(addr, n, w->mode | HW_HUD_EDGE); w->edge++; }
    else if (w->env >= 3) { hw_hud_mark_packet(addr, n, w->mode); w->narrow++; }
}
/* Edge fill's 4:3 ranges for the Lamborghini Diablo's dashboard (the player's car 0x8010d1fc = 1, the default car;
 * picture pixels from the centre): the gauges and the wheel (-96..64) and the two round air vents on the right
 * (88..176; the tiles reach x 336). The stretch goes to the plain dash between the small gauge and the vents (64..88,
 * 2.4x at 16:9) and to the left 64 pixels. Before (2026-12-08 play-test) the default (-96..96) put the vents in the
 * stretched outer part, so they were ovals. The other seven cars keep the default: with these ranges the Viper's
 * tachometer and the 512TR's dash edge reach into the 64..88 band (2026-12-09 shots of all eight cockpits). */
static const int16_t nfs1_keep[] = { -96, 64, 88, 176 };
static void hud_list(uint32_t madr)
{
    hw_hud_clear();
    const int keep = RAMW(0x8010d1fc) == 1;
    hw_set_hud_keep(keep ? nfs1_keep : NULL, keep ? 2 : 0);
    if (!in_race || !nfs1_widescreen || RAMW(0x800db4e4) != 0) return;
    struct hud_walk w = { 0, 0, 0, nfs1_widescreen, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, keep };
    hw_gpu_list_walk(madr, hud_packet, &w);
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_HUD") != NULL;
    if (trace) fprintf(stderr, "hud: field %llu list %06x sections %d, packets edge %d narrow %d (mirror frame %d)\n",
                       (unsigned long long)hw_fields, madr, w.env, w.edge, w.narrow, w.frame);
}

void f_8001819c(void)
{
    static int hud_hooked;
    if (!hud_hooked++) hw_set_gpu_list_hook(hud_list);
    static int env_read;
    if (!env_read) {   /* tests: NFSC_WIDESCREEN=1 */
        env_read = 1;
        if (getenv("NFSC_WIDESCREEN")) nfs1_widescreen = atoi(getenv("NFSC_WIDESCREEN"));
    }
    in_race = 1;
    hw_set_widescreen(nfs1_widescreen);
    hw_set_wide_frames(nfs1_widescreen);
    rec_8001819c();
    hw_set_widescreen(0);
    hw_set_wide_frames(0);
    hw_set_gpu_speed(0);
    in_race = 0;
    mirror_pass = 0;
}

void f_800142a8(void)
{
    static int env_read;
    if (!env_read) {   /* tests: NFSC_FAST_LOAD=<factor> */
        env_read = 1;
        if (getenv("NFSC_FAST_LOAD")) nfs1_fast_load = atoi(getenv("NFSC_FAST_LOAD"));
    }
    hw_set_cd_speed(nfs1_fast_load);
    rec_800142a8();
    hw_set_cd_speed(1);
}

/* ---------------- 60/120 fps: interpolated renders between sim steps ----------------
 * The race loop (0x8001819c) runs the fixed-step sim 0x80017ff4 until it has caught up with the 33.3 Hz tick, then
 * renders once (0x80048574); the render swaps its own ordering table and flips the display (DrawSync, PutDispEnv,
 * DrawOTag) and never waits for a vblank. With nfs1_fps60 on, the render hook keeps rendering, once per emulated
 * field (twice at 120 fps), until the next sim step is due. Each picture has a fixed place in time: its field's start
 * (or the middle of the field for the second picture at 120 fps) minus a constant lag of one step and half a field.
 * The car and camera state at that time is blended between the two snapshots around it (the last three steps are
 * kept, so the time always lies between two of them: no clamping), written into RAM for the render and put back
 * afterwards. The sim never reads the blended values. Render-rate counters (HUD blink, brake-light texture refresh,
 * hold-Down HUD toggle, wheel-motion test) are saved and restored around every render after the first one of a step,
 * so they keep the original rate. Addresses: docs/PORTING-nfs1.md, "60 fps" and "60/120 fps rework (2026-12-08)". */
int nfs1_fps60 = 0;

#define GP 0x800dad6cu

enum { kCarsMax = 9, kCarWords = 20, kCamWords = 6, kHist = 3 };
/* Per car: position x,y,z; angles pitch,yaw,roll; steer; matrix (9); body roll, pitch; bounce (2). */
static const uint16_t car_off[kCarWords] = { 0x00, 0x04, 0x08, 0x0C, 0x10, 0x14, 0x18,
                                             0x24, 0x28, 0x2C, 0x30, 0x34, 0x38, 0x3C, 0x40, 0x44,
                                             0x368, 0x36C, 0x42C, 0x430 };
static const uint8_t car_angle[kCarWords] = { 0, 0, 0, 1, 1, 1 };   /* 24-bit angles wrap */
static const uint16_t cam_off[kCamWords] = { 0x14, 0x18, 0x1C, 0x44, 0x48, 0x4C };

/* One sim step's state as the render reads it. Camera record (*0x800f7e24): +0x00 the view (0 cockpit, 1-3 bumper
 * and chase views, 0x10 while the view changes; found 2026-12-08 by pressing Triangle every 5 s), +0x10 the car it
 * follows (the player's, car 0). */
typedef struct {
    int ncars;
    uint32_t car[kCarsMax], cam, cam_car;
    int32_t cv[kCarsMax][kCarWords], flag[kCarsMax], slice[kCarsMax], along[kCarsMax], astep[kCarsMax];
    int32_t mv[kCamWords], cam_slice, cam_view;
    int32_t step;   /* gp[0x40] after the step */
    int64_t t;      /* when the step's tick came (R.cycles) */
} Snap;
static Snap hist[kHist];   /* hist[0] is the newest step */
static int nhist;
/* Per car: the last step's advance along the track (+0x3A0), measured while the car stayed in one slice. */
static int32_t along_step[kCarsMax];
static int renders_since_step;
static int in_render;
static int64_t shown_t = INT64_MIN;   /* the time (as sim state) of the newest picture drawn */
static int32_t shown_step = -1;      /* the step of the game's own picture drawn last, while its snapshot is due */

static void take(Snap *s)
{
    s->ncars = RAMW(0x8010d1d4);
    if (s->ncars < 0) s->ncars = 0;
    if (s->ncars > kCarsMax) s->ncars = kCarsMax;
    for (int i = 0; i < s->ncars; i++) {
        uint32_t c = (uint32_t)RAMW(0x8010c720u + 4u * i);
        s->car[i] = c;
        if ((c & 0xFFE00000u) != 0x80000000u) { s->car[i] = 0; continue; }
        for (int k = 0; k < kCarWords; k++) s->cv[i][k] = RAMW(c + car_off[k]);
        s->flag[i] = RAMW(c + 0x20);
        s->slice[i] = RAMW(c + 0x48);
        s->along[i] = RAMW(c + 0x3A0);
    }
    s->cam = (uint32_t)RAMW(0x800f7e24);
    if ((s->cam & 0xFFE00000u) != 0x80000000u) s->cam = 0;
    for (int k = 0; s->cam && k < kCamWords; k++) s->mv[k] = RAMW(s->cam + cam_off[k]);
    s->cam_slice = s->cam ? RAMW(s->cam + 0x3C) : 0;
    s->cam_view = s->cam ? RAMW(s->cam) : 0;
    s->cam_car = s->cam ? (uint32_t)RAMW(s->cam + 0x10) : 0;
}

static int32_t blend(int32_t a, int32_t b, int angle, int q16)
{
    int32_t d = b - a;
    if (angle) d = (int32_t)((uint32_t)d << 8) >> 8;   /* shortest way round a 24-bit circle */
    return a + (int32_t)(((int64_t)d * q16) >> 16);
}

/* A cut between two steps: more than 8 m in one step (the fastest car does about 2.5 m), or more than one track
 * slice. */
static int jumped(int32_t a, int32_t b) { int32_t d = b - a; return d > 0x80000 || d < -0x80000; }
static int far_slice(int32_t a, int32_t b) { return b - a > 1 || a - b > 1; }
static int jumped3(const int32_t *a, const int32_t *b) { return jumped(a[0], b[0]) || jumped(a[1], b[1]) || jumped(a[2], b[2]); }

/* Car i can be blended from a to b: the same car, not respawned, not teleported. */
static int car_ok(const Snap *a, const Snap *b, int i)
{
    const uint32_t c = b->car[i];
    return c && i < a->ncars && a->car[i] == c && a->flag[i] == b->flag[i] && !far_slice(a->slice[i], b->slice[i]) &&
           !jumped3(a->cv[i], b->cv[i]);
}

/* The camera and the car it follows, as one group: both blend, or the picture is the step's own. Also a cut: a view
 * change, another followed car, a camera jump. */
static int group_ok(const Snap *a, const Snap *b)
{
    if (!b->cam || a->cam != b->cam || a->cam_view != b->cam_view || a->cam_car != b->cam_car ||
        far_slice(a->cam_slice, b->cam_slice) || jumped3(a->mv, b->mv))
        return 0;
    for (int i = 0; i < b->ncars; i++)
        if (b->car[i] == b->cam_car && !car_ok(a, b, i)) return 0;
    return 1;
}

/* Every word a blended render changes is saved here first and put back after the render, so the sim state is exactly
 * the step's own afterwards, whichever snapshots were blended. */
static struct { uint32_t a; int32_t v; } undo[kCarsMax * (kCarWords + 2) + kCamWords + 1];
static int nundo;
static void put(uint32_t a, int32_t v)
{
    undo[nundo].a = a;
    undo[nundo++].v = RAMW(a);
    RAMW(a) = v;
}
static void undo_all(void)
{
    while (nundo > 0) { nundo--; RAMW(undo[nundo].a) = undo[nundo].v; }
}

/* Write the blend of a and b (q16 = alpha in 16.16) into RAM. Only cars and the camera that are still the same
 * records in the newest step are written (the render draws the newest step's lists). */
static void write_blend(const Snap *a, const Snap *b, int q16)
{
    const Snap *n = &hist[0];
    for (int i = 0; i < b->ncars; i++) {
        uint32_t c = b->car[i];
        if (!car_ok(a, b, i) || i >= n->ncars || n->car[i] != c)
            continue;   /* new, respawned or teleported: show it where it is */
        for (int k = 0; k < kCarWords; k++)
            put(c + car_off[k], blend(a->cv[i][k], b->cv[i][k], car_angle[k], q16));
        /* The track slice picks the road pieces drawn round the car: take it from the nearer step, or the old
         * position is drawn on the new slice's road (the near road and roadside jump). */
        put(c + 0x48, q16 < 0x8000 ? a->slice[i] : b->slice[i]);
        /* +0x3A0 is the distance along that slice (16.16; back to about 0 when the car enters the next slice). The
         * chase camera is placed from it: left at the new step's value it puts the camera about a metre ahead of the
         * blended car, inside it (the car vanished for a picture every slice in the near chase view). Blend it on
         * the chosen slice; across a slice change, step from the nearer end by the last same-slice advance. */
        const int32_t e = a->slice[i] == b->slice[i] ? b->along[i] - a->along[i] : b->astep[i];
        put(c + 0x3A0, q16 < 0x8000 ? a->along[i] + (int32_t)(((int64_t)e * q16) >> 16)
                                    : b->along[i] - (int32_t)(((int64_t)e * (0x10000 - q16)) >> 16));
    }
    if (b->cam && b->cam == n->cam) {   /* group_ok was checked by the caller */
        for (int k = 0; k < kCamWords; k++) put(b->cam + cam_off[k], blend(a->mv[k], b->mv[k], k >= 3, q16));
        put(b->cam + 0x3C, q16 < 0x8000 ? a->cam_slice : b->cam_slice);
    }
}

/* Widescreen for the track and scenery. Most of the 3D world does not go through the GTE's perspective step (the
 * GTE hack only reaches RotTransPers users: cars, gantries, signs). 0x80045cc0 transforms a batch of track and
 * scenery vertices to camera space with the GTE (MVMVA, matrix = 5th argument, translation = 4th) and projects them
 * on the CPU (0x80045568: x * recip(z) + centre). Scaling the camera matrix's X row and the X translation by 3/4 for
 * that call narrows camera-space X exactly as the GTE hack narrows screen X, so the road, terrain and roadside sprites
 * widen with the cars; the game's own near-plane and screen clipping then work on the wider view. */
static int ws_on(void) { return in_race && nfs1_widescreen && !mirror_pass; }

/* 0x8001a484 sets a view's projection: centre (0x800dbec0/0x800dbec4 for the CPU projectors, and the GTE's offset)
 * and distance. The race calls it for the main view (centre x 160) and, in the cockpit view, for the rear-view mirror
 * (a 60x23 box at the top right; centre x 38). The mirror is drawn without the widescreen narrowing, at its 4:3 shape,
 * and the HUD marks narrow its whole section (box, picture and frame) to its 4:3 place (hud_packet). */
void f_8001a484(void)
{
    rec_8001a484();
    const int m = in_race && RAMW(0x800dbec0u) != 160;
    /* The GTE narrowing off for the mirror only; the pictures stay marked wide (hw_set_wide_frames, f_8001819c), so a
     * field that ends while the mirror is drawn is still shown wide. */
    if (m != mirror_pass && in_race && nfs1_widescreen) hw_set_widescreen(m ? 0 : nfs1_widescreen);
    mirror_pass = m;
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_VIEWS") != NULL;
    if (trace && in_race)
        fprintf(stderr, "view: field %llu centre %d %d\n", (unsigned long long)hw_fields, RAMW(0x800dbec0u), RAMW(0x800dbec4u));
}

void f_80045cc0(void)
{
    if (!ws_on()) { rec_80045cc0(); return; }
    const uint32_t m = (uint32_t)RAMW(R.r[29] + 0x10), t = R.r[7];
    static const uint16_t row_x[3] = { 0x00, 0x0C, 0x18 };   /* the matrix is stored by columns */
    int32_t saved[4];
    for (int k = 0; k < 3; k++) {
        saved[k] = RAMW(m + row_x[k]);
        RAMW(m + row_x[k]) = (int32_t)hw_wide_x(saved[k], nfs1_widescreen);
    }
    saved[3] = RAMW(t);
    RAMW(t) = (int32_t)hw_wide_x(saved[3], nfs1_widescreen);
    rec_80045cc0();
    RAMW(t) = saved[3];
    for (int k = 2; k >= 0; k--) RAMW(m + row_x[k]) = saved[k];
}

static void precise(int32_t x, int32_t y, int32_t z, int32_t ix, int32_t iy);
static int beyond_near(int32_t z);

/* The same 3/4 for the two other camera-space users of the race view: 0x800458ac projects one camera-space point
 * (x, y, z words at a0; the car shadow's corners), and 0x800453fc leaves the camera-space slope dx/dz at 0x800f8658
 * that the projectors use to move points behind the near plane onto it. */
void f_800458ac(void)
{
    const uint32_t p = R.r[4], q = R.r[5];
    const int32_t x = RAMW(p);
    if (ws_on()) RAMW(p) = (int32_t)hw_wide_x(x, nfs1_widescreen);
    rec_800458ac();
    /* precise vertices (see precise() below): (x/y/z words in, screen x/y halfwords out) */
    if (hw_precise_wanted() && beyond_near(RAMW(p + 8)))
        precise(RAMW(p), RAMW(p + 4), RAMW(p + 8), (int16_t)psx_r16(q), (int16_t)psx_r16(q + 2));
    if (ws_on()) RAMW(p) = x;
}

void f_800453fc(void)
{
    rec_800453fc();
    if (ws_on()) RAMW(0x800f8658u) = (int32_t)hw_wide_x(RAMW(0x800f8658u), nfs1_widescreen);
}

/* Precise vertices (hardware renderer). The race view is projected on the CPU, not by the GTE, by six functions with
 * the same sum and different record layouts: z is shifted below 1024 (shift s = 16 + 0..7), r = recip[z >> (s - 16)]
 * (table at *0x800dbdf4), x' = cx + (x * r >> s), y' = cy - (y * r >> s), centre cx, cy at 0x800dbec0/0x800dbec4.
 * Truncating z and the products snaps every vertex to whole pixels, differently each frame (the shake), and leaves
 * no depth for perspective-correct textures (the wobble). After each projector, the same sum in floats (the
 * reciprocal interpolated between table entries) goes to the renderer, keyed by the screen word the game wrote. */
static void precise(int32_t x, int32_t y, int32_t z, int32_t ix, int32_t iy)
{
    if (z <= 0) return;
    int s = 0;
    while ((z >> s) >= 1024) s++;
    const uint32_t table = (uint32_t)RAMW(0x800dbdf4u);
    const float zf = (float)z / (float)(1 << s);
    const int i0 = (int)zf;
    const float r0 = (float)(int32_t)psx_r32(table + 4u * (uint32_t)i0);
    const float r1 = i0 + 1 < 1024 ? (float)(int32_t)psx_r32(table + 4u * (uint32_t)(i0 + 1)) : r0;
    const float k = (r0 + (r1 - r0) * (zf - (float)i0)) / (float)(1u << (16 + s));
    const float fx = (float)RAMW(0x800dbec0u) + (float)x * k, fy = (float)RAMW(0x800dbec4u) - (float)y * k;
    if (fabsf(fx - (float)ix) > 2.0f || fabsf(fy - (float)iy) > 2.0f) return;   /* clamped or overflowed */
    hw_precise_vertex(((uint32_t)(uint16_t)iy << 16) | (uint16_t)ix, fx, fy, (float)z);
}

/* Points nearer than the near plane (0x800dbe80) are moved onto it by two of them; those stay integer. */
static int beyond_near(int32_t z) { return z > RAMW(0x800dbe80u); }

/* (count, 32-byte records): camera x, y, z words at +0x0C/+0x10/+0x14, screen x, y halfwords at +0x18/+0x1A.
 * Track and scenery. */
void f_80045568(void)
{
    const uint32_t n = R.r[4], base = R.r[5];
    rec_80045568();
    if (!hw_precise_wanted()) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = base + 0x20u * i;
        const int32_t z = (int32_t)psx_r32(p + 0x14);
        if (beyond_near(z))
            precise((int32_t)psx_r32(p + 0x0C), (int32_t)psx_r32(p + 0x10), z, (int16_t)psx_r16(p + 0x18),
                    (int16_t)psx_r16(p + 0x1A));
    }
}

/* One record of the same layout. */
void f_80045ab8(void)
{
    const uint32_t p = R.r[4];
    rec_80045ab8();
    if (!hw_precise_wanted()) return;
    const int32_t z = (int32_t)psx_r32(p + 0x14);
    if (beyond_near(z))
        precise((int32_t)psx_r32(p + 0x0C), (int32_t)psx_r32(p + 0x10), z, (int16_t)psx_r16(p + 0x18),
                (int16_t)psx_r16(p + 0x1A));
}

/* (count, x/y/z words in 12-byte records, screen x/y words out in 8-byte records); nearer points use near + 1. */
void f_8004512c(void)
{
    const uint32_t n = R.r[4], in = R.r[5], out = R.r[6];
    rec_8004512c();
    if (!hw_precise_wanted()) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = in + 12u * i, q = out + 8u * i;
        int32_t z = (int32_t)psx_r32(p + 8);
        if (!beyond_near(z)) z = RAMW(0x800dbe80u) + 1;
        precise((int32_t)psx_r32(p), (int32_t)psx_r32(p + 4), z, (int32_t)psx_r32(q), (int32_t)psx_r32(q + 4));
    }
}

/* The same with screen x/y halfwords out in 4-byte records. */
void f_80045294(void)
{
    const uint32_t n = R.r[4], in = R.r[5], out = R.r[6];
    rec_80045294();
    if (!hw_precise_wanted()) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t p = in + 12u * i, q = out + 4u * i;
        int32_t z = (int32_t)psx_r32(p + 8);
        if (!beyond_near(z)) z = RAMW(0x800dbe80u) + 1;
        precise((int32_t)psx_r32(p), (int32_t)psx_r32(p + 4), z, (int16_t)psx_r16(q), (int16_t)psx_r16(q + 2));
    }
}

/* (x/y/z words, screen x/y words out): one point, no near plane. */
void f_8003ef2c(void)
{
    const uint32_t p = R.r[4], q = R.r[5];
    rec_8003ef2c();
    if (!hw_precise_wanted()) return;
    precise((int32_t)psx_r32(p), (int32_t)psx_r32(p + 4), (int32_t)psx_r32(p + 8), (int32_t)psx_r32(q),
            (int32_t)psx_r32(q + 4));
}

static int fps60_active(void) { return nfs1_fps60 && in_race && RAMW(0x800db4e4) == 0; }
/* The race loop copies the timer-driven sim tick 0x800dc1c4 into gp[0x44] at its top; a step is due when that tick
 * is ahead of the steps done (gp[0x40]). */
static int step_due(void) { return RAMW(GP + 0x40) < RAMW(0x800dc1c4); }

static int64_t step_length(void)   /* the sim tick for the current divider mode */
{
    static const int32_t hz10[6] = { 300, 333, 375, 429, 500, 600 };
    int m = RAMW(0x8010d2f0);
    return (int64_t)PSX_CPU_HZ * 10 / hz10[m >= 0 && m < 6 ? m : 1];
}

enum { kField = 566121 };   /* one NTSC field in CPU cycles */

/* When each tick came. The render hook's wait loop polls the tick every 256 cycles; a tick seen there is the anchor,
 * and a step's tick time is the anchor plus whole steps (a tick that came during a render or a step is placed by
 * the anchor, not by when it was noticed). The step that leaves gp[0x40] = k runs once tick k + 1 has come
 * (measured: 1.01-1.04 steps after tick k), so its time is tick k + 1's. */
static int anchor_ok;
static int32_t anchor_v;
static int64_t anchor_t;

/* (the camera's track slice): sorts the cars into the slices ahead of the camera; one behind it is not drawn. A car counts
 * for the slice before its own while it is less than 2.6 m into it. When the camera has just entered that slice, a car
 * beside it is behind it for a moment, in plain view: at 60 and 120 pictures a second one picture without the car. In those
 * pictures a car in the camera's own slice stays in it. Original keeps the game's rule (and its blink). */
void f_800517d4(void)
{
    const int32_t slice = (int32_t)R.r[4];
    rec_800517d4();
    if (!in_render) return;
    for (int i = 0; i < RAMW(0x8010d1d4) && i < kCarsMax; i++) {
        const uint32_t c = (uint32_t)RAMW(0x8010c720u + 4u * i);
        if (RAMW(c + 0x48) != slice || RAMW(c + 0x344) == slice) continue;
        RAMW(c + 0x344) = slice;
        psx_ram[0x100CEC] = 1;                      /* this slice has a car */
    }
}

/* tests: NFSC_STEP_KEYS="step:buttons,..." (hexadecimal, PlayStation bits) holds these buttons from those sim steps on, so
 * that two builds whose loading takes a different time still get the same input at the same step. */
static void step_keys(void)
{
    static const char *script = (const char *)1;
    if (script == (const char *)1) script = getenv("NFSC_STEP_KEYS");
    if (!script) return;
    unsigned held = 0;
    for (const char *p = script; *p;) {
        char *e;
        const long from = strtol(p, &e, 10);
        if (*e != ':' || from > RAMW(GP + 0x40)) break;
        held = (unsigned)strtoul(e + 1, &e, 16);
        p = *e == ',' ? e + 1 : e;
    }
    hw_test_buttons = (uint16_t)held;
    const uint16_t raw = (uint16_t)~held;
    memcpy(psx_ram + 0xF7B3E, &raw, 2);     /* the kernel's pad buffer */
    memcpy(psx_ram + 0x10527E, &raw, 2);    /* the game's copy */
}

/* The sim step: remember the state it leaves. */
void f_80017ff4(void)
{
    step_keys();
    rec_80017ff4();
    {   /* tests: NFSC_STEPDUMP="step,step,...:dir" writes RAM after those sim steps to dir/step_<n>.bin (state compares
         * between frame-rate modes at equal sim steps, never inside a render) */
        static const char *e = (const char *)1;
        if (e == (const char *)1) e = getenv("NFSC_STEPDUMP");
        const char *dir = e ? strchr(e, ':') : NULL;
        if (dir) {
            char key[24], path[1024];
            snprintf(key, sizeof key, ",%d,", RAMW(GP + 0x40));
            char list[512];
            snprintf(list, sizeof list, ",%.*s,", (int)(dir - e), e);
            if (strstr(list, key)) {
                snprintf(path, sizeof path, "%s/step_%d.bin", dir + 1, RAMW(GP + 0x40));
                FILE *f = fopen(path, "wb");
                if (f) { fwrite(psx_ram, 1, sizeof psx_ram, f); fclose(f); }
            }
        }
    }
    if (!fps60_active()) { nhist = 0; anchor_ok = 0; shown_t = INT64_MIN; return; }
    memmove(&hist[1], &hist[0], sizeof hist[0] * (kHist - 1));
    Snap *s = &hist[0];
    take(s);
    s->step = RAMW(GP + 0x40);
    s->t = R.cycles;
    if (anchor_ok) {
        const int64_t t = anchor_t + (int64_t)(s->step + 1 - anchor_v) * step_length();
        if (t - R.cycles < 4 * step_length() && R.cycles - t < 4 * step_length()) s->t = t;
        else anchor_ok = 0;   /* a new race, or the tick was reset */
    }
    for (int i = 0; i < s->ncars; i++) {
        if (nhist && i < hist[1].ncars && s->car[i] && s->car[i] == hist[1].car[i] && s->slice[i] == hist[1].slice[i])
            along_step[i] = s->along[i] - hist[1].along[i];
        s->astep[i] = along_step[i];
    }
    if (s->step == shown_step) {   /* the game's own picture of this step is on screen: its exact time */
        if (shown_t < s->t) shown_t = s->t;
        shown_step = -1;
    }
    if (nhist < kHist) nhist++;
    renders_since_step = 0;
}

/* ---- pictures ---- */
static struct { unsigned pics, blended, step_pics, cuts, skips, held, repeats, fails; } st;   /* NFSC_TRACE_FPS60 summary */
static int32_t fail_step = -1;   /* a confidence failure in the pair ending at this step: snap to the nearer step */

/* Confidence check after a blended render: the camera, as the render left it, lies between the two steps' cameras
 * (0.25 m margin), and its distance to the car it follows lies between the two steps' distances (0.5 m margin: a
 * camera placed inside the car hides it). */
static int64_t dist2(const int32_t *p, const int32_t *q)
{
    int64_t s = 0;
    for (int k = 0; k < 3; k++) { const int64_t d = ((int64_t)p[k] - q[k]) >> 8; s += d * d; }
    return s;
}
static int confident(const Snap *a, const Snap *b)
{
    const uint32_t c = b->cam;
    int32_t pos[3], car[3] = { 0, 0, 0 }, ca[3] = { 0, 0, 0 }, cb[3] = { 0, 0, 0 };
    int have_car = 0;
    for (int k = 0; k < 3; k++) {
        pos[k] = RAMW(c + cam_off[k]);
        const int32_t lo = (a->mv[k] < b->mv[k] ? a->mv[k] : b->mv[k]) - 0x4000;
        const int32_t hi = (a->mv[k] > b->mv[k] ? a->mv[k] : b->mv[k]) + 0x4000;
        if (pos[k] < lo || pos[k] > hi) return 0;
    }
    for (int i = 0; i < b->ncars; i++)
        if (b->car[i] == b->cam_car && car_ok(a, b, i)) {
            for (int k = 0; k < 3; k++) { car[k] = RAMW(b->cam_car + car_off[k]); ca[k] = a->cv[i][k]; cb[k] = b->cv[i][k]; }
            have_car = 1;
        }
    if (!have_car) return 1;
    const double d = sqrt((double)dist2(pos, car)), da = sqrt((double)dist2(a->mv, ca)), db = sqrt((double)dist2(b->mv, cb));
    return d >= (da < db ? da : db) - 128.0 && d <= (da > db ? da : db) + 128.0;   /* 1/256 m units */
}

/* NFSC_TRACE_CARS=1: after each race picture, the cars within 12 m of the camera as the picture drew them: the slice the
 * render sorted them by minus the camera's (below 0: not drawn), camera-space x and z (1/128 m; drawn from z = 38). */
static void trace_cars(void)
{
    static int on = -1;
    if (on < 0) on = getenv("NFSC_TRACE_CARS") != NULL;
    const uint32_t cam = (uint32_t)RAMW(0x800f7e24);
    if (!on || !in_race || (cam & 0xFFE00000u) != 0x80000000u) return;
    fprintf(stderr, "cam: field %llu step %d slice %d; steps %d %d %d, their camera slices %d %d %d\n", (unsigned long long)hw_fields, RAMW(GP + 0x40), RAMW(cam + 0x3C),
            hist[2].step, hist[1].step, hist[0].step, hist[2].cam_slice, hist[1].cam_slice, hist[0].cam_slice);
    for (int i = 0; i < RAMW(0x8010d1d4) && i < kCarsMax; i++) {
        const uint32_t c = (uint32_t)RAMW(0x8010c720u + 4u * i);
        if ((c & 0xFFE00000u) != 0x80000000u) continue;
        int32_t d[3];
        for (int k = 0; k < 3; k++) d[k] = (RAMW(c + 4u * k) - RAMW(cam + 0x14 + 4u * k)) >> 9;
        if (abs(d[0]) > 1536 || abs(d[2]) > 1536) continue;
        fprintf(stderr, "cars: field %llu step %d car %d slice %d (own %d) along %.2f x %d z %d far model %d\n",
                (unsigned long long)hw_fields, RAMW(GP + 0x40), i, RAMW(c + 0x344) - RAMW(cam + 0x3C),
                RAMW(c + 0x48) - RAMW(cam + 0x3C), RAMW(c + 0x3A0) / 65536.0, RAMW(c + 0x394), RAMW(c + 0x39C),
                RAMW(c + 0x7C4));
    }
}

/* Render one picture with the state blended from a to b at q16 (a NULL: the newest step's own state). */
static void render_at(const Snap *a, const Snap *b, int q16)
{
    /* The render also advances GP+0x858 (a counter, reset by a view change), and the simulation reads it (found
     * 2026-12-09: left to advance on every render, it made the player's car leave the Original's path at step 994 of an
     * 8-car Single Race at 60 fps). Each render of a step sees the value the step's first render saw, and after it it is
     * put back: the race and every picture see what the Original's one render per step sees.
     * GP+0x15A0 must NOT be put back: it numbers the road and wall pieces the render splits, and a piece's new corners
     * carry that number so its neighbour triangles share them. Set back, a later picture met the same number and took
     * corners of the picture before: walls and road stretched over the view for one picture. */
    static const uint32_t keep[] = { GP + 0x1578, GP + 0x1608, 0x80105210u, GP + 0x410, GP + 0x928, GP + 0x90c, GP + 0x910,
                                     GP + 0x858 };
    enum { kFirstSeen = 7 };   /* keep[] from here: set to the first render's values before each extra render */
    static int32_t first_seen[sizeof keep / sizeof keep[0] - kFirstSeen];
    /* Each car's render-side words (+0x344..+0x364, +0x394, +0x398: smoothed values for the wheel and the dash, written
     * only by the render): the same, so an extra render draws the wheel as the step's one render would. */
    static const uint16_t car_rw[] = { 0x344, 0x348, 0x34C, 0x350, 0x354, 0x358, 0x35C, 0x360, 0x364, 0x394, 0x398 };
    enum { kRw = sizeof car_rw / sizeof car_rw[0] };
    static int32_t first_car[kCarsMax][kRw];
    static int32_t saved_car[kCarsMax][kRw];
    int32_t saved[sizeof keep / sizeof keep[0]];
    const Snap *n = &hist[0];
    const int extra = renders_since_step++ > 0;
    if (extra) {
        for (unsigned i = 0; i < sizeof keep / sizeof keep[0]; i++) saved[i] = RAMW(keep[i]);
        for (unsigned i = kFirstSeen; i < sizeof keep / sizeof keep[0]; i++) RAMW(keep[i]) = first_seen[i - kFirstSeen];
        for (int c = 0; c < n->ncars; c++)
            if (n->car[c])
                for (int k = 0; k < kRw; k++) {
                    saved_car[c][k] = RAMW(n->car[c] + car_rw[k]);
                    RAMW(n->car[c] + car_rw[k]) = first_car[c][k];
                }
    } else {
        for (unsigned i = kFirstSeen; i < sizeof keep / sizeof keep[0]; i++) first_seen[i - kFirstSeen] = RAMW(keep[i]);
        for (int c = 0; c < n->ncars; c++)
            if (n->car[c])
                for (int k = 0; k < kRw; k++) first_car[c][k] = RAMW(n->car[c] + car_rw[k]);
    }
    if (a) write_blend(a, b, q16);
    /* A render costs about 0.7 field of emulated CPU (393k cycles in the cockpit view); at 60 fps the CPU would be
     * short of time. Renders count a quarter of their cycles: the emulated CPU is 4x faster while it draws. The sim
     * steps keep the real cost. */
    const int cpi = psx_cpi4;
    psx_cpi4 = 1;
    rec_80048574();
    psx_cpi4 = cpi;
    trace_cars();
    if (a && !confident(a, b)) { st.fails++; fail_step = b->step; }
    undo_all();
    if (extra) {
        for (unsigned i = 0; i < sizeof keep / sizeof keep[0]; i++) RAMW(keep[i]) = saved[i];
        for (int c = 0; c < n->ncars; c++)
            if (n->car[c])
                for (int k = 0; k < kRw; k++) RAMW(n->car[c] + car_rw[k]) = saved_car[c][k];
    }
}

static int trace_on(void)
{
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_FPS60") != NULL;
    return trace;
}

/* The picture whose place in time is v (cycles): state at v - lag, lag = one step and half a field. With ticks a step
 * apart and pictures drawn before the next step is due, v - lag lies between the oldest and the newest of the three
 * snapshots kept. */
static void render_pic(int64_t v, int mode, const char *kind, int force)
{
    static int fixed = -2;   /* tests: NFSC_FPS60_ALPHA=<0..1> renders every picture at that alpha (last two steps) */
    if (fixed == -2) fixed = getenv("NFSC_FPS60_ALPHA") ? (int)(atof(getenv("NFSC_FPS60_ALPHA")) * 65536.0) : -1;
    const Snap *a = NULL, *b = NULL;
    int q16 = 0, j = -1;
    const char *what = "";
    if (fixed >= 0) { j = 0; q16 = fixed; what = " fixed"; }
    else {
        const int64_t s = v - step_length() - kField / 2;
        for (int k = 0; k + 1 < nhist; k++)
            if (s >= hist[k + 1].t && s <= hist[k].t) {
                j = k;
                const int64_t len = hist[k].t - hist[k + 1].t;
                q16 = len > 0 ? (int)(((s - hist[k + 1].t) << 16) / len) : 0x10000;
                break;
            }
        if (j < 0 && force) { j = 0; q16 = 0x10000; }
        if (j < 0) {   /* outside the kept steps (not expected): no picture, the one on screen stays */
            st.skips++;
            if (trace_on()) fprintf(stderr, "fps60: field %llu skip %s (%.2f steps from the newest)\n",
                                    (unsigned long long)hw_fields, kind, (double)(s - hist[0].t) / step_length());
            return;
        }
    }
    a = &hist[j + 1];
    b = &hist[j];
    /* A cut from a up to the newest step (view change, crash reset, another car followed): the newest step's own
     * picture, once; then no new picture until the pictures' time has passed that step (never back in time). */
    for (int k = j; k >= 0; k--)
        if (!group_ok(&hist[k + 1], &hist[k])) { a = NULL; what = " cut"; break; }
    int64_t t = a ? (fixed >= 0 ? hist[0].t : v - step_length() - kField / 2) : hist[0].t;
    if (t <= shown_t && fixed < 0 && force) {
        /* The step's one picture that must be drawn (render-rate state advances once per step, as in the Original):
         * the time of the picture on screen again, a repeat, never an older one. */
        t = shown_t;
        a = NULL;
        what = " repeat";
        for (int k = 0; k + 1 < nhist; k++)
            if (t >= hist[k + 1].t && t <= hist[k].t) {
                const int64_t len = hist[k].t - hist[k + 1].t;
                a = &hist[k + 1];
                b = &hist[k];
                q16 = len > 0 ? (int)(((t - hist[k + 1].t) << 16) / len) : 0x10000;
                for (int i = k; i >= 0 && a; i--)
                    if (!group_ok(&hist[i + 1], &hist[i])) a = NULL;
                break;
            }
        if (!a) { b = &hist[0]; t = hist[0].t; }
        st.repeats++;
    } else if (t <= shown_t && fixed < 0) {
        st.held++;
        if (trace_on()) fprintf(stderr, "fps60: field %llu held %s%s\n", (unsigned long long)hw_fields, kind, what);
        return;
    }
    shown_t = t;
    if (a && b->step == fail_step) { q16 = q16 < 0x8000 ? 0 : 0x10000; what = " snapped"; }
    st.pics++;
    if (a) st.blended++; else { st.step_pics++; if (!strcmp(what, " cut")) st.cuts++; }
    if (trace_on())
        fprintf(stderr, "fps60: field %llu step %d alpha %.3f%s mode %d %s%s late %d at %lld\n", (unsigned long long)hw_fields,
                a ? a->step : hist[0].step, a ? q16 / 65536.0 : 0.0, a ? "" : " (not blended)", mode, kind, what,
                hw_running_late(), (long long)(R.cycles - hw_field_end_cycles));
    render_at(a, b, q16);
    if (a) hw_picture_tag(a->step + q16 / 65536.0, HW_PIC_BLEND);
    else hw_picture_tag(hist[0].step, HW_PIC_REAL);
}

void f_80048574(void)
{
    static int env_read;
    if (!env_read) {   /* tests: NFSC_FPS60=1 (60 fps) or 2 (120 fps) */
        env_read = 1;
        if (getenv("NFSC_FPS60")) nfs1_fps60 = atoi(getenv("NFSC_FPS60"));
    }
    if (in_render) { rec_80048574(); return; }
    /* The runtime's frame-rate plan (psx_hw.h hw_field_plan: the row, lowered while 120 Hz is not locked or the host
     * is late, with hysteresis). The mode holds for the whole step (a change takes effect at the next step). */
    const int32_t step = fps60_active() ? RAMW(GP + 0x40) : -1;
    const int mode = hw_field_plan(nfs1_fps60, step).mode;
    if (!fps60_active() || nhist < kHist || mode == HW_FR_ORIGINAL) {   /* the game's own picture, once per step */
        /* The game's picture shows step GP+0x40, which here is one step past the newest snapshot (a switch to 60/120
         * while the snapshots fill, or the plan back at Original). Its time, so the first in-between picture after it is
         * not older (before 2026-12-09: a switch Original -> 60/120 mid-race showed step 881, then 880.05). */
        if (nhist) {
            shown_t = hist[0].t + (int64_t)(RAMW(GP + 0x40) - hist[0].step) * step_length();
            shown_step = RAMW(GP + 0x40);   /* its snapshot, when taken, gives the exact time (take_step) */
        }
        hw_set_gpu_speed(0);
        rec_80048574();
        renders_since_step++;
        if (in_race) hw_picture_tag(RAMW(GP + 0x40), HW_PIC_REAL);
        return;
    }
    /* Pictures every field: the emulated GPU draws twice as fast (it took about 0.7 field per picture, and only about
     * 50 of 60 fields got a picture at real GPU speed; measured 2026-12-04); 120 fps: two pictures per field, four
     * times as fast. */
    hw_set_gpu_speed(mode == 2 ? 2 : 1);
    in_render = 1;
    const uint32_t ra = R.r[31];
    /* At most one field's pictures per field: draw now if this field has none yet, then wait for each next field (as
     * the race loop would spin, polling the streaming service 0x8006282c) and draw again, until the next step is due. */
    static uint64_t last_field = ~0ull;
    int polling = 0;
    int32_t seen_tick = RAMW(0x800dc1c4);
    for (;;) {
        if (hw_fields != last_field) {
            last_field = hw_fields;
            const HwFieldPlan p = hw_field_plan(nfs1_fps60, RAMW(GP + 0x40));
            int pics = p.pictures > mode ? mode : p.pictures;
            if (p.mode < mode) pics = renders_since_step ? 0 : 1;   /* going down: at most this step's one picture */
            const int64_t v = hw_field_end_cycles;   /* this field's start */
            if (pics >= 1) render_pic(v, mode, "first", 0);
            /* 120 fps: the render flips to the picture drawn before it, so the screen shows each picture one render
             * later. The second picture's place is half a field later; hw_present_mid hands the picture on display
             * to the field's first refresh. */
            if (pics >= 2 && hw_present_mid()) render_pic(v + kField / 2, mode, "mid", 0);
            polling = 0;
            if (trace_on() && hw_fields % 600 == 0)
                fprintf(stderr, "fps60: summary field %llu pictures %u blended %u step %u (cuts %u) skipped %u held %u "
                        "repeats %u confidence failures %u\n", (unsigned long long)hw_fields, st.pics, st.blended,
                        st.step_pics, st.cuts, st.skips, st.held, st.repeats, st.fails);
        }
        while (hw_fields == last_field && !step_due()) {
            psx_call(0x8006282c);
            R.cycles += 256;
            PSX_POLL();
            const int32_t tk = RAMW(0x800dc1c4);
            if (tk != seen_tick && polling) { anchor_v = tk; anchor_t = R.cycles; anchor_ok = 1; }
            seen_tick = tk;
            polling = 1;
        }
        if (step_due()) {
            if (!renders_since_step) render_pic(hw_field_end_cycles, mode, "step", 1);
            break;
        }
    }
    R.r[31] = ra;
    in_render = 0;
}
