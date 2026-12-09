/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The hardware renderer: SwanStation's Vulkan GPU (thirdparty/swanstation) drawing the same GP0/GP1 command stream as
 * Beetle PSX's GPU. Beetle keeps the console's timing, interrupts and VRAM (its software renderer runs at 1x for
 * readbacks); SwanStation draws the picture that is shown, at any internal resolution, with optional precise vertices.
 *
 * Threads: swan_create_device and swan_frame_* run on the main thread (the presenter); everything else on the game
 * thread. Both submit to one VkQueue under swan_queue_lock. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SwanConfig {
    int scale;          /* internal resolution: 1..16 */
    int msaa;           /* 1, 2, 4 */
    int true_color;     /* 1: no dithering, 24-bit colour */
    int scaled_dither;  /* dither at the internal resolution (when true_color is 0) */
    int filter;         /* texture filter: 0 nearest, 1 bilinear, 2 JINC2, 3 xBR */
    int pgxp;           /* precise vertices from swan_pgxp_* (0 off) */
    int pgxp_texture;   /* perspective-correct textures (needs pgxp) */
} SwanConfig;

/* 1 when the hardware renderer is on for this run (decided at start: NFSC_RENDERER=hardware). */
int swan_enabled(void);

/* Main thread, presenter start: makes the shared VkDevice. instance/phys/surface/gipa are VkInstance,
 * VkPhysicalDevice, VkSurfaceKHR and PFN_vkGetInstanceProcAddr; out: VkDevice, VkQueue, queue family. */
int swan_create_device(void *instance, void *phys, void *surface, void *gipa, void **dev, void **queue,
                       uint32_t *family);
void swan_queue_lock(void);
void swan_queue_unlock(void);

/* Game thread. */
int swan_start(const SwanConfig *cfg);   /* after swan_create_device; 0 on failure (then the software picture) */
void swan_configure(const SwanConfig *cfg);   /* any thread; applied at the next field end */
/* Where the exact VRAM is (1024 x 512 x 16-bit; Beetle's software GPU at 1x), for SwanStation's VRAM copy. */
void swan_set_vram_source(const uint16_t *(*get)(void));
void swan_set_hud_marks(int (*marked)(uint32_t addr));   /* widescreen 2D marks of DMA words (psx_hw.h hw_hud_marked) */
void swan_set_hud_keep(int (*keep)(const int16_t **ranges));   /* edge fill's 4:3 ranges (psx_hw.h hw_hud_keep) */
void swan_write(int port, uint32_t value, uint32_t addr);   /* port 0: GP0 (addr: RAM address for DMA, else ~0), 1: GP1 */
void swan_field_end(void);               /* the picture of this field: drawn, copied out, submitted */
int swan_busy(void);                     /* 1: the last field end had to wait for the GPU (it is behind the display) */
/* Main thread, at quit, after the game thread has stopped and before the presenter destroys the VkInstance: frees the
 * renderer and its context. The shared VkDevice stays (the presenter destroys it). Left to the static destructors at
 * exit, the context waited on a device whose instance was gone: a crash on every quit. */
void swan_shutdown(void);

/* Main thread, presenter: the newest finished picture (VkImage, VkImageView in SHADER_READ_ONLY_OPTIMAL, size);
 * 0 when none yet. seq changes with every new picture. */
int swan_frame(void **image, void **view, int *w, int *h, uint64_t *seq);
/* The same, for the picture numbered want (seq of swan_published_seq) while it is the newest or the one before it (a
 * mid-field picture queued before the field's own); else the newest. want 0: the newest. */
int swan_frame_seq(uint64_t want, void **image, void **view, int *w, int *h, uint64_t *seq);
/* Game thread: the number of the picture published last (by swan_field_end). */
uint64_t swan_published_seq(void);

/* Precise vertices (PGXP): the game's projector hooks give the exact screen position (x, y before the drawing offset)
 * and depth (w > 0) of a projected vertex word (y << 16 | x as it goes into primitives); kept for 3 fields. */
void swan_pgxp_record(uint32_t word, float x, float y, float w);
int swan_pgxp_wanted(void);   /* 1 while precise vertices are on */

#ifdef __cplusplus
}
#endif
