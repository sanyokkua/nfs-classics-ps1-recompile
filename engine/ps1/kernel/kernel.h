/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's kernel (the BIOS functions that games call) in C, written from public documentation. No BIOS image is
 * needed. Events, threads, interrupt chains and files keep their control blocks in console RAM at the documented places,
 * because the games' library reads and patches some of them. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the kernel ---- */

/* The values of SYSTEM.CNF: TCB, EVENT, STACK. Set them before bios_init if the disc has others (4, 16, 801FFF00h). */
typedef struct { uint32_t threads, events, stack; } BiosConf;
extern BiosConf bios_conf;

/* Fills the kernel's RAM (tables, control blocks, default interrupt chains) as at the start of the boot executable.
 * Called once, when that is loaded. CPU registers and the attached memory cards are left alone. */
void bios_init(void);

/* A call of address A0h, B0h or C0h: function number in t1, arguments in a0-a3 and on the stack, result in v0. */
void psx_bios_call(uint32_t vector);

/* The SYSCALL instruction, function in a0: 1 EnterCriticalSection, 2 ExitCriticalSection, 3 ChangeThreadSubFunction. */
void psx_syscall_hle(uint32_t pc);

/* A hardware interrupt is taken: the priority chains, their events, then the exit (B0:17 or the hook of B0:19).
 * All registers are as before when it returns. The CPU side pushes the interrupt-enable bits of SR before and pops
 * them afterwards. */
void bios_exception(void);

/* Runs the kernel function at an address that the game took from the kernel's tables or chains; 0 if there is none. */
int bios_dispatch_kernel(uint32_t addr);

/* A card for port 0 or 1, its 128 KiB image, null for none. Counts as newly inserted until a sector is written.
 * flush is called after every change of the image. */
typedef void (*bios_card_flush_fn)(int port, uint32_t offset, uint32_t size);
void bios_card_attach(int port, uint8_t *image128k, bios_card_flush_fn flush);

/* What the game prints, and one line for each kernel function that is called but not provided. Both may be null. */
extern void (*bios_tty)(const char *text);
extern void (*bios_log)(const char *line);

/* ---- provided by the CPU side ---- */

void psx_call(uint32_t addr); /* runs game code until it returns; keeps ra */
int cpu_in_exception(void);   /* 1: no interrupt is taken, whatever SR says */
void cpu_set_in_exception(int on);

/* Leaves thread `from` and runs `to`, from entry(to) if fresh, else from where it left. Returns when something
 * switches back to `from`. */
#define BIOS_THREADS 16
void bios_thread_switch(int from, int to, int fresh, void (*entry)(int));

/* ---- provided by the disc side ---- */

/* path: without "cdrom:", with a version, for example "\\DATA\\GAME.EXE;1", in the letters the game used. 1 if found. */
int bios_cd_find(const char *path, uint32_t *lba, uint32_t *size);
int bios_cd_read(uint32_t lba, void *sector2048); /* 1 if read */

#ifdef __cplusplus
}
#endif
