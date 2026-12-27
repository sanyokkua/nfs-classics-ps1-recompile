// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
// Sound that a game makes in packets at its own pace, for a device that asks for it at another: a queue with a cushion. A
// console's clock and the Mac's differ by a fraction of a percent, so the device plays a little faster or slower (ratio) to keep
// the cushion at its size. No sound library in here. One thread pushes, one pulls.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

class SoundQueue                                // 16-bit stereo; a frame is one sample of both sides
{
public:
    // target: the cushion; most: with more than that the game is ahead and the queue starts over
    explicit SoundQueue(int rate = 44100, int target_ms = 50, int most_ms = 120) : target(rate * target_ms / 1000), most(rate * most_ms / 1000), ring((size_t)most * 2) {}

    void push(const int16_t *stereo, int frames, int volume_percent = 100)
    {
        std::lock_guard hold(lock);
        if (frames <= 0) return;
        if (length + frames > most)             // back to the cushion in one cut: single packets would be dropped again and again
        {
            length = 0, playing = false, drops++;
            return;
        }
        for (int i = 0; i < frames * 2; i++) ring[(size_t)((start + length) * 2 + i) % ring.size()] = (int16_t)(stereo[i] * volume_percent / 100);
        length += frames;
        average += (length - average) / 60;     // over about a second of packets
        if (length >= target) playing = true;
    }

    // Always fills `out`: silence until the cushion is there
    void pull(int16_t *out, int frames)
    {
        std::lock_guard hold(lock);
        const int n = playing ? std::min(frames, length) : 0;
        for (int i = 0; i < n * 2; i++) out[i] = ring[(size_t)(start * 2 + i) % ring.size()];
        std::memset(out + n * 2, 0, (size_t)(frames - n) * 4);
        start = (start + n) % most, length -= n;
        if (playing && n < frames) playing = false, underruns++;
    }

    void clear() { std::lock_guard hold(lock); length = 0, playing = false, average = target; }     // a pause: no underrun

    // How much faster than its rate the device should play: 5 % of the distance from the cushion, 2 % at most
    double ratio() const { std::lock_guard hold(lock); return std::clamp(1 + 0.05 * (average - target) / target, 0.98, 1.02); }
    int queued() const { std::lock_guard hold(lock); return length; }           // frames
    uint64_t underrun_count() const { std::lock_guard hold(lock); return underruns; }
    uint64_t drop_count() const { std::lock_guard hold(lock); return drops; }

private:
    const int target, most;
    std::vector<int16_t> ring;
    int start = 0, length = 0;
    double average = target;
    bool playing = false;
    uint64_t underruns = 0, drops = 0;
    mutable std::mutex lock;
};
