/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Between policy.c and the file that connects the console's parts (hw.c or console.c). */
#pragma once
#include "psx_hw.h"

extern HwGpuShadow hw_shadow;           /* hw_set_gpu_shadow */
uint16_t hw_held_buttons(void);         /* pad buttons that the intro skip or a test holds now */
void hw_movie_command(void);            /* the game wrote a command to the movie decoder */
void hw_list_start(uint32_t madr);      /* a GPU list starts at this address in RAM */
