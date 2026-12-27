/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 sanyokkua and contributors */
#include "gpu.h"
#include <string.h>

/* ==== Times and choices ====
 * Everything the documentation gives only roughly, or not at all, is in this part. Times are in 1/100 CPU cycle. */

#define ALWAYS_INLINE static inline __attribute__((always_inline))
#define CYCLES(n) ((int64_t)(n) * 100)

/* What a primitive costs: setup in cycles, each row in cycles, each pixel in 1/100 cycle (measured, v2 chip, texels in
 * the cache). First index: flat, shaded, textured, textured and shaded; second: semi-transparent or mask check. */
typedef struct Cost { int16_t setup, row, pixel; } Cost;
static const Cost TRIANGLE[4][2] = {
    {{50, 2, 52}, {50, 5, 78}}, {{200, 2, 101}, {200, 3, 104}}, {{130, 2, 101}, {130, 3, 104}}, {{295, 2, 100}, {295, 3, 104}}};
static const Cost QUAD[4][2] = {
    {{50, 5, 53}, {50, 11, 79}}, {{335, 3, 102}, {335, 6, 104}}, {{215, 3, 102}, {215, 6, 104}}, {{490, 4, 101}, {490, 6, 104}}};
static const Cost RECTANGLE[2] = {{50, 2, 53}, {50, 8, 78}}; /* textured or not */

/* Until the DMA request comes back while a triangle is drawn, kinds as above */
static const int16_t TRIANGLE_REQUEST[4] = {35, 165, 130, 265};

enum {
    /* textures */
    MISS = 1000, MISS_SEMI = 1130,           /* 8 bytes read into the texture cache */
    PALETTE_LOW = 1500, PALETTE_HIGH = 24500, /* colours 0-15, colours 16-255 read into the palette cache */
    /* primitives */
    LEAST = 8700,                            /* no polygon or rectangle takes less */
    HIDDEN_ROW = 100,                        /* a row above the drawing area, or of a primitive wholly outside */
    SKIPPED_ROW = 100,                       /* a row left out in 480 line interlace */
    SMALL_1 = 256, SMALL_2 = 1024, SMALL_3 = 4096, /* small quads that are not flat take less: up to SMALL_1 pixels */
    LESS_1 = 30, LESS_2 = 15,                /* 30 percent, at SMALL_2 15 percent, from SMALL_3 on nothing */
    RECTANGLE_REQUEST = 1000, FILL_REQUEST = 1000,
    /* lines: each pixel, and each further row crossed, by direction */
    LINE_SETUP = 6000, LINE_SHADED = 6500,   /* the second comes on top */
    LINE_FLAT = 102, LINE_FLAT_SEMI = 100,
    LINE_X = 200, LINE_X_ROW = 220, LINE_X_ROW_SEMI = 470,
    LINE_Y = 490, LINE_Y_SEMI = 790,
    LINE_NEXT = 1300, LINE_NEXT_SHADED = 8000, /* a further piece of a poly-line: on top of its pixels; at least */
    LINE_REQUEST = 1500, LINE_REQUEST_SHADED = 8000, LINE_REQUEST_POINT = 12000,
    /* copies */
    FILL_SETUP = 3000, FILL_ROW = 500, FILL_PIXEL = 7,
    COPY_SETUP = 8000, COPY_ROW = 2400, COPY_PIXEL = 111, COPY_CHECK = 25, /* a row for each piece of 128 pixels */
    UPLOAD_SETUP = 8000, UPLOAD_ROW = 100, UPLOAD_WORD = 174,
    DOWNLOAD_SETUP = 4000, DOWNLOAD_ROW = 200, DOWNLOAD_WORD = 218,
    SETTING_TIME = 0,                        /* GP0(E1h-E6h), GP0(01h), GP0(1Fh) */
    /* the FIFO */
    FIFO = 16, ALMOST_FULL = 9,              /* places; GP1(04h)=1 requests below this count */
    TAKEN_AHEAD = 1,                         /* words behind a drawing primitive that are not counted */
    LIST_LEFT = 1,                           /* a linked list goes on with this many words still queued */
};

/* The video clock for one CPU cycle, in 1/451584. 709632 is the plain 11/7 of the older documentation. */
enum { CLOCK_PART = 451584, CLOCK_NTSC = 715909 /* 53.693175 MHz */, CLOCK_PAL = 709379 /* 53.203425 MHz */ };
/* A scanline in half video clocks: 3412.5 and 3405 (older documentation: 3413 and 3406) */
enum { LINE_NTSC = 6825, LINE_PAL = 6810 };
/* Scanlines: without interlace, and the long frame with it; the short one has one less */
enum { FRAME_NTSC = 263, LONG_NTSC = 263, FRAME_PAL = 314, LONG_PAL = 313 };

enum {
    LINE_TIE_UP = 1,    /* a line going up from left to right: a point halfway between two rows goes to the upper; 0: lower */
    LINE_TIE_RIGHT = 0, /* a steep line going to the left: halfway between two columns; 1: to the right one */
    KEEP_PALETTE = 1    /* a palette changed in video memory is seen only after GP0(01h) or another palette, as on the
                           console; 0: at once */
};

static int64_t part_of(int64_t cost, int percent) { return cost * percent / 100; }

/* ==== Small helpers ==== */

static int signed11(uint32_t v) { return (int)((v & 0x7FF) ^ 0x400) - 0x400; }
static int smaller(int a, int b) { return a < b ? a : b; }
static int larger(int a, int b) { return a > b ? a : b; }
static int distance(int a, int b) { return a < b ? b - a : a - b; }

static int pal(const PsxGpu *g) { return g->display >> 3 & 1; }
static int interlaced(const PsxGpu *g) { return g->display >> 5 & 1; }
static int tall(const PsxGpu *g) { return (g->display & 0x24) == 0x24; }

/* The lowest bit of the video memory row being shown: GPUSTAT bit 31 */
static unsigned row_bit(const PsxGpu *g)
{
    unsigned row = g->start_y;
    if (!g->in_vblank) row += tall(g) ? g->short_frame : (unsigned)(g->scanline - g->y1);
    return row & 1;
}

static void spend(PsxGpu *g, int64_t cost) { g->busy += cost >> g->speed; }

/* ==== Drawing ==== */

/* What one triangle or rectangle did, for its time */
typedef struct Work { uint32_t rows, hidden, skipped, pixels, misses, palette; } Work;

typedef struct Pen {
    PsxGpu *g;
    int left, top, right, bottom; /* the drawing area, both corners in it */
    int skip;                     /* rows whose lowest bit is this are not drawn, or -1 */
    int semi, blend, check, dither;
    unsigned set;                 /* 8000h or 0 */
    int depth;                    /* 0: 4 bits, 1: 8 bits, 2: 15 bits, -1: no texture */
    int raw;
    unsigned and_u, or_u, and_v, or_v;
    unsigned page_x, page_y;
    uint32_t last;                /* the 8 bytes of video memory read last */
    Work work;
} Pen;

static const int8_t DITHER[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
static const int8_t NO_DITHER[4] = {0, 0, 0, 0};

static Pen pen(PsxGpu *g, uint32_t op, int textured, int dithered)
{
    uint32_t a = g->setting[1], b = g->setting[2], w = g->setting[0];
    Pen p = {.g = g, .left = a & 1023, .top = a >> 10 & 511, .right = b & 1023, .bottom = b >> 10 & 511};
    p.skip = tall(g) && !(g->mode & 0x400) ? (int)row_bit(g) : -1;
    p.semi = op >> 1 & 1, p.blend = g->mode >> 5 & 3;
    p.set = g->mask & 1 ? 0x8000 : 0, p.check = g->mask >> 1 & 1;
    p.raw = textured && (op & 1);
    p.dither = dithered && !p.raw && (g->mode & 0x200);
    p.depth = textured ? smaller(g->mode >> 7 & 3, 2) : -1;
    p.page_x = (g->mode & 15) * 64, p.page_y = (g->mode >> 4 & 1) * 256;
    p.and_u = ~((w & 31) * 8) & 255, p.or_u = (w >> 10 & w & 31) * 8;
    p.and_v = ~((w >> 5 & 31) * 8) & 255, p.or_v = (w >> 15 & w >> 5 & 31) * 8;
    return p;
}

static void load_colours(PsxGpu *g, uint32_t from, unsigned first, unsigned end)
{
    const uint16_t *row = g->vram[from >> 6 & 511];
    unsigned x = (from & 63) * 16;
    for (unsigned i = first; i < end; i++) g->clut[i] = row[(x + i) & 1023];
}

/* Makes the palette a texture needs ready; returns the time. */
static uint32_t palette(PsxGpu *g, int depth, uint32_t attribute)
{
    uint32_t from = (attribute & 0x7FFF) | 0x10000, cost = 0;
    if (depth != 0 && depth != 1) return 0;
    if (!KEEP_PALETTE || g->clut_low != from) load_colours(g, from, 0, 16);
    if (g->clut_low != from) cost += PALETTE_LOW;
    g->clut_low = from;
    if (depth == 0) return cost;
    if (!KEEP_PALETTE || g->clut_high != from) load_colours(g, from, 16, 256);
    if (g->clut_high != from) cost += PALETTE_HIGH;
    g->clut_high = from;
    return cost;
}

/* The entry of the texture cache for a texel; it holds the 8 bytes with this number. */
static inline unsigned entry(int depth, unsigned u, unsigned v)
{
    return depth == 0 ? (v & 63) << 2 | (u >> 4 & 3) : depth == 1 ? (v & 31) << 3 | (u >> 3 & 7) : (v & 31) << 3 | (u >> 2 & 7);
}

/* u and v after the texture window */
ALWAYS_INLINE unsigned texel(Pen *p, int depth, unsigned u, unsigned v)
{
    PsxGpu *g = p->g;
    unsigned x = (p->page_x + (u >> (2 - depth))) & 1023, y = p->page_y + v;
    uint32_t part = (y << 8 | x >> 2) + 1;
    if (part != p->last) {
        uint32_t *held = &g->cached[entry(depth, u, v)];
        p->last = part;
        if (*held != part) *held = part, p->work.misses++;
    }
    unsigned word = g->vram[y][x];
    if (depth == 0) return g->clut[word >> (u & 3) * 4 & 15];
    if (depth == 1) return g->clut[word >> (u & 1) * 8 & 255];
    return word;
}

/* Colours are 5 bits each, bit 15 clear. */
static inline unsigned mix(int blend, unsigned back, unsigned front)
{
    unsigned sum, over;
    switch (blend) {
    case 0: return (back >> 1 & 0x3DEF) + (front >> 1 & 0x3DEF) + (back & front & 0x0421);
    case 2: {
        unsigned out = 0;
        for (int i = 0; i < 15; i += 5) {
            int c = (int)(back >> i & 31) - (int)(front >> i & 31);
            out |= (unsigned)larger(c, 0) << i;
        }
        return out;
    }
    case 3: front = front >> 2 & 0x1CE7; break;
    }
    /* Added with a gap above each colour for the carry */
    back = (back & 0x7C1F) | (back & 0x03E0) << 16, front = (front & 0x7C1F) | (front & 0x03E0) << 16;
    sum = back + front, over = sum & 0x04008020;
    sum = (sum | (over - (over >> 5))) & 0x03E07C1F;
    return (sum | sum >> 16) & 0x7FFF;
}

static inline void put(const Pen *p, uint16_t *at, unsigned colour, unsigned bit15, int semi)
{
    unsigned back = *at;
    if (p->check && back & 0x8000) return;
    if (semi) colour = mix(p->blend, back & 0x7FFF, colour);
    *at = (uint16_t)(colour | bit15 | p->set);
}

/* Red, green, blue and nothing: a colour at a time is twice as fast as each value alone. */
typedef int32_t Four __attribute__((vector_size(16)));
typedef uint32_t Wrapping __attribute__((vector_size(16))); /* for sums that may run over */

/* 8 bits each, limited to what fits, to 5 bits each */
static inline unsigned packed(Four v)
{
    v = __builtin_elementwise_min(__builtin_elementwise_max(v, (Four){0}), (Four){255, 255, 255, 0});
    return (unsigned)__builtin_reduce_or(v >> 3 << (Four){0, 5, 10, 0});
}

static inline Four three(uint32_t colour) { return (Four){colour & 255, colour >> 8 & 255, colour >> 16 & 255, 0}; }

static inline void put_texel(const Pen *p, uint16_t *at, unsigned t, Four shade, int dither)
{
    if (!t) return; /* transparent */
    Four parts = ((Four){0} + (int)t) >> (Four){0, 5, 10, 0} & 31;
    put(p, at, p->raw ? t & 0x7FFF : packed((parts * shade >> 4) + dither), t & 0x8000, p->semi && t & 0x8000);
}

/* ---- polygons ---- */

typedef struct Corner { int x, y; int part[5]; } Corner; /* part: red, green, blue, u, v */

enum { PART_BITS = 12, HALF = 1 << (PART_BITS - 1) }; /* fraction of an interpolated value (measured) */

/* The first whole x at or right of the edge from a to b in row y, a.y <= y < b.y */
static int edge(const Corner *a, const Corner *b, int y)
{
    int height = b->y - a->y, over = (b->x - a->x) * (y - a->y), whole = over / height;
    return a->x + whole + (over % height > 0);
}

/* Values at the row's first pixel, and what is added for each pixel to the right; they may wrap around on the way. */
typedef struct Slope { uint32_t at[5]; uint32_t right[5]; } Slope;

/* depth and plain are constants where this is called, which makes a loop for each case. plain: neither semi-transparent
 * nor raw, no mask check. */
ALWAYS_INLINE void span(Pen *pen, int depth, int plain, uint16_t *row, int x, int end, const Slope *s,
                        const int8_t *dither)
{
    Pen p = *pen; /* a copy of its own stays in registers */
    uint32_t u = s->at[3], v = s->at[4];
    const uint32_t u1 = s->right[3], v1 = s->right[4];
    Four colour = {(int32_t)s->at[0], (int32_t)s->at[1], (int32_t)s->at[2], 0};
    const Four right = {(int32_t)s->right[0], (int32_t)s->right[1], (int32_t)s->right[2], 0};
    if (plain) p.semi = p.raw = p.check = 0;
    for (; x < end; x++) {
        Four shade = colour >> PART_BITS;
        int d = dither[x & 3];
        colour = (Four)((Wrapping)colour + (Wrapping)right);
        if (depth < 0) put(&p, row + x, packed(shade + d), 0, p.semi);
        else {
            unsigned tu = (u >> PART_BITS & p.and_u) | p.or_u, tv = (v >> PART_BITS & p.and_v) | p.or_v;
            put_texel(&p, row + x, texel(&p, depth, tu, tv), shade, d);
            u += u1, v += v1;
        }
    }
    pen->last = p.last, pen->work.misses = p.work.misses;
}

static void any_span(Pen *p, uint16_t *row, int x, int end, const Slope *s, const int8_t *dither)
{
    int plain = !p->semi && !p->raw && !p->check;
    switch (p->depth * 2 + plain) {
    case 0: span(p, 0, 0, row, x, end, s, dither); break;
    case 1: span(p, 0, 1, row, x, end, s, dither); break;
    case 2: span(p, 1, 0, row, x, end, s, dither); break;
    case 3: span(p, 1, 1, row, x, end, s, dither); break;
    case 4: span(p, 2, 0, row, x, end, s, dither); break;
    case 5: span(p, 2, 1, row, x, end, s, dither); break;
    case -1: span(p, -1, 1, row, x, end, s, dither); break;
    default: span(p, -1, 0, row, x, end, s, dither); break;
    }
}

static Work triangle(Pen *p, const Corner *c)
{
    const Corner *a = &c[0], *b = &c[1], *e = &c[2], *t, *from = a;
    Slope s = {{0}, {0}};
    uint32_t down[5];
    p->work = (Work){0}, p->last = 0;
    for (int i = 0; i < 3; i++) {
        const Corner *one = &c[i], *two = &c[(i + 1) % 3];
        if (distance(one->x, two->x) > 1023 || distance(one->y, two->y) > 511) return p->work;
        if (one->x < from->x || (one->x == from->x && one->y < from->y)) from = one;
    }
    if (a->y > b->y) t = a, a = b, b = t;
    if (b->y > e->y) t = b, b = e, e = t;
    if (a->y > b->y) t = a, a = b, b = t;
    int64_t area = (int64_t)(b->x - a->x) * (e->y - a->y) - (int64_t)(e->x - a->x) * (b->y - a->y);
    if (!area) return p->work;
    for (int i = 0; i < 5; i++) {
        /* Rounded toward 0 (measured), and counted from the leftmost corner (measured) */
        int64_t one = b->part[i] - a->part[i], two = e->part[i] - a->part[i];
        s.right[i] = (uint32_t)((one * (e->y - a->y) - two * (b->y - a->y)) * (1 << PART_BITS) / area);
        down[i] = (uint32_t)((two * (b->x - a->x) - one * (e->x - a->x)) * (1 << PART_BITS) / area);
    }
    int seen = 0, first = larger(a->y, p->top), last = smaller(e->y - 1, p->bottom);
    for (int y = first; y <= last; y++) {
        int x = edge(a, e, y), end = y < b->y ? edge(a, b, y) : edge(b, e, y);
        if (x > end) {
            int swap = x;
            x = end, end = swap;
        }
        x = larger(x, p->left), end = smaller(end, p->right + 1);
        if (x >= end) continue;
        seen = 1;
        if ((y & 1) == p->skip) {
            p->work.skipped++;
            continue;
        }
        p->work.rows++, p->work.pixels += (uint32_t)(end - x);
        for (int i = 0; i < 5; i++)
            s.at[i] = ((uint32_t)from->part[i] << PART_BITS) + HALF + s.right[i] * (uint32_t)(x - from->x) +
                      down[i] * (uint32_t)(y - from->y);
        any_span(p, p->g->vram[y & 511], x, end, &s, p->dither ? DITHER[y & 3] : NO_DITHER);
    }
    p->work.hidden = (uint32_t)larger((seen ? smaller(e->y, p->top) : e->y) - a->y, 0);
    return p->work;
}

static int64_t cost_of(const Cost *c, const Work *w, uint32_t half_rows, int semi)
{
    return CYCLES(c->setup) + CYCLES(c->row) * half_rows / 2 + (int64_t)c->pixel * w->pixels + (int64_t)HIDDEN_ROW * w->hidden +
           (int64_t)SKIPPED_ROW * w->skipped + (int64_t)(semi ? MISS_SEMI : MISS) * w->misses + w->palette;
}

static int64_t at_least(int64_t cost) { return cost < LEAST ? LEAST : cost; }

/* Percent of the full time that a quad takes */
static int small_quad(uint32_t pixels)
{
    int n = (int)pixels;
    if (n <= SMALL_1) return 100 - LESS_1;
    if (n <= SMALL_2) return 100 - LESS_1 + (LESS_1 - LESS_2) * (n - SMALL_1) / (SMALL_2 - SMALL_1);
    if (n <= SMALL_3) return 100 - LESS_2 + LESS_2 * (n - SMALL_2) / (SMALL_3 - SMALL_2);
    return 100;
}

/* The triangle of a polygon command that starts at corner first: 0, or 1 for a quad's second one */
static void polygon(PsxGpu *g, int first)
{
    uint32_t op = g->command[0] >> 24;
    int shaded = op >> 4 & 1, textured = op >> 2 & 1, kind = textured * 2 + shaded, size = 1 + shaded + textured;
    int dx = signed11(g->setting[3]), dy = signed11(g->setting[3] >> 11);
    Corner c[3];
    uint32_t colours = 0;
    if (textured && !first) {
        uint32_t page = g->command[size + 2] >> 16; /* of the second corner; stays for what comes after */
        g->mode = (g->mode & ~0x9FFu) | (page & 0x9FF);
    }
    Pen p = pen(g, op, textured, shaded || textured);
    if (textured && !first) colours = palette(g, p.depth, g->command[2] >> 16);
    for (int i = 0; i < 3; i++) {
        const uint32_t *w = &g->command[(first + i) * size + !shaded];
        uint32_t colour = shaded ? *w++ : g->command[0], uv = textured ? w[1] : 0;
        c[i] = (Corner){signed11(w[0]) + dx, signed11(w[0] >> 16) + dy,
                        {colour & 255, colour >> 8 & 255, colour >> 16 & 255, uv & 255, uv >> 8 & 255}};
    }
    Work w = triangle(&p, c);
    w.palette = colours;
    int semi = p.semi || p.check, quad = op >> 3 & 1;
    if (!first) {
        int64_t cost = at_least(cost_of(&TRIANGLE[kind][semi], &w, w.rows * 2, semi));
        g->first_time = cost, g->first_rows = w.rows, g->first_hidden = w.hidden + w.skipped;
        g->first_pixels = w.pixels, g->first_misses = w.misses, g->first_palette = colours;
        g->setup = quad ? 0 : CYCLES(TRIANGLE_REQUEST[kind]) >> g->speed;
        spend(g, cost);
        return;
    }
    /* The documented times are for the whole quad; its first triangle takes the time of a single one. */
    uint32_t rows = w.rows + g->first_rows;
    w.hidden += g->first_hidden, w.pixels += g->first_pixels, w.misses += g->first_misses, w.palette = g->first_palette;
    int64_t cost = at_least(cost_of(&QUAD[kind][semi], &w, rows, semi));
    if (kind) cost = part_of(cost, small_quad(w.pixels));
    if (cost > g->first_time) spend(g, cost - g->first_time);
}

/* ---- rectangles ---- */

ALWAYS_INLINE void texture_row(Pen *p, int depth, uint16_t *row, int x, int from, int end, unsigned u,
                               unsigned v, int flip, Four shade)
{
    /* Drawn in pairs of pixels, counted from the rectangle's own left side: the second one takes the texel right of the
     * first, but never from the next part of the cache. That shows only when u starts odd. */
    unsigned part = 15u >> depth;
    for (int i = from; i < end; i++) {
        unsigned at = flip ? u - (unsigned)i : u + (unsigned)(i & ~1);
        at = (at & p->and_u) | p->or_u;
        if (!flip && i & 1 && (at & part) != part) at++;
        put_texel(p, row + x + i, texel(p, depth, at, v), shade, 0);
    }
}

static void rectangle(PsxGpu *g)
{
    static const uint8_t SIZES[4] = {0, 1, 8, 16};
    uint32_t first = g->command[0], op = first >> 24, uv = g->command[2];
    int textured = op >> 2 & 1, w = SIZES[op >> 3 & 3], h = w;
    int x = signed11(g->command[1] + g->setting[3]), y = signed11((g->command[1] >> 16) + (g->setting[3] >> 11));
    Four shade = three(first);
    if (!w) w = g->command[2 + textured] & 1023, h = g->command[2 + textured] >> 16 & 511;
    Pen p = pen(g, op, textured, 0);
    if (textured) p.work.palette = palette(g, p.depth, uv >> 16);
    int from = larger(p.left - x, 0), end = smaller(p.right + 1 - x, w), top = larger(p.top - y, 0),
        bottom = smaller(p.bottom + 1 - y, h);
    int flip_x = g->mode >> 12 & 1, flip_y = g->mode >> 13 & 1;
    unsigned u = (uv & 255) | (unsigned)flip_x, flat = packed(shade);
    if (from < end)
        for (int j = top; j < bottom; j++) {
            uint16_t *row = g->vram[(y + j) & 511];
            if (((y + j) & 1) == p.skip) {
                p.work.skipped++;
                continue;
            }
            unsigned v = (uv >> 8) + (unsigned)(flip_y ? -j : j);
            v = (v & p.and_v) | p.or_v;
            switch (p.depth) {
            case 0: texture_row(&p, 0, row, x, from, end, u, v, flip_x, shade); break;
            case 1: texture_row(&p, 1, row, x, from, end, u, v, flip_x, shade); break;
            case 2: texture_row(&p, 2, row, x, from, end, u, v, flip_x, shade); break;
            default:
                for (int i = from; i < end; i++) put(&p, row + x + i, flat, 0, p.semi);
            }
            p.work.rows++, p.work.pixels += (uint32_t)(end - from);
        }
    p.work.hidden = (uint32_t)(from < end && top < bottom ? top : h);
    int semi = p.semi || p.check;
    g->setup = RECTANGLE_REQUEST >> g->speed;
    spend(g, at_least(cost_of(&RECTANGLE[semi], &p.work, p.work.rows * 2, semi)));
}

/* ---- lines ---- */

/* From corner a to corner b, words as in the command; further: a poly-line's second or later piece */
static void line(PsxGpu *g, uint32_t a, uint32_t colour_a, uint32_t b, uint32_t colour_b, int further)
{
    uint32_t op = g->command[0] >> 24;
    int dx = signed11(b) - signed11(a), dy = signed11(b >> 16) - signed11(a >> 16), semi, shaded = op >> 4 & 1;
    int wide = distance(dx, 0) >= distance(dy, 0), n = larger(distance(dx, 0), distance(dy, 0)), half = larger(n, 1);
    int pixels = 0, before = 0, rows = distance(dy, 0);
    Pen p = pen(g, op, 0, 1);
    semi = p.semi || p.check;
    if (distance(dx, 0) <= 1023 && distance(dy, 0) <= 511) {
        if (wide ? dx < 0 : dy < 0) { /* drawn from left to right, steep ones from top to bottom */
            uint32_t swap = a;
            a = b, b = swap, swap = colour_a, colour_a = colour_b, colour_b = swap;
            dx = -dx, dy = -dy;
        }
        int x = signed11(a) + signed11(g->setting[3]), y = signed11(a >> 16) + signed11(g->setting[3] >> 11);
        Four at = (three(colour_a) << PART_BITS) + HALF, step = (three(colour_b) - three(colour_a)) * (1 << PART_BITS) / half;
        /* The other direction is rounded to the nearest. Halfway between two (measured for lines to the lower right): the
         * lower row, but the left column. */
        int slope = wide ? dy : dx, up = wide ? slope > 0 || !LINE_TIE_UP : slope < 0 && LINE_TIE_RIGHT;
        for (int i = 0; i <= n; i++) {
            int over = 2 * slope * i + half - !up, across = over / (2 * half) - (over % (2 * half) < 0);
            int px = wide ? x + i : x + across, py = wide ? y + across : y + i;
            if (px >= p.left && px <= p.right && py >= p.top && py <= p.bottom) {
                pixels++;
                if ((py & 1) != p.skip) {
                    int d = p.dither ? DITHER[py & 3][px & 3] : 0;
                    put(&p, &g->vram[py & 511][px], packed((at >> PART_BITS) + d), 0, p.semi);
                }
            } else if (!pixels) before++;
            at += step;
        }
    }
    int64_t cost;
    if (!rows) cost = (int64_t)pixels * (semi ? LINE_FLAT_SEMI : LINE_FLAT);
    else if (wide) cost = (int64_t)pixels * LINE_X + (int64_t)(semi ? LINE_X_ROW_SEMI : LINE_X_ROW) * pixels * rows / n;
    else cost = (int64_t)pixels * (semi ? LINE_Y_SEMI : LINE_Y);
    if (n) cost += (int64_t)before * (100 + 100 * smaller(distance(dx, 0), distance(dy, 0)) / n);
    if (further) {
        cost += LINE_NEXT;
        if (shaded && cost < LINE_NEXT_SHADED) cost = LINE_NEXT_SHADED;
    } else cost += LINE_SETUP + (shaded ? LINE_SHADED : 0);
    if (!g->line) g->setup = (shaded ? n ? LINE_REQUEST_SHADED : LINE_REQUEST_POINT : LINE_REQUEST) >> g->speed;
    spend(g, cost);
}

/* ---- fill and copy ---- */

static void fill(PsxGpu *g)
{
    uint32_t c = g->command[0];
    unsigned x = g->command[1] & 0x3F0, y = g->command[1] >> 16 & 511;
    unsigned w = ((g->command[2] & 1023) + 15) & ~15u, h = g->command[2] >> 16 & 511, rows = 0;
    uint16_t colour = (uint16_t)((c >> 3 & 31) | (c >> 11 & 31) << 5 | (c >> 19 & 31) << 10);
    int skip = tall(g) && !(g->mode & 0x400) ? (int)row_bit(g) : -1;
    for (unsigned j = 0; w && j < h; j++) {
        uint16_t *row = g->vram[(y + j) & 511];
        if ((int)((y + j) & 1) == skip) continue;
        for (unsigned i = 0; i < w; i++) row[(x + i) & 1023] = colour;
        rows++;
    }
    g->setup = FILL_REQUEST >> g->speed;
    spend(g, FILL_SETUP + (int64_t)FILL_ROW * rows + (int64_t)FILL_PIXEL * rows * w);
}

static void store(PsxGpu *g, uint16_t *at, unsigned value)
{
    if (!(g->mask & 2 && *at & 0x8000)) *at = (uint16_t)(value | (g->mask & 1) << 15);
}

static void copy(PsxGpu *g)
{
    uint32_t from = g->command[1], to = g->command[2], size = g->command[3];
    unsigned w = ((size - 1) & 1023) + 1, h = ((size >> 16) - 1 & 511) + 1, pieces = (w + 127) / 128;
    for (unsigned j = 0; j < h; j++) {
        const uint16_t *source = g->vram[((from >> 16) + j) & 511];
        uint16_t *target = g->vram[((to >> 16) + j) & 511], piece[128];
        /* 128 pixels are read, then written: that decides what a copy onto itself gives */
        for (unsigned i = 0; i < w; i += 128) {
            unsigned n = w - i < 128 ? w - i : 128;
            for (unsigned k = 0; k < n; k++) piece[k] = source[(from + i + k) & 1023];
            for (unsigned k = 0; k < n; k++) store(g, &target[(to + i + k) & 1023], piece[k]);
        }
    }
    memset(g->cached, 0, sizeof g->cached);
    spend(g, COPY_SETUP + (int64_t)COPY_ROW * h * pieces + (int64_t)(COPY_PIXEL + (g->mask & 2 ? COPY_CHECK : 0)) * w * h);
}

/* ---- image data from and to the CPU ---- */

static void start_move(PsxGpu *g, int to_cpu)
{
    uint32_t at = g->command[1], size = g->command[2];
    g->move_x = at & 1023, g->move_y = at >> 16 & 511;
    g->move_w = (uint16_t)(((size - 1) & 1023) + 1), g->move_h = (uint16_t)((((size >> 16) - 1) & 511) + 1);
    g->move_col = g->move_row = 0;
    g->move_left = (uint32_t)g->move_w * g->move_h;
    g->reading = (uint8_t)to_cpu;
    g->pace = 0;
    memset(g->cached, 0, sizeof g->cached);
    spend(g, to_cpu ? DOWNLOAD_SETUP : UPLOAD_SETUP);
}

static uint16_t *move_at(PsxGpu *g) { return &g->vram[(g->move_y + g->move_row) & 511][(g->move_x + g->move_col) & 1023]; }

/* The next pixel; returns 1 when a row is complete. */
static int move_on(PsxGpu *g)
{
    g->move_left--;
    if (++g->move_col < g->move_w || !g->move_left) return !g->move_left; /* at the end the place stays on the last row */
    g->move_col = 0, g->move_row++;
    return 1;
}

static void image_word(PsxGpu *g, uint32_t word)
{
    int64_t cost = UPLOAD_WORD;
    for (int half = 0; half < 2 && g->move_left; half++, word >>= 16) {
        store(g, move_at(g), word & 0xFFFF);
        if (move_on(g)) cost += UPLOAD_ROW;
    }
    spend(g, cost);
}

static uint32_t next_image_word(const PsxGpu *g)
{
    unsigned row = g->move_row, col = g->move_col;
    uint32_t low = g->vram[(g->move_y + row) & 511][(g->move_x + col) & 1023];
    /* With an odd number of pixels the last word also has the pixel right of the last one. */
    if (++col >= g->move_w && g->move_left > 1) col = 0, row++;
    return low | (uint32_t)g->vram[(g->move_y + row) & 511][(g->move_x + col) & 1023] << 16;
}

/* ==== GP0 words ==== */

static int kept_word(uint32_t op) { return op >= 0xE3 && op <= 0xE5; } /* waits in order, takes no space */
static int no_command(uint32_t op) { return !op || (op >= 4 && op < 0x1F) || op == 0xE0 || op >= 0xE7; }
static int is_end(uint32_t word) { return (word & 0xF000F000) == 0x50005000; }

/* Words of a command, its first piece for a poly-line, without image data */
static int length(uint32_t op)
{
    int shaded = op >> 4 & 1, textured = op >> 2 & 1;
    switch (op >> 5) {
    case 0: return op == 2 ? 3 : 1;
    case 1: return 1 + (op & 8 ? 4 : 3) * (1 + shaded + textured) - shaded;
    case 2: return 3 + shaded;
    case 3: return 2 + textured + !(op & 0x18);
    case 4: return 4;
    case 5: case 6: return 3;
    }
    return 1;
}

static void walk(PsxGpuWalk *w, uint32_t word)
{
    int chain = w->op >> 5 == 2 && w->op & 8, shaded = w->op >> 4 & 1;
    switch (w->stage) {
    case 0:
        w->op = (uint8_t)(word >> 24), w->left = (uint32_t)length(w->op) - 1, w->stage = w->left != 0;
        break;
    case 1:
        if (--w->left) break;
        w->stage = chain ? 2 : 0;
        if (w->op >> 5 == 5) {
            w->left = ((((word - 1) & 1023) + 1) * (((word >> 16) - 1 & 511) + 1) + 1) / 2;
            w->stage = 4;
        }
        break;
    case 2: w->stage = is_end(word) ? 0 : shaded ? 3 : 2; break;
    case 3: w->stage = 2; break;
    case 4:
        if (!--w->left) w->stage = 0;
        break;
    }
}

/* The newest word belongs to a polygon or line that is not complete: that alone stops the DMA request. */
static int in_primitive(const PsxGpu *g)
{
    return g->tail.stage && g->tail.stage < 4 && (g->tail.op >> 5 == 1 || g->tail.op >> 5 == 2);
}

/* Words that count as being in the FIFO. During a quad's first triangle all its words but one corner's count. */
static int counted(const PsxGpu *g)
{
    static const uint8_t KEPT[4] = {4, 6, 7, 9}; /* flat, shaded, textured, both */
    if (g->quad) {
        uint32_t op = g->command[0] >> 24;
        int own = g->need - g->have; /* the last corner, if it has arrived, is still in the queue */
        return KEPT[(op >> 1 & 2) | (op >> 4 & 1)] + larger(g->queue_spaced - own, 0);
    }
    return g->busy > 0 && !g->reading && g->queue_spaced ? g->queue_spaced - TAKEN_AHEAD : g->queue_spaced;
}

static uint32_t pop(PsxGpu *g)
{
    uint32_t word = g->queue[g->queue_first], bit = 1u << g->queue_first;
    g->queue[g->queue_first] = 0;
    if (g->queue_free & bit) g->queue_free &= ~bit;
    else g->queue_spaced--;
    g->queue_first = (g->queue_first + 1) % PSX_GPU_QUEUE;
    g->queue_count--;
    return word;
}

static void set_irq(PsxGpu *g, int level)
{
    if (g->irq_flag == level) return;
    g->irq_flag = (uint8_t)level;
    if (g->irq) g->irq(g->user, level);
}

static void run_command(PsxGpu *g)
{
    uint32_t word = g->command[0], op = word >> 24;
    int shaded = op >> 4 & 1;
    g->have = 0;
    switch (op >> 5) {
    case 0:
        if (op == 1) {
            memset(g->cached, 0, sizeof g->cached);
            g->clut_low = g->clut_high = 0;
        } else if (op == 2) {
            fill(g);
            return;
        } else if (op == 0x1F) set_irq(g, 1);
        break;
    case 1:
        polygon(g, op >> 3 & 1);
        g->quad = 0;
        return;
    case 2:
        g->line_from = g->command[2 + shaded], g->line_colour = shaded ? g->command[2] : word;
        g->line = op >> 3 & 1;
        line(g, g->command[1], word, g->line_from, g->line_colour, 0);
        return;
    case 3: rectangle(g); return;
    case 4: copy(g); return;
    case 5: case 6: start_move(g, op >> 5 == 6); return;
    case 7:
        if (op == 0xE1) g->mode = word & 0x3FFF;
        else if (op == 0xE6) g->mask = word & 3;
        else if (op >= 0xE2 && op <= 0xE5) g->setting[op - 0xE2] = word & (op == 0xE5 ? 0x3FFFFF : 0xFFFFF);
        break;
    }
    spend(g, SETTING_TIME);
}

static void line_word(PsxGpu *g, uint32_t word)
{
    int shaded = g->command[0] >> 28 & 1;
    if (g->line == 1 && shaded) {
        g->line_next = word, g->line = 2;
        return;
    }
    uint32_t colour = shaded ? g->line_next : g->line_colour, from = g->line_from, before = g->line_colour;
    g->line = 1, g->line_from = word, g->line_colour = colour;
    line(g, from, before, word, colour, 1);
}

/* The GPU takes words as long as it can. */
static void take(PsxGpu *g)
{
    for (;;) {
        /* A poly-line's end is seen while its last piece is still drawn, so that the request comes back then. */
        if (g->line == 1 && g->queue_count && is_end(g->queue[g->queue_first])) pop(g), g->line = 0;
        if (!g->queue_count || g->busy > 0 || g->reading) return;
        uint32_t word = pop(g);
        if (g->move_left) {
            image_word(g, word);
            continue;
        }
        if (g->line) {
            line_word(g, word);
            continue;
        }
        if (!g->have) g->need = (uint8_t)length(word >> 24);
        g->command[g->have++] = word;
        if (g->have == g->need) {
            run_command(g);
        } else if (g->command[0] >> 29 == 1 && g->command[0] >> 27 & 1) {
            int corner = 1 + (g->command[0] >> 28 & 1) + (g->command[0] >> 26 & 1);
            if (g->have == g->need - corner) g->quad = 1, polygon(g, 0);
        }
    }
}

static void gp0(PsxGpu *g, uint32_t word)
{
    uint32_t op = word >> 24;
    int command = g->tail.stage == 0;
    if (command && no_command(op)) return;
    if (counted(g) >= FIFO || g->queue_count == PSX_GPU_QUEUE) {
        /* The console loses words here. Instead the GPU goes on at once and is busy for longer afterwards; only while
         * the CPU has not read an image can that not be done. */
        int64_t debt = 0;
        g->overflows++;
        while ((counted(g) >= FIFO || g->queue_count == PSX_GPU_QUEUE) && !g->reading) debt += g->busy, g->busy = 0, take(g);
        g->busy += debt;
        if (g->queue_count == PSX_GPU_QUEUE) return;
    }
    int place = (g->queue_first + g->queue_count++) % PSX_GPU_QUEUE;
    g->queue[place] = word;
    if (command && kept_word(op)) g->queue_free |= 1u << place;
    else g->queue_spaced++;
    walk(&g->tail, word);
    take(g);
    if (g->busy < 0) g->busy = 0;
}

static uint32_t gpuread(PsxGpu *g)
{
    if (g->reading && g->busy <= 0) {
        g->latch = next_image_word(g);
        int64_t wait = DOWNLOAD_WORD;
        for (int half = 0; half < 2 && g->move_left; half++)
            if (move_on(g)) wait += DOWNLOAD_ROW;
        g->pace += wait >> g->speed;
        if (!g->move_left) {
            g->reading = 0, g->pace = 0;
            take(g);
        }
    }
    return g->latch;
}

/* The command being put together, everything waiting and image transfers are dropped. */
static void drop(PsxGpu *g)
{
    memset(g->queue, 0, sizeof g->queue);
    g->queue_free = g->queue_first = g->queue_count = g->queue_spaced = 0;
    g->have = g->quad = g->line = g->reading = 0;
    g->move_left = 0;
    g->tail = (PsxGpuWalk){0};
    g->busy = g->setup = g->pace = 0;
}

/* ==== The beam ====
 * beam counts from the start of the scanline in 1/CLOCK_PART of half a video clock: whole numbers for every clock. */

static int64_t beam_speed(const PsxGpu *g) { return 2 * (pal(g) ? CLOCK_PAL : CLOCK_NTSC); }
static int64_t line_end(const PsxGpu *g) { return (int64_t)(pal(g) ? LINE_PAL : LINE_NTSC) * CLOCK_PART; }
static int64_t at_clock(int clock) { return (int64_t)clock * 2 * CLOCK_PART; }

static int plain_length(const PsxGpu *g) { return pal(g) ? FRAME_PAL : FRAME_NTSC; }
static int short_length(const PsxGpu *g) { return (pal(g) ? LONG_PAL : LONG_NTSC) - 1; }
static int frame_length(const PsxGpu *g)
{
    return g->stretch ? g->stretch : interlaced(g) ? short_length(g) + !g->short_frame : plain_length(g);
}

static int divider(const PsxGpu *g)
{
    static const uint8_t CLOCKS[4] = {10, 8, 5, 4};
    return g->display & 0x40 ? 7 : CLOCKS[g->display & 3];
}

/* Dots a scanline gives to timer 0: rounded down, but 320 pixels in PAL up (measured) */
static uint32_t line_dots(const PsxGpu *g)
{
    int d = divider(g);
    return (uint32_t)((pal(g) ? LINE_PAL : LINE_NTSC) / (2 * d) + (pal(g) && d == 8));
}

static uint32_t dots_until(const PsxGpu *g, int64_t place)
{
    uint32_t n = (uint32_t)(place / at_clock(divider(g))), all = line_dots(g);
    return n < all ? n : all;
}

static void count_dots(PsxGpu *g, uint32_t until)
{
    if (!g->want_dots || until <= g->dot) return;
    uint32_t n = until - g->dot;
    g->dot = until;
    if (g->dots) g->dots(g->user, (int)n);
}

static void set_hblank(PsxGpu *g, int level)
{
    if (g->in_hblank == level) return;
    g->in_hblank = (uint8_t)level;
    if (g->hblank) g->hblank(g->user, level);
}

static void send_field(PsxGpu *g)
{
    if (g->field_sent) return;
    g->field_sent = 1;
    if (g->field) g->field(g->user);
}

static void start_vblank(PsxGpu *g)
{
    if (g->in_vblank) return;
    g->in_vblank = 1;
    if (g->vblank) g->vblank(g->user, 1);
    send_field(g);
}

/* The type of the next frame is chosen shortly before this one ends: at the last line of a short one, in the middle of
 * the same line in a long one. */
static void choose_field(PsxGpu *g)
{
    if (interlaced(g) && !g->stretch && g->scanline == short_length(g) - 1) g->next_short = !g->short_frame;
}

static void next_line(PsxGpu *g)
{
    if (++g->scanline >= frame_length(g)) {
        send_field(g); /* a frame without a vertical blank of its own */
        g->field_sent = 0;
        g->scanline = 0, g->stretch = 0;
        g->short_frame = g->next_short;
    }
    if (g->short_frame) choose_field(g);
    if (interlaced(g) && !g->stretch && g->scanline == frame_length(g) - 1) g->bit13 = !g->next_short;
    if (g->scanline == g->y1) {
        if (g->in_vblank) {
            g->in_vblank = 0;
            if (g->vblank) g->vblank(g->user, 0);
        }
    } else if (g->scanline == g->y2 && (!interlaced(g) || g->stretch || g->y2 < short_length(g))) start_vblank(g);
}

enum { AT_X1, AT_X2, AT_MIDDLE, AT_END };

/* What the beam reaches next after a place in the line */
static int next_place(const PsxGpu *g, int64_t after, int64_t *place)
{
    int64_t end = line_end(g), at[3] = {at_clock(g->x1), at_clock(g->x2), end / 2};
    int what = AT_END;
    *place = end;
    if (g->x1 == g->x2) at[1] = end;                      /* no picture at all: no blank either (measured) */
    if (g->short_frame || g->scanline != short_length(g) - 1) at[2] = end; /* the middle matters only there */
    for (int i = 0; i < 3; i++)
        if (at[i] > after && at[i] < *place) *place = at[i], what = i;
    return what;
}

static void beam(PsxGpu *g, int64_t cycles)
{
    int64_t from = g->beam, to = from + cycles * beam_speed(g), place;
    for (;;) {
        int what = next_place(g, from, &place);
        if (place > to) break;
        count_dots(g, what == AT_END ? line_dots(g) : dots_until(g, place));
        from = place;
        switch (what) {
        case AT_X1: set_hblank(g, 0); break;
        case AT_X2: set_hblank(g, 1); break;
        case AT_MIDDLE: choose_field(g); break;
        case AT_END:
            to -= place, from = -1, g->dot = 0;
            next_line(g);
            break;
        }
    }
    g->beam = to;
    count_dots(g, dots_until(g, to));
}

/* ==== Time ==== */

static int64_t whole_cycles(int64_t hundredths) { return (hundredths + 99) / 100; }

int64_t psx_gpu_next(const PsxGpu *g)
{
    int64_t place, next;
    next_place(g, g->beam, &place);
    next = (place - g->beam + beam_speed(g) - 1) / beam_speed(g);
    if (next < 1) next = 1; /* the line became shorter than the beam's place */
    const int64_t waits[3] = {g->busy, g->setup, g->pace};
    for (int i = 0; i < 3; i++)
        if (waits[i] > 0 && whole_cycles(waits[i]) < next) next = whole_cycles(waits[i]);
    return next;
}

void psx_gpu_run(PsxGpu *g, int64_t cycles)
{
    while (cycles > 0) {
        /* From event to event. Each happens at the end of a whole cycle, the beam's first. */
        int64_t step = psx_gpu_next(g);
        if (step > cycles) step = cycles;
        cycles -= step;
        beam(g, step);
        if (g->setup > 0) g->setup = g->setup > CYCLES(step) ? g->setup - CYCLES(step) : 0;
        if (g->pace > 0) g->pace = g->pace > CYCLES(step) ? g->pace - CYCLES(step) : 0;
        if (g->busy > 0) {
            g->busy -= CYCLES(step);
            if (g->busy <= 0) take(g); /* what is left below 0 is the next command's */
            if (g->busy < 0) g->busy = 0;
        }
    }
}

void psx_gpu_want_dots(PsxGpu *g, int on)
{
    if (on && !g->want_dots) g->dot = dots_until(g, g->beam);
    g->want_dots = on != 0;
}

void psx_gpu_speed(PsxGpu *g, int shift) { g->speed = shift < 0 ? 0 : shift > 16 ? 16 : shift; }

/* ==== GP1 ==== */

static void set_display(PsxGpu *g, uint32_t value)
{
    int was = interlaced(g);
    g->display = value & 0xFF;
    if (was && !interlaced(g)) g->short_frame = g->next_short, g->bit13 = !g->next_short; /* the type is kept */
    if (!was && interlaced(g) && !g->stretch && g->scanline >= 0) {
        /* Near the end of a frame the end is missed and the line counter runs on to 1023, or, still later, the frame
         * keeps its old length (measured, in half scanlines). */
        int now = g->scanline * 2 + (g->beam * 2 >= line_end(g)), first = 2 * (short_length(g) - 1) + !g->short_frame;
        if (now >= first) g->stretch = (uint16_t)(now < first + (pal(g) ? 3 : 1) ? 1024 : plain_length(g));
    }
    g->dot = dots_until(g, g->beam);
}

/* GP1(00h), without what the callbacks are for */
static void reset_state(PsxGpu *g)
{
    drop(g);
    g->mode = g->mask = 0;
    memset(g->setting, 0, sizeof g->setting);
    g->latch = 0;
    g->direction = 0, g->blanked = 1, g->display = 0;
    g->start_x = g->start_y = 0;
    g->x1 = 0x200, g->x2 = 0x200 + 256 * 10, g->y1 = 0x10, g->y2 = 0x10 + 240;
    g->beam = 0, g->scanline = -1, g->dot = 0, g->stretch = 0;
    g->short_frame = g->next_short = 0, g->bit13 = 1;
}

static void query(PsxGpu *g, uint32_t index)
{
    switch (index & 15) {
    case 2: case 3: case 4: g->latch = (g->latch & 0xFFF00000) | g->setting[(index & 15) - 2]; break;
    case 5: g->latch = (g->latch & 0xFFC00000) | g->setting[3]; break;
    case 7: g->latch = 2; break;
    case 8: g->latch = 0; break;
    }
}

static void gp1(PsxGpu *g, uint32_t word)
{
    uint32_t op = word >> 24;
    if ((op & 0x30) == 0x10) {
        query(g, word);
        return;
    }
    switch (op) {
    case 0x00:
        reset_state(g);
        set_irq(g, 0);
        set_hblank(g, 1);
        start_vblank(g);
        g->field_sent = 0; /* the frame that begins now has its own */
        break;
    case 0x01: drop(g); break;
    case 0x02: set_irq(g, 0); break;
    case 0x03: g->blanked = word & 1; break;
    case 0x04: g->direction = word & 3; break;
    case 0x05: g->start_x = word & 1023, g->start_y = word >> 10 & 511; break;
    case 0x06: g->x1 = word & 4095, g->x2 = word >> 12 & 4095; break;
    case 0x07: g->y1 = word & 1023, g->y2 = word >> 10 & 1023; break;
    case 0x08: set_display(g, word); break;
    case 0x09: g->tall_memory = word & 1; break;
    }
}

/* ==== Status ==== */

/* Bit 28 without the FIFO */
static int requests(const PsxGpu *g) { return !in_primitive(g) && !g->quad && g->setup <= 0; }

static uint32_t status(const PsxGpu *g)
{
    uint32_t idle = g->busy <= 0 && !g->queue_count && !g->have && !g->line && !g->move_left;
    uint32_t ready = g->reading && g->busy <= 0, empty = requests(g) && !g->queue_spaced;
    uint32_t request[4] = {0, counted(g) < ALMOST_FULL, empty, ready};
    return (g->mode & 0x7FF) | g->mask << 11 | (uint32_t)g->bit13 << 13 | (g->display >> 7 & 1) << 14 |
           (uint32_t)(g->tall_memory & (g->mode >> 11 & 1)) << 15 | (g->display >> 6 & 1) << 16 | (g->display & 0x3F) << 17 |
           (uint32_t)g->blanked << 23 | (uint32_t)g->irq_flag << 24 | request[g->direction] << 25 | idle << 26 | ready << 27 |
           empty << 28 | (uint32_t)g->direction << 29 | row_bit(g) << 31;
}

int psx_gpu_dma_ready(const PsxGpu *g, int to_gpu)
{
    if (!to_gpu) {
        uint32_t words = (g->move_left + 1) / 2;
        if (g->direction != 3 || !g->reading || g->busy > 0 || g->pace > 0) return 0;
        return words < FIFO ? (int)words : FIFO;
    }
    if (g->direction == 1 ? counted(g) >= ALMOST_FULL : g->direction != 2 || !requests(g) || g->queue_spaced > LIST_LEFT)
        return 0;
    return FIFO - counted(g);
}

/* ==== Calls from outside ==== */

void psx_gpu_reset(PsxGpu *g)
{
    void (*irq)(void *, int) = g->irq, (*vblank)(void *, int) = g->vblank, (*hblank)(void *, int) = g->hblank;
    void (*dots)(void *, int) = g->dots, (*field)(void *) = g->field, *user = g->user;
    uint8_t want_dots = g->want_dots;
    int speed = g->speed;
    memset(g, 0, sizeof *g);
    g->irq = irq, g->vblank = vblank, g->hblank = hblank, g->dots = dots, g->field = field, g->user = user;
    g->want_dots = want_dots, g->speed = speed;
    reset_state(g);
    g->in_hblank = g->in_vblank = 1;
}

void psx_gpu_write(PsxGpu *g, uint32_t address, uint32_t value)
{
    if (address & 4) gp1(g, value);
    else gp0(g, value);
}

uint32_t psx_gpu_peek(const PsxGpu *g, uint32_t address)
{
    if (address & 4) return status(g);
    return g->reading && g->busy <= 0 ? next_image_word(g) : g->latch;
}

uint32_t psx_gpu_read(PsxGpu *g, uint32_t address) { return address & 4 ? status(g) : gpuread(g); }

void psx_gpu_dma_write(PsxGpu *g, uint32_t word) { gp0(g, word); }
uint32_t psx_gpu_dma_read(PsxGpu *g) { return gpuread(g); }

void psx_gpu_scanout(const PsxGpu *g, PsxGpuPicture *p)
{
    int clocks = divider(g), range = larger(g->x2 - g->x1, 0);
    *p = (PsxGpuPicture){.x = g->start_x, .y = g->start_y, .deep = g->display >> 4 & 1, .interlaced = interlaced(g),
                         .tall = tall(g), .field = interlaced(g) && g->short_frame, .blanked = g->blanked, .pal = pal(g),
                         .clocks = clocks,
                         .x1 = g->x1, .x2 = g->x2, .y1 = g->y1, .y2 = g->y2,
                         .dot1 = g->x1 / clocks, .dot2 = g->x2 / clocks};
    p->width = ((range + clocks - 1) / clocks + 2) & ~3;
    p->height = larger(g->y2 - g->y1, 0) << p->tall;
}
