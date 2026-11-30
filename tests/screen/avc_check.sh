#!/usr/bin/env bash
# Encodes test desktops with src/avcenc.h, decodes them with ffmpeg and requires the decoded pictures to equal the encoder's reconstruction exactly.
set -euo pipefail
cd "$(dirname "$0")/../.."
t="${TMPDIR:-/tmp}/avc_check"; mkdir -p "$t"
g++ -std=c++17 -O2 -fshort-wchar -Isrc tests/screen/avc_test.cpp -o "$t/avc_test"
g++ -std=c++17 -O1 -g -fshort-wchar -fsanitize=address,undefined -Isrc tests/screen/avc_test.cpp -o "$t/avc_test_san"
fail=0
for c in "64 48 12 1 2000" "1366 768 16 3 8000" "1920 1080 10 8 20000" "1280 720 24 4 1500"; do
  set -- $c
  "$t/avc_test_san" "$t/a.h264" "$t/rec.yuv" "$1" "$2" "$3" "$4" "$5" > "$t/log"
  ffmpeg -v error -i "$t/a.h264" -f rawvideo -pix_fmt yuv420p "$t/dec.yuv" -y
  if cmp -s "$t/rec.yuv" "$t/dec.yuv"; then echo "ok   $1x$2: $(cat "$t/log")"; else echo "FAIL $1x$2: decoded pictures differ ($(stat -c%s "$t/rec.yuv") vs $(stat -c%s "$t/dec.yuv") bytes)"; fail=1; fi
done
"$t/avc_test" --bench
exit $fail
