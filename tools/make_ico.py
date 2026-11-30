"""Rebuilds res/app.ico (sharper small sizes) from res/rocket_src256.png. Needs Pillow. Run before make_chip_header.py.
NOTE: res/app.ico currently ships a hand-tuned icon (each size drawn on its own, not scaled down from one image) with
cleaner small sizes than this script produces. Running this script overwrites that with an auto-scaled version; only
run it if you mean to replace the hand-tuned one."""
import os
from PIL import Image, ImageFilter, ImageEnhance
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, "..")
src = Image.open(os.path.join(root, "res", "rocket_src256.png")).convert("RGBA")
bb = src.getchannel("A").point(lambda a: 255 if a > 8 else 0).getbbox()
side = max(bb[2] - bb[0], bb[3] - bb[1]); cx = (bb[0] + bb[2]) / 2; cy = (bb[1] + bb[3]) / 2
def frame(n):
    pad = 0.02 if n >= 64 else 0.0                      # small sizes: fill the whole square
    half = side * (1 + 2 * pad) / 2
    box = (int(round(cx - half)), int(round(cy - half)), int(round(cx + half)), int(round(cy + half)))
    c = Image.new("RGBA", (box[2] - box[0], box[3] - box[1]), (0, 0, 0, 0)); c.paste(src, (-box[0], -box[1]))
    # premultiplied resize so the transparent edge never bleeds a dark fringe
    a = c.getchannel("A"); r, g, b, _ = c.split()
    pm = Image.merge("RGBA", [Image.composite(ch, Image.new("L", c.size, 0), a) for ch in (r, g, b)] + [a])
    big = pm.resize((n * 4, n * 4), Image.BICUBIC) if n < 64 else pm
    out = big.resize((n, n), Image.LANCZOS)
    if n < 64:
        rgb = ImageEnhance.Contrast(out.convert("RGB")).enhance(1.18)
        rgb = rgb.filter(ImageFilter.UnsharpMask(radius=0.6, percent=140, threshold=1))
        oa = out.getchannel("A").point(lambda v: min(255, int(v * 1.12)))
        out = Image.merge("RGBA", list(rgb.split()) + [oa])
        # un-premultiply
        px = out.load()
        for y in range(n):
            for x in range(n):
                R, G, B, A = px[x, y]
                if 0 < A < 255: px[x, y] = (min(255, R * 255 // A), min(255, G * 255 // A), min(255, B * 255 // A), A)
    else:
        px = out.load()
        for y in range(n):
            for x in range(n):
                R, G, B, A = px[x, y]
                if 0 < A < 255: px[x, y] = (min(255, R * 255 // A), min(255, G * 255 // A), min(255, B * 255 // A), A)
    return out
sizes = [16, 20, 24, 28, 30, 32, 36, 40, 48, 64, 72, 96, 128, 256]
frames = [frame(n) if n != 256 else frame(256) for n in sizes]
import io, struct
blobs = []
for f in frames:
    b = io.BytesIO(); f.save(b, format="PNG", optimize=True); blobs.append(b.getvalue())
hdr = struct.pack("<HHH", 0, 1, len(sizes)); off = 6 + 16 * len(sizes); ent = b""
for n, b in zip(sizes, blobs):
    ent += struct.pack("<BBBBHHII", n % 256, n % 256, 0, 0, 1, 32, len(b), off); off += len(b)
open(os.path.join(root, "res", "app.ico"), "wb").write(hdr + ent + b"".join(blobs))
