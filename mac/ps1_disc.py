# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""Which game a player's PlayStation disc image is (games/<id>/game.json), for the installer's probe and its copy step.
Python 3.9 standard library only: it runs on Apple's /usr/bin/python3. It writes nothing."""
import hashlib
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))
from psxdisc import RAW, Disc  # noqa: E402

GAMES = os.path.join(HERE, "..", "games")
EXE, CUE = "game.exe", "disc.cue"                       # what the game folder calls them (the host opens these)


class Refused(Exception):
    """This image cannot be used: the installer's verdict, and why in plain words."""
    def __init__(self, verdict, message, game=None, missing=()):
        super().__init__(message)
        self.verdict, self.game, self.missing = verdict, game, list(missing)


def games():
    out = []
    for name in sorted(os.listdir(GAMES)):
        path = os.path.join(GAMES, name, "game.json")
        if os.path.isfile(path):
            with open(path, encoding="utf-8") as f:
                out.append(json.load(f))
    return out


def sha1(data):
    return hashlib.sha1(data).hexdigest()


def cue_text(path):
    with open(path, encoding="utf-8-sig", errors="replace") as f:
        return f.read()


def cue_files(text):
    return re.findall(r'^\s*FILE\s+"([^"]+)"', text, re.M | re.I)


def audio_tracks(text):
    return len(re.findall(r"^\s*TRACK\s+\d+\s+AUDIO", text, re.M | re.I))


def cue_problem(text):
    """Why the game's own disc reader (runtime/hw/disc.c) would refuse this .cue; empty when it takes it."""
    tracks = re.split(r"^\s*TRACK\s+", text, flags=re.M | re.I)[1:]
    for i, track in enumerate(tracks):
        m = re.match(r"(\d+)\s+(\S+)", track)
        if not m or int(m.group(1)) != i + 1 or i >= 99:
            return "its tracks are not numbered 1, 2, 3"
        if m.group(2).upper() not in ("AUDIO", "MODE1/2352", "MODE2/2352"):
            return "it is not a raw image (2352 bytes a sector)"
        if not re.search(r"^\s*INDEX\s+0*1\s+\d+:\d+:\d+", track, re.M | re.I):
            return "track %d has no INDEX 01" % (i + 1)
    return "" if tracks else "it has no tracks"


class Image:
    """One disc image: `tracks` (its files, the data track first), `cue` (the text; None for a lone .bin) and, once it is
    known to be good, `game` (its game.json), `files` ({name in the game folder: bytes}: the program and its overlays)."""
    def __init__(self, path):
        self.path, self.cue, self.tracks, self.game, self.files = path, None, [path], None, {}
        kind = os.path.splitext(path)[1].lower()
        if os.path.isdir(path):
            raise Refused("unreadable", "Choose the disc image itself (its .cue file), not a folder.")
        if kind not in (".cue", ".bin"):
            raise Refused("unreadable", "Choose the disc image's .cue file, or its .bin file when there is only one.")
        try:
            with open(path, "rb") as f:
                f.read(1)
            if kind == ".cue":
                self.cue = cue_text(path)
        except OSError:
            raise Refused("unreadable", "This file could not be opened. Check that it is still there and that you may read it.")
        if self.cue is not None:
            names = cue_files(self.cue)
            if not names:
                raise Refused("unreadable", "This .cue file names no disc image.")
            self.tracks = [os.path.join(os.path.dirname(path), n) for n in names]
            problem = cue_problem(self.cue)
            if problem:
                raise Refused("unreadable", "This .cue file cannot be used: %s." % problem)
            missing = [n for n, t in zip(names, self.tracks) if not os.path.isfile(t)]
            if missing:
                raise Refused("incomplete", "The .cue file names files that are not beside it.", missing=missing)
        self.size = sum(os.path.getsize(t) for t in self.tracks)

    def _boot(self):
        try:
            disc = Disc(self.tracks[0])
            names = [n.upper() for n, _lba, _size in disc.files()]
        except (OSError, ValueError, IndexError):
            raise Refused("unreadable", "This file is not a disc image that can be read.")
        if disc.sector != RAW:
            raise Refused("unreadable", "This disc image has 2048 bytes a sector. The game needs a raw one with 2352 (.cue and .bin).")
        try:
            return disc, names, disc.boot()
        except (OSError, ValueError):
            raise Refused("not_platform", "This is not a PlayStation disc image.")

    def identify(self):
        disc, _names, boot = self._boot()
        known = games()
        try:
            digest = sha1(disc.get(boot))
        except (OSError, ValueError):
            raise Refused("incomplete", "This disc image is not complete: its program is missing.", missing=[boot.upper()])
        self.hash = {"file": boot.upper(), "algo": "sha1", "value": digest}
        # High Stakes boots a small program that loads the game's own one: "boot_sha1" is the first, "exe_name" the second
        self.game = game = next((g for g in known if digest == g.get("boot_sha1", g["exe_sha1"])), None)
        if game is None:
            for g in known:
                names = [g.get("boot_name", g["exe_name"])] + g["other_boot"]
                if boot.upper() in [n.upper() for n in names]:
                    raise Refused("wrong_edition", "This is %s, but another edition. Supported: %s." % (plain(g), g["edition"]), g)
            raise Refused("wrong_game", "This is a PlayStation disc, but not one of the games this installer builds.")
        if game.get("audio_tracks", 0) and audio_tracks(self.cue or "") != game["audio_tracks"]:
            raise Refused("incomplete", "Choose the .cue file of the whole disc: %s has %d music tracks." % (plain(game), game["audio_tracks"]), game)
        volume = int.from_bytes(disc.user(16)[80:84], "little")
        if self.size // disc.sector < volume:
            raise Refused("incomplete", "This disc image is not complete: its end is missing.", game)
        for name, want in [(game["exe_name"], game["exe_sha1"])] + list(game.get("overlays", {}).items()):
            try:
                data = disc.get(name)
            except (OSError, ValueError):
                raise Refused("incomplete", "This disc image is not complete: files are missing.", game, [name])
            if sha1(data) != want:
                raise Refused("wrong_edition", "%s on this disc is not the one the port is made for. Supported: %s." % (name, game["edition"]), game)
            self.files[EXE if name == game["exe_name"] else os.path.basename(name)] = data
        if not game["ready"]:
            raise Refused("not_ready", game["not_ready_message"], game)
        return self

    def own_cue(self):
        """The .cue text for the copy in the game folder, and the names of the tracks there."""
        names = ["disc.bin"] if len(self.tracks) == 1 else ["track%02d.bin" % (i + 1) for i in range(len(self.tracks))]
        if self.cue is None:
            return 'FILE "disc.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n', names
        left = iter(names)
        return re.sub(r'^(\s*FILE\s+")[^"]+(")', lambda m: m.group(1) + next(left) + m.group(2), self.cue, flags=re.M | re.I), names


def plain(game):
    return game["full_title"].replace(" (PS1)", "")


def installed_problem(folder, game):
    """Why the game cannot be built from (and played with) the files in `folder`; empty when it can."""
    for name, want in [(EXE, game["exe_sha1"])] + [(os.path.basename(n), s) for n, s in game.get("overlays", {}).items()]:
        try:
            with open(os.path.join(folder, name), "rb") as f:
                if sha1(f.read()) != want:
                    return "%s is not the disc's" % name
        except OSError:
            return "%s is missing" % name
    try:
        cue = cue_text(os.path.join(folder, CUE))
    except OSError:
        return "%s is missing" % CUE
    if cue_problem(cue):
        return "%s cannot be used: %s" % (CUE, cue_problem(cue))
    for name in cue_files(cue) or ["the disc image"]:
        path = os.path.join(folder, name)
        if not os.path.isfile(path) or os.path.getsize(path) < RAW:
            return "%s is missing" % name
    return ""
