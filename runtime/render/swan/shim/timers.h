// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/timers.h: Beetle PSX's timers are the real ones; the renderer's GPU sees none.
#pragma once
#include "core/types.h"

class Timers
{
public:
  void SetGate(uint32_t, bool) {}
  bool IsUsingExternalClock(uint32_t) const { return false; }
  bool IsSyncEnabled(uint32_t) const { return false; }
  bool IsExternalIRQEnabled(uint32_t) const { return false; }
  TickCount GetTicksUntilIRQ(uint32_t) const { return 0x7FFFFFFF; }
  void AddTicks(uint32_t, TickCount) {}
};
extern Timers g_timers;
