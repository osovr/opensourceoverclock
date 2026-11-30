// A real-time event trace session ("OSOVR frame counter") with three providers enabled: DXGI and Direct3D 9
// (their present events) and the graphics kernel (its present event, for OpenGL and Vulkan). Each event that
// marks a present adds a time to that program's list (fpsparse.h). advapi32's trace functions are loaded the
// first time it starts.
#include "win.h"
#include "fps.h"
#include "fpsparse.h"

template <class F> static F fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }

typedef u64 TRACEHANDLE;
typedef ULONG (WINAPI *StartTrace_t)(TRACEHANDLE*, LPCWSTR, void*);
typedef ULONG (WINAPI *ControlTrace_t)(TRACEHANDLE, LPCWSTR, void*, ULONG);
typedef ULONG (WINAPI *EnableTraceEx2_t)(TRACEHANDLE, const GUID*, ULONG, BYTE, ULONGLONG, ULONGLONG, ULONG, void*);
typedef TRACEHANDLE (WINAPI *OpenTrace_t)(void*);
typedef ULONG (WINAPI *ProcessTrace_t)(TRACEHANDLE*, ULONG, void*, void*);
typedef ULONG (WINAPI *CloseTrace_t)(TRACEHANDLE);
static struct { StartTrace_t start; ControlTrace_t control; EnableTraceEx2_t enable; OpenTrace_t open; ProcessTrace_t process; CloseTrace_t close; bool tried, ok; } E;
static bool etw_load() {
    if (E.tried) return E.ok;
    E.tried = true;
    HMODULE a = sysdll(L"advapi32.dll");
    E.start = fn<StartTrace_t>(a, "StartTraceW"); E.control = fn<ControlTrace_t>(a, "ControlTraceW");
    E.enable = fn<EnableTraceEx2_t>(a, "EnableTraceEx2"); E.open = fn<OpenTrace_t>(a, "OpenTraceW");
    E.process = fn<ProcessTrace_t>(a, "ProcessTrace"); E.close = fn<CloseTrace_t>(a, "CloseTrace");
    E.ok = E.start && E.control && E.enable && E.open && E.process && E.close;
    return E.ok;
}

static const wchar_t kName[] = L"OSOVR frame counter";
enum { PROPS = 120, NAME_AT = PROPS, PROPS_TOTAL = PROPS + 64 * 2 };   // EVENT_TRACE_PROPERTIES, then the name
static void props_init(u8* p) {
    mem_zero(p, PROPS_TOTAL);
    u32 v;
    v = PROPS_TOTAL; mem_copy(p + 0, &v, 4);            // Wnode.BufferSize
    v = 1; mem_copy(p + 40, &v, 4);                     // Wnode.ClientContext: QPC time stamps
    v = 0x00020000; mem_copy(p + 44, &v, 4);            // Wnode.Flags: WNODE_FLAG_TRACED_GUID
    v = 64; mem_copy(p + 48, &v, 4);                    // BufferSize, KB
    v = 4; mem_copy(p + 52, &v, 4);                     // MinimumBuffers
    v = 32; mem_copy(p + 56, &v, 4);                    // MaximumBuffers
    v = 0x00000100; mem_copy(p + 64, &v, 4);            // LogFileMode: EVENT_TRACE_REAL_TIME_MODE
    v = 1; mem_copy(p + 68, &v, 4);                     // FlushTimer, seconds
    v = NAME_AT; mem_copy(p + 116, &v, 4);              // LoggerNameOffset
}

static struct {
    SRWLOCK lock; HANDLE thread; volatile LONG stop; bool started;
    int state; unsigned err;
    volatile LONG events;   // present events seen since the trace started (any program) — a diagnostic
    FpsTable t;
    TRACEHANDLE session, consumer;
    bool remote, ovWant;   // who needs the trace: the phone dashboard, the overlay
} F;

static void set_state(int s, unsigned err) { AcquireSRWLockExclusive(&F.lock); F.state = s; F.err = err; ReleaseSRWLockExclusive(&F.lock); }

// EVENT_RECORD: EventHeader.ProcessId at 12, TimeStamp at 16 (system time, 100 ns), ProviderId at 24, EventDescriptor.Id at 40
static void WINAPI on_event(void* rec) {
    const u8* e = (const u8*)rec;
    u16 id; mem_copy(&id, e + 40, 2);
    int kind = fps_kind(e + 24, id);
    if (kind == FPS_NONE) return;
    u32 pid; mem_copy(&pid, e + 12, 4);
    u64 t; mem_copy(&t, e + 16, 8);
    AcquireSRWLockExclusive(&F.lock);
    fps_add(F.t, pid, kind, t);
    F.events++;
    ReleaseSRWLockExclusive(&F.lock);
}

static ULONG enable(TRACEHANDLE s, const u8* guid, ULONGLONG keywords, const u16* ids, int n) {
    // ENABLE_TRACE_PARAMETERS (48 bytes, version 2) with an event ID filter; older Windows gets it without
    u8 params[48]; mem_zero(params, sizeof params);
    u8 filt[16]; mem_zero(filt, sizeof filt);
    u8 idf[4 + 2 * 8]; mem_zero(idf, sizeof idf);
    idf[0] = 1; u16 cnt = (u16)n; mem_copy(idf + 2, &cnt, 2);   // FilterIn, Count, Events[]
    for (int i = 0; i < n; i++) mem_copy(idf + 4 + 2 * i, &ids[i], 2);
    u64 ptr = (u64)(usize)idf; mem_copy(filt + 0, &ptr, 8);
    u32 size = 4 + 2 * (u32)n, type = 0x80000200; /* EVENT_FILTER_TYPE_EVENT_ID */ mem_copy(filt + 8, &size, 4); mem_copy(filt + 12, &type, 4);
    u32 ver = 2; mem_copy(params + 0, &ver, 4);
    u64 fp = (u64)(usize)filt; mem_copy(params + 32, &fp, 8);
    u32 one = 1; mem_copy(params + 40, &one, 4);
    ULONG r = E.enable(s, (const GUID*)guid, 1 /* EVENT_CONTROL_CODE_ENABLE_PROVIDER */, 4 /* TRACE_LEVEL_INFORMATION */, keywords, keywords, 0, params);
    if (r != 0) r = E.enable(s, (const GUID*)guid, 1, 4, keywords, keywords, 0, 0);
    return r;
}

static DWORD WINAPI worker(void*) {
    if (!etw_load()) { set_state(FPSS_FAILED, 127); return 0; }
    static u8 props[PROPS_TOTAL];
    props_init(props);
    TRACEHANDLE s = 0;
    ULONG r = E.start(&s, kName, props);
    if (r == 183 /* ERROR_ALREADY_EXISTS: left from an OSOVR that didn't close */) {
        props_init(props); E.control(0, kName, props, 1 /* EVENT_TRACE_CONTROL_STOP */);
        props_init(props); r = E.start(&s, kName, props);
    }
    if (r != 0) { set_state(r == 5 ? FPSS_NEED_ADMIN : FPSS_FAILED, r); return 0; }
    F.session = s;
    static const u16 dxgi[2] = {FPS_DXGI_PRESENT, FPS_DXGI_PRESENT_MPO}, d3d9[1] = {FPS_D3D9_PRESENT}, krnl[1] = {FPS_KRNL_PRESENT};
    // DXGI and D3D9: match any keyword (0) so their present events come through whatever keyword they carry; the
    // event-ID filter below keeps it to just the present events, so the volume stays tiny. DxgKrnl needs a
    // specific keyword, Base | Present and never the Performance keyword (PresentMon found filtering on the
    // Performance keyword has system-wide side effects), so it keeps its own.
    ULONG e1 = enable(s, kFpsDxgi, 0ull, dxgi, 2);
    ULONG e2 = enable(s, kFpsD3d9, 0ull, d3d9, 1);
    ULONG e3 = enable(s, kFpsDxgKrnl, 0x0000000008000001ull, krnl, 1);
    if (e1 && e2 && e3) { props_init(props); E.control(s, 0, props, 1); F.session = 0; set_state(FPSS_FAILED, e1); return 0; }
    // EVENT_TRACE_LOGFILEW (448 bytes): LoggerName at 8, ProcessTraceMode at 28, EventRecordCallback at 424
    static u8 lf[448]; mem_zero(lf, sizeof lf);
    u64 np = (u64)(usize)kName; mem_copy(lf + 8, &np, 8);
    u32 mode = 0x00000100 | 0x10000000; mem_copy(lf + 28, &mode, 4);   // PROCESS_TRACE_MODE_REAL_TIME | _EVENT_RECORD
    u64 cb = (u64)(usize)&on_event; mem_copy(lf + 424, &cb, 8);
    TRACEHANDLE c = E.open(lf);
    if (c == (TRACEHANDLE)~0ull) { props_init(props); E.control(s, 0, props, 1); F.session = 0; set_state(FPSS_FAILED, GetLastError()); return 0; }
    F.consumer = c;
    set_state(FPSS_ON, 0);
    E.process(&c, 1, 0, 0);   // until the session stops
    E.close(c); F.consumer = 0;
    return 0;
}

static void fps_run() {
    if (!F.started) { F.started = true; InitializeSRWLock(&F.lock); }
    if (F.thread) {
        if (WaitForSingleObject(F.thread, 0) != WAIT_OBJECT_0) return;   // running
        CloseHandle(F.thread); F.thread = 0;
        int st = F.state; if (st == FPSS_NEED_ADMIN || st == FPSS_FAILED) return;   // don't keep retrying a refusal
    }
    mem_zero(&F.t, sizeof F.t);
    F.events = 0;
    set_state(FPSS_STARTING, 0);
    DWORD id = 0;
    F.thread = CreateThread(0, 0, worker, 0, 0, &id);
    if (!F.thread) set_state(FPSS_FAILED, GetLastError());
    else SetThreadPriority(F.thread, THREAD_PRIORITY_BELOW_NORMAL);
}
static void fps_halt() {
    if (!F.started) return;
    if (F.session && etw_load()) { static u8 props[PROPS_TOTAL]; props_init(props); E.control(F.session, 0, props, 1); F.session = 0; }   // ProcessTrace returns
    if (F.thread) { WaitForSingleObject(F.thread, 3000); CloseHandle(F.thread); F.thread = 0; }
    set_state(FPSS_OFF, 0);
}
void fps_start() { if (!F.started) { F.started = true; InitializeSRWLock(&F.lock); } F.ovWant = true; fps_run(); }
void fps_stop() { F.ovWant = false; if (!F.remote) fps_halt(); }
void fps_remote(bool on) {
    if (!F.started) { if (!on) return; F.started = true; InitializeSRWLock(&F.lock); }
    if (F.remote == on) return;
    F.remote = on;
    if (on) fps_run(); else if (!F.ovWant) fps_halt();
}
int fps_state(unsigned* err) {
    if (!F.started) { if (err) *err = 0; return FPSS_OFF; }
    AcquireSRWLockExclusive(&F.lock); int s = F.state; if (err) *err = F.err; ReleaseSRWLockExclusive(&F.lock);
    return s;
}
unsigned fps_events() { return F.started ? (unsigned)F.events : 0; }
bool fps_get(unsigned pid, float& fps) {
    if (!F.started) return false;
    u64 now = 0; GetSystemTimeAsFileTime(&now);
    AcquireSRWLockExclusive(&F.lock);
    bool ok = F.state == FPSS_ON && fps_rate(F.t, pid, now, 10000000ull, fps);
    ReleaseSRWLockExclusive(&F.lock);
    return ok;
}
bool fps_frametimes_pid(float* ms, int max, int* n, unsigned long long* seq, float* fps, unsigned* pid) {
    *n = 0; *seq = 0; *fps = 0; if (pid) *pid = 0;
    if (!F.started) return false;
    u64 now = 0; GetSystemTimeAsFileTime(&now);
    DWORD fgPid = 0; HWND fg = GetForegroundWindow(); if (fg) GetWindowThreadProcessId(fg, &fgPid);
    AcquireSRWLockExclusive(&F.lock);
    bool ok = false;
    if (F.state == FPSS_ON) {
        int i = fps_pick(F.t, fgPid, now, 10000000ull * 5 / 2);
        if (i >= 0) {
            const FpsRing& r = F.t.p[i].rt.n >= 2 ? F.t.p[i].rt : F.t.p[i].kp;
            *n = fps_ring_ft(r, ms, max, 10000000ull); *seq = r.cnt; if (pid) *pid = F.t.p[i].pid;
            if (!fps_ring_rate(r, now, 10000000ull, 10000000ull * 5 / 2, *fps)) *fps = 0;
            ok = *n > 0;
        }
    }
    ReleaseSRWLockExclusive(&F.lock);
    return ok;
}
bool fps_frametimes(float* ms, int max, int* n, unsigned long long* seq, float* fps) { return fps_frametimes_pid(ms, max, n, seq, fps, 0); }
