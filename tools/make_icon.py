"""Builds res/app.ico: the OSOVR dial on a transparent background (no tile), from the logo kit's icon
SVGs (res/brand/icon). Pixel art, so every size uses a whole-number scale and stays crisp: the simplified
14 x 7 dial at 16 and 32 px (as the kit recommends), the full 17 x 9 dial at the other sizes.
Standard library only. Usage: python3 tools/make_icon.py [output.ico]"""
import os, re, struct, sys, zlib
here = os.path.dirname(os.path.abspath(__file__))
icon_dir = os.path.join(here, "..", "res", "brand", "icon")

def dial(name):
    svg = open(os.path.join(icon_dir, name), encoding="utf-8").read()
    cells = {}
    for fill, d in re.findall(r'<path fill="#([0-9A-Fa-f]{6})" d="([^"]+)"', svg):
        rgb = tuple(int(fill[i:i + 2], 16) for i in (0, 2, 4))
        for x, y, w in re.findall(r'M(\d+) (\d+)h(\d+)v1h-\d+z', d):
            for k in range(int(w)):
                cells[(int(x) + k, int(y))] = rgb
    w = max(x for x, _ in cells) + 1; h = max(y for _, y in cells) + 1
    return cells, w, h

big = dial("osovr-icon.svg")          # 17 x 9
small = dial("osovr-icon-small.svg")  # 14 x 7
plan = {16: (small, 1), 24: (big, 1), 32: (small, 2), 48: (big, 2), 64: (big, 3), 128: (big, 7), 256: (big, 14)}

def render(size):
    (cells, w, h), sc = plan[size]
    ox, oy = (size - w * sc) // 2, (size - h * sc) // 2
    px = [[(0, 0, 0, 0)] * size for _ in range(size)]
    for (x, y), (r, g, b) in cells.items():
        for yy in range(sc):
            for xx in range(sc):
                px[oy + y * sc + yy][ox + x * sc + xx] = (r, g, b, 255)
    return px

def png(px):
    h, w = len(px), len(px[0])
    raw = b"".join(b"\x00" + b"".join(struct.pack("BBBB", *p) for p in row) for row in px)
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")

sizes = sorted(plan)
frames = [png(render(s)) for s in sizes]
out = struct.pack("<HHH", 0, 1, len(sizes))
offset = 6 + 16 * len(sizes)
for s, f in zip(sizes, frames):
    out += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(f), offset)
    offset += len(f)
out += b"".join(frames)
dest = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "..", "res", "app.ico")
open(dest, "wb").write(out)
print("wrote %s: %d sizes, %d bytes" % (dest, len(sizes), len(out)))
