// HAGS, timer resolution and process pinning for the Performance page.
#include "win.h"
#include "util.h"
#include "sysperf.h"

#define GFX_KEY L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers"
#define KERNEL_KEY L"SYSTEM\\CurrentControlSet\\Control\\Session Manager\\kernel"

static bool reg_dword_get(const wchar_t* key, const wchar_t* name, u32* v) {
    HKEY k; if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, key, 0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &k) != 0) return false;
    DWORD type = 0, n = 4, d = 0; LONG r = RegQueryValueExW(k, name, 0, &type, (BYTE*)&d, &n);
    RegCloseKey(k);
    if (r != 0 || type != REG_DWORD) return false;
    *v = d; return true;
}
static int reg_dword_set(const wchar_t* key, const wchar_t* name, u32 v) {
    HKEY k; DWORD disp = 0;
    LONG r = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key, 0, 0, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, 0, &k, &disp);
    if (r != 0) return (int)r;
    r = RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, 4);
    RegCloseKey(k);
    return (int)r;
}

bool sp_hags_read(u32* v) { return reg_dword_get(GFX_KEY, L"HwSchMode", v); }
int  sp_hags_write(bool on) { return reg_dword_set(GFX_KEY, L"HwSchMode", on ? 2 : 1); }
bool sp_timer_global_read(bool* on) { u32 v = 0; if (!reg_dword_get(KERNEL_KEY, L"GlobalTimerResolutionRequests", &v)) { *on = false; return true; } *on = v != 0; return true; }
int  sp_timer_global_write(bool on) { return reg_dword_set(KERNEL_KEY, L"GlobalTimerResolutionRequests", on ? 1 : 0); }

// ---- timer resolution (ntdll, undocumented but stable since Windows 2000)
typedef LONG (WINAPI *NtQueryTimerResolution_t)(ULONG* minimum, ULONG* maximum, ULONG* current);
typedef LONG (WINAPI *NtSetTimerResolution_t)(ULONG desired, unsigned char set, ULONG* current);
static struct { bool tried; NtQueryTimerResolution_t q; NtSetTimerResolution_t s; bool held; } NT;
static void nt_load() {
    if (NT.tried) return; NT.tried = true;
    HMODULE m = LoadLibraryExW(L"ntdll.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!m) return;
    NT.q = (NtQueryTimerResolution_t)GetProcAddress(m, "NtQueryTimerResolution");
    NT.s = (NtSetTimerResolution_t)GetProcAddress(m, "NtSetTimerResolution");
}
bool sp_timer_query(TimerInfo* t) {
    mem_zero(t, sizeof *t); nt_load();
    if (!NT.q) return false;
    ULONG mn = 0, mx = 0, cur = 0;
    if (NT.q(&mn, &mx, &cur) < 0 || !mn || !mx) return false;
    t->ok = true; t->minU = mn; t->maxU = mx; t->curU = cur; t->held = NT.held;
    return true;
}
bool sp_timer_hold(bool on) {
    nt_load();
    if (!NT.q || !NT.s) return false;
    ULONG mn = 0, mx = 0, cur = 0;
    if (NT.q(&mn, &mx, &cur) < 0 || !mx) return false;
    ULONG got = 0;
    if (NT.s(mx, on ? TRUE : FALSE, &got) < 0) return false;
    NT.held = on; return true;
}

// ---- topology
int sp_l3_groups(L3Group* out, int max) {
    int n = 0; DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationCache, 0, &len);
    unsigned char* buf = len ? (unsigned char*)mem_alloc(len) : 0;
    if (!buf) return 0;
    if (GetLogicalProcessorInformationEx(RelationCache, (SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*)buf, &len)) {
        for (DWORD off = 0; off < len && n < max;) {
            auto* e = (SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*)(buf + off);
            if (!e->Size) break;
            if (e->Relationship == RelationCache && e->Cache.Level == 3 && e->Cache.Type != CacheInstruction && e->Cache.Type != CacheTrace) {
                const CACHE_RELATIONSHIP& c = e->Cache;
                if (c.GroupCount >= 1 && c.GroupMask[0].Group == 0 && c.GroupMask[0].Mask) { out[n].mask = c.GroupMask[0].Mask; out[n].kb = c.CacheSize / 1024; n++; }
            }
            off += e->Size;
        }
    }
    mem_free(buf);
    return n;
}
// ---- processes
static HANDLE sp_open(DWORD pid, DWORD access) { return OpenProcess(access, FALSE, pid); }
static bool exe_of(DWORD pid, wchar_t* name, int cap) {
    HANDLE h = sp_open(pid, PROCESS_QUERY_LIMITED_INFORMATION);
    if (!h) return false;
    wchar_t path[520]; DWORD n = 520; bool ok = QueryFullProcessImageNameW(h, 0, path, &n) != 0;
    CloseHandle(h);
    if (!ok) return false;
    int s = 0; for (int i = 0; path[i]; i++) if (path[i] == '\\' || path[i] == '/') s = i + 1;
    wcopy(name, cap, path + s);
    return name[0] != 0;
}
struct AppEnum { PinApp* out; int max, n; DWORD self; };
static BOOL CALLBACK enum_cb(HWND h, LPARAM lp) {
    AppEnum* a = (AppEnum*)lp;
    if (a->n >= a->max) return FALSE;
    if (!IsWindowVisible(h) || GetWindowTextLengthW(h) == 0) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (!pid || pid == a->self) return TRUE;
    wchar_t nm[64]; if (!exe_of(pid, nm, 64)) return TRUE;
    static const wchar_t* const skip[] = {L"explorer.exe", L"applicationframehost.exe", L"textinputhost.exe", L"searchhost.exe", L"startmenuexperiencehost.exe", L"shellexperiencehost.exe", L"systemsettings.exe", L"widgets.exe", L"lockapp.exe"};
    for (const wchar_t* s : skip) if (pin_name_match(nm, s)) return TRUE;
    for (int i = 0; i < a->n; i++) if (pin_name_match(nm, a->out[i].name)) return TRUE;
    wcopy(a->out[a->n++].name, 64, nm);
    return TRUE;
}
int sp_visible_apps(PinApp* out, int max) {
    AppEnum a = {out, max, 0, GetCurrentProcessId()};
    EnumWindows(enum_cb, (LPARAM)&a);
    return a.n;
}

// processes whose affinity this program changed, so they can be put back
static struct Pinned { DWORD pid; u64 orig, set; } PI[32]; static int PIn;
static Pinned* pinned_find(DWORD pid) { for (int i = 0; i < PIn; i++) if (PI[i].pid == pid) return &PI[i]; return 0; }

int sp_pin_scan(const PinCfg& cfg, int* touched, int* refused) {
    *touched = 0; *refused = 0;
    if (cfg.mode == PIN_OFF || cfg.n <= 0) return 0;
    static L3Group g[8]; static int gn = -1; const u64 pm = cfg.pcore;
    if (gn < 0) gn = sp_l3_groups(g, 8);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (!snap || snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W e; mem_zero(&e, sizeof e); e.dwSize = sizeof e;
    DWORD self = GetCurrentProcessId();
    for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) {
        if (e.th32ProcessID == self || e.th32ProcessID == 0) continue;
        bool hit = false; for (int i = 0; i < cfg.n && !hit; i++) hit = pin_name_match(e.szExeFile, cfg.rule[i]);
        if (!hit) continue;
        Pinned* p = pinned_find(e.th32ProcessID);
        if (p) continue;   // already done for this run of the game
        HANDLE h = sp_open(e.th32ProcessID, PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION);
        if (!h) { (*refused)++; continue; }   // anti-cheat and protected processes refuse this
        KAFFINITY proc = 0, sys = 0;
        if (GetProcessAffinityMask(h, &proc, &sys)) {
            u64 m = pin_target_mask(cfg.mode, pm, g, gn, (u64)proc);
            if (m && m != (u64)proc && PIn < 32) {
                if (SetProcessAffinityMask(h, (KAFFINITY)m)) { PI[PIn].pid = e.th32ProcessID; PI[PIn].orig = (u64)proc; PI[PIn].set = m; PIn++; (*touched)++; }
                else (*refused)++;
            }
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    // forget processes that have exited so a restarted game is pinned again
    for (int i = PIn - 1; i >= 0; i--) {
        HANDLE h = sp_open(PI[i].pid, PROCESS_QUERY_LIMITED_INFORMATION);
        bool alive = false;
        if (h) { alive = WaitForSingleObject(h, 0) != WAIT_OBJECT_0; CloseHandle(h); }
        if (!alive) { PI[i] = PI[PIn - 1]; PIn--; }
    }
    return PIn;
}
void sp_pin_restore() {
    for (int i = 0; i < PIn; i++) {
        HANDLE h = sp_open(PI[i].pid, PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION);
        if (!h) continue;
        if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0) SetProcessAffinityMask(h, (KAFFINITY)PI[i].orig);
        CloseHandle(h);
    }
    PIn = 0;
}
