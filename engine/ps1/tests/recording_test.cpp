// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// A recording begins between two commands with the state so far, and ends with the memory after its last field.
#include <cstdlib>
#include <unistd.h>

#include "../gpu/recording.h"
#include "check.h"

using namespace ps1;

int main()
{
    char path[] = "/tmp/ps1_recording_XXXXXX";
    close(mkstemp(path));
    std::vector<uint16_t> memory((size_t)VRAM_W * VRAM_H, 7);
    {
        Recorder r(path, 2, 4, [&] { return memory.data(); });
        r.gp1(0x08000001);
        r.gp0(0xE5000123, NO_ADDRESS, 0);
        r.field_end({});
        r.gp0(0x60FFFFFF, 4, 1);                // half a command at the second field's end: it begins at the third
        r.field_end({});
        r.gp0(0, 8, 1), r.gp0(0x00010001, 12, 1);
        r.point(5, 1.5f, 2, 3);
        r.field_end({-4, 4});
        r.gp0(0x60FFFFFF, 4, 1);
        memory[3] = 9;
        r.field_end({-4, 4});
        r.gp0(0, 8, 1);
    }
    Recording got;
    CHECK(got.load(path));
    CHECK(got.before.size() == memory.size() && got.before[3] == 7 && !got.after.empty() && got.after[3] == 9);
    CHECK(got.events.size() == 6);
    if (got.events.size() == 6)
    {
        CHECK(got.events[0].type == Event::GP1 && got.events[0].a == 0x08000001 && got.events[1].a == 0xE5000123);
        CHECK(got.events[2].type == Event::KEEP && !got.events[2].a && got.events[3].b == (uint32_t)-4);
        CHECK(got.events[4].a == 0x60FFFFFF && got.events[4].c == 1 && got.events[5].type == Event::FIELD);
    }
    unlink(path);
    return done("recording");
}
