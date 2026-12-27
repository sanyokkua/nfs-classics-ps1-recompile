#!/usr/bin/python3 -IB
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""The installer's copy step: the player's disc image and the game's program into the game folder.

    copy_disc.py <disc image> <game folder> <game id>       disc.cue, its track files, game.exe and the program's overlays
    copy_disc.py --check <game folder> <game id>            can the game be built from these files?

Everything goes to <game folder>/.installing first and is checked there; then each file takes its place, the tracks before the .cue that
names them. Nothing else in the game folder is touched. On the same volume the tracks take no space of their own (APFS clones).
Output: `PROGRESS <0-100> <text>`, `CREATED <path>` for each file that was not there before; on failure one `ERROR <message>` line and exit 1.
"""
import os
import shutil
import signal
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.realpath(__file__)))
import ps1_disc  # noqa: E402


class CopyError(Exception):
    pass


def say(kind, text):
    print("%s %s" % (kind, "".join(c for c in str(text) if c >= " " and c != "\x7f")), flush=True)


def copy_track(source, dest, done, total):
    p = subprocess.Popen(["/bin/cp", "-c", source, dest], stderr=subprocess.PIPE)       # -c: a clone, or a plain copy where that cannot be
    try:
        while p.poll() is None:
            have = os.path.getsize(dest) if os.path.exists(dest) else 0
            say("PROGRESS", "%d Copying the disc image" % min(97, (done + have) * 97 // total))
            try:
                p.wait(1)
            except subprocess.TimeoutExpired:
                pass
    finally:
        if p.poll() is None:
            p.kill()
            p.wait()
    if p.returncode != 0:
        why = p.stderr.read().decode("utf-8", "replace").strip().splitlines()
        raise CopyError("Copying the disc image failed (%s)." % (why[-1] if why else "no reason given"))
    os.chmod(dest, 0o644)


def install(path, dest, game_id):
    try:
        image = ps1_disc.Image(path).identify()
    except ps1_disc.Refused as e:
        raise CopyError(str(e))
    if image.game["id"] != game_id:
        raise CopyError("This disc image now holds another game than the one chosen. Start the installer again and pick your disc image.")
    part = os.path.join(dest, ".installing")
    shutil.rmtree(part, ignore_errors=True)
    os.makedirs(part)
    try:
        cue, names = image.own_cue()
        done = 0
        for source, name in zip(image.tracks, names):
            copy_track(source, os.path.join(part, name), done, max(1, image.size))
            done += os.path.getsize(source)
        for name, data in [(ps1_disc.CUE, cue.encode("utf-8"))] + list(image.files.items()):
            with open(os.path.join(part, name), "wb") as f:
                f.write(data)
        problem = ps1_disc.installed_problem(part, image.game)
        if problem or sum(os.path.getsize(os.path.join(part, n)) for n in names) != image.size:
            raise CopyError("The copy of the disc image is not complete (%s)." % (problem or "its size is wrong"))
        for name in names + [ps1_disc.CUE] + list(image.files):
            if not os.path.exists(os.path.join(dest, name)):
                say("CREATED", os.path.join(dest, name))
            os.replace(os.path.join(part, name), os.path.join(dest, name))
    finally:
        shutil.rmtree(part, ignore_errors=True)
    say("PROGRESS", "100 Copied")


def check(folder, game_id):
    game = next((g for g in ps1_disc.games() if g["id"] == game_id), None)
    problem = ps1_disc.installed_problem(folder, game) if game else "no game %s" % game_id
    if problem:
        raise CopyError("The game files in %s cannot be used (%s). Close this window and open the installer again, choose Remove "
                        "(your saves are kept), then install from your disc image." % (folder, problem))


def stopped(_signal, _frame):
    raise KeyboardInterrupt


def main(argv):
    if len(argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    signal.signal(signal.SIGTERM, stopped)
    try:
        if argv[1] == "--check":
            check(argv[2], argv[3])
        else:
            install(argv[1], argv[2].rstrip("/"), argv[3])
    except KeyboardInterrupt:
        return 143
    except (CopyError, OSError) as e:
        say("ERROR", e if isinstance(e, CopyError) else "The game files could not be copied: %s." % (e.strerror or e))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
