// Windows Energy Meter Interface metadata (emi.h), decoded without Windows calls so it can be tested.
// Layouts have no packing pragma: EMI_METADATA_V1 = unit (4), OEM[16] and model[16] WCHARs, revision (2),
// name size in bytes (2), name. EMI_METADATA_V2 = OEM[16], model[16], revision (2), channel count (2), then
// channels of unit (4), name size in bytes (2), name, each following the previous name directly.
#pragma once
#include "util.h"

inline u16 emi_rd16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }
inline u32 emi_rd32(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
inline u64 emi_rd64(const u8* p) { return (u64)emi_rd32(p) | ((u64)emi_rd32(p + 4) << 32); }
// Names can sit at odd addresses, so they are copied byte by byte.
inline bool emi_name_is_pkg(const u8* p, u32 bytes) {
    wchar_t nm[64]; u32 n = bytes / 2; if (n > 63) n = 63;
    for (u32 i = 0; i < n; i++) nm[i] = (wchar_t)emi_rd16(p + 2 * i);
    nm[n] = 0;
    return wfind_ci(nm, L"_PKG") != 0;
}
// Finds the CPU package channel (a name containing "_PKG", measured in picowatt-hours).
// Returns its index, or -1. *count gets the number of channels a measurement returns.
inline int emi_pkg_channel(const u8* md, u32 got, int ver, int* count) {
    *count = 0;
    if (ver == 1) {
        if (got < 72) return -1;
        u16 ns = emi_rd16(md + 70);
        if (emi_rd32(md) != 0 || 72u + ns > got || !emi_name_is_pkg(md + 72, ns)) return -1;
        *count = 1;
        return 0;
    }
    if (ver < 2 || got < 68) return -1;
    // A measurement returns one entry per listed channel, so the count stays the listed one even when the
    // metadata is cut short; the package channel has to be among the names that are there.
    int n = emi_rd16(md + 66), ch = -1;
    u32 off = 68;
    for (int k = 0; k < n && ch < 0; k++) {
        if (off + 6 > got) break;
        u32 unit = emi_rd32(md + off); u16 ns = emi_rd16(md + off + 4);
        if (off + 6 + ns > got) break;
        if (unit == 0 && emi_name_is_pkg(md + off + 6, ns)) ch = k;
        off += 6 + ns;
    }
    if (ch < 0 || n > 4096) return -1;
    *count = n;
    return ch;
}
// Average power between two measurements: energy in picowatt-hours, time in 100 ns units.
inline bool emi_watts(u64 e0, u64 t0, u64 e1, u64 t1, double* w) {
    if (t1 <= t0 || e1 < e0) return false;
    double v = (double)(e1 - e0) * 3.6e-9 / ((double)(t1 - t0) * 1e-7);   // 1 pWh = 3.6e-9 J
    if (v < 0 || v >= 2000) return false;
    *w = v;
    return true;
}
