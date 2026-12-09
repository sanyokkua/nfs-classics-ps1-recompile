// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/cpu_core.h: the GPU asks only for the CPU's pending ticks.
#pragma once
#include "core/cpu_types.h"
#include "core/types.h"
namespace CPU {
inline TickCount GetPendingTicks() { return 0; }
}
