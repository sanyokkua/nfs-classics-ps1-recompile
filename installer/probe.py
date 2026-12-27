#!/usr/bin/python3 -IB
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""The installer's probe: `probe <disc image>` prints one JSON object that says what the image is (porting kit,
docs/release-and-installer.md section 2.3). It writes nothing. It ships as kit/bin/probe. Exit 0 whatever the answer."""
import json
import os
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "mac"))      # the same place in the kit (kit/bin/probe) and the repo (installer/probe.py)
import ps1_disc  # noqa: E402


def answer(path):
    out = {"verdict": "ok", "game_id": "", "game": "", "platform": "PlayStation", "region": "", "edition": "", "kind": "image",
           "size_bytes": 0, "hash": None, "message": "", "expected": [], "missing": []}
    image = game = None
    try:
        image = ps1_disc.Image(path)
        game = image.identify().game
        out.update(region="USA (NTSC-U)", edition=game["serial"])
    except ps1_disc.Refused as e:
        game = e.game
        out.update(verdict=e.verdict, message=str(e), missing=e.missing)
    if game:
        out.update(game_id=game["id"], game=ps1_disc.plain(game), expected=["SYSTEM.CNF", game["exe_name"]] + list(game.get("overlays", {})))
    if image:
        out.update(size_bytes=image.size, hash=getattr(image, "hash", None))
    return out


def main(argv):
    try:
        out = answer(argv[1] if len(argv) == 2 else "")
    except OSError:
        out = {"verdict": "unreadable", "message": "This file could not be read."}
    print(json.dumps(out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
