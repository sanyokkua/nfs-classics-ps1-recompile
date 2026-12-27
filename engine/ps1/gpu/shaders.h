// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The picture memory's shaders (Metal). A pixel of the picture memory is kept as four bytes: a 5-bit colour v as v * 8, a
// colour drawn in full depth as it is, the mask bit in alpha. So the console's 16-bit word can always be read back.
#pragma once

namespace ps1
{
inline const char *const SHADERS = R"metal(
#include <metal_stdlib>
using namespace metal;

constant int FILTER [[function_constant(0)]];                   // 0 nearest, 1 bilinear, 2 jinc, 3 edges

enum { SHADED, TEXTURED, FILL, UPLOAD, COPY };
enum { RAW = 1, TRANSPARENT = 2, DITHER = 4, SET_MASK = 8, CHECK_MASK = 16, LIMITS = 32 };

struct Corner { packed_float3 at; packed_float2 uv; uint colour; uint primitive; };
struct Primitive { int kind, flags; int2 at; int2 clut; int depth, blend; uint window; int pixels; int2 low, high, unused; };
struct View { int2 origin, size; int scale; int exact; int deep; int unused; };      // in pixels of the scaled memory

struct Point
{
    float4 position [[position]];
    float2 uv;
    float3 colour [[center_no_perspective]];
    uint primitive [[flat]];
};

vertex Point corner(uint id [[vertex_id]], const device Corner *corners [[buffer(0)]], constant View &view [[buffer(1)]])
{
    const device Corner &c = corners[id];
    // One for one, a pixel is judged at its corner as the console does; larger pictures in the middle of each pixel
    const float2 p = (c.at.xy * float(view.scale) + (view.exact ? 0.5 : 0.0) - float2(view.origin)) / float2(view.size);
    Point out;
    out.position = float4(float2(p.x * 2 - 1, 1 - p.y * 2) * c.at.z, 0, c.at.z);
    out.uv = c.uv;
    out.colour = float3(c.colour & 255, c.colour >> 8 & 255, c.colour >> 16 & 255);
    out.primitive = c.primitive;
    return out;
}

using Memory = texture2d<float, access::read>;

static int4 bytes(Memory memory, int2 at) { return int4(round(memory.read(uint2(at)) * 255)); }

static int word(Memory memory, int2 at, int scale)
{
    const int4 c = bytes(memory, (at & int2(1023, 511)) * scale);
    return c.r >> 3 | (c.g >> 3) << 5 | (c.b >> 3) << 10 | (c.a > 127 ? 0x8000 : 0);
}

// What textures are read from: the scaled memory, and its words one for one. Indices and palettes come from there: the same
// numbers, but close together and not a whole scaled pixel apart
struct Memories { Memory fine; texture2d<ushort, access::read> words; };

struct Texel { float4 colour; float bit; };                     // colour 0..255 and how much of it is there; the word's highest bit

static Texel texel(Memories memory, const device Primitive &p, constant View &view, int2 at)
{
    const int fine = p.depth == 2 ? view.scale : 1;             // a picture drawn before keeps its fine pixels
    if (p.flags & LIMITS) at = clamp(at, p.low * fine, p.high * fine + fine - 1);
    at += 256 * fine;
    int2 whole = at / fine;
    const int2 part = at - whole * fine;
    whole &= 255;
    whole = (whole & ~int2(p.window & 255, p.window >> 8 & 255)) | int2(p.window >> 16 & 255, p.window >> 24);
    int4 c;
    if (p.depth == 2)
    {
        c = bytes(memory.fine, ((p.at + whole) & int2(1023, 511)) * view.scale + part);
        c.a = c.a > 127;
    }
    else
    {
        const int shift = 2 - p.depth, bits = 4 << p.depth;
        const int packed_word = memory.words.read(uint2((p.at + int2(whole.x >> shift, whole.y)) & int2(1023, 511))).r;
        const int index = packed_word >> (whole.x & ((1 << shift) - 1)) * bits & ((1 << bits) - 1);
        const int w = memory.words.read(uint2((p.clut + int2(index, 0)) & int2(1023, 511))).r;
        c = int4((w & 31) << 3, (w >> 5 & 31) << 3, (w >> 10 & 31) << 3, w >> 15);
    }
    const bool there = any(c.rgb > 7) || c.a;
    return {there ? float4(float3(c.rgb), 1) : float4(0), float(c.a)};
}

static Texel weighed(Texel a, float w) { return {a.colour * w, a.bit * w}; }
static Texel sum(Texel a, Texel b) { return {a.colour + b.colour, a.bit + b.bit}; }
static Texel between(Texel a, Texel b, float t) { return {mix(a.colour, b.colour, t), mix(a.bit, b.bit, t)}; }

static Texel bilinear(Memories m, const device Primitive &p, constant View &view, float2 at)
{
    const float2 q = at - 0.5, f = fract(q);
    const int2 i = int2(floor(q));
    return between(between(texel(m, p, view, i), texel(m, p, view, i + int2(1, 0)), f.x),
                   between(texel(m, p, view, i + int2(0, 1)), texel(m, p, view, i + int2(1, 1)), f.x), f.y);
}

// Round kernel over 4 x 4 texels: two sines over the distance stand for the windowed jinc. What it adds beyond the four
// texels in the middle (rings) is taken back for the most part.
static Texel jinc(Memories m, const device Primitive &p, constant View &view, float2 at)
{
    const float A = 0.44 * M_PI_F, B = 0.82 * M_PI_F;
    const int2 middle = int2(floor(at - 0.5));
    Texel all = {float4(0), 0};
    float4 low = 255, high = 0;
    float weights = 0;
    for (int y = -1; y <= 2; y++)
        for (int x = -1; x <= 2; x++)
        {
            const Texel t = texel(m, p, view, middle + int2(x, y));
            const float r = distance(at, float2(middle + int2(x, y)) + 0.5);
            const float w = r < 1e-3 ? A * B : sin(r * A) * sin(r * B) / (r * r);
            all = sum(all, weighed(t, w)), weights += w;
            if (x >= 0 && x <= 1 && y >= 0 && y <= 1) low = min(low, t.colour), high = max(high, t.colour);
        }
    all = weighed(all, 1 / weights);
    all.colour = mix(all.colour, clamp(all.colour, low, high), 0.8);
    return all;
}

// How far two texels are apart for the eye: mostly brightness; one that is not there is far from one that is
static float apart(Texel a, Texel b)
{
    const float3 d = a.colour.rgb - b.colour.rgb;
    const float y = dot(d, float3(0.299, 0.587, 0.114));
    return abs(y) + 0.35 * abs(d.b - y) + 0.35 * abs(d.r - y) + 255 * abs(a.colour.a - b.colour.a);
}

// Slanted edges: in the quarter of the texel that `at` lies in, is there an edge that cuts its corner off? Compared are the
// differences along both diagonals. A cut corner takes the colour of the nearer neighbour.
static Texel edges(Memories m, const device Primitive &p, constant View &view, float2 at)
{
    const int2 e = int2(floor(at));
    const float2 in = at - float2(e) - 0.5;
    const int2 s = int2(in.x < 0 ? -1 : 1, in.y < 0 ? -1 : 1);
    const float2 q = abs(in);
#define T(x, y) texel(m, p, view, e + int2(x, y) * s)
    const Texel E = T(0, 0), F = T(1, 0), H = T(0, 1), I = T(1, 1);
    if (apart(E, F) < 1 || apart(E, H) < 1) return E;
    const Texel C = T(1, -1), G = T(-1, 1);
    const float along = apart(E, C) + apart(E, G) + apart(I, T(2, 0)) + apart(I, T(0, 2)) + 4 * apart(H, F);
    const float across = apart(H, T(-1, 0)) + apart(H, T(1, 2)) + apart(F, T(2, 1)) + apart(F, T(0, -1)) + 4 * apart(E, I);
#undef T
    if (along >= across) return E;
    const float to_g = apart(F, G), to_c = apart(H, C);
    float beyond = q.x + q.y - 0.5;                             // the line through the middles of two sides
    if (2 * to_g <= to_c) beyond = max(beyond, 0.5 * q.x + q.y - 0.25);         // a flat one goes on in the next texel
    if (2 * to_c <= to_g) beyond = max(beyond, q.x + 0.5 * q.y - 0.25);         // a steep one
    return between(E, apart(E, F) <= apart(E, H) ? F : H, smoothstep(-0.2, 0.2, beyond));
}

constant int DITHERS[16] = {-4, 0, -3, 1, 2, -2, 3, -1, -3, 1, -4, 0, 3, -1, 2, -2};

static int3 blend(int3 back, int3 front, int mode, int most)
{
    switch (mode)
    {
    case 0: return (back + front) >> 1;
    case 1: return min(back + front, most);
    case 2: return max(back - front, 0);
    default: return min(back + (front >> 2), most);
    }
}

fragment float4 pixel(Point in [[stage_in]], float4 old [[color(0)]], const device Primitive *primitives [[buffer(0)]],
                      constant View &view [[buffer(1)]], const device ushort *uploaded [[buffer(2)]], Memory memory [[texture(0)]],
                      texture2d<ushort, access::read> words [[texture(1)]])
{
    const device Primitive &p = primitives[in.primitive];
    if ((p.flags & CHECK_MASK) && old.a > 0.5) return old;
    const int2 at = int2(in.position.xy) + view.origin;
    const bool mask = p.flags & SET_MASK;

    if (p.kind == FILL)
    {
        int3 c = int3(in.colour);
        if (!view.deep) c &= 0xF8;
        return float4(float3(c) / 255, 0);
    }
    if (p.kind == UPLOAD)
    {
        const int2 place = at / view.scale - p.at;
        const int w = uploaded[p.pixels + place.y * p.clut.x + place.x];
        return float4(float3(int3(w & 31, w >> 5 & 31, w >> 10 & 31) << 3) / 255, mask || w >> 15);
    }
    if (p.kind == COPY)
    {
        const int2 size = int2(1024, 512) * view.scale;
        float4 c = memory.read(uint2((at + p.at * view.scale + size) % size));
        if (mask) c.a = 1;
        return c;
    }

    const int3 tint = int3(clamp(in.colour + (view.exact ? 0.5 : 0.001), 0.0, 255.0));
    int3 c = tint;
    float there = 1;
    bool bit = false, over = p.flags & TRANSPARENT;
    if (p.kind == TEXTURED)
    {
        const float2 uv = in.uv + (view.exact ? 0.5 : 0.0);
        const float2 place = uv * (p.depth == 2 ? view.scale : 1);
        const Memories from = {memory, words};
        Texel t;
        if (FILTER == 1) t = bilinear(from, p, view, place);
        else if (FILTER == 2) t = jinc(from, p, view, place);
        else if (FILTER == 3) t = edges(from, p, view, place);
        else t = texel(from, p, view, int2(floor(place)));
        there = clamp(t.colour.a, 0.0, 1.0);
        if (there < 0.5) return old;
        c = int3(clamp(t.colour.rgb / there + 0.001, 0.0, 255.0));
        bit = t.bit >= 0.5, over = over && bit;
        if (FILTER != 0 && !view.deep) c = min(c + 4, 255);     // to the nearest level: a filter gives values in between
        if (!view.deep) c &= 0xF8;
        if (!(p.flags & RAW)) c = c * tint >> 7;
    }
    int3 back = int3(round(old.rgb * 255));
    if (view.deep)
    {
        c = min(c, 255);
        if (over) c = blend(back, c, p.blend, 255);
    }
    else
    {
        if (p.flags & DITHER) c += DITHERS[(at.y & 3) * 4 + (at.x & 3)];
        c = clamp(c >> 3, 0, 31);
        if (over) c = blend(back >> 3, c, p.blend, 31);
        c <<= 3;
    }
    float3 out = float3(c);
    if (FILTER != 0 && there < 1) out = mix(float3(back), out, there);          // a soft border of what is cut out
    return float4(out / 255, mask || bit);
}

// The words of a part that was drawn
kernel void keep_words(uint2 id [[thread_position_in_grid]], constant int4 &part [[buffer(0)]], Memory memory [[texture(0)]],
                       texture2d<ushort, access::write> words [[texture(1)]])
{
    const int2 at = part.xy + int2(id);
    words.write(ushort(word(memory, at, part.z)), uint2(at));
}

struct Shown { int2 at, size; int scale; int deep; };           // at, size: in pixels of the console

kernel void show(uint2 id [[thread_position_in_grid]], constant Shown &shown [[buffer(0)]], Memory memory [[texture(0)]],
                 texture2d<float, access::write> out [[texture(1)]])
{
    if (shown.deep)                                             // three bytes a pixel, over the words' borders
    {
        const int2 first = int2(shown.at.x + int(id.x) * 3 / 2, shown.at.y + int(id.y));
        uint two = uint(word(memory, first, shown.scale)) | uint(word(memory, first + int2(1, 0), shown.scale)) << 16;
        if (id.x & 1) two >>= 8;
        out.write(float4(two & 255, two >> 8 & 255, two >> 16 & 255, 255) / 255, id);
        return;
    }
    const int2 size = int2(1024, 512) * shown.scale;
    int3 c = bytes(memory, (shown.at * shown.scale + int2(id)) % size).rgb;
    c = min(c + (c >> 5), 255);                                 // 31 * 8 is white
    out.write(float4(float3(c) / 255, 1), id);
}
)metal";
}   // namespace ps1
