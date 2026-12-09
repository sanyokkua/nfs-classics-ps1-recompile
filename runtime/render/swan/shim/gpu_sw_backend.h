// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/gpu_sw_backend.h. "Software renderer for readbacks" is never enabled in the port
// (Beetle PSX's software renderer already holds the console's VRAM), so this class is never created.
#pragma once
#include "core/gpu_types.h"

class GPU_SW_Backend
{
public:
  bool Initialize(bool) { return false; }
  void Reset(bool) {}
  void Shutdown() {}
  void Sync(bool) {}
  uint16_t* GetVRAM() { return nullptr; }
  GPUBackendDrawPolygonCommand* NewDrawPolygonCommand(uint32_t) { return nullptr; }
  GPUBackendDrawRectangleCommand* NewDrawRectangleCommand() { return nullptr; }
  GPUBackendDrawLineCommand* NewDrawLineCommand(uint32_t) { return nullptr; }
  GPUBackendFillVRAMCommand* NewFillVRAMCommand() { return nullptr; }
  GPUBackendUpdateVRAMCommand* NewUpdateVRAMCommand(uint32_t) { return nullptr; }
  GPUBackendCopyVRAMCommand* NewCopyVRAMCommand() { return nullptr; }
  GPUBackendSetDrawingAreaCommand* NewSetDrawingAreaCommand() { return nullptr; }
  void PushCommand(GPUBackendCommand*) {}
};
