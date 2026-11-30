// CPU benchmark and before/after reports: the portable part (no Windows calls), so it can be tested on Linux.
// A run is two short measurements (one thread, then every logical processor) of a fixed amount of work, plus what the
// processor did meanwhile (clock, temperature, power). Two runs make a before/after report that can be shared as text or a web page.
#pragma once
#include "rparse.h"

enum { BENCH_KERNEL = 1, BENCH_MAX = 32, BENCH_BATCH = 40000 };   // BENCH_KERNEL changes whenever the work below changes: runs of different kernels never compare
enum { BF_THROTTLE = 1, BF_POWER = 2, BF_TEMP = 4 };   // the clock fell under load / power was read / temperature was read
enum { BL_BEFORE = 0, BL_AFTER = 1, BL_OTHER = 2 };

struct BenchRun {
    i64 when;            // seconds since 1970
    int label;           // BL_*
    char cpu[64];
    double single, multi;   // millions of loop steps per second, one thread / all threads
    double mhz, tempC, powerW;   // averages over the all-threads part (temperature: the peak)
    int threads, flags;
};

// One batch of the benchmark work: an integer hash step and a floating-point step, BENCH_BATCH times. Returns the work count.
inline u64 bench_batch(u64& x, double& a, double& b) {
    for (int i = 0; i < BENCH_BATCH; i++) {
        x ^= x << 13; x ^= x >> 7; x ^= x << 17; x *= 0x2545F4914F6CDD1Dull;
        a = a * 0.6 + b * 0.4 + 1e-3;   // grows slowly but stays finite, and never reaches the slow denormal range
        b = b * 0.6 + a * 0.4;
    }
    return BENCH_BATCH;
}

inline const char* bench_label_name(int l) { return l == BL_BEFORE ? "Before" : l == BL_AFTER ? "After" : "Other"; }

// ---- one line per run in the history file: NB<kernel>|when|label|cpu|single|multi|mhz|temp|power|threads|flags  (numbers x10)
inline void bench_clean(const char* in, char* out, int cap) {   // no separators or control characters in a text field
    int k = 0; for (; in && in[k] && k < cap - 1; k++) { unsigned char c = (unsigned char)in[k]; out[k] = (c == '|' || c < 0x20 || c == 0x7f) ? ' ' : (char)c; }
    out[k] = 0;
}
inline bool bench_line(const BenchRun& r, char* out, int cap) {
    char cpu[64]; bench_clean(r.cpu, cpu, 64);
    OB b(out, cap);
    b.s("NB").u(BENCH_KERNEL).c('|').i(r.when).c('|').u((u64)r.label).c('|').s(cpu).c('|')
     .u((u64)(r.single * 10 + 0.5)).c('|').u((u64)(r.multi * 10 + 0.5)).c('|').u((u64)(r.mhz + 0.5)).c('|')
     .u((u64)(r.tempC * 10 + 0.5)).c('|').u((u64)(r.powerW * 10 + 0.5)).c('|').u((u64)r.threads).c('|').u((u64)r.flags).c('\n');
    return !b.over;
}
inline bool bench_num(const char*& p, double& v) {   // digits up to the next '|' (or the end)
    if (*p < '0' || *p > '9') return false;
    u64 t = 0; int d = 0; while (*p >= '0' && *p <= '9') { if (++d > 15) return false; t = t * 10 + (u64)(*p++ - '0'); }
    v = (double)t; return *p == '|' || *p == 0 || *p == '\n' || *p == '\r';
}
inline bool bench_parse(const char* s, BenchRun& r) {
    if (s[0] != 'N' || s[1] != 'B') return false;
    s += 2; double v;
    if (!bench_num(s, v) || (int)v != BENCH_KERNEL || *s != '|') return false;   // another kernel's runs are not comparable: left out
    s++;
    bool neg = false; if (*s == '-') { neg = true; s++; }
    if (!bench_num(s, v) || *s != '|') return false; r.when = (i64)v * (neg ? -1 : 1); s++;
    if (!bench_num(s, v) || *s != '|' || v > 2) return false; r.label = (int)v; s++;
    int k = 0; while (*s && *s != '|' && *s != '\n' && k < 63) r.cpu[k++] = *s++;
    r.cpu[k] = 0; if (*s != '|') return false; s++;
    double f[7]; for (int i = 0; i < 7; i++) { if (!bench_num(s, f[i])) return false; if (i < 6) { if (*s != '|') return false; s++; } }
    r.single = f[0] / 10; r.multi = f[1] / 10; r.mhz = f[2]; r.tempC = f[3] / 10; r.powerW = f[4] / 10; r.threads = (int)f[5]; r.flags = (int)f[6];
    return r.multi > 0 && r.single > 0;
}

// ---- comparing two runs
struct BenchDelta { double singlePct, multiPct, mhzPct, tempDiff, powerPct, effPct; bool temp, power; };
inline double bench_pct(double from, double to) { return from > 0 ? (to - from) / from * 100.0 : 0; }
inline BenchDelta bench_compare(const BenchRun& a, const BenchRun& b) {
    BenchDelta d; d.singlePct = bench_pct(a.single, b.single); d.multiPct = bench_pct(a.multi, b.multi); d.mhzPct = bench_pct(a.mhz, b.mhz);
    d.temp = (a.flags & BF_TEMP) && (b.flags & BF_TEMP); d.tempDiff = d.temp ? b.tempC - a.tempC : 0;
    d.power = (a.flags & BF_POWER) && (b.flags & BF_POWER) && a.powerW > 0 && b.powerW > 0;
    d.powerPct = d.power ? bench_pct(a.powerW, b.powerW) : 0;
    d.effPct = d.power ? bench_pct(a.multi / a.powerW, b.multi / b.powerW) : 0;   // work per watt
    return d;
}
// Within the noise of a repeat run (a percent or two), a change is not worth calling a change.
inline const char* bench_word(double pct) { return pct > 2 ? "faster" : pct < -2 ? "slower" : "about the same"; }

// Which two runs to compare: the newest "After" with the newest "Before" older than it; else the two newest. Returns false with fewer than two.
inline bool bench_pick(const BenchRun* h, int n, int& iBefore, int& iAfter) {
    if (n < 2) return false;
    for (int i = n - 1; i >= 0; i--) if (h[i].label == BL_AFTER) {
        for (int j = i - 1; j >= 0; j--) if (h[j].label == BL_BEFORE) { iBefore = j; iAfter = i; return true; }
        break;
    }
    iBefore = n - 2; iAfter = n - 1; return true;
}

// Days since 1970 to a calendar date (the usual civil-from-days method).
inline void bench_date(i64 t, int& y, int& mo, int& d, int& hh, int& mm) {
    i64 days = t / 86400, sec = t % 86400; if (sec < 0) { sec += 86400; days--; }
    hh = (int)(sec / 3600); mm = (int)(sec % 3600 / 60);
    days += 719468; i64 era = (days >= 0 ? days : days - 146096) / 146097; i64 doe = days - era * 146097;
    i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; i64 yy = yoe + era * 400;
    i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100); i64 mp = (5 * doy + 2) / 153;
    d = (int)(doy - (153 * mp + 2) / 5 + 1); mo = (int)(mp < 10 ? mp + 3 : mp - 9); y = (int)(yy + (mo <= 2));
}
inline void bench_stamp(OB& b, i64 t) {
    int y, mo, d, hh, mm; bench_date(t, y, mo, d, hh, mm);
    b.u((u64)y).c('-'); if (mo < 10) b.c('0'); b.u((u64)mo).c('-'); if (d < 10) b.c('0'); b.u((u64)d).c(' ');
    if (hh < 10) b.c('0'); b.u((u64)hh).c(':'); if (mm < 10) b.c('0'); b.u((u64)mm).s(" UTC");
}
inline void bench_signed(OB& b, double v, int dec, const char* unit) { b.c(v >= 0 ? '+' : '-').f(v >= 0 ? v : -v, dec).s(unit); }

// ---- the shareable text (plain text with a small table, fine to paste into a forum post or chat)
inline void bench_text_run(OB& b, const char* name, const BenchRun& r) {
    b.s(name).s(" (").s(bench_label_name(r.label)).s(", "); bench_stamp(b, r.when); b.s("): all threads ").f(r.multi, 1).s(", one thread ").f(r.single, 1);
    if (r.mhz > 0) b.s(", clock ").u((u64)(r.mhz + 0.5)).s(" MHz");
    if (r.flags & BF_TEMP) b.s(", peak ").f(r.tempC, 0).s(" \xC2\xB0" "C");
    if (r.flags & BF_POWER) b.s(", ").f(r.powerW, 1).s(" W");
    if (r.flags & BF_THROTTLE) b.s(", the clock fell under load");
    b.c('\n');
}
inline void bench_change_line(OB& b, const BenchRun& a, const BenchRun& c) {
    BenchDelta d = bench_compare(a, c);
    b.s("Change from run 1 to run 2: all threads "); bench_signed(b, d.multiPct, 1, "%"); b.s(" (").s(bench_word(d.multiPct)).s("), one thread "); bench_signed(b, d.singlePct, 1, "%");
    if (d.temp) { b.s(", peak temperature "); bench_signed(b, d.tempDiff, 0, " \xC2\xB0" "C"); }
    if (d.power) { b.s(", power "); bench_signed(b, d.powerPct, 0, "%"); b.s(", work per watt "); bench_signed(b, d.effPct, 0, "%"); }
    b.c('.');
}
inline void bench_report_text(OB& b, const BenchRun& a, const BenchRun& c, const char* version) {
    b.s("OSOVR benchmark: ").s(c.cpu[0] ? c.cpu : a.cpu).s("\n\n");
    bench_text_run(b, "Run 1", a); bench_text_run(b, "Run 2", c);
    b.c('\n'); bench_change_line(b, a, c);
    b.s("\n\nScores are millions of loop steps per second in OSOVR's own CPU benchmark (")
     .u((u64)(c.threads > 0 ? c.threads : 1)).s(" threads). They compare runs of OSOVR ").s(version).s(" on the same PC; they are not the same scale as any other benchmark.\n");
}

// ---- the same as a single web page (opens in any browser, nothing to install, no scripts)
inline void bench_html_esc(OB& b, const char* t) {
    for (int i = 0; t && t[i]; i++) { char c = t[i]; if (c == '<') b.s("&lt;"); else if (c == '>') b.s("&gt;"); else if (c == '&') b.s("&amp;"); else if (c == '"') b.s("&quot;"); else b.c(c); }
}
inline void bench_html_row(OB& b, const char* label, double va, double vb, int dec, const char* unit) {
    double mx = va > vb ? va : vb; if (mx <= 0) mx = 1;
    b.s("<tr><th>").s(label).s("</th><td><div class=bar style=\"width:").f(va / mx * 100, 0).s("%\"></div>").f(va, dec).s(unit)
     .s("</td><td><div class=bar2 style=\"width:").f(vb / mx * 100, 0).s("%\"></div>").f(vb, dec).s(unit).s("</td></tr>");
}
inline void bench_report_html(OB& b, const BenchRun& a, const BenchRun& c, const char* version) {
    BenchDelta d = bench_compare(a, c);
    b.s("<!doctype html><meta charset=utf-8><title>OSOVR benchmark</title><style>body{font:15px system-ui,sans-serif;background:#0d1117;color:#e6edf3;margin:0;padding:24px;max-width:720px}"
        "h1{font-size:20px;margin:0 0 4px}p{color:#9da7b3}table{width:100%;border-collapse:collapse;margin:16px 0}th{text-align:left;font-weight:600;padding:8px 8px 8px 0;width:30%}td{padding:8px}"
        ".bar,.bar2{height:8px;border-radius:4px;margin-bottom:4px}.bar{background:#58a6ff}.bar2{background:#3fb950}.big{font-size:26px;font-weight:700;margin:12px 0}.k{color:#9da7b3;font-size:13px}</style>");
    b.s("<h1>OSOVR benchmark</h1><p>"); bench_html_esc(b, c.cpu[0] ? c.cpu : a.cpu); b.s("</p>");
    b.s("<div class=big>All threads "); bench_signed(b, d.multiPct, 1, "%"); b.s(" <span class=k>(").s(bench_word(d.multiPct)).s(")</span></div>");
    b.s("<table><tr><th></th><td>"); b.s("<b>Run 1</b> <span class=k>").s(bench_label_name(a.label)).s(", "); bench_stamp(b, a.when); b.s("</span></td><td><b>Run 2</b> <span class=k>").s(bench_label_name(c.label)).s(", "); bench_stamp(b, c.when); b.s("</span></td></tr>");
    bench_html_row(b, "All threads", a.multi, c.multi, 1, ""); bench_html_row(b, "One thread", a.single, c.single, 1, "");
    if (a.mhz > 0 && c.mhz > 0) bench_html_row(b, "Clock under load", a.mhz, c.mhz, 0, " MHz");
    if (d.temp) bench_html_row(b, "Peak temperature", a.tempC, c.tempC, 0, " &deg;C");
    if (d.power) bench_html_row(b, "Power", a.powerW, c.powerW, 1, " W");
    b.s("</table>");
    if (d.power) { b.s("<p>Work per watt "); bench_signed(b, d.effPct, 0, "%"); b.s(".</p>"); }
    if ((a.flags | c.flags) & BF_THROTTLE) b.s("<p>In at least one run the clock fell under load, so the processor was limiting itself (heat or power).</p>");
    b.s("<p class=k>Scores are millions of loop steps per second in OSOVR's own CPU benchmark. They compare runs of OSOVR ").s(version).s(" on the same PC; they are not the same scale as any other benchmark.</p>");
}
