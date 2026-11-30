// Live DRAM timings of AMD Ryzen with DDR5 (Zen 4 and Zen 5), read from the memory controller's (UMC) registers
// over SMN. Pure decoding, so it can be tested anywhere; the reads are in full_win.cpp (PawnIO).
// Register addresses and bit positions follow the layout documented by the open-source ZenTimings project
// (github.com/irusanov/ZenStates-Core, Hardware/DRAM/Ddr5Timings.cs and Dictionaries/DDR5Dictionary.cs),
// reimplemented here. Channel n's registers are the same addresses with n << 20 added.
// Read only: the controller trains its timings at boot, so they can only be changed in the BIOS.
#pragma once
#include "util.h"
#include "spd.h"

enum {
    UMC_RATIO, UMC_T1, UMC_T2, UMC_T3, UMC_FAW, UMC_WTR, UMC_WR, UMC_RDRD, UMC_WRWR, UMC_RDWR, UMC_REFI,
    UMC_RFC0, UMC_RFC1, UMC_RFC2, UMC_RFC3, UMC_RFCSB0, UMC_RFCSB1, UMC_RFCSB2, UMC_RFCSB3, UMC_CHAN, UMC_N
};
static const u32 kUmcAddr[UMC_N] = {
    0x50200, 0x50204, 0x50208, 0x5020C, 0x50210, 0x50214, 0x50218, 0x50220, 0x50224, 0x50228, 0x50230,
    0x50260, 0x50264, 0x50268, 0x5026C, 0x502C0, 0x502C4, 0x502C8, 0x502CC, 0x50DF0
};

struct DramTimings {
    bool valid;
    int dataRate;               // MT/s (BCLK taken as 100 MHz)
    int cl, rcdrd, rcdwr, ras, rp, rc, rtp, rrds, rrdl, faw, wtrs, wtrl, cwl, wr;
    int rdrdscl, rdrdsc, rdrdsd, rdrddd, wrwrscl, wrwrsc, wrwrsd, wrwrdd, rdwr, wrrd;
    int refi, rfc1, rfc2, rfcsb;
    bool cmd2t, gdm, bankGroups;
};

inline u32 dram_bits(u32 v, int hi, int lo) { return (v >> lo) & (hi - lo >= 31 ? 0xFFFFFFFFu : ((1u << (hi - lo + 1)) - 1)); }

// Zen 4 (family 0x19, models 0x60-0x7F and 0xA0-0xAF) and Zen 5 (family 0x1A) have DDR5 controllers with this
// layout. Zen 2 and 3 use DDR4, whose registers differ, so they're not decoded here.
inline bool dram_cpu_supported(u32 family, u32 model) {
    if (family == 0x1A) return true;
    return family == 0x19 && ((model >= 0x60 && model <= 0x7F) || (model >= 0xA0 && model <= 0xAF));
}

// Clocks to nanoseconds at the running data rate (one clock is two transfers).
inline double dram_ns(int clocks, int dataRate) { return dataRate > 0 ? clocks * 2000.0 / dataRate : 0; }

// r holds the registers in kUmcAddr order. Returns false when the values aren't plausible DDR5 timings (a
// disabled channel, or a processor this layout doesn't fit), so garbage is never shown.
inline bool dram_decode_ddr5(const u32* r, DramTimings& t) {
    mem_zero(&t, sizeof t);
    t.dataRate = (int)dram_bits(r[UMC_RATIO], 15, 0) * 2;
    t.cmd2t = dram_bits(r[UMC_RATIO], 17, 17) != 0; t.gdm = dram_bits(r[UMC_RATIO], 18, 18) != 0; t.bankGroups = dram_bits(r[UMC_RATIO], 16, 16) != 0;
    t.rcdwr = (int)dram_bits(r[UMC_T1], 29, 24); t.rcdrd = (int)dram_bits(r[UMC_T1], 21, 16);
    t.ras = (int)dram_bits(r[UMC_T1], 14, 8); t.cl = (int)dram_bits(r[UMC_T1], 5, 0);
    t.rp = (int)dram_bits(r[UMC_T2], 21, 16); t.rc = (int)dram_bits(r[UMC_T2], 7, 0);
    t.rtp = (int)dram_bits(r[UMC_T3], 28, 24); t.rrdl = (int)dram_bits(r[UMC_T3], 12, 8); t.rrds = (int)dram_bits(r[UMC_T3], 4, 0);
    t.faw = (int)dram_bits(r[UMC_FAW], 7, 0);
    t.wtrl = (int)dram_bits(r[UMC_WTR], 22, 16); t.wtrs = (int)dram_bits(r[UMC_WTR], 12, 8); t.cwl = (int)dram_bits(r[UMC_WTR], 5, 0);
    t.wr = (int)dram_bits(r[UMC_WR], 7, 0);
    t.rdrdscl = (int)dram_bits(r[UMC_RDRD], 29, 24); t.rdrdsc = (int)dram_bits(r[UMC_RDRD], 19, 16);
    t.rdrdsd = (int)dram_bits(r[UMC_RDRD], 11, 8); t.rdrddd = (int)dram_bits(r[UMC_RDRD], 3, 0);
    t.wrwrscl = (int)dram_bits(r[UMC_WRWR], 29, 24); t.wrwrsc = (int)dram_bits(r[UMC_WRWR], 19, 16);
    t.wrwrsd = (int)dram_bits(r[UMC_WRWR], 11, 8); t.wrwrdd = (int)dram_bits(r[UMC_WRWR], 3, 0);
    t.rdwr = (int)dram_bits(r[UMC_RDWR], 13, 8); t.wrrd = (int)dram_bits(r[UMC_RDWR], 3, 0);
    t.refi = (int)dram_bits(r[UMC_REFI], 15, 0);
    // tRFC: the first of four copies that holds a value (0x00C00138 is the unprogrammed default).
    for (int i = UMC_RFC0; i <= UMC_RFC3; i++)
        if (r[i] > 0 && r[i] != 0x00C00138u) { t.rfc1 = (int)dram_bits(r[i], 15, 0); t.rfc2 = (int)dram_bits(r[i], 31, 16); break; }
    for (int i = UMC_RFCSB0; i <= UMC_RFCSB3; i++)
        if (dram_bits(r[i], 10, 0)) { t.rfcsb = (int)dram_bits(r[i], 10, 0); break; }
    // Plausibility: DDR5-3200 to 12000, CL 16 to 80, and the core timings non-zero.
    if (t.dataRate < 3200 || t.dataRate > 12000) return false;
    if (t.cl < 16 || t.cl > 80 || t.rcdrd < 8 || t.rp < 8 || t.ras < 16 || t.rc < t.ras) return false;
    t.valid = true;
    return true;
}

// How the running primary timings compare with what the module's SPD guarantees at JEDEC speed, in percent of
// the SPD value (negative = faster than JEDEC). jedecPs is 0 when the SPD didn't report the timing.
inline int dram_vs_jedec_pct(int clocks, int dataRate, u32 jedecPs) {
    if (!jedecPs || dataRate <= 0) return 0;
    double ns = dram_ns(clocks, dataRate), j = jedecPs / 1000.0;
    double p = (ns - j) * 100.0 / j;
    return (int)(p < 0 ? p - 0.5 : p + 0.5);
}
