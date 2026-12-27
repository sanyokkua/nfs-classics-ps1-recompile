/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's motion decoder (MDEC), 1F801820h and 1F801824h.
 * Written from hardware documentation and published measurements of the hardware. Integer arithmetic only. Time comes
 * only from psx_mdec_run, so the same calls always give the same result, however the time is cut into steps. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PSX_MDEC_IN = 32, PSX_MDEC_OUT = 80 }; /* words: the input buffer; room for the longest output waiting */

/* One block on its way from codes to coefficients. */
typedef struct PsxMdecBlock {
    int16_t coef[64]; /* by row (vertical frequency), in halves */
    uint8_t scale;    /* quantisation scale of the block, 0-63 */
    uint8_t k;        /* index of the last coefficient, in the order of the codes */
    uint8_t begun, whole;
} PsxMdecBlock;

typedef struct PsxMdec {
    uint8_t quant[2][64]; /* luminance, colour; in the order of the codes */
    int16_t scale[64];    /* the matrix of the inverse transform */

    uint32_t in[PSX_MDEC_IN];
    uint32_t out[PSX_MDEC_OUT]; /* a ring */
    uint32_t held;              /* a command that came before the last one was finished */
    uint32_t left;              /* parameter words still to come */
    uint16_t count;             /* status bits 0-15 */
    uint8_t in_count, in_half;  /* words in the input buffer; halfwords of them already used */
    uint8_t in_ready;           /* the buffer got its 32nd or the last word: decoding may use it, nothing is added */
    uint8_t out_first, out_count;
    uint8_t is_held;
    uint8_t command; /* 0 none, 1 decode, 2 quantisation tables, 3 matrix */
    uint8_t format;  /* command bits 25-28: bit 0 mask bit, bit 1 signed, bits 2-3 depth */
    uint8_t enable;  /* control bits 29 (1: data-out request) and 30 (2: data-in request) */
    uint8_t place;   /* next table entry */

    PsxMdecBlock reading;           /* the block whose codes are being read */
    uint8_t reading_number;         /* its number: 0-3 Y1-Y4 (or 4 for monochrome Y), 4 Cr, 5 Cb */
    uint8_t working, working_number; /* 1 while a block is transformed or waits for room in the output */
    int32_t wait;                   /* CPU cycles until it is transformed */
    int8_t pixels[64];              /* that block */
    int8_t colour[2][64];           /* Cr, Cb of the macroblock */
} PsxMdec;

void psx_mdec_reset(PsxMdec *m); /* power-on: everything 0, the tables too; m need not be initialised */

void psx_mdec_command(PsxMdec *m, uint32_t word); /* 1F801820h write, CPU or DMA channel 0. Lost when can_take is 0 */
void psx_mdec_control(PsxMdec *m, uint32_t word); /* 1F801824h write. Its reset bit keeps the tables */
uint32_t psx_mdec_read(PsxMdec *m);               /* 1F801820h read, CPU or DMA channel 1; 0 when there is no data */
uint32_t psx_mdec_status(const PsxMdec *m);       /* 1F801824h read */

/* Output comes block by block, 8x8 pixels each, also for 16x16 macroblocks (Y1, Y2, Y3, Y4): 8, 16, 48 or 32 words a
 * block for 4, 8, 24 and 15 bits. Putting the blocks side by side is the work of DMA channel 1. */

int psx_mdec_can_take(const PsxMdec *m); /* words of input it takes now; 1 when it waits for a command, 0 when full */
int psx_mdec_has(const PsxMdec *m);      /* words of output ready now */

void psx_mdec_run(PsxMdec *m, int64_t cycles); /* CPU cycles (33.8688 MHz) pass */

/* Without registers and time: decodes the whole macroblocks in codes, as many as fit into most words, with the tables of
 * m and the format of its last command (command word 0 with bits 25-28 sets just the format). Returns the words written.
 * m is not changed. */
int psx_mdec_decode(PsxMdec *m, const uint16_t *codes, int count, uint32_t *out, int most);

#ifdef __cplusplus
}
#endif
