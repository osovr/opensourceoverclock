#!/usr/bin/env bash
# Encodes many strings with src/qr.h and decodes each picture with OpenCV (needs python3 + opencv-python).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${TMPDIR:-/tmp}/osovr_qr"; mkdir -p "$out"
g++ -std=c++17 -fshort-wchar -O1 -I"$here/../../src" "$here/qr_render.cpp" -o "$out/qr_render"
python3 - "$out" <<'PY'
import subprocess, sys, random, string, cv2, os
out = sys.argv[1]; exe = os.path.join(out, "qr_render"); pgm = os.path.join(out, "q.pgm")
dets = [cv2.QRCodeDetectorAruco(), cv2.QRCodeDetector()]
tests = ["http://192.168.1.23:8770/#k3n4x7q2abcdefghijklmnopqrstuv", "A", "hello world", "https://ntfy.sh/osovr-ab12cd34ef56gh78ij90",
         "x" * 100, "y" * 150, "z" * 200, "0123456789" * 21]
random.seed(1)
for i in range(60):
    tests.append("".join(random.choice(string.ascii_letters + string.digits + ":/.#?=&-_ ") for _ in range(random.randint(1, 213))))
bad = 0
for t in tests:
    subprocess.run([exe, t, pgm], check=True, capture_output=True)
    img = cv2.imread(pgm, cv2.IMREAD_GRAYSCALE)
    ok = any(d.detectAndDecode(cv2.resize(img, None, fx=s, fy=s, interpolation=cv2.INTER_AREA))[0] == t for d in dets for s in (1.0, 0.5))
    if not ok: bad += 1; print("FAIL", len(t), repr(t[:40]))
print(len(tests), "QR codes decoded,", bad, "failures")
sys.exit(1 if bad else 0)
PY
