"""Helpers for KaiMods' PC tests (Python's standard library only).

  python3 tools.py png IN.ppm OUT.png [WIDTH]   a frame as PNG (scaled down to WIDTH)
  python3 tools.py album DIR                    sample screenshots for the gallery
  python3 tools.py embed IN OUTDIR NAME         a file as a C array (like bin2o)
"""
import math
import struct
import sys
import zlib
from pathlib import Path


def write_png(path, width, height, rgb_rows):
    raw = b"".join(b"\x00" + row for row in rgb_rows)

    def chunk(kind, data):
        c = struct.pack(">I", len(data)) + kind + data
        return c + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 6))
    png += chunk(b"IEND", b"")
    Path(path).write_bytes(png)


def read_ppm(path):
    # The header is four tokens, then exactly one whitespace byte: the pixels
    # may start with bytes that look like whitespace (dark colors).
    data = Path(path).read_bytes()
    tokens, pos = [], 0
    while len(tokens) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        start = pos
        while not data[pos:pos + 1].isspace():
            pos += 1
        tokens.append(data[start:pos])
    assert tokens[0] == b"P6"
    w, h = int(tokens[1]), int(tokens[2])
    pixels = data[pos + 1: pos + 1 + w * h * 3]
    assert len(pixels) == w * h * 3
    return w, h, pixels


def ppm_to_png(src, dst, width=None):
    w, h, px = read_ppm(src)
    if width and width < w:
        # Box filter to width (keeps the aspect).
        f = w / width
        nh = int(h / f)
        rows = []
        for y in range(nh):
            y0, y1 = int(y * f), max(int((y + 1) * f), int(y * f) + 1)
            row = bytearray(width * 3)
            for x in range(width):
                x0, x1 = int(x * f), max(int((x + 1) * f), int(x * f) + 1)
                acc = [0, 0, 0]
                n = 0
                for yy in range(y0, y1):
                    base = yy * w * 3
                    for xx in range(x0, x1):
                        i = base + xx * 3
                        acc[0] += px[i]
                        acc[1] += px[i + 1]
                        acc[2] += px[i + 2]
                        n += 1
                row[x * 3: x * 3 + 3] = bytes(v // n for v in acc)
            rows.append(bytes(row))
        write_png(dst, width, nh, rows)
    else:
        write_png(dst, w, h, [px[y * w * 3:(y + 1) * w * 3] for y in range(h)])


def album(directory):
    """A few made-up screenshots, named like the Album's files."""
    out = Path(directory)
    shots = [
        ("2026/11/30", "2026113021140800", (70, 130, 200), (20, 40, 80)),
        ("2026/11/30", "2026113020011200", (230, 150, 70), (90, 30, 40)),
        ("2026/11/29", "2026112918300500", (60, 170, 110), (15, 50, 40)),
        ("2026/11/29", "2026112912000900", (150, 90, 220), (30, 20, 70)),
        ("2026/11/28", "2026112822551100", (200, 200, 220), (60, 70, 100)),
        ("2026/11/27", "2026112709120300", (240, 200, 90), (120, 60, 20)),
    ]
    w, h = 320, 180
    for folder, stamp, top, bottom in shots:
        d = out / folder
        d.mkdir(parents=True, exist_ok=True)
        rows = []
        seed = int(stamp[-6:])
        for y in range(h):
            t = y / (h - 1)
            row = bytearray()
            for x in range(w):
                hill = y > h * 0.62 + 14 * math.sin(x / 23 + seed % 7)
                sun = (x - 230) ** 2 + (y - 50) ** 2 < 22 ** 2
                if sun:
                    c = (255, 240, 200)
                elif hill:
                    c = (top[0] // 4, top[1] // 3 + 20, top[2] // 4)
                else:
                    c = tuple(int(top[i] * (1 - t) + bottom[i] * t) for i in range(3))
                row += bytes(c)
            rows.append(bytes(row))
        write_png(d / f"{stamp}-{seed:08X}0000000000000000000000.png", w, h, rows)
    # One video, shown as a tile.
    d = out / "2026/11/30"
    (d / "2026113021300000-00000000000000000000000000000000.mp4").write_bytes(b"\x00\x00\x00\x18ftypmp42")


def embed(source, outdir, name):
    data = Path(source).read_bytes()
    out = Path(outdir)
    out.mkdir(parents=True, exist_ok=True)
    (out / f"{name}.h").write_text(
        f"#pragma once\nextern const unsigned char {name}[];\nextern const unsigned int {name}_size;\n")
    rows = ",\n".join(", ".join(str(b) for b in data[i:i + 32]) for i in range(0, len(data), 32))
    (out / f"{name}.c").write_text(
        f"const unsigned char {name}[] = {{\n{rows}\n}};\nconst unsigned int {name}_size = {len(data)};\n")


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "png":
        ppm_to_png(sys.argv[2], sys.argv[3], int(sys.argv[4]) if len(sys.argv) > 4 else None)
    elif cmd == "album":
        album(sys.argv[2])
    elif cmd == "embed":
        embed(sys.argv[2], sys.argv[3], sys.argv[4])
    else:
        sys.exit(__doc__)
