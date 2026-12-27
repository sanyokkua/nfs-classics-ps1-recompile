#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""psxrecomp.py: statically recompile a PlayStation (MIPS R3000A) PS-X EXE into C.

    psxrecomp.py <exe> <config.json> <outdir> [--report]

Overlays (config "overlays": [{"file": "FRONT.BIN", "base": "80010008"}]): code files the game loads from the disc into
a region of the executable that is zero-filled on disc. Each is read from the executable's folder and placed into the
image at its base before analysis, so its functions are recompiled like the executable's own. Only a region of zeros may
take an overlay.
Swapped overlays ({"file": "INGAME.BIN", "base": "80013000", "swapped": true}): code files loaded outside the
executable's image that share load addresses with each other (a game may have a dozen, header included, at a few bases). Each is
analysed together with the executable, its functions are emitted as f_<addr>_<tag> (tag: the file name, lower case,
without extension) and listed in psx_ovl_table; psx_dispatch calls one only while its overlay is resident (the first
two words at its base and the function's first word match). Calls inside one overlay are direct; calls from the
executable or another overlay into a swapped region go through psx_dispatch. Hooks on their functions: "<addr>_<tag>".

Output: <outdir>/rec_NN.c (functions), <outdir>/rec_table.c (address -> function table), <outdir>/rec_funcs.h.
Runs on the Command Line Tools' python3 (3.9): standard library only.

Model:
- One C function per discovered MIPS function. jal -> direct C call, jr ra -> return, jalr / jr reg -> psx_dispatch().
- Branch delay slots are emitted after the branch condition is computed and before the jump.
- Load delay slots: when the next instruction reads the loaded register, it sees the old value (R3000 behaviour);
  lwl/lwr merge with a pending load as on hardware.
- Config keys: "seeds" (extra function starts; "<addr>_<overlay>" for one swapped overlay), "not_functions", "jump_tables", "funcs_per_file", and "hooks": functions
  emitted as rec_<addr> so that the port can define f_<addr> around them (every call reaches the hook).
- Cycles are counted per instruction and flushed at block ends; events (timers, vblank, IRQs) are polled on backward
  branches and calls.
"""
import json
import os
import struct
import sys

REG = ["zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
       "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"]


def sx16(v):
    return v - 0x10000 if v & 0x8000 else v


class Insn:
    """One decoded instruction: fields plus reads/writes for the load-delay analysis."""
    __slots__ = ("pc", "w", "op", "rs", "rt", "rd", "sa", "fn", "imm", "target", "kind", "name",
                 "reads", "writes", "valid")

    def __init__(self, pc, w):
        self.pc = pc
        self.w = w
        self.op = w >> 26
        self.rs = (w >> 21) & 31
        self.rt = (w >> 16) & 31
        self.rd = (w >> 11) & 31
        self.sa = (w >> 6) & 31
        self.fn = w & 63
        self.imm = w & 0xFFFF
        self.target = None
        self.kind = "alu"      # alu | load | store | branch | jump | jal | jr | jalr | sys | cop
        self.name = "?"
        self.reads = set()
        self.writes = set()
        self.valid = True
        decode(self)


SPECIAL = {0: "sll", 2: "srl", 3: "sra", 4: "sllv", 6: "srlv", 7: "srav", 8: "jr", 9: "jalr", 12: "syscall",
           13: "break", 16: "mfhi", 17: "mthi", 18: "mflo", 19: "mtlo", 24: "mult", 25: "multu", 26: "div",
           27: "divu", 32: "add", 33: "addu", 34: "sub", 35: "subu", 36: "and", 37: "or", 38: "xor", 39: "nor",
           42: "slt", 43: "sltu"}
OPS = {2: "j", 3: "jal", 4: "beq", 5: "bne", 6: "blez", 7: "bgtz", 8: "addi", 9: "addiu", 10: "slti",
       11: "sltiu", 12: "andi", 13: "ori", 14: "xori", 15: "lui", 32: "lb", 33: "lh", 34: "lwl", 35: "lw",
       36: "lbu", 37: "lhu", 38: "lwr", 40: "sb", 41: "sh", 42: "swl", 43: "sw", 46: "swr", 50: "lwc2",
       58: "swc2"}
LOADS = {"lb", "lh", "lwl", "lw", "lbu", "lhu", "lwr"}
STORES = {"sb", "sh", "swl", "sw", "swr"}


def decode(i):
    op = i.op
    if op == 0:
        n = SPECIAL.get(i.fn)
        if n is None and 0x30 <= i.fn <= 0x36:
            n = "break"  # MIPS II trap encodings: reserved-instruction exception on the R3000 (div overflow checks)
        if n is None:
            i.valid = False
            return
        i.name = n
        if n in ("sll", "srl", "sra"):
            i.reads = {i.rt}
            i.writes = {i.rd}
        elif n in ("sllv", "srlv", "srav", "add", "addu", "sub", "subu", "and", "or", "xor", "nor", "slt", "sltu"):
            i.reads = {i.rs, i.rt}
            i.writes = {i.rd}
        elif n == "jr":
            i.kind = "jr"
            i.reads = {i.rs}
        elif n == "jalr":
            i.kind = "jalr"
            i.reads = {i.rs}
            i.writes = {i.rd}
        elif n in ("syscall", "break"):
            i.kind = "sys"
        elif n in ("mfhi", "mflo"):
            i.writes = {i.rd}
        elif n in ("mthi", "mtlo"):
            i.reads = {i.rs}
        else:  # mult/div
            i.reads = {i.rs, i.rt}
    elif op == 1:
        rt = i.rt
        link = (rt & 0x1E) == 0x10
        i.name = ("bgez" if rt & 1 else "bltz") + ("al" if link else "")
        i.kind = "branch"
        i.reads = {i.rs}
        if link:
            i.writes = {31}
        i.target = (i.pc + 4 + (sx16(i.imm) << 2)) & 0xFFFFFFFF
    elif op in (2, 3):
        i.name = OPS[op]
        i.kind = "jump" if op == 2 else "jal"
        i.target = ((i.pc + 4) & 0xF0000000) | ((i.w & 0x3FFFFFF) << 2)
        if op == 3:
            i.writes = {31}
    elif op in (4, 5, 6, 7):
        i.name = OPS[op]
        i.kind = "branch"
        i.reads = {i.rs, i.rt} if op in (4, 5) else {i.rs}
        i.target = (i.pc + 4 + (sx16(i.imm) << 2)) & 0xFFFFFFFF
    elif 8 <= op <= 15:
        i.name = OPS[op]
        i.reads = set() if op == 15 else {i.rs}
        i.writes = {i.rt}
    elif op == 16:  # COP0
        i.kind = "cop"
        if i.rs == 0:
            i.name = "mfc0"
            i.writes = {i.rt}
        elif i.rs == 4:
            i.name = "mtc0"
            i.reads = {i.rt}
        elif i.rs == 16 and i.fn == 16:
            i.name = "rfe"
        else:
            i.valid = False
    elif op == 18:  # COP2 (GTE)
        i.kind = "cop"
        if i.rs & 16:
            i.name = "cop2"
        elif i.rs == 0:
            i.name = "mfc2"
            i.writes = {i.rt}
        elif i.rs == 2:
            i.name = "cfc2"
            i.writes = {i.rt}
        elif i.rs == 4:
            i.name = "mtc2"
            i.reads = {i.rt}
        elif i.rs == 6:
            i.name = "ctc2"
            i.reads = {i.rt}
        else:
            i.valid = False
    elif op in OPS:
        i.name = OPS[op]
        if i.name in LOADS:
            i.kind = "load"
            i.reads = {i.rs, i.rt} if i.name in ("lwl", "lwr") else {i.rs}
            i.writes = {i.rt}
        elif i.name in STORES:
            i.kind = "store"
            i.reads = {i.rs, i.rt}
        else:  # lwc2/swc2
            i.kind = "cop"
            i.reads = {i.rs}
    else:
        i.valid = False
    i.reads.discard(0)
    i.writes.discard(0)


def is_control(i):
    return i.kind in ("branch", "jump", "jal", "jr", "jalr")


def is_jr_ra(i):
    return i.kind == "jr" and i.rs == 31


class Exe:
    def __init__(self, path, overlays=()):
        data = open(path, "rb").read()
        if data[:8] != b"PS-X EXE":
            raise ValueError("not a PS-X EXE")
        self.pc0, self.gp0, self.base, self.size = struct.unpack_from("<IIII", data, 0x10)
        self.sp = struct.unpack_from("<I", data, 0x30)[0]
        text = bytearray(data[0x800:0x800 + self.size])
        for base, blob in overlays:
            o = base - self.base
            if o < 0 or o & 3 or o + len(blob) > len(text):
                raise ValueError("overlay at %08x does not fit in the executable's image" % base)
            if any(text[o:o + len(blob)]):
                raise ValueError("overlay at %08x would replace non-zero bytes of the executable" % base)
            text[o:o + len(blob)] = blob
        self.text = bytes(text)
        self.end = self.base + len(self.text)
        self._cache = {}
        self.extra = None     # (base, end, bytes) of one swapped overlay (view())

    def view(self, base, blob):
        """This executable with one swapped overlay placed at base (outside the executable's image)."""
        if base & 3 or base < self.end and base + len(blob) > self.base:
            raise ValueError("swapped overlay at %08x overlaps the executable" % base)
        v = Exe.__new__(Exe)
        v.__dict__.update(self.__dict__)
        v._cache = {}
        v.extra = (base, base + len(blob), blob)
        return v

    def has(self, a):
        if self.extra is not None and self.extra[0] <= a < self.extra[1]:
            return not a & 3
        return self.base <= a < self.end and not a & 3

    def word(self, a):
        if self.extra is not None and self.extra[0] <= a < self.extra[1]:
            return struct.unpack_from("<I", self.extra[2], a - self.extra[0])[0]
        return struct.unpack_from("<I", self.text, a - self.base)[0]

    def insn(self, a):
        i = self._cache.get(a)
        if i is None:
            i = self._cache[a] = Insn(a, self.word(a))
        return i


class Func:
    def __init__(self, start):
        self.start = start
        self.addrs = set()    # instructions emitted in sequence
        self.labels = set()   # addresses needing a label
        self.tables = {}      # jr pc -> [targets]
        self.problems = []


def find_jump_table(exe, jr):
    """Jump table before jr rX:  lui B,hi / addiu B,B,lo / addu B,B,idx / lw rX,off(B) / jr rX.
    The base may also pass through other registers on the way (addu D,idx,B / addu E,D,zero / lw rX,0(E), or
    addiu B2,B,lo): every register an addu or addiu builds the address from is followed back until a lui sets one.
    Returns (table address, entry count or None). The count comes from a preceding sltiu bound when present."""
    reg = jr.rs
    a = jr.pc - 4
    off = None
    bregs = set()
    lo = {}
    bound = None
    for _ in range(24):
        if not exe.has(a):
            break
        i = exe.insn(a)
        if off is None:
            if i.name == "lw" and i.rt == reg:
                off, bregs = sx16(i.imm), {i.rs}
        elif i.name == "addu" and i.rd in bregs:
            # D = rs + rt: the base is one of the operands (D may be one of them too: addu v0,v0,t0 with t0 = base)
            if i.rd not in (i.rs, i.rt):
                bregs.discard(i.rd)
            bregs.update(r for r in (i.rs, i.rt) if r)
        elif i.name == "addiu" and i.rt in bregs and i.rs == i.rt:
            lo[i.rt] = lo.get(i.rt, 0) + sx16(i.imm)
        elif i.name == "addiu" and i.rt in bregs and i.rs:   # addiu D,S,lo: the base comes from S
            bregs.discard(i.rt)
            bregs.add(i.rs)
            lo[i.rs] = lo.pop(i.rt, 0) + sx16(i.imm)
        elif i.name == "lui" and i.rt in bregs:
            base = ((i.imm << 16) + lo.get(i.rt, 0) + off) & 0xFFFFFFFF
            # look further back for the bound check
            b = a
            for _ in range(16):
                b -= 4
                if not exe.has(b):
                    break
                j = exe.insn(b)
                if j.name == "sltiu":
                    bound = j.imm
                    break
            return base, bound
        a -= 4
    return None, None


def discover(exe, cfg):
    """Find function starts: entry, jal targets, configured seeds, and code pointers in lui/addiu pairs."""
    seeds = {exe.pc0}
    seeds.update(int(s, 16) for s in cfg.get("seeds", []) if "_" not in s)
    jr_ra_end = set()
    for a in range(exe.base, exe.end, 4):
        i = exe.insn(a)
        if i.name == "jal" and exe.has(i.target):
            seeds.add(i.target)
        if i.name == "jr" and i.rs == 31:
            jr_ra_end.add(a + 8)
    # Function pointers built in code (callbacks, tables of handlers): lui r,hi ; addiu r,r,lo pointing just after
    # a jr ra + delay slot, i.e. at the start of a function.
    for a in range(exe.base, exe.end - 4, 4):
        i = exe.insn(a)
        if i.name == "lui":
            n = exe.insn(a + 4)
            if n.name == "addiu" and n.rs == i.rt:
                t = ((i.imm << 16) + sx16(n.imm)) & 0xFFFFFFFF
                if exe.has(t) and t in jr_ra_end:
                    seeds.add(t)
    # Data words pointing at function starts (handler tables).
    for a in range(exe.base, exe.end, 4):
        w = exe.word(a)
        if exe.has(w) and w in jr_ra_end:
            seeds.add(w)
    if cfg.get("prologue_seeds"):
        seeds |= prologue_starts(exe, exe.base, exe.end, jr_ra_end)
    for s in cfg.get("not_functions", []):
        seeds.discard(int(s, 16))
    return seeds


def prologue_starts(img, lo, hi, jr_ra_end):
    """Config "prologue_seeds": every place just after a jr ra or a j (and its delay slot) whose first instruction
    opens a stack frame (addiu sp,sp,-n): functions reached only through pointers built far from their use."""
    out = set()
    for a in range(lo + 8, hi, 4):
        i = img.insn(a)
        if not (i.name == "addiu" and i.rs == 29 and i.rt == 29 and sx16(i.imm) < 0):
            continue
        if a in jr_ra_end or img.insn(a - 8).name == "j":
            out.add(a)
    return out


def discover_overlay(view, exe_cfg_seeds, cfg={}, outside_calls=()):
    """Function starts in a swapped overlay (view.extra): jal targets from its own code; pointers (lui/addiu pairs, data
    words) in it or in the executable that land just after a jr ra + delay slot inside it; configured seeds there."""
    ob, oe, _ = view.extra
    seeds = set(s for s in exe_cfg_seeds if ob <= s < oe)
    code0 = view.insn(ob + 0x40) if oe > ob + 0x40 else None   # Metrowerks overlays: code starts after the header
    if code0 is not None and code0.valid and code0.w:
        seeds.add(ob + 0x40)
    jr_ra_end = set()
    for a in range(ob, oe, 4):
        i = view.insn(a)
        if i.name == "jal" and ob <= i.target < oe:
            seeds.add(i.target)
        if i.name == "jr" and i.rs == 31:
            jr_ra_end.add(a + 8)
    for lo, hi in ((ob, oe), (view.base, view.end)):
        for a in range(lo, hi - 4, 4):
            i = view.insn(a)
            if i.name == "jal" and i.target in jr_ra_end:
                seeds.add(i.target)
            elif i.name == "lui":
                n = view.insn(a + 4)
                if n.name == "addiu" and n.rs == i.rt:
                    t = ((i.imm << 16) + sx16(n.imm)) & 0xFFFFFFFF
                    if t in jr_ra_end:
                        seeds.add(t)
            if view.word(a) in jr_ra_end:
                seeds.add(view.word(a))
    if cfg.get("prologue_seeds"):
        seeds |= prologue_starts(view, ob, oe, jr_ra_end)
        # calls from the executable or another overlay into this region: a start here when it looks like one
        for t in outside_calls:
            if ob + 8 <= t < oe and not t & 3 and view.insn(t).valid and (
                    t in jr_ra_end or view.insn(t - 8).name in ("j", "jr")
                    or (view.insn(t).name == "addiu" and view.insn(t).rs == 29 and view.insn(t).rt == 29)):
                seeds.add(t)
    return seeds


def analyse(exe, start, starts, cfg, external=lambda a: False):
    f = Func(start)
    f.labels.add(start)
    work = [start]
    seen = set()
    while work:
        a = work.pop()
        while True:
            if a in seen:
                break
            if not exe.has(a):
                f.problems.append("flow leaves the exe at %08x" % a)
                break
            seen.add(a)
            i = exe.insn(a)
            if not i.valid:
                f.problems.append("invalid instruction %08x at %08x" % (i.w, a))
                break
            f.addrs.add(a)
            if is_control(i):
                d = exe.insn(a + 4)
                if i.kind == "branch" and d.kind == "jr" and d.rs == 31 and not i.name.endswith("al"):
                    # Hand-written library code: a branch with "jr ra" in its delay slot. Either way the function
                    # returns; the instruction at the branch target (taken) or after the jr (not taken) runs as the
                    # jr's delay slot. Both are emitted inline. That instruction may itself be "jr ra" (0x8001019c): it
                    # writes nothing, and the function returns as the interpreter does it (the caller's instruction at
                    # ra then runs once; the R3000 would run it twice, as the delay slot of the second jr).
                    for x in (i.target, a + 8):
                        if exe.has(x) and is_jr_ra(exe.insn(x)):
                            continue
                        if not exe.has(x) or is_control(exe.insn(x)) or not exe.insn(x).valid:
                            f.problems.append("unsupported branch+jr pattern at %08x" % a)
                    break
                if is_control(d):
                    f.problems.append("branch in delay slot at %08x" % a)
                if not d.valid:
                    f.problems.append("invalid delay slot at %08x" % a)
                if i.kind == "branch":
                    f.labels.add(i.target)
                    work.append(i.target)
                    f.labels.add(a + 8)
                    a += 8
                    continue
                if i.kind == "jump":
                    if (i.target in starts and i.target != start) or external(i.target):
                        break  # tail call
                    f.labels.add(i.target)
                    work.append(i.target)
                    break
                if i.kind in ("jal", "jalr"):
                    f.labels.add(a + 8)
                    a += 8
                    continue
                if i.kind == "jr":
                    if i.rs != 31:
                        key = "%08x" % a
                        tbl = cfg.get("jump_tables", {}).get(key)
                        if tbl:
                            base, count = int(tbl[0], 16), tbl[1]
                        else:
                            base, count = find_jump_table(exe, i)
                        if base is not None and (exe.base <= base < exe.end or exe.has(base)):
                            targets = []
                            n = 0
                            while (count is None or n < count) and exe.has(base + 4 * n):
                                t = exe.word(base + 4 * n)
                                if not exe.has(t) or abs(t - a) > 0x10000:
                                    break
                                targets.append(t)
                                n += 1
                            if targets:
                                f.tables[a] = targets
                                for t in targets:
                                    f.labels.add(t)
                                    work.append(t)
                    break
            if i.kind == "sys" and i.name == "break":
                pass
            a += 4
    return f


IMM_ALU = {"addi", "addiu", "slti", "sltiu", "andi", "ori", "xori", "lui"}


def patched_immediates(img, lo, hi, tlo, thi):
    """Instructions in [tlo, thi) whose immediate the code in [lo, hi) rewrites at run time (self-modifying constants,
    seen: setters `lui r,H; addiu r,r,L; ...; sh x,0(r)` store a new value into an instruction's low halfword). Only
    targets that are immediate ALU instructions count; the store must come before a branch or a write to r."""
    out = set()
    for a in range(lo, hi - 8, 4):
        i = img.insn(a)
        if i.name != "lui" or i.rt == 0:
            continue
        n = img.insn(a + 4)
        if n.name == "addiu" and n.rs == i.rt and n.rt == i.rt:
            base, k = (i.imm << 16) + sx16(n.imm), a + 8
        else:
            base, k = i.imm << 16, a + 4
        end = min(k + 32, hi)   # the store follows within a few instructions (seen: after a div, in a delay slot)
        j = k
        while j < end:
            st = img.insn(j)
            if st.name == "sh" and st.rs == i.rt:
                t = (base + sx16(st.imm)) & 0xFFFFFFFF
                if tlo <= t < thi and not t & 3 and img.insn(t).name in IMM_ALU:
                    out.add(t)
            if i.rt in st.writes:
                break
            if st.kind not in ("alu", "load", "store"):
                end = min(end, j + 8)   # its delay slot is the last place looked at
            j += 4
    return out


class Emitter:
    def __init__(self, exe, starts):
        self.exe = exe
        self.starts = starts
        self.out = []
        self.pending_cycles = 0
        self.hooks = set()
        self.tag = None            # swapped overlay being emitted: its functions are f_<addr>_<tag>
        self.own = set()           # that overlay's function starts
        self.external = lambda a: False   # addresses in swapped regions: reached through psx_dispatch
        self.patched = set()       # instructions whose immediate the game rewrites: read from RAM (patched_immediates)

    def fname(self, a, prefix="f"):
        return "%s_%08x_%s" % (prefix, a, self.tag) if self.tag else "%s_%08x" % (prefix, a)

    def is_start(self, a):
        return a in self.own or a in self.starts

    def r(self, n):
        return "0" if n == 0 else "R.r[%d]" % n

    def w(self, n, expr):
        if n == 0:
            return "(void)(%s);" % expr
        return "R.r[%d] = %s;" % (n, expr)

    def flush(self, ind):
        if self.pending_cycles:
            self.out.append("%sR.cycles += PSX_CYC(%d);" % (ind, self.pending_cycles))
            self.pending_cycles = 0

    def alu(self, i, dst=None):
        """C statement for a non-control instruction. dst overrides the destination register for loads."""
        r, w = self.r, self.w
        n = i.name
        imm, simm = i.imm, sx16(i.imm)
        if i.pc in self.patched and n in IMM_ALU:
            u = "psx_r16(0x%08xu)" % i.pc          # the immediate as the game last wrote it
            sv = "(uint32_t)(int16_t)%s" % u
            if n in ("addi", "addiu"):
                return w(i.rt, "%s + %s" % (r(i.rs), sv))
            if n == "slti":
                return w(i.rt, "(int32_t)%s < (int32_t)%s" % (r(i.rs), sv))
            if n == "sltiu":
                return w(i.rt, "%s < %s" % (r(i.rs), sv))
            op = {"andi": "&", "ori": "|", "xori": "^"}.get(n)
            if op:
                return w(i.rt, "%s %s %s" % (r(i.rs), op, u))
            return w(i.rt, "%s << 16" % u)
        ea = "%s + 0x%x" % (r(i.rs), simm & 0xFFFFFFFF) if simm else r(i.rs)
        if n == "sll":
            return "" if i.w == 0 else w(i.rd, "%s << %d" % (r(i.rt), i.sa))
        if n == "srl":
            return w(i.rd, "%s >> %d" % (r(i.rt), i.sa))
        if n == "sra":
            return w(i.rd, "(uint32_t)((int32_t)%s >> %d)" % (r(i.rt), i.sa))
        if n == "sllv":
            return w(i.rd, "%s << (%s & 31)" % (r(i.rt), r(i.rs)))
        if n == "srlv":
            return w(i.rd, "%s >> (%s & 31)" % (r(i.rt), r(i.rs)))
        if n == "srav":
            return w(i.rd, "(uint32_t)((int32_t)%s >> (%s & 31))" % (r(i.rt), r(i.rs)))
        if n in ("add", "addu"):
            return w(i.rd, "%s + %s" % (r(i.rs), r(i.rt)))
        if n in ("sub", "subu"):
            return w(i.rd, "%s - %s" % (r(i.rs), r(i.rt)))
        if n == "and":
            return w(i.rd, "%s & %s" % (r(i.rs), r(i.rt)))
        if n == "or":
            return w(i.rd, "%s | %s" % (r(i.rs), r(i.rt)))
        if n == "xor":
            return w(i.rd, "%s ^ %s" % (r(i.rs), r(i.rt)))
        if n == "nor":
            return w(i.rd, "~(%s | %s)" % (r(i.rs), r(i.rt)))
        if n == "slt":
            return w(i.rd, "(int32_t)%s < (int32_t)%s" % (r(i.rs), r(i.rt)))
        if n == "sltu":
            return w(i.rd, "%s < %s" % (r(i.rs), r(i.rt)))
        if n == "mfhi":
            return w(i.rd, "R.hi")
        if n == "mflo":
            return w(i.rd, "R.lo")
        if n == "mthi":
            return "R.hi = %s;" % r(i.rs)
        if n == "mtlo":
            return "R.lo = %s;" % r(i.rs)
        if n == "mult":
            return "{ int64_t m = (int64_t)(int32_t)%s * (int32_t)%s; R.lo = (uint32_t)m; R.hi = (uint32_t)(m >> 32); }" % (r(i.rs), r(i.rt))
        if n == "multu":
            return "{ uint64_t m = (uint64_t)%s * %s; R.lo = (uint32_t)m; R.hi = (uint32_t)(m >> 32); }" % (r(i.rs), r(i.rt))
        if n == "div":
            return "psx_div(%s, %s);" % (r(i.rs), r(i.rt))
        if n == "divu":
            return "psx_divu(%s, %s);" % (r(i.rs), r(i.rt))
        if n in ("addi", "addiu"):
            return w(i.rt, "%s + 0x%x" % (r(i.rs), simm & 0xFFFFFFFF)) if simm else w(i.rt, r(i.rs))
        if n == "slti":
            return w(i.rt, "(int32_t)%s < %d" % (r(i.rs), simm))
        if n == "sltiu":
            return w(i.rt, "%s < 0x%xu" % (r(i.rs), simm & 0xFFFFFFFF))
        if n == "andi":
            return w(i.rt, "%s & 0x%x" % (r(i.rs), imm))
        if n == "ori":
            return w(i.rt, "%s | 0x%x" % (r(i.rs), imm))
        if n == "xori":
            return w(i.rt, "%s ^ 0x%x" % (r(i.rs), imm))
        if n == "lui":
            return w(i.rt, "0x%x" % (imm << 16))
        dst = i.rt if dst is None else dst
        tgt = "R.r[%d]" % dst if isinstance(dst, int) else dst
        if n in ("lb", "lh", "lw", "lbu", "lhu"):
            fn = {"lb": "(uint32_t)(int8_t)psx_r8", "lh": "(uint32_t)(int16_t)psx_r16", "lw": "psx_r32",
                  "lbu": "psx_r8", "lhu": "psx_r16"}[n]
            if dst == 0:
                return "(void)%s(%s);" % (fn, ea)
            return "%s = %s(%s);" % (tgt, fn, ea)
        if n in ("lwl", "lwr"):
            if dst == 0:
                return "(void)psx_r32((%s) & ~3u);" % ea
            return "%s = psx_%s(%s, %s);" % (tgt, n, ea, r(i.rt))   # merges with the register, also when it lands late
        if n in ("sb", "sh", "sw"):
            fn = {"sb": "psx_w8", "sh": "psx_w16", "sw": "psx_w32"}[n]
            return "%s(%s, %s);" % (fn, ea, r(i.rt))
        if n in ("swl", "swr"):
            return "psx_%s(%s, %s);" % (n, ea, r(i.rt))
        if n == "lwc2":
            return "gte_write_data(%d, psx_r32(%s));" % (i.rt, ea)
        if n == "swc2":
            return "psx_w32(%s, gte_read_data(%d));" % (ea, i.rt)
        if n == "mfc0":
            return w(i.rt, "cop0_read(%d)" % i.rd)
        if n == "mtc0":
            return "cop0_write(%d, %s);" % (i.rd, r(i.rt))
        if n == "rfe":
            return "cop0_rfe();"
        if n == "mfc2":
            return w(i.rt, "gte_read_data(%d)" % i.rd)
        if n == "cfc2":
            return w(i.rt, "gte_read_ctrl(%d)" % i.rd)
        if n == "mtc2":
            return "gte_write_data(%d, %s);" % (i.rd, r(i.rt))
        if n == "ctc2":
            return "gte_write_ctrl(%d, %s);" % (i.rd, r(i.rt))
        if n == "cop2":
            return "gte_command(0x%x);" % (i.w & 0x1FFFFFF)
        if n == "syscall":
            return "psx_syscall(0x%08x);" % i.pc
        if n == "break":
            return "psx_break(0x%08x);" % i.pc
        raise ValueError("cannot emit %s at %08x" % (n, i.pc))

    def call_expr(self, target):
        if self.tag and target in self.own:
            return "%s();" % self.fname(target)
        if target in self.starts:
            return "f_%08x();" % target
        return "psx_dispatch(0x%08x);" % target

    def emit_func(self, f):
        exe = self.exe
        o = self.out
        # A hooked function is emitted as rec_<addr>; the game's hooks.c defines f_<addr> and calls it.
        hooked = (f.start if not self.tag else "%08x_%s" % (f.start, self.tag)) in self.hooks
        o.append("void %s(void) {" % self.fname(f.start, "rec" if hooked else "f"))
        o.append("  PSX_ENTER(0x%08x);" % f.start)
        o.append("  uint32_t ld;")
        o.append("  (void)ld;")
        if f.start not in f.addrs:
            o.append("  return;")
        addrs = sorted(f.addrs)
        if addrs and addrs[0] < f.start:   # code below the entry, reached by a backward jump (a loop shared by handlers)
            o.append("  goto L_%08x;" % f.start)
            f.labels.add(f.start)
        skip = set()
        for idx, a in enumerate(addrs):
            if a in skip and a not in f.labels:
                continue
            i = exe.insn(a)
            if a in f.labels:
                self.flush("  ")
                o.append(" L_%08x:;" % a)
            elif idx > 0 and addrs[idx - 1] != a - 4 and (a - 4) not in skip:
                # Not reached by fall-through and not a label: an unreachable gap; still fine to emit.
                pass
            self.pending_cycles += 1
            if is_control(i):
                self.emit_control(f, i, "  ")
                skip.add(a + 4)
                continue
            # Load delay: the next instruction sees the old register value.
            nxt = exe.insn(a + 4) if exe.has(a + 4) else None
            if (i.kind == "load" and i.rt != 0 and nxt is not None and (a + 4) in f.addrs
                    and (a + 4) not in f.labels and i.rt in nxt.reads
                    and not (nxt.name in ("lwl", "lwr") and nxt.rt == i.rt)):
                o.append("  " + self.alu(i, dst="ld"))
                # The next instruction runs with the old value; then the load lands unless the next one wrote rt.
                if is_control(nxt):
                    self.emit_control(f, nxt, "  ", commit="R.r[%d] = ld;" % i.rt)
                    skip.add(a + 4)
                    skip.add(a + 8)
                    self.pending_cycles += 1
                else:
                    o.append("  " + self.alu(nxt))
                    if i.rt not in nxt.writes:
                        o.append("  R.r[%d] = ld;" % i.rt)
                    skip.add(a + 4)
                    self.pending_cycles += 1
                continue
            s = self.alu(i)
            if s:
                o.append("  " + s)
        self.flush("  ")
        o.append("  psx_fell_off(0x%08x);" % f.start)
        o.append("}")
        o.append("")

    def cond(self, i):
        r = self.r
        return {"beq": "%s == %s" % (r(i.rs), r(i.rt)), "bne": "%s != %s" % (r(i.rs), r(i.rt)),
                "blez": "(int32_t)%s <= 0" % r(i.rs), "bgtz": "(int32_t)%s > 0" % r(i.rs),
                "bltz": "(int32_t)%s < 0" % r(i.rs), "bgez": "(int32_t)%s >= 0" % r(i.rs),
                "bltzal": "(int32_t)%s < 0" % r(i.rs), "bgezal": "(int32_t)%s >= 0" % r(i.rs)}[i.name]

    def emit_control(self, f, i, ind, commit=""):
        o = self.out
        exe = self.exe
        a = i.pc
        d = exe.insn(a + 4)
        delay = self.alu(d) if not is_control(d) else ""
        self.pending_cycles += 1
        r = self.r
        if i.kind == "branch" and d.kind == "jr" and d.rs == 31:
            cond = self.cond(i)
            slot = lambda x: "" if is_jr_ra(exe.insn(x)) else self.alu(exe.insn(x))   # a jr ra there writes nothing
            taken, fall = slot(i.target), slot(a + 8)
            self.pending_cycles += 1
            self.flush(ind)
            o.append("%s{ int c = %s; uint32_t t = R.r[31];" % (ind, cond))
            if commit:
                o.append("%s  %s" % (ind, commit))
            o.append("%s  if (c) { %s } else { %s }" % (ind, taken, fall))
            o.append("%s  PSX_RETURN(t); }" % ind)
            return
        if i.kind == "branch":
            cond = self.cond(i)
            self.flush(ind)
            o.append("%s{ int c = %s;" % (ind, cond))
            if commit:
                o.append("%s  %s" % (ind, commit))
            if i.name.endswith("al"):
                o.append("%s  R.r[31] = 0x%08x;" % (ind, a + 8))
            if delay:
                o.append("%s  %s" % (ind, delay))
            back = i.target <= a
            if i.name.endswith("al"):
                o.append("%s  if (c) { %s }" % (ind, self.call_expr(i.target)))
            else:
                if back:
                    o.append("%s  if (c) { PSX_POLL_AT(0x%08x); goto L_%08x; }" % (ind, a, i.target))
                else:
                    o.append("%s  if (c) goto L_%08x;" % (ind, i.target))
            o.append("%s}" % ind)
            if (a + 4) in f.labels:
                o.append("%sgoto L_%08x;" % (ind, a + 8))
            return
        if i.kind == "jump":
            if commit:
                o.append(ind + commit)
            if delay:
                o.append(ind + delay)
            self.flush(ind)
            if (self.is_start(i.target) and i.target != f.start) or self.external(i.target):
                o.append("%s%s return;" % (ind, self.call_expr(i.target)))
            else:
                o.append("%sPSX_POLL_AT(0x%08x); goto L_%08x;" % (ind, a, i.target) if i.target <= a
                         else "%sgoto L_%08x;" % (ind, i.target))
            return
        if i.kind == "jal":
            if commit:
                o.append(ind + commit)
            o.append("%sR.r[31] = 0x%08x;" % (ind, a + 8))
            if delay:
                o.append(ind + delay)
            self.flush(ind)
            o.append("%s%s" % (ind, self.call_expr(i.target)))
            if (a + 4) in f.labels:
                o.append("%sgoto L_%08x;" % (ind, a + 8))
            return
        if i.kind == "jalr":
            o.append("%s{ uint32_t t = %s;" % (ind, r(i.rs)))
            if commit:
                o.append(ind + "  " + commit)
            if i.rd:
                o.append("%s  R.r[%d] = 0x%08x;" % (ind, i.rd, a + 8))
            if delay:
                o.append("%s  %s" % (ind, delay))
            self.flush(ind + "  ")
            o.append("%s  psx_dispatch(t); }" % ind)
            if (a + 4) in f.labels:
                o.append("%sgoto L_%08x;" % (ind, a + 8))
            return
        if i.kind == "jr":
            o.append("%s{ uint32_t t = %s;" % (ind, r(i.rs)))
            if commit:
                o.append(ind + "  " + commit)
            if delay:
                o.append("%s  %s" % (ind, delay))
            self.flush(ind + "  ")
            if i.rs == 31:
                o.append("%s  PSX_RETURN(t); }" % ind)
            elif a in f.tables:
                o.append("%s  switch (t) {" % ind)
                for tg in sorted(set(f.tables[a])):
                    o.append("%s  case 0x%08x: goto L_%08x;" % (ind, tg, tg))
                o.append("%s  default: psx_dispatch(t); return; } }" % ind)
            else:
                o.append("%s  psx_dispatch(t); return; }" % ind)
            return


def main(argv):
    if len(argv) < 4:
        print(__doc__, file=sys.stderr)
        return 1
    cfg = json.load(open(argv[2])) if argv[2] != "-" else {}
    overlays, swapped = [], []
    for ov in cfg.get("overlays", []):
        name = os.path.basename(ov["file"])
        path = os.path.join(os.path.dirname(os.path.abspath(argv[1])), name)
        if not os.path.exists(path):
            print("ERROR: overlay %s not found next to the executable" % name, file=sys.stderr)
            return 1
        entry = (int(ov["base"], 16), open(path, "rb").read())
        if ov.get("swapped"):
            swapped.append(entry + (os.path.splitext(name)[0].lower(),))
        else:
            overlays.append(entry)
    exe = Exe(argv[1], overlays)
    regions = [(b, b + len(blob)) for b, blob, _ in swapped]
    in_swapped = lambda a: any(lo <= a < hi for lo, hi in regions)
    hooks = set(int(h, 16) if "_" not in h else h.lower() for h in cfg.get("hooks", []))
    outdir = argv[3]
    report = "--report" in argv
    os.makedirs(outdir, exist_ok=True)
    all_seeds = set(int(s, 16) for s in cfg.get("seeds", []) if "_" not in s)
    tag_seeds = {}   # "<addr>_<overlay>": a start in that swapped overlay only
    for s in cfg.get("seeds", []):
        if "_" in s:
            a, t = s.lower().split("_", 1)
            tag_seeds.setdefault(t, set()).add(int(a, 16))
    starts = set(s for s in discover(exe, cfg) if not in_swapped(s))
    calls_from = {}   # jal targets by the overlay (or None: the executable) whose code calls them
    for a in range(exe.base, exe.end, 4):
        i = exe.insn(a)
        if i.name == "jal" and in_swapped(i.target):
            calls_from.setdefault(i.target, set()).add(None)
    for base, blob, tag in swapped:   # executable functions called only from overlays
        view = exe.view(base, blob)
        for a in range(base, base + len(blob), 4):
            i = view.insn(a)
            if i.name == "jal" and exe.base <= i.target < exe.end:
                starts.add(i.target)
            elif i.name == "jal" and in_swapped(i.target) and not (base <= i.target < base + len(blob)):
                calls_from.setdefault(i.target, set()).add(tag)
    forced = set(s for s in all_seeds if not in_swapped(s)) | {exe.pc0}

    def settle(img, starts, forced, ext, label, extra=frozenset()):
        # Seeds whose flow hits invalid code are data, not functions: drop them and analyse again (tail calls depend
        # on the set of starts). A forced seed with problems is a hard error.
        while True:
            known = starts | extra
            funcs = [analyse(img, s, known, cfg, ext) for s in sorted(starts)]
            bad = [f for f in funcs if f.problems]
            drop = {f.start for f in bad if f.start not in forced}
            if not drop:
                break
            if report:
                for f in bad:
                    print("dropped %08x%s: %s" % (f.start, label, "; ".join(f.problems[:2])), file=sys.stderr)
            starts -= drop
        for f in funcs:
            if f.problems:
                print("ERROR %08x%s: %s" % (f.start, label, "; ".join(f.problems)), file=sys.stderr)
        return funcs, len(bad)

    funcs, bad = settle(exe, starts, forced, in_swapped, "")
    patched = {None: patched_immediates(exe, exe.base, exe.end, exe.base, exe.end)}
    for base, blob, tag in swapped:
        view = exe.view(base, blob)
        patched[None] |= patched_immediates(view, base, base + len(blob), exe.base, exe.end)
        patched[tag] = patched_immediates(view, base, base + len(blob), base, base + len(blob))
    print("patched immediates: %s" % ", ".join("%s %d" % (t or "exe", len(v)) for t, v in patched.items() if v),
          file=sys.stderr)
    groups = []   # (tag, view, own starts, funcs)
    for base, blob, tag in swapped:
        view = exe.view(base, blob)
        oseeds = all_seeds | tag_seeds.get(tag, set())
        own = discover_overlay(view, oseeds, cfg, calls_from)
        oforced = set(s for s in oseeds if base <= s < base + len(blob))
        # a jump out of this overlay into another swapped region (or its own, outside a start) is a tail call
        ext = lambda a, b=base, n=len(blob): in_swapped(a) and not (b <= a < b + n)
        ofuncs, obad = settle(view, own, oforced, ext, "_" + tag, frozenset(starts))
        groups.append((tag, view, set(f.start for f in ofuncs), ofuncs, base, blob, ext))
        bad += obad
    # Write sources in chunks so clang can compile them in parallel.
    per_file = int(cfg.get("funcs_per_file", 400))
    header = ['/* Generated by psxrecomp.py. Do not edit. */', '#include "psx_rec.h"', '#include "rec_funcs.h"', '']
    nfiles = 0
    units = [(None, exe, set(), funcs, in_swapped)] + [(g[0], g[1], g[2], g[3], g[6]) for g in groups]
    for tag, img, own, ufuncs, ext in units:
        for k in range(0, len(ufuncs), per_file):
            em = Emitter(img, starts)
            em.hooks = hooks
            em.tag, em.own = tag, own
            em.patched = patched.get(tag, set())
            if swapped:
                em.external = ext
            em.out.extend(header)
            for f in ufuncs[k:k + per_file]:
                em.emit_func(f)
            with open(os.path.join(outdir, "rec_%02d.c" % nfiles), "w") as fp:
                fp.write("\n".join(em.out))
            nfiles += 1
    with open(os.path.join(outdir, "rec_funcs.h"), "w") as fp:
        fp.write("/* Generated by psxrecomp.py. Do not edit. */\n#pragma once\n")
        for tag, img, own, ufuncs, ext in units:
            for f in ufuncs:
                name = "%08x_%s" % (f.start, tag) if tag else "%08x" % f.start
                fp.write("void f_%s(void);\n" % name)
                if (name if tag else f.start) in hooks:
                    fp.write("void rec_%s(void);   /* the recompiled original of a hooked function */\n" % name)
    ov_names = set("%08x_%s" % (f.start, g[0]) for g in groups for f in g[3])
    missing = set(h for h in hooks if isinstance(h, int)) - set(f.start for f in funcs)
    missing |= set(int(h[:8], 16) for h in hooks if not isinstance(h, int) and h not in ov_names)
    if missing:
        print("ERROR: hooks name addresses that are not functions: %s" % ", ".join("%08x" % h for h in sorted(missing)),
              file=sys.stderr)
        return 1
    with open(os.path.join(outdir, "rec_table.c"), "w") as fp:
        fp.write('/* Generated by psxrecomp.py. Do not edit. */\n#include "psx_rec.h"\n#include "rec_funcs.h"\n')
        fp.write("const psx_func_entry psx_func_table[] = {\n")
        for f in funcs:
            fp.write("  {0x%08x, f_%08x},\n" % (f.start, f.start))
        fp.write("};\nconst unsigned psx_func_count = %d;\n" % len(funcs))
        if swapped:
            # Swapped overlays: each function with its overlay's index and its first instruction word, by address.
            ents = sorted((f.start, g, gr[0], gr[1].word(f.start)) for g, gr in enumerate(groups) for f in gr[3])
            fp.write("const psx_ovl_desc psx_ovl_list[] = {\n")
            # Residency key: two code words (function starts) no other overlay has at that address. Not the header:
            # games write into it after loading (seen: the mode's name).
            def word_at(gr, a):
                return struct.unpack_from("<I", gr[5], a - gr[4])[0] if gr[4] <= a < gr[4] + len(gr[5]) - 3 else None
            for gi, gr in enumerate(groups):
                keys = [a for a in sorted(f.start for f in gr[3])
                        if all(word_at(o, a) != word_at(gr, a) for oi, o in enumerate(groups) if oi != gi)][:2]
                if len(keys) < 2:
                    print("ERROR: overlay %s has no two code words that tell it from the others" % gr[0], file=sys.stderr)
                    return 1
                fp.write("  {0x%08x, 0x%08x, 0x%08x, 0x%08x},   /* %s */\n"
                         % (keys[0], word_at(gr, keys[0]), keys[1], word_at(gr, keys[1]), gr[0]))
            fp.write("};\nconst psx_ovl_entry psx_ovl_table[] = {\n")
            for a, g, tag, w in ents:
                fp.write("  {0x%08x, f_%08x_%s, %d, 0x%08x},\n" % (a, a, tag, g, w))
            fp.write("};\nconst unsigned psx_ovl_count = %d;\n" % len(ents))
        fp.write("const uint32_t psx_exe_pc0 = 0x%08x, psx_exe_base = 0x%08x, psx_exe_size = 0x%x, psx_exe_sp = 0x%08x;\n"
                 % (exe.pc0, exe.base, exe.size, exe.sp))
    allf = funcs + [f for g in groups for f in g[3]]
    ninsn = sum(len(f.addrs) for f in allf)
    tables = sum(len(f.tables) for f in allf)
    if swapped:
        print("psxrecomp: swapped overlays: %s" % ", ".join("%s %d" % (g[0], len(g[3])) for g in groups))
    print("psxrecomp: %d functions (%d with problems), %d instructions, %d jump tables, %d files"
          % (len(allf), bad, ninsn, tables, nfiles))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
