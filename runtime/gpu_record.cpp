// SPDX-License-Identifier: MIT
#include "gpu_record.h"

#include <cstdlib>
#include <memory>

#include "ps1/gpu/recording.h"

static HwGpuShadow next;
static std::unique_ptr<ps1::Recorder> recorder;

const HwGpuShadow *gpu_record(const HwGpuShadow *inner)
{
    const std::string what = getenv("NFSC_GPU_RECORD") ? getenv("NFSC_GPU_RECORD") : "";
    const size_t b = what.rfind(':'), a = b == std::string::npos || !b ? b : what.rfind(':', b - 1);
    if (a == std::string::npos || a == b) return inner;
    next = inner ? *inner : HwGpuShadow{};
    recorder = std::make_unique<ps1::Recorder>(what.substr(0, a), atol(&what[a + 1]), atol(&what[b + 1]), hw_gpu_vram);
    static HwGpuShadow shadow;
    shadow = next;
    shadow.write = [](int port, uint32_t value, uint32_t address)
    {
        if (port) recorder->gp1(value);
        else recorder->gp0(value, address, address == ~0u ? 0 : hw_hud_marked(address));
        if (next.write) next.write(port, value, address);
    };
    shadow.field_end = []
    {
        const int16_t *ranges;
        const int n = hw_hud_keep(&ranges);
        recorder->field_end({ranges, ranges + 2 * n});
        if (next.field_end) next.field_end();
    };
    shadow.precise_vertex = [](uint32_t word, float x, float y, float w)
    {
        recorder->point(word, x, y, w);
        if (next.precise_vertex) next.precise_vertex(word, x, y, w);
    };
    if (!inner) shadow.precise_wanted = [] { return 1; };
    return &shadow;
}
