#!/usr/bin/python3 -IB
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Is there anything of a game in the DMG?

    dmg_no_game_code.py <dmg, or a folder with its content> [game folder ...]

A game folder is what the installer made on this Mac from a disc: disc.cue, the track images, game.exe and code overlays. Without
one on the command line, the default folder of each game of this port is used. A folder that is not there is only noted.

Looks in every file of the DMG for: names of game files, files too large, recompiled code, the same bytes as a game file or as a
2 MiB block of a disc image, pieces of the game's program, and the home folder of the user who runs this.
Exit 0 and "PASS" in the last line, or exit 1, a line "FAIL: ..." for each problem, and "FAILED" in the last line.
"""
import contextlib
import fnmatch
import glob
import hashlib
import json
import os
import pwd
import re
import subprocess
import sys
import tempfile

PORT = os.path.dirname(os.path.dirname(os.path.realpath(__file__)))
sys.path.insert(0, os.path.join(PORT, "installer", "dmg"))
import own_icon  # noqa: E402

# compared with the name in lower case
GAME_NAMES = """*.iso *.bin *.cue *.img *.exe sl?s_* *.cpe *.psh *.pfn *.tri *.lgs *.lgt *.fam *.vsm *.wsm *.viv *.cnk *.xa *.str
    *.vh *.vb *.mus *.pse *.bnk *.shw *.trk *.qps rec_[0-9]*.c rec_[0-9]*.o rec_table.c rec_funcs.h""".split()
BUILT_GAME = "*.app/contents/macos/nfs*"

MAX_SIZE = 64 << 20
MIN_SIZE = 64               # a smaller file can be the same by chance
BLOCK = 2 << 20

RECOMPILED = re.compile(rb"(?:f|rec)_80[0-9a-f]{6}")
MAX_RECOMPILED = 50         # our own files name some of the functions they replace

IMAGE = re.compile(r"(disc|track\d+)\.bin", re.IGNORECASE)
EXE_HEADER = 2048
PIECE = 64
PIECES = 64                 # for each code file
MIN_VALUES = 24             # a piece with fewer different bytes is padding or a table, and other programs have it too
MIN_HITS = 2                # one piece can be chance


def files_below(top):
    """The regular files below a folder, as sorted paths relative to it. A folder that cannot be read is an error."""
    def give_up(error):
        raise error
    found = []
    for folder, _, names in os.walk(top, onerror=give_up):
        for name in names:
            path = os.path.join(folder, name)
            if os.path.isfile(path) and not os.path.islink(path):
                found.append(os.path.relpath(path, top))
    return sorted(found)


def hashes(path):
    """(hash of the file, hashes of its whole blocks). The file is read once and never held in memory as a whole."""
    whole, blocks = hashlib.sha256(), []
    with open(path, "rb") as f:
        for data in iter(lambda: f.read(BLOCK), b""):
            block = hashlib.sha256(data).digest()
            whole.update(block)         # a hash of the blocks' hashes: the bytes need to be hashed only once
            if len(data) == BLOCK:
                blocks.append(block)
    return whole.digest(), blocks


def pieces(code):
    """Up to PIECES pieces of a program: the first usable one in each of as many equal parts."""
    found = set()
    part = max(PIECE, -(-len(code) // PIECES))
    for start in range(0, len(code), part):
        end = min(start + part, len(code))
        for at in range(start, end - PIECE + 1, PIECE):
            piece = code[at:at + PIECE]
            if len(set(piece)) >= MIN_VALUES:
                found.add(piece)
                break
    return found


class Games:
    """What is known of the games: hashes of their files and disc blocks, pieces of their programs."""

    def __init__(self, folders):
        self.files, self.blocks = {}, {}    # hash: the file it is from
        self.code = {}                      # code file: its pieces
        self.problems = []
        for folder in folders:
            if os.path.isdir(folder):
                self.read(folder)
            else:
                print("note: no game folder %s: the DMG is not compared with this game's files, disc and program" % folder)

    def read(self, folder):
        some_hash = some_piece = False
        for name in files_below(folder):
            path = os.path.join(folder, name)
            if os.path.basename(name) == ".DS_Store" or os.path.getsize(path) < MIN_SIZE:
                continue
            some_hash = True
            is_image = IMAGE.fullmatch(os.path.basename(name))
            whole, blocks = hashes(path)
            self.files[whole] = path
            if is_image:
                self.blocks.update(dict.fromkeys(blocks, path))
            elif not name.lower().endswith(".cue"):
                with open(path, "rb") as f:
                    f.seek(EXE_HEADER if os.path.basename(name).lower() == "game.exe" else 0)
                    self.code[path] = pieces(f.read())
                some_piece = some_piece or bool(self.code[path])
                if len(self.code[path]) < MIN_HITS:
                    print("note: %s has too little code to be searched for in pieces" % path)
        if not some_hash:
            self.problems.append("the game folder %s has no file to compare with" % folder)
        if not some_piece:
            self.problems.append("the game folder %s has no program to search for" % folder)


def home_folders():
    """As bytes. The tests of this port run with another HOME, so the user database is asked too."""
    homes = {os.environ.get("HOME", ""), pwd.getpwuid(os.getuid()).pw_dir}
    return sorted(os.fsencode(home.rstrip("/")) for home in homes if home.rstrip("/"))


def name_problem(name, icon):
    """`icon` is the path of the installer's own icon, the only one allowed."""
    lower = name.lower()
    base = os.path.basename(lower)
    if any(fnmatch.fnmatchcase(base, pattern) for pattern in GAME_NAMES):
        return "the name of a game file or of recompiled code"
    if base.endswith(".icns") and name != icon:
        return "an icon that is not the installer's own"
    if fnmatch.fnmatchcase(lower, BUILT_GAME):
        return "a built game"
    return None


def content_problems(data, games):
    functions = len(set(RECOMPILED.findall(data)))
    if functions > MAX_RECOMPILED:
        yield "names %d recompiled functions" % functions
    for path, code in games.code.items():
        hits = sum(piece in data for piece in code)
        if hits >= MIN_HITS:
            yield "%d of %d pieces of %s" % (hits, len(code), path)
    for home in home_folders():
        if home in data:
            yield "names the home folder %s" % os.fsdecode(home)


def file_problems(path, games):
    size = os.path.getsize(path)
    if size >= MIN_SIZE:
        whole, blocks = hashes(path)
        if whole in games.files:
            yield "the same bytes as " + games.files[whole]
        for source in sorted({games.blocks[block] for block in blocks if block in games.blocks}):
            yield "a block of the disc image " + source
    if size > MAX_SIZE:
        yield "larger than 64 MiB (%d bytes; not searched for pieces of code and names)" % size
        return
    with open(path, "rb") as f:
        yield from content_problems(f.read(), games)


def check(top, games):
    """All problems of the DMG's content in the folder `top`."""
    names = files_below(top)
    problems = [] if names else ["there is no file in it"]
    icon = own_icon.find(top) if any(name.lower().endswith(".icns") for name in names) else None
    for name in names:
        problem = name_problem(name, icon)
        if problem:
            problems.append("%s: %s" % (name, problem))
        problems += ["%s: %s" % (name, problem) for problem in file_problems(os.path.join(top, name), games)]
    print("checked %d files against %d hashes of files, %d of disc blocks, %d pieces of %d code files" % (
        len(names), len(games.files), len(games.blocks), sum(map(len, games.code.values())), len(games.code)))
    return problems


@contextlib.contextmanager
def content(target):
    """The folder with the content of a DMG, attached while it is used; a folder is its own content."""
    if os.path.isdir(target):
        yield target
        return
    folder = tempfile.mkdtemp(prefix="dmg_no_game_code.")
    try:
        subprocess.run(["hdiutil", "attach", "-quiet", "-readonly", "-nobrowse", "-noautoopen", "-mountpoint", folder, target], check=True)
        yield folder
    finally:
        if os.path.ismount(folder):
            detach = ["hdiutil", "detach", "-quiet", folder]
            if subprocess.run(detach).returncode:       # another program, such as Spotlight, may still read in it
                subprocess.run(detach + ["-force"], check=True)
        os.rmdir(folder)


def default_game_folders():
    folders = []
    for path in sorted(glob.glob(os.path.join(glob.escape(PORT), "games", "*", "game.json"))):
        with open(path, encoding="utf-8") as f:
            title = json.load(f)["title"]
        folders.append(os.path.join(os.path.expanduser("~/Library/Application Support"), title, "game"))
    return folders


def main(argv):
    if len(argv) < 2:
        print(__doc__, file=sys.stderr)
        return 2
    target = argv[1]
    try:
        games = Games(argv[2:] or default_game_folders())
        with content(target) as top:
            problems = games.problems + check(top, games)
    except (OSError, subprocess.CalledProcessError) as e:
        problems = ["the check could not be done: %s" % e]
    for problem in problems:
        print("FAIL: " + problem)
    print("dmg_no_game_code: FAILED" if problems else "dmg_no_game_code: PASS (%s)" % target)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
