/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "dma.h"
#include <string.h>

/* Times in CPU cycles, all of them here and in clocks_of() and gap_after(). Fitted to the measured log of the public test
 * "dma/chopping" unless noted. */
enum {
    START_CYCLES = 3,     /* from the write that starts a channel to its first word (measured for channel 6) */
    ROW_WORDS = 16,       /* RAM needs a cycle more for every 16 words or part of them */
    BLOCK_GAP = 9,        /* mode 1: from the end of a block until the channel can have the next one */
    SPU_GAP_PER_WORD = 60, /* the sound chip asks for its next block only after about 64 cycles a word, bus time included */
    LIST_HEADER = 3,      /* mode 2: the bus is taken for the header of a node ... */
    LIST_GAP = 5,         /* ... and free after each node; only the ratio of the two is measured ("dma/chain-looping") */
    CHOP_OVERHEAD = 5,    /* added to each pause for the CPU */
    CHOP_LONGEST = 32,    /* that pause is no longer than this for each word of the DMA window */
    POLL_CYCLES = 16      /* a channel that waits looks at its device this often; ours, not the hardware's */
};

/* Where the documentation is silent or disagrees with itself: the choice made, 1 or 0. */
enum {
    FLAG_NEEDS_MASTER = 0,  /* DICR bits 24-30 are set only while bit 23 is on; 0: bits 16-22 are enough */
    TIES_BY_AGE = 1,        /* equal priority: who waited longest goes first; 0: the highest channel number */
    WAIT_WITHIN_UNIT = 1,   /* a device that is full or empty in the middle of a unit is waited for; 0: words get lost */
    ERROR_ENDS_LIST = 1,    /* a list that runs into an address without RAM is complete, interrupt included; 0: it hangs */
    LIST_REQUEST = 1        /* words the device must take before a node is fetched (the console: about 15 of 16) */
};
#define DICR_WRITABLE 0x00FF803Fu    /* bit 6 always reads 0 (measured); older text calls it writable */
#define UNKNOWN_REGISTER 0x00FFFFFFu /* 1F8010FCh; differs from console to console */
#define RAM_END 0x800000u            /* the 8 MB that the BIOS sets up, 2 MB four times */

enum { BURST, BLOCKS, LIST, RESERVED };
#define MODE(chcr) ((chcr) >> 9 & 3)
#define TO_DEVICE 0x00000001u
#define BACKWARDS 0x00000002u
#define CHOPPED 0x00000100u /* mode 2: the header is sent, too */
#define START 0x01000000u
#define FORCE 0x10000000u
#define HOLD 0x20000000u
#define CHCR_WRITABLE 0x71770703u
#define CLEAR_WRITABLE 0x51000000u /* channel 6 */

#define BUS_ERROR 0x00008000u
#define MASTER 0x00800000u
#define FLAGS 0x7F000000u

#define ADDRESS 0xFFFFFFu
#define END_MARK 0xFFFFFFu
#define NOWHERE 0xFFFFFFFFu
#define NEVER INT64_MAX

/* Words that go in one step, and that a device must have ready before a block of at least this size begins: its buffer. */
static const uint32_t portion[PSX_DMA_CHANNELS] = {32, 32, 16, 16, 16, 16, 0x10000};

static uint32_t smaller(uint32_t a, uint32_t b) { return a < b ? a : b; }
static uint32_t or_most(uint32_t count) { return count ? count : 0x10000; } /* 0 stands for 10000h */

/* ---- times ---- */

static int64_t clocks_of(const PsxDma *d, int n, uint32_t words)
{
    int64_t clocks = (int64_t)words * d->clocks[n][d->to_device];
    if (n != PSX_DMA_CD && n != PSX_DMA_PIO) clocks += (words + ROW_WORDS - 1) / ROW_WORDS; /* those are slower than RAM */
    return clocks;
}

static int64_t gap_after(const PsxDma *d, int n)
{
    if (d->mode == LIST) return LIST_GAP;
    if (n == PSX_DMA_SPU) return (int64_t)SPU_GAP_PER_WORD * or_most(d->channel[n].bcr & 0xFFFF);
    return BLOCK_GAP;
}

/* One word through a port of 8 or 16 bits, by its delay register and the common one. */
static uint16_t port_clocks(uint32_t delay, uint32_t common, int to_device)
{
    uint32_t units = delay & 0x1000 ? 2 : 4, strobe, gap = 1;
    if (delay & 0x20000000) return (uint16_t)(units * ((delay >> 24 & 15) + 2)); /* times of its own for DMA */
    strobe = ((to_device ? delay : delay >> 4) & 15) + 1;
    if (delay & 0x0100) gap = common & 15;
    if (delay & (to_device ? 0x0200 : 0x0400)) gap += (common >> (to_device ? 4 : 8) & 15) + (delay >> 8 & 1);
    return (uint16_t)(units * (strobe + gap));
}

void psx_dma_timing(PsxDma *d, uint32_t spu_delay, uint32_t cd_delay, uint32_t common)
{
    for (int to = 0; to < 2; to++) {
        d->clocks[PSX_DMA_SPU][to] = port_clocks(spu_delay, common, to);
        d->clocks[PSX_DMA_CD][to] = port_clocks(cd_delay, common, to);
    }
}

/* ---- interrupts ---- */

static void update_line(PsxDma *d)
{
    uint8_t level = d->dicr & BUS_ERROR || (d->dicr & MASTER && d->dicr & FLAGS);
    if (level == d->level) return;
    d->level = level;
    if (d->irq) d->irq(d->user, level);
}

static void bus_error(PsxDma *d)
{
    d->dicr |= BUS_ERROR;
    update_line(d);
}

static void raise_flag(PsxDma *d, int n)
{
    if (!(d->dicr >> (16 + n) & 1) || (FLAG_NEEDS_MASTER && !(d->dicr & MASTER))) return;
    d->dicr |= 1u << (24 + n);
    update_line(d);
}

/* ---- words ---- */

static uint32_t load(PsxDma *d, uint32_t address)
{
    uint32_t word;
    if (address >= RAM_END) return bus_error(d), 0xFFFFFFFF;
    memcpy(&word, d->ram + (address & 0x1FFFFC), 4);
    return word;
}

static void store(PsxDma *d, uint32_t address, uint32_t word)
{
    if (address >= RAM_END) bus_error(d);
    else memcpy(d->ram + (address & 0x1FFFFC), &word, 4);
}

/* The MDEC gives the four blocks of a macroblock one after the other. Two and two belong side by side: a row goes as many
 * rows further on as it has before it in its block, and the second block of a pair begins seven rows back. */
static int32_t beside(PsxDma *d)
{
    int32_t row = d->block_row ? d->block_row(d->user) : 0;
    uint32_t place = d->place++;
    if (row <= 0) return 0;
    int32_t block = (int32_t)(place / (8u * (uint32_t)row)), line = (int32_t)(place / (uint32_t)row % 8);
    return (block & 1 ? line - 7 : line) * row;
}

static void move_word(PsxDma *d, int n)
{
    const PsxDmaPort *p = &d->port[n];
    uint32_t address = d->at;
    d->at = (address + (uint32_t)d->step) & ADDRESS;
    d->left--;
    if (d->to_device) {
        uint32_t word = load(d, address);
        d->from = address >= RAM_END ? NOWHERE : address & 0x1FFFFC;
        if (p->write) p->write(p->user, word);
        d->from = NOWHERE;
    } else if (n == PSX_DMA_CLEAR) {
        store(d, address, d->left ? (address - 4) & ADDRESS : END_MARK);
    } else {
        int32_t aside = n == PSX_DMA_MDEC_OUT ? beside(d) * d->step : 0;
        store(d, (address + (uint32_t)aside) & ADDRESS, p->read ? p->read(p->user) : 0xFFFFFFFF);
    }
}

static int ready(const PsxDma *d, int n, int to_device)
{
    const PsxDmaPort *p = &d->port[n];
    return p->ready ? p->ready(p->user, to_device) : 0;
}

/* The next words of the unit under way. */
static void move(PsxDma *d)
{
    int n = d->owner;
    PsxDmaChannel *c = &d->channel[n];
    uint32_t words = smaller(d->left, portion[n]);
    if (d->window) words = smaller(words, d->window_left);
    if (!d->forced && WAIT_WITHIN_UNIT) {
        int now = ready(d, n, d->to_device);
        if (now <= 0) {
            d->next = d->now + POLL_CYCLES;
            return;
        }
        words = smaller(words, (uint32_t)now);
    }
    for (uint32_t i = 0; i < words; i++) move_word(d, n);
    d->next = d->busy = d->now + clocks_of(d, n, words);
    if (!d->window) return;
    c->madr = d->at; /* only a chopped transfer shows how far it is */
    c->bcr = (c->bcr & 0xFFFF0000) | (d->left & 0xFFFF);
    d->window_left -= words;
    if (d->window_left || !d->left) return;
    d->window_left = d->window;
    d->next += d->pause;
}

/* ---- units ---- */

static void complete(PsxDma *d, int n, int mode)
{
    PsxDmaChannel *c = &d->channel[n];
    if (mode == LIST && c->madr != END_MARK) {
        bus_error(d);
        if (!ERROR_ENDS_LIST) {
            c->until = NEVER;
            return;
        }
    }
    c->chcr &= ~START;
    if (mode != BURST || !(c->chcr & HOLD)) c->chcr &= ~FORCE;
    raise_flag(d, n);
}

static void begin(PsxDma *d, int n)
{
    PsxDmaChannel *c = &d->channel[n];
    uint32_t chcr = c->chcr;
    for (int i = 0; i < PSX_DMA_CHANNELS; i++) d->channel[i].rank += d->channel[i].rank < c->rank;
    c->rank = 0;
    d->mode = MODE(chcr);
    if (d->mode == LIST && c->madr >= RAM_END) {
        complete(d, n, LIST);
        return;
    }
    d->owner = (int8_t)n;
    d->forced = chcr & FORCE && !(d->mode == BURST && chcr & HOLD);
    if (!(chcr & HOLD)) c->chcr &= ~FORCE;
    d->to_device = chcr & TO_DEVICE;
    d->step = chcr & BACKWARDS && d->mode != LIST ? -4 : 4;
    d->at = c->madr & ~3u;
    d->window = 0;
    if (d->mode == BURST) {
        d->left = or_most(c->bcr & 0xFFFF);
        if (chcr & CHOPPED) {
            d->window = d->window_left = 1u << (chcr >> 16 & 7);
            d->pause = smaller(1u << (chcr >> 20 & 7), d->window * CHOP_LONGEST) + CHOP_OVERHEAD;
        }
    } else if (d->mode == BLOCKS) {
        d->left = or_most(c->bcr & 0xFFFF);
        c->madr = (d->at + d->left * (uint32_t)d->step) & ADDRESS; /* already the next block's */
        c->bcr -= 0x10000;
    } else {
        if (c->fresh && n == PSX_DMA_GPU && d->list_start) d->list_start(d->user, d->at & 0x1FFFFF);
        uint32_t header = load(d, d->at);
        c->madr = header & ADDRESS;
        d->left = d->to_device ? header >> 24 : 0; /* the other way only the headers are followed */
        if (d->to_device && chcr & CHOPPED) d->left++;
        else d->at += 4;
        d->next = d->busy = d->now + LIST_HEADER;
    }
    c->fresh = 0;
    if (d->mode != LIST) move(d);
}

static void finish(PsxDma *d)
{
    int n = d->owner;
    PsxDmaChannel *c = &d->channel[n];
    d->owner = -1;
    if (!(c->chcr & START)) return; /* stopped by the program, between two units */
    if (d->mode == BURST || (d->mode == BLOCKS ? c->bcr >> 16 == 0 : c->madr >= RAM_END)) {
        complete(d, n, d->mode);
        return;
    }
    c->until = d->now + gap_after(d, n);
    if (d->dicr >> n & 1) raise_flag(d, n);
}

/* ---- who is next ---- */

static int ahead(uint32_t priority_a, int rank_a, uint32_t priority_b, int rank_b)
{
    return priority_a != priority_b ? priority_a < priority_b : rank_a > rank_b;
}

static uint32_t priority(const PsxDma *d, int n) { return d->dpcr >> (n * 4) & 7; }

static int requested(const PsxDma *d, int n)
{
    const PsxDmaChannel *c = &d->channel[n];
    uint32_t mode = MODE(c->chcr), words = mode == LIST ? LIST_REQUEST : or_most(c->bcr & 0xFFFF);
    if (c->chcr & FORCE && !(mode == BURST && c->chcr & HOLD)) return 1;
    return ready(d, n, c->chcr & TO_DEVICE) >= (int)smaller(words, portion[n]) && d->port[n].ready;
}

/* Begins the most important unit, if any can begin now. */
static void choose(PsxDma *d)
{
    while (d->owner < 0) {
        int best = -1;
        d->next = NEVER;
        for (int n = 0; n < PSX_DMA_CHANNELS; n++) {
            const PsxDmaChannel *c = &d->channel[n];
            int64_t again = NEVER;
            if (!(c->chcr & START) || !(d->dpcr >> (n * 4 + 3) & 1) || MODE(c->chcr) == RESERVED) continue;
            if (c->until > d->now) again = c->until;
            else if (!requested(d, n)) again = d->port[n].ready ? d->now + POLL_CYCLES : NEVER;
            else if (best < 0 || ahead(priority(d, n), TIES_BY_AGE ? c->rank : n,
                                       priority(d, best), TIES_BY_AGE ? d->channel[best].rank : best)) best = n;
            if (again < d->next) d->next = again;
        }
        if (best < 0) return;
        begin(d, best);
    }
}

void psx_dma_run(PsxDma *d, int64_t cycles)
{
    int64_t end = d->now + cycles;
    while (d->next <= end) {
        d->now = d->next;
        if (d->owner >= 0 && d->left) {
            move(d);
            continue;
        }
        if (d->owner >= 0) finish(d);
        choose(d);
    }
    d->now = end;
}

int64_t psx_dma_next(const PsxDma *d) { return d->next == NEVER ? NEVER : d->next > d->now ? d->next - d->now : 1; }
int64_t psx_dma_busy(const PsxDma *d) { return d->busy > d->now ? d->busy - d->now : 0; }
uint32_t psx_dma_word_from(const PsxDma *d) { return d->from; }

void psx_dma_reset(PsxDma *d)
{
    static const uint8_t clocks[PSX_DMA_CHANNELS] = {1, 1, 1, 24, 4, 20, 1};
    memset(d->channel, 0, sizeof d->channel);
    for (int n = 0; n < PSX_DMA_CHANNELS; n++) {
        d->channel[n].rank = (uint8_t)n;
        d->clocks[n][0] = d->clocks[n][1] = clocks[n];
    }
    d->channel[PSX_DMA_CLEAR].chcr = BACKWARDS;
    d->dpcr = 0x07654321;
    d->dicr = 0, d->level = 0;
    d->now = d->busy = 0, d->next = NEVER;
    d->owner = -1;
    d->mode = d->to_device = d->forced = 0;
    d->step = 0;
    d->at = d->left = d->window = d->window_left = d->pause = d->place = 0;
    d->from = NOWHERE;
}

/* ---- registers ---- */

/* 1F8010F8h: the ranks, and a knock-out round between the channels and the CPU (7), who is ahead of whom. */
static int winner(const PsxDma *d, int a, int b, uint32_t bit, uint32_t *state)
{
    int second;
    if (d->owner >= 0 && d->busy > d->now && (a == d->owner || b == d->owner)) second = b == d->owner;
    else second = ahead(priority(d, b), b == 7 ? 7 : d->channel[b].rank, priority(d, a), a == 7 ? 7 : d->channel[a].rank);
    if (second) *state |= 1u << bit;
    return second ? b : a;
}

static uint32_t arbitration(const PsxDma *d)
{
    uint32_t state = 7u << 21;
    for (int n = 0; n < PSX_DMA_CHANNELS; n++) state |= (uint32_t)d->channel[n].rank << (n * 3);
    int low = winner(d, winner(d, 0, 1, 30, &state), winner(d, 2, 3, 28, &state), 29, &state);
    int high = winner(d, winner(d, 4, 5, 26, &state), winner(d, 6, 7, 24, &state), 25, &state);
    winner(d, low, high, 27, &state);
    return state;
}

static uint32_t reg(const PsxDma *d, uint32_t address)
{
    int n = (int)(address >> 4 & 7);
    if (n < PSX_DMA_CHANNELS) {
        const PsxDmaChannel *c = &d->channel[n];
        return address & 8 ? c->chcr : address & 4 ? c->bcr : c->madr;
    }
    switch (address & 0xC) {
    case 0x0: return d->dpcr;
    case 0x4: return d->dicr | (uint32_t)d->level << 31;
    case 0x8: return arbitration(d);
    default: return UNKNOWN_REGISTER;
    }
}

uint32_t psx_dma_peek(const PsxDma *d, uint32_t address, int size)
{
    return reg(d, address) >> (address & 3) * 8 & (0xFFFFFFFFu >> (32 - size * 8));
}

uint32_t psx_dma_read(PsxDma *d, uint32_t address, int size) { return psx_dma_peek(d, address, size); }

static void write_chcr(PsxDma *d, int n, uint32_t word)
{
    PsxDmaChannel *c = &d->channel[n];
    int started = !(c->chcr & START) && word & START;
    c->chcr = n == PSX_DMA_CLEAR ? (word & CLEAR_WRITABLE) | BACKWARDS : word & CHCR_WRITABLE;
    if (d->owner == n && d->mode == BURST) { /* ends it, or begins it anew; blocks and nodes are not cut short */
        d->owner = -1, d->left = 0;
        d->busy = d->now;
        started = (word & START) != 0;
        d->next = d->now + 1;
    }
    if (!started) return;
    c->fresh = 1;
    c->until = d->now + START_CYCLES;
    if (n == PSX_DMA_MDEC_OUT) d->place = 0;
}

void psx_dma_write(PsxDma *d, uint32_t address, uint32_t value, int size)
{
    int n = (int)(address >> 4 & 7), shift = (int)(address & 3) * 8;
    uint32_t word = value << shift; /* what is on the bus: the registers take all of it, whatever the size is */
    if (n < PSX_DMA_CHANNELS) {
        PsxDmaChannel *c = &d->channel[n];
        if (address & 8) {
            write_chcr(d, n, word);
        } else if (address & 4) { /* the only one that keeps the bytes that are not addressed */
            uint32_t lanes = (0xFFFFFFFFu >> (32 - size * 8)) << shift;
            c->bcr = (c->bcr & ~lanes) | (word & lanes);
        } else {
            c->madr = word & ADDRESS;
        }
    } else if ((address & 0xC) == 0) {
        d->dpcr = word;
    } else if ((address & 0xC) == 4) {
        d->dicr = (word & DICR_WRITABLE) | (d->dicr & FLAGS & ~word);
        update_line(d);
        return;
    } else {
        return;
    }
    if (d->owner < 0 && d->next > d->now + 1) d->next = d->now + 1; /* look again who can begin */
}
