// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/timing_event.h. The port drives the GPU as a renderer only: Beetle PSX owns the
// console's timing, so these events never fire.
#pragma once
#include "core/types.h"
#include <memory>
#include <string>

using TimingEventCallback = void (*)(void* param, TickCount ticks, TickCount ticks_late);

class TimingEvent
{
public:
  bool IsActive() const { return m_active; }
  TickCount GetTicksSinceLastExecution() const { return 0; }
  void Schedule(TickCount) { m_active = true; }
  void SetIntervalAndSchedule(TickCount) { m_active = true; }
  void SetPeriodAndSchedule(TickCount) { m_active = true; }
  void InvokeEarly(bool = false) {}
  void Deactivate() { m_active = false; }
  bool m_active = false;
};

namespace TimingEvents {
inline std::unique_ptr<TimingEvent> CreateTimingEvent(std::string, TickCount, TickCount, TimingEventCallback, void*,
                                                      bool activate)
{
  auto e = std::make_unique<TimingEvent>();
  e->m_active = activate;
  return e;
}
} // namespace TimingEvents
