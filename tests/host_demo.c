/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Test app for the windowed host (runtime/host): stub hardware and CPU. The "game" makes moving test-pattern frames
 * (320x240 and 640x480, alternating every 4 seconds) at the vblank rate, a 440 Hz tone, and shows the pad bits it reads.
 * Pacing is the host's job: the game here never sleeps. */
#include "host.h"
#include "psx_bios.h"
#include "psx_cpu.h"
#include "psx_hw.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int hw_init(const HwConfig *cfg) { (void)cfg; return 0; }
int psx_load_exe(const char *path, PsxExeInfo *info) { (void)path; memset(info, 0, sizeof *info); return 0; }
void bios_init(void) {}
PsxCpu R;
int hw_widescreen(void) { return 0; }
int hw_hud_marked(uint32_t addr) { (void)addr; return 0; }
int hw_hud_keep(const int16_t **r) { (void)r; return 0; }
uint64_t hw_display_flips;   /* one new picture per frame */
int64_t hw_field_end_cycles;   /* the host paces by it: one NTSC field (566,121 cycles) per frame */
volatile int hw_host_late;    /* set by the host pacing (unused here) */
static uint64_t handovers;
int hw_handover_fresh = 1;     /* every demo frame is a new picture */
uint64_t hw_handover_id(void) { return handovers; }
void hw_flush_cards(void) {}   /* no cards in the demo */
void hw_set_gpu_shadow(const HwGpuShadow *s) { (void)s; }
int hw_precise_wanted(void) { return 0; }
const uint16_t *hw_gpu_vram(void) { return 0; }
void hw_set_upscale(int f) { (void)f; }
void hw_set_dither(int on) { (void)on; }
void hw_precise_vertex(uint32_t word, float x, float y, float w) { (void)word; (void)x; (void)y; (void)w; }

static uint32_t fb[640 * 480];

static void tone(int frames_of_audio) {
    static double phase;
    static int16_t buf[2048 * 2];
    for (int i = 0; i < frames_of_audio; i++) {
        int16_t s = (int16_t)(sin(phase) * 8000.0);
        phase += 2.0 * M_PI * 440.0 / 44100.0;
        buf[i * 2] = buf[i * 2 + 1] = s;
    }
    host_audio_samples(buf, frames_of_audio);
}

void psx_run_exe(const PsxExeInfo *info, uint32_t sp) {
    (void)info; (void)sp;
    double audio_carry = 0;
    for (long frame = 0;; frame++) {
        int big = (frame / (60 * 4)) & 1;
        int w = big ? 640 : 320, h = big ? 480 : 240;
        unsigned pad = host_pad_buttons(0);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int cx = x * 320 / w, cy = y * 240 / h;
                uint32_t r = (uint32_t)(cx + frame) & 255, g = (uint32_t)(cy + frame / 2) & 255, b = (uint32_t)((cx ^ cy) + 128) & 255;
                if (((cx + (int)frame) / 20 + cy / 20) & 1) { r >>= 1; g >>= 1; b >>= 1; }
                if (cy == 0 || cy == 239 || cx == 0 || cx == 319) { r = g = b = 255; }     /* a 1 px frame in source pixels */
                fb[y * w + x] = (r << 16) | (g << 8) | b;
            }
        /* a moving box, and one square per pressed button along the bottom */
        int bx = (int)(frame * 3 % 280) * w / 320, by = 100 * h / 240, bs = 24 * w / 320;
        for (int y = by; y < by + bs; y++)
            for (int x = bx; x < bx + bs; x++)
                fb[y * w + x] = 0xFFFF00u;
        for (int i = 0; i < 16; i++) {
            if (!(pad & (1u << i))) continue;
            int sx = (10 + i * 18) * w / 320, sy = 210 * h / 240, ss = 14 * w / 320;
            for (int y = sy; y < sy + ss; y++)
                for (int x = sx; x < sx + ss; x++)
                    fb[y * w + x] = 0xFFFFFFu;
        }
        R.cycles += 566121;
        hw_field_end_cycles = R.cycles;
        hw_display_flips++;
        handovers++;
        host_video_frame(fb, w, h, w);
        audio_carry += 44100.0 * 566121.0 / PSX_CPU_HZ;
        int n = (int)audio_carry;
        audio_carry -= n;
        tone(n);
    }
}

int main(int argc, char **argv) {
    return host_main(argc, argv, "NFS Host Demo");
}
