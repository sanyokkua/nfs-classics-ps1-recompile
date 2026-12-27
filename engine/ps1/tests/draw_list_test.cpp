// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The draw list without a graphics card: passes, exact positions, the texels of a primitive, 2D in a wide picture.
#include <cmath>

#include "../gpu/draw_list.h"
#include "check.h"

using namespace ps1;

namespace
{
DrawState state(Rect clip = {0, 0, 320, 240})
{
    DrawState s;
    s.clip = clip;
    return s;
}
Vertex at(int x, int y, int u = 0, int v = 0)
{
    Vertex r;
    r.x = x, r.y = y, r.u = (uint8_t)u, r.v = (uint8_t)v, r.word = (uint32_t)(y & 0xFFFF) << 16 | (uint32_t)(x & 0xFFFF);
    return r;
}
bool near(double a, double b) { return std::fabs(a - b) < 1e-3; }
}   // namespace

int main()
{
    {
        DrawList l;                             // reading what was drawn begins a new pass, reading elsewhere does not
        DrawState s = state();
        l.fill({0, 0, 320, 240}, 0, 0, 0);
        CHECK(l.passes.size() == 1 && l.passes[0].covered);
        l.rectangle(s, at(0, 0), 32, 32);
        s.textured = true, s.page_x = 640, s.depth = 2;
        l.rectangle(s, at(10, 10), 16, 16);
        CHECK(l.passes.size() == 1);
        s.page_x = 0;
        l.rectangle(s, at(100, 100, 128, 200), 16, 16);
        CHECK(l.passes.size() == 2);            // the fill covered it
        l.rectangle(s, at(120, 100, 0, 0), 16, 16);
        CHECK(l.passes.size() == 2);            // read by none in this pass, drawn elsewhere
        s.page_x = 640, s.depth = 0, s.clut_x = 96, s.clut_y = 104;
        l.rectangle(s, at(0, 0), 16, 16);
        CHECK(l.passes.size() == 3);            // the palette was drawn
        l.finish();
        CHECK(l.passes[1].load && l.passes[1].area == (Rect{0, 0, 320, 240}) && l.passes[2].drawn == (Rect{0, 0, 16, 16}));
        l.clear();
        CHECK(l.passes.empty() && l.corners.empty());
    }
    {
        DrawList l;                             // places far apart: a pass each; an upload over the corner: four parts
        l.fill({0, 0, 320, 240}, 0, 0, 0);
        l.fill({960, 480, 16, 16}, 0, 0, 0);
        CHECK(l.passes.size() == 2);
        l.clear();
        const std::vector<uint16_t> p(16);
        l.upload(state(), {1022, 510, 4, 4}, p.data());
        l.finish();
        int boxes = 0;
        for (const Primitive &one : l.primitives) boxes += one.kind == UPLOAD;
        CHECK(boxes == 4 && l.primitives[0].x == 1022);
        bool wrapped = false;
        for (const Primitive &one : l.primitives) wrapped |= one.kind == UPLOAD && one.x == -2 && one.y == -2;
        CHECK(wrapped);
    }
    {
        PreciseTable t;
        t.record(5, 1.25f, 2, 100);
        CHECK(t.place(5) && t.place(5)->x == 1.25f && !t.place(6));
        t.record(5, 1.45f, 2, 120);
        CHECK(t.place(5)->x == 1.25f);          // of several the nearest
        t.record(5, 1.4f, 2, 80);
        CHECK(t.place(5)->x == 1.4f);
        t.place(5)->used = true;
        t.record(5, 1.1f, 2, 60);
        CHECK(t.place(5)->x == 1.4f);           // something was drawn with it: it stays
        t.next_field();
        t.record(5, 1.5f, 2, 100);              // the next picture's point, while this one is still being drawn
        CHECK(t.place(5)->x == 1.4f);
        t.next_picture();
        CHECK(t.place(5)->x == 1.5f && !t.place(5)->used);
        for (int i = 0; i < 4; i++) t.next_field();
        CHECK(!t.place(5));
        t.record(7, 0, 0, 0);
        CHECK(!t.place(7));                     // behind the eye
        t.record(0, 0.5f, 0.5f, 9);
        CHECK(t.place(0));                      // the corner of the screen is a word like any other
    }
    {
        DrawList l;                             // exact places and depth, only when all corners are known
        DrawState s = state();
        s.offset_x = 10, s.textured = true, s.page_x = 640, s.clut_y = 500;
        const Vertex v[3] = {at(10, 0), at(110, 0, 100), at(10, 50, 0, 50)};
        l.precise.record(v[0].word, 0.25f, 0, 200), l.precise.record(v[1].word, 100.5f, 0, 400);
        l.polygon(s, v, 3);
        CHECK(near(l.corners[0].x, 10.25) && l.corners[0].w == 1 && l.corners[1].w == 1);
        l.precise.record(v[2].word, 0, 50.25f, 200);
        l.polygon(s, v, 3);
        CHECK(l.corners[3].w == 0.5f && l.corners[4].w == 1 && near(l.corners[5].y, 50.25));
        CHECK(l.primitives[0].u0 == 0 && l.primitives[0].u1 == 99 && l.primitives[0].v1 == 49);
        l.options.precise = false;
        l.polygon(s, v, 3);
        CHECK(l.corners[6].x == 10);
    }
    {
        // A long edge, then a neighbour with a corner in the middle of it: the corner goes onto the edge, no gap is left
        const auto middle = [](float y, float w, bool drawn_before = false)
        {
            DrawList l;
            const Vertex far[3] = {at(0, 17), at(120, 17), at(60, 0)}, near[4] = {at(0, 17), at(60, 17), at(0, 40), at(60, 40)};
            l.precise.record(far[0].word, 0, 16.5f, 800), l.precise.record(far[1].word, 120, 16.7f, 800), l.precise.record(far[2].word, 60, 0, 1600);
            l.precise.record(near[1].word, 60, y, w), l.precise.record(near[2].word, 0, 40, 400), l.precise.record(near[3].word, 60, 40, 400);
            if (drawn_before) l.polygon(state(), near, 4), l.polygon(state(), far, 3);
            else l.polygon(state(), far, 3);
            l.polygon(state(), near, 4);
            return l.corners[l.corners.size() - 5].y;
        };
        CHECK(middle(16.8f, 800) <= 16.6f && middle(16.8f, 800) > 16.5f);       // over the edge by a hair, to the drawn side
        CHECK(middle(16.4f, 800) <= 16.6f && middle(16.4f, 800) > 16.5f);
        CHECK(near(middle(16.8f, 500), 16.8f));                                // another depth: not on that edge
        CHECK(near(middle(17.6f, 800), 17.6f));                                // too far away
        CHECK(near(middle(16.8f, 800, true), 16.8f));                          // others were drawn with it: it stays
    }
    {
        // A picture drawn over two fields: its second row of tiles meets the first where that one stands, until another picture is shown
        DrawList l;
        Commands c(l);
        const Vertex far[3] = {at(0, 16), at(60, 16), at(30, 0)}, near[3] = {at(0, 16), at(60, 16), at(30, 40)};
        c.gp1(0x05000000);
        l.precise.record(far[0].word, 0.1f, 16.1f, 800), l.precise.record(far[1].word, 60.1f, 16.1f, 800);
        l.polygon(state(), far, 3);
        l.precise.next_field();
        l.precise.record(near[0].word, 0.8f, 16.8f, 700), l.precise.record(near[1].word, 60.8f, 16.8f, 700);
        c.gp1(0x05000000);                      // the same part again: no new picture
        l.polygon(state(), near, 3);
        CHECK(l.corners.size() == 6 && l.corners[3].y == l.corners[0].y && l.corners[4].x == l.corners[1].x);
        c.gp1(0x05000000 | 256 << 10);
        l.polygon(state(), near, 3);
        CHECK(::near(l.corners[6].y, 16.8f) && ::near(l.corners[7].x, 60.8f));
    }
    {
        // Two points on one pixel, one near and one far: every polygon stands on the nearer one, no crack between them. Each keeps its own depth
        DrawList l;
        const Vertex v[3] = {at(10, 10), at(50, 10), at(10, 50)};
        const auto both = [&](float w)
        {
            l.precise.next_field();
            l.precise.record(v[0].word, 10.7f, 10.6f, 8000), l.precise.record(v[0].word, 10.2f, 10.1f, 740);
            l.precise.record(v[1].word, 50.5f, 10.5f, w), l.precise.record(v[2].word, 10.5f, 50.5f, w);
            l.polygon(state(), v, 3);
            return l.corners[l.corners.size() - 3];
        };
        const Corner close = both(800), away = both(7000);
        CHECK(near(close.x, 10.2) && near(close.y, 10.1) && close.w < 1);
        CHECK(near(away.x, 10.2) && near(away.y, 10.1) && away.w == 1);
        CHECK(near(both(90).x, 10.2) && l.corners.back().w == 1);              // neither depth fits: flat
    }
    {
        // Far tiles of a road, each corner projected by several of them: a tile takes the points that were projected together
        DrawList l;
        const Vertex v[4] = {at(42, 17), at(28, 17), at(40, 16), at(30, 16)};
        const auto tile = [&](float move, float w)
        {
            l.precise.record(v[1].word, 28.1f + move, 17.1f + move, w), l.precise.record(v[0].word, 42.1f + move, 17.1f + move, w);
            l.precise.record(v[3].word, 30.1f + move, 16.1f + move, w + 500), l.precise.record(v[2].word, 40.1f + move, 16.1f + move, w + 500);
            l.precise.record(1, 1, 0, w), l.precise.record(2, 2, 0, w);              // of a wall beside it
        };
        for (int i = 0; i < 8; i++) tile((float)i * 0.1f, 1250 + (float)(i % 3));
        l.polygon(state(), v, 4);
        const size_t n = l.corners.size();
        CHECK(n == 6);
        const float moved = l.corners[0].x - 42.1f;
        CHECK(moved > -0.01f && near(l.corners[1].x, 28.1f + moved) && near(l.corners[2].x, 40.1f + moved) && near(l.corners[n - 1].x, 30.1f + moved));
        CHECK(l.corners[0].w < 1 && l.corners[2].w == 1);
        // The tile behind it, noted at another time, has the same corners there: not a hair between them
        const Vertex next[4] = {v[2], v[3], at(38, 12), at(32, 12)};
        l.precise.record(v[2].word, 40.45f, 16.45f, 1760), l.precise.record(v[3].word, 30.45f, 16.45f, 1760);
        l.precise.record(next[2].word, 38.4f, 12.4f, 2300), l.precise.record(next[3].word, 32.4f, 12.4f, 2300);
        l.polygon(state(), next, 4);
        CHECK(l.corners[n].x == l.corners[2].x && l.corners[n].y == l.corners[2].y && l.corners[n + 1].x == l.corners[n - 1].x && l.corners[n + 1].y == l.corners[n - 1].y);
    }
    {
        // A corner that was never noted, and a far car's point on its pixel: no depth from there, the polygon is flat
        const auto mixed = [&](uint32_t between)
        {
            DrawList l;
            const Vertex v[4] = {at(124, 102), at(124, 117), at(105, 92), at(105, 114)};
            l.precise.record(v[0].word, 124.7f, 102.8f, 331), l.precise.record(v[1].word, 124.9f, 118, 330), l.precise.record(v[2].word, 105.7f, 92.4f, 228);
            for (uint32_t i = 0; i < between; i++) l.precise.record(5000 + i, 1, 1, 1800);
            l.precise.record(v[3].word, 105.9f, 114.9f, 11619);
            l.polygon(state(), v, 4);
            return l.corners[0].w;
        };
        CHECK(mixed(1000) == 1 && mixed(3) < 0.1f);             // noted with the others it is a long polygon
    }
    {
        // Two corners of a tile on one pixel have two depths and one place: the neighbours' corners there are the same
        DrawList l;
        const Vertex v[4] = {at(39, 146), at(34, 146), at(38, 146), at(34, 146)};
        l.precise.record(v[0].word, 39.1f, 146.8f, 1725), l.precise.record(v[1].word, 34.05f, 146.7f, 1728);
        l.precise.record(v[2].word, 38.9f, 146.2f, 1983), l.precise.record(v[3].word, 34.5f, 146.1f, 1985);
        l.polygon(state(), v, 4);
        CHECK(near(l.corners[1].y, 146.7) && near(l.corners.back().y, 146.7) && l.corners[1].w < l.corners.back().w);
        // unless the second one was projected for something else, long before
        l.precise.next_field(), l.clear();
        l.precise.record(v[1].word, 34.5f, 146.1f, 1985);
        for (uint32_t i = 0; i < 40; i++) l.precise.record(1000 + i, 1, 1, 1800);
        l.precise.record(v[0].word, 39.1f, 146.8f, 1725), l.precise.record(v[1].word, 34.05f, 146.7f, 1728), l.precise.record(v[2].word, 38.9f, 146.2f, 1983);
        l.polygon(state(), v, 4);
        CHECK(l.corners[1].w == l.corners.back().w);
    }
    {
        DrawList l;                             // mirrored: from the last texel down
        DrawState s = state();
        s.textured = true, s.page_x = 640, s.clut_y = 500;
        const Vertex v[4] = {at(0, 0, 16), at(16, 0, 0), at(0, 16, 16, 16), at(16, 16, 0, 16)};
        l.polygon(s, v, 4);
        CHECK(l.corners[0].u == 17 && l.corners[1].u == 1 && l.corners[0].v == 0 && l.primitives[0].u0 == 1 && l.primitives[0].u1 == 16);
        l.options.exact = true;
        l.polygon(s, v, 4);
        CHECK(l.corners[6].u == 16);
        const Vertex wide[4] = {at(-600, 0), at(500, 0), at(-600, 9), at(300, 9)};
        const size_t before = l.corners.size();
        l.polygon(state(), wide, 4);
        CHECK(l.corners.size() == before);      // both halves are wider than 1023
    }
    {
        const Rect all{0, 0, 320, 240};
        const WideMap plain(WIDE_16_9, all, 320, nullptr, 0);
        CHECK(near(plain(160), 160) && near(plain(0), 40) && near(plain(320), 280) && plain.clip == all);
        const WideMap edge(WIDE_16_9 | WIDE_EDGE, all, 320, nullptr, 0);
        CHECK(near(edge(0), 0) && near(edge(320), 320) && near(edge(160 + 96), 160 + 72) && near(edge(160 - 96), 160 - 72));
        CHECK((edge.cuts(0, 320) == std::vector<int>{64, 256}));
        const int16_t keep[] = {-40, 40, 100, 120};
        const WideMap own(WIDE_16_10 | WIDE_EDGE, all, 320, keep, 2);
        CHECK(near(own(320), 320) && near(own(280) - own(260), 20 * 5.0 / 6) && near(own(0), 0));
        const WideMap dial(WIDE_16_9, {250, 10, 40, 40}, 320, nullptr, 0);              // a box in the first picture
        CHECK(near(dial(250), 227.5) && near(dial.clip_right, 257.5) && dial.clip.x == 227);
        CHECK(near(WideMap()(7), 7));
    }
    {
        DrawList l;                             // a cockpit's quad in pieces, each at its own scale; the texels go on
        l.mark = [](uint32_t a) { return a == 4 ? WIDE_16_9 | WIDE_EDGE : 0; };
        DrawState s = state();
        s.textured = true, s.page_x = 640, s.clut_y = 500;
        Vertex v = at(0, 100);
        v.address = 4;
        l.rectangle(s, v, 128, 8);
        CHECK(l.corners.size() == 12 && l.corners[1].u == 64 && near(l.corners[1].x, 88) && l.corners[6].u == 64);
        Vertex q[4] = {at(0, 0, 0), at(128, 0, 128), at(0, 8, 0, 8), at(128, 8, 128, 8)};
        q[0].address = 4;
        l.polygon(s, q, 4);
        CHECK(l.corners.size() == 24 && l.corners[13].u == 64);
        q[0].address = 8;
        l.polygon(s, q, 4);
        CHECK(l.corners.size() == 30 && l.corners[25].x == 128);
    }
    {
        DrawList l;                             // a panel parked beside the console's picture stays unseen in a wide one
        int mark = WIDE_16_9;
        l.mark = [&](uint32_t) { return mark; };
        const auto drawn = [&](int x)
        {
            Vertex v = at(x, 20), q[4] = {at(x, 40), at(x + 8, 40), at(x, 48), at(x + 8, 48)};
            v.address = q[0].address = 4;
            const size_t before = l.primitives.size();
            l.rectangle(state(), v, 8, 8), l.polygon(state(), q, 4);
            return l.primitives.size() - before;
        };
        DrawState all = state();
        const int width = all.clip.right();
        CHECK(drawn(-20) == 0 && drawn(-8) == 0 && drawn(-7) == 2 && drawn(width - 1) == 2 && drawn(width) == 0);
        mark = WIDE_16_9 | WIDE_EDGE;
        CHECK(drawn(4) == 2);
    }
    {
        DrawList l;                             // a line covers both ends
        l.line(state(), at(5, 5), at(1, 5));
        CHECK(l.corners[0].x == 1 && l.corners[1].x == 6 && l.corners[2].y == 6);
        l.line(state(), at(5, 5), at(5, 5));
        CHECK(l.corners[7].y == 6 && l.corners[8].x == 6);
    }
    return done("draw list");
}
