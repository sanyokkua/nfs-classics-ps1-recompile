/* SPDX-License-Identifier: MIT */
/* Tests: NFSC_GPU_RECORD=<file>:<from field>:<to field> writes what the graphics chip is told in those fields (engine/ps1/tools/
 * replay draws it again). The file holds pictures of the game: it never leaves this Mac. */
#pragma once
#include "psx_hw.h"
#ifdef __cplusplus
extern "C" {
#endif
const HwGpuShadow *gpu_record(const HwGpuShadow *inner);        /* inner (or NULL) itself when nothing is to be written */
#ifdef __cplusplus
}
#endif
