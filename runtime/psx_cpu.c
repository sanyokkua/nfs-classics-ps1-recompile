/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The CPU side of the runtime: register file, RAM, COP0, interrupt entry, calls between recompiled code, the
 * interpreter, the HLE BIOS and the hardware, and booting the executable. */
#include "psx_cpu.h"
#include "psx_bios.h"
#include "psx_hw.h"
#include "bios/psx_bios_hooks.h"
#include <stdio.h>
#include <stdlib.h>

PsxCpu R;
int psx_cpi4 = 4;
uint8_t psx_ram[0x200000];
uint8_t psx_scratch[0x400];

static uint32_t cop0[32];
static int in_exception;
static unsigned interp_entries;

#define SR cop0[12]
#define CAUSE cop0[13]
#define EPC cop0[14]
#define RETURN_SENTINEL 0x80000FF0u   /* ra for psx_call(): kernel RAM, never code */

/* Make the next poll point run psx_events(): after anything that can change the interrupt state. */
static inline void poll_soon(void) { R.next_event = R.cycles; }

/* ---------------- I/O ---------------- */
uint32_t psx_io_r32(uint32_t p) { return hw_read(p, 4, R.cycles); }
uint32_t psx_io_r16(uint32_t p) { return hw_read(p, 2, R.cycles); }
uint32_t psx_io_r8(uint32_t p) { return hw_read(p, 1, R.cycles); }
void psx_io_w32(uint32_t p, uint32_t v) { hw_write(p, v, 4, R.cycles); poll_soon(); }
void psx_io_w16(uint32_t p, uint32_t v) { hw_write(p, v, 2, R.cycles); poll_soon(); }
void psx_io_w8(uint32_t p, uint32_t v) { hw_write(p, v, 1, R.cycles); poll_soon(); }

/* ---------------- COP0 ---------------- */
uint32_t cop0_read(int reg) {
    if (reg == 13) return (CAUSE & ~0x400u) | (hw_irq_line() ? 0x400u : 0);
    return cop0[reg];
}
void cop0_write(int reg, uint32_t v) {
    if (reg == 13) { CAUSE = (CAUSE & ~0x300u) | (v & 0x300u); poll_soon(); return; } /* only SW bits writable */
    cop0[reg] = v;
    if (reg == 12) poll_soon();
}
void cop0_rfe(void) { SR = (SR & ~0x0Fu) | ((SR >> 2) & 0x0Fu); poll_soon(); }

/* ---------------- GTE ---------------- */
uint32_t gte_read_data(int r) { return hw_gte_read_data(r); }
uint32_t gte_read_ctrl(int r) { return hw_gte_read_ctrl(r); }
void gte_write_data(int r, uint32_t v) { hw_gte_write_data(r, v); }
void gte_write_ctrl(int r, uint32_t v) { hw_gte_write_ctrl(r, v); }
void gte_command(uint32_t op) { R.cycles += hw_gte_command(op, R.cycles); }

/* ---------------- events and interrupts ---------------- */
#ifdef PSX_PROFILE
void psx_profile_sample(void);
#endif
int cpu_in_exception(void) { return in_exception; }
void cpu_set_in_exception(int on) { in_exception = on; }

void psx_events(void) {
#ifdef PSX_PROFILE
    psx_profile_sample();
#endif
    R.next_event = hw_update(R.cycles);
    if (!in_exception && hw_irq_line() && (SR & 0x401u) == 0x401u) {
        /* Hardware interrupt: as the R3000 does on exception entry, push the KU/IE stack; the HLE kernel runs the
         * handlers and returns here (ReturnFromException pops it with rfe semantics). */
        in_exception = 1;
        uint32_t saved_sr = SR;
        EPC = R.pc;
        CAUSE = (CAUSE & ~0x7Cu);           /* ExcCode 0 = interrupt */
        SR = (SR & ~0x3Fu) | ((SR << 2) & 0x3Fu);
#ifdef PSX_PROFILE
        int prof_depth = psx_prof_depth;   /* ReturnFromException longjmps past the profiler's cleanups */
#endif
        bios_exception();
#ifdef PSX_PROFILE
        psx_prof_depth = prof_depth;
#endif
        SR = saved_sr;
        in_exception = 0;
        R.next_event = hw_update(R.cycles);
    }
}

/* ---------------- calls ---------------- */
#define find_func psx_find_func   /* psx_interp.c: the executable's table, then resident swapped overlays */

void psx_dispatch(uint32_t addr) {
    uint32_t p = PSX_PHYS(addr);
    if (PSX_IS_BIOS_VECTOR(p)) { psx_bios_call(p); return; }
    if (p < 0x10000u && bios_dispatch_kernel(addr)) return;
    /* KSEG1 and KUSEG mirrors of code: normalise to the KSEG0 addresses the table uses. */
    uint32_t k0 = 0x80000000u | p;
    void (*f)(void) = find_func(k0);
    if (f) { f(); return; }
    /* Log each address once (a known one, 80010160, is entered every race frame). */
    static uint32_t seen[64];
    unsigned i = 0;
    while (i < interp_entries && seen[i] != k0) i++;
    if (i == interp_entries && interp_entries < 64) {
        seen[interp_entries++] = k0;
        fprintf(stderr, "cpu: interpreting %08x (no recompiled function; logged once)\n", k0);
    } else if (getenv("NFSC_TRACE_INTERP"))
        fprintf(stderr, "cpu: interpreting %08x\n", k0);
    psx_interpret(k0, 0, INT64_MAX);
    if (psx_interp_status) {
        fprintf(stderr, "cpu: interpreter stopped (status %d) in code entered at %08x, pc %08x\n",
                psx_interp_status, k0, R.pc);
        abort();
    }
}

void psx_call(uint32_t addr) {
    uint32_t ra = R.r[31];
    R.r[31] = RETURN_SENTINEL;
    psx_dispatch(addr);
    R.r[31] = ra;
}

void psx_syscall(uint32_t pc) { R.pc = pc; psx_syscall_hle(pc); poll_soon(); }

void psx_break(uint32_t pc) {
    fprintf(stderr, "cpu: break at %08x (ignored)\n", pc);
}

void psx_fell_off(uint32_t func) {
    fprintf(stderr, "cpu: control fell off the end of function %08x\n", func);
    abort();
}

/* ---------------- boot ---------------- */
int psx_load_exe(const char *path, PsxExeInfo *info) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return -1; }
    uint8_t hdr[0x800];
    if (fread(hdr, 1, sizeof hdr, f) != sizeof hdr || memcmp(hdr, "PS-X EXE", 8) != 0) {
        fprintf(stderr, "%s: not a PS-X EXE\n", path); fclose(f); return -1;
    }
    uint32_t w[12];
    memcpy(w, hdr + 0x10, sizeof w);
    info->pc0 = w[0]; info->gp0 = w[1]; info->t_addr = w[2]; info->t_size = w[3];
    info->b_addr = w[6]; info->b_size = w[7]; info->s_addr = w[8]; info->s_size = w[9];
    if ((info->t_addr & 0x1FFFFF) + info->t_size > sizeof psx_ram) { fclose(f); return -1; }
    size_t n = fread(psx_ram + (info->t_addr & 0x1FFFFF), 1, info->t_size, f);
    fclose(f);
    if (n != info->t_size) { fprintf(stderr, "%s: short read\n", path); return -1; }
    if (info->b_size) memset(psx_ram + (info->b_addr & 0x1FFFFF), 0, info->b_size);
    return 0;
}

void psx_run_exe(const PsxExeInfo *info, uint32_t default_sp) {
    /* Registers start clear; the clock keeps running from hw_init (cycles must never go backwards). Let the CD
     * drive spin up first, as the retail BIOS's boot animation would. */
    if (getenv("NFSC_CPI4")) psx_cpi4 = atoi(getenv("NFSC_CPI4"));
    int64_t now = R.cycles;
    memset(&R, 0, sizeof R);
    R.cycles = now + PSX_CPU_HZ;
    hw_update(R.cycles);
    R.r[28] = info->gp0;
    R.r[29] = info->s_addr ? info->s_addr + info->s_size : default_sp;
    R.r[30] = R.r[29];
    R.r[31] = RETURN_SENTINEL;
    R.pc = info->pc0;
    R.next_event = 0;
    psx_dispatch(info->pc0);
    fprintf(stderr, "cpu: the boot executable returned\n");
}

uint32_t psx_cop0_sr(void) { return SR; }
void psx_cop0_set_sr(uint32_t v) { SR = v; poll_soon(); }
