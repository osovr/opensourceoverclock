// Handheld mode, the portable parts: recognising a Windows handheld (ROG Ally, Legion Go, Steam Deck running
// Windows and the like) from what the firmware says it is, and turning the battery's readings into a steady
// wattage and a time-remaining estimate. The battery's own rate jumps around from one reading to the next, so
// the estimator smooths it; tested anywhere.
#pragma once
#include "util.h"

// ---- is this machine a handheld? (firmware system / board names)
inline bool hh_known_handheld(const wchar_t* sysMfr, const wchar_t* sysProduct, const wchar_t* boardMfr, const wchar_t* boardProduct) {
    const wchar_t* f[4] = {sysMfr, sysProduct, boardMfr, boardProduct};
    // product names and model codes: ROG Ally (RC71L, RC72LA, "ROG Ally X"), Legion Go (83E1, 83L3, 83N0, 83N1),
    // Steam Deck (Jupiter = LCD, Galileo = OLED), MSI Claw, AYANEO, GPD Win, OneXPlayer, AOKZOE.
    static const wchar_t* const names[] = {
        L"ROG Ally", L"RC71", L"RC72", L"Legion Go", L"83E1", L"83L3", L"83N0", L"83N1", L"Steam Deck", L"Jupiter", L"Galileo",
        L"Claw A1M", L"Claw 8", L"MSI Claw", L"AYANEO", L"AYA NEO", L"GPD WIN", L"ONEXPLAYER", L"ONE-NETBOOK", L"AOKZOE", L"Zotac Zone"};
    for (int i = 0; i < 4; i++) {
        if (!f[i] || !f[i][0]) continue;
        for (const wchar_t* n : names) if (wfind_ci(f[i], n)) {
            // "Jupiter" and "Galileo" are common words: only count them on a Valve machine
            if ((weq(n, L"Jupiter") || weq(n, L"Galileo"))) {
                bool valve = false;
                for (int k = 0; k < 4; k++) if (f[k] && wfind_ci(f[k], L"Valve")) valve = true;
                if (!valve) continue;
            }
            return true;
        }
    }
    return false;
}

// ---- the battery estimator
struct HhEst {
    bool init;
    int state;              // 0 unknown, 1 discharging, 2 charging, 3 full / on AC and idle
    double mW;              // smoothed power, always >= 0: what's leaving the battery or going into it
    u64 lastMs;
    // results
    bool haveW;             // watts are known
    int pct;                // 0..100, -1 unknown
    int leftMin;            // minutes of battery left while discharging, -1 unknown
    int fullMin;            // minutes to a full charge while charging, -1 unknown
};
// One reading. rateOk/rateMW: the battery's rate (+ charging, - discharging, mW); nowMWh/fullMWh: its charge and
// capacity (0 when unknown or relative); winPct: Windows' percent (-1 unknown); winSecs: Windows' own time left
// (-1 unknown); charging/ac: from Windows' power status.
inline void hh_step(HhEst& e, bool rateOk, int rateMW, u32 nowMWh, u32 fullMWh, int winPct, int winSecs, bool charging, bool ac, u64 nowMs) {
    int st = charging ? 2 : ac ? 3 : 1;
    // a rate with the wrong sign for what Windows says is noise (the rate lags a plug-in by a moment)
    if (rateOk) {
        if (st == 1 && rateMW > 0) rateMW = 0;
        if (st == 2 && rateMW < 0) rateMW = 0;
    }
    double inst = rateOk ? (double)(rateMW < 0 ? -rateMW : rateMW) : 0;
    if (!e.init || st != e.state || nowMs < e.lastMs) { e.mW = inst; e.init = true; }
    else {
        double dt = (double)(nowMs - e.lastMs) / 1000.0; if (dt > 60) dt = 60;
        const double tau = 20.0;                    // seconds: slow enough to ignore a spike, quick enough to follow a game starting
        double a = dt / (dt + tau);
        e.mW += (inst - e.mW) * a;
    }
    e.state = st; e.lastMs = nowMs;
    e.haveW = rateOk;
    e.pct = -1;
    if (fullMWh > 0 && nowMWh <= fullMWh * 2u) { u64 p = ((u64)nowMWh * 100 + fullMWh / 2) / fullMWh; e.pct = p > 100 ? 100 : (int)p; }
    else if (winPct >= 0 && winPct <= 100) e.pct = winPct;
    e.leftMin = -1; e.fullMin = -1;
    if (st == 1) {
        if (nowMWh > 0 && e.mW >= 500) {            // under half a watt is too small to divide by
            double m = (double)nowMWh * 60.0 / e.mW;
            e.leftMin = m > 99 * 60 ? 99 * 60 : (int)(m + 0.5);
        } else if (winSecs > 0 && winSecs < 0x7FFFFFF) e.leftMin = (winSecs + 30) / 60;
    } else if (st == 2) {
        if (fullMWh > nowMWh && e.mW >= 500) {
            double m = (double)(fullMWh - nowMWh) * 60.0 / e.mW;
            e.fullMin = m > 48 * 60 ? 48 * 60 : (int)(m + 0.5);
        } else if (fullMWh && nowMWh >= fullMWh) e.fullMin = 0;
    }
}
// "2h 10m", "45m", "<1m"; compact "2:10" for the overlay.
inline void hh_time(WB& w, int mins, bool compact) {
    if (mins < 0) { w.s(L"\x2014"); return; }
    if (compact) { if (mins >= 60) w.u((u64)(mins / 60)).c(':').c((wchar_t)('0' + (mins % 60) / 10)).c((wchar_t)('0' + mins % 10)); else w.u((u64)mins).c('m'); return; }
    if (mins < 1) { w.s(L"<1m"); return; }
    if (mins >= 60) w.u((u64)(mins / 60)).s(L"h ").u((u64)(mins % 60)).c('m'); else w.u((u64)mins).c('m');
}
// Watts for people: 9.4 W
inline void hh_watts(WB& w, double mW) { w.f(mW / 1000.0, mW < 99500 ? 1 : 0).s(L" W"); }
