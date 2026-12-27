/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* Runs every function recomp_test.py made, as compiled C and in the interpreter, from the same state, and compares registers, RAM,
 * scratchpad, what hardware and kernel were asked, and the cycles. */
#include "psx_rec.h"
#include <stdio.h>
#include <stdlib.h>

PsxCpu R;
int psx_cpi4 = 4;
uint8_t psx_ram[0x200000], psx_scratch[0x400];
static uint32_t gte[64], cop0[32];
static uint64_t asked;

static uint32_t mix(uint32_t x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16; return x; }
static void ask(uint64_t what) { asked = (asked ^ what) * 1099511628211ull; }
uint32_t psx_io_r32(uint32_t p) { ask(p | 1ull << 32); return mix(p); }
uint32_t psx_io_r16(uint32_t p) { ask(p | 2ull << 32); return mix(p) & 0xFFFF; }
uint32_t psx_io_r8(uint32_t p) { ask(p | 3ull << 32); return mix(p) & 0xFF; }
void psx_io_w32(uint32_t p, uint32_t v) { ask(p | 4ull << 32); ask(v); }
void psx_io_w16(uint32_t p, uint32_t v) { ask(p | 5ull << 32); ask(v & 0xFFFF); }
void psx_io_w8(uint32_t p, uint32_t v) { ask(p | 6ull << 32); ask(v & 0xFF); }
void psx_events(void) { R.next_event = INT64_MAX; }
void psx_syscall(uint32_t pc) { ask(pc | 7ull << 32); }
void psx_break(uint32_t pc) { ask(pc | 8ull << 32); }
void psx_fell_off(uint32_t f) { fprintf(stderr, "fell off %08x\n", f); exit(3); }
uint32_t cop0_read(int r) { return cop0[r]; }
void cop0_write(int r, uint32_t v) { cop0[r] = v; }
void cop0_rfe(void) { ask(9ull << 32); }
uint32_t gte_read_data(int r) { return gte[r]; }
uint32_t gte_read_ctrl(int r) { return gte[32 + r]; }
void gte_write_data(int r, uint32_t v) { gte[r] = v; }
void gte_write_ctrl(int r, uint32_t v) { gte[32 + r] = v; }
void gte_command(uint32_t op) { for (int i = 0; i < 64; i++) gte[i] = mix(gte[i] ^ op); }
void psx_bios_call(uint32_t a) { ask(a | (uint64_t)R.r[9] << 32); R.r[2] = mix(a ^ R.r[9] ^ R.r[4]); }
void psx_dispatch(uint32_t a) {
    if (PSX_IS_BIOS_VECTOR(PSX_PHYS(a))) { psx_bios_call(PSX_PHYS(a)); return; }
    void (*f)(void) = psx_find_func(a);
    if (!f) { fprintf(stderr, "no function at %08x\n", a); exit(3); }
    f();
}

static uint8_t exe[0x80000];
typedef struct { PsxCpu cpu; uint8_t ram[0x200000], scratch[0x400]; uint32_t gte[64]; uint64_t asked; } State;
static State compiled, interpreted;

static void run(uint32_t f, uint32_t seed, int interpret, State *out) {
    uint32_t x = seed;
    for (unsigned i = 0; i < sizeof psx_ram; i += 4) { x = x * 1664525u + 1013904223u; memcpy(psx_ram + i, &x, 4); }
    memcpy(psx_ram + (psx_exe_base & 0x1FFFFF), exe + 0x800, psx_exe_size);
    for (unsigned i = 0; i < sizeof psx_scratch; i++) psx_scratch[i] = (uint8_t)mix(seed + i);
    memset(&R, 0, sizeof R);
    for (unsigned i = 1; i < 32; i++) { x = mix(x + i); R.r[i] = x & 1 ? x : (uint32_t)((int32_t)x >> 27); }
    for (unsigned i = 0; i < 64; i++) gte[i] = mix(seed + 900 + i);
    memset(cop0, 0, sizeof cop0);
    R.hi = mix(seed + 1); R.lo = mix(seed + 2);
    R.r[16] = 0x80100000u + (seed & 0xFFF);     /* what the test's memory instructions go through */
    R.r[17] = 0x1F800200u + (seed & 0x3F);
    R.r[18] = 0x1F801100u + (seed & 0x3F);
    R.r[29] = 0x801FF000u; R.r[31] = 0x80000F00u;
    R.next_event = INT64_MAX; asked = 1;
    if (interpret) {
        psx_interpret(f, 1, 1000000);
        if (psx_interp_status) { fprintf(stderr, "%08x: the interpreter stopped, %d\n", f, psx_interp_status); exit(3); }
    } else
        psx_find_func(f)();
    R.pc = 0; R.next_event = 0;
    out->cpu = R; out->asked = asked;
    memcpy(out->ram, psx_ram, sizeof psx_ram); memcpy(out->scratch, psx_scratch, sizeof psx_scratch); memcpy(out->gte, gte, sizeof gte);
}

int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb");
    if (argc < 2 || !f || fread(exe, 1, sizeof exe, f) < 0x800) return 2;
    fclose(f);
    unsigned checks = 0, faults = 0;
    for (unsigned i = 0; i < psx_func_count; i++)
        for (unsigned k = 0; k < 4; k++) {
            const uint32_t a = psx_func_table[i].addr;
            run(a, mix(a + k), 0, &compiled);
            run(a, mix(a + k), 1, &interpreted);
            checks++;
            if (!memcmp(&compiled, &interpreted, sizeof compiled)) continue;
            if (faults++ > 10) continue;
            printf("FAILED %08x:", a);
            for (int r = 0; r < 32; r++) if (compiled.cpu.r[r] != interpreted.cpu.r[r]) printf(" r%d %08x/%08x", r, compiled.cpu.r[r], interpreted.cpu.r[r]);
            if (compiled.cpu.hi != interpreted.cpu.hi || compiled.cpu.lo != interpreted.cpu.lo) printf(" hi/lo");
            if (compiled.cpu.cycles != interpreted.cpu.cycles) printf(" cycles %lld/%lld", compiled.cpu.cycles, interpreted.cpu.cycles);
            if (memcmp(compiled.ram, interpreted.ram, sizeof compiled.ram)) printf(" ram");
            if (memcmp(compiled.scratch, interpreted.scratch, sizeof compiled.scratch)) printf(" scratch");
            if (memcmp(compiled.gte, interpreted.gte, sizeof compiled.gte)) printf(" gte");
            if (compiled.asked != interpreted.asked) printf(" asked");
            printf("\n");
        }
    printf("recompiler: %u functions, %u checks, %u failed\n", psx_func_count, checks, faults);
    return faults != 0;
}
