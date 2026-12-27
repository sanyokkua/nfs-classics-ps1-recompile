/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The windowed macOS host: an SDL3 window on the main thread (events, pad and keyboard, the settings menu,
 * the picture through Metal), an SDL3 audio stream, and the game on its own thread.
 *
 *   int main(int argc, char **argv) { return host_main(argc, argv, "Need for Speed (PS1)"); }
 *
 * host_main creates ~/Library/Application Support/<title>/{game,player,saves,logs,cache}, makes player/ the working
 * directory (settings.ini lives there), logs to logs/game.log when stderr is not a terminal, then runs the startup
 * sequence on the game thread: hw_init, psx_load_exe, bios_init, psx_run_exe. The host_* callbacks of psx_hw.h
 * (video, audio, pad) are in this library.
 *
 * Arguments:  [exe [disc.cue]] [--exe F] [--disc F] [--card F] [--upscale N]
 * Defaults:   exe = game/game.exe, disc = game/disc.cue in the player folder (NFSC_EXE / NFSC_DISC override).
 * Environment (all override settings.ini for that run; NFSC_ prefix):
 *   the settings rows' keys (settings.cpp), OVERLAY_SCRIPT, OVERLAY_SHOT, EXIT_AFTER=<seconds> (test hook),
 *   LOG_STDERR=1 (never redirect the log).
 */
#pragma once
#include "overlay_options.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Runs until the window closes, Quit Game is chosen, or the game returns. Returns the process exit code. */
int host_main(int argc, char **argv, const char *game_title);

/* Add a row of the game's own to the settings menu, above the ones every game has (overlay_options.h). Call before
 * host_main; the struct is copied, what it points to must stay valid. apply runs on the main thread, and once at start. */
int host_add_row(const OverlayRow *row);

/* A folder of the player's tree: "game", "player", "saves", "logs", "cache" ("root" for the game's own folder).
 * Valid inside host_main (and from the game thread); NULL for another name. No trailing slash. */
const char *host_dir(const char *which);

/* 1 while the fast-forward key (Tab) is held: the game runs unpaced, its audio is dropped. */
int host_fast_forward(void);

/* Before host_main: which NeGcon button the game accelerates with (1: I, 2: II). The right trigger is put on it, the
 * left trigger on the other one. */
void host_set_negcon_gas(int button);

/* Before host_main: offer the Analog Pad (DualShock, both sticks read by the game) on the Controls page, for a game
 * proven to steer with it. */
void host_offer_analog_pad(void);

/* Ask the host to leave (like Quit Game). Any thread. */
void host_request_quit(void);

/* Counters, any thread. */
typedef struct HostStats {
    unsigned long long game_frames;     /* host_video_frame calls */
    unsigned long long audio_underruns; /* the queue ran dry: silence was inserted */
    unsigned long long audio_drops;     /* packets dropped because the queue was too long */
    double fps;                         /* game frames per second, over the last half second */
} HostStats;
void host_get_stats(HostStats *out);

#ifdef __cplusplus
}
#endif
