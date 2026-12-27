// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Exact screen positions. The console rounds every projected point to whole pixels. Whoever projects a point (the geometry
// unit, a game's own projector) notes the exact place here under the word it gives the game (y << 16 | x); the same word
// comes back in a primitive. Many points can fall on one word in a field, far tiles of a road above all. A game projects the
// corners of a polygon one after the other: so a polygon gets the depths of the points that were noted closest together. Its
// place on the screen is one for all polygons with that word, as on the console: neighbours never come apart. It holds for the
// whole picture. A game draws one over several fields, and works out the next one meanwhile.
#pragma once
#include <cstdint>
#include <vector>

namespace ps1
{
struct Exact { float x, y, w; bool used = false; };     // before the drawing offset; w: the depth; used: something was drawn with it

class PreciseTable
{
public:
    PreciseTable() : entries(SIZE) {}
    void record(uint32_t word, float x, float y, float w);
    Exact *place(uint32_t word);                            // where all polygons with this word stand: its nearest point, or, once used, the same until the next picture. Null: not known
    void find(const uint32_t *words, int count, Exact **found);     // the points of one polygon's corners, 4 at most, for their depth. Good until the next record()
    void next_field();
    void next_picture() { picture++; }

private:
    static constexpr uint32_t SIZE = 1u << 16, PROBES = 4, KEPT = 3;     // fields an entry holds
    struct Entry { uint32_t word = 0, field = 0; int points = -1, notes = -1; Exact nearest{}, held{}; uint32_t held_in = 0, held_since = 0; };     // the newest of each, -1: empty
    struct Point { Exact at; int older; };
    struct Note { uint32_t number; int point, older; };                             // one projection; the same point can come again
    struct Field { std::vector<Point> points; std::vector<Note> notes; };
    static uint32_t slot(uint32_t word) { return word * 0x9E3779B1u >> 16; }
    bool alive(const Entry &e) const { return e.notes >= 0 && field - e.field <= KEPT; }
    Entry *entry(uint32_t word);
    std::vector<Entry> entries;
    Field fields[KEPT + 1];
    uint32_t field = 0, picture = 0, number = 0;
};
}   // namespace ps1
