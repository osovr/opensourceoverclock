// Laptop firmware sensors through WMI (see fwsensors.h). COM and WMI are reached through their vtables;
// the method order comes from wbemcli.h (IWbemLocator, IWbemServices, IWbemClassObject, IEnumWbemClassObject).
#include "win.h"
#include "util.h"
#include "fwsensors.h"
#include "fwparse.h"

#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
typedef WCHAR* BSTR;
struct SAFEARRAYBOUND { ULONG cElements; LONG lLbound; };
struct SAFEARRAY { WORD cDims, fFeatures; ULONG cbElements, cLocks; void* pvData; SAFEARRAYBOUND rgsabound[1]; };
static_assert(__builtin_offsetof(SAFEARRAY, pvData) == 16 && sizeof(SAFEARRAY) == 32, "SAFEARRAY");
struct VARIANT { WORD vt, r1, r2, r3; union { LONG lVal; BSTR bstrVal; SAFEARRAY* parray; ULONGLONG pad[2]; }; };
static_assert(sizeof(VARIANT) == 24, "VARIANT");
enum { VT_EMPTY = 0, VT_I4 = 3, VT_BSTR = 8, VT_UI1 = 17, VT_UI4 = 19, VT_ARRAY = 0x2000 };
#define WBEM_FLAG_RETURN_IMMEDIATELY 0x10
#define WBEM_FLAG_FORWARD_ONLY 0x20
#define WBEM_E_ACCESS_DENIED ((HRESULT)0x80041003)
#define E_ACCESSDENIED ((HRESULT)0x80070005)

typedef HRESULT (WINAPI *CoInitializeEx_t)(void*, DWORD);
typedef void    (WINAPI *CoUninitialize_t)(void);
typedef HRESULT (WINAPI *CoCreateInstance_t)(const GUID*, void*, DWORD, const GUID*, void**);
typedef HRESULT (WINAPI *CoSetProxyBlanket_t)(void*, DWORD, DWORD, WCHAR*, DWORD, DWORD, void*, DWORD);
typedef BSTR    (WINAPI *SysAllocString_t)(const WCHAR*);
typedef void    (WINAPI *SysFreeString_t)(BSTR);
typedef HRESULT (WINAPI *VariantClear_t)(VARIANT*);
static struct {
    CoInitializeEx_t init; CoUninitialize_t uninit; CoCreateInstance_t create; CoSetProxyBlanket_t blanket;
    SysAllocString_t alloc; SysFreeString_t free; VariantClear_t clear;
} C;

template <class F> static F vfn(void* obj, int idx) { return (F)(*(void***)obj)[idx]; }
static void rel(void* o) { if (o) vfn<ULONG (WINAPI*)(void*)>(o, 2)(o); }

// ---- the WMI calls OSOVR makes
static void* g_svc;   // IWbemServices on ROOT\WMI (worker thread only)
static HRESULT g_lastHr;   // result of the last ExecMethod, to tell "refused" from "not there"

static void set_blanket(void* proxy) {   // RPC_C_AUTHN_WINNT, no authz, call level, impersonate, no flags
    if (proxy && C.blanket) C.blanket(proxy, 10, 0, 0, 3, 3, 0, 0);
}
static HRESULT wmi_connect() {
    static const GUID clsidLocator = {0x4590F811, 0x1D3A, 0x11D0, {0x89, 0x1F, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24}};
    static const GUID iidLocator   = {0xDC12A687, 0x737F, 0x11CF, {0x88, 0x4D, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24}};
    void* loc = 0;
    HRESULT hr = C.create(&clsidLocator, 0, 1 /* CLSCTX_INPROC_SERVER */, &iidLocator, &loc);
    if (hr < 0) return hr;
    BSTR ns = C.alloc(L"ROOT\\WMI");
    typedef HRESULT (WINAPI *Connect_t)(void*, BSTR, BSTR, BSTR, BSTR, LONG, BSTR, void*, void**);
    hr = vfn<Connect_t>(loc, 3)(loc, ns, 0, 0, 0, 0, 0, 0, &g_svc);
    C.free(ns); rel(loc);
    if (hr < 0) { g_svc = 0; return hr; }
    set_blanket(g_svc);
    return 0;
}

struct WmiTarget { BSTR path; void* cls; };   // an ACPI WMI method class: its instance path and class object

static HRESULT wmi_find(const wchar_t* className, WmiTarget& t) {
    t.path = 0; t.cls = 0;
    BSTR cn = C.alloc(className);
    void* en = 0;
    typedef HRESULT (WINAPI *CreateInstanceEnum_t)(void*, BSTR, LONG, void*, void**);
    HRESULT hr = vfn<CreateInstanceEnum_t>(g_svc, 18)(g_svc, cn, WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY, 0, &en);
    if (hr >= 0 && en) {
        set_blanket(en);
        void* obj = 0; ULONG got = 0;
        typedef HRESULT (WINAPI *Next_t)(void*, LONG, ULONG, void**, ULONG*);
        hr = vfn<Next_t>(en, 4)(en, 5000, 1, &obj, &got);
        if (hr >= 0 && got == 1 && obj) {
            VARIANT v; mem_zero(&v, sizeof v);
            typedef HRESULT (WINAPI *Get_t)(void*, LPCWSTR, LONG, VARIANT*, LONG*, LONG*);
            if (vfn<Get_t>(obj, 4)(obj, L"__RELPATH", 0, &v, 0, 0) >= 0 && v.vt == VT_BSTR && v.bstrVal) t.path = v.bstrVal;   // keep the BSTR
            else C.clear(&v);
            rel(obj);
        } else if (hr >= 0) hr = 1;   // class exists, no instance
        rel(en);
    }
    if (t.path) {
        typedef HRESULT (WINAPI *GetObject_t)(void*, BSTR, LONG, void*, void**, void**);
        hr = vfn<GetObject_t>(g_svc, 6)(g_svc, cn, 0, 0, &t.cls, 0);
        if (hr < 0 || !t.cls) { C.free(t.path); t.path = 0; t.cls = 0; if (hr >= 0) hr = 1; }
    }
    C.free(cn);
    return t.path ? 0 : (hr < 0 ? hr : 1);
}
static void wmi_drop(WmiTarget& t) { if (t.path) C.free(t.path); rel(t.cls); t.path = 0; t.cls = 0; }

// Calls one method with its single u32 input (arg2). Returns the output object or 0.
static void* wmi_call(WmiTarget& t, const wchar_t* method, u32 arg) {
    if (!t.path) return 0;
    void *inSig = 0, *in = 0, *out = 0;
    typedef HRESULT (WINAPI *GetMethod_t)(void*, LPCWSTR, LONG, void**, void**);
    typedef HRESULT (WINAPI *Spawn_t)(void*, LONG, void**);
    typedef HRESULT (WINAPI *Put_t)(void*, LPCWSTR, LONG, VARIANT*, LONG);
    typedef HRESULT (WINAPI *ExecMethod_t)(void*, BSTR, BSTR, LONG, void*, void*, void**, void**);
    if (vfn<GetMethod_t>(t.cls, 19)(t.cls, method, 0, &inSig, 0) >= 0 && inSig &&
        vfn<Spawn_t>(inSig, 15)(inSig, 0, &in) >= 0 && in) {
        VARIANT v; mem_zero(&v, sizeof v); v.vt = VT_I4; v.lVal = (LONG)arg;
        if (vfn<Put_t>(in, 5)(in, L"arg2", 0, &v, 0) >= 0) {
            BSTR m = C.alloc(method);
            g_lastHr = vfn<ExecMethod_t>(g_svc, 24)(g_svc, t.path, m, 0, 0, in, &out, 0);
            if (g_lastHr < 0) out = 0;
            C.free(m);
        }
    }
    rel(in); rel(inSig);
    return out;
}
static bool out_u32(void* out, const wchar_t* name, u32* val) {
    if (!out) return false;
    VARIANT v; mem_zero(&v, sizeof v);
    typedef HRESULT (WINAPI *Get_t)(void*, LPCWSTR, LONG, VARIANT*, LONG*, LONG*);
    bool ok = vfn<Get_t>(out, 4)(out, name, 0, &v, 0, 0) >= 0 && (v.vt == VT_I4 || v.vt == VT_UI4);
    if (ok) *val = (u32)v.lVal;
    C.clear(&v);
    return ok;
}
// u32 method (AWCC style: arg2 in, argr out). Returns false on a call failure or a firmware error code.
static bool call_u32(WmiTarget& t, const wchar_t* method, u32 arg, u32* r) {
    void* out = wmi_call(t, method, arg);
    bool ok = out_u32(out, L"argr", r) && !awcc_failed(*r);
    rel(out);
    return ok;
}
// DDV byte-buffer method: RawSize and RawData out. Returns the byte count copied, or -1.
static int call_buf(WmiTarget& t, const wchar_t* method, u8* buf, int cap) {
    void* out = wmi_call(t, method, 0);
    if (!out) return -1;
    int n = -1; u32 size = 0;
    VARIANT v; mem_zero(&v, sizeof v);
    typedef HRESULT (WINAPI *Get_t)(void*, LPCWSTR, LONG, VARIANT*, LONG*, LONG*);
    if (out_u32(out, L"RawSize", &size) && vfn<Get_t>(out, 4)(out, L"RawData", 0, &v, 0, 0) >= 0 &&
        v.vt == (VT_ARRAY | VT_UI1) && v.parray && v.parray->cDims == 1 && v.parray->pvData) {
        u32 len = v.parray->rgsabound[0].cElements;
        if (size < len) len = size;
        if (len > (u32)cap) len = (u32)cap;
        const u8* src = (const u8*)v.parray->pvData;
        for (u32 i = 0; i < len; i++) buf[i] = src[i];
        n = (int)len;
    }
    C.clear(&v); rel(out);
    return n;
}

// ---- worker thread
static struct {
    SRWLOCK lock; BoardSensors pub;           // published results (guarded by lock)
    HANDLE thread, wake;
    volatile LONG stop, want, intervalMs;
    volatile LONG setReq;                     // pending mode change: (request ID << 8) | mode, 0 = none
    LONG nextId;
    bool started;
} W;

static void publish(const BoardSensors& b) {
    AcquireSRWLockExclusive(&W.lock);
    u64 seq = W.pub.seq + 1;
    W.pub = b; W.pub.seq = seq; W.pub.tick = GetTickCount64();
    ReleaseSRWLockExclusive(&W.lock);
}

struct AwccState { int fanId[8], fanN, tempId[16], tempN; };

static void awcc_discover(WmiTarget& aw, BoardSensors& b, AwccState& a) {
    u32 v = 0; AwccDesc d;
    a.fanN = a.tempN = 0;
    if (!call_u32(aw, L"Thermal_Information", awcc_arg(AWCC_SYS_DESC), &v) || !awcc_desc(v, d)) return;
    int total = d.fans + d.temps + d.unknown + d.modes;
    for (int idx = 0; idx < total && !W.stop; idx++) {
        u32 id = 0;
        if (!call_u32(aw, L"Thermal_Information", awcc_arg(AWCC_RES_ID, (u32)idx), &id)) {
            if (idx >= d.fans + d.temps + d.unknown) break;   // some firmware reports too many modes
            continue;
        }
        id &= 0xFF;
        if (idx < d.fans) { if (a.fanN < 8) a.fanId[a.fanN++] = (int)id; }
        else if (idx < d.fans + d.temps) { if (a.tempN < 16) a.tempId[a.tempN++] = (int)id; }
        else if (idx >= d.fans + d.temps + d.unknown) { if (awcc_mode_name((int)id) && b.profN < 16) b.prof[b.profN++] = (unsigned char)id; }
    }
}
static void awcc_labels(WmiTarget& aw, BoardSensors& b, const AwccState& a) {
    b.fanN = 0; b.tempN = 0;
    for (int i = 0; i < a.fanN && !W.stop; i++) {
        BoardFan& f = b.fan[b.fanN++]; mem_zero(&f, sizeof f);
        u32 cnt = 0, sid = 0, mx = 0;
        const wchar_t* lb = L"Fan";
        if (call_u32(aw, L"GetFanSensors", awcc_arg(AWCC_FAN_SENSOR_COUNT, (u32)a.fanId[i]), &cnt)) {
            if (cnt == 1 && call_u32(aw, L"GetFanSensors", awcc_arg(AWCC_FAN_SENSOR_ID, (u32)a.fanId[i], 0), &sid))
                lb = (sid & 0xFF) == AWCC_SENSOR_CPU ? L"CPU fan" : (sid & 0xFF) == AWCC_SENSOR_GPU ? L"GPU fan" : L"Fan";
            else if (cnt > 1) lb = L"Shared fan";
        }
        wcopy(f.label, 40, lb); label_unique(b.fan, b.fanN - 1, f.label, 40);
        if (call_u32(aw, L"Thermal_Information", awcc_arg(AWCC_FAN_MAX, (u32)a.fanId[i]), &mx) && mx > 0 && mx < 20000) f.maxRpm = (int)mx;
    }
    for (int i = 0; i < a.tempN; i++) {
        BoardTemp& t = b.temp[b.tempN++]; mem_zero(&t, sizeof t);
        int id = a.tempId[i];
        wchar_t lb[32]; WB w(lb, 32);
        if (id == AWCC_SENSOR_CPU) w.s(L"CPU"); else if (id == AWCC_SENSOR_GPU) w.s(L"GPU"); else w.s(L"Sensor 0x").hex((u64)id, 2);
        wcopy(t.label, 32, lb); label_unique(b.temp, b.tempN - 1, t.label, 32);
    }
}
static void awcc_read(WmiTarget& aw, BoardSensors& b, const AwccState& a) {
    for (int i = 0; i < a.fanN && i < b.fanN; i++) {
        u32 r = 0; b.fan[i].rpm = call_u32(aw, L"Thermal_Information", awcc_arg(AWCC_FAN_RPM, (u32)a.fanId[i]), &r) && r < 30000 ? (int)r : -1;
    }
    for (int i = 0; i < a.tempN && i < b.tempN; i++) {
        u32 r = 0; b.temp[i].c = call_u32(aw, L"Thermal_Information", awcc_arg(AWCC_TEMP, (u32)a.tempId[i]), &r) && r > 0 && r < 125 ? (int)r : -1;
    }
}
static void awcc_mode(WmiTarget& aw, BoardSensors& b) {
    u32 r = 0;
    b.curProf = call_u32(aw, L"Thermal_Information", awcc_arg(AWCC_CUR_MODE), &r) ? (int)(r & 0xFF) : -1;
}
// Dell's game-shift switch, which G-Mode (mode 0xAB) goes with: operation 2 reads it (0 off, 1 on), operation 1
// toggles it. Read first and toggle only when it isn't already what we want. -1: the method isn't there.
static int game_shift_get(WmiTarget& aw) { u32 r = 0; return call_u32(aw, L"GameShiftStatus", 2, &r) && r <= 1 ? (int)r : -1; }
static bool game_shift_set(WmiTarget& aw, int want) {
    int cur = game_shift_get(aw); if (cur < 0) return false;
    if (cur != want) { u32 r = 0; if (!call_u32(aw, L"GameShiftStatus", 1, &r)) return false; cur = game_shift_get(aw); }
    return cur == want;
}
// First read (first = true) sets up the lists. Later reads update them; a read that fails marks its
// values missing (-1) instead of showing the old ones again.
static bool ddv_read(WmiTarget& ddv, BoardSensors& b, bool first) {
    u8 buf[256];
    BoardFan fans[8]; BoardTemp temps[16];
    int nf = call_buf(ddv, L"FanSensorInformation", buf, sizeof buf);
    nf = nf > 0 ? ddv_parse_fans(buf, nf, fans, 8) : -1;
    int nt = call_buf(ddv, L"ThermalSensorInformation", buf, sizeof buf);
    nt = nt > 0 ? ddv_parse_temps(buf, nt, temps, 16) : -1;
    if (first) {
        if (nf <= 0 && nt <= 0) return false;
        b.fanN = nf > 0 ? nf : 0; for (int i = 0; i < b.fanN; i++) b.fan[i] = fans[i];
        b.tempN = nt > 0 ? nt : 0; for (int i = 0; i < b.tempN; i++) b.temp[i] = temps[i];
        return true;
    }
    if (nf > 0) { b.fanN = nf; for (int i = 0; i < nf; i++) b.fan[i] = fans[i]; } else for (int i = 0; i < b.fanN; i++) b.fan[i].rpm = -1;
    if (nt > 0) { b.tempN = nt; for (int i = 0; i < nt; i++) b.temp[i] = temps[i]; } else for (int i = 0; i < b.tempN; i++) b.temp[i].c = -1;
    return nf > 0 || nt > 0;
}

static DWORD WINAPI worker(void*) {
    BoardSensors b; mem_zero(&b, sizeof b); b.curProf = -1; b.lastSetErr = -1; b.gmode = -1; b.state = BSS_STARTING;
    HMODULE ole = LoadLibraryExW(L"ole32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE aut = LoadLibraryExW(L"oleaut32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    C.init = (CoInitializeEx_t)GetProcAddress(ole, "CoInitializeEx");
    C.uninit = (CoUninitialize_t)GetProcAddress(ole, "CoUninitialize");
    C.create = (CoCreateInstance_t)GetProcAddress(ole, "CoCreateInstance");
    C.blanket = (CoSetProxyBlanket_t)GetProcAddress(ole, "CoSetProxyBlanket");
    C.alloc = (SysAllocString_t)GetProcAddress(aut, "SysAllocString");
    C.free = (SysFreeString_t)GetProcAddress(aut, "SysFreeString");
    C.clear = (VariantClear_t)GetProcAddress(aut, "VariantClear");
    bool com = false;
    WmiTarget ddv = {0, 0}, aw = {0, 0};
    AwccState as; mem_zero(&as, sizeof as);
    if (!ole || !aut || !C.init || !C.uninit || !C.create || !C.blanket || !C.alloc || !C.free || !C.clear) b.state = BSS_FAILED;
    else if (C.init(0, 0 /* COINIT_MULTITHREADED */) < 0) b.state = BSS_FAILED;
    else {
        com = true;
        HRESULT hr = wmi_connect();
        if (hr < 0) b.state = (hr == WBEM_E_ACCESS_DENIED || hr == E_ACCESSDENIED) ? BSS_DENIED : BSS_FAILED;
        else {
            HRESULT h1 = wmi_find(L"DDVWmiMethodFunction", ddv), h2 = wmi_find(L"AWCCWmiMethodFunction", aw);
            bool denied = h1 == WBEM_E_ACCESS_DENIED || h1 == E_ACCESSDENIED || h2 == WBEM_E_ACCESS_DENIED || h2 == E_ACCESSDENIED;
            if (aw.path) { awcc_discover(aw, b, as); awcc_mode(aw, b); b.gmode = game_shift_get(aw); }
            if (ddv.path && !W.stop && ddv_read(ddv, b, true)) b.source = BS_DDV;
            else if (aw.path && !W.stop && (as.fanN || as.tempN)) { awcc_labels(aw, b, as); if (!W.stop) awcc_read(aw, b, as); b.source = BS_AWCC; }
            denied = denied || g_lastHr == WBEM_E_ACCESS_DENIED || g_lastHr == E_ACCESSDENIED;
            if (b.source != BS_NONE || b.profN) b.state = BSS_OK;
            else b.state = denied ? BSS_DENIED : BSS_ABSENT;
        }
    }
    publish(b);
    u64 next = GetTickCount64() + (u64)W.intervalMs;
    while (!W.stop && b.state == BSS_OK) {
        LONG req = __atomic_exchange_n(&W.setReq, 0, __ATOMIC_ACQ_REL);
        if (req) {
            int mode = (int)(req & 0xFF), id = (int)(req >> 8);
            u32 r = 0;
            bool listed = false; for (int i = 0; i < b.profN; i++) if (b.prof[i] == mode) listed = true;
            bool ok = false;
            if (aw.path && mode == 0xAB) {   // G-Mode: the thermal mode, then the game-shift switch on
                ok = b.gmode >= 0 && call_u32(aw, L"Thermal_Control", awcc_arg(AWCC_SET_MODE, 0xAB), &r) && game_shift_set(aw, 1);
            } else if (aw.path && listed) {   // leaving G-Mode first turns the game-shift switch off
                bool left = b.gmode != 1 || game_shift_set(aw, 0);
                ok = left && call_u32(aw, L"Thermal_Control", awcc_arg(AWCC_SET_MODE, (u32)mode), &r);
            }
            b.lastSetErr = ok ? 0 : 1;
            if (aw.path) { awcc_mode(aw, b); if (b.gmode >= 0) b.gmode = game_shift_get(aw); }
            b.setDone = id;
            publish(b);
        }
        u64 now = GetTickCount64();
        if (W.want && now >= next) {
            if (b.source == BS_DDV) ddv_read(ddv, b, false);
            else if (b.source == BS_AWCC) awcc_read(aw, b, as);
            if (aw.path && b.profN) awcc_mode(aw, b);
            publish(b);
            next = now + (u64)W.intervalMs;
        }
        u64 wait = W.want ? (next > now ? next - now : 0) : 60000;
        WaitForSingleObject(W.wake, (DWORD)(wait > 60000 ? 60000 : wait));
    }
    wmi_drop(ddv); wmi_drop(aw);
    rel(g_svc); g_svc = 0;
    if (com) C.uninit();
    return 0;
}

void fw_sensors_poll(bool want, int intervalSec) {
    if (intervalSec < 1) intervalSec = 1;
    W.intervalMs = intervalSec * 1000;
    LONG was = W.want; W.want = want ? 1 : 0;
    if (want && !W.started) {
        W.started = true; W.setReq = 0;
        InitializeSRWLock(&W.lock);
        W.pub.state = BSS_STARTING; W.pub.curProf = -1; W.pub.lastSetErr = -1; W.pub.gmode = -1;
        W.wake = CreateEventW(0, FALSE, FALSE, 0);
        DWORD id = 0;
        W.thread = W.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
        if (!W.thread) { W.pub.state = BSS_FAILED; return; }
        SetThreadPriority(W.thread, THREAD_PRIORITY_BELOW_NORMAL);
    } else if (want && !was && W.wake) SetEvent(W.wake);   // read right away when a tab that shows them opens
}
void fw_sensors_get(BoardSensors& out) {
    if (!W.started) { mem_zero(&out, sizeof out); out.state = BSS_STARTING; out.curProf = -1; out.lastSetErr = -1; out.gmode = -1; return; }
    AcquireSRWLockExclusive(&W.lock);
    out = W.pub;
    ReleaseSRWLockExclusive(&W.lock);
}
int fw_sensors_set_mode(int mode) {
    if (!W.started || !W.thread || mode < 0 || mode > 255) return 0;
    if (++W.nextId > 0x7FFFFF) W.nextId = 1;
    __atomic_store_n(&W.setReq, (W.nextId << 8) | mode, __ATOMIC_RELEASE);
    SetEvent(W.wake);
    return W.nextId;
}
void fw_sensors_stop() {
    if (!W.started) return;
    W.stop = 1;
    if (W.wake) SetEvent(W.wake);
    if (W.thread) { WaitForSingleObject(W.thread, 2000); CloseHandle(W.thread); W.thread = 0; }
}
const wchar_t* fw_mode_name(int id) { return awcc_mode_name(id); }
