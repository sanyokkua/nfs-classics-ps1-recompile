/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The environment the vendored Beetle PSX device code expects from the rest of the libretro core: core options
 * (fixed here), the renderer interface (software only), PGXP (off), Video CD (absent), OSD messages, file streams
 * (stdio) and the subchannel Q CRC. Nothing here emulates hardware; that is in hw.c and the vendored files.
 * Behaviour of the replaced functions follows Beetle PSX (libretro.c, rhi/rhi_intf.c, pgxp/, mednafen/cdrom/
 * CDUtility.c; GPL-2.0-or-later). */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "beetle_psx_globals.h"
#include "osd_message.h"
#include "rhi/rhi_intf.h"
#include <features/features_cpu.h>
#include <streams/file_stream.h>
#include "mednafen/state.h"
#include "mednafen/cdrom/CDUtility.h"
#include "mednafen/psx/gpu.h"
#include "mednafen/psx/vcd.h"
#include "pgxp/pgxp_main.h"
#include "pgxp/pgxp_gpu.h"
#include "pgxp/pgxp_gte.h"
#include "pgxp/pgxp_mem.h"

/* ---- core options, at the values a default Beetle PSX install uses ---- */
int32_t EventCycles = 128;
uint8_t spu_samples = 1;
bool psx_spu_silent_voice_opt = true;
unsigned cd_2x_speedup = 1;
bool cd_async = false;
bool cd_warned_slow = false;
int64_t cd_slow_timeout = 8000;
bool psx_gte_overclock = false;
int32_t psx_overclock_factor = 0;
unsigned psx_gpu_overclock_shift = 0;   /* set by hw_init from NFSC_GPU_OC (experiments) */
bool fast_pal = false;
enum dither_mode psx_gpu_dither_mode = DITHER_NATIVE;
bool psx_gpu_rasterize_both_fields = false;  /* weave 480i as Mednafen does: each field into its own lines */
bool psx_gpu_bob_scanout = false;
bool gpu_fbwrite_fifo_delay = false;
int line_render_mode = 0;
int crop_overscan = 0;   /* the host crops to the display range (GPU_get_display_hrange) */
uint8_t widescreen_hack = 0;
uint8_t widescreen_hack_aspect_ratio_setting = 0;
struct frame_stall psx_frame_stall;
bool setting_apply_analog_default = false;
uint8_t analog_combo[2];
uint8_t analog_combo_hold;
int psx_pgxp_2d_tol = 0;
int psx_pgxp_color = 0;
int psx_pgxp_fog = 0;
uint32_t gMode = 0;  /* PGXP modes: none */
uint8_t psx_gpu_upscale_shift_hw = 0;  /* hardware renderers only */

/* ---- messages ---- */
void osd_message(unsigned priority, enum retro_log_level level, enum retro_message_target target,
                 enum retro_message_type type, const char *format, ...)
{
    va_list ap;
    (void)priority; (void)target; (void)type;
    if (level < RETRO_LOG_WARN) return;
    va_start(ap, format);
    fputs("[psx_hw] ", stderr);
    vfprintf(stderr, format, ap);
    fputc('\n', stderr);
    va_end(ap);
}

retro_time_t cpu_features_get_time_usec(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (retro_time_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* ---- save states are not used ---- */
int MDFNSS_StateAction(void *st, int load, int data_only, SFORMAT *sf, const char *name)
{
    (void)st; (void)load; (void)data_only; (void)sf; (void)name;
    return 0;
}
void MDFNSS_SetDiffMap(uint16_t *map, uint32_t chunk_bytes) { (void)map; (void)chunk_bytes; }

/* ---- renderer interface: the software renderer is the only one, so the hardware-renderer hooks do nothing ---- */
enum rhi_renderer_type rhi_intf_is_type(void) { return RHI_SOFTWARE; }
bool rhi_intf_has_software_renderer(void) { return true; }
bool rhi_intf_context_ready(void) { return true; }
bool rhi_intf_read_vram(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t *vram)
{ (void)x; (void)y; (void)w; (void)h; (void)vram; return false; }
uint32_t rhi_intf_vram_dirty_groups(unsigned br) { (void)br; return 0; }
bool rhi_intf_snapshot_valid(uint32_t slot, uint32_t gen) { (void)slot; (void)gen; return false; }
bool rhi_intf_snapshot_restore(uint32_t slot, uint32_t gen) { (void)slot; (void)gen; return false; }
void rhi_intf_set_tex_window(uint8_t tww, uint8_t twh, uint8_t twx, uint8_t twy) { (void)tww; (void)twh; (void)twx; (void)twy; }
void rhi_intf_invalidate_clut_cache(void) {}
void rhi_intf_set_draw_area(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) { (void)x0; (void)y0; (void)x1; (void)y1; }
void rhi_intf_set_vram_framebuffer_coords(uint32_t xstart, uint32_t ystart) { (void)xstart; (void)ystart; }
void rhi_intf_set_horizontal_display_range(uint16_t x1, uint16_t x2) { (void)x1; (void)x2; }
void rhi_intf_set_vertical_display_range(uint16_t y1, uint16_t y2) { (void)y1; (void)y2; }
void rhi_intf_set_display_mode(bool depth_24bpp, bool is_pal, bool is_480i, int width_mode)
{ (void)depth_24bpp; (void)is_pal; (void)is_480i; (void)width_mode; }
void rhi_intf_toggle_display(bool status) { (void)status; }
void rhi_intf_load_image(uint16_t x, uint16_t y, uint16_t w, uint16_t h, const uint16_t *src, uint32_t stride,
                         bool mask_test, bool set_mask)
{ (void)x; (void)y; (void)w; (void)h; (void)src; (void)stride; (void)mask_test; (void)set_mask; }
void rhi_intf_fill_rect(uint32_t color, uint16_t x, uint16_t y, uint16_t w, uint16_t h)
{ (void)color; (void)x; (void)y; (void)w; (void)h; }
void rhi_intf_copy_rect(uint16_t src_x, uint16_t src_y, uint16_t dst_x, uint16_t dst_y, uint16_t w, uint16_t h,
                        bool mask_test, bool set_mask)
{ (void)src_x; (void)src_y; (void)dst_x; (void)dst_y; (void)w; (void)h; (void)mask_test; (void)set_mask; }
void rhi_intf_push_triangle(float p0x, float p0y, float p0w, float p1x, float p1y, float p1w,
                            float p2x, float p2y, float p2w, uint32_t c0, uint32_t c1, uint32_t c2,
                            const float *precise_rgb, uint16_t t0x, uint16_t t0y, uint16_t t1x, uint16_t t1y,
                            uint16_t t2x, uint16_t t2y, uint16_t min_u, uint16_t min_v, uint16_t max_u,
                            uint16_t max_v, uint16_t texpage_x, uint16_t texpage_y, uint16_t clut_x,
                            uint16_t clut_y, uint8_t texture_blend_mode, uint8_t depth_shift, bool dither,
                            int blend_mode, bool mask_test, bool set_mask, bool may_be_2d)
{
    (void)p0x; (void)p0y; (void)p0w; (void)p1x; (void)p1y; (void)p1w; (void)p2x; (void)p2y; (void)p2w;
    (void)c0; (void)c1; (void)c2; (void)precise_rgb; (void)t0x; (void)t0y; (void)t1x; (void)t1y; (void)t2x;
    (void)t2y; (void)min_u; (void)min_v; (void)max_u; (void)max_v; (void)texpage_x; (void)texpage_y;
    (void)clut_x; (void)clut_y; (void)texture_blend_mode; (void)depth_shift; (void)dither; (void)blend_mode;
    (void)mask_test; (void)set_mask; (void)may_be_2d;
}
void rhi_intf_push_quad(float p0x, float p0y, float p0w, float p1x, float p1y, float p1w,
                        float p2x, float p2y, float p2w, float p3x, float p3y, float p3w,
                        uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3, const float *precise_rgb,
                        uint16_t t0x, uint16_t t0y, uint16_t t1x, uint16_t t1y, uint16_t t2x, uint16_t t2y,
                        uint16_t t3x, uint16_t t3y, uint16_t min_u, uint16_t min_v, uint16_t max_u,
                        uint16_t max_v, uint16_t texpage_x, uint16_t texpage_y, uint16_t clut_x,
                        uint16_t clut_y, uint8_t texture_blend_mode, uint8_t depth_shift, bool dither,
                        int blend_mode, bool mask_test, bool set_mask, bool is_sprite, bool may_be_2d,
                        uint32_t uv_offset)
{
    (void)p0x; (void)p0y; (void)p0w; (void)p1x; (void)p1y; (void)p1w; (void)p2x; (void)p2y; (void)p2w;
    (void)p3x; (void)p3y; (void)p3w; (void)c0; (void)c1; (void)c2; (void)c3; (void)precise_rgb;
    (void)t0x; (void)t0y; (void)t1x; (void)t1y; (void)t2x; (void)t2y; (void)t3x; (void)t3y;
    (void)min_u; (void)min_v; (void)max_u; (void)max_v; (void)texpage_x; (void)texpage_y; (void)clut_x;
    (void)clut_y; (void)texture_blend_mode; (void)depth_shift; (void)dither; (void)blend_mode;
    (void)mask_test; (void)set_mask; (void)is_sprite; (void)may_be_2d; (void)uv_offset;
}
void rhi_intf_push_line(int16_t p0x, int16_t p0y, int16_t p1x, int16_t p1y, uint32_t c0, uint32_t c1,
                        bool dither, int blend_mode, bool mask_test, bool set_mask)
{
    (void)p0x; (void)p0y; (void)p1x; (void)p1y; (void)c0; (void)c1; (void)dither; (void)blend_mode;
    (void)mask_test; (void)set_mask;
}

/* The scanout window in GPU clocks (from rhi/rhi_intf.c; with crop_overscan 0 only the first branches apply). */
uint32_t rhi_common_crop_window(int crop, int32_t x1, int32_t x2)
{
    int32_t width = x2 - x1, start;
    if (width <= 2560) return 608u | (2560u << 16);
    if (width > 2800) width = 2800;
    if (crop == 2 && x1 < 938) {
        start = 3288 - width;
        if (start > 608) start = 608;
    } else {
        start = x1 < 488 ? 488 : x1;
        if (start > 3288 - 2560) start = 3288 - 2560;
        if (width > 3288 - start) width = 3288 - start;
    }
    return (uint32_t)start | ((uint32_t)width << 16);
}

/* ---- PGXP is off (gMode 0): nothing reads the shadow, so the hooks keep none ---- */
PGXP_value *ReadMem(uint32_t addr) { (void)addr; return NULL; }
void PGXP_WriteFIFO(PGXP_value *pV, uint32_t pos) { (void)pV; (void)pos; }
PGXP_value *PGXP_ReadFIFO(uint32_t pos) { (void)pos; return NULL; }
void PGXP_WriteCB(PGXP_value *pV, uint32_t pos) { (void)pV; (void)pos; }
int PGXP_GetVertex(const uint32_t offset, const uint32_t *addr, OGLVertex *pOutput, int xOffs, int yOffs)
{ (void)offset; (void)addr; (void)pOutput; (void)xOffs; (void)yOffs; return 0; }
int PGXP_GetColor(const uint32_t offset, const uint32_t *addr, float *out_rgb)
{ (void)offset; (void)addr; (void)out_rgb; return 0; }
int PGXP_GetFog(const uint32_t offset, const uint32_t *addr, float out_pre[3], float out_fc[3], float *out_t)
{ (void)offset; (void)addr; (void)out_pre; (void)out_fc; (void)out_t; return 0; }
void PGXP_pushSXYZ2f(float x, float y, float z, uint32_t v) { (void)x; (void)y; (void)z; (void)v; }
void PGXP_pushRGBf(float r, float g, float b, uint32_t v) { (void)r; (void)g; (void)b; (void)v; }
void PGXP_GTE_SetFogContext(float pre_r, float pre_g, float pre_b, float fc_r, float fc_g, float fc_b, float t)
{ (void)pre_r; (void)pre_g; (void)pre_b; (void)fc_r; (void)fc_g; (void)fc_b; (void)t; }
int PGXP_NCLIP_valid(uint32_t sxy0, uint32_t sxy1, uint32_t sxy2) { (void)sxy0; (void)sxy1; (void)sxy2; return 0; }
int PGXP_NCLIP_sign(void) { return 0; }

/* ---- no Video CD board ---- */
VCD_Mode VCD_GetMode(void) { return VCD_MODE_OFF; }
void VCD_SioExchange(const uint8_t *args, uint8_t *resp) { (void)args; (void)resp; }
void VCD_SetAVSwitch(bool vcd_output) { (void)vcd_output; }
void VCD_FeedSector(const uint8_t *raw2352, uint32_t lba) { (void)raw2352; (void)lba; }

/* ---- subchannel Q CRC-16 (CCITT polynomial 0x1021, stored inverted, big-endian) ---- */
static uint16_t subq_crc(const uint8_t *buf)
{
    uint16_t crc = 0;
    for (int i = 0; i < 0xA; i++) {
        crc ^= (uint16_t)(buf[i] << 8);
        for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return (uint16_t)~crc;
}
/* Data sectors come from a verified image: the drive's EDC/ECC check and repair (CDUtility.c) are left out. */
bool edc_lec_check_and_correct(uint8_t *sector_data, bool xa) { (void)sector_data; (void)xa; return true; }

bool subq_check_checksum(const uint8_t *q) { return subq_crc(q) == (uint16_t)((q[0xA] << 8) | q[0xB]); }
void subq_generate_checksum(uint8_t *q)
{
    uint16_t crc = subq_crc(q);
    q[0xA] = (uint8_t)(crc >> 8);
    q[0xB] = (uint8_t)crc;
}

/* ---- file streams (memory cards) on stdio ----
 * A file is written as <path>.new and takes its place when it is complete, so a full disk or a crash leaves the old card. */
struct RFILE { FILE *f; char *path, *part; bool bad; };
static bool card_failed;
bool card_file_failed(void) { return card_failed; }   /* the last write; hw.c tries again */

RFILE *filestream_open(const char *path, unsigned mode, unsigned hints)
{
    RFILE *s;
    const bool write = (mode & RETRO_VFS_FILE_ACCESS_WRITE) != 0;
    (void)hints;
    if (write) card_failed = true;                     /* until it is closed without a fault */
    s = (RFILE *)calloc(1, sizeof *s);
    if (!s) return NULL;
    if (write && (!(s->path = strdup(path)) || asprintf(&s->part, "%s.new", path) < 0)) s->part = NULL;
    if (!write || s->part) s->f = fopen(write ? s->part : path, write ? "wb" : "rb");
    if (!s->f) { free(s->path); free(s->part); free(s); return NULL; }
    return s;
}
int64_t filestream_read(RFILE *s, void *data, int64_t len) { return (int64_t)fread(data, 1, (size_t)len, s->f); }
int64_t filestream_write(RFILE *s, const void *data, int64_t len) 
{
    const int64_t n = (int64_t)fwrite(data, 1, (size_t)len, s->f);
    if (n != len) s->bad = true;
    return n;
}
int filestream_close(RFILE *s)
{
    int r = 0;
    if (s->part && (fflush(s->f) != 0 || fsync(fileno(s->f)) != 0)) s->bad = true;
    if (fclose(s->f) != 0) s->bad = true;
    if (s->part) {
        if (!s->bad && rename(s->part, s->path) != 0) s->bad = true;
        if (s->bad) unlink(s->part);
        card_failed = s->bad;
    }
    if (s->bad) r = -1;
    free(s->path); free(s->part); free(s);
    return r;
}
bool filestream_exists(const char *path)
{
    struct stat st;
    return path && stat(path, &st) == 0;
}
