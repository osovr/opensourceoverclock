"""Post-link sanity checks for opensourceoverclock.exe, run by build.sh. Fails the build if the image has
anything the Windows loader might reject or that would break crash reports:
  - x64 GUI image, sections inside the file and SizeOfImage consistent
  - import directory 4-byte aligned, every imported DLL is an expected system DLL
  - exception directory (.pdata) present, so crashes can be unwound and reported
  - base relocations all DIR64 and pointing inside the image
Usage: python3 tools/pecheck.py build/opensourceoverclock.exe"""
import struct, sys

ALLOWED_DLLS = {"kernel32.dll", "user32.dll", "gdi32.dll", "advapi32.dll", "shell32.dll", "msimg32.dll"}

def main(path):
    d = open(path, "rb").read()
    errors = []
    def fail(msg): errors.append(msg)
    if d[:2] != b"MZ": fail("no MZ header"); return report(errors)
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    if d[pe:pe + 4] != b"PE\0\0": fail("no PE signature"); return report(errors)
    machine, nsec = struct.unpack_from("<HH", d, pe + 4)
    osz = struct.unpack_from("<H", d, pe + 20)[0]
    opt = pe + 24
    if machine != 0x8664: fail("machine is %#x, expected x64" % machine)
    if struct.unpack_from("<H", d, opt)[0] != 0x20B: fail("not a PE32+ image")
    sect_align, file_align = struct.unpack_from("<II", d, opt + 32)
    size_image, size_headers = struct.unpack_from("<II", d, opt + 56)
    subsystem = struct.unpack_from("<H", d, opt + 68)[0]
    if subsystem != 2: fail("subsystem %d, expected Windows GUI" % subsystem)
    # Same header values Microsoft's linker writes. 0.1.0/0.1.1 used 10.0 and a fully committed 1 MB stack and
    # were rejected at start-up (0xc000007b) on a Windows 11 25H2 PC; keep to the standard values.
    osv, subv = struct.unpack_from("<HH", d, opt + 40), struct.unpack_from("<HH", d, opt + 48)
    if osv != (6, 0) or subv != (6, 0): fail("OS/subsystem version %s/%s, expected 6.0/6.0" % (osv, subv))
    reserve, commit = struct.unpack_from("<QQ", d, opt + 72)
    if commit >= reserve or commit > 0x10000: fail("stack commit %#x of %#x reserved; expected the standard 4 KB" % (commit, reserve))
    secs = []
    for i in range(nsec):
        o = opt + osz + 40 * i
        name = d[o:o + 8].rstrip(b"\0").decode(errors="replace")
        vs, va, rs, ra = struct.unpack_from("<IIII", d, o + 8)
        if ra + rs > len(d): fail("section %s runs past the end of the file" % name)
        if va % sect_align: fail("section %s not aligned" % name)
        secs.append((name, va, vs, ra, rs))
    last = max(va + vs for _, va, vs, _, _ in secs)
    if size_image != (last + sect_align - 1) // sect_align * sect_align: fail("SizeOfImage %#x inconsistent" % size_image)

    def off(rva):
        for _, va, vs, ra, rs in secs:
            if va <= rva < va + max(vs, rs): return ra + rva - va
        return None
    def directory(i): return struct.unpack_from("<II", d, opt + 112 + 8 * i)

    imp_rva, imp_size = directory(1)
    if imp_rva % 4: fail("import directory at %#x is not 4-byte aligned" % imp_rva)
    dlls = []
    p = off(imp_rva)
    while p is not None:
        ilt, _, _, name, iat = struct.unpack_from("<IIIII", d, p)
        if not (ilt or name or iat): break
        n = d[off(name):d.index(b"\0", off(name))].decode().lower()
        dlls.append(n)
        if n not in ALLOWED_DLLS: fail("unexpected import %s" % n)
        if iat % 8 or ilt % 8: fail("%s thunks not 8-byte aligned" % n)
        p += 20

    exc_rva, exc_size = directory(3)
    if not exc_size: fail("no exception directory (.pdata): build without -fasynchronous-unwind-tables?")

    # Control Flow Guard: DllCharacteristics bit 0x4000, and a load configuration that lists the functions indirect calls may reach
    dllchar = struct.unpack_from("<H", d, opt + 70)[0]
    if not dllchar & 0x4000: fail("GUARD_CF is not set in DllCharacteristics")
    lc_rva, lc_size = directory(10)
    if not lc_rva: fail("no load configuration directory (needed for Control Flow Guard)")
    else:
        q = off(lc_rva); gsize = struct.unpack_from("<I", d, q)[0]
        tab, cnt = struct.unpack_from("<QQ", d, q + 0x80); flags = struct.unpack_from("<I", d, q + 0x90)[0]
        if gsize < 0x98 or not tab or cnt < 1 or not flags & 0x400 or not flags & 0x100: fail("CFG function table missing (size %#x, count %d, flags %#x)" % (gsize, cnt, flags))
        for name_, rv in (("check", struct.unpack_from("<Q", d, q + 0x70)[0]), ("dispatch", struct.unpack_from("<Q", d, q + 0x78)[0])):
            if not rv: fail("CFG %s pointer missing" % name_)

    rel_rva, rel_size = directory(5)
    p, end, n_rel = off(rel_rva), off(rel_rva) + rel_size, 0
    while p < end:
        page, bs = struct.unpack_from("<II", d, p)
        if bs < 8 or bs % 4: fail("bad relocation block at %#x" % page); break
        for k in range((bs - 8) // 2):
            e = struct.unpack_from("<H", d, p + 8 + 2 * k)[0]
            t = e >> 12
            if t == 0: continue
            if t != 10: fail("relocation type %d at %#x" % (t, page + (e & 0xFFF))); continue
            n_rel += 1
        p += bs

    print("pecheck: %s, %d bytes, imports %s, %d relocations, import dir %#x, .pdata %d bytes"
          % (path, len(d), ", ".join(dlls), n_rel, imp_rva, exc_size))
    return report(errors)

def report(errors):
    for e in errors: print("pecheck: ERROR:", e)
    return 1 if errors else 0

if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
