#!/usr/bin/env python3
"""Turn screen captures printed by ESP32PhoneDisplay into PNG files.

captureScreen() and captureCanvas() print lines that start with "GFXCAP".  Save the Serial
output to a file (other lines in it are fine) and run:

    python3 capture2png.py log.txt                 # writes <label>.png for every capture
    python3 capture2png.py log.txt -o shots --scale 3
    pio device monitor | tee log.txt               # one way to save the Serial output
    python3 capture2png.py --port /dev/ttyUSB0     # read the board directly (needs pyserial)

Each capture is checked: every row must be there and the CRC on the END line must match.  A
capture with missing rows is still written, with the missing rows in magenta, and the exit code
is 1.  Needs only Python 3 (no Pillow).
"""

import argparse
import base64
import binascii
import os
import struct
import sys
import zlib

MISSING = (255, 0, 255)


def rgb565_to_rgb(v):
    r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
    return (r * 527 + 23) >> 6, (g * 259 + 33) >> 6, (b * 527 + 23) >> 6


def write_png(path, width, height, rows, scale=1):
    """rows: list of height lists of (r, g, b) tuples, width each."""
    raw = bytearray()
    for row in rows:
        line = bytearray()
        for (r, g, b) in row:
            line += bytes((r, g, b)) * scale
        for _ in range(scale):
            raw.append(0)
            raw += line

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width * scale, height * scale, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


PIECE = 30                  # pixels on a GFXCAP P line


class Capture:
    def __init__(self, label, x, y, w, h):
        self.label, self.x, self.y, self.w, self.h = label, x, y, w, h
        self.rows = {}
        self.parts = {}
        self.bad_rows = 0

    def add_piece(self, n, x, b64):
        """A part of row n, starting at pixel x (GFXCAP P)."""
        try:
            data = base64.b64decode(b64, validate=True)
        except (binascii.Error, ValueError):
            data = b""
        # Every piece is full (30 pixels) but the last: anything shorter has lost bytes.
        if not (0 <= n < self.h and 0 <= x < self.w) or len(data) != 2 * min(PIECE, self.w - x):
            self.bad_rows += 1
            return
        row = self.parts.setdefault(n, {})
        row[x] = data
        if len(row) == (self.w + PIECE - 1) // PIECE:
            whole = b"".join(row[k] for k in sorted(row))
            if len(whole) == self.w * 2:
                self.rows[n] = struct.unpack("<%dH" % self.w, whole)

    def add_row(self, n, b64):
        if not 0 <= n < self.h:
            self.bad_rows += 1
            return
        try:
            data = base64.b64decode(b64, validate=True)
        except (binascii.Error, ValueError):
            self.bad_rows += 1
            return
        if len(data) != self.w * 2:
            self.bad_rows += 1
            return
        self.rows[n] = struct.unpack("<%dH" % self.w, data)


def unique_path(outdir, label, used):
    name = label or "screen"
    path = os.path.join(outdir, name + ".png")
    k = 2
    while path in used or os.path.exists(path):
        path = os.path.join(outdir, "%s-%d.png" % (name, k))
        k += 1
    used.add(path)
    return path


def finish(cap, end_crc, end_state, args, used):
    """Write one capture.  Returns True if it is complete and its CRC matches."""
    missing = [r for r in range(cap.h) if r not in cap.rows]
    crc = 0
    for r in range(cap.h):
        if r in cap.rows:
            crc = zlib.crc32(struct.pack("<%dH" % cap.w, *cap.rows[r]), crc)
    crc &= 0xFFFFFFFF
    rows = [[rgb565_to_rgb(v) for v in cap.rows[r]] if r in cap.rows else [MISSING] * cap.w
            for r in range(cap.h)]
    path = unique_path(args.outdir, cap.label, used)
    write_png(path, cap.w, cap.h, rows, args.scale)

    problems = []
    if missing:
        problems.append("%d of %d rows missing" % (len(missing), cap.h))
    if cap.bad_rows:
        problems.append("%d unreadable rows" % cap.bad_rows)
    if end_crc is None:
        problems.append("no END line")
    elif not missing and end_crc != crc:
        problems.append("CRC %08X, the board said %08X" % (crc, end_crc))
    if end_state == "FAILED":
        problems.append("the board could not read every row")
    note = " (the picture changed while it was read)" if end_state == "CHANGED" else ""
    status = "OK" if not problems else "PROBLEM: " + "; ".join(problems)
    print("%s  %dx%d at %d,%d  crc %08X  %s%s" % (path, cap.w, cap.h, cap.x, cap.y, crc, status, note))
    return not problems


def lines_from(args):
    if args.port:
        try:
            import serial  # pyserial
        except ImportError:
            sys.exit("--port needs pyserial:  python3 -m pip install pyserial")
        with serial.Serial(args.port, args.baud, timeout=1) as s:
            print("Reading %s at %d baud; press Ctrl-C to stop" % (args.port, args.baud), file=sys.stderr)
            try:
                while True:
                    raw = s.readline()
                    if raw:
                        yield raw.decode("ascii", "replace")
            except KeyboardInterrupt:
                return
    else:
        for name in args.inputs or ["-"]:
            f = sys.stdin if name == "-" else open(name, "r", encoding="ascii", errors="replace")
            with f:
                for line in f:
                    yield line


def main():
    p = argparse.ArgumentParser(description="Turn GFXCAP screen captures into PNG files.")
    p.add_argument("inputs", nargs="*", help="log files with the Serial output (default: stdin)")
    p.add_argument("-o", "--outdir", default=".", help="folder for the PNG files (default: here)")
    p.add_argument("--scale", type=int, default=1, help="make each pixel N x N (default 1)")
    p.add_argument("--port", help="read straight from this serial port instead (needs pyserial)")
    p.add_argument("--baud", type=int, default=115200)
    args = p.parse_args()
    if args.scale < 1:
        p.error("--scale must be 1 or more")
    os.makedirs(args.outdir, exist_ok=True)

    used, cap, total, good = set(), None, 0, 0
    for line in lines_from(args):
        i = line.find("GFXCAP ")
        if i < 0:
            continue
        t = line[i:].split()
        if len(t) >= 8 and t[1] == "BEGIN":
            if cap:                                  # BEGIN with no END: write what came
                total += 1
                good += finish(cap, None, None, args, used)
            try:
                cap = Capture(t[3], int(t[4]), int(t[5]), int(t[6]), int(t[7]))
            except ValueError:
                cap = None
        elif cap and len(t) >= 4 and t[1] == "R":
            try:
                cap.add_row(int(t[2]), t[3])
            except ValueError:
                cap.bad_rows += 1
        elif cap and len(t) >= 5 and t[1] == "P":
            try:
                cap.add_piece(int(t[2]), int(t[3]), t[4])
            except ValueError:
                cap.bad_rows += 1
        elif cap and len(t) >= 3 and t[1] == "END":
            try:
                end_crc = int(t[2], 16)
            except ValueError:
                end_crc = None
            total += 1
            good += finish(cap, end_crc, t[3] if len(t) > 3 else "OK", args, used)
            cap = None
    if cap:
        total += 1
        good += finish(cap, None, None, args, used)

    if total == 0:
        print("No captures found (looking for lines that start with GFXCAP).", file=sys.stderr)
        return 1
    return 0 if good == total else 1


if __name__ == "__main__":
    sys.exit(main())
