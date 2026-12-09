/* SPDX-License-Identifier: GPL-3.0-or-later */
/* CPU-side runtime API for the host (boot) and the BIOS. */
#pragma once
#include "psx_rec.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct PsxExeInfo {
    uint32_t pc0, gp0, t_addr, t_size, b_addr, b_size, s_addr, s_size;
} PsxExeInfo;

/* Load a PS-X EXE into RAM (text and zeroed bss). 0 on success. */
int psx_load_exe(const char *path, PsxExeInfo *info);
/* Start the executable as the kernel does; returns only if the game's main returns. */
void psx_run_exe(const PsxExeInfo *info, uint32_t default_sp);

uint32_t psx_cop0_sr(void);
void psx_cop0_set_sr(uint32_t v);

#ifdef __cplusplus
}
#endif
