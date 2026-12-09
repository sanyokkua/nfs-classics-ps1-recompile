/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Smoke test of the hardware library (runtime/psx_hw.h) driven through its I/O registers, without a CPU:
 * GPU drawing and scanout, CD-ROM sector reads from the real disc, the interrupt line, audio output, memory card
 * creation and upscaling. Needs the disc: NFSC_TEST_DISC=<path to .cue>; exits 77 (skipped) without it. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "psx_hw.h"
#include "psx_rec.h"

PsxCpu R;
uint8_t psx_ram[0x200000];
uint8_t psx_scratch[0x400];

static int frames, frame_w, frame_h;
static uint32_t center_px, top_px;
static long audio_frames;

void host_video_frame(const uint32_t *px, int w, int h, int pitch)
{
    frames++;
    frame_w = w;
    frame_h = h;
    center_px = px[(h / 2) * pitch + w / 2];
    top_px = px[(h / 24) * pitch + w / 2];
}
void host_audio_samples(const int16_t *stereo, int n) { (void)stereo; audio_frames += n; }
uint16_t host_pad_buttons(int port) { (void)port; return 0; }
int host_pad_analog(int port, uint8_t a[4]) { (void)port; (void)a; return 0; }
/* The HLE BIOS is not linked here: memory cards attach to nothing. */
#include "bios/psx_bios_hooks.h"
void bios_card_attach(int port, uint8_t *image, bios_card_flush_fn flush) { (void)port; (void)image; (void)flush; }

static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL: "); } else printf("ok:   "); \
                              printf(__VA_ARGS__); printf("\n"); } while (0)

#define GP0 0x1F801810u
#define GP1 0x1F801814u
#define I_STAT 0x1F801070u
#define I_MASK 0x1F801074u
#define CD0 0x1F801800u

static void wr(uint32_t a, uint32_t v, int size) { hw_write(a, v, size, R.cycles); }
static uint32_t rd(uint32_t a, int size) { return hw_read(a, size, R.cycles); }

/* Runs the hardware event by event until cond() holds or `cycles` pass; returns whether cond() held. */
static int run_until(int (*cond)(void), int64_t cycles)
{
    const int64_t end = R.cycles + cycles;
    while (R.cycles < end) {
        int64_t next = hw_update(R.cycles);
        if (cond && cond()) return 1;
        R.cycles = next > R.cycles ? (next < end ? next : end) : R.cycles + 1;
    }
    hw_update(R.cycles);
    return cond ? cond() : 1;
}

static int frames_target;
static int enough_frames(void) { return frames >= frames_target; }
static void run_frames(int n) { frames_target = frames + n; run_until(enough_frames, (int64_t)PSX_CPU_HZ); }

static int is_red(uint32_t p) { return ((p >> 16) & 0xFF) > 200 && ((p >> 8) & 0xFF) < 40 && (p & 0xFF) < 40; }
static int is_green(uint32_t p) { return ((p >> 8) & 0xFF) > 200 && ((p >> 16) & 0xFF) < 40 && (p & 0xFF) < 40; }

/* ---- CD-ROM ---- */
static int cd_irq_pending(void) { return (rd(I_STAT, 4) & 4) != 0; }

/* Waits for the CD interrupt; returns its type (INT1..INT5) and acknowledges it. */
static int cd_wait(void)
{
    int type;
    if (!run_until(cd_irq_pending, (int64_t)PSX_CPU_HZ)) return -1;
    wr(CD0, 1, 1);
    type = (int)(rd(CD0 + 3, 1) & 7);
    wr(CD0 + 3, 0x1F, 1);           /* acknowledge in the CD controller */
    wr(I_STAT, ~4u, 4);             /* and in I_STAT */
    wr(CD0, 0, 1);
    return type;
}

static int cd_command(uint8_t cmd, const uint8_t *params, int n)
{
    wr(CD0, 0, 1);
    for (int i = 0; i < n; i++) wr(CD0 + 2, params[i], 1);
    wr(CD0 + 1, cmd, 1);
    return cd_wait();
}

static int vblank_pending(void) { return (rd(I_STAT, 4) & 1) != 0; }

int main(void)
{
    const char *disc = getenv("NFSC_TEST_DISC");
    char card[1024];
    struct stat st;
    HwConfig cfg;

    if (!disc || !*disc) { printf("NFSC_TEST_DISC not set: skipped\n"); return 77; }
    snprintf(card, sizeof card, "%s/hw_smoke_card_%d.mcr", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    unlink(card);
    memset(&cfg, 0, sizeof cfg);
    cfg.disc_path = disc;
    cfg.memcard_path[0] = card;
    cfg.upscale = 1;
    cfg.dither = 1;
    if (hw_init(&cfg) != 0) { printf("FAIL: hw_init\n"); return 1; }
    CHECK(stat(card, &st) == 0 && st.st_size == 128 * 1024, "blank memory card created (%lld bytes)",
          (long long)(stat(card, &st) == 0 ? st.st_size : -1));

    /* ---- GPU: reset, 320x240 NTSC display, red fill, green flat triangle ---- */
    wr(GP1, 0x00000000, 4);                         /* reset */
    wr(GP1, 0x03000000, 4);                         /* display on */
    wr(GP1, 0x05000000, 4);                         /* display start 0,0 */
    wr(GP1, 0x06000000 | (0xC60 << 12) | 0x260, 4); /* horizontal range */
    wr(GP1, 0x07000000 | (0x100 << 10) | 0x010, 4); /* vertical range: 240 lines */
    wr(GP1, 0x08000001, 4);                         /* 320 wide, 240 lines, NTSC, 15-bit */
    wr(GP0, 0xE1000400, 4);                         /* draw mode: drawing to the display area allowed */
    wr(GP0, 0xE3000000, 4);                         /* draw area 0,0 .. */
    wr(GP0, 0xE4000000 | (239 << 10) | 319, 4);     /* .. 319,239 */
    wr(GP0, 0xE5000000, 4);                         /* offset 0,0 */
    wr(GP0, 0x020000FF, 4); wr(GP0, 0, 4); wr(GP0, (240 << 16) | 320, 4);           /* fill red */
    wr(GP0, 0x2000FF00, 4);                                                           /* flat green triangle */
    wr(GP0, (40 << 16) | 100, 4); wr(GP0, (40 << 16) | 220, 4); wr(GP0, (220 << 16) | 160, 4);
    run_frames(2);
    CHECK(frames >= 2, "%d frames delivered after GPU setup", frames);
    CHECK(frame_w > 0 && frame_h == 240, "frame size %dx%d", frame_w, frame_h);
    CHECK(is_green(center_px), "centre pixel is the triangle's green (%06X)", center_px & 0xFFFFFF);
    CHECK(is_red(top_px), "pixel above the triangle is the fill's red (%06X)", top_px & 0xFFFFFF);

    /* ---- interrupt line follows I_STAT & I_MASK (vblank, bit 0) ---- */
    wr(I_MASK, 0, 4);
    wr(I_STAT, 0, 4);
    CHECK(!hw_irq_line(), "irq line low with I_STAT and I_MASK clear");
    wr(I_MASK, 1, 4);
    CHECK(run_until(vblank_pending, PSX_CPU_HZ / 30), "vblank sets I_STAT bit 0");
    CHECK(hw_irq_line(), "irq line high with vblank pending and unmasked");
    wr(I_MASK, 0, 4);
    CHECK(!hw_irq_line(), "irq line low when vblank is masked");
    wr(I_MASK, 1, 4);
    wr(I_STAT, ~1u, 4);
    CHECK(!hw_irq_line(), "irq line low after acknowledging vblank");

    /* ---- CD-ROM: GetStat, Setloc 16 (00:02:16), ReadN, PVD "CD001" through the data FIFO ---- */
    wr(I_MASK, 4, 4);
    wr(I_STAT, 0, 4);
    wr(CD0, 1, 1); wr(CD0 + 2, 0x1F, 1); wr(CD0 + 3, 0x1F, 1);   /* enable and clear CD interrupts */
    run_until(NULL, PSX_CPU_HZ * 3 / 2);                           /* past the drive's spin-up delay */
    wr(I_STAT, ~4u, 4);
    {
        static const uint8_t loc[3] = { 0x00, 0x02, 0x16 }, mode = 0x00;   /* 2048-byte user data */
        uint8_t data[12];
        int t;
        CHECK((t = cd_command(0x01, NULL, 0)) == 3, "GetStat answers INT3 (%d), stat %02X", t, rd(CD0 + 1, 1));
        CHECK((t = cd_command(0x0E, &mode, 1)) == 3, "Setmode answers INT3 (%d)", t);
        CHECK((t = cd_command(0x02, loc, 3)) == 3, "Setloc answers INT3 (%d)", t);
        CHECK((t = cd_command(0x06, NULL, 0)) == 3, "ReadN answers INT3 (%d)", t);
        CHECK((t = cd_wait()) == 1, "sector ready: INT1 (%d)", t);
        wr(CD0, 0, 1);
        wr(CD0 + 3, 0x80, 1);                                    /* want data */
        for (int i = 0; i < (int)sizeof data; i++) data[i] = (uint8_t)rd(CD0 + 2, 1);
        CHECK(data[0] == 1 && !memcmp(data + 1, "CD001", 5), "data FIFO: %02X \"%.5s\" (primary volume descriptor)",
              data[0], (const char *)data + 1);
        CHECK(hw_irq_line() == ((rd(I_STAT, 4) & rd(I_MASK, 4) & 0x7FF) != 0), "irq line matches I_STAT & I_MASK");
        cd_command(0x09, NULL, 0);                               /* Pause */
    }

    /* ---- DMA to RAM: an ordering-table clear (channel 6) halts the CPU until RAM holds the list ---- */
    {
        const uint32_t base = 0x100000, n = 256;
        const int64_t before = R.cycles;
        uint32_t first, last;
        wr(0x1F8010F0, 0x08000000, 4);                          /* DPCR: channel 6 enabled */
        wr(0x1F8010E0, base + 4 * (n - 1), 4);                  /* MADR: last entry */
        wr(0x1F8010E4, n, 4);                                   /* BCR: entries */
        wr(0x1F8010E8, 0x11000002, 4);                          /* CHCR: start, backwards */
        memcpy(&first, psx_ram + base + 4 * (n - 1), 4);
        memcpy(&last, psx_ram + base, 4);
        CHECK(first == base + 4 * (n - 2) && last == 0x00FFFFFF, "OTC list in RAM when the write returns (%06X .. %08X)",
              first, last);
        CHECK(!(rd(0x1F8010E8, 4) & 0x01000000), "OTC channel finished");
        CHECK(R.cycles > before, "the CPU's clock moved over the DMA halt (+%lld cycles)", (long long)(R.cycles - before));
    }

    /* ---- GTE: NCLIP of (0,0) (10,0) (0,10) is 100 ---- */
    {
        int cost;
        hw_gte_write_data(12, 0);
        hw_gte_write_data(13, 10);
        hw_gte_write_data(14, 10 << 16);
        cost = hw_gte_command(0x4A000006, R.cycles);
        CHECK((int32_t)hw_gte_read_data(24) == 100 && cost > 0, "GTE NCLIP: MAC0 %d, %d cycles",
              (int)(int32_t)hw_gte_read_data(24), cost);
    }

    /* ---- a long jump of the CPU clock: the frames in between all run ---- */
    {
        int f0 = frames;
        R.cycles += 5LL * PSX_CPU_HZ;
        hw_update(R.cycles);
        CHECK(frames - f0 >= 298 && frames - f0 <= 301, "5 s jump delivers %d frames", frames - f0);
    }

    CHECK(audio_frames > 0, "audio: %ld frames at 44100 Hz over %d video frames", audio_frames, frames);

    /* ---- upscaling: x2 takes effect at the next frame ---- */
    {
        int w1 = frame_w;
        hw_set_upscale(2);
        run_frames(2);
        CHECK(frame_w == 2 * w1 && frame_h == 480, "x2 upscale: frame %dx%d", frame_w, frame_h);
        CHECK(is_green(center_px), "x2 upscale keeps the picture (%06X)", center_px & 0xFFFFFF);
    }

    hw_shutdown();
    unlink(card);
    printf(failures ? "%d check(s) failed\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
