/* SPDX-License-Identifier: GPL-3.0-or-later */
/* CPU differential test: run every recompiled function and the interpreter (pure mode) from the same random state
 * and compare registers, RAM, scratchpad, GTE and the log of hardware/BIOS calls. Hardware is stubbed with
 * deterministic functions shared by both sides, so only the CPU translation is tested.
 *
 *   cpu_diff <exe> [rounds] [only-func-hex|0] [shard nshards]
 *
 * With CPU_DIFF_OVERLAY=file:load-address-hex the file (a swapped overlay, loaded whole) is put in RAM too and the
 * functions of that overlay are tested instead of the executable's.
 *
 * Each run happens in a forked child (infinite loops on random data are expected; they time out on both sides).
 * Exit status: 0 when no function differs. */
#include "psx_rec.h"
#include "psx_hw.h"   /* the frame-rate plan types (stubs below) */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

PsxCpu R;
int psx_cpi4 = 4;
void hw_set_cd_speed(int f) { (void)f; }   /* games/<game>/hooks.c */
void hw_set_widescreen(int on) { (void)on; }
void hw_set_wide_frames(int on) { (void)on; }
void hw_set_gpu_list_hook(void (*fn)(uint32_t)) { (void)fn; }   /* widescreen HUD (off in this test) */
int hw_gpu_list_walk(uint32_t m, void (*fn)(uint32_t, unsigned, void *), void *u) { (void)m; (void)fn; (void)u; return 0; }
void hw_hud_mark_packet(uint32_t a, unsigned n, int m) { (void)a; (void)n; (void)m; }
void hw_hud_clear(void) {}
void hw_set_hud_keep(const int16_t *r, int n) { (void)r; (void)n; }
int hw_mid_wanted(void) { return 0; }
int hw_present_mid(void) { return 0; }
void hw_set_intro_skip(uint16_t b) { (void)b; }
uint64_t hw_fields;                                 /* hooks.c (60 fps renders; off in this test) */
int64_t hw_field_end_cycles;
void psx_call(uint32_t a) { (void)a; }
void hw_set_gpu_speed(int s) { (void)s; }
int hw_running_late(void) { return 0; }
HwFieldPlan hw_field_plan(int row, int32_t step) { (void)row; (void)step; HwFieldPlan p = { 0, 1 }; return p; }
HwFieldPlan hw_field_plan_now(void) { HwFieldPlan p = { 0, 1 }; return p; }
void hw_picture_tag(double step, int kind) { (void)step; (void)kind; }
int hw_precise_wanted(void) { return 0; }
void hw_precise_enlarged(float scale, void (*fn)(void)) { (void)scale; fn(); }
uint16_t hw_test_buttons;
void hw_precise_vertex(uint32_t w, float x, float y, float z) { (void)w; (void)x; (void)y; (void)z; }
uint8_t psx_ram[0x200000];
uint8_t psx_scratch[0x400];

static uint32_t gte_d[32], gte_c[32], cop0[32];
static uint64_t logh = 1469598103934665603ull;  /* FNV-1a over every stubbed hardware interaction */
static int mode_pure;

static void logv(uint64_t v) { for (int i = 0; i < 8; i++) { logh ^= (v >> (i * 8)) & 0xFF; logh *= 1099511628211ull; } }
static uint32_t mix(uint32_t x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16; return x; }

uint32_t psx_io_r32(uint32_t p) { logv(0x100000000ull | p); return mix(p); }
uint32_t psx_io_r16(uint32_t p) { logv(0x200000000ull | p); return mix(p) & 0xFFFF; }
uint32_t psx_io_r8(uint32_t p) { logv(0x300000000ull | p); return mix(p) & 0xFF; }
void psx_io_w32(uint32_t p, uint32_t v) { logv(((uint64_t)v << 32) | p); }
void psx_io_w16(uint32_t p, uint32_t v) { logv(((uint64_t)(v & 0xFFFF) << 32) | p | 1); }
void psx_io_w8(uint32_t p, uint32_t v) { logv(((uint64_t)(v & 0xFF) << 32) | p | 2); }
void psx_events(void) { R.next_event = R.cycles + 1000000; }
void psx_syscall(uint32_t pc) { (void)pc; logv(0x5C000000ull | R.r[4]); R.r[2] = mix(R.r[4]); }
void psx_break(uint32_t pc) { (void)pc; logv(0xB4000000ull); }
void psx_fell_off(uint32_t f) { fprintf(stderr, "fell off %08x\n", f); _exit(3); }
uint32_t cop0_read(int r) { return cop0[r]; }
void cop0_write(int r, uint32_t v) { cop0[r] = v; logv(0xC0000000ull | r); }
void cop0_rfe(void) { logv(0xC0FE); }
uint32_t gte_read_data(int r) { return gte_d[r]; }
uint32_t gte_read_ctrl(int r) { return gte_c[r]; }
void gte_write_data(int r, uint32_t v) { gte_d[r] = v; }
void gte_write_ctrl(int r, uint32_t v) { gte_c[r] = v; }
void gte_command(uint32_t op) {
    for (int i = 0; i < 32; i++) gte_d[i] = mix(gte_d[i] ^ op ^ gte_c[i] ^ (uint32_t)i);
}
void psx_bios_call(uint32_t a) { logv(((uint64_t)a << 32) | R.r[9]); R.r[2] = mix(a ^ R.r[9] ^ R.r[4]); }


void psx_dispatch(uint32_t a) {
    uint32_t p = PSX_PHYS(a);
    if (PSX_IS_BIOS_VECTOR(p)) { psx_bios_call(p); return; }
    void (*f)(void) = psx_find_func(a);
    if (f) { f(); return; }
    psx_interpret(a, 0, 50000000);
    if (psx_interp_status) _exit(4);
}

typedef struct {
    uint32_t r[32], hi, lo;
    uint64_t ram, scratch, gte, log;
    int status;
} Result;

static uint64_t fnv(const void *p, size_t n) {
    const uint8_t *b = p; uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}

static uint8_t exe_bytes[0x200000], ovl_bytes[0x200000];
static size_t exe_len, ovl_len;
static uint32_t ovl_base;

static void setup(uint32_t seed) {
    uint32_t x = seed * 2654435761u + 1;
    for (size_t i = 0; i < sizeof psx_ram; i += 4) { x = mix(x + (uint32_t)i); memcpy(psx_ram + i, &x, 4); }
    memcpy(psx_ram + (psx_exe_base & 0x1FFFFF), exe_bytes + 0x800, psx_exe_size);
    if (ovl_len) memcpy(psx_ram + (ovl_base & 0x1FFFFF), ovl_bytes, ovl_len);
    for (int i = 0; i < 0x400; i++) psx_scratch[i] = (uint8_t)mix(seed ^ (uint32_t)i);
    memset(&R, 0, sizeof R);
    for (int i = 1; i < 32; i++) {
        x = mix(x ^ (uint32_t)i);
        /* Mostly pointers into the upper RAM (data area), sometimes small integers. */
        R.r[i] = (x & 3) ? 0x80100000u + (mix(x) & 0xEFFFC) : (mix(x) & 0xFF);
    }
    R.r[29] = 0x801FF000u;
    R.r[31] = 0x80000F00u;  /* sentinel return address: never code */
    R.next_event = 1ll << 62;
    for (int i = 0; i < 32; i++) { gte_d[i] = mix(seed + 100 + (uint32_t)i); gte_c[i] = mix(seed + 200 + (uint32_t)i); cop0[i] = 0; }
    logh = 1469598103934665603ull;
}

static Result run(uint32_t func, uint32_t seed, int pure) {
    int fd[2];
    Result res; memset(&res, 0, sizeof res);
    if (pipe(fd)) { perror("pipe"); exit(2); }
    pid_t pid = fork();
    if (pid == 0) {
        close(fd[0]);
        setup(seed);
        alarm(1);
        mode_pure = pure;
        if (pure) {
            psx_interpret(func, 1, 30000000);
            res.status = psx_interp_status ? 10 + psx_interp_status : 0;
        } else {
            psx_find_func(func)();
        }
        memcpy(res.r, R.r, sizeof R.r); res.hi = R.hi; res.lo = R.lo;
        res.ram = fnv(psx_ram, sizeof psx_ram); res.scratch = fnv(psx_scratch, sizeof psx_scratch);
        res.gte = fnv(gte_d, sizeof gte_d) ^ fnv(gte_c, sizeof gte_c); res.log = logh;
        if (write(fd[1], &res, sizeof res) != sizeof res) _exit(5);
        _exit(0);
    }
    close(fd[1]);
    ssize_t n = read(fd[0], &res, sizeof res);
    close(fd[0]);
    int st; waitpid(pid, &st, 0);
    if (n != sizeof res) { memset(&res, 0, sizeof res); res.status = WIFSIGNALED(st) ? 100 + WTERMSIG(st) : 200 + WEXITSTATUS(st); }
    return res;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: cpu_diff <exe> [rounds] [func]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    exe_len = fread(exe_bytes, 1, sizeof exe_bytes, f);
    fclose(f);
    int rounds = argc > 2 ? atoi(argv[2]) : 2;
    uint32_t only = argc > 3 ? (uint32_t)strtoul(argv[3], 0, 16) : 0;
    unsigned shard = argc > 5 ? (unsigned)atoi(argv[4]) : 0, nshards = argc > 5 ? (unsigned)atoi(argv[5]) : 1;
    const char *ov = getenv("CPU_DIFF_OVERLAY");
    int ovl_idx = -1;
    if (ov && strchr(ov, ':')) {
        char path[1024];
        snprintf(path, sizeof path, "%.*s", (int)(strchr(ov, ':') - ov), ov);
        ovl_base = (uint32_t)strtoul(strchr(ov, ':') + 1, 0, 16);
        FILE *o = fopen(path, "rb");
        if (!o) { perror(path); return 2; }
        ovl_len = fread(ovl_bytes, 1, sizeof ovl_bytes, o);
        fclose(o);
        setup(1);
        for (unsigned k = 0; ovl_idx < 0 && k < psx_ovl_count; k++) {
            const psx_ovl_desc *d = &psx_ovl_list[psx_ovl_table[k].ovl];
            uint32_t w0, w1;
            memcpy(&w0, psx_ram + (d->a0 & 0x1FFFFF), 4); memcpy(&w1, psx_ram + (d->a1 & 0x1FFFFF), 4);
            if (w0 == d->w0 && w1 == d->w1) ovl_idx = (int)psx_ovl_table[k].ovl;
        }
        if (ovl_idx < 0) { fprintf(stderr, "cpu_diff: %s is no known overlay at %08x\n", path, ovl_base); return 2; }
    }
    int same = 0, differ = 0, loops = 0, other = 0;
    const unsigned count = ovl_idx >= 0 ? psx_ovl_count : psx_func_count;
    for (unsigned i = 0; i < count; i++) {
        if (ovl_idx >= 0 && psx_ovl_table[i].ovl != (uint32_t)ovl_idx) continue;
        uint32_t a = ovl_idx >= 0 ? psx_ovl_table[i].addr : psx_func_table[i].addr;
        if (only && a != only) continue;
        if (i % nshards != shard) continue;
        for (int k = 0; k < rounds; k++) {
            uint32_t seed = a ^ (uint32_t)(k * 7919);
            Result c = run(a, seed, 0), p = run(a, seed, 1);
            int c_loop = c.status == 100 + SIGALRM, p_loop = p.status == 11 || p.status == 100 + SIGALRM;
            if (c_loop && p_loop) { loops++; continue; }
            if (c.status || p.status) {
                other++;
                if (only || other <= 20) printf("%08x seed %u: status compiled %d interp %d\n", a, seed, c.status, p.status);
                continue;
            }
            if (memcmp(&c, &p, sizeof c) == 0) { same++; continue; }
            differ++;
            if (only || differ <= 30) {
                printf("%08x seed %u DIFFERS:", a, seed);
                for (int r = 0; r < 32; r++) if (c.r[r] != p.r[r]) printf(" r%d %08x/%08x", r, c.r[r], p.r[r]);
                if (c.hi != p.hi) printf(" hi"); if (c.lo != p.lo) printf(" lo");
                if (c.ram != p.ram) printf(" ram"); if (c.scratch != p.scratch) printf(" scratch");
                if (c.gte != p.gte) printf(" gte"); if (c.log != p.log) printf(" log");
                printf("\n");
            }
        }
    }
    printf("cpu_diff: %d same, %d differ, %d loop on both sides, %d other (crash/timeout on one side)\n",
           same, differ, loops, other);
    return differ ? 1 : 0;
}
