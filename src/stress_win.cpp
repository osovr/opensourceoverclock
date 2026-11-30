// CPU stress test workers. Each thread alternates a small integer and floating-point kernel that keeps
// its core's execution units busy, checking a shared stop flag between batches. The results are stored
// in a table so the compiler can't remove the work.
#include "win.h"
#include "util.h"
#include "stress.h"

#define STRESS_MAX 64
static volatile LONG g_run = 0;
static HANDLE g_threads[STRESS_MAX];
static int g_count = 0;
static volatile u64 g_sink[STRESS_MAX];

static DWORD WINAPI stress_worker(void* arg) {
    int idx = (int)(usize)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);   // keep the window responsive
    u64 x = 0x9E3779B97F4A7C15ull * (u64)(idx + 1);
    double a = 1.0, b = 0.5;
    while (g_run) {
        for (int i = 0; i < 40000; i++) {
            x ^= x << 13; x ^= x >> 7; x ^= x << 17; x *= 0x2545F4914F6CDD1Dull;
            // A contraction (spectral radius below 1), so the values stay finite and never get slow denormals.
            a = a * 0.6 + b * 0.4 + 1e-3;
            b = b * 0.6 + a * 0.4;
        }
    }
    g_sink[idx] = x + (u64)(a * 1000.0);
    return 0;
}

void stress_start(int threads) {
    if (g_count) return;
    if (threads < 1) threads = 1;
    if (threads > STRESS_MAX) threads = STRESS_MAX;
    g_run = 1;
    for (int i = 0; i < threads; i++) {
        DWORD id = 0;
        HANDLE h = CreateThread(0, 0, stress_worker, (void*)(usize)i, 0, &id);
        if (h) g_threads[g_count++] = h;
    }
    if (!g_count) g_run = 0;
}

void stress_stop() {
    if (!g_count) return;
    g_run = 0;
    for (int i = 0; i < g_count; i++) { WaitForSingleObject(g_threads[i], 5000); CloseHandle(g_threads[i]); }
    g_count = 0;
}

bool stress_running() { return g_count > 0; }

// ---- one pinned thread (Silicon Lottery) ----
static volatile LONG g_prun = 0;
static HANDLE g_pthread = 0;
static volatile u64 g_psink;
static DWORD WINAPI pin_worker(void* arg) {
    int lp = (int)(usize)arg;
    GROUP_AFFINITY ga; mem_zero(&ga, sizeof ga);
    ga.Group = (WORD)(lp / 64); ga.Mask = 1ull << (lp % 64);
    SetThreadGroupAffinity(GetCurrentThread(), &ga, 0);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    u64 x = 0x9E3779B97F4A7C15ull; double a = 1.0, b = 0.5;
    while (g_prun) {
        for (int i = 0; i < 40000; i++) {
            x ^= x << 13; x ^= x >> 7; x ^= x << 17; x *= 0x2545F4914F6CDD1Dull;
            a = a * 0.6 + b * 0.4 + 1e-3;
            b = b * 0.6 + a * 0.4;
        }
    }
    g_psink = x + (u64)(a * 1000.0);
    return 0;
}
bool stress_pin_start(int lp) {
    if (g_pthread) stress_pin_stop();
    g_prun = 1; DWORD id = 0;
    g_pthread = CreateThread(0, 0, pin_worker, (void*)(usize)lp, 0, &id);
    if (!g_pthread) { g_prun = 0; return false; }
    return true;
}
void stress_pin_stop() {
    if (!g_pthread) return;
    g_prun = 0; WaitForSingleObject(g_pthread, 5000); CloseHandle(g_pthread); g_pthread = 0;
}
