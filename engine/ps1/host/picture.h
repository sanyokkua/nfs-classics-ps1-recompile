// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The console's picture on the Mac's screen: scaling, sharpening, edge smoothing, glow, colours, the tube's lines, the settings
// menu over it, and when it is shown. Metal; main thread only.
#pragma once
#include <algorithm>
#include <cstdint>

struct SDL_Window;

namespace ps1
{
struct Look                                     // steps are 0 (off) to 3 where nothing else is said
{
    int aspect = 0;                             // 0: 4:3, 1: the whole window, 2: whole multiples of the lines
    int filter = 1;                             // 0 nearest, 1 bilinear, 2 sharp bilinear
    int crt = 0;                                // 1 scan lines, 2 and a mask
    bool vsync = true, fxaa = false;
    int sharpen = 0, bloom = 0, vignette = 0, chroma = 0, grain = 0, deband = 0, flare = 0;
    int colour = 0;                             // 1 vivid, 2 warm, 3 cool, 4 cinematic
    int brightness = 0, contrast = 0, saturation = 0, gamma = 0, warmth = 0;     // -3 to 3
};

struct Shown                                    // one picture
{
    void *texture = nullptr;                    // id<MTLTexture> of the renderer; or
    const uint32_t *pixels = nullptr;           // width x height, 0x00RRGGBB, tight; neither: the last one again
    int width = 0, height = 0;
    int lines = 0;                              // the console's own lines (240, 480) of an enlarged texture; 0: its height
    int wide = 0;                               // it was made for 1: 16:9, 2: 16:10
    uint64_t at = 0;                            // not before this time (nanoseconds of mach_absolute_time); 0: at once
    bool fresh = false;                         // the game made it new: the FPS meter counts it
    bool fps = false;                           // the FPS meter over it (core/fps_meter.h)
    int fps_corner = 0, fps_size = 1;
    uint64_t trace = 0;                         // tests: a number; logs "present <n> t <ms> id <n> at <ms>", "shown id <n> at <ms>"
    const char *shot = nullptr;                 // write the window's picture to this file (BMP)
};

bool screen_open(SDL_Window *window);           // false: Metal is not there (logged). Makes every pipeline
void *screen_device();                          // id<MTLDevice>
void *screen_queue();                           // id<MTLCommandQueue>: the renderer uses it too
void screen_show(const Shown &picture, const Look &look);
// Pictures with a time that came on the screen since the last call, and how many of them were late: over 4 ms behind the
// time asked for plus the smallest delay seen
void screen_feedback(unsigned *shown, unsigned *late);
void screen_close();

// Where the picture goes in a window of so many pixels
struct Place { int x, y, w, h; };
inline Place picture_place(int W, int H, int lines, int aspect, int wide)
{
    if (aspect == 1) return {0, 0, W, H};
    const double shape = wide == 2 ? 16.0 / 10 : wide ? 16.0 / 9 : 4.0 / 3;
    double h = H, w = h * shape;
    if (aspect == 2 && lines > 0)
    {
        int k = H / lines;
        while (k > 1 && lines * k * shape > W) k--;
        if (k >= 1) h = lines * k, w = h * shape;
    }
    if (w > W) w = W, h = W / shape;
    return {(int)((W - w) / 2), (int)((H - h) / 2), std::max(1, (int)w), std::max(1, (int)h)};
}
}   // namespace ps1
