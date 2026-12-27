/* SPDX-License-Identifier: MIT */
/* The hardware renderer beside the emulated graphics chip: it gets the same words and draws the picture that is shown. The
 * chip keeps the console's timing and the exact picture memory. */
#pragma once
#include <cstdint>

bool gpu_open();                        /* main thread, after ps1::screen_open: false when it cannot run (logged) */
void gpu_start();                       /* game thread, after hw_init */
void gpu_close();                       /* main thread, when the game's thread has left */
void gpu_settings_changed();            /* any thread */
void gpu_software_settings();           /* game thread, between two fields: the software renderer's changes */
uint64_t gpu_published();               /* the number of the newest picture; 0: none, or the software renderer */
void *gpu_picture(uint64_t number);     /* id<MTLTexture>: that one, or the newest */
