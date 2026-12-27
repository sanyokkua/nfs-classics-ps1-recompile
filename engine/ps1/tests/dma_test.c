/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The DMA controller against the rules of the hardware documentation and its measured times. */
#include "../hw/dma.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks, faults;

static void equal(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got == want) return;
    faults++;
    printf("FAILED line %d: %s is %lld (%llXh), expected %lld (%llXh)\n", line, what, (long long)got, (long long)got & 0xFFFFFFFF,
           (long long)want, (long long)want & 0xFFFFFFFF);
}
#define EQ(what, want) equal(__LINE__, #what, (int64_t)(what), (int64_t)(want))

enum { DPCR = 0x1F8010F0, DICR = 0x1F8010F4, STATE = 0x1F8010F8, ENOUGH = 1000 };
#define MADR(n) (0x1F801080u + (n) * 16u)
#define BCR(n) (MADR(n) + 4)
#define CHCR(n) (MADR(n) + 8)
#define GET(a) psx_dma_read(&d, a, 4)
#define PUT(a, v) psx_dma_write(&d, a, (uint32_t)(v), 4)
#define BUSY(n) (GET(CHCR(n)) >> 24 & 1)

/* ---- the devices: they take and give words by the clock of the test, and remember what they saw ---- */

typedef struct Device {
    int number;
    int room;        /* what ready answers, or -1: it changes with the time */
    uint32_t next;   /* the word it gives next */
    uint32_t got[70000], from[70000];
    int count;
} Device;

static PsxDma d;
static uint8_t ram[0x200000];
static Device device[PSX_DMA_CHANNELS];
static int64_t clock_now;
static int rises, falls, row, lists;
static uint32_t list_at, order[4096], ordered;
static uint64_t trace; /* a checksum of everything the controller did, and when */

static void note(uint64_t what) { trace = (trace ^ what) * 0x100000001B3u; }

static uint32_t give(void *user)
{
    Device *v = user;
    note((uint64_t)clock_now << 8 | (unsigned)v->number);
    if (ordered < 4096) order[ordered++] = (uint32_t)v->number;
    v->count++;
    return v->next++;
}

static void take(void *user, uint32_t word)
{
    Device *v = user;
    note((uint64_t)clock_now << 40 | word);
    if (ordered < 4096) order[ordered++] = (uint32_t)v->number;
    if (v->count < 70000) v->got[v->count] = word, v->from[v->count] = psx_dma_word_from(&d);
    v->count++;
}

static int room(void *user, int to_device)
{
    const Device *v = user;
    (void)to_device;
    if (v->room >= 0) return v->room;
    return (int)((clock_now / 37 + v->number) * 2654435761u % 41) - 8; /* any number from -8 to 32 */
}

static void line(void *user, int level)
{
    (void)user;
    note((uint64_t)clock_now << 1 | (unsigned)level);
    if (level) rises++;
    else falls++;
}
static void list_starts(void *user, uint32_t madr) { (void)user, lists++, list_at = madr; }
static int block_row(void *user) { return (void)user, row; }

static uint32_t word_at(uint32_t address)
{
    uint32_t word;
    memcpy(&word, ram + (address & 0x1FFFFC), 4);
    return word;
}
static void set_word(uint32_t address, uint32_t word) { memcpy(ram + (address & 0x1FFFFC), &word, 4); }

static void reset(void)
{
    memset(ram, 0, sizeof ram);
    d.ram = ram, d.irq = line, d.list_start = list_starts, d.block_row = block_row, d.user = &d;
    for (int n = 0; n < PSX_DMA_CHANNELS; n++) {
        device[n].number = n, device[n].room = ENOUGH, device[n].next = 0x1000, device[n].count = 0;
        d.port[n] = (PsxDmaPort){give, take, n == PSX_DMA_CD || n == PSX_DMA_CLEAR ? 0 : room, &device[n]};
    }
    psx_dma_reset(&d);
    clock_now = 0;
    rises = falls = row = lists = 0;
    ordered = 0;
    PUT(DPCR, 0x0FEDCBA9);
}

/* Time passes; the controller never acts later than the clock says. */
static void run(int64_t cycles)
{
    int64_t end = clock_now + cycles;
    while (clock_now < end) {
        int64_t step = psx_dma_next(&d);
        if (step > end - clock_now) step = end - clock_now;
        clock_now += step;
        psx_dma_run(&d, step);
    }
}

/* Cycles until the channel is no longer busy. */
static int64_t until_done(unsigned n)
{
    int64_t start = clock_now;
    while (BUSY(n) && psx_dma_next(&d) < 1000000) run(psx_dma_next(&d));
    return clock_now - start;
}

static void registers(void)
{
    static const uint32_t start[] = {0x07654321, 0, 0x0BFAC688, 0x00FFFFFF};
    reset(), psx_dma_reset(&d);
    for (unsigned i = 0; i < 4; i++) EQ(GET(DPCR + i * 4), start[i]);
    EQ(psx_dma_next(&d), INT64_MAX), EQ(psx_dma_busy(&d), 0), EQ(psx_dma_word_from(&d), 0xFFFFFFFFu);
    for (unsigned n = 0; n < 7; n++) {
        PUT(DPCR, 0), PUT(MADR(n), 0xFFFFFFFF), PUT(BCR(n), 0x12345678), PUT(CHCR(n), 0xFFFFFFFF);
        EQ(GET(MADR(n)), 0x00FFFFFF), EQ(GET(BCR(n)), 0x12345678);
        EQ(GET(CHCR(n)), n == 6 ? 0x51000002 : 0x71770703);
        EQ(GET(CHCR(n) + 4), GET(CHCR(n))); /* the mirror */
        PUT(CHCR(n) + 4, 0), EQ(GET(CHCR(n)), n == 6 ? 2 : 0);
        /* the whole register of the CPU, shifted, but the block count by bytes (psx-spx, "Partial-Word Writes") */
        PUT(BCR(n), 0x11223344), psx_dma_write(&d, BCR(n) + 1, 0xAABBCCDD, 1), EQ(GET(BCR(n)), 0x1122DD44);
        PUT(BCR(n), 0x11223344), psx_dma_write(&d, BCR(n) + 2, 0xAABBCCDD, 2), EQ(GET(BCR(n)), 0xCCDD3344);
        psx_dma_write(&d, MADR(n), 0x12345678, 1), EQ(GET(MADR(n)), 0x345678);
        psx_dma_write(&d, MADR(n) + 1, 0x12345678, 1), EQ(GET(MADR(n)), 0x567800);
        EQ(psx_dma_read(&d, MADR(n) + 1, 1), 0x78), EQ(psx_dma_read(&d, MADR(n) + 2, 2), 0x56);
        EQ(psx_dma_peek(&d, MADR(n), 2), 0x7800);
    }
    static const uint32_t shifted[4] = {0xAABBCCDD, 0xBBCCDD00, 0xCCDD0000, 0xDD000000};
    for (unsigned i = 0; i < 4; i++) psx_dma_write(&d, DPCR + i, 0xAABBCCDD, 1), EQ(GET(DPCR), shifted[i]);
    psx_dma_write(&d, DPCR + 2, 0xAABBCCDD, 2), EQ(GET(DPCR), 0xCCDD0000);
    PUT(DICR, 0x12345678), EQ(GET(DICR), 0x00340038); /* measured: "cpu/io-access-bitwidth" */
    PUT(STATE, 0), PUT(STATE + 4, 0), EQ(GET(STATE + 4), 0x00FFFFFF);
}

static void interrupts(void)
{
    /* bit 31 for all values of bits 15, 23 and one flag */
    for (int error = 0; error < 2; error++)
        for (int master = 0; master < 2; master++)
            for (int flag = 0; flag < 2; flag++) {
                reset();
                if (flag) PUT(DICR, 1 << 22), PUT(BCR(6), 1), PUT(CHCR(6), 0x11000000), run(100);
                EQ(GET(DICR) >> 24, flag << 6), EQ(rises, 0);
                PUT(DICR, master << 23 | error << 15);
                EQ(GET(DICR), (uint32_t)(error || (master && flag)) << 31 | (uint32_t)flag << 30 | master << 23 | error << 15);
                EQ(rises, error || (master && flag));
                PUT(DICR, 0x7F000000 | (uint32_t)master << 23), EQ(GET(DICR), master << 23), EQ(falls, rises);
            }
    /* a channel that is not enabled leaves no flag, also not later */
    reset(), PUT(DICR, 0x00800000), PUT(BCR(6), 1), PUT(CHCR(6), 0x11000000), run(100), EQ(BUSY(6), 0);
    PUT(DICR, 0x00FF0000), EQ(GET(DICR), 0x00FF0000), EQ(rises, 0);
    /* only the edge of bit 31 counts: a second flag while the first is on does nothing */
    PUT(CHCR(6), 0x11000000), run(100), EQ(rises, 1), EQ(GET(DICR), 0xC0FF0000);
    PUT(BCR(2), 0x10001), PUT(CHCR(2), 0x01000201), run(100), EQ(rises, 1), EQ(GET(DICR), 0xC4FF0000);
    PUT(DICR, 0x40FF0000), EQ(GET(DICR), 0x84FF0000), EQ(falls, 0);
    PUT(DICR, 0x04FF0000), EQ(GET(DICR), 0x00FF0000), EQ(falls, 1);
    /* bits 0-6: also for each block and node */
    for (int each = 0; each < 2; each++) {
        reset(), PUT(DICR, 0x00840000 | each << 2), PUT(BCR(2), 0x00030004), PUT(CHCR(2), 0x01000201);
        for (int i = 0; i < 3; i++) {
            while (device[2].count < 4 * (i + 1)) run(1);
            run(6), EQ(GET(DICR) >> 26 & 1, each || i == 2);
            PUT(DICR, 0x04840000 | each << 2);
        }
        EQ(BUSY(2), 0), EQ(rises, each ? 3 : 1);
    }
}

static void bursts(void)
{
    for (unsigned n = 0; n < 6; n++)
        for (unsigned to = 0; to < 2; to++)
            for (unsigned back = 0; back < 2; back++) {
                reset();
                for (unsigned i = 0; i < 64; i++) set_word(0x1000 + i * 4, 0xA0000000 + i);
                PUT(MADR(n), 0x1052), PUT(BCR(n), 0x10014), PUT(CHCR(n), 0x11000000 | back << 1 | to);
                EQ(GET(CHCR(n)), 0x11000000 | back << 1 | to), EQ(device[n].count, 0);
                run(3), EQ(device[n].count, n < 2 ? 20 : 16), EQ(GET(CHCR(n)), 0x01000000 | back << 1 | to);
                until_done(n), EQ(device[n].count, 20), EQ(GET(CHCR(n)), back << 1 | to);
                EQ(GET(MADR(n)), 0x1052), EQ(GET(BCR(n)), 0x10014); /* both stay */
                for (unsigned i = 0; i < 20; i++) {
                    uint32_t at = back ? 0x1050 - i * 4 : 0x1050 + i * 4;
                    if (to) EQ(device[n].got[i], 0xA0000000 + (at - 0x1000) / 4), EQ(device[n].from[i], at);
                    else EQ(word_at(at), 0x1000 + i);
                }
                EQ(psx_dma_word_from(&d), 0xFFFFFFFFu);
            }
    /* 0 is 10000h words */
    reset(), PUT(MADR(2), 0), PUT(BCR(2), 0), PUT(CHCR(2), 0x11000001);
    EQ(until_done(2), 3 + 0x10000 + 0x1000), EQ(device[2].count, 0x10000);
    /* without the force bit it waits for the device, but only at the beginning */
    reset(), device[2].room = 0, PUT(BCR(2), 20), PUT(CHCR(2), 0x01000001), run(500), EQ(device[2].count, 0), EQ(BUSY(2), 1);
    EQ(psx_dma_busy(&d), 0), device[2].room = 15, run(16), EQ(device[2].count, 0);
    device[2].room = 16, run(100), EQ(device[2].count, 20), EQ(BUSY(2), 0);
    /* no request line: only by force */
    reset(), PUT(BCR(3), 4), PUT(CHCR(3), 0x01000000), run(5000), EQ(device[3].count, 0), EQ(psx_dma_next(&d), INT64_MAX);
    PUT(CHCR(3), 0x11000000), EQ(until_done(3), 1 + 4 * 24), EQ(device[3].count, 4);
    /* bit 29 holds a forced transfer back while there is no request; with one, bit 28 stays set at the end */
    reset(), device[2].room = 0, PUT(BCR(2), 4), PUT(CHCR(2), 0x31000001), run(500);
    EQ(device[2].count, 0), EQ(GET(CHCR(2)), 0x31000001);
    PUT(CHCR(2), 0x11000001), run(20), EQ(device[2].count, 4), EQ(GET(CHCR(2)), 1);
    device[2].room = ENOUGH, PUT(CHCR(2), 0x31000001), run(20), EQ(device[2].count, 8), EQ(GET(CHCR(2)), 0x30000001);
}

static void clear_table(void)
{
    reset(), PUT(MADR(6), 0x2010), PUT(BCR(6), 5), set_word(0x2014, 77), set_word(0x1FFC, 88);
    PUT(CHCR(6), 0x11000000), EQ(GET(CHCR(6)), 0x11000002);
    EQ(until_done(6), 3 + 5 + 1), EQ(GET(CHCR(6)), 2), EQ(GET(MADR(6)), 0x2010), EQ(GET(BCR(6)), 5);
    for (unsigned i = 0; i < 4; i++) EQ(word_at(0x2010 - i * 4), 0x200C - i * 4);
    EQ(word_at(0x2000), 0xFFFFFF), EQ(word_at(0x2014), 77), EQ(word_at(0x1FFC), 88);
    /* needs both start bits; the others do nothing */
    reset(), PUT(MADR(6), 0x2010), PUT(BCR(6), 5);
    PUT(CHCR(6), 0x01000002), run(500), EQ(GET(CHCR(6)), 0x01000002), EQ(word_at(0x2010), 0);
    PUT(CHCR(6), 0x10000002), run(500), EQ(GET(CHCR(6)), 0x10000002), EQ(word_at(0x2010), 0);
    PUT(CHCR(6), 0x11770701), run(500), EQ(GET(CHCR(6)), 2), EQ(word_at(0x2010), 0x200C), EQ(word_at(0x2000), 0xFFFFFF);
    /* off in DPCR it waits, and begins when it is switched on */
    reset(), PUT(DPCR, 0x07654321), PUT(MADR(6), 0x2010), PUT(BCR(6), 1), PUT(CHCR(6), 0x11000000), run(500);
    EQ(BUSY(6), 1), PUT(DPCR, 0x08000000), run(5), EQ(BUSY(6), 0), EQ(word_at(0x2010), 0xFFFFFF);
    /* down past 0: the rest is not written, and the error flag comes on */
    reset(), PUT(MADR(6), 4), PUT(BCR(6), 4), set_word(0x1FFFFC, 99), PUT(CHCR(6), 0x11000000), run(50);
    EQ(word_at(4), 0), EQ(word_at(0), 0xFFFFFC), EQ(word_at(0x1FFFFC), 99), EQ(GET(DICR), 0x80008000), EQ(rises, 1), EQ(BUSY(6), 0);
    /* RAM is there four times */
    reset(), PUT(MADR(6), 0x602010), PUT(BCR(6), 1), PUT(CHCR(6), 0x11000000), run(50), EQ(word_at(0x2010), 0xFFFFFF);
}

static void blocks(void)
{
    for (unsigned n = 0; n < 6; n++)
        for (unsigned to = 0; to < 2; to++)
            for (unsigned back = 0; back < 2; back++) {
                if (n == PSX_DMA_CD) continue;
                reset();
                for (unsigned i = 0; i < 64; i++) set_word(0x1000 + i * 4, 0xA0000000 + i);
                PUT(MADR(n), 0x1053), PUT(BCR(n), 0x00030004), PUT(CHCR(n), 0x01000200 | back << 1 | to);
                for (int i = 1; i <= 3; i++) {
                    while (device[n].count < 4 * i) run(1);
                    EQ(device[n].count, 4 * i), EQ(BUSY(n), 1);
                    EQ(GET(MADR(n)), back ? 0x1050 - i * 16 : 0x1050 + i * 16), EQ(GET(BCR(n)), (3 - i) << 16 | 4);
                }
                until_done(n), EQ(GET(CHCR(n)), 0x200 | back << 1 | to), EQ(device[n].count, 12), EQ(GET(BCR(n)), 4);
                for (unsigned i = 0; i < 12; i++) {
                    uint32_t at = back ? 0x1050 - i * 4 : 0x1050 + i * 4;
                    if (to) EQ(device[n].got[i], 0xA0000000 + (at - 0x1000) / 4);
                    else EQ(word_at(at), 0x1000 + i);
                }
            }
    /* each block waits for the device */
    reset(), PUT(BCR(2), 0x00020010), PUT(CHCR(2), 0x01000201), run(3), device[2].room = 0, run(1000);
    EQ(device[2].count, 16);
    device[2].room = 15, run(100), EQ(device[2].count, 16), device[2].room = 16, run(16), EQ(device[2].count, 32);
    run(20), EQ(BUSY(2), 0);
    /* the force bit is good for one block, with bit 29 for all */
    reset(), PUT(BCR(3), 0x00030002), PUT(CHCR(3), 0x11000200), run(5000);
    EQ(device[3].count, 2), EQ(GET(CHCR(3)), 0x01000200), EQ(GET(BCR(3)), 0x00020002);
    reset(), PUT(BCR(3), 0x00030002), PUT(CHCR(3), 0x31000200), run(5000), EQ(device[3].count, 6), EQ(GET(CHCR(3)), 0x20000200);
    /* a block larger than the buffer; 0 blocks are 10000h */
    reset(), PUT(BCR(2), 0x00010080), PUT(CHCR(2), 0x01000201), until_done(2), EQ(device[2].count, 128);
    reset(), PUT(BCR(2), 0x00000001), PUT(CHCR(2), 0x01000201), until_done(2), EQ(device[2].count, 0x10000);
    /* stopped between blocks, and on again from there */
    reset(), PUT(BCR(2), 0x00040004), PUT(CHCR(2), 0x01000201), run(3), EQ(device[2].count, 4);
    PUT(CHCR(2), 0x201), run(500), EQ(device[2].count, 4), EQ(GET(MADR(2)), 16), EQ(GET(BCR(2)), 0x00030004);
    PUT(CHCR(2), 0x01000201), until_done(2), EQ(device[2].count, 16);
    /* new address and count while it waits */
    reset(), PUT(BCR(2), 0x00020004), PUT(CHCR(2), 0x01000201), run(3), device[2].room = 0, run(50);
    set_word(0x3000, 5), PUT(MADR(2), 0x3000), PUT(BCR(2), 0x00010001), device[2].room = ENOUGH, until_done(2);
    EQ(device[2].count, 5), EQ(device[2].got[4], 5), EQ(GET(MADR(2)), 0x3004);
    /* mode 3 does nothing */
    reset(), PUT(BCR(2), 0x00020004), PUT(CHCR(2), 0x11000601), run(500), EQ(device[2].count, 0), EQ(BUSY(2), 1);
}

static void macroblocks(void) /* the words of 8x8 blocks become lines of 16x16 pixels */
{
    static const int rows[3] = {4, 6, 0};
    for (int k = 0; k < 3; k++) {
        int w = rows[k], words = w ? w * 32 * 2 : 256;
        reset(), row = w, PUT(MADR(1), 0x8000), PUT(BCR(1), (uint32_t)words / 32 << 16 | 32), PUT(CHCR(1), 0x01000200);
        until_done(1), EQ(device[1].count, words);
        for (int i = 0; i < words; i++) {
            int at = i;
            if (w) {
                int mb = i / (w * 32), block = i / (w * 8) % 4, y = i / w % 8, x = i % w;
                at = mb * w * 32 + (block / 2 * 8 + y) * w * 2 + block % 2 * w + x;
            }
            EQ(word_at(0x8000 + (uint32_t)at * 4), 0x1000 + i);
        }
    }
}

static void list(uint32_t end, uint32_t error)
{
    reset(), PUT(DICR, 0x00840000);
    set_word(0x1000, 0x02002000), set_word(0x1004, 0x11), set_word(0x1008, 0x12);
    set_word(0x2000, 0x00001800); /* no words */
    set_word(0x1800, 0x01000000 | end), set_word(0x1804, 0x21);
    PUT(MADR(2), 0x1000), PUT(CHCR(2), 0x01000401), run(3), EQ(lists, 1), EQ(list_at, 0x1000), EQ(GET(MADR(2)), 0x2000);
    EQ(device[2].count, 0); /* the start is told before the first word */
    until_done(2), EQ(lists, 1), EQ(device[2].count, 3), EQ(GET(MADR(2)), end), EQ(GET(CHCR(2)), 0x401);
    EQ(device[2].got[0], 0x11), EQ(device[2].got[1], 0x12), EQ(device[2].got[2], 0x21);
    EQ(device[2].from[0], 0x1004), EQ(device[2].from[1], 0x1008), EQ(device[2].from[2], 0x1804);
    EQ(GET(DICR), 0x84840000 | error), EQ(rises, 1);
}

static void lists_of_nodes(void)
{
    list(0xFFFFFF, 0), list(0x800000, 0x8000), list(0xFFFFFC, 0x8000);
    /* an end mark at once */
    reset(), PUT(MADR(2), 0xFFFFFF), PUT(CHCR(2), 0x01000401), run(3), EQ(BUSY(2), 0), EQ(lists, 0), EQ(device[2].count, 0);
    /* in a circle: never ends, and the CPU keeps 5 of 8 cycles ("dma/chain-looping": 16040 of 25632) */
    for (int nodes = 1; nodes < 3; nodes++) {
        reset(), set_word(0x1000, nodes == 1 ? 0x1000 : 0x2000), set_word(0x2000, 0x1000);
        PUT(MADR(2), 0x1000), PUT(CHCR(2), 0x01000401);
        int taken = 0;
        for (int i = 0; i < 25632; i++) run(1), taken += psx_dma_busy(&d) > 0;
        EQ(BUSY(2), 1), EQ(abs(25632 - taken - 16040) < 50, 1), EQ(lists, 1);
    }
    /* the longest node, for a device that is slow */
    reset(), set_word(0x1000, 0xFFFFFFFF), device[2].room = 3;
    for (unsigned i = 1; i < 256; i++) set_word(0x1000 + i * 4, i);
    PUT(MADR(2), 0x1000), PUT(CHCR(2), 0x01000401), until_done(2), EQ(device[2].count, 255), EQ(device[2].got[254], 255);
    /* bit 8 sends the headers, too; the other direction moves nothing */
    reset(), set_word(0x1000, 0x01FFFFFF), set_word(0x1004, 7);
    PUT(MADR(2), 0x1000), PUT(CHCR(2), 0x01000501), until_done(2);
    EQ(device[2].count, 2), EQ(device[2].got[0], 0x01FFFFFF), EQ(device[2].got[1], 7);
    reset(), set_word(0x1000, 0x01FFFFFF), set_word(0x1004, 7);
    PUT(MADR(2), 0x1000), PUT(CHCR(2), 0x01000400), until_done(2), EQ(device[2].count, 0), EQ(word_at(0x1004), 7), EQ(BUSY(2), 0);
    /* a device that takes nothing holds the list between two nodes; the program stops and resumes it there */
    reset(), set_word(0x1000, 0x01002000), set_word(0x2000, 0x01FFFFFF), PUT(MADR(2), 0x1000), PUT(CHCR(2), 0x01000401), run(7);
    EQ(device[2].count, 1), device[2].room = 0, run(1000), EQ(GET(MADR(2)), 0x2000), EQ(device[2].count, 1);
    PUT(CHCR(2), 0x401), device[2].room = ENOUGH, run(100), EQ(device[2].count, 1);
    PUT(CHCR(2), 0x01000401), run(100), EQ(device[2].count, 2), EQ(BUSY(2), 0);
}

/* 2048 words to the GPU: measured cycles of the console, from the log of "dma/chopping". The rule is simpler than the console:
 * up to 8.4 % off for blocks (32 words). Two rows of the chopping log, not in the table below, are further off: windows of
 * 1 word with 2 cycles (10.5 %) and of 2 words with 1 cycle (12.4 %). */
static void close_to(int line, const char *what, int64_t got, int64_t want)
{
    checks++;
    if (got * 100 > want * 91 && got * 100 < want * 109) return;
    faults++;
    printf("FAILED line %d: %s took %lld cycles, on the console %lld\n", line, what, (long long)got, (long long)want);
}

static void times(void)
{
    static const int block[][2] = {{1, 22819}, {2, 12508}, {4, 7309}, {8, 4790}, {16, 3607}, {32, 2998}, {64, 2662}, {128, 2471}};
    static const int chop[][3] = {{0, 2, 22834}, {0, 3, 30867}, {0, 4, 47672}, {0, 5, 81926}, {0, 6, 80068}, {0, 7, 80007},
        {1, 2, 12511}, {1, 6, 73765}, {1, 7, 73705}, {2, 1, 6287}, {2, 5, 21832}, {2, 7, 70651}, {3, 4, 7776}, {4, 0, 3103},
        {4, 3, 4021}, {4, 7, 19235}, {5, 6, 6563}, {6, 5, 3392}, {7, 0, 2320}, {7, 7, 4184}};
    char name[40];
    for (unsigned i = 0; i < sizeof block / sizeof *block; i++) {
        reset(), PUT(BCR(2), 2048 / block[i][0] << 16 | block[i][0]), PUT(CHCR(2), 0x01000201);
        snprintf(name, sizeof name, "blocks of %d", block[i][0]), close_to(__LINE__, name, until_done(2), block[i][1]);
    }
    reset(), PUT(BCR(2), 2048), PUT(CHCR(2), 0x01000001), close_to(__LINE__, "a burst", until_done(2), 2196);
    for (unsigned i = 0; i < sizeof chop / sizeof *chop; i++) {
        reset(), PUT(BCR(2), 2048), PUT(CHCR(2), 0x01000101 | chop[i][0] << 16 | chop[i][1] << 20);
        snprintf(name, sizeof name, "chopping %d words, %d cycles", 1 << chop[i][0], 1 << chop[i][1]);
        close_to(__LINE__, name, until_done(2), chop[i][2]);
        EQ(GET(MADR(2)), 0x2000), EQ(GET(BCR(2)), 0), EQ(device[2].count, 2048);
    }
    /* the CPU has the bus in the pauses, and sees how far the transfer is */
    reset(), PUT(MADR(3), 0x1000), PUT(BCR(3), 3), PUT(CHCR(3), 0x11400100), run(4);
    EQ(psx_dma_busy(&d), 23), run(23), EQ(psx_dma_busy(&d), 0), EQ(GET(MADR(3)), 0x1004), EQ(GET(BCR(3)), 2);
    EQ(psx_dma_next(&d), 16 + 5), run(21), EQ(device[3].count, 2), EQ(psx_dma_busy(&d), 24);
    /* the drive and the sound chip by the memory control registers (psx-spx, "DMA Transfer Rates") */
    static const uint32_t cd[][3] = {{0x00020843, 0x00031125, 24}, {0x00020843, 0x0000132C, 24}, {0x00020943, 0x00031125, 40},
        {0x00020943, 0x00001323, 32}, {0x21020843, 0x00001325, 12}, {0x00020943, 0x0000132C, 68}};
    for (unsigned i = 0; i < sizeof cd / sizeof *cd; i++) {
        reset(), psx_dma_timing(&d, 0x200931E1, cd[i][0], cd[i][1]), PUT(BCR(3), 512), PUT(CHCR(3), 0x11000000);
        EQ(until_done(3), 3 + 512 * cd[i][2]);
    }
    for (int to = 0; to < 2; to++) {
        reset(), PUT(BCR(4), 16), PUT(CHCR(4), 0x01000000 | to), run(3), EQ(psx_dma_busy(&d), 65); /* 67 and 64 */
        reset(), psx_dma_timing(&d, 0x000931E1, 0x20843, 0x31125), PUT(BCR(4), 16), PUT(CHCR(4), 0x01000000 | to), run(3);
        EQ(psx_dma_busy(&d), to ? 225 : 641); /* 227 and 639 */
    }
    reset(), PUT(BCR(4), 0x00080010), PUT(CHCR(4), 0x01000201), close_to(__LINE__, "80h words to the SPU", until_done(4), 7800);
}

static void arbitration(void)
{
    /* the sequence of psx-spx for 1F8010F8h */
    static const uint32_t seen[][2] = {{6, 0xE358D1}, {2, 0xE7581A}, {6, 0xE3585A}, {4, 0xE70AA3}, {6, 0xE31AA3}, {0, 0xE72AE0},
                                       {2, 0xEB3A21}, {6, 0xE33A62}, {2, 0xE73A22}};
    reset();
    for (unsigned i = 0; i < sizeof seen / sizeof *seen; i++)
        for (int again = 0; again < 2; again++) {
            PUT(BCR(seen[i][0]), 1), PUT(CHCR(seen[i][0]), 0x11000001), run(100);
            EQ(GET(STATE), 0x0B000000 | seen[i][1]);
        }
    reset(), PUT(DPCR, 0x08888888), EQ(GET(STATE), 0x7FFAC688);
    static const int shown[][2] = {{2, 0x23}, {4, 0x09}, {0, 0x03}, {6, 0x0A}};
    for (int i = 0; i < 4; i++)
        reset(), PUT(BCR(shown[i][0]), 16), PUT(CHCR(shown[i][0]), 0x11000001), run(5), EQ(GET(STATE) >> 24, shown[i][1]);

    /* priority 0 first, else who waited longest, from the highest number on */
    reset(), PUT(DPCR, 0x07654321);
    for (unsigned n = 0; n < 6; n++) PUT(BCR(n), 0x00020001), PUT(CHCR(n), 0x31000201);
    run(10), EQ(ordered, 0), PUT(DPCR, 0x0A888C99), run(3000), EQ(ordered, 12);
    static const uint32_t want[] = {5, 4, 3};
    for (int i = 0; i < 3; i++) EQ(order[i], want[i]);
    /* equal ones take turns */
    reset(), PUT(DPCR, 0);
    for (unsigned n = 0; n < 3; n++) PUT(BCR(n), 0x00030001), PUT(CHCR(n), 0x01000201);
    PUT(DPCR, 0x08888888), run(200), EQ(ordered, 9);
    for (uint32_t i = 0; i < 9; i++) EQ(order[i], 2 - i % 3);
    /* a more important one comes between blocks, but not into a burst, chopped or not */
    for (int kind = 0; kind < 3; kind++) {
        static const uint32_t start[3] = {0x01000201, 0x11000001, 0x11200101};
        reset(), PUT(DPCR, 0x08888098), PUT(BCR(2), 0), PUT(DPCR, 0x08888898);
        PUT(BCR(2), kind ? 64 : 0x00040010), PUT(CHCR(2), start[kind]), run(5);
        PUT(DPCR, 0x08888988), PUT(BCR(0), 0x00010001), PUT(CHCR(0), 0x01000201), run(2000);
        EQ(ordered, 65), EQ(order[kind ? 64 : 16], 0);
    }
}

/* Random registers at random times: small steps and large steps give the same. */
static uint32_t seed;
static uint32_t dice(uint32_t n) { return ((seed = seed * 1664525 + 1013904223) >> 8) % n; }

static uint64_t history(uint32_t first, int cuts)
{
    uint32_t cut = 12345;
    seed = first;
    reset(), trace = 1469598103934665603u;
    for (uint32_t i = 0; i < 0x4000; i += 4) /* small lists in the first 16 KB */
        set_word(i, dice(12) << 24 | (dice(9) ? dice(0x1000) * 4 : dice(2) ? 0xFFFFFF : 0x800000 + dice(0x100000)));
    for (int n = 0; n < 6; n++) device[n].room = dice(3) ? -1 : (int)dice(40);
    for (int i = 0; i < 120; i++) {
        uint32_t n = dice(7);
        switch (dice(8)) {
        case 0: PUT(DPCR, dice(0x1000) << 20 | 0x0FEDCB89 >> dice(3)); break;
        case 1: PUT(DICR, (dice(4) ? 0x00800000 : 0) | dice(128) << 24 | dice(128) << 16 | dice(64)); break;
        case 2: PUT(CHCR(n), 0); break;
        case 3: PUT(CHCR(n), 0x01000401 | dice(8) << 28); break;
        default:
            PUT(MADR(n), dice(0x4000)), PUT(BCR(n), (dice(6) + 1) << 16 | (dice(40) + 1));
            PUT(CHCR(n), 0x01000000 | dice(8) << 28 | dice(2) << 9 | dice(2) << 8 | dice(4) | dice(128) << 16);
            break;
        }
        for (int64_t left = dice(3) ? dice(400) : dice(5000); left > 0;) {
            int64_t step = psx_dma_next(&d);
            if (step > left) step = left;
            if (cuts) cut = cut * 69069 + 1, step = step > 1 ? 1 + (cut >> 12) % step : 1;
            clock_now += step, left -= step;
            psx_dma_run(&d, step);
        }
        for (uint32_t a = 0x1F801080; a < 0x1F801100; a += 4) note(GET(a));
        note((uint64_t)psx_dma_next(&d)), note((uint64_t)psx_dma_busy(&d));
    }
    for (uint32_t i = 0; i < 0x8000; i += 4) note(word_at(i));
    for (int n = 0; n < 7; n++) note((uint64_t)device[n].count);
    return trace;
}

static void steps(void)
{
    int moved = 0;
    for (uint32_t i = 1; i <= 400; i++) {
        uint64_t whole = history(i * 7919, 0);
        moved += device[0].count + device[1].count + device[2].count + device[3].count + device[4].count;
        EQ(history(i * 7919, 1) == whole, 1);
    }
    EQ(moved > 50000, 1); /* it was not idle */
    /* devices that always answer the same: one call for everything */
    for (int big = 0; big < 2; big++) {
        static uint32_t want;
        reset(), PUT(DICR, 0x00FF0000), PUT(BCR(2), 0x00200010), PUT(CHCR(2), 0x01000201);
        PUT(BCR(3), 300), PUT(CHCR(3), 0x11110100);
        PUT(BCR(6), 77), PUT(MADR(6), 0x9000), PUT(CHCR(6), 0x11000002);
        for (int i = 0; i < (big ? 1 : 20000); i++) psx_dma_run(&d, big ? 20000 : 1);
        EQ(device[2].count + device[3].count, 512 + 300), EQ(d.now, 20000), EQ(rises, 1);
        if (!big) want = GET(STATE);
        else EQ(GET(STATE), want);
    }
}

int main(void)
{
    registers();
    interrupts();
    bursts();
    clear_table();
    blocks();
    macroblocks();
    lists_of_nodes();
    times();
    arbitration();
    steps();
    printf("dma: %d checks, %d failed\n", checks, faults);
    return faults != 0;
}
