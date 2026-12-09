/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The frame-rate policy (runtime/psx_hw.h hw_field_plan) without a game: fields are counted by hand and the host's
 * lateness is set by hand. Checks the modes, the pictures per field, the late fallback with its hold and way back, the
 * pause rule, the row script and that hw_present_mid refuses a second picture the plan did not give. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "psx_hw.h"
#include "psx_rec.h"

PsxCpu R;
uint8_t psx_ram[0x200000];
uint8_t psx_scratch[0x400];
void host_video_frame(const uint32_t *px, int w, int h, int pitch) { (void)px; (void)w; (void)h; (void)pitch; }
void host_audio_samples(const int16_t *stereo, int n) { (void)stereo; (void)n; }
uint16_t host_pad_buttons(int port) { (void)port; return 0; }
int host_pad_analog(int port, uint8_t a[4]) { (void)port; (void)a; return 0; }
#include "bios/psx_bios_hooks.h"
void bios_card_attach(int port, uint8_t *image, bios_card_flush_fn flush) { (void)port; (void)image; (void)flush; }

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL: "); } else printf("ok:   "); \
                              printf(__VA_ARGS__); printf("\n"); } while (0)

static int32_t step;
/* n fields with the row, late flag and running race; returns the last plan; counts pictures by kind */
static int pics[3], modes_seen[3];
static HwFieldPlan run(int n, int row, int late, int running)
{
    HwFieldPlan p = { 0, 0 };
    for (int i = 0; i < n; i++) {
        hw_fields++;
        hw_host_late = late;
        if (running) step++;
        p = hw_field_plan(row, step);
        HwFieldPlan again = hw_field_plan(row, step);   /* the same field: the same plan */
        if (again.mode != p.mode || again.pictures != p.pictures) { failures++; printf("FAIL: repeat call differs\n"); }
        pics[p.pictures]++;
        modes_seen[p.mode]++;
    }
    return p;
}
static void reset_counts(void) { memset(pics, 0, sizeof pics); memset(modes_seen, 0, sizeof modes_seen); }

int main(void)
{
    setenv("NFSC_MID_FORCE", "1", 1);   /* a locked 120 Hz display */
    HwFieldPlan p = run(10, 2, 0, 1);
    CHECK(p.mode == HW_FR_120 && p.pictures == 2, "120 fps, on time: mode %d, %d pictures", p.mode, p.pictures);
    CHECK(hw_present_mid() == 1, "hw_present_mid presents when the plan gives 2 pictures");

    /* late now and then (1 field in 10): pictures drop for those fields only, the mode stays */
    reset_counts();
    for (int i = 0; i < 30; i++) { run(9, 2, 0, 1); run(1, 2, 1, 1); }
    CHECK(modes_seen[2] == 300 && pics[1] == 30 && pics[2] == 270,
          "1 late field in 10: 120 kept (%d fields), %d fields with 1 picture", modes_seen[2], pics[1]);

    /* late every field: 120 -> 60 after 8 late fields, held; then 60 -> Original */
    reset_counts();
    p = run(8, 2, 1, 1);
    CHECK(p.mode == HW_FR_60, "late 8 fields in a row: 120 -> 60 (mode %d)", p.mode);
    CHECK(hw_present_mid() == 0, "hw_present_mid refuses when the plan gives fewer than 2 pictures");
    p = run(1, 2, 1, 1);
    CHECK(p.mode == HW_FR_60 && p.pictures == 0, "60 fps and late: no picture this field (%d)", p.pictures);
    p = run(8, 2, 1, 1);
    CHECK(p.mode == HW_FR_ORIGINAL && p.pictures == 1, "still late: 60 -> Original (mode %d, %d picture)", p.mode,
          p.pictures);

    /* on time again: Original holds 2 s (120 fields), then 60, then 120 */
    reset_counts();
    p = run(100, 2, 0, 1);
    CHECK(p.mode == HW_FR_ORIGINAL, "held at Original for 100 fields after the drop (mode %d)", p.mode);
    p = run(40, 2, 0, 1);
    CHECK(p.mode == HW_FR_60, "after the hold and 60 fields on time: back to 60 (mode %d)", p.mode);
    p = run(70, 2, 0, 1);
    CHECK(p.mode == HW_FR_120, "60 fields more on time: back to 120 (mode %d)", p.mode);

    /* late again soon after coming back: the hold doubles (240 fields) */
    p = run(8, 2, 1, 1);
    CHECK(p.mode == HW_FR_60, "late again: 120 -> 60 (mode %d)", p.mode);
    p = run(200, 2, 0, 1);
    CHECK(p.mode == HW_FR_60, "held twice as long (200 fields later still 60: mode %d)", p.mode);
    p = run(50, 2, 0, 1);
    CHECK(p.mode == HW_FR_120, "after 250 fields: 120 again (mode %d)", p.mode);

    /* pause: the step stands still -> one picture per field, the mode stays (constant lag) */
    run(3, 2, 0, 0);
    p = run(2, 2, 0, 0);
    CHECK(p.mode == HW_FR_120 && p.pictures == 1, "paused (step still for 5 fields): mode %d, %d picture", p.mode,
          p.pictures);
    CHECK(hw_present_mid() == 0, "no mid-field picture in pause");
    p = run(1, 2, 0, 1);
    CHECK(p.pictures == 2, "running again: 2 pictures");
    p = hw_field_plan(2, -1);
    hw_fields++;
    p = hw_field_plan(2, -1);
    CHECK(p.pictures == 1, "outside a race (step -1): 1 picture");

    /* lateness while paused does not count */
    p = run(30, 2, 1, 0);
    p = run(1, 2, 0, 1);
    CHECK(p.mode == HW_FR_120, "30 late fields in pause: still 120 (mode %d)", p.mode);

    /* the row: Original, 60; a row change starts clean */
    p = run(5, 0, 1, 1);
    CHECK(p.mode == HW_FR_ORIGINAL && p.pictures == 1, "row Original: mode %d, %d picture even when late", p.mode,
          p.pictures);
    p = run(5, 1, 0, 1);
    CHECK(p.mode == HW_FR_60 && p.pictures == 1, "row 60: mode %d, %d picture", p.mode, p.pictures);
    printf("%s\n", failures ? "fps_plan_test: FAIL" : "fps_plan_test: PASS");
    return failures ? 1 : 0;
}
