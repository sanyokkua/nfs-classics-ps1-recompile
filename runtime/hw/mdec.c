/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The kit's movie decoder (engine/ps1/hw/mdec.c) in the place of Beetle's mdec.c: the calls its DMA and hw.c make.
 * Built instead of mdec.c with -DNFSC_OWN_MDEC=ON, until play has shown them equal. */
#include "engine/ps1/hw/mdec.h"
#include "mednafen/psx/psx.h"
#include "mednafen/psx/dma.h"
#include "mednafen/psx/mdec.h"

static PsxMdec mdec;
static uint32_t waiting[256];       /* words of a DMA block that the decoder does not take yet */
static unsigned first, count;
static unsigned read_words;         /* words of the current 16x16 block already read by DMA */

static void feed(void)
{
    while (count && psx_mdec_can_take(&mdec) > 0) {
        psx_mdec_command(&mdec, waiting[first]);
        first = (first + 1) % 256;
        count--;
    }
}
static void push(uint32_t word)
{
    if (count < 256) waiting[(first + count++) % 256] = word;
    feed();
}
static void touched(void) { if (PSX_AnyEventVirtual()) PSX_WakeVirtual(true); }

void MDEC_Power(void) { psx_mdec_reset(&mdec); count = read_words = 0; }

void MDEC_Run(int32_t cycles)
{
    if (cycles <= 0) return;
    psx_mdec_run(&mdec, cycles);
    feed();
}

bool MDEC_DMACanWrite(void) { return !count && (psx_mdec_status(&mdec) >> 28 & 1); }
bool MDEC_DMACanRead(void) { return psx_mdec_status(&mdec) >> 27 & 1; }
/* Nothing in work and nothing complete to begin with: time changes nothing */
bool MDEC_IsBlocked(void) { return !count && !mdec.working && !mdec.in_ready; }

void MDEC_DMAWrite(uint32_t word) { push(word); DMA_NoteActivity(); }

/* The decoder gives four 8x8 blocks one after the other; DMA channel 1 puts them side by side. *offset: where the word
 * goes, in words from where a plain transfer would put it. */
uint32_t MDEC_DMARead(uint32_t *offset)
{
    const unsigned depth = psx_mdec_status(&mdec) >> 25 & 3, row = depth == 2 ? 6 : 4, block = row * 8, i = read_words;
    *offset = 0;
    if (depth >= 2) {
        const unsigned b = i / block, y = i % block / row;
        *offset = (b >> 1) * block * 2 + y * row * 2 + (b & 1) * row + i % row - i;
        read_words = (i + 1) % (block * 4);
    }
    DMA_NoteActivity();
    return psx_mdec_read(&mdec);
}

uint32_t MDEC_Read(const int32_t ts, uint32_t address)
{
    (void)ts;
    if (address & 4) return psx_mdec_status(&mdec);
    touched();
    return psx_mdec_read(&mdec);
}

void MDEC_Write(const int32_t ts, uint32_t address, uint32_t value)
{
    (void)ts;
    touched();
    if (address & 4) {
        psx_mdec_control(&mdec, value);
        if (value >> 31) count = read_words = 0;
    } else
        push(value);
}
