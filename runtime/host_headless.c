/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Headless host for bring-up and tests: runs the game with no window, as fast as possible.
 *
 *   <game>-headless <exe> <disc.cue> [options]
 *     --frames N        stop after N video frames (default 600)
 *     --dump DIR        write every --every'th frame as DIR/frame_NNNNN.ppm (default every 60)
 *     --every K
 *     --dump-from N     no dumps before frame N
 *     --pad SCRIPT      "frame:buttons[,frame:buttons...]": from that frame on, hold these buttons (hex, see psx_hw.h)
 *     --wav FILE        write the audio
 *     --upscale N       GPU internal resolution
 * Prints one line per dumped frame and a summary with a hash of the last frame (for determinism tests). */
#include "psx_cpu.h"
#include "psx_bios.h"
#include "psx_hw.h"
#include "gpu_record.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static long frames, max_frames = 600, every = 60, hash_from = -1, dump_from;
static const char *dump_dir;
static FILE *wav;
static long wav_frames;
static uint64_t last_hash;
static int last_w, last_h;
static struct timespec t0;

#ifdef PSX_PROFILE
/* Call counts per function between two frames (--profile FROM TO): written to stdout at TO. */
static uint32_t prof_addr[4096]; static uint64_t prof_n[4096], prof_cyc[4096]; static long prof_from = -1, prof_to = -1;
void psx_profile_enter(uint32_t a) {
    if (frames < prof_from || frames >= prof_to) return;
    uint32_t h = (a * 2654435761u) >> 20;
    while (prof_addr[h] && prof_addr[h] != a) h = (h + 1) & 4095;
    prof_addr[h] = a; prof_n[h]++;
}
void psx_profile_exit(uint32_t a, int64_t c) {
    static uint32_t watch = 1, last; static int init;   /* NFSC_WATCH=addr: report the function that changed it */
    if (watch == 1) watch = getenv("NFSC_WATCH") ? (uint32_t)strtoul(getenv("NFSC_WATCH"), NULL, 16) & 0x1FFFFC : 0;
    if (watch) {
        uint32_t v; memcpy(&v, psx_ram + watch, 4);
        if (!init) { init = 1; last = v; }
        if (v != last && frames >= prof_from && frames < prof_to) {
            static int n; if (n++ < 40) printf("watch frame %ld: %u -> %u at exit of %08x (caller %08x)\n", frames, last, v, a,
                psx_prof_depth >= 1 && psx_prof_depth <= 256 ? psx_prof_stack[psx_prof_depth - 1] : 0);
        }
        last = v;
    }
    if (frames < prof_from || frames >= prof_to) return;
    uint32_t h = (a * 2654435761u) >> 20;
    while (prof_addr[h] && prof_addr[h] != a) h = (h + 1) & 4095;
    if (prof_addr[h] == a) prof_cyc[h] += (uint64_t)c;
}
uint32_t psx_prof_stack[256];
uint32_t psx_prof_loop;
int psx_prof_depth;
/* Samples of the call stack (innermost 3 functions) at event polls. */
static uint32_t samp_key[8192][3]; static uint64_t samp_n[8192];
void psx_profile_sample(void) {
    if (frames < prof_from || frames >= prof_to || psx_prof_depth < 1) return;
    uint32_t k[3] = {0, 0, 0};
    for (int i = 0; i < 3 && psx_prof_depth - 1 - i >= 0; i++)
        k[i] = psx_prof_depth - 1 - i < 256 ? psx_prof_stack[psx_prof_depth - 1 - i] : 0;
    k[2] = psx_prof_loop;   /* the last backward branch taken: which loop of k[0] */
    uint32_t h = ((k[0] * 2654435761u) ^ (k[1] * 40503u) ^ k[2]) & 8191;
    while (samp_n[h] && memcmp(samp_key[h], k, sizeof k)) h = (h + 1) & 8191;
    memcpy(samp_key[h], k, sizeof k); samp_n[h]++;
}
static void prof_dump(void) {
    for (int i = 0; i < 8192; i++) if (samp_n[i])
        printf("samp %llu %08x < %08x loop %08x\n", (unsigned long long)samp_n[i], samp_key[i][0], samp_key[i][1], samp_key[i][2]);
    for (int i = 0; i < 4096; i++) if (prof_addr[i]) printf("prof %08x %llu %llu\n", prof_addr[i], (unsigned long long)prof_n[i], (unsigned long long)prof_cyc[i]);
}
#endif

typedef struct { long frame; unsigned buttons; } PadStep;
static PadStep pad_steps[256];
static int pad_nsteps;

static uint64_t fnv(const uint32_t *p, int w, int h, int pitch) {
    uint64_t x = 1469598103934665603ull;
    for (int y = 0; y < h; y++)
        for (int i = 0; i < w; i++) { x ^= p[y * pitch + i] & 0xFFFFFF; x *= 1099511628211ull; }
    return x;
}

static void wav_header(FILE *f, long n) {
    uint32_t data = (uint32_t)n * 4, riff = 36 + data, rate = 44100, byterate = rate * 4, fmt = 16;
    uint16_t pcm = 1, ch = 2, align = 4, bits = 16;
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmt, 4, 1, f);
    fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f); fwrite(&byterate, 4, 1, f);
    fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&data, 4, 1, f);
}

static void finish(void) {
    struct timespec t1;
    clock_gettime(CLOCK_MONOTONIC, &t1);
    double s = (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9;
    printf("headless: %ld frames in %.2f s (%.1f fps), last frame %dx%d hash %016llx, cycles %lld\n", frames, s,
           frames / (s > 0 ? s : 1), last_w, last_h, (unsigned long long)last_hash, (long long)R.cycles);
    if (wav) { wav_header(wav, wav_frames); fclose(wav); }
    hw_flush_cards();
    fflush(stdout);
}

void host_video_frame(const uint32_t *px, int w, int h, int pitch) {
    frames++;
    {   /* tests: NFSC_SLOW_MS=<ms> prints fields whose emulation took longer than that in real time */
        static double slow = -1; static struct timespec last;
        if (slow < 0) slow = getenv("NFSC_SLOW_MS") ? atof(getenv("NFSC_SLOW_MS")) : 0;
        struct timespec now; clock_gettime(CLOCK_MONOTONIC, &now);
        double ms = (now.tv_sec - last.tv_sec) * 1e3 + (now.tv_nsec - last.tv_nsec) / 1e6;
        if (slow > 0 && last.tv_sec && ms > slow) fprintf(stderr, "slow field %ld: %.1f ms\n", frames, ms);
        last = now;
    }
    last_w = w; last_h = h;
    last_hash = fnv(px, w, h, pitch);
    if (dump_dir && frames >= dump_from && frames % every == 0) {
        char path[1024];
        snprintf(path, sizeof path, "%s/frame_%05ld.ppm", dump_dir, frames);
        FILE *f = fopen(path, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", w, h);
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++) {
                    uint32_t c = px[y * pitch + x];
                    uint8_t rgb[3] = { (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
                    fwrite(rgb, 1, 3, f);
                }
            fclose(f);
        }
        printf("frame %ld %dx%d hash %016llx\n", frames, w, h, (unsigned long long)last_hash);
        fflush(stdout);
    }
    if (hash_from >= 0 && frames >= hash_from)
        printf("hash %ld %016llx flips %llu\n", frames, (unsigned long long)last_hash, (unsigned long long)hw_display_flips);
    if (getenv("NFSC_PEEK") && frames % 60 == 0) {   /* "addr,addr,...": print these RAM words */
        char *l = strdup(getenv("NFSC_PEEK")), *tok, *save = NULL;
        printf("peek %ld:", frames);
        for (tok = strtok_r(l, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
            uint32_t a = (uint32_t)strtoul(tok, NULL, 16) & 0x1FFFFC, v;
            memcpy(&v, psx_ram + a, 4); printf(" %s=%u", tok, v);
        }
        printf("\n"); free(l);
    }
    if (getenv("NFSC_RAMDUMP")) {   /* "frame:path": write the 2 MB RAM at that frame (state diffs between settings) */
        const char *e = getenv("NFSC_RAMDUMP"), *c = strchr(e, ':');
        if (c && atol(e) == frames) {
            FILE *f = fopen(c + 1, "wb");
            if (f) { fwrite(psx_ram, 1, sizeof psx_ram, f); fclose(f); }
        }
    }
    if (getenv("NFSC_FLIPS") && frames % 60 == 0) {
        static uint64_t last;
        printf("flips: frame %ld, %llu game frames in the last 60 vblanks\n", frames,
               (unsigned long long)(hw_display_flips - last));
        last = hw_display_flips;
    }
#ifdef PSX_PROFILE
    if (getenv("NFSC_DEPTH") && frames % 300 == 0) {
        printf("depth frame %ld: %d\n", frames, psx_prof_depth);
        if (psx_prof_depth > 40 && psx_prof_depth <= 256) {
            printf("stack:"); for (int i = 0; i < psx_prof_depth; i++) printf(" %08x", psx_prof_stack[i]); printf("\n");
        }
    }
    if (frames == prof_to) prof_dump();
#endif
    if (frames >= max_frames) { finish(); exit(0); }
}

void host_audio_samples(const int16_t *s, int n) {
    if (wav) { fwrite(s, 4, (size_t)n, wav); wav_frames += n; }
}

uint16_t host_pad_buttons(int port) {
    if (port != 0) return 0;
    unsigned b = 0;
    for (int i = 0; i < pad_nsteps && pad_steps[i].frame <= frames; i++) b = pad_steps[i].buttons;
    return (uint16_t)b;
}

/* Test hooks: NFSC_NEGCON_SCRIPT="frame:twist/I/II/L,..." (decimal 0..255): port 0 is a NeGcon, with those values from
 * that frame on (twist 128 = centre); NFSC_ANALOG_SCRIPT="frame:lx/ly/rx/ry,..." (128 = centre): port 0 is an analog
 * pad (DualShock) with those sticks. The buttons still come from --pad. Unset: a digital pad. */
int host_pad_analog(int port, uint8_t a[4]) {
    static const char *script;
    static int init, type;
    if (!init) {
        script = getenv("NFSC_NEGCON_SCRIPT");
        type = 2;
        if (!script && (script = getenv("NFSC_ANALOG_SCRIPT"))) type = 1;
        init = 1;
    }
    if (port != 0 || !script) return 0;
    unsigned v[4] = { 128, type == 1 ? 128 : 0, type == 1 ? 128 : 0, type == 1 ? 128 : 0 };
    for (const char *p = script; *p;) {
        char *end;
        long f = strtol(p, &end, 10);
        if (*end != ':' || f > frames) break;
        for (int i = 0; i < 4 && (*end == ':' || *end == '/'); i++) v[i] = (unsigned)strtoul(end + 1, &end, 10) & 255;
        p = *end == ',' ? end + 1 : end;
    }
    if (type == 1) {   /* psx_hw.h order: right X, right Y, left X, left Y */
        a[0] = (uint8_t)v[2]; a[1] = (uint8_t)v[3]; a[2] = (uint8_t)v[0]; a[3] = (uint8_t)v[1];
    } else
        for (int i = 0; i < 4; i++) a[i] = (uint8_t)v[i];
    return type;
}

int main(int argc, char **argv) {
    if (argc < 3) { fprintf(stderr, "usage: %s <exe> <disc.cue> [--frames N] [--dump DIR] ...\n", argv[0]); return 2; }
    HwConfig cfg = { .disc_path = argv[2], .upscale = 1, .dither = 1 };
    for (int i = 3; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--frames") && v) { max_frames = atol(v); i++; }
        else if (!strcmp(a, "--dump") && v) { dump_dir = v; i++; }
        else if (!strcmp(a, "--every") && v) { every = atol(v); i++; }
        else if (!strcmp(a, "--dump-from") && v) { dump_from = atol(v); i++; }   /* no dumps before frame N */
        else if (!strcmp(a, "--hash-from") && v) { hash_from = atol(v); i++; }   /* print every frame's hash from N */
        else if (!strcmp(a, "--upscale") && v) { cfg.upscale = atoi(v); i++; }
#ifdef PSX_PROFILE
        else if (!strcmp(a, "--profile") && v && i + 2 < argc) { prof_from = atol(v); prof_to = atol(argv[i + 2]); i += 2; }
#endif
        else if (!strcmp(a, "--card") && v) { cfg.memcard_path[0] = v; i++; }
        else if (!strcmp(a, "--wav") && v) { wav = fopen(v, "wb"); if (wav) wav_header(wav, 0); i++; }
        else if (!strcmp(a, "--pad") && v) {
            char *s = strdup(v), *tok, *save = NULL;
            for (tok = strtok_r(s, ",", &save); tok && pad_nsteps < 256; tok = strtok_r(NULL, ",", &save)) {
                pad_steps[pad_nsteps].frame = atol(tok);
                char *c = strchr(tok, ':');
                pad_steps[pad_nsteps++].buttons = c ? (unsigned)strtoul(c + 1, NULL, 16) : 0;
            }
            free(s); i++;
        } else { fprintf(stderr, "unknown option %s\n", a); return 2; }
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    if (hw_init(&cfg)) return 1;
    const HwGpuShadow *recorder = gpu_record(NULL);
    if (recorder) hw_set_gpu_shadow(recorder);
    PsxExeInfo exe;
    if (psx_load_exe(argv[1], &exe)) return 1;
    bios_init();
    psx_run_exe(&exe, 0x801FFFF0u);
    finish();
    return 0;
}
