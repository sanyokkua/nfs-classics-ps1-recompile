/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Need for Speed II (PlayStation, SLUS-00276): the game's entry point and its settings rows. */
#include "host/host.h"
#include "psx_hw.h"
#include "overlay_options.h"

static const char *const k_onoff[] = { "Off", "On" };
static const char *const k_onoff_v[] = { "0", "1" };

extern void nfs2_set_widescreen(int on);   /* hooks.c */
static const char *const k_wide[] = { "Off (4:3)", "16:9", "16:10" };
static const char *const k_wide_v[] = { "0", "1", "2" };
static void apply_widescreen(int c, int at_start) { (void)at_start; nfs2_set_widescreen(c); }

extern void nfs2_set_fps60(int on);   /* hooks.c */
static const char *const k_fps[] = { "Original", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const k_fps_v[] = { "0", "1", "2" };
static void apply_fps(int c, int at_start) { (void)at_start; nfs2_set_fps60(c); }

static void apply_skip_intro(int c, int at_start) { (void)at_start; hw_set_intro_skip(c ? 0x0008 : 0); }   /* Start */

extern int nfs2_fast_load;   /* hooks.c */
static void apply_fast_load(int c, int at_start) { (void)at_start; nfs2_fast_load = c ? 2 : 1; }

static const OverlayOption k_rows[] = {
    { "Display", "Widescreen", "Races fill a 16:9 or 16:10 screen with a wider view (menus stay 4:3). The HUD keeps its 4:3 shape; the dashboard reaches the screen's edges.",
      "Races: at once.", k_wide, 3, 0, 0, "widescreen", k_wide_v, apply_widescreen, 0, 0, 0, 0 },
    { "Display", "Frame Rate", "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Original draws as many pictures as the PlayStation manages (about 35 per second in a race). 60 fps draws one picture for every screen refresh, with the cars and camera placed between the game's steps (64 per second), so motion is even; 120 fps draws two (on a 120 Hz display; elsewhere as 60 fps). The picture shows the race about two steps (30 ms) later. 120 fps needs headroom: at 8x, JINC2 or xBR and MSAA the Mac may fall behind, and then it draws 60 or fewer by itself until it keeps up. The race itself runs exactly as before.",
      "Races: at once.", k_fps, 3, 0, 0, "frame_rate", k_fps_v, apply_fps, 0, 0, 0, 0 },
    { "Game", "Skip Intro Movies", "Skips the movie before the title screen (over two minutes). Movies later in the game play as usual.",
      "At the next start.", k_onoff, 2, 0, 0, "skip_intro", k_onoff_v, apply_skip_intro, 0, 0, 0, 0 },
    { "Game", "Fast Loading", "Reads the game's files from the disc twice as fast (a race loads in about 7.5 s instead of 9 s).",
      "Loading screens: at the next load.", k_onoff, 2, 0, 0, "fast_loading", k_onoff_v, apply_fast_load, 0, 0, 0, 0 },
};

int main(int argc, char **argv) {
    for (unsigned i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) host_add_option(&k_rows[i]);
    return host_main(argc, argv, "Need for Speed II (PS1)");
}
