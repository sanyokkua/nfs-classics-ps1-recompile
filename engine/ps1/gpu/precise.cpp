// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "precise.h"

#include <algorithm>
#include <cmath>

namespace ps1
{
void PreciseTable::next_field()
{
    field++;
    Field &f = fields[field % (KEPT + 1)];
    f.points.clear(), f.notes.clear();
}

PreciseTable::Entry *PreciseTable::entry(uint32_t word)
{
    for (uint32_t i = 0; i < PROBES; i++)
        if (Entry &e = entries[(slot(word) + i) % SIZE]; e.word == word && alive(e)) return &e;
    return nullptr;
}

void PreciseTable::record(uint32_t word, float x, float y, float w)
{
    if (!(w > 0)) return;
    number++;
    Entry *e = entry(word);
    for (uint32_t i = 0; !e && i < PROBES; i++)
        if (Entry &free = entries[(slot(word) + i) % SIZE]; !alive(free)) e = &free, e->notes = -1;
    if (!e) e = &entries[slot(word)], e->notes = -1;
    if (e->notes < 0) *e = Entry{};
    if (e->notes < 0 || e->field != field) e->word = word, e->field = field, e->points = e->notes = -1, e->nearest = {x, y, w};
    if (w < e->nearest.w) e->nearest = {x, y, w};
    Field &f = fields[field % (KEPT + 1)];
    int p = e->points;
    for (; p >= 0; p = f.points[(size_t)p].older)
        if (const Exact &a = f.points[(size_t)p].at; std::fabs(a.x - x) <= 0.05f && std::fabs(a.y - y) <= 0.05f && std::fabs(a.w - w) <= a.w * 0.01f) break;
    if (p < 0)
    {
        p = (int)f.points.size();
        f.points.push_back({{x, y, w}, e->points});
        e->points = p;
    }
    f.notes.push_back({number, p, e->notes});
    e->notes = (int)f.notes.size() - 1;
}

Exact *PreciseTable::place(uint32_t word)
{
    Entry *e = entry(word);
    if (!e) return nullptr;
    if (!e->held.used || e->held_in != picture || field - e->held_since > KEPT) e->held = e->nearest, e->held_in = picture, e->held_since = field;
    return &e->held;
}

void PreciseTable::find(const uint32_t *words, int count, Exact **found)
{
    constexpr float FAR = 4;                    // corners of one polygon are not more times nearer or farther
    constexpr uint32_t TOGETHER = 12;           // two corners on one pixel are two points if projected within so many
    constexpr uint32_t STRANGE = 256;           // farther apart than that, and FAR: not of one polygon
    Field *in[4];
    int newest[4];
    bool several = false;
    for (int i = 0; i < count; i++)
    {
        const Entry *e = entry(words[i]);
        in[i] = e ? &fields[e->field % (KEPT + 1)] : nullptr;
        newest[i] = e ? e->notes : -1;
        found[i] = e ? &in[i]->points[(size_t)e->points].at : nullptr;
        several |= e && in[i]->points[(size_t)e->points].older >= 0;
    }
    // A corner the game worked out itself has no point. One of something else on its pixel must not give it a depth
    const auto strange = [&](int i, int k)
    {
        if (!found[i] || !found[k] || (found[i]->w < found[k]->w * FAR && found[k]->w < found[i]->w * FAR)) return false;
        for (int a = newest[i], b = newest[k]; a >= 0 && b >= 0;)
        {
            const Note &one = in[i]->notes[(size_t)a], &other = in[k]->notes[(size_t)b];
            const bool later = one.number > other.number;
            if ((later ? one.number - other.number : other.number - one.number) <= STRANGE) return false;
            (later ? a : b) = (later ? one : other).older;
        }
        return true;
    };
    const auto check = [&]
    {
        for (int i = 0; i < count; i++)
            for (int k = 0; k < i; k++)
                if (strange(i, k)) return (void)std::fill(found, found + count, nullptr);
    };
    if (!several) return check();

    // Every projection of every corner in turn is the last one of the polygon; the others come from right before it
    int most = 0;
    uint32_t least = ~0u;
    Exact *best[4] = {};
    for (int l = 0; l < count; l++)
        for (int last = newest[l]; last >= 0; last = in[l]->notes[(size_t)last].older)
        {
            const Note &end = in[l]->notes[(size_t)last];
            const float w = in[l]->points[(size_t)end.point].at.w;
            const auto before = [&](int i, int from)        // the newest projection of corner i that fits, from there on back
            {
                for (; from >= 0; from = in[i]->notes[(size_t)from].older)
                {
                    const Note &n = in[i]->notes[(size_t)from];
                    const float other = in[i]->points[(size_t)n.point].at.w;
                    if (n.number <= end.number && other < w * FAR && w < other * FAR) break;
                }
                return from;
            };
            int note[4] = {-1, -1, -1, -1};
            for (int i = 0; i < count; i++) note[i] = i == l ? last : newest[i] < 0 ? -1 : before(i, newest[i]);
            // The earlier of two corners on one pixel was projected earlier
            for (int i = count - 1; i > 0; i--)
                for (int k = i - 1; k >= 0; k--)
                    if (words[k] == words[i] && note[i] >= 0 && note[k] == note[i])
                        if (const int own = before(k, in[k]->notes[(size_t)note[i]].older); own >= 0 && end.number - in[k]->notes[(size_t)own].number <= TOGETHER) note[k] = own;
            int known = 0;                      // corners with a projection of their own
            uint32_t first = end.number;
            for (int i = 0; i < count; i++)
            {
                if (note[i] < 0) continue;
                const uint32_t n = in[i]->notes[(size_t)note[i]].number;
                bool again = false;
                for (int k = 0; k < i; k++) again |= note[k] >= 0 && in[k]->notes[(size_t)note[k]].number == n;
                known += !again, first = std::min(first, n);
            }
            if (known < most || (known == most && end.number - first >= least)) continue;
            most = known, least = end.number - first;
            for (int i = 0; i < count; i++) best[i] = note[i] < 0 ? nullptr : &in[i]->points[(size_t)in[i]->notes[(size_t)note[i]].point].at;
        }
    for (int i = 0; i < count; i++)
    {
        const bool sure = best[i] && in[i]->points[(size_t)entry(words[i])->points].older < 0;
        found[i] = most > 1 || sure ? best[i] : nullptr;         // one alone of several could be any
    }
    check();
}
}   // namespace ps1
