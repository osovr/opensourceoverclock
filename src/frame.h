// Frame-time analysis for games: average frame rate, 1% and 0.1% lows, stutters, and a per-game history, from the frame
// lengths OSOVR already reads from Windows' graphics events (fps.h). Portable, so the maths is tested anywhere.
// "1% low" here is the frame rate of the slowest 1% of frames (their average length), the number most reviewers quote.
#pragma once
#include "util.h"
#include "rparse.h"

enum { FT_BUCKETS = 1000 };   // 0.1 ms buckets up to 100 ms, then one overflow bucket (each keeps the exact sum of its frame lengths)
struct FrameAcc {
    u64 hist[FT_BUCKETS + 1]; double sum[FT_BUCKETS + 1]; u64 frames; double totalMs, maxMs, ema; int stutters; double worstMs;
};
inline void frame_reset(FrameAcc& a) { a = FrameAcc(); }
inline void frame_add(FrameAcc& a, double ms) {
    if (!(ms > 0.05) || ms > 5000) return;   // a gap (alt-tab, loading, a pause) isn't a frame
    int b = (int)(ms * 10.0); if (b >= FT_BUCKETS) b = FT_BUCKETS;
    a.hist[b]++; a.sum[b] += ms; a.frames++; a.totalMs += ms; if (ms > a.maxMs) a.maxMs = ms;
    if (a.frames <= 30) a.ema = a.ema ? a.ema * 0.9 + ms * 0.1 : ms;
    else {
        if (ms > 2.5 * a.ema && ms > 25.0) { a.stutters++; if (ms > a.worstMs) a.worstMs = ms; }
        a.ema = a.ema * 0.95 + ms * 0.05;
    }
}
struct FrameStats { bool ok; double avgFps, low1, low01, p99Ms, worstMs; int stutters; u64 frames; double secs; };
// Mean length of the slowest `frac` of frames, in ms.
inline double frame_slowest_mean(const FrameAcc& a, double frac) {
    u64 want = (u64)(a.frames * frac + 0.5); if (want < 1) want = 1;
    u64 got = 0; double sum = 0;
    for (int b = FT_BUCKETS; b >= 0 && got < want; b--) {
        u64 c = a.hist[b]; if (!c) continue;
        u64 take = c < want - got ? c : want - got;
        double mid = a.sum[b] / (double)c;
        sum += mid * (double)take; got += take;
    }
    return got ? sum / (double)got : 0;
}
inline FrameStats frame_stats(const FrameAcc& a) {
    FrameStats s; mem_zero(&s, sizeof s);
    if (a.frames < 100 || a.totalMs <= 0) return s;
    s.ok = true; s.frames = a.frames; s.secs = a.totalMs / 1000.0; s.avgFps = (double)a.frames * 1000.0 / a.totalMs;
    double m1 = frame_slowest_mean(a, 0.01), m01 = frame_slowest_mean(a, 0.001);
    s.low1 = m1 > 0 ? 1000.0 / m1 : 0; s.low01 = m01 > 0 ? 1000.0 / m01 : 0;
    u64 want = (u64)(a.frames * 0.01 + 0.5); if (want < 1) want = 1; u64 got = 0; s.p99Ms = 0;   // the length the slowest 1% start at
    for (int b = FT_BUCKETS; b >= 0; b--) { got += a.hist[b]; if (got >= want) { s.p99Ms = b == FT_BUCKETS ? a.maxMs : (b + 0.5) / 10.0; break; } }
    s.stutters = a.stutters; s.worstMs = a.worstMs > 0 ? a.worstMs : a.maxMs;
    return s;
}
// ---- the per-game history (one line per session): NF1|time|program|seconds|frames|avg*10|low1*10|low01*10|stutters|worst*10
struct FrameRec { i64 t; char name[40]; double secs; u64 frames; double avgFps, low1, low01; int stutters; double worstMs; };
inline void frame_name(char* out, const char* in) {   // letters, digits and . _ - only, so the line stays parseable
    int k = 0; for (int i = 0; in[i] && k < 39; i++) { char c = in[i]; out[k++] = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' ? c : '_'; }
    out[k] = 0;
}
inline bool frame_line(const FrameRec& r, char* out, int cap) {
    OB b(out, cap);
    b.s("NF1|").i(r.t).c('|').s(r.name).c('|').u((u64)(r.secs + 0.5)).c('|').u(r.frames).c('|').u((u64)(r.avgFps * 10 + 0.5)).c('|').u((u64)(r.low1 * 10 + 0.5))
     .c('|').u((u64)(r.low01 * 10 + 0.5)).c('|').u((u64)r.stutters).c('|').u((u64)(r.worstMs * 10 + 0.5)).c('\n');
    return !b.over;
}
inline bool frame_num(const char*& s, double& v) { v = 0; if (*s < '0' || *s > '9') return false; while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); s++; } return true; }
inline bool frame_parse(const char* s, FrameRec& r) {
    if (s[0] != 'N' || s[1] != 'F' || s[2] != '1' || s[3] != '|') return false;
    s += 4; double v;
    if (!frame_num(s, v) || *s != '|') return false; r.t = (i64)v; s++;
    int k = 0; while (*s && *s != '|' && k < 39) r.name[k++] = *s++; r.name[k] = 0; if (*s != '|' || !k) return false; s++;
    double f[7]; for (int i = 0; i < 7; i++) { if (!frame_num(s, f[i])) return false; if (i < 6) { if (*s != '|') return false; s++; } }
    r.secs = f[0]; r.frames = (u64)f[1]; r.avgFps = f[2] / 10; r.low1 = f[3] / 10; r.low01 = f[4] / 10; r.stutters = (int)f[5]; r.worstMs = f[6] / 10;
    return r.t > 0;
}
// Compares a session with the previous one of the same program (newest last in recs). Returns false if there is none.
inline bool frame_prev(const FrameRec* recs, int n, int idx, int& prev) {
    for (int i = idx - 1; i >= 0; i--) { int a = 0; while (recs[i].name[a] && recs[i].name[a] == recs[idx].name[a]) a++; if (!recs[i].name[a] && !recs[idx].name[a]) { prev = i; return true; } }
    (void)n; return false;
}
inline void frame_compare_text(OB& o, const FrameRec& now, const FrameRec& was) {
    if (was.low1 <= 0 || was.avgFps <= 0) return;
    double dl = (now.low1 - was.low1) * 100.0 / was.low1, da = (now.avgFps - was.avgFps) * 100.0 / was.avgFps;
    o.s("Against your previous session of this program: 1% lows ");
    if (dl > -3 && dl < 3) o.s("about the same"); else { o.s(dl > 0 ? "up " : "down ").f(dl > 0 ? dl : -dl, 0).s("%"); }
    o.s(", average ");
    if (da > -3 && da < 3) o.s("about the same"); else { o.s(da > 0 ? "up " : "down ").f(da > 0 ? da : -da, 0).s("%"); }
    o.s(".");
}
// The plain-language reading of one session.
inline void frame_text(OB& o, const FrameStats& s) {
    o.f(s.avgFps, 0).s(" fps average, ").f(s.low1, 0).s(" fps 1% lows, ").f(s.low01, 0).s(" fps 0.1% lows");
    double ratio = s.avgFps > 0 ? s.low1 / s.avgFps : 0;
    if (ratio >= 0.75) o.s(". Smooth: the slowest frames are close to the average.");
    else if (ratio >= 0.5) o.s(". Mostly smooth, with some uneven frames.");
    else o.s(". Uneven: the slowest frames are far below the average, which feels like stutter.");
    if (s.stutters > 0) o.s(" ").u((u64)s.stutters).s(s.stutters == 1 ? " stutter" : " stutters").s(" (a frame at least 2.5 times the usual length), the worst ").f(s.worstMs, 0).s(" ms.");
}
