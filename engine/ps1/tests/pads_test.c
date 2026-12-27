/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The controller and memory card port against the rules of the hardware documentation: whole transfers byte by byte, and
 * large steps of time against small ones. The times checked are wide limits from the documentation, not the exact choices. */
#include "../hw/pads.h"
#include <stdio.h>
#include <string.h>

static int checks, faults, calls;
static PsxPads p;
static uint8_t cards[2][PSX_CARD_SIZE];

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %llX, expected %llX\n", line, what, (long long)got, (long long)want);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))
enum { DATA = 0x1F801040, STAT = 0x1F801044, MODE = 0x1F801048, CTRL = 0x1F80104A, BAUD = 0x1F80104E };
enum { TX = 1, SEL = 2, RX = 4, ACKN = 0x10, RST = 0x40, TXI = 0x400, RXI = 0x800, DSRI = 0x1000, PORT2 = 0x2000 };
enum { READY = 1, FILLED = 2, IDLE = 4, LOW = 0x80, IRQ = 0x200 };
enum { BYTE = 0x88 * 8 };
#define GET(a) psx_pads_peek(&p, a)
#define READ(a) psx_pads_read(&p, a)
#define PUT(a, v) psx_pads_write(&p, a, (uint16_t)(v))
#define RUN(n) psx_pads_run(&p, n)
#define NEXT psx_pads_next(&p)
#define FLAGS (GET(STAT) & 0x7FF)

static void line(void *user) { ++*(int *)user; }

static void reset(void)
{
    p.irq = line, p.user = &calls;
    psx_pads_reset(&p);
    calls = 0;
    PUT(MODE, 0x000D), PUT(BAUD, 0x88);
}

static int port; /* 0 or PORT2 */
static void select(void) { PUT(CTRL, 0), PUT(CTRL, TX | SEL | DSRI | port); }

/* Sends a byte as the console's kernel does. Returns the answer, plus 100h if the device acknowledged it. */
static int swap(int out)
{
    int before = calls, in;
    int64_t time = 0, step;
    PUT(DATA, out);
    while ((step = NEXT) != INT64_MAX) {
        RUN(step), time += step;
        if (calls == before) continue;
        EQ(time > BYTE + 100 && time < BYTE + 3400 + 31000, 1); /* after the kernel looks, before it gives up */
        while (GET(STAT) & LOW) RUN(NEXT);
        PUT(CTRL, GET(CTRL) | ACKN);
    }
    EQ(FLAGS, READY | FILLED | IDLE);
    in = READ(DATA) & 0xFF;
    EQ(FLAGS, READY | IDLE);
    return in | (calls - before) << 8;
}

/* A whole transfer: all answers are acknowledged except the last; one byte more gets no answer. */
static void transfer(int lineno, const uint8_t *out, const uint8_t *in, int count)
{
    select();
    for (int i = 0; i < count; i++) equal(lineno, "the answer", swap(out[i]), in[i] | (i + 1 < count ? 0x100 : 0));
    equal(lineno, "the answer after the end", swap(0), 0xFF);
    PUT(CTRL, 0);
}
#define BYTES(...) (const uint8_t[]){__VA_ARGS__}
/* The numbers of a transfer: first what is sent, then what comes back. */
#define TRANSFER(count, ...) numbers(__LINE__, BYTES(__VA_ARGS__), sizeof BYTES(__VA_ARGS__), count)
static void numbers(int lineno, const uint8_t *both, size_t size, int count)
{
    equal(lineno, "the length of the lists", (int64_t)size, 2 * count);
    transfer(lineno, both, both + count, count);
}

static void registers(void)
{
    memset(&p, 0, sizeof p);
    p.irq = line, p.user = &calls;
    psx_pads_reset(&p);
    EQ(p.irq == line && p.user == &calls, 1), EQ(NEXT, INT64_MAX);
    EQ(GET(STAT), READY | IDLE), EQ(GET(STAT + 2), 0), EQ(GET(MODE), 0), EQ(GET(CTRL), 0), EQ(GET(BAUD), 0);
    PUT(MODE, 0xFFFF), EQ(GET(MODE), 0x13F);
    PUT(BAUD, 0x1234), EQ(GET(BAUD), 0x1234), EQ(GET(BAUD + 1), 0x12);
    PUT(BAUD + 1, 0x5678), EQ(GET(BAUD), 0x7800); /* a byte written to the upper half fills the register */
    PUT(CTRL, 0xE000 | ACKN), EQ(GET(CTRL), 0x2000); /* acknowledging reads as 0 */
    PUT(CTRL, 0xFFFF), EQ(GET(CTRL), 0), EQ(GET(MODE), 0), EQ(GET(BAUD), 0); /* so does the reset, and clears the rest */

    /* The baud rate timer: 88h counts from 44h down to 1, twice for each bit */
    reset();
    EQ(GET(STAT) >> 11, 0x44 & 31), EQ(GET(STAT + 2) << 5 | GET(STAT) >> 11, 0x44);
    RUN(0x43), EQ(GET(STAT) >> 11, 1), RUN(1), EQ(GET(STAT + 2) << 5 | GET(STAT) >> 11, 0x44);
    PUT(MODE, 0x000E), PUT(BAUD, 0x100), EQ(GET(STAT + 2) << 5 | GET(STAT) >> 11, 2048); /* times 16 */

    /* Nothing is sent until sending is enabled; enabled at the write is enough */
    reset(), PUT(DATA, 1), EQ(NEXT, INT64_MAX), EQ(FLAGS, 0), PUT(CTRL, TX), EQ(NEXT, BYTE), EQ(FLAGS, READY);
    PUT(DATA, 2), EQ(FLAGS, 0), PUT(CTRL, 0), RUN(BYTE), EQ(NEXT, BYTE), RUN(BYTE), EQ(FLAGS, READY | IDLE);
    /* Not selected: a byte comes in only if that is asked for, once */
    PUT(CTRL, TX | RX), PUT(DATA, 1), RUN(BYTE), EQ(FLAGS, READY | FILLED | IDLE), EQ(GET(CTRL), TX), EQ(READ(DATA) & 0xFF, 0xFF);
    PUT(DATA, 1), RUN(BYTE), EQ(FLAGS, READY | IDLE);
    /* The reset ends a byte on its way */
    PUT(DATA, 1), RUN(10), PUT(CTRL, RST | TX), EQ(NEXT, INT64_MAX), EQ(FLAGS, READY | IDLE), EQ(GET(CTRL), 0);
}

static void queue(void)
{
    reset(), psx_pads_connect(&p, 0, PSX_PAD_DIGITAL), select();
    PUT(DATA, 1), RUN(5000), PUT(DATA, 0x42), RUN(5000), PUT(DATA, 0), RUN(5000);
    EQ(GET(DATA), 0x41FF), EQ(GET(DATA + 2), 0x5A5A), EQ(GET(DATA), 0x41FF);
    EQ(READ(DATA), 0x41FF), EQ(READ(DATA), 0x5A41); /* 16 bits show two bytes and take one */
    EQ(FLAGS & FILLED, FILLED), EQ(READ(DATA) & 0xFF, 0x5A), EQ(FLAGS & FILLED, 0);
    for (int i = 0; i < 5; i++) EQ(READ(DATA) & 0xFF, 0x5A); /* the free places held the last byte too */
    EQ(READ(DATA), 0);
    /* Nine bytes: the last one replaces the eighth */
    psx_pads_connect(&p, 0, PSX_PAD_ANALOG), psx_pads_analog(&p, 0, 1), psx_pads_input(&p, 0, 0x1234, BYTES(5, 6, 7, 8));
    select();
    for (int i = 0; i < 9; i++) PUT(DATA, i ? i == 1 ? 0x42 : 0 : 1), RUN(5000);
    static const uint8_t want[] = {0xFF, 0x73, 0x5A, 0x34, 0x12, 5, 6, 8};
    for (int i = 0; i < 8; i++) EQ(FLAGS & FILLED, FILLED), EQ(READ(DATA) & 0xFF, want[i]);
    EQ(FLAGS & FILLED, 0);
}

static void interrupts(void)
{
    reset(), psx_pads_connect(&p, 0, PSX_PAD_DIGITAL), select();
    PUT(DATA, 1), RUN(BYTE - 1), EQ(FLAGS, READY), RUN(1), EQ(FLAGS, READY | FILLED | IDLE), EQ(calls, 0);
    RUN(NEXT - 1), EQ(calls, 0), RUN(1), EQ(calls, 1), EQ(FLAGS, READY | FILLED | IDLE | LOW | IRQ);
    EQ(NEXT >= 60 && NEXT <= 155, 1);
    RUN(NEXT), EQ(FLAGS, READY | FILLED | IDLE | IRQ), EQ(NEXT, INT64_MAX); /* stays until acknowledged */
    PUT(DATA, 0x42), RUN(5000), EQ(calls, 1); /* no change of the request, no interrupt */
    PUT(CTRL, GET(CTRL) | ACKN), EQ(FLAGS & IRQ, 0), PUT(DATA, 0), RUN(5000), EQ(calls, 2);
    /* Acknowledged while /ACK is still low: requested again */
    select(), PUT(CTRL, GET(CTRL) | ACKN), calls = 0;
    PUT(DATA, 1), RUN(BYTE), RUN(NEXT), EQ(calls, 1), PUT(CTRL, GET(CTRL) | ACKN), EQ(FLAGS & IRQ, IRQ);
    /* Not enabled: /ACK shows, no interrupt */
    reset(), PUT(CTRL, TX | SEL), PUT(DATA, 1), RUN(BYTE), RUN(NEXT), EQ(FLAGS & (LOW | IRQ), LOW), EQ(calls, 0);
    PUT(CTRL, TX | SEL | DSRI), EQ(calls, 1); /* enabled while it is low */
    /* Deselected: the device lets go */
    PUT(CTRL, 0), EQ(FLAGS & LOW, 0), EQ(NEXT, INT64_MAX);
    PUT(CTRL, TX | SEL | DSRI | ACKN), calls = 0, PUT(DATA, 1), RUN(BYTE + 10), PUT(CTRL, 0), RUN(9999), EQ(calls, 0);
    /* The other two sources: ready to send, and 1, 2, 4 or 8 bytes received */
    reset(), PUT(CTRL, TXI), EQ(calls, 1), PUT(CTRL, TXI | ACKN), EQ(calls, 2), PUT(CTRL, ACKN), EQ(FLAGS & IRQ, 0);
    for (int size = 0; size < 4; size++) {
        reset(), PUT(CTRL, TX | SEL | RXI | size << 8);
        for (int i = 1; i <= 8; i++) PUT(DATA, 0), RUN(BYTE), EQ(calls, i >= 1 << size);
        PUT(CTRL, GET(CTRL) | ACKN), EQ(calls, 2);
    }
    reset(), p.irq = 0, PUT(CTRL, TXI), EQ(FLAGS & IRQ, IRQ), p.irq = line;
}

static void pads(void)
{
    static const uint8_t axes[4] = {0x11, 0x22, 0x33, 0x44};
    reset();
    for (int n = 0; n < 2; n++) {
        port = n * PORT2;
        psx_pads_connect(&p, n, PSX_PAD_NONE), psx_pads_connect(&p, !n, PSX_PAD_DIGITAL);
        TRANSFER(1, 1, 0xFF); /* an empty port; the pad on the other one is silent */
        psx_pads_connect(&p, n, PSX_PAD_DIGITAL), psx_pads_connect(&p, !n, PSX_PAD_NONE);
        TRANSFER(5, 1, 0x42, 0, 0, 0, 0xFF, 0x41, 0x5A, 0xFF, 0xFF);
        psx_pads_input(&p, n, 0x1230, axes);
        TRANSFER(5, 1, 0x42, 0, 0, 0, 0xFF, 0x41, 0x5A, 0x36, 0x12); /* no L3 and R3 */
        TRANSFER(2, 1, 0x43, 0xFF, 0x41); /* not a command of this pad: no /ACK */
        TRANSFER(1, 0x21, 0xFF), TRANSFER(1, 0x81, 0xFF), TRANSFER(1, 0, 0xFF); /* other addresses */

        psx_pads_connect(&p, n, PSX_PAD_NEGCON);
        TRANSFER(9, 1, 0x42, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0x23, 0x5A, 0xFF, 0xFF, 0x80, 0, 0, 0);
        psx_pads_input(&p, n, 0, axes);
        TRANSFER(9, 1, 0x42, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0x23, 0x5A, 0x00, 0x07, 0x11, 0x22, 0x33, 0x44);
        TRANSFER(2, 1, 0x43, 0xFF, 0x23);

        psx_pads_connect(&p, n, PSX_PAD_ANALOG), psx_pads_input(&p, n, 0x1230, axes);
        TRANSFER(5, 1, 0x42, 0, 0, 0, 0xFF, 0x41, 0x5A, 0x36, 0x12); /* starts in digital mode */
        psx_pads_analog(&p, n, 1);
        TRANSFER(9, 1, 0x42, 0, 9, 8, 0, 0, 0, 0, 0xFF, 0x73, 0x5A, 0x30, 0x12, 0x11, 0x22, 0x33, 0x44);
        EQ(p.pad[n].rumble[0], 9), EQ(p.pad[n].rumble[1], 8);
        TRANSFER(2, 1, 0x44, 0xFF, 0x73); /* only in configuration mode */
        psx_pads_connect(&p, n, PSX_PAD_ANALOG), EQ(p.pad[n].analog, 1); /* the same type changes nothing */
    }
    port = 0;

    /* The buttons are those of the address byte */
    psx_pads_connect(&p, 0, PSX_PAD_DIGITAL), psx_pads_input(&p, 0, 0xABCF, axes), select();
    EQ(swap(1), 0x1FF), psx_pads_input(&p, 0, 0xFFFF, axes), EQ(swap(0x42), 0x141), EQ(swap(0), 0x15A);
    EQ(swap(0), 0x1CF), EQ(swap(0), 0xAB);
    /* A transfer that is cut short, a change to the other port, a pad pulled out */
    psx_pads_input(&p, 0, 0xABCF, axes), select(), swap(1), swap(0x42);
    TRANSFER(5, 1, 0x42, 0, 0, 0, 0xFF, 0x41, 0x5A, 0xCF, 0xAB);
    select(), swap(1), PUT(CTRL, GET(CTRL) | PORT2), EQ(swap(1), 0x1FF);
    select(), swap(1), psx_pads_connect(&p, 0, PSX_PAD_NONE), EQ(swap(0x42), 0xFF);
}

static void configuration(void)
{
    static const uint8_t axes[4] = {0x11, 0x22, 0x33, 0x44};
    reset(), psx_pads_connect(&p, 0, PSX_PAD_ANALOG), psx_pads_input(&p, 0, 0xFFFE, axes);
#define CONFIG(command, a, b, c, d, e, f, ...) \
    TRANSFER(9, 1, command, 0, a, b, c, d, e, f, 0xFF, 0xF3, 0x5A, __VA_ARGS__)
    TRANSFER(5, 1, 0x43, 0, 0, 0, 0xFF, 0x41, 0x5A, 0xFE, 0xFF), EQ(p.pad[0].config, 0);
    TRANSFER(5, 1, 0x43, 0, 2, 0, 0xFF, 0x41, 0x5A, 0xFE, 0xFF), EQ(p.pad[0].config, 0);
    TRANSFER(5, 1, 0x43, 0, 1, 0, 0xFF, 0x41, 0x5A, 0xFE, 0xFF), EQ(p.pad[0].config, 1);
    CONFIG(0x42, 0, 0, 0, 0, 0, 0, 0xFE, 0xFF, 0x11, 0x22, 0x33, 0x44); /* with the axes, also in digital mode */
    CONFIG(0x43, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    CONFIG(0x45, 0, 0, 0, 0, 0, 0, 1, 2, 0, 2, 1, 0);
    CONFIG(0x44, 1, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0); /* analog and locked */
    CONFIG(0x45, 0, 0, 0, 0, 0, 0, 1, 2, 1, 2, 1, 0);
    psx_pads_analog(&p, 0, 0), EQ(p.pad[0].analog, 1);
    CONFIG(0x44, 2, 2, 0, 0, 0, 0, 0, 0, 0xFF, 0, 0, 0), EQ(p.pad[0].analog, 1), EQ(p.pad[0].locked, 0);
    CONFIG(0x46, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 0, 0x0A);
    CONFIG(0x46, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0x14);
    CONFIG(0x46, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    CONFIG(0x47, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0);
    CONFIG(0x47, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    CONFIG(0x48, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0);
    CONFIG(0x48, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0);
    CONFIG(0x48, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    CONFIG(0x4C, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0);
    CONFIG(0x4C, 1, 0, 0, 0, 0, 0, 0, 0, 0, 7, 0, 0);
    CONFIG(0x4C, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    CONFIG(0x4D, 0, 1, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF);
    CONFIG(0x4D, 0, 1, 0xFF, 0xFF, 0xFF, 0xFF, 0, 1, 0xFF, 0xFF, 0xFF, 0xFF); /* gives back the old ones */
    static const uint8_t unused[] = {0x40, 0x41, 0x49, 0x4A, 0x4B, 0x4E, 0x4F};
    for (unsigned i = 0; i < sizeof unused; i++) CONFIG(unused[i], 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0);
    TRANSFER(2, 1, 0x50, 0xFF, 0xF3);
    CONFIG(0x43, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0), EQ(p.pad[0].config, 0);
    TRANSFER(9, 1, 0x42, 0, 1, 0x80, 0, 0, 0, 0, 0xFF, 0x73, 0x5A, 0xFE, 0xFF, 0x11, 0x22, 0x33, 0x44);

    /* A motor on a later byte makes the digital answer longer */
    p.pad[0].analog = 0, p.pad[0].map[3] = 0;
    TRANSFER(7, 1, 0x42, 0, 0, 0, 0, 0, 0xFF, 0x42, 0x5A, 0xFE, 0xFF, 0, 0);
    p.pad[0].map[5] = 0;
    TRANSFER(9, 1, 0x42, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0x43, 0x5A, 0xFE, 0xFF, 0, 0, 0, 0);

    /* Left alone for seconds after configuration mode the pad resets itself; the other port does not count */
    psx_pads_analog(&p, 0, 1), RUN(33868800), select(), PUT(CTRL, 0), RUN(2 * 33868800LL), select(), EQ(p.pad[0].analog, 1);
    port = PORT2, select(), port = 0, RUN(4 * 33868800LL), select(), EQ(p.pad[0].analog, 0), EQ(p.pad[0].map[5], 0xFF);
    psx_pads_analog(&p, 0, 1), RUN(100), PUT(CTRL, 0), RUN(9 * 33868800LL), select(), EQ(p.pad[0].analog, 1);
    reset(), EQ(p.pad[0].type, PSX_PAD_ANALOG), EQ(p.pad[0].analog, 0), EQ(p.pad[0].buttons, 0xFFFE);
}

static uint8_t sum_of(const uint8_t *bytes, int count)
{
    uint8_t sum = 0;
    while (count--) sum ^= *bytes++;
    return sum;
}

static void read_sector(int number, int flag)
{
    uint8_t out[140] = {0x81, 'R', 0, 0, (uint8_t)(number >> 8), (uint8_t)number};
    uint8_t in[140] = {0xFF, (uint8_t)flag, 0x5A, 0x5D, 0, (uint8_t)(number >> 8), 0x5C, 0x5D, out[4], out[5]};
    memcpy(in + 10, cards[port != 0] + number * 128, 128);
    in[138] = sum_of(in + 8, 130), in[139] = 'G';
    transfer(__LINE__, out, in, 140);
}

static void write_sector(int number, int flag, int seed, int spoil, int end)
{
    uint8_t out[138] = {0x81, 'W', 0, 0, (uint8_t)(number >> 8), (uint8_t)number};
    uint8_t in[138] = {0xFF, (uint8_t)flag, 0x5A, 0x5D};
    for (int i = 0; i < 128; i++) out[6 + i] = (uint8_t)(seed + i * 7);
    out[134] = (uint8_t)(sum_of(out + 4, 130) ^ spoil);
    memcpy(in + 5, out + 4, 130);
    in[135] = 0x5C, in[136] = 0x5D, in[137] = (uint8_t)end;
    transfer(__LINE__, out, in, 138);
}

static void memory_cards(void)
{
    static uint8_t before[PSX_CARD_SIZE];
    reset(), psx_pads_connect(&p, 0, PSX_PAD_NONE), psx_pads_connect(&p, 1, PSX_PAD_NONE);
    for (int i = 0; i < PSX_CARD_SIZE; i++) cards[0][i] = (uint8_t)(i * 31 + i / 128), cards[1][i] = (uint8_t)~cards[0][i];
    psx_pads_card(&p, 0, cards[0]);
    for (int n = 0; n < 2; n++) {
        port = n * PORT2;
        if (n) TRANSFER(1, 0x81, 0xFF); /* no card in the second slot yet */
        psx_pads_card(&p, n, cards[n]);
        TRANSFER(10, 0x81, 'S', 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 8, 0x5A, 0x5D, 0x5C, 0x5D, 4, 0, 0, 0x80);
        TRANSFER(2, 0x81, 'X', 0xFF, 8);
        read_sector(0, 8), read_sector(0x3FF, 8), read_sector(0x155, 8);
        TRANSFER(10, 0x81, 'R', 0, 0, 4, 0, 0, 0, 0, 0, 0xFF, 8, 0x5A, 0x5D, 0, 4, 0x5C, 0x5D, 0xFF, 0xFF); /* sector 400h */

        /* Writes that fail leave the card as it is */
        memcpy(before, cards[n], sizeof before);
        write_sector(5, 8, 1, 0x10, 0x4E), EQ(p.card[n].flag & 8, 8);
        write_sector(0x400, p.card[n].flag, 1, 0, 0xFF), write_sector(0xFFFF, p.card[n].flag, 1, 1, 0xFF);
        select();
        for (int i = 0; i < 100; i++) swap(i == 0 ? 0x81 : i == 1 ? 'W' : 0);
        PUT(CTRL, 0);
        EQ(memcmp(before, cards[n], sizeof before), 0), EQ(p.card[n].dirty, 0), EQ(p.card[n].writes, 0);

        write_sector(0x3F, p.card[n].flag, 2, 0, 'G'), EQ(p.card[n].dirty, 1), EQ(p.card[n].writes, 1);
        EQ(cards[n][0x3F * 128], 2), EQ(cards[n][0x3F * 128 + 127], (uint8_t)(2 + 127 * 7));
        memcpy(before + 0x3F * 128, cards[n] + 0x3F * 128, 128), EQ(memcmp(before, cards[n], sizeof before), 0);
        p.card[n].dirty = 0;
        write_sector(0x3FF, 0, 3, 0, 'G'), EQ(p.card[n].dirty, 1), EQ(p.card[n].writes, 2);
        read_sector(0x3FF, 0), read_sector(0x3F, 0);
        write_sector(5, 0, 1, 1, 0x4E), write_sector(5, p.card[n].flag, 1, 0, 'G'), read_sector(5, 0);
    }
    port = 0;

    /* The sector takes about 31000 cycles to come */
    select();
    for (int i = 0; i < 6; i++) swap(i == 0 ? 0x81 : i == 1 ? 'R' : 0);
    PUT(DATA, 0), RUN(BYTE + 30000), EQ(FLAGS & IRQ, 0), RUN(2000), EQ(FLAGS & IRQ, IRQ);

    reset(), EQ(p.card[0].data == cards[0], 1), EQ(p.card[0].dirty, 1), EQ(p.card[0].writes, 3), EQ(p.card[0].flag, 8);
    select(), swap(0x81), swap('R'), psx_pads_card(&p, 0, 0), EQ(swap(0), 0xFF); /* taken out */
    EQ(p.card[0].dirty, 0), EQ(p.card[0].writes, 0);

    /* A pad and a card on the same port */
    psx_pads_card(&p, 0, cards[0]), psx_pads_connect(&p, 0, PSX_PAD_DIGITAL);
    TRANSFER(5, 1, 0x42, 0, 0, 0, 0xFF, 0x41, 0x5A, 0xFF, 0xFF), read_sector(1, 8);
}

static void format(void)
{
    uint8_t *c = cards[0];
    memset(c, 0x77, PSX_CARD_SIZE), psx_card_format(c);
    EQ(c[0], 'M'), EQ(c[1], 'C'), EQ(c[127], 0x0E);
    for (int i = 0; i < 36; i++) EQ(sum_of(c + i * 128, 128), 0);
    for (int i = 1; i < 16; i++) EQ(c[i * 128], 0xA0), EQ(c[i * 128 + 4], 0), EQ(c[i * 128 + 8], 0xFF), EQ(c[i * 128 + 9], 0xFF);
    for (int i = 1; i < 16; i++) EQ(c[i * 128 + 127], 0xA0), EQ(sum_of(c + i * 128 + 10, 117), 0);
    for (int i = 16; i < 36; i++) EQ(memcmp(c + i * 128, "\xFF\xFF\xFF\xFF\0\0\0\0\xFF\xFF\0", 11), 0), EQ(c[i * 128 + 127], 0);
    EQ(c[36 * 128], 0xFF), EQ(c[56 * 128 - 1], 0xFF), EQ(memcmp(c, c + 63 * 128, 128), 0);
}

static uint32_t state = 1;
static uint32_t dice(uint32_t sides)
{
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return state % sides;
}

/* The same except for the things that belong to the caller. */
static int same(const PsxPads *a, const PsxPads *b)
{
    PsxPads x = *a, y = *b;
    x.user = y.user = 0;
    for (int n = 0; n < 2; n++) x.card[n].data = y.card[n].data = 0;
    return !memcmp(&x, &y, sizeof x);
}

/* The same history twice, once in the largest steps and once in small ones. */
static void large_against_small(void)
{
    static uint8_t other[2][PSX_CARD_SIZE];
    static const uint8_t common[] = {1, 1, 0x81, 0x42, 0x43, 0x44, 0x4D, 0x46, 'R', 'W', 'S', 0, 0, 0, 1, 2};
    static const uint16_t controls[] = {0, 0x1003, 0x1003, 0x1003, 0x1013, 0x1013, 0x3003, 0x3013, 0x0C03, 0x1C13, 0x0905,
                                        0x40, 2};
    memcpy(other, cards, sizeof other);
    for (int round = 0; round < 2000; round++) {
        PsxPads big, small;
        int big_calls = 0, small_calls = 0;
        memset(&big, 0, sizeof big);
        big.irq = line;
        for (int n = 0; n < 2; n++) psx_pads_connect(&big, n, (int)dice(4)), psx_pads_analog(&big, n, dice(2));
        small = big, big.user = &big_calls, small.user = &small_calls;
        for (int n = 0; n < 2; n++)
            if (dice(3)) psx_pads_card(&big, n, cards[n]), psx_pads_card(&small, n, other[n]);
        psx_pads_write(&big, BAUD, 0x88), psx_pads_write(&small, BAUD, 0x88);
        for (int event = 0; event < 150; event++) {
            uint32_t what = dice(24);
            uint32_t address = DATA;
            uint16_t value = common[dice(sizeof common)];
            if (what < 1) address = DATA + dice(16), value = (uint16_t)dice(0x10000) & 0x3FF;
            else if (what < 4) address = CTRL, value = controls[dice(sizeof controls / sizeof *controls)];
            if (what < 13) {
                psx_pads_write(&big, address, value), psx_pads_write(&small, address, value);
                if (what < 4) continue;
            } else if (what < 15) {
                address = DATA + dice(16);
                EQ(psx_pads_peek(&big, address), psx_pads_peek(&small, address));
                EQ(psx_pads_read(&big, address), psx_pads_read(&small, address));
            } else if (what < 16) {
                uint8_t axes[4] = {(uint8_t)dice(256), 1, 2, 3};
                value = (uint16_t)dice(0x10000);
                psx_pads_input(&big, value & 1, value, axes), psx_pads_input(&small, value & 1, value, axes);
            }
            int64_t n = what < 13 && dice(8) ? 1700 : dice(3) ? dice(300) : dice(20) ? dice(4000) : dice(80000);
            int64_t next = psx_pads_next(&big), done = 0;
            int calls_before = small_calls;
            psx_pads_run(&big, n);
            while (done < n) {
                int64_t step = n < 400 ? 1 : 1 + dice(99);
                if (step > n - done) step = n - done;
                psx_pads_run(&small, step), done += step;
                if (done < next && small_calls != calls_before) EQ(small_calls, calls_before);
            }
            EQ(same(&big, &small), 1), EQ(big_calls, small_calls);
        }
        EQ(memcmp(cards, other, sizeof cards), 0);
        if (faults > 20) return;
    }
}

int main(void)
{
    registers();
    queue();
    interrupts();
    pads();
    configuration();
    memory_cards();
    format();
    large_against_small();
    printf("pads: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
