/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's GPU as the console sees it: 1F801810h, 1F801814h, 1 MB of video memory, the time drawing takes and
 * the video beam. It is the later chip (208 pins, "v2", SCPH-1001 and after) with 1 MB.
 * Written from hardware documentation and published measurements of the hardware; the facts and what is uncertain are
 * in the fact sheet gpu-timing. Integer arithmetic only. Time comes only from psx_gpu_run, so the same calls always
 * give the same result, and one call with a large count is the same as many calls with small ones.
 * A command changes the video memory at the moment it starts; its time passes afterwards. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PSX_GPU_QUEUE = 32 }; /* the FIFO has 16 places; some commands wait in order without taking one */

/* Where a stream of GP0 words stands between two words */
typedef struct PsxGpuWalk {
    uint32_t left; /* words to come in this stage */
    uint8_t stage; /* 0 a command, 1 its parameters, 2 a poly-line's next piece or end, 3 its corner, 4 image data */
    uint8_t op;    /* the command's upper 8 bits */
} PsxGpuWalk;

typedef struct PsxGpu {
    uint16_t vram[512][1024];

    /* ---- drawing state, as last set by commands that ran ---- */
    uint32_t mode;        /* GP0(E1h) bits 0-13; textured polygons change bits 0-8 and 11 */
    uint32_t setting[4];  /* GP0(E2h-E5h), as GP1(10h) reads them */
    uint32_t mask;        /* GP0(E6h) bits 0-1 */
    uint16_t clut[256];   /* the GPU's own copy of the palette in use */
    uint32_t clut_low, clut_high; /* where its colours 0-15 and 16-255 are from, bit 16 set; 0: from nowhere */
    uint32_t cached[256]; /* texture cache: which 8 bytes of video memory each entry holds, + 1; the texels are not kept */

    /* ---- GP0 ---- */
    uint32_t queue[PSX_GPU_QUEUE];
    uint32_t queue_free;  /* a bit for each place in the ring: the word takes no space in the FIFO */
    uint8_t queue_first, queue_count, queue_spaced; /* spaced: words that do take space */
    uint8_t have, need;   /* words of the command being put together, and all of them */
    uint8_t quad;         /* 1 from the start of a quad's first triangle to the start of its second */
    uint8_t line;         /* a poly-line goes on: 1 its next piece, 2 only the corner is missing */
    uint32_t command[12];
    PsxGpuWalk tail;      /* after the newest word in the queue */
    uint32_t line_from, line_colour, line_next; /* the poly-line's last corner, its colour, the next colour */
    uint32_t overflows;   /* words written to a full FIFO. The console loses words there, here all are kept
                             (a counter for debugging) */

    /* Image transfer in progress */
    uint32_t move_left;   /* pixels */
    uint16_t move_x, move_y, move_w, move_h, move_col, move_row;
    uint8_t reading;      /* it goes to the CPU */
    uint32_t latch;       /* GPUREAD when no image data is there */

    /* ---- time, in 1/100 of a CPU cycle ---- */
    int64_t busy;         /* until the GPU takes the next word */
    int64_t setup;        /* until the DMA request comes back while the primitive is drawn */
    int64_t pace;         /* until the next image words are there for the DMA */
    int64_t first_time;   /* a quad's first triangle: its time, and what it drew */
    uint32_t first_rows, first_hidden, first_pixels, first_misses, first_palette;
    int speed;            /* psx_gpu_speed */

    /* ---- GP1 ---- */
    uint8_t direction, blanked, irq_flag, tall_memory;
    uint32_t display;     /* GP1(08h) bits 0-7 */
    uint16_t start_x, start_y, x1, x2, y1, y2; /* GP1(05h-07h) */

    /* ---- the beam ---- */
    int64_t beam;         /* place in the scanline, see gpu.c */
    int32_t scanline;     /* -1 just after a reset */
    uint32_t dot;         /* of this scanline, already counted */
    uint16_t stretch;     /* length of this frame when interlace was switched on too late in it, or 0 */
    uint8_t short_frame;  /* interlace: 0 in the long frame, 1 in the short one; without interlace, the kept type */
    uint8_t next_short;   /* the type of the next frame */
    uint8_t bit13;        /* of GPUSTAT */
    uint8_t in_hblank, in_vblank; /* outside GP1(06h), GP1(07h) */
    uint8_t field_sent;   /* this frame's call of field happened */
    uint8_t want_dots;

    /* ---- callbacks, may be null; must not call the functions below ---- */
    void (*irq)(void *user, int level);  /* GP0(1Fh) raises it, GP1(02h) and GP1(00h) end it */
    void (*vblank)(void *user, int level); /* interrupt 0 is the change from 0 to 1 */
    void (*hblank)(void *user, int level);
    void (*dots)(void *user, int count);      /* dots since the last call, always before a blank changes */
    void (*field)(void *user);                /* exactly once a frame: at the start of the vertical blank, or at the end
                                                 of a frame that has none */
    void *user;
} PsxGpu;

typedef struct PsxGpuPicture {
    int x, y;             /* first pixel in video memory; goes on at the other side past 1024 and 512 */
    int width, height;    /* pixels; height counts both fields when tall */
    int deep;             /* 24 bits a pixel instead of 15 */
    int interlaced;       /* the beam draws two fields */
    int tall;             /* interlaced and 480 lines: this field shows the rows y + field, y + field + 2, ... */
    int field;            /* 0 or 1 */
    int blanked;          /* the display is off, the picture is black */
    int pal;
    int clocks;           /* video clocks a pixel: 10, 8, 7, 5 or 4 */
    int x1, x2, y1, y2;   /* the part of the television's picture that is used: video clocks and scanlines */
    int dot1, dot2;       /* x1 and x2 in dots */
} PsxGpuPicture;

/* As after power on: everything 0, the video memory too, then what GP1(00h) sets. Keeps the callbacks, user, want_dots
 * and the speed. No callback is called; both blanks are at level 1 afterwards. */
void psx_gpu_reset(PsxGpu *g);

void psx_gpu_run(PsxGpu *g, int64_t cycles); /* CPU cycles (33.8688 MHz) pass */

/* CPU cycles (at least 1) until something next changes by itself: a callback, or a status bit or DMA request. */
int64_t psx_gpu_next(const PsxGpu *g);

/* Bit 2 of the address selects: 1F801810h (GP0, GPUREAD) or 1F801814h (GP1, GPUSTAT). peek changes nothing. */
void psx_gpu_write(PsxGpu *g, uint32_t address, uint32_t value);
uint32_t psx_gpu_read(PsxGpu *g, uint32_t address);
uint32_t psx_gpu_peek(const PsxGpu *g, uint32_t address);

/* DMA channel 2, one word; the same as GP0 and GPUREAD. */
void psx_gpu_dma_write(PsxGpu *g, uint32_t word);
uint32_t psx_gpu_dma_read(PsxGpu *g);

/* Words the GPU takes (to_gpu 1) or has (0) now, 0-16; 0 while it does not request, also when GP1(04h) says another
 * direction. A linked list asks before each node, a block transfer before each block. */
int psx_gpu_dma_ready(const PsxGpu *g, int to_gpu);

void psx_gpu_want_dots(PsxGpu *g, int on);  /* dots is called only while on */
void psx_gpu_speed(PsxGpu *g, int shift);   /* GP0 commands and transfers take 2^-shift of their time, 0-16 */
void psx_gpu_scanout(const PsxGpu *g, PsxGpuPicture *p); /* what the display shows now */

#ifdef __cplusplus
}
#endif
