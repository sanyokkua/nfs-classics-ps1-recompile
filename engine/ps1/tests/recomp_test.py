#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""The recompiler against the interpreter: a program of random functions (every instruction, load delays, branches with work in
the delay slot, loops, calls, a jump table) is made, recompiled, compiled and run both ways (recomp_test.c).

    recomp_test.py [folder for the build] [seed]"""
import os, random, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BASE = 0x80010000
FUNCTIONS = 300
FREE = [2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25]       # registers a random instruction may write


def i_type(op, rs, rt, imm): return op << 26 | rs << 21 | rt << 16 | (imm & 0xFFFF)
def r_type(fn, rs, rt, rd, sa=0): return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn


def plain(rnd):
    """One instruction that is no branch."""
    a, b, d = rnd.choice(FREE), rnd.choice(FREE + [0, 16]), rnd.choice(FREE)
    kind = rnd.random()
    if kind < 0.35:
        fn = rnd.choice([0, 2, 3, 4, 6, 7, 16, 18, 33, 35, 36, 37, 38, 39, 42, 43])
        return r_type(fn, 0 if fn < 4 else a, b, d, rnd.randrange(32) if fn < 4 else 0)
    if kind < 0.42:
        return r_type(rnd.choice([17, 19, 24, 25, 26, 27]), a, b, 0)
    if kind < 0.62:
        return i_type(rnd.choice([9, 10, 11, 12, 13, 14, 15]), a, d, rnd.randrange(65536))
    if kind < 0.70:                             # the GTE's registers and a command
        r = rnd.randrange(32)
        return rnd.choice([18 << 26 | d << 16 | r << 11, 18 << 26 | 2 << 21 | d << 16 | r << 11, 18 << 26 | 4 << 21 | a << 16 | r << 11,
                           18 << 26 | 6 << 21 | a << 16 | r << 11, 18 << 26 | 1 << 25 | rnd.randrange(1 << 25)])
    base = rnd.choice([16, 16, 16, 17, 18])     # RAM, scratchpad, hardware
    op = rnd.choice([32, 33, 34, 35, 36, 37, 38, 40, 41, 42, 43, 46, 50, 58] if base != 18 else [32, 33, 35, 36, 37, 40, 41, 43])
    return i_type(op, base, rnd.choice(FREE), rnd.randrange(-64, 64))


LOADS = (32, 33, 34, 35, 36, 37, 38)


def quiet(rnd):
    """An instruction that leaves no load under way: what stands before a label or in a delay slot. The recompiler follows a load
    into the next instruction only, not over a jump; assemblers never leave one there."""
    while True:
        w = plain(rnd)
        if w >> 26 not in LOADS: return w


def run_of(rnd, n):
    """That many instructions. A load is followed by one that reads the old value now and then, but not by a second load of it."""
    words = []
    while len(words) < n:
        w = plain(rnd)
        if words and words[-1] >> 26 in LOADS and w >> 26 in LOADS and (words[-1] >> 16 & 31) in (w >> 21 & 31, w >> 16 & 31): continue
        words.append(w)
    return words[:-1] + [quiet(rnd)] if n else []


def function(rnd, at, callees):
    """The words of one function at that address."""
    code = [i_type(9, 29, 29, -32), i_type(43, 29, 31, 28), i_type(43, 29, 19, 24)]
    here = lambda: at + 4 * len(code)
    for _ in range(rnd.randrange(2, 7)):
        code += run_of(rnd, rnd.randrange(1, 12))
        shape = rnd.random()
        if shape < 0.45:                        # over a few instructions
            n = rnd.randrange(1, 6)
            op = rnd.choice([1, 4, 5, 6, 7])
            rt = rnd.choice([0, 1]) if op == 1 else 0 if op in (6, 7) else rnd.choice(FREE)
            code += [i_type(op, rnd.choice(FREE), rt, n + 1), quiet(rnd)] + run_of(rnd, n)
        elif shape < 0.7:                       # three times round, counted in s3
            body = run_of(rnd, rnd.randrange(1, 6))
            code += [i_type(9, 0, 19, 3)] + body + [i_type(9, 19, 19, -1), i_type(7, 19, 0, -(len(body) + 2)), quiet(rnd)]
        elif callees:
            code += [3 << 26 | (rnd.choice(callees) & 0xFFFFFFF) >> 2, quiet(rnd)]
    if not callees and rnd.random() < 0.3:      # a table of four ways
        table = here() + 4 * 14
        ways = table + 16
        code += [r_type(36, rnd.choice(FREE), 0, 8) | 0, i_type(12, rnd.choice(FREE), 8, 3), i_type(11, 8, 9, 4), i_type(4, 9, 0, 4 * 3 + 9), 0,
                 r_type(0, 0, 8, 8, 2), i_type(15, 0, 9, (table + 0x8000) >> 16), r_type(33, 9, 8, 9), i_type(35, 9, 9, table & 0xFFFF), 0,
                 r_type(8, 9, 0, 0), 0, 0, 0]
        code += [ways + 8 * i for i in range(4)]
        for i in range(4): code += [2 << 26 | ((ways + 32) & 0xFFFFFFF) >> 2, quiet(rnd)]
    code += [i_type(35, 29, 31, 28), i_type(35, 29, 19, 24), quiet(rnd), r_type(8, 31, 0, 0), i_type(9, 29, 29, 32)]
    return code


def main():
    out = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else tempfile.mkdtemp()
    rnd = random.Random(int(sys.argv[2]) if len(sys.argv) > 2 else 1)
    os.makedirs(out, exist_ok=True)
    code, starts = [], []
    for i in range(FUNCTIONS):
        at = BASE + 4 * len(code)
        starts.append(at)
        code += function(rnd, at, starts[-9:-1] if i > 60 and i % 3 == 0 else [])
    text = struct.pack('<%dI' % len(code), *code)
    text += bytes(-len(text) % 2048)
    header = struct.pack('<8s8x12I', b'PS-X EXE', starts[-1], 0, BASE, len(text), 0, 0, 0, 0, 0x801FFFF0, 0, 0, 0)
    exe = os.path.join(out, 'test.exe')
    with open(exe, 'wb') as f: f.write(header + bytes(2048 - len(header)) + text)
    config = os.path.join(out, 'test.json')
    with open(config, 'w') as f: f.write('{"seeds": [%s], "funcs_per_file": 400}' % ', '.join('"%08x"' % a for a in starts))
    subprocess.run([sys.executable, '-I', os.path.join(HERE, '../recomp/psxrecomp.py'), exe, config, os.path.join(out, 'gen')], check=True, stdout=subprocess.DEVNULL)
    gen = [os.path.join(out, 'gen', n) for n in sorted(os.listdir(os.path.join(out, 'gen'))) if n.endswith('.c')]
    program = os.path.join(out, 'recomp_test')
    subprocess.run(['clang', '-std=gnu11', '-O1', '-w', '-I' + os.path.join(HERE, '../cpu'), '-I' + os.path.join(out, 'gen'), os.path.join(HERE, 'recomp_test.c'),
                    os.path.join(HERE, '../cpu/psx_interp.c'), *gen, '-o', program], check=True)
    return subprocess.run([program, exe]).returncode


if __name__ == '__main__':
    sys.exit(main())
