/* SPDX-License-Identifier: MIT */
/* The rows of the settings menu that every game has, and what they are set to. */
#pragma once
#include <atomic>
#include <string>

#include "ps1/gpu/draw_list.h"
#include "ps1/host/picture.h"
#include "overlay_options.h"

enum PadKind { PAD_DIGITAL, PAD_NEGCON, PAD_DUALSHOCK };
/* The player's controller: where a PlayStation button can come from. */
enum { SRC_A, SRC_B, SRC_X, SRC_Y, SRC_LB, SRC_RB, SRC_LT, SRC_RT, SRC_START, SRC_BACK, SRC_L3, SRC_R3, SRC_NONE, SRC_COUNT };

struct HostSettings
{
    std::atomic<int> fullscreen{0}, aspect{0}, vsync{1}, fps_counter{0}, fps_corner{0}, fps_size{1}, filter{1}, crt{0}, fxaa{0};
    std::atomic<int> sharpen{0}, bloom{0}, colour{0}, vignette{0}, chroma{0}, grain{0}, deband{0}, flare{0};
    std::atomic<int> brightness{3}, contrast{3}, saturation{3}, gamma{3}, warmth{3};     /* 3: as it is */
    std::atomic<int> software{0};                                               /* read at start */
    std::atomic<int> scale{4}, texture_filter{0}, samples{1}, precise{1}, dither{1};
    std::atomic<int> volume{100}, pad{PAD_DIGITAL}, dead_zone{10};              /* percent, PadKind, percent */
    std::atomic<int> mute{0}, mute_background{0};
    std::atomic<int> button[10];                                                /* PAD_TARGETS: its SRC_* */
};
extern HostSettings host_settings;
ps1::Look host_look();

struct PadTarget { const char *label; unsigned bit; };                          /* bit as in psx_hw.h host_pad_buttons */
extern const PadTarget PAD_TARGETS[10];

void rows_set_title(const std::string &title);
void rows_offer_dualshock();
void rows_add(const OverlayRow &row);                                           /* a game's own; before the menu loads */
void rows_choose(const char *key, const char *value);                           /* as if chosen in the menu */
const OverlayRow *rows_find(const char *key, const char *value, int *choice);

/* The settings file of version 0.1.0 had other names for the same rows ("aspect" is NFSC_ASPECT now): translated once,
 * the old file stays beside it as settings-0.1.ini. True when it was done. */
bool settings_translate_old(const std::string &player_folder);
