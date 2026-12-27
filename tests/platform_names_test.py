# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Game names carry their platform: the PC and PS1 ports of the same game must not share an app name, a player folder
(~/Library/Application Support/<title>/) or a bundle id. Checks games/*/game.json, the title each program uses, the installer's
list, and the PC repo when it is there (NFS_OTHER_REPO, or ../nfs-classics-pc-recompile).   python3 tests/platform_names_test.py"""
import glob
import json
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")


def load(repo):
    out = []
    for path in sorted(glob.glob(os.path.join(repo, "games", "*", "game.json"))):
        with open(path, encoding="utf-8") as f:
            out.append(json.load(f))
    return out


def text(*path):
    with open(os.path.join(ROOT, *path), encoding="utf-8") as f:
        return f.read()


def main():
    mine, fails = load(ROOT), []
    listed = {g["id"]: g for g in json.loads(text("installer", "installer.json"))["games"]}
    for g in mine:
        for t in (g["title"], g["full_title"]):
            if not t.endswith(" (PS1)"):
                fails.append("%s: %r does not end in ' (PS1)'" % (g["id"], t))
        m = re.search(r'host_main\(argc, argv, "([^"]*)"\)', text("games", g["id"], "main.c"))
        if not m or m.group(1) != g["title"]:
            fails.append("%s: the program's title is not game.json's %r" % (g["id"], g["title"]))
        entry = listed.get(g["id"], {})
        for key in ("title", "bundle_id", "prefix", "space_needed_mb"):
            if entry.get(key) != g[key]:
                fails.append("%s: installer.json's %s is not game.json's" % (g["id"], key))
        if entry and entry["legacy_install"]["sha1"] != g["exe_sha1"]:
            fails.append("%s: installer.json's legacy_install is another program" % g["id"])
    if len(listed) != len(mine):
        fails.append("installer.json lists %d games of %d" % (len(listed), len(mine)))
    other = os.environ.get("NFS_OTHER_REPO") or os.path.join(ROOT, "..", "nfs-classics-pc-recompile")
    theirs = load(other)
    print("checked against %d games of the PC repo" % len(theirs) if theirs else "skipped: the PC repo is not there (set NFS_OTHER_REPO)")
    for key in ("title", "bundle_id"):
        used = [g[key] for g in mine + theirs if key in g]
        if len(set(used)) != len(used):
            fails.append("a %s is used twice: %s" % (key, sorted(used)))
    for f in fails:
        print("FAIL:", f)
    print("%d games, %s" % (len(mine), "FAILED" if fails else "ok"))
    return 1 if fails or not mine else 0


if __name__ == "__main__":
    sys.exit(main())
