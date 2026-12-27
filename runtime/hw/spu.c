/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The kit's sound chip (engine/ps1/hw/spu.c, built with PSX_SPU_FITTED) in the place of Beetle's spu.c: the calls hw.c, the
 * CD drive and the DMA make. Built instead of it with -DNFSC_OWN_SPU=ON, until play has shown them equal. */
#include "engine/ps1/hw/spu.h"
#include "mednafen/psx/psx.h"
#include "mednafen/psx/irq.h"
#include "mednafen/psx/cdc.h"
#include "mednafen/psx/spu.h"

enum { CYCLES = 768 };          /* CPU cycles a sample */

int16_t IntermediateBuffer[4096][2];
uint32_t IntermediateBufferPos;

static PsxSpu spu;
static int32_t left = CYCLES;   /* cycles until the next sample */

static void request(void *user, int level) { (void)user; IRQ_Assert(IRQ_SPU, level != 0); }

void SPU_Init(void) { spu.irq = request; SPU_Power(); }
void SPU_Kill(void) { }
void SPU_Power(void) { psx_spu_reset(&spu); left = CYCLES; IntermediateBufferPos = 0; }

/* 0.1.0 played at three quarters of the chip's level: kept, so that nobody has to turn the volume down. */
static int16_t loudness(int16_t v) { return (int16_t)((v * 3 + 2) >> 2); }

int32_t SPU_UpdateFromCDC(int32_t cycles)
{
    for (left -= cycles; left <= 0; left += CYCLES) {
        int32_t from_disc[2];
        int16_t out[2];
        CDC_GetCDAudioSample(from_disc);
        const int16_t cd[2] = { (int16_t)from_disc[0], (int16_t)from_disc[1] };
        psx_spu_sample(&spu, cd, out);
        if (IntermediateBufferPos < 4096) {
            for (int c = 0; c < 2; c++) IntermediateBuffer[IntermediateBufferPos][c] = loudness(out[c]);
            IntermediateBufferPos++;
        }
    }
    return left;
}

void SPU_Write(int32_t ts, uint32_t address, uint16_t value) { (void)ts; psx_spu_write(&spu, address, value); }
uint16_t SPU_Read(int32_t ts, uint32_t address) { (void)ts; return psx_spu_read(&spu, address); }
void SPU_WriteDMA(uint32_t word) { psx_spu_dma_write(&spu, word); }
uint32_t SPU_ReadDMA(void) { return psx_spu_dma_read(&spu); }
