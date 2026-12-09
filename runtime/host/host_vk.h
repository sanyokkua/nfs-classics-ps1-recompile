/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Vulkan (MoltenVK) presenter: the latest game frame as a texture; post passes (scaling, bloom) into offscreen
 * targets, a last pass (sharpening, bloom, colour, CRT) into the window, then the overlay. Main thread only. */
#pragma once
#include <SDL3/SDL.h>
#include <stdint.h>

struct VkrParams {
    int aspect;     /* 0 4:3, 1 stretch, 2 integer scale */
    int filter;     /* 0 nearest, 1 bilinear, 2 sharp bilinear */
    int crt;        /* 0 off, 1 scanlines, 2 scanlines + shadow mask */
    int vsync;      /* 0 off, 1 on */
    int sharpen;    /* 0 off, 1 low, 2 medium, 3 high (contrast-adaptive) */
    int bloom;      /* 0 off, 1 low, 2 medium, 3 high */
    int color;      /* 0 original, 1 vivid, 2 warm, 3 cool, 4 cinematic */
    const char *shot;   /* tests: write this frame to this .bmp (NULL: none) */
    int wide;           /* the frame was made wide: 1 16:9, 2 16:10 (psx_hw.h HW_WIDE_*) */
    const char *text;   /* drawn top left over the picture (the FPS counter); NULL: none */
    unsigned long long present_at;   /* show no sooner than this (ns, mach clock) when the display can
                                        (VK_GOOGLE_display_timing); 0: as soon as possible */
    int fxaa;       /* post anti-aliasing: 0 off, 1 on */
    int brightness; /* -3..3 */
    int contrast;   /* -3..3 */
    int saturation; /* -3..3 */
    int gamma;      /* -3..3 (0: none) */
    int vignette;   /* 0 off, 1 low, 2 medium, 3 high */
    int chroma;     /* chromatic aberration: 0 off .. 3 high */
    int grain;      /* film grain: 0 off .. 3 high */
    int deband;     /* debanding: 0 off .. 3 high */
    int flare;      /* lens flare: 0 off .. 3 high */
    unsigned long long pic_seq;    /* the hardware renderer's picture to show (swan_frame_seq), 0: the newest */
    unsigned long long trace_ho;   /* NFSC_TRACE_PICTURES: the hand-over shown first by this present (0: a repeat) */
};

/* Loads MoltenVK, makes the instance, device and swapchain. false (and a log line) on failure. */
bool vkr_init(SDL_Window *window);
/* One display refresh. px: a new frame (w x h, tight, XRGB8888), or NULL to show the last one again. */
void vkr_frame(const uint32_t *px, int w, int h, const VkrParams &p);
/* Timed presents (present_at) shown since the last call, and how many of them reached the screen late: more than 4 ms
 * after the time asked plus the smallest delay seen (MoltenVK shows a timed present one refresh after the time asked,
 * measured 2026-12-06). From VK_GOOGLE_display_timing; both 0 without it. */
void vkr_present_feedback(unsigned *shown, unsigned *late);
/* renderer_stopped: the game thread has left, so the hardware renderer (swan_render.h) can be freed with the device. */
void vkr_shutdown(bool renderer_stopped);
