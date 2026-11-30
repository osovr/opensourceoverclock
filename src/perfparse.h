// "Silent performance killers" gamers miss, as plain verdicts for the System health page: memory running at
// its base speed instead of its XMP/EXPO profile, Resizable BAR off, a graphics card in a narrow or slow
// PCIe link, a monitor left at 60 Hz, and a Windows power plan holding the processor's boost back. Each
// function takes what was read and fills a state (HK_*), the value shown and a note on what to do. Portable,
// so the rules are tested anywhere; the readers are in app.cpp and health_win.cpp.
#pragma once
#include "util.h"
#include "healthparse.h"

struct PkRes { int state; wchar_t value[112]; wchar_t note[420]; };
inline void pk_init(PkRes& r, int state) { r.state = state; r.value[0] = 0; r.note[0] = 0; }

// ---- memory speed
// SMBIOS memory types: 0x1A DDR4, 0x22 DDR5. rated: the modules' own top speed, conf: what they run at (MT/s).
inline bool pk_jedec_base(int type, u32 mts) {
    if (type == 0x1A) return mts == 2133 || mts == 2400 || mts == 2666 || mts == 2933 || mts == 3200;
    if (type == 0x22) return mts == 4000 || mts == 4400 || mts == 4800 || mts == 5200 || mts == 5600;
    return false;
}
// A speed written in a part number: the first four-digit run that is a plausible memory speed above conf
// (G.Skill F5-6000J3038F16GX2..., Corsair ...X5M2B6000C30, Crucial CT...: nothing). 0 if none.
inline u32 pk_part_speed(int type, const wchar_t* part, u32 conf) {
    if (!part) return 0;
    u32 lo = type == 0x22 ? 5200 : 2933, hi = type == 0x22 ? 9000 : 5200;
    for (int i = 0; part[i];) {
        if (part[i] < '0' || part[i] > '9') { i++; continue; }
        int j = i; u32 v = 0; while (part[j] >= '0' && part[j] <= '9') { v = v * 10 + (u32)(part[j] - '0'); j++; }
        if (j - i == 4 && v >= lo && v <= hi && v > conf + 200) return v;
        i = j;
    }
    return 0;
}
// Returns false when the check doesn't apply (not DDR4/DDR5, or nothing read).
inline bool pk_ram(int type, u32 rated, u32 conf, const wchar_t* part, bool sodimm, PkRes& r) {
    if ((type != 0x1A && type != 0x22) || !conf) return false;
    pk_init(r, HK_OK);
    WB v(r.value, 112); WB n(r.note, 420);
    const wchar_t* prof = type == 0x22 ? L"EXPO (AMD) or XMP (Intel)" : L"XMP (or DOCP/EOCP on AMD boards)";
    u32 hint = pk_part_speed(type, part, conf);
    if (rated > conf + 200) {
        r.state = HK_WARN;
        v.th(conf).s(L" MT/s, modules rated for ").th(rated);
        n.s(L"The memory is running slower than the modules can. In the BIOS, turn on ").s(prof).s(L" (often one switch on the first screen, or under Ai Tweaker / OC / Extreme Tweaker). Usually a free boost in frame rates and 1% lows; if the PC won't start afterwards, the BIOS falls back on its own.");
    } else if (hint && pk_jedec_base(type, conf)) {
        r.state = HK_WARN;
        v.th(conf).s(L" MT/s, the standard speed; the part number suggests ").th(hint);
        n.s(L"These look like a performance kit running at the plain standard speed. If so, turn on ").s(prof).s(L" in the BIOS.");
    } else if (pk_jedec_base(type, conf) && !sodimm) {
        r.state = HK_INFO;
        v.th(conf).s(L" MT/s, the standard speed");
        n.s(L"That's what every module supports. If these are a gaming kit sold at a higher speed, turn on ").s(prof).s(L" in the BIOS to use it. Plain modules have nothing to turn on.");
    } else {
        v.th(conf).s(L" MT/s");
        if (rated && conf >= rated) v.s(L", at its rated speed");
    }
    return true;
}

// ---- Resizable BAR / Smart Access Memory
// The largest memory window Windows gave the card (bytes), against its video memory. With the feature on,
// the window is as big as the card's memory; off, the processor sees it 256 MB at a time.
inline u64 pk_rd64(const u8* b) { u64 v = 0; for (int i = 7; i >= 0; i--) v = (v << 8) | b[i]; return v; }
// A cfgmgr32 MEM_RESOURCE: 32-byte header: count, type, allocated base (u64), allocated end (u64), flags, reserved.
inline bool pk_mem_res_bytes(const u8* b, u32 n, u64& bytes) {
    if (n < 32) return false;
    u64 base = pk_rd64(b + 8), end = pk_rd64(b + 16);
    if (end < base || (end == 0 && base == 0)) return false;
    bytes = end - base + 1; return true;
}
inline void pk_gb(WB& w, u64 bytes) {
    double g = (double)bytes / 1073741824.0;
    if (g >= 1) w.f(g, g >= 10 || g == (double)(u64)g ? 0 : 1).s(L" GB"); else w.u(bytes / 1048576).s(L" MB");
}
inline bool pk_bar(u64 vram, u64 bar, bool integrated, PkRes& r) {
    if (integrated || vram < 1536ull * 1048576 || !bar) return false;
    pk_init(r, HK_OK);
    WB v(r.value, 112), n(r.note, 420);
    if (bar >= vram - vram / 10) { v.s(L"On, a window of "); pk_gb(v, bar); }
    else if (bar <= 640ull * 1048576) {
        r.state = HK_WARN; v.s(L"Off, the processor sees "); pk_gb(v, bar); v.s(L" of the card's "); pk_gb(v, vram);
        n.s(L"Resizable BAR (called Smart Access Memory on AMD) lets the processor reach all of the card's memory at once and helps in many recent games. In the BIOS, turn on Above 4G Decoding and Re-Size BAR Support. Windows must boot in UEFI mode from a GPT drive, and older cards may need a graphics BIOS update from their maker.");
    } else { r.state = HK_INFO; v.s(L"Partly on, a window of "); pk_gb(v, bar); v.s(L" for "); pk_gb(v, vram); n.s(L"The window is smaller than the card's memory. Some cards and drivers limit it on purpose; the BIOS's Re-Size BAR setting may offer a larger size."); }
    return true;
}

// ---- PCIe link
// cur*/max*: the link right now and what the card supports. load: the card's busy percent (links drop at idle to save power).
inline bool pk_pcie(int curGen, int curW, int maxGen, int maxW, int load, PkRes& r) {
    if (curGen <= 0 || curW <= 0 || maxGen <= 0 || maxW <= 0) return false;
    pk_init(r, HK_OK);
    WB v(r.value, 112), n(r.note, 420);
    v.s(L"PCIe Gen ").u((u64)curGen).s(L" x").u((u64)curW);
    bool busy = load >= 40;
    if (curW < maxW) {
        v.s(L", card supports x").u((u64)maxW);
        if (busy) { r.state = HK_WARN; n.s(L"The card is in a narrower slot than it can use. Check it's in the top, full-length slot and seated fully; on many boards an M.2 drive or a second card shares lanes with that slot. x8 costs little for most cards, x4 or less can hurt, especially with 8 GB of video memory."); }
        else { r.state = HK_INFO; v.s(L" (idle)"); n.s(L"Cards narrow or slow their link when idle to save power. Run a game or the stress test and check again before worrying."); }
    } else if (curGen < maxGen) {
        v.s(L", card supports Gen ").u((u64)maxGen);
        if (busy) { r.state = HK_INFO; n.s(L"The slot or a BIOS setting is holding the link below the card's generation. It matters little for most games unless the card also has few lanes. A BIOS setting named PCIe Speed or Link Speed may be set to Auto/Gen 3."); }
        else v.s(L" (idle)");
    } else if (maxW <= 8) n.s(L"This card is built for x8, so that's its full link.");
    return true;
}

// ---- monitor refresh rate
inline bool pk_refresh(int curHz, int maxHz, int w, int h, PkRes& r) {
    if (curHz <= 0) return false;
    pk_init(r, HK_OK);
    WB v(r.value, 112), n(r.note, 420);
    if (w > 0 && h > 0) v.u((u64)w).c(0xD7).u((u64)h).s(L" at ");
    v.u((u64)curHz).s(L" Hz");
    if (maxHz > curHz + 5 && maxHz >= 100) v.s(L", up to ").u((u64)maxHz).s(L" Hz available");
    if (curHz <= 61 && maxHz >= 100) {
        r.state = HK_WARN;
        n.s(L"The screen can do much more than 60 Hz at this resolution but Windows is set to 60. In Settings > System > Display > Advanced display, pick the highest Hz. If it isn't listed, use a DisplayPort cable (or HDMI 2.x) and turn the refresh rate on in the monitor's own menu.");
    } else if (curHz <= 61 && maxHz > 61) { r.state = HK_INFO; n.s(L"Windows offers up to ").u((u64)maxHz).s(L" Hz here; Settings > System > Display > Advanced display switches it."); }
    else if (curHz < 100 && maxHz >= curHz * 3 / 2 && maxHz >= 120) { r.state = HK_INFO; n.s(L"The monitor can run faster than this. Settings > System > Display > Advanced display has the list."); }
    else if (curHz <= 61 && maxHz <= 61) n.s(L"This is the most the monitor offers at this resolution. A different cable or port, or a lower resolution, may unlock more if it's a high-refresh model.");
    return true;
}

// ---- power plan holding boost back (values from the plugged-in plan)
// maxState: maximum processor state %, boost: PERFBOOSTMODE (0 off, -1 unknown), freqCap: MHz cap (0 none),
// epp: energy preference 0 performance .. 100 power saving (-1 unknown), mode: Windows power mode 0 efficiency,
// 1 balanced, 2 performance (-1 unknown).
inline bool pk_power(int maxState, int boost, int freqCap, int epp, int mode, PkRes& r) {
    if (maxState < 0 && boost < 0 && epp < 0 && mode < 0 && freqCap <= 0) return false;
    pk_init(r, HK_OK);
    WB v(r.value, 112), n(r.note, 420);
    int found = 0;
    auto item = [&](const wchar_t* t) { if (found++) v.s(L", "); v.s(t); };
    wchar_t tmp[48];
    if (maxState >= 0 && maxState < 100) { WB w(tmp, 48); w.s(L"max processor state ").u((u64)maxState).c('%'); item(tmp); }
    if (boost == 0) item(L"boost off");
    if (freqCap > 0) { WB w(tmp, 48); w.s(L"clock capped at ").u((u64)freqCap).s(L" MHz"); item(tmp); }
    if (epp >= 70) item(L"leans to power saving");
    if (mode == 0) item(L"mode: Best power efficiency");
    if (!found) { v.s(L"Not holding the processor back"); return true; }
    r.state = HK_WARN;
    n.s(L"The Windows power plan limits the processor even when plugged in, which lowers boost clocks and frame rates. On the Tune tab, the processor page can restore the maximum state to 100% and turn boost on; Windows' power mode (Settings > System > Power) should be Balanced or Best performance for games.");
    return true;
}
