// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "gp0.h"

#include <algorithm>
#include <cstdlib>

namespace ps1
{
Rect cut(const Rect &a, const Rect &b)
{
    const int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    const Rect r{x, y, std::min(a.right(), b.right()) - x, std::min(a.bottom(), b.bottom()) - y};
    return r.empty() ? Rect{} : r;
}
Rect around(const Rect &a, const Rect &b)
{
    if (a.empty()) return b;
    if (b.empty()) return a;
    const int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.right(), b.right()) - x, std::max(a.bottom(), b.bottom()) - y};
}
bool inside(const Rect &a, const Rect &b) { return a.x >= b.x && a.y >= b.y && a.right() <= b.right() && a.bottom() <= b.bottom(); }

namespace
{
int signed11(uint32_t bits) { return (int)(bits << 21) >> 21; }

void colour(Vertex &v, uint32_t word) { v.r = (uint8_t)word, v.g = (uint8_t)(word >> 8), v.b = (uint8_t)(word >> 16); }

Rect area(uint32_t at, uint32_t size)          // of copies and uploads: a size of 0 is the largest
{
    return {(int)(at & 1023), (int)(at >> 16 & 511), (int)((size - 1) & 1023) + 1, (int)(((size >> 16) - 1) & 511) + 1};
}

// Words of a command, the first one included; 0: it is run at once
int length(uint32_t word)
{
    const uint32_t op = word >> 24;
    switch (op >> 5)
    {
    case 0: return op == 2 ? 3 : 0;
    case 1:
    {
        const int corners = op & 8 ? 4 : 3;
        return 1 + corners * (op & 4 ? 2 : 1) + (op & 16 ? corners - 1 : 0);
    }
    case 2: return op & 16 ? 4 : 3;             // its first piece; a chain goes on by itself
    case 3: return 2 + (op & 4 ? 1 : 0) + ((op >> 3 & 3) == 0 ? 1 : 0);
    case 4: return 4;
    case 5: case 6: return 3;
    default: return 0;
    }
}
}   // namespace

void Commands::gp0(uint32_t word, uint32_t address)
{
    if (left_to_upload)
    {
        for (int half = 0; half < 2 && left_to_upload; half++, left_to_upload--) pixels.push_back((uint16_t)(word >> 16 * half));
        if (!left_to_upload) end_upload();
        return;
    }
    if (in_line) return line_word(word, address);
    if (words.empty())
    {
        needed = length(word);
        if (!needed)
        {
            if (word >> 29 == 7) run_environment(word);
            return;
        }
    }
    words.push_back({word, address});
    if ((int)words.size() < needed) return;
    run();
    words.clear();
}

void Commands::run()
{
    const uint32_t first = words[0].value;
    switch (first >> 29)
    {
    case 0:
        out.fill({(int)(words[1].value & 0x3F0), (int)(words[1].value >> 16 & 511), (int)((words[2].value & 1023) + 15) & ~15, (int)(words[2].value >> 16 & 511)},
                 (uint8_t)first, (uint8_t)(first >> 8), (uint8_t)(first >> 16));
        break;
    case 1: run_polygon(); break;
    case 2: run_line(); break;
    case 3: run_rectangle(); break;
    case 4: out.copy(now, words[1].value & 1023, words[1].value >> 16 & 511, area(words[2].value, words[3].value)); break;
    case 5:
        target = area(words[1].value, words[2].value);
        left_to_upload = (size_t)target.w * (size_t)target.h;
        pixels.clear();
        break;
    default: break;                             // picture memory to the processor: nothing to draw
    }
}

void Commands::end_upload()
{
    pixels.resize((size_t)target.w * (size_t)target.h);
    out.upload(now, target, pixels.data());
    pixels.clear();
}

Vertex Commands::corner(const Word &word) const
{
    Vertex v;
    v.x = signed11(word.value) + now.offset_x, v.y = signed11(word.value >> 16) + now.offset_y;
    v.word = word.value, v.address = word.address;
    return v;
}

void Commands::set_page(uint32_t bits)
{
    now.page_x = (int)(bits & 15) * 64, now.page_y = (int)(bits >> 4 & 1) * 256;
    now.blend = bits >> 5 & 3, now.depth = std::min(2, (int)(bits >> 7 & 3));
}

void Commands::run_polygon()
{
    const uint32_t first = words[0].value, op = first >> 24;
    const int count = op & 8 ? 4 : 3;
    const bool gouraud = op & 16, textured = op & 4;
    Vertex v[4];
    uint32_t tint = first, clut = 0;
    size_t at = 1;
    for (int i = 0; i < count; i++)
    {
        if (gouraud && i) tint = words[at++].value;
        v[i] = corner(words[at++]);
        colour(v[i], tint);
        if (!textured) continue;
        const uint32_t uv = words[at++].value;
        v[i].u = (uint8_t)uv, v[i].v = (uint8_t)(uv >> 8);
        if (i == 0) clut = uv >> 16;
        if (i == 1) set_page(uv >> 16);         // stays for what comes after it
    }
    DrawState s = now;
    s.gouraud = gouraud, s.textured = textured, s.raw = textured && op & 1, s.transparent = op & 2;
    s.clut_x = (int)(clut & 63) * 16, s.clut_y = clut >> 6 & 511;
    s.dither = now.dither && !s.raw && (gouraud || textured);
    out.polygon(s, v, count);
}

void Commands::run_rectangle()
{
    const uint32_t first = words[0].value, op = first >> 24;
    static const int SIZES[] = {0, 1, 8, 16};
    int w = SIZES[op >> 3 & 3], h = w;
    Vertex v = corner(words[1]);
    v.x = signed11((uint32_t)v.x), v.y = signed11((uint32_t)v.y);
    colour(v, first);
    DrawState s = now;
    s.textured = op & 4, s.raw = s.textured && op & 1, s.transparent = op & 2, s.gouraud = false, s.dither = false;
    size_t at = 2;
    if (s.textured)
    {
        const uint32_t uv = words[at++].value;
        v.u = (uint8_t)uv, v.v = (uint8_t)(uv >> 8);
        s.clut_x = (int)(uv >> 16 & 63) * 16, s.clut_y = uv >> 22 & 511;
    }
    if (!w) w = words[at].value & 1023, h = words[at].value >> 16 & 511;
    if (w && h) out.rectangle(s, v, w, h);
}

void Commands::run_line()
{
    const uint32_t first = words[0].value, op = first >> 24;
    const bool gouraud = op & 16;
    DrawState s = now;
    s.gouraud = gouraud, s.textured = s.raw = false, s.transparent = op & 2;
    Vertex a = corner(words[1]), b = corner(words[gouraud ? 3 : 2]);
    colour(a, first), colour(b, gouraud ? words[2].value : first);
    out.line(s, a, b);
    if (!(op & 8)) return;
    in_line = true, line_colour_next = gouraud, line_state = s, line_from = b, line_colour = first;
}

void Commands::line_word(uint32_t word, uint32_t address)
{
    if (line_state.gouraud == line_colour_next && (word & 0xF000F000) == 0x50005000)     // only where a new piece would begin
    {
        in_line = false;
        return;
    }
    if (line_colour_next)
    {
        line_colour = word, line_colour_next = false;
        return;
    }
    Vertex to = corner({word, address});
    colour(to, line_colour);
    out.line(line_state, line_from, to);
    line_from = to, line_colour_next = line_state.gouraud;
}

void Commands::run_environment(uint32_t word)
{
    switch (word >> 24)
    {
    case 0xE1:
        set_page(word);
        now.dither = word >> 9 & 1;
        break;
    case 0xE2:
        now.window_mask_x = (uint8_t)((word & 31) * 8), now.window_mask_y = (uint8_t)((word >> 5 & 31) * 8);
        now.window_x = (uint8_t)((word >> 10 & 31) * 8) & now.window_mask_x, now.window_y = (uint8_t)((word >> 15 & 31) * 8) & now.window_mask_y;
        break;
    case 0xE3:                                  // the far corner stays where it is
    {
        const int right = now.clip.right(), bottom = now.clip.bottom();
        now.clip.x = word & 1023, now.clip.y = word >> 10 & 511;
        now.clip.w = right - now.clip.x, now.clip.h = bottom - now.clip.y;
        break;
    }
    case 0xE4:
        now.clip.w = (int)(word & 1023) + 1 - now.clip.x, now.clip.h = (int)(word >> 10 & 511) + 1 - now.clip.y;
        break;
    case 0xE5: now.offset_x = signed11(word), now.offset_y = signed11(word >> 11); break;
    case 0xE6: now.set_mask = word & 1, now.check_mask = word >> 1 & 1; break;
    default: break;
    }
}

void Commands::set_mode(uint32_t bits)
{
    static const int WIDTHS[] = {256, 320, 512, 640}, DIVIDERS[] = {10, 8, 5, 4};
    shown.width = bits & 64 ? 368 : WIDTHS[bits & 3], shown.divider = bits & 64 ? 7 : DIVIDERS[bits & 3];
    shown.interlaced = bits & 32, shown.tall = (bits & 36) == 36, shown.pal = bits & 8, shown.deep = bits & 16;
}

void Commands::reset()
{
    words.clear(), pixels.clear();
    left_to_upload = 0, in_line = false;
}

void Commands::gp1(uint32_t word)
{
    switch (word >> 24 & 63)
    {
    case 0:
        reset();
        now = DrawState{};
        now.clip = {0, 0, 1, 1};
        shown = Display{};
        break;
    case 1:
        if (left_to_upload) end_upload();       // what came of it is there
        reset();
        break;
    case 3: shown.off = word & 1; break;
    case 5:
        if (const int x = word & 1023, y = word >> 10 & 511; x != shown.x || y != shown.y) shown.x = x, shown.y = y, out.next_picture();
        break;
    case 6: shown.x1 = word & 4095, shown.x2 = word >> 12 & 4095; break;
    case 7: shown.y1 = word & 1023, shown.y2 = word >> 10 & 1023; break;
    case 8: set_mode(word); break;
    default: break;
    }
}
}   // namespace ps1
