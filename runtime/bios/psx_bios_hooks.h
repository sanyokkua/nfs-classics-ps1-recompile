/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Extra BIOS entry points for the CPU side and the hardware layer (beyond runtime/psx_bios.h). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Memory cards: the hardware layer owns the 128 KB card images and their files. It attaches each slot's image here
 * (image NULL = no card in the slot). The BIOS file and sector functions ("bu00:"/"bu10:", B0:4E/4F, A0:AB/AC)
 * read and write the image in place and call flush(port, offset, size) after every change so the owner can save
 * that byte range. An attached card starts with the "new card" flag set, as after power-on; a sector write clears
 * it. */
typedef void (*bios_card_flush_fn)(int port, uint32_t offset, uint32_t size);
void bios_card_attach(int port, uint8_t *image128k, bios_card_flush_fn flush);

/* Kernel code addresses: when game code jumps to an address inside the kernel (a default interrupt-chain handler,
 * an A0/B0/C0 table trap read from the tables at 0x200/0x874/0x674, the syscall stub at 0x650, the pad stubs near
 * 0x4B70), the CPU side's psx_dispatch() calls this first. Returns 1 if the address was a kernel function and it
 * ran (result in v0, return to ra), 0 if not. */
int bios_dispatch_kernel(uint32_t addr);

/* The CPU side's "a hardware interrupt is being handled" flag (no nested interrupts while set). Each kernel thread
 * has its own: ChangeTh inside an interrupt handler (NFS5's loader yields there) runs the other thread with its own. */
int cpu_in_exception(void);
void cpu_set_in_exception(int on);

#ifdef __cplusplus
}
#endif
