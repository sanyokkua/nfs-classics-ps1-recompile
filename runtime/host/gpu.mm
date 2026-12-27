// SPDX-License-Identifier: MIT
#include "gpu.h"

#include "ps1/gpu/renderer.h"
#include "ps1/host/picture.h"
#include "gpu_record.h"
#include "psx_hw.h"
#include "settings.h"

static std::unique_ptr<ps1::Renderer> renderer;
static std::atomic<bool> software_changed;

void gpu_settings_changed()
{
    if (!renderer) return void(software_changed = true);        // the emulated chip draws: it is the game thread's
    ps1::Settings s;
    s.scale = host_settings.scale, s.samples = host_settings.samples, s.filter = (ps1::Filter)host_settings.texture_filter.load();
    s.full_colour = !host_settings.dither, s.precise = host_settings.precise;
    renderer->set(s);
}

void gpu_software_settings()
{
    if (renderer || !software_changed.exchange(false)) return;
    hw_set_upscale(std::min(host_settings.scale.load(), 4));
    hw_set_dither(host_settings.dither);
}

bool gpu_open()
{
    std::string error;
    renderer = ps1::Renderer::create((__bridge id<MTLDevice>)ps1::screen_device(), (__bridge id<MTLCommandQueue>)ps1::screen_queue(), &error);
    if (!renderer) return fprintf(stderr, "[gpu] %s\n", error.c_str()), false;
    renderer->memory = hw_gpu_vram;
    renderer->list.mark = [](uint32_t address)
    {
        const int mark = hw_hud_marked(address);
        const int16_t *ranges;
        if (const int n = mark ? hw_hud_keep(&ranges) : 0; n || mark) renderer->list.keep.assign(ranges, ranges + 2 * n);
        return mark;
    };
    gpu_settings_changed();
    return true;
}

void gpu_start()
{
    if (!renderer) return;
    static HwGpuShadow shadow = {};
    shadow.write = [](int port, uint32_t value, uint32_t address) { port ? renderer->commands.gp1(value) : renderer->commands.gp0(value, address); };
    shadow.field_end = [] { renderer->field_end(); };
    shadow.set_upscale = [](int) {};
    shadow.set_dither = [](int) {};
    shadow.precise_vertex = [](uint32_t word, float x, float y, float w) { if (host_settings.precise) renderer->list.precise.record(word, x, y, w); };
    shadow.precise_wanted = [] { return host_settings.precise.load(); };
    shadow.busy = [] { return (int)renderer->waited(); };
    hw_set_gpu_shadow(gpu_record(&shadow));
}

void gpu_close() { renderer.reset(); }
uint64_t gpu_published() { return renderer ? renderer->newest().number : 0; }
void *gpu_picture(uint64_t number)
{
    static id<MTLTexture> held;         // the game's thread may let go of it at any time
    held = renderer ? renderer->numbered(number).texture : nil;
    return (__bridge void *)held;
}
