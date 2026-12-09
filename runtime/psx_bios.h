/* SPDX-License-Identifier: GPL-3.0-or-later */
/* High-level BIOS (kernel) emulation: no Sony BIOS image is needed. Implemented in runtime/bios/ from the HLE BIOS
 * of PCSX-ReARMed (libpcsxcore/psxbios.c, GPL-2.0-or-later), adapted to the recompiled CPU.
 *
 * Calls between the BIOS and game code: the BIOS calls game code (event handlers, interrupt chain entries, card and
 * pad callbacks) with psx_call(); game code calls the BIOS through psx_bios_call() (A0/B0/C0 vectors) and
 * psx_syscall_hle(). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Set up kernel RAM (vector stubs, tables, TCB/EvCB, heap state) as the retail BIOS leaves it just before it
 * starts the boot executable. Called once, after the exe was loaded. */
void bios_init(void);

/* A0h/B0h/C0h function call: vector in `vector`, function number in R.r[9] (t1), arguments a0-a3 and the stack.
 * On return R.r[2] holds the result; control goes back to R.r[31]. */
void psx_bios_call(uint32_t vector);

/* SYSCALL instruction (a0 = function: 0 NoFunction, 1 EnterCriticalSection, 2 ExitCriticalSection,
 * 3 ChangeThreadSubFunction, else DeliverEvent(F0000010h,4000h)). */
void psx_syscall_hle(uint32_t pc);

/* Hardware interrupt taken (the CPU side calls this when Cause.IP2 and SR allow it): runs the kernel's exception
 * handler: the SysEnqIntRP priority chains, the default handlers (vblank, root counters, CD, card, pad), events,
 * then returns (ReturnFromException / custom exit from SetCustomExitFromException). */
void bios_exception(void);

/* ---- provided by the CPU side (runtime/psx_cpu.c) ---- */
/* Call game code at addr as a subroutine: saves ra, runs it until it returns, restores ra. a0-a3 already set. */
void psx_call(uint32_t addr);

#ifdef __cplusplus
}
#endif
