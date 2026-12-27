// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Command words in, drawing out: every kind of command, chains of lines, uploads in odd sizes, and what an unfinished one leaves.
#include <cstring>
#include <string>
#include <vector>

#include "../gpu/gp0.h"
#include "check.h"

using namespace ps1;

namespace
{
struct Seen { std::string kind; DrawState state; std::vector<Vertex> v; Rect where; int x = 0, y = 0; std::vector<uint16_t> pixels; };
struct Notes : Drawing
{
    std::vector<Seen> all;
    void polygon(const DrawState &s, const Vertex *v, int n) override { all.push_back({"polygon", s, {v, v + n}, {}, 0, 0, {}}); }
    void rectangle(const DrawState &s, const Vertex &v, int w, int h) override { all.push_back({"rectangle", s, {v}, {v.x, v.y, w, h}, 0, 0, {}}); }
    void line(const DrawState &s, const Vertex &a, const Vertex &b) override { all.push_back({"line", s, {a, b}, {}, 0, 0, {}}); }
    void fill(const Rect &r, uint8_t, uint8_t, uint8_t) override { all.push_back({"fill", {}, {}, r, 0, 0, {}}); }
    void copy(const DrawState &s, int x, int y, const Rect &r) override { all.push_back({"copy", s, {}, r, x, y, {}}); }
    void upload(const DrawState &s, const Rect &r, const uint16_t *p) override { all.push_back({"upload", s, {}, r, 0, 0, {p, p + r.w * r.h}}); }
};
struct Chip
{
    Notes notes;
    Commands commands{notes};
    void send(std::initializer_list<uint32_t> words) { for (uint32_t w : words) commands.gp0(w); }
    const Seen &last() { return notes.all.back(); }
};
uint32_t xy(int x, int y) { return ((uint32_t)y & 0xFFFF) << 16 | ((uint32_t)x & 0xFFFF); }
}   // namespace

int main()
{
    {
        Chip c;
        c.send({0xE3000000 | 10 | 20 << 10, 0xE4000000 | 329 | 259 << 10, 0xE5000000 | 5 | (0x7FF & -3) << 11, 0xE1000200});
        CHECK(c.commands.state().clip == (Rect{10, 20, 320, 240}));
        c.send({0x30112233, xy(-8, 7), 0x00445566, xy(100, 0), 0x00778899, xy(0, 50)});
        CHECK(c.last().kind == "polygon" && c.last().v.size() == 3);
        CHECK(c.last().v[0].x == -3 && c.last().v[0].y == 4 && c.last().v[0].r == 0x33 && c.last().v[0].b == 0x11);
        CHECK(c.last().v[2].g == 0x88 && c.last().state.dither && c.last().state.gouraud && !c.last().state.textured);
        c.send({0x20FFFFFF, 0, 1, 2});
        CHECK(!c.last().state.dither);          // one colour: never dithered
    }
    {
        Chip c;                                 // a textured quad with its own page, half and half to subtract
        c.send({0xE1000000, 0x2E808080, xy(0, 0), 0x7FC30102, xy(16, 0), uint32_t(5 | 1 << 4 | 2 << 5 | 1 << 7) << 16 | 0x10, xy(0, 16), 0x1000, xy(16, 16), 0x1010});
        const Seen &s = c.last();
        CHECK(s.v.size() == 4 && s.v[0].u == 2 && s.v[0].v == 1 && s.v[3].u == 16);
        CHECK(s.state.clut_x == 48 && s.state.clut_y == 511 && s.state.page_x == 320 && s.state.page_y == 256 && s.state.blend == 2 && s.state.depth == 1);
        CHECK(s.state.transparent && !s.state.raw);
        CHECK(c.commands.state().page_x == 320);                                        // the page stays
        c.send({0x2D808080, 0, 0, 1, 0, 2, 0, 3, 0});
        CHECK(c.last().state.raw && !c.last().state.dither);
    }
    {
        Chip c;
        c.send({0xE2000000 | 3 | 1 << 5 | 7 << 10 | 1 << 15, 0x64FFFFFF, xy(1, 2), 0x00410203, xy(300, 40)});
        CHECK(c.last().kind == "rectangle" && c.last().where == (Rect{1, 2, 300, 40}) && c.last().state.clut_x == 16 && c.last().state.clut_y == 1);
        CHECK(c.last().state.window_mask_x == 24 && c.last().state.window_x == 24 && c.last().state.window_y == 8);      // the offset only inside the mask
        c.send({0x74FFFFFF, xy(1, 2), 0});
        CHECK(c.last().where.w == 8);
        c.send({0x7CFFFFFF, xy(1, 2), 0});
        CHECK(c.last().where.w == 16);
        const size_t before = c.notes.all.size();
        c.send({0x60FFFFFF, xy(1, 2), xy(0, 5)});
        CHECK(c.notes.all.size() == before && c.commands.idle());                      // nothing to draw
    }
    {
        Chip c;                                 // a chain of three lines in one colour, and one of two with colours
        c.send({0x48010203, 0, xy(5, 0), xy(5, 5), xy(0, 5), 0x55555555});
        CHECK(c.notes.all.size() == 3 && c.commands.idle() && c.last().v[0].x == 5 && c.last().v[1].x == 0 && c.last().v[1].r == 3);
        c.send({0x58000001, 0, 2, xy(5, 0), 3, xy(5, 5), 0x50005000});
        CHECK(c.notes.all.size() == 5 && c.commands.idle() && c.last().v[1].r == 3 && c.last().v[0].r == 2);
        c.send({0x40000001, 0, xy(9, 9)});
        CHECK(c.notes.all.size() == 6 && c.commands.idle());
    }
    {
        Chip c;                                 // 3 x 3 pixels are five words, the last half goes nowhere
        c.send({0xA0000000, xy(1022, 511), xy(3, 3), 0x00020001, 0x00040003, 0x00060005, 0x00080007});
        CHECK(c.notes.all.empty());
        c.send({0xFFFF0009});
        CHECK(c.last().kind == "upload" && c.last().where == (Rect{1022, 511, 3, 3}) && c.last().pixels[8] == 9 && c.commands.idle());
        c.send({0xA0000000, 0, 0});
        CHECK(!c.commands.idle());
        c.commands.gp1(0x01000000);             // broken off
        CHECK(c.commands.idle() && c.last().where == (Rect{0, 0, 1024, 512}));
        c.send({0x80000000, xy(3, 4), xy(5, 6), xy(7, 8)});
        CHECK(c.last().kind == "copy" && c.last().x == 3 && c.last().where == (Rect{5, 6, 7, 8}));
        c.send({0x02FFFFFF, xy(17, 5), xy(17, 9)});
        CHECK(c.last().kind == "fill" && c.last().where == (Rect{16, 5, 32, 9}));       // in steps of 16 pixels
        c.send({0xC0000000, 0, xy(8, 8)});
        CHECK(c.commands.idle());
    }
    {
        Chip c;
        for (uint32_t w : {0x03000000u, 0x05000000u | 320 | 16 << 10, 0x06000000u | 0x260 | 0xC60 << 12, 0x07000000u | 16 | 256 << 10, 0x08000000u | 1 | 4 | 32 | 16}) c.commands.gp1(w);
        const Display &d = c.commands.display();
        CHECK(!d.off && d.x == 320 && d.y == 16 && d.x2 == 0xC60 && d.y2 == 256 && d.width == 320 && d.divider == 8 && d.tall && d.deep);
        c.commands.gp1(0x08000000 | 4);
        CHECK(!c.commands.display().tall);      // 480 lines need both bits
        c.commands.gp1(0x08000040);
        CHECK(c.commands.display().width == 368);
    }
    CHECK(cut({0, 0, 4, 4}, {4, 0, 4, 4}).empty() && around({}, {1, 2, 3, 4}) == (Rect{1, 2, 3, 4}) && inside({1, 1, 2, 2}, {0, 0, 3, 3}));
    return done("gp0");
}
