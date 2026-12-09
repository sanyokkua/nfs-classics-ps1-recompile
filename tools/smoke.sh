#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Game smoke gate: the windowed game (the default settings: hardware renderer, 4x, precise vertices) boots in a
# throwaway HOME, the scripted pad starts a race, the window is captured at the race start, and the game quits by itself.
# Passes when it exits 0 (no crash on quit), the race-start capture is not black, and audio had at most 2 underruns.
#   tools/smoke.sh <game binary> <exe> <disc.cue> <pad script file> [renderer=hardware|software] [shot frame=4700]
#                  [seconds=85]
# Needs a display session (a window opens for about 85 s).
set -euo pipefail
BIN="$1"; EXE="$2"; DISC="$3"; PAD="$(tr -d '\n' < "$4")"; R="${5:-hardware}"; SHOT="${6:-4700}"; SECS="${7:-85}"
T="$(mktemp -d "${TMPDIR:-/tmp}/nfsc-smoke.XXXXXX")"; mkdir -p "$T/home" "$T/shots"
trap 'rm -rf "$T"' EXIT
set +e
env HOME="$T/home" NFSC_RENDERER="$R" NFSC_LOG_STDERR=1 NFSC_EXIT_AFTER="$SECS" NFSC_PAD_SCRIPT="$PAD" \
  NFSC_SHOT_FRAMES="$SHOT" NFSC_SHOT_DIR="$T/shots" "$BIN" --exe "$EXE" --disc "$DISC" > "$T/log.txt" 2>&1
rc=$?
set -e
grep -E '^\[(host|swan)\]' "$T/log.txt" | grep -E 'renderer|leaving|resolution' || true
[ $rc -eq 0 ] || { echo "smoke: FAIL (exit $rc)"; tail -20 "$T/log.txt"; exit 1; }
under="$(sed -n 's/.*leaving: [0-9]* game frames, \([0-9]*\) audio underruns.*/\1/p' "$T/log.txt")"
[ -n "$under" ] && [ "$under" -le 2 ] || { echo "smoke: FAIL (audio underruns: ${under:-no summary})"; exit 1; }
[ -f "$T/shots/frame_$SHOT.bmp" ] || { echo "smoke: FAIL (no race-start capture)"; exit 1; }
/usr/bin/python3 -I - "$T/shots/frame_$SHOT.bmp" <<'PY' || { echo "smoke: FAIL (race start is black)"; exit 1; }
import sys
d = open(sys.argv[1], "rb").read()
px = d[int.from_bytes(d[10:14], "little"):]
mean = sum(px[::97]) / max(1, len(px[::97]))
print("race-start capture mean %.1f" % mean)
sys.exit(0 if mean > 20 else 1)
PY
echo "smoke: PASS ($R)"
