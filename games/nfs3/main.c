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
static const char *const k_fps[] = { "Original", "60 fps (experimental)", "120 fps (experimental)" };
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

static const OverlayOption k_rows[] = {
    { "Display", "Widescreen", "Races fill a 16:9 or 16:10 screen with a wider view (menus stay 4:3). The HUD keeps its 4:3 shape and place.",
      "Races: at once.", k_wide, 3, 0, 0, "widescreen", k_wide_v, apply_widescreen, 0, 0, 0, 0 },
    { "Display", "Frame Rate", "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Original draws as many pictures as the PlayStation manages (about 55 per second in a race, unevenly). 60 fps draws one picture for every field, with the cars and camera placed between the game's steps (64 per second) by time, so motion is even; the picture is about 50 ms behind the game. When your Mac cannot keep up (heavy picture settings), that field shows the picture before it again, and after repeated delays the race runs at Original for at least 2 s. 120 fps (experimental) adds a second picture per field on a 120 Hz display with VSync on and needs about twice the drawing time; elsewhere it is 60 fps. The race itself runs exactly as before.",
      "Races: at once.", k_fps, 3, 0, 0, "frame_rate", k_fps_v, apply_fps, 0, 0, 0, 0 },
    { "Game", "Fast Loading", "Reads files from the disc faster than the PlayStation's drive (a race loads in about 8.5 s at 4x instead of 12 s). Music keeps its speed.",
      "Loading screens: at the next load.", k_load, 4, 0, 0, "fast_loading", k_load_v, apply_fast_load, 0, 0, 0, 0 },
    { "Game", "Skip Intro Movies", "Skips the movies before the title screen (about 100 s). Movies later in the game play as usual.",
      "At the next start.", k_onoff, 2, 0, 0, "skip_intro", k_onoff_v, apply_skip_intro, 0, 0, 0, 0 },
};

int main(int argc, char **argv) {
    for (unsigned i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) host_add_option(&k_rows[i]);
    return host_main(argc, argv, "Need for Speed III (PS1)");
}
