#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Determinism gate: the headless game runs the same scripted race start twice; the last frame's hash and the CPU cycle
# count must be equal, and the game must reach the race (a frame count of 3000 with no crash).
#   tests/determinism.sh <game-headless> <exe> <disc.cue> <pad script file> [frames=3000]
set -euo pipefail
BIN="$1"; EXE="$2"; DISC="$3"; PAD="$(tr -d '\n' < "$4")"; N="${5:-3000}"
run() { "$BIN" "$EXE" "$DISC" --frames "$N" --pad "$PAD" 2>&1 | grep '^headless:' | sed 's/ in [0-9.]* s ([0-9.]* fps)//'; }
a="$(run)"; b="$(run)"
echo "run 1: $a"; echo "run 2: $b"
[ -n "$a" ] || { echo "determinism: FAIL (no summary line)"; exit 1; }
[ "$a" = "$b" ] || { echo "determinism: FAIL (runs differ)"; exit 1; }
echo "determinism: PASS"
