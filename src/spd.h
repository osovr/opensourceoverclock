// DDR5 SPD decoding (JEDEC JESD400-5). Pure functions, no Windows calls, so they can be tested anywhere.
// Only the base fields are decoded. XMP and EXPO profiles live in other bytes with their own layouts,
// which are not decoded here.
#pragma once
#include "util.h"

struct SpdInfo {
    bool valid;                 // DDR5 image with a plausible size
    int sizeBytes;              // total SPD image size (256/512/1024/2048)
    int moduleType;             // 1 RDIMM, 2 UDIMM, 3 SODIMM, 4 LRDIMM, 5 CUDIMM, 6 CSODIMM, 7 MRDIMM, 8 CAMM2, 10 DDIMM, 11 solder-down
    bool hybrid;
    int densityGb;              // per DRAM die
    int ioWidth;                // x4, x8, x16, x32
    int bankGroups, banksPerGroup;
    int rowBits, colBits;
    int ranks;
    int busWidth;               // primary bus width per sub-channel, bits
    int baseMTs;                // data rate implied by tCKAVGmin (MT/s), 0 if unknown
    int casMin, casMax;         // lowest and highest CAS latency in the base bitmap, 0 if none
    u32 tAAps, tRCDps, tRPps, tRASps, tRCps, tWRps;   // JEDEC base timings, picoseconds
    u16 moduleMfgId;            // JEP106 code (bank and ID packed)
    u16 dramMfgId;
    int year, week;             // manufacture date, 2000 + year and ISO-ish week
    u32 serial;
    char part[31];              // part number, ASCII, trimmed
};

inline int spd_bcd(u8 v) { return (v >> 4) * 10 + (v & 0x0F); }

// Decodes a DDR5 SPD image. n is the number of valid bytes read (at least 554).
inline bool spd5_decode(const u8* b, int n, SpdInfo& s) {
    mem_zero(&s, sizeof s);
    // Byte 2 = 0x12 means DDR5. The fields below end at byte 553, so at least 554 bytes are needed.
    if (n < 554 || b[2] != 0x12) return false;
    int sz = (b[0] >> 4) & 7;
    if (sz < 1 || sz > 4) return false;
    s.sizeBytes = 256 << (sz - 1);

    s.moduleType = b[3] & 0x0F;
    s.hybrid = (b[3] >> 7) & 1;

    static const int kDensity[] = {0, 4, 8, 12, 16, 24, 32, 48, 64};
    int dens = b[4] & 0x1F;
    s.densityGb = (dens >= 1 && dens <= 8) ? kDensity[dens] : 0;

    int iow = (b[6] >> 5) & 7;
    s.ioWidth = iow <= 3 ? 4 << iow : 0;                         // 0 x4, 1 x8, 2 x16, 3 x32

    s.bankGroups = 1 << ((b[7] >> 5) & 7);
    s.banksPerGroup = 1 << (b[7] & 7);

    s.rowBits = 16 + (b[5] & 0x1F);
    s.colBits = 10 + ((b[5] >> 5) & 7);

    s.ranks = ((b[234] >> 3) & 7) + 1;

    static const int kWidth[] = {8, 16, 32, 64};
    s.busWidth = kWidth[b[235] & 3];

    u32 tck = (u32)b[20] | ((u32)b[21] << 8);
    // Data rate = 2 / tCK. Rounded to the nearest 100 MT/s, which is how the speed bins are named (416 ps -> 4800).
    if (tck >= 200 && tck <= 1500) s.baseMTs = (int)(((2000000u / tck) + 50) / 100 * 100);

    // CAS bitmap: bit 0 of byte 24 is CL20, each bit adds 2 (CL20..CL~100 across bytes 24-28)
    for (int i = 0; i < 5; i++)
        for (int bit = 0; bit < 8; bit++)
            if ((b[24 + i] >> bit) & 1) {
                int cl = 20 + (i * 8 + bit) * 2;
                if (!s.casMin || cl < s.casMin) s.casMin = cl;
                if (cl > s.casMax) s.casMax = cl;
            }

    auto ps16 = [&](int off) { return (u32)b[off] | ((u32)b[off + 1] << 8); };
    s.tAAps = ps16(30); s.tRCDps = ps16(32); s.tRPps = ps16(34);
    s.tRASps = ps16(36); s.tRCps = ps16(38); s.tWRps = ps16(40);

    s.moduleMfgId = (u16)(b[512] | (b[513] << 8));
    s.dramMfgId = (u16)(b[552] | (b[553] << 8));
    s.year = 2000 + spd_bcd(b[515]);
    s.week = spd_bcd(b[516]);
    s.serial = (u32)b[517] | ((u32)b[518] << 8) | ((u32)b[519] << 16) | ((u32)b[520] << 24);

    int k = 0;
    for (int i = 0; i < 30; i++) {
        u8 c = b[521 + i];
        s.part[k++] = (c >= 0x20 && c < 0x7F) ? (char)c : ' ';
    }
    while (k > 0 && s.part[k - 1] == ' ') k--;
    s.part[k] = 0;

    s.valid = true;
    return true;
}
// DDR5 SPD hub temperature (SPD5118: registers 0x31 low byte, 0x32 high byte): an 11-bit two's-complement value in
// bits 12:2, 0.25 C per step. Returns false for a reading outside what a module can sensibly report.
inline bool spd5_temp_c(unsigned lo, unsigned hi, double* c) {
    unsigned raw = ((hi & 0xFF) << 8 | (lo & 0xFF)) >> 2 & 0x7FF;
    int v = raw & 0x400 ? (int)raw - 0x800 : (int)raw;
    double t = v * 0.25; if (t < -40.0 || t > 125.0) return false;
    *c = t; return true;
}
