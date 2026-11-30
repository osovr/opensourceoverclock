// Safe-Mode Guard, Windows side: a watchdog thread that undoes a Safe Preview even when the window is frozen,
// and the mapping from a WHEA processor APIC id to the core number OSOVR shows.
#pragma once
#include "hwdata.h"
#include "guardparse.h"

typedef void (*GuardEmergency)();
// The window promises to keep or undo the change by `deadlineTick` (GetTickCount64). If it hasn't disarmed the
// watch a few seconds after that, the window is frozen and `cb` runs on the watchdog thread instead.
void guard_watch_arm(unsigned long long deadlineTick, GuardEmergency cb);
void guard_watch_disarm();
bool guard_watch_fired();      // the watchdog had to act
void guard_watch_clear_fired();
void guard_watch_stop();
// The core (index into CpuInfo::core) that owns the logical processor with this initial APIC id, or -1.
int guard_core_for_apic(const CpuInfo& c, unsigned apic);

// One background pass over the event log for hardware faults logged since `sinceSec` (seconds since 1601; at
// most 7 days back): Kernel-Power 41, blue screens, WHEA errors, display driver timeouts. The newest of each
// kind is described, with a count. health_guard_scan_get returns true once, when it is done. (health_win.cpp)
void health_guard_scan_start(u64 sinceSec);
bool health_guard_scan_get(GuardScan& out);
