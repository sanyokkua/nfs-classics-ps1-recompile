// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "shaders.h"

namespace ps1
{
namespace
{
constexpr int IN_FLIGHT = 3, PICTURES = 4;
constexpr MTLPixelFormat FORMAT = MTLPixelFormatRGBA8Unorm;
constexpr int SAMPLES[] = {1, 2, 4};

struct View { int32_t x, y, w, h, scale, exact, deep, unused; };        // as in the shader
struct Shown { int32_t x, y, w, h, scale, deep; };
static_assert(sizeof(Corner) == 28 && sizeof(Primitive) == 64);
}   // namespace

Rect shown_part(const Display &d)
{
    // Times in video clocks and lines; what lies outside the television's picture is not looked at
    const int line = d.pal ? 3406 : 3413, lines = d.pal ? 314 : 263;
    const int left = d.pal ? 487 : 488, right = d.pal ? 3282 : 3288, top = d.pal ? 20 : 16, bottom = d.pal ? 308 : 256;
    const int x1 = std::min(d.x1, line) / d.divider * d.divider, x2 = std::min(d.x2, line) / d.divider * d.divider;
    const int y1 = std::min(d.y1, lines), y2 = std::min(d.y2, lines), tall = d.tall ? 1 : 0;
    if (d.off || x2 <= x1 || y2 <= y1) return {};
    const int wide = (x2 - x1) / d.divider, seen = (std::clamp(x2, left, right) - std::clamp(x1, left, right)) / d.divider;
    int w = wide == 1 ? 4 : (wide + 2) & ~3, x = d.x;
    if (x1 < left)
    {
        const int skipped = (left - x1) / d.divider;
        x += skipped, w -= std::min(w, skipped);
    }
    w = std::min(w, seen);
    const int from = std::max(y1, top), to = std::min(y2, bottom);
    if (w <= 0 || to <= from) return {};
    return {x & (VRAM_W - 1), (d.y + ((from - y1) << tall)) & (VRAM_H - 1), w, (to - from) << tall};
}

struct Renderer::Card
{
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLRenderPipelineState> pipelines[3][FILTERS] = {};
    id<MTLComputePipelineState> show = nil, keep_words = nil;
    id<MTLTexture> memory = nil, words = nil, work = nil, samples = nil;             // words: the memory one for one; work: one pass draws here
    id<MTLTexture> ring[PICTURES] = {};
    id<MTLBuffer> buffers[IN_FLIGHT][3] = {};   // corners, primitives, uploaded pixels
    dispatch_semaphore_t free = dispatch_semaphore_create(IN_FLIGHT);
    int slot = 0, next = 0;
    uint64_t count = 0;

    id<MTLBuffer> fill(int kind, const void *data, size_t size)
    {
        __strong id<MTLBuffer> &b = buffers[slot][kind];
        if (!b || b.length < size) b = [device newBufferWithLength:std::max<size_t>(size * 2, 1 << 16) options:MTLResourceStorageModeShared];
        if (size) memcpy(b.contents, data, size);
        return b;
    }
    id<MTLTexture> texture(int w, int h, MTLTextureUsage usage, MTLPixelFormat format = FORMAT)
    {
        MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
        d.storageMode = MTLStorageModePrivate, d.usage = usage;
        return [device newTextureWithDescriptor:d];
    }
};

Renderer::Renderer(id<MTLDevice> device, id<MTLCommandQueue> queue) : commands(list), card(new Card)
{
    card->device = device, card->queue = queue;
}
Renderer::~Renderer()
{
    // Its buffers may still be in use
    for (int i = 0; i < IN_FLIGHT; i++) dispatch_semaphore_wait(card->free, DISPATCH_TIME_FOREVER);
    for (int i = 0; i < IN_FLIGHT; i++) dispatch_semaphore_signal(card->free);
}

std::unique_ptr<Renderer> Renderer::create(id<MTLDevice> device, id<MTLCommandQueue> queue, std::string *error)
{
    if (![device supportsFamily:MTLGPUFamilyApple7])
    {
        if (error) *error = "needs an Apple graphics chip";
        return nullptr;
    }
    std::unique_ptr<Renderer> r(new Renderer(device, queue));
    if (!r->make_pipelines(error)) return nullptr;
    r->now.scale = 0;                           // the first apply() makes the memory
    r->apply();
    return r;
}

bool Renderer::make_pipelines(std::string *error)
{
    NSError *why = nil;
    const auto failed = [&] { if (error) *error = why.localizedDescription.UTF8String ?: "unknown"; return false; };
    id<MTLLibrary> library = [card->device newLibraryWithSource:@(SHADERS) options:nil error:&why];
    if (!library) return failed();
    card->show = [card->device newComputePipelineStateWithFunction:[library newFunctionWithName:@"show"] error:&why];
    if (!card->show) return failed();
    card->keep_words = [card->device newComputePipelineStateWithFunction:[library newFunctionWithName:@"keep_words"] error:&why];
    if (!card->keep_words) return failed();
    for (int filter = 0; filter < FILTERS; filter++)
    {
        MTLFunctionConstantValues *constants = [MTLFunctionConstantValues new];
        [constants setConstantValue:&filter type:MTLDataTypeInt atIndex:0];
        id<MTLFunction> pixel = [library newFunctionWithName:@"pixel" constantValues:constants error:&why];
        if (!pixel) return failed();
        for (int s = 0; s < 3; s++)
        {
            MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [library newFunctionWithName:@"corner"], d.fragmentFunction = pixel;
            d.colorAttachments[0].pixelFormat = FORMAT, d.rasterSampleCount = (NSUInteger)SAMPLES[s];
            card->pipelines[s][filter] = [card->device newRenderPipelineStateWithDescriptor:d error:&why];
            if (!card->pipelines[s][filter]) return failed();
        }
    }
    return true;
}

void Renderer::set(const Settings &s)
{
    std::lock_guard hold(lock);
    wanted = s;
    wanted.scale = std::clamp(s.scale, 1, 8), wanted.samples = s.samples >= 4 ? 4 : s.samples >= 2 ? 2 : 1;
}
Settings Renderer::settings() const { std::lock_guard hold(lock); return wanted; }
Picture Renderer::newest() const { std::lock_guard hold(lock); return pictures[0]; }
Picture Renderer::numbered(uint64_t n) const { std::lock_guard hold(lock); return n && pictures[1].texture && pictures[1].number == n ? pictures[1] : pictures[0]; }

void Renderer::apply()
{
    const Settings next = settings();
    if (next == now) return;
    const bool size = next.scale != now.scale;
    if (size || next.samples != now.samples) card->work = card->samples = nil;
    now = next;
    list.options = {now.scale == 1 && now.samples == 1, now.filter != NEAREST || now.scale > 1 || now.samples > 1, now.precise};
    if (!size) return;
    card->memory = card->texture(VRAM_W * now.scale, VRAM_H * now.scale, MTLTextureUsageShaderRead);
    if (!card->words) card->words = card->texture(VRAM_W, VRAM_H, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite, MTLPixelFormatR16Uint);
    restore();
}

void Renderer::restore()
{
    static const std::vector<uint16_t> BLACK((size_t)VRAM_W * VRAM_H);
    const uint16_t *words = memory ? memory() : nullptr;
    list.upload(DrawState{}, {0, 0, VRAM_W, VRAM_H}, words ? words : BLACK.data());
}

void Renderer::make_work(int w, int h)
{
    if (card->work && (int)card->work.width >= w && (int)card->work.height >= h) return;
    if (card->work) w = std::max(w, (int)card->work.width), h = std::max(h, (int)card->work.height);
    card->work = card->texture(w, h, MTLTextureUsageRenderTarget);
    card->samples = nil;
    if (now.samples == 1) return;
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:FORMAT width:(NSUInteger)w height:(NSUInteger)h mipmapped:NO];
    d.textureType = MTLTextureType2DMultisample, d.sampleCount = (NSUInteger)now.samples;
    d.storageMode = MTLStorageModeMemoryless, d.usage = MTLTextureUsageRenderTarget;
    card->samples = [card->device newTextureWithDescriptor:d];
}

void Renderer::draw(id<MTLCommandBuffer> buffer)
{
    list.finish();
    if (list.passes.empty()) return;
    id<MTLBuffer> corners = card->fill(0, list.corners.data(), list.corners.size() * sizeof(Corner));
    id<MTLBuffer> primitives = card->fill(1, list.primitives.data(), list.primitives.size() * sizeof(Primitive));
    id<MTLBuffer> pixels = card->fill(2, list.pixels.data(), list.pixels.size() * sizeof(uint16_t));
    int w = 0, h = 0;
    for (const Pass &p : list.passes) w = std::max(w, p.area.w), h = std::max(h, p.area.h);
    const int s = now.scale;
    make_work(w * s, h * s);
    id<MTLRenderPipelineState> pipeline = card->pipelines[now.samples == 4 ? 2 : now.samples - 1][now.filter];
    for (const Pass &p : list.passes)
    {
        MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
        d.colorAttachments[0].texture = card->samples ?: card->work;
        d.colorAttachments[0].resolveTexture = card->samples ? card->work : nil;
        d.colorAttachments[0].loadAction = MTLLoadActionDontCare;
        d.colorAttachments[0].storeAction = card->samples ? MTLStoreActionMultisampleResolve : MTLStoreActionStore;
        d.renderTargetWidth = (NSUInteger)(p.area.w * s), d.renderTargetHeight = (NSUInteger)(p.area.h * s);
        id<MTLRenderCommandEncoder> e = [buffer renderCommandEncoderWithDescriptor:d];
        const View view{p.area.x * s, p.area.y * s, p.area.w * s, p.area.h * s, s, list.options.exact, now.full_colour, 0};
        [e setRenderPipelineState:pipeline];
        [e setViewport:{0, 0, (double)view.w, (double)view.h, 0, 1}];
        [e setVertexBuffer:corners offset:0 atIndex:0];
        [e setVertexBytes:&view length:sizeof view atIndex:1];
        [e setFragmentBuffer:primitives offset:0 atIndex:0];
        [e setFragmentBytes:&view length:sizeof view atIndex:1];
        [e setFragmentBuffer:pixels offset:0 atIndex:2];
        [e setFragmentTexture:card->memory atIndex:0];
        [e setFragmentTexture:card->words atIndex:1];
        if (!p.covered) [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:p.load vertexCount:6];
        for (const Run &r : p.runs)
        {
            const int x0 = std::clamp((int)std::floor(r.clip_left * s) - view.x, 0, view.w), x1 = std::clamp((int)std::ceil(r.clip_right * s) - view.x, 0, view.w);
            const int y0 = std::clamp(r.clip.y * s - view.y, 0, view.h), y1 = std::clamp(r.clip.bottom() * s - view.y, 0, view.h);
            if (x1 <= x0 || y1 <= y0 || !r.count) continue;
            [e setScissorRect:{(NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0)}];
            [e drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:r.first vertexCount:r.count];
        }
        [e endEncoding];
        if (p.drawn.empty()) continue;
        id<MTLBlitCommandEncoder> back = [buffer blitCommandEncoder];
        [back copyFromTexture:card->work sourceSlice:0 sourceLevel:0
                 sourceOrigin:{(NSUInteger)((p.drawn.x - p.area.x) * s), (NSUInteger)((p.drawn.y - p.area.y) * s), 0}
                   sourceSize:{(NSUInteger)(p.drawn.w * s), (NSUInteger)(p.drawn.h * s), 1}
                    toTexture:card->memory destinationSlice:0 destinationLevel:0
            destinationOrigin:{(NSUInteger)(p.drawn.x * s), (NSUInteger)(p.drawn.y * s), 0}];
        [back endEncoding];
        const int32_t part[4] = {p.drawn.x, p.drawn.y, s, 0};
        id<MTLComputeCommandEncoder> keep = [buffer computeCommandEncoder];
        [keep setComputePipelineState:card->keep_words];
        [keep setBytes:part length:sizeof part atIndex:0];
        [keep setTexture:card->memory atIndex:0];
        [keep setTexture:card->words atIndex:1];
        [keep dispatchThreads:{(NSUInteger)p.drawn.w, (NSUInteger)p.drawn.h, 1} threadsPerThreadgroup:{32, 32, 1}];
        [keep endEncoding];
    }
}

id<MTLTexture> Renderer::show(id<MTLCommandBuffer> buffer)
{
    const Rect part = shown_part(commands.display());
    if (part.empty()) return nil;               // the last picture stays
    const bool deep = commands.display().deep;
    const int s = deep ? 1 : now.scale;
    __strong id<MTLTexture> &out = card->ring[card->next];
    if (!out || (int)out.width != part.w * s || (int)out.height != part.h * s)
        out = card->texture(part.w * s, part.h * s, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
    card->next = (card->next + 1) % PICTURES;
    const Shown shown{part.x, part.y, part.w, part.h, now.scale, deep};
    id<MTLComputeCommandEncoder> e = [buffer computeCommandEncoder];
    [e setComputePipelineState:card->show];
    [e setBytes:&shown length:sizeof shown atIndex:0];
    [e setTexture:card->memory atIndex:0];
    [e setTexture:out atIndex:1];
    [e dispatchThreads:{out.width, out.height, 1} threadsPerThreadgroup:{32, 32, 1}];
    [e endEncoding];
    return out;
}

void Renderer::field_end()
{
    @autoreleasepool
    {
        const auto before = std::chrono::steady_clock::now();
        dispatch_semaphore_wait(card->free, DISPATCH_TIME_FOREVER);
        behind = std::chrono::steady_clock::now() - before > std::chrono::milliseconds(2);
        id<MTLCommandBuffer> buffer = [card->queue commandBuffer];
        list.shown_width = shown_part(commands.display()).w;
        draw(buffer);
        id<MTLTexture> picture = show(buffer);
        dispatch_semaphore_t free = card->free;
        [buffer addCompletedHandler:^(id<MTLCommandBuffer>) { dispatch_semaphore_signal(free); }];
        [buffer commit];
        if (picture)                            // others see it only now: what they make of it stands behind it in the queue
        {
            std::lock_guard hold(lock);
            pictures[1] = pictures[0];
            pictures[0] = {picture, ++card->count};
        }
        card->slot = (card->slot + 1) % IN_FLIGHT;
        list.clear();
        list.precise.next_field();
        apply();
    }
}

void Renderer::read(std::vector<uint16_t> &words)
{
    @autoreleasepool
    {
        field_end();
        const NSUInteger s = (NSUInteger)now.scale, row = VRAM_W * s * 4;
        id<MTLBuffer> out = [card->device newBufferWithLength:row * VRAM_H * s options:MTLResourceStorageModeShared];
        id<MTLCommandBuffer> buffer = [card->queue commandBuffer];
        id<MTLBlitCommandEncoder> e = [buffer blitCommandEncoder];
        [e copyFromTexture:card->memory sourceSlice:0 sourceLevel:0 sourceOrigin:{0, 0, 0} sourceSize:{VRAM_W * s, VRAM_H * s, 1}
                  toBuffer:out destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row * VRAM_H * s];
        [e endEncoding];
        [buffer commit];
        [buffer waitUntilCompleted];
        const uint8_t *p = (const uint8_t *)out.contents;
        words.resize((size_t)VRAM_W * VRAM_H);
        for (size_t y = 0; y < VRAM_H; y++)
            for (size_t x = 0; x < VRAM_W; x++)
            {
                const uint8_t *c = p + y * s * row + x * s * 4;
                words[y * VRAM_W + x] = (uint16_t)(c[0] >> 3 | (c[1] >> 3) << 5 | (c[2] >> 3) << 10 | (c[3] > 127 ? 0x8000 : 0));
            }
    }
}
}   // namespace ps1
