#!/bin/sh
# Cross-builds opensourceoverclock.exe (x64, no C runtime) with clang + lld-link. No Windows SDK needed:
# import libraries are generated from the declarations in src/win.h.
set -e
cd "$(dirname "$0")"
OUT=build
mkdir -p "$OUT/lib" "$OUT/obj"

# 1) import libraries: one .def per "// dllname" section of win.h
python3 - "$OUT/lib" <<'EOF'
import re, sys, os
out = sys.argv[1]
dll, funcs = None, {}
for line in open("src/win.h", encoding="utf-8"):
    m = re.match(r"\s*//\s*(kernel32|user32|gdi32|msimg32|advapi32|shell32)\s*$", line)
    if m: dll = m.group(1); funcs.setdefault(dll, []); continue
    m = re.search(r"__declspec\(dllimport\)[^(]*?(\w+)\s*\(", line)
    if m and dll: funcs[dll].append(m.group(1))
for d, fs in funcs.items():
    with open(os.path.join(out, d + ".def"), "w") as f:
        f.write("LIBRARY %s.dll\nEXPORTS\n%s\n" % (d, "\n".join(sorted(set(fs)))))
EOF
for d in "$OUT"/lib/*.def; do llvm-lib /nologo /def:"$d" /machine:x64 /out:"${d%.def}.lib" >/dev/null; done

# 2) resources (and the hashes of the dashboard pages' scripts, for the Content-Security-Policy)
python3 tools/make_csp.py
[ -f res/app.ico ] || python3 tools/make_icon.py res/app.ico
(cd res && llvm-rc /nologo /fo ../"$OUT"/obj/app.res app.rc)

# 3) compile
CFLAGS="--target=x86_64-pc-windows-msvc -std=c++17 -O2 -ffreestanding -fno-exceptions -fno-rtti \
 -fstack-protector-strong -Xclang -cfguard -fno-threadsafe-statics -fasynchronous-unwind-tables \
 -Wall -Wextra -Wno-cast-function-type"
for f in rt_win crash_win full_win hwportable hw_win ui gpuvendor_win stress_win bench_win stab_win hist_win frame_win sysopts_win sysperf_win proc_win audio_win fwsensors_win laptop_win guard_win fanguard_win storage_win health_win net_win taskbar_win remote_win screen_win livepipe_win media_win events_win drop_win alerts_win funnel_win fps_win overlay_win gamestream_win playhost_win app; do
  # Link-time optimization (whole program, so small helpers inline across files). The runtime (memset, memcpy, __chkstk,
  # the security cookie) stays ordinary machine code: the optimizer emits calls to those itself, and must find them.
  if [ "$f" = rt_win ] || [ -n "$BUILD_NO_LTO" ]; then clang++ $CFLAGS -c "src/$f.cpp" -o "$OUT/obj/$f.obj"
  else clang++ $CFLAGS -flto=thin -c "src/$f.cpp" -o "$OUT/obj/$f.obj"; fi
done

# 4) link. The header values match what Microsoft's own linker writes for a Windows desktop app:
#    subsystem and OS version 6.0, stack 1 MB reserved / 4 KB committed (grown by __chkstk in rt_win.cpp).
#    /merge:.idata=.idata keeps the import tables in their own page-aligned .idata section (the standard name); LLD 18 otherwise
#    appends them to .rdata right after 2-byte-aligned strings, leaving the import directory misaligned.
# link_exe <out.exe> <subsystem> <stack> [extra lld-link args...]
link_exe() {
  out="$1"; subsys="$2"; stack="$3"; shift 3; rm -f "$out"
  lld-link /nologo /nodefaultlib /entry:Entry /subsystem:"$subsys" /out:"$out" \
    /stack:"$stack" /opt:ref /opt:icf /dynamicbase /nxcompat /cetcompat /guard:cf /highentropyva /largeaddressaware /release \
    /merge:.idata=.idata "$@" 2>&1 | grep -v "already merged into .idata" || true
  [ -f "$out" ]
}
[ -n "$BUILD_NO_APP" ] && return 0 2>/dev/null
link_exe "$OUT/opensourceoverclock.exe" windows,6.0 0x100000,0x1000 \
  "$OUT"/obj/*.obj "$OUT/obj/app.res" "$OUT"/lib/*.lib /map:"$OUT/opensourceoverclock.map"

# 5) check the image (alignment, imports, unwind data, relocations, header values) before calling it built
python3 tools/pecheck.py "$OUT/opensourceoverclock.exe"
echo "built $OUT/opensourceoverclock.exe ($(stat -c %s "$OUT/opensourceoverclock.exe") bytes)"

# 6) start-up test programs for the CrashReport collector: ./build.sh probes
#    Each copy differs from the header 0.1.0/0.1.1 shipped with (subsystem and OS version 10.0, 1 MB stack
#    committed) in exactly one value, so a run on an affected PC shows which value its Windows rejects.
if [ "$1" = probes ]; then
  P="$OUT/probes"; T="$P/tests"; rm -rf "$P"; mkdir -p "$T"
  clang++ $CFLAGS -c src/probe.cpp -o "$P/probe.obj"
  clang++ $CFLAGS -DPROBE_ALL_IMPORTS -c src/probe.cpp -o "$P/probe_all.obj"
  link_exe "$P/base.exe" windows,10.0 0x100000,0x100000 "$P/probe.obj" "$OUT/lib/kernel32.lib"
  link_exe "$P/res.exe" windows,10.0 0x100000,0x100000 "$P/probe.obj" "$OUT/obj/app.res" "$OUT/lib/kernel32.lib"
  link_exe "$P/imports.exe" windows,10.0 0x100000,0x100000 "$P/probe_all.obj" "$OUT"/lib/*.lib
  pp() { python3 tools/pepatch.py "$@"; }
  pp "$P/base.exe" "$T/p01-old-header.exe"
  pp "$P/base.exe" "$T/p02-subsystem-version-6.exe" --subsys-ver 6.0
  pp "$P/base.exe" "$T/p03-os-version-6.exe" --os-ver 6.0
  pp "$P/base.exe" "$T/p04-both-versions-6.exe" --subsys-ver 6.0 --os-ver 6.0
  pp "$P/base.exe" "$T/p05-stack-commit-4k.exe" --stack-commit 0x1000
  pp "$P/base.exe" "$T/p06-new-header.exe" --subsys-ver 6.0 --os-ver 6.0 --stack-commit 0x1000
  pp "$P/base.exe" "$T/p07-console.exe" --subsystem 3
  pp "$P/res.exe" "$T/p08-with-resources.exe"
  pp "$P/imports.exe" "$T/p09-all-imports.exe"
  echo "built $(ls "$T" | wc -l) start-up test programs in $T"
fi
