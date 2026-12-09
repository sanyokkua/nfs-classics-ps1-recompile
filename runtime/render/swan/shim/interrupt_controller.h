// SPDX-License-Identifier: GPL-3.0-or-later
// Stand-in for SwanStation's core/interrupt_controller.h: Beetle PSX raises the console's interrupts.
#pragma once
#include "core/types.h"

class InterruptController
{
public:
  enum class IRQ : uint32_t { VBLANK = 0, GPU = 1, CDROM = 2, DMA = 3, TMR0 = 4, TMR1 = 5, TMR2 = 6, IRQ7 = 7, SIO = 8, SPU = 9, IRQ10 = 10 };
  void InterruptRequest(IRQ) {}
};
extern InterruptController g_interrupt_controller;
