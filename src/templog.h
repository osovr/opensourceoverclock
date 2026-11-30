// Temperature history for the whole session: every sample of roughly the last hour, plus the full session
// summarised in time buckets (min, max, average, time near the limit) that widen as the session grows, so
// memory stays fixed however long the app runs. Pure code, no Windows calls, so it can be tested anywhere.
#pragma once
#include "util.h"

enum { TS_CPU, TS_CORE, TS_GPU, TS_N };   // series: CPU (package or laptop sensor), hottest core, graphics card
enum { TH_RAW = 3600, TH_BUCKETS = 2048, TH_SPANS = 64 };

struct ThPoint { float t, dt; float v[TS_N]; u8 ok; };          // t: seconds since the session started
struct ThBucket { float mn[TS_N], mx[TS_N], sum[TS_N], above[TS_N]; u16 n[TS_N]; };
struct ThSpan { float t0, t1; };                                  // a stress test (t1 < 0 while running)

struct TempHistory {
    ThPoint raw[TH_RAW]; int rawHead, rawN;                       // ring of the newest samples
    ThBucket b[TH_BUCKETS]; int bN; float bucketSec;              // bucket k covers [k, k+1) * bucketSec
    float warn[TS_N];                                             // "near the limit" line per series
    ThSpan span[TH_SPANS]; int spanN;
    float lastT;                                                  // time of the newest sample
    u64 samples;
};

// What a query returns for one series: up to `cap` points, already reduced to one per chart column.
struct ThPt { float t, avg, mn, mx; };
struct ThStat { bool nowOk, any; float now, hi, hiT, avg, aboveSec; };   // nowOk: a reading in the last 30 s; any: data in range

inline void th_reset(TempHistory& h) {
    mem_zero(&h, sizeof h);
    h.bucketSec = 5;
    for (int s = 0; s < TS_N; s++) h.warn[s] = 90;
}

inline const ThPoint& th_raw_at(const TempHistory& h, int k) {   // k = 0 oldest .. rawN-1 newest
    return h.raw[(h.rawHead - h.rawN + k + TH_RAW) % TH_RAW];
}

inline void th_bucket_merge(ThBucket& d, const ThBucket& a, const ThBucket& b) {
    for (int s = 0; s < TS_N; s++) {
        d.n[s] = (u16)((a.n[s] + b.n[s]) > 65535 ? 65535 : a.n[s] + b.n[s]);
        d.sum[s] = a.sum[s] + b.sum[s]; d.above[s] = a.above[s] + b.above[s];
        if (a.n[s] && b.n[s]) { d.mn[s] = a.mn[s] < b.mn[s] ? a.mn[s] : b.mn[s]; d.mx[s] = a.mx[s] > b.mx[s] ? a.mx[s] : b.mx[s]; }
        else if (a.n[s]) { d.mn[s] = a.mn[s]; d.mx[s] = a.mx[s]; }
        else { d.mn[s] = b.mn[s]; d.mx[s] = b.mx[s]; }
    }
}

// Adds one sample. v holds a temperature per series; bit s of ok says whether series s was read this time.
// dt is the time since the previous sample (counted for "time near the limit").
inline void th_add(TempHistory& h, float t, const float* v, u8 ok, float dt) {
    if (h.samples && t < h.lastT) t = h.lastT;            // the clock never runs backwards in the history
    ThPoint& p = h.raw[h.rawHead];
    p.t = t; p.dt = dt; p.ok = ok;
    for (int s = 0; s < TS_N; s++) p.v[s] = (ok >> s & 1) ? v[s] : 0;
    h.rawHead = (h.rawHead + 1) % TH_RAW; if (h.rawN < TH_RAW) h.rawN++;
    int k = (int)(t / h.bucketSec);
    while (k >= TH_BUCKETS) {                              // full: halve the resolution by merging pairs
        for (int i = 0; i < TH_BUCKETS / 2; i++) { ThBucket m; th_bucket_merge(m, h.b[2 * i], h.b[2 * i + 1]); h.b[i] = m; }
        mem_zero(&h.b[TH_BUCKETS / 2], sizeof(ThBucket) * (TH_BUCKETS / 2));
        h.bucketSec *= 2; h.bN = (h.bN + 1) / 2;
        k = (int)(t / h.bucketSec);
    }
    ThBucket& b = h.b[k];
    for (int s = 0; s < TS_N; s++) {
        if (!(ok >> s & 1)) continue;
        if (!b.n[s] || v[s] < b.mn[s]) b.mn[s] = v[s];
        if (!b.n[s] || v[s] > b.mx[s]) b.mx[s] = v[s];
        b.sum[s] += v[s]; if (b.n[s] < 65535) b.n[s]++;
        if (v[s] >= h.warn[s]) b.above[s] += dt;
    }
    if (k + 1 > h.bN) h.bN = k + 1;
    h.lastT = t; h.samples++;
}

inline void th_span_begin(TempHistory& h, float t) {
    if (h.spanN && h.span[h.spanN - 1].t1 < 0) return;
    if (h.spanN == TH_SPANS) { for (int i = 1; i < TH_SPANS; i++) h.span[i - 1] = h.span[i]; h.spanN--; }
    h.span[h.spanN].t0 = t; h.span[h.spanN].t1 = -1; h.spanN++;
}
inline void th_span_end(TempHistory& h, float t) { if (h.spanN && h.span[h.spanN - 1].t1 < 0) h.span[h.spanN - 1].t1 = t; }

// True when the raw samples reach back to t0 (or to the start of the session).
inline bool th_raw_covers(const TempHistory& h, float t0) {
    if (!h.rawN) return true;
    if (h.samples <= (u64)TH_RAW) return true;
    return th_raw_at(h, 0).t <= t0;
}

// Points of series s between t0 and t1, at most `cap` (one per chart column), with gaps left as missing
// points. Fine detail comes from the raw samples, older stretches from the buckets.
inline int th_query(const TempHistory& h, int s, float t0, float t1, ThPt* out, int cap) {
    if (cap <= 0 || t1 <= t0) return 0;
    float colW = (t1 - t0) / cap;
    int n = 0;
    auto emit = [&](float t, float sum, int cnt, float mn, float mx) {
        if (!cnt) return;
        ThPt q; q.t = t; q.avg = sum / cnt; q.mn = mn; q.mx = mx;
        if (n < cap) out[n++] = q;
    };
    if (th_raw_covers(h, t0)) {
        int col = -1; float sum = 0, mn = 0, mx = 0, tsum = 0; int cnt = 0;
        for (int k = 0; k < h.rawN; k++) {
            const ThPoint& p = th_raw_at(h, k);
            if (p.t < t0 || p.t > t1 || !(p.ok >> s & 1)) continue;
            int c = (int)((p.t - t0) / colW); if (c >= cap) c = cap - 1;
            if (c != col && cnt) { emit(tsum / cnt, sum, cnt, mn, mx); cnt = 0; sum = tsum = 0; }
            col = c;
            if (!cnt || p.v[s] < mn) mn = p.v[s];
            if (!cnt || p.v[s] > mx) mx = p.v[s];
            sum += p.v[s]; tsum += p.t; cnt++;
        }
        if (cnt) emit(tsum / cnt, sum, cnt, mn, mx);
        return n;
    }
    int k0 = (int)(t0 / h.bucketSec); if (k0 < 0) k0 = 0;
    int k1 = (int)(t1 / h.bucketSec); if (k1 >= h.bN) k1 = h.bN - 1;
    int col = -1; float sum = 0, mn = 0, mx = 0, tsum = 0; int cnt = 0;
    for (int k = k0; k <= k1; k++) {
        const ThBucket& b = h.b[k];
        if (!b.n[s]) continue;
        float tm = (k + 0.5f) * h.bucketSec;
        int c = (int)((tm - t0) / colW); if (c < 0) c = 0; if (c >= cap) c = cap - 1;
        if (c != col && cnt) { emit(tsum / cnt, sum, cnt, mn, mx); cnt = 0; sum = tsum = 0; }
        col = c;
        if (!cnt || b.mn[s] < mn) mn = b.mn[s];
        if (!cnt || b.mx[s] > mx) mx = b.mx[s];
        sum += b.sum[s]; tsum += tm * b.n[s]; cnt += b.n[s];
    }
    if (cnt) emit(tsum / cnt, sum, cnt, mn, mx);
    return n;
}

// Now, highest (and when), average and time at or above the warn line, between t0 and t1.
inline void th_stats(const TempHistory& h, int s, float t0, float t1, ThStat& st) {
    mem_zero(&st, sizeof st);
    double sum = 0; double cnt = 0;
    for (int k = h.rawN - 1; k >= 0; k--) {                // "now": the newest reading of this series
        const ThPoint& p = th_raw_at(h, k);
        if (p.ok >> s & 1) { if (h.lastT - p.t <= 30) { st.now = p.v[s]; st.nowOk = true; } break; }
    }
    bool seen = false;
    if (th_raw_covers(h, t0)) {
        for (int k = 0; k < h.rawN; k++) {
            const ThPoint& p = th_raw_at(h, k);
            if (p.t < t0 || p.t > t1 || !(p.ok >> s & 1)) continue;
            if (!seen || p.v[s] > st.hi) { st.hi = p.v[s]; st.hiT = p.t; }
            seen = true; sum += p.v[s]; cnt++;
            if (p.v[s] >= h.warn[s]) st.aboveSec += p.dt;
        }
    } else {
        int k0 = (int)(t0 / h.bucketSec); if (k0 < 0) k0 = 0;
        int k1 = (int)(t1 / h.bucketSec); if (k1 >= h.bN) k1 = h.bN - 1;
        for (int k = k0; k <= k1; k++) {
            const ThBucket& b = h.b[k];
            if (!b.n[s]) continue;
            if (!seen || b.mx[s] > st.hi) { st.hi = b.mx[s]; st.hiT = (k + 0.5f) * h.bucketSec; }
            seen = true; sum += b.sum[s]; cnt += b.n[s]; st.aboveSec += b.above[s];
        }
    }
    if (cnt > 0) st.avg = (float)(sum / cnt);
    st.any = seen;
}
