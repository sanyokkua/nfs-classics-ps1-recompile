/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The kernel's functions against the documentation. The "game" is C functions at made-up addresses; memory, registers, the
 * interrupt controller, a controller port and a disc are small stand-ins. */
#define _XOPEN_SOURCE 600
#define _DARWIN_C_SOURCE
#include "../cpu/psx_rec.h"
#include "../kernel/kernel.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <ucontext.h>

#pragma clang diagnostic ignored "-Wdeprecated-declarations" /* ucontext */

static int checks, faults;

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %llX, expected %llX\n", line, what, (long long)got, (long long)want);
}
static void same_text(int line, const char *got, const char *want)
{
    checks++;
    if (!strcmp(got, want)) return;
    faults++;
    printf("FAILED line %d: the text is \"%s\", expected \"%s\"\n", line, got, want);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))
#define TEXT(got, want) same_text(__LINE__, got, want)

/* ---- the console ---- */

PsxCpu R;
uint8_t psx_ram[0x200000], psx_scratch[0x400];
static uint32_t i_stat, i_mask, cop0[32], io_words[0x1000];
static int in_exception, raise_after = -1, raise_what;
static char printed[4096], logged[4096];

/* A controller port: a byte takes 1088 cycles, /ACK comes 300 later. pad_reply is what follows the address byte. */
static uint8_t pad_reply[2][40], pad_sent[2][40];
static int pad_length[2], port_place, port_select;
static uint32_t port_control;
static int64_t byte_at, ack_at;
static uint8_t port_byte;
static int port_full, port_ack;

static void port_time(void)
{
    if (byte_at && R.cycles >= byte_at) byte_at = 0, port_full = 1;
    if (ack_at && R.cycles >= ack_at) ack_at = 0, port_ack = 1, i_stat |= 0x80;
}

uint32_t psx_io_r32(uint32_t p)
{
    port_time();
    if (p == 0x1F801070) return i_stat;
    if (p == 0x1F801074) return i_mask;
    if (p == 0x1F801040) return port_full = 0, port_byte;
    if (p == 0x1F801044) return 5u | (uint32_t)port_full << 1 | (uint32_t)port_ack << 9;
    if (p == 0x1F801814) return 0x14000000; /* idle, no DMA */
    return io_words[(p & 0x3FFF) >> 2];
}
uint32_t psx_io_r16(uint32_t p) { return psx_io_r32(p & ~3u) >> (p & 2) * 8 & 0xFFFF; }
uint32_t psx_io_r8(uint32_t p) { return psx_io_r32(p & ~3u) >> (p & 3) * 8 & 0xFF; }

void psx_io_w32(uint32_t p, uint32_t v)
{
    if (p == 0x1F801070) i_stat &= v;
    else if (p == 0x1F801074) i_mask = v;
    else io_words[(p & 0x3FFF) >> 2] = v;
}
void psx_io_w16(uint32_t p, uint32_t v)
{
    if (p == 0x1F80104A) {
        int n = (int)(v >> 13 & 1);
        if (!(v & 2)) port_place = 0;
        if (v & 2 && (!(port_control & 2) || n != port_select)) port_place = 0;
        port_select = n, port_control = v;
        if (v & 0x10) port_ack = 0;
        return;
    }
    if (p & 2) io_words[(p & 0x3FFF) >> 2] = (io_words[(p & 0x3FFF) >> 2] & 0xFFFF) | v << 16;
    else io_words[(p & 0x3FFF) >> 2] = (io_words[(p & 0x3FFF) >> 2] & 0xFFFF0000) | (v & 0xFFFF);
}
void psx_io_w8(uint32_t p, uint32_t v)
{
    if (p != 0x1F801040) return;
    int n = port_select, at = port_place++, answers = pad_length[n] && at <= pad_length[n];
    if (at < 40) pad_sent[n][at] = (uint8_t)v;
    port_byte = answers && at ? pad_reply[n][at - 1] : 0xFF;
    byte_at = R.cycles + 1088;
    if (answers && at < pad_length[n]) ack_at = byte_at + 300;
}

uint32_t cop0_read(int reg) { return cop0[reg]; }
void cop0_write(int reg, uint32_t v) { cop0[reg] = v; }
int cpu_in_exception(void) { return in_exception; }
void cpu_set_in_exception(int on) { in_exception = on; }

/* As the CPU side does it: the interrupt-enable bits are pushed before and popped afterwards. */
static void interrupts(void)
{
    if (in_exception || !(i_stat & i_mask) || (cop0[12] & 0x401) != 0x401) return;
    cop0[12] = (cop0[12] & ~0x3Fu) | (cop0[12] << 2 & 0x3F);
    bios_exception();
    cop0[12] = (cop0[12] & ~0xFu) | (cop0[12] >> 2 & 0xF);
}
void psx_events(void)
{
    if (raise_after >= 0 && !raise_after--) i_stat |= (uint32_t)raise_what;
    port_time();
    interrupts();
    R.next_event = R.cycles + 1;
}

/* ---- the game: function n is at 80100000h + n * 16 ---- */

typedef void (*GameFn)(void);
static GameFn game[64];
static int game_count, wild;
static uint32_t at(GameFn fn)
{
    for (int i = 0; i < game_count; i++)
        if (game[i] == fn) return 0x80100000u + (uint32_t)i * 16;
    game[game_count] = fn;
    return 0x80100000u + (uint32_t)game_count++ * 16;
}
void psx_call(uint32_t addr)
{
    uint32_t n = ((addr & 0x1FFFFFFF) - 0x100000) / 16, ra = R.r[31];
    if (bios_dispatch_kernel(addr)) return;
    if (n < (uint32_t)game_count) game[n]();
    else wild++;
    R.r[31] = ra;
}

static ucontext_t contexts[BIOS_THREADS];
static void *stacks[BIOS_THREADS];
static void (*start_fn)(int);
static int start_thread;
static void trampoline(void) { start_fn(start_thread); }
void bios_thread_switch(int from, int to, int fresh, void (*entry)(int))
{
    if (fresh) {
        if (!stacks[to]) stacks[to] = malloc(1 << 20);
        getcontext(&contexts[to]);
        contexts[to].uc_stack.ss_sp = stacks[to], contexts[to].uc_stack.ss_size = 1 << 20, contexts[to].uc_link = NULL;
        makecontext(&contexts[to], trampoline, 0);
        start_fn = entry, start_thread = to;
    }
    swapcontext(&contexts[from], &contexts[to]);
}

/* A disc with one program: 1000h bytes for 80020000h */
int bios_cd_find(const char *path, uint32_t *lba, uint32_t *size)
{
    if (strcmp(path, "\\GAME.EXE;1")) return 0;
    *lba = 100, *size = 0x1800;
    return 1;
}
int bios_cd_read(uint32_t lba, void *sector)
{
    uint32_t *w = sector;
    memset(sector, (int)lba, 2048);
    if (lba == 100) w[4] = 0x80020000, w[5] = 0x1234, w[6] = 0x80020000, w[7] = 0x1000, w[10] = 0x80030000, w[11] = 8, w[12] = 0;
    return lba >= 100 && lba < 103;
}

static void tty(const char *text) { strncat(printed, text, sizeof printed - strlen(printed) - 1); }
static void log_line(const char *text) { strncat(logged, text, sizeof logged - strlen(logged) - 1); }

/* ---- calls ---- */

static uint32_t call(uint32_t vector, uint32_t fn, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    R.r[4] = a, R.r[5] = b, R.r[6] = c, R.r[7] = d, R.r[9] = fn;
    psx_bios_call(vector);
    return R.r[2];
}
#define PICK(_1, _2, _3, _4, _5, n, ...) n
#define A(...) CALLN(0xA0, __VA_ARGS__)
#define B(...) CALLN(0xB0, __VA_ARGS__)
#define C(...) CALLN(0xC0, __VA_ARGS__)
#define CALLN(v, ...) PICK(__VA_ARGS__, CALL4, CALL3, CALL2, CALL1, CALL0, 0)(v, __VA_ARGS__)
#define CALL0(v, f) call(v, f, 0, 0, 0, 0)
#define CALL1(v, f, a) call(v, f, (uint32_t)(a), 0, 0, 0)
#define CALL2(v, f, a, b) call(v, f, (uint32_t)(a), (uint32_t)(b), 0, 0)
#define CALL3(v, f, a, b, c) call(v, f, (uint32_t)(a), (uint32_t)(b), (uint32_t)(c), 0)
#define CALL4(v, f, a, b, c, d) call(v, f, (uint32_t)(a), (uint32_t)(b), (uint32_t)(c), (uint32_t)(d))
#define W(a) psx_r32(a)
#define BAD 0xFFFFFFFFu

enum { BUF = 0x80040000, S1 = 0x80050000, S2 = 0x80051000, S3 = 0x80052000 };

static uint32_t text_at(uint32_t to, const char *s) { return memcpy(psx_ram + (to & 0x1FFFFF), s, strlen(s) + 1), to; }
static const char *text(uint32_t from) { return (const char *)psx_ram + (from & 0x1FFFFF); }
#define T1(s) text_at(S1, s)
#define T2(s) text_at(S2, s)

static uint32_t syscall(uint32_t fn)
{
    R.r[4] = fn;
    psx_syscall_hle(0);
    return R.r[2];
}

static void start(void)
{
    memset(&R, 0, sizeof R), memset(io_words, 0, sizeof io_words);
    i_stat = i_mask = 0, in_exception = 0, raise_after = -1;
    memset(pad_length, 0, sizeof pad_length);
    cop0[12] = 0x401;
    R.r[29] = 0x801FFF00, R.r[31] = 0x80010000;
    printed[0] = logged[0] = 0;
    bios_tty = tty, bios_log = log_line;
    bios_init();
}
static void raise_irq(uint32_t bits) { i_stat |= bits, interrupts(); }

/* ---- the tests ---- */

static void tables(void)
{
    start();
    EQ(W(0x104), 0x20), EQ(W(0x10C), 4), EQ(W(0x114), 4 * 0xC0), EQ(W(0x124), 16 * 0x1C), EQ(W(0x144), 16 * 0x2C);
    EQ(W(0x154), 10 * 0x50), EQ(W(0x60), 2), EQ(W(0x68), 0xFF);
    EQ(W(0x120) >> 16, 0xA000), EQ((W(0x120) & 0xFFFF) >= 0xE000, 1);
    EQ(W(W(0x108)), W(0x110)), EQ(W(W(0x110)), 0x4000), EQ(W(W(0x110) + 0xC0), 0x1000);
    EQ(W(0), 3), EQ(W(4), 0x275A0C80), EQ(W(0x80), 0x3C1A0000), EQ(W(0x8C), 0);
    EQ(B(0x56), 0x674), EQ(B(0x57), 0x874), EQ(W(0x674 + 6 * 4), 0xC80);
    EQ(W(0x200), W(0x874 + 0x32 * 4)), EQ(W(0x200 + 0x3E * 4), W(0x874 + 0x3F * 4));
    /* A function by the address from its table; a table entry of the game */
    T1("abc"), R.r[4] = S1, EQ(bios_dispatch_kernel(W(0x200 + 0x1B * 4)), 1), EQ(R.r[2], 3);
    EQ(bios_dispatch_kernel(0x80000000u | W(0x200 + 0x1B * 4)), 1);
    EQ(bios_dispatch_kernel(0x80010000), 0), EQ(bios_dispatch_kernel(0x1004), 0), EQ(bios_dispatch_kernel(0xBFC00000), 0);
    /* The library's patches write into the handler and behind B0:5B, and look for the card's early handler */
    B(0x4A, 1);
    EQ((W(0xC80 + 0x70) & 0xFFFF) << 16 | (W(0xC80 + 0x74) & 0xFFFF), 0x6C00);
    uint32_t pad = W(0x874 + 0x5B * 4);
    psx_w32(pad + 0x9C8, 1), psx_w32(pad + 0x1988, 0), EQ(B(0x5B, 1), 0), EQ(B(0x5B, 0), 1);
    /* GetConf's values by its first two instructions, and by the call */
    uint32_t get = W(0x474), conf = ((W(get) & 0xFFFF) << 16) + (W(get + 4) & 0xFFFF) - 8;
    EQ(W(conf), 4), EQ(W(conf + 4), 16), EQ(W(conf + 8), 0x801FFF00);
    A(0x9D, BUF, BUF + 4, BUF + 8), EQ(W(BUF), 16), EQ(W(BUF + 4), 4), EQ(W(BUF + 8), 0x801FFF00);
    A(0x9C, 32, 8, 0x801F0000), EQ(W(0x124), 32 * 0x1C), EQ(W(0x114), 8 * 0xC0);
    /* Not provided: one line, 0 */
    logged[0] = 0, EQ(A(0x52), 0), TEXT(logged, "kernel: A0:52 is not provided (from 80010000)");
    EQ(A(0x52), 0), EQ(strlen(logged), 45), EQ(C(0x80 + 0x56), 0x674); /* C0:80h and up is B0 */
    logged[0] = 0, EQ(A(0x1234), 0), EQ(strlen(logged) > 0, 1);
    EQ(B(0x51, 0x8140), BAD);
}

static void memory(void)
{
    start();
    T1("abcdef");
    EQ(A(0x2A, S2, S1, 7), S2), TEXT(text(S2), "abcdef"), EQ(A(0x2A, 0, S1, 7), 0), EQ(A(0x2A, S2, S1, 0x80000000), S2);
    EQ(A(0x27, S1, S3, 7), S1), TEXT(text(S3), "abcdef");
    EQ(A(0x2B, S2, 0x178, 3), S2), TEXT(text(S2), "xxxdef"), EQ(A(0x2B, S2, 0, 0), 0), EQ(A(0x2B, 0, 0, 5), 0);
    EQ(A(0x28, S2, 2), S2), EQ(psx_r8(S2 + 1), 0), EQ(psx_r8(S2 + 2), 'x'), EQ(A(0x28, S2, -1), 0);
    T1("abcdefgh"), EQ(A(0x2C, S1 + 2, S1, 4), S1 + 2), TEXT(text(S1), "ababcdeh"); /* one byte more */
    T1("abcdefgh"), A(0x2C, S1, S1 + 2, 4), TEXT(text(S1), "cdefefgh");
    T1("abXe"), T2("abYa"), EQ(A(0x2D, S1, S2, 4), 4), EQ(A(0x2D, S1, S2, 2), 0), EQ(A(0x2D, 0, S2, 2), 0);
    EQ(A(0x2E, S1, 'X', 4), S1 + 2), EQ(A(0x2E, S1, 'X', 2), 0);
}

static void strings(void)
{
    start();
    T1("abc"), T2("def");
    EQ(A(0x15, S1, S2), S1), TEXT(text(S1), "abcdef"), EQ(A(0x15, 0, S2), 0), EQ(A(0x15, S1, 0), 0);
    T1("abc"), A(0x16, S1, S2, 2), TEXT(text(S1), "abcde"), A(0x16, S1, S2, -1), TEXT(text(S1), "abcde");
    T1("abc"), A(0x16, S1, S2, 9), TEXT(text(S1), "abcdef");
    EQ(A(0x17, T1("abc"), T2("abc")), 0), EQ(A(0x17, T1("abd"), T2("abc")), 1), EQ(A(0x17, T1("ab"), T2("abc")), -'c' & BAD);
    EQ(A(0x17, T1("\x80"), T2("a")), (uint32_t)(-128 - 'a')), EQ(A(0x17, 0, S2), BAD), EQ(A(0x17, S1, 0), 1);
    EQ(A(0x17, 0, 0), 0);
    EQ(A(0x18, T1("abX"), T2("abY"), 2), 0), EQ(A(0x18, S1, S2, 3), BAD), EQ(A(0x18, S1, S2, 0), 0);
    EQ(A(0x19, S1, T2("hello")), S1), TEXT(text(S1), "hello"), EQ(A(0x19, 0, S2), 0);
    T1("12345678"), A(0x1A, S1, T2("ab"), 5), EQ(psx_r8(S1 + 4), 0), EQ(psx_r8(S1 + 5), '6');
    T1("12345678"), A(0x1A, S1, T2("abc"), 2), TEXT(text(S1), "ab345678");
    EQ(A(0x1B, T1("hello")), 5), EQ(A(0x1B, 0), 0);
    for (uint32_t fn = 0x1C; fn <= 0x1E; fn += 2) EQ(A(fn, S1, 'l'), S1 + 2), EQ(A(fn, S1, 0), S1 + 5), EQ(A(fn, S1, 'z'), 0);
    for (uint32_t fn = 0x1D; fn <= 0x1F; fn += 2) EQ(A(fn, S1, 'l'), S1 + 3), EQ(A(fn, S1, 0), S1 + 5), EQ(A(fn, 0, 'l'), 0);
    EQ(A(0x20, S1, T2("ol")), S1 + 2), EQ(A(0x20, S1, T2("xyz")), S1), EQ(A(0x20, T1(""), S2), 0);
    EQ(A(0x21, T1("aabxaaaa"), T2("a")), 2), EQ(A(0x22, S1, S2), 0), EQ(A(0x22, S1, T2("x")), 3), EQ(A(0x22, S1, T2("z")), 8);
    EQ(A(0x24, T1("one two"), T2("two")), S1 + 4), EQ(A(0x24, S1, T2("")), 0), EQ(A(0x24, S1, T2("twx")), 0);
    EQ(A(0x24, T1("aaab"), T2("aab")), 0); /* the documented fault */
    static const char *const cut[][9] = {{"a,b,c", ",", "a", ""}, {"one two  three", " ", "one", "wo", "hree"},
        {",,TEXT,,,END", ",", "", "EXT", "ND"}, {",,TEXT,,,END", ",.", "", "", "TEXT", "", "", "END"}};
    for (int i = 0; i < 4; i++) {
        uint32_t piece = A(0x23, T1(cut[i][0]), T2(cut[i][1]));
        for (int k = 2; cut[i][k]; k++, piece = A(0x23, 0, S2)) TEXT(piece ? text(piece) : "(none)", cut[i][k]);
        EQ(piece, 0);
    }
    EQ(A(0x25, 'a'), 'A'), EQ(A(0x25, '['), '['), EQ(A(0x25, 0x17A), 'Z'), EQ(A(0x26, 'Q'), 'q'), EQ(A(0x26, '1'), '1');
}

static void numbers(void)
{
    start();
    EQ(A(0x10, T1(" \t-123x")), (uint32_t)-123), EQ(A(0x10, T1("0x1F")), 31), EQ(A(0x10, T1("0b101")), 5);
    EQ(A(0x10, T1("017")), 15);
    EQ(A(0x11, T1("+5")), 0), EQ(A(0x10, 0), 0), EQ(A(0x10, T1("4294967297")), 1);
    EQ(A(0x0D, T1("017"), BUF, 10), 17), EQ(W(BUF), S1 + 3), EQ(A(0x0D, T1("o17"), BUF, 10), 15);
    EQ(A(0x0D, T1("-zz"), BUF, 36), (uint32_t)-1295);
    EQ(A(0x0D, T1("0b11"), BUF, 16), 3), EQ(A(0x0C, T1("-5"), BUF, 10), 0), EQ(W(BUF), S1), EQ(A(0x0C, T1("FF"), BUF, 16), 255);
    EQ(A(0x12, T1("42z"), BUF), S1 + 2), EQ(W(BUF), 42);
    EQ(A(0x0E, -5), 5), EQ(A(0x0F, 5), 5), EQ(A(0x0A, 'z'), 35), EQ(A(0x0A, '!'), 9999999);
    A(0x30, 1), EQ(A(0x2F), (1u * 0x41C64E6D + 0x3039) >> 16 & 0x7FFF);
}

static void heap(void)
{
    start();
    EQ(A(0x33, 16), 0); /* no heap yet */
    A(0x39, 0x80060000, 0x100);
    uint32_t a = A(0x33, 5), b = A(0x33, 16), c = A(0x33, 8);
    EQ(a, 0x80060004), EQ(W(a - 4), 8), EQ(b, a + 12), EQ(c, b + 20), EQ(W(c + 8), 0xFFFFFFFE);
    A(0x34, b), EQ(W(b - 4), 17);
    uint32_t d = A(0x33, 4); /* the search begins at the last block and comes round to the free one */
    EQ(d, b), EQ(W(b - 4), 4), EQ(W(b + 4), 9);
    A(0x34, a), A(0x34, d), EQ(A(0x33, 24), a); /* free neighbours are joined */
    EQ(A(0x33, 0x200), BAD);                    /* the last block is in use */
    A(0x34, c), EQ(A(0x33, 0x200), 0);          /* or free */
    A(0x39, 0x80060000, 0x100), EQ(A(0x33, 0x200), 0), EQ(A(0x33, 0xFC), 0x80060004), EQ(W(0x80060100), 0xFFFFFFFE);
    A(0x34, 0x80060004), EQ(A(0x33, 0x80), 0x80060004), EQ(A(0x33, 0x78), 0x80060088), EQ(A(0x33, 4), BAD);

    A(0x39, 0x80060000, 0x1000), memset(psx_ram + 0x60000, 0x55, 0x1000);
    a = A(0x37, 3, 10), EQ(W(a), 0), EQ(W(a + 24), 0), EQ(W(a - 4), 32);
    T1("0123456789"), A(0x2A, a, S1, 11);
    EQ(A(0x38, a, 12), a), EQ(W(a - 4), 12), EQ(W(a + 12), 17); /* shorter in place */
    EQ(A(0x38, a, 20), a), EQ(W(a - 4), 20), EQ(W(a + 20), 9);  /* longer into the free rest */
    b = A(0x33, 64), EQ(b, a + 36);
    c = A(0x38, a, 200), EQ(c, b + 68), TEXT(text(c), "0123456789"), EQ(W(a - 4) & 1, 1); /* moved */
    d = A(0x38, 0, 4), EQ(d != 0, 1), A(0x38, d, 0), EQ(W(d - 4) & 1, 1);
    EQ(A(0x38, c, 0x2000), 0), TEXT(text(c), "0123456789");
    a = B(0x00, 0x20), EQ(a > 0xA000E000 && a < 0xA0010000, 1), B(0x01, a), EQ(W(a - 4) & 1, 1);
    EQ(B(0x00, 0x2000), 0);

    /* Many blocks: none overlaps another, none leaves the heap */
    static uint32_t block[64], size[64];
    uint32_t dice = 1;
    A(0x39, 0x80060000, 0x8000);
    for (int i = 0; i < 20000; i++) {
        int k = (int)((dice = dice * 1103515245 + 12345) >> 16) & 63;
        if (block[k]) {
            uint32_t bad = 0;
            for (uint32_t j = 0; j < size[k]; j++) bad += psx_r8(block[k] + j) != (uint32_t)k;
            if (bad) EQ(bad, 0);
            if (dice >> 30) {
                A(0x34, block[k]), block[k] = 0;
                continue;
            }
        }
        uint32_t want = (dice >> 8) % 1200 + 1, got = A(0x38, block[k], want);
        if (!got || got == BAD) continue;
        if (got < 0x80060004 || got + want > 0x80068000) EQ(got, 0);
        block[k] = got, size[k] = want, A(0x2B, got, k, want);
    }
    EQ(strlen(logged), 0);
}

static void number_order(void) { R.r[2] = psx_r8(R.r[4]) - psx_r8(R.r[5]); }

static void output(void)
{
    start();
#define PRINT(want, format, ...) (printed[0] = 0, A(0x3F, T1(format), __VA_ARGS__), TEXT(printed, want))
    PRINT("a 5 b", "a %d b", 5), EQ(R.r[2], 1); /* only what the formats print is counted */
    PRINT("-7 -7 4294967289", "%i %d %u", -7, -7, -7);
    PRINT("ff FF 17", "%x %X %o", 255, 255, 15);
    PRINT("-07", "%.3d", -7), PRINT("-0042", "%05d", -42), PRINT("0x00ff", "%#.6x", 0xFF), PRINT("     ", "%5.0d", 0);
    PRINT("  007", "%05.3d", 7), PRINT("0x0000ff", "%#08x", 0xFF), PRINT("000hello", "%08s", T2("hello"));
    PRINT("+5  5", "%+d % d", 5, 5), PRINT("5    |", "%-5d|", 5), PRINT("5    |", "%-05d|", 5), PRINT("    5", "%*d", 5, 5);
    PRINT("5    |", "%*d|", -5, 5), PRINT("hel", "%.*s", 3, S2), PRINT("hello", "%.*s", -3, S2), PRINT("0", "%#x", 0);
    PRINT("017 0", "%#o %#o", 15, 0), PRINT("(null)", "%s", 0), PRINT("   x", "%4c", 'x'), PRINT("q%", "%q%%", 0);
    PRINT("-1", "%hd", 0xFFFF), PRINT("4294967295", "%hu", 0xFFFF), PRINT("65535", "%ld", 0xFFFF), PRINT("ab", "ab%", 0);
    psx_w32(BUF, BAD), PRINT("xy123", "xy%d%n", 123, BUF), EQ(W(BUF), 3);
    psx_w32(BUF, BAD), PRINT("1", "%d%hn", 1, BUF), EQ(W(BUF), 0xFFFF0001);
    psx_w32(R.r[29] + 0x10, 4), psx_w32(R.r[29] + 0x14, 5), PRINT("1 2 3 4 5", "%d %d %d %d %d", 1, 2, 3);
    PRINT("", "", 0), printed[0] = 0, A(0x3F, 0), TEXT(printed, "");
    printed[0] = 0, A(0x3E, T1("li%dne\n")), B(0x3F, 0), A(0x3C, '!'), B(0x3D, '?'), TEXT(printed, "li%dne\n<NULL>!?");
    printed[0] = 0, B(0x35, 1, T1("abcdef"), 3), A(0x09, 'z', 1), C(0x19, T1("x"), T2("y")), TEXT(printed, "abczxy");
    psx_w32(R.r[29] + 0x10, at(number_order)), EQ(A(0x35, T1("e"), T2("abcdefg"), 7, 1), S2 + 4);
    EQ(A(0x35, T1("z"), S2, 7, 1), 0);
}

static int called, order[16], ordered;
static void count_call(void) { called++; }

static void events(void)
{
    start();
    uint32_t mark = B(0x08, 0xF0000010, 0x4000, 0x2000, 0), run = B(0x08, 0xF4000001, 4, 0x1000, at(count_call));
    EQ(mark, 0xF1000005), EQ(run, 0xF1000006); /* the first five are the CD drive's */
    uint32_t e = W(0x120) + 5 * 0x1C;
    EQ(W(e), 0xF0000010), EQ(W(e + 4), 0x1000), EQ(W(e + 8), 0x4000), EQ(W(e + 12), 0x2000);
    syscall(99), EQ(B(0x0B, mark), 0), EQ(B(0x0A, mark), 0); /* not enabled */
    EQ(B(0x0C, mark), 1), EQ(W(e + 4), 0x2000), EQ(B(0x0B, mark), 0);
    syscall(99), EQ(W(e + 4), 0x4000), EQ(B(0x0B, mark), 1), EQ(B(0x0B, mark), 0);
    B(0x07, 0xF0000010, 0x4000), B(0x20, 0xF0000010, 0x4000), EQ(B(0x0B, mark), 0);
    B(0x07, 0xF0000010, 0x1000), EQ(B(0x0B, mark), 0);
    called = 0, B(0x07, 0xF4000001, 4), EQ(called, 0), B(0x0C, run), B(0x07, 0xF4000001, 4), EQ(called, 1), EQ(B(0x0B, run), 0);
    B(0x0D, run), B(0x07, 0xF4000001, 4), EQ(called, 1);
    EQ(C(0x04), 7), EQ(B(0x09, run), 1), EQ(C(0x04), 6), EQ(B(0x0C, run), 1), EQ(W(e + 0x1C + 4), 0);
    EQ(B(0x09, 0x12345), 1), EQ(B(0x0B, 0xF1000099), 0);
    for (int i = 6; i < 16; i++) EQ(B(0x08, 1, 1, 0x2000, 0), 0xF1000000 + i);
    EQ(B(0x08, 1, 1, 0x2000, 0), BAD), EQ(B(0x0F, 0), 1);

    /* WaitEvent until a vertical blank delivers it */
    start();
    mark = B(0x08, 0xF2000003, 2, 0x2000, 0), B(0x0C, mark);
    i_mask = 1, raise_after = 20, raise_what = 1;
    EQ(B(0x0A, mark), 1), EQ(i_stat, 0), EQ(R.cycles >= 20, 1);

    cop0[12] = 0x40000401, EQ(syscall(1), 1), EQ(cop0[12], 0x40000000), EQ(syscall(1), 0);
    R.r[2] = 77, EQ(syscall(2), 77), EQ(cop0[12], 0x40000401), EQ(syscall(0), 77);
}

static uint32_t other;
static char trace[64];
static void note(char c) { trace[strlen(trace) + 1] = 0, trace[strlen(trace)] = c; }

static void thread_code(void)
{
    note('b');
    EQ(R.r[29], 0x80070000), EQ(R.r[30], 0x80070000), EQ(R.r[28], 0x1234), EQ(cop0[12], 0x401);
    R.r[16] = 0xBBBB, R.hi = 5;
    EQ(B(0x10, 0xFF000000), 1);
    EQ(R.r[16], 0xBBBB), EQ(R.hi, 5), EQ(R.r[29], 0x80070000);
    note('d');
    B(0x10, 0xFF000000);
    note('!');
}

static void switch_in_handler(void)
{
    note('1'), EQ(in_exception, 1);
    B(0x10, other);
    note('4'), EQ(in_exception, 1);
    i_stat = 0;
}
static void second_thread(void)
{
    note('2'), EQ(in_exception, 0);
    B(0x10, 0xFF000000);
}
static void choose_thread(void) /* as a game's own scheduler does */
{
    psx_w32(W(0x108), W(0x110) + (W(W(0x108)) == W(0x110) ? 0xC0 : 0));
    i_stat = 0;
    B(0x17);
}
static void endless_thread(void)
{
    for (int i = 0; i < 3; i++) note('x'), raise_irq(1);
}
static void returning_thread(void) { note('r'); }

static void threads(void)
{
    start();
    trace[0] = 0;
    EQ(C(0x05), 1);
    other = B(0x0E, at(thread_code), 0x80070000, 0x1234);
    EQ(other, 0xFF000001), EQ(W(W(0x110) + 0xC0), 0x4000), psx_w32(W(0x110) + 0xC0 + 0x94, 0x404);
    R.r[16] = 0xAAAA, note('a');
    EQ(B(0x10, other), 1), EQ(R.r[16], 0xAAAA), EQ(R.r[29], 0x801FFF00), EQ(W(W(0x108)), W(0x110)), EQ(cop0[12], 0x401);
    note('c'), R.r[4] = 3, R.r[5] = W(0x110) + 0xC0, psx_syscall_hle(0), note('e'); /* the syscall below ChangeTh */
    TEXT(trace, "abcde");
    EQ(B(0x0F, other), 1), EQ(B(0x0E, 0x80100000, 0, 0), other);
    EQ(B(0x0E, 0x80100000, 0, 0), 0xFF000002), EQ(B(0x0E, 0x80100000, 0, 0), 0xFF000003), EQ(B(0x0E, 0x80100000, 0, 0), BAD);
    EQ(B(0x10, 0xFF000009), 1), EQ(strlen(logged) > 0, 1);

    /* A handler that changes the thread: the other runs outside of the interrupt, the interrupted one stays as it was */
    start();
    trace[0] = 0, other = B(0x0E, at(second_thread), 0x80070000, 0);
    psx_w32(W(0x110) + 0xC0 + 0x94, 0x404);
    psx_w32(BUF + 4, 0), psx_w32(BUF + 8, at(switch_in_handler)), C(0x02, 0, BUF);
    R.r[8] = 0x8888, R.r[16] = 0x1616, i_mask = 1;
    raise_irq(1);
    TEXT(trace, "124"), EQ(R.r[8], 0x8888), EQ(R.r[16], 0x1616), EQ(in_exception, 0), EQ(cop0[12] & 0x40F, 0x401);

    /* A handler that sets the current thread and leaves by B0:17 */
    start();
    trace[0] = 0, B(0x0E, at(endless_thread), 0x80070000, 0);
    psx_w32(W(0x110) + 0xC0 + 0x94, 0x404);
    psx_w32(BUF + 4, 0), psx_w32(BUF + 8, at(choose_thread)), C(0x02, 0, BUF);
    R.r[16] = 0x1616, i_mask = 1;
    for (int i = 0; i < 3; i++) raise_irq(1), note('o'), EQ(R.r[16], 0x1616), EQ(cop0[12] & 0x40F, 0x401);
    TEXT(trace, "xoxoxo");

    start();
    trace[0] = 0, EQ(B(0x10, B(0x0E, at(returning_thread), 0x80070000, 0)), 1), TEXT(trace, "r"), EQ(C(0x05), 1);
}

static void put_order(int n) { order[ordered++ & 15] = n; }
static void first_zero(void) { put_order(1), R.r[2] = 0; }
static void first_seven(void) { put_order(2), R.r[2] = 7; }
static void second_of_seven(void) { put_order(3), EQ(R.r[4], 7); }
static void leave_early(void) { put_order(4), i_stat = 0, B(0x17); }
static void remove_itself(void) { put_order(5), EQ(C(0x03, 2, BUF), BUF), R.r[2] = 0; }
static void exit_hook(void)
{
    put_order(6);
    EQ(R.r[2], 1), EQ(R.r[29], 0x80077000), EQ(R.r[30], 0x33), EQ(R.r[16], 0x100), EQ(R.r[23], 0x107), EQ(R.r[28], 0x44);
    i_stat = 0, B(0x17);
    put_order(99); /* B0:17 does not come back */
}
static void irq_event(void) { called++, EQ(in_exception, 1), EQ(R.r[29] < 0x85D8 && R.r[29] > 0x75D8, 1); }

static void element(uint32_t e, uint32_t first, uint32_t second) { psx_w32(e + 4, second), psx_w32(e + 8, first); }

static void chains(void)
{
    start();
    uint32_t vblank = B(0x08, 0xF2000003, 2, 0x1000, at(irq_event)), timer = B(0x08, 0xF2000002, 2, 0x1000, at(irq_event));
    B(0x0C, vblank), B(0x0C, timer);
    for (int i = 1; i < 32; i++) if (i != 29) R.r[i] = 0x1000u + (uint32_t)i;
    PsxCpu before = R;
    called = 0, i_mask = 0x41, raise_irq(1);
    EQ(called, 1), EQ(i_stat, 0), EQ(memcmp(before.r, R.r, sizeof R.r), 0), EQ(in_exception, 0), EQ(cop0[12], 0x401);
    raise_irq(0x40), EQ(called, 2), EQ(i_stat, 0);
    raise_irq(0x20), EQ(called, 2), EQ(i_stat, 0x20), i_stat = 0; /* not enabled */
    EQ(C(0x0A, 3, 0), 1), EQ(C(0x0A, 3, 0), 0), raise_irq(1), EQ(called, 3), EQ(i_stat, 1), i_stat = 0; /* not acknowledged */
    uint32_t general = B(0x08, 0xF0000001, 0x1000, 0x1000, at(irq_event)); /* the default handler, last in the chains */
    B(0x0C, general), raise_irq(1), EQ(called, 5), EQ(i_stat, 1);
    C(0x0D, 0, 1), raise_irq(1), EQ(called, 7), EQ(i_stat, 0), C(0x0D, 0, 0);
    C(0x0A, 3, 1), raise_irq(1), EQ(called, 8); /* now the first one acknowledges and ends it */

    /* Priorities, the newest element first, the second function only after a yes */
    start(), i_mask = 0x700, ordered = 0;
    element(BUF, at(first_zero), at(second_of_seven)), element(BUF + 16, at(first_seven), at(second_of_seven));
    element(BUF + 32, 0, at(second_of_seven));
    EQ(C(0x02, 2, BUF), 0), C(0x02, 2, BUF + 16), C(0x02, 0, BUF + 32), EQ(W(BUF + 16), BUF), EQ(W(W(0x100) + 16), BUF + 16);
    raise_irq(0x100), i_stat = 0, EQ(ordered, 3), EQ(order[0], 2), EQ(order[1], 3), EQ(order[2], 1);
    element(BUF + 48, at(leave_early), 0), C(0x02, 1, BUF + 48), ordered = 0;
    raise_irq(0x100), EQ(ordered, 1), EQ(order[0], 4);
    EQ(C(0x03, 1, BUF + 48), BUF + 48), EQ(C(0x03, 1, BUF + 48), 0), EQ(C(0x03, 2, BUF + 16), BUF + 16);
    element(BUF, at(remove_itself), 0), element(BUF + 64, at(first_zero), 0);
    C(0x03, 2, BUF), C(0x02, 2, BUF + 64), C(0x02, 2, BUF), ordered = 0, raise_irq(0x100);
    EQ(ordered, 2), EQ(order[0], 5), EQ(order[1], 1), ordered = 0, interrupts(), EQ(ordered, 1), i_stat = 0;

    /* The exit of B0:19 has the layout of setjmp */
    for (uint32_t i = 0; i < 8; i++) R.r[16 + i] = 0x100 + i;
    R.r[31] = at(exit_hook), R.r[29] = 0x80077000, R.r[30] = 0x33, R.r[28] = 0x44;
    EQ(A(0x13, BUF + 0x100), 0), R.r[31] = 0x80010000, R.r[29] = 0x801FFF00, R.r[16] = 5;
    B(0x19, BUF + 0x100), ordered = 0, raise_irq(0x100);
    EQ(ordered, 2), EQ(order[1], 6), EQ(R.r[16], 5), EQ(R.r[29], 0x801FFF00);
    uint32_t exit = B(0x18);
    EQ(W(exit + 4), 0x85D4), EQ(W(exit), W(0x874 + 0x17 * 4)), ordered = 0, raise_irq(0x100), EQ(ordered, 1), i_stat = 0;

    /* The default handlers put in again stay one element each; the CD drive's go and come back */
    i_mask = 0x1FF, C(0x00, 1), EQ(i_mask, 0x18E), C(0x01, 0), C(0x0C, 3), raise_irq(0x100), EQ(strlen(logged), 0), i_stat = 0;
    A(0x72), EQ(cop0[12] & 0x401, 0), EQ(C(0x04), 0), EQ(W(W(0x100)) != 0, 1);
    A(0x71), EQ(cop0[12] & 0x401, 0x401), EQ(C(0x04), 5);
    io_words[0x1800 >> 2] = 0x02000000, raise_irq(4), EQ(i_stat, 0); /* an interrupt of the drive is taken and acknowledged */
    A(0x9E, 0, 0), raise_irq(4), EQ(i_stat, 4), i_stat = 0;
    element(BUF, at(first_zero), 0), C(0x02, 2, BUF), C(0x02, 2, BUF), raise_irq(0x100), EQ(strlen(logged) > 0, 1); /* a loop */
}

static void counters(void)
{
    start();
    EQ(B(0x02, 0xF2000002, 1000, 0x1001), 1), EQ(io_words[0x1124 >> 2], 0x58), EQ(io_words[0x1128 >> 2], 1000);
    EQ(B(0x02, 1, 5, 0x10), 1), EQ(io_words[0x1114 >> 2], 0x149), EQ(B(0x02, 3, 5, 0), 0);
    EQ(B(0x04, 0xF2000002), 1), EQ(i_mask, 0x40), EQ(B(0x04, 3), 0), EQ(i_mask, 0x41), EQ(B(0x05, 3), 1), EQ(i_mask, 0x40);
    io_words[0x1100 >> 2] = 77, EQ(B(0x03, 0), 77), EQ(B(0x03, 3), 0), EQ(B(0x06, 0), 1), EQ(io_words[0x1100 >> 2], 0);
    EQ(B(0x06, 3), 0);
    EQ(A(0x49, 0x02123456), 0), EQ(io_words[0x1810 >> 2], 0x02123456), A(0x48, 0x08000001), EQ(A(0x4D), 0x14000000);
}

static void pad(int port, int length, ...)
{
    va_list list;
    va_start(list, length);
    pad_length[port] = length;
    for (int i = 0; i < length; i++) pad_reply[port][i] = (uint8_t)va_arg(list, int);
    va_end(list);
}

static void pads(void)
{
    start();
    memset(psx_ram + 0x40000, 0x77, 0x100);
    B(0x12, BUF, 0x22, BUF + 0x40, 0x22), EQ(psx_r8(BUF), 0), EQ(psx_r8(BUF + 0x21), 0), EQ(psx_r8(BUF + 0x22), 0x77);
    pad(0, 4, 0x41, 0x5A, 0xF7, 0xBF);
    i_mask = 1, raise_irq(1), i_stat = 0, EQ(psx_r8(BUF + 1), 0); /* not started */
    B(0x13), EQ(i_mask & 1, 1), raise_irq(1), EQ(i_stat, 0);
    EQ(W(BUF), 0xBFF74100), EQ(psx_r8(BUF + 0x40), 0xFF);
    EQ(pad_sent[0][0], 1), EQ(pad_sent[0][1], 0x42), EQ(pad_sent[0][2], 0), EQ(port_control & 2, 0);
    pad(1, 8, 0x73, 0x5A, 0xFF, 0xFF, 1, 2, 3, 4), raise_irq(1);
    EQ(W(BUF + 0x40), 0xFFFF7300), EQ(W(BUF + 0x44), 0x04030201);
    pad(0, 0), raise_irq(1), EQ(psx_r8(BUF), 0xFF), EQ(psx_r8(BUF + 1), 0x41);
    pad(0, 4, 0x41, 0x55, 0, 0), raise_irq(1), EQ(psx_r8(BUF), 0xFF); /* a wrong second ID byte */
    pad(0, 4, 0x41, 0x5A, 1, 2);

    /* Output for the motors, found behind B0:5B; cut to 0 and 1 unless the game has patched that */
    uint32_t near = W(0x874 + 0x5B * 4);
    psx_w8(BUF + 0x80, 0), psx_w8(BUF + 0x81, 0xC0), R.r[4] = R.r[6] = BUF + 0x80, EQ(bios_dispatch_kernel(near + 0x7A0), 1);
    raise_irq(1), EQ(pad_sent[0][3], 0), EQ(pad_sent[0][4], 1);
    psx_w32(near + 0x3D8, 0x00551024), raise_irq(1), EQ(pad_sent[0][4], 0xC0);
    EQ(bios_dispatch_kernel(near + 0x894), 1), pad(0, 4, 0x41, 0x5A, 3, 4), raise_irq(1), EQ(psx_r8(BUF + 2), 1);
    EQ(bios_dispatch_kernel(near + 0x884), 1), raise_irq(1), EQ(psx_r8(BUF + 2), 3);
    EQ(B(0x5B, 0), 1), raise_irq(1), EQ(i_stat, 1), i_stat = 0; /* the game acknowledges */
    B(0x14), pad(0, 4, 0x41, 0x5A, 5, 6), raise_irq(1), i_stat = 0, EQ(psx_r8(BUF + 2), 3);

    start();
    EQ(B(0x15, 5, BUF, 0, 0), 0), EQ(B(0x15, 0x20000001, BUF, 0, 0), 2);
    pad(0, 4, 0x41, 0x5A, 0x12, 0x34), pad(1, 8, 0x23, 0x5A, 0xF7, 0xFF, 0x80, 0x11, 0x10, 0), raise_irq(1);
    EQ(W(BUF) & 0xFFFF, 0x1234), EQ(W(BUF) >> 16, 0xF7BF), EQ(B(0x16), W(BUF));
    B(0x4A, 0), B(0x4B), pad(0, 4, 0x41, 0x5A, 0x55, 0x66), raise_irq(1), EQ(W(BUF) & 0xFFFF, 0x1234); /* cards without pads */
    EQ(strlen(logged), 0);
}

static uint8_t image[2][0x20000];
static uint32_t flushed, flush_end;
static int flush_port;
static void flush(int port, uint32_t offset, uint32_t size) { flushed += size, flush_end = offset + size, flush_port = port; }

static uint32_t card_event[4];
static void card_events(uint32_t class)
{
    static const uint32_t specs[4] = {4, 0x100, 0x2000, 0x8000};
    for (int i = 0; i < 4; i++) card_event[i] = B(0x08, class, specs[i], 0x2000, 0), B(0x0C, card_event[i]);
}
static int seen(void) /* the events that are ready, as bits */
{
    int bits = 0;
    for (int i = 0; i < 4; i++) bits |= (int)B(0x0B, card_event[i]) << i;
    return bits;
}
static uint32_t sum(const uint8_t *p) { uint32_t s = 0; for (int i = 0; i < 127; i++) s ^= p[i]; return s; }

static void card_files(void)
{
    start();
    memset(image, 0xEE, sizeof image);
    bios_card_attach(0, image[0], flush), bios_card_attach(1, NULL, flush);
    B(0x4A, 1), B(0x4B), A(0x70);
    uint32_t old = image[0][0x2000];
    EQ(B(0x32, T1("bu00:FILE"), 1), BAD), EQ(B(0x54), 0x10); /* not formatted */
    flushed = 0, EQ(B(0x41, T1("bu00:")), 1), EQ(flushed, 36 * 128), EQ(image[0][0], 'M'), EQ(image[0][127], 0x0E);
    EQ(image[0][128], 0xA0), EQ(image[0][128 + 8], 0xFF), EQ(image[0][255], 0xA0), EQ(image[0][16 * 128], 0xFF);
    EQ(image[0][0x2000], old);
    EQ(B(0x41, T1("bu10:")), 1), EQ(B(0x32, T1("bu10:FILE"), 1), BAD), EQ(B(0x54), 0x10);
    EQ(B(0x32, T1("sim:FILE"), 1), BAD), EQ(B(0x54), 0x13), EQ(B(0x32, T1("FILE"), 1), BAD);
    EQ(B(0x32, T1("bu00:FILE"), 1), BAD), EQ(B(0x54), 2);

    /* Create, write, read back in a second block, seek */
    uint32_t fd = B(0x32, T1("bu00:BASLUS-00001ONE"), 0x20202);
    EQ(fd, 2), EQ(image[0][128], 0x51), EQ(image[0][128 + 5], 0x40), EQ(image[0][128 + 8], 1), EQ(image[0][256], 0x53);
    EQ(image[0][255], sum(image[0] + 128)), TEXT((char *)image[0] + 138, "BASLUS-00001ONE");
    EQ(W(W(0x140) + 2 * 0x2C + 0x20), 0x4000), EQ(W(W(0x140) + 2 * 0x2C + 0x28), 2);
    EQ(B(0x32, S1, 0x10200), BAD), EQ(B(0x54), 0x11);
    for (uint32_t i = 0; i < 0x4000; i++) psx_w8(BUF + i, i * 7 + (i >> 8));
    flushed = 0, EQ(B(0x35, fd, BUF, 0x4000), 0x4000), EQ(flushed, 0x4000), EQ(flush_end, 0x6000), EQ(flush_port, 0);
    EQ(memcmp(image[0] + 0x2000, psx_ram + 0x40000, 0x4000), 0);
    EQ(B(0x34, fd, BUF, 128), BAD), EQ(B(0x54), 0x16), EQ(B(0x33, fd, 0x1F80, 0), 0x1F80);
    EQ(B(0x34, fd, S3, 0x100), 0x100), EQ(memcmp(psx_ram + 0x52000, psx_ram + 0x41F80, 0x100), 0);
    EQ(B(0x33, fd, -0x80, 1), 0x2000), EQ(B(0x33, fd, 5, 2), 0x2000), EQ(B(0x33, fd, 5, 3), BAD), EQ(B(0x33, 9, 0, 0), BAD);
    EQ(B(0x54), 9);
    B(0x33, fd, 1, 0), EQ(B(0x34, fd, S3, 128), BAD), B(0x33, fd, 0, 0), EQ(B(0x34, fd, S3, 100), 0), EQ(B(0x34, fd, S3, 200), 0);
    flushed = 0, B(0x33, fd, 0x3F80, 0), EQ(B(0x35, fd, BUF, 0x400), 0x400), EQ(flushed, 128); /* the directory is safe */
    EQ(B(0x36, fd), fd), EQ(B(0x36, fd), BAD), EQ(B(0x34, fd, S3, 128), BAD);

    /* Rename, search, erase, undelete */
    EQ(B(0x44, T1("bu00:BASLUS-00001ONE"), T2("bu00:TWO")), 1), TEXT((char *)image[0] + 138, "TWO"), EQ(image[0][138 + 4], 'U');
    EQ(B(0x44, S1, S2), 0), EQ(B(0x54), 2), EQ(B(0x44, S2, S2), 0), EQ(B(0x54), 0x11), EQ(B(0x44, S2, T1("bu10:TWO")), 0);
    EQ(B(0x54), 0x12);
    EQ(B(0x36, B(0x32, T1("bu00:ABCDEFGHIJKLMNOPQRSTUVWX"), 0x10200)), 2), EQ(B(0x32, S1, 1), BAD);
    EQ(B(0x36, B(0x32, T1("bu00:TEN"), 0x10200)), 2);
    EQ(B(0x42, T1("bu00:T*"), BUF), BUF), TEXT(text(BUF), "TWO"), EQ(W(BUF + 0x14), 0x50), EQ(W(BUF + 0x18), 0x4000);
    EQ(W(BUF + 0x20), 64);
    EQ(B(0x43, BUF), BUF), TEXT(text(BUF), "TEN"), EQ(B(0x43, BUF), 0);
    EQ(B(0x42, T1("bu00:"), BUF), BUF), EQ(B(0x43, BUF), BUF), TEXT(text(BUF), "ABCDEFGHIJKLMNOPQRST"), EQ(W(BUF + 0x14), 0);
    EQ(B(0x42, T1("bu00:T?N"), BUF), BUF), TEXT(text(BUF), "TEN"), EQ(B(0x42, T1("bu00:X*"), BUF), 0);
    EQ(B(0x42, T1("bu10:*"), BUF), 0);
    EQ(B(0x45, T1("bu00:TWO")), 1), EQ(image[0][128], 0xA1), EQ(image[0][256], 0xA3), EQ(image[0][255], sum(image[0] + 128));
    EQ(B(0x45, S1), 0), EQ(B(0x54), 2), C(0x1A, 1), EQ(B(0x42, T1("bu00:*"), BUF), BUF), TEXT(text(BUF), "TWO");
    EQ(W(BUF + 0x14), 0xA0);
    EQ(B(0x46, T1("bu00:TWO")), 1), EQ(image[0][128], 0x51), EQ(image[0][256], 0x53), EQ(C(0x1D), 0);
    B(0x45, S1), B(0x36, B(0x32, T1("bu00:NEW"), 0x30200)), EQ(image[0][128 * 2], 0x52), EQ(image[0][128 * 5], 0x53);
    EQ(image[0][128 + 4], 0), EQ(image[0][128 + 5], 0x60), EQ(image[0][128 * 2 + 8], 4), EQ(B(0x46, T1("bu00:TWO")), 0);

    /* A full card */
    EQ(B(0x32, T1("bu00:BIG"), 0xB0200), BAD), EQ(B(0x54), 0x1C);
    EQ(B(0x36, B(0x32, S1, 0xA0200)), 2), EQ(B(0x32, T1("bu00:MORE"), 0x10200), BAD), EQ(B(0x54), 0x1C);

    /* A damaged directory: the entry is no file and no free block, a chain that leaves the card ends the file */
    image[0][128 * 3 + 10] ^= 1, EQ(B(0x42, T1("bu00:ABC*"), BUF), 0), EQ(B(0x32, T1("bu00:MORE"), 0x10200), BAD);
    image[0][128 * 2 + 8] = 99, image[0][128 * 2 + 127] = (uint8_t)sum(image[0] + 256);
    fd = B(0x32, T1("bu00:NEW"), 1), EQ(B(0x34, fd, BUF, 0x4000), 0x4000), EQ(B(0x34, fd, BUF, 128), BAD), EQ(B(0x36, fd), fd);
    image[0][128 * 2 + 8] = 0, image[0][128 * 2 + 127] = (uint8_t)sum(image[0] + 256);
    fd = B(0x32, S1, 1), B(0x33, fd, 0x4000, 0), EQ(B(0x34, fd, BUF, 128), BAD), B(0x36, fd);

    /* A sector on the list of broken ones is read from its replacement */
    uint8_t *broken = image[0] + 16 * 128;
    memset(broken, 0, 128), broken[0] = 64, broken[127] = 64, memset(image[0] + 36 * 128, 0x3C, 128);
    fd = B(0x32, S1, 1), B(0x34, fd, BUF, 128), EQ(W(BUF), 0x3C3C3C3C), B(0x36, fd);

    /* Handles: 14 besides the console's two */
    for (int i = 2; i < 16; i++) EQ(B(0x32, S1, 1), i);
    EQ(B(0x32, S1, 1), BAD), EQ(B(0x54), 0x18);
    image[0][0] = 'X', EQ(B(0x42, T1("bu00:*"), BUF), 0), EQ(A(0xAD, 1), 0), EQ(B(0x42, S1, BUF), 0), EQ(image[0][0], 'M');
    EQ(A(0xAD, 0), 1);
    EQ(B(0x59, T1("cdrom:")), 1), EQ(B(0x59, T1("bu00:")), 0), EQ(B(0x59, T1("no:")), 0);
}

static void card_sectors(void)
{
    start();
    memset(image, 0, sizeof image);
    bios_card_attach(0, image[0], flush), bios_card_attach(1, NULL, flush);
    card_events(0xF4000001), B(0x4A, 1), B(0x4B);
    EQ(A(0xAB, 0), 1), EQ(seen(), 4), A(0xAB, 0x10), EQ(seen(), 2); /* new card, no card */
    A(0xAC, 0), EQ(seen(), 4), A(0xAC, 0x10), EQ(seen(), 2);        /* not formatted, no card */
    B(0x41, T1("bu00:")), A(0xAB, 0), EQ(seen(), 1), A(0xAC, 0), EQ(seen(), 1);
    start(), bios_card_attach(0, image[0], flush), card_events(0xF4000001);
    A(0xAC, 0), EQ(seen(), 1), A(0xAB, 0), EQ(seen(), 4); /* the directory may be loaded, the card stays new */

    start(), bios_card_attach(0, image[0], flush), card_events(0xF0000011), B(0x4A, 1), B(0x4B);
    EQ(B(0x4F, 0, 0, BUF), 1), EQ(seen(), 4), EQ(B(0x5C, 0), 0x21);
    B(0x50), EQ(B(0x4F, 0, 0, BUF), 1), EQ(seen(), 1), EQ(W(BUF), 0x434D), EQ(B(0x5C, 0), 1), EQ(B(0x4E, 0, 63, BUF), 1);
    EQ(seen(), 4);
    B(0x50), flushed = 0, B(0x4E, 0, 63, BUF), EQ(seen(), 1), EQ(flushed, 128), EQ(flush_end, 0x2000);
    EQ(image[0][63 * 128], 'M');
    B(0x4D, 0), EQ(seen(), 1), EQ(B(0x4F, 0, 0x401, BUF), 0), EQ(seen(), 0), B(0x4F, 0, 0x400, BUF), EQ(seen(), 8);
    EQ(B(0x4F, 0x10, 5, BUF), 1), EQ(seen(), 2), EQ(B(0x5C, 1), 0x11), EQ(B(0x58), 0x10), B(0x4F, 1, 5, BUF), EQ(seen(), 2);
    /* The events last through the next vertical blank, not the one after */
    B(0x4D, 0), raise_irq(1), EQ(seen(), 1), B(0x4D, 0), raise_irq(1), raise_irq(1), EQ(seen(), 0);

    /* Asynchronous files */
    start(), bios_card_attach(0, image[0], flush), card_events(0xF4000001);
    EQ(B(0x32, T1("bu00:F"), 0x8001), BAD), EQ(B(0x54), 2);
    A(0x70);
    uint32_t fd = B(0x32, S1, 0x10200);
    B(0x36, fd), fd = B(0x32, S1, 0x8002), EQ(fd, 2);
    uint32_t of_file = B(0x08, fd, 4, 0x2000, 0);
    B(0x0C, of_file), EQ(seen(), 0), EQ(B(0x35, fd, BUF, 0x100), 0), EQ(seen(), 1), EQ(B(0x0B, of_file), 1);
    B(0x33, fd, 0, 0), EQ(B(0x34, fd, BUF, 0x180), 0), EQ(seen(), 1), EQ(B(0x33, fd, 0, 1), 0x100); /* the documented fault */
    bios_card_attach(0, image[0], flush), EQ(B(0x34, fd, BUF, 0x80), 0), EQ(seen(), 4);
    bios_card_attach(0, NULL, NULL), EQ(B(0x34, fd, BUF, 0x80), 0), EQ(seen(), 2), B(0x36, fd);
    bios_card_attach(0, image[0], flush), fd = B(0x32, S1, 1), bios_card_attach(0, image[0], flush);
    EQ(B(0x34, fd, BUF, 128), (uint32_t)-3);
    bios_card_attach(0, NULL, NULL), EQ(B(0x34, fd, BUF, 128), (uint32_t)-2), EQ(B(0x54), 0), EQ(seen(), 0);
}

static void replaced_exit(void) { called++, EQ(R.r[4], 3), R.r[2] = 8; }
static void sim_open(void) { EQ(W(R.r[4] + 4), 0x1A), TEXT(text(R.r[5]), "X"), called++, R.r[2] = 0; }

static void devices(void)
{
    start();
    EQ(B(0x48, T1("bu")), 1), EQ(B(0x48, S1), 0), EQ(B(0x32, T1("bu00:F"), 1), BAD), EQ(B(0x54), 0x13);
    memset(psx_ram + 0x40000, 0, 0x50), psx_w32(BUF, T2("sim")), psx_w32(BUF + 4, 0x14), psx_w32(BUF + 0x14, at(sim_open));
    called = 0, EQ(B(0x47, BUF), 1), EQ(B(0x32, T1("sim1a:X"), 1), 2), EQ(called, 1);

    psx_w32(0x200 + 0x3A * 4, at(replaced_exit)), EQ(B(0x38, 3), 8), EQ(called, 2), EQ(B(0x36, 2), BAD); /* exit */
    uint32_t fd = B(0x32, T1("cdrom:\\GAME.EXE;1"), 1);
    EQ(fd, 2), EQ(B(0x34, fd, BUF, 0x1000), 0x1000), EQ(W(BUF + 0x18), 0x80020000), EQ(W(BUF + 0x800), 0x65656565);
    EQ(B(0x34, fd, BUF, 0x1000), 0x800), EQ(B(0x34, fd, BUF, 0x800), BAD), B(0x33, fd, 0, 0), EQ(B(0x34, fd, BUF, 100), BAD);
    EQ(B(0x54), 0x16), EQ(B(0x35, fd, BUF, 0x800), 0), EQ(B(0x36, fd), fd), EQ(B(0x32, T1("cdrom:\\NO.EXE"), 1), BAD);
    EQ(B(0x54), 2);
    psx_w32(0x80021000, 5), EQ(A(0x42, T1("cdrom:\\GAME.EXE"), BUF), 1), EQ(W(BUF), 0x80020000), EQ(W(BUF + 12), 0x1000);
    EQ(W(0x80020000), 0x65656565), EQ(W(0x80020FFC), 0x66666666), EQ(W(0x80021000), 5), EQ(A(0x42, T1("cdrom:\\NO"), BUF), 0);
    psx_w32(BUF, at(count_call)), psx_w32(0x80030004, 9), R.r[16] = 0x16, R.r[28] = 0x28, called = 0;
    EQ(A(0x43, BUF, 1, 0), 1), EQ(called, 1), EQ(W(0x80030004), 0), EQ(R.r[16], 0x16), EQ(R.r[28], 0x28), EQ(R.r[29], 0x801FFF00);
}

int main(void)
{
    tables();
    memory();
    strings();
    numbers();
    heap();
    output();
    events();
    threads();
    chains();
    counters();
    pads();
    card_files();
    card_sectors();
    devices();
    EQ(wild, 0);
    printf("kernel: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
