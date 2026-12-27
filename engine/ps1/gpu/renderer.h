// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// The PlayStation's picture memory on a Metal card, at any size from 1 to 8 times. Words go in, a picture comes out for every
// field. It has no timing and answers no reads: whoever plays the console's own graphics chip does that. Objective-C++ only.
#pragma once
#import <Metal/Metal.h>

#include <memory>
#include <mutex>
#include <string>

#include "draw_list.h"

namespace ps1
{
enum Filter { NEAREST, BILINEAR, JINC, EDGES, FILTERS };

struct Settings
{
    int scale = 1;                              // 1..8
    int samples = 1;                            // 1, 2, 4
    Filter filter = NEAREST;
    bool full_colour = false;                   // 8 bits a colour and no dithering, instead of the console's 5
    bool precise = false;                       // exact corners, textures in perspective
    bool operator==(const Settings &) const = default;
};

struct Picture
{
    id<MTLTexture> texture = nil;               // nil: none yet
    uint64_t number = 0;                        // counts the pictures
};

// The picture on display: where it lies in the picture memory and how large it is, in the console's pixels
Rect shown_part(const Display &display);

class Renderer
{
public:
    // Null when the card cannot do it (error says why). Makes every pipeline: nothing is compiled later
    static std::unique_ptr<Renderer> create(id<MTLDevice> device, id<MTLCommandQueue> queue, std::string *error);
    ~Renderer();

    // The game's thread
    Commands commands;
    DrawList list;
    // The exact picture memory (1024 x 512 words), asked for when the size changes; without it the picture starts black
    std::function<const uint16_t *()> memory;
    void field_end();                           // draws what came since the last one and puts the picture out
    bool waited() const { return behind; }      // the last field end had to wait for the card
    void read(std::vector<uint16_t> &words);    // for tests: the picture memory as the console would see it; waits

    // Any thread
    void set(const Settings &wanted);           // from the next field end on
    Settings settings() const;
    Picture newest() const;
    Picture numbered(uint64_t number) const;    // that one while it is the newest or the one before; else the newest

private:
    explicit Renderer(id<MTLDevice> device, id<MTLCommandQueue> queue);
    bool make_pipelines(std::string *error);
    void apply();
    void restore();
    void draw(id<MTLCommandBuffer> buffer);
    id<MTLTexture> show(id<MTLCommandBuffer> buffer);
    void make_work(int width, int height);
    struct Card;
    std::unique_ptr<Card> card;
    Settings now, wanted;
    Picture pictures[2];                        // newest, the one before
    mutable std::mutex lock;                    // wanted, pictures
    bool behind = false;
};
}   // namespace ps1
