#!/bin/bash
# The players' DMG holds no game code and no game data. Fails on:
#   - the disc's files by name (disc images, PS-X EXEs, the game's archives, movies and sound banks) or the recompiled code
#     by name (rec_NN.c, rec_table.c, rec_funcs.h) or the game's program, or an icon (*.icns: the DMG has none)
#   - any file larger than MAX_MB (a disc asset: the kit's libraries are far smaller)
#   - a file with more than MAX_SUBS distinct recompiled function names (f_8XXXXXXX, rec_8XXXXXXX): the runtime and the
#     hooks refer to the game's functions by address, so their files name a handful (hooks.c: 14); a recompiled source names
#     hundreds, so this catches recompiled code under another name
#   - any file with the SHA-256 of a file of an imported disc on this Mac (each game folder given, when it is there) or of a
#     2 MB block of its image
#   - two or more of 64 64-byte windows of one of the game's code files (game.exe, the 2 KB header skipped, and each code
#     overlay import_disc.py wrote, such as NFS2's FRONT.BIN) in one file
#   - this Mac's home folder path (the builder's)
# Extracted from github.com/sanyokkua/nfsu2-xbox-port's and github.com/sanyokkua/hp7-dh-part2-x360-port's
# tests/dmg_no_game_code.sh (GPL-3.0-or-later; themselves from the PS2 port's and NFSU2Deadware's, MIT).
#   tests/dmg_no_game_code.sh <dmg> [imported game folder ...]
# A game folder holds disc.cue, the track file(s), game.exe and the overlays (what mac/import_disc.py writes); by default
# every game's folder in ~/Library/Application Support (games/*/disc.json titles, or the
# title without its platform for a build before 2026-12-09). A check that is skipped says so.
# The disc's own files are inside the image (one .bin), so the image's 2 MB blocks are hashed too.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
DMG="$1"; shift; MNT="$(mktemp -d "${TMPDIR:-/tmp}/nfscdmg.XXXXXX")"
DIRS=("$@")
if [ ${#DIRS[@]} -eq 0 ]; then
  for m in "$ROOT"/games/*/disc.json; do
    t="$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["title"])' "$m")"
    DIRS+=("$HOME/Library/Application Support/$t/game")
    # a build before 2026-12-09 imported into the title without " (PS1)"
    [ -d "$HOME/Library/Application Support/$t/game" ] || DIRS+=("$HOME/Library/Application Support/${t% (PS1)}/game")
  done
fi
MAX_MB="${MAX_MB:-64}"
MAX_SUBS="${MAX_SUBS:-50}"
hdiutil attach -quiet -nobrowse -readonly -mountpoint "$MNT" "$DMG"
trap 'hdiutil detach -quiet "$MNT"; rmdir "$MNT"' EXIT
fail=0
bad() { echo "FAIL: $1"; fail=1; }
# by name: disc images, PS-X EXEs, NFS1's archives, tracks, cars, movies and sound banks, the recompiled code, a program
while IFS= read -r f; do bad "a game file by name: ${f#$MNT/}"; done < <(find "$MNT" \( -iname '*.iso' -o -iname '*.bin' \
  -o -iname '*.cue' -o -iname '*.img' -o -iname '*.exe' -o -iname 'SL?S_*' -o -iname '*.cpe' -o -iname '*.psh' -o -iname '*.pfn' \
  -o -iname '*.tri' -o -iname '*.lgs' -o -iname '*.lgt' -o -iname '*.fam' -o -iname '*.vsm' -o -iname '*.wsm' -o -iname '*.viv' \
  -o -iname '*.cnk' -o -iname '*.xa' -o -iname '*.str' -o -iname '*.vh' -o -iname '*.vb' -o -iname '*.icns' \
  -o -iname '*.mus' -o -iname '*.pse' -o -iname '*.bnk' -o -iname '*.shw' -o -iname '*.trk' -o -iname '*.qps' \
  -o -name 'rec_[0-9]*.c' -o -name 'rec_[0-9]*.o' -o -name rec_table.c -o -name rec_funcs.h \
  -o -path '*.app/Contents/MacOS/nfs*' -not -name installer \) -not -path '*/Applications/*')
python3 -I - "$MNT" "$MAX_MB" "$MAX_SUBS" "${DIRS[@]}" <<'PY' || fail=1
import glob, hashlib, os, re, sys
mnt, max_mb, max_subs, discs = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4:]
def files(top):
    for d, dirs, names in os.walk(top):
        if d.startswith(os.path.join(mnt, 'Applications')): continue
        for n in names:
            p = os.path.join(d, n)
            if os.path.isfile(p) and not os.path.islink(p): yield p
bad = 0
sub = re.compile(rb'(?:f|rec)_80[0-9a-f]{6}')
most = (0, '')
for p in files(mnt):
    if os.path.getsize(p) > max_mb * 1024 * 1024:
        print('FAIL: larger than %d MB: %s' % (max_mb, p[len(mnt):])); bad = 1
    n = len(set(sub.findall(open(p, 'rb').read())))
    most = max(most, (n, p[len(mnt):]))
    if n > max_subs:
        print('FAIL: %d recompiled function names in %s' % (n, p[len(mnt):])); bad = 1
print('most recompiled function names in one file: %d (%s)' % most)
# the disc's files and the recompiler's output, by SHA-256
known = {}
codes = []   # (file, bytes to take windows from)
for disc in discs:
    if not os.path.isdir(disc):
        print('note: no %s: its disc-hash and code-window checks were skipped' % disc)
        continue
    for p in files(disc):
        size = os.path.getsize(p)
        with open(p, 'rb') as f:
            if 64 <= size < 64 * 1024 * 1024:   # tiny files (empty ones) say nothing
                known[hashlib.sha256(f.read()).hexdigest()] = "the disc's " + os.path.relpath(p, disc)
            elif size >= 64 * 1024 * 1024:      # the image: no kit file may equal one of its 2 MB blocks
                k = 0
                while True:
                    b = f.read(2 * 1024 * 1024)
                    if len(b) < 2 * 1024 * 1024: break
                    known[hashlib.sha256(b).hexdigest()] = "block %d of the disc image %s" % (k, os.path.relpath(p, disc)); k += 1
        n = os.path.basename(p)
        if n == 'game.exe':                       # after the PS-X EXE header: code and data as loaded
            codes.append(open(p, 'rb').read()[0x800:])
        elif n != 'disc.cue' and n != 'disc.bin' and not re.match(r'track\d+\.bin$', n):   # a code overlay
            codes.append(open(p, 'rb').read())
# windows of each code file's bytes (two from the same file in one DMG file fail it)
windows = []
for d in codes:
    ws = []
    step = max(64, len(d) // 64)
    for start in range(0, len(d) - 64, step):
        for i in range(start, min(start + step, len(d) - 64), 16):
            if len(set(d[i:i + 64])) >= 24:               # a window of padding matches any binary and says nothing
                ws.append(d[i:i + 64]); break
    windows.append(ws[:64])
home = os.path.expanduser('~').encode()
count = 0
for p in files(mnt):
    data = open(p, 'rb').read()
    count += 1
    what = known.get(hashlib.sha256(data).hexdigest())
    if what and len(data) >= 64:
        print('FAIL: %s: %s' % (what, p[len(mnt):])); bad = 1
    hits = max([sum(1 for w in ws if w in data) for ws in windows] or [0])
    if hits >= 2:
        print("FAIL: %d windows of the program's code in %s" % (hits, p[len(mnt):])); bad = 1
    if home in data:
        print("FAIL: this Mac's home path in", p[len(mnt):]); bad = 1
print('checked: %d files; %d known hashes; %d code windows from %d code files' %
      (count, len(known), sum(len(ws) for ws in windows), len(windows)))
sys.exit(bad)
PY
[ $fail -eq 0 ] && echo "dmg_no_game_code: PASS ($DMG)" || { echo "dmg_no_game_code: FAILED"; exit 1; }
