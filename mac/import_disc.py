#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Import the player's PlayStation disc image for one of the games in this repo.

    import_disc.py <image.cue|image.bin> <player root> [--expect <game id>]

Finds which game the disc is (games/*/disc.json, by the boot executable's SHA-1, "exe_sha1" or "boot_sha1"), copies the image (.cue and every
track file) to <player root>/<game title>/game/, extracts the boot executable next to it as game.exe and the code overlays disc.json lists ("overlays": {file: SHA-1})
under their own file names (the recompiler reads them from game.exe's folder), and prints
"game=<id>" and "title=<title>" on stdout. Exit codes (installer/install.sh): 0 ok, 3 not a PlayStation disc image
this importer reads, 4 not one of these games, 5 one of these games but an edition that is not supported.
Standard library only: it runs on Apple's /usr/bin/python3.
"""
import glob
import hashlib
import json
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
from psxdisc import Disc  # noqa: E402

GAMES = os.path.join(HERE, "..", "games")


def manifests():
    out = []
    for p in sorted(glob.glob(os.path.join(GAMES, "*", "disc.json"))):
        with open(p) as f:
            m = json.load(f)
        m["id"] = os.path.basename(os.path.dirname(p))
        out.append(m)
    return out


def cue_files(cue):
    """The track files a .cue names (in order)."""
    with open(cue, "r", errors="replace") as f:
        names = re.findall(r'FILE\s+"([^"]+)"', f.read())
    return [os.path.join(os.path.dirname(cue), n) for n in names]


def main(argv):
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 2
    src, root = argv[1], argv[2]
    expect = argv[argv.index("--expect") + 1] if "--expect" in argv else None
    low = src.lower()
    if low.endswith(".cue"):
        tracks = cue_files(src)
        if not tracks or not all(os.path.isfile(t) for t in tracks):
            print("import: the .cue names track files that are missing next to it", file=sys.stderr)
            return 3
    elif low.endswith(".bin"):
        tracks = [src]
    else:
        print("import: choose the disc's .cue (or a single-track .bin); %s is not supported" % os.path.basename(src),
              file=sys.stderr)
        return 3
    try:
        disc = Disc(tracks[0])
        boot = disc.boot()
        exe = disc.get(boot)
    except Exception as e:  # not ISO9660, no SYSTEM.CNF, unreadable
        print("import: not a PlayStation data disc (%s)" % e, file=sys.stderr)
        return 3
    sha = hashlib.sha1(exe).hexdigest()
    known = manifests()
    # A boot executable that only loads the game's program (NFS4: SLUS_008.26 runs NFS4.EXE) is matched by
    # "boot_sha1"; then "exe_name" is the program read from the disc and checked against "exe_sha1".
    game = next((m for m in known if sha in (m["exe_sha1"], m.get("boot_sha1"))), None)
    if game is None:
        same_title = [m for m in known if boot.upper().split(";")[0] in [b.upper() for b in m.get("other_boot", [])]]
        if same_title:
            print("import: %s is an edition that is not supported (boot %s, SHA-1 %s); supported: %s" %
                  (same_title[0]["title"], boot, sha, same_title[0]["edition"]), file=sys.stderr)
            return 5
        print("import: not one of the supported games (boot %s, SHA-1 %s)" % (boot, sha), file=sys.stderr)
        return 4
    if expect and game["id"] != expect:
        print("import: this disc is %s, not %s" % (game["title"], expect), file=sys.stderr)
        return 4
    if game.get("boot_sha1") == sha:
        try:
            exe = disc.get(game["exe_name"])
        except Exception:
            exe = b""
        if hashlib.sha1(exe).hexdigest() != game["exe_sha1"]:
            print("import: %s on this disc is not the supported one (%s)" % (game["exe_name"], game["edition"]),
                  file=sys.stderr)
            return 5
    # Multi-track discs (CD audio music): the number of audio tracks the .cue names. Their bytes are not hashed: rips
    # of the same disc differ in audio offset correction, and the game's code is all in the data track.
    want_audio = game.get("audio_tracks", 0)
    if want_audio:
        n_audio = 0
        if low.endswith(".cue"):
            with open(src, "r", errors="replace") as f:
                n_audio = len(re.findall(r"TRACK\s+\d+\s+AUDIO", f.read(), re.I))
        if n_audio != want_audio:
            print("import: %s has %d CD audio tracks; choose the .cue of the whole disc (%d audio tracks)" %
                  (game["title"], n_audio, want_audio), file=sys.stderr)
            return 5
    overlays = {}
    for name, want in game.get("overlays", {}).items():
        try:
            blob = disc.get(name)
        except Exception:
            blob = b""
        if hashlib.sha1(blob).hexdigest() != want:
            print("import: %s on this disc is not the supported one (%s)" % (name, game["edition"]), file=sys.stderr)
            return 5
        overlays[os.path.basename(name)] = blob
    dest = os.path.join(root, game["title"], "game")
    os.makedirs(dest, exist_ok=True)
    # Copy the image under fixed names: disc.cue + its tracks (the .cue is rewritten to name the copies).
    new_names = []
    for k, t in enumerate(tracks):
        name = "track%02d.bin" % (k + 1) if len(tracks) > 1 else "disc.bin"
        shutil.copyfile(t, os.path.join(dest, name))
        new_names.append(name)
    if low.endswith(".cue"):
        with open(src, "r", errors="replace") as f:
            cue = f.read()
        it = iter(new_names)
        cue = re.sub(r'FILE\s+"[^"]+"', lambda m: 'FILE "%s"' % next(it), cue)
    else:
        cue = 'FILE "disc.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n'
    with open(os.path.join(dest, "disc.cue"), "w") as f:
        f.write(cue)
    with open(os.path.join(dest, "game.exe"), "wb") as f:
        f.write(exe)
    for name, blob in overlays.items():
        with open(os.path.join(dest, name), "wb") as f:
            f.write(blob)
    print("game=%s" % game["id"])
    print("title=%s" % game["title"])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
