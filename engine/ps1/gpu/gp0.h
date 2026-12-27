// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The PlayStation graphics chip's command words, taken apart: what GP0 and GP1 say, as drawing the renderer understands.
// No timing, no picture memory: numbers in, calls out. Words as psx-spx describes them (GPU chapter).
#pragma once
#include <cstdint>
#include <vector>

namespace ps1
{
constexpr int VRAM_W = 1024, VRAM_H = 512;
constexpr uint32_t NO_ADDRESS = ~0u;            // a word the processor wrote itself, not one of a DMA list

struct Rect
{
    int x = 0, y = 0, w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool operator==(const Rect &) const = default;
};
Rect cut(const Rect &a, const Rect &b);         // what both cover
Rect around(const Rect &a, const Rect &b);      // the smallest around both; an empty one does not count
bool inside(const Rect &a, const Rect &b);      // a lies in b

struct Vertex
{
    int x = 0, y = 0;                           // with the drawing offset
    uint8_t r = 0, g = 0, b = 0, u = 0, v = 0;
    uint32_t word = 0;                          // x and y as the game wrote them: the key of the exact position
    uint32_t address = NO_ADDRESS;              // where that word lay in main memory
};

// What holds for a primitive beside its corners
struct DrawState
{
    int page_x = 0, page_y = 0, depth = 0;      // texture page; depth 0: 4 bits, 1: 8 bits, 2: 15 bits
    int clut_x = 0, clut_y = 0;
    int blend = 0;                              // 0: half and half, 1: add, 2: subtract, 3: add a quarter
    uint8_t window_mask_x = 0, window_mask_y = 0, window_x = 0, window_y = 0;      // in texels: u = (u & ~mask) | offset
    bool dither = false, set_mask = false, check_mask = false;
    bool textured = false, raw = false, transparent = false, gouraud = false;
    Rect clip;                                  // the drawing area
    int offset_x = 0, offset_y = 0;
};

struct Display
{
    int x = 0, y = 0;                           // of the first pixel, in picture memory
    int x1 = 0x200, x2 = 0xC00, y1 = 0x10, y2 = 0x100;      // the part of the television's picture that is used
    int width = 256;                            // 256, 320, 368, 512, 640
    int divider = 10;                           // video clocks of one pixel
    bool tall = false, deep = false, interlaced = false, pal = false, off = true;   // tall: 480 lines, deep: 24 bits
};

class Drawing                                   // who draws
{
public:
    virtual ~Drawing() = default;
    virtual void polygon(const DrawState &state, const Vertex *corners, int count) = 0;     // 3 or 4, as the game gave them
    virtual void rectangle(const DrawState &state, const Vertex &corner, int width, int height) = 0;
    virtual void line(const DrawState &state, const Vertex &from, const Vertex &to) = 0;
    virtual void fill(const Rect &where, uint8_t r, uint8_t g, uint8_t b) = 0;              // may run over the edges: it goes on at the other side
    virtual void copy(const DrawState &state, int from_x, int from_y, const Rect &to) = 0;  // the same
    virtual void upload(const DrawState &state, const Rect &where, const uint16_t *pixels) = 0;     // the same
    virtual void next_picture() {}                                                          // another part of the picture memory is shown: what follows is for the next one
};

class Commands
{
public:
    explicit Commands(Drawing &drawing) : out(drawing) {}
    void gp0(uint32_t word, uint32_t address = NO_ADDRESS);
    void gp1(uint32_t word);
    const Display &display() const { return shown; }
    const DrawState &state() const { return now; }
    bool idle() const { return words.empty() && !left_to_upload && !in_line; }     // between two commands

private:
    struct Word { uint32_t value, address; };
    void run();
    void run_polygon(), run_rectangle(), run_line(), run_environment(uint32_t word);
    void line_word(uint32_t word, uint32_t address);
    Vertex corner(const Word &word) const;
    void set_page(uint32_t bits);
    void reset();
    void set_mode(uint32_t bits);
    void end_upload();

    Drawing &out;
    DrawState now;
    Display shown;
    std::vector<Word> words;                    // of the command that is not complete yet
    int needed = 0;
    // An upload that goes on
    Rect target;
    size_t left_to_upload = 0;                  // pixels
    std::vector<uint16_t> pixels;
    // A chain of lines that goes on
    bool in_line = false, line_colour_next = false;
    DrawState line_state;
    Vertex line_from;
    uint32_t line_colour = 0;
};
}   // namespace ps1
