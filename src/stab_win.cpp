// Stability test workers. CPU threads run stab_cpu_block (every block done twice and compared) and count wrong answers.
// The memory thread fills a block with a pattern, waits a moment, reads it back, and counts every word that differs.
#include "win.h"
#include "util.h"
#include "stabrun.h"

#define SW_MAX 64
struct alignas(64) SSlot { volatile u64 blocks, errs; char pad[48]; };
static SSlot g_c[SW_MAX];
static HANDLE g_t[SW_MAX]; static int g_nt = 0;
static HANDLE g_ramT = 0; static volatile LONG g_go = 0;
static volatile u64 g_ramErr = 0, g_ramPasses = 0; static u64* g_ram = 0; static u64 g_ramWords = 0;

static DWORD WINAPI cpu_worker(void* arg) {
    int idx = (int)(usize)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (g_go) { bool ok = stab_cpu_block(1); g_c[idx].blocks = g_c[idx].blocks + 1; if (!ok) g_c[idx].errs = g_c[idx].errs + 1; }
    return 0;
}
static DWORD WINAPI ram_worker(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    u64 salt = 0x1234567ull;
    while (g_go) {
        for (int pat = 0; pat < 4 && g_go; pat++) {
            stab_ram_fill(g_ram, g_ramWords, pat, salt);
            for (int i = 0; i < 4 && g_go; i++) Sleep(50);   // let the cells hold the pattern for a moment before reading it back
            if (!g_go) break;
            u64 bad = stab_ram_verify(g_ram, g_ramWords, pat, salt);
            if (bad) g_ramErr = g_ramErr + bad;
            salt = salt * 6364136223846793005ull + 1442695040888963407ull;
        }
        g_ramPasses = g_ramPasses + 1;
    }
    return 0;
}

bool stab_run_start(int cpuThreads, bool withRam, int ramMB, u64* ramBytes) {
    if (g_nt || g_ramT) return false;
    if (ramBytes) *ramBytes = 0;
    if (cpuThreads < 1) cpuThreads = 1;
    if (cpuThreads > SW_MAX) cpuThreads = SW_MAX;
    for (int i = 0; i < SW_MAX; i++) { g_c[i].blocks = 0; g_c[i].errs = 0; }
    g_ramErr = 0; g_ramPasses = 0;
    if (withRam) {
        MEMORYSTATUSEX ms; mem_zero(&ms, sizeof ms); ms.dwLength = sizeof ms;
        u64 want = (u64)(ramMB < 64 ? 64 : ramMB) * 1024 * 1024;
        if (GlobalMemoryStatusEx(&ms) && want > ms.ullAvailPhys / 4) want = ms.ullAvailPhys / 4;   // never more than a quarter of what's free
        want &= ~(u64)0xFFFFF;
        if (want >= 32ull * 1024 * 1024) { g_ram = (u64*)mem_alloc((usize)want); if (g_ram) { g_ramWords = want / 8; if (ramBytes) *ramBytes = want; } }
    }
    g_go = 1;
    for (int i = 0; i < cpuThreads; i++) { DWORD id = 0; HANDLE h = CreateThread(0, 0, cpu_worker, (void*)(usize)i, 0, &id); if (h) g_t[g_nt++] = h; }
    if (g_ram) { DWORD id = 0; g_ramT = CreateThread(0, 0, ram_worker, 0, 0, &id); if (!g_ramT) { mem_free(g_ram); g_ram = 0; if (ramBytes) *ramBytes = 0; } }
    if (!g_nt && !g_ramT) { g_go = 0; return false; }
    return true;
}
void stab_run_stop() {
    if (!g_nt && !g_ramT) return;
    g_go = 0;
    for (int i = 0; i < g_nt; i++) { WaitForSingleObject(g_t[i], 5000); CloseHandle(g_t[i]); }
    g_nt = 0;
    if (g_ramT) { WaitForSingleObject(g_ramT, 5000); CloseHandle(g_ramT); g_ramT = 0; }
    if (g_ram) { mem_free(g_ram); g_ram = 0; }
}
bool stab_run_active() { return g_nt > 0 || g_ramT != 0; }
void stab_run_counts(u64* cpuErr, u64* ramErr, u64* cpuBlocks, u64* ramPasses) {
    u64 e = 0, b = 0; for (int i = 0; i < SW_MAX; i++) { e += g_c[i].errs; b += g_c[i].blocks; }
    if (cpuErr) *cpuErr = e; if (cpuBlocks) *cpuBlocks = b; if (ramErr) *ramErr = g_ramErr; if (ramPasses) *ramPasses = g_ramPasses;
}
