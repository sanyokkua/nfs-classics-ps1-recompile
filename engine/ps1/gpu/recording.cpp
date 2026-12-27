// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "recording.h"

#include <cstring>

namespace ps1
{
constexpr size_t WORDS = (size_t)VRAM_W * VRAM_H;

Recorder::Recorder(const std::string &where, long first, long last, std::function<const uint16_t *()> words) : path(where), from(first), to(last), memory(std::move(words)) {}
Recorder::~Recorder() { if (file) fclose(file); }

void Recorder::gp0(uint32_t word, uint32_t address, int mark)
{
    if (commands.idle() && word >> 29 == 7) environment[word >> 24 & 7] = word;
    commands.gp0(word, address);
    put({Event::GP0, word, address, (uint32_t)mark});
}
void Recorder::gp1(uint32_t word)
{
    const uint32_t kind = word >> 24 & 15;
    if (!kind) memset(environment, 0, sizeof environment), memset(control, 0, sizeof control);
    control[kind] = word;
    commands.gp1(word);
    put({Event::GP1, word});
}
void Recorder::point(uint32_t word, float x, float y, float w)
{
    Event e{Event::POINT, word};
    memcpy(&e.b, &x, 4), memcpy(&e.c, &y, 4), memcpy(&e.d, &w, 4);
    put(e);
}

void Recorder::put_memory()
{
    put({Event::MEMORY});
    fwrite(memory(), 2, WORDS, file);
}

void Recorder::field_end(const std::vector<int16_t> &keep)
{
    fields++;
    put({Event::FIELD});
    if (!file && fields >= from && fields < to && commands.idle() && memory() && (file = fopen(path.c_str(), "wb")))
    {
        put_memory();
        kept.clear();
        for (uint32_t w : control) if (w >> 24 >= 3) put({Event::GP1, w});
        for (uint32_t w : environment) if (w) put({Event::GP0, w, NO_ADDRESS});
    }
    if (file && keep != kept)
    {
        kept = keep;
        put({Event::KEEP, 0, 0, 0});
        for (size_t i = 0; i + 1 < keep.size(); i += 2) put({Event::KEEP, 1, (uint32_t)(int32_t)keep[i], (uint32_t)(int32_t)keep[i + 1]});
    }
    if (file && fields >= to)
    {
        put_memory();
        fclose(file), file = nullptr;
    }
}

bool Recording::load(const std::string &path)
{
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    Event e{};
    while (fread(&e, sizeof e, 1, f) == 1)
    {
        if (e.type != Event::MEMORY)
        {
            events.push_back(e);
            continue;
        }
        std::vector<uint16_t> &m = before.empty() ? before : after;
        m.resize(WORDS);
        if (fread(m.data(), 2, WORDS, f) != WORDS) m.clear();
    }
    fclose(f);
    return !before.empty();
}
}   // namespace ps1
