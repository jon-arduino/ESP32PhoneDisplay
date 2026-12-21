#!/usr/bin/env python3
"""Check that PNG files from capture2png.py hold exactly the expected RGB565 pixels.

    python3 check_png.py <png folder> <raw folder> name...

For each name, <raw folder>/<name>.raw holds the expected pixels (RGB565, little-endian,
row-major) and <png folder>/<name>.png is what capture2png.py wrote.  Reads only the PNGs that
capture2png.py writes (8-bit RGB, filter 0, scale 1).
"""
import os
import struct
import sys
import zlib


def read_png(path):
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    pos, idat, w, h = 8, b"", 0, 0
    while pos < len(data):
        n, tag = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if tag == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert depth == 8 and ctype == 2, "expected 8-bit RGB"
        elif tag == b"IDAT":
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    rows = []
    for y in range(h):
        line = raw[y * (1 + 3 * w):(y + 1) * (1 + 3 * w)]
        assert line[0] == 0, "unexpected PNG filter"
        rows.append(line[1:])
    return w, h, rows


def expand(v):
    r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
    return bytes(((r * 527 + 23) >> 6, (g * 259 + 33) >> 6, (b * 527 + 23) >> 6))


def main():
    pngdir, rawdir, names = sys.argv[1], sys.argv[2], sys.argv[3:]
    bad = 0
    for name in names:
        w, h, rows = read_png(os.path.join(pngdir, name + ".png"))
        raw = open(os.path.join(rawdir, name + ".raw"), "rb").read()
        px = struct.unpack("<%dH" % (len(raw) // 2), raw)
        if len(px) != w * h:
            print("  FAIL %s: PNG is %dx%d, expected %d pixels" % (name, w, h, len(px)))
            bad += 1
            continue
        diff = sum(rows[y][3 * x:3 * x + 3] != expand(px[y * w + x]) for y in range(h) for x in range(w))
        print("  %-12s %dx%d PNG, %s" % (name, w, h, "every pixel matches" if not diff else "%d pixels differ" % diff))
        bad += diff != 0
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
