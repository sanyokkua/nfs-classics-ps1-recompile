#version 450
// Scales the game's picture to the output rectangle. Own code (GPL-3.0-or-later).
// mode 0 nearest, 1 bilinear, 2 sharp bilinear (nearest to the largest whole multiple, then bilinear for the rest:
// crisp pixels without uneven widths). Sharpening (c.x, 0..1) is done here, on the game's own pixels, before the
// scaling: done after it, on a picture scaled by a non-whole factor, it brings out the rows that fall between two
// source rows as fine horizontal lines (2026-12-09). Contrast-adaptive in the manner of AMD FidelityFX CAS (MIT).
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D tex;     // linear sampler
layout(push_constant) uniform PC { vec4 a; vec4 b; vec4 c; vec4 d; } pc;   // a: src size, tex size; b: mode, out size; c: sharpen
vec3 at(vec2 p, vec2 src, vec2 texsz) { return texture(tex, clamp(p, vec2(0.5), src - vec2(0.5)) / texsz).rgb; }
void main() {
    vec2 src = pc.a.xy, texsz = pc.a.zw, outsz = pc.b.yz;
    int mode = int(pc.b.x + 0.5);
    vec2 t = uv * src;
    vec2 q;
    if (mode == 0) {
        q = floor(t) + 0.5;
    } else if (mode == 2) {
        vec2 k = max(floor(outsz / src), vec2(1.0));
        vec2 f = fract(t) - 0.5;
        vec2 r = 0.5 - 0.5 / k;
        q = floor(t) + 0.5 + (f - clamp(f, -r, r)) * k;
    } else {
        q = t;
    }
    q = clamp(q, vec2(0.5), src - vec2(0.5));               // no bleeding from outside the picture
    vec3 c = at(q, src, texsz);
    if (pc.c.x > 0.0) {   // the same taps one source pixel apart: sharpening the source, then scaling it
        vec3 n = at(q + vec2(0, -1), src, texsz), s = at(q + vec2(0, 1), src, texsz);
        vec3 e = at(q + vec2(1, 0), src, texsz), w = at(q + vec2(-1, 0), src, texsz);
        vec3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w)));
        vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(1e-4)), 0.0, 1.0));
        vec3 wt = -amp / mix(8.0, 5.0, pc.c.x);
        c = clamp((c + wt * (n + s + e + w)) / (1.0 + 4.0 * wt), 0.0, 1.0);
    }
    outColor = vec4(c, 1.0);
}
