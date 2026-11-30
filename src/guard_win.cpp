// Safe-Mode Guard watchdog and APIC lookup. See guard.h.
#include "win.h"
#include "util.h"
#include "guard.h"
#include "guardparse.h"

static volatile LONG g_state = 0;            // 0 disarmed, 1 armed, 2 emergency running
static volatile u64 g_deadline = 0;
static GuardEmergency g_cb = 0;
static volatile LONG g_fired = 0, g_stop = 0;
static HANDLE g_wake = 0, g_thread = 0;

static DWORD WINAPI watch_thread(void*) {
    while (!g_stop) {
        LONG st = __atomic_load_n(&g_state, __ATOMIC_ACQUIRE);
        if (st != 1) { WaitForSingleObject(g_wake, INFINITE); continue; }
        u64 now = GetTickCount64(), d = g_deadline + GUARD_WATCH_GRACE_MS;
        if (now < d) { WaitForSingleObject(g_wake, (DWORD)(d - now)); continue; }
        LONG exp = 1;
        if (__atomic_compare_exchange_n(&g_state, &exp, 2, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            if (g_cb) g_cb();
            __atomic_store_n(&g_fired, 1, __ATOMIC_RELEASE);
            __atomic_store_n(&g_state, 0, __ATOMIC_RELEASE);
        }
    }
    return 0;
}
void guard_watch_arm(unsigned long long deadlineTick, GuardEmergency cb) {
    if (!g_wake) g_wake = CreateEventW(0, FALSE, FALSE, 0);
    if (!g_wake) return;
    if (!g_thread) { DWORD id = 0; g_thread = CreateThread(0, 0, watch_thread, 0, 0, &id); if (!g_thread) return; }
    g_cb = cb; g_deadline = deadlineTick;
    __atomic_store_n(&g_state, 1, __ATOMIC_RELEASE);
    SetEvent(g_wake);
}
void guard_watch_disarm() {
    LONG exp = 1;
    if (!__atomic_compare_exchange_n(&g_state, &exp, 0, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        while (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == 2) Sleep(5);   // the emergency is running: let it finish
}
bool guard_watch_fired() { return __atomic_load_n(&g_fired, __ATOMIC_ACQUIRE) != 0; }
void guard_watch_clear_fired() { __atomic_store_n(&g_fired, 0, __ATOMIC_RELEASE); }
void guard_watch_stop() {
    if (!g_thread) return;
    g_stop = 1; SetEvent(g_wake);
    WaitForSingleObject(g_thread, 2000);
    CloseHandle(g_thread); g_thread = 0;
}

static void cpuid(u32 leaf, u32 sub, u32 r[4]) {
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}
// The initial APIC id of the logical processor this thread runs on: the x2APIC id from leaf 0xB when the
// processor has it, else the 8-bit id from leaf 1.
static u32 apic_here() {
    u32 r[4]; cpuid(0, 0, r);
    if (r[0] >= 0xB) { cpuid(0xB, 0, r); if (r[1] & 0xFFFF) return r[3]; }
    cpuid(1, 0, r); return r[1] >> 24;
}
int guard_core_for_apic(const CpuInfo& c, unsigned apic) {
    int found = -1;
    for (int i = 0; i < c.coreCount && found < 0; i++) {
        for (int k = 0; k < c.core[i].lpCount && k < 8; k++) {
            int lp = c.core[i].lp[k];
            GROUP_AFFINITY ga; mem_zero(&ga, sizeof ga); ga.Group = (WORD)(lp / 64); ga.Mask = 1ull << (lp % 64);
            GROUP_AFFINITY prev;
            if (!SetThreadGroupAffinity(GetCurrentThread(), &ga, &prev)) continue;
            u32 id = apic_here();
            SetThreadGroupAffinity(GetCurrentThread(), &prev, 0);
            if (id == apic) { found = i; break; }
        }
    }
    return found;
}
