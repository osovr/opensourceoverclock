// Tailscale Funnel through Tailscale's command line, run hidden with its output read from a pipe. Each
// command runs in a job object that ends it if OSOVR closes, so a command waiting for you to approve
// Funnel in the browser never outlives the app.
#include "win.h"
#include "funnel.h"
#include "funnelparse.h"

// ---------------------------------------------------------------- state
static struct {
    SRWLOCK lock; HANDLE thread, wake, job; volatile LONG stop; bool started;
    bool wantOn; int wantPort; volatile LONG retry;   // guarded by lock (retry: atomic)
    FunnelStatus st;
    bool ours; int onPort;                              // worker only: OSOVR turned it on, for this port
} F;

static void set_st(int state, const wchar_t* why) {
    AcquireSRWLockExclusive(&F.lock);
    if (F.st.state != state && state == FN_ON) F.st.onTick = GetTickCount64();
    F.st.state = state; wcopy(F.st.why, 220, why ? why : L"");
    ReleaseSRWLockExclusive(&F.lock);
}
static void want(bool& on, int& port) {
    AcquireSRWLockExclusive(&F.lock); on = F.wantOn; port = F.wantPort; ReleaseSRWLockExclusive(&F.lock);
}
// Waits up to ms, or until the UI changes what it wants or asks to retry.
static void nap(DWORD ms) { WaitForSingleObject(F.wake, ms); }
static int alen(const char* s) { int n = 0; while (s[n]) n++; return n; }

// ---------------------------------------------------------------- running tailscale.exe
static bool find_tailscale(wchar_t* out, int cap) {
    static const wchar_t* const vars[2] = {L"ProgramW6432", L"ProgramFiles"};
    for (int i = 0; i < 2; i++) {
        wchar_t dir[MAX_PATH];
        DWORD n = GetEnvironmentVariableW(vars[i], dir, MAX_PATH);
        if (!n || n >= MAX_PATH) continue;
        WB w(out, cap); w.s(dir).s(L"\\Tailscale\\tailscale.exe");
        DWORD a = GetFileAttributesW(out);
        if (a != 0xFFFFFFFF && !(a & 0x10 /* FILE_ATTRIBUTE_DIRECTORY */)) return true;
    }
    out[0] = 0;
    return false;
}
static void job_init() {
    if (F.job) return;
    F.job = CreateJobObjectW(0, 0);
    if (!F.job) return;
    u8 info[144]; mem_zero(info, sizeof info);   // JOBOBJECT_EXTENDED_LIMIT_INFORMATION; LimitFlags at 16
    u32 flags = 0x2000; /* JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE */ mem_copy(info + 16, &flags, 4);
    if (!SetInformationJobObject(F.job, 9 /* JobObjectExtendedLimitInformation */, info, sizeof info)) { CloseHandle(F.job); F.job = 0; }
}
struct SecAttr { DWORD n; void* sd; BOOL inherit; };
struct StartInfo {   // STARTUPINFOW, 104 bytes on x64
    DWORD cb; LPWSTR reserved, desktop, title; DWORD x, y, w, h, xChars, yChars, fill, flags; WORD show, reserved2; BYTE* reserved3;
    HANDLE in, out, err;
};
struct ProcInfo { HANDLE process, thread; DWORD pid, tid; };
static_assert(sizeof(StartInfo) == 104, "STARTUPINFOW");

enum { OUT_CAP = 64 * 1024 };
typedef void (*LineFn)(const char* line);
// Runs `tailscale <args>` hidden. out gets what it printed (stdout and stderr together). Returns its exit
// code, or -1 if it couldn't start, -2 on timeout, -3 if cancelled (the UI changed its mind or OSOVR is
// closing). cancelPort: cancel when the wanted state is no longer "on for this port" (0: never).
static int run(const wchar_t* exe, const wchar_t* args, char* out, int cap, DWORD timeoutMs, LineFn onLine, int cancelPort) {
    out[0] = 0;
    wchar_t cmd[600]; { WB w(cmd, 600); w.c('"').s(exe).s(L"\" ").s(args); }
    SecAttr sa = {sizeof(SecAttr), 0, TRUE};
    HANDLE rd = 0, wr = 0;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, 1 /* HANDLE_FLAG_INHERIT */, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | 0x2, &sa, OPEN_EXISTING, 0, 0);   // no prompt can wait for typing
    StartInfo si; mem_zero(&si, sizeof si);
    si.cb = sizeof si; si.flags = 0x100 /* STARTF_USESTDHANDLES */ | 0x1 /* STARTF_USESHOWWINDOW */; si.show = SW_HIDE;
    si.in = nul == INVALID_HANDLE_VALUE ? 0 : nul; si.out = wr; si.err = wr;
    ProcInfo pi; mem_zero(&pi, sizeof pi);
    job_init();
    BOOL ok = CreateProcessW(exe, cmd, 0, 0, TRUE, 0x08000000 /* CREATE_NO_WINDOW */ | 0x4 /* CREATE_SUSPENDED */, 0, 0, &si, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return -1; }
    if (F.job) AssignProcessToJobObject(F.job, pi.process);
    ResumeThread(pi.thread);
    CloseHandle(pi.thread);
    int n = 0, lineStart = 0, result = 0;
    u64 t0 = GetTickCount64();
    bool exited = false;
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(rd, 0, 0, 0, &avail, 0) && avail) {
            DWORD room = (DWORD)(cap - 1 - n), got = 0;
            if (!room) { char junk[512]; ReadFile(rd, junk, avail < 512 ? avail : 512, &got, 0); continue; }   // full: keep the start
            if (ReadFile(rd, out + n, avail < room ? avail : room, &got, 0) && got) {
                n += (int)got; out[n] = 0;
                for (int i = lineStart; i < n; i++) if (out[i] == '\n') {   // whole lines, as they arrive
                    char line[400]; int k = 0; for (int j = lineStart; j < i && k < 399; j++) line[k++] = out[j]; line[k] = 0;
                    if (onLine) onLine(line);
                    lineStart = i + 1;
                }
            }
            continue;
        }
        if (exited) break;   // finished and drained
        if (WaitForSingleObject(pi.process, 100) == WAIT_OBJECT_0) { exited = true; continue; }
        bool on; int port; want(on, port);
        if (F.stop || (cancelPort && (!on || port != cancelPort))) { result = -3; break; }
        if (GetTickCount64() - t0 > timeoutMs) { result = -2; break; }
    }
    if (lineStart < n && onLine) { char line[400]; int k = 0; for (int j = lineStart; j < n && k < 399; j++) line[k++] = out[j]; line[k] = 0; onLine(line); }
    if (result == 0) { DWORD code = 1; GetExitCodeProcess(pi.process, &code); result = (int)code; }
    else TerminateProcess(pi.process, 1);
    CloseHandle(pi.process); CloseHandle(rd);
    return result;
}

// ---------------------------------------------------------------- the worker
static char g_out[OUT_CAP];
static char g_public[160];
static void on_line(const char* line) {
    char u[200];
    int k = ts_line(line, u, 200);
    if (k == TL_APPROVE) {
        AcquireSRWLockExclusive(&F.lock);
        wchar_t w[200]; acopy(w, 200, u);
        if (!weq(w, F.st.approve)) { wcopy(F.st.approve, 200, w); F.st.approveSeq++; }
        F.st.state = FN_APPROVE; F.st.why[0] = 0;
        ReleaseSRWLockExclusive(&F.lock);
    } else if (k == TL_PUBLIC) { int i = 0; for (; u[i] && i < 159; i++) g_public[i] = u[i]; g_public[i] = 0; }
}
static void tail_why(const wchar_t* lead, const char* out, int code) {
    char t[160]; ts_tail(out, t, 160);
    wchar_t w[220]; WB b(w, 220); b.s(lead);
    if (t[0]) { b.s(L" Tailscale said: \x201C"); for (int i = 0; t[i]; i++) b.c((wchar_t)(u8)t[i]); b.s(L"\x201D"); }
    else if (code == -2) b.s(L" It didn't answer in time.");
    else if (code == -1) b.s(L" Its command line didn't start.");
    else b.s(L" (exit code ").i(code).c(')');
    set_st(FN_FAILED, w);
}
static bool turn_off(const wchar_t* exe) {
    int code = run(exe, L"funnel --https=443 off", g_out, OUT_CAP, 15000, 0, 0);
    return code == 0;
}

static DWORD WINAPI worker(void*) {
    wchar_t exe[MAX_PATH];
    while (!F.stop) {
        __atomic_store_n(&F.retry, 0, __ATOMIC_RELEASE);
        bool on; int port; want(on, port);
        if (!on || port <= 0) {
            if (F.ours && find_tailscale(exe, MAX_PATH)) turn_off(exe);
            F.ours = false; F.onPort = 0;
            set_st(on ? FN_STARTING : FN_OFF, 0);   // on but no port yet: waiting for the server
            nap(60000);
            continue;
        }
        if (!find_tailscale(exe, MAX_PATH)) { set_st(FN_NO_TAILSCALE, L"Tailscale isn't installed on this PC (OSOVR looks in Program Files\\Tailscale)."); nap(30000); continue; }
        // 1) Tailscale running and signed in?
        int code = run(exe, L"status --json", g_out, OUT_CAP, 15000, 0, port);
        if (code == -3) continue;
        TsStatus ts;
        if (!ts_status_parse(g_out, alen(g_out), ts)) {
            if (fn_find(g_out, "doesn't appear to be running") || fn_find(g_out, "failed to connect")) set_st(FN_SIGNED_OUT, L"Tailscale's service isn't running. Open Tailscale from the Start menu to start it.");
            else if (fn_find(g_out, "Logged out") || fn_find(g_out, "NeedsLogin") || fn_find(g_out, "not logged in")) set_st(FN_SIGNED_OUT, L"Tailscale isn't signed in. Open Tailscale from the notification area and sign in.");
            else if (fn_find(g_out, "stopped") || fn_find(g_out, "Stopped")) set_st(FN_SIGNED_OUT, L"Tailscale is turned off. Open Tailscale from the notification area and connect.");
            else tail_why(L"Couldn't read Tailscale's status.", g_out, code);
            nap(15000); continue;
        }
        if (!fn_eq(ts.state, "Running")) {
            if (fn_eq(ts.state, "NeedsLogin") || fn_eq(ts.state, "NoState")) set_st(FN_SIGNED_OUT, L"Tailscale isn't signed in. Open Tailscale from the notification area and sign in.");
            else if (fn_eq(ts.state, "Stopped")) set_st(FN_SIGNED_OUT, L"Tailscale is turned off. Open Tailscale from the notification area and connect.");
            else if (fn_eq(ts.state, "NeedsMachineAuth")) set_st(FN_SIGNED_OUT, L"This PC is waiting for approval in your Tailscale admin console.");
            else { wchar_t w[220]; WB b(w, 220); b.s(L"Tailscale is starting (").a(ts.state).s(L")."); set_st(FN_SIGNED_OUT, w); }
            nap(10000); continue;
        }
        if (!ts.dnsName[0]) { set_st(FN_FAILED, L"Tailscale didn't give this PC a name on your tailnet. Turn on MagicDNS in the Tailscale admin console (DNS page)."); nap(30000); continue; }
        // 2) what the https address (443) serves now
        code = run(exe, L"funnel status --json", g_out, OUT_CAP, 15000, 0, port);
        if (code == -3) continue;
        TsServe sv;
        if (code != 0 || !ts_serve_parse(g_out, alen(g_out), sv)) {
            if (code == 0 && (fn_find(g_out, "No serve config") || fn_find(g_out, "no serve config"))) mem_zero(&sv, sizeof sv);
            else { tail_why(L"Couldn't read what Tailscale shares.", g_out, code); nap(30000); continue; }
        }
        if (sv.other443) {
            wchar_t w[220]; WB b(w, 220);
            b.s(L"Tailscale on this PC already shares something else at its https address");
            if (sv.proxy[0]) b.s(L" (").a(sv.proxy).c(')');
            b.s(L". OSOVR won't replace it; turn that off first (tailscale funnel status shows it).");
            set_st(FN_TAKEN, w);
            nap(60000); continue;
        }
        if (sv.proxyPort == port && sv.funnel) {   // on: link it, then look again in a minute
            wchar_t u[160]; { WB b(u, 160); b.s(L"https://").a(ts.dnsName).c('/'); }
            AcquireSRWLockExclusive(&F.lock); wcopy(F.st.url, 160, u); ReleaseSRWLockExclusive(&F.lock);
            set_st(FN_ON, 0);
            F.ours = true; F.onPort = port;
            nap(60000); continue;
        }
        // 3) turn it on (an older OSOVR port first goes)
        if (sv.proxyPort > 0 && sv.proxyPort != port) turn_off(exe);
        set_st(FN_STARTING, 0);
        g_public[0] = 0;
        wchar_t args[96]; { WB b(args, 96); b.s(L"funnel --bg https+insecure://127.0.0.1:").u((u64)port); }
        code = run(exe, args, g_out, OUT_CAP, 600000, on_line, port);   // waits while you approve Funnel in the browser
        if (code == -3) continue;
        if (code == 0) {
            AcquireSRWLockExclusive(&F.lock); F.st.fresh = true; ReleaseSRWLockExclusive(&F.lock);
            F.ours = true; F.onPort = port;
            continue;   // check it took, then show the link
        }
        if (code == -2) set_st(FN_FAILED, L"Funnel wasn't approved within 10 minutes. Click Try again to get a new approval page.");
        else if (fn_find(g_out, "ccess is denied") || fn_find(g_out, "denied")) tail_why(L"Tailscale didn't let OSOVR change its sharing. Running OSOVR as administrator may help.", g_out, code);
        else if (fn_find(g_out, "node attribute") || fn_find(g_out, "not available"))
            tail_why(L"Your Tailscale account doesn't allow Funnel for this PC yet: in the Tailscale admin console, turn on Funnel (Access controls).", g_out, code);
        else tail_why(L"Tailscale couldn't turn on Funnel.", g_out, code);
        for (int i = 0; i < 600 && !F.stop && !__atomic_load_n(&F.retry, __ATOMIC_ACQUIRE); i++) {   // until Try again, or 10 minutes
            bool o2; int p2; want(o2, p2);
            if (!o2 || p2 != port) break;
            nap(1000);
        }
    }
    return 0;
}

// ---------------------------------------------------------------- the UI thread's side
static void start() {
    if (F.started) return;
    F.started = true;
    InitializeSRWLock(&F.lock);
    F.wake = CreateEventW(0, FALSE, FALSE, 0);
    DWORD id = 0;
    F.thread = F.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
    if (F.thread) SetThreadPriority(F.thread, THREAD_PRIORITY_BELOW_NORMAL);
    else { F.st.state = FN_FAILED; wcopy(F.st.why, 220, L"Couldn't start the thread that talks to Tailscale."); }
}
void funnel_set(bool on, int port) {
    if (!on && !F.started) return;
    start();
    AcquireSRWLockExclusive(&F.lock);
    bool changed = F.wantOn != on || F.wantPort != port;
    F.wantOn = on; F.wantPort = port;
    if (changed && on && F.st.state == FN_OFF) F.st.state = FN_STARTING;
    if (changed && !on) { F.st.fresh = false; }
    ReleaseSRWLockExclusive(&F.lock);
    if (changed && F.wake) SetEvent(F.wake);
}
void funnel_retry() {
    if (!F.started) return;
    __atomic_store_n(&F.retry, 1, __ATOMIC_RELEASE);
    AcquireSRWLockExclusive(&F.lock); if (F.st.state == FN_FAILED || F.st.state == FN_APPROVE) F.st.state = FN_STARTING; ReleaseSRWLockExclusive(&F.lock);
    if (F.wake) SetEvent(F.wake);
}
void funnel_status(FunnelStatus& s) {
    if (!F.started) { mem_zero(&s, sizeof s); return; }
    AcquireSRWLockExclusive(&F.lock); s = F.st; ReleaseSRWLockExclusive(&F.lock);
}
void funnel_shutdown() {
    if (!F.started || !F.thread) return;
    F.stop = 1; SetEvent(F.wake);
    WaitForSingleObject(F.thread, 2000);   // a running command is ended within a tenth of a second
    CloseHandle(F.thread); F.thread = 0;
    wchar_t exe[MAX_PATH];
    if (F.ours && find_tailscale(exe, MAX_PATH)) { F.stop = 0; F.wantOn = false; run(exe, L"funnel --https=443 off", g_out, OUT_CAP, 4000, 0, 0); F.stop = 1; }
}
