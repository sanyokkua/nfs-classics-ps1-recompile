// SPDX-License-Identifier: MIT
// Copyright (c) 2026 sanyokkua and contributors
#include "../host/sound_queue.h"
#include "check.h"

int main()
{
    SoundQueue q(1000, 50, 120);                                // cushion 50 frames, at most 120
    std::vector<int16_t> in(400), out(400);
    for (int i = 0; i < 400; i++) in[(size_t)i] = (int16_t)(i + 1);
    q.push(in.data(), 40);
    q.pull(out.data(), 10);
    CHECK(out[0] == 0 && out[19] == 0 && q.queued() == 40 && q.underrun_count() == 0);          // silence until the cushion is there
    q.push(in.data() + 80, 20);
    q.pull(out.data(), 60);
    CHECK(out[0] == 1 && out[79] == 80 && out[80] == 81 && out[119] == 120 && q.queued() == 0);  // in order, over a packet's border
    q.pull(out.data(), 10);
    CHECK(out[0] == 0 && q.underrun_count() == 1);
    q.pull(out.data(), 10);
    CHECK(q.underrun_count() == 1);                             // one gap is counted once
    int16_t next = 0;                                           // over the ring's end many times
    int16_t want = 0;
    bool same = true;
    SoundQueue r(1000, 50, 120);
    for (int k = 0; k < 100; k++)
    {
        std::vector<int16_t> p(66);
        for (int16_t &s : p) s = next++;
        r.push(p.data(), 33);
        if (k < 2) continue;
        r.pull(out.data(), 33);
        for (int i = 0; i < 66; i++) same &= out[(size_t)i] == want++;
    }
    CHECK(same && r.underrun_count() == 0 && r.drop_count() == 0);
    q.push(in.data(), 100);
    q.push(in.data(), 30);
    CHECK(q.drop_count() == 1 && q.queued() == 0);
    q.clear();
    q.push(in.data(), 60, 50);
    q.pull(out.data(), 4);
    CHECK(out[1] == 1 && out[7] == 4 && q.underrun_count() == 1);                               // half as loud; a pause is no gap

    // The device's clock is 0.3 % slower or faster than the game's: the queue settles, nothing is lost
    for (double clock : {0.997, 1.003})
    {
        SoundQueue c;
        double due = 0;
        int low = 1 << 30, high = 0;
        for (int field = 0; field < 60 * 120; field++)
        {
            c.push(in.data(), 100), c.push(in.data(), 100), c.push(in.data(), 100), c.push(in.data(), 100), c.push(in.data(), 100), c.push(in.data(), 100), c.push(in.data(), 135);
            due += 735 * clock * c.ratio();
            std::vector<int16_t> to((size_t)due * 2);
            c.pull(to.data(), (int)due), due -= (int)due;
            if (field > 1200) low = std::min(low, c.queued()), high = std::max(high, c.queued());
        }
        CHECK(c.underrun_count() == 0 && c.drop_count() == 0 && low > 1000 && high < 3500);
    }
    return done("sound queue");
}
