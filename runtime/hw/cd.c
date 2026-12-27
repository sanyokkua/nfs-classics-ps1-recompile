/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The kit's CD drive (engine/ps1/hw/cd.c) in the place of Beetle's cdc.c: the calls hw.c, the sound chip and the DMA
 * make. Built instead of it with -DNFSC_OWN_CD=ON, until play has shown them equal. */
#include "engine/ps1/hw/cd.h"
#include "mednafen/psx/psx.h"
#include "mednafen/psx/irq.h"
#include "mednafen/psx/cdc.h"
#include "mednafen/psx/spu.h"

static PsxCd drive;
static int32_t last;            /* the time up to which it has run */
static int32_t sound_in;        /* cycles until the sound chip wants to run */

static void request(void *user, int level) { (void)user; IRQ_Assert(IRQ_CD, level != 0); }

static int read_sector(void *user, int32_t lba, uint8_t raw[PSX_CD_RAW])
{
    uint8_t whole[2352 + 96];
    if (!CDIF_ReadRawSector((CDIF *)user, whole, (uint32_t)lba, -1)) return 0;
    memcpy(raw, whole, PSX_CD_RAW);
    return 1;
}

/* The sound chip takes a sample of the disc's sound every 768 cycles, so both go forward together. */
static int32_t run_to(int32_t ts)
{
    while (last < ts) {
        int32_t step = ts - last;
        if (sound_in > 0 && step > sound_in) step = sound_in;
        psx_cd_run(&drive, step);
        last += step;
        sound_in = SPU_UpdateFromCDC(step);
    }
    int64_t next = psx_cd_next(&drive);
    if (next > sound_in) next = sound_in;
    return ts + (int32_t)(next < 1 ? 1 : next);
}

void PS_CDC_Init(PS_CDC *cdc) { (void)cdc; drive.irq = request; }
void PS_CDC_Destroy(PS_CDC *cdc) { (void)cdc; psx_cd_insert(&drive, NULL); }

void PS_CDC_Power(PS_CDC *cdc)
{
    (void)cdc;
    SPU_Power();
    psx_cd_reset(&drive);
    last = 0;
    sound_in = 768;
}

void PS_CDC_SetDisc(PS_CDC *cdc, bool tray_open, CDIF *cdif, const char *disc_id)
{
    (void)cdc; (void)tray_open;
    if (!cdif) { psx_cd_insert(&drive, NULL); return; }
    PsxCdDisc disc = { .region = disc_id && disc_id[3] ? disc_id[3] : 'A', .read = read_sector, .user = cdif };
    TOC toc;
    CDIF_ReadTOC(cdif, &toc);
    for (int t = toc.first_track; t <= toc.last_track && disc.tracks < 99; t++) {
        const bool audio = !(toc.tracks[t].control & 4);
        disc.track[disc.tracks++] = (PsxCdTrack){ .start = (int32_t)toc.tracks[t].lba, .pregap = t > 1 ? 150 : 0, .audio = audio };
    }
    disc.end = (int32_t)toc.tracks[100].lba;
    psx_cd_insert(&drive, &disc);
    psx_cd_reset(&drive);
}

void PS_CDC_ResetTS(PS_CDC *cdc) { (void)cdc; last = 0; }
int32_t PS_CDC_Update(PS_CDC *cdc, const int32_t ts) { (void)cdc; return run_to(ts); }

void PS_CDC_Write(PS_CDC *cdc, const int32_t ts, uint32_t a, uint8_t v)
{
    (void)cdc;
    run_to(ts);
    psx_cd_write(&drive, 0x1F801800u | (a & 3), v);
    PSX_SetEventNT(PSX_EVENT_CDC, run_to(ts));
}

uint8_t PS_CDC_Read(PS_CDC *cdc, const int32_t ts, uint32_t a)
{
    (void)cdc;
    run_to(ts);
    return psx_cd_read(&drive, 0x1F801800u | (a & 3));
}

uint32_t CDC_DMARead(void) { return psx_cd_dma_read(&drive); }

void CDC_GetCDAudioSample(int32_t samples[2])
{
    int16_t out[2];
    psx_cd_audio(&drive, out);
    samples[0] = out[0];
    samples[1] = out[1];
}
