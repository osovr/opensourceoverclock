// A BIOS tuning guide for Ryzen DDR5, from the live timings (dramparse.h). It never changes anything: it says which numbers
// look loose, what a sensible target is, and how to check that a change held. Portable, so the rules are tested anywhere.
// Thresholds are rules of thumb from common Ryzen 7000 / 9000 memory tuning practice, not measurements of this PC.
#pragma once
#include "dramparse.h"

enum { MG_GOOD, MG_INFO, MG_TUNE };
enum { MG_MAX = 6 };
struct MgTip { int level; wchar_t title[56]; wchar_t text[330]; };
struct MgOut { int n; MgTip t[MG_MAX]; };

inline void mg_add(MgOut& o, int level, const wchar_t* title, const wchar_t* text) {
    if (o.n >= MG_MAX) return;
    o.t[o.n].level = level; wcopy(o.t[o.n].title, 56, title); wcopy(o.t[o.n].text, 330, text); o.n++;
}
inline void mg_advise(const DramTimings& t, MgOut& o) {
    o.n = 0;
    if (!t.valid || t.dataRate < 3200) return;
    double clNs = dram_ns(t.cl, t.dataRate), rfcNs = dram_ns(t.rfc1, t.dataRate), refiNs = dram_ns(t.refi, t.dataRate);
    wchar_t b[330];
    // speed
    if (t.dataRate < 5200) { WB w(b, 330); w.th((u64)t.dataRate).s(L" MT/s is the JEDEC base speed. If the modules are rated higher, turn on EXPO or XMP in the BIOS first; nothing below matters as much."); mg_add(o, MG_TUNE, L"Memory is running at base speed", b); }
    else if (t.dataRate >= 5600 && t.dataRate <= 6400) { WB w(b, 330); w.th((u64)t.dataRate).s(L" MT/s is in the range where Ryzen 7000 and 9000 usually keep the memory controller in step with the memory, which is the efficient choice."); mg_add(o, MG_GOOD, L"Speed is in the sweet spot", b); }
    else if (t.dataRate > 6400) { WB w(b, 330); w.th((u64)t.dataRate).s(L" MT/s usually makes the memory controller run at half the memory clock on Ryzen, which can add latency; benchmark it against 6000 to 6400 before keeping it."); mg_add(o, MG_INFO, L"Very high speed", b); }
    // first-word latency
    if (clNs > 14.0) { WB w(b, 330); w.s(L"CL ").u((u64)t.cl).s(L" is ").f(clNs, 1).s(L" ns. Kits at this speed often run a lower CL (around 30 at 6000 MT/s, about 10 ns) from their EXPO/XMP profile, or by hand with a little extra voltage."); mg_add(o, MG_TUNE, L"Primary latency is loose", b); }
    else if (clNs <= 10.5) { WB w(b, 330); w.s(L"CL ").u((u64)t.cl).s(L" is ").f(clNs, 1).s(L" ns, which is already tight; there is little left to gain."); mg_add(o, MG_GOOD, L"Primary latency is tight", b); }
    // refresh: the biggest easy gain
    if (rfcNs > 260) { WB w(b, 330); w.s(L"tRFC is ").f(rfcNs, 0).s(L" ns. That is the safe JEDEC value for large chips; many kits hold 200 to 240 ns, which recovers bandwidth. Lower it a step at a time and run the memory stability test."); mg_add(o, MG_TUNE, L"Refresh time (tRFC) is long", b); }
    if (refiNs > 0 && refiNs < 5000) { WB w(b, 330); w.s(L"tREFI is ").f(refiNs / 1000.0, 1).s(L" us, close to the 3.9 us default. Raising it (to 2 to 4 times that) cuts refresh overhead for a free speed-up, but heat makes memory need refreshing more, so test warm and keep it modest."); mg_add(o, MG_TUNE, L"Refresh interval (tREFI) is at the default", b); }
    if (!t.gdm && !t.cmd2t) { mg_add(o, MG_GOOD, L"1T command rate", L"The command rate is 1T without gear-down, the fastest setting. It needs stable training, so keep it only if the memory test passes."); }
    if (o.n == 0) mg_add(o, MG_INFO, L"Nothing obvious to change", L"The timings look reasonable for this speed. Gains from here come from the secondary timings (tFAW, tRRD, tWR, tRTP and the read and write turnarounds) in small steps.");
}
