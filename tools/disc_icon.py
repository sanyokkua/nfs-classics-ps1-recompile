#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The app icon picture from the player's own disc (no game art ships in this repo or the DMG).

    disc_icon.py <disc.cue|disc.bin> <games/<id>/disc.json> <out.png>

disc.json "icon": {"file": "<path on the disc>", "image": "<4-char entry name>", "crop": [x, y, size]}; with
"member": "<name>", the file is an EA "BIGF" archive (.VIV: big-endian count at 8, then per entry offset, size and a
NUL-terminated name from byte 16) and the PSH is that member of it.
A ".TIM" file (the PlayStation SDK picture: magic 0x10, flags (bit depth in bits 0-1, bit 3: a palette block), the
palette block, the image block (length, x, y, width in 16-bit units, height, pixels)) needs no "image".
Otherwise the file is an EA PlayStation shape file (PSH, magic "SHPP"): header (magic, size, count, id), a directory of
(4-char name, u32 offset), and per entry a 16-byte header (type byte, 3-byte block size, width, height, ...) with the
pixels after it; type 0x41 is 8-bit indexed with its palette block (16-byte header, 256 x BGR555) right after the
pixel block; type 0x42 is 16-bit BGR555 with no palette. Writes a square RGB PNG of the crop (nearest-neighbour). Standard library only (Apple's /usr/bin/python3).
"""
import json
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from psxdisc import Disc  # noqa: E402


def psh_image(data, name):
    """(width, height, rows of (r, g, b)) of an 8-bit indexed (0x41) or 16-bit direct (0x42) entry of a PSH file."""
    if data[:4] != b"SHPP":
        raise ValueError("not a PSH file")
    count = struct.unpack_from("<I", data, 8)[0]
    for i in range(count):
        if data[16 + 8 * i:20 + 8 * i] != name.encode():
            continue
        off = struct.unpack_from("<I", data, 20 + 8 * i)[0]
        kind = data[off]
        block = int.from_bytes(data[off + 1:off + 4], "little")
        w, h = struct.unpack_from("<HH", data, off + 4)
        def bgr555(c):
            return (c & 31) * 255 // 31, (c >> 5 & 31) * 255 // 31, (c >> 10 & 31) * 255 // 31
        if kind == 0x42:   # 16-bit BGR555 pixels, no palette
            px = struct.unpack_from("<%dH" % (w * h), data, off + 16)
            return w, h, [[bgr555(c) for c in px[y * w:(y + 1) * w]] for y in range(h)]
        if kind != 0x41 or not block:
            raise ValueError("entry %s: type 0x%02x is neither 8-bit indexed nor 16-bit" % (name, kind))
        rgb = [bgr555(c) for c in struct.unpack_from("<256H", data, off + block + 16)]
        px = data[off + 16:off + 16 + w * h]
        return w, h, [[rgb[b] for b in px[y * w:(y + 1) * w]] for y in range(h)]
    raise ValueError("no entry %s" % name)


def tim_image(data):
    """(width, height, rows of (r, g, b)) of a 4-, 8- or 16-bit TIM picture (first palette)."""
    magic, flags = struct.unpack_from("<II", data, 0)
    bpp = flags & 3
    if magic != 0x10 or bpp == 3:
        raise ValueError("not a 4-, 8- or 16-bit TIM picture")
    def bgr555(c):
        return (c & 31) * 255 // 31, (c >> 5 & 31) * 255 // 31, (c >> 10 & 31) * 255 // 31
    off, clut = 8, None
    if flags & 8:
        n = struct.unpack_from("<I", data, off)[0]
        cw = struct.unpack_from("<H", data, off + 8)[0]
        clut = [bgr555(c) for c in struct.unpack_from("<%dH" % cw, data, off + 12)]
        off += n
    hw, h = struct.unpack_from("<HH", data, off + 8)
    px = data[off + 12:off + 12 + hw * 2 * h]
    if bpp == 2:
        w = hw
        vals = struct.unpack_from("<%dH" % (w * h), px)
        return w, h, [[bgr555(c) for c in vals[y * w:(y + 1) * w]] for y in range(h)]
    if clut is None:
        raise ValueError("indexed TIM without a palette")
    if bpp == 1:
        w, idx = hw * 2, px
    else:
        w, idx = hw * 4, bytes(v for b in px for v in (b & 15, b >> 4))
    return w, h, [[clut[i] for i in idx[y * w:(y + 1) * w]] for y in range(h)]


def viv_member(data, name):
    """The bytes of member <name> of an EA BIGF (.VIV) archive."""
    if data[:4] != b"BIGF":
        raise ValueError("not a BIGF archive")
    p = 16
    for _ in range(struct.unpack_from(">I", data, 8)[0]):
        off, size = struct.unpack_from(">II", data, p)
        end = data.index(b"\0", p + 8)
        if data[p + 8:end].decode("latin-1").lower() == name.lower():
            return data[off:off + size]
        p = end + 1
    raise ValueError("no member %s" % name)


def write_png(path, rows):
    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))
    h, w = len(rows), len(rows[0])
    raw = b"".join(b"\0" + bytes(v for p in r for v in p) for r in rows)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def main(argv):
    if len(argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    image, manifest, out = argv[1:]
    with open(manifest) as f:
        icon = json.load(f).get("icon")
    if not icon:
        return 1
    disc = Disc(image)
    data = disc.get(icon["file"])
    if icon.get("member"):
        data = viv_member(data, icon["member"])
    w, h, rows = tim_image(data) if icon["file"].upper().endswith(".TIM") else psh_image(data, icon["image"])
    x, y, size = icon["crop"]
    if x < 0 or y < 0 or x + size > w or y + size > h:
        raise ValueError("crop outside the %dx%d picture" % (w, h))
    write_png(out, [r[x:x + size] for r in rows[y:y + size]])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
