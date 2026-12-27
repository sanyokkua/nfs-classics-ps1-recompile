/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
/* The PlayStation's interrupt controller, I_STAT (1F801070h) and I_MASK (1F801074h). Written from hardware documentation. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { PSX_IRQ_VBLANK, PSX_IRQ_GPU, PSX_IRQ_CD, PSX_IRQ_DMA, PSX_IRQ_TIMER0, PSX_IRQ_TIMER1, PSX_IRQ_TIMER2, PSX_IRQ_PADS,
       PSX_IRQ_SIO1, PSX_IRQ_SPU, PSX_IRQ_LIGHTPEN, PSX_IRQ_COUNT };

typedef struct PsxIrq { /* all 0 at power-on */
    uint16_t status, mask;
    uint16_t level; /* the request lines as last seen */
} PsxIrq;

/* The request line of one source. Only the change from 0 to 1 sets its bit in I_STAT, whatever the mask is. */
static inline void psx_irq_set(PsxIrq *q, int source, int level)
{
    uint16_t bit = (uint16_t)(1u << source);
    if (level && !(q->level & bit)) q->status |= bit;
    q->level = (uint16_t)(level ? q->level | bit : q->level & ~bit);
}

/* A source that only tells the moment of its request. */
static inline void psx_irq_pulse(PsxIrq *q, int source)
{
    psx_irq_set(q, source, 0);
    psx_irq_set(q, source, 1);
    psx_irq_set(q, source, 0);
}

/* The CPU's interrupt input, bit 10 of its CAUSE register; not a latch. */
static inline int psx_irq_line(const PsxIrq *q) { return (q->status & q->mask) != 0; }

/* Whole words. The unused upper halves hold leftovers of the bus on the console, here 0. */
static inline uint32_t psx_irq_read(const PsxIrq *q, uint32_t address) { return address & 4 ? q->mask : q->status; }

/* The registers take the whole word that is on the bus. For narrow writes that is the CPU register, shifted left by
 * 8 times the low two bits of the address, which PSX_IO_WORD in machine.h does. */
static inline void psx_irq_write(PsxIrq *q, uint32_t address, uint32_t word)
{
    if (address & 4) q->mask = (uint16_t)(word & ((1u << PSX_IRQ_COUNT) - 1));
    else q->status &= (uint16_t)word; /* 0 acknowledges, 1 leaves the bit alone */
}

#ifdef __cplusplus
}
#endif
