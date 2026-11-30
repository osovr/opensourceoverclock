#!/usr/bin/env bash
# Encodes test desktops with src/av1enc.h, decodes them with ffmpeg (dav1d and libaom) and requires the decoded pictures to equal the encoder's
# reconstruction exactly, for several picture sizes, tile counts and test pictures.
set -euo pipefail
cd "$(dirname "$0")/../.."
t="${TMPDIR:-/tmp}/av1_check"; mkdir -p "$t"
g++ -std=c++17 -O2 -fshort-wchar -Isrc tests/screen/av1_test.cpp -o "$t/av1_test"
g++ -std=c++17 -O1 -g -fshort-wchar -fsanitize=address,undefined -Isrc tests/screen/av1_test.cpp -o "$t/av1_test_san"
fail=0
for pat in 0 1 2 3; do
for c in "64 48 12 1 2000" "66 50 10 3 3000" "1366 768 16 3 8000" "1920 1080 10 8 20000" "3840 2160 8 16 40000" "1280 720 24 4 1500"; do
  set -- $c
  PAT=$pat "$t/av1_test_san" "$t/a.obu" "$t/rec.yuv" "$1" "$2" "$3" "$4" "$5" > "$t/log"
  for dec in libdav1d libaom-av1; do
    ffmpeg -v error -c:v $dec -f obu -i "$t/a.obu" -f rawvideo -pix_fmt yuv420p "$t/dec.yuv" -y
    if cmp -s "$t/rec.yuv" "$t/dec.yuv"; then echo "ok   pat$pat $1x$2 $dec: $(cat "$t/log")"; else echo "FAIL pat$pat $1x$2 $dec: decoded pictures differ ($(stat -c%s "$t/rec.yuv") vs $(stat -c%s "$t/dec.yuv") bytes)"; fail=1; fi
  done
done
done
# without probability adaptation
NOADAPT=1 "$t/av1_test" "$t/a.obu" "$t/rec.yuv" 1366 768 8 3 8000 > "$t/log"
ffmpeg -v error -c:v libdav1d -f obu -i "$t/a.obu" -f rawvideo -pix_fmt yuv420p "$t/dec.yuv" -y
if cmp -s "$t/rec.yuv" "$t/dec.yuv"; then echo "ok   no adaptation: $(cat "$t/log")"; else echo "FAIL no adaptation"; fail=1; fi
"$t/av1_test" --bench
exit $fail
