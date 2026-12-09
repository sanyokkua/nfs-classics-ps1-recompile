#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Summarise a present trace (NFSC_TRACE_PICTURES=1, see runtime/psx_hw.h).

    tools/present_stats.py <log> [--fields A-B] [--lag 0|1] [--target-ms 8.333]

Reads the "pic" lines (one per picture handed to the presenter), and, from a windowed run, the "present" and "shown"
lines (when the display really showed it). Prints:
  - pictures handed over and new pictures per second, mid-field ones, the modes and plan changes seen;
  - windowed: new pictures shown per second, the intervals between them (histogram), the share within 1 ms of the
    target interval, and holds over 25 ms;
  - step order: the picture labels (hw_picture_tag) in the order shown. "back" counts pictures whose step is below the
    one before (out of order), "ahead" pictures that are above both neighbours (a picture ahead of its neighbours).
    --lag 1 reads the label of the picture drawn before (a game whose screen shows each picture one render later).
"""
import argparse
import re
import sys
from collections import Counter

PIC = re.compile(r"^pic (\d+) t ([\d.]+) field (\d+) (end|mid) new (\d) flips (\d+) tag (-?[\d.]+) (.) prev (-?[\d.]+) (.) "
                 r"mode (\d) n (\d) late (\d)")
PRESENT = re.compile(r"^present (\d+) t ([\d.]+) id (\d+) at ([\d.]+)")
SHOWN = re.compile(r"^shown id (\d+) at ([\d.]+)")
PLAN = re.compile(r"^\[hw\] frame rate: (.*)")


def main(argv):
    ap = argparse.ArgumentParser(description="Summarise a present trace (NFSC_TRACE_PICTURES=1).")
    ap.add_argument("log")
    ap.add_argument("--fields", default="0-%d" % (1 << 62), help="field range A-B")
    ap.add_argument("--lag", type=int, default=0, help="1: the screen shows each picture one render later")
    ap.add_argument("--target-ms", type=float, default=0.0, help="target interval (default: by the mode)")
    o = ap.parse_args(argv[1:])
    lo, hi = (int(x) for x in o.fields.split("-"))
    lag = o.lag
    args = [o.log]
    opts = {"target-ms": str(o.target_ms)}
    pics, presents, shown, plans = {}, {}, {}, []
    for line in open(args[0], errors="replace"):
        m = PIC.match(line)
        if m:
            ho = int(m[1])
            pics[ho] = dict(t=float(m[2]), field=int(m[3]), mid=m[4] == "mid", new=m[5] == "1", flips=int(m[6]),
                            tag=(float(m[7]), m[8]), prev=(float(m[9]), m[10]), mode=int(m[11]), n=int(m[12]),
                            late=m[13] == "1")
            continue
        m = PRESENT.match(line)
        if m:
            presents[int(m[1])] = (float(m[2]), int(m[3]))
            continue
        m = SHOWN.match(line)
        if m:
            shown[int(m[1])] = float(m[2])
            continue
        m = PLAN.match(line)
        if m:
            plans.append(m[1])
    sel = [ho for ho in sorted(pics) if lo <= pics[ho]["field"] <= hi]
    if not sel:
        print("no pic lines in range")
        return 1
    p0, p1 = pics[sel[0]], pics[sel[-1]]
    span = max(1e-9, (p1["t"] - p0["t"]) / 1000.0)
    new = [ho for ho in sel if pics[ho]["new"]]
    print(f"fields {p0['field']}-{p1['field']} ({span:.1f} s): {len(sel)} hand-overs, {len(new)} new pictures "
          f"({len(new) / span:.1f}/s), {sum(pics[h]['mid'] for h in sel)} mid-field, "
          f"{sum(pics[h]['late'] for h in sel)} late")
    print("modes (hand-overs):", dict(Counter(pics[h]["mode"] for h in sel)),
          " pictures per field planned:", dict(Counter(pics[h]["n"] for h in sel if not pics[h]["mid"])))
    for p in plans:
        print("plan:", p)

    # windowed: display times of the new pictures
    disp = []
    for ho in new:
        if ho in presents and presents[ho][1] in shown:
            disp.append((shown[presents[ho][1]], ho))
    if disp:
        disp.sort()
        dspan = max(1e-9, (disp[-1][0] - disp[0][0]) / 1000.0)
        iv = [b[0] - a[0] for a, b in zip(disp, disp[1:])]
        target = float(opts.get("target-ms", "0") or 0)
        if not target:
            modes = Counter(pics[h]["mode"] for h in sel)
            target = 1000 / 120 if modes.most_common(1)[0][0] == 2 else 1000 / 60
        within = sum(abs(x - target) <= 1.0 for x in iv)
        holds = [x for x in iv if x > 25.0]
        print(f"shown: {len(disp)} new pictures ({len(disp) / dspan:.1f}/s) of {len(new)} handed over; "
              f"{100.0 * within / max(1, len(iv)):.1f}% of intervals within 1 ms of {target:.2f} ms; "
              f"{len(holds)} holds over 25 ms (max {max(iv) if iv else 0:.1f} ms)")
        hist = Counter(round(x / (1000 / 120)) for x in iv)
        print("intervals in 120 Hz refreshes:", " ".join(f"{k}:{hist[k]}" for k in sorted(hist)))
        order = [ho for _, ho in disp]
    else:
        order = new

    # step order, as shown
    key = "prev" if lag else "tag"
    steps = [pics[ho][key][0] for ho in order if pics[ho][key][1] in "RB" and pics[ho][key][0] >= 0]
    if len(steps) >= 3:
        back = sum(1 for a, b in zip(steps, steps[1:]) if b < a - 1e-6)
        ahead = sum(1 for a, b, c in zip(steps, steps[1:], steps[2:]) if b > a + 1e-6 and b > c + 1e-6)
        same = sum(1 for a, b in zip(steps, steps[1:]) if abs(a - b) <= 1e-6)
        print(f"steps ({key}): {len(steps)} labelled pictures, {back} back, {ahead} ahead of both neighbours, "
              f"{same} repeats of the step before")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
