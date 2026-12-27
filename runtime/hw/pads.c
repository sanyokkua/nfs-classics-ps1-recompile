/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The kit's controller port and memory cards (engine/ps1/hw/pads.c) in the place of Beetle's frontio.c: the calls hw.c and
 * the devices make. Built instead of frontio.c with -DNFSC_OWN_PADS=ON, until play has shown them equal. */
#include "engine/ps1/hw/pads.h"
#include "mednafen/psx/psx.h"
#include "mednafen/psx/irq.h"
#include "mednafen/psx/frontio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 1: 0.1.0's times of /ACK instead of the console's, so that a race stays the same to the cycle */
enum { TIMES_OF_0_1_0 = 1 };

struct FrontIO {
    PsxPads pads;
    int32_t last;               /* the time up to which they have run */
    const uint8_t *input[2];    /* hw.c's input record: buttons (1 = pressed), then axes as 32-bit magnitudes */
    uint8_t card[2][PSX_CARD_SIZE];
    InputDevice device[2];      /* only for GetNVData */
    bool has_card[2];
};

static FrontIO *port;           /* the one there is; GetNVData gets no FrontIO */

/* The interrupt controller latches the change from 0 to 1. */
static void request(void *user) { (void)user; IRQ_Assert(IRQ_SIO, false); IRQ_Assert(IRQ_SIO, true); }

static int32_t run_to(FrontIO *f, int32_t ts)
{
    if (ts > f->last) psx_pads_run(&f->pads, ts - f->last);
    f->last = ts;
    const int64_t next = psx_pads_next(&f->pads);
    return ts + (int32_t)(next < 1 ? 1 : next > 1 << 20 ? 1 << 20 : next);
}

static uint8_t *card_bytes(InputDevice *d) { return port->card[d - port->device]; }
static const InputDevice_VTable card_calls = { .GetNVData = card_bytes };

FrontIO *FrontIO_New(bool cards[8], bool multitap[2])
{
    (void)multitap;
    FrontIO *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    port = f;
    f->pads.irq = request;
    if (TIMES_OF_0_1_0) f->pads.pad_ack = 64, f->pads.card_ack = 256;
    for (int i = 0; i < 2; i++) {
        f->device[i].vt = &card_calls;
        f->has_card[i] = cards[i];
        psx_card_format(f->card[i]);
        if (cards[i]) psx_pads_card(&f->pads, i, f->card[i]);
    }
    return f;
}
void FrontIO_Free(FrontIO *f) { if (port == f) port = NULL; free(f); }

static void analog(FrontIO *f) { for (int i = 0; i < 2; i++) psx_pads_analog(&f->pads, i, 1); }
void FrontIO_Power(FrontIO *f) { f->last = 0; psx_pads_reset(&f->pads); analog(f); }
int32_t FrontIO_Update(FrontIO *f, int32_t ts) { return run_to(f, ts); }
void FrontIO_ResetTS(FrontIO *f) { f->last = 0; }

uint32_t FrontIO_Read(FrontIO *f, int32_t ts, uint32_t address)
{
    run_to(f, ts);
    const uint32_t value = psx_pads_read(&f->pads, address);
    PSX_SetEventNT(PSX_EVENT_FIO, run_to(f, ts));
    return value;
}

void FrontIO_Write(FrontIO *f, int32_t ts, uint32_t address, uint32_t value)
{
    run_to(f, ts);
    psx_pads_write(&f->pads, address, (uint16_t)value);
    if (!f->pads.request) IRQ_Assert(IRQ_SIO, false);
    PSX_SetEventNT(PSX_EVENT_FIO, run_to(f, ts));
}

/* ---- controllers ---- */
void FrontIO_SetInput(FrontIO *f, unsigned n, const char *type, void *record)
{
    if (n > 1) return;
    f->input[n] = record;
    psx_pads_connect(&f->pads, (int)n, !strcmp(type, "gamepad") ? PSX_PAD_DIGITAL : !strcmp(type, "dualshock") ? PSX_PAD_ANALOG
                     : !strcmp(type, "negcon") ? PSX_PAD_NEGCON : PSX_PAD_NONE);
    psx_pads_analog(&f->pads, (int)n, 1);
}

static int magnitude(const uint8_t *at, int full) { uint32_t m; memcpy(&m, at, 4); return (int)((m * (uint32_t)full + 16383) / 32767); }
static uint8_t axis(const uint8_t *at) { return (uint8_t)(128 + magnitude(at, 127) - magnitude(at + 4, 128)); }

void FrontIO_UpdateInput(FrontIO *f)
{
    for (int i = 0; i < 2; i++) {
        const uint8_t *in = f->input[i];
        uint8_t axes[4] = { 0x80, 0x80, 0x80, 0x80 };
        if (!in) continue;
        if (f->pads.pad[i].type == PSX_PAD_ANALOG) for (int a = 0; a < 4; a++) axes[a] = axis(in + 4 + 8 * a);
        if (f->pads.pad[i].type == PSX_PAD_NEGCON) {
            axes[0] = axis(in + 4);
            for (int a = 1; a < 4; a++) axes[a] = (uint8_t)magnitude(in + 8 + 4 * a, 255);
        }
        psx_pads_input(&f->pads, i, (uint16_t)~(in[0] | in[1] << 8), axes);
    }
}

/* ---- memory cards ---- */
InputDevice *FrontIO_GetMemcardDevice(FrontIO *f, unsigned n) { return n < 2 && f->has_card[n] ? &f->device[n] : NULL; }
uint64_t FrontIO_GetMemcardDirtyCount(FrontIO *f, unsigned n) { return n < 2 && f->pads.card[n].dirty ? f->pads.card[n].writes : 0; }

void FrontIO_LoadMemcardFromPath(FrontIO *f, unsigned n, const char *path, bool force)
{
    (void)force;
    if (n > 1 || !f->has_card[n] || !path) return;
    FILE *file = fopen(path, "rb");
    if (!file) return;
    uint8_t *image = malloc(PSX_CARD_SIZE);
    if (image && fread(image, 1, PSX_CARD_SIZE, file) == PSX_CARD_SIZE) {
        memcpy(f->card[n], image, PSX_CARD_SIZE);
        psx_pads_card(&f->pads, (int)n, f->card[n]);
    } else
        fprintf(stderr, "[psx_hw] %s is not a memory card\n", path);
    free(image);
    fclose(file);
}

/* A new file takes the place of the old one only when it is complete. */
void FrontIO_SaveMemcardToPath(FrontIO *f, unsigned n, const char *path, bool force)
{
    char temporary[4096];
    if (n > 1 || !f->has_card[n] || !path || (!force && !f->pads.card[n].dirty)) return;
    if (snprintf(temporary, sizeof temporary, "%s.new", path) >= (int)sizeof temporary) return;
    FILE *file = fopen(temporary, "wb");
    const bool written = file && fwrite(f->card[n], 1, PSX_CARD_SIZE, file) == PSX_CARD_SIZE;
    const bool closed = file && !fclose(file);
    if (written && closed && !rename(temporary, path)) f->pads.card[n].dirty = 0;
    else fprintf(stderr, "[psx_hw] %s could not be written\n", path);
}

/* ---- nothing here looks at the picture (no light guns) ---- */
bool FrontIO_LineNeedsPixels(const FrontIO *f, bool vsync) { (void)f; (void)vsync; return false; }
bool FrontIO_ReadsScanout(const FrontIO *f) { (void)f; return false; }
void FrontIO_GPULineHook(FrontIO *f, const int32_t ts, const int32_t line_ts, bool vsync, uint32_t *pixels, const unsigned width,
                         const unsigned pix_clock_offset, const unsigned pix_clock, const unsigned pix_clock_divider,
                         const unsigned pitch, const unsigned upscale)
{
    (void)f; (void)ts; (void)line_ts; (void)vsync; (void)pixels; (void)width; (void)pix_clock_offset; (void)pix_clock;
    (void)pix_clock_divider; (void)pitch; (void)upscale;
}
