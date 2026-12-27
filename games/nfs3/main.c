/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Need for Speed III: Hot Pursuit (PlayStation, SLUS-00620): the game's entry point and its settings rows. */
#include "host/host.h"
#include "psx_hw.h"
#include "overlay_options.h"

static const char *const k_onoff[] = { "Off", "On" };
static const char *const k_onoff_v[] = { "0", "1" };

extern void nfs3_set_widescreen(int on);   /* hooks.c */
static const char *const k_wide[] = { "Off (4:3)", "16:9", "16:10" };
static const char *const k_wide_v[] = { "0", "1", "2" };
static void apply_widescreen(int c, int at_start) { (void)at_start; nfs3_set_widescreen(c); }

extern void nfs3_set_fps60(int on);   /* hooks.c */
static const char *const k_fps[] = { "Original", "60 fps", "120 fps" };
static const char *const k_fps_v[] = { "0", "1", "2" };
static void apply_fps(int c, int at_start) { (void)at_start; nfs3_set_fps60(c); }

/* Start skips each intro movie (measured 2026-12-08: the title at field 1020 instead of 6920, the Game Setup menu at
 * 1450 instead of 7350, the same menu and selection; Cross skips fewer). */
static void apply_skip_intro(int c, int at_start) { (void)at_start; hw_set_intro_skip(c ? 0x0008 : 0); }

/* Fast Loading: the drive reads data faster while the game reads a file (hooks.c f_800da1f4). Race load measured
 * 2026-12-08: 705 fields real, 568 at 2x, 508 at 4x, 478 at 8x; the same 854 reads with the same bytes, no disc
 * errors at any factor up to 16x. */
extern int nfs3_fast_load;   /* hooks.c */
static const char *const k_load[] = { "Off", "2x", "4x", "8x" };
static const char *const k_load_v[] = { "1", "2", "4", "8" };
static void apply_fast_load(int c, int at_start) { (void)at_start; nfs3_fast_load = c == 0 ? 1 : 1 << c; }

static const OverlayRow k_rows[] = {
    { .section = OV_GRAPHICS, .group = "This game", .label = "Widescreen",
      .what = "Races fill a 16:9 or 16:10 screen with a wider view. Menus stay 4:3.",
      .see = "Races, at once. The HUD keeps its shape and place.",
      .risk = "None.",
      .choices = k_wide, .n = 3, .def = 0, .key = "NFSC_WIDESCREEN", .values = k_wide_v, .apply = apply_widescreen },
    { .section = OV_GRAPHICS, .group = "This game", .label = "Frame Rate",
      .what = "Original shows the game's own pictures, about 55 pictures a second, unevenly. 60 and 120 place cars and camera between the game's steps; the race itself runs as before.",
      .see = "Motion in races, at once. 120 needs a 120 Hz screen with VSync on; elsewhere it is 60.",
      .risk = "Experimental: motion can be uneven, and a Mac that falls behind steps down for a while.",
      .choices = k_fps, .n = 3, .def = 0, .key = "NFSC_FRAME_RATE", .values = k_fps_v, .apply = apply_fps },
    { .section = OV_TWEAKS, .group = "Loading", .label = "Fast Loading",
      .what = "Reads files from the disc faster. Music keeps its speed.",
      .see = "A race loads in about 8.5 s at 4x instead of 12 s.",
      .risk = "None known.",
      .choices = k_load, .n = 4, .def = 0, .key = "NFSC_FAST_LOADING", .values = k_load_v, .apply = apply_fast_load },
    { .section = OV_TWEAKS, .group = "Loading", .label = "Skip Logo Movies",
      .what = "Skips the movies before the title screen, about 100 s.",
      .see = "At the next start.",
      .risk = "None. Movies later in the game play as usual.",
      .choices = k_onoff, .n = 2, .def = 0, .restart = 1, .key = "NFSC_SKIP_INTRO", .values = k_onoff_v, .apply = apply_skip_intro },
};

int main(int argc, char **argv) {
    for (unsigned i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) host_add_row(&k_rows[i]);
    return host_main(argc, argv, "Need for Speed III (PS1)");
}
