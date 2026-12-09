/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Hooks around recompiled functions of Need for Speed: Porsche Unleashed (SLUS-01104); listed in recomp.json "hooks". */
#include "psx_rec.h"
#include "psx_hw.h"
#include "rec_funcs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define RAMW(a) (*(int32_t *)(psx_ram + ((a) & 0x1FFFFF)))

/* ---------------- the menu's DrawSync chain (2026-12-06) ----------------
 * The menu presents a picture with two DrawSync callbacks: 0x800a2a54 (after the draw environment) uploads images
 * (LoadImage, through the function pointer at 0x800b63d8) and then draws the picture's ordering table
 * (DrawOTag([[gp-0x78c4]+0xc]+4)); 0x800a2ab0 (after that) clears the current picture [gp-0x78c4] and starts the next.
 * libgpu calls the callback from _exeque (0x800612a4) whenever its queue is empty and the GPU DMA idle. Our GPU takes a
 * VRAM upload at once, so the DMA is already idle at the second LoadImage inside 0x800a2a54: 0x800a2ab0 then ran
 * nested, cleared [gp-0x78c4], and 0x800a2a54 drew the ordering table at address 4 (a garbage display list; the GPU
 * DMA never ended, "GPU timeout" in the log, the title screen froze). On the console the upload is still in progress
 * then (the GPU takes VRAM words slower than DMA delivers them), so 0x800a2ab0 runs only after the ordering table is
 * drawn. Here a call of 0x800a2ab0 while 0x800a2a54 runs is put off: libgpu's "callback due" flag (0x800a7ef8) is set
 * again, so _exeque calls it once the DMA of that ordering table ends, as on the console. */
#define GPU_CB_DUE 0x800a7ef8u
static int in_env_cb;

void f_800a2a54(void)
{
    in_env_cb++;
    rec_800a2a54();
    in_env_cb--;
}

void f_800a2ab0(void)
{
    static int logged;
    if (in_env_cb) {
        if (!logged++) fprintf(stderr, "nfs5: DrawSync callback inside the upload callback put off (logged once)\n");
        RAMW(GPU_CB_DUE) = 1;
        return;
    }
    rec_800a2ab0();
}

/* ---------------- the race's frame rate (2026-12-06) ----------------
 * The race is a fixed 30 Hz step: one step per picture (the race clock at 0x800c1ce8 counts pictures, shown as /30 s),
 * and the race loop does not wait for the display: it shows each picture (PutDispEnv, 0x8005fa8c) as soon as it is
 * drawn. On the console that takes two fields or more, so the race runs at 30 pictures a second (or less), the clock
 * in real time. Our CPU and GPU are faster (a picture every 1.4 fields, about 42 a second), and the race ran 1.4 times
 * too fast. While INGAME (the race) is resident, a picture is shown no sooner than two fields after the previous one:
 * VSync(2) (0x80080ea0; libetc's "two fields after the previous VSync") before PutDispEnv. NFSC_RACE_PACE=0 turns
 * it off (measurements). */
#define INGAME_KEY_ADDR 0x80013040u   /* INGAME's first code word (psxrecomp's residency key) */
#define INGAME_KEY 0x3c018001u

int nfs5_fps60 = 0;   /* 0 Original, 1 60 fps, 2 120 fps */
static int nfs5_mid_pic;   /* the picture being drawn is a field's second one (120 fps) */
static char nfs5_pic_kind = 't';   /* tests (NFSC_PICDUMP): the picture being drawn is an extra one ('m') */
static void race_speed(int on);
static int loops;
static int race_mode;   /* the Frame Rate in effect for this step's pictures (0 = Original pictures) */
static int in_race(void) { return (uint32_t)RAMW(INGAME_KEY_ADDR) == INGAME_KEY; }

/* Widescreen (16:9): set by the settings row; tests: NFSC_WIDESCREEN=1. See f_80097658. */
int nfs5_widescreen = 0;
void nfs5_set_widescreen(int on) { nfs5_widescreen = on; }
static int widescreen(void)
{
    static int env = -1;
    if (env < 0) {
        env = getenv("NFSC_WIDESCREEN") != NULL;
        if (env) nfs5_widescreen = atoi(getenv("NFSC_WIDESCREEN"));
    }
    return nfs5_widescreen;
}

/* ---------------- widescreen HUD (2026-12-08) ----------------
 * A race picture is one GPU list (about 3,100 packets). Its first drawing-area packet (E3/E4, 2 words) opens the 3D
 * view; everything from the second one on is the 2D HUD: the top bar (POSITION, TIME, LAP), the tachometer and speed
 * (bottom right), messages, and the minimap (bottom left). Listed with widescreen off and on (NFSC_LIST_LOG, race
 * frame 5200): before the second drawing area every 3D packet differs, from it on every packet is equal. With
 * widescreen on, the hardware renderer draws those packets with X narrowed around the drawing area's centre, so the
 * HUD keeps its 4:3 shape and place (the 2D area is 10..309, centre 160).
 * The minimap has a drawing area of its own (x 20..54 or 340..374: the two picture buffers lie side by side), its
 * frame (a 40x50 sprite at x 18) is drawn just before it with the full 2D area. The hardware renderer narrows a marked
 * packet in a box narrower than the picture around the picture's centre and narrows the box's scissor with it
 * (gpu_hw.cpp, 2026-12-08), so map and frame stay together at their 4:3 place.
 * No cockpit view in this game (chase and bumper views only), so no edge fill. Single view only. */
struct hud_walk { int env, mode, narrow; };
static void hud_packet(uint32_t addr, unsigned n, void *user)
{
    struct hud_walk *w = user;
    if (!n) return;
    const uint32_t w0 = (uint32_t)RAMW(addr + 4), w1 = (uint32_t)RAMW(addr + 8);
    if (n == 2 && w0 >> 24 == 0xE3 && w1 >> 24 == 0xE4) w->env++;
    if (w->env >= 2) { hw_hud_mark_packet(addr, n, w->mode); w->narrow++; }
}
static uint32_t last_list;   /* the last GPU list started (tests: NFSC_TRACE_GPU_BUSY) */
static void hud_list(uint32_t madr)
{
    last_list = madr & 0x1FFFFC;
    hw_hud_clear();
    if (!in_race() || !widescreen()) return;
    struct hud_walk w = { 0, widescreen(), 0 };
    hw_gpu_list_walk(madr, hud_packet, &w);
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_HUD") != NULL;
    if (trace) fprintf(stderr, "hud: field %llu list %06x areas %d, narrowed %d\n",
                       (unsigned long long)hw_fields, madr & 0x1FFFFC, w.env, w.narrow);
}

/* tests/cpu_diff links the hooks without the hardware: no VRAM there (the runtime's definition wins elsewhere) */
__attribute__((weak)) const uint16_t *hw_gpu_vram(void) { return NULL; }

/* libetc's VSync state (0x80080ea0) */
#define VSYNC_COUNT 0x800ace10u        /* vblank counter (the VSync interrupt adds 1) */
#define VSYNC_LAST 0x800abce4u         /* the counter at the previous VSync call */
#define VSYNC_HBASE 0x800abce0u        /* the h-count then (VSync(1) answers from it) */
#define VSYNC_HCOUNT_PTR 0x800abcdcu   /* points at the h-count */

/* the field of the last race picture shown, at every Frame Rate: the first step after a switch to 60/120 fps waits
 * from it, so the race keeps Original's field phase (until 2026-12-09 it was set only at 60/120: the switch's first
 * picture did not wait, every later step ran one field early, and words the game takes from the field count, such as
 * libcd's command timeout 0x800bab78, differed from Original) */
static uint64_t last_present = ~0ull;

void f_8005fa8c(void)
{
    static int hud_hooked;
    if (!hud_hooked++) hw_set_gpu_list_hook(hud_list);
    static int on = -1;
    if (on < 0) on = getenv("NFSC_RACE_PACE") ? atoi(getenv("NFSC_RACE_PACE")) : 1;
    hw_set_wide_frames(in_race() ? widescreen() : 0);
    if (!in_race()) race_speed(0);
    if (on && in_race() && race_mode) {
        /* 60 fps: one picture per field. The game's own wait (0x800a5740: a field counter against twice the byte at
         * 0x800b62f0, 2 in a race) is lowered to one field in f_8004d738; this wait in emulated time makes it exact. */
        if (nfs5_mid_pic) {}   /* 120 fps: the second picture of a field (presented with hw_present_mid) */
        else if (last_present != ~0ull && hw_fields <= last_present && hw_fields + 4 > last_present) {
            const uint64_t f0 = hw_fields;
            while (hw_fields == f0) { R.cycles += 256; PSX_POLL(); }
        }
        last_present = hw_fields;
        /* the step's true picture notes libetc's VSync state as Original's VSync(2) does: a later switch to Original
         * then waits from this picture, not from the last Original one */
        if (nfs5_pic_kind == 't') {
            RAMW(VSYNC_LAST) = RAMW(VSYNC_COUNT);
            RAMW(VSYNC_HBASE) = (int32_t)psx_r32((uint32_t)RAMW(VSYNC_HCOUNT_PTR));
        }
    } else if (on && in_race()) {
        /* VSync(2) as libetc does it (0x80080ea0: wait until its vblank counter reaches the previous call's + 1, then
         * for the next vblank; note the counter and the h-count), without libetc's timeout: that one counts polling
         * loops (2^15 per field), and our emulated loop is faster than the console's, so a wait over 0.81 field gave
         * up early ("VSync: timeout", 2026-12-09: 1,830 waits of a headless race, the second wait timed out in most of
         * those that started early in a field). */
        static int tr = -1;   /* tests: NFSC_TRACE_PACE=1 logs the fields this wait took */
        if (tr < 0) tr = getenv("NFSC_TRACE_PACE") != NULL;
        const uint64_t f0 = hw_fields;
        const int32_t first = RAMW(VSYNC_LAST) + 1;
        while (RAMW(VSYNC_COUNT) - first < 0) { R.cycles += 256; PSX_POLL(); }
        const int32_t next = RAMW(VSYNC_COUNT) + 1;
        while (RAMW(VSYNC_COUNT) - next < 0) { R.cycles += 256; PSX_POLL(); }
        RAMW(VSYNC_LAST) = RAMW(VSYNC_COUNT);
        RAMW(VSYNC_HBASE) = (int32_t)psx_r32((uint32_t)RAMW(VSYNC_HCOUNT_PTR));
        last_present = hw_fields;
        if (tr) fprintf(stderr, "pace: loop %d field %llu waited %llu fields\n", loops, (unsigned long long)f0,
                        (unsigned long long)(hw_fields - f0));
    }
    const uint32_t env = R.r[4];
    rec_8005fa8c();
    {   /* tests: NFSC_PICDUMP="dir:from:to" writes every picture shown in fields from..to (PutDispEnv's display area,
         * 15-bit VRAM; headless at 1x) to dir/pic_<n>_f<field>_<kind>.ppm, kind m = an extra (moved) picture, t = true */
        static const char *pd = (const char *)1;
        static char dir[512]; static unsigned long long from, to; static int n;
        if (pd == (const char *)1) {
            pd = getenv("NFSC_PICDUMP");
            if (pd && sscanf(pd, "%511[^:]:%llu:%llu", dir, &from, &to) != 3) pd = NULL;
        }
        const uint16_t *v = pd ? hw_gpu_vram() : NULL;
        if (v && hw_fields >= from && hw_fields <= to) {
            const int x0 = (int16_t)psx_r16(env), y0 = (int16_t)psx_r16(env + 2), w = (int16_t)psx_r16(env + 4),
                      h = (int16_t)psx_r16(env + 6);
            char path[700];
            snprintf(path, sizeof path, "%s/pic_%05d_f%llu_%c.ppm", dir, n++, (unsigned long long)hw_fields,
                     nfs5_pic_kind);
            FILE *f = w > 0 && h > 0 && w <= 1024 && h <= 512 ? fopen(path, "wb") : NULL;
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", w, h);
                for (int y = 0; y < h; y++)
                    for (int x = 0; x < w; x++) {
                        const uint16_t c = v[((y0 + y) & 511) * 1024 + ((x0 + x) & 1023)];
                        const uint8_t px[3] = { (uint8_t)((c & 31) << 3), (uint8_t)(((c >> 5) & 31) << 3),
                                                (uint8_t)(((c >> 10) & 31) << 3) };
                        fwrite(px, 1, 3, f);
                    }
                fclose(f);
            }
        }
    }
}

/* ---------------- widescreen (2026-12-06) ----------------
 * The camera's view matrix is built at 0x80097b40-0x80097cac (camera struct +0x64, for the race 0x8011ec08); its X row
 * is scaled for the screen's aspect by 0x80097658 (a0 = the row, three 4.12 halfwords), with the factor at
 * 0x800b6070 ([gp-0x7dc0], about 1.318, set by 0x80097624). Projection and the game's culling both work from that
 * matrix, so a factor 3/4 as large gives one camera with a view 4/3 wider, and hw_set_wide_frames (in PutDispEnv
 * above) shows the picture at 16:9. Only while INGAME is resident (the race). */
#define ASPECT 0x800b6070u

void f_80097658(void)
{
    if (!widescreen() || !in_race()) { rec_80097658(); return; }
    const int32_t k = RAMW(ASPECT);
    RAMW(ASPECT) = (int32_t)hw_wide_x(k, widescreen());
    rec_80097658();
    RAMW(ASPECT) = k;
}

/* ---------------- the race loop (0x80069258, 2026-12-06) ----------------
 * Per picture: pad, the race clock 0x8007a338 (+1 per picture at 0x800c1ce8), the simulation (0x8004e438 and
 * 0x80038a64 on the scratchpad stack, 0x800903fc), 0x800394fc (pad, pause), then the picture 0x8004d738 (INGAME: draws
 * each view with 0x8004da20, presents with 0x800a42a0). */

#ifdef PSX_READTRACE
/* Debug builds (-DPSX_READTRACE): NFSC_RT=<n> lists the RAM words loop <n> (counted from the first race picture)
 * changed before its picture that the picture reads, as "rt addr before after". */
int psx_rt_on;
uint8_t psx_rt_map[0x200000 / 4];
static uint8_t rt_pre[0x200000], rt_post[0x200000];
static int rt_loop = -1;
/* Debug builds: NFSC_SIMRT=<loop>:<file> writes the read/write map of race loop <n>'s step (its clock, simulation
 * and pad, up to the picture) to <file>, a byte per RAM word (psx_rt_map). The words with bit 2 (read before written)
 * that differ between two settings at the same step (NFSC_STEPDUMP) are the step's inputs that differ: how a picture
 * leaks into the race (2026-12-09: the camera; see "The race camera's state across pictures"). */
static int sim_loop = -1; static char sim_file[512];
static void sim_rt_end(void)
{
    if (sim_loop > 0 && psx_rt_on && loops == sim_loop) {
        psx_rt_on = 0;
        FILE *f = fopen(sim_file, "wb"); if (f) { fwrite(psx_rt_map, 1, sizeof psx_rt_map, f); fclose(f); }
    }
}
#endif

void f_8007a338(void)
{
    loops++;
    {   /* tests: NFSC_STEPDUMP="loop,loop,...:dir" (or "from-to/every:dir") writes RAM before those race loops' clock
         * and simulation to dir/step_<n>.bin (state compares between settings at equal race steps) */
        static const char *e = (const char *)1;
        if (e == (const char *)1) e = getenv("NFSC_STEPDUMP");
        const char *dir = e ? strchr(e, ':') : NULL;
        char key[24], list[512], path[1024];
        int lo, hi, every;
        snprintf(key, sizeof key, ",%d,", loops);
        if (dir && (sscanf(e, "%d-%d/%d:", &lo, &hi, &every) == 3
                        ? every > 0 && loops >= lo && loops <= hi && (loops - lo) % every == 0
                        : snprintf(list, sizeof list, ",%.*s,", (int)(dir - e), e) > 0 && strstr(list, key) != NULL)) {
            snprintf(path, sizeof path, "%s/step_%d.bin", dir + 1, loops);
            FILE *f = fopen(path, "wb");
            if (f) { fwrite(psx_ram, 1, 0x200000, f); fclose(f); }
            extern void nfs5_dump_pics(const char *path);
            snprintf(path, sizeof path, "%s/pics_%d.bin", dir + 1, loops);
            nfs5_dump_pics(path);
        }
    }
    {   /* tests: NFSC_TRACE_WORDS="addr,addr,..." logs loop, race clock and value whenever one of those RAM words
         * changed since the previous race loop (state compares between settings, e.g. the lap records 0x800fa878) */
        static int n = -1; static uint32_t a[16]; static int32_t v[16];
        if (n < 0) {
            n = 0;
            for (const char *w = getenv("NFSC_TRACE_WORDS"); w && *w && n < 16; ) {
                a[n] = (uint32_t)strtoul(w, NULL, 16); v[n] = RAMW(a[n]); n++;
                w = strchr(w, ','); if (w) w++;
            }
        }
        for (int i = 0; i < n; i++)
            if (RAMW(a[i]) != v[i]) {
                v[i] = RAMW(a[i]);
                fprintf(stderr, "words: loop %d clock %d %08x = %d\n", loops, RAMW(0x800c1ce8u), a[i], v[i]);
            }
    }
#ifdef PSX_READTRACE
    if (sim_loop < 0) {
        sim_loop = 0;
        if (getenv("NFSC_SIMRT")) sscanf(getenv("NFSC_SIMRT"), "%d:%511s", &sim_loop, sim_file);
    }
    if (sim_loop > 0 && loops == sim_loop) { memset(psx_rt_map, 0, sizeof psx_rt_map); psx_rt_on = 1; }
    if (rt_loop < 0) rt_loop = getenv("NFSC_RT") ? atoi(getenv("NFSC_RT")) : 0;
    if (rt_loop > 0 && loops == rt_loop) memcpy(rt_pre, psx_ram, sizeof rt_pre);
#endif
    rec_8007a338();
}

/* ---------------- 60 and 120 fps (2026-12-06, rebuilt 2026-12-09) ----------------
 * The race steps 30 times a second and draws one picture per step (0x8004d738), shown two fields apart. With 60 fps
 * each step gets one more picture, drawn first and shown one field earlier, with the moving things placed halfway
 * between the previous step and this one; the true picture follows a field later (the pace in PutDispEnv waits one
 * field per picture). 120 fps: three more (a quarter, half, three quarters of the way), two pictures per field, the
 * field's second handed to the screen with hw_present_mid(). Race speed is unchanged: one step per two fields.
 *
 * What is moved: only transforms. A transform is a PsyQ MATRIX (3x3 4.12 halfwords, a pad, three 32-bit
 * translations): the scene nodes' local (+0x08) and world (+0x28) matrices of the cars and wheels (0x74-byte nodes,
 * reached through pointer arrays such as 0x800d1a18), the camera (0x800c1dd8, the race camera struct +0x44 and its
 * view matrix +0x64) and other objects. They are found per step by shape: a 4-byte aligned MATRIX whose rows are
 * mutually orthogonal, rows 2 and 3 of unit length and row 1 of a length within 0.5-2 (the view matrix's X row is
 * scaled for the aspect), in this step and the step before, with translations below 2^22. Rotation is interpolated
 * as a quaternion (slerp; skipped above 90 degrees, as for spinning wheels), the row lengths and translations
 * linearly. A group whose translation jumps more than 4096 keeps this step's value (a cut, a ring buffer slot).
 * Nothing else in RAM is touched: counters, pointers, flags, the race clock keep this step's value.
 * Until 2026-12-08 every RAM word that "moved smoothly" was blended (700-900 words a step); that also blended step
 * counters (0x800c1ce8 the race clock, 0x800c1cec and 0x800bab78 by 2 a step: odd values the game never has), and a
 * word changed by an interrupt or the loader thread during the extra picture kept a value derived from the blended
 * one for good (play-test 2026-12-08: the 120 fps race froze into texture noise after 9.6 s).
 *
 * Rules (the shared 60/120 fps design, play-test 2026-12-08):
 * - The transforms are written only for the extra picture and put back unconditionally after it.
 * - Words the true pictures write are never moved (learned per race, as before).
 * - The race clock must have advanced by one in this step and the step before (no extra pictures before the start,
 *   in the pause menu, or in the first step after it, a Frame Rate change or a load): the race and the time before
 *   the start are those of Original.
 * - A step that changes the game state (pause opened or closed) draws only its true picture: the picture runs the
 *   pause panel, and a second picture closed it again.
 * - Cut: the camera (0x800c1dd8) jumps more than 2048 or turns more than 30 degrees: the extra pictures show this
 *   step unmoved.
 * - Confidence: the player's car node (0x800c1db4) moved but its world matrix was not found, or the number of
 *   transforms fell below half or rose above twice (+16) the previous step's: the extra pictures show this step
 *   unmoved. Counted in the trace (NFSC_TRACE_FPS60=1).
 * - The Frame Rate setting is read once per step. */
#define RAMSZ 0x200000u
#define FIELDS_PER_PIC 0x800b62f0u   /* the race present waits twice this many field-counter steps */
#define RACE_CLOCK 0x800c1ce8u       /* race clock: +1 a step once the race has started */
#define PRESENT_FIELDS 0x800b6584u   /* that field counter (byte, [gp-0x78ac]; 0 after each present) */
#define CAMERA_MAT 0x800c1dd8u       /* the camera's MATRIX (a copy of the camera node's world matrix) */
#define PLAYER_NODE 0x800c1db4u      /* pointer to the player car's body node */
#define GAME_STATE 0x800b496cu       /* 1 racing, 2 the pause (see f_8004d738_ingame) */
#define GAME_HANDLER 0x800b4974u     /* the state's handler */
#define GAME_FLAGS 0x800bcfbcu       /* 0x800 racing, 0x1810 paused */
#define BL_LO 0xa8000u              /* heap and data: above the executable's code, below the stacks */
#define BL_HI 0x1f8000u
static uint8_t prev_ram[RAMSZ];      /* RAM at the previous step's picture */
static int hist;                     /* steps in a row with the race clock advancing by one */
static int32_t prev_clock = -1;
static uint8_t drawn[RAMSZ / 4];     /* words a true picture has written: never moved */

struct xform {
    uint32_t a;                      /* RAM offset of the MATRIX */
    int rot, n_t;                    /* rotation interpolated; translations interpolated */
    float qp[4], qc[4], lp[3], lc[3];
    int flip;                        /* determinant negative: row 2 negated while interpolating */
    int16_t mc[9];
    int32_t tp[3], tc[3];
};
static struct xform *xf;
static unsigned xf_n, xf_cap, xf_prev_n;
static struct { unsigned steps, blended, cut, fallback, no_player; } st;

static int16_t h16(const uint8_t *m, uint32_t a) { int16_t v; memcpy(&v, m + a, 2); return v; }
static int32_t w32(const uint8_t *m, uint32_t a) { int32_t v; memcpy(&v, m + a, 4); return v; }

/* rows' lengths l[3] and unit rows r[9] of a transform-shaped MATRIX; 0 if it is not one */
static int mat_shape(const uint8_t *m, uint32_t a, float r[9], float l[3])
{
    for (int i = 0; i < 3; i++) {
        float s = 0;
        for (int j = 0; j < 3; j++) { r[i * 3 + j] = h16(m, a + 2 * (i * 3 + j)); s += r[i * 3 + j] * r[i * 3 + j]; }
        l[i] = sqrtf(s);
        const float lo = i ? 4096.f * 0.96f : 2048.f, hi = i ? 4096.f * 1.04f : 8192.f;
        if (l[i] < lo || l[i] > hi) return 0;
        for (int j = 0; j < 3; j++) r[i * 3 + j] /= l[i];
    }
    for (int i = 0; i < 3; i++)
        for (int j = i + 1; j < 3; j++) {
            const float d = r[i * 3] * r[j * 3] + r[i * 3 + 1] * r[j * 3 + 1] + r[i * 3 + 2] * r[j * 3 + 2];
            if (fabsf(d) > 0.04f) return 0;
        }
    for (int i = 0; i < 3; i++) {
        const int32_t t = w32(m, a + 0x14 + 4 * i);
        if (t >= (1 << 22) || t <= -(1 << 22)) return 0;
    }
    return 1;
}

static float det3(const float r[9])
{
    return r[0] * (r[4] * r[8] - r[5] * r[7]) - r[1] * (r[3] * r[8] - r[5] * r[6]) + r[2] * (r[3] * r[7] - r[4] * r[6]);
}

static void mat_quat(const float r[9], float q[4])   /* rows r of a rotation -> (w, x, y, z) */
{
    const float t = r[0] + r[4] + r[8];
    if (t > 0) {
        const float s = sqrtf(t + 1.f) * 2;
        q[0] = s / 4; q[1] = (r[7] - r[5]) / s; q[2] = (r[2] - r[6]) / s; q[3] = (r[3] - r[1]) / s;
    } else if (r[0] > r[4] && r[0] > r[8]) {
        const float s = sqrtf(1.f + r[0] - r[4] - r[8]) * 2;
        q[0] = (r[7] - r[5]) / s; q[1] = s / 4; q[2] = (r[1] + r[3]) / s; q[3] = (r[2] + r[6]) / s;
    } else if (r[4] > r[8]) {
        const float s = sqrtf(1.f + r[4] - r[0] - r[8]) * 2;
        q[0] = (r[2] - r[6]) / s; q[1] = (r[1] + r[3]) / s; q[2] = s / 4; q[3] = (r[5] + r[7]) / s;
    } else {
        const float s = sqrtf(1.f + r[8] - r[0] - r[4]) * 2;
        q[0] = (r[3] - r[1]) / s; q[1] = (r[2] + r[6]) / s; q[2] = (r[5] + r[7]) / s; q[3] = s / 4;
    }
    const float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; i++) q[i] /= n;
}

static void quat_mat(const float q[4], float r[9])
{
    const float w = q[0], x = q[1], y = q[2], z = q[3];
    r[0] = 1 - 2 * (y * y + z * z); r[1] = 2 * (x * y - z * w);     r[2] = 2 * (x * z + y * w);
    r[3] = 2 * (x * y + z * w);     r[4] = 1 - 2 * (x * x + z * z); r[5] = 2 * (y * z - x * w);
    r[6] = 2 * (x * z - y * w);     r[7] = 2 * (y * z + x * w);     r[8] = 1 - 2 * (x * x + y * y);
}

static float quat_angle(const float a[4], const float b[4])   /* radians between two orientations */
{
    float d = fabsf(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
    if (d > 1) d = 1;
    return 2 * acosf(d);
}

/* the transforms that moved from the previous step (prev_ram) to this one (psx_ram); returns 0 for a cut */
static int find_xforms(void)
{
    xf_prev_n = xf_n;
    xf_n = 0;
    int cut = 0;
    for (uint32_t a = BL_LO; a < BL_HI; a += 4) {
        if (!memcmp(prev_ram + a, psx_ram + a, 32)) continue;
        float rp[9], rc[9], lp[3], lc[3];
        if (!mat_shape(psx_ram, a, rc, lc) || !mat_shape(prev_ram, a, rp, lp)) continue;
        int skip = 0;
        for (uint32_t w = a; w < a + 32; w += 4) skip |= drawn[w >> 2];
        if (skip) continue;
        struct xform x = { .a = a };
        int jump = 0;
        for (int i = 0; i < 3; i++) {
            x.tp[i] = w32(prev_ram, a + 0x14 + 4 * i);
            x.tc[i] = w32(psx_ram, a + 0x14 + 4 * i);
            if (x.tc[i] - x.tp[i] > 4096 || x.tp[i] - x.tc[i] > 4096) jump = 1;
            if (x.tc[i] != x.tp[i]) x.n_t = 1;
        }
        for (int i = 0; i < 9; i++) x.mc[i] = h16(psx_ram, a + 2 * i);
        const float dp = det3(rp), dc = det3(rc);
        if ((dp < 0) != (dc < 0)) { a += 28; continue; }   /* a mirror flip is no motion */
        x.flip = dc < 0;
        if (x.flip) for (int j = 3; j < 6; j++) { rp[j] = -rp[j]; rc[j] = -rc[j]; }
        mat_quat(rp, x.qp); mat_quat(rc, x.qc);
        if (x.qp[0] * x.qc[0] + x.qp[1] * x.qc[1] + x.qp[2] * x.qc[2] + x.qp[3] * x.qc[3] < 0)
            for (int i = 0; i < 4; i++) x.qp[i] = -x.qp[i];
        const float ang = quat_angle(x.qp, x.qc);
        x.rot = ang > 1e-6f && ang < 1.5708f;
        for (int i = 0; i < 3; i++) { x.lp[i] = lp[i]; x.lc[i] = lc[i]; }
        if (a == (CAMERA_MAT & 0x1fffff) && (jump || ang > 0.5236f)) cut = 1;   /* 2048 / 30 degrees: see below */
        if (a == (CAMERA_MAT & 0x1fffff)) {
            for (int i = 0; i < 3; i++) if (x.tc[i] - x.tp[i] > 2048 || x.tp[i] - x.tc[i] > 2048) cut = 1;
        }
        a += 28;   /* the next MATRIX starts after this one */
        if (jump) continue;
        if (xf_n == xf_cap) { xf_cap = xf_cap ? xf_cap * 2 : 256; xf = realloc(xf, xf_cap * sizeof *xf); }
        xf[xf_n++] = x;
    }
    return !cut;
}

/* the player car's world matrix moved but was not found: no confidence in the transforms of this step */
static int player_found(void)
{
    const uint32_t node = (uint32_t)RAMW(PLAYER_NODE);
    if ((node >> 21) != 0x400) return 1;
    const uint32_t m = (node & 0x1fffff) + 0x28;
    if (m < BL_LO || m + 32 > BL_HI || !memcmp(prev_ram + m, psx_ram + m, 32)) return 1;
    for (unsigned i = 0; i < xf_n; i++) if (xf[i].a == m) return 1;
    return 0;
}

static void put_xforms(float f)   /* f = 0 previous step .. 1 this step */
{
    for (unsigned i = 0; i < xf_n; i++) {
        const struct xform *x = &xf[i];
        if (x->rot) {
            float q[4], r[9], d = 0;
            for (int k = 0; k < 4; k++) d += x->qp[k] * x->qc[k];
            if (d > 1) d = 1;
            const float th = acosf(d), sn = sinf(th);
            const float u = sn > 1e-5f ? sinf((1 - f) * th) / sn : 1 - f, v = sn > 1e-5f ? sinf(f * th) / sn : f;
            for (int k = 0; k < 4; k++) q[k] = u * x->qp[k] + v * x->qc[k];
            quat_mat(q, r);
            if (x->flip) for (int j = 3; j < 6; j++) r[j] = -r[j];
            for (int row = 0; row < 3; row++) {
                const float l = x->lp[row] + (x->lc[row] - x->lp[row]) * f;
                for (int j = 0; j < 3; j++) {
                    const int16_t h = (int16_t)lrintf(r[row * 3 + j] * l);
                    memcpy(psx_ram + x->a + 2 * (row * 3 + j), &h, 2);
                }
            }
        }
        if (x->n_t)
            for (int k = 0; k < 3; k++) {
                const int32_t t = x->tp[k] + (int32_t)lrintf((float)(x->tc[k] - x->tp[k]) * f);
                memcpy(psx_ram + x->a + 0x14 + 4 * k, &t, 4);
            }
    }
}

static void restore_xforms(void)   /* unconditionally: this step's values */
{
    for (unsigned i = 0; i < xf_n; i++) {
        memcpy(psx_ram + xf[i].a, xf[i].mc, 18);
        memcpy(psx_ram + xf[i].a + 0x14, xf[i].tc, 12);
    }
}

/* tests: NFSC_STEPDUMP also writes dir/pics_<n>.bin, a byte per RAM word: 1 if it changed while a race picture ran
 * (true or extra; the picture itself, interrupts and the loader thread during it). State compares between settings
 * leave those words out: what remains is the state the race steps write. */
static uint8_t *pic_mask, *pic_pre;
static void picture(void)
{
    {   /* tests: NFSC_TRACE_GPU_BUSY=1 counts race pictures that start while the GPU's DMA (channel 2) still runs a list:
         * the picture about to fill an ordering table could then overwrite one the GPU reads */
        static int tr = -1; static unsigned pics, busy, same;
        if (tr < 0) tr = getenv("NFSC_TRACE_GPU_BUSY") != NULL;
        if (tr) {
            pics++;
            const int b = (psx_r32(0x1f8010a8u) & 0x01000000u) != 0;
            const uint32_t inflight = last_list;
            busy += b;
            rec_8004d738_ingame();
            /* the list this picture started is the one the GPU was still reading: its ordering table was rebuilt */
            if (b && last_list == inflight) {
                same++;
                fprintf(stderr, "gpubusy: field %llu picture %u (%c) rebuilt list %06x while the GPU read it\n",
                        (unsigned long long)hw_fields, pics, nfs5_pic_kind, inflight);
            }
            if (pics % 3000 == 0)
                fprintf(stderr, "gpubusy: %u pictures, %u started with the GPU DMA busy, %u rebuilt the list in use\n",
                        pics, busy, same);
            return;
        }
    }
    static int on = -1;
    if (on < 0) on = getenv("NFSC_STEPDUMP") != NULL;
    if (!on) { rec_8004d738_ingame(); return; }
    if (!pic_mask) { pic_mask = calloc(RAMSZ / 4, 1); pic_pre = malloc(RAMSZ); }
    memcpy(pic_pre, psx_ram, RAMSZ);
    rec_8004d738_ingame();
    for (uint32_t a = 0; a < RAMSZ; a += 4) if (memcmp(pic_pre + a, psx_ram + a, 4)) pic_mask[a >> 2] = 1;
}

void nfs5_dump_pics(const char *path)
{
    FILE *f = pic_mask ? fopen(path, "wb") : NULL;
    if (f) { fwrite(pic_mask, 1, RAMSZ / 4, f); fclose(f); }
}

/* The race camera's state across pictures (2026-12-09). The camera runs inside each picture, not in the race step:
 * - the chase camera 0x80034ba8 (a0 = the view; its controller [[a0+0x14]+0x38]+0xe0, for the race 0x800d1aac,
 *   holds the smoothed follow state, +0x08..+0x2c) moves the camera struct [a0+0x18] (for the race 0x8011ec08);
 * - 0x80033b34 (a0 = the camera struct; called by each view's draw 0x8004da20) sets the camera's motion +0xbc/+0xbe/
 *   +0xc0 to its position (+0x18/+0x1c/+0x20) minus the one at the previous picture (+0xb0..+0xb8, then set to the
 *   position).
 * The race step reads the camera (its view translation +0x78/+0x80 and the motion) in 0x8008ffb4 -> 0x8008fd1c/
 * 0x8008fa60, the sound's per-car values (0x800f8ba4, 0x80104ba8, 0x80110e80, ...). An extra picture ran the camera
 * once more: the follow state went on 2 (60 fps) or 4 (120 fps) times a step and the motion was half or a quarter of
 * Original's, so those values (32-44 words) differed from Original (the cars' transforms did not), and the camera
 * followed more stiffly than in Original. So these structs are saved before each extra picture and put back after it:
 * the extra picture shows the camera run on the in-between cars, the true picture runs it from the state Original has.
 * Structs are learned from the calls (any picture) and forgotten when the history restarts (a new race). */
static int in_extra;   /* an extra picture is being drawn */
static struct { uint32_t a, n; uint8_t b[0xc4]; } cam_rg[8];
static int cam_rg_n;

static void cam_note(uint32_t addr, uint32_t n)
{
    const uint32_t a = addr & 0x1fffffu;
    if (addr >> 21 != 0x400 || a < BL_LO || a + n > BL_HI) return;
    for (int i = 0; i < cam_rg_n; i++) if (cam_rg[i].a == a) return;
    if (cam_rg_n == (int)(sizeof cam_rg / sizeof cam_rg[0])) return;
    cam_rg[cam_rg_n].a = a; cam_rg[cam_rg_n].n = n;
    if (in_extra) memcpy(cam_rg[cam_rg_n].b, psx_ram + a, n);   /* first seen in an extra picture: from now */
    cam_rg_n++;
}

void f_80034ba8_ingame(void)
{
    const uint32_t view = R.r[4];
    if (view >> 21 == 0x400) {
        const uint32_t target = (uint32_t)RAMW(view + 0x14);
        if (target >> 21 == 0x400) cam_note((uint32_t)RAMW(target + 0x38) + 0xe0, 0x30);
    }
    rec_80034ba8_ingame();
}

void f_80033b34_ingame(void)
{
    cam_note(R.r[4], 0xc4);
    rec_80033b34_ingame();
}

static void cam_save(void) { for (int i = 0; i < cam_rg_n; i++) memcpy(cam_rg[i].b, psx_ram + cam_rg[i].a, cam_rg[i].n); }
static void cam_restore(void) { for (int i = 0; i < cam_rg_n; i++) memcpy(psx_ram + cam_rg[i].a, cam_rg[i].b, cam_rg[i].n); }


static int fast;
static void race_speed(int on)
{
    if (on == fast) return;
    fast = on;
    psx_cpi4 = on ? 1 : 4;
    hw_set_gpu_speed(on ? 3 : 0);
}
static int fps60_trace = -1;
#ifdef PSX_READTRACE
/* Debug builds: NFSC_CHAN=<from>:<to> lists ("chan <addr> <steps>") the RAM words an extra picture wrote and the
 * step's true picture then read before writing, in race loops from..to: what an extra picture can pass on. */
static uint8_t chan_w[RAMSZ / 4], chan_hit[RAMSZ / 4]; static int chan_lo = -1, chan_hi, chan_on;
static void chan_begin(void)
{
    if (chan_lo < 0) { chan_lo = 0; if (getenv("NFSC_CHAN")) sscanf(getenv("NFSC_CHAN"), "%d:%d", &chan_lo, &chan_hi); }
    chan_on = chan_lo > 0 && loops >= chan_lo && loops <= chan_hi && !psx_rt_on;
    if (!chan_on) return;
    memset(psx_rt_map, 0, sizeof psx_rt_map); psx_rt_on = 1;
}
static void chan_extra_end(void)
{
    if (!chan_on) return;
    psx_rt_on = 0;
    for (unsigned w = 0; w < RAMSZ / 4; w++) if (psx_rt_map[w] & 2) chan_w[w] = 1;
}
static void chan_true_begin(void) { if (chan_on) { memset(psx_rt_map, 0, sizeof psx_rt_map); psx_rt_on = 1; } }
static void chan_true_end(void)
{
    if (!chan_on) return;
    psx_rt_on = 0;
    for (unsigned w = 0; w < RAMSZ / 4; w++) if ((psx_rt_map[w] & 4) && chan_w[w]) chan_hit[w]++;
    memset(chan_w, 0, sizeof chan_w);
    if (loops == chan_hi)
        for (unsigned w = 0; w < RAMSZ / 4; w++)
            if (chan_hit[w]) fprintf(stderr, "chan %08x %d\n", 0x80000000u + w * 4, chan_hit[w]);
}
#endif

static void picture_60(int mode, int row)
{
    st.steps++;
    int ok = find_xforms();
    if (!ok) st.cut++;
    if (ok && !player_found()) { ok = 0; st.fallback++; st.no_player++; }
    if (ok && xf_prev_n && (xf_n * 2 < xf_prev_n || xf_n > xf_prev_n * 2 + 16)) { ok = 0; st.fallback++; }
    static int noblend = -1;   /* tests: NFSC_FPS60_NOBLEND=1 draws the extra pictures without moving anything */
    if (noblend < 0) noblend = getenv("NFSC_FPS60_NOBLEND") != NULL;
    if (noblend) ok = 0;
    if (ok) st.blended++;
    memcpy(prev_ram, psx_ram, RAMSZ);   /* this step's state, before its pictures */
    /* 120 fps on a 120 Hz display (else 60): four pictures a step, two per field; the second of each field is drawn
     * after hw_present_mid() has handed the one on display to the screen for the field's first refresh. */
    const int quad = mode == 2 && hw_mid_wanted();
    const double step = RAMW(RACE_CLOCK);
    for (int q = quad ? 1 : 2; q < 4; q += quad ? 1 : 2) {
        if (quad && q == 3) hw_field_plan(row, (int32_t)step);   /* the step's second field (the late count) */
        if (ok) put_xforms(q / 4.f);
        /* a field's second picture does not wait: not in PutDispEnv (nfs5_mid_pic), nor in the present 0x800a5740,
         * whose field counter is set as if its wait were over */
        nfs5_mid_pic = quad && (q & 1) == 0;
        if (nfs5_mid_pic) psx_ram[PRESENT_FIELDS & 0x1fffff] = 2;
        nfs5_pic_kind = ok ? 'm' : 'u';
        cam_save();
        in_extra = 1;
#ifdef PSX_READTRACE
        chan_begin();
#endif
        picture();
#ifdef PSX_READTRACE
        chan_extra_end();
#endif
        in_extra = 0;
        cam_restore();
        nfs5_pic_kind = 't';
        nfs5_mid_pic = 0;
        hw_picture_tag(ok ? step - 1 + q / 4.0 : step, ok ? HW_PIC_BLEND : HW_PIC_REAL);
        if (ok) restore_xforms();
        if (fps60_trace) fprintf(stderr, "fps60: loop %d field %llu q %d moved %u transforms%s, cycles %lld into the field\n",
                                 loops, (unsigned long long)hw_fields, q, ok ? xf_n : 0, ok ? "" : " (step unmoved)",
                                 (long long)(R.cycles - hw_field_end_cycles));
        if (quad && (q & 1)) hw_present_mid();   /* the field's first picture is on display: its second follows */
    }
    if (!quad) hw_field_plan(row, (int32_t)step);   /* 60 fps: the step's second field */
    nfs5_mid_pic = quad;
    if (quad) psx_ram[PRESENT_FIELDS & 0x1fffff] = 2;
#ifdef PSX_READTRACE
    chan_true_begin();
#endif
    picture();
#ifdef PSX_READTRACE
    chan_true_end();
#endif
    nfs5_mid_pic = 0;
    hw_picture_tag(step, HW_PIC_REAL);
    /* what the true picture wrote (the extra pictures' transforms were put back) */
    for (uint32_t a = BL_LO; a < BL_HI; a += 4)
        if (memcmp(prev_ram + a, psx_ram + a, 4)) drawn[a >> 2] = 1;
    if (fps60_trace && st.steps % 300 == 0)
        fprintf(stderr, "fps60: %u steps: %u moved, %u cuts, %u fallbacks (%u player car not found); %u transforms\n",
                st.steps, st.blended, st.cut, st.fallback, st.no_player, xf_n);
}

void f_8004d738_ingame(void)
{
#ifdef PSX_READTRACE
    sim_rt_end();
    if (rt_loop > 0 && loops == rt_loop) {
        memcpy(rt_post, psx_ram, sizeof rt_post);
        memset(psx_rt_map, 0, sizeof psx_rt_map);
        psx_rt_on = 1;
        rec_8004d738_ingame();
        psx_rt_on = 0;
        for (uint32_t w = 0; w < sizeof psx_rt_map; w++) {
            uint32_t b, a2;
            memcpy(&b, rt_pre + w * 4, 4); memcpy(&a2, rt_post + w * 4, 4);
            if ((psx_rt_map[w] & 4) && b != a2) fprintf(stderr, "rt %08x %08x %08x\n", 0x80000000u + w * 4, b, a2);
        }
        rt_loop = 0;
        return;
    }
#endif
    if (fps60_trace < 0) {
        fps60_trace = getenv("NFSC_TRACE_FPS60") != NULL;
        if (getenv("NFSC_FPS60")) nfs5_fps60 = atoi(getenv("NFSC_FPS60"));
    }
    {   /* tests: NFSC_FPS60_AT="loop:mode[,loop:mode...]" sets Frame Rate (0/1/2) at those race loops (a switch in the
         * middle of a race, as from the overlay); NFSC_TRACE_RACE=1 logs loop, field and race clock every 30 loops */
        static const char *at = (const char *)1;
        static int trace_race = -1;
        if (at == (const char *)1) { at = getenv("NFSC_FPS60_AT"); trace_race = getenv("NFSC_TRACE_RACE") != NULL; }
        for (const char *s = at; s && *s; ) {
            int l, m;
            if (sscanf(s, "%d:%d", &l, &m) == 2 && l == loops) {
                nfs5_fps60 = m;
                fprintf(stderr, "nfs5: loop %d field %llu: Frame Rate %d (test)\n", loops, (unsigned long long)hw_fields, m);
            }
            s = strchr(s, ','); if (s) s++;
        }
        if (trace_race && loops % 30 == 0)
            fprintf(stderr, "race: loop %d field %llu clock %d fps60 %d mode %d\n", loops, (unsigned long long)hw_fields,
                    RAMW(RACE_CLOCK), nfs5_fps60, race_mode);
    }
    /* the setting once per step (the overlay changes it from another thread); the mode in force from the runtime's
     * frame-rate plan (hw_field_plan: 120 only with a locked 120 Hz display, one mode down while the host is late) */
    const int row = *(volatile int *)&nfs5_fps60;
    const int32_t clock = RAMW(RACE_CLOCK);
    const int want = hw_field_plan(row, in_race() && clock > 0 ? clock : -1).mode;
    /* the previous picture must be the previous race loop's (no load, menu or other race in between: a history from
     * another race blended into a new one killed the 2026-12-08 blend at the next race's start) */
    static int last_want, prev_loop = -10;
    /* the race's game state: 0x800b496c (1 racing, 2 pause), its handler 0x800b4974 (0x8004bd70 racing, 0x80075fa4
     * the pause panel) and the flags 0x800bcfbc (0x800 racing, 0x1810 paused). The step that opens the pause sets them
     * and the race clock still advances in it; the picture then opens the panel. A second picture in that step ran the
     * panel twice and closed it at once (2026-12-09: Start did not pause at 60/120). A step that changes them draws only
     * its true picture, and starts the history again. */
    static uint32_t prev_gs[3];
    const uint32_t gs[3] = { (uint32_t)RAMW(GAME_STATE), (uint32_t)RAMW(GAME_HANDLER), (uint32_t)RAMW(GAME_FLAGS) };
    const int gs_same = !memcmp(gs, prev_gs, sizeof gs);
    memcpy(prev_gs, gs, sizeof gs);
    if (!gs_same && in_race() && fps60_trace)
        fprintf(stderr, "fps60: loop %d field %llu: game state %x/%08x/%x, step drawn once\n", loops,
                (unsigned long long)hw_fields, gs[0], gs[1], gs[2]);
    const int running = in_race() && clock > 0 && clock == prev_clock + 1 && loops == prev_loop + 1 && gs_same;
    if (!running || !want || !last_want) hist = 0;   /* 120 <-> 60 keeps the history */
    else if (hist < 2) hist++;
    last_want = want;
    prev_loop = loops;
    prev_clock = in_race() ? clock : -1;
    const int mode = want && hist >= 2 ? want : 0;
    static int fast_orig = -1;   /* tests: NFSC_FAST_ORIGINAL=1 runs Original with the 60/120 fps CPU/GPU speed-up */
    if (fast_orig < 0) fast_orig = getenv("NFSC_FAST_ORIGINAL") != NULL;
    race_speed(mode != 0 || (fast_orig && running));
    uint8_t *fpp = &psx_ram[FIELDS_PER_PIC & 0x1fffff];
    if (!mode) {
        race_mode = 0;
        /* the state the next step's extra pictures start from, and what this true picture writes */
        const int learn = want && in_race();
        if (learn) {
            if (!hist) { memset(drawn, 0, sizeof drawn); cam_rg_n = 0; }
            memcpy(prev_ram, psx_ram, RAMSZ);
        }
        picture();
        if (in_race()) hw_picture_tag(clock, HW_PIC_REAL);
        if (learn)
            for (uint32_t a = BL_LO; a < BL_HI; a += 4)
                if (memcmp(prev_ram + a, psx_ram + a, 4)) drawn[a >> 2] = 1;
        return;
    }
    race_mode = mode;
    /* the present's wait is lowered to one field only while the pictures run (see f_8005fa8c): the race step reads
     * the byte too (with it lowered for the whole step, 33 words of race state differed from Original: per-car
     * values, four blinking records 0x800e86b4.., 2026-12-09) */
    const int lower = *fpp == 2;
    if (lower) *fpp = 1;
    picture_60(mode, row);
    if (lower && *fpp == 1) *fpp = 2;
}

void nfs5_set_fps60(int on) { nfs5_fps60 = on; }

/* ---------------- fast loading (2026-12-08) ----------------
 * 0x80092ec8 reads one file's sectors: it starts a CD read (0x80092df0: CdControl, then CdRead through 0x80065b90),
 * waits with VSync(0) until it ends and starts it again after a disc error (0x80092e6c: the read's status). It is
 * called by the file loader 0x80092f8c (after 0x80092c94 found the file, "loading : <name>" in the log). While it
 * runs, CD data reads are nfs5_fast_load times as fast as the 2x drive (1 = real speed; the settings row); CD audio
 * and XA keep their speed. NFSC_FAST_LOAD=<factor> for tests; NFSC_TRACE_LOAD_CD=1 counts read starts per file. */
int nfs5_fast_load = 1;
static int read_starts, file_reads;

void f_80092df0(void) { read_starts++; rec_80092df0(); }

void f_80092ec8(void)
{
    static int env = -1, trace;
    if (env < 0) {
        env = getenv("NFSC_FAST_LOAD") != NULL;
        if (env) nfs5_fast_load = atoi(getenv("NFSC_FAST_LOAD"));
        trace = getenv("NFSC_TRACE_LOAD_CD") != NULL;
    }
    const int starts = read_starts;
    file_reads++;
    hw_set_cd_speed(nfs5_fast_load);
    rec_80092ec8();
    hw_set_cd_speed(1);
    if (trace) fprintf(stderr, "cdload: field %llu file read %d, %d read starts (%s)\n", (unsigned long long)hw_fields,
                       file_reads, read_starts - starts, read_starts - starts > 1 ? "retried" : "ok");
}
