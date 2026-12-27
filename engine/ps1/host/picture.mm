// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "picture.h"

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "core/fps_meter.h"
#include "core/overlay_core.h"
#include "overlay.h"
#include "picture_shaders.h"

namespace ps1
{
namespace
{
constexpr int IN_FLIGHT = 2;
constexpr MTLPixelFormat FORMAT = MTLPixelFormatBGRA8Unorm, WORK = MTLPixelFormatRGBA8Unorm, GLOW = MTLPixelFormatRGBA16Float;

struct Values                                   // as in the shaders
{
    float from[2], to[2], glow[2], mode, sharpen, threshold = -1, knee, crt, lines, vignette, seed, bloom, flare, vibrance, punch;
    float brightness, contrast, saturation, gamma = 1, unused0[2], balance[4] = {1, 1, 1, 0}, chroma, grain, deband, unused1;
};
static_assert(sizeof(Values) == 128 && offsetof(Values, balance) == 96);

SDL_Window *window;
SDL_MetalView view;
CAMetalLayer *layer;
id<MTLDevice> device;
id<MTLCommandQueue> queue;
id<MTLRenderPipelineState> p_scale, p_down, p_up, p_soften, p_finish, p_box;
id<MTLTexture> last, uploads[IN_FLIGHT + 1], scaled, softened, downs[6], ups[5], glow;
dispatch_semaphore_t in_flight;
int last_wide, last_lines, upload_next;
uint32_t seed;

std::mutex feedback;                            // what the screen reports, on its own thread
unsigned came, came_late;
double smallest_delay = 1e9;
FpsMeter meter;                                 // of the new pictures, by the time they came on the screen

id<MTLRenderPipelineState> pipeline(id<MTLLibrary> library, NSString *vertex, NSString *fragment, MTLPixelFormat format)
{
    NSError *why = nil;
    MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
    d.vertexFunction = [library newFunctionWithName:vertex], d.fragmentFunction = [library newFunctionWithName:fragment];
    d.colorAttachments[0].pixelFormat = format;
    id<MTLRenderPipelineState> p = [device newRenderPipelineStateWithDescriptor:d error:&why];
    if (!p) fprintf(stderr, "[picture] %s: %s\n", fragment.UTF8String, why.localizedDescription.UTF8String);
    return p;
}

void fit(__strong id<MTLTexture> &t, int w, int h, MTLPixelFormat format, MTLTextureUsage usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead)
{
    if (t && (int)t.width == w && (int)t.height == h) return;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.usage = usage, d.storageMode = usage & MTLTextureUsageRenderTarget ? MTLStorageModePrivate : MTLStorageModeShared;
    t = [device newTextureWithDescriptor:d];
}

void sizes(float (&to)[2], id<MTLTexture> t) { to[0] = (float)t.width, to[1] = (float)t.height; }

void pass(id<MTLCommandBuffer> buffer, id<MTLRenderPipelineState> how, id<MTLTexture> from, id<MTLTexture> second, id<MTLTexture> to, Values v)
{
    MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
    d.colorAttachments[0].texture = to, d.colorAttachments[0].loadAction = MTLLoadActionDontCare, d.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> e = [buffer renderCommandEncoderWithDescriptor:d];
    sizes(v.from, from), sizes(v.to, to);
    [e setRenderPipelineState:how];
    [e setFragmentBytes:&v length:sizeof v atIndex:0];
    [e setFragmentTexture:from atIndex:0];
    [e setFragmentTexture:second ?: from atIndex:1];
    [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [e endEncoding];
}

void draw_boxes(id<MTLRenderCommandEncoder> e, const std::vector<FpsBox> &boxes, uint32_t argb)
{
    static_assert(sizeof(FpsBox) == 16);
    if (boxes.empty()) return;
    const float colour[4] = {(float)(argb >> 16 & 255) / 255, (float)(argb >> 8 & 255) / 255, (float)(argb & 255) / 255, 1};
    [e setVertexBytes:boxes.data() length:boxes.size() * sizeof(FpsBox) atIndex:0];     // two numbers: at most 78 boxes, below 4 KB
    [e setFragmentBytes:colour length:sizeof colour atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4 instanceCount:boxes.size()];
}

void draw_meter(id<MTLRenderCommandEncoder> e, const Shown &picture, const Place &place, float width, float height)
{
    int rate, slowest;
    {
        std::lock_guard hold(feedback);
        meter.idle(CACurrentMediaTime());
        rate = meter.rate, slowest = meter.slowest_ms;
    }
    const FpsLayout l = fps_layout(rate, slowest, picture.fps_corner, picture.fps_size, {place.x, place.y, place.w, place.h});
    const float window[2] = {width, height};
    [e setViewport:{0, 0, width, height, 0, 1}];
    [e setRenderPipelineState:p_box];
    [e setVertexBytes:window length:sizeof window atIndex:1];
    draw_boxes(e, l.edge, 0xFF101010);
    draw_boxes(e, l.rate, fps_rate_colour(rate));
    draw_boxes(e, l.time, 0xFFE0E0E0);
}

void write_shot(id<MTLCommandBuffer> buffer, id<MTLTexture> t, std::string path)
{
    const NSUInteger row = t.width * 4;
    id<MTLBuffer> out = [device newBufferWithLength:row * t.height options:MTLResourceStorageModeShared];
    id<MTLBlitCommandEncoder> e = [buffer blitCommandEncoder];
    [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:{0, 0, 0} sourceSize:{t.width, t.height, 1} toBuffer:out destinationOffset:0
        destinationBytesPerRow:row destinationBytesPerImage:row * t.height];
    [e endEncoding];
    const int w = (int)t.width, h = (int)t.height;
    [buffer addCompletedHandler:^(id<MTLCommandBuffer>) {
        const bool ok = ov::write_bmp(path.c_str(), w, h, (const uint8_t *)out.contents, false);
        fprintf(stderr, "[picture] shot %s%s\n", path.c_str(), ok ? "" : " FAILED");
    }];
}

Values values_of(const Look &l, int height)
{
    static const float GLOWS[] = {0, 0.5f, 0.9f, 1.4f}, FLARES[] = {0, 0.12f, 0.22f, 0.35f}, CORNERS[] = {0, 0.18f, 0.32f, 0.5f};
    static const float SPLITS[] = {0, 1.5f, 3, 5}, GRAINS[] = {0, 0.035f, 0.065f, 0.1f}, STEPS[] = {0, 0.02f, 0.035f, 0.05f};
    const auto level = [](int i) { return std::clamp(i, 0, 3); };
    const auto step = [](int i) { return (float)std::clamp(i, -3, 3); };
    Values v{};
    v.bloom = GLOWS[level(l.bloom)], v.flare = FLARES[level(l.flare)];
    v.crt = (float)l.crt, v.vignette = std::max(l.crt ? 0.28f : 0, CORNERS[level(l.vignette)]);
    v.chroma = SPLITS[level(l.chroma)] * (float)height / 1080, v.grain = GRAINS[level(l.grain)], v.deband = STEPS[level(l.deband)];
    v.seed = (float)(seed++ & 1023);
    v.brightness = step(l.brightness) * 0.08f, v.contrast = step(l.contrast) * 0.08f, v.saturation = step(l.saturation) * 0.15f, v.gamma = 1 + step(l.gamma) * 0.08f;
    static const float BALANCES[][4] = {{1, 1, 1, 0}, {1, 1, 1, 0}, {1.06f, 1.01f, 0.92f, 0}, {0.93f, 1, 1.07f, 0}, {1.03f, 1, 0.97f, 0.6f}};
    const int style = std::clamp(l.colour, 0, 4);
    memcpy(v.balance, BALANCES[style], sizeof v.balance);
    static const float WARM[] = {0.15f, 0.02f, -0.25f};         // the other ports' Warmth, 20 % a step
    for (int i = 0; i < 3; i++) v.balance[i] *= 1 + step(l.warmth) * 0.2f * WARM[i];
    if (style == 1) v.vibrance = 0.35f, v.punch = 0.08f;
    if (style == 4) v.saturation += 0.1f;
    return v;
}
}   // namespace

bool screen_open(SDL_Window *w)
{
    window = w;
    view = SDL_Metal_CreateView(w);
    if (!view) return fprintf(stderr, "[picture] no Metal view: %s\n", SDL_GetError()), false;
    layer = (__bridge CAMetalLayer *)SDL_Metal_GetLayer(view);
    device = MTLCreateSystemDefaultDevice();
    queue = [device newCommandQueue];
    layer.device = device, layer.pixelFormat = FORMAT, layer.framebufferOnly = NO, layer.maximumDrawableCount = 3, layer.opaque = YES;
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    layer.colorspace = space;
    CGColorSpaceRelease(space);
    NSError *why = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:@(PICTURE_SHADERS) options:nil error:&why];
    if (!library) return fprintf(stderr, "[picture] %s\n", why.localizedDescription.UTF8String), false;
    p_scale = pipeline(library, @"whole", @"scale", WORK), p_down = pipeline(library, @"whole", @"down", GLOW), p_up = pipeline(library, @"whole", @"up", GLOW);
    p_soften = pipeline(library, @"whole", @"soften", WORK), p_finish = pipeline(library, @"whole", @"finish", FORMAT), p_box = pipeline(library, @"box_corner", @"box_colour", FORMAT);
    in_flight = dispatch_semaphore_create(IN_FLIGHT);
    return p_scale && p_down && p_up && p_soften && p_finish && p_box;
}
void *screen_device() { return (__bridge void *)device; }
void *screen_queue() { return (__bridge void *)queue; }

void screen_show(const Shown &picture, const Look &look)
{
    @autoreleasepool
    {
        int width = 0, height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        if (width <= 0 || height <= 0) return;
        if ((int)layer.drawableSize.width != width || (int)layer.drawableSize.height != height) layer.drawableSize = CGSizeMake(width, height);
        if (layer.displaySyncEnabled != look.vsync) layer.displaySyncEnabled = look.vsync;

        if (picture.texture) last = (__bridge id<MTLTexture>)picture.texture, last_wide = picture.wide, last_lines = picture.lines;
        else if (picture.pixels && picture.width > 0 && picture.height > 0)
        {
            dispatch_semaphore_wait(in_flight, DISPATCH_TIME_FOREVER);          // one more upload than pictures under way: this one is free
            dispatch_semaphore_signal(in_flight);
            __strong id<MTLTexture> &t = uploads[upload_next];
            upload_next = (upload_next + 1) % (IN_FLIGHT + 1);
            fit(t, picture.width, picture.height, MTLPixelFormatBGRA8Unorm, MTLTextureUsageShaderRead);
            [t replaceRegion:MTLRegionMake2D(0, 0, t.width, t.height) mipmapLevel:0 withBytes:picture.pixels bytesPerRow:t.width * 4];
            last = t, last_wide = picture.wide, last_lines = 0;
        }

        dispatch_semaphore_wait(in_flight, DISPATCH_TIME_FOREVER);
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        if (!drawable)
        {
            dispatch_semaphore_signal(in_flight);
            return;
        }
        id<MTLCommandBuffer> buffer = [queue commandBuffer];
        Place place{};
        Values v{};
        if (last)
        {
            const int lines = last_lines > 0 ? last_lines : (int)last.height;
            place = picture_place(width, height, lines, look.aspect, last_wide);
            v = values_of(look, place.h);
            v.lines = (float)lines;
            fit(scaled, place.w, place.h, WORK);
            Values s{};
            static const float SHARP[] = {0, 0.35f, 0.65f, 1};
            s.mode = (float)look.filter, s.sharpen = SHARP[std::clamp(look.sharpen, 0, 3)];
            pass(buffer, p_scale, last, nil, scaled, s);
            if (look.bloom > 0 || look.flare > 0)
            {
                int n = 0;
                id<MTLTexture> from = last;
                for (int w = (int)last.width, h = (int)last.height; n < 6 && (n == 0 || h > 16); n++)
                {
                    w = (w + 1) / 2, h = (h + 1) / 2;
                    fit(downs[n], w, h, GLOW);
                    Values d{};
                    d.threshold = n ? -1 : 0.55f, d.knee = 0.25f;
                    pass(buffer, p_down, from, nil, downs[n], d);
                    from = downs[n];
                }
                for (int i = n - 2; i >= 0; i--)
                {
                    fit(ups[i], (int)downs[i].width, (int)downs[i].height, GLOW);
                    pass(buffer, p_up, from, downs[i], ups[i], Values{});
                    from = ups[i];
                }
                sizes(v.glow, from);
                v.bloom /= (float)n, v.flare /= (float)n;           // every size adds its part
                glow = from;
            }
            if (look.fxaa) fit(softened, place.w, place.h, WORK), pass(buffer, p_soften, scaled, nil, softened, Values{});
        }
        MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
        d.colorAttachments[0].texture = drawable.texture, d.colorAttachments[0].loadAction = MTLLoadActionClear, d.colorAttachments[0].storeAction = MTLStoreActionStore;
        d.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
        id<MTLRenderCommandEncoder> e = [buffer renderCommandEncoderWithDescriptor:d];
        if (last)
        {
            id<MTLTexture> from = look.fxaa ? softened : scaled;
            sizes(v.from, from);
            [e setViewport:{(double)place.x, (double)place.y, (double)place.w, (double)place.h, 0, 1}];
            [e setRenderPipelineState:p_finish];
            [e setFragmentBytes:&v length:sizeof v atIndex:0];
            [e setFragmentTexture:from atIndex:0];
            [e setFragmentTexture:v.bloom > 0 || v.flare > 0 ? glow : from atIndex:1];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            if (picture.fps) draw_meter(e, picture, place, (float)width, (float)height);
        }
        [e endEncoding];
        overlay_present_metal((__bridge void *)buffer, (__bridge void *)drawable.texture);
        if (picture.shot) write_shot(buffer, drawable.texture, picture.shot);
        if (picture.trace) fprintf(stderr, "present %llu t %.3f id %llu at %.3f\n", picture.trace, CACurrentMediaTime() * 1e3, picture.trace, (double)picture.at / 1e6);
        if (picture.fresh)
            [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
                const double now = shown.presentedTime > 0 ? shown.presentedTime : CACurrentMediaTime();    // no time: a locked screen
                std::lock_guard hold(feedback);
                meter.shown(now);
            }];
        if (picture.at)
        {
            const double asked = (double)picture.at / 1e9;
            const uint64_t trace = picture.trace;
            [drawable addPresentedHandler:^(id<MTLDrawable> shown) {
                if (shown.presentedTime <= 0) return;               // never came
                if (trace) fprintf(stderr, "shown id %llu at %.3f\n", trace, shown.presentedTime * 1e3);
                const double delay = shown.presentedTime - asked;
                std::lock_guard hold(feedback);
                smallest_delay = std::min(smallest_delay, delay);
                came++, came_late += delay > smallest_delay + 0.004;
            }];
            [buffer presentDrawable:drawable atTime:asked];
        }
        else [buffer presentDrawable:drawable];
        dispatch_semaphore_t done = in_flight;
        [buffer addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(done); }];
        [buffer commit];
    }
}

void screen_feedback(unsigned *shown, unsigned *late)
{
    std::lock_guard hold(feedback);
    *shown = came, *late = came_late;
    came = came_late = 0;
}

void screen_close()
{
    if (!in_flight) return;
    for (int i = 0; i < IN_FLIGHT; i++) dispatch_semaphore_wait(in_flight, DISPATCH_TIME_FOREVER);
    for (int i = 0; i < IN_FLIGHT; i++) dispatch_semaphore_signal(in_flight);
    last = nil;
    if (view) SDL_Metal_DestroyView(view);
    view = nullptr, layer = nil;
}
}   // namespace ps1
