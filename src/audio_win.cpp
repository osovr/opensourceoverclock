// Volume for the phone dashboard: the master volume of the default speakers, the program in front (the game),
// and Discord, through Windows' Core Audio. Called on the remote server's thread, where COM is already started.
#include "win.h"
#include "util.h"
#include "dash.h"

template <class F> static F vf(void* o, int i) { return (F)(*(void***)o)[i]; }
static void rel(void* o) { if (o) vf<ULONG (WINAPI*)(void*)>(o, 2)(o); }
static const GUID kClsidEnum = {0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}};
static const GUID kIidEnum   = {0xA95664D2, 0x9614, 0x4F35, {0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6}};
static const GUID kIidEpVol  = {0x5CDF2C82, 0x841E, 0x4546, {0x97, 0x22, 0x0C, 0xF7, 0x40, 0x78, 0x22, 0x9A}};
static const GUID kIidMgr2   = {0x77AA99A0, 0x1BD6, 0x484F, {0x8B, 0xC7, 0x2C, 0x65, 0x4C, 0x9A, 0x9B, 0x6F}};
static const GUID kIidCtl2   = {0xBFB7FF88, 0x7239, 0x4FC9, {0x8F, 0xA2, 0x07, 0xC9, 0x50, 0xBE, 0x9C, 0x6D}};
static const GUID kIidSimple = {0x87CE5498, 0x68D6, 0x44E5, {0x92, 0x15, 0x6D, 0xA4, 0x7E, 0xF8, 0x83, 0xD8}};
typedef HRESULT (WINAPI *CoCreate_t)(const GUID*, void*, DWORD, const GUID*, void**);

// IMMDeviceEnumerator: GetDefaultAudioEndpoint 4. IMMDevice: Activate 3. IAudioEndpointVolume: SetMasterVolumeLevelScalar 7,
// GetMasterVolumeLevelScalar 9, SetMute 14, GetMute 15. IAudioSessionManager2: GetSessionEnumerator 5.
// IAudioSessionEnumerator: GetCount 3, GetSession 4. IAudioSessionControl2: GetProcessId 14. ISimpleAudioVolume: Set 3, Get 4.
static void* default_device(int flow = 0) {
    static CoCreate_t co; if (!co) { HMODULE m = LoadLibraryExW(L"ole32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32); co = m ? (CoCreate_t)GetProcAddress(m, "CoCreateInstance") : 0; }
    if (!co) return 0;
    void* en = 0; void* dev = 0;
    if (co(&kClsidEnum, 0, 0x17, &kIidEnum, &en) < 0 || !en) return 0;
    if (vf<HRESULT (WINAPI*)(void*, int, int, void**)>(en, 4)(en, flow /* 0 render, 1 capture */, 0 /* console */, &dev) < 0) dev = 0;
    rel(en);
    return dev;
}
static void* activate(void* dev, const GUID* iid) {
    void* o = 0;
    if (vf<HRESULT (WINAPI*)(void*, const GUID*, DWORD, void*, void**)>(dev, 3)(dev, iid, 0x17, 0, &o) < 0) return 0;
    return o;
}
static void exe_name(DWORD pid, wchar_t* out, int cap) {
    out[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    wchar_t p[520]; DWORD n = 520;
    if (QueryFullProcessImageNameW(h, 0, p, &n)) { int s = 0; for (int i = 0; p[i]; i++) if (p[i] == '\\' || p[i] == '/') s = i + 1; wcopy(out, cap, p + s); }
    CloseHandle(h);
}
static bool starts_ci(const wchar_t* s, const wchar_t* pre) { for (; *pre; s++, pre++) if (wlower(*s) != *pre) return false; return true; }

// Walks the audio sessions on the default speakers. For each: its simple volume and program name.
struct Walk { void* vol; DWORD pid; wchar_t name[40]; };
template <class F> static void each_session(void* dev, F cb) {
    void* mgr = activate(dev, &kIidMgr2); if (!mgr) return;
    void* se = 0;
    if (vf<HRESULT (WINAPI*)(void*, void**)>(mgr, 5)(mgr, &se) >= 0 && se) {
        int n = 0; vf<HRESULT (WINAPI*)(void*, int*)>(se, 3)(se, &n);
        for (int i = 0; i < n && i < 64; i++) {
            void* ctl = 0;
            if (vf<HRESULT (WINAPI*)(void*, int, void**)>(se, 4)(se, i, &ctl) < 0 || !ctl) continue;
            void* c2 = 0; void* sv = 0; DWORD pid = 0;
            vf<HRESULT (WINAPI*)(void*, const GUID*, void**)>(ctl, 0)(ctl, &kIidCtl2, &c2);   // QueryInterface
            vf<HRESULT (WINAPI*)(void*, const GUID*, void**)>(ctl, 0)(ctl, &kIidSimple, &sv);
            if (c2) vf<HRESULT (WINAPI*)(void*, DWORD*)>(c2, 14)(c2, &pid);
            if (sv && c2 && pid) { Walk w; w.vol = sv; w.pid = pid; exe_name(pid, w.name, 40); if (w.name[0]) cb(w); }
            rel(sv); rel(c2); rel(ctl);
        }
        rel(se);
    }
    rel(mgr);
}
static DWORD front_pid() { DWORD p = 0; HWND h = GetForegroundWindow(); if (h) GetWindowThreadProcessId(h, &p); return p; }
static bool is_discord(const wchar_t* n) { return starts_ci(n, L"discord"); }

bool audio_state(AudioState& a) {
    mem_zero(&a, sizeof a);
    void* dev = default_device(); if (!dev) return false;
    void* ep = activate(dev, &kIidEpVol);
    if (ep) {
        float v = 0; BOOL m = 0;
        if (vf<HRESULT (WINAPI*)(void*, float*)>(ep, 9)(ep, &v) >= 0) { a.ok = true; a.master = v; }
        vf<HRESULT (WINAPI*)(void*, BOOL*)>(ep, 15)(ep, &m); a.muted = m != 0;
        rel(ep);
    }
    { void* cd = default_device(1);   // the default microphone
      if (cd) { void* ce = activate(cd, &kIidEpVol);
        if (ce) { float v = 0; BOOL m = 0; if (vf<HRESULT (WINAPI*)(void*, float*)>(ce, 9)(ce, &v) >= 0) { a.inOk = true; a.input = v; vf<HRESULT (WINAPI*)(void*, BOOL*)>(ce, 15)(ce, &m); a.inMuted = m != 0; } rel(ce); }
        rel(cd); } }
    DWORD fg = front_pid(), self = GetCurrentProcessId();
    each_session(dev, [&](const Walk& w) {
        float v = 0;
        if (vf<HRESULT (WINAPI*)(void*, float*)>(w.vol, 4)(w.vol, &v) < 0) return;
        if (is_discord(w.name)) { if (!a.discordOk) { a.discordOk = true; a.discord = v; } }
        else if (w.pid == fg && fg != self) { a.gameOk = true; a.game = v; wcopy(a.gameName, 40, w.name); }
    });
    rel(dev);
    return a.ok;
}
bool audio_set(int target, int pct) {
    float f = (float)pct / 100.0f; bool done = false;
    if (target == AV_INPUT || target == AV_MUTE_IN) {
        void* cd = default_device(1); if (!cd) return false;
        void* ce = activate(cd, &kIidEpVol);
        if (ce) {
            if (target == AV_MUTE_IN) done = vf<HRESULT (WINAPI*)(void*, BOOL, const GUID*)>(ce, 14)(ce, pct ? 1 : 0, 0) >= 0;
            else { done = vf<HRESULT (WINAPI*)(void*, float, const GUID*)>(ce, 7)(ce, f, 0) >= 0; if (done && pct > 0) vf<HRESULT (WINAPI*)(void*, BOOL, const GUID*)>(ce, 14)(ce, 0, 0); }
            rel(ce);
        }
        rel(cd); return done;
    }
    void* dev = default_device(); if (!dev) return false;
    if (target == AV_MUTE_OUT) {
        void* ep = activate(dev, &kIidEpVol);
        if (ep) { done = vf<HRESULT (WINAPI*)(void*, BOOL, const GUID*)>(ep, 14)(ep, pct ? 1 : 0, 0) >= 0; rel(ep); }
    } else if (target == AV_MASTER) {
        void* ep = activate(dev, &kIidEpVol);
        if (ep) { done = vf<HRESULT (WINAPI*)(void*, float, const GUID*)>(ep, 7)(ep, f, 0) >= 0; if (done && pct > 0) vf<HRESULT (WINAPI*)(void*, BOOL, const GUID*)>(ep, 14)(ep, 0, 0); rel(ep); }
    } else {
        DWORD fg = front_pid(), self = GetCurrentProcessId();
        each_session(dev, [&](const Walk& w) {
            bool hit = target == AV_DISCORD ? is_discord(w.name) : (!is_discord(w.name) && w.pid == fg && fg != self);
            if (hit && vf<HRESULT (WINAPI*)(void*, float, const GUID*)>(w.vol, 3)(w.vol, f, 0) >= 0) done = true;
        });
    }
    rel(dev);
    return done;
}
