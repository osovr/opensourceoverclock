// Game and system performance: HAGS, timer resolution, and pinning games to P-cores or the V-Cache CCD.
// The portable part (decisions and masks) is here and unit-tested; the Windows calls are in sysperf_win.cpp.
#pragma once
#include "util.h"

struct L3Group { u64 mask; u32 kb; };          // logical processors (group 0) sharing one L3, and its size
enum { PIN_OFF = 0, PIN_PCORE = 1, PIN_VCACHE = 2 };
#define PIN_MAX_RULES 12

// The L3 group that is a V-Cache CCD: the biggest one, when at least two exist and it holds 1.25x or more
// of the smallest. -1 when the chip has equal groups (nothing to choose between).
inline int pin_vcache_group(const L3Group* g, int n) {
    if (n < 2) return -1;
    int big = 0, small = 0;
    for (int i = 1; i < n; i++) { if (g[i].kb > g[big].kb) big = i; if (g[i].kb < g[small].kb) small = i; }
    if (g[big].kb == 0 || (u64)g[big].kb * 4 < (u64)g[small].kb * 5) return -1;
    return big;
}
// Mask of the logical processors whose efficiency class is the highest one. effOfLp[lp] is -1 for none.
// 0 when every core has the same class (not a hybrid CPU) or the CPU has more than 64 logical processors.
inline u64 pin_pcore_mask(const int* effOfLp, int nLp) {
    if (nLp <= 0 || nLp > 64) return 0;
    int hi = -1, lo = 1 << 30;
    for (int i = 0; i < nLp; i++) if (effOfLp[i] >= 0) { if (effOfLp[i] > hi) hi = effOfLp[i]; if (effOfLp[i] < lo) lo = effOfLp[i]; }
    if (hi < 0 || hi == lo) return 0;
    u64 m = 0; for (int i = 0; i < nLp; i++) if (effOfLp[i] == hi) m |= 1ull << i;
    return m;
}
// The affinity mask a rule mode asks for, or 0 if the chip can't do it. A mask must stay inside the process's own allowed set.
inline u64 pin_target_mask(int mode, u64 pMask, const L3Group* g, int n, u64 allowed) {
    u64 m = 0;
    if (mode == PIN_PCORE) m = pMask;
    else if (mode == PIN_VCACHE) { int v = pin_vcache_group(g, n); if (v >= 0) m = g[v].mask; }
    m &= allowed;
    return m;
}
inline bool pin_name_match(const wchar_t* proc, const wchar_t* rule) {
    if (!proc || !rule || !rule[0]) return false;
    for (;; proc++, rule++) {
        if (wlower(*proc) != wlower(*rule)) return false;
        if (!*proc) return true;
    }
}
// HwSchMode: 2 = on, 1 = off. Anything else (or a missing value) means this PC doesn't offer the switch.
inline int hags_state(bool have, u32 v) { return !have ? -1 : v == 2 ? 1 : v == 1 ? 0 : -1; }
// NtQueryTimerResolution counts in 100 ns. 5000 -> "0.50 ms", 156250 -> "15.63 ms".
inline int timer_hundredths_ms(u32 units100ns) { return (int)((units100ns + 50) / 100); }

struct PinApp { wchar_t name[64]; };
struct PinCfg { int mode; u64 pcore; int n; wchar_t rule[PIN_MAX_RULES][64]; };
struct TimerInfo { bool ok; u32 minU, maxU, curU; bool held; };   // minU = coarsest (slowest tick), maxU = finest

// ---- Windows side
bool sp_hags_read(u32* v);
int  sp_hags_write(bool on);                       // 0 ok, else Windows error; needs administrator, takes a restart
bool sp_timer_query(TimerInfo* t);
bool sp_timer_hold(bool on);                       // asks for the finest resolution until released or the app exits
bool sp_timer_global_read(bool* on);
int  sp_timer_global_write(bool on);               // GlobalTimerResolutionRequests, administrator + restart
int  sp_l3_groups(L3Group* out, int max);
int  sp_visible_apps(PinApp* out, int max);        // windowed programs, for the "add a game" list
int  sp_pin_scan(const PinCfg& cfg, int* touched, int* refused);   // applies the rules; counts processes pinned / not allowed
void sp_pin_restore();                             // puts back every affinity this program changed
