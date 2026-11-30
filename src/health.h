// System health: what Windows records about stability (crashes, unexpected restarts, hardware errors,
// failed updates), devices with driver problems, the battery's wear, Windows Security's status and pending
// restarts. Read on one background thread (health_win.cpp); decoding and scoring are in healthparse.h.
// The System health tab combines these with what the other tabs already read (temperatures, drives, memory).
#pragma once
#include "util.h"

enum { HS_STARTING, HS_OK, HS_FAILED };

// Windows event log findings. System log, last 30 days; application crashes and hangs, last 7 days;
// installed updates, last 90 days.
enum { EV_UNEXPECTED, EV_BSOD, EV_WHEA_FATAL, EV_WHEA_CORR, EV_GPU_RESET, EV_DISK, EV_SERVICE, EV_UPDATE_FAIL,
       EV_UPDATE_OK, EV_APP_CRASH, EV_APP_HANG, EV_COUNT };
enum { HE_MAX = 500 };                       // counting stops here
struct HEvent {
    bool ok;                                 // the log could be read
    int count;                               // events in the window (HE_MAX means at least that many)
    u64 lastSec;                             // newest one: seconds since 1601-01-01 UTC, 0 if none
    wchar_t detail[96];                      // what the newest one says, in short
};

struct HDevice { wchar_t name[80]; wchar_t cls[32]; int code; };   // code: Device Manager problem code

struct HBattery {
    int count;                               // system batteries present (0 on a desktop)
    wchar_t name[48], maker[48], serial[32], chem[24];
    u32 designMWh, fullMWh, nowMWh;          // summed over every battery
    bool relative;                           // capacities are relative units, not mWh
    int cycles;                              // charge cycles, -1 unknown
    int mfgYear, mfgMonth, mfgDay;           // 0 unknown
    bool tempOk; int tempC10;                // tenths of a degree
    u32 powerState;                          // BATTERY_* flags: 1 on AC, 2 discharging, 4 charging, 8 critical
    bool rateOk; int rateMW;                 // + charging, - discharging
    bool voltOk; u32 voltMV;
};

// Gaming checks' raw readings: the biggest memory window Windows gave each display adapter (Resizable BAR), and
// each active monitor's refresh rate against the most its mode offers.
struct HGpuBar { u32 ven, dev; u64 bytes; };
struct HDisplay { wchar_t name[24]; int w, h, curHz, maxHz; bool primary; };

struct HProduct { wchar_t name[64]; int state; int sig; };   // state: 0 on, 1 off, 2 snoozed, 3 expired; sig: 1 up to date, 0 out of date, -1 n/a
struct HSecurity {
    bool ok;                                 // Windows Security Center answered
    int fw, av, au, uac;                     // provider health: 0 good, 1 not monitored, 2 poor, 3 snoozed, -1 unknown
    HProduct avp[4]; int avN;
    HProduct fwp[4]; int fwN;
};

struct HealthInfo {
    int state; u64 seq;
    u64 nowSec;                              // when the event log was read (seconds since 1601, UTC)
    HEvent ev[EV_COUNT]; bool evOk;
    wchar_t topApp[64]; int topAppN;         // the app that crashed most in the last 7 days
    HDevice dev[16]; int devN, devProblems, devDisabled, devHidden, devTotal;   // devHidden: problems on devices Device Manager hides
    HBattery bat;
    HGpuBar gpuBar[4]; int gpuBarN;
    HDisplay disp[6]; int dispN;
    HSecurity sec;
    bool rebootUpdates, rebootFiles;         // a restart finishes installing updates / a program's setup
    u64 readTick;                            // GetTickCount64 of the last full read
};

// UI thread. want: keep reading while the tab is open (starts the worker the first time).
void health_poll(bool want);
// Copies the latest results into out when they're newer than out.seq. Returns true if it copied.
bool health_get(HealthInfo& out);
// Read everything again now (the tab's Check again button).
void health_refresh();
void health_stop();
// Windows' processor clock limit right now (thermal throttling), as a percent of the rated clock.
// Returns false when Windows doesn't report it.
bool health_cpu_limit(int& pct);
// The battery's charge, capacity and rate right now (UI thread; a few device queries, so call it every few
// seconds at most). Returns false on a machine without a battery.
bool health_battery_live(HBattery& out);
// Current time as seconds since 1601-01-01 UTC.
u64 health_now_sec();
// The newest blue screen (EV_BSOD) or unexpected restart (EV_UNEXPECTED) in the last days, for alerts. Any
// thread. sec: seconds since 1601 UTC, 0 when there's none. A blue screen logs both, so it wins when they're
// minutes apart. Returns false when the event log couldn't be read.
bool health_newest_crash(int days, u64& sec, int& kind, wchar_t* detail, int cap);

