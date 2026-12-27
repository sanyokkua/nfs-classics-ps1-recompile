/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The PlayStation without its CPU (runtime/psx_hw.h), made of the kit's parts in engine/ps1/hw: connects the devices, hands
 * finished fields to the host and keeps the memory card files. Built instead of hw.c and the vendored devices with
 * -DNFSC_OWN_HARDWARE=ON. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bios/psx_bios_hooks.h"
#include "disc.h"
#include "engine/ps1/cpu/gte.h"
#include "engine/ps1/hw/cd.h"
#include "engine/ps1/hw/dma.h"
#include "engine/ps1/hw/gpu.h"
#include "engine/ps1/hw/irq.h"
#include "engine/ps1/hw/machine.h"
#include "engine/ps1/hw/mdec.h"
#include "engine/ps1/hw/pads.h"
#include "engine/ps1/hw/sio1.h"
#include "engine/ps1/hw/spu.h"
#include "engine/ps1/hw/timers.h"
#include "policy.h"
#include "psx_rec.h"

enum {
    SAMPLE_CYCLES = 768,        /* CPU cycles a sound sample */
    SAMPLES = 4096,             /* room for a field's sound (about 740) and more */
    AVSZ4_CYCLES = 5,           /* the documentation says 6; 0.1.0 took 5, and its races stay as they were */
    PAD_ACK = 64, CARD_ACK = 256, /* /ACK times of 0.1.0, for the same reason */
    PICTURE_W = 1024, PICTURE_H = 512
};
static const int64_t CARD_QUIET = (int64_t)PSX_CPU_HZ * 2;   /* a card file is written after 2 s without new writes */
static const int64_t STALL_LIMIT = PSX_CPU_HZ / 6;           /* no transfer holds the CPU longer; then something is wrong */

/* events on the same cycle happen in this order */
enum { GPU, CD, SOUND, TIMERS, PADS, MDEC, SIO1, DMA, DEVICES };

static PsxMachine machine;
static PsxIrq irq;
static PsxDma dma;
static PsxGpu gpu;
static PsxCd cd;
static PsxSpu spu;
static PsxTimers timers;
static PsxPads pads;
static PsxMdec mdec;
static PsxSio1 sio1;
static PsxGte gte;

static Disc *disc;
static int64_t sample_in;       /* cycles until the next sound sample */
static int16_t sound[SAMPLES][2];
static int sounds;
static int field_over;          /* the picture is complete; the field is handed over once the devices have come to rest */
static uint32_t picture[PICTURE_H][PICTURE_W];

static struct {
    char *path;
    uint8_t data[PSX_CARD_SIZE];
    int unsaved;
    uint32_t writes;            /* of the port, as last seen */
    int64_t quiet_since;
} card[2];

/* ---- interrupts ---- */
static void gpu_irq(void *u, int level) { (void)u; psx_irq_set(&irq, PSX_IRQ_GPU, level); }
static void cd_irq(void *u, int level) { (void)u; psx_irq_set(&irq, PSX_IRQ_CD, level); }
static void spu_irq(void *u, int level) { (void)u; psx_irq_set(&irq, PSX_IRQ_SPU, level); }
static void dma_irq(void *u, int level) { (void)u; psx_irq_set(&irq, PSX_IRQ_DMA, level); }
static void timer_irq(void *u, int n, int level) { (void)u; psx_irq_set(&irq, PSX_IRQ_TIMER0 + n, level); }
static void pads_irq(void *u) { (void)u; psx_irq_pulse(&irq, PSX_IRQ_PADS); }
static void sio1_irq(void *u) { (void)u; psx_irq_pulse(&irq, PSX_IRQ_SIO1); }
int hw_irq_line(void) { return psx_irq_line(&irq); }

/* ---- the beam: timers 0 and 1 count its dots and lines ---- */
static void beam_vblank(void *u, int level)
{
    (void)u;
    psx_machine_sync(&machine, TIMERS);
    psx_timers_vblank(&timers, level);
    psx_irq_set(&irq, PSX_IRQ_VBLANK, level);
}
static void beam_hblank(void *u, int level) { (void)u; psx_machine_sync(&machine, TIMERS); psx_timers_hblank(&timers, level); }
static void beam_dots(void *u, int count) { (void)u; psx_machine_sync(&machine, TIMERS); psx_timers_dots(&timers, count); }
static void beam_field(void *u) { (void)u; field_over = 1; }

/* ---- the devices in time ---- */
static void run_gpu(void *u, int64_t n) { (void)u; psx_gpu_run(&gpu, n); }
static void run_cd(void *u, int64_t n) { (void)u; psx_cd_run(&cd, n); }
static void run_timers(void *u, int64_t n) { (void)u; psx_timers_run(&timers, n); }
static void run_pads(void *u, int64_t n) { (void)u; psx_pads_run(&pads, n); }
static void run_mdec(void *u, int64_t n) { (void)u; psx_mdec_run(&mdec, n); }
static void run_sio1(void *u, int64_t n) { (void)u; psx_sio1_run(&sio1, n); }
static void run_dma(void *u, int64_t n) { (void)u; psx_dma_run(&dma, n); }
static int64_t next_gpu(void *u) { (void)u; return psx_gpu_next(&gpu); }
static int64_t next_cd(void *u) { (void)u; return psx_cd_next(&cd); }
static int64_t next_sound(void *u) { (void)u; return sample_in; }
static int64_t next_timers(void *u) { (void)u; return psx_timers_next(&timers); }
static int64_t next_pads(void *u) { (void)u; return psx_pads_next(&pads); }
static int64_t next_dma(void *u) { (void)u; return psx_dma_next(&dma); }

/* 0.1.0 played at three quarters of the chip's level: kept, so that nobody has to turn the volume down. */
static int16_t loudness(int16_t v) { return (int16_t)((v * 3 + 2) >> 2); }

static void run_sound(void *u, int64_t cycles)
{
    (void)u;
    for (sample_in -= cycles; sample_in <= 0; sample_in += SAMPLE_CYCLES) {
        int16_t from_disc[2], out[2];
        psx_cd_audio(&cd, from_disc);
        psx_spu_sample(&spu, from_disc, out);
        if (sounds == SAMPLES) continue;
        sound[sounds][0] = loudness(out[0]);
        sound[sounds++][1] = loudness(out[1]);
    }
}

#define ON(device) (1u << (device))
static const PsxDevice devices[DEVICES] = {
    [GPU] = { .run = run_gpu, .next = next_gpu },
    [CD] = { .run = run_cd, .next = next_cd },
    [SOUND] = { .run = run_sound, .next = next_sound, .needs = ON(CD) },
    [TIMERS] = { .run = run_timers, .next = next_timers, .needs = ON(GPU) },
    [PADS] = { .run = run_pads, .next = next_pads },
    [MDEC] = { .run = run_mdec },
    [SIO1] = { .run = run_sio1 },
    [DMA] = { .run = run_dma, .next = next_dma, .needs = ON(GPU) | ON(CD) | ON(SOUND) | ON(MDEC) },
};

/* ---- the devices' registers ---- */
static uint32_t io_irq(void *u, uint32_t a, int size) { (void)u; (void)size; return psx_irq_read(&irq, a); }
static void io_irq_write(void *u, uint32_t a, uint32_t v, int size) { (void)u; (void)size; psx_irq_write(&irq, a, v); }

static uint32_t io_dma(void *u, uint32_t a, int size) { (void)u; return psx_dma_read(&dma, a, size); }
static void io_dma_write(void *u, uint32_t a, uint32_t v, int size) { (void)u; psx_dma_write(&dma, a, v, size); }

static uint32_t io_timers(void *u, uint32_t a, int size) { (void)u; (void)size; return psx_timers_read(&timers, a); }
static void io_timers_write(void *u, uint32_t a, uint32_t v, int size)
{
    (void)u; (void)size;
    psx_timers_write(&timers, a, (uint16_t)v);
    psx_gpu_want_dots(&gpu, psx_timers_peek(&timers, 0x1F801104) >> 8 & 1);
}

static uint32_t io_gpu(void *u, uint32_t a, int size) { (void)u; (void)size; return psx_gpu_read(&gpu, a); }
static void to_gpu(int port, uint32_t value, uint32_t from)
{
    if (hw_shadow.write) hw_shadow.write(port, value, from);
    psx_gpu_write(&gpu, port ? 0x1F801814 : 0x1F801810, value);
}
static void io_gpu_write(void *u, uint32_t a, uint32_t v, int size)
{
    (void)u; (void)size;
    const int port = a >> 2 & 1;
    /* "start of display area": the game shows a new picture */
    if (port && v >> 24 == 0x05) __atomic_fetch_add(&hw_display_flips, 1, __ATOMIC_RELAXED);
    to_gpu(port, v, ~0u);
}

static uint32_t io_mdec(void *u, uint32_t a, int size) { (void)u; (void)size; return a & 4 ? psx_mdec_status(&mdec) : psx_mdec_read(&mdec); }
static void io_mdec_write(void *u, uint32_t a, uint32_t v, int size)
{
    (void)u; (void)size;
    if (a & 4) { psx_mdec_control(&mdec, v); return; }
    hw_movie_command();
    psx_mdec_command(&mdec, v);
}

static uint32_t io_spu(void *u, uint32_t a, int size) { (void)u; (void)size; return psx_spu_read(&spu, a); }
static void io_spu_write(void *u, uint32_t a, uint32_t v, int size) { (void)u; (void)size; psx_spu_write(&spu, a, (uint16_t)v); }
static uint32_t io_cd(void *u, uint32_t a, int size) { (void)u; (void)size; return psx_cd_read(&cd, 0x1F801800 | (a & 3)); }
static void io_cd_write(void *u, uint32_t a, uint32_t v, int size) { (void)u; (void)size; psx_cd_write(&cd, 0x1F801800 | (a & 3), (uint8_t)v); }
static uint32_t io_pads(void *u, uint32_t a, int size) { (void)u; (void)size; return psx_pads_read(&pads, a); }
static void io_pads_write(void *u, uint32_t a, uint32_t v, int size)
{
    (void)u; (void)size;
    psx_pads_write(&pads, a, (uint16_t)v);
}
static uint32_t io_sio1(void *u, uint32_t a, int size) { (void)u; (void)size; return psx_sio1_read(&sio1, a); }
static void io_sio1_write(void *u, uint32_t a, uint32_t v, int size) { (void)u; (void)size; psx_sio1_write(&sio1, a, v); }

/* the ones the games use most come first */
static const PsxRange ranges[] = {
    { .first = 0x1F801C00, .last = 0x1F801E7F, .kind = PSX_IO_BUS16, .device = SOUND, .read = io_spu, .write = io_spu_write },
    { .first = 0x1F801070, .last = 0x1F801077, .kind = PSX_IO_WORD, .device = PSX_NO_DEVICE, .read = io_irq, .write = io_irq_write },
    { .first = 0x1F801080, .last = 0x1F8010FF, .kind = PSX_IO_RAW, .device = DMA, .read = io_dma, .write = io_dma_write },
    { .first = 0x1F801810, .last = 0x1F801817, .kind = PSX_IO_WORD, .device = GPU, .read = io_gpu, .write = io_gpu_write },
    { .first = 0x1F801100, .last = 0x1F80112F, .kind = PSX_IO_WORD, .device = TIMERS, .read = io_timers, .write = io_timers_write },
    { .first = 0x1F801040, .last = 0x1F80104F, .kind = PSX_IO_HALF, .device = PADS, .read = io_pads, .write = io_pads_write },
    { .first = 0x1F801800, .last = 0x1F80180F, .kind = PSX_IO_BUS8, .device = CD, .read = io_cd, .write = io_cd_write },
    { .first = 0x1F801820, .last = 0x1F801827, .kind = PSX_IO_WORD, .device = MDEC, .read = io_mdec, .write = io_mdec_write },
    { .first = 0x1F801050, .last = 0x1F80105F, .kind = PSX_IO_HALF, .device = SIO1, .read = io_sio1, .write = io_sio1_write },
};

/* ---- what DMA moves ---- */
static int gpu_ready(void *u, int in) { (void)u; return psx_gpu_dma_ready(&gpu, in); }
static uint32_t gpu_give(void *u) { (void)u; return psx_gpu_dma_read(&gpu); }
static void gpu_take(void *u, uint32_t word) { (void)u; to_gpu(0, word, psx_dma_word_from(&dma)); }

enum { MDEC_ASKS_IN = 1 << 28, MDEC_ASKS_OUT = 1 << 27 };   /* its two request lines, in its status */
static int mdec_in_ready(void *u, int in) { (void)u; return in && psx_mdec_status(&mdec) & MDEC_ASKS_IN ? psx_mdec_can_take(&mdec) : 0; }
static int mdec_out_ready(void *u, int in) { (void)u; return !in && psx_mdec_status(&mdec) & MDEC_ASKS_OUT ? psx_mdec_has(&mdec) : 0; }
static void mdec_take(void *u, uint32_t word) { (void)u; psx_mdec_command(&mdec, word); }
static uint32_t mdec_give(void *u) { (void)u; return psx_mdec_read(&mdec); }
static int mdec_row(void *u)
{
    (void)u;
    const uint32_t depth = psx_mdec_status(&mdec) >> 25 & 3;
    return depth == 3 ? 4 : depth == 2 ? 6 : 0;
}

static int spu_ready(void *u, int in) { (void)u; (void)in; return 16; }   /* the DMA itself keeps the chip's rhythm */
static void spu_take(void *u, uint32_t word) { (void)u; psx_spu_dma_write(&spu, word); }
static uint32_t spu_give(void *u) { (void)u; return psx_spu_dma_read(&spu); }
static uint32_t cd_give(void *u) { (void)u; return psx_cd_dma_read(&cd); }

static void list_start(void *u, uint32_t madr) { (void)u; hw_list_start(madr); }
static void bus_times(void *u)
{
    (void)u;
    psx_machine_sync(&machine, DMA);
    psx_dma_timing(&dma, machine.memory[5], machine.memory[6], machine.memory[8]);
}

/* ---- memory cards ---- */
static void card_changed(int n) { card[n].unsaved = 1; card[n].quiet_since = machine.now; }
static void card_bios(int n, uint32_t offset, uint32_t size) { (void)offset; (void)size; if (n >= 0 && n < 2) card_changed(n); }

/* A new file takes the place of the old one only when it is complete. */
static void card_write(int n)
{
    char temporary[4096];
    if (snprintf(temporary, sizeof temporary, "%s.new", card[n].path) >= (int)sizeof temporary) return;
    FILE *file = fopen(temporary, "wb");
    const int written = file && fwrite(card[n].data, 1, PSX_CARD_SIZE, file) == PSX_CARD_SIZE;
    const int closed = file && !fclose(file);
    if (written && closed && !rename(temporary, card[n].path)) card[n].unsaved = 0;
    else fprintf(stderr, "[psx_hw] %s could not be written\n", card[n].path);
    card[n].quiet_since = machine.now;      /* after a failure: again in a while */
}

static void cards_save(int now)
{
    for (int n = 0; n < 2; n++) {
        if (!card[n].path) continue;
        if (pads.card[n].writes != card[n].writes) { card[n].writes = pads.card[n].writes; card_changed(n); }
        if (card[n].unsaved && (now || machine.now - card[n].quiet_since >= CARD_QUIET)) card_write(n);
    }
}

/* A missing file becomes an empty formatted card, written at once. A file that is no card is left alone. */
static void card_insert(int n, const char *path)
{
    free(card[n].path);
    card[n].path = path ? strdup(path) : NULL;
    card[n].unsaved = 0;
    card[n].writes = 0;
    if (!path) return;
    psx_card_format(card[n].data);
    FILE *file = fopen(path, "rb");
    if (!file)
        card_write(n);
    else {
        uint8_t *image = malloc(PSX_CARD_SIZE);
        if (image && fread(image, 1, PSX_CARD_SIZE, file) == PSX_CARD_SIZE)
            memcpy(card[n].data, image, PSX_CARD_SIZE);
        else {
            fprintf(stderr, "[psx_hw] %s is not a memory card; nothing will be saved\n", path);
            free(card[n].path);
            card[n].path = NULL;
        }
        free(image);
        fclose(file);
    }
    psx_pads_card(&pads, n, card[n].data);
    bios_card_attach(n, card[n].data, card_bios);
}
void hw_flush_cards(void) { cards_save(1); }

/* ---- a field ends ---- */
static void read_pads(void)
{
    enum { DIGITAL, DUALSHOCK, NEGCON };
    static const int kinds[] = { PSX_PAD_DIGITAL, PSX_PAD_ANALOG, PSX_PAD_NEGCON };
    static int plugged = -1;
    uint16_t held = host_pad_buttons(0) | hw_held_buttons();
    uint8_t axes[4] = { 0x80, 0x80, 0x80, 0x80 };
    int kind = host_pad_analog(0, axes);
    if (kind < DIGITAL || kind > NEGCON) kind = DIGITAL;
    psx_machine_sync(&machine, PADS);
    if (kind != plugged) {
        psx_pads_connect(&pads, 0, kinds[kind]);
        psx_pads_analog(&pads, 0, 1);
        plugged = kind;
    }
    /* the triggers and L1 of the player's gamepad are the NeGcon's I, II and L: as buttons a real one never sends them */
    if (kind == NEGCON) held &= (uint16_t)~0x0700;
    psx_pads_input(&pads, 0, (uint16_t)~held, axes);
}

/* 5 bits a colour to 8, the lowest ones 0, as 0.1.0 */
static uint32_t wide_colour(unsigned c) { return (c & 31) << 19 | (c >> 5 & 31) << 11 | (c >> 10 & 31) << 3; }

/* The picture as the console's own chip has drawn it. */
static void show(void)
{
    PsxGpuPicture p;
    psx_gpu_scanout(&gpu, &p);
    if (p.width <= 0 || p.height <= 0) return;
    if (p.width > PICTURE_W) p.width = PICTURE_W;
    if (p.height > PICTURE_H) p.height = PICTURE_H;
    for (int y = 0; y < p.height; y++) {
        const uint16_t *line = gpu.vram[(p.y + y) & 511];
        for (int x = 0; x < p.width; x++) {
            if (p.blanked) { picture[y][x] = 0; continue; }
            if (!p.deep) { picture[y][x] = wide_colour(line[(p.x + x) & 1023]); continue; }
            uint32_t rgb = 0;           /* red, green, blue: a byte each */
            for (int c = 0; c < 3; c++) {
                const int at = x * 3 + c;
                rgb = rgb << 8 | (line[(p.x + at / 2) & 1023] >> (at & 1) * 8 & 255);
            }
            picture[y][x] = rgb;
        }
    }
    hw_handover(0);
    host_video_frame(&picture[0][0], p.width, p.height, PICTURE_W);
}

static void end_field(void)
{
    field_over = 0;
    if (hw_shadow.field_end) hw_shadow.field_end();
    hw_fields++;
    hw_field_end_cycles = machine.now;
    show();
    if (sounds) host_audio_samples(&sound[0][0], sounds);
    sounds = 0;
    cards_save(0);
    read_pads();
}

/* ---- the CPU's side ---- */
static void go_to(int64_t cycle)
{
    while (machine.next <= cycle) {
        psx_machine_run_to(&machine, machine.next);
        if (field_over) end_field();
    }
    psx_machine_run_to(&machine, cycle);
}

/* The CPU stands still while a transfer has the bus. */
static void stall(void)
{
    const int64_t start = machine.now;
    int64_t busy;
    while ((busy = psx_dma_busy(&dma)) > 0) {
        if (machine.now - start > STALL_LIMIT) { fprintf(stderr, "[psx_hw] a transfer does not end\n"); break; }
        go_to(machine.now + busy);
        psx_machine_sync(&machine, DMA);
    }
    if (machine.now > R.cycles) R.cycles = machine.now;
}

int64_t hw_update(int64_t cycles)
{
    go_to(cycles);
    stall();
    return machine.next;
}

uint32_t hw_read(uint32_t phys, int size, int64_t cycles)
{
    go_to(cycles);
    return psx_machine_read(&machine, cycles, phys, size);
}

void hw_write(uint32_t phys, uint32_t v, int size, int64_t cycles)
{
    go_to(cycles);
    psx_machine_write(&machine, cycles, phys, v, size);
    stall();
}

/* ---- GTE ---- */
uint32_t hw_gte_read_data(int reg) { return psx_gte_read_data(&gte, reg); }
uint32_t hw_gte_read_ctrl(int reg) { return psx_gte_read_ctrl(&gte, reg); }
void hw_gte_write_data(int reg, uint32_t v) { psx_gte_write_data(&gte, reg, v); }
void hw_gte_write_ctrl(int reg, uint32_t v) { psx_gte_write_ctrl(&gte, reg, v); }
int hw_gte_command(uint32_t op, int64_t cycles)
{
    (void)cycles;
    const int taken = psx_gte_command(&gte, op);
    return (op & 0x3F) == 0x2E ? AVSZ4_CYCLES : taken;
}

/* ---- settings ---- */
void hw_set_gpu_shadow(const HwGpuShadow *shadow)
{
    static const HwGpuShadow none;
    hw_shadow = shadow ? *shadow : none;
    gte.precise = hw_shadow.precise_vertex ? hw_precise_projected : NULL;
}
void hw_set_upscale(int factor) { if (hw_shadow.set_upscale) hw_shadow.set_upscale(factor); }
void hw_set_dither(int on) { if (hw_shadow.set_dither) hw_shadow.set_dither(on); }
void hw_set_whole_pictures(int on) { (void)on; }   /* a picture is always taken whole, at the end of its field */
void hw_set_gpu_speed(int shift) { psx_gpu_speed(&gpu, shift >= 0 && shift <= 3 ? shift : 0); }
void hw_set_cd_speed(int factor) { psx_cd_speed(&cd, factor); }
const uint16_t *hw_gpu_vram(void) { return &gpu.vram[0][0]; }

static int gte_wide, wide_frames;
void hw_set_widescreen(int mode)
{
    gte_wide = mode == HW_WIDE_16_9 || mode == HW_WIDE_16_10 ? mode : HW_WIDE_OFF;
    gte.wide = gte_wide ? (int)hw_wide_x(65536, gte_wide) : 0;
}
void hw_set_wide_frames(int mode) { wide_frames = mode == HW_WIDE_16_9 || mode == HW_WIDE_16_10 ? mode : HW_WIDE_OFF; }
int hw_widescreen(void) { return gte_wide ? gte_wide : wide_frames; }

/* ---- power ---- */
static int read_sector(void *user, int32_t lba, uint8_t raw[PSX_CD_RAW]) { return disc_read(user, lba, raw); }

/* Where the disc was sold: sector 4 has the licence line of its region. */
static char region_of(Disc *d)
{
    uint8_t raw[DISC_SECTOR + 1];
    static const struct { const char *word; char region; } known[] = { { "Amer", 'A' }, { "Euro", 'E' }, { "Inc.", 'I' } };
    if (!disc_read(d, 4, raw)) return 'A';
    raw[DISC_SECTOR] = 0;
    for (int i = 0; i < 3; i++)
        for (int at = 24; at < 24 + 128; at++)
            if (!memcmp(raw + at, known[i].word, 4)) return known[i].region;
    return 'A';
}

static int insert_disc(const char *path)
{
    if (!path) return 1;
    if (!(disc = disc_open(path))) { fprintf(stderr, "[psx_hw] cannot use disc %s\n", path); return 0; }
    PsxCdDisc in = { .region = region_of(disc), .read = read_sector, .user = disc, .end = disc->end };
    for (int i = 0; i < disc->count && i < 99; i++) {
        const DiscTrack *t = &disc->t[i];
        in.track[in.tracks++] = (PsxCdTrack){ .start = t->lba, .pregap = t->gap_file + t->gap_none, .audio = t->audio != 0 };
    }
    psx_cd_insert(&cd, &in);
    return 1;
}

int hw_init(const HwConfig *cfg)
{
    gpu.irq = gpu_irq; gpu.vblank = beam_vblank; gpu.hblank = beam_hblank; gpu.dots = beam_dots; gpu.field = beam_field;
    cd.irq = cd_irq; spu.irq = spu_irq; timers.irq = timer_irq; pads.irq = pads_irq; sio1.irq = sio1_irq;
    pads.pad_ack = PAD_ACK; pads.card_ack = CARD_ACK;
    dma.ram = psx_ram; dma.irq = dma_irq; dma.list_start = list_start; dma.block_row = mdec_row;
    dma.port[PSX_DMA_MDEC_IN] = (PsxDmaPort){ .write = mdec_take, .ready = mdec_in_ready };
    dma.port[PSX_DMA_MDEC_OUT] = (PsxDmaPort){ .read = mdec_give, .ready = mdec_out_ready };
    dma.port[PSX_DMA_GPU] = (PsxDmaPort){ .read = gpu_give, .write = gpu_take, .ready = gpu_ready };
    dma.port[PSX_DMA_CD] = (PsxDmaPort){ .read = cd_give };
    dma.port[PSX_DMA_SPU] = (PsxDmaPort){ .read = spu_give, .write = spu_take, .ready = spu_ready };
    if (!insert_disc(cfg->disc_path)) return -1;

    psx_gpu_reset(&gpu);
    psx_cd_reset(&cd);
    psx_spu_reset(&spu);
    psx_timers_reset(&timers);
    psx_mdec_reset(&mdec);
    psx_sio1_reset(&sio1);
    psx_dma_reset(&dma);
    memset(gte.data, 0, sizeof gte.data);
    memset(gte.ctrl, 0, sizeof gte.ctrl);
    memset(&irq, 0, sizeof irq);
    for (int i = 0; i < 2; i++) card_insert(i, cfg->memcard_path[i]);
    psx_pads_reset(&pads);
    sample_in = SAMPLE_CYCLES;
    sounds = field_over = 0;
    machine.device = devices; machine.devices = DEVICES;
    machine.range = ranges; machine.ranges = sizeof ranges / sizeof *ranges;
    machine.memory_changed = bus_times;
    psx_machine_reset(&machine);
    bus_times(NULL);
    read_pads();
    return 0;
}

void hw_shutdown(void)
{
    hw_flush_cards();
    for (int i = 0; i < 2; i++) { free(card[i].path); card[i].path = NULL; }
    psx_cd_insert(&cd, NULL);
    disc_close(disc);
    disc = NULL;
}
