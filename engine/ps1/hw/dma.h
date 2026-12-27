/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's DMA controller, 1F801080h-1F8010FFh. Written from hardware documentation and published measurements of
 * the hardware. Time comes only from psx_dma_run, so the same calls always give the same result, and one call with a large
 * count is the same as many calls with small ones, as long as the devices answer the same. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PSX_DMA_MDEC_IN, PSX_DMA_MDEC_OUT, PSX_DMA_GPU, PSX_DMA_CD, PSX_DMA_SPU, PSX_DMA_PIO, PSX_DMA_CLEAR, PSX_DMA_CHANNELS };

/* A device. Any function may be null. None may call the functions below, except psx_dma_word_from. */
typedef struct PsxDmaPort {
    uint32_t (*read)(void *user);             /* the next word from the device */
    void (*write)(void *user, uint32_t word);
    /* Words that the device gives (to_device 0) or takes (1) at this moment; its request line. Null: it never requests, and
     * transfers only when the program forces them. That is so for the CD drive. */
    int (*ready)(void *user, int to_device);
    void *user;
} PsxDmaPort;

typedef struct PsxDmaChannel {
    uint32_t madr, bcr, chcr;
    int64_t until; /* begins nothing before this time */
    uint8_t rank;  /* 0: served last, 6: longest ago */
    uint8_t fresh; /* started, and nothing moved yet */
} PsxDmaChannel;

typedef struct PsxDma {
    PsxDmaChannel channel[PSX_DMA_CHANNELS];
    uint32_t dpcr, dicr; /* dicr without bit 31 */
    uint8_t level;       /* that bit */

    int64_t now;  /* CPU cycles since the reset; the times below and until count the same way */
    int64_t next; /* the controller acts, INT64_MAX: never */
    int64_t busy; /* it has the bus until then */

    /* the unit under way: a whole transfer (mode 0), a block (1), a node of a list (2) */
    int8_t owner;            /* its channel, or -1 */
    uint8_t mode, to_device, forced;
    int32_t step;            /* bytes from word to word */
    uint32_t at, left;       /* address of the next word; words to go */
    uint32_t window, window_left, pause; /* chopping: words at a time, 0 for off; what is left of them; cycles between */
    uint32_t place;          /* channel 1: words moved since it was started */
    uint32_t from;           /* see psx_dma_word_from */

    uint16_t clocks[PSX_DMA_CHANNELS][2]; /* CPU cycles a word: from the device, to the device */

    /* Set by the caller before the reset. */
    uint8_t *ram; /* 2 MB, little-endian */
    PsxDmaPort port[PSX_DMA_CHANNELS];
    /* The interrupt request line (DICR bit 31), called with the new level at each change. May be null. */
    void (*irq)(void *user, int level);
    /* Channel 2 is about to fetch the first node of a list, at this address in RAM. May be null. */
    void (*list_start)(void *user, uint32_t madr);
    /* Words in one row of an 8x8 block that comes from the MDEC, when four of them make a macroblock and have to be put side
     * by side: 4 for 15 bits, 6 for 24 bits, and 0 for 4 and 8 bits. Null is 0. */
    int (*block_row)(void *user);
    void *user; /* of these three */
} PsxDma;

/* Power on. Keeps ram, port and the callbacks; none is called. */
void psx_dma_reset(PsxDma *d);

void psx_dma_run(PsxDma *d, int64_t cycles); /* CPU cycles (33.8688 MHz) pass */

/* CPU cycles (at least 1) until the controller next acts; only then psx_dma_run calls a callback. INT64_MAX for never.
 * While a channel waits for a device it asks again every few cycles, so bring the devices to that time first. */
int64_t psx_dma_next(const PsxDma *d);

/* CPU cycles until the bus is free, 0 when it is. The CPU stops for that time when it reads RAM or a register, or when its
 * four queued writes are full. Ask again afterwards: the next words may follow at once. */
int64_t psx_dma_busy(const PsxDma *d);

/* Accesses of size 1, 2 or 4, aligned. value is the whole CPU register also for the narrow ones, because all registers but
 * the block count take more of it than the size says. peek has no side effects, and here reading has none either. */
uint32_t psx_dma_read(PsxDma *d, uint32_t address, int size);
uint32_t psx_dma_peek(const PsxDma *d, uint32_t address, int size);
void psx_dma_write(PsxDma *d, uint32_t address, uint32_t value, int size);

/* While a write callback runs: the physical address in RAM (below 200000h) that its word was read from. At all other times
 * FFFFFFFFh, so a word that the CPU writes to the GPU itself can be told apart. */
uint32_t psx_dma_word_from(const PsxDma *d);

/* Takes the times of the CD drive and the sound chip from the memory control registers 1F801014h (SPU), 1F801018h (CD) and
 * 1F801020h (common delays). Without this call they are 4 and 24 cycles a word, as with the values the BIOS sets first. */
void psx_dma_timing(PsxDma *d, uint32_t spu_delay, uint32_t cd_delay, uint32_t common);

#ifdef __cplusplus
}
#endif
