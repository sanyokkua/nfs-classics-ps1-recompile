/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Need for Speed: Porsche Unleashed (PlayStation, SLUS-01104): the game's entry point and its settings rows. */
#include "host/host.h"
#include "psx_hw.h"
#include "overlay_options.h"

extern void nfs5_set_widescreen(int on);   /* hooks.c */
static const char *const k_wide[] = { "Off (4:3)", "16:9", "16:10" };
static const char *const k_wide_v[] = { "0", "1", "2" };
static void apply_widescreen(int c, int at_start) { (void)at_start; nfs5_set_widescreen(c); }

extern void nfs5_set_fps60(int on);   /* hooks.c */
static const char *const k_fps[] = { "Original", "60 fps (experimental)", "120 fps (experimental)" };
static const char *const k_fps_v[] = { "0", "1", "2" };
static void apply_fps(int c, int at_start) { (void)at_start; nfs5_set_fps60(c); }

extern int nfs5_fast_load;   /* hooks.c */
static const char *const k_load[] = { "Off", "2x", "4x", "8x" };
static const char *const k_load_v[] = { "0", "2", "4", "8" };
static void apply_fast_load(int c, int at_start) { (void)at_start; nfs5_fast_load = c ? 1 << c : 1; }

static const char *const k_onoff[] = { "Off", "On" };
static const char *const k_onoff_v[] = { "0", "1" };
/* Start skips the EA logo and the INTRO movie (measured 2026-12-08: title at field 1860, the INTRO movie runs over 90 s
 * without it; the main menu that follows idles into the same demo as after hand presses). */
static void apply_skip_intro(int c, int at_start) { (void)at_start; hw_set_intro_skip(c ? 0x0008 : 0); }

static const OverlayOption k_rows[] = {
    { "Display", "Widescreen", "Races fill a 16:9 or 16:10 screen with a wider view (menus stay 4:3). The HUD keeps its 4:3 shape.",
      "Races: at once.", k_wide, 3, 0, 0, "widescreen", k_wide_v, apply_widescreen, 0, 0, 0, 0 },
    { "Display", "Frame Rate", "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Original shows each of the game's race steps (30 per second) for two screen refreshes. 60 fps adds a picture between each two steps, with the cars, wheels and camera placed halfway, so motion is twice as smooth; the picture is one step (1/30 s) behind. 120 fps adds three (on a 120 Hz display with VSync on; elsewhere it is 60 fps; not yet tried on a 120 Hz screen). The race runs exactly as at Original: the cars, the camera, lap times and positions are the same, compared step by step over a whole 3-lap race of the opponents. Menus, the pause menu and the countdown stay at Original.",
      "Races: from the next race step.", k_fps, 3, 0, 0, "frame_rate", k_fps_v, apply_fps, 0, 0, 0, 0 },
    { "Game", "Fast Loading", "Reads files from the disc 2, 4 or 8 times as fast as the console's drive (a race loads in about 9.7 s instead of 13.7 s at 4x). The CD music plays as before.",
      "Loading screens: at the next load.", k_load, 4, 0, 0, "fast_loading", k_load_v, apply_fast_load, 0, 0, 0, 0 },
    { "Game", "Skip Intro Movies", "Skips the movies before the title screen (over 90 s). Movies later in the game play as usual.",
      "At the next start.", k_onoff, 2, 0, 0, "skip_intro", k_onoff_v, apply_skip_intro, 0, 0, 0, 0 },
};

int main(int argc, char **argv) {
    for (unsigned i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) host_add_option(&k_rows[i]);
    return host_main(argc, argv, "Need for Speed Porsche Unleashed (PS1)");
}
