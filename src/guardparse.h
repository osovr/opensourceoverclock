// Safe-Mode Guard: the portable parts. Turns Windows event-log findings (WHEA hardware errors, GPU driver
// timeouts, blue screens, Event 41 restarts) into a one-line diagnosis, decides whether the tweaks OSOVR had
// applied should be blamed, and holds the 15-second "Safe Preview" countdown. No Windows calls, so the tests can
// run it.
#pragma once
#include "util.h"
#include "healthparse.h"

enum { GE_NONE = 0, GE_KERNEL41, GE_BSOD, GE_WHEA_FATAL, GE_WHEA_CORR, GE_TDR, GE_KINDS };
// Tweaks OSOVR had in effect, kept in the settings file while they are.
enum { GB_GPU = 1, GB_CPU = 2, GB_PL = 4, GB_FAN = 8, GB_LAP = 16 };
// What a Safe Preview can undo.
enum { PV_FAN = 1, PV_POWERMODE = 2, PV_CPU = 4, PV_PL = 8, PV_LAP = 16 };
enum { GUARD_PREVIEW_SECS = 15, GUARD_WATCH_GRACE_MS = 3000, GUARD_CORR_LIMIT = 3 };

struct GuardEvent {
    int kind; u64 sec;       // when Windows logged it (seconds since 1601, like the health page)
    int count;               // how many of this kind since the scan's start time
    int wheaId;              // WHEA event id (17 PCI Express, 18/19 processor, 47 memory), 0 otherwise
    u32 bugcheck;            // stop code, blue screens only
    int apic;                // processor APIC id from a WHEA processor event, -1 if not given
    bool haveMci; u64 mci;   // machine-check status register from the event
    wchar_t bank[40];        // machine-check bank name from the event, if given
    wchar_t driver[40];      // display driver that timed out
};
struct GuardScan { bool done; int n; GuardEvent ev[GE_KINDS]; };

// ---- machine-check status: the low 16 bits (MCA error code) are architectural on Intel and AMD ----
enum { MC_NONE = 0, MC_CACHE, MC_TLB, MC_BUS, MC_MEMCTL, MC_INTERNAL, MC_UCODE, MC_UNKNOWN };
inline int guard_mca_class(u64 status) {
    u32 c = (u32)(status & 0xFFFF);
    if ((c & 0xF800) == 0x0800) return MC_BUS;          // 0000 1PPT RRRR IILL
    if ((c & 0xFF00) == 0x0100) return MC_CACHE;        // 0000 0001 RRRR TTLL, memory hierarchy
    if ((c & 0xFFF0) == 0x0010) return MC_TLB;          // 0000 0000 0001 TTLL
    if ((c & 0xFF80) == 0x0080) return MC_MEMCTL;       // 0000 0000 1MMM CCCC
    if (c == 0x0002) return MC_UCODE;                   // microcode ROM parity
    if (c == 0x0005 || (c & 0xFC00) == 0x0400) return MC_INTERNAL;
    if (c == 0) return MC_NONE;
    return MC_UNKNOWN;
}
inline const wchar_t* guard_mca_name(int cls) {
    switch (cls) {
    case MC_CACHE: return L"Cache Hierarchy Error";     case MC_TLB: return L"TLB Error";
    case MC_BUS: return L"Bus/Interconnect Error";      case MC_MEMCTL: return L"Memory Controller Error";
    case MC_INTERNAL: return L"Internal Processor Error"; case MC_UCODE: return L"Microcode ROM Error";
    default: return 0;
    }
}
// "0xBE00000000800400", "BE00..." or a decimal number
inline bool guard_num64(const wchar_t* s, u64& v) {
    v = 0; if (!s) return false;
    while (*s == ' ') s++;
    bool hex = false;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { hex = true; s += 2; }
    int n = 0;
    for (; *s; s++, n++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : (*s >= 'a' && *s <= 'f') ? *s - 'a' + 10 : (*s >= 'A' && *s <= 'F') ? *s - 'A' + 10 : -1;
        if (d < 0 || (!hex && d > 9)) break;
        v = hex ? (v << 4) | (u64)d : v * 10 + (u64)d;
    }
    return n > 0;
}

inline void guard_bits_text(WB& w, int bits) {
    bool first = true;
    auto add = [&](int b, const wchar_t* t) { if (bits & b) { if (!first) w.s(L", "); w.s(t); first = false; } };
    add(GB_GPU, L"GPU offsets"); add(GB_CPU, L"processor power settings"); add(GB_PL, L"power limits"); add(GB_FAN, L"fan curve"); add(GB_LAP, L"laptop auto mode");
    if (first) w.s(L"none");
}

// Where a stop code points. Returns 0 when it says nothing about tuning.
inline const wchar_t* guard_bugcheck_hint(u32 code, int bits) {
    switch (code) {
    case 0x101: return L"a core stopped responding, which is the typical sign of too low a voltage or too aggressive a negative Curve Optimizer offset";
    case 0x124: return L"the processor or another part reported an uncorrectable hardware error, often from too low a voltage or too high a clock";
    case 0x9C: return L"the processor reported a machine check, often from too low a voltage or too high a clock";
    case 0x116: case 0x117: case 0x119: return (bits & GB_GPU) ? L"the graphics driver stopped responding, so the GPU core or memory offset is likely too high"
                                                               : L"the graphics driver stopped responding";
    case 0x133: return L"a driver stalled the processor; fan, power or clock changes can expose it";
    default: return 0;
    }
}

// One line: what Windows logged, where, and what is likely behind it. `core` is the core index the APIC id
// matched, or -1.
inline void guard_diagnose(WB& w, const GuardEvent& e, int bits, int core) {
    switch (e.kind) {
    case GE_WHEA_FATAL: case GE_WHEA_CORR: {
        int cls = e.haveMci ? guard_mca_class(e.mci) : MC_NONE;
        const wchar_t* nm = guard_mca_name(cls);
        w.s(L"WHEA ");
        if (e.wheaId == 17) w.s(L"PCI Express Error");
        else if (e.wheaId == 47) w.s(L"Memory Error");
        else if (nm) w.s(nm);
        else if (e.bank[0]) w.s(e.bank).s(L" Error");
        else w.s(e.kind == GE_WHEA_FATAL ? L"Fatal Hardware Error" : L"Corrected Hardware Error");
        if ((e.wheaId == 18 || e.wheaId == 19 || e.wheaId == 0) && core >= 0) w.s(L" on Core ").u((u64)core);
        if (e.kind == GE_WHEA_CORR) { w.s(L" (corrected"); if (e.count > 1) w.s(L", ").u((u64)e.count).s(L" times"); w.c(')'); }
        w.s(L" \x2014 ");
        if (e.wheaId == 17) w.s((bits & GB_GPU) ? L"GPU offset or the PCIe link likely unstable" : L"a PCIe device or link likely unstable");
        else if (e.wheaId == 47 || cls == MC_MEMCTL) w.s(L"memory settings (XMP/EXPO, memory voltage) likely unstable");
        else if (cls == MC_BUS) w.s(L"SoC or interconnect voltage, or memory settings, likely unstable");
        else if (core >= 0) w.s(L"Vcore likely too low for that core's clock");
        else w.s(L"Vcore likely too low, or a clock too high");
        break; }
    case GE_BSOD: {
        const wchar_t* n = hp_bugcheck_name(e.bugcheck);
        w.s(L"Blue screen ");
        if (n) w.s(n).s(L" (0x").hex(e.bugcheck, 1).c(')'); else w.s(L"0x").hex(e.bugcheck, 1);
        const wchar_t* h = guard_bugcheck_hint(e.bugcheck, bits);
        if (e.bugcheck == 0x124 && core >= 0) w.s(L" on Core ").u((u64)core);
        w.s(L" \x2014 ").s(h ? h : L"an unstable setting is possible, but a driver or hardware fault gives the same result");
        break; }
    case GE_TDR:
        w.s(L"GPU driver timeout (TDR)"); if (e.driver[0]) w.s(L", driver ").s(e.driver);
        w.s(L" \x2014 ").s((bits & GB_GPU) ? L"GPU core or memory offset likely too high" : L"the graphics driver stopped responding and was reset");
        break;
    case GE_KERNEL41:
        w.s(L"Windows restarted without a clean shutdown (Event 41) \x2014 ");
        if (bits & (GB_PL | GB_CPU)) w.s(L"a freeze or power loss; power limits and processor settings are the first things to check");
        else if (bits & GB_GPU) w.s(L"a freeze or power loss; the GPU offsets are the first thing to check");
        else w.s(L"a freeze, power loss or held power button");
        break;
    default: break;
    }
}

// Which finding to report, and whether the tweaks get the blame. Tweaks are blamed only when some were in
// effect and the event came after they were applied. A handful of corrected errors is a warning, not a stop.
// Returns the index in e[], or -1.
inline int guard_pick(const GuardEvent* e, int n, int bits, u64 appliedSec, bool* blame) {
    static const int rank[GE_KINDS] = {0, 1, 4, 5, 2, 3};   // fatal WHEA first, then blue screen, TDR, corrected, Event 41
    int best = -1, bestR = -1;
    for (int i = 0; i < n; i++) {
        if (e[i].kind <= GE_NONE || e[i].kind >= GE_KINDS || e[i].count <= 0) continue;
        int r = rank[e[i].kind];
        if (r > bestR) { bestR = r; best = i; }
    }
    if (blame) {
        *blame = false;
        if (best >= 0) {
            const GuardEvent& b = e[best];
            bool corrSmall = b.kind == GE_WHEA_CORR && b.count < GUARD_CORR_LIMIT;
            *blame = bits != 0 && b.sec >= appliedSec && !corrSmall;
        }
    }
    return best;
}

// ---- Safe Preview countdown ----
struct PreviewTimer { bool on; double left; };
inline void pv_start(PreviewTimer& t) { t.on = true; t.left = GUARD_PREVIEW_SECS; }
// Returns true once, when the time is up.
inline bool pv_step(PreviewTimer& t, double dt) {
    if (!t.on) return false;
    t.left -= dt;
    if (t.left > 0) return false;
    t.left = 0; t.on = false; return true;
}
