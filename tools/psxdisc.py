#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read files from a PlayStation disc image (raw 2352-byte sectors, .bin of a .cue, or a 2048-byte .iso).

Usage:
  psxdisc.py ls <image>                 list files: lba size path
  psxdisc.py get <image> <path> <out>   extract one file (Form-1 user data)
  psxdisc.py boot <image>               print the BOOT executable named in SYSTEM.CNF
"""
import os
import re
import sys

RAW = 2352


class Disc:
    def __init__(self, path):
        if path.lower().endswith(".cue"):
            path = self._bin_from_cue(path)
        self.path = path
        self.f = open(path, "rb")
        size = os.path.getsize(path)
        self.sector = RAW if size % RAW == 0 else 2048
        self.nsectors = size // self.sector

    @staticmethod
    def _bin_from_cue(cue):
        with open(cue, "r", errors="replace") as f:
            m = re.search(r'FILE\s+"([^"]+)"', f.read())
        if not m:
            raise ValueError("no FILE line in cue")
        return os.path.join(os.path.dirname(cue), m.group(1))

    def raw(self, lba):
        """The whole raw sector (2352 bytes for a .bin)."""
        self.f.seek(lba * self.sector)
        return self.f.read(self.sector)

    def user(self, lba):
        """The 2048 bytes of Form-1 user data."""
        s = self.raw(lba)
        return s[24:24 + 2048] if self.sector == RAW else s

    def read(self, lba, size):
        out = bytearray()
        if lba + (size + 2047) // 2048 > self.nsectors:
            raise ValueError("the image ends before the file does")
        while len(out) < size:
            out += self.user(lba)
            lba += 1
        return bytes(out[:size])

    def files(self):
        """Yield (path, lba, size) for every file, depth first."""
        pvd = self.user(16)
        if pvd[1:6] != b"CD001":
            raise ValueError("not an ISO9660 disc")
        root = pvd[156:156 + 34]
        yield from self._walk(int.from_bytes(root[2:6], "little"), int.from_bytes(root[10:14], "little"), "")

    def _walk(self, lba, size, prefix):
        data = self.read(lba, size)
        i = 0
        while i < len(data):
            n = data[i]
            if n == 0:  # records do not cross sectors
                i = (i // 2048 + 1) * 2048
                continue
            rec = data[i:i + n]
            i += n
            nl = rec[32]
            name = rec[33:33 + nl]
            if name in (b"\x00", b"\x01"):
                continue
            name = name.decode("ascii", "replace").split(";")[0]
            elba = int.from_bytes(rec[2:6], "little")
            esize = int.from_bytes(rec[10:14], "little")
            if rec[25] & 2:
                yield from self._walk(elba, esize, prefix + name + "/")
            else:
                yield prefix + name, elba, esize

    def find(self, path):
        want = path.strip("\\/").replace("\\", "/").upper().split(";")[0]
        for p, lba, size in self.files():
            if p.upper() == want:
                return lba, size
        raise FileNotFoundError(path)

    def get(self, path):
        lba, size = self.find(path)
        return self.read(lba, size)

    def boot(self):
        cnf = self.get("SYSTEM.CNF").decode("ascii", "replace")
        m = re.search(r"BOOT\s*=\s*cdrom:\\?([^;\s]+)", cnf, re.I)
        if not m:
            raise ValueError("no BOOT line in SYSTEM.CNF")
        return m.group(1)


def main(argv):
    if len(argv) < 3:
        print(__doc__, file=sys.stderr)
        return 1
    cmd, image = argv[1], argv[2]
    d = Disc(image)
    if cmd == "ls":
        for p, lba, size in d.files():
            print(f"{lba:7d} {size:10d} {p}")
    elif cmd == "get" and len(argv) == 5:
        with open(argv[4], "wb") as f:
            f.write(d.get(argv[3]))
    elif cmd == "boot":
        print(d.boot())
    else:
        print(__doc__, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
