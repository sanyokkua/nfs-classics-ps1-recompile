/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* MIPS R3000A interpreter: the fallback for code the recompiler did not find, and the reference the recompiled code
 * is tested against (../tests/recomp_test.py). Implements branch delay slots and load delay slots as on hardware. */
#include "psx_rec.h"
#include <stdio.h>
#include <stdlib.h>

static void bad_insn(uint32_t pc, uint32_t w) {
    if (getenv("PSX_TRACE_BAD")) fprintf(stderr, "interp: invalid instruction %08x at %08x\n", w, pc);
}

int psx_interp_status;

/* Look up a recompiled function (binary search over the generated tables). */
__attribute__((weak)) const psx_ovl_desc psx_ovl_list[1];
__attribute__((weak)) const psx_ovl_entry psx_ovl_table[1];
__attribute__((weak)) const unsigned psx_ovl_count = 0;

static inline uint32_t ram_word(uint32_t a) { uint32_t v; memcpy(&v, psx_ram + (a & 0x1FFFFCu), 4); return v; }

void (*psx_find_func(uint32_t a))(void) {
    unsigned lo = 0, hi = psx_func_count;
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        if (psx_func_table[m].addr == a) return psx_func_table[m].fn;
        if (psx_func_table[m].addr < a) lo = m + 1; else hi = m;
    }
    if (!psx_ovl_count) return 0;
    lo = 0; hi = psx_ovl_count;
    while (lo < hi) {   /* first entry at a */
        unsigned m = (lo + hi) / 2;
        if (psx_ovl_table[m].addr < a) lo = m + 1; else hi = m;
    }
    for (; lo < psx_ovl_count && psx_ovl_table[lo].addr == a; lo++) {
        const psx_ovl_entry *e = &psx_ovl_table[lo];
        const psx_ovl_desc *d = &psx_ovl_list[e->ovl];
        if (ram_word(d->a0) == d->w0 && ram_word(d->a1) == d->w1 && ram_word(a) == e->first) return e->fn;
    }
    return 0;
}
#define find_func psx_find_func

static inline int32_t sx16(uint32_t v) { return (int16_t)(v & 0xFFFF); }

void psx_interpret(uint32_t pc, int pure, int64_t budget) {
    const uint32_t exit_ra = R.r[31];
    uint32_t next = pc + 4;
    int ld_reg = 0; uint32_t ld_val = 0;      /* load that lands after the next instruction */
    psx_interp_status = 0;
    for (;;) {
        if (budget-- <= 0) { psx_interp_status = 1; return; }
        if (PSX_IS_BIOS_VECTOR(PSX_PHYS(pc))) {
            /* Kernel call: the HLE BIOS runs it and "returns" to ra. */
            if (ld_reg) { R.r[ld_reg] = ld_val; ld_reg = 0; }
            psx_bios_call(PSX_PHYS(pc));
            pc = R.r[31]; next = pc + 4;
            if (pc == exit_ra) { R.pc = pc; return; }
            continue;
        }
        uint32_t w = psx_r32(pc);
        uint32_t op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31;
        uint32_t sa = (w >> 6) & 31, fn = w & 63, imm = w & 0xFFFF;
        uint32_t s = R.r[rs], t = R.r[rt];
        uint32_t cur = pc;
        pc = next; next = pc + 4;
        int wr = 0; uint32_t wv = 0;          /* register write by this instruction */
        int nl_reg = 0; uint32_t nl_val = 0;  /* new pending load */
        int jumped = 0; uint32_t jtarget = 0;
        R.cycles += 1;
#define W(r, v) do { wr = (r); wv = (v); } while (0)
#define JUMP(a) do { next = (a); jumped = 1; jtarget = (a); } while (0)
        switch (op) {
        case 0:
            switch (fn) {
            case 0: W(rd, t << sa); break;
            case 2: W(rd, t >> sa); break;
            case 3: W(rd, (uint32_t)((int32_t)t >> sa)); break;
            case 4: W(rd, t << (s & 31)); break;
            case 6: W(rd, t >> (s & 31)); break;
            case 7: W(rd, (uint32_t)((int32_t)t >> (s & 31))); break;
            case 8: JUMP(s); break;
            case 9: W(rd, cur + 8); JUMP(s); break;
            case 12: R.pc = cur; psx_syscall(cur); break;
            case 13: R.pc = cur; psx_break(cur); break;
            case 16: W(rd, R.hi); break;
            case 17: R.hi = s; break;
            case 18: W(rd, R.lo); break;
            case 19: R.lo = s; break;
            case 24: { int64_t m = (int64_t)(int32_t)s * (int32_t)t; R.lo = (uint32_t)m; R.hi = (uint32_t)(m >> 32); } break;
            case 25: { uint64_t m = (uint64_t)s * t; R.lo = (uint32_t)m; R.hi = (uint32_t)(m >> 32); } break;
            case 26: psx_div(s, t); break;
            case 27: psx_divu(s, t); break;
            case 32: case 33: W(rd, s + t); break;
            case 34: case 35: W(rd, s - t); break;
            case 36: W(rd, s & t); break;
            case 37: W(rd, s | t); break;
            case 38: W(rd, s ^ t); break;
            case 39: W(rd, ~(s | t)); break;
            case 42: W(rd, (int32_t)s < (int32_t)t); break;
            case 43: W(rd, s < t); break;
            default:
                if (fn >= 0x30 && fn <= 0x36) { R.pc = cur; psx_break(cur); break; }
                bad_insn(cur, w); psx_interp_status = 2; return;
            }
            break;
        case 1: {
            int link = (rt & 0x1E) == 0x10;
            int c = (rt & 1) ? (int32_t)s >= 0 : (int32_t)s < 0;
            if (link) W(31, cur + 8);
            if (c) JUMP(cur + 4 + (sx16(imm) << 2));
            break;
        }
        case 2: JUMP(((cur + 4) & 0xF0000000u) | ((w & 0x3FFFFFF) << 2)); break;
        case 3: W(31, cur + 8); JUMP(((cur + 4) & 0xF0000000u) | ((w & 0x3FFFFFF) << 2)); break;
        case 4: if (s == t) JUMP(cur + 4 + (sx16(imm) << 2)); break;
        case 5: if (s != t) JUMP(cur + 4 + (sx16(imm) << 2)); break;
        case 6: if ((int32_t)s <= 0) JUMP(cur + 4 + (sx16(imm) << 2)); break;
        case 7: if ((int32_t)s > 0) JUMP(cur + 4 + (sx16(imm) << 2)); break;
        case 8: case 9: W(rt, s + (uint32_t)sx16(imm)); break;
        case 10: W(rt, (int32_t)s < sx16(imm)); break;
        case 11: W(rt, s < (uint32_t)sx16(imm)); break;
        case 12: W(rt, s & imm); break;
        case 13: W(rt, s | imm); break;
        case 14: W(rt, s ^ imm); break;
        case 15: W(rt, imm << 16); break;
        case 16:
            if (rs == 0) W(rt, cop0_read(rd));
            else if (rs == 4) cop0_write(rd, t);
            else if (rs == 16 && fn == 16) cop0_rfe();
            else { bad_insn(cur, w); psx_interp_status = 2; return; }
            break;
        case 18:
            if (rs & 16) gte_command(w & 0x1FFFFFF);
            else if (rs == 0) W(rt, gte_read_data(rd));
            else if (rs == 2) W(rt, gte_read_ctrl(rd));
            else if (rs == 4) gte_write_data(rd, t);
            else if (rs == 6) gte_write_ctrl(rd, t);
            else { bad_insn(cur, w); psx_interp_status = 2; return; }
            break;
        case 32: nl_reg = rt; nl_val = (uint32_t)(int8_t)psx_r8(s + sx16(imm)); break;
        case 33: nl_reg = rt; nl_val = (uint32_t)(int16_t)psx_r16(s + sx16(imm)); break;
        case 35: nl_reg = rt; nl_val = psx_r32(s + sx16(imm)); break;
        case 36: nl_reg = rt; nl_val = psx_r8(s + sx16(imm)); break;
        case 37: nl_reg = rt; nl_val = psx_r16(s + sx16(imm)); break;
        case 34: case 38: {
            /* lwl/lwr merge with a load still in flight to the same register */
            uint32_t base = (ld_reg == (int)rt) ? ld_val : t;
            nl_reg = rt;
            nl_val = op == 34 ? psx_lwl(s + sx16(imm), base) : psx_lwr(s + sx16(imm), base);
            break;
        }
        case 40: psx_w8(s + sx16(imm), t); break;
        case 41: psx_w16(s + sx16(imm), t); break;
        case 42: psx_swl(s + sx16(imm), t); break;
        case 43: psx_w32(s + sx16(imm), t); break;
        case 46: psx_swr(s + sx16(imm), t); break;
        case 50: gte_write_data(rt, psx_r32(s + sx16(imm))); break;
        case 58: psx_w32(s + sx16(imm), gte_read_data(rt)); break;
        default: bad_insn(cur, w); psx_interp_status = 2; return;
        }
#undef W
#undef JUMP
        /* The load from the previous instruction lands now, unless this instruction wrote the same register. */
        if (ld_reg && ld_reg != wr) R.r[ld_reg] = ld_val;
        if (wr) R.r[wr] = wv;
        ld_reg = nl_reg; ld_val = nl_val;
        R.r[0] = 0;
        if (jumped) {
            /* Execute the delay slot by continuing the loop; then decide on the jump target. */
            (void)jtarget;
        }
        /* Leaving: pc now holds the instruction to run next. A jump back to the entry ra with the entry sp means the
         * function returned; it happens after the delay slot ran, i.e. when pc == exit_ra here. */
        if (pc == exit_ra && cur != pc - 4) {
            if (ld_reg) R.r[ld_reg] = ld_val;
            R.pc = pc;
            return;
        }
        /* Calls into recompiled code (not in pure mode): a jal/jalr target with a function, entered after the delay
         * slot ran. */
        if (!pure && cur + 4 != pc) {
            void (*f)(void) = find_func(pc);
            uint32_t ret = R.r[31];
            if (f && ret == cur + 4 && pc != ret) {
                /* cur was the delay slot of a jal: next instruction would be the callee's first */
                if (ld_reg) { R.r[ld_reg] = ld_val; ld_reg = 0; }
                f();
                pc = ret; next = pc + 4;
            }
        }
    }
}
