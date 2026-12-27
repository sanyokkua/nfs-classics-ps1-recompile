// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// What a renderer was told over some fields, in a file: to draw the same pictures again without the game. A recording holds
// pictures of the game: it stays on the machine that made it.
#pragma once
#include <cstdio>
#include <string>

#include "draw_list.h"

namespace ps1
{
struct Event
{
    enum Type : uint32_t { GP0, GP1, POINT, FIELD, MEMORY, KEEP } type;
    uint32_t a = 0, b = 0, c = 0, d = 0;        // GP0: word, address, mark; GP1: word; POINT: word, x, y, w as floats; KEEP: a pair
};

class Recorder : Drawing                        // takes part in every call, writes from the wanted field on
{
public:
    // memory: the exact picture memory at a field's end
    Recorder(const std::string &path, long from, long to, std::function<const uint16_t *()> memory);
    ~Recorder();
    void gp0(uint32_t word, uint32_t address, int mark);
    void gp1(uint32_t word);
    void point(uint32_t word, float x, float y, float w);
    void field_end(const std::vector<int16_t> &keep);

private:
    void put(const Event &e) { if (file) fwrite(&e, sizeof e, 1, file); }
    void put_memory();
    void polygon(const DrawState &, const Vertex *, int) override {}
    void rectangle(const DrawState &, const Vertex &, int, int) override {}
    void line(const DrawState &, const Vertex &, const Vertex &) override {}
    void fill(const Rect &, uint8_t, uint8_t, uint8_t) override {}
    void copy(const DrawState &, int, int, const Rect &) override {}
    void upload(const DrawState &, const Rect &, const uint16_t *) override {}

    std::string path;
    long from, to, fields = 0;
    std::function<const uint16_t *()> memory;
    Commands commands{*this};                   // knows when a command is complete
    uint32_t environment[8] = {}, control[16] = {};             // the last word of each kind
    std::vector<int16_t> kept;
    FILE *file = nullptr;
};

struct Recording
{
    std::vector<Event> events;
    std::vector<uint16_t> before, after;        // the picture memory at both ends (after: empty when it was cut short)
    bool load(const std::string &path);
};
}   // namespace ps1
