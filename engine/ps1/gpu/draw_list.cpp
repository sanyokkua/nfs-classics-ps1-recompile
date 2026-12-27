// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "draw_list.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace ps1
{
namespace
{
constexpr Rect ALL{0, 0, VRAM_W, VRAM_H};
constexpr int CELL_W = 32, CELL_H = 16;

uint32_t rgb(const Vertex &v) { return v.r | (uint32_t)v.g << 8 | (uint32_t)v.b << 16; }

// The parts of a rectangle that runs over the edges of the picture memory
template <typename F> void parts(const Rect &r, F each)
{
    for (int y = r.y; y < r.bottom();)
    {
        const int ay = y & (VRAM_H - 1), h = std::min(r.bottom() - y, VRAM_H - ay);
        for (int x = r.x; x < r.right();)
        {
            const int ax = x & (VRAM_W - 1), w = std::min(r.right() - x, VRAM_W - ax);
            each(Rect{ax, ay, w, h}, x, y);
            x += w;
        }
        y += h;
    }
}
}   // namespace

bool DrawList::has_drawn(const Rect &where) const
{
    bool found = false;
    parts(where, [&](const Rect &r, int, int)
    {
        const int from = r.x / CELL_W, to = (r.right() - 1) / CELL_W;
        const uint32_t bits = (~0u >> (31 - (to - from))) << from;
        for (int y = r.y / CELL_H; y <= (r.bottom() - 1) / CELL_H; y++) found |= (grid[y] & bits) != 0;
    });
    return found;
}

void DrawList::note_drawn(const Rect &r)
{
    if (r.empty()) return;
    const int from = r.x / CELL_W, to = (r.right() - 1) / CELL_W;
    const uint32_t bits = (~0u >> (31 - (to - from))) << from;
    for (int y = r.y / CELL_H; y <= (r.bottom() - 1) / CELL_H; y++) grid[y] |= bits;
}

void DrawList::close()
{
    if (!open) return;
    open = false;
    memset(grid, 0, sizeof grid);
    Pass &p = passes.back();
    p.drawn = cut(p.drawn, p.area);
    if (p.covered) return;
    p.load = (uint32_t)corners.size();
    Primitive old;
    old.kind = COPY;
    primitives.push_back(old);
    const float l = (float)p.area.x, t = (float)p.area.y, r = (float)p.area.right(), b = (float)p.area.bottom();
    const uint32_t id = (uint32_t)primitives.size() - 1;
    quad({{l, t, 1, 0, 0, 0, id}, {r, t, 1, 0, 0, 0, id}, {l, b, 1, 0, 0, 0, id}, {r, b, 1, 0, 0, 0, id}});
}

void DrawList::finish() { close(); }

void DrawList::clear() { corners.clear(), primitives.clear(), pixels.clear(), passes.clear(), open = false, memset(grid, 0, sizeof grid); }

void DrawList::quad(const Corner (&c)[4]) { corners.insert(corners.end(), {c[0], c[1], c[2], c[1], c[2], c[3]}); }

// The next corners draw inside `drawn`, with the drawing area of `clip`; `area` is what the pass has to hold for them
void DrawList::begin(const Rect &area, const Rect &drawn, const WideMap &clip, bool covers)
{
    if (open)
    {
        // One pass for places apart costs the loading of what lies between: worth it only for little
        Pass &p = passes.back();
        const Rect both = around(p.area, area);
        if (inside(area, p.area)) {}
        else if ((int64_t)both.w * both.h <= 2 * ((int64_t)p.area.w * p.area.h + (int64_t)area.w * area.h)) p.area = both, p.covered = false;
        else close();
    }
    if (!open)
    {
        passes.push_back({});
        passes.back().area = area, passes.back().covered = covers;
        open = true;
    }
    Pass &p = passes.back();
    p.drawn = around(p.drawn, drawn);
    note_drawn(drawn);
    if (p.runs.empty() || p.runs.back().clip != clip.clip || p.runs.back().clip_left != clip.clip_left || p.runs.back().clip_right != clip.clip_right
        || p.runs.back().first + p.runs.back().count != corners.size())
        p.runs.push_back({(uint32_t)corners.size(), 0, clip.clip, clip.clip_left, clip.clip_right});
}

WideMap DrawList::map_of(const DrawState &s, uint32_t address) const
{
    const Rect clip = cut(s.clip, ALL);
    const int m = mark && address != NO_ADDRESS && !clip.empty() ? mark(address) : 0;
    return WideMap(m, clip, shown_width, keep.data(), (int)keep.size() / 2);
}

Primitive DrawList::record(const DrawState &s) const
{
    Primitive p;
    p.kind = s.textured ? TEXTURED : SHADED;
    p.flags = (s.raw ? RAW : 0) | (s.transparent ? TRANSPARENT : 0) | (s.dither ? DITHER : 0) | (s.set_mask ? SET_MASK : 0) | (s.check_mask ? CHECK_MASK : 0)
            | (options.limits ? LIMITS : 0);
    p.x = s.page_x, p.y = s.page_y, p.clut_x = s.clut_x, p.clut_y = s.clut_y, p.depth = s.depth, p.blend = s.blend;
    p.window = s.window_mask_x | (uint32_t)s.window_mask_y << 8 | (uint32_t)s.window_x << 16 | (uint32_t)s.window_y << 24;
    return p;
}

void DrawList::reads(const Primitive &p)
{
    if (!open || p.kind != TEXTURED) return;
    int u0 = p.u0, v0 = p.v0, u1 = p.u1, v1 = p.v1;
    if (!(p.flags & LIMITS)) u0--, v0--, u1++, v1++;            // rounding may reach the next one
    if (p.window & 0xFF || u0 < 0 || u1 > 255) u0 = 0, u1 = 255;
    if (p.window & 0xFF00 || v0 < 0 || v1 > 255) v0 = 0, v1 = 255;
    const int shift = 2 - p.depth, x0 = u0 >> shift, x1 = u1 >> shift;
    if (has_drawn({p.x + x0, p.y + v0, x1 - x0 + 1, v1 - v0 + 1}) || (p.depth < 2 && has_drawn({p.clut_x, p.clut_y, p.depth ? 256 : 16, 1}))) close();
}

// A game cuts near polygons into smaller ones. Their new corners lie on the edge of the neighbour, on the console because all
// are rounded to the same pixels. Exact ones miss it by a hair, and what is behind shines through. So a corner that lies on an
// edge drawn shortly before, at its depth, goes there, a little to the drawn side. Only at its first use: all who share it agree.
void DrawList::join(const DrawState &s, const Vertex *v, Exact *const *at, int count)
{
    constexpr float REACH = 0.5f, OVER = 1 / 32.0f, DEPTH = 0.05f;
    for (int i = 0; i < count; i++)
    {
        Exact *mine = at[i];
        if (!mine || mine->used) continue;
        mine->used = true;
        const int px = v[i].x - s.offset_x, py = v[i].y - s.offset_y;
        float best = REACH;
        Exact to = *mine;
        for (const Edge &e : edges)
        {
            if (px < std::min(e.x0, e.x1) || px > std::max(e.x0, e.x1) || py < std::min(e.y0, e.y1) || py > std::max(e.y0, e.y1)) continue;
            if (e.offset_x != s.offset_x || e.offset_y != s.offset_y || (px == e.x0 && py == e.y0) || (px == e.x1 && py == e.y1)) continue;
            const int whole_x = e.x1 - e.x0, whole_y = e.y1 - e.y0;
            const float off = (float)(whole_x * (py - e.y0) - whole_y * (px - e.x0));
            if (off * off > (float)(whole_x * whole_x + whole_y * whole_y)) continue;           // more than a pixel beside it
            const float dx = e.to.x - e.from.x, dy = e.to.y - e.from.y, length = std::sqrt(dx * dx + dy * dy);
            if (length < 1) continue;
            const float t = ((mine->x - e.from.x) * dx + (mine->y - e.from.y) * dy) / (length * length);
            const float beside = ((mine->y - e.from.y) * dx - (mine->x - e.from.x) * dy) / length;
            if (t <= 0 || t >= 1 || std::fabs(beside) >= best) continue;
            const float depth = 1 / ((1 - t) / e.from.w + t / e.to.w);
            if (std::fabs(depth - mine->w) > DEPTH * mine->w) continue;
            best = std::fabs(beside);
            to.x = e.from.x + t * dx - e.side * OVER * dy / length, to.y = e.from.y + t * dy + e.side * OVER * dx / length;
        }
        *mine = to;
    }
    static constexpr int ROUND[2][4] = {{0, 1, 2, 0}, {0, 1, 3, 2}};
    for (int i = 0; i < count; i++)
    {
        const int a = ROUND[count == 4][i], b = ROUND[count == 4][(i + 1) % count], c = ROUND[count == 4][(i + 2) % count];
        if (!at[a] || !at[b] || !at[c]) continue;
        const float turn = (at[b]->x - at[a]->x) * (at[c]->y - at[a]->y) - (at[b]->y - at[a]->y) * (at[c]->x - at[a]->x);
        const Edge e = {v[a].x - s.offset_x, v[a].y - s.offset_y, v[b].x - s.offset_x, v[b].y - s.offset_y, s.offset_x, s.offset_y, *at[a], *at[b], turn < 0 ? -1.0f : 1.0f};
        if (edges.size() < EDGES_KEPT) edges.push_back(e);
        else edges[next_edge++ % EDGES_KEPT] = e;
    }
}

void DrawList::polygon(const DrawState &s, const Vertex *v, int count)
{
    // Neither half may be wider than 1023 or taller than 511: the console leaves it out
    bool half[2] = {true, count == 4};
    Rect hull;
    for (int t = 0; t < 2; t++)
    {
        if (!half[t]) continue;
        const auto [x0, x1] = std::minmax({v[t].x, v[t + 1].x, v[t + 2].x});
        const auto [y0, y1] = std::minmax({v[t].y, v[t + 1].y, v[t + 2].y});
        half[t] = x1 - x0 < VRAM_W && y1 - y0 < VRAM_H;
        if (half[t]) hull = around(hull, {x0, y0, x1 - x0 + 1, y1 - y0 + 1});
    }
    const WideMap map = map_of(s, v[0].address);
    if (map.clip.empty() || hull.empty() || map.hides(hull.x, hull.right() - 1)) return;

    Exact *exact[4] = {}, *point[4] = {};       // where its corners stand; the points they are
    bool deep = options.precise, moved = false;
    if (options.precise)
    {
        uint32_t words[4];
        for (int i = 0; i < count; i++) words[i] = v[i].word, exact[i] = precise.place(v[i].word);
        precise.find(words, count, point);
        for (int i = 0; i < count; i++) deep &= point[i] != nullptr;
        if (!options.exact) join(s, v, exact, count);
    }
    Corner c[4];
    float nearest = 0;
    for (int i = 0; i < count; i++)
    {
        const double x = exact[i] ? (double)exact[i]->x + s.offset_x : v[i].x, y = exact[i] ? (double)exact[i]->y + s.offset_y : v[i].y;
        moved |= x != v[i].x || y != v[i].y;
        c[i] = {(float)map(x), (float)y, deep ? point[i]->w : 1, (float)v[i].u, (float)v[i].v, rgb(v[i]), 0};
        nearest = std::max(nearest, c[i].w);
    }
    bool flat = true;                           // all at one depth
    for (int i = 0; i < count; i++) c[i].w /= nearest, flat &= c[i].w == c[0].w;

    Primitive p = record(s);
    bool upright = false;
    if (s.textured)
    {
        // A mirrored picture runs from its last texel down: with samples in the middle of a pixel, one more than that
        bool back_u = false, back_v = false;
        if (count == 4 && flat && !options.exact)
        {
            const int ax = v[1].x - v[0].x, ay = v[1].y - v[0].y, bx = v[2].x - v[0].x, by = v[2].y - v[0].y, area = ax * by - bx * ay;
            const auto falls = [&](int da, int db)
            {
                const int64_t along_x = ((int64_t)da * by - (int64_t)db * ay) * (area < 0 ? -1 : 1), along_y = ((int64_t)db * ax - (int64_t)da * bx) * (area < 0 ? -1 : 1);
                return area && ((along_x < 0 && !along_y) || (along_y < 0 && !along_x));
            };
            back_u = falls(v[1].u - v[0].u, v[2].u - v[0].u), back_v = falls(v[1].v - v[0].v, v[2].v - v[0].v);
        }
        int u0 = 255, u1 = 0, v0 = 255, v1 = 0;
        for (int i = 0; i < count; i++) u0 = std::min<int>(u0, v[i].u), u1 = std::max<int>(u1, v[i].u), v0 = std::min<int>(v0, v[i].v), v1 = std::max<int>(v1, v[i].v);
        if (u0 != u1) (back_u ? u0 : u1) += back_u ? 1 : -1;
        if (v0 != v1) (back_v ? v0 : v1) += back_v ? 1 : -1;
        p.u0 = u0, p.u1 = u1, p.v0 = v0, p.v1 = v1;
        for (Corner &one : c) one.u += back_u, one.v += back_v;
        upright = count == 4 && half[0] && half[1] && !moved && !s.gouraud && v[0].x == v[2].x && v[1].x == v[3].x && v[0].y == v[1].y && v[2].y == v[3].y
               && v[0].u == v[2].u && v[1].u == v[3].u && v[0].v == v[1].v && v[2].v == v[3].v && v[1].x > v[0].x && v[1].u - v[0].u == v[1].x - v[0].x;
    }
    reads(p);
    // Exact corners may lie a little outside the hull of the rounded ones, mapped ones anywhere
    float x0 = c[0].x, x1 = c[0].x, y0 = c[0].y, y1 = c[0].y;
    for (int i = 1; i < count; i++) x0 = std::min(x0, c[i].x), x1 = std::max(x1, c[i].x), y0 = std::min(y0, c[i].y), y1 = std::max(y1, c[i].y);
    const auto whole = [](float f) { return (int)std::clamp(f, -4096.0f, 4096.0f); };
    const Rect drawn = cut({whole(x0) - 1, whole(y0) - 1, whole(x1) - whole(x0) + 3, whole(y1) - whole(y0) + 3}, map.clip);
    if (drawn.empty()) return;
    begin(around(cut(s.clip, ALL), map.clip), drawn, map);
    primitives.push_back(p);
    for (Corner &one : c) one.primitive = (uint32_t)primitives.size() - 1;

    const std::vector<int> cuts = upright ? map.cuts(v[0].x, v[1].x) : std::vector<int>{};
    const size_t before = corners.size();
    if (!cuts.empty())
    {
        Corner left[2] = {c[0], c[2]};
        for (size_t i = 0; i <= cuts.size(); i++)
        {
            Corner right[2] = {c[1], c[3]};
            if (i < cuts.size())
                for (int k = 0; k < 2; k++) right[k].x = (float)map(cuts[i]), right[k].u = c[0].u + (float)(cuts[i] - v[0].x);
            quad({left[0], right[0], left[1], right[1]});
            left[0] = right[0], left[1] = right[1];
        }
    }
    else
        for (int t = 0; t < 2; t++)
            if (half[t]) corners.insert(corners.end(), {c[t], c[t + 1], c[t + 2]});
    passes.back().runs.back().count += (uint32_t)(corners.size() - before);
}

void DrawList::rectangle(const DrawState &s, const Vertex &v, int width, int height)
{
    const WideMap map = map_of(s, v.address);
    if (map.clip.empty() || map.hides(v.x, v.x + width)) return;
    Primitive p = record(s);
    p.flags |= LIMITS;
    p.u0 = v.u, p.u1 = v.u + width - 1, p.v0 = v.v, p.v1 = v.v + height - 1;
    const double left = map(v.x), right = map(v.x + width);
    const Rect drawn = cut({(int)std::floor(left), v.y, (int)std::ceil(right) - (int)std::floor(left), height}, map.clip);
    if (drawn.empty()) return;
    reads(p);
    begin(around(cut(s.clip, ALL), map.clip), drawn, map);
    primitives.push_back(p);
    const uint32_t id = (uint32_t)primitives.size() - 1, tint = rgb(v);
    std::vector<int> cuts = map.cuts(v.x, v.x + width);
    cuts.push_back(v.x + width);
    const float top = (float)v.y, bottom = (float)(v.y + height), v0 = v.v, v1 = (float)(v.v + height);
    int from = v.x;
    for (int to : cuts)
    {
        const float x0 = (float)map(from), x1 = (float)map(to), u0 = (float)(v.u + from - v.x), u1 = (float)(v.u + to - v.x);
        quad({{x0, top, 1, u0, v0, tint, id}, {x1, top, 1, u1, v0, tint, id}, {x0, bottom, 1, u0, v1, tint, id}, {x1, bottom, 1, u1, v1, tint, id}});
        from = to;
    }
    passes.back().runs.back().count += (uint32_t)cuts.size() * 6;
}

void DrawList::line(const DrawState &s, const Vertex &from, const Vertex &to)
{
    const int dx = to.x - from.x, dy = to.y - from.y;
    const WideMap map = map_of(s, from.address);
    if (map.clip.empty() || std::abs(dx) >= VRAM_W || std::abs(dy) >= VRAM_H) return;
    // One pixel thick, through the middles of both end pixels: along the longer way one pixel longer than the distance. At the console's
    // size a step of exactly half a pixel goes down in y when the line does, and to the left in x
    const bool flat = std::abs(dx) > std::abs(dy);
    const Vertex &a = (flat ? dx : dy) >= 0 ? from : to, &b = &a == &from ? to : from;
    const int length = flat ? b.x - a.x : b.y - a.y;
    const float slope = length ? (float)(flat ? b.y - a.y : b.x - a.x) / (float)length : 0;
    const float before = slope / 2 - (flat && slope > 0 ? 1.f / 2048 : 0);
    const float edge = options.exact ? 0.5f : 0;                // the shader adds it, for shapes that are judged at a pixel's corner
    const float x0 = (float)map(a.x) - edge - (flat ? 0 : before), y0 = (float)a.y - edge - (flat ? before : 0);
    const float x1 = x0 + (float)(map(b.x) - map(a.x)) + (flat ? 1 : slope), y1 = y0 + (float)(b.y - a.y) + (flat ? slope : 1);
    const Rect drawn = cut({(int)std::floor(std::min(x0, x1)) - 1, (int)std::floor(std::min(y0, y1)) - 1, (int)std::ceil(std::fabs(x1 - x0)) + 4, (int)std::ceil(std::fabs(y1 - y0)) + 4}, map.clip);
    if (drawn.empty()) return;
    begin(around(cut(s.clip, ALL), map.clip), drawn, map);
    primitives.push_back(record(s));
    const uint32_t id = (uint32_t)primitives.size() - 1;
    const float wx = flat ? 0 : 1, wy = flat ? 1 : 0;
    quad({{x0, y0, 1, 0, 0, rgb(a), id}, {x1, y1, 1, 0, 0, rgb(b), id}, {x0 + wx, y0 + wy, 1, 0, 0, rgb(a), id}, {x1 + wx, y1 + wy, 1, 0, 0, rgb(b), id}});
    passes.back().runs.back().count += 6;
}

void DrawList::box(const Rect &r, uint32_t colour, const Primitive &p, bool covers)
{
    begin(r, r, WideMap(0, r, 0, nullptr, 0), covers);
    primitives.push_back(p);
    const uint32_t id = (uint32_t)primitives.size() - 1;
    const float l = (float)r.x, t = (float)r.y, e = (float)r.right(), b = (float)r.bottom();
    quad({{l, t, 1, 0, 0, colour, id}, {e, t, 1, 0, 0, colour, id}, {l, b, 1, 0, 0, colour, id}, {e, b, 1, 0, 0, colour, id}});
    passes.back().runs.back().count += 6;
}

void DrawList::fill(const Rect &where, uint8_t r, uint8_t g, uint8_t b)
{
    parts(where, [&](const Rect &part, int, int)
    {
        Primitive p;
        p.kind = FILL;
        box(part, r | (uint32_t)g << 8 | (uint32_t)b << 16, p, true);
    });
}

void DrawList::copy(const DrawState &s, int from_x, int from_y, const Rect &to)
{
    if (from_x == to.x && from_y == to.y && !s.set_mask) return;
    // Read as it was before the copy, also where it writes over itself
    if (open && has_drawn({from_x, from_y, to.w, to.h})) close();
    parts(to, [&](const Rect &part, int x, int y)
    {
        Primitive p = record(s);
        p.kind = COPY;
        p.x = from_x + (x - to.x) - part.x, p.y = from_y + (y - to.y) - part.y;
        box(part, 0, p, !s.check_mask);
        // the parts of one copy may overlap what they read: they stay in one pass, or read places not yet written
    });
}

void DrawList::upload(const DrawState &s, const Rect &where, const uint16_t *data)
{
    const int32_t at = (int32_t)pixels.size();
    pixels.insert(pixels.end(), data, data + (size_t)where.w * (size_t)where.h);
    parts(where, [&](const Rect &part, int x, int y)
    {
        Primitive p = record(s);
        p.kind = UPLOAD;
        p.x = part.x - (x - where.x), p.y = part.y - (y - where.y), p.clut_x = where.w, p.pixels = at;
        box(part, 0, p, !s.check_mask);
    });
}
}   // namespace ps1
