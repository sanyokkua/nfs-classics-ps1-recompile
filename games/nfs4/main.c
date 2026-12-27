/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Need for Speed: High Stakes (PlayStation, SLUS-00826): the game's entry point and its settings rows. */
#include "host/host.h"
#include "psx_hw.h"
#include "overlay_options.h"

static const char *const k_onoff_v[] = { "0", "1" };

extern void nfs4_set_widescreen(int on);   /* hooks.c */
static const char *const k_wide[] = { "Off (4:3)", "16:9", "16:10" };
static const char *const k_wide_v[] = { "0", "1", "2" };
static void apply_widescreen(int c, int at_start) { (void)at_start; nfs4_set_widescreen(c); }

extern void nfs4_set_fps60(int mode);   /* hooks.c */
static const char *const k_fps[] = { "Original", "60 fps", "120 fps" };
static const char *const k_fps_v[] = { "0", "1", "2" };
static void apply_fps(int c, int at_start) { (void)at_start; nfs4_set_fps60(c); }

/* Start skips each intro movie (measured 2026-12-08: the title at field 1340 instead of 7300; the Game Setup menu
 * after it is the same). */
static const char *const k_onoff[] = { "Off", "On" };
static void apply_skip_intro(int c, int at_start) { (void)at_start; hw_set_intro_skip(c ? 0x0008 : 0); }

extern int nfs4_fast_load;   /* hooks.c */
static const char *const k_fast[] = { "Off", "2x", "4x" };
static const char *const k_fast_v[] = { "1", "2", "4" };
static void apply_fast_load(int c, int at_start) { (void)at_start; nfs4_fast_load = c == 2 ? 4 : c == 1 ? 2 : 1; }

static const OverlayRow k_rows[] = {
    { .section = OV_GRAPHICS, .group = "This game", .label = "Widescreen",
      .what = "Races fill a 16:9 or 16:10 screen with a wider view. Menus stay 4:3.",
      .see = "Races, at once. The HUD keeps its shape and place.",
      .risk = "None.",
      .choices = k_wide, .n = 3, .def = 0, .key = "NFSC_WIDESCREEN", .values = k_wide_v, .apply = apply_widescreen },
    { .section = OV_GRAPHICS, .group = "This game", .label = "Frame Rate",
      .what = "Original shows the game's own pictures, up to 64 pictures a second, unevenly. 60 and 120 place cars and camera between the game's steps; the race itself runs as before.",
      .see = "Motion in races, at once. 120 needs a 120 Hz screen with VSync on; elsewhere it is 60.",
      .risk = "Experimental: motion can be uneven, and a Mac that falls behind steps down for a while.",
      .choices = k_fps, .n = 3, .def = 0, .key = "NFSC_FRAME_RATE", .values = k_fps_v, .apply = apply_fps },
    { .section = OV_TWEAKS, .group = "Loading", .label = "Fast Loading",
      .what = "Reads the disc faster while a race loads. Music keeps its speed.",
      .see = "A race loads 3.5 s sooner at 2x, 5 s at 4x.",
      .risk = "None known.",
      .choices = k_fast, .n = 3, .def = 0, .key = "NFSC_FAST_LOADING", .values = k_fast_v, .apply = apply_fast_load },
    { .section = OV_TWEAKS, .group = "Loading", .label = "Skip Logo Movies",
      .what = "Skips the movies before the title screen, about 100 s.",
      .see = "At the next start.",
      .risk = "None. Movies later in the game play as usual.",
      .choices = k_onoff, .n = 2, .def = 0, .restart = 1, .key = "NFSC_SKIP_INTRO", .values = k_onoff_v, .apply = apply_skip_intro },
};

int main(int argc, char **argv) {
    for (unsigned i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) host_add_row(&k_rows[i]);
    host_offer_analog_pad();   /* steers by degrees with the left stick (PORTING-nfs4 section 9) */
    return host_main(argc, argv, "Need for Speed High Stakes (PS1)");
}
