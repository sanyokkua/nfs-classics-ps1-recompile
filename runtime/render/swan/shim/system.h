// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/system.h (NTSC console, no overclock, frames ended by the port).
#pragma once
#include "common/timer.h"
#include "host_interface.h"
#include "settings.h"
#include "timing_event.h"
#include <optional>
#include <string>
#include <vector>

namespace System {
extern TickCount g_ticks_per_second;
inline bool IsPALRegion() { return false; }
inline TickCount ScaleTicksToOverclock(TickCount t) { return t; }
inline void SetVerticalFrequency(float) {}
inline void FrameDone() {}
std::optional<std::vector<uint8_t>> ReadBinaryFile(const char* path);
bool WriteBinaryFile(const char* path, const void* data, size_t size);
} // namespace System
