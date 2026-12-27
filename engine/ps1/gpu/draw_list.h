// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Drawing commands to what a graphics card draws: corners, one record for each primitive, and passes. Everything is a
// rectangle or a triangle here, uploads and copies too. A pass draws beside the picture memory and reads it as it was
// before the pass; so a new one begins when a primitive reads what the pass has drawn. No Metal in here.
#pragma once
#include <functional>

#include "gp0.h"
#include "precise.h"
#include "wide.h"

namespace ps1
{
struct Corner                                   // as the shader reads it
{
    float x, y, w;                              // pixels of the picture memory; w: depth, 1 for flat drawing
    float u, v;
    uint32_t colour;                            // r, g, b from the lowest byte
    uint32_t primitive;                         // its record
};

enum Kind { SHADED, TEXTURED, FILL, UPLOAD, COPY };
enum Flag { RAW = 1, TRANSPARENT = 2, DITHER = 4, SET_MASK = 8, CHECK_MASK = 16, LIMITS = 32 };

struct Primitive                                // as the shader reads it: 64 bytes
{
    int32_t kind = 0, flags = 0;
    int32_t x = 0, y = 0;                       // texture page; UPLOAD: where its first pixel goes; COPY: from there to here
    int32_t clut_x = 0, clut_y = 0;             // UPLOAD: clut_x is its width
    int32_t depth = 0, blend = 0;
    uint32_t window = 0;                        // bytes: mask of u, of v, offset of u, of v
    int32_t pixels = 0;                         // UPLOAD: its place among the uploaded pixels
    int32_t u0 = 0, v0 = 0, u1 = 255, v1 = 255; // the texels it may read
    int32_t unused[2] = {};
};

struct Run { uint32_t first, count; Rect clip; double clip_left, clip_right; };         // corners with the same drawing area
struct Pass
{
    Rect area;                                  // what is loaded
    Rect drawn;                                 // what has changed
    uint32_t load = 0;                          // the first of the six corners that bring the old picture in
    bool covered = false;                       // its first primitive covers all of it: nothing to load
    std::vector<Run> runs;
};

struct DrawOptions
{
    bool exact = false;                         // one pixel for one of the console's: its own rounding
    bool limits = true;                         // keep the texels inside the primitive's own (filters, exact positions)
    bool precise = true;
};

class DrawList : public Drawing
{
public:
    DrawOptions options;
    PreciseTable precise;
    std::function<int(uint32_t address)> mark;  // the widescreen mark of a word in main memory
    std::vector<int16_t> keep;                  // pairs, see WideMap
    int shown_width = 320;

    std::vector<Corner> corners;
    std::vector<Primitive> primitives;
    std::vector<uint16_t> pixels;
    std::vector<Pass> passes;

    void finish();                              // closes the last pass: call it before the lists are read
    void clear();

    void polygon(const DrawState &state, const Vertex *v, int count) override;
    void rectangle(const DrawState &state, const Vertex &v, int width, int height) override;
    void line(const DrawState &state, const Vertex &from, const Vertex &to) override;
    void fill(const Rect &where, uint8_t r, uint8_t g, uint8_t b) override;
    void copy(const DrawState &state, int from_x, int from_y, const Rect &to) override;
    void upload(const DrawState &state, const Rect &where, const uint16_t *data) override;
    void next_picture() override { precise.next_picture(); }

private:
    WideMap map_of(const DrawState &state, uint32_t address) const;
    Primitive record(const DrawState &state) const;
    void reads(const Primitive &p);             // a new pass if it reads what this one has drawn
    void begin(const Rect &area, const Rect &drawn, const WideMap &clip, bool covers = false);
    void box(const Rect &where, uint32_t colour, const Primitive &p, bool covers);      // a rectangle that ignores the drawing area
    void quad(const Corner (&c)[4]);
    void close();
    void join(const DrawState &state, const Vertex *v, Exact *const *at, int count);    // corners on an edge drawn before go onto it
    bool has_drawn(const Rect &where) const;
    void note_drawn(const Rect &where);

    struct Edge { int x0, y0, x1, y1, offset_x, offset_y; Exact from, to; float side; };        // side: where its polygon lies
    static constexpr size_t EDGES_KEPT = 64;
    std::vector<Edge> edges;                    // the newest ones, as a ring
    size_t next_edge = 0;
    bool open = false;
    uint32_t grid[32] = {};                     // drawn in this pass, in cells of 32 x 16 pixels
};
}   // namespace ps1
