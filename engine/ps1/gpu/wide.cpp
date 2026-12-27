// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "wide.h"

#include <algorithm>
#include <cmath>

namespace ps1
{
WideMap::WideMap(int mark, const Rect &area, int shown_width, const int16_t *keep, int pairs)
{
    clip = area, clip_left = area.x, clip_right = area.right();
    seen_left = clip_left, seen_right = clip_right;
    const int mode = mark & 3;
    if (!mode) return;
    on = true, edge = mark & WIDE_EDGE;
    scale = mode == WIDE_16_9 ? 3.0 / 4 : 5.0 / 6;
    centre = area.x + area.w / 2.0, half = area.w / 2.0;
    if (edge)
    {
        for (int i = 0; i < pairs; i++) ranges.push_back({(double)keep[2 * i], (double)keep[2 * i + 1]});
        if (ranges.empty()) ranges.push_back({-0.6 * half, 0.6 * half});
        return;
    }
    if (shown_width <= 0) shown_width = 320;
    if (area.w * 10 >= shown_width * 9) return;
    // A box of its own: it moves with the picture it stands in
    centre = area.x / shown_width * shown_width + shown_width / 2.0;
    clip_left = std::max(0.0, (*this)(area.x)), clip_right = (*this)(area.right());
    clip.x = (int)std::floor(clip_left), clip.w = std::max(1, (int)std::ceil(clip_right) - clip.x);
}

double WideMap::kept(double a, bool left) const
{
    double sum = 0;
    for (const Range &r : ranges)
    {
        const double from = left ? -r.to : r.from, to = left ? -r.from : r.to;
        sum += std::max(0.0, std::min(to, a) - std::max(from, 0.0));
    }
    return sum;
}

double WideMap::operator()(double x) const
{
    if (!on) return x;
    const double d = x - centre;
    if (!edge) return centre + d * scale;
    const double a = std::fabs(d), k = kept(a, d < 0), all = kept(half, d < 0);
    const double out = half - all >= 1 ? scale * k + (a - k) * (half - scale * all) / (half - all) : scale * a;
    return centre + (d < 0 ? -out : out);
}

std::vector<int> WideMap::cuts(int left, int right) const
{
    std::vector<int> at;
    if (!on || !edge) return at;
    for (const Range &r : ranges)
        for (double x : {centre + r.from, centre + r.to})
            if (x > left && x < right && x == std::floor(x)) at.push_back((int)x);
    std::sort(at.begin(), at.end());
    at.erase(std::unique(at.begin(), at.end()), at.end());
    return at;
}
}   // namespace ps1
