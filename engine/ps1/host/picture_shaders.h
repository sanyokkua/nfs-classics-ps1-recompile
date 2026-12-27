// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#pragma once

namespace ps1
{
inline const char *const PICTURE_SHADERS = R"metal(
#include <metal_stdlib>
using namespace metal;

struct Point { float4 position [[position]]; float2 uv; };
struct Values
{
    float2 from;            // size of the picture read, in pixels
    float2 to;              // size of the picture written
    float2 glow;            // size of the glow's picture
    float mode, sharpen;    // scale(): the filter, and how much
    float threshold, knee;  // down(): below 0: not the first step
    float crt, lines, vignette, seed;
    float bloom, flare, vibrance, punch;
    float brightness, contrast, saturation, gamma;
    float4 balance;         // colour factors; w: the film's curve
    float chroma, grain, deband, unused;
};
using Picture = texture2d<float>;
constexpr sampler smooth(filter::linear, address::clamp_to_edge);

vertex Point whole(uint id [[vertex_id]])       // one triangle over everything
{
    const float2 p = float2((id << 1) & 2, id & 2);
    return {float4(p.x * 2 - 1, 1 - p.y * 2, 0, 1), p};
}

static float3 at(Picture t, float2 place, float2 size) { return t.sample(smooth, clamp(place, 0.5, size - 0.5) / size).rgb; }
static float grey(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
static float noise(float2 q) { return fract(sin(dot(q, float2(12.9898, 78.233))) * 43758.5453); }

// Nearest, bilinear, or sharp bilinear: nearest to the largest whole multiple, then bilinear for the rest. Sharpening works on
// the picture's own pixels, before the scaling: after it, rows that fall between two of them come out as fine lines.
// Contrast-adaptive in the manner of AMD FidelityFX CAS (MIT).
fragment float4 scale(Point in [[stage_in]], constant Values &v [[buffer(0)]], Picture t [[texture(0)]])
{
    const float2 p = in.uv * v.from;
    float2 q = p;
    if (v.mode < 0.5) q = floor(p) + 0.5;
    else if (v.mode > 1.5)
    {
        const float2 k = max(floor(v.to / v.from), 1.0), f = fract(p) - 0.5, r = 0.5 - 0.5 / k;
        q = floor(p) + 0.5 + (f - clamp(f, -r, r)) * k;
    }
    float3 c = at(t, q, v.from);
    if (v.sharpen > 0)
    {
        const float3 n = at(t, q + float2(0, -1), v.from), s = at(t, q + float2(0, 1), v.from), e = at(t, q + float2(1, 0), v.from), w = at(t, q + float2(-1, 0), v.from);
        const float3 low = min(c, min(min(n, s), min(e, w))), high = max(c, max(max(n, s), max(e, w)));
        const float3 amount = -sqrt(saturate(min(low, 1 - high) / max(high, 1e-4))) / mix(8.0, 5.0, v.sharpen);
        c = saturate((c + amount * (n + s + e + w)) / (1 + 4 * amount));
    }
    return float4(c, 1);
}

// The glow: halved step by step, then doubled again; every size adds its part. The first step keeps the bright parts only.
static float3 bright(Picture t, float2 p, constant Values &v)
{
    float3 c = at(t, p, v.from);
    if (v.threshold >= 0)
    {
        const float most = max3(c.r, c.g, c.b);
        float soft = clamp(most - v.threshold + v.knee, 0.0, 2 * v.knee);
        soft = soft * soft / (4 * v.knee + 1e-4);
        c *= max(soft, most - v.threshold) / max(most, 1e-4);
    }
    return c;
}
fragment float4 down(Point in [[stage_in]], constant Values &v [[buffer(0)]], Picture t [[texture(0)]])
{
    const float2 p = in.uv * v.from;
    float3 sum = bright(t, p, v) * 4;
    for (int i = 0; i < 4; i++) sum += bright(t, p + float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1), v);
    return float4(sum / 8, 1);
}
fragment float4 up(Point in [[stage_in]], constant Values &v [[buffer(0)]], Picture t [[texture(0)]], Picture same [[texture(1)]])
{
    const float2 p = in.uv * v.from;
    float3 sum = at(t, p + float2(-2, 0), v.from) + at(t, p + float2(2, 0), v.from) + at(t, p + float2(0, -2), v.from) + at(t, p + float2(0, 2), v.from);
    for (int i = 0; i < 4; i++) sum += 2 * at(t, p + float2(i & 1 ? 1 : -1, i & 2 ? 1 : -1), v.from);
    return float4(sum / 12 + same.sample(smooth, in.uv).rgb, 1);
}

// Edge smoothing on the finished picture, in the manner of FXAA: finds an edge by brightness, walks along it to both ends, and
// moves the place it reads from over the edge by how near the end is.
static float light(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
fragment float4 soften(Point in [[stage_in]], constant Values &v [[buffer(0)]], Picture t [[texture(0)]])
{
#define L(x, y) light(at(t, p + float2(x, y), v.from))
    const float2 p = floor(in.uv * v.from) + 0.5;
    const float3 here = at(t, p, v.from);
    const float m = light(here), n = L(0, -1), s = L(0, 1), w = L(-1, 0), e = L(1, 0);
    const float high = max(m, max(max(n, s), max(w, e))), range = high - min(m, min(min(n, s), min(w, e)));
    if (range < max(0.0312, high * 0.125)) return float4(here, 1);
    const float nw = L(-1, -1), ne = L(1, -1), sw = L(-1, 1), se = L(1, 1);
#undef L
    float single = smoothstep(0.0, 1.0, saturate(abs((2 * (n + s + w + e) + nw + ne + sw + se) / 12 - m) / range));
    single = single * single * 0.75;
    const bool flat = abs(nw - 2 * w + sw) + 2 * abs(n - 2 * m + s) + abs(ne - 2 * e + se) >= abs(nw - 2 * n + ne) + 2 * abs(w - 2 * m + e) + abs(sw - 2 * s + se);
    const float l1 = flat ? n : w, l2 = flat ? s : e;
    const bool first = abs(l1 - m) >= abs(l2 - m);
    const float change = 0.25 * max(abs(l1 - m), abs(l2 - m)), middle = 0.5 * (m + (first ? l1 : l2));
    const float2 over = (flat ? float2(0, 1) : float2(1, 0)) * (first ? -1 : 1), along = flat ? float2(1, 0) : float2(0, 1);
    const float steps[12] = {1, 1, 1, 1, 1.5, 2, 2, 2, 2, 4, 8, 8};
    float2 a = p + over * 0.5 - along, b = p + over * 0.5 + along;
    float da = light(at(t, a, v.from)) - middle, db = light(at(t, b, v.from)) - middle;
    for (int i = 1; i < 12 && (abs(da) < change || abs(db) < change); i++)
    {
        if (abs(da) < change) a -= along * steps[i], da = light(at(t, a, v.from)) - middle;
        if (abs(db) < change) b += along * steps[i], db = light(at(t, b, v.from)) - middle;
    }
    const float to_a = dot(p - a, along), to_b = dot(b - p, along);
    const float end = to_a < to_b ? da : db;
    const float edge = (m - middle < 0) != (end < 0) ? 0.5 - min(to_a, to_b) / (to_a + to_b) : 0.0;
    return float4(at(t, p + over * max(edge, single), v.from), 1);
}

// Everything that is done to the finished picture's colours
fragment float4 finish(Point in [[stage_in]], constant Values &v [[buffer(0)]], Picture t [[texture(0)]], Picture glow [[texture(1)]])
{
    const float2 uv = in.uv, p = floor(uv * v.from) + 0.5;
    float3 c = at(t, p, v.from);
    if (v.deband > 0)                           // four places around differ by less than a step: their mean, and a little noise
    {
        const float turn = noise(p) * 2 * M_PI_F;
        const float2 o = float2(cos(turn), sin(turn)) * (v.from.y / max(v.lines, 1.0) * 2.5 + 1);
        const float3 a = at(t, p + o, v.from), b = at(t, p - o, v.from), d = at(t, p + float2(-o.y, o.x), v.from), e = at(t, p + float2(o.y, -o.x), v.from);
        const float3 most = max(max(abs(a - c), abs(b - c)), max(abs(d - c), abs(e - c)));
        if (all(most < v.deband)) c = (a + b + d + e) / 4 + (noise(p + 7.31) - 0.5) / 255;
    }
    if (v.chroma > 0)                           // red outwards, blue inwards, more towards the edges
    {
        const float2 d = (uv - 0.5) * 2, o = d * dot(d, d) * 0.5 * v.chroma;
        c.r = at(t, p + o, v.from).r, c.b = at(t, p - o, v.from).b;
    }
    if (v.bloom > 0) c = 1 - (1 - c) * (1 - min(at(glow, uv * v.glow, v.glow) * v.bloom, 1.0));
    if (v.flare > 0)                            // the bright parts mirrored through the middle, four times, and a ring
    {
        const float sizes[4] = {1, 0.55, -0.4, 1.6};
        const float3 tints[4] = {{1, 0.8, 0.55}, {0.6, 0.85, 1}, {0.85, 1, 0.7}, {1, 0.65, 0.9}};
        float3 sum = 0;
        for (int i = 0; i < 4; i++)
        {
            const float2 q = 0.5 + (0.5 - uv) * sizes[i];
            sum += at(glow, q * v.glow, v.glow) * tints[i] * (1 - smoothstep(0.0, 0.75, length(q - 0.5)));
        }
        sum += at(glow, (uv + normalize(0.5 - uv + 1e-5) * 0.3) * v.glow, v.glow) * float3(0.9, 0.9, 1) * 0.5;
        c = 1 - (1 - c) * (1 - min(sum * v.flare, 1.0));
    }
    if (v.vibrance != 0 || v.punch != 0)        // dull colours more than strong ones
    {
        c = mix(float3(grey(c)), c, 1 + v.vibrance * (1 - (max3(c.r, c.g, c.b) - min3(c.r, c.g, c.b))));
        c = saturate((c - 0.5) * (1 + v.punch) + 0.5);
    }
    c = mix(c, c * c * (3 - 2 * c), v.balance.w) * v.balance.rgb;
    c = mix(float3(grey(c)), c, 1 + v.saturation);
    c = (c - 0.5) * (1 + v.contrast) + 0.5;
    c = saturate(c + v.brightness * 0.5 * (1 - c * 0.5));
    if (v.gamma != 1) c = pow(c, 1 / v.gamma);
    if (v.crt > 0.5)
    {
        c *= mix(0.5, 1.12, pow(sin(M_PI_F * fract(uv.y * v.lines)), 0.7));
        if (v.crt > 1.5)
        {
            const int k = int(in.position.x) % 3;
            c *= float3(k == 0 ? 1 : 0.7, k == 1 ? 1 : 0.7, k == 2 ? 1 : 0.7) * 1.25;
        }
    }
    c *= 1 - v.vignette * dot(uv - 0.5, uv - 0.5) * 1.6;
    if (v.grain > 0) c += (noise(floor(in.position.xy) + float2(17, 31) * v.seed) - 0.5) * v.grain * (1 - abs(2 * grey(c) - 1) * 0.7);
    return float4(saturate(c), 1);
}

// The FPS meter's boxes, x y w h in the window's pixels
vertex float4 box_corner(uint n [[vertex_id]], uint i [[instance_id]], constant int4 *boxes [[buffer(0)]], constant float2 &window [[buffer(1)]])
{
    const float2 at = float2(boxes[i].xy) + float2(boxes[i].zw) * float2(n & 1, n >> 1);
    return float4(at.x / window.x * 2 - 1, 1 - at.y / window.y * 2, 0, 1);
}
fragment float4 box_colour(constant float4 &colour [[buffer(0)]]) { return colour; }
)metal";
}   // namespace ps1
