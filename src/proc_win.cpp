// Top programs by processor and memory, and Suspend / Kill, for the phone dashboard's third page.
#include "win.h"
#include "util.h"
#include "dash.h"

struct PMC { DWORD cb, PageFaultCount; SIZE_T PeakWorkingSetSize, WorkingSetSize, QuotaPeakPagedPoolUsage, QuotaPagedPoolUsage, QuotaPeakNonPagedPoolUsage, QuotaNonPagedPoolUsage, PagefileUsage, PeakPagefileUsage; };
typedef LONG (WINAPI *NtProc_t)(HANDLE);
enum { MAXP = 512, MAXS = 16 };
struct Prev { u32 pid; u64 ct, cpu, io; };
struct IOC { u64 ro, wo, rc, wc, oc, ob; };
typedef BOOL (WINAPI *GetIo_t)(HANDLE, IOC*);
static u64 g_io[MAXP];
static Prev g_prev[MAXP]; static int g_prevN; static u64 g_prevWall;
static ProcRow g_row[MAXP]; static u64 g_cum[MAXP];
static struct Susp { u32 pid; u64 ct; } g_susp[MAXS]; static int g_suspN;

static u64 ft64(const FILETIME_& f) { return ((u64)f.hi << 32) | f.lo; }
static bool is_susp(u32 pid, u64 ct) { for (int i = 0; i < g_suspN; i++) if (g_susp[i].pid == pid && g_susp[i].ct == ct) return true; return false; }
static NtProc_t nt(const char* name) {
    static HMODULE m; if (!m) m = LoadLibraryExW(L"ntdll.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return m ? (NtProc_t)GetProcAddress(m, name) : 0;
}
static u64 now100() { u64 t = 0; GetSystemTimeAsFileTime(&t); return t; }

// One pass over the programs: name, creation time, cumulative processor time, working set.
static int sample() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (!snap || snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e; mem_zero(&e, sizeof e); e.dwSize = sizeof e;
    int n = 0; DWORD self = GetCurrentProcessId();
    for (BOOL ok = Process32FirstW(snap, &e); ok && n < MAXP; ok = Process32NextW(snap, &e)) {
        if (e.th32ProcessID <= 4 || e.th32ProcessID == self || proc_protected(e.szExeFile)) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
        if (!h) continue;   // other users' and protected programs can't be opened, so they aren't offered
        FILETIME_ c, x, k, u; PMC m; mem_zero(&m, sizeof m); m.cb = sizeof m;
        if (GetProcessTimes(h, &c, &x, &k, &u)) {
            K32GetProcessMemoryInfo(h, &m, sizeof m);
            { static GetIo_t gio; static bool tried; if (!tried) { tried = true; HMODULE k = GetModuleHandleW(L"kernel32.dll"); if (k) gio = (GetIo_t)GetProcAddress(k, "GetProcessIoCounters"); }
              IOC ic; mem_zero(&ic, sizeof ic); g_io[n] = (gio && gio(h, &ic)) ? ic.rc + ic.wc : 0; }
            ProcRow& r = g_row[n];
            r.pid = e.th32ProcessID; r.ct = ft64(c); wcopy(r.name, 40, e.szExeFile); r.mem = m.WorkingSetSize; r.cpu = 0;
            r.susp = is_susp(r.pid, r.ct); g_cum[n] = ft64(k) + ft64(u);
            n++;
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    return n;
}
static void shares(int n, u64 wall) {   // processor share of the whole machine since the previous pass
    u64 dt = wall > g_prevWall ? wall - g_prevWall : 0;
    DWORD cpus = GetActiveProcessorCount(0xFFFF); if (!cpus) cpus = 1;
    for (int i = 0; i < n; i++) {
        g_row[i].cpu = 0; g_row[i].disk = 0;
        for (int j = 0; j < g_prevN && dt; j++) if (g_prev[j].pid == g_row[i].pid && g_prev[j].ct == g_row[i].ct) {
            u64 d = g_cum[i] > g_prev[j].cpu ? g_cum[i] - g_prev[j].cpu : 0;
            double p = (double)d * 100.0 / ((double)dt * cpus);
            g_row[i].cpu = (float)(p > 100 ? 100 : p);
            u64 di = g_io[i] > g_prev[j].io ? g_io[i] - g_prev[j].io : 0;
            g_row[i].disk = (float)((double)di * 10000000.0 / (double)dt);
            break;
        }
    }
    g_prevN = n < MAXP ? n : MAXP; g_prevWall = wall;
    for (int i = 0; i < g_prevN; i++) { g_prev[i].pid = g_row[i].pid; g_prev[i].ct = g_row[i].ct; g_prev[i].cpu = g_cum[i]; g_prev[i].io = g_io[i]; }
}
static int top(ProcRow* out, int n, bool byMem) {   // the PR_N biggest, biggest first
    int k = 0;
    for (int i = 0; i < n; i++) {
        double v = byMem ? (double)g_row[i].mem : (double)g_row[i].cpu;
        if (!byMem && v <= 0.0) continue;
        int at = k;
        while (at > 0 && (byMem ? (double)out[at - 1].mem : (double)out[at - 1].cpu) < v) at--;
        if (at >= PR_N) continue;
        if (k < PR_N) k++;
        for (int j = k - 1; j > at; j--) out[j] = out[j - 1];
        out[at] = g_row[i];
    }
    return k;
}
static int top_all(ProcRow* out, int n) {   // the PR_ALL busiest: by processor, then disk, then memory
    int k = 0;
    for (int i = 0; i < n; i++) {
        double v = (double)g_row[i].cpu * 1e12 + (double)g_row[i].disk * 1e3 + (double)g_row[i].mem * 1e-3;
        int at = k;
        while (at > 0) { const ProcRow& q = out[at - 1]; double w = (double)q.cpu * 1e12 + (double)q.disk * 1e3 + (double)q.mem * 1e-3; if (w >= v) break; at--; }
        if (at >= PR_ALL) continue;
        if (k < PR_ALL) k++;
        for (int j = k - 1; j > at; j--) out[j] = out[j - 1];
        out[at] = g_row[i];
    }
    return k;
}
bool proc_top(ProcList& out, bool quick) {
    mem_zero(&out, sizeof out);
    if (!g_prevN || (!quick && now100() - g_prevWall > 30000000ull)) {   // first look, or an old one: take two passes for a share to show
        int n0 = sample(); shares(n0, now100());
        if (quick) return false;   // on the window's own thread: don't sleep; the next call has this pass to compare with
        Sleep(300);
    }
    u64 wall = now100();
    int n = sample();
    if (!n) return false;
    shares(n, wall);
    out.ok = true; out.nCpu = top(out.byCpu, n, false); out.nMem = top(out.byMem, n, true); out.nAll = top_all(out.all, n);
    return true;
}
int proc_act(int act, u32 pid, u64 ct) {
    if (pid <= 4 || pid == GetCurrentProcessId()) return PACT_PROTECTED;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | PROCESS_SUSPEND_RESUME, FALSE, pid);
    if (!h) return PACT_REFUSED;
    FILETIME_ c, x, k, u; int r = PACT_GONE;
    if (GetProcessTimes(h, &c, &x, &k, &u) && ft64(c) == ct && WaitForSingleObject(h, 0) != WAIT_OBJECT_0) {
        wchar_t path[520]; DWORD len = 520; bool named = QueryFullProcessImageNameW(h, 0, path, &len) != 0;
        int s = 0; if (named) for (int i = 0; path[i]; i++) if (path[i] == '\\' || path[i] == '/') s = i + 1;
        if (!named || proc_protected(path + s)) r = PACT_PROTECTED;
        else if (act == PA_KILL) {
            r = TerminateProcess(h, 1) ? PACT_OK : PACT_REFUSED;
            for (int i = 0; i < g_suspN; i++) if (g_susp[i].pid == pid && g_susp[i].ct == ct) { g_susp[i] = g_susp[--g_suspN]; break; }
        } else if (act == PA_SUSPEND || act == PA_RESUME) {
            NtProc_t f = nt(act == PA_SUSPEND ? "NtSuspendProcess" : "NtResumeProcess");
            if (!f || f(h) < 0) r = PACT_REFUSED;
            else {
                r = PACT_OK;
                if (act == PA_SUSPEND && g_suspN < MAXS && !is_susp(pid, ct)) { g_susp[g_suspN].pid = pid; g_susp[g_suspN].ct = ct; g_suspN++; }
                if (act == PA_RESUME) for (int i = 0; i < g_suspN; i++) if (g_susp[i].pid == pid && g_susp[i].ct == ct) { g_susp[i] = g_susp[--g_suspN]; break; }
            }
        }
    }
    CloseHandle(h);
    return r;
}
void proc_release_all() {
    NtProc_t f = nt("NtResumeProcess");
    for (int i = 0; i < g_suspN && f; i++) {
        HANDLE h = OpenProcess(PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, g_susp[i].pid);
        if (!h) continue;
        FILETIME_ c, x, k, u;
        if (GetProcessTimes(h, &c, &x, &k, &u) && ft64(c) == g_susp[i].ct) f(h);
        CloseHandle(h);
    }
    g_suspN = 0;
}
