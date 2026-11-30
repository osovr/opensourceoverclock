"""Copies a PE image while changing selected header fields, then recomputes the checksum. Used to build the
start-up test programs, each differing from the original in exactly one header value.
Usage: python3 tools/pepatch.py in.exe out.exe [--subsys-ver 6.0] [--os-ver 6.0] [--stack-commit 0x1000]
                                               [--stack-reserve 0x100000] [--subsystem 3]"""
import struct, sys

def checksum(d, cks_off):
    total = 0
    data = d + (b"\0" if len(d) % 2 else b"")
    for i in range(0, len(data), 2):
        if i == cks_off or i == cks_off + 2: continue
        total += struct.unpack_from("<H", data, i)[0]
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + len(d)) & 0xFFFFFFFF

def main(argv):
    src, dst, opts = argv[0], argv[1], argv[2:]
    d = bytearray(open(src, "rb").read())
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    opt = pe + 24
    if struct.unpack_from("<H", d, opt)[0] != 0x20B: sys.exit("not a PE32+ image")
    def ver(s): a, b = s.split("."); return int(a), int(b)
    i = 0
    while i < len(opts):
        k, v = opts[i], opts[i + 1]; i += 2
        if k == "--subsys-ver": struct.pack_into("<HH", d, opt + 48, *ver(v))
        elif k == "--os-ver": struct.pack_into("<HH", d, opt + 40, *ver(v))
        elif k == "--stack-reserve": struct.pack_into("<Q", d, opt + 72, int(v, 0))
        elif k == "--stack-commit": struct.pack_into("<Q", d, opt + 80, int(v, 0))
        elif k == "--subsystem": struct.pack_into("<H", d, opt + 68, int(v, 0))
        else: sys.exit("unknown option " + k)
    struct.pack_into("<I", d, opt + 64, 0)
    struct.pack_into("<I", d, opt + 64, checksum(bytes(d), opt + 64))
    open(dst, "wb").write(d)

if __name__ == "__main__":
    main(sys.argv[1:])
