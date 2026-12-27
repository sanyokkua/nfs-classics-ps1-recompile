// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Drawing on the card, read back as the console's words: every kind of texture, the four ways to blend, the mask bit,
// reading what was just drawn, movies, and the same at every size, with every filter and with several samples.
#include "../gpu/renderer.h"
#include "check.h"

using namespace ps1;

namespace
{
constexpr uint16_t RED = 31, GREEN = 31 << 5, BLUE = 31 << 10, BIT = 0x8000;
uint32_t xy(int x, int y) { return ((uint32_t)y & 0xFFFF) << 16 | ((uint32_t)x & 0xFFFF); }

struct Bench
{
    std::unique_ptr<Renderer> r;
    std::vector<uint16_t> words;
    void send(std::initializer_list<uint32_t> w) { for (uint32_t one : w) r->commands.gp0(one); }
    void area(int x, int y, int w, int h) { send({0xE3000000u | (uint32_t)x | (uint32_t)y << 10, 0xE4000000u | (uint32_t)(x + w - 1) | (uint32_t)(y + h - 1) << 10}); }
    void upload(int x, int y, int w, int h, const std::vector<uint16_t> &p)
    {
        send({0xA0000000, xy(x, y), xy(w, h)});
        for (size_t i = 0; i < p.size(); i += 2) send({p[i] | (uint32_t)(i + 1 < p.size() ? p[i + 1] : 0) << 16});
    }
    void look() { r->read(words); }
    uint16_t at(int x, int y) const { return words[(size_t)y * VRAM_W + (size_t)x]; }
};
}   // namespace

int main()
{
    @autoreleasepool
    {
        Bench b;
        std::string error;
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        b.r = Renderer::create(device, [device newCommandQueue], &error);
        CHECK(b.r);
        if (!b.r) return printf("%s\n", error.c_str()), done("renderer");

        for (int scale : {1, 3, 4, 8})
            for (int samples : {1, 2, 4})
                for (int filter : {0, 1, 2, 3})
                {
                    if (filter && scale == 3) continue;
                    const int before = faults;
                    b.r->set({scale, samples, (Filter)filter, false, true});
                    b.look();                   // the new size begins black
                    b.send({0xE6000000, 0xE2000000, 0xE5000000, 0xE1000000});
                    b.area(0, 0, 320, 240);
                    b.send({0x02000000, xy(0, 0), xy(1024, 511)});
                    // A flat rectangle ends where it should, the fill rounds to 16 pixels, the drawing area cuts
                    b.send({0x020000F8, xy(16, 16), xy(17, 4), 0x6000F800, xy(3, 5), xy(7, 9), 0x60F80000, xy(310, 230), xy(50, 50)});
                    b.look();
                    CHECK(b.at(16, 16) == RED && b.at(47, 19) == RED && b.at(48, 16) == 0 && b.at(16, 20) == 0);
                    CHECK(b.at(3, 5) == GREEN && b.at(9, 13) == GREEN && b.at(2, 5) == 0 && b.at(10, 5) == 0 && b.at(3, 4) == 0 && b.at(3, 14) == 0);
                    CHECK(b.at(310, 230) == BLUE && b.at(319, 239) == BLUE && b.at(320, 239) == 0 && b.at(319, 240) == 0);

                    // 4, 8 and 15 bits: one texel for one pixel; 0 is not there; a palette of its own
                    std::vector<uint16_t> palette(16);
                    for (int i = 1; i < 16; i++) palette[(size_t)i] = (uint16_t)(i | i << 5);
                    palette[7] = BIT;           // black that is there
                    b.upload(640, 256, 4, 4, std::vector<uint16_t>(16, 0x3333));                 // flat, so that filters change nothing
                    b.upload(640, 300, 4, 1, {0x7777, 0x7777, 0x7777, 0x7777});
                    b.upload(0, 500, 16, 1, palette);
                    b.send({0x65000000, xy(100, 100), (uint32_t)(500 << 6) << 16, xy(16, 4)});    // page 0: nothing there, nothing drawn
                    b.send({0xE100001A, 0x65000000, xy(120, 100), (uint32_t)(500 << 6) << 16, xy(16, 4)});
                    b.send({0x65000000, xy(120, 110), (uint32_t)(500 << 6) << 16 | 44 << 8, xy(16, 1)});
                    b.send({0x64404040, xy(120, 120), (uint32_t)(500 << 6) << 16, xy(16, 4)});    // half as bright
                    b.look();
                    CHECK(b.at(100, 100) == 0 && b.at(120, 100) == palette[3] && b.at(135, 103) == palette[3] && b.at(136, 103) == 0 && b.at(119, 100) == 0);
                    CHECK(b.at(120, 110) == BIT && b.at(121, 120) == (1 | 1 << 5));

                    // The four ways to blend, on 20 with 9; a texel without its highest bit covers
                    for (uint32_t mode = 0; mode < 4; mode++)
                    {
                        const int x = 200 + (int)mode * 8;
                        b.send({0x600000A0, xy(x, 100), xy(4, 4), 0xE1000000 | mode << 5, 0x62000048, xy(x, 100), xy(4, 2)});
                    }
                    b.upload(704, 0, 2, 1, {(uint16_t)(9 | BIT), (uint16_t)(9 | BIT)});
                    b.upload(704, 8, 2, 1, {9, 9});
                    b.send({0x600000A0, xy(240, 100), xy(8, 8), 0xE100010B | 1 << 5, 0x67000000, xy(240, 100), 0, xy(2, 1), 0x67000000, xy(240, 101), 8 << 8, xy(2, 1)});
                    b.look();
                    CHECK(b.at(200, 100) == 14 && b.at(208, 100) == 29 && b.at(216, 100) == 11 && b.at(224, 100) == 22 && b.at(200, 102) == 20);
                    CHECK(b.at(240, 100) == (29 | BIT) && b.at(240, 101) == 9 && b.at(242, 100) == 20);

                    // The mask bit: set by the first, respected by the second; an upload respects it too
                    b.send({0xE6000001, 0x600000F8, xy(60, 60), xy(4, 4), 0xE6000002, 0x6000F800, xy(58, 60), xy(8, 4)});
                    b.upload(60, 61, 2, 1, {BLUE, BLUE});
                    b.send({0xE6000000});
                    b.look();
                    CHECK(b.at(60, 60) == (RED | BIT) && b.at(59, 60) == GREEN && b.at(64, 60) == GREEN && b.at(60, 61) == (RED | BIT));

                    // Draw, read it as a texture, draw over it, copy it: each sees what came before it
                    b.send({0x6000F800, xy(0, 200), xy(16, 16), 0xE1000100, 0x65000000, xy(40, 200), 200 << 8, xy(8, 8), 0x600000F8, xy(0, 200), xy(16, 16),
                            0x80000000, xy(0, 200), xy(400, 300), xy(8, 8), 0x80000000, xy(40, 200), xy(1020, 300), xy(8, 8)});
                    b.look();
                    CHECK(b.at(40, 200) == GREEN && b.at(47, 207) == GREEN && b.at(48, 200) == 0 && b.at(400, 300) == RED && b.at(407, 307) == RED && b.at(408, 300) == 0);
                    CHECK(b.at(1020, 300) == GREEN && b.at(1023, 307) == GREEN && b.at(3, 300) == GREEN && b.at(4, 300) == 0);

                    // A line: both ends, nothing beside it
                    b.send({0x400000F8, xy(270, 10), xy(280, 10), 0x400000F8, xy(270, 30), xy(270, 20)});
                    b.look();
                    CHECK(b.at(270, 10) == RED && b.at(280, 10) == RED && b.at(281, 10) == 0 && b.at(275, 11) == 0 && b.at(270, 20) == RED && b.at(270, 30) == RED && b.at(270, 31) == 0);
                    if (faults != before) printf("  at %dx, %d samples, filter %d\n", scale, samples, filter);
                }

        // Exact texels: a mirrored quad, and a texture window, at every size
        for (int scale : {1, 2, 4, 8})
        {
            b.r->set({scale, 1, NEAREST, false, true});
            b.look();
            b.area(0, 0, 320, 240);
            std::vector<uint16_t> ramp(16);
            for (size_t i = 0; i < 16; i++) ramp[i] = (uint16_t)(i + 1);
            for (int y = 0; y < 4; y++) b.upload(640, y, 16, 1, ramp);
            b.send({0xE100010A, 0x2D000000, xy(10, 10), 15, xy(25, 10), 0x010A0000, xy(10, 14), 15 | 4 << 8, xy(25, 14), 4 << 8});
            b.send({0xE2000001 | 1 << 10, 0x65000000, xy(50, 10), 0, xy(16, 2), 0xE2000000});
            b.look();
            bool mirrored = true, window = true;
            for (int i = 0; i < 15; i++) mirrored &= b.at(10 + i, 11) == 16 - i;
            for (int i = 0; i < 16; i++) window &= b.at(50 + i, 10) == (i & 7) + 9;
            CHECK(mirrored);
            CHECK(window);
            if (!mirrored) for (int i = 0; i < 15; i++) printf("%d ", b.at(10 + i, 11));
        }

        // Lines every way, at every size: one pixel for each step along the longer way, both ends, no gap
        for (int scale : {1, 2, 3, 5, 8})
        {
            b.r->set({scale, 1, NEAREST, false, true});
            b.look();
            b.area(0, 0, 640, 480);
            const int ways[16][2] = {{12, 0}, {12, 5}, {12, 12}, {5, 12}, {0, 12}, {-5, 12}, {-12, 12}, {-12, 5}, {-12, 0}, {-12, -5}, {-12, -12}, {-5, -12}, {0, -12}, {5, -12}, {12, -12}, {12, -5}};
            for (int i = 0; i < 16; i++) b.send({0x400000F8, xy(20 + i * 30, 40), xy(20 + i * 30 + ways[i][0], 40 + ways[i][1])});
            if (scale == 1)                             // each step where the console puts it: the nearest, halves as in its own sum
            {
                b.send({0x400000F8, xy(100, 200), xy(108, 204), 0x400000F8, xy(120, 204), xy(128, 200), 0x400000F8, xy(140, 200), xy(144, 208)});
                b.look();
                const int down[9] = {0, 1, 1, 2, 2, 3, 3, 4, 4}, up[9] = {4, 3, 3, 2, 2, 1, 1, 0, 0}, right[9] = {0, 0, 1, 1, 2, 2, 3, 3, 4};
                bool all = true;
                for (int k = 0; k < 9; k++) all &= b.at(100 + k, 200 + down[k]) == RED && b.at(120 + k, 200 + up[k]) == RED && b.at(140 + right[k], 200 + k) == RED;
                CHECK(all);
            }
            // A line of many parts: a closed box, no corner missing
            b.send({0x480000F8, xy(20, 80), xy(40, 80), xy(40, 95), xy(20, 95), xy(20, 80), 0x55555555});
            b.look();
            for (int i = 0; i < 16; i++)
            {
                const int dx = ways[i][0], dy = ways[i][1];
                const bool flat = abs(dx) > abs(dy);
                // Read at a pixel's first corner: a larger line may pass beside that of a sloping line's end, never further
                const auto near = [&](int x, int y)
                {
                    const int far = scale > 1 && dx && dy;
                    bool any = false;
                    for (int j = -far; j <= far; j++) any |= (flat ? b.at(x, y + j) : b.at(x + j, y)) == RED;
                    return any;
                };
                const bool ends = near(20 + i * 30, 40) && near(20 + i * 30 + dx, 40 + dy);
                bool steps = true;
                int all = 0;
                for (int k = -15; k <= 15; k++)
                {
                    int here = 0;
                    for (int j = -14; j <= 14; j++) here += (flat ? b.at(20 + i * 30 + k, 40 + j) : b.at(20 + i * 30 + j, 40 + k)) == RED;
                    const int to = flat ? dx : dy;
                    steps &= here == (k >= std::min(0, to) && k <= std::max(0, to));
                    all += here;
                }
                CHECK(ends);
                CHECK(steps && all == 13);
                if (!ends || !steps) printf("  line %d,%d at %dx: %d pixels, ends %d\n", dx, dy, scale, all, ends);
            }
            bool box = true;
            for (int x = 20; x <= 40; x++) box &= b.at(x, 80) == RED && b.at(x, 95) == RED;
            for (int y = 80; y <= 95; y++) box &= b.at(20, y) == RED && b.at(40, y) == RED;
            CHECK(box && b.at(41, 80) == 0 && b.at(19, 95) == 0 && b.at(30, 88) == 0);
        }

        // Sprites side by side, cut from one sheet: no filter lets a neighbour's colour in, none leaves a gap
        for (int scale : {1, 3, 5, 8})
            for (Filter filter : {NEAREST, BILINEAR, JINC, EDGES})
            {
                b.r->set({scale, 1, filter, false, true});
                b.look();
                b.area(0, 0, 320, 240);
                for (int y = 0; y < 16; y++) b.upload(640, y, 24, 1, std::vector<uint16_t>(24, BLUE));
                for (int y = 4; y < 12; y++) b.upload(648, y, 8, 1, std::vector<uint16_t>(8, RED));
                b.send({0xE100010A, 0x02000000, xy(0, 0), xy(320, 240)});
                for (int i = 0; i < 3; i++) b.send({0x65000000, xy(33 + i * 8, 21), 8 | 4 << 8, xy(8, 8)});
                b.look();
                bool clean = true;
                for (int y = 21; y < 29; y++) for (int x = 33; x < 57; x++) clean &= b.at(x, y) == RED;
                CHECK(clean);
                CHECK(b.at(32, 24) == 0 && b.at(57, 24) == 0 && b.at(40, 20) == 0 && b.at(40, 29) == 0);
                if (!clean) printf("  sprites at %dx, filter %d\n", scale, filter);
            }

        // A filter that swings a little below an even colour beside a bright line must not make it a level darker
        b.r->set({4, 1, JINC, false, true});
        b.look();
        b.area(0, 0, 320, 240);
        for (int y = 0; y < 16; y++) b.upload(640, y, 4, 1, {0x1111, 0x1111, 0x1112, 0x1111});         // 4 bits: column 8 is bright
        b.upload(640, 20, 4, 1, {0, 16, RED, 0});
        b.send({0xE100000A, 0x02000000, xy(0, 0), xy(320, 240)});
        b.send({0x2D000000, xy(0, 0), (20u << 6 | 40) << 16, xy(64, 0), 16 | 0x000Au << 16, xy(0, 64), 16 << 8, xy(64, 64), 16 | 16 << 8});
        b.look();
        bool even = true;
        for (int x = 4; x < 28; x++) even &= (b.at(x, 32) & 31) == 16;
        CHECK(even);

        // Several samples: an edge is soft, a blend over it counts once for each sample
        b.r->set({1, 4, NEAREST, true, true});
        b.look();
        b.area(0, 0, 320, 240);
        b.send({0x02000000, xy(0, 0), xy(320, 240), 0x200000F8, xy(0, 0), xy(64, 0), xy(0, 32)});
        b.look();
        int soft = 0;
        for (int x = 0; x < 64; x++) soft += (b.at(x, 10) & 31) > 0 && (b.at(x, 10) & 31) < 31;
        CHECK(soft >= 1 && soft <= 3);
        const std::vector<uint16_t> once = b.words;
        b.send({0xE1000020, 0x62000000, xy(0, 0), xy(64, 32)});         // adds nothing
        b.send({0x02000000, xy(0, 100), xy(64, 32), 0x200000F8, xy(0, 100), xy(64, 100), xy(0, 132), 0x62000000, xy(0, 100), xy(64, 32)});
        b.look();
        bool same = true;
        for (int y = 0; y < 32; y++) for (int x = 0; x < 64; x++) same &= b.at(x, y) == once[(size_t)y * VRAM_W + (size_t)x] && b.at(x, y + 100) == b.at(x, y);
        CHECK(same);

        // A movie's picture: three bytes a pixel; and an ordinary one
        const auto picture = [&](std::initializer_list<uint32_t> display)
        {
            for (uint32_t w : display) b.r->commands.gp1(w);
            b.r->field_end();
            id<MTLTexture> t = b.r->newest().texture;
            std::vector<uint8_t> out(t.width * t.height * 4);
            id<MTLBuffer> to = [device newBufferWithLength:out.size() options:MTLResourceStorageModeShared];
            id<MTLCommandQueue> queue = [device newCommandQueue];
            b.look();                           // done by now
            id<MTLCommandBuffer> c = [queue commandBuffer];
            id<MTLBlitCommandEncoder> e = [c blitCommandEncoder];
            [e copyFromTexture:t sourceSlice:0 sourceLevel:0 sourceOrigin:{0, 0, 0} sourceSize:{t.width, t.height, 1} toBuffer:to destinationOffset:0
                destinationBytesPerRow:t.width * 4 destinationBytesPerImage:out.size()];
            [e endEncoding], [c commit], [c waitUntilCompleted];
            memcpy(out.data(), to.contents, out.size());
            return out;
        };
        for (int scale : {1, 4})
        {
            b.r->set({scale, 1, NEAREST, false, true});
            b.look();
            b.upload(0, 0, 4, 1, {0x2211, 0x4433, 0x6655, 0x8877});
            std::vector<uint8_t> p = picture({0x03000000, 0x05000000, 0x06C60260, 0x07040010, 0x08000011});
            CHECK(p.size() == 320 * 240 * 4 && p[0] == 0x11 && p[1] == 0x22 && p[2] == 0x33 && p[4] == 0x44 && p[5] == 0x55 && p[6] == 0x66 && p[8] == 0x77 && p[9] == 0x88);
            b.upload(0, 0, 2, 1, {RED, (uint16_t)(16 << 5)});
            p = picture({0x08000001});
            CHECK(p.size() == (size_t)(320 * 240 * 4 * scale * scale) && p[0] == 255 && p[1] == 0 && p[(size_t)scale * 4 + 1] == 132);
            const uint64_t number = b.r->newest().number;
            b.r->commands.gp1(0x03000001);
            b.r->field_end();
            CHECK(b.r->newest().number == number);                      // switched off: the last picture stays
        }
    }
    return done("renderer");
}
