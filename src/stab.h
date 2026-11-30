// Stability test: the portable part. Loads the processor and memory while checking their answers, then judges the run as
// stable, throttled or unstable. A processor or memory that is pushed too far (an undervolt or overclock that is too aggressive)
// usually shows it as WRONG ANSWERS long before it crashes, so every block of work is done twice and compared, and memory
// is written with patterns and read back. No Windows calls here, so it is tested on Linux.
#pragma once
#include "bench.h"

enum { SV_STABLE, SV_THROTTLED, SV_UNSTABLE, SV_SHORT, SV_STOPPED };
enum { STAB_BLOCK_BATCHES = 4, STAB_MIN_SECS = 120, STAB_CONVINCING_SECS = 1800, STAB_WARM_SECS = 10 };

// One checked block of CPU work: the same work twice from the same start, compared bit for bit. The integer chain is also
// compared with the value it must have (computed once on a known-good machine, see the tests). Returns false on any difference.
inline bool stab_cpu_block(u64 seed, u64* out = 0) {
    u64 x1 = seed; double a1 = 1.0, b1 = 0.5, a2 = 1.0, b2 = 0.5; u64 x2 = seed;
    for (int i = 0; i < STAB_BLOCK_BATCHES; i++) bench_batch(x1, a1, b1);
    for (int i = 0; i < STAB_BLOCK_BATCHES; i++) bench_batch(x2, a2, b2);
    if (out) *out = x1;
    const u64* p1 = (const u64*)&a1; const u64* p2 = (const u64*)&a2; const u64* q1 = (const u64*)&b1; const u64* q2 = (const u64*)&b2;
    if (seed == 1 && x1 != 0xdfedfc81efb98e92ull) return false;   // the known answer for the standard start
    return x1 == x2 && *p1 == *p2 && *q1 == *q2;
}

// Memory patterns: 0 alternating bits, 1 their inverse, 2 a value that depends on the position (catches addressing faults), 3 a single walking bit.
inline u64 stab_ram_value(int pat, u64 i, u64 salt) {
    switch (pat) {
    case 0: return 0xAAAAAAAAAAAAAAAAull;
    case 1: return 0x5555555555555555ull;
    case 2: return (i * 0x9E3779B97F4A7C15ull) ^ salt;
    default: return 1ull << (i & 63);
    }
}
inline void stab_ram_fill(u64* p, u64 n, int pat, u64 salt) { for (u64 i = 0; i < n; i++) p[i] = stab_ram_value(pat, i, salt); }
inline u64 stab_ram_verify(const u64* p, u64 n, int pat, u64 salt) { u64 bad = 0; for (u64 i = 0; i < n; i++) if (p[i] != stab_ram_value(pat, i, salt)) bad++; return bad; }

// What happened during the run.
struct StabState {
    double elapsed, firstErrAt;
    u64 cpuErr, ramErr; int whea;            // wrong calculations, wrong memory reads, hardware errors Windows logged during the run
    double refMHz, sumMHz, minMHz, lowSecs;  // the highest clock seen after the warm-up, the average, the lowest, seconds spent well below the highest
    int nMHz; double peakTemp; bool protStop;
};
inline void stab_reset(StabState& s) { s = StabState(); s.minMHz = 1e9; s.firstErrAt = -1; }
inline void stab_errors(StabState& s, u64 cpuErr, u64 ramErr) {   // the running totals from the workers
    bool had = s.cpuErr + s.ramErr > 0; s.cpuErr = cpuErr; s.ramErr = ramErr;
    if (!had && cpuErr + ramErr > 0) s.firstErrAt = s.elapsed;
}
// One reading a second (dt seconds since the last). mhz <= 0: none.
inline void stab_sample(StabState& s, double dt, double mhz, double tempC) {
    s.elapsed += dt;
    if (tempC > s.peakTemp) s.peakTemp = tempC;
    if (mhz <= 0 || s.elapsed < STAB_WARM_SECS) return;
    s.sumMHz += mhz; s.nMHz++;
    if (mhz < s.minMHz) s.minMHz = mhz;
    if (mhz > s.refMHz) s.refMHz = mhz;
    if (mhz < 0.90 * s.refMHz) s.lowSecs += dt;
}
inline bool stab_throttled(const StabState& s) {
    double after = s.elapsed - STAB_WARM_SECS;
    return s.nMHz > 0 && after >= 20 && s.lowSecs >= 0.10 * after;   // the clock sat well below its best for a tenth of the run
}
inline int stab_verdict(const StabState& s) {
    if (s.cpuErr + s.ramErr > 0 || s.whea > 0) return SV_UNSTABLE;
    if (s.protStop) return SV_STOPPED;
    if (s.elapsed < STAB_MIN_SECS) return SV_SHORT;
    if (stab_throttled(s)) return SV_THROTTLED;
    return SV_STABLE;
}
inline const char* stab_verdict_name(int v) { return v == SV_STABLE ? "Stable" : v == SV_THROTTLED ? "Throttled" : v == SV_UNSTABLE ? "Unstable" : v == SV_STOPPED ? "Stopped" : "Too short to tell"; }

// The plain-language result.
inline void stab_text(OB& b, const StabState& s) {
    int v = stab_verdict(s); int mins = (int)(s.elapsed / 60);
    b.s(stab_verdict_name(v)).s(". ");
    if (v == SV_UNSTABLE) {
        b.s("The PC made mistakes under load");
        if (s.cpuErr) b.s(": ").u(s.cpuErr).s(s.cpuErr == 1 ? " wrong calculation" : " wrong calculations");
        if (s.ramErr) b.s(s.cpuErr ? ", " : ": ").u(s.ramErr).s(s.ramErr == 1 ? " wrong memory read" : " wrong memory reads");
        if (s.whea) b.s(s.cpuErr || s.ramErr ? ", " : ": ").u((u64)s.whea).s(s.whea == 1 ? " hardware error logged by Windows" : " hardware errors logged by Windows");
        if (s.firstErrAt >= 0) b.s(" (the first after ").u((u64)(s.firstErrAt / 60)).s(" min ").u((u64)((int)s.firstErrAt % 60)).s(" s)");
        b.s(". That is what an undervolt or overclock that went too far looks like, and it can crash or corrupt files later. Undo the last change, or back it off, and test again.");
    } else if (v == SV_STOPPED) {
        b.s("The test stopped itself to protect the processor because it stayed at its protective temperature. Better cooling, or a lower power limit, is needed before it can be judged.");
    } else if (v == SV_SHORT) {
        b.s("Ran for under ").u(STAB_MIN_SECS / 60).s(" minutes with no errors, which is too short to say anything. Run it for at least 10 minutes, ideally 30 or more.");
    } else if (v == SV_THROTTLED) {
        b.s("No errors in ").u((u64)mins).s(" min, but the clock fell to ").u((u64)(s.minMHz + 0.5)).s(" MHz from ").u((u64)(s.refMHz + 0.5))
         .s(" MHz, so the processor is limiting itself (heat or power). It is correct but not holding its speed.");
    } else {
        b.s("No errors in ").u((u64)mins).s(" min and the clock held");
        if (s.nMHz) b.s(" (about ").u((u64)(s.sumMHz / s.nMHz + 0.5)).s(" MHz)");
        b.s(".");
        if (s.elapsed < STAB_CONVINCING_SECS) b.s(" A longer run (30 minutes or more) is more convincing.");
    }
    if (s.peakTemp > 0) b.s(" Hottest ").u((u64)(s.peakTemp + 0.5)).s(" \xC2\xB0" "C.");
}
