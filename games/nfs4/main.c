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
static const char *const k_fps[] = { "Original", "60 fps (experimental)", "120 fps (experimental)" };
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

static const OverlayOption k_rows[] = {
    { "Display", "Widescreen", "Races fill a 16:9 or 16:10 screen with a wider view (menus stay 4:3). The HUD keeps its 4:3 shape and place.",
      "Races: at once.", k_wide, 3, 0, 0, "widescreen", k_wide_v, apply_widescreen, 0, 0, 0, 0 },
    { "Display", "Frame Rate", "60 and 120 fps are experimental: pacing can be uneven, Original is the tested mode. Original shows the game's own pictures: up to 64 a second, fewer in busy scenes, so on a 60 Hz screen some are never shown and motion jumps. 60 fps draws one picture for every screen refresh, with the cars and camera placed between the game's steps by time, so motion is even; the picture is about 40 ms behind the game. At camera cuts (police stops, view changes) and when your Mac falls behind it shows the game's own picture. 120 fps (experimental, not yet tried on a 120 Hz screen by a player) draws two per refresh on a 120 Hz display with VSync on; elsewhere it is 60 fps. The race itself runs exactly as before.",
      "Races: at once.", k_fps, 3, 0, 0, "frame_rate", k_fps_v, apply_fps, 0, 0, 0, 0 },
    { "Game", "Skip Intro Movies", "Skips the movies before the title screen (about 100 s). Movies later in the game play as usual.",
      "At the next start.", k_onoff, 2, 0, 0, "skip_intro", k_onoff_v, apply_skip_intro, 0, 0, 0, 0 },
    { "Game", "Fast Loading", "Reads the disc 2 or 4 times as fast while a race loads (about 26 s to the start at the real speed, 3.5 s less at 2x, 5 s less at 4x). Music keeps its speed.",
      "Loading screens: at the next race.", k_fast, 3, 0, 0, "fast_loading", k_fast_v, apply_fast_load, 0, 0, 0, 0 },
};

int main(int argc, char **argv) {
    for (unsigned i = 0; i < sizeof k_rows / sizeof k_rows[0]; i++) host_add_option(&k_rows[i]);
    host_offer_analog_pad();   /* steers by degrees with the left stick (PORTING-nfs4 section 9) */
    return host_main(argc, argv, "Need for Speed High Stakes (PS1)");
}
