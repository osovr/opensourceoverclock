// CPU benchmark workers and files. Each thread runs bench_batch in a loop and counts completed batches in its own slot.
#include "win.h"
#include "util.h"
#include "benchrun.h"

#define BW_MAX 64
struct alignas(64) Slot { volatile u64 n; volatile u64 sink; char pad[48]; };
static Slot g_slot[BW_MAX];
static HANDLE g_th[BW_MAX];
static int g_cnt = 0;
static volatile LONG g_go = 0;

static DWORD WINAPI bench_worker(void* arg) {
    int idx = (int)(usize)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);   // keep the window responsive
    u64 x = 0x9E3779B97F4A7C15ull * (u64)(idx + 1); double a = 1.0, b = 0.5;
    while (g_go) { bench_batch(x, a, b); g_slot[idx].n = g_slot[idx].n + 1; }
    g_slot[idx].sink = x + (u64)(a * 1000.0);   // keeps the work from being optimised away
    return 0;
}
void bench_work_start(int threads) {
    if (g_cnt) return;
    if (threads < 1) threads = 1;
    if (threads > BW_MAX) threads = BW_MAX;
    for (int i = 0; i < BW_MAX; i++) g_slot[i].n = 0;
    g_go = 1;
    for (int i = 0; i < threads; i++) { DWORD id = 0; HANDLE h = CreateThread(0, 0, bench_worker, (void*)(usize)i, 0, &id); if (h) g_th[g_cnt++] = h; }
    if (!g_cnt) g_go = 0;
}
u64 bench_work_count() { u64 t = 0; for (int i = 0; i < BW_MAX; i++) t += g_slot[i].n; return t; }
void bench_work_stop() {
    if (!g_cnt) return;
    g_go = 0;
    for (int i = 0; i < g_cnt; i++) { WaitForSingleObject(g_th[i], 5000); CloseHandle(g_th[i]); }
    g_cnt = 0;
}

i64 bench_now() { FILETIME_ ft; GetSystemTimeAsFileTime(&ft); u64 v = ((u64)ft.hi << 32) | ft.lo; return v > 116444736000000000ULL ? (i64)((v - 116444736000000000ULL) / 10000000ULL) : 0; }

static bool hist_path(wchar_t* out, int cap) {
    out[0] = 0; wchar_t d[260]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", d, 260);
    if (!n || n > 200) return false;
    WB w(out, cap); w.s(d).s(L"\\osovr\\bench.log"); return true;
}
static char g_file[BENCH_MAX * 2 * 256];
int bench_history_load(BenchRun* out, int max) {
    wchar_t p[300]; if (!hist_path(p, 300)) return 0;
    HANDLE h = CreateFileW(p, GENERIC_READ, 1, 0, 3 /* OPEN_EXISTING */, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    DWORD got = 0; BOOL ok = ReadFile(h, g_file, sizeof g_file - 1, &got, 0); CloseHandle(h);
    if (!ok) return 0;
    g_file[got] = 0;
    static BenchRun all[BENCH_MAX * 2]; int n = 0;
    for (int i = 0; i < (int)got && n < BENCH_MAX * 2;) {
        int e = i; while (e < (int)got && g_file[e] != '\n') e++;
        BenchRun r; mem_zero(&r, sizeof r);
        if (e > i && bench_parse(g_file + i, r)) all[n++] = r;   // a damaged or foreign line is just skipped
        i = e + 1;
    }
    int from = n > max ? n - max : 0, k = 0;
    for (int i = from; i < n; i++) out[k++] = all[i];
    return k;
}
static bool hist_write(const BenchRun* r, int n) {
    wchar_t p[300]; if (!hist_path(p, 300)) return false;
    wchar_t d[300]; wcopy(d, 300, p); int k = wlen(d); while (k > 0 && d[k - 1] != L'\\') k--; if (k > 0) { d[k - 1] = 0; CreateDirectoryW(d, 0); }
    static char buf[BENCH_MAX * 256]; int len = 0;
    for (int i = 0; i < n; i++) { char ln[256]; if (!bench_line(r[i], ln, 256)) continue; for (int j = 0; ln[j] && len < (int)sizeof buf - 1; j++) buf[len++] = ln[j]; }
    HANDLE h = CreateFileW(p, GENERIC_WRITE, 0, 0, 2 /* CREATE_ALWAYS */, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0; BOOL ok = WriteFile(h, buf, (DWORD)len, &wr, 0); CloseHandle(h); return ok && wr == (DWORD)len;
}
bool bench_history_add(const BenchRun& r) {
    static BenchRun h[BENCH_MAX]; int n = bench_history_load(h, BENCH_MAX - 1);
    h[n++] = r; return hist_write(h, n);
}
void bench_history_clear() { wchar_t p[300]; if (hist_path(p, 300)) DeleteFileW(p); }

bool bench_save_file(const char* data, int n, const wchar_t* ext, i64 when, wchar_t* path, int cap) {
    wchar_t dir[300]; dir[0] = 0;
    if (SHGetFolderPathW(0, 0x10 /* CSIDL_DESKTOPDIRECTORY */, 0, 0, dir) != 0 || !dir[0]) {
        wchar_t u[260]; DWORD k = GetEnvironmentVariableW(L"USERPROFILE", u, 260); if (!k || k > 240) return false;
        WB w(dir, 300); w.s(u);
    }
    int y, mo, d, hh, mm; bench_date(when, y, mo, d, hh, mm);
    WB w(path, cap); w.s(dir).s(L"\\osovr-benchmark-").u((u64)y);
    if (mo < 10) w.c('0'); w.u((u64)mo); if (d < 10) w.c('0'); w.u((u64)d); w.c('-'); if (hh < 10) w.c('0'); w.u((u64)hh); if (mm < 10) w.c('0'); w.u((u64)mm); w.c('.').s(ext);
    HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, 0, 2, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0; BOOL ok = WriteFile(h, data, (DWORD)n, &wr, 0); CloseHandle(h); return ok && wr == (DWORD)n;
}
