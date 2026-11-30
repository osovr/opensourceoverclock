// "Why is my PC slow?": turns a handful of live readings into a ranked list of plain-language causes. Portable, so the rules
// are tested anywhere; app.cpp gathers the readings (Health tab) and shows the result.
#pragma once
#include "util.h"

struct SlowIn {
    bool cpuOk; double cpuLoad, clockPct;               // total load %, average clock as % of the processor's top clock (0 unknown)
    bool tempOk; double cpuTemp, tempWarn;
    bool memOk; u32 memPct;
    bool spaceOk; double spacePct;
    bool diskOk; double diskBusy, diskRespMs;
    bool gpuOk; u32 gpuLoad, gpuTemp, gpuWarn;
    bool onBattery, batterySaver;
    wchar_t topName[40]; double topCpu; wchar_t memName[40]; double memMB;   // busiest program by processor (percent of the whole CPU) and by memory
    bool trendHotter; double trendDiff;
    int healthBad;                                       // System health checks at Problem level
};
enum { SLOW_MAX = 6 };
struct SlowFinding { int score; wchar_t title[72]; wchar_t text[380]; };
struct SlowOut { int n; SlowFinding f[SLOW_MAX]; wchar_t head[200]; bool busy; };

inline void slow_add(SlowOut& o, int score, const wchar_t* title, const wchar_t* text) {
    int at = o.n; if (at >= SLOW_MAX) { if (score <= o.f[SLOW_MAX - 1].score) return; at = SLOW_MAX - 1; } else o.n++;
    while (at > 0 && o.f[at - 1].score < score) { o.f[at] = o.f[at - 1]; at--; }
    o.f[at].score = score; wcopy(o.f[at].title, 72, title); wcopy(o.f[at].text, 380, text);
}
inline void slow_diagnose(const SlowIn& in, SlowOut& o) {
    o.n = 0; o.head[0] = 0;
    bool throttled = in.tempOk && in.cpuOk && in.cpuTemp >= in.tempWarn && in.clockPct > 0 && in.clockPct < 85 && in.cpuLoad > 40;
    o.busy = (in.cpuOk && in.cpuLoad >= 50) || (in.diskOk && in.diskBusy >= 50) || (in.gpuOk && in.gpuLoad >= 60);
    wchar_t b[380];
    if (throttled) { WB w(b, 380); w.s(L"The processor is at ").u((u64)(in.cpuTemp + 0.5)).s(L" \x00B0" L"C and running at only ").u((u64)(in.clockPct + 0.5)).s(L"% of its top speed to cool down. Clean the fans and vents, check the cooler is seated, and consider a lower power limit on the Tune tab."); slow_add(o, 95, L"The processor is overheating and slowing itself", b); }
    else if (in.tempOk && in.cpuTemp >= in.tempWarn) { WB w(b, 380); w.s(L"At ").u((u64)(in.cpuTemp + 0.5)).s(L" \x00B0" L"C it is close to its limit. It isn't slowing down yet, but under a longer load it will."); slow_add(o, 60, L"The processor is running hot", b); }
    if (in.memOk && in.memPct >= 80) {
        WB w(b, 380); w.s(L"Memory is ").u((u64)in.memPct).s(L"% full, so Windows has to push data to the drive, which feels like freezing.");
        if (in.memName[0]) w.s(L" The biggest user is ").s(in.memName).s(L" at ").u((u64)(in.memMB + 0.5)).s(L" MB.");
        w.s(L" Close programs you aren't using, or add memory.");
        slow_add(o, in.memPct >= 90 ? 90 : 55, in.memPct >= 90 ? L"Memory is almost full" : L"Memory is getting full", b);
    }
    if (in.diskOk && (in.diskBusy >= 90 || in.diskRespMs >= 50)) {
        WB w(b, 380); w.s(L"A drive is ").u((u64)(in.diskBusy + 0.5)).s(L"% busy and takes ").f(in.diskRespMs, 0).s(L" ms to answer. Programs wait on it. A scan, an update or a backup is often the cause, or the drive is a slow hard disk.");
        slow_add(o, 85, L"The drive is the bottleneck", b);
    }
    if (in.spaceOk && in.spacePct < 10) {
        WB w(b, 380); w.s(L"The Windows drive has ").u((u64)(in.spacePct + 0.5)).s(L"% free. Below about 10%, updates, the page file and SSD speed all suffer. Free up space.");
        slow_add(o, in.spacePct < 5 ? 85 : 70, L"The Windows drive is nearly full", b);
    }
    if (in.cpuOk && in.cpuLoad >= 85) {
        WB w(b, 380);
        if (in.topName[0] && in.topCpu >= 35) { w.s(in.topName).s(L" is using ").u((u64)(in.topCpu + 0.5)).s(L"% of the processor on its own. If you didn't start it, check what it is; ending it will free the PC up."); slow_add(o, 88, L"One program is using the processor", b); }
        else { w.s(L"The processor is ").u((u64)(in.cpuLoad + 0.5)).s(L"% busy across many programs. Look at the Apps list on the phone page, or Task Manager, for what you can close."); slow_add(o, 60, L"The processor is fully busy", b); }
    }
    if (in.cpuOk && in.clockPct > 0 && in.clockPct < 60 && in.cpuLoad > 50 && !throttled) {
        WB w(b, 380); w.s(L"The processor is working hard but only runs at ").u((u64)(in.clockPct + 0.5)).s(L"% of its top speed, and it isn't hot. ");
        if (in.batterySaver) w.s(L"Battery saver is on, which caps speed. Turn it off (or plug in).");
        else if (in.onBattery) w.s(L"It is on battery, which lowers speed. Plug in and pick Best performance in Windows' power mode.");
        else w.s(L"Windows' power plan or a low power limit is holding it back. Check Windows' power mode, and the limits on the Tune tab.");
        slow_add(o, in.batterySaver ? 80 : 75, L"Something is limiting the processor's speed", b);
    }
    if (in.gpuOk && in.gpuTemp >= in.gpuWarn && in.gpuWarn > 0) { WB w(b, 380); w.s(L"The graphics card is at ").u(in.gpuTemp).s(L" \x00B0" L"C, near where it slows itself. Check case airflow and its fan curve."); slow_add(o, 65, L"The graphics card is running hot", b); }
    else if (in.gpuOk && in.gpuLoad >= 95 && in.cpuOk && in.cpuLoad < 70) { WB w(b, 380); w.s(L"The graphics card is ").u(in.gpuLoad).s(L"% busy and the processor isn't, so the card sets the frame rate. Lower the graphics settings or resolution for more speed."); slow_add(o, 30, L"The graphics card is the limit", b); }
    if (in.trendHotter) { WB w(b, 380); w.s(L"Compared with the last few weeks it runs about ").u((u64)(in.trendDiff + 0.5)).s(L" \x00B0" L"C hotter at the same load. That usually means dust or dried thermal paste, and slowdowns will follow."); slow_add(o, 50, L"This PC is running hotter than it used to", b); }
    if (in.healthBad > 0) { WB w(b, 380); w.u((u64)in.healthBad).s(in.healthBad == 1 ? L" check on the System health page is at Problem level (crashes, failing drive, driver or update trouble). Those can make a PC feel slow or unstable." : L" checks on the System health page are at Problem level (crashes, failing drive, driver or update trouble). Those can make a PC feel slow or unstable."); slow_add(o, 45, L"System health found problems", b); }
    WB h(o.head, 200);
    if (o.n) h.s(L"Most likely: ").s(o.f[0].title).c('.');
    else if (!o.busy) h.s(L"Nothing is holding this PC back right now, and it is idle. If it is slow only at certain moments, run this again while it is slow.");
    else h.s(L"Nothing is holding this PC back right now.");
}
