#!/usr/bin/env bash
# The phone screen view's JPEG encoder: encodes test images and decodes them with PIL, comparing the pixels.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."; out="${TMPDIR:-/tmp}/osovr_jpeg"; mkdir -p "$out"
g++ -std=c++17 -fshort-wchar -fsanitize=address,undefined -g -w -I"$root/src" "$here/jpeg_test.cpp" -o "$out/jpeg_test"
"$out/jpeg_test" "$out" > "$out/list.txt"
python3 -I - "$out" <<'PY'
import sys, math
from PIL import Image
d = sys.argv[1]; fails = 0
for line in open(d + "/list.txt"):
    nm, w, h, q, n = line.split(); w, h, q = int(w), int(h), int(q)
    im = Image.open(f"{d}/{nm}.jpg"); im.load()
    assert im.size == (w, h) and im.mode == "RGB", (nm, im.size, im.mode)
    ref = open(f"{d}/{nm}.raw", "rb").read(); got = im.tobytes()
    mse = sum((a - b) ** 2 for a, b in zip(ref, got)) / len(ref); psnr = 99 if mse == 0 else 10 * math.log10(255 * 255 / mse)
    floor = {"grad": 30, "text": 18, "tiny": 25, "odd": 22, "big": 22}[nm]
    ok = psnr >= floor; fails += not ok
    print(("ok  " if ok else "FAIL"), nm, w, h, "q", q, n, "bytes", "psnr %.1f" % psnr)
print(fails, "failures" if fails else "checks passed"); sys.exit(1 if fails else 0)
PY
