"""Rasterizes the draw commands recorded by preview.cpp into PNGs (approximate GDI semantics)."""
import json, sys, os, struct
import numpy as np
from PIL import Image, ImageDraw, ImageFont

FONTS = {
    (False, False): "/usr/share/fonts/opentype/inter/Inter-Regular.otf",
    (True, False): "/usr/share/fonts/opentype/inter/Inter-SemiBold.otf",
    (False, True): "/usr/share/fonts/opentype/inter/Inter-Italic.otf",
    (True, True): "/usr/share/fonts/opentype/inter/Inter-SemiBoldItalic.otf",
}
STACK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "res", "fonts", "StackSansHeadline-Bold-subset.ttf")
JERSEY = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "res", "fonts", "Jersey25-Regular-subset.ttf")
_cache = {}
def font(px, bold, italic, face=""):
    if face == "serif":
        key = ("serif", px)
        if key not in _cache: _cache[key] = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSerifCondensed.ttf", px)
        return _cache[key]
    if face == "stack":   # the app name and the large numbers
        key = ("stack", px)
        if key not in _cache: _cache[key] = ImageFont.truetype(STACK, px)
        return _cache[key]
    if face == "jersey":   # the taskbar stats font
        key = ("jersey", px)
        if key not in _cache: _cache[key] = ImageFont.truetype(JERSEY, px)
        return _cache[key]
    key = (px, bold, italic)
    if key not in _cache:
        path = FONTS.get((bold, italic)) or FONTS[(bold, False)]
        if not os.path.exists(path): path = FONTS[(bold, False)]
        _cache[key] = ImageFont.truetype(path, px * 0.93)   # Inter runs wider than Segoe UI; this keeps wrapping close to what Windows measures
    return _cache[key]

DT_CENTER, DT_RIGHT, DT_VCENTER, DT_WORDBREAK, DT_SINGLELINE, DT_END_ELLIPSIS = 1, 2, 4, 0x10, 0x20, 0x8000

def wrap(text, f, width):
    words, lines, cur = text.split(" "), [], ""
    for w in words:
        t = (cur + " " + w) if cur else w
        if cur and f.getlength(t) > width: lines.append(cur); cur = w
        else: cur = t
    lines.append(cur)
    return lines

def render(path, out):
    cmds = [json.loads(l) for l in open(path, encoding="utf-8")]
    W, H = cmds[0]["w"], cmds[0]["h"]
    img = Image.new("RGB", (W, H), "#000000")
    d = ImageDraw.Draw(img, "RGBA")
    bgp = path[:-6] + ".bgraw"
    bg = None
    if os.path.exists(bgp):
        raw = open(bgp, "rb").read(); bw, bh = struct.unpack("<ii", raw[:8])
        bg = Image.frombuffer("RGBA", (bw, bh), raw[8:], "raw", "BGRA", 0, 1).convert("RGB")
    clip = []     # a stack of (rect, radius, snapshot): ops after a clip are kept only inside its rounded rectangle (clips nest)
    fsnap = None
    for c in cmds[1:]:
        op = c["op"]
        if op == "clip":
            clip.append((c["r"], c["rad"], img.copy()))
        elif op == "unclip":
            if clip:
                (l, t, r, b), rad, base = clip.pop()
                mask = Image.new("L", img.size, 0)
                ImageDraw.Draw(mask).rounded_rectangle([l, t, r - 1, b - 1], radius=rad, fill=255)
                img.paste(Image.composite(img, base, mask))
        elif op == "fadesnap":
            fsnap = img.crop(tuple(c["r"])).copy(); fsnap_xy = tuple(c["r"][:2])
        elif op == "fade":
            l, t, r, b = c["r"]
            if fsnap is not None and r > l and b > t:
                cur = img.crop((l, t, r, b)); img.paste(Image.blend(cur, fsnap.crop((0, 0, r - l, b - t)), c["a"] / 255), (l, t))
        elif op == "glow":
            l, t, r, b = c["r"]; n = r - l
            yy, xx = np.mgrid[0:n, 0:n]; dx = (xx + .5) / (n / 2) - 1; dy = (yy + .5) / (n / 2) - 1
            tt = np.clip(1 - (dx * dx + dy * dy), 0, 1); al = 0.20 * tt * tt * (3 - 2 * tt) * (c["a"] / 255)
            reg = np.asarray(img.crop((l, t, r, b)), dtype=float)
            col = np.array([170, 175, 200], dtype=float)
            res = reg + (col - reg) * al[..., None]
            img.paste(Image.fromarray(res.round().astype("uint8")), (l, t))
        elif op == "bg":
            dx, dy, dw, dh = c["d"]; sx, sy, sw, sh = c["s"]
            if bg and dw > 0 and dh > 0:
                tile = bg.crop((sx, sy, sx + sw, sy + sh)).resize((dw, dh), Image.NEAREST)
                img.paste(tile, (dx, dy))
        elif op == "rect":
            l, t, r, b = c["r"]
            if r > l and b > t: d.rectangle([l, t, r - 1, b - 1], fill=c["fill"])
        elif op == "alpha":
            l, t, r, b = c["r"]; col = c["c"]
            rgba = tuple(int(col[i:i + 2], 16) for i in (1, 3, 5)) + (c["a"],)
            if r > l and b > t: d.rectangle([l, t, r - 1, b - 1], fill=rgba)
        elif op == "grad":
            l, t, r, b = c["r"]
            g = Image.new("RGB", (2, 2)); px = g.load()
            cols = [tuple(int(h[i:i + 2], 16) for i in (1, 3, 5)) for h in c["c"]]
            px[0, 0], px[1, 0], px[0, 1], px[1, 1] = cols[0], cols[1], cols[2], cols[3]
            img.paste(g.resize((max(1, r - l), max(1, b - t)), Image.BILINEAR), (l, t))
        elif op == "image":   # premultiplied RGBA
            w, h = c["w"], c["h"]
            if w > 0 and h > 0:
                im = Image.frombytes("RGBa", (w, h), bytes.fromhex(c["px"])).convert("RGBA")
                if c.get("dw") and (c["dw"], c["dh"]) != (w, h): im = im.resize((max(1, c["dw"]), max(1, c["dh"])), Image.LANCZOS)
                img.paste(im, (c["x"], c["y"]), im)
        elif op == "rrect":
            l, t, r, b = c["r"]
            if r - 1 <= l or b - 1 <= t: continue
            d.rounded_rectangle([l, t, r - 1, b - 1], radius=max(0, c["rad"]), fill=c.get("fill"), outline=c.get("pen"), width=c.get("pw", 1))
        elif op == "ellipse":
            l, t, r, b = c["r"]
            d.ellipse([l, t, r - 1, b - 1], fill=c.get("fill"), outline=c.get("pen"), width=c.get("pw", 1))
        elif op == "poly":
            p = c["pts"]; pts = [(p[i], p[i + 1]) for i in range(0, len(p), 2)]
            if c["closed"]:
                d.polygon(pts, fill=c.get("fill"), outline=c.get("pen"))
            elif "pen" in c:
                if c.get("dash"):
                    (x1, y1), (x2, y2) = pts[0], pts[-1]
                    n = int(max(abs(x2 - x1), abs(y2 - y1)) / 6) or 1
                    for k in range(0, n, 2):
                        a, b2 = k / n, min(1, (k + 1) / n)
                        d.line([(x1 + (x2 - x1) * a, y1 + (y2 - y1) * a), (x1 + (x2 - x1) * b2, y1 + (y2 - y1) * b2)], fill=c["pen"], width=1)
                else:
                    d.line(pts, fill=c["pen"], width=c.get("pw", 1), joint="curve")
        elif op == "cursor":   # an arrow for animation captures; a ring spreads out from it while "down" counts the click frames
            x, y, dn = c["x"], c["y"], c["down"]
            if dn:
                rr = 6 + 7 * dn; d.ellipse([x - rr, y - rr, x + rr, y + rr], outline=(255, 210, 63, max(40, 230 - 55 * dn)), width=2)
            pts = [(0, 0), (0, 17), (4, 13), (7, 20), (10, 19), (7, 12), (12, 12)]
            d.polygon([(x + a, y + b) for a, b in pts], fill=(255, 255, 255, 255), outline=(0, 0, 0, 255))
        elif op == "text":
            l, t, r, b = c["r"]; fl = c["fl"]
            face = c.get("face", "")
            f = font(c["px"], c["w"] >= 600, bool(c["it"]), face)
            s = c["s"]; asc, desc = f.getmetrics(); lh = int(c["px"] * 1.33)
            if face in ("jersey", "stack"):   # GDI puts the baseline the font's Windows ascent (990 of 1230, 960 of 1000) below the top
                w = f.getlength(s); asc_w = 990 / 1230 if face == "jersey" else 0.96
                x = l if not fl & (DT_CENTER | DT_RIGHT) else (r - w if fl & DT_RIGHT else l + (r - l - w) / 2)
                ty = t + ((b - t) - round(c["px"] * (asc_w + (0.273 if face == "stack" else 240 / 1230)))) / 2 if fl & DT_VCENTER else t
                d.text((x, ty + round(c["px"] * asc_w)), s, font=f, fill=c["c"], anchor="ls")
                continue
            if fl & DT_WORDBREAK and not fl & DT_SINGLELINE:
                y = t
                for line in wrap(s, f, r - l):
                    d.text((l, y + (lh - asc - desc) // 2), line, font=f, fill=c["c"]); y += lh
                continue
            if fl & DT_END_ELLIPSIS and f.getlength(s) > r - l:
                while s and f.getlength(s + "…") > r - l: s = s[:-1]
                s += "…"
            w = f.getlength(s)
            x = l if not fl & (DT_CENTER | DT_RIGHT) else (r - w if fl & DT_RIGHT else l + (r - l - w) / 2)
            y = t + ((b - t) - (asc + desc)) / 2 if fl & DT_VCENTER else t
            d.text((x, y), s, font=f, fill=c["c"])
    img.save(out)

if __name__ == "__main__":
    src = sys.argv[1]
    for name in sorted(os.listdir(src)):
        if name.endswith(".jsonl"):
            render(os.path.join(src, name), os.path.join(src, name[:-6] + ".png"))
    print("rendered")
