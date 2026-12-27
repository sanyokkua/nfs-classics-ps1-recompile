/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hooks around recompiled functions of Need for Speed II (SLUS-00276); listed in recomp.json "hooks". */
#include "psx_rec.h"
#include "psx_hw.h"
#include "psx_bios.h"
#include "rec_funcs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define RAMW(a) (*(int32_t *)(psx_ram + ((a) & 0x1FFFFF)))

/* The race loop 0x80077c18 runs the fixed-step simulation 0x80077848 until the processed tick (0x800e5d38) has caught
 * up with the timer tick (0x800f0180, about 64 per second), then draws one picture (0x80073574) and loops; more than
 * 16 ticks behind, it drops them. The picture rate is what the emulated CPU and GPU manage (34-40 in a race,
 * measured 2026-12-05); the simulation rate does not depend on it. */
#define SIM_PROCESSED 0x800e5d38u
static int in_race;
static int hist_n;   /* 60 fps: steps recorded since the race loop started */

/* 60 fps: inside the race only, the emulated CPU runs 4x and the GPU draws 8x faster, so a picture is drawn for every
 * simulation step (64 per second; each field shows the newest). The steps themselves are the same: they run on the
 * timer's ticks. Set by the settings row; tests: NFSC_FPS60=1. */
int nfs2_fps60 = 0;

static void race_speed(int on)
{
    psx_cpi4 = on ? 1 : 4;
    hw_set_gpu_speed(on ? 3 : 0);
}

void nfs2_set_fps60(int on)
{
    nfs2_fps60 = on;
    if (in_race) race_speed(on);
}

/* Widescreen (16:9). The game culls and clips against its 4:3 view in several places: the GTE matrices, its own CPU
 * projector 0x800a87a8 (near-plane corners, the sky ring) and the track and object visibility tests, all derived from
 * the camera matrix at 0x800bc324 (3x3, 16.16, row-major). For the race picture only, that matrix's first row (the
 * camera-space X axis) is scaled by 3/4 and put back after it, so every path sees one camera with a view 4/3 wider and
 * the picture fills 16:9 (hw_set_wide_frames widens the output). Scaling only the GTE's rotation and translation
 * (SetRotMatrix/SetTransMatrix hooks, 0.0.2-0.0.3) left the visibility tests at 4:3: geometry was missing at the sides
 * (play-test round 2). The simulation never sees the scaled row. Set by the settings row; tests: NFSC_WIDESCREEN=1. */
int nfs2_widescreen = 0;
#define CAM_ROW_X 0x800bc324u
static int32_t ws_saved[3];
static int ws_scaled;   /* the row is scaled now: the settings menu can change nfs2_widescreen in between */

static void ws_begin(void)
{
    const int wide = nfs2_widescreen;
    if (!wide || !in_race) return;
    for (int k = 0; k < 3; k++) {
        ws_saved[k] = RAMW(CAM_ROW_X + 4 * k);
        RAMW(CAM_ROW_X + 4 * k) = (int32_t)hw_wide_x(ws_saved[k], wide);
    }
    ws_scaled = 1;
}

static void ws_end(void)
{
    if (!ws_scaled) return;
    ws_scaled = 0;
    for (int k = 0; k < 3; k++) RAMW(CAM_ROW_X + 4 * k) = ws_saved[k];
}

void nfs2_set_widescreen(int on)
{
    nfs2_widescreen = on;
    if (in_race) hw_set_wide_frames(on);
}

/* Widescreen HUD (2026-12-08). A race picture is one GPU list in drawing order. Each part opens with a drawing-environment
 * packet (E3h): the race view (sky, then 3D), in the cockpit view the rear-view mirror's own 3D view drawn into VRAM at
 * (0,128) with its own environment, then a section with the two door mirrors (a black quad and the mirror picture as a
 * horizontally flipped textured quad each, at x -25..49 and 271..345 of 320: both partly off the 4:3 screen), then the
 * 2D section: the car interior (32x32 tiles, gauge needles) followed by the HUD. Every HUD piece is textured with a
 * palette at VRAM x 240 (the interior's are at x 224 or 0), and the HUD comes after the interior, so the 2D section is
 * split at its first packet with a palette at x 240. The chase and bumper views have no mirror and no interior: their
 * 2D section is the HUD alone. Found by listing pictures with NFSC_LIST_LOG at widescreen 0 and 1 (cockpit, frame
 * 4000; chase, frame 3700): from the mirrors on, the packets are the same apart from the cockpit's 1-pixel shake. With
 * widescreen on, the hardware renderer draws the HUD narrowed to its 4:3 shape and place, the interior with edge fill
 * (the middle at its 4:3 shape, the outer part stretched to the screen's edges) and the door mirrors as chosen by
 * mirror_mode below. The mirror's own 3D view is not widened (its packets are the same at widescreen 0 and 1: its
 * camera does not come from the race camera's matrix), so a narrowed mirror shows its picture undistorted. */
static int mirror_mode(void)   /* 0 stretched as the screen, 1 narrowed, 2 edge fill. Tests: NFSC_MIRROR_MODE */
{
    static int v = -1;
    if (v < 0) v = getenv("NFSC_MIRROR_MODE") ? atoi(getenv("NFSC_MIRROR_MODE")) : 2;
    return v;
}
struct hud_walk { int part, hud, edge, narrow, mirror, split; };
enum { PART_3D = 1, PART_MIRROR3D, PART_MIRRORS, PART_2D };
static void hud_packet(uint32_t addr, unsigned n, void *user)
{
    struct hud_walk *w = user;
    if (!n || w->split) return;
    const uint32_t w0 = (uint32_t)RAMW(addr + 4);
    if (n >= 3 && w0 >> 24 == 0xE3) {
        const int y = (int)(w0 >> 10 & 0x3FF);
        /* a race view less than 200 lines high is split screen: left as it is (stretched) */
        if (w->part == 0 && (int)((uint32_t)RAMW(addr + 8) >> 10 & 0x3FF) - y < 200) { w->split = 1; return; }
        if (y < 256) w->part = PART_MIRROR3D;   /* an off-screen target (the mirror view at y 128) */
        else if (w->part == 0) w->part = PART_3D;
        else if (w->part == PART_MIRROR3D) w->part = PART_MIRRORS;
        else w->part = PART_2D;
        return;
    }
    const int mode = nfs2_widescreen;
    if (w->part == PART_MIRRORS) {
        const int m = mirror_mode();
        if (m) { hw_hud_mark_packet(addr, n, m == 2 ? mode | HW_HUD_EDGE : mode); w->mirror++; }
        return;
    }
    if (w->part != PART_2D) return;
    const uint32_t cmd = w0 >> 24;
    const int textured = ((cmd >> 5) == 1 || (cmd >> 5) == 3) && (cmd & 4);
    if (!w->hud && textured && n >= 3 && ((uint32_t)RAMW(addr + 12) >> 16 & 0x3F) == 15) w->hud = 1;
    if (w->hud) { hw_hud_mark_packet(addr, n, mode); w->narrow++; }
    else { hw_hud_mark_packet(addr, n, mode | HW_HUD_EDGE); w->edge++; }
}
/* Tests: the player car's screen box and area per race picture (NFSC_TRACE_CARBOX=1), from the race view's textured
 * polygons with the player car's textures: texture page 0x1c/0x1d and a palette at VRAM x 176-207 (CLUT x field 11 or
 * 12; other cars use 6-10). Found by listing every race-view polygon of one near-chase picture (NFSC_CARBOX_DUMP=<field>)
 * and keeping those inside the player car (field 4200 of the scripted race in near chase view: 50 inside, 0 outside). */
static int nfs2_steps;   /* steps run since boot (defined with the 60 fps code below) */
static int nfs2_steps_now(void) { return nfs2_steps; }
static int xf_last_now(void);
struct carbox { int part, n, x0, y0, x1, y1, ox, oy, dump; long area2; };
static int carbox_tex(unsigned tpage, unsigned clut)
{
    return (tpage == 0x1c || tpage == 0x1d) && ((clut & 63) == 11 || (clut & 63) == 12);
}
static void carbox_packet(uint32_t addr, unsigned n, void *user)
{
    struct carbox *b = user;
    if (!n || b->part > 1) return;
    const uint32_t w0 = (uint32_t)RAMW(addr + 4), cmd = w0 >> 24;
    if (cmd == 0xE3) { b->part++; return; }
    if (cmd == 0xE5) { b->ox = (int)(w0 << 21) >> 21; b->oy = (int)(w0 << 10) >> 21; return; }
    if ((cmd & 0xE0) != 0x20 || b->part != 1) return;
    const int g = (cmd & 0x10) != 0, quad = (cmd & 0x08) != 0, tex = (cmd & 0x04) != 0, nv = quad ? 4 : 3;
    int x[4], y[4], w = 1;
    unsigned clut = 0, tpage = 0;
    for (int v = 0; v < nv; v++) {
        if (v && g) w++;
        const uint32_t xy = (uint32_t)RAMW(addr + 4 + 4 * w); w++;
        x[v] = ((int)(xy << 21) >> 21) + b->ox; y[v] = ((int)(xy << 5) >> 21) + b->oy;
        if (tex) {
            if (v == 0) clut = (uint32_t)RAMW(addr + 4 + 4 * w) >> 16;
            if (v == 1) tpage = (uint32_t)RAMW(addr + 4 + 4 * w) >> 16 & 0x1FF;
            w++;
        }
    }
    if (b->dump) {
        fprintf(stderr, "carpoly %02x clut %04x tpage %03x", cmd, clut, tpage);
        for (int v = 0; v < nv; v++) fprintf(stderr, " %d,%d", x[v], y[v]);
        fprintf(stderr, "\n");
    }
    if (!tex || !carbox_tex(tpage, clut)) return;
    for (int v = 0; v < nv; v++) {
        if (x[v] < b->x0) b->x0 = x[v];
        if (x[v] > b->x1) b->x1 = x[v];
        if (y[v] < b->y0) b->y0 = y[v];
        if (y[v] > b->y1) b->y1 = y[v];
    }
    long a = 0;
    for (int t = 0; t < nv - 2; t++) {   /* the screen area of the polygon's triangles (0,1,2) and (1,2,3) */
        const int i0 = t, i1 = t + 1, i2 = t + 2;
        const long c = (long)(x[i1] - x[i0]) * (y[i2] - y[i0]) - (long)(x[i2] - x[i0]) * (y[i1] - y[i0]);
        a += c < 0 ? -c : c;
    }
    b->area2 += a;
    b->n++;
}
static void carbox_list(uint32_t madr)
{
    static int on = -1; static long dump_at = -1;
    if (on < 0) {
        on = getenv("NFSC_TRACE_CARBOX") != NULL;
        dump_at = getenv("NFSC_CARBOX_DUMP") ? atol(getenv("NFSC_CARBOX_DUMP")) : -1;
    }
    if (!in_race || (!on && dump_at < 0)) return;
    struct carbox b = { 0, 0, 1 << 20, 1 << 20, -(1 << 20), -(1 << 20), 0, 0, (long)hw_fields == dump_at, 0 };
    hw_gpu_list_walk(madr, carbox_packet, &b);
    if (on) fprintf(stderr, "carbox: field %llu step %d polys %d box %d %d %d %d area %ld cut %d\n", (unsigned long long)hw_fields,
                    nfs2_steps_now(), b.n, b.x0, b.y0, b.x1, b.y1, b.area2 / 2, xf_last_now());
}

static void hud_list(uint32_t madr)
{
    carbox_list(madr);
    hw_hud_clear();
    if (!in_race || !nfs2_widescreen) return;
    struct hud_walk w = { 0, 0, 0, 0, 0, 0 };
    hw_gpu_list_walk(madr, hud_packet, &w);
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_HUD") != NULL;
    if (trace) fprintf(stderr, "hud: field %llu list %06x packets edge %d narrow %d mirror %d\n",
                       (unsigned long long)hw_fields, madr, w.edge, w.narrow, w.mirror);
}

/* Fast loading (2026-12-08). 0x800a3168 reads from an open file of the game's own file system (0x800a0f9c and below):
 * every file a race loads goes through it (track, cars, sounds) and it waits for the drive inside; the race's music
 * streaming does not call it. While it runs, the drive reads data at nfs2_fast_load times its 2x speed (1 = real; set
 * by the settings row; tests: NFSC_FAST_LOAD=<factor>). XA and CD audio keep the real speed (hw_set_cd_speed). */
int nfs2_fast_load = 1;
void f_800a3168(void)
{
    static int env_read;
    if (!env_read) {
        env_read = 1;
        if (getenv("NFSC_FAST_LOAD")) nfs2_fast_load = atoi(getenv("NFSC_FAST_LOAD"));
    }
    static int trace = -1;   /* tests: NFSC_TRACE_RACE=1 also logs each file read (with NFSC_TRACE_CD: its sector runs) */
    if (trace < 0) trace = getenv("NFSC_TRACE_RACE") != NULL;
    const uint64_t f0 = hw_fields;
    if (trace) fprintf(stderr, "load: read begins at field %llu\n", (unsigned long long)f0);
    hw_set_cd_speed(nfs2_fast_load);
    rec_800a3168();
    hw_set_cd_speed(1);
    if (trace) fprintf(stderr, "load: read ends at field %llu (%llu fields)\n", (unsigned long long)hw_fields,
                       (unsigned long long)(hw_fields - f0));
}

/* Disc errors: the CD library's interrupt handler 0x8008dda4 reports an error interrupt (INT5) through its message
 * function 0x8008f4a4 with "DiskError: " (0x8003aac4) before the game retries. Tests: NFSC_TRACE_RACE=1 logs each. */
void f_8008f4a4(void)
{
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_RACE") != NULL;
    if (trace && R.r[4] == 0x8003aac4u) fprintf(stderr, "load: disc error at field %llu\n", (unsigned long long)hw_fields);
    rec_8008f4a4();
}

void f_80077c18(void)
{
    static int hud_hooked;
    if (!hud_hooked++) hw_set_gpu_list_hook(hud_list);
    static int env_read;
    if (!env_read) {
        env_read = 1;
        if (getenv("NFSC_FPS60")) nfs2_fps60 = atoi(getenv("NFSC_FPS60"));
        if (getenv("NFSC_WIDESCREEN")) nfs2_widescreen = atoi(getenv("NFSC_WIDESCREEN"));
    }
    in_race = 1;
    static int trace_load = -1;   /* tests: when each race starts (race load timing) */
    if (trace_load < 0) trace_load = getenv("NFSC_TRACE_RACE") != NULL;
    if (trace_load) fprintf(stderr, "race: loop starts at field %llu\n", (unsigned long long)hw_fields);
    hist_n = 0;
    race_speed(nfs2_fps60);
    hw_set_wide_frames(nfs2_widescreen);
    rec_80077c18();
    hw_set_wide_frames(0);
    race_speed(0);
    in_race = 0;
}

/* ---------------- 60 / 120 fps: in-between pictures ----------------
 * With the faster console the race loop draws one picture per simulation step, 64 per second, while the screen shows
 * 60 fields. Instead, one picture is drawn per field (two at 120 fps), each at its own time on the steps' clock, between
 * two recorded steps i and i + 1. The picture is drawn from one step's state: every word the steps write is set to its
 * value after step i + 1 (whole-state staging, below), and only the transforms are interpolated between i and i + 1
 * (positions linearly, matrices row by row and made orthonormal again): the camera and every car. Everything else
 * (track sections, counters, pointers, the HUD) stays at step i + 1. The values go into RAM only around the picture
 * and the true ones are put back after it; the simulation never reads them.
 *
 * The transforms, found with the read-trace (NFSC_RT, debug builds: the words a step changed that the picture after
 * it reads) in near chase view, 2026-12-09:
 *   cars: the game's car table at 0x800f7270 (pointers, 0-terminated; 11 records of 0x678 bytes in the scripted race,
 *         the player's first); per record the drawn position +0x9c..+0xa4 (16.16) and three orientation matrices
 *         (3x3, 16.16, row-major) at +0xc4, +0x118, +0x188;
 *   camera: position 0x800bc30c..14, matrix 0x800bc324..44, and a point it looks at, 0x800e4f58..60.
 * Before 2026-12-09 the hook blended fixed offsets from 0x8019a218 in 8 blocks: in this race those were two non-car
 * blocks and parts of six cars (track section numbers, corner points), and never the drawn position or matrices. The
 * camera moved between steps and the cars did not: the player's car swelled and shrank against it at 120 fps
 * (play-test 2026-12-08). A car or the camera that moved more than 4 m or turned more than a quarter in one step (a
 * respawn, a view change) is not interpolated: it is drawn as at step i + 1, whole (all or nothing). */
enum { kMaxCars = 16, kHist = 4 };
#define CAR_TABLE 0x800f7270u
enum { kCarMats = 3 };
static const uint16_t car_pos_off = 0x9c, car_mat_off[kCarMats] = { 0xc4, 0x118, 0x188 };
#define CAM_POS 0x800bc30cu
#define CAM_MAT 0x800bc324u
#define CAM_AIM 0x800e4f58u
#define CAM_CAR 0x800bc2fcu   /* the car record the camera follows (a pointer) */

typedef struct { uint32_t at; int32_t pos[3], m[kCarMats][9]; } CarX;
typedef struct {
    int step, ncars;
    CarX car[kMaxCars];
    int32_t cam_pos[3], cam_m[9], cam_aim[3];
} Snap;
static Snap hist[kHist];
static unsigned gpu_skips;   /* pictures left out because the emulation or the host GPU was behind */
static unsigned xf_cuts, xf_pictures;   /* transforms not interpolated (cut), pictures with transforms interpolated */
static int xf_last = -1;                /* the last picture's cuts: 1 the player's car, 2 another car, 4 the camera (-1 none tried) */

static void get3(int32_t *v, uint32_t a, int n) { for (int k = 0; k < n; k++) v[k] = RAMW(a + 4 * k); }
static void put3(const int32_t *v, uint32_t a, int n) { for (int k = 0; k < n; k++) RAMW(a + 4 * k) = v[k]; }

static void snap_take(Snap *s, int step)
{
    s->step = step;
    s->ncars = 0;
    for (int i = 0; i < kMaxCars; i++) {
        const uint32_t at = (uint32_t)RAMW(CAR_TABLE + 4 * i);
        if (at < 0x80000000u || at >= 0x801ff000u - 0x678 || (at & 3)) break;
        CarX *c = &s->car[s->ncars++];
        c->at = at;
        get3(c->pos, at + car_pos_off, 3);
        for (int m = 0; m < kCarMats; m++) get3(c->m[m], at + car_mat_off[m], 9);
    }
    get3(s->cam_pos, CAM_POS, 3);
    get3(s->cam_m, CAM_MAT, 9);
    get3(s->cam_aim, CAM_AIM, 3);
}

static int32_t lerp(int32_t a, int32_t b, int q16) { return a + (int32_t)(((int64_t)(b - a) * q16) >> 16); }
static int far(int32_t a, int32_t b, int32_t lim) { int64_t d = (int64_t)b - a; return d > lim || d < -lim; }
static int far_n(const int32_t *a, const int32_t *b, int n, int32_t lim)
{
    for (int k = 0; k < n; k++) if (far(a[k], b[k], lim)) return 1;
    return 0;
}
static int xf_last_now(void) { return xf_last; }

/* A matrix between a and b: each element interpolated, then each row scaled back to its interpolated length (a
 * rotation of a few degrees per step shortens the rows by well under 1 %, the scale fixes that). The rows are not made
 * orthogonal: the car records' three matrices are not all pure rotations, and forcing them to be moved the car's
 * picture out of the range between the two steps' pictures (39 % of in-between pictures at alpha 0.5, against 6 %
 * this way; 2026-12-09). q16 0 and 65536 give a and b exactly. */
static void mat_lerp(int32_t *out, const int32_t *a, const int32_t *b, int q16)
{
    if (q16 <= 0) { memcpy(out, a, 9 * sizeof *out); return; }
    if (q16 >= 0x10000) { memcpy(out, b, 9 * sizeof *out); return; }
    const double t = q16 / 65536.0;
    for (int r = 0; r < 3; r++) {
        double m[3], la = 0, lb = 0, lm = 0;
        for (int c = 0; c < 3; c++) {
            const double x = a[3 * r + c], y = b[3 * r + c];
            m[c] = x + (y - x) * t;
            la += x * x; lb += y * y; lm += m[c] * m[c];
        }
        const double want = sqrt(la) + (sqrt(lb) - sqrt(la)) * t, k = lm > 0 ? want / sqrt(lm) : 1.0;
        for (int c = 0; c < 3; c++) out[3 * r + c] = (int32_t)lrint(m[c] * k);
    }
}

static int mat_sane(const int32_t *m)   /* rows of length 0.9-1.1 (16.16) */
{
    for (int r = 0; r < 3; r++) {
        const double l = sqrt((double)m[3 * r] * m[3 * r] + (double)m[3 * r + 1] * m[3 * r + 1] + (double)m[3 * r + 2] * m[3 * r + 2]);
        if (l < 0.9 * 65536 || l > 1.1 * 65536) return 0;
    }
    return 1;
}

static int aim_on(void)   /* tests: NFSC_FPS60_AIM=1 also interpolates 0x800e4f58..60 (it jumps by metres: off) */
{
    static int v = -1;
    if (v < 0) v = getenv("NFSC_FPS60_AIM") != NULL;
    return v;
}

/* Write the transforms between a and b (q16 = 0..65536) into RAM. */
static void blend_put(const Snap *a, const Snap *b, int q16)
{
    static int no_cars = -1;   /* tests: NFSC_FPS60_NOCARS=1 leaves the cars at step i + 1 (A/B) */
    if (no_cars < 0) no_cars = getenv("NFSC_FPS60_NOCARS") != NULL;
    int32_t v[9];
    xf_pictures++;
    xf_last = 0;
    const CarX *pa[kMaxCars];   /* each car of b in a (the same record), or NULL */
    int cut[kMaxCars], found = 0;   /* found: index + 1 of the followed car */
    const uint32_t followed = (uint32_t)RAMW(CAM_CAR);   /* the car the camera follows */
    for (int i = 0; i < b->ncars; i++) {
        const CarX *q = &b->car[i];
        pa[i] = NULL;
        for (int j = 0; j < a->ncars; j++) if (a->car[j].at == q->at) { pa[i] = &a->car[j]; break; }
        cut[i] = !pa[i] || far_n(pa[i]->pos, q->pos, 3, 0x40000);
        for (int m = 0; m < kCarMats && !cut[i]; m++) cut[i] |= far_n(pa[i]->m[m], q->m[m], 9, 0x4000);
        if (cut[i]) xf_last |= q->at == followed ? 1 : 2;
        if (q->at == followed) found = i + 1;
    }
    /* Not this layout (the followed car not in the table, or its matrices not unit-length rows): nothing is
     * interpolated. Counted as a cut (bit 32). */
    if (!found || !mat_sane(b->car[found - 1].m[0]) || !mat_sane(b->cam_m)) xf_last |= 32;
    xf_last |= far_n(a->cam_pos, b->cam_pos, 3, 0x40000) * 4 | far_n(a->cam_m, b->cam_m, 9, 0x4000) * 8 |
               (aim_on() && far_n(a->cam_aim, b->cam_aim, 3, 0x40000)) * 16;
    /* The camera or the car it follows cut: nothing is interpolated, the picture is step i + 1's own (a camera at
     * i + frac with its car at i + 1, or the other way round, draws the car at a wrong distance). */
    if (xf_last & ~2) { xf_cuts++; return; }
    for (int i = 0; i < b->ncars && !no_cars; i++) {
        if (cut[i]) continue;
        const CarX *p = pa[i], *q = &b->car[i];
        for (int k = 0; k < 3; k++) v[k] = lerp(p->pos[k], q->pos[k], q16);
        put3(v, q->at + car_pos_off, 3);
        for (int m = 0; m < kCarMats; m++) { mat_lerp(v, p->m[m], q->m[m], q16); put3(v, q->at + car_mat_off[m], 9); }
    }
    for (int k = 0; k < 3; k++) v[k] = lerp(a->cam_pos[k], b->cam_pos[k], q16);
    put3(v, CAM_POS, 3);
    if (aim_on()) { for (int k = 0; k < 3; k++) v[k] = lerp(a->cam_aim[k], b->cam_aim[k], q16); put3(v, CAM_AIM, 3); }
    mat_lerp(v, a->cam_m, b->cam_m, q16);
    put3(v, CAM_MAT, 9);
}

static int nfs2_steps;   /* steps run since boot */

/* The whole RAM after each of the newest steps. A picture is drawn from one step's state, not from the newest step's
 * with a few words blended: every word the picture reads and the steps change must belong to the same step, or a
 * word left at the newest step (0x800bc3a0..b4 and others) jumps a whole step whenever two steps fall in one field,
 * about four times a second at 64 steps against 60 fields (play-test round 4: the picture jumped sideways and back).
 * Words a picture itself writes (ordering tables, packet buffers, its own counters) are learned per picture and left
 * as they are. */
static uint8_t ram_ring[kHist][0x200000];
static int ram_ring_step[kHist] = { -1, -1, -1, -1 };
static uint8_t pic_touched[0x200000 / 4];   /* words a picture has written */
static uint8_t step_touched[0x200000 / 4];  /* words a step has written (only these are taken from a step; words that
                                             * interrupt handlers write, such as the drawing-done flags, stay live) */
static uint8_t ram_pre_step[0x200000];
static uint8_t other_touched[0x200000 / 4]; /* words that change outside steps and pictures (interrupt handlers, the
                                             * race loop itself): they stay live, never taken from a step */
static uint8_t ram_last[0x200000];          /* RAM after the last step or picture */
static int ram_last_ok;
static void learn_other(const uint8_t *now)
{
    if (!ram_last_ok) return;
    const uint32_t *a = (const uint32_t *)ram_last, *b = (const uint32_t *)now;
    for (uint32_t w = 0; w < sizeof other_touched; w++) if (a[w] != b[w]) other_touched[w] = 1;
}
static uint8_t ram_truth[0x200000], ram_staged[0x200000];
static int pictures_seen;

/* When each step was due, in emulated cycles: step k at anchor + k * kStepCycles. The steps run on the game's timer
 * (64.0 per second, measured: the lower envelope of the step start times over 900 steps). A step runs at or after its
 * due time (later when a picture is being drawn), so the anchor follows the earliest starts. */
static const double kStepCycles = 529200.0;
static double step_anchor;
static int anchor_ok, anchor_last;

#ifdef PSX_READTRACE
/* Debug builds (-DPSX_READTRACE): NFSC_RT=<step> lists the RAM words step <step> changed that the picture after it
 * reads (the state a blended picture must blend), as "rt addr before after". */
int psx_rt_on;
uint8_t psx_rt_map[0x200000 / 4];
static uint8_t rt_pre[0x200000], rt_post[0x200000];
static int rt_step = -1;
#endif

/* The chase camera turns in steps: the game aims it along the track section the car is on, so its heading holds for
 * 5-11 steps and then turns about 1 degree at once (measured 2026-12-05 at 180 km/h; the same in the original 30 fps
 * mode). At 60 fps that reads as the picture jerking left and right. For the race picture only, the camera's
 * orientation follows the game's through two easing stages (0.2 per field each, about 10 fields in all), so the turn
 * rate changes smoothly; more than about 10 degrees off (a view change, a respawn, a spin) is taken at once. Turning
 * the camera about its own position does not change its distance to the car, so the car keeps its size.
 * The camera position is not filtered any more (2026-12-09): the filter moved the camera against the car, which is not
 * filtered, and the car's size changed between pictures (120 fps, scripted race in near chase view: car-size changes
 * over 15 % 0.5 % of pictures unfiltered, 1.9 % filtered; Original 0.6 %). The simulation never sees either.
 * Tests: NFSC_CAM_SMOOTH=0 off, 1 orientation (default), 2 orientation and position (the 0.0.6-0.0.8 filter). */
static int cam_smooth_on(void)
{
    static int v = -1;
    if (v < 0) v = getenv("NFSC_CAM_SMOOTH") ? atoi(getenv("NFSC_CAM_SMOOTH")) : 1;
    return v;
}

static void orthonormal(double *m)   /* rows 1 and 2 orthonormal, row 3 their cross product (the game's handedness) */
{
    double *r0 = m, *r1 = m + 3, *r2 = m + 6;
    const double l0 = sqrt(r0[0] * r0[0] + r0[1] * r0[1] + r0[2] * r0[2]);
    for (int i = 0; i < 3; i++) r0[i] /= l0;
    const double d = r1[0] * r0[0] + r1[1] * r0[1] + r1[2] * r0[2];
    for (int i = 0; i < 3; i++) r1[i] -= d * r0[i];
    const double l1 = sqrt(r1[0] * r1[0] + r1[1] * r1[1] + r1[2] * r1[2]);
    for (int i = 0; i < 3; i++) r1[i] /= l1;
    const double c0 = r0[1] * r1[2] - r0[2] * r1[1], c1 = r0[2] * r1[0] - r0[0] * r1[2], c2 = r0[0] * r1[1] - r0[1] * r1[0];
    const double sgn = (c0 * r2[0] + c1 * r2[1] + c2 * r2[2]) < 0 ? -1.0 : 1.0;
    r2[0] = sgn * c0; r2[1] = sgn * c1; r2[2] = sgn * c2;
}

/* dt: fields since the last picture (1, or 0.5 at 120 fps), so the filters keep their speed per second. */
static void cam_smooth(int restart, double dt)
{
    static double m1[9], m2[9];   /* orientation: two easing stages, so the turn rate itself changes smoothly */
    static double ps[3], pv[3];   /* position and its velocity per field */
    static int ok;
    double t[9], tp[3], dm = 0, r2 = 0;
    for (int i = 0; i < 9; i++) t[i] = RAMW(0x800bc324u + 4 * i) / 65536.0;
    for (int i = 0; i < 3; i++) tp[i] = RAMW(0x800bc30cu + 4 * i) / 65536.0;
    for (int i = 0; i < 9; i++) dm += (t[i] - m2[i]) * (t[i] - m2[i]);
    for (int i = 0; i < 3; i++) { const double r = tp[i] - (ps[i] + pv[i] * dt); r2 += r * r; }
    /* A view change, a respawn or a spin (about 10 degrees or 2 m off): take the game's camera as it is. */
    if (restart || !ok || dm > 0.09 || r2 > 2.0 * 2.0) {
        for (int i = 0; i < 3; i++) { pv[i] = ok && !restart && r2 <= 2.0 * 2.0 ? (tp[i] - ps[i]) / dt : 0; ps[i] = tp[i]; }
        memcpy(m1, t, sizeof m1); memcpy(m2, t, sizeof m2);
        ok = 1;
        return;
    }
    for (int i = 0; i < 3; i++) {   /* a tracking filter with a velocity term: no lag at a steady speed */
        const double pred = ps[i] + pv[i] * dt, r = tp[i] - pred;
        ps[i] = pred + (1.0 - pow(0.65, dt)) * r;
        pv[i] += 0.06 * dt * r;   /* per field, so the gain per second does not double at 120 fps */
        if (cam_smooth_on() == 2) RAMW(0x800bc30cu + 4 * i) = (int32_t)lrint(ps[i] * 65536.0);
    }
    const double k = 1.0 - pow(0.8, dt);
    for (int i = 0; i < 9; i++) m1[i] += (t[i] - m1[i]) * k;
    orthonormal(m1);
    for (int i = 0; i < 9; i++) m2[i] += (m1[i] - m2[i]) * k;
    orthonormal(m2);
    for (int i = 0; i < 9; i++) RAMW(0x800bc324u + 4 * i) = (int32_t)lrint(m2[i] * 65536.0);
}

/* Tests: NFSC_FPS60_NOSTAGE=1 draws from the newest step with only the listed words blended (0.0.5), for A/B. */
static int no_stage(void)
{
    static int v = -1;
    if (v < 0) v = getenv("NFSC_FPS60_NOSTAGE") != NULL;
    return v;
}

/* The field a picture begun now finishes in, if it costs `cost` emulated cycles (a progressive NTSC field is 566,121). */
static uint64_t done_field(int64_t cost)
{
    return hw_fields + (uint64_t)((R.cycles - hw_field_end_cycles + cost) / 566121);
}

static uint64_t last_field;                 /* the field the last picture finished in */
static double cost = 280000;                /* cycles per picture (measured, averaged) */
static int no_wait = -1;

/* One blended picture, shown at emulated time show_at, placed for field `field`. Tagged for the present trace with the
 * step it shows (fractional when interpolated). */
static void picture_at(double show_at, uint64_t field, int fixed, int trace)
{
    static double last_show;
    double dt = (show_at - last_show) / 566121.0;   /* fields since the last picture */
    last_show = show_at;
    if (dt < 0.25 || dt > 4) dt = 1;
    const int n = nfs2_steps;
    double pos = anchor_ok ? (show_at - step_anchor) / kStepCycles - 2.0 : n - 1.0;
    if (pos < n - 3 || pos > n + 1) {   /* the clock lost the steps (pause, dropped ticks): restart one step behind */
        step_anchor = show_at - (n + 1) * kStepCycles;
        pos = n - 1.0;
    }
    if (pos > n) pos = n;
    if (pos < n - 2) pos = n - 2;

    int i = (int)pos, q16 = (int)((pos - i) * 65536.0);
    if (i >= n) { i = n - 1; q16 = 0x10000; }
    if (fixed >= 0) { i = n - 1; q16 = fixed; }
    const Snap *a = &hist[i % kHist], *b = &hist[(i + 1) % kHist];
    static Snap now;
    const int ok = a->step == i && b->step == i + 1;
    const uint8_t *bram = ram_ring[(i + 1) % kHist];
    const int whole = ok && ram_ring_step[(i + 1) % kHist] == i + 1 && pictures_seen >= 8 && !no_stage();
    memcpy(ram_truth, psx_ram, sizeof ram_truth);
    learn_other(ram_truth);
    if (whole) {   /* every word not written by pictures as it was after step i + 1 */
        const uint32_t *src = (const uint32_t *)bram;
        uint32_t *dst = (uint32_t *)psx_ram;
        for (uint32_t w = 0; w < sizeof pic_touched; w++)
            if (step_touched[w] && !pic_touched[w] && !other_touched[w]) dst[w] = src[w];
    }
    xf_last = -1;
    if (ok) { snap_take(&now, n); blend_put(a, b, q16); }
    if (cam_smooth_on()) cam_smooth(!ok || pictures_seen < 2, dt);
    memcpy(ram_staged, psx_ram, sizeof ram_staged);
    if (trace) fprintf(stderr, "fps60: field %llu step %d pos %.3f alpha %.3f cam %d %d shown %d %d gpu skips %u%s\n",
                       (unsigned long long)hw_fields, n, pos, q16 / 65536.0, RAMW(CAM_POS), RAMW(CAM_POS + 8),
                       ok ? now.cam_pos[0] : RAMW(CAM_POS), ok ? now.cam_pos[2] : RAMW(CAM_POS + 8), gpu_skips,
                       ok ? "" : " (not blended)");
    const int64_t c0 = R.cycles - hw_field_end_cycles, t0 = R.cycles;
    const uint32_t pc = (uint32_t)RAMW(CAR_TABLE) + car_pos_off;   /* the player's car: the table's first */
    const int32_t shown_car[2] = { RAMW(pc), RAMW(pc + 8) }, shown_cam[2] = { RAMW(CAM_POS), RAMW(CAM_POS + 8) },
                  shown_m[3] = { RAMW(0x800bc330), RAMW(0x800bc334), RAMW(0x800bc338) };
    ws_begin();
    rec_80073574();
    ws_end();
    if (trace) fprintf(stderr, "fps60: view field %llu cam %d %d %d m %d %d %d %d %d %d %d %d %d\n", (unsigned long long)last_field,
                       RAMW(0x800bc30c), RAMW(0x800bc310), RAMW(0x800bc314), RAMW(0x800bc324), RAMW(0x800bc328),
                       RAMW(0x800bc32c), RAMW(0x800bc330), RAMW(0x800bc334), RAMW(0x800bc338), RAMW(0x800bc33c),
                       RAMW(0x800bc340), RAMW(0x800bc344));
    {   /* keep what the picture wrote; every other word back to the newest step's value */
        const uint32_t *st = (const uint32_t *)ram_staged, *tr = (const uint32_t *)ram_truth;
        uint32_t *ram = (uint32_t *)psx_ram;
        for (uint32_t w = 0; w < sizeof pic_touched; w++) {
            if (ram[w] != st[w]) pic_touched[w] = 1;
            else ram[w] = tr[w];
        }
        memcpy(ram_last, psx_ram, sizeof ram_last);
        ram_last_ok = 1;
        pictures_seen++;
        static int stat = -1;
        if (stat < 0) stat = getenv("NFSC_TRACE_STAGE") != NULL;
        if (stat && (pictures_seen % 300) == 0) {   /* tests: how many words each kind */
            unsigned nst = 0, npic = 0, both = 0;
            for (uint32_t w = 0; w < sizeof pic_touched; w++) {
                nst += step_touched[w]; npic += pic_touched[w]; both += step_touched[w] && pic_touched[w];
                if (step_touched[w] && pic_touched[w] && both <= 40) fprintf(stderr, "stage: both %08x\n", 0x80000000u + w * 4);
            }
            fprintf(stderr, "stage: picture %d step-written %u picture-written %u both %u\n", pictures_seen, nst, npic, both);
        }
    }
    {
        const int interp = ok && (xf_last == 0 || xf_last == 2);
        hw_picture_tag(interp ? i + q16 / 65536.0 : (ok ? i + 1 : n), interp ? HW_PIC_BLEND : HW_PIC_REAL);
    }
    cost += ((double)(R.cycles - t0) - cost) / 8;
    if (no_wait) last_field = done_field(0);   /* 0.0.4: counted from where it really finished */
    if (trace) fprintf(stderr, "fps60: picture cycles %lld..%lld into the field (field %llu) predicted %llu done %llu "
                       "pos %.4f car %d %d cam %d %d%s j %08x %08x %08x %08x %08x %08x m %d %d %d\n", (long long)c0,
                       (long long)(R.cycles - hw_field_end_cycles), (unsigned long long)hw_fields,
                       (unsigned long long)field, (unsigned long long)last_field, pos, shown_car[0], shown_car[1],
                       shown_cam[0], shown_cam[1], ok ? "" : " raw", RAMW(0x800bc3a0), RAMW(0x800bc3a4), RAMW(0x800bc3a8),
                       RAMW(0x800bc3ac), RAMW(0x800bc3b0), RAMW(0x800bc3b4), shown_m[0], shown_m[1], shown_m[2]);
}

/* The race's picture. */
void f_80073574(void)
{
#ifdef PSX_READTRACE
    if (rt_step < 0) rt_step = getenv("NFSC_RT") ? atoi(getenv("NFSC_RT")) : 0;
    if (rt_step && nfs2_steps == rt_step) {
        memset(psx_rt_map, 0, sizeof psx_rt_map);
        psx_rt_on = 1;
        rec_80073574();
        psx_rt_on = 0;
        for (uint32_t w = 0; w < sizeof psx_rt_map; w++) {
            uint32_t b, a2;
            memcpy(&b, rt_pre + w * 4, 4); memcpy(&a2, rt_post + w * 4, 4);
            if ((psx_rt_map[w] & 1) && b != a2) fprintf(stderr, "rt %08x %08x %08x\n", 0x80000000u + w * 4, b, a2);
        }
        rt_step = 0;
        return;
    }
#endif
    static int trace = -1, fixed = -2;
    if (trace < 0) trace = getenv("NFSC_TRACE_FPS60") != NULL;
    /* tests: NFSC_FPS60_ALPHA=<0..1> draws every picture at that point between the two newest steps */
    if (fixed == -2) fixed = getenv("NFSC_FPS60_ALPHA") ? (int)(atof(getenv("NFSC_FPS60_ALPHA")) * 65536.0) : -1;
    if (!nfs2_fps60 || hist_n < 3) {
        if (in_race) hw_field_plan(nfs2_fps60, nfs2_steps);   /* the plan's bookkeeping (Original, race start) */
        ws_begin(); rec_80073574(); ws_end();
        hw_picture_tag(nfs2_steps, HW_PIC_REAL);
        if (trace) fprintf(stderr, "fps60: view field %llu cam %d %d %d m %d %d %d %d %d %d %d %d %d (original)\n",
                           (unsigned long long)hw_fields, RAMW(0x800bc30c), RAMW(0x800bc310), RAMW(0x800bc314),
                           RAMW(0x800bc324), RAMW(0x800bc328), RAMW(0x800bc32c), RAMW(0x800bc330), RAMW(0x800bc334),
                           RAMW(0x800bc338), RAMW(0x800bc33c), RAMW(0x800bc340), RAMW(0x800bc344));
        return;
    }

    /* Exactly one picture per field, finished in that field (its flip shows at the field's end). The race loop draws
     * after each step (64 per second against 59.83 fields) and a picture costs about half a field. Judged by the field
     * it starts in, a picture begun late finished in the next field and that one had none (round 2). Judged by a
     * predicted finish field, a picture that cost less than the estimate finished a field early: two pictures in one
     * field, none in the next, and the sim position, advanced by fields counted from where pictures really finished,
     * ran ahead of the steps and was held at the newest step (unblended; a field then showed two steps of motion:
     * round 3, "moves back, then sharply forward"). Now a picture that would not finish in this field waits for the
     * next one to start. */
    static int started;
    if (no_wait < 0) no_wait = getenv("NFSC_FPS60_NOWAIT") != NULL;   /* tests: 0.0.4's placement, for A/B */
    uint64_t field = done_field((int64_t)(cost * 1.1));
    if (!no_wait && started && field > hw_fields) {
        /* It would finish in the next field: wait for that field to start (as the loop would spin; the timer ticks
         * keep coming) and draw then, so the picture finishes in the field it is placed for. Drawn now, it finished a
         * field early whenever it cost less than the estimate: two pictures in one field and none in the next. */
        const uint64_t f0 = hw_fields;
        while (hw_fields == f0) {
            R.cycles += 256;
            PSX_POLL();
        }
        field = done_field((int64_t)(cost * 1.1));
    }
    if (started && field <= last_field) return;   /* that field has its picture */
    /* The runtime's frame-rate plan for this field (one late policy for every game, psx_hw.h). 0 pictures: the emulation
     * is behind real time or the host GPU is behind the display (e.g. 8x with JINC2 and MSAA): this picture is left
     * out, so the emulation and the sound keep time, and the one on screen stays (never the newest step instead). 2: a
     * second picture at 120 fps. Its mode drops 120 -> 60 -> Original when the host stays late; NFS II's Original in
     * that case is one picture every second field (30 a second, about the game's own rate) at the same lag (two steps):
     * changing the lag in a race would move the picture a step back or ahead. Tests: NFSC_NO_GPU_SKIP=1 never leaves a
     * picture out. */
    const HwFieldPlan plan = hw_field_plan(nfs2_fps60, nfs2_steps);
    static int no_skip = -1;
    if (no_skip < 0) no_skip = getenv("NFSC_NO_GPU_SKIP") != NULL;
    if (started && !no_skip && plan.pictures == 0) { gpu_skips++; return; }
    if (started && plan.mode == HW_FR_ORIGINAL && (field & 1)) return;
    /* The sim position is the picture's own time on the steps' clock, two steps behind (so both steps it blends are
     * done before it is drawn): it advances by exactly the same amount every field. 0.0.2-0.0.5 advanced a position by
     * a measured rate and pulled it towards the newest step each field, which carried the 64-against-60 beat into it. */
    const double show_at = (double)hw_field_end_cycles + (double)(field - hw_fields + 1) * 566121.0;
    started = 1;
    last_field = field;
    uint32_t regs[32];   /* the call's registers (its argument says what to draw), for a second picture */
    memcpy(regs, R.r, sizeof regs);
    picture_at(show_at, field, fixed, trace);
    /* 120 fps: a second picture half a field later on the steps' clock. A picture's flip shows the picture drawn before
     * it, so the picture on display now (drawn last in the field before) goes to the screen one refresh before the
     * field's end (hw_present_mid), and the field's end shows this field's first picture: every picture is shown half a
     * field after the one before it. Only when it fits in the rest of the field (a picture costs about 210,000 of the field's
     * 566,121 cycles with the CPU and GPU sped up as for 60 fps; measured 2026-12-08). */
    if (plan.pictures == 2 && !no_wait && done_field((int64_t)(cost * 1.1)) == last_field && hw_present_mid())
    {
        const uint32_t v0 = R.r[2];
        memcpy(R.r, regs, sizeof regs);
        picture_at(show_at + 566121.0 / 2, field, fixed, trace);
        R.r[2] = v0;
    }
}

/* One simulation step. Tests: NFSC_STEPDUMP="step,step,...:dir" writes RAM after those steps (counted from the start
 * of the run) to dir/step_<n>.bin, for state compares between settings at equal steps. */
void f_80077848(void)
{
    static int steps;
#ifdef PSX_READTRACE
    if (rt_step < 0) rt_step = getenv("NFSC_RT") ? atoi(getenv("NFSC_RT")) : 0;
#endif
    static const char *e = (const char *)1;
    if (e == (const char *)1) e = getenv("NFSC_STEPDUMP");
    const char *pre = e ? strchr(e, ':') : NULL;
    if (pre) {   /* "...:dir" also writes dir/pre_<n>.bin before step n (which words a step writes) */
        char key[24], list[512], path[1024];
        snprintf(key, sizeof key, ",%d,", steps + 1);
        snprintf(list, sizeof list, ",%.*s,", (int)(pre - e), e);
        if (strstr(list, key)) {
            snprintf(path, sizeof path, "%s/pre_%d.bin", pre + 1, steps + 1);
            FILE *f = fopen(path, "wb");
            if (f) { fwrite(psx_ram, 1, sizeof psx_ram, f); fclose(f); }
        }
    }
#ifdef PSX_READTRACE
    if (rt_step > 0 && steps + 1 == rt_step) memcpy(rt_pre, psx_ram, sizeof rt_pre);
#endif
    const int64_t sc0 = R.cycles - hw_field_end_cycles, step_t0 = R.cycles;
    const int learn = in_race && nfs2_fps60 && !no_stage();
    if (learn) { memcpy(ram_pre_step, psx_ram, sizeof ram_pre_step); learn_other(ram_pre_step); }
    rec_80077848();
    if (learn) {
        const uint32_t *a = (const uint32_t *)ram_pre_step, *b = (const uint32_t *)psx_ram;
        for (uint32_t w = 0; w < sizeof step_touched; w++) if (a[w] != b[w]) step_touched[w] = 1;
        memcpy(ram_last, psx_ram, sizeof ram_last);
        ram_last_ok = 1;
    } else ram_last_ok = 0;
    steps++;
    static int tr = -1;
    if (tr < 0) tr = getenv("NFSC_TRACE_FPS60") != NULL;
    if (tr && in_race) fprintf(stderr, "fps60: step %d cycles %lld..%lld (field %llu) cam %d %d %d m %d %d %d %d %d %d %d %d %d car %d %d %d\n",
                               steps, (long long)sc0, (long long)(R.cycles - hw_field_end_cycles), (unsigned long long)hw_fields,
                               RAMW(0x800bc30c), RAMW(0x800bc310), RAMW(0x800bc314), RAMW(0x800bc324), RAMW(0x800bc328),
                               RAMW(0x800bc32c), RAMW(0x800bc330), RAMW(0x800bc334), RAMW(0x800bc338), RAMW(0x800bc33c),
                               RAMW(0x800bc340), RAMW(0x800bc344), RAMW((uint32_t)RAMW(CAR_TABLE) + car_pos_off),
                               RAMW((uint32_t)RAMW(CAR_TABLE) + car_pos_off + 4), RAMW((uint32_t)RAMW(CAR_TABLE) + car_pos_off + 8));
    nfs2_steps = steps;
    if (in_race && nfs2_fps60) {
        snap_take(&hist[steps % kHist], steps);
        memcpy(ram_ring[steps % kHist], psx_ram, sizeof ram_ring[0]);
        ram_ring_step[steps % kHist] = steps;
        const double t0 = (double)step_t0, e = t0 - (step_anchor + steps * kStepCycles);
        if (!anchor_ok || hist_n == 0 || steps != anchor_last + 1 || e > 4 * kStepCycles || e < -4 * kStepCycles)
            step_anchor = t0 - steps * kStepCycles;   /* (re)start at this step */
        else if (e < 0)
            step_anchor += e;                         /* an earlier start: that is closer to the due time */
        else
            step_anchor += e / 64;                    /* follow a slow drift */
        anchor_ok = 1;
        anchor_last = steps;
        hist_n++;
    } else { hist_n = 0; anchor_ok = 0; pictures_seen = 0; }
#ifdef PSX_READTRACE
    if (rt_step > 0 && steps == rt_step) memcpy(rt_post, psx_ram, sizeof rt_post);
#endif
    const char *dir = pre;
    if (dir) {
        char key[24], list[512], path[1024];
        snprintf(key, sizeof key, ",%d,", steps);
        snprintf(list, sizeof list, ",%.*s,", (int)(dir - e), e);
        if (strstr(list, key)) {
            snprintf(path, sizeof path, "%s/step_%d.bin", dir + 1, steps);
            FILE *f = fopen(path, "wb");
            if (f) { fwrite(psx_ram, 1, sizeof psx_ram, f); fclose(f); }
            fprintf(stderr, "stepdump: step %d processed tick %d\n", steps, RAMW(SIM_PROCESSED));
        }
    }
}

