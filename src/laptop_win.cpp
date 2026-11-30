// Laptop firmware controls through WMI (see laptop.h). COM and WMI are reached through their vtables; the
// method order comes from wbemcli.h. Dell's modes are read and set by fwsensors_win.cpp (it owns the AWCC
// connection); this file adds ASUS and Lenovo, the unified mode list, and Auto mode on game launch.
#include "win.h"
#include "util.h"
#include "laptop.h"
#include "fwsensors.h"

#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
typedef WCHAR* BSTR;
struct VARIANT { WORD vt, r1, r2, r3; union { LONG lVal; BSTR bstrVal; ULONGLONG pad[2]; }; };
static_assert(sizeof(VARIANT) == 24, "VARIANT");
enum { VT_I2 = 2, VT_I4 = 3, VT_BOOL = 11, VT_BSTR = 8, VT_UI1 = 17, VT_UI2 = 18, VT_UI4 = 19 };
#define WBEM_FLAG_RETURN_IMMEDIATELY 0x10
#define WBEM_FLAG_FORWARD_ONLY 0x20
#define WBEM_FLAG_NONSYSTEM_ONLY 0x40
#define WBEM_E_ACCESS_DENIED ((HRESULT)0x80041003)
#define E_ACCESSDENIED ((HRESULT)0x80070005)

typedef HRESULT (WINAPI *CoInitializeEx_t)(void*, DWORD);
typedef void    (WINAPI *CoUninitialize_t)(void);
typedef HRESULT (WINAPI *CoCreateInstance_t)(const GUID*, void*, DWORD, const GUID*, void**);
typedef HRESULT (WINAPI *CoSetProxyBlanket_t)(void*, DWORD, DWORD, WCHAR*, DWORD, DWORD, void*, DWORD);
typedef BSTR    (WINAPI *SysAllocString_t)(const WCHAR*);
typedef void    (WINAPI *SysFreeString_t)(BSTR);
typedef HRESULT (WINAPI *VariantClear_t)(VARIANT*);
static struct { CoInitializeEx_t init; CoUninitialize_t uninit; CoCreateInstance_t create; CoSetProxyBlanket_t blanket; SysAllocString_t alloc; SysFreeString_t free; VariantClear_t clear; } C;

template <class F> static F vfn(void* obj, int idx) { return (F)(*(void***)obj)[idx]; }
static void rel(void* o) { if (o) vfn<ULONG (WINAPI*)(void*)>(o, 2)(o); }
typedef HRESULT (WINAPI *Get_t)(void*, LPCWSTR, LONG, VARIANT*, LONG*, LONG*);
typedef HRESULT (WINAPI *Put_t)(void*, LPCWSTR, LONG, VARIANT*, LONG);
typedef HRESULT (WINAPI *BeginEnum_t)(void*, LONG);
typedef HRESULT (WINAPI *NextProp_t)(void*, LONG, BSTR*, VARIANT*, LONG*, LONG*);
typedef HRESULT (WINAPI *EnumNext_t)(void*, LONG, ULONG, void**, ULONG*);

// ---- WMI on ROOT\WMI
static void* g_svc;
static void set_blanket(void* proxy) { if (proxy && C.blanket) C.blanket(proxy, 10, 0, 0, 3, 3, 0, 0); }
static HRESULT wmi_connect() {
    static const GUID clsidLocator = {0x4590F811, 0x1D3A, 0x11D0, {0x89, 0x1F, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24}};
    static const GUID iidLocator   = {0xDC12A687, 0x737F, 0x11CF, {0x88, 0x4D, 0x00, 0xAA, 0x00, 0x4B, 0x2E, 0x24}};
    void* loc = 0;
    HRESULT hr = C.create(&clsidLocator, 0, 1, &iidLocator, &loc);
    if (hr < 0) return hr;
    BSTR ns = C.alloc(L"ROOT\\WMI");
    typedef HRESULT (WINAPI *Connect_t)(void*, BSTR, BSTR, BSTR, BSTR, LONG, BSTR, void*, void**);
    hr = vfn<Connect_t>(loc, 3)(loc, ns, 0, 0, 0, 0, 0, 0, &g_svc);
    C.free(ns); rel(loc);
    if (hr < 0) { g_svc = 0; return hr; }
    set_blanket(g_svc);
    return 0;
}
// A class we call methods on: its first instance's path (the instance the method runs on) and its class object.
struct WCls { wchar_t name[40]; BSTR path; void* cls; bool tried; };
static WCls g_cls[6]; static int g_clsN;
static WCls* wcls(const wchar_t* name) {
    for (int i = 0; i < g_clsN; i++) if (weq(g_cls[i].name, name)) return g_cls[i].path ? &g_cls[i] : 0;
    if (g_clsN >= 6) return 0;
    WCls& t = g_cls[g_clsN++]; mem_zero(&t, sizeof t); wcopy(t.name, 40, name); t.tried = true;
    BSTR cn = C.alloc(name); void* en = 0;
    typedef HRESULT (WINAPI *CreateInstanceEnum_t)(void*, BSTR, LONG, void*, void**);
    HRESULT hr = vfn<CreateInstanceEnum_t>(g_svc, 18)(g_svc, cn, WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY, 0, &en);
    if (hr >= 0 && en) {
        set_blanket(en);
        void* obj = 0; ULONG got = 0;
        if (vfn<EnumNext_t>(en, 4)(en, 3000, 1, &obj, &got) >= 0 && got == 1 && obj) {
            VARIANT v; mem_zero(&v, sizeof v);
            if (vfn<Get_t>(obj, 4)(obj, L"__RELPATH", 0, &v, 0, 0) >= 0 && v.vt == VT_BSTR && v.bstrVal) t.path = v.bstrVal; else C.clear(&v);
            rel(obj);
        }
        rel(en);
    }
    if (t.path) {
        typedef HRESULT (WINAPI *GetObject_t)(void*, BSTR, LONG, void*, void**, void**);
        hr = vfn<GetObject_t>(g_svc, 6)(g_svc, cn, 0, 0, &t.cls, 0);
        if (hr < 0 || !t.cls) { C.free(t.path); t.path = 0; t.cls = 0; }
    }
    C.free(cn);
    return t.path ? &t : 0;
}
// The names of a parameter list's properties, in the order WMI enumerates them (not the order they are declared in).
static int prop_names(void* obj, wchar_t names[][48], int max) {
    int n = 0;
    if (!obj || vfn<BeginEnum_t>(obj, 8)(obj, WBEM_FLAG_NONSYSTEM_ONLY) < 0) return 0;
    for (;;) {
        BSTR nm = 0; VARIANT v; mem_zero(&v, sizeof v);
        if (vfn<NextProp_t>(obj, 9)(obj, 0, &nm, &v, 0, 0) != 0 || !nm) { if (nm) C.free(nm); C.clear(&v); break; }
        if (n < max) wcopy(names[n++], 48, nm);
        C.free(nm); C.clear(&v);
    }
    vfn<void* (WINAPI*)(void*)>(obj, 10)(obj);   // EndEnumeration
    return n;
}
struct WArg { const wchar_t* name; u32 u; const wchar_t* s; bool idHint; };   // name 0: take it from the method's own list; s: a string, else u
struct WOut { bool has, isStr; u32 u; wchar_t s[96]; };
static bool out_read(void* out, WOut& o) {
    o.has = false; o.isStr = false; o.u = 0; o.s[0] = 0;
    if (!out || vfn<BeginEnum_t>(out, 8)(out, WBEM_FLAG_NONSYSTEM_ONLY) < 0) return false;
    bool haveRet = false; u32 retU = 0;
    for (;;) {
        BSTR nm = 0; VARIANT v; mem_zero(&v, sizeof v);
        if (vfn<NextProp_t>(out, 9)(out, 0, &nm, &v, 0, 0) != 0 || !nm) { if (nm) C.free(nm); C.clear(&v); break; }
        bool isRet = weq(nm, L"ReturnValue"); bool num = true; u32 val = 0;
        if (v.vt == VT_I4 || v.vt == VT_UI4) val = (u32)v.lVal; else if (v.vt == VT_UI1) val = *(u8*)&v.lVal; else if (v.vt == VT_I2 || v.vt == VT_UI2) val = *(u16*)&v.lVal;
        else if (v.vt == VT_BOOL) val = v.lVal ? 1 : 0; else num = false;
        if (isRet && num) { haveRet = true; retU = val; }
        else if (!o.has && num) { o.has = true; o.u = val; }
        else if (!o.has && v.vt == VT_BSTR && v.bstrVal) { o.has = true; o.isStr = true; wcopy(o.s, 96, v.bstrVal); }
        C.free(nm); C.clear(&v);
    }
    vfn<void* (WINAPI*)(void*)>(out, 10)(out);
    if (!o.has && haveRet) { o.has = true; o.u = retU; }
    return o.has;
}
static HRESULT g_lastHr;
// Calls cls.method with the arguments, returns the first output value. false: no such class or method, or the call failed (g_lastHr).
static bool wmi_exec(const wchar_t* cls, const wchar_t* method, WArg* a, int na, WOut* o) {
    g_lastHr = 0; WOut tmp; if (!o) o = &tmp; o->has = false;
    WCls* t = wcls(cls); if (!t) return false;
    typedef HRESULT (WINAPI *GetMethod_t)(void*, LPCWSTR, LONG, void**, void**);
    typedef HRESULT (WINAPI *Spawn_t)(void*, LONG, void**);
    typedef HRESULT (WINAPI *ExecMethod_t)(void*, BSTR, BSTR, LONG, void*, void*, void**, void**);
    void *inSig = 0, *in = 0, *out = 0; bool ok = false;
    if (vfn<GetMethod_t>(t->cls, 19)(t->cls, method, 0, &inSig, 0) < 0) return false;
    if (na > 0) {
        if (!inSig || vfn<Spawn_t>(inSig, 15)(inSig, 0, &in) < 0 || !in) { rel(in); rel(inSig); return false; }
        wchar_t names[4][48]; int nn = prop_names(inSig, names, 4);
        if (nn < na) { rel(in); rel(inSig); return false; }
        int idIdx = 0; if (na == 2) { idIdx = -1; for (int i = 0; i < 2; i++) if (idIdx < 0 && wfind_ci(names[i], L"id")) idIdx = i; if (idIdx < 0) idIdx = 0; }   // the device ID is the one named ...ID
        int next = 0;
        for (int i = 0; i < na; i++) {
            const wchar_t* nm = a[i].name;
            if (!nm) { if (na == 2) nm = names[a[i].idHint ? idIdx : 1 - idIdx]; else nm = names[next++]; }
            VARIANT v; mem_zero(&v, sizeof v);
            if (a[i].s) { v.vt = VT_BSTR; v.bstrVal = C.alloc(a[i].s); } else { v.vt = VT_I4; v.lVal = (LONG)a[i].u; }
            HRESULT hr = vfn<Put_t>(in, 5)(in, nm, 0, &v, 0);
            C.clear(&v);
            if (hr < 0) { rel(in); rel(inSig); return false; }
        }
    }
    BSTR m = C.alloc(method);
    g_lastHr = vfn<ExecMethod_t>(g_svc, 24)(g_svc, t->path, m, 0, 0, in, &out, 0);
    C.free(m);
    if (g_lastHr >= 0) { ok = true; out_read(out, *o); }
    rel(out); rel(in); rel(inSig);
    return ok;
}
// Every instance's string property (Lenovo's BIOS settings list).
static int wmi_strings(const wchar_t* cls, const wchar_t* prop, wchar_t (*out)[96], int max) {
    BSTR cn = C.alloc(cls); void* en = 0; int n = 0;
    typedef HRESULT (WINAPI *CreateInstanceEnum_t)(void*, BSTR, LONG, void*, void**);
    HRESULT hr = vfn<CreateInstanceEnum_t>(g_svc, 18)(g_svc, cn, WBEM_FLAG_RETURN_IMMEDIATELY | WBEM_FLAG_FORWARD_ONLY, 0, &en);
    C.free(cn);
    if (hr < 0 || !en) return 0;
    set_blanket(en);
    while (n < max) {
        void* obj = 0; ULONG got = 0;
        if (vfn<EnumNext_t>(en, 4)(en, 3000, 1, &obj, &got) < 0 || got != 1 || !obj) break;
        VARIANT v; mem_zero(&v, sizeof v);
        if (vfn<Get_t>(obj, 4)(obj, prop, 0, &v, 0, 0) >= 0 && v.vt == VT_BSTR && v.bstrVal) wcopy(out[n++], 96, v.bstrVal);
        C.clear(&v); rel(obj);
    }
    rel(en);
    return n;
}

// ---- ASUS (AsusAtkWmi_WMNB: DSTS reads a device, DEVS writes one)
static bool asus_get(u32 dev, int* val) {
    WArg a = {0, dev, 0, true}; WOut o;
    return wmi_exec(L"AsusAtkWmi_WMNB", L"DSTS", &a, 1, &o) && o.has && !o.isStr && lap_asus_status(o.u, val);
}
static bool asus_set(u32 dev, int val) {
    WArg a[2] = {{0, dev, 0, true}, {0, (u32)val, 0, false}}; WOut o;
    if (!wmi_exec(L"AsusAtkWmi_WMNB", L"DEVS", a, 2, &o)) return false;
    int back = -1; return (asus_get(dev, &back) && back == val) || (o.has && !o.isStr && o.u == 1);
}
// ---- Lenovo (LENOVO_GAMEZONE_DATA smart fan mode; the BIOS settings interface for Conservation Mode)
static bool lenovo_get(int* mode) {
    WOut o; if (!wmi_exec(L"LENOVO_GAMEZONE_DATA", L"GetSmartFanMode", 0, 0, &o) || !o.has || o.isStr || o.u < 1 || o.u > 3) return false;
    *mode = (int)o.u; return true;
}
static bool lenovo_set(int mode) { WArg a = {0, (u32)mode, 0, false}; return wmi_exec(L"LENOVO_GAMEZONE_DATA", L"SetSmartFanMode", &a, 1, 0); }
static int lenovo_conservation() {   // -1 the BIOS doesn't list it, 0 off, 1 on
    static wchar_t list[48][96]; int n = wmi_strings(L"Lenovo_BiosSetting", L"CurrentSetting", list, 48);
    for (int i = 0; i < n; i++) { int r = lap_lenovo_setting(list[i], L"ConservationMode"); if (r >= 0) return r; }
    return -1;
}
static bool lenovo_set_conservation(bool on) {
    WArg a = {L"parameter", 0, on ? L"ConservationMode,Enable;" : L"ConservationMode,Disable;", false}; WOut o;
    if (!wmi_exec(L"Lenovo_SetBiosSetting", L"SetBiosSetting", &a, 1, &o)) return false;
    WArg b = {L"parameter", 0, L"", false}; wmi_exec(L"Lenovo_SaveBiosSettings", L"SaveBiosSettings", &b, 1, 0);
    return lenovo_conservation() == (on ? 1 : 0);
}

// ---- a game in front: it covers its whole monitor (full screen or borderless) and isn't a program that goes full screen for other reasons
struct LMonInfo { DWORD cb; RECT mon, work; DWORD flags; };
static bool game_in_front() {
    HWND fg = GetForegroundWindow(); if (!fg) return false;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (!pid || pid == GetCurrentProcessId()) return false;
    wchar_t cls[40]; cls[0] = 0; GetClassNameW(fg, cls, 40);
    if (weq(cls, L"Progman") || weq(cls, L"WorkerW") || weq(cls, L"Shell_TrayWnd") || weq(cls, L"Shell_SecondaryTrayWnd")) return false;
    LMonInfo mi; mem_zero(&mi, sizeof mi); mi.cb = sizeof mi;
    HANDLE mon = MonitorFromWindow(fg, 2 /* MONITOR_DEFAULTTONEAREST */);
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;
    RECT r; if (!GetWindowRect(fg, &r)) return false;
    if (!(r.left <= mi.mon.left && r.top <= mi.mon.top && r.right >= mi.mon.right && r.bottom >= mi.mon.bottom)) return false;
    wchar_t path[260]; path[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) { DWORD n = 260; if (!QueryFullProcessImageNameW(h, 0, path, &n)) path[0] = 0; CloseHandle(h); }
    if (!path[0]) return true;   // a program we may not look at (often a game under anti-cheat) that covers the screen
    const wchar_t* base = path; for (const wchar_t* p = path; *p; p++) if (*p == '\\' || *p == '/') base = p + 1;
    return lap_game_exe_ok(base);
}

// ---- state
static struct {
    SRWLOCK lock; LapView pub;                // what the worker found (non-Dell); guarded by lock
    HANDLE thread, wake; volatile LONG stop;
    volatile LONG modeReq, chargeReq;         // (request ID << 8) | index + 1, and (request ID << 8) | percent; 0 = none
    volatile LONG autoOn; LapAuto au;
    volatile LONG watched;                    // something on screen (or a phone) shows the firmware's mode: read it every 2.5 s, else every 15 s
    LONG nextId; bool started, laptop; int vendor;
    volatile LONG dellReq;                    // the last mode request sent to the Dell reader
} L;

static void dell_fill(LapView& v) {
    BoardSensors bs; fw_sensors_get(bs);
    v.modeN = 0; v.cur = -1;
    if (bs.state != BSS_OK) { v.state = bs.state == BSS_STARTING ? LAPS_STARTING : bs.state == BSS_DENIED ? LAPS_DENIED : LAPS_ABSENT; return; }
    v.modeN = lap_dell_modes(bs.prof, bs.profN, bs.gmode >= 0, v.mode);
    v.cur = lap_find_native(v.mode, v.modeN, bs.curProf);
    v.state = v.modeN ? LAPS_OK : LAPS_ABSENT;
    LONG req = L.dellReq;
    v.busy = req && bs.setDone != req;
    if (req && !v.busy) v.lastErr = bs.lastSetErr;
}
static void publish(const LapView& v) { AcquireSRWLockExclusive(&L.lock); L.pub = v; ReleaseSRWLockExclusive(&L.lock); }
static bool apply_native(LapView& pv, int idx) {   // runs a mode change on the right backend; false if it was refused
    if (idx < 0 || idx >= pv.modeN) return false;
    int nat = pv.mode[idx].native;
    if (L.vendor == LAPV_ASUS) return asus_set(ASUS_DEV_THERMAL, nat);
    if (L.vendor == LAPV_LENOVO) return lenovo_set(nat);
    return false;
}
static void refresh(LapView& pv) {   // reads the mode and the charge limit back from the firmware
    if (L.vendor == LAPV_ASUS) {
        int v = 0;
        if (asus_get(ASUS_DEV_THERMAL, &v)) pv.cur = lap_find_native(pv.mode, pv.modeN, v);
        if (pv.chargeOk && asus_get(ASUS_DEV_CHARGE, &v)) pv.charge = v >= 20 && v <= 100 ? v : 100;
    } else if (L.vendor == LAPV_LENOVO) {
        int m = 0; if (lenovo_get(&m)) pv.cur = lap_find_native(pv.mode, pv.modeN, m);
        if (pv.chargeOk) { int c = lenovo_conservation(); if (c >= 0) pv.charge = c ? 0 : 100; }
    }
}
static DWORD WINAPI worker(void*) {
    LapView pv; mem_zero(&pv, sizeof pv); pv.laptop = true; pv.vendor = L.vendor; pv.cur = -1; pv.charge = -1; pv.lastErr = -1; pv.state = LAPS_STARTING;
    HMODULE ole = LoadLibraryExW(L"ole32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32), aut = LoadLibraryExW(L"oleaut32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    bool com = false, wmi = false;
    if (L.vendor == LAPV_ASUS || L.vendor == LAPV_LENOVO) {
        if (ole && aut) {
            C.init = (CoInitializeEx_t)GetProcAddress(ole, "CoInitializeEx"); C.uninit = (CoUninitialize_t)GetProcAddress(ole, "CoUninitialize");
            C.create = (CoCreateInstance_t)GetProcAddress(ole, "CoCreateInstance"); C.blanket = (CoSetProxyBlanket_t)GetProcAddress(ole, "CoSetProxyBlanket");
            C.alloc = (SysAllocString_t)GetProcAddress(aut, "SysAllocString"); C.free = (SysFreeString_t)GetProcAddress(aut, "SysFreeString"); C.clear = (VariantClear_t)GetProcAddress(aut, "VariantClear");
        }
        if (!ole || !aut || !C.init || !C.uninit || !C.create || !C.blanket || !C.alloc || !C.free || !C.clear) pv.state = LAPS_ABSENT;
        else if (C.init(0, 0) < 0) pv.state = LAPS_ABSENT;
        else {
            com = true; HRESULT hr = wmi_connect();
            if (hr < 0) pv.state = (hr == WBEM_E_ACCESS_DENIED || hr == E_ACCESSDENIED) ? LAPS_DENIED : LAPS_ABSENT;
            else {
                wmi = true; pv.state = LAPS_ABSENT;
                // read before offering anything: a control the firmware doesn't answer stays hidden
                if (L.vendor == LAPV_ASUS) {
                    int v = 0;
                    if (asus_get(ASUS_DEV_THERMAL, &v) && v >= 0 && v <= 2) { pv.modeN = lap_asus_modes(pv.mode); pv.state = LAPS_OK; }
                    if (asus_get(ASUS_DEV_CHARGE, &v)) { pv.chargeOk = true; pv.state = LAPS_OK; }
                } else {
                    int m = 0;
                    if (lenovo_get(&m)) { pv.modeN = lap_lenovo_modes(pv.mode); pv.state = LAPS_OK; }
                    if (lenovo_conservation() >= 0) { pv.chargeOk = true; pv.chargeFixed = true; pv.state = LAPS_OK; }
                }
                refresh(pv);
            }
        }
    }
    publish(pv);
    u64 next = GetTickCount64() + 2000;
    while (!L.stop) {
        bool changed = false;
        LONG rq = __atomic_exchange_n(&L.modeReq, 0, __ATOMIC_ACQ_REL);
        if (rq) {
            int idx = (int)(rq & 0xFF) - 1;
            if (L.vendor == LAPV_DELL) { LapView d; mem_zero(&d, sizeof d); dell_fill(d); if (idx >= 0 && idx < d.modeN) L.dellReq = fw_sensors_set_mode(d.mode[idx].native); }
            else { pv.busy = true; publish(pv); pv.lastErr = wmi && apply_native(pv, idx) ? 0 : 1; refresh(pv); pv.busy = false; changed = true; }
        }
        LONG cq = __atomic_exchange_n(&L.chargeReq, 0, __ATOMIC_ACQ_REL);
        if (cq && wmi && pv.chargeOk) {
            int pct = (int)(cq & 0xFF); bool ok = false;
            pv.busy = true; publish(pv);
            if (L.vendor == LAPV_ASUS) ok = asus_set(ASUS_DEV_CHARGE, pct);
            else if (L.vendor == LAPV_LENOVO) ok = lenovo_set_conservation(pct < 100);
            pv.lastErr = ok ? 0 : 1; refresh(pv); pv.busy = false; changed = true;
        }
        // Auto mode on game launch: a game seen for a second turns the top mode on; gone for a second and a half, the quiet one
        bool game = L.autoOn && game_in_front();
        int act = lap_auto_step(L.au, game, GetTickCount64());
        if (act != LAA_NONE) {
            LapView d; mem_zero(&d, sizeof d);
            if (L.vendor == LAPV_DELL) dell_fill(d); else d = pv;
            int idx = lap_find_flag(d.mode, d.modeN, act == LAA_ENGAGE);
            if (idx >= 0 && d.state == LAPS_OK) {
                if (L.vendor == LAPV_DELL) L.dellReq = fw_sensors_set_mode(d.mode[idx].native);
                else if (wmi) { apply_native(pv, idx); refresh(pv); changed = true; }
            }
        }
        u64 now = GetTickCount64();
        if (wmi && now >= next && !changed) { refresh(pv); changed = true; next = now + (L.watched ? 2500 : 15000); }   // a firmware (WMI) query costs CPU in Windows' WMI host too
        else if (L.watched && next > now + 2500) next = now;   // just came on screen: read now
        if (changed) publish(pv);
        {   // requests set the event, so an idle wait can be long: one wake-up per firmware read instead of one every 1.5 s
            u64 t = GetTickCount64(); DWORD cap = L.watched ? 1500 : 15000;
            DWORD w = !wmi ? cap : next > t ? (next - t > cap ? cap : (DWORD)(next - t)) : 0;
            WaitForSingleObject(L.wake, L.autoOn || L.au.engaged ? 400 : w); }
    }
    if (L.au.engaged && wmi) { int idx = lap_find_flag(pv.mode, pv.modeN, false); if (idx >= 0) apply_native(pv, idx); }   // leaves the game mode behind: back to quiet
    if (com) C.uninit();
    return 0;
}

void lap_init(bool laptop, int vendor, bool autoOn) {
    L.laptop = laptop; L.vendor = vendor; L.autoOn = autoOn ? 1 : 0;
    if (!laptop || L.started) return;
    InitializeSRWLock(&L.lock);
    L.pub.laptop = true; L.pub.vendor = vendor; L.pub.cur = -1; L.pub.charge = -1; L.pub.lastErr = -1;
    L.pub.state = (vendor == LAPV_DELL || vendor == LAPV_ASUS || vendor == LAPV_LENOVO) ? LAPS_STARTING : LAPS_UNSUPPORTED;
    if (L.pub.state == LAPS_UNSUPPORTED) return;
    L.started = true;
    if (vendor == LAPV_DELL) fw_sensors_poll(true, 5);   // Dell's modes come from that reader; starting it now lets Auto mode work before any page asks
    L.wake = CreateEventW(0, FALSE, FALSE, 0);
    DWORD id = 0; L.thread = L.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
    if (!L.thread) { L.started = false; L.pub.state = LAPS_ABSENT; }
    else SetThreadPriority(L.thread, THREAD_PRIORITY_BELOW_NORMAL);
}
bool lap_is_laptop() { return L.laptop; }
void lap_view(LapView& v) {
    mem_zero(&v, sizeof v); v.cur = -1; v.charge = -1; v.lastErr = -1; v.vendor = L.vendor; v.laptop = L.laptop;
    if (!L.laptop) return;
    v.state = LAPS_UNSUPPORTED;
    if (!L.started) { v.state = (L.vendor == LAPV_DELL || L.vendor == LAPV_ASUS || L.vendor == LAPV_LENOVO) ? LAPS_ABSENT : LAPS_UNSUPPORTED; }
    else {
        AcquireSRWLockExclusive(&L.lock); v = L.pub; ReleaseSRWLockExclusive(&L.lock);
        if (L.vendor == LAPV_DELL) dell_fill(v);
    }
    v.autoOn = L.autoOn != 0; v.autoEngaged = L.au.engaged;
}
int lap_set_mode(int idx) {
    if (!L.started || idx < 0 || idx >= LAP_MODES) return 0;
    if (++L.nextId > 0x7FFFFF) L.nextId = 1;
    __atomic_store_n(&L.modeReq, (L.nextId << 8) | (idx + 1), __ATOMIC_RELEASE);
    SetEvent(L.wake); return L.nextId;
}
int lap_set_charge(int percent) {
    if (!L.started || L.vendor == LAPV_DELL) return 0;
    if (percent > 100) percent = 100; if (percent < 1) percent = 1;
    if (++L.nextId > 0x7FFFFF) L.nextId = 1;
    __atomic_store_n(&L.chargeReq, (L.nextId << 8) | percent, __ATOMIC_RELEASE);
    SetEvent(L.wake); return L.nextId;
}
void lap_set_auto(bool on) { L.autoOn = on ? 1 : 0; if (L.wake) SetEvent(L.wake); }
void lap_watch(bool on) { LONG v = on ? 1 : 0; if (L.watched == v) return; L.watched = v; if (on && L.wake) SetEvent(L.wake); }
void lap_stop() {
    if (!L.started) return;
    if (L.vendor == LAPV_DELL && L.au.engaged) {   // the Dell reader is stopped right after this: put the quiet mode in first
        LapView d; mem_zero(&d, sizeof d); dell_fill(d);
        int idx = lap_find_flag(d.mode, d.modeN, false);
        if (idx >= 0) { int req = fw_sensors_set_mode(d.mode[idx].native); for (int i = 0; req && i < 30; i++) { BoardSensors bs; fw_sensors_get(bs); if (bs.setDone == req) break; Sleep(50); } }
    }
    L.stop = 1; SetEvent(L.wake);
    if (L.thread) { WaitForSingleObject(L.thread, 3000); CloseHandle(L.thread); L.thread = 0; }
}
