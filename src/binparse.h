// Silicon Lottery: ranks the cores of one chip against each other and turns the ranking into starting-point
// undervolt suggestions. Portable (no Windows calls) so the tests can run it.
//
// What is measured: with a single busy thread pinned to one core at a time, the clock that core sustains
// (full mode reads it per core), and its VID where the chip reports one (Intel PERF_STATUS; AMD Zen 4 and
// newer have no live voltage). What is not measured: how far a core can be undervolted. OSOVR does not write
// per-core offsets, so the suggestions are conservative starting points by tier, to be stability tested.
#pragma once
#include "util.h"

enum { BIN_MAX = 128, BIN_PTS = 10, BIN_SAMP = 160 };
enum { TIER_BRONZE = 0, TIER_SILVER, TIER_GOLD, TIER_PLATINUM };
enum { BASIS_NONE = 0, BASIS_CLOCK, BASIS_VID, BASIS_BOTH, BASIS_FLAT };

struct BinPlan { int cores; double settle, slice, allCore, total; };
// About three minutes: one slice per core plus a short all-core load. Slices are 6 to 20 s each.
inline BinPlan bin_plan(int cores, double budget = 180) {
    BinPlan p; p.cores = cores < 1 ? 1 : cores; p.settle = 3; p.allCore = 12;
    double s = (budget - p.allCore) / p.cores;
    p.slice = s < 6 ? 6 : (s > 20 ? 20 : s);
    p.total = p.cores * p.slice + p.allCore;
    return p;
}

struct BinPt { double mhz, volts; };
struct BinCore {
    bool valid;            // got usable clock readings
    int effClass;          // hybrid: higher = faster core type
    double sustMHz;        // median clock once settled
    double peakMHz;        // highest clock seen
    double vid;            // median VID while settled, 0 if the chip doesn't report one
    double allMHz;         // clock under the all-core load, 0 if not measured
    double peakTemp;       // hottest the core read during its slice, 0 if unknown
    int nPts; BinPt pts[BIN_PTS];   // clock and voltage points seen while this core ran (V/F curve)
    double score;          // 0 (weakest on this chip) to 1 (best)
    int tier, rank;        // rank 1 = best within its core type
    int groupSize;
};

inline void bin_sort(double* a, int n) {
    for (int i = 1; i < n; i++) { double v = a[i]; int j = i - 1; while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; } a[j + 1] = v; }
}
inline double bin_median(const double* a, int n) {
    if (n <= 0) return 0;
    double t[BIN_SAMP]; if (n > BIN_SAMP) n = BIN_SAMP;
    for (int i = 0; i < n; i++) t[i] = a[i];
    bin_sort(t, n);
    return (n & 1) ? t[n / 2] : 0.5 * (t[n / 2 - 1] + t[n / 2]);
}

// Reduces one core's slice. t[i] is seconds since the slice began; samples earlier than `settle` leave the
// sustained figures out (the clock is still ramping) but still feed the V/F points. A voltage of 0 means unknown.
inline void bin_reduce(const double* t, const double* mhz, const double* volts, const double* temp, int n, double settle, BinCore& o) {
    o.valid = false; o.sustMHz = o.peakMHz = o.vid = o.peakTemp = 0; o.nPts = 0;
    if (n > BIN_SAMP) n = BIN_SAMP;
    double sm[BIN_SAMP], sv[BIN_SAMP]; int ns = 0, nv = 0;
    for (int i = 0; i < n; i++) {
        if (!(mhz[i] > 100 && mhz[i] < 10000)) continue;
        if (mhz[i] > o.peakMHz) o.peakMHz = mhz[i];
        if (temp && temp[i] > o.peakTemp) o.peakTemp = temp[i];
        if (t[i] >= settle) { sm[ns++] = mhz[i]; if (volts[i] > 0.2 && volts[i] < 2.0) sv[nv++] = volts[i]; }
    }
    if (ns < 2) return;
    o.valid = true; o.sustMHz = bin_median(sm, ns);
    if (nv >= 2) o.vid = bin_median(sv, nv);
    // V/F points: 100 MHz buckets of the samples that have a voltage, averaged, in clock order.
    double sumM[BIN_PTS], sumV[BIN_PTS]; int cnt[BIN_PTS]; int key[BIN_PTS]; int k = 0;
    for (int i = 0; i < n; i++) {
        if (!(mhz[i] > 100 && mhz[i] < 10000) || !(volts[i] > 0.2 && volts[i] < 2.0)) continue;
        int b = (int)((mhz[i] + 50) / 100), j = 0;
        while (j < k && key[j] != b) j++;
        if (j == k) { if (k == BIN_PTS) continue; key[k] = b; sumM[k] = sumV[k] = 0; cnt[k] = 0; k++; }
        sumM[j] += mhz[i]; sumV[j] += volts[i]; cnt[j]++;
    }
    for (int a = 1; a < k; a++) {   // order by clock
        int ka = key[a]; double ma = sumM[a], va = sumV[a]; int ca = cnt[a]; int b = a - 1;
        while (b >= 0 && key[b] > ka) { key[b + 1] = key[b]; sumM[b + 1] = sumM[b]; sumV[b + 1] = sumV[b]; cnt[b + 1] = cnt[b]; b--; }
        key[b + 1] = ka; sumM[b + 1] = ma; sumV[b + 1] = va; cnt[b + 1] = ca;
    }
    for (int j = 0; j < k; j++) { o.pts[j].mhz = sumM[j] / cnt[j]; o.pts[j].volts = sumV[j] / cnt[j]; }
    o.nPts = k;
}

struct BinSummary { int basis; double spreadMHz, spreadPct; double vidSpread; int groups; bool anyValid; };

// Scores and ranks the cores against the others of their own type (P-cores with P-cores, E-cores with E-cores).
// Cores that sustain the same clock are told apart by VID when the chip reports it; when every core is the same
// within measurement noise they all land in Gold, rather than inventing a ranking.
inline BinSummary bin_score(BinCore* c, int n) {
    BinSummary sm; sm.basis = BASIS_NONE; sm.spreadMHz = sm.spreadPct = sm.vidSpread = 0; sm.groups = 0; sm.anyValid = false;
    bool done[BIN_MAX]; for (int i = 0; i < n; i++) { done[i] = false; c[i].score = 0; c[i].tier = TIER_BRONZE; c[i].rank = 0; c[i].groupSize = 0; }
    bool anyClock = false, anyVid = false, allFlat = true;
    for (int i = 0; i < n; i++) {
        if (done[i]) continue;
        int cls = c[i].effClass; double mn = 1e9, mx = 0, vmn = 1e9, vmx = 0; int cnt = 0, vcnt = 0;
        for (int j = i; j < n; j++) if (c[j].effClass == cls && c[j].valid) {
            cnt++; if (c[j].sustMHz < mn) mn = c[j].sustMHz; if (c[j].sustMHz > mx) mx = c[j].sustMHz;
            if (c[j].vid > 0) { vcnt++; if (c[j].vid < vmn) vmn = c[j].vid; if (c[j].vid > vmx) vmx = c[j].vid; }
        }
        for (int j = i; j < n; j++) if (c[j].effClass == cls) done[j] = true;
        if (!cnt) continue;
        sm.groups++; sm.anyValid = true;
        bool clockFlat = (mx - mn) < 0.006 * mx;
        bool vidUse = vcnt == cnt && cnt >= 2 && (vmx - vmn) >= 0.015;
        if (!clockFlat) { anyClock = true; allFlat = false; if (mx - mn > sm.spreadMHz) { sm.spreadMHz = mx - mn; sm.spreadPct = 100.0 * (mx - mn) / mx; } }
        if (vidUse) { anyVid = true; allFlat = false; if (vmx - vmn > sm.vidSpread) sm.vidSpread = vmx - vmn; }
        for (int j = 0; j < n; j++) {
            if (c[j].effClass != cls || !c[j].valid) continue;
            double nc = clockFlat ? 0.5 : (c[j].sustMHz - mn) / (mx - mn);
            double nv = vidUse ? (vmx - c[j].vid) / (vmx - vmn) : 0.5;
            double s;
            if (clockFlat && !vidUse) s = 0.5;
            else if (clockFlat) s = nv;
            else if (vidUse) s = 0.85 * nc + 0.15 * nv;
            else s = nc;
            c[j].score = s; c[j].groupSize = cnt;
            if (clockFlat && !vidUse) c[j].tier = TIER_GOLD;
            else c[j].tier = s >= 0.80 ? TIER_PLATINUM : s >= 0.50 ? TIER_GOLD : s >= 0.20 ? TIER_SILVER : TIER_BRONZE;
        }
        for (int j = 0; j < n; j++) {   // rank: 1 + the number of cores of this type that beat it (ties share a rank)
            if (c[j].effClass != cls || !c[j].valid) continue;
            int r = 1;
            for (int k = 0; k < n; k++) if (c[k].effClass == cls && c[k].valid && k != j &&
                (c[k].score > c[j].score + 1e-9 || (c[k].score > c[j].score - 1e-9 && c[k].sustMHz > c[j].sustMHz + 0.5))) r++;
            c[j].rank = r;
        }
    }
    sm.basis = !sm.anyValid ? BASIS_NONE : allFlat ? BASIS_FLAT : (anyClock && anyVid) ? BASIS_BOTH : anyVid ? BASIS_VID : BASIS_CLOCK;
    return sm;
}

// AMD Curve Optimizer: a starting offset in counts for each tier. Conservative on purpose: every count is about
// 3 to 5 mV and many chips go further, but only a stability test on that exact core says how far.
inline int bin_co_counts(int tier) { static const int v[4] = {-5, -10, -15, -20}; return v[tier < 0 ? 0 : tier > 3 ? 3 : tier]; }
// Intel: no per-core offset, so one global core-voltage offset (mV) set by the weakest core of the fastest type.
inline int bin_intel_mv(int weakestTier) { static const int v[4] = {-15, -30, -45, -60}; return v[weakestTier < 0 ? 0 : weakestTier > 3 ? 3 : weakestTier]; }
inline int bin_weakest_tier(const BinCore* c, int n) {
    int top = -1; for (int i = 0; i < n; i++) if (c[i].valid && c[i].effClass > top) top = c[i].effClass;
    int w = TIER_PLATINUM; bool any = false;
    for (int i = 0; i < n; i++) if (c[i].valid && c[i].effClass == top) { any = true; if (c[i].tier < w) w = c[i].tier; }
    return any ? w : TIER_BRONZE;
}
inline const wchar_t* bin_tier_name(int t) { static const wchar_t* const nm[4] = {L"Bronze", L"Silver", L"Gold", L"Platinum"}; return nm[t < 0 ? 0 : t > 3 ? 3 : t]; }
