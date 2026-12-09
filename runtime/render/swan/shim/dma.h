// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/dma.h: Beetle PSX's DMA feeds both GPUs.
#pragma once
#include "core/types.h"

class DMA
{
public:
  enum class Channel : uint32_t { MDECin = 0, MDECout = 1, GPU = 2, CDROM = 3, SPU = 4, PIO = 5, OTC = 6, Count };
  void SetRequest(Channel, bool) {}
};
extern DMA g_dma;
