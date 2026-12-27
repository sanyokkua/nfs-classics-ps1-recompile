/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's sound chip (SPU), 1F801C00h-1F801FFFh, with its 512 KiB of memory.
 * Written from hardware documentation and published measurements of the hardware. Integer arithmetic only. Time comes
 * only from psx_spu_sample, so the same calls always give the same result. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PSX_SPU_VOICES = 24, PSX_SPU_FIFO = 32, PSX_SPU_TAPS = 39 };

typedef struct PsxSpuVoice {
    int16_t sample[20];  /* a ring of 16 decoded samples; the first four again at the end, so that it never wraps */
    int16_t old, older;  /* the decoder's last two; a new note does not clear them */
    int16_t level;       /* ENVX */
    int16_t out;         /* after the envelope: modulates the next voice, goes to the capture buffers */
    uint32_t block;      /* byte address of the 16-byte block being read */
    uint16_t header;     /* its first halfword, as last read */
    uint16_t counter;    /* pitch counter, the part below one sample */
    uint8_t first;       /* ring index of the oldest sample the interpolation uses */
    uint8_t ahead;       /* samples decoded from there on; it uses 4 */
    uint8_t half;        /* halfwords of samples already read from the block, 0-7 */
    uint8_t middle;      /* 8 when the block was entered at its second half and nothing is read yet, or 0 */
    uint8_t phase;       /* 0 off, 1 attack, 2 decay, 3 sustain, 4 release */
    uint8_t rate, kind;  /* of the envelope in this phase */
    uint8_t wait;        /* samples until the attack begins */
    uint8_t loop_locked; /* the program wrote the loop address: loop-start flags do not change it */
} PsxSpuVoice;

typedef struct PsxSpu {
    uint16_t ram[0x40000];
    uint16_t reg[0x200]; /* as written; the loop addresses are changed by the voices too */
    PsxSpuVoice voice[PSX_SPU_VOICES];
    int16_t voice_volume[2][PSX_SPU_VOICES]; /* VOLXL, VOLXR */
    uint32_t moving[2];  /* a bit for each voice whose volume may change: written, or a sweep */
    int16_t volume[2];   /* MVOLXL, MVOLXR */
    uint32_t time;       /* samples since the reset */
    uint32_t ended;      /* ENDX */
    uint32_t key_on, key_off; /* written and not looked at yet */
    uint32_t key_fresh;  /* voices keyed on at the last look */
    uint16_t noise;
    uint16_t capture;    /* byte position in the four capture buffers */

    uint32_t watch;      /* the interrupt address in bytes, or FFFFFFFFh while the interrupt is off */
    uint8_t flag;        /* interrupt requested */
    uint16_t status;     /* STATX, as the last sample left it */

    uint32_t transfer;   /* byte address of the next halfword to move */
    uint16_t fifo[PSX_SPU_FIFO];
    uint8_t fifo_first, fifo_count;
    uint8_t sending;     /* a manual write is running */

    uint32_t echo;       /* the reverb's buffer address, in bytes */
    int16_t echo_in[2][PSX_SPU_TAPS * 2]; /* its input at 44,100 Hz, newest first; twice, so that it never wraps */
    int16_t echo_out[2][40];              /* its output at 22,050 Hz, the same way */
    uint8_t echo_in_at, echo_out_at;

    /* The interrupt request line: called with the new level at each change. The interrupt controller takes the change
     * from 0 to 1. May be null. Must not call the functions below. */
    void (*irq)(void *user, int level);
    void *user;
} PsxSpu;

/* Everything to 0, the memory too, except irq and user, and RAM_CTRL (1F801DACh), which gets 0004h as from the BIOS.
 * irq is not called. */
void psx_spu_reset(PsxSpu *s);

/* One sample at 44,100 Hz, every 768 CPU cycles. cd: left and right from the CD drive; out: left and right. */
void psx_spu_sample(PsxSpu *s, const int16_t cd[2], int16_t out[2]);

/* address: 1F801C00h-1F801FFFh; bit 0 is ignored. The chip has no 8-bit writes: a byte written to an even address is a
 * write of the CPU's low 16 bits, one to an odd address is nothing. Reading changes nothing; peek is for debuggers. */
uint16_t psx_spu_read(PsxSpu *s, uint32_t address);
uint16_t psx_spu_peek(const PsxSpu *s, uint32_t address);
void psx_spu_write(PsxSpu *s, uint32_t address, uint16_t value);

/* DMA channel 4, one word, low half first. Moved at once, whatever the transfer mode is: a DMA controller that wants
 * the real rhythm waits for the request, status bit 7. */
void psx_spu_dma_write(PsxSpu *s, uint32_t word);
uint32_t psx_spu_dma_read(PsxSpu *s);

#ifdef __cplusplus
}
#endif
