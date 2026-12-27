# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""The installer's own parts with small stand-in discs (no game data): the probe, the copy step, the build and app steps."""
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = os.path.join(os.path.dirname(os.path.realpath(__file__)), "..")
PY = "/usr/bin/python3"
PROGRAM, LOADER, OVERLAY = b"PS-X EXE the stand-in program", b"PS-X EXE a stand-in loader", b"an overlay"
GAMES = {
    "one": {"exe_name": "SLUS_000.01", "exe_sha1": PROGRAM, "other_boot": ["SLES_000.01"], "overlays": {"DIR/FRONT.BIN": OVERLAY}},
    "two": {"exe_name": "TWO.EXE", "exe_sha1": PROGRAM + b"2", "boot_name": "SLUS_000.02", "boot_sha1": LOADER, "other_boot": []},
    "cdda": {"exe_name": "SLUS_000.03", "exe_sha1": PROGRAM + b"3", "audio_tracks": 2, "other_boot": []},
    "later": {"exe_name": "SLUS_000.04", "exe_sha1": PROGRAM + b"4", "other_boot": [], "ready": False, "not_ready_message": "Not yet."},
}


def write(path, data=b""):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def record(name, lba, size, folder=False):
    n = name.encode() if isinstance(name, str) else name
    r = bytearray(33 + len(n) + (len(n) + 1) % 2)
    r[0], r[25], r[32] = len(r), 2 if folder else 0, len(n)
    r[2:6], r[10:14] = lba.to_bytes(4, "little"), size.to_bytes(4, "little")
    r[33:33 + len(n)] = n
    return bytes(r)


def image(files):
    """A raw 2352-byte disc image with an ISO 9660 file system of these files ({"DIR/NAME": bytes}, one folder deep)."""
    sectors, entries = {}, {"": []}
    at = 30
    for name, data in files.items():
        folder, _, leaf = name.rpartition("/")
        entries.setdefault(folder, []).append(record(leaf + ";1", at, len(data)))
        for i in range(0, max(1, len(data)), 2048):
            sectors[at] = data[i:i + 2048]
            at += 1
    for i, folder in enumerate(sorted(entries)[1:]):
        sectors[21 + i] = record(b"\0", 21 + i, 2048, True) + record(b"\1", 20, 2048, True) + b"".join(entries[folder])
        entries[""].append(record(folder, 21 + i, 2048, True))
    sectors[20] = record(b"\0", 20, 2048, True) + record(b"\1", 20, 2048, True) + b"".join(entries[""])
    top = bytearray(2048)
    top[0:6], top[80:84] = b"\1CD001", at.to_bytes(4, "little")
    top[156:190] = record(b"\0", 20, 2048, True)
    sectors[16] = bytes(top)
    return b"".join(b"\0" * 24 + sectors.get(i, b"").ljust(2048, b"\0") + b"\0" * 280 for i in range(at))


def files(boot, **more):
    return dict({"SYSTEM.CNF": b"BOOT = cdrom:\\%s;1\r\n" % boot.encode()}, **more)


ONE = files("SLUS_000.01", **{"SLUS_000.01": PROGRAM, "DIR/FRONT.BIN": OVERLAY})


class Base(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory(prefix="ps1 installer's ")       # a space and an apostrophe, as a player's folders may have
        self.addCleanup(t.cleanup)
        self.t = os.path.realpath(t.name)
        self.kit = os.path.join(self.t, "kit")
        for src, to in (("installer/probe.py", "bin/probe"), ("installer/install_steps.sh", "bin/install_steps.sh"), ("mac/copy_disc.py", "mac/copy_disc.py"),
                        ("mac/ps1_disc.py", "mac/ps1_disc.py"), ("mac/assemble_app.sh", "mac/assemble_app.sh"), ("mac/build_game.sh", "mac/build_game.sh"),
                        ("tools/psxdisc.py", "tools/psxdisc.py"), ("tools/disc_icon.py", "tools/disc_icon.py"), ("VERSION", "VERSION")):
            os.makedirs(os.path.dirname(os.path.join(self.kit, to)), exist_ok=True)
            shutil.copy(os.path.join(ROOT, src), os.path.join(self.kit, to))
        for gid, g in GAMES.items():
            game = dict({"id": gid, "title": gid + " (PS1)", "full_title": "Game " + gid + " (PS1)", "bundle_id": "org.example." + gid, "serial": gid, "edition": "USA",
                         "ready": True, "frameworks": ["libSDL3.0.dylib"], "icon": {"file": "NONE", "crop": [0, 0, 1]}}, **g)
            for key in ("exe_sha1", "boot_sha1"):
                if key in game:
                    game[key] = hashlib.sha1(game[key]).hexdigest()
            game["overlays"] = {n: hashlib.sha1(d).hexdigest() for n, d in game.get("overlays", {}).items()}
            write(os.path.join(self.kit, "games", gid, "game.json"), json.dumps(game).encode())
        self.game = os.path.join(self.t, "player folder", "game")

    def disc(self, content, name="My disc.bin", audio=0):
        data = content if isinstance(content, bytes) else image(content)
        write(os.path.join(self.t, "discs", name), data)
        cue = 'FILE "%s" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n' % name
        for i in range(audio):
            write(os.path.join(self.t, "discs", "music %d.bin" % i), b"%d" % i * 2352)
            cue += 'FILE "music %d.bin" BINARY\r\n  TRACK %02d AUDIO\r\n    INDEX 01 00:00:00\r\n' % (i, i + 2)
        path = os.path.join(self.t, "discs", name[:-4] + ".cue")
        write(path, cue.encode())
        return path

    def run_py(self, script, *args):
        r = subprocess.run([PY, "-IB", os.path.join(self.kit, script)] + list(args), capture_output=True, text=True)
        self.assertNotIn("Traceback", r.stderr)
        return r.returncode, r.stdout


class Probe(Base):
    def verdict(self, path):
        code, out = self.run_py("bin/probe", path)
        self.assertEqual(code, 0)
        a = json.loads(out)
        self.assertTrue(a["verdict"] == "ok" or a["message"])
        return a["verdict"], a["game_id"]

    def test_verdicts(self):
        self.assertEqual(self.verdict(self.disc(ONE)), ("ok", "one"))
        self.assertEqual(self.verdict(os.path.join(self.t, "discs", "My disc.bin")), ("ok", "one"))
        self.assertEqual(self.verdict(self.disc(files("SLUS_000.02", **{"SLUS_000.02": LOADER, "TWO.EXE": PROGRAM + b"2"}))), ("ok", "two"))
        self.assertEqual(self.verdict(self.disc(files("SLUS_000.02", **{"SLUS_000.02": LOADER}))), ("incomplete", "two"))
        self.assertEqual(self.verdict(self.disc(files("SLUS_000.04", **{"SLUS_000.04": PROGRAM + b"4"}))), ("not_ready", "later"))
        self.assertEqual(self.verdict(self.disc(files("SLES_000.01", **{"SLES_000.01": b"PAL"}))), ("wrong_edition", "one"))
        self.assertEqual(self.verdict(self.disc(dict(ONE, **{"SLUS_000.01": b"patched"}))), ("wrong_edition", "one"))
        self.assertEqual(self.verdict(self.disc(dict(ONE, **{"DIR/FRONT.BIN": b"patched"}))), ("wrong_edition", "one"))
        self.assertEqual(self.verdict(self.disc(files("SLUS_999.99", **{"SLUS_999.99": b"other"}))), ("wrong_game", ""))
        self.assertEqual(self.verdict(self.disc({"SYSTEM.CNF": b"BOOT2 = cdrom0:\\SLUS_203.62;1"})), ("not_platform", ""))
        self.assertEqual(self.verdict(self.disc({"README.TXT": b""})), ("not_platform", ""))
        self.assertEqual(self.verdict(self.disc(image(ONE)[:-2352])), ("incomplete", "one"))
        self.assertEqual(self.verdict(self.disc(image(files("SLUS_000.01", **{"SLUS_000.01": PROGRAM * 4000}))[:31 * 2352])), ("incomplete", ""))
        self.assertEqual(self.verdict(self.disc(b"not an image" * 4000)), ("unreadable", ""))
        for path in (self.t, os.path.join(self.t, "gone.cue"), os.path.join(self.kit, "VERSION")):
            self.assertEqual(self.verdict(path), ("unreadable", ""))

    def test_a_cue_with_a_byte_order_mark(self):
        disc = self.disc(ONE)
        write(disc, b"\xef\xbb\xbf" + read(disc))
        self.assertEqual(self.verdict(disc), ("ok", "one"))

    def test_images_the_game_could_not_read(self):
        disc = self.disc(ONE)
        good, raw = read(disc), read(os.path.join(self.t, "discs", "My disc.bin"))
        for bad in (good.replace(b"INDEX 01", b"INDEX 00"), good.replace(b"TRACK 01", b"TRACK 100"), good.replace(b"MODE2/2352", b"MODE1/2048")):
            self.assertNotEqual(bad, good)
            write(disc, bad)
            self.assertEqual(self.verdict(disc), ("unreadable", ""))
        plain = os.path.join(self.t, "discs", "plain.bin")
        write(plain, b"".join(raw[i + 24:i + 24 + 2048] for i in range(0, len(raw), 2352)))       # 2048-byte sectors
        self.assertEqual(self.verdict(plain), ("unreadable", ""))

    def test_a_short_data_track_beside_its_music(self):
        disc = self.disc(files("SLUS_000.03", **{"SLUS_000.03": PROGRAM + b"3", "Z.DAT": b"later data"}), audio=2)
        track = os.path.join(self.t, "discs", "My disc.bin")
        write(track, read(track)[:-2352 * 1])
        for name in ("music 0.bin", "music 1.bin"):
            write(os.path.join(self.t, "discs", name), b"")
        self.assertEqual(self.verdict(disc), ("incomplete", "cdda"))

    def test_the_whole_disc_is_asked_for(self):
        disc = files("SLUS_000.03", **{"SLUS_000.03": PROGRAM + b"3"})
        self.assertEqual(self.verdict(self.disc(disc, audio=2)), ("ok", "cdda"))
        os.remove(os.path.join(self.t, "discs", "music 1.bin"))
        self.assertEqual(self.verdict(os.path.join(self.t, "discs", "My disc.cue")), ("incomplete", ""))
        self.assertEqual(self.verdict(os.path.join(self.t, "discs", "My disc.bin")), ("incomplete", "cdda"))


class Copy(Base):
    def test_copy_and_check(self):
        disc = self.disc(ONE)
        write(os.path.join(self.game, "mine.txt"), b"mine")
        write(os.path.join(self.game, "game.exe"), b"old")
        code, out = self.run_py("mac/copy_disc.py", disc, self.game, "one")
        self.assertEqual(code, 0, out)
        self.assertEqual(sorted(os.listdir(self.game)), ["FRONT.BIN", "disc.bin", "disc.cue", "game.exe", "mine.txt"])
        self.assertEqual([os.path.basename(l) for l in out.splitlines() if l.startswith("CREATED ")], ["disc.bin", "disc.cue", "FRONT.BIN"])
        self.assertEqual(read(os.path.join(self.game, "game.exe")), PROGRAM)
        self.assertEqual(read(os.path.join(self.game, "disc.bin")), image(ONE))
        self.assertIn(b'FILE "disc.bin" BINARY', read(os.path.join(self.game, "disc.cue")))
        self.assertEqual(os.listdir(os.path.dirname(self.game)), ["game"])
        self.assertEqual(self.run_py("mac/copy_disc.py", "--check", self.game, "one")[0], 0)
        for name in ("FRONT.BIN", "disc.bin", "disc.cue", "game.exe"):
            with self.subTest(name):
                kept = read(os.path.join(self.game, name))
                os.remove(os.path.join(self.game, name))
                code, out = self.run_py("mac/copy_disc.py", "--check", self.game, "one")
                self.assertEqual(code, 1)
                self.assertIn(name, out)
                write(os.path.join(self.game, name), kept)

    def test_every_track(self):
        code, out = self.run_py("mac/copy_disc.py", self.disc(files("SLUS_000.03", **{"SLUS_000.03": PROGRAM + b"3"}), audio=2), self.game, "cdda")
        self.assertEqual(code, 0, out)
        self.assertEqual(sorted(os.listdir(self.game)), ["disc.cue", "game.exe", "track01.bin", "track02.bin", "track03.bin"])
        self.assertEqual(read(os.path.join(self.game, "disc.cue")).count(b'FILE "track0'), 3)

    def test_another_disc_leaves_the_old_files(self):
        write(os.path.join(self.game, "game.exe"), b"old")
        code, out = self.run_py("mac/copy_disc.py", self.disc(ONE), self.game, "two")
        self.assertEqual((code, sum(l.startswith("ERROR ") for l in out.splitlines())), (1, 1))
        self.assertEqual((read(os.path.join(self.game, "game.exe")), os.listdir(self.game)), (b"old", ["game.exe"]))


class Steps(Base):
    """The whole install script; the recompiler and the runtime are stand-ins, the compiler is the real one."""
    def setUp(self):
        super().setUp()
        self.app = os.path.join(self.t, "Apps", "one (PS1).app")
        os.makedirs(os.path.dirname(self.app))
        write(os.path.join(self.kit, "recomp/psxrecomp.py"), b"import sys\nfor n in range(5): open('%s/rec_%d.c' % (sys.argv[3], n), 'w').write('int f%d;' % n)\n")
        one = os.path.join(self.kit, "games/one")
        for name, code in (("recomp.json", b"{}"), ("hooks.c", b"int hooks;"), ("main.c", b"int main(void) { return 7; }")):
            write(os.path.join(one, name), code)
        write(os.path.join(self.kit, "lib/order.txt"), b"libone.a\n")
        subprocess.run(["xcrun", "clang", "-c", "-x", "c", "/dev/null", "-o", os.path.join(self.t, "none.o")], check=True)
        subprocess.run(["ar", "rcs", os.path.join(self.kit, "lib/libone.a"), os.path.join(self.t, "none.o")], check=True, capture_output=True)
        os.makedirs(os.path.join(self.kit, "Frameworks"))
        subprocess.run(["xcrun", "clang", "-dynamiclib", "-x", "c", "/dev/null", "-install_name", "@rpath/libSDL3.0.dylib", "-o",
                        os.path.join(self.kit, "Frameworks/libSDL3.0.dylib")], check=True)

    def install(self, mode, source=""):
        saves = os.path.join(os.path.dirname(self.game), "saves")
        env = dict(os.environ, PORT_SOURCE=source, PORT_APP=self.app, PORT_DATA=self.game, PORT_SAVES=saves, PORT_LOGS=self.t + "/logs", PORT_KIT=self.kit,
                   PORT_WORK=self.game + "/work", PORT_MODE=mode, PORT_JOBS="2", PORT_GAME="one")
        r = subprocess.run(["/bin/bash", os.path.join(self.kit, "bin/install_steps.sh")], env=env, capture_output=True, text=True)
        return r.returncode, r.stdout, r.stderr

    def test_install_then_rebuild(self):
        code, out, err = self.install("install", self.disc(ONE))
        self.assertEqual(code, 0, out + err)
        for step in ("clt", "disc", "copy", "translate", "compile", "app", "finish"):
            self.assertIn("DONE " + step, out)
        binary = os.path.join(self.app, "Contents/MacOS/one")
        self.assertEqual(subprocess.run([binary]).returncode, 7)
        self.assertFalse(os.path.exists(self.game + "/work"))
        os.remove(binary)
        code, out, err = self.install("rebuild")
        self.assertEqual(code, 0, out + err)
        self.assertEqual(subprocess.run([binary]).returncode, 7)

    def test_a_failed_swap_brings_the_old_app_back(self):
        self.assertEqual(self.install("install", self.disc(ONE))[0], 0)
        # an mv that copies half the new app and fails, as a full disk on another volume does
        write(os.path.join(self.t, "stubs/mv"), b'#!/bin/bash\ncase "$1" in */app.new) mkdir -p "$2/Contents"; exit 1;; esac\nexec /bin/mv "$@"\n')
        os.chmod(os.path.join(self.t, "stubs/mv"), 0o755)
        path = os.environ["PATH"]
        self.addCleanup(os.environ.__setitem__, "PATH", path)
        os.environ["PATH"] = os.path.join(self.t, "stubs") + ":" + path
        self.assertEqual(self.install("rebuild")[0], 1)
        self.assertEqual(subprocess.run([os.path.join(self.app, "Contents/MacOS/one")]).returncode, 7)

    def test_an_app_moved_aside_by_a_run_that_died(self):
        self.assertEqual(self.install("install", self.disc(ONE))[0], 0)
        os.makedirs(self.game + "/work")
        os.rename(self.app, self.game + "/work/app.old")               # the power went between the two moves of the swap
        write(os.path.join(self.kit, "games/one/hooks.c"), b"no C at all")
        self.assertEqual(self.install("rebuild")[0], 1)
        self.assertEqual(subprocess.run([os.path.join(self.app, "Contents/MacOS/one")]).returncode, 7)

    def test_code_that_does_not_compile(self):
        write(os.path.join(self.kit, "games/one/hooks.c"), b"no C at all")
        code, out, err = self.install("install", self.disc(ONE))
        self.assertEqual((code, sum(l.startswith("ERROR ") for l in out.splitlines())), (1, 1), out + err)
        self.assertIn("hooks.c", err)
        self.assertFalse(os.path.exists(self.app))


if __name__ == "__main__":
    unittest.main()
