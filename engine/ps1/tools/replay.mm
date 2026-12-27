// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Draws a recording (gpu/recording.h) again.
//   replay <recording> [--scale N] [--samples N] [--filter N] [--full-colour] [--precise] [--time N] [--out picture.png] [--diff diff.png]
// Prints how the picture memory at the end differs from the console's own, field by field area: only at 1x can it be equal.
// --time N: before that, the recording N times in a row as fast as it goes, and what a field took.
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

#import <CoreGraphics/CoreGraphics.h>
#import <ImageIO/ImageIO.h>

#include "../gpu/recording.h"
#include "../gpu/renderer.h"

using namespace ps1;

static void write_png(const char *path, const uint8_t *rgba, size_t w, size_t h)
{
    CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    CGContextRef context = CGBitmapContextCreate(const_cast<uint8_t *>(rgba), w, h, 8, w * 4, space, (uint32_t)kCGImageAlphaNoneSkipLast);
    CGImageRef image = CGBitmapContextCreateImage(context);
    CFURLRef url = (__bridge_retained CFURLRef)[NSURL fileURLWithPath:@(path)];
    CGImageDestinationRef out = CGImageDestinationCreateWithURL(url, CFSTR("public.png"), 1, nil);
    CGImageDestinationAddImage(out, image, nil);
    if (!CGImageDestinationFinalize(out)) printf("cannot write %s\n", path);
    CFRelease(out), CFRelease(url), CGImageRelease(image), CGContextRelease(context), CGColorSpaceRelease(space);
}

int main(int count, char **args)
{
    @autoreleasepool
    {
        Settings settings;
        const char *out = nullptr, *diff = nullptr;
        int times = 0;
        for (int i = 2; i < count; i++)
        {
            const std::string a = args[i];
            if (a == "--full-colour") settings.full_colour = true;
            else if (a == "--precise") settings.precise = true;
            else if (i + 1 >= count) return printf("what is %s?\n", args[i]), 2;
            else if (a == "--scale") settings.scale = atoi(args[++i]);
            else if (a == "--samples") settings.samples = atoi(args[++i]);
            else if (a == "--filter") settings.filter = (Filter)atoi(args[++i]);
            else if (a == "--time") times = atoi(args[++i]);
            else if (a == "--out") out = args[++i];
            else if (a == "--diff") diff = args[++i];
        }
        Recording recording;
        if (count < 2 || !recording.load(args[1])) return printf("no recording\n"), 2;
        std::string error;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [device newCommandQueue];
        const std::unique_ptr<Renderer> r = Renderer::create(device, queue, &error);
        if (!r) return printf("%s\n", error.c_str()), 1;
        r->set(settings);
        r->field_end();
        int mark = 0, fields = 0;
        size_t passes = 0, corners = 0;
        r->list.mark = [&](uint32_t) { return mark; };
        const auto play = [&]
        {
            r->list.upload(DrawState{}, {0, 0, VRAM_W, VRAM_H}, recording.before.data());
            for (const uint32_t word : {0x03000000u, 0x06C60260u, 0x07040010u, 0x08000001u}) r->commands.gp1(word);      // on, 320 x 240: a game may say so once, long before
            for (const Event &e : recording.events)
                switch (e.type)
                {
                case Event::GP0:
                    if (r->commands.idle()) mark = (int)e.c;
                    r->commands.gp0(e.a, e.b);
                    break;
                case Event::GP1: r->commands.gp1(e.a); break;
                case Event::POINT:
                {
                    float p[3];
                    memcpy(p, &e.b, 12);
                    r->list.precise.record(e.a, p[0], p[1], p[2]);
                    break;
                }
                case Event::FIELD:
                    passes += r->list.passes.size(), corners += r->list.corners.size(), fields++;
                    r->field_end();
                    break;
                case Event::KEEP:
                    if (!e.a) r->list.keep.clear();
                    else r->list.keep.push_back((int16_t)e.b), r->list.keep.push_back((int16_t)e.c);
                    break;
                default: break;
                }
        };
        if (times > 0)
        {
            const auto finished = [&] { id<MTLCommandBuffer> last = [queue commandBuffer]; [last commit]; [last waitUntilCompleted]; };
            play(), finished();                 // the first time makes the textures
            fields = 0;
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < times; i++) play();
            finished();
            printf("%.2f ms a field\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / std::max(fields, 1));
            fields = 0, passes = corners = 0;
        }
        play();
        const ps1::Rect shown = shown_part(r->commands.display());
        std::vector<uint16_t> words;
        r->read(words);
        printf("%d fields, %.1f passes and %.0f corners a field, shown %d,%d %dx%d\n", fields, (double)passes / fields, (double)corners / fields, shown.x, shown.y, shown.w, shown.h);
        if (!recording.after.empty())
        {
            size_t other[3] = {}, far[3] = {}, all[3] = {};     // shown; the rest of the memory; the highest bit alone
            std::vector<uint8_t> picture(words.size() * 4);
            for (size_t i = 0; i < words.size(); i++)
            {
                const int x = (int)(i % VRAM_W), y = (int)(i / VRAM_W), a = words[i], b = recording.after[i];
                const int k = x >= shown.x && x < shown.right() && y >= shown.y && y < shown.bottom() ? 0 : 1;
                int most = 0;
                for (int c = 0; c < 15; c += 5) most = std::max(most, std::abs((a >> c & 31) - (b >> c & 31)));
                all[k]++, other[k] += most > 0, far[k] += most > 1;
                other[2] += (a ^ b) >> 15 && !most;
                for (int c = 0; c < 3; c++) picture[i * 4 + (size_t)c] = (uint8_t)(!most ? (b >> c * 5 & 31) * 3 : c ? std::min(255, most * 24) : 255);
                picture[i * 4 + 3] = 255;
            }
            printf("shown: %zu of %zu differ, %zu by more than one step; elsewhere: %zu, %zu; only the highest bit: %zu\n", other[0], all[0], far[0], other[1], far[1], other[2]);
            if (diff) write_png(diff, picture.data(), VRAM_W, VRAM_H);
        }
        if (id<MTLTexture> t = r->newest().texture; out && t)
        {
            id<MTLBuffer> to = [device newBufferWithLength:t.width * t.height * 4 options:MTLResourceStorageModeShared];
            id<MTLCommandBuffer> c = [queue commandBuffer];
            id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
            [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:{0, 0, 0} sourceSize:{t.width, t.height, 1} toBuffer:to destinationOffset:0
                destinationBytesPerRow:t.width * 4 destinationBytesPerImage:t.width * t.height * 4];
            [e endEncoding], [c commit], [c waitUntilCompleted];
            write_png(out, (const uint8_t *)to.contents, t.width, t.height);
        }
    }
    return 0;
}
