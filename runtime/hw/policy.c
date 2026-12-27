/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What this port adds around the console's hardware, whichever parts it is made of: the frame-rate policy, the hand-over of
 * pictures and its trace, the intro skip and the marks on the packets of 2D pictures. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "policy.h"
#include "psx_rec.h"

uint64_t hw_display_flips;
uint64_t hw_fields;
int64_t hw_field_end_cycles;
HwGpuShadow hw_shadow;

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
static uint16_t intro_buttons(void)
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

uint16_t hw_test_buttons;
uint16_t hw_held_buttons(void) { return intro_buttons() | hw_test_buttons; }

void hw_movie_command(void)
{
    static int trace = -1;   /* tests: NFSC_TRACE_MDEC=1 logs where each run of movie fields starts */
    if (trace < 0) trace = getenv("NFSC_TRACE_MDEC") != NULL;
    if (trace && hw_fields + 1 > mdec_field + 60)
        fprintf(stderr, "[psx_hw] movie at field %llu\n", (unsigned long long)hw_fields);
    mdec_field = hw_fields + 1;
}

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
int hw_running_late(void) { return hw_host_late || (hw_shadow.busy && hw_shadow.busy()) || forced_late(); }

__attribute__((weak)) int host_mid_wanted(void) { return 0; }
__attribute__((weak)) void host_video_mid(void) {}
__attribute__((weak)) uint64_t host_now_ns(void) { return clock_gettime_nsec_np(CLOCK_UPTIME_RAW); }
uint64_t hw_mid_pictures;
/* The hardware renderer only: the software renderer's picture is scanned out line by line during the field. */
int hw_mid_wanted(void)
{
    static int force = -1;   /* tests: NFSC_MID_FORCE=1 (headless counts, a 60 Hz display) */
    if (force < 0) force = getenv("NFSC_MID_FORCE") != NULL;
    return force || (hw_shadow.field_end && host_mid_wanted());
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
    if (hw_shadow.field_end) hw_shadow.field_end();   /* the display as it is now: drawn, copied out, published */
    hw_handover(1);
    if (hw_shadow.field_end) host_video_mid();
    hw_mid_pictures++;
    return 1;
}

/* ---- widescreen 2D placement (2026-12-08) ----
 * A game marks the GPU packets of its HUD (and other 2D) when a linked-list transfer starts; the hardware renderer
 * draws a marked packet's X narrowed around the screen centre (hw_wide_x), so the 2D keeps its 4:3 shape and place on
 * a widened picture. Marks are per RAM word (each word of the packet), with the mode in force. */
static uint8_t hud_mark[0x200000 / 4];
static void (*list_hook)(uint32_t madr);
void hw_list_start(uint32_t madr)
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
void hw_set_gpu_list_hook(void (*fn)(uint32_t madr)) { list_hook = fn; }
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

/* ---- precise vertices ---- */
int hw_precise_wanted(void)
{
    return hw_shadow.precise_vertex && (!hw_shadow.precise_wanted || hw_shadow.precise_wanted());
}
void hw_precise_vertex(uint32_t word, float x, float y, float w)
{
    if (hw_shadow.precise_vertex) hw_shadow.precise_vertex(word, x, y, w);
}
static float enlarged = 1;
void hw_precise_projected(uint32_t word, float x, float y, float w) { hw_precise_vertex(word, x, y, w / enlarged); }
void hw_precise_enlarged(float scale, void (*fn)(void))
{
    const float before = enlarged;
    enlarged = scale;
    fn();
    enlarged = before;
}
