// One-click tuner: the decisions, kept free of Windows calls so they are tested on Linux.
// A tune is a ladder of "rungs". Rung 0 is how the PC is now; each later rung changes the setting one step further. Every rung is run
// under load and measured, and the tuner stops at the first rung that fails, then keeps the best one that held up.
#pragma once

enum { AT_FASTER = 0, AT_COOLER = 1 };                       // what the processor tune is for
enum { AT_OK = 0, AT_BAD_ERR, AT_BAD_HOT, AT_BAD_DRIVER };   // how a rung went: held up, calculation errors, too hot, the driver stopped answering
enum { AT_MAX = 16 };

struct AtRung { double score; double tempC; double watts; bool tempOk, wattsOk; int bad; };   // score: sustained work done per second

// Intel power limits, in watts (the same value for the long-term and the boost limit).
// Faster: the original, then 115, 130 and 150 percent of it, never past `topW`. Cooler: the original, then 85, 70 and 55 percent, never under 15 W.
// Rungs that would repeat the one before are dropped. Returns the number of rungs.
inline int at_pl_ladder(int goal, int origW, int topW, int* out) {
    static const int up[4] = {100, 115, 130, 150}, dn[4] = {100, 85, 70, 55};
    int n = 0;
    for (int k = 0; k < 4; k++) {
        int w = origW * (goal == AT_FASTER ? up[k] : dn[k]) / 100;
        if (goal == AT_FASTER && w > topW) w = topW;
        if (goal == AT_COOLER && w < 15) w = 15;
        if (n && w == out[n - 1]) continue;
        if (goal == AT_FASTER && n && w < out[n - 1]) continue;
        if (goal == AT_COOLER && n && w > out[n - 1]) continue;
        out[n++] = w;
    }
    return n;
}
// Windows power-plan rungs, for processors whose limits can't be changed from here: boost mode (0 off, 1 on, 2 aggressive) and energy preference (0 fastest, 100 saves power).
// Packed as boost * 1000 + energy. Rung 0 is left as it is, so it carries no value.
inline int at_plan_rung(int goal, int k, int curBoost, int curEpp) {
    if (k == 0) return curBoost * 1000 + curEpp;
    if (goal == AT_FASTER) return k == 1 ? 2 * 1000 + (curEpp < 25 ? curEpp : 25) : 2 * 1000 + 0;
    return k == 1 ? (curBoost > 1 ? 1 : curBoost) * 1000 + (curEpp > 70 ? curEpp : 70) : (curBoost > 1 ? 1 : curBoost) * 1000 + 100;
}

// After rung n-1 was measured: run another rung?
inline bool at_continue(int goal, const AtRung* r, int n) {
    if (n < 1 || n >= AT_MAX) return false;
    if (r[n - 1].bad != AT_OK) return false;
    if (goal == AT_FASTER) {   // stop when a step buys under 2% more
        if (n >= 2 && r[n - 1].score < r[n - 2].score * 1.02) return false;
        return true;
    }
    return r[0].score <= 0 || r[n - 1].score >= r[0].score * 0.90;   // cooler: stop once it costs more than a tenth of the speed
}
// The rung to keep, out of n measured ones.
inline int at_choose(int goal, const AtRung* r, int n) {
    int pick = 0;
    for (int i = 1; i < n; i++) {
        if (r[i].bad != AT_OK) break;
        if (goal == AT_FASTER) { if (r[i].score < r[pick].score * 1.02) break; pick = i; }
        else { if (r[0].score > 0 && r[i].score < r[0].score * 0.93) break; pick = i; }   // cooler: the lowest rung that still keeps 93% of the speed
    }
    return pick;
}
// Percent change in speed from rung 0 to rung i.
inline double at_gain_pct(const AtRung* r, int i) { return r[0].score > 0 ? (r[i].score / r[0].score - 1.0) * 100.0 : 0.0; }

// Graphics card offsets. Rungs above `start`, `step` apart, up to and including `hi`. Returns the count (rung 0 is `start` itself).
inline int at_gpu_ladder(int start, int hi, int step, int* out) {
    int n = 0; out[n++] = start;
    for (int v = start + step; v <= hi && n < AT_MAX; v += step) out[n++] = v;
    return n;
}
// The offset to keep after rungs up to `lastPass` held: one step back from the last that held, because a game can be less forgiving than the test.
inline int at_gpu_pick(int lastPass) { return lastPass >= 1 ? lastPass - 1 : 0; }
