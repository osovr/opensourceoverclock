// Long-term history: the processor's and graphics card's temperatures, load and power, kept as 5-minute averages for up to 90 days,
// so OSOVR can show the last weeks and notice a slow change (a PC that runs hotter than it used to, which usually means dust,
// dried paste or a slowing fan). Portable code, tested on Linux; hist_win.cpp reads and writes the file.
#pragma once
#include "bench.h"

enum { HIST_SECS = 300, HIST_DAYS_KEEP = 90, HIST_MAX_RECS = HIST_DAYS_KEEP * 288, HIST_MAX_DAYS = 90 };
enum { HF_CPU = 1, HF_GPU = 2, HF_LOAD = 4, HF_POWER = 8 };

struct HistRec { i64 t; float cpuAvg, cpuMax, gpuAvg, gpuMax, load, power; int flags; };

// What has been collected since the last record. Samples come about once a second.
struct HistAcc {
    i64 start; int n, nCpu, nGpu, nLoad, nPow; double cpuSum, gpuSum, loadSum, powSum; float cpuMax, gpuMax;
};
inline void hist_acc_reset(HistAcc& a, i64 now) { a = HistAcc(); a.start = now; }
inline void hist_acc_add(HistAcc& a, bool cpuOk, double cpu, bool gpuOk, double gpu, bool loadOk, double load, bool powOk, double pow) {
    a.n++;
    if (cpuOk && cpu > 0 && cpu < 130) { a.nCpu++; a.cpuSum += cpu; if (cpu > a.cpuMax) a.cpuMax = (float)cpu; }
    if (gpuOk && gpu > 0 && gpu < 130) { a.nGpu++; a.gpuSum += gpu; if (gpu > a.gpuMax) a.gpuMax = (float)gpu; }
    if (loadOk && load >= 0 && load <= 100) { a.nLoad++; a.loadSum += load; }
    if (powOk && pow > 0 && pow < 2000) { a.nPow++; a.powSum += pow; }
}
// When 5 minutes have gone by since the accumulator started, closes it into a record (true) and starts the next. Fewer than 30 samples
// (the PC slept, the app was paused) or nothing readable gives no record. The record is stamped with the middle of the span.
inline bool hist_acc_take(HistAcc& a, i64 now, HistRec& r) {
    if (now - a.start < HIST_SECS) return false;
    bool good = a.n >= 30 && (a.nCpu || a.nGpu);
    if (good) {
        r.t = a.start + (now - a.start) / 2; r.flags = 0;
        r.cpuAvg = a.nCpu ? (float)(a.cpuSum / a.nCpu) : 0; r.cpuMax = a.cpuMax; if (a.nCpu >= a.n / 2) r.flags |= HF_CPU;
        r.gpuAvg = a.nGpu ? (float)(a.gpuSum / a.nGpu) : 0; r.gpuMax = a.gpuMax; if (a.nGpu >= a.n / 2) r.flags |= HF_GPU;
        r.load = a.nLoad ? (float)(a.loadSum / a.nLoad) : 0; if (a.nLoad >= a.n / 2) r.flags |= HF_LOAD;
        r.power = a.nPow ? (float)(a.powSum / a.nPow) : 0; if (a.nPow >= a.n / 2) r.flags |= HF_POWER;
        if (!(r.flags & (HF_CPU | HF_GPU))) good = false;
    }
    hist_acc_reset(a, now);
    return good;
}

// ---- file lines: NH1|t|cpuAvg|cpuMax|gpuAvg|gpuMax|load|power|flags (values x10)
inline bool hist_line(const HistRec& r, char* out, int cap) {
    OB b(out, cap);
    b.s("NH1|").i(r.t).c('|').u((u64)(r.cpuAvg * 10 + 0.5)).c('|').u((u64)(r.cpuMax * 10 + 0.5)).c('|').u((u64)(r.gpuAvg * 10 + 0.5)).c('|').u((u64)(r.gpuMax * 10 + 0.5))
     .c('|').u((u64)(r.load * 10 + 0.5)).c('|').u((u64)(r.power * 10 + 0.5)).c('|').u((u64)r.flags).c('\n');
    return !b.over;
}
inline bool hist_parse(const char* s, HistRec& r) {
    if (s[0] != 'N' || s[1] != 'H' || s[2] != '1' || s[3] != '|') return false;
    s += 4; bool neg = false; if (*s == '-') { neg = true; s++; }
    double v; if (!bench_num(s, v) || *s != '|') return false; r.t = (i64)v * (neg ? -1 : 1); s++;
    double f[7]; for (int i = 0; i < 7; i++) { if (!bench_num(s, f[i])) return false; if (i < 6) { if (*s != '|') return false; s++; } }
    r.cpuAvg = (float)(f[0] / 10); r.cpuMax = (float)(f[1] / 10); r.gpuAvg = (float)(f[2] / 10); r.gpuMax = (float)(f[3] / 10); r.load = (float)(f[4] / 10); r.power = (float)(f[5] / 10); r.flags = (int)f[6];
    return r.t > 0 && r.flags >= 0 && r.flags < 16;
}

// ---- days
struct HistDay { i64 day; float cpuAvg, cpuMax, gpuAvg, gpuMax, load, power; int n, nCpu, nGpu; };   // day: days since 1970 (UTC)
// Rolls records (oldest first) into days, oldest first, at most `cap` of the newest. Empty days are left out.
inline int hist_days(const HistRec* r, int n, HistDay* out, int cap) {
    static HistDay all[HIST_MAX_DAYS * 3]; int dn = 0; double cs = 0, gs = 0, ls = 0, ps = 0; int nl = 0, np = 0;
    HistDay cur; cur = HistDay(); cur.day = -1;
    auto close = [&]() {
        if (cur.day >= 0 && cur.n && dn < HIST_MAX_DAYS * 3) {
            cur.cpuAvg = cur.nCpu ? (float)(cs / cur.nCpu) : 0; cur.gpuAvg = cur.nGpu ? (float)(gs / cur.nGpu) : 0; cur.load = nl ? (float)(ls / nl) : 0; cur.power = np ? (float)(ps / np) : 0;
            all[dn++] = cur;
        }
    };
    for (int i = 0; i < n; i++) {
        i64 d = r[i].t / 86400;
        if (d != cur.day) { close(); cur = HistDay(); cur.day = d; cs = gs = ls = ps = 0; nl = np = 0; }
        cur.n++;
        if (r[i].flags & HF_CPU) { cur.nCpu++; cs += r[i].cpuAvg; if (r[i].cpuMax > cur.cpuMax) cur.cpuMax = r[i].cpuMax; }
        if (r[i].flags & HF_GPU) { cur.nGpu++; gs += r[i].gpuAvg; if (r[i].gpuMax > cur.gpuMax) cur.gpuMax = r[i].gpuMax; }
        if (r[i].flags & HF_LOAD) { nl++; ls += r[i].load; }
        if (r[i].flags & HF_POWER) { np++; ps += r[i].power; }
    }
    close();
    int from = dn > cap ? dn - cap : 0, k = 0;
    for (int i = from; i < dn; i++) out[k++] = all[i];
    return k;
}

// ---- trend: is the PC running hotter (or cooler) than it used to, at a similar workload?
// Only records with a moderate load (30 to 70 percent) count, so a day of gaming and a day of browsing aren't compared; the last 7 days
// against the 21 days before them. Needs at least 24 records (two hours) in each part.
struct HistTrend { bool cpu, gpu; double cpuDiff, gpuDiff; int nRecent, nPrior; };
inline HistTrend hist_trend(const HistRec* r, int n, i64 now) {
    HistTrend t; t = HistTrend();
    double rc = 0, pc = 0, rg = 0, pg = 0; int nrc = 0, npc = 0, nrg = 0, npg = 0;
    for (int i = 0; i < n; i++) {
        if (!(r[i].flags & HF_LOAD) || r[i].load < 30 || r[i].load > 70) continue;
        i64 age = now - r[i].t; if (age < 0 || age > 28 * 86400) continue;
        bool recent = age <= 7 * 86400;
        if (r[i].flags & HF_CPU) { if (recent) { rc += r[i].cpuAvg; nrc++; } else { pc += r[i].cpuAvg; npc++; } }
        if (r[i].flags & HF_GPU) { if (recent) { rg += r[i].gpuAvg; nrg++; } else { pg += r[i].gpuAvg; npg++; } }
    }
    t.nRecent = nrc; t.nPrior = npc;
    if (nrc >= 24 && npc >= 24) { t.cpu = true; t.cpuDiff = rc / nrc - pc / npc; }
    if (nrg >= 24 && npg >= 24) { t.gpu = true; t.gpuDiff = rg / nrg - pg / npg; }
    return t;
}
inline bool hist_hotter(const HistTrend& t, double thresholdC = 4.0) { return (t.cpu && t.cpuDiff >= thresholdC) || (t.gpu && t.gpuDiff >= thresholdC); }
inline void hist_trend_text(OB& b, const HistTrend& t) {
    if (!t.cpu && !t.gpu) { b.s("Not enough history yet to compare weeks. OSOVR needs a couple of hours at moderate load in each of the last four weeks."); return; }
    auto part = [&](const char* name, double d) {
        if (d >= 4) b.s(name).s(" runs about ").f(d, 0).s(" \xC2\xB0" "C hotter than it did before, at a similar load. That is usually dust, dried thermal paste or a slowing fan.");
        else if (d <= -4) b.s(name).s(" runs about ").f(-d, 0).s(" \xC2\xB0" "C cooler than before, at a similar load.");
        else b.s(name).s(" temperature is steady compared with earlier weeks, at a similar load.");
    };
    if (t.cpu) part("The processor", t.cpuDiff);
    if (t.cpu && t.gpu) b.c(' ');
    if (t.gpu) part("The graphics card", t.gpuDiff);
}
