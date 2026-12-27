# SPDX-License-Identifier: MIT
# Copyright (c) 2026 sanyokkua and contributors
"""tests/dmg_no_game_code.py finds each kind of game code, and nothing in a clean DMG. All files here are made up.

    /usr/bin/python3 -IB tests/test_dmg_no_game_code.py
"""
import contextlib
import io
import os
import pwd
import random
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.realpath(__file__))
PORT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import dmg_no_game_code as leak  # noqa: E402

APP = "One - Installer 1.0.app/Contents/"
RANDOM = random.Random(1)       # the same "game" in every run


def noise(size):
    return RANDOM.getrandbits(8 * size).to_bytes(size, "little")


EXE = b"PS-X EXE".ljust(leak.EXE_HEADER, b"\0") + noise(100000)
OVERLAY = noise(30000)
DISC = noise(2 * leak.BLOCK + 5000)
CUE = b'FILE "disc.bin" BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n'


def write(top, name, data):
    path = os.path.join(top, name)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)


class DmgNoGameCode(unittest.TestCase):
    def setUp(self):
        self.t = tempfile.mkdtemp()
        self.addCleanup(shutil.rmtree, self.t)
        self.dmg, self.game = os.path.join(self.t, "dmg"), os.path.join(self.t, "game")
        for name, data in (("disc.cue", CUE), ("disc.bin", DISC), ("game.exe", EXE), ("RACE.BIN", OVERLAY)):
            write(self.game, name, data)
        write(self.dmg, "Read me first.pdf", b"%PDF " + noise(1000))
        write(self.dmg, APP + "MacOS/InstallerApp", noise(50000))
        write(self.dmg, APP + "Resources/kit/bin/probe", b"#!/usr/bin/python3 -IB\n")

    def plant(self, name, data=b"some text"):
        write(self.dmg, name, data)

    def run_check(self, *folders):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = leak.main(["check", self.dmg, *(folders or [self.game])])
        return code, out.getvalue().splitlines()

    def assert_pass(self, *folders):
        code, lines = self.run_check(*folders)
        self.assertEqual((code, lines[-1]), (0, "dmg_no_game_code: PASS (%s)" % self.dmg), lines)
        return lines

    def assert_fail(self, *expected, folders=()):
        """One FAIL line for each expected text, in this order, and no other."""
        code, lines = self.run_check(*folders)
        self.assertEqual((code, lines[-1]), (1, "dmg_no_game_code: FAILED"), lines)
        fails = [line for line in lines if line.startswith("FAIL: ")]
        self.assertEqual(len(fails), len(expected), fails)
        for text, line in zip(expected, fails):
            self.assertIn(text, line)

    def test_clean(self):
        lines = self.assert_pass()
        self.assertIn("checked 3 files against 4 hashes of files, 2 of disc blocks, 128 pieces of 2 code files", lines)

    # 1. names
    def test_names_of_game_files(self):
        names = """a.iso a.bin a.cue a.img a.exe SLUS_002.04 sles_123 a.cpe a.psh a.pfn a.tri a.lgs a.lgt a.fam a.vsm a.wsm a.viv a.cnk
            a.xa a.str a.vh a.vb a.mus a.pse a.bnk a.shw a.trk a.qps A.VIV rec_0.c rec_12_a.o rec_table.c rec_funcs.h""".split()
        for number, name in enumerate(names):
            self.plant("%03d/%s" % (number, name))
        self.assert_fail(*("/%s: the name of a game file" % name for name in names))

    def test_built_game(self):
        self.plant("NFS.app/Contents/MacOS/nfs1")
        self.assert_fail("nfs1: a built game")

    def test_names_that_are_fine(self):
        for name in ("rec_notes.c", "psx_rec.h", "nfs1", "games/nfs1/main.c", "bin/binary", "NFS.app/Contents/MacOS/Installer"):
            self.plant(name)
        self.assert_pass()

    def test_foreign_icon(self):
        self.plant(APP + "Resources/icon.icns", noise(500))
        self.assert_fail("icon.icns: an icon that is not")

    def test_own_icon(self):
        icon = os.path.join(self.dmg, APP, "Resources/icon.icns")
        subprocess.run([os.path.join(PORT, "installer/dmg/make_icon.sh"), os.path.join(PORT, "installer/icon.svg"), icon], check=True)
        self.assert_pass()
        shutil.copy(icon, os.path.join(self.dmg, "Game.icns"))
        self.assert_fail("Game.icns: an icon that is not")

    # 2. size
    def test_size(self):
        self.plant("large")
        os.truncate(os.path.join(self.dmg, "large"), 64 << 20)
        absent = os.path.join(self.t, "absent")     # 64 MiB of zeros are slow to search for pieces
        self.assert_pass(absent)
        os.truncate(os.path.join(self.dmg, "large"), (64 << 20) + 1)
        self.assert_fail("large: larger than 64 MiB", folders=[absent])

    # 3. recompiled code
    def test_recompiled_functions(self):
        names = [b"%s_80%06x" % (kind, number) for number in range(0xabc0, 0xabc0 + 26) for kind in (b"f", b"rec")]
        self.plant("code", b" ".join(names[:50] * 3))
        self.assert_pass()
        self.plant("code", b" ".join(names[:51]))
        self.assert_fail("code: names 51 recompiled functions")

    # 4. the same bytes
    def test_same_file(self):
        self.plant("a", CUE)
        self.plant("b", DISC[-3000:])       # the rest after the last whole block: only the whole image is known
        self.assert_fail("a: the same bytes as " + os.path.join(self.game, "disc.cue"))

    def test_whole_image(self):
        self.plant("a", DISC)
        self.assert_fail("a: the same bytes as", "a: a block of the disc image")

    def test_block_of_an_image(self):
        self.plant("a", DISC[leak.BLOCK:2 * leak.BLOCK])
        self.assert_fail("a: a block of the disc image " + os.path.join(self.game, "disc.bin"))

    def test_image_with_tracks(self):
        os.rename(os.path.join(self.game, "disc.bin"), os.path.join(self.game, "track01.bin"))
        track2 = noise(leak.BLOCK)
        write(self.game, "track02.bin", track2)
        self.plant("a", track2 + b"more")
        self.plant("b", DISC[:leak.BLOCK])
        self.assert_fail("a: a block of the disc image %s/track02.bin" % self.game, "b: a block of the disc image %s/track01.bin" % self.game)

    def test_tiny_file_says_nothing(self):
        write(self.game, "tiny", b"x" * 63)
        self.plant("a", b"x" * 63)
        self.assert_pass()

    # 5. pieces of the program
    def test_pieces(self):
        for code_file, code in (("game.exe", EXE[leak.EXE_HEADER:]), ("RACE.BIN", OVERLAY)):
            with self.subTest(code_file):
                self.plant("a", noise(777) + code[10000:14000] + noise(777))
                self.assert_fail("pieces of " + os.path.join(self.game, code_file))

    def test_one_piece_is_chance(self):
        piece = sorted(leak.pieces(OVERLAY))[0]
        self.plant("a", noise(777) + piece + noise(777) + piece)
        self.assert_pass()

    def test_pieces_are_spread_and_not_padding(self):
        code = noise(5000) + b"\0" * 100000 + bytes(range(23)) * 1000 + noise(5000)
        found = leak.pieces(code)
        self.assertTrue(any(piece in code[:5000] for piece in found))
        self.assertTrue(any(piece in code[-5000:] for piece in found))
        self.assertTrue(all(len(set(piece)) >= 24 for piece in found))
        self.assertEqual(leak.pieces(b"\0" * 100000), set())
        self.assertEqual(len(leak.pieces(noise(1000))), 15)

    def test_exe_header_is_not_code(self):
        write(self.game, "game.exe", noise(leak.EXE_HEADER) + b"\0" * 5000)
        os.remove(os.path.join(self.game, "RACE.BIN"))
        self.assert_fail("has no program to search for")

    # 6. the home folder
    def test_home_folder(self):
        with mock.patch.dict(os.environ, HOME="/some/other home/"):
            self.plant("a", b"\0/some/other home/src/a.c\0")
            self.plant("b", b"\0" + os.fsencode(pwd.getpwuid(os.getuid()).pw_dir) + b"/a.c\0")
            self.assert_fail("a: names the home folder", "b: names the home folder")

    # the run as a whole
    def test_all_problems_are_named(self):
        self.plant("a.viv")
        self.plant("b", OVERLAY)
        self.assert_fail("a.viv: the name", "b: the same bytes", "b: 64 of 64 pieces")

    def test_links_are_not_followed(self):
        os.symlink(os.path.join(self.game, "disc.bin"), os.path.join(self.dmg, "disc.bin"))
        os.symlink(self.game, os.path.join(self.dmg, "folder"))
        self.assert_pass()

    def test_game_folder_that_is_absent(self):
        absent = os.path.join(self.t, "absent")
        lines = self.assert_pass(self.game, absent)
        self.assertTrue(any(line.startswith("note: no game folder " + absent) for line in lines), lines)

    def test_empty_game_folder(self):
        os.mkdir(os.path.join(self.t, "empty"))
        self.assert_fail("has no file to compare", "has no program to search", folders=[self.game, os.path.join(self.t, "empty")])

    def test_empty_dmg(self):
        shutil.rmtree(self.dmg)
        os.mkdir(self.dmg)
        self.assert_fail("there is no file in it")

    def test_default_game_folders(self):
        home = os.path.join(self.t, "home")
        shutil.copytree(self.game, os.path.join(home, "Library/Application Support/Need for Speed (PS1)/game"))
        self.plant("a", OVERLAY)
        run = subprocess.run(["/usr/bin/python3", "-IB", leak.__file__, self.dmg], env=dict(os.environ, HOME=home), stdout=subprocess.PIPE)
        lines = run.stdout.decode().splitlines()
        self.assertEqual((run.returncode, lines[-1]), (1, "dmg_no_game_code: FAILED"), lines)
        self.assertTrue(any("Need for Speed II (PS1)/game" in line for line in lines if line.startswith("note: ")), lines)

    def test_dmg_is_detached_after_an_error(self):
        dmg, commands = os.path.join(self.t, "one.dmg"), []

        def hdiutil(command, **_options):
            commands.append(command)
            return subprocess.CompletedProcess(command, 0)

        with mock.patch.object(leak.subprocess, "run", hdiutil), mock.patch.object(leak.os.path, "ismount", return_value=True):
            with self.assertRaises(ValueError), leak.content(dmg) as folder:
                self.assertTrue(os.path.isdir(folder))
                raise ValueError
        self.assertEqual([command[1] for command in commands], ["attach", "detach"])
        self.assertIn("-readonly", commands[0])
        self.assertIn("-nobrowse", commands[0])
        self.assertFalse(os.path.exists(folder))


if __name__ == "__main__":
    unittest.main()
