#!/bin/sh
# Builds the exe and assembles the release zip:
#   opensourceoverclock-<version>-win64/
#     opensourceoverclock.exe, README.md, CHANGELOG.md, LICENSE, THIRD-PARTY-NOTICES.txt
#     pawnio/        (PawnIO installer and signed modules, if you put them in third_party/pawnio)
#     CrashReport/   (crash info collector; the app also writes its own crash reports here)
# Usage: tools/package.sh <version> <output-dir>
set -e
cd "$(dirname "$0")/.."
VER="$1"; OUTDIR="$2"
[ -n "$VER" ] && [ -n "$OUTDIR" ] || { echo "usage: tools/package.sh <version> <output-dir>"; exit 1; }
./build.sh probes
HASH=$(sha256sum build/opensourceoverclock.exe | cut -d' ' -f1 | tr 'a-f' 'A-F')
NAME="opensourceoverclock-$VER-win64"
STAGE="$OUTDIR/$NAME"
rm -rf "$STAGE" "$OUTDIR/$NAME.zip"
mkdir -p "$STAGE/CrashReport/tests"
crlf() { sed 's/\r*$/\r/' "$1"; }   # Windows line endings for files people open in Notepad or run

cp build/opensourceoverclock.exe "$STAGE/"
cp README.md CHANGELOG.md LICENSE "$STAGE/"
crlf THIRD-PARTY-NOTICES.txt > "$STAGE/THIRD-PARTY-NOTICES.txt"
crlf crashreport/README.txt > "$STAGE/CrashReport/README.txt"
crlf crashreport/collect.ps1 | sed "s/__EXE_SHA256__/$HASH/" > "$STAGE/CrashReport/collect.ps1"
crlf "crashreport/Collect crash info.cmd" > "$STAGE/CrashReport/Collect crash info.cmd"
cp build/probes/tests/*.exe "$STAGE/CrashReport/tests/"
if ls third_party/pawnio/*.exe third_party/pawnio/*.bin >/dev/null 2>&1; then
  mkdir -p "$STAGE/pawnio"
  cp third_party/pawnio/*.exe third_party/pawnio/*.bin "$STAGE/pawnio/" 2>/dev/null || true
  [ -f third_party/pawnio/LICENSE-PawnIO.Modules.txt ] && crlf third_party/pawnio/LICENSE-PawnIO.Modules.txt > "$STAGE/pawnio/LICENSE-PawnIO.Modules.txt"
else
  echo "note: no PawnIO files in third_party/pawnio; the zip has driver-free mode only"
fi
(cd "$OUTDIR" && zip -qr -X "$NAME.zip" "$NAME")
echo "packaged $OUTDIR/$NAME.zip (exe SHA-256 $HASH)"
