/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Road & Track Presents: The Need for Speed (PlayStation, SLUS-00204): the game's entry point and its settings rows. */
#include "host/host.h"
#include "psx_hw.h"
#include "overlay_options.h"
#include <stdlib.h>

static const char *const k_onoff[] = { "Off", "On" };
static const char *const k_onoff_v[] = { "0", "1" };

extern int nfs1_fast_load;   /* hooks.c */
static void apply_fast_load(int c, int at_start) { (void)at_start; nfs1_fast_load = c ? 2 : 1; }

extern void nfs1_set_widescreen(int on);   /* hooks.c */
static const char *const k_wide[] = { "Off (4:3)", "16:9", "16:10" };
static const char *const k_wide_v[] = { "0", "1", "2" };
static void apply_widescreen(int c, int at_start) { (void)at_start; nfs1_set_widescreen(c); }

extern int nfs1_fps60;   /* hooks.c */
static const char *const k_fps[] = { "Original (33 fps)", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const k_fps_v[] = { "0", "1", "2" };
static void apply_fps(int c, int at_start) { (void)at_start; nfs1_fps60 = c; }

/* Start skips each intro movie (measured 2026-12-08: title at field 1140 instead of 5640; the Game Mode menu after it is
 * the same picture). */
static void apply_skip_intro(int c, int at_start) { (void)at_start; hw_set_intro_skip(c ? 0x0008 : 0); }

static const OverlayOption k_rows[] = {
    { "Display", "Widescreen", "Races fill a 16:9 or 16:10 screen with a wider view (menus stay 4:3). The HUD and the rear-view mirror keep their 4:3 shape and place; the cockpit dashboard is widened at its outer edges (the Diablo's round air vents keep their shape).",
      "Races: at once.", k_wide, 3, 0, 0, "widescreen", k_wide_v, apply_widescreen, 0, 0, 0, 0 },
    { "Display", "Frame Rate", "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Original draws each step of the game (33 per second). 60 fps draws a picture every field, between the game's steps; 120 fps two (on a 120 Hz display with VSync on; elsewhere it is 60 fps). When the Mac falls behind it steps down (120 to 60 to Original) for a while. The race itself runs exactly as before. Measured on 2026-12-09 on a 120 Hz display: 60 fps held 60 pictures a second and 120 fps about 118.",
      "Races: at once.", k_fps, 3, 0, 0, "frame_rate", k_fps_v, apply_fps, 0, 0, 0, 0 },
    { "Game", "Fast Loading", "Reads files from the disc twice as fast (a race loads in about 10 s instead of 14 s).",
      "Loading screens: at the next load.", k_onoff, 2, 1, 0, "fast_loading", k_onoff_v, apply_fast_load, 0, 0, 0, 0 },
    { "Game", "Skip Intro Movies", "Skips the movies before the title screen (about 75 s). Movies later in the game play as usual.",
      "At the next start.", k_onoff, 2, 0, 0, "skip_intro", k_onoff_v, apply_skip_intro, 0, 0, 0, 0 },
};

int main(int argc, char **argv) {
    for (unsigned i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) host_add_option(&k_rows[i]);
    host_set_negcon_gas(2);   /* NFS1 accelerates with the NeGcon's II (tested 2026-12-06; NFS II and III use I) */
    return host_main(argc, argv, "Need for Speed (PS1)");
}
