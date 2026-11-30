"""Rebuilds src/chipicon.h (unused, kept in sync for history) and the dashboard icons (res/icon128.png, icon256.png, icon512.png) from res/app.ico.
Needs Pillow. Usage: python3 tools/make_chip_header.py"""
import io, os, struct
from PIL import Image
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, "..")
d = open(os.path.join(root, "res", "app.ico"), "rb").read()
fr = {}
for i in range(struct.unpack("<H", d[4:6])[0]):
    w, h, c, r, pl, bpp, sz, off = struct.unpack("<BBBBHHII", d[6 + 16 * i:22 + 16 * i]); fr[w or 256] = d[off:off + sz]
im = Image.open(io.BytesIO(fr[128])).convert("RGBA"); px = im.load(); vals = []
for y in range(128):
    for x in range(128):
        r, g, b, a = px[x, y]; vals.append((a << 24) | ((r * a // 255) << 16) | ((g * a // 255) << 8) | (b * a // 255))
lines = ["// Unused (the header now draws src/rocket.h directly): the app icon at 128 x 128, premultiplied ARGB. Made from res/app.ico by tools/make_chip_header.py.", "#pragma once", "static const unsigned kChip[128 * 128] = {"]
for i in range(0, len(vals), 16): lines.append(",".join("0x%08x" % v for v in vals[i:i + 16]) + ",")
lines.append("};")
open(os.path.join(root, "src", "chipicon.h"), "w").write("\n".join(lines) + "\n")
open(os.path.join(root, "res", "icon128.png"), "wb").write(fr[128]); open(os.path.join(root, "res", "icon256.png"), "wb").write(fr[256])
Image.open(io.BytesIO(fr[256])).convert("RGBA").resize((512, 512), Image.NEAREST).save(os.path.join(root, "res", "icon512.png"), optimize=True)
