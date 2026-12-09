/***************************************************************************
 *   Copyright (C) 2019 Ryan Schultz, PCSX-df Team, PCSX team, gameblabla, *
 *   dmitrysmagin, senquack                                                *
 *                                                                         *
 *   This program is free software; you can redistribute it and/or modify  *
 *   it under the terms of the GNU General Public License as published by  *
 *   the Free Software Foundation; either version 2 of the License, or     *
 *   (at your option) any later version.                                   *
 *                                                                         *
 *   This program is distributed in the hope that it will be useful,       *
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of        *
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the         *
 *   GNU General Public License for more details.                          *
 *                                                                         *
 *   You should have received a copy of the GNU General Public License     *
 *   along with this program; if not, write to the                         *
 *   Free Software Foundation, Inc.,                                       *
 *   51 Franklin Street, Fifth Floor, Boston, MA 02111-1307 USA.           *
 ***************************************************************************/

/* Gameblabla 2018-2019 :
 * Numerous changes to bios calls as well as improvements in order to conform to nocash's findings
 * for the PSX bios calls. Thanks senquack for helping out with some of the changes
 * and helping to spot issues and refine my patches.
 * */

/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * High-level emulated PlayStation kernel for the statically recompiled runtime. Adapted from PCSX-ReARMed
 * libpcsxcore/psxbios.c (commit cb0b145bd7bf5bd41f35c7750ed8ac373b4868dc), trimmed to the calls the port needs and
 * changed for a CPU without an interpreter loop: game code is native C, the BIOS calls it with psx_call(), and an
 * interrupt is handled synchronously in bios_exception() (ReturnFromException unwinds with longjmp). The changes are
 * listed in docs/upstream-patches/pcsx-rearmed-bios.md. The rest of the runtime is GPL-3.0-or-later. */

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "psx_bios.h"
#include "psx_bios_hooks.h"
#include "psx_threads.h"
#include "psx_hw.h"
#include "psx_rec.h"

/* ---- registers ---- */
enum { AT = 1, V0 = 2, A0 = 4, A1 = 5, A2 = 6, A3 = 7, T1 = 9, T6 = 14, S0 = 16, K0 = 26, GP = 28, SP = 29,
       FP = 30, RA = 31 };
enum { C0_SR = 12, C0_CAUSE = 13, C0_EPC = 14 };

/* ---- kernel RAM layout (fixed offsets, SCPH1001 compatible, as in PCSX) ---- */
#define A_TT_ExCB       0x0100
#define A_TT_PCB        0x0108
#define A_TT_TCB        0x0110
#define A_TT_EvCB       0x0120
#define A_A0_TABLE      0x0200
#define A_B0_TABLE      0x0874
#define A_C0_TABLE      0x0674
#define A_SYSCALL       0x0650
#define A_EXCEPTION     0x0c80
#define A_EXC_SP        0x6cf0
#define A_EEXIT_DEF     0x6cf4
#define A_CARD_ISLOT    0x7264  /* 0 or 1, toggled by card vint handler */
#define A_KMALLOC_PTR   0x7460
#define A_KMALLOC_SIZE  0x7464
#define A_KMALLOC_END   0x7468
#define A_PADCRD_CHN_E  0x74a8  /* pad/card irq chain entry */
#define A_PAD_IRQR_ENA  0x74b8  /* pad read on vint irq (nocash 'pad_enable_flag') */
#define A_CARD_IRQR_ENA 0x74bc  /* same for card */
#define A_PAD_INBUF     0x74c8  /* 2x buffers for rx pad data */
#define A_PAD_OUTBUF    0x74d0  /* 2x buffers for tx pad data */
#define A_PAD_IN_LEN    0x74d8
#define A_PAD_OUT_LEN   0x74e0
#define A_PAD_DR_DST    0x74c4
#define A_CARD_ACHAN    0x7500  /* currently active port in 0xPortSlot format */
#define A_CARD_HANDLER  0x7528  /* ptr to irq handler */
#define A_CARD_STATUS1  0x7568
#define A_PAD_DR_BUF1   0x7570
#define A_PAD_DR_BUF2   0x7598
#define A_EEXIT_PTR     0x75d0
#define A_EXC_STACK     0x85d8  /* exception stack top */
#define A_RCNT_VBL_ACK  0x8600
#define A_PAD_ACK_VBL   0x8914  /* enable vint ack by pad reading code */
#define A_HEAP_BASE     0x9000
#define A_HEAP_SIZE     0x9004
#define A_HEAP_END      0x9008
#define A_HEAP_INIT_FLG 0x900c
#define A_RND_SEED      0x9010
#define A_CARD_HLVL_FN  0x9f20
#define A_CARD_HLVL_SFN 0x9f28
#define A_CARD_SCTR_LFT 0x9f58
#define A_HEAP_FRSTCHNK 0xb060
#define A_HEAP_CURCHNK  0xb064
#define A_CONF_TCB      0xb940
#define A_CONF_EvCB     0xb944
#define A_CONF_SP       0xb948
#define A_CD_EVENTS     0xb9b8
#define A_EXC_GP        0xf450

#define A_A0_TRAPS      0x1010
#define A_B0_TRAPS      0x2010
#define A_C0_TRAPS      0x3010
#define A_B0_5B_TRAP    0x43d0

#define CARD_HARDLER_WRITE  0x51F4
#define CARD_HARDLER_READ   0x5688
#define CARD_HARDLER_INFO   0x5B64

enum { card_hlvl_func_info = 1, card_hlvl_func_read = 2, card_hlvl_func_write = 3, card_hlvl_func_load_dir = 4 };

/* EvCB: class 0, status 4, spec 8, mode 0xc, fhandler 0x10; 0x1c bytes */
#define EVCB_SIZE 0x1c
#define EvStUNUSED      0x0000
#define EvStDISABLED    0x1000
#define EvStACTIVE      0x2000
#define EvStALREADY     0x4000
#define EvMdCALL        0x1000
#define EvMdMARK        0x2000

/* TCB: status 0, mode 4, reg[32] 8, epc 0x88, hi 0x8c, lo 0x90, sr 0x94, cause 0x98; 0xc0 bytes */
#define TCB_SIZE  0xc0
#define TCB_REG(i) (8 + (i) * 4)
#define TCB_EPC   0x88
#define TCB_HI    0x8c
#define TCB_LO    0x90
#define TCB_SR    0x94
#define TCB_CAUSE 0x98

#define I_STAT 0x1f801070u
#define I_MASK 0x1f801074u

/* ---- helpers ---- */
static uint32_t r32(uint32_t a) { return psx_r32(a); }
static uint32_t r8(uint32_t a) { return psx_r8(a); }
static void w32(uint32_t a, uint32_t v) { psx_w32(a, v); }
static void w8(uint32_t a, uint32_t v) { psx_w8(a, v); }

/* Host pointer to `size` bytes of guest memory at addr, or NULL if the span is not all RAM or all scratchpad. */
static uint8_t *ram_span(uint32_t addr, uint32_t size) {
    uint32_t p = PSX_PHYS(addr);
    if (PSX_IS_RAM(p)) { p &= 0x1FFFFFu; return p + size <= 0x200000u ? psx_ram + p : NULL; }
    if (PSX_IS_SCRATCH(p)) { p &= 0x3FFu; return p + size <= 0x400u ? psx_scratch + p : NULL; }
    return NULL;
}

/* NUL-terminated guest string into dst (always terminated). */
static void read_str(uint32_t addr, char *dst, size_t n) {
    size_t i;
    for (i = 0; i + 1 < n; i++) {
        char c = (char)r8(addr + (uint32_t)i);
        dst[i] = c;
        if (!c) return;
    }
    dst[i] = 0;
}

static void use_cycles(uint32_t c) { R.cycles += (int64_t)c * 2; }  /* PCSX's estimate: 2 CPU cycles per count */
static void ret_v0(uint32_t v, uint32_t c) { R.r[V0] = v; use_cycles(c); }

static uint32_t sr_get(void) { return cop0_read(C0_SR); }
static void sr_set(uint32_t v) { cop0_write(C0_SR, v); }

static uint32_t irq_pending(uint32_t mask) { return psx_r32(I_STAT) & psx_r32(I_MASK) & mask; }
static void irq_ack(int bit) { psx_w16(I_STAT, (uint16_t)~(1u << bit)); }

/* Time passes while the kernel busy-waits: run the hardware up to its next event. Interrupts are taken by
 * psx_events() only if SR allows them. */
static void wait_tick(void) {
    if (R.cycles < R.next_event) R.cycles = R.next_event;
    psx_events();
}

#define LOG_ONCE(i, ...) do { if (!logged_misc[i]) { logged_misc[i] = 1; fprintf(stderr, __VA_ARGS__); } } while (0)

/* Game code called from the kernel outside an exception (event handlers, patched table entries): interrupts off
 * while it runs, as PCSX softCall(). */
static void softcall(uint32_t addr) {
    uint32_t ssr = sr_get();
    sr_set(ssr & ~0x404u);
    psx_call(addr);
    sr_set(sr_get() | (ssr & 0x404u));
}

/* ---- state outside guest RAM ---- */
typedef struct { char name[32]; uint32_t mode, offset, size, mcfile; } FileDesc;
static FileDesc FDesc[32];
static char ffile[64];
static int nfile;
static int card_io_delay;
static uint8_t *card_img[2];
static bios_card_flush_fn card_flush_fn[2];
static int card_new[2];
static jmp_buf exc_ctx[4];
static int exc_depth;
static uint8_t logged_unimpl[3][256];
static uint8_t logged_misc[16];

static void return_from_exception(void);

/* ---- events ---- */
static uint32_t evcb_addr(uint32_t ev) { return r32(A_TT_EvCB) + (ev & 0xffff) * EVCB_SIZE; }

static uint32_t DeliverEvent(uint32_t class, uint32_t spec) {
    uint32_t base = r32(A_TT_EvCB), len = r32(A_TT_EvCB + 4);
    uint32_t ret = base + len, i, lim = len / EVCB_SIZE;

    for (i = 0; i < lim; i++) {
        uint32_t ev = base + i * EVCB_SIZE;
        use_cycles(8);
        if (r32(ev + 4) != EvStACTIVE) continue;
        use_cycles(4);
        if (r32(ev + 0) != class) continue;
        use_cycles(4);
        if (r32(ev + 8) != spec) continue;
        use_cycles(6);
        ret = r32(ev + 0xc);
        if (ret == EvMdMARK) {
            w32(ev + 4, EvStALREADY);
            continue;
        }
        use_cycles(8);
        if (ret == EvMdCALL) {
            ret = r32(ev + 0x10);
            if (ret) {
                R.r[V0] = ret;
                softcall(ret);
                ret = R.r[V0];
            }
        }
    }
    use_cycles(29);
    return ret;
}

static uint32_t UnDeliverEvent(uint32_t class, uint32_t spec) {
    uint32_t base = r32(A_TT_EvCB), len = r32(A_TT_EvCB + 4);
    uint32_t ret = base + len, i, lim = len / EVCB_SIZE;

    for (i = 0; i < lim; i++) {
        uint32_t ev = base + i * EVCB_SIZE;
        use_cycles(8);
        if (r32(ev + 4) != EvStALREADY) continue;
        if (r32(ev + 0) != class || r32(ev + 8) != spec) continue;
        if (r32(ev + 0xc) == EvMdMARK) w32(ev + 4, EvStACTIVE);
    }
    use_cycles(28);
    return ret;
}

static int32_t get_free_EvCB_slot(void) {
    uint32_t base = r32(A_TT_EvCB), i, lim = r32(A_TT_EvCB + 4) / EVCB_SIZE;
    use_cycles(19);
    for (i = 0; i < lim; i++) {
        use_cycles(8);
        if (r32(base + i * EVCB_SIZE + 4) == EvStUNUSED) return (int32_t)i;
    }
    return -1;
}

static uint32_t OpenEvent(uint32_t class, uint32_t spec, uint32_t mode, uint32_t func) {
    int32_t slot = get_free_EvCB_slot();
    if (slot < 0) return 0xffffffffu;
    uint32_t ev = r32(A_TT_EvCB) + (uint32_t)slot * EVCB_SIZE;
    w32(ev + 0, class);
    w32(ev + 4, EvStDISABLED);
    w32(ev + 8, spec);
    w32(ev + 0xc, mode);
    w32(ev + 0x10, func);
    return (uint32_t)slot | 0xf1000000u;
}

static void CloseEvent(uint32_t ev) { w32(evcb_addr(ev) + 4, EvStUNUSED); }

static void EnableEvent(uint32_t ev) {
    if (r32(evcb_addr(ev) + 4) != EvStUNUSED) w32(evcb_addr(ev) + 4, EvStACTIVE);
}

static void bios_DeliverEvent(void) { uint32_t c = R.r[A0], s = R.r[A1]; R.r[V0] = DeliverEvent(c, s); }
static void bios_UnDeliverEvent(void) { uint32_t c = R.r[A0], s = R.r[A1]; R.r[V0] = UnDeliverEvent(c, s); }

static void bios_OpenEvent(void) {
    uint32_t ret = OpenEvent(R.r[A0], R.r[A1], R.r[A2], R.r[A3]);
    ret_v0(ret, 36);
}

static void bios_CloseEvent(void) { CloseEvent(R.r[A0]); ret_v0(1, 10); }

static void bios_WaitEvent(void) {
    uint32_t ev = R.r[A0], st = evcb_addr(ev) + 4;
    uint64_t spins = 0;
    use_cycles(15);
    for (;;) {
        uint32_t status = r32(st);
        if (status == EvStALREADY) {
            w32(st, EvStACTIVE);
            R.r[V0] = 1;
            return;
        }
        if (status != EvStACTIVE) {
            ret_v0(0, 2);
            return;
        }
        /* hangs until an interrupt handler delivers the event, as on hardware */
        if (++spins == 50000000u)
            LOG_ONCE(0, "bios: WaitEvent(%08x) still waiting, interrupts %s\n", ev,
                     (sr_get() & 0x401u) == 0x401u ? "on" : "off");
        wait_tick();
    }
}

static void bios_TestEvent(void) {
    uint32_t st = evcb_addr(R.r[A0]) + 4, ret = 0;
    if (r32(st) == EvStALREADY) {
        w32(st, EvStACTIVE);
        ret = 1;
    }
    ret_v0(ret, 15);
}

static void bios_EnableEvent(void) { EnableEvent(R.r[A0]); ret_v0(1, 15); }

static void bios_DisableEvent(void) {
    uint32_t st = evcb_addr(R.r[A0]) + 4;
    if (r32(st) != EvStUNUSED) w32(st, EvStDISABLED);
    ret_v0(1, 15);
}

/* ---- interrupt chains ---- */
static uint32_t SysEnqIntRP(uint32_t priority, uint32_t chain_eptr) {
    uint32_t base = r32(A_TT_ExCB), old = r32(base + (priority << 3));
    w32(base + (priority << 3), chain_eptr);
    w32(chain_eptr, old);
    use_cycles(9);
    return 0;
}

static uint32_t SysDeqIntRP(uint32_t priority, uint32_t chain_rm_eptr) {
    uint32_t ptr, next, base = r32(A_TT_ExCB), lim = 0, ret = 0;

    /* as in the original: no argument checks of any kind */
    ptr = r32(base + (priority << 3));
    if (ptr) {
        next = r32(ptr);
        if (ptr == chain_rm_eptr) {
            w32(base + (priority << 3), next);
            ret = ptr;
        } else {
            while (next && next != chain_rm_eptr && lim++ < 100) {
                ptr = next;
                next = r32(ptr);
            }
            if (next == chain_rm_eptr) {
                next = r32(next);
                w32(ptr, next);
                ret = ptr;
            }
        }
    }
    use_cycles(12);
    return ret;
}

static void bios_SysEnqIntRP(void) { R.r[V0] = SysEnqIntRP(R.r[A0], R.r[A1]); }
static void bios_SysDeqIntRP(void) { R.r[V0] = SysDeqIntRP(R.r[A0], R.r[A1]); }

static void write_chain(uint32_t d, uint32_t next, uint32_t handler1, uint32_t handler2) {
    w32(d + 0, next);
    w32(d + 4, handler1);
    w32(d + 8, handler2);
}

static void bios_ChangeClearRCnt(void) {
    uint32_t a = A_RCNT_VBL_ACK + (R.r[A0] << 2), ret = r32(a);
    w32(a, R.r[A1]);
    ret_v0(ret, 8);
}

static void bios_ChangeClearPad(void) {
    uint32_t ret = r32(A_PAD_ACK_VBL);
    w32(A_PAD_ACK_VBL, R.r[A0]);
    ret_v0(ret, 6);
}

/* ---- kernel memory and the table of tables ---- */
static void SysInitMemory(uint32_t base, uint32_t size) {
    w32(base, 0);
    w32(A_KMALLOC_PTR, base);
    w32(A_KMALLOC_SIZE, size);
    w32(A_KMALLOC_END, base + (size & ~3u) + 4);
}

static uint32_t SysMalloc(uint32_t size) {
    uint32_t ptr = r32(A_KMALLOC_PTR);
    size = (size + 3) & ~3u;
    w32(A_KMALLOC_PTR, ptr + 4 + size);
    w32(ptr, size);
    return ptr + 4;
}

static void setup_cd_irq_and_events(void);

static void setup_tt(uint32_t tcb_cnt, uint32_t evcb_cnt, uint32_t stack) {
    uint32_t s_excb = 0x20, s_evcb, s_pcb = 4, s_tcb, p_excb, p_evcb, p_pcb, p_tcb, i;

    if (tcb_cnt > 1024) tcb_cnt = 1024;
    if (evcb_cnt > 1024) evcb_cnt = 1024;
    s_evcb = EVCB_SIZE * evcb_cnt;
    s_tcb = TCB_SIZE * tcb_cnt;

    memset(psx_ram + 0xe000, 0, s_excb + s_evcb + s_pcb + s_tcb + 5 * 4);
    SysInitMemory(0xa000e000, 0x2000);
    p_excb = SysMalloc(s_excb);
    p_evcb = SysMalloc(s_evcb);
    p_pcb = SysMalloc(s_pcb);
    p_tcb = SysMalloc(s_tcb);

    /* "table of tables"; some games read or modify it */
    w32(0x0100, p_excb); w32(0x0104, s_excb);  /* ExCB: exception chains */
    w32(0x0108, p_pcb);  w32(0x010c, s_pcb);   /* PCB: process control */
    w32(0x0110, p_tcb);  w32(0x0114, s_tcb);   /* TCB: thread control */
    w32(0x0120, p_evcb); w32(0x0124, s_evcb);  /* EvCB: event control */
    w32(0x0140, 0x8648); w32(0x0144, 0x02c0);  /* FCB: file control */
    w32(0x0150, 0x6ee0); w32(0x0154, 0x0320);  /* DCB: device control */

    w32(p_excb + 0 * 4, 0x0000);  /* chain0 */
    w32(p_excb + 2 * 4, 0x6d88);  /* chain1 */
    w32(p_excb + 4 * 4, 0x0000);  /* chain2 */
    w32(p_excb + 6 * 4, 0x6d98);  /* chain3 */

    w32(p_pcb, p_tcb);
    w32(p_tcb, 0x4000);  /* first TCB in use */
    for (i = 1; i < tcb_cnt; i++) w32(p_tcb + TCB_SIZE * i, 0x1000);

    SysEnqIntRP(0, 0x6da8);
    setup_cd_irq_and_events();

    w32(A_CONF_EvCB, evcb_cnt);
    w32(A_CONF_TCB, tcb_cnt);
    w32(A_CONF_SP, stack);
}

/* ---- heap (A0:33..39) ---- */
static int malloc_heap_grow(uint32_t size) {
    uint32_t heap_addr = r32(A_HEAP_BASE), heap_end = r32(A_HEAP_END), heap_addr_new = heap_addr + size + 4;
    if (heap_addr_new >= heap_end) return -1;
    w32(A_HEAP_BASE, heap_addr_new);
    w32(heap_addr - 4, size | 1);
    w32(heap_addr + size, ~1u);  /* terminator */
    return 0;
}

static uint32_t do_malloc(uint32_t req) {
    uint32_t size = (req + 3) & ~3u, limit = 32 * 1024, tries = 2, i;

    if (!r32(A_HEAP_INIT_FLG)) {
        uint32_t heap_addr = r32(A_HEAP_BASE);
        w32(heap_addr, ~1u);
        w32(A_HEAP_FRSTCHNK, heap_addr);
        w32(A_HEAP_CURCHNK, heap_addr);
        w32(A_HEAP_BASE, heap_addr + 4);
        if (malloc_heap_grow(size)) {
            use_cycles(20);
            return 0;
        }
        w32(A_HEAP_INIT_FLG, 1);
    }

    for (i = 0; tries > 0 && i < limit; i++) {
        uint32_t chunk = r32(A_HEAP_CURCHNK), chunk_hdr = r32(chunk);
        uint32_t next_chunk = chunk + 4 + (chunk_hdr & ~3u), next_chunk_hdr = r32(next_chunk);
        use_cycles(20);
        if (chunk_hdr & 1) {
            /* free chunk */
            if (chunk_hdr > (size | 1)) {
                /* split */
                uint32_t p2size = (chunk_hdr & ~3u) - size - 4;
                w32(chunk + 4 + size, p2size | 1);
                chunk_hdr = size | 1;
            }
            if (chunk_hdr == (size | 1)) {
                w32(chunk, size);
                break;
            }
            /* chunk too small */
            if (next_chunk_hdr == ~1u) {
                /* remove a useless last free block */
                w32(A_HEAP_BASE, chunk + 4);
                w32(chunk, ~1u);
                continue;
            }
            if (next_chunk_hdr & 1) {
                /* merge */
                uint32_t msize = (chunk_hdr & ~3u) + 4 + (next_chunk_hdr & ~3u);
                w32(chunk, msize | 1);
                continue;
            }
        }
        if (chunk_hdr == ~1u) {
            /* last chunk */
            if (tries == 2) w32(A_HEAP_CURCHNK, r32(A_HEAP_FRSTCHNK));
            tries--;
        } else {
            w32(A_HEAP_CURCHNK, next_chunk);
        }
    }

    use_cycles(40);
    if (i == limit) return 0;
    if (tries == 0 && malloc_heap_grow(size)) return 0;
    uint32_t chunk = r32(A_HEAP_CURCHNK);
    w32(chunk, r32(chunk) & ~3u);
    return chunk + 4;
}

static void do_free(uint32_t p) { w32(p - 4, r32(p - 4) | 1); use_cycles(5); }

static void bios_malloc(void) { R.r[V0] = do_malloc(R.r[A0]); }
static void bios_free(void) { do_free(R.r[A0]); }

static void bios_calloc(void) {
    uint32_t size = R.r[A0] * R.r[A1], ret = do_malloc(size), i;
    if (ret)
        for (i = 0; i < size; i++) w8(ret + i, 0);
    ret_v0(ret, 21);
}

/* realloc as psx-spx describes the kernel's: malloc(new), bcopy(old, new, new_size), free(old). (PCSX frees first
 * and does not copy.) */
static void bios_realloc(void) {
    uint32_t block = R.r[A0], size = R.r[A1];
    if (block == 0) {
        R.r[V0] = do_malloc(size);
    } else if (size == 0) {
        do_free(block);
        R.r[V0] = 0;
    } else {
        uint32_t nb = do_malloc(size), i;
        if (nb) {
            for (i = 0; i < size; i++) w8(nb + i, r8(block + i));
            do_free(block);
        }
        R.r[V0] = nb;
    }
}

static void bios_InitHeap(void) {
    uint32_t a = R.r[A0], n = R.r[A1];
    w32(A_HEAP_BASE, a);
    w32(A_HEAP_SIZE, n);
    w32(A_HEAP_END, a + (n & ~3u) + 4);
    w32(A_HEAP_INIT_FLG, 0);
    w32(a, 0);
    use_cycles(14);
}

/* ---- misc A0 ---- */
static void bios_FlushCache(void) {
    /* The recompiled code has no instruction cache to flush. */
    R.r[K0] = 0xbfc0193c;
    use_cycles(500);
}

static void bios_GPU_cw(void) {
    psx_w32(0x1f801810, R.r[A0]);
    ret_v0(0, 13 + 21);  /* gpu_sync(): returns 0 */
}

/* ---- CD-ROM init (A0:71 _96_init, A0:72 _96_remove) ---- */
static void EnqueueCdIntr(void) {
    write_chain(0x91d0, 0, 0xbfc0506c, 0xbfc04dec);
    SysEnqIntRP(0, 0x91d0);
    write_chain(0x91e0, 0, 0xbfc050a4, 0xbfc04fbc);
    SysEnqIntRP(0, 0x91e0);
    use_cycles(31);
}

static void DequeueCdIntr(void) {
    SysDeqIntRP(0, 0x91d0);
    SysDeqIntRP(0, 0x91e0);
    use_cycles(16);
}

static void setup_cd_irq_and_events(void) {
    static const uint16_t specs[] = { 0x10, 0x20, 0x40, 0x80, 0x8000 };
    size_t i;
    EnqueueCdIntr();
    for (i = 0; i < sizeof(specs) / sizeof(specs[0]); i++) {
        uint32_t h = OpenEvent(0xf0000003, specs[i], EvMdMARK, 0);
        w32(A_CD_EVENTS + (uint32_t)i * 4, h);
        EnableEvent(h);
    }
}

/* CD controller registers 0x1F801800-3. Interrupt flags: index 1, register 3, bits 0-2 (INT1..INT5). */
static uint32_t cdrom_ack(void) {
    psx_w8(0x1f801800, 1);
    uint32_t r = psx_r8(0x1f801803) & 0x1f;
    psx_w8(0x1f801803, 0x5f);  /* ack; clear parameters */
    return r;
}

/* Wait (with time passing) for the controller's next interrupt, then acknowledge it. Returns the INT number. */
static uint32_t cdrom_wait_ack(void) {
    int64_t start = R.cycles;
    for (;;) {
        psx_w8(0x1f801800, 1);
        if (psx_r8(0x1f801803) & 7) break;
        if (R.cycles - start > (int64_t)PSX_CPU_HZ * 2) {
            LOG_ONCE(1, "bios: CD-ROM did not answer during _96_init\n");
            return 0;
        }
        wait_tick();
    }
    return cdrom_ack();
}

static void cdrom_cmd_and_wait(uint32_t cmd, int arg_cnt, int resp_cnt, uint32_t arg) {
    psx_w8(0x1f801800, 0);
    if (arg_cnt > 0) psx_w8(0x1f801802, arg);
    psx_w8(0x1f801801, cmd);
    if (resp_cnt > 0) {
        cdrom_wait_ack();  /* INT3 */
        psx_r8(0x1f801801);
    }
    if (resp_cnt > 1) {
        cdrom_wait_ack();  /* INT2 */
        psx_r8(0x1f801801);
    }
}

static void CdReset(void) {
    sr_set(sr_get() & ~0x404u);  /* disable interrupts */
    cdrom_ack();
    psx_w8(0x1f801800, 1);
    psx_w8(0x1f801802, 0x1f);             /* unmask */
    cdrom_cmd_and_wait(0x0a, 0, 2, 0);    /* CdlReset (Init) */
    cdrom_cmd_and_wait(0x0e, 1, 1, 0x80); /* CdlSetmode */
    irq_ack(2);
    sr_set(sr_get() | 0x404u);
    DeliverEvent(0xf0000003, 0x0020);
}

static void bios_CdInit(void) {
    setup_cd_irq_and_events();
    CdReset();
    ret_v0(0, 50000 * 11);  /* this function takes pretty much forever */
}

/* SYS(01h). The kernel tests and clears 0x404 in the SR saved at exception entry (IEp, IM2); outside an exception
 * that is IEc and IM2, 0x401. */
static void EnterCriticalSection(void) {
    uint32_t sr = sr_get();
    R.r[V0] = (sr & 0x401u) == 0x401u;
    sr_set(sr & ~0x401u);
}

static void bios_CdRemove(void) {
    uint32_t i;
    for (i = 0; i < 5; i++) CloseEvent(r32(A_CD_EVENTS + i * 4));
    DequeueCdIntr();
    EnterCriticalSection();  /* the kernel ends with syscall(1) */
    use_cycles(30);
}

/* ---- pads (B0:12..16, B0:5B) ---- */
static void pad_poll(int port, uint32_t buf) {
    uint16_t b = host_pad_buttons(port);
    if (!buf) return;
    w8(buf + 0, 0x00);  /* ok */
    w8(buf + 1, 0x41);  /* digital pad */
    w8(buf + 2, (uint8_t)~b);
    w8(buf + 3, (uint8_t)(~b >> 8));
}

static uint32_t PAD_dr(void) {
    uint8_t d[4] = { 0xff, 0xff, 0xff, 0xff };
    uint32_t dst = r32(A_PAD_DR_DST), v;
    const uint32_t bufs[2] = { A_PAD_DR_BUF1, A_PAD_DR_BUF2 };
    int k;
    for (k = 0; k < 2; k++) {
        uint32_t b = bufs[k], id = r8(b + 1);
        if (r8(b) == 0 && (id == 0x23 || id == 0x41)) {
            d[k * 2] = (uint8_t)r8(b + 3);
            d[k * 2 + 1] = (uint8_t)r8(b + 2);
            if (id == 0x23) {
                d[k * 2] |= 0xc7;
                d[k * 2 + 1] |= 7;
                if (r8(b + 5) >= 0x10) d[k * 2] &= (uint8_t)~(1u << 6);
                if (r8(b + 6) >= 0x10) d[k * 2] &= (uint8_t)~(1u << 7);
            }
        }
    }
    if (dst)
        for (k = 0; k < 4; k++) w8(dst + (uint32_t)k, d[k]);
    use_cycles(55);
    memcpy(&v, d, 4);
    return v;
}

static void bios_PAD_dr(void) { R.r[V0] = PAD_dr(); }

static void InitPAD(uint32_t b1, uint32_t n1, uint32_t b2, uint32_t n2) {
    uint32_t i;
    w32(A_PAD_DR_DST, 0);
    w32(A_PAD_OUTBUF + 0, 0); w32(A_PAD_OUTBUF + 4, 0);
    w32(A_PAD_OUT_LEN + 0, 0); w32(A_PAD_OUT_LEN + 4, 0);
    w32(A_PAD_INBUF + 0, b1); w32(A_PAD_INBUF + 4, b2);
    w32(A_PAD_IN_LEN + 0, n1); w32(A_PAD_IN_LEN + 4, n2);
    for (i = 0; i < n1; i++) w8(b1 + i, 0);
    for (i = 0; i < n2; i++) w8(b2 + i, 0);
    write_chain(A_PADCRD_CHN_E, 0, 0x49bc, 0x4a4c);
    w32(A_PAD_IRQR_ENA, 1);
    ret_v0(1, 200);
}

static void StartPAD(void) {
    SysDeqIntRP(2, A_PADCRD_CHN_E);
    SysEnqIntRP(2, A_PADCRD_CHN_E);
    irq_ack(0);
    psx_w16(I_MASK, (psx_r32(I_MASK) | 1) & 0xffff);
    w32(A_PAD_ACK_VBL, 1);
    w32(A_RCNT_VBL_ACK + (3 << 2), 0);
    sr_set(sr_get() | 0x401u);
    ret_v0(1, 300);
}

static void bios_InitPAD(void) { InitPAD(R.r[A0], R.r[A1], R.r[A2], R.r[A3]); }
static void bios_StartPAD(void) { StartPAD(); }

static void bios_StopPAD(void) {
    w32(A_RCNT_VBL_ACK + (3 << 2), 1);
    SysDeqIntRP(2, A_PADCRD_CHN_E);
    sr_set(sr_get() | 0x401u);
    use_cycles(200);
}

static void bios_PAD_init(void) {
    uint32_t ret = 0, a0 = R.r[A0], dst = R.r[A1];
    if (a0 == 0x20000000 || a0 == 0x20000001) {
        InitPAD(A_PAD_DR_BUF1, 0x22, A_PAD_DR_BUF2, 0x22);
        StartPAD();
        w32(A_PAD_DR_DST, dst);
        ret = 2;
    }
    ret_v0(ret, 100);
}

/* ---- memory card: low level (B0:4A..50, A0:AB/AC) ---- */
static void card_save(int port, uint32_t offset, uint32_t size) {
    if (card_flush_fn[port]) card_flush_fn[port](port, offset, size);
}

void bios_card_attach(int port, uint8_t *image128k, bios_card_flush_fn flush) {
    if (port < 0 || port > 1) return;
    card_img[port] = image128k;
    card_flush_fn[port] = flush;
    card_new[port] = image128k != NULL;
}

static int card_get_port(uint32_t arg) {
    int32_t port = (int32_t)arg;
    if (port < 0) port += 0x0f;
    port >>= 4;
    if ((uint32_t)port >= 2u) {
        LOG_ONCE(2, "bios: card port %02x\n", arg);
        port &= 1;
    }
    return port;
}

static void bios_InitCARD(void) {
    uint32_t pad_enable = R.r[A0];
    write_chain(A_PADCRD_CHN_E, 0, 0x49bc, 0x4a4c);
    w8(A_CARD_ISLOT, 0);
    w8(A_CARD_STATUS1 + 0, 1);
    w8(A_CARD_STATUS1 + 1, 1);
    w32(A_PAD_IRQR_ENA, pad_enable);
    bios_FlushCache();
    ret_v0(0, 34 + 13 + 15 + 6);
}

static void bios_StartCARD(void) {
    SysDeqIntRP(2, A_PADCRD_CHN_E);
    SysEnqIntRP(2, A_PADCRD_CHN_E);
    psx_w16(I_MASK, (psx_r32(I_MASK) | 1) & 0xffff);
    w32(A_PAD_ACK_VBL, 1);
    w32(A_RCNT_VBL_ACK + (3 << 2), 0);
    w32(A_CARD_IRQR_ENA, 1);
    sr_set(sr_get() | 0x401u);
    ret_v0(1, 200);
}

static void bios_StopCARD(void) {
    w32(A_RCNT_VBL_ACK + (3 << 2), 1);
    SysDeqIntRP(2, A_PADCRD_CHN_E);
    w32(A_CARD_IRQR_ENA, 0);
    sr_set(sr_get() | 0x401u);
    use_cycles(200);
}

static void card_sector_io(int is_write) {
    uint32_t chan = R.r[A0], sector = R.r[A1], buf = R.r[A2];
    int port;
    /* the kernel also accepts sector 0x400 (a bug) */
    if (sector > 0x400) {
        R.r[V0] = 0;
        return;
    }
    port = card_get_port(chan);
    uint8_t *p = ram_span(buf, 128);
    if (p && sector < 0x400 && card_img[port]) {
        if (is_write) {
            memcpy(card_img[port] + sector * 128, p, 128);
            card_save(port, sector * 128, 128);
            card_new[port] = 0;
        } else {
            memcpy(p, card_img[port] + sector * 128, 128);
        }
    }
    w32(A_CARD_ACHAN, chan);
    w8(A_CARD_STATUS1 + (uint32_t)port, is_write ? 4 : 2);  /* busy write / read */
    w32(A_CARD_SCTR_LFT, 1);
    w32(A_CARD_HANDLER, is_write ? CARD_HARDLER_WRITE : CARD_HARDLER_READ);
    R.r[V0] = 1;
}

static void bios_card_write_sector(void) { card_sector_io(1); }
static void bios_card_read_sector(void) { card_sector_io(0); }
static void bios_new_card(void) { /* our sector I/O never fails on the card-changed flag */ }

static void bios_card_info(void) {
    uint32_t chan = R.r[A0];
    int port = card_get_port(chan);
    if (!(r8(A_CARD_STATUS1 + (uint32_t)port) & 1)) {
        R.r[V0] = 0;  /* busy */
        return;
    }
    w32(A_CARD_ACHAN, chan);
    w32(A_CARD_HLVL_FN + (uint32_t)port * 4, card_hlvl_func_info);
    w8(A_CARD_STATUS1 + (uint32_t)port, 8);  /* busy/info */
    w32(A_CARD_HANDLER, CARD_HARDLER_INFO);
    R.r[V0] = 1;  /* card_vint_handler() delivers 0xf4000001 */
}

static void bios_card_load_dir(void) {
    uint32_t chan = R.r[A0];
    int port = card_get_port(chan);
    w32(A_CARD_HLVL_FN + (uint32_t)port * 4, card_hlvl_func_load_dir);
    w32(A_CARD_HLVL_SFN + (uint32_t)port * 4, 1);
    w32(A_CARD_ACHAN, chan);
    w8(A_CARD_STATUS1 + (uint32_t)port, 2);  /* busy/read */
    w32(A_CARD_SCTR_LFT, 3);
    w32(A_CARD_HANDLER, CARD_HARDLER_READ);
    R.r[V0] = 1;
}

/* Runs from the vblank interrupt (pad/card chain) while StartCARD is on: completes the pending card command and
 * delivers its events. */
static void card_vint_handler(void) {
    uint32_t handler, spec, port, status;
    int finish = 1;

    if (card_io_delay) {
        card_io_delay--;
        return;
    }
    UnDeliverEvent(0xf0000011, 0x0004);
    UnDeliverEvent(0xf0000011, 0x8000);
    UnDeliverEvent(0xf0000011, 0x0100);
    UnDeliverEvent(0xf0000011, 0x0200);
    UnDeliverEvent(0xf0000011, 0x2000);

    port = (r32(A_CARD_ACHAN) >> 4) & 1;
    status = r8(A_CARD_STATUS1 + port);
    if (status & 1) {
        port ^= 1;
        status = r8(A_CARD_STATUS1 + port);
        if (status & 1) return;  /* nothing pending */
        w32(A_CARD_ACHAN, port * 0x10);
    }
    w8(A_CARD_ISLOT, port);
    handler = r32(A_CARD_HANDLER);
    if (!handler) return;

    switch (handler) {
    case CARD_HARDLER_INFO:
        if (!card_img[port]) spec = 0x100;         /* no card: timeout */
        else if (card_new[port]) spec = 0x2000;    /* new card */
        else spec = 4;
        DeliverEvent(0xf4000001, spec);
        break;
    case CARD_HARDLER_WRITE:
    case CARD_HARDLER_READ: {
        int32_t sectors_left = (int32_t)r32(A_CARD_SCTR_LFT) - 1;
        uint32_t hlvl_func;
        spec = card_img[port] ? 4 : 0x100;
        if (sectors_left > 0) {
            w32(A_CARD_SCTR_LFT, (uint32_t)sectors_left);
            finish = 0;
            break;
        }
        w32(A_CARD_SCTR_LFT, 0);
        hlvl_func = r32(A_CARD_HLVL_FN + port * 4);
        if (hlvl_func) DeliverEvent(0xf4000001, spec);
        break;
    }
    default:
        spec = 0x8000;
    }
    if (finish) {
        w32(A_CARD_HLVL_FN + port * 4, 0);
        w32(A_CARD_HLVL_SFN + port * 4, 0);
        w8(A_CARD_STATUS1 + port, 1);
    }
    DeliverEvent(0xf0000011, spec);
}

static void bios_bu_init(void) {
    w32(A_CARD_HLVL_FN + 0, 0);
    w32(A_CARD_HLVL_FN + 4, 0);
    DeliverEvent(0xf0000011, 0x0004);
    DeliverEvent(0xf4000001, 0x0004);
}

/* ---- memory card file system ("bu00:", "bu10:"; fd 2 and 3) ---- */
static uint8_t frame_xor(const uint8_t *f) {
    uint8_t x = 0;
    int k;
    for (k = 0; k < 127; k++) x ^= f[k];
    return x;
}

static int card_buf_io(int is_write, int port, uint8_t *buf, uint32_t size) {
    uint8_t *mcd = card_img[port];
    FileDesc *desc = &FDesc[2 + port];
    uint32_t offset = 8192 * desc->mcfile + desc->offset;

    if (!mcd) return -1;
    if (!(r8(A_CARD_STATUS1 + (uint32_t)port) & 1)) return -1;  /* busy */
    UnDeliverEvent(0xf4000001, 0x0004);
    UnDeliverEvent(0xf4000001, 0x8000);
    UnDeliverEvent(0xf4000001, 0x2000);
    UnDeliverEvent(0xf4000001, 0x0100);

    if (offset >= 128 * 1024u) {
        DeliverEvent(0xf4000001, 0x8000);
        return -1;
    }
    if (offset + size >= 128 * 1024u) size = 128 * 1024 - offset;
    if (is_write) {
        memcpy(mcd + offset, buf, size);
        card_save(port, offset, size);
        card_new[port] = 0;
    } else {
        memcpy(buf, mcd + offset, size);
    }
    if (!(desc->mode & 0x8000) || is_write) desc->offset += size;
    if (desc->mode & 0x8000) {  /* async: completes from the vblank handler */
        w32(A_CARD_ACHAN, (uint32_t)port * 0x10);
        w32(A_CARD_HLVL_FN + (uint32_t)port * 4, is_write ? card_hlvl_func_write : card_hlvl_func_read);
        w8(A_CARD_STATUS1 + (uint32_t)port, is_write ? 4 : 2);
        w32(A_CARD_SCTR_LFT, (size + 0x7f) >> 7);
        w32(A_CARD_HANDLER, is_write ? CARD_HARDLER_WRITE : CARD_HARDLER_READ);
        card_io_delay = 2;
        return 0;
    }
    return (int)size;
}

/* open "buX0:name" on port. FCREAT (0x200) with the block count in mode >> 16 creates the file in free directory
 * frames. Returns the fd or -1. */
static int32_t buopen(int port, const char *name, uint32_t mode) {
    uint8_t *mcd = card_img[port];
    FileDesc *d = &FDesc[2 + port];
    int i;

    if (!mcd) return -1;
    snprintf(d->name, sizeof(d->name), "%s", name);
    d->offset = 0;
    d->mode = mode;

    for (i = 1; i < 16; i++) {
        const uint8_t *f = mcd + 128 * i;
        if ((f[0] & 0xF0) != 0x50) continue;
        if (strncmp(d->name, (const char *)f + 0xa, 21)) continue;
        d->mcfile = (uint32_t)i;
        return 2 + port;
    }
    if (!(mode & 0x200)) return -1;

    /* FCREAT: find nblk free frames (PCSX assumed they were consecutive) */
    int nblk = (int)(mode >> 16), frames[15], n = 0, k;
    if (nblk < 1) nblk = 1;
    for (i = 1; i < 16 && n < nblk; i++)
        if ((mcd[128 * i] & 0xF0) == 0xA0) frames[n++] = i;
    if (n < nblk) return -1;
    for (k = 0; k < nblk; k++) {
        uint8_t *f = mcd + 128 * frames[k];
        uint32_t sz = (uint32_t)nblk * 8192;
        memset(f, 0, 128);
        f[0] = k == 0 ? 0x51 : k < nblk - 1 ? 0x52 : 0x53;
        if (k == 0) {
            memcpy(f + 4, &sz, 4);
            memcpy(f + 0xa, d->name, strnlen(d->name, 20));
        }
        if (k < nblk - 1) {
            f[8] = (uint8_t)(frames[k + 1] - 1);
            f[9] = 0;
        } else {
            f[8] = f[9] = 0xff;
        }
        f[127] = frame_xor(f);
    }
    d->mcfile = (uint32_t)frames[0];
    card_save(port, 128, 128 * 15);
    return 2 + port;
}

static int name_port(const char *s) {
    if (!strncmp(s, "bu00", 4)) return 0;
    if (!strncmp(s, "bu10", 4)) return 1;
    return -1;
}

static void bios_open(void) {
    char name[64];
    uint32_t mode = R.r[A1];
    int port;
    read_str(R.r[A0], name, sizeof(name));
    port = name_port(name);
    R.r[V0] = port < 0 || strlen(name) < 5 ? 0xffffffffu : (uint32_t)buopen(port, name + 5, mode);
}

static void bios_lseek(void) {
    uint32_t fd = R.r[A0], off = R.r[A1], whence = R.r[A2];
    if (fd >= 32) { R.r[V0] = 0xffffffffu; return; }
    switch (whence) {
    case 0: FDesc[fd].offset = off; R.r[V0] = off; break;
    case 1: FDesc[fd].offset += off; R.r[V0] = FDesc[fd].offset; break;
    default: R.r[V0] = 0xffffffffu; break;
    }
}

static void file_io(int is_write) {
    uint32_t fd = R.r[A0], buf = R.r[A1], n = R.r[A2];
    int ret = -1;
    if (is_write && fd == 1) {  /* stdout */
        uint32_t i;
        for (i = 0; i < n; i++) fputc((int)r8(buf + i), stderr);
        R.r[V0] = n;
        return;
    }
    if (fd == 2 || fd == 3) {
        uint8_t *p = ram_span(buf, n);
        if (p) ret = card_buf_io(is_write, (int)fd - 2, p, n);
    }
    ret_v0((uint32_t)ret, 100);
}

static void bios_read(void) { file_io(0); }
static void bios_write(void) { file_io(1); }
static void bios_close(void) { R.r[V0] = R.r[A0]; }

/* Directory search for firstfile/nextfile (struct DIRENTRY: name[20], attr, size, next, head, system[4]). */
static uint32_t bufile(const uint8_t *mcd, uint32_t dir_) {
    uint8_t *dir = ram_span(dir_, 40);
    const char *pfile = ffile + 5;
    const uint8_t *data = mcd;
    int i = 0, match = 0, blocks = 1;
    uint32_t head = 0;

    if (!dir || !mcd) return 0;
    for (; nfile <= 15 && !match; nfile++) {
        const char *name;
        head = (uint32_t)nfile * 0x40;
        data = mcd + 128 * nfile;
        name = (const char *)data + 0x0a;
        if ((data[0] & 0xF0) != 0x50) continue;
        if (!name[0]) continue;  /* link frames show up as free blocks */
        match = 1;
        for (i = 0; i < 20; i++) {
            if (pfile[i] == name[i] || pfile[i] == '?') {
                dir[i] = (uint8_t)name[i];
            } else if (pfile[i] == '*') {
                int len = (int)strnlen(name + i, 21 - i);
                if (i + len > 20) len = 20 - i;
                memcpy(dir + i, name + i, (size_t)len + 1);
                i += len;
                break;
            } else {
                match = 0;
                break;
            }
            if (!name[i]) break;
        }
    }
    for (; nfile <= 15; nfile++, blocks++) {
        const uint8_t *d2 = mcd + 128 * nfile;
        if ((d2[0] & 0xF0) != 0x50 || d2[0x0a]) break;
    }
    if (!match) return 0;
    uint32_t attr = i < 20 ? (uint32_t)(data[0] & 0xf0) : 0, size = 8192u * (uint32_t)blocks;
    memcpy(dir + 20, &attr, 4);
    memcpy(dir + 24, &size, 4);
    memcpy(dir + 32, &head, 4);
    return dir_;
}

static void bios_firstfile(void) {
    uint32_t dir = R.r[A1];
    int port;
    read_str(R.r[A0], ffile, sizeof(ffile));
    if (strlen(ffile) <= 5) snprintf(ffile + 5, sizeof(ffile) - 5, "*");
    nfile = 1;
    port = name_port(ffile);
    R.r[V0] = 0;
    if (port >= 0) {
        DeliverEvent(0xf0000011, 0x0004);  /* firstfile() reads the card internally */
        R.r[V0] = bufile(card_img[port], dir);
    }
}

static void bios_nextfile(void) {
    int port = name_port(ffile);
    R.r[V0] = port >= 0 ? bufile(card_img[port], R.r[A0]) : 0;
}

static void format_card(uint8_t *m) {
    int i;
    memset(m, 0, 128 * 1024);
    m[0] = 'M'; m[1] = 'C';
    m[127] = frame_xor(m);
    for (i = 1; i < 16; i++) {  /* directory: free */
        uint8_t *f = m + 128 * i;
        f[0] = 0xa0;
        f[8] = f[9] = 0xff;
        f[127] = frame_xor(f);
    }
    for (i = 16; i < 36; i++) {  /* broken sector list: none */
        uint8_t *f = m + 128 * i;
        memset(f, 0xff, 4);
        f[8] = f[9] = 0xff;
        f[127] = frame_xor(f);
    }
    memcpy(m + 128 * 63, m, 128);  /* write-test frame */
}

static void bios_format(void) {
    char name[16];
    int port = -1;
    read_str(R.r[A0], name, sizeof(name));
    if (!strcmp(name, "bu00:")) port = 0;
    else if (!strcmp(name, "bu10:")) port = 1;
    if (port >= 0 && card_img[port]) {
        format_card(card_img[port]);
        card_save(port, 0, 128 * 1024);
        R.r[V0] = 1;
    } else {
        R.r[V0] = 0;
    }
}

/* Device table (B0:47 AddDrv, B0:48 DelDrv): the "bu" device is built in here and there is no other device, so
 * these only report success. */
static void bios_AddDrv(void) { R.r[V0] = 1; }
static void bios_DelDrv(void) { R.r[V0] = 1; }

static void bios_exit(void) {
    LOG_ONCE(3, "bios: exit(%d) called, ignored (ra=%08x)\n", (int)R.r[A0], R.r[RA]);
}

static void bios_ioabort(void) {
    char t1[64], t2[64];
    read_str(R.r[A0], t1, sizeof(t1));
    read_str(R.r[A1], t2, sizeof(t2));
    fprintf(stderr, "bios: _ioabort: %s %s (ignored)\n", t1, t2);
    R.r[V0] = 0;
}

/* ---- exceptions ---- */
static uint32_t cur_tcb(void) { return r32(r32(A_TT_PCB)); }

static void bios_ReturnFromException(void) { return_from_exception(); }

static void bios_ResetEntryInt(void) { w32(A_EEXIT_PTR, A_EEXIT_DEF); use_cycles(5); }
static void bios_HookEntryInt(void) { w32(A_EEXIT_PTR, R.r[A0]); use_cycles(3); }

/* B0:17. Restores R1-R31 (but k0), hi, lo and SR (then RFE) from the current TCB. Inside bios_exception() this
 * unwinds the game's handler (its native frames are abandoned) back to bios_exception(), which returns. */
static void return_from_exception(void) {
    uint32_t tcb = cur_tcb(), epc;
    int i;
    if (exc_depth <= 0) {
        LOG_ONCE(4, "bios: ReturnFromException outside an exception, ignored (ra=%08x)\n", R.r[RA]);
        return;
    }
    for (i = 1; i < 32; i++)
        if (i != K0) R.r[i] = r32(tcb + TCB_REG(i));
    R.lo = r32(tcb + TCB_LO);
    R.hi = r32(tcb + TCB_HI);
    epc = r32(tcb + TCB_EPC);
    R.r[K0] = epc;
    R.pc = epc;
    cop0_write(C0_SR, r32(tcb + TCB_SR));
    cop0_rfe();
    use_cycles(53);
    exc_depth--;
    longjmp(exc_ctx[exc_depth], 1);
}

static void handle_chain_x_x_1(uint32_t enable, int irqbit) {
    use_cycles(10);
    if (enable) {
        irq_ack(irqbit);
        return_from_exception();
    }
}

/* default handlers of the boot chains (PCSX hleExc*) */
static void hleExc0_0_1(void) { handle_chain_x_x_1(1, 3); }  /* A(93h) CdromDmaIrqFunc2, IRQ3 DMA */
static void hleExc0_0_2(void) {                                /* A(91h) CdromDmaIrqFunc1 */
    uint32_t ret = 0;
    if (irq_pending(8)) {
        psx_w32(0x1f8010f4, (psx_r32(0x1f8010f4) & 0xffffff) | 0x88000000u);
        ret = 1;
    }
    ret_v0(ret, 20);
}
static void hleExc0_1_1(void) { handle_chain_x_x_1(1, 2); }  /* A(92h) CdromIoIrqFunc2, IRQ2 CD */
static void hleExc0_1_2(void) { ret_v0(irq_pending(4) ? 1 : 0, 20); }  /* A(90h) CdromIoIrqFunc1 */

static void hleExc0_2_2_syscall(void) {
    /* syscalls are handled by psx_syscall_hle(); here only other exception codes arrive */
    uint32_t code = (r32(cur_tcb() + TCB_CAUSE) & 0x3c) >> 2;
    if (code != 0 && code != 8) DeliverEvent(0xf0000010, 0x1000);
    ret_v0(0, 17);
}

static void handle_chain_1_x_2(uint32_t ev_index, int irqbit) {
    uint32_t ret = 0;
    if (irq_pending(1u << irqbit)) {
        DeliverEvent(0xf2000000 + ev_index, 0x0002);
        ret = 1;
    }
    ret_v0(ret, 22);
}

static void hleExc1_0_1(void) { handle_chain_x_x_1(r32(A_RCNT_VBL_ACK + 0x0c), 0); } /* vblank */
static void hleExc1_0_2(void) { handle_chain_1_x_2(3, 0); }
static void hleExc1_1_1(void) { handle_chain_x_x_1(r32(A_RCNT_VBL_ACK + 0x08), 6); } /* rcnt2 */
static void hleExc1_1_2(void) { handle_chain_1_x_2(2, 6); }
static void hleExc1_2_1(void) { handle_chain_x_x_1(r32(A_RCNT_VBL_ACK + 0x04), 5); } /* rcnt1 */
static void hleExc1_2_2(void) { handle_chain_1_x_2(1, 5); }
static void hleExc1_3_1(void) { handle_chain_x_x_1(r32(A_RCNT_VBL_ACK + 0x00), 4); } /* rcnt0 */
static void hleExc1_3_2(void) { handle_chain_1_x_2(0, 4); }

static void hleExc3_0_2_defint(void) {
    static const struct { uint8_t ev, irqbit; } tab[] = {
        { 3, 2 }, { 9, 9 }, { 2, 1 }, { 10, 10 }, { 11, 8 }, { 1, 0 },
        { 5, 4 }, { 6, 5 }, { 6, 6 } /* rcnt2 (bug) */, { 8, 7 }, { 4, 3 },
    };
    size_t i;
    for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
        if (irq_pending(1u << tab[i].irqbit)) DeliverEvent(0xf0000000u + tab[i].ev, 0x1000);
    ret_v0(0, 11 + 7 * 11 + 7 * 11 + 12);
}

static void hleExcPadCard1(void) {
    if (r32(A_PAD_IRQR_ENA)) {
        pad_poll(0, r32(A_PAD_INBUF + 0));
        pad_poll(1, r32(A_PAD_INBUF + 4));
        use_cycles(100);
        if (r32(A_PAD_DR_DST)) PAD_dr();
    }
    if (r32(A_PAD_ACK_VBL)) irq_ack(0);
    if (r32(A_CARD_IRQR_ENA)) card_vint_handler();
    ret_v0(0, 18);
}

static void hleExcPadCard2(void) { ret_v0(irq_pending(1), 15); }

typedef void (*hle_fn)(void);
static const struct { uint32_t addr; hle_fn fn; } chainfns[] = {
    { 0xbfc050a4, hleExc0_0_1 }, { 0xbfc04fbc, hleExc0_0_2 }, { 0xbfc0506c, hleExc0_1_1 },
    { 0xbfc04dec, hleExc0_1_2 }, { 0x1a00, hleExc0_2_2_syscall },
    { 0x19c8, hleExc1_0_1 }, { 0x18bc, hleExc1_0_2 }, { 0x1990, hleExc1_1_1 }, { 0x1858, hleExc1_1_2 },
    { 0x1958, hleExc1_2_1 }, { 0x17f4, hleExc1_2_2 }, { 0x1920, hleExc1_3_1 }, { 0x1794, hleExc1_3_2 },
    { 0x2458, hleExc3_0_2_defint }, { 0x49bc, hleExcPadCard1 }, { 0x4a4c, hleExcPadCard2 },
};

static hle_fn find_chainfn(uint32_t addr) {
    size_t i;
    for (i = 0; i < sizeof(chainfns) / sizeof(chainfns[0]); i++)
        if (PSX_PHYS(chainfns[i].addr) == PSX_PHYS(addr)) return chainfns[i].fn;
    return NULL;
}

/* A chain entry function: one of the kernel's own, or game code. */
static void chain_call(uint32_t addr) {
    hle_fn f = find_chainfn(addr);
    if (f) f();
    else psx_call(addr);
}

void bios_exception(void) {
    uint32_t tcb = cur_tcb(), chains, ptr, exit_ptr;
    int c, lim, i;

    if (exc_depth >= (int)(sizeof(exc_ctx) / sizeof(exc_ctx[0]))) {
        LOG_ONCE(5, "bios: nested exception ignored (depth %d)\n", exc_depth);
        return;
    }
    /* save the interrupted state in the current TCB, as the kernel does */
    for (i = 1; i < 32; i++)
        if (i != K0) w32(tcb + TCB_REG(i), R.r[i]);
    w32(tcb + TCB_LO, R.lo);
    w32(tcb + TCB_HI, R.hi);
    w32(tcb + TCB_EPC, cop0_read(C0_EPC));
    w32(tcb + TCB_SR, cop0_read(C0_SR));
    w32(tcb + TCB_CAUSE, cop0_read(C0_CAUSE));
    R.r[SP] = R.r[FP] = r32(A_EXC_SP);
    R.r[GP] = A_EXC_GP;
    use_cycles(46);

    if (setjmp(exc_ctx[exc_depth++]))
        return;  /* ReturnFromException restored the registers */

    /* the priority chains (always 4); an entry is { next, handler1, handler2 }: handler2 checks, handler1 runs
     * when handler2 returned nonzero */
    chains = r32(A_TT_ExCB);
    for (c = lim = 0; c < 4; c++) {
        for (ptr = r32(chains + (uint32_t)c * 8); ptr && lim < 100; ptr = r32(ptr)) {
            uint32_t h2 = r32(ptr + 8), h1;
            use_cycles(14);
            lim++;
            if (!h2) continue;
            chain_call(h2);
            h1 = r32(ptr + 4);
            if (R.r[V0] == 0 || h1 == 0) continue;
            chain_call(h1);
        }
    }

    /* return from exception: custom exit (HookEntryInt / SetCustomExitFromException) or default */
    use_cycles(23);
    exit_ptr = r32(A_EEXIT_PTR);
    if (exit_ptr != A_EEXIT_DEF) {
        /* jmp_buf: ra, sp, fp, s0-s7, gp; "returns" 1 at ra, as from setjmp */
        R.r[RA] = r32(exit_ptr + 0x00);
        R.r[SP] = r32(exit_ptr + 0x04);
        R.r[FP] = r32(exit_ptr + 0x08);
        for (i = 0; i < 8; i++) R.r[S0 + i] = r32(exit_ptr + 0x0c + (uint32_t)i * 4);
        R.r[GP] = r32(exit_ptr + 0x2c);
        R.r[V0] = 1;
        psx_call(R.r[RA]);
        LOG_ONCE(6, "bios: custom exception exit %08x returned without ReturnFromException\n", exit_ptr);
    }
    return_from_exception();
}

/* ---- syscall ---- */
void psx_syscall_hle(uint32_t pc) {
    /* The kernel runs a syscall as an exception: every register but v0 (EnterCriticalSection) comes back as it was. */
    uint32_t saved[32], hi = R.hi, lo = R.lo, sr = sr_get(), v0;
    memcpy(saved, R.r, sizeof(saved));
    v0 = R.r[V0];
    switch (R.r[A0]) {
    case 0: break;
    case 1: EnterCriticalSection(); v0 = R.r[V0]; break;
    case 2: sr_set(sr | 0x401u); break;  /* ExitCriticalSection */
    case 3: {                                                           /* ChangeThreadSubFunction */
        uint32_t pcb = r32(A_TT_PCB);
        if (r32(pcb) != R.r[A1])
            LOG_ONCE(7, "bios: thread switch to TCB %08x not supported (pc=%08x)\n", R.r[A1], pc);
        w32(pcb, R.r[A1]);
        break;
    }
    default: DeliverEvent(0xf0000010, 0x4000); break;
    }
    memcpy(R.r, saved, sizeof(saved));
    R.r[V0] = v0;
    R.hi = hi;
    R.lo = lo;
    use_cycles(30);
}


/* ---- threads (B0:0E OpenTh, 0F CloseTh, 10 ChangeTh), added for NFS5 ----
 * Semantics as PCSX-ReARMed's psxbios.c: a TCB in use has status 0x4000; OpenTh(func, sp, gp) takes the first free one
 * after TCB 0 (the boot thread) and returns 0xff000000 + its index; ChangeTh saves every register in the current TCB
 * (epc = ra, v0 = 1: ChangeTh returns 1 when the thread runs again), makes the new one current (PCB) and loads its
 * registers. The C side of each thread is a coroutine (psx_threads.c). */
static uint8_t th_live[BIOS_THREADS];   /* has a coroutine that can be resumed */

static uint32_t tcb_addr(uint32_t th) { return r32(A_TT_TCB) + th * TCB_SIZE; }
static uint32_t tcb_limit(void) {
    uint32_t n = r32(A_TT_TCB + 4) / TCB_SIZE;
    return n < BIOS_THREADS ? n : BIOS_THREADS;
}

static void bios_OpenTh(void) {
    uint32_t th, t, n = tcb_limit();
    for (th = 1; th < n; th++)
        if (r32(tcb_addr(th)) != 0x4000) break;
    if (th >= n) { R.r[V0] = 0xffffffffu; return; }
    t = tcb_addr(th);
    w32(t, 0x4000);
    w32(t + 4, 0x1000);
    w32(t + TCB_EPC, R.r[A0]);
    w32(t + TCB_REG(FP), R.r[A1]);
    w32(t + TCB_REG(SP), R.r[A1]);
    w32(t + TCB_REG(GP), R.r[A2]);
    th_live[th] = 0;
    R.r[V0] = 0xff000000u + th;
}

static void bios_CloseTh(void) {
    uint32_t th = R.r[A0] & 0xffff;
    if (th < tcb_limit()) w32(tcb_addr(th), 0x1000);
    R.r[V0] = 1;
}

static void th_save(uint32_t t) {
    for (int i = 1; i < 32; i++) w32(t + TCB_REG(i), R.r[i]);
    w32(t + TCB_HI, R.hi);
    w32(t + TCB_LO, R.lo);
    w32(t + TCB_EPC, R.r[RA]);
}

static void th_load(uint32_t t) {
    for (int i = 1; i < 32; i++) R.r[i] = r32(t + TCB_REG(i));
    R.hi = r32(t + TCB_HI);
    R.lo = r32(t + TCB_LO);
}

/* A new thread: its registers are loaded; run its function. A thread function that returns has nowhere to go (on the
 * console it jumps to whatever ra held): it is closed and the boot thread runs on. */
static void th_entry(int th) {
    uint32_t t = tcb_addr((uint32_t)th);
    psx_call(r32(t + TCB_EPC));
    fprintf(stderr, "bios: thread %d returned; closed\n", th);
    w32(t, 0x1000);
    th_live[th] = 0;
    w32(r32(A_TT_PCB), tcb_addr(0));
    th_load(tcb_addr(0));
    bios_thread_switch(th, 0, 0, th_entry);
    abort();   /* never switched to again: its TCB is closed */
}

static void bios_ChangeTh(void) {
    uint32_t th = R.r[A0] & 0xffff, pcb = r32(A_TT_PCB), cur_t = r32(pcb), cur, t;
    if (th >= tcb_limit() || r32(tcb_addr(th)) != 0x4000) { R.r[V0] = 0; return; }
    cur = (cur_t - tcb_addr(0)) / TCB_SIZE;
    R.r[V0] = 1;
    t = tcb_addr(th);
    if (t == cur_t) return;
    if (cur >= BIOS_THREADS) { LOG_ONCE(8, "bios: ChangeTh from an unknown TCB %08x\n", cur_t); return; }
    /* Called inside an interrupt handler (NFS5's loader thread yields from the DrawSync callback), the kernel abandons
     * the handler: the other thread runs now, and this thread later resumes from its TCB (the context the interrupt
     * saved; the game copies it aside first and puts it back before switching here again). */
    const int depth = exc_depth, in_exc = cpu_in_exception();
    jmp_buf ctx[sizeof exc_ctx / sizeof exc_ctx[0]];
    if (depth) memcpy(ctx, exc_ctx, sizeof ctx);
    th_save(cur_t);
    w32(pcb, t);
    th_load(t);
    int fresh = !th_live[th];
    th_live[th] = 1;
    th_live[cur] = 1;
    exc_depth = 0;
    cpu_set_in_exception(0);
    bios_thread_switch((int)cur, (int)th, fresh, th_entry);
    /* running again: whoever switched here loaded this thread's registers (v0 = 1, ra = epc) */
    if (depth) {
        /* drop the handler's frames: return from the outermost exception with the registers in this thread's TCB */
        memcpy(exc_ctx, ctx, sizeof ctx);
        exc_depth = 1;
        cpu_set_in_exception(in_exc);
        return_from_exception();
    }
}

/* ---- string, memory and stdio functions (A0:10-2F, A0:3F, B0:3D/3F), added for NFS II ----
 * Semantics as PCSX-ReARMed's psxbios.c (and psx-spx "Kernel (BIOS)"), including the argument registers the kernel
 * leaves advanced (a0/a1/v1), since compiled code may read them after the call. */
static void bios_atoi(void) {
    uint32_t p = R.r[A0];
    int32_t n = 0, neg = 0;
    for (;; p++) {
        uint32_t c = r8(p);
        if (c == ' ' || c == '\t') continue;
        if (c == '-') { neg = 1; p++; } else if (c == '+') p++;
        break;
    }
    for (uint32_t c; (c = r8(p)) >= '0' && c <= '9'; p++) n = n * 10 + (int32_t)(c - '0');
    R.r[V0] = (uint32_t)(neg ? -n : n);
}
static void bios_setjmp(void) {  /* SaveState: ra, sp, fp, s0-s7, gp; returns 0. longjmp (A0:14) is not wired. */
    uint32_t b = R.r[A0];
    int i;
    w32(b, R.r[31]); w32(b + 4, R.r[29]); w32(b + 8, R.r[30]);
    for (i = 0; i < 8; i++) w32(b + 12 + i * 4, R.r[16 + i]);
    w32(b + 44, R.r[28]);
    ret_v0(0, 15);
}
static void bios_strcat(void) {
    uint32_t p0 = R.r[A0], p1 = R.r[A1], v;
    if (!p0 || !p1) { ret_v0(0, 6); return; }
    while (r8(p0)) p0++;
    for (; (v = r8(p1)); p0++, p1++) w8(p0, v);
    w8(p0, 0);
    R.r[A1] = p1;
    ret_v0(R.r[A0], 22);
}
static void bios_strcmp_n(int bounded) {
    uint32_t a = R.r[A0], b = R.r[A1];
    int32_t n = bounded ? (int32_t)R.r[A2] : 0x7fffffff, k = 0;
    if (!a || !b) { R.r[V0] = !a && !b ? 0 : !a ? 0xffffffffu : 1; return; }
    for (; k < n; k++) {
        uint32_t c1 = r8(a + k), c2 = r8(b + k);
        if (c1 != c2) { R.r[V0] = (uint32_t)((int32_t)(int8_t)c1 - (int32_t)(int8_t)c2); break; }
        if (!c1) { R.r[V0] = 0; break; }
    }
    if (k == n) R.r[V0] = 0;
    R.r[3] = (uint32_t)k;
    R.r[A0] = a + (uint32_t)k;
    R.r[A1] = b + (uint32_t)k;
}
static void bios_strcmp(void) { bios_strcmp_n(0); }
static void bios_strncmp(void) { bios_strcmp_n(1); }
static void bios_strcpy(void) {
    uint32_t p0 = R.r[A0], p1 = R.r[A1], v;
    if (!p0 || !p1) { R.r[V0] = 0; return; }
    for (; (v = r8(p1)); p0++, p1++) w8(p0, v);
    w8(p0, 0);
    R.r[V0] = R.r[A0];
}
static void bios_strncpy(void) {
    uint32_t p0 = R.r[A0], p1 = R.r[A1];
    int32_t n = (int32_t)R.r[A2], i;
    if (!p0 || !p1) { R.r[V0] = 0; return; }
    for (i = 0; i < n; i++) {
        uint32_t v = r8(p1 + (uint32_t)i);
        w8(p0 + (uint32_t)i, v);
        if (!v) { while (++i < n) w8(p0 + (uint32_t)i, 0); break; }
    }
    R.r[V0] = R.r[A0];
}
static void bios_strlen(void) {
    uint32_t p = R.r[A0], n = 0;
    if (p) while (r8(p + n)) n++;
    R.r[V0] = n;
}
/* A0:1c index / A0:1e strchr, A0:1d rindex / A0:1f strrchr (PCSX-ReARMed psxBios_index/rindex). */
static void bios_index_n(int last) {
    uint32_t p = R.r[A0], c = R.r[A1] & 0xff, found = 0, v;
    if (p) for (;; p++) {
        v = r8(p);
        if (v == c) { found = p; if (!last) break; }
        if (!v) break;
    }
    R.r[V0] = found;
}
static void bios_index(void) { bios_index_n(0); }
static void bios_rindex(void) { bios_index_n(1); }
/* A0:24 strstr (PCSX-ReARMed psxBios_strstr): first occurrence of a1 in a0, or 0. */
static void bios_strstr(void) {
    uint32_t s = R.r[A0], f = R.r[A1], k;
    R.r[V0] = 0;
    if (!s || !f) return;
    for (;; s++) {
        for (k = 0; r8(f + k) && r8(s + k) == r8(f + k); k++) ;
        if (!r8(f + k)) { R.r[V0] = s; return; }
        if (!r8(s)) return;
    }
}
static void bios_toupper(void) {
    int32_t c = (int8_t)(R.r[A0] & 0xff);
    if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    R.r[V0] = (uint32_t)c;
}
static void bios_tolower(void) {
    int32_t c = (int8_t)(R.r[A0] & 0xff);
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    R.r[V0] = (uint32_t)c;
}
static void bios_bzero(void) {
    uint32_t d = R.r[A0], n = R.r[A1], i;
    if (!d || (int32_t)n <= 0) { ret_v0(0, 6); return; }
    for (i = 0; i < n; i++) w8(d + i, 0);
    R.r[A0] = d + n; R.r[A1] = 0;
    ret_v0(d, n * 4 + 5);
}
static void bios_memcpy(void) {
    uint32_t d = R.r[A0], s = R.r[A1], n = R.r[A2], i;
    if (!d) { ret_v0(0, 4); return; }
    R.r[3] = d;
    if ((int32_t)n > 0) {
        for (i = 0; i < n; i++) w8(d + i, r8(s + i));
        R.r[A0] = d + n; R.r[A1] = s + n; R.r[A2] = 0;
    } else n = 0;
    ret_v0(d, n * 6 + 5);
}
static void bios_memset(void) {
    uint32_t d = R.r[A0], v = R.r[A1], n = R.r[A2], i;
    if (!d || (int32_t)n <= 0) { ret_v0(0, 6); return; }
    for (i = 0; i < n; i++) w8(d + i, v & 0xff);
    R.r[A0] = d + n; R.r[A2] = 0;
    ret_v0(d, n * 4 + 5);
}
static void bios_memchr(void) {
    uint32_t p = R.r[A0], n = R.r[A2], i;
    R.r[V0] = 0;
    if (!p || n > 0x7FFFFFFFu) return;
    for (i = 0; i < n; i++)
        if ((int8_t)r8(p + i) == (int8_t)R.r[A1]) { R.r[V0] = p + i; return; }
}
static void bios_rand(void) {
    uint32_t s = r32(A_RND_SEED) * 1103515245u + 12345u;
    w32(A_RND_SEED, s);
    R.r[3] = s;
    ret_v0((s >> 16) & 0x7fff, 12 + 37);
}
/* printf: the game's debug text goes to the log. %d %i %u %x %X %o %c %s %p with flags, width and precision. */
static void bios_printf(void) {
    char fmt[512], out[1024], spec[32], arg[256];
    uint32_t args[16];
    int na = 0, o = 0, i;
    read_str(R.r[A0], fmt, sizeof fmt);
    args[0] = R.r[A1]; args[1] = R.r[A2]; args[2] = R.r[A3];
    for (i = 3; i < 16; i++) args[i] = r32(R.r[29] + 16 + (uint32_t)(i - 3) * 4);
    for (const char *f = fmt; *f && o < (int)sizeof out - 1; f++) {
        if (*f != '%') { out[o++] = *f; continue; }
        int k = 0;
        spec[k++] = '%';
        f++;
        while (*f && strchr("-+ #0123456789.l", *f) && k < 28) { if (*f != 'l') spec[k++] = *f; f++; }
        if (!*f) break;
        if (*f == '%') { out[o++] = '%'; continue; }
        uint32_t v = na < 16 ? args[na++] : 0;
        if (*f == 's') { char str[200]; read_str(v, str, sizeof str); spec[k++] = 's'; spec[k] = 0; snprintf(arg, sizeof arg, spec, str); }
        else if (strchr("diuxXoc", *f)) { spec[k++] = *f; spec[k] = 0; snprintf(arg, sizeof arg, spec, (int)v); }
        else if (*f == 'p') snprintf(arg, sizeof arg, "%08x", v);
        else { arg[0] = 0; }
        o += snprintf(out + o, sizeof out - (size_t)o, "%s", arg);
        if (o >= (int)sizeof out) o = (int)sizeof out - 1;
    }
    out[o] = 0;
    fputs(out, stderr);
    R.r[V0] = (uint32_t)o;
}
static void bios_putchar(void) { fputc((int)(R.r[A0] & 0xff), stderr); R.r[V0] = R.r[A0] & 0xff; }
static void bios_puts(void) { char s[512]; read_str(R.r[A0], s, sizeof s); fprintf(stderr, "%s\n", s); R.r[V0] = 1; }

/* Card files: rename (B0:44), delete (B0:45), undelete (B0:46) on "bu00:" / "bu10:". Delete frees every frame of the
 * file's chain (status 0xA1..0xA3, as the kernel does), undelete takes them back (0x51..0x53). */
static int card_find(int port, const char *name, int st_hi) {
    int i;
    if (port < 0 || !card_img[port]) return -1;
    for (i = 1; i < 16; i++) {
        const uint8_t *f = card_img[port] + 128 * i;
        if ((f[0] & 0xF0) == st_hi && (f[0] & 0x0F) == 1 && !strncmp((const char *)f + 0xa, name, 20)) return i;
    }
    return -1;
}
static void card_chain_status(int port, int first, int st_hi) {
    int i = first, guard = 0;
    while (i >= 1 && i < 16 && guard++ < 15) {
        uint8_t *f = card_img[port] + 128 * i;
        f[0] = (uint8_t)(st_hi | (f[0] & 0x0F));
        f[127] = frame_xor(f);
        i = f[8] == 0xff ? -1 : f[8] + 1;
    }
    card_save(port, 128, 128 * 15);
}
static void bios_rename(void) {
    char a[64], b[64];
    int pa, pb, i;
    read_str(R.r[A0], a, sizeof a);
    read_str(R.r[A1], b, sizeof b);
    pa = name_port(a); pb = name_port(b);
    R.r[V0] = 0;
    if (pa < 0 || pa != pb || strlen(a) < 6 || strlen(b) < 6 || card_find(pb, b + 5, 0x50) >= 0) return;
    i = card_find(pa, a + 5, 0x50);
    if (i < 0) return;
    uint8_t *f = card_img[pa] + 128 * i;
    memset(f + 0xa, 0, 20);
    memcpy(f + 0xa, b + 5, strnlen(b + 5, 20));
    f[127] = frame_xor(f);
    card_save(pa, 128 * (uint32_t)i, 128);
    R.r[V0] = 1;
}
static void card_delete(int undelete) {
    char a[64];
    int p, i;
    read_str(R.r[A0], a, sizeof a);
    p = name_port(a);
    R.r[V0] = 0;
    if (p < 0 || strlen(a) < 6) return;
    i = card_find(p, a + 5, undelete ? 0xA0 : 0x50);
    if (i < 0) return;
    card_chain_status(p, i, undelete ? 0x50 : 0xA0);
    R.r[V0] = 1;
}
static void bios_delete(void) { card_delete(0); }
static void bios_undelete(void) { card_delete(1); }

static void bios_GetC0Table(void) { ret_v0(A_C0_TABLE, 3); }   /* B0:56 */
static void bios_GetB0Table(void) { ret_v0(A_B0_TABLE, 3); }   /* B0:57 */

/* ---- dispatch ---- */
static hle_fn tabA[256], tabB[256], tabC[128];

static void setup_tables(void) {
    memset(tabA, 0, sizeof(tabA));
    memset(tabB, 0, sizeof(tabB));
    memset(tabC, 0, sizeof(tabC));
    tabA[0x10] = tabA[0x11] = bios_atoi;
    tabA[0x13] = bios_setjmp;
    tabA[0x15] = bios_strcat;
    tabA[0x17] = bios_strcmp;
    tabA[0x18] = bios_strncmp;
    tabA[0x19] = bios_strcpy;
    tabA[0x1a] = bios_strncpy;
    tabA[0x1b] = bios_strlen;
    tabA[0x1c] = tabA[0x1e] = bios_index;
    tabA[0x1d] = tabA[0x1f] = bios_rindex;
    tabA[0x24] = bios_strstr;
    tabA[0x25] = bios_toupper;
    tabA[0x26] = bios_tolower;
    tabA[0x28] = bios_bzero;
    tabA[0x2a] = bios_memcpy;
    tabA[0x2b] = bios_memset;
    tabA[0x2e] = bios_memchr;
    tabA[0x2f] = bios_rand;
    tabA[0x3f] = bios_printf;
    tabA[0x33] = bios_malloc;
    tabA[0x34] = bios_free;
    tabA[0x37] = bios_calloc;
    tabA[0x38] = bios_realloc;
    tabA[0x39] = bios_InitHeap;
    tabA[0x44] = bios_FlushCache;
    tabA[0x49] = bios_GPU_cw;
    tabA[0x55] = tabA[0x70] = bios_bu_init;
    tabA[0x54] = tabA[0x71] = bios_CdInit;
    tabA[0x56] = tabA[0x72] = bios_CdRemove;
    tabA[0x90] = hleExc0_1_2;
    tabA[0x91] = hleExc0_0_2;
    tabA[0x92] = hleExc0_1_1;
    tabA[0x93] = hleExc0_0_1;
    tabA[0xab] = bios_card_info;
    tabA[0xac] = bios_card_load_dir;

    tabB[0x07] = bios_DeliverEvent;
    tabB[0x08] = bios_OpenEvent;
    tabB[0x09] = bios_CloseEvent;
    tabB[0x0a] = bios_WaitEvent;
    tabB[0x0b] = bios_TestEvent;
    tabB[0x0c] = bios_EnableEvent;
    tabB[0x0d] = bios_DisableEvent;
    tabB[0x0e] = bios_OpenTh;
    tabB[0x0f] = bios_CloseTh;
    tabB[0x10] = bios_ChangeTh;
    tabB[0x12] = bios_InitPAD;
    tabB[0x13] = bios_StartPAD;
    tabB[0x14] = bios_StopPAD;
    tabB[0x15] = bios_PAD_init;
    tabB[0x16] = bios_PAD_dr;
    tabB[0x17] = bios_ReturnFromException;
    tabB[0x18] = bios_ResetEntryInt;
    tabB[0x19] = bios_HookEntryInt;
    tabB[0x20] = bios_UnDeliverEvent;
    tabB[0x32] = bios_open;
    tabB[0x33] = bios_lseek;
    tabB[0x34] = bios_read;
    tabB[0x35] = bios_write;
    tabB[0x36] = bios_close;
    tabB[0x38] = bios_exit;
    tabB[0x3d] = bios_putchar;
    tabB[0x3f] = bios_puts;
    tabB[0x41] = bios_format;
    tabB[0x44] = bios_rename;
    tabB[0x45] = bios_delete;
    tabB[0x46] = bios_undelete;
    tabB[0x42] = bios_firstfile;
    tabB[0x43] = bios_nextfile;
    tabB[0x47] = bios_AddDrv;
    tabB[0x48] = bios_DelDrv;
    tabB[0x4a] = bios_InitCARD;
    tabB[0x4b] = bios_StartCARD;
    tabB[0x4c] = bios_StopCARD;
    tabB[0x4e] = bios_card_write_sector;
    tabB[0x4f] = bios_card_read_sector;
    tabB[0x50] = bios_new_card;
    tabB[0x56] = bios_GetC0Table;
    tabB[0x57] = bios_GetB0Table;
    tabB[0x5b] = bios_ChangeClearPad;

    tabC[0x02] = bios_SysEnqIntRP;
    tabC[0x03] = bios_SysDeqIntRP;
    tabC[0x0a] = bios_ChangeClearRCnt;
    tabC[0x19] = bios_ioabort;
}

static void run_fn(int vec, uint32_t fn, hle_fn f) {
    static const char names[3] = { 'A', 'B', 'C' };
    static int trace = -1;
    if (trace < 0) trace = getenv("NFSC_TRACE_BIOS") != NULL;
    if (trace) fprintf(stderr, "bios: %c0:%02x a0 %08x a1 %08x ra %08x\n", names[vec], fn, R.r[4], R.r[5], R.r[31]);
    if (!f) {
        if (!logged_unimpl[vec][fn]) {
            logged_unimpl[vec][fn] = 1;
            fprintf(stderr, "bios: unimplemented %c0:%02x\n", names[vec], fn);
        }
        R.r[V0] = 0;
        return;
    }
    f();
}

void psx_bios_call(uint32_t vector) {
    uint32_t fn = R.r[T1] & 0xff, entry;
    use_cycles(4 + 7);
    switch (PSX_PHYS(vector)) {
    case 0xA0:
        entry = r32(A_A0_TABLE + fn * 4);
        if (fn < 192 && entry != A_A0_TRAPS + fn * 4) { softcall(entry); return; }  /* patched by the game */
        run_fn(0, fn, tabA[fn]);
        break;
    case 0xB0:
        entry = r32(A_B0_TABLE + fn * 4);
        if (entry != (fn == 0x5b ? A_B0_5B_TRAP : A_B0_TRAPS + fn * 4)) { softcall(entry); return; }
        run_fn(1, fn, tabB[fn]);
        break;
    case 0xC0:
        entry = r32(A_C0_TABLE + fn * 4);
        if (fn < 128 && entry != A_C0_TRAPS + fn * 4 && !(fn == 6 && entry == A_EXCEPTION)) {
            softcall(entry);
            return;
        }
        run_fn(2, fn, fn < 128 ? tabC[fn] : NULL);
        break;
    default:
        fprintf(stderr, "bios: bad vector %08x\n", vector);
        break;
    }
}

int bios_dispatch_kernel(uint32_t addr) {
    uint32_t p = PSX_PHYS(addr);
    hle_fn f = find_chainfn(addr);
    if (f) { f(); return 1; }
    if (p >= A_A0_TRAPS && p < A_A0_TRAPS + 256 * 4 && !(p & 3)) {
        run_fn(0, (p - A_A0_TRAPS) / 4, tabA[(p - A_A0_TRAPS) / 4]);
        return 1;
    }
    if (p >= A_B0_TRAPS && p < A_B0_TRAPS + 256 * 4 && !(p & 3)) {
        run_fn(1, (p - A_B0_TRAPS) / 4, tabB[(p - A_B0_TRAPS) / 4]);
        return 1;
    }
    if (p == A_B0_5B_TRAP) { run_fn(1, 0x5b, tabB[0x5b]); return 1; }
    if (p >= A_C0_TRAPS && p < A_C0_TRAPS + 128 * 4 && !(p & 3)) {
        run_fn(2, (p - A_C0_TRAPS) / 4, tabC[(p - A_C0_TRAPS) / 4]);
        return 1;
    }
    switch (p) {
    case A_SYSCALL: psx_syscall_hle(addr); return 1;
    case 0x4b70: return 1;                                              /* setPadOutputBuf: jr ra */
    case 0x4c54: R.r[T6] = 1; w32(A_PAD_IRQR_ENA, 1); return 1;
    case 0x4c64: w32(A_PAD_IRQR_ENA, 0); return 1;
    default: return 0;
    }
}

/* ---- boot ---- */
void bios_init(void) {
    uint32_t i;

    setup_tables();
    memset(FDesc, 0, sizeof(FDesc));
    memset(ffile, 0, sizeof(ffile));
    memset(logged_unimpl, 0, sizeof(logged_unimpl));
    memset(logged_misc, 0, sizeof(logged_misc));
    nfile = 0;
    card_io_delay = 0;
    exc_depth = 0;

    /* The kernel area (below the boot exe at 0x10000) holds only what this file puts there. */
    memset(psx_ram, 0, 0x10000);

    /* "garbage area" at 0: some games read it through null pointers */
    w32(0x0000, 0x00000003);
    w32(0x0004, 0x275a0000 + A_EXCEPTION);  /* addiu $k0, $k0, 0xc80 */
    w32(0x0008, 0x03400008);                /* jr $k0 */
    w32(0x0060, 0x00000002);                /* RAM size (MB) */
    w32(0x0068, 0x000000ff);
    w32(0x0080, 0x3c1a0000);                /* exception vector: lui $k0, 0 */
    w32(0x0084, 0x275a0000 + A_EXCEPTION);  /* addiu $k0, $k0, 0xc80 */
    w32(0x0088, 0x03400008);                /* jr $k0 */

    setup_tt(4, 16, 0x801fff00);
    DeliverEvent(0xf0000003, 0x0010);

    w32(0x6ee0, 0x0000eff0);  /* DCB */
    memcpy(psx_ram + 0xeff0, "bu", 3);

    /* default exception handler chains */
    write_chain(0x91e0, 0x91d0, 0xbfc050a4, 0xbfc04fbc);  /* chain0.e0 */
    write_chain(0x91d0, 0x6da8, 0xbfc0506c, 0xbfc04dec);  /* chain0.e1 */
    write_chain(0x6da8, 0, 0, 0x1a00);                    /* chain0.e2 */
    write_chain(0x6d88, 0x6d78, 0x19c8, 0x18bc);          /* chain1.e0 */
    write_chain(0x6d78, 0x6d68, 0x1990, 0x1858);          /* chain1.e1 */
    write_chain(0x6d68, 0x6d58, 0x1958, 0x17f4);          /* chain1.e2 */
    write_chain(0x6d58, 0, 0x1920, 0x1794);               /* chain1.e3 */
    write_chain(0x6d98, 0, 0, 0x2458);                    /* chain3.e0 */

    /* syscall stub (real code: the CPU side may run it) */
    w32(A_SYSCALL + 0, 0x0000000c);  /* syscall 0 */
    w32(A_SYSCALL + 4, 0x03e00008);  /* jr $ra */
    w32(A_SYSCALL + 8, 0x00000000);

    /* start of the exception handler as some games inspect or patch it */
    w32(A_EXCEPTION + 0x10, 0x8c1a0108);  /* lw $k0, (0x108)  PCB */
    w32(A_EXCEPTION + 0x18, 0x8f5a0000);  /* lw $k0, ($k0)    TCB */
    w32(A_EXCEPTION + 0x20, 0x275a0008);  /* addiu $k0, $k0, 8 */
    w32(A_EXCEPTION + 0x24, 0xaf5f007c);  /* sw $ra, 0x7c($k0) */
    w32(A_EXCEPTION + 0x28, 0xaf410004);  /* sw $at, 0x04($k0) */
    w32(A_EXCEPTION + 0x2c, 0xaf420008);  /* sw $v0, 0x08($k0) */
    w32(A_EXCEPTION + 0x30, 0xaf43000c);  /* sw $v1, 0x0c($k0) */
    w32(A_EXCEPTION + 0x60, 0x40037000);  /* mfc0 $v1, EPC */
    w32(A_EXCEPTION + 0x64, 0x40026800);  /* mfc0 $v0, Cause */
    w32(A_EXCEPTION + 0x6c, 0xaf430080);  /* sw $v1, 0x80($k0) */

    /* A0/B0/C0 jump tables point at per-function trap addresses: a game that patches a table entry gets its own
     * function called (psx_bios_call), and code that reads an entry and jumps there reaches
     * bios_dispatch_kernel(). */
    for (i = 0; i < 256; i++) w32(A_A0_TABLE + i * 4, A_A0_TRAPS + i * 4);
    for (i = 0; i < 256; i++) w32(A_B0_TABLE + i * 4, A_B0_TRAPS + i * 4);
    w32(A_B0_TABLE + 0x5b * 4, A_B0_5B_TRAP);
    for (i = 0; i < 128; i++) w32(A_C0_TABLE + i * 4, A_C0_TRAPS + i * 4);
    w32(A_C0_TABLE + 6 * 4, A_EXCEPTION);

    /* B(5Bh) neighbours that games call or patch at fixed offsets (nocash) */
    w32(0x4b70, 0x03e00008);                   /* jr $ra  (setPadOutputBuf) */
    w32(0x4c54, 0x240e0001);                   /* li $t6, 1 */
    w32(0x4c58, 0x03e00008);                   /* jr $ra */
    w32(0x4c5c, 0xac0e0000 + A_PAD_IRQR_ENA);  /* sw $t6, pad_enable */
    w32(0x4c64, 0x03e00008);                   /* jr $ra */
    w32(0x4c68, 0xac000000 + A_PAD_IRQR_ENA);  /* sw $0, pad_enable */

    w32(A_EEXIT_PTR, A_EEXIT_DEF);
    w32(A_EXC_SP, A_EXC_STACK);
    for (i = 0; i < 4; i++) w32(A_RCNT_VBL_ACK + i * 4, 1);
    w32(A_RND_SEED, 0x24040001);
}
