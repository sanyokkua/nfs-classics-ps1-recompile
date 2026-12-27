// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// 2D in a wide picture. The picture is stretched to 16:9 or 16:10 when it is shown, so 2D that should keep its shape is drawn
// narrower: x moves towards the middle. A cockpit must still reach the edges: its middle keeps its shape, the rest of each
// half is stretched evenly.
#pragma once
#include <vector>

#include "gp0.h"

namespace ps1
{
enum { WIDE_16_9 = 1, WIDE_16_10 = 2, WIDE_EDGE = 4 };          // a mark: one of the first two, with or without the third

struct WideMap
{
    WideMap() = default;                        // changes nothing
    // clip: the drawing area. shown_width: of the picture on display, in picture memory. keep: pairs of x from the middle
    // that keep their shape; none: the middle 60 % of each half
    WideMap(int mark, const Rect &clip, int shown_width, const int16_t *keep, int pairs);
    double operator()(double x) const;
    bool hides(double left, double right) const { return on && !edge && (right <= seen_left || left >= seen_right); }   // beside the picture of the console: a game parks 2D there
    std::vector<int> cuts(int left, int right) const;           // where the slope changes, strictly between the two
    Rect clip;                                  // the drawing area to use (narrowed with a small box: a dial, a map), in pixels
    double clip_left = 0, clip_right = 0;       // the same, exact
    bool on = false;

private:
    struct Range { double from, to; };
    double kept(double a, bool left) const;
    bool edge = false;
    double seen_left = 0, seen_right = 0;       // the drawing area the game chose
    double scale = 1, centre = 0, half = 0;
    std::vector<Range> ranges;
};
}   // namespace ps1
