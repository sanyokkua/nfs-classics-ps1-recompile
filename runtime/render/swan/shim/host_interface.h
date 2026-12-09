// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's libretro host interface: messages go to the port's log.
#pragma once
#include "common/string.h"
#include "core/types.h"
#include <string>

class HostInterface
{
public:
  void AddOSDMessage(std::string message, float duration = 2.0f);
  void AddFormattedOSDMessage(float duration, const char* format, ...);
  void DisplayLoadingScreen(const char*, int = -1, int = -1, int = -1) {}
  TinyString TranslateString(const char*, const char* str, const char* = nullptr, int = -1) const { return TinyString(str); }
  std::string TranslateStdString(const char*, const char* str, const char* = nullptr, int = -1) const { return str; }
  uint32_t GetResolutionScale() const;
  void ReportError(const char* message);
};
extern HostInterface g_host_interface_storage;
extern HostInterface* g_host_interface;
