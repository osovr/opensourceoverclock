// Game streaming's effects on this PC (playhost.h).
#include "win.h"
#include "playhost.h"
#include "streamx.h"


// ---------------------------------------------------------------- the monitors, in the order the stream numbers them (primary first)
struct PhMon { RECT r; bool primary; wchar_t dev[32]; };
struct MonInfoEx { DWORD cb; RECT mon, work; DWORD flags; wchar_t dev[32]; };
static PhMon g_m[8]; static int g_mn;
static BOOL CALLBACK ph_mon_cb(HANDLE m, HDC, RECT*, LPARAM) {
    if (g_mn >= 8) return 0;
    MonInfoEx mi; mem_zero(&mi, sizeof mi); mi.cb = sizeof mi;
    if (!GetMonitorInfoW(m, &mi)) return 1;
    PhMon& o = g_m[g_mn++]; o.r = mi.mon; o.primary = (mi.flags & 1) != 0; wcopy(o.dev, 32, mi.dev);
    return 1;
}
static int ph_monitors() {
    g_mn = 0; EnumDisplayMonitors(0, 0, ph_mon_cb, 0);
    for (int i = 1; i < g_mn; i++) if (g_m[i].primary && !g_m[0].primary) { PhMon t = g_m[0]; g_m[0] = g_m[i]; g_m[i] = t; }   // as screen_monitors does
    return g_mn;
}

// ---------------------------------------------------------------- DEVMODEW (220 bytes): only the display fields are used
enum { DM_SIZE = 220, DMO_SIZE = 68, DMO_FIELDS = 72, DMO_BPP = 168, DMO_W = 172, DMO_H = 176, DMO_HZ = 184 };
static u32 dm32(const u8* d, int o) { u32 v; mem_copy(&v, d + o, 4); return v; }
static void dm_put(u8* d, int o, u32 v) { mem_copy(d + o, &v, 4); }
static bool dm_get(const wchar_t* dev, DWORD i, u8* d) { mem_zero(d, DM_SIZE); u16 sz = DM_SIZE; mem_copy(d + DMO_SIZE, &sz, 2); return EnumDisplaySettingsW(dev, i, d) != 0; }

static struct {
    int match, fromW, fromH, toW, toH, hz; long err; wchar_t dev[32]; int mon, aw, ah;
    int blank; HWND blankWnd; bool cls; ULONGLONG blankChk;
} H;

static void match_undo() {
    if (H.dev[0]) ChangeDisplaySettingsExW(H.dev, 0, 0, 0, 0);   // the mode saved in Windows' settings again
    H.dev[0] = 0; H.match = PHM_OFF; H.aw = H.ah = 0;
}
static void match_apply(int mon, int aw, int ah) {
    if (ph_monitors() <= mon) { H.match = PHM_FAILED; H.err = -1; return; }
    const wchar_t* dev = g_m[mon].dev; u8 cur[DM_SIZE];
    if (!dm_get(dev, (DWORD)-1 /* ENUM_CURRENT_SETTINGS */, cur)) { H.match = PHM_FAILED; H.err = -2; return; }
    int cw = (int)dm32(cur, DMO_W), ch = (int)dm32(cur, DMO_H), hz = (int)dm32(cur, DMO_HZ), bpp = (int)dm32(cur, DMO_BPP);
    static DispMode modes[512]; int n = 0; u8 d[DM_SIZE];
    for (DWORD i = 0; n < 512 && dm_get(dev, i, d); i++) { if ((int)dm32(d, DMO_BPP) != bpp) continue; modes[n].w = (int)dm32(d, DMO_W); modes[n].h = (int)dm32(d, DMO_H); modes[n].hz = (int)dm32(d, DMO_HZ); n++; }
    H.fromW = cw; H.fromH = ch; H.hz = hz; H.mon = mon; H.aw = aw; H.ah = ah;
    int k = disp_pick(modes, n, cw, ch, hz, aw, ah);
    if (k < 0) { H.match = PHM_NOFIT; return; }
    u8 want[DM_SIZE]; mem_copy(want, cur, DM_SIZE);
    dm_put(want, DMO_W, (u32)modes[k].w); dm_put(want, DMO_H, (u32)modes[k].h); dm_put(want, DMO_HZ, (u32)modes[k].hz); dm_put(want, DMO_FIELDS, 0x80000 | 0x100000 | 0x400000);
    long r = ChangeDisplaySettingsExW(dev, want, 0, 2 /* CDS_TEST */, 0);
    if (r == 0) r = ChangeDisplaySettingsExW(dev, want, 0, 0 /* for now: Windows' saved settings stay as they were */, 0);
    if (r != 0) { H.match = PHM_FAILED; H.err = r; return; }
    wcopy(H.dev, 32, dev); H.toW = modes[k].w; H.toH = modes[k].h; H.match = PHM_ON; H.err = 0;
}

// ---------------------------------------------------------------- the blank screen
static LRESULT CALLBACK blank_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == 0x84 /* WM_NCHITTEST */) return -1;   // HTTRANSPARENT: clicks go to whatever is underneath
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT r; GetClientRect(h, &r);
        FillRect(dc, &r, (HBRUSH)GetStockObject(4 /* BLACK_BRUSH */));
        SetBkMode(dc, 1 /* TRANSPARENT */); SetTextColor(dc, RGB(110, 110, 120)); SelectObject(dc, GetStockObject(17 /* DEFAULT_GUI_FONT */));
        DrawTextW(dc, L"OSOVR is streaming this screen. Stop it on the viewer, or on OSOVR's Game streaming page.", -1, &r, 0x1 | 0x4 | 0x20 /* CENTER | VCENTER | SINGLELINE */);
        EndPaint(h, &ps); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
static void blank_off() { if (H.blankWnd) { DestroyWindow(H.blankWnd); H.blankWnd = 0; } if (H.blank == PHB_ON) H.blank = PHB_OFF; }
static void blank_on(int mon) {
    // called every tick while someone streams: with the window already up, the monitor list and the window's place are looked at every two seconds, not every tick
    if (H.blankWnd && H.blank == PHB_ON && GetTickCount64() - H.blankChk < 2000) return;
    H.blankChk = GetTickCount64();
    if (ph_monitors() <= mon) return;
    RECT r = g_m[mon].r;
    if (!H.cls) {
        WNDCLASSEXW wc; mem_zero(&wc, sizeof wc); wc.cbSize = sizeof wc; wc.lpfnWndProc = blank_proc; wc.hInstance = GetModuleHandleW(0);
        wc.hbrBackground = (HBRUSH)GetStockObject(4); wc.lpszClassName = L"OSOVRStreamBlank"; H.cls = RegisterClassExW(&wc) != 0;
    }
    if (!H.blankWnd) {
        H.blankWnd = CreateWindowExW(0x8 | 0x80 | 0x80000 | 0x20 | 0x08000000 /* TOPMOST TOOLWINDOW LAYERED TRANSPARENT NOACTIVATE */, L"OSOVRStreamBlank", L"",
                                     0x80000000 /* WS_POPUP */, r.left, r.top, r.right - r.left, r.bottom - r.top, 0, 0, GetModuleHandleW(0), 0);
        if (!H.blankWnd) return;
        SetLayeredWindowAttributes(H.blankWnd, 0, 255, 2 /* LWA_ALPHA */);
        if (!SetWindowDisplayAffinity(H.blankWnd, 0x11 /* WDA_EXCLUDEFROMCAPTURE: Windows 10 2004 and later */)) {   // without it the viewer would see black too
            DestroyWindow(H.blankWnd); H.blankWnd = 0; H.blank = PHB_UNSUPPORTED; return;
        }
        ShowWindow(H.blankWnd, 4 /* SW_SHOWNOACTIVATE */);
    }
    SetWindowPos(H.blankWnd, (HWND)-1 /* TOPMOST */, r.left, r.top, r.right - r.left, r.bottom - r.top, 0x10 | 0x40 /* NOACTIVATE | SHOWWINDOW */);   // stays on top, and follows a resolution change
    H.blank = PHB_ON;
}

void playhost_tick(bool active, int mon, int aw, int ah, bool match, bool blank) {
    // resolution: change once per session (or when the viewer or monitor changes), back when it ends or the switch goes off
    bool wantMatch = active && match && aw > 0 && ah > 0;
    if (!wantMatch) { if (H.match == PHM_ON || H.dev[0]) match_undo(); H.match = active && match ? PHM_WAITING : PHM_OFF; }
    else if ((H.match == PHM_OFF || H.match == PHM_WAITING) || mon != H.mon || aw != H.aw || ah != H.ah) { if (H.dev[0]) match_undo(); match_apply(mon, aw, ah); }
    // blank screen
    if (active && blank && H.blank != PHB_UNSUPPORTED) blank_on(mon);
    else { blank_off(); if (!blank && H.blank == PHB_UNSUPPORTED) H.blank = PHB_OFF; }
}
void playhost_status(PlayHostStatus& s) {
    mem_zero(&s, sizeof s); s.match = H.match; s.fromW = H.fromW; s.fromH = H.fromH; s.toW = H.toW; s.toH = H.toH; s.hz = H.hz; s.err = H.err; s.blank = H.blank; wcopy(s.dev, 32, H.dev);
}
void playhost_stop() { blank_off(); match_undo(); }
void playhost_restore(const wchar_t* dev) { if (dev && dev[0]) ChangeDisplaySettingsExW(dev, 0, 0, 0, 0); }

// ---------------------------------------------------------------- Wake-on-LAN readiness, through powercfg
struct PhSecAttr { DWORD n; void* sd; BOOL inherit; };
struct PhStartInfo { DWORD cb; LPWSTR reserved, desktop, title; DWORD x, y, w, h, xChars, yChars, fill, flags; WORD show, reserved2; BYTE* reserved3; HANDLE in, out, err; };
struct PhProcInfo { HANDLE process, thread; DWORD pid, tid; };
static int ph_run(const wchar_t* args, char* out, int cap) {   // powercfg <args>, hidden; its exit code, -1 couldn't start, -2 too slow
    out[0] = 0;
    wchar_t exe[MAX_PATH]; UINT n = GetSystemDirectoryW(exe, MAX_PATH - 16); if (!n || n > MAX_PATH - 16) return -1;
    { WB w(exe + n, 16); w.s(L"\\powercfg.exe"); }
    wchar_t cmd[400]; { WB w(cmd, 400); w.c('"').s(exe).s(L"\" ").s(args); }
    PhSecAttr sa = {sizeof(PhSecAttr), 0, TRUE}; HANDLE rd = 0, wr = 0;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, 1, 0);
    PhStartInfo si; mem_zero(&si, sizeof si); si.cb = sizeof si; si.flags = 0x100 | 0x1; si.show = SW_HIDE; si.out = wr; si.err = wr;
    PhProcInfo pi; mem_zero(&pi, sizeof pi);
    BOOL ok = CreateProcessW(exe, cmd, 0, 0, TRUE, 0x08000000 /* CREATE_NO_WINDOW */, 0, 0, &si, &pi);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); return -1; }
    CloseHandle(pi.thread);
    int got = 0; u64 t0 = GetTickCount64(); bool done = false; int res = 0;
    for (;;) {
        DWORD av = 0;
        if (PeekNamedPipe(rd, 0, 0, 0, &av, 0) && av) { DWORD k = 0; DWORD room = (DWORD)(cap - 1 - got); if (!room) { char j[256]; ReadFile(rd, j, av < 256 ? av : 256, &k, 0); continue; } if (ReadFile(rd, out + got, av < room ? av : room, &k, 0)) { got += (int)k; out[got] = 0; } continue; }
        if (done) break;
        if (WaitForSingleObject(pi.process, 50) == WAIT_OBJECT_0) { done = true; continue; }
        if (GetTickCount64() - t0 > 8000) { TerminateProcess(pi.process, 1); res = -2; break; }
    }
    if (!res) { DWORD c = 1; GetExitCodeProcess(pi.process, &c); res = (int)c; }
    CloseHandle(pi.process); CloseHandle(rd);
    return res;
}
static struct { volatile LONG busy; int state; wchar_t adapter[96], msg[160]; bool arm; } W;
static bool ph_has(const char* out, const wchar_t* name) {   // the adapter's name on a line of its own (case as Windows prints it)
    char a[100]; int k = 0; for (; name[k] && k < 99; k++) a[k] = name[k] < 128 ? (char)name[k] : '?'; a[k] = 0;
    for (const char* p = out; *p; ) {
        const char* e = p; while (*e && *e != '\n' && *e != '\r') e++;
        int len = (int)(e - p); while (len && p[len - 1] == ' ') len--;
        if (len == k) { bool same = true; for (int i = 0; i < k; i++) if (p[i] != a[i] && a[i] != '?') { same = false; break; } if (same) return true; }
        p = *e ? e + 1 : e;
    }
    return false;
}
static DWORD WINAPI wake_thread(void*) {
    static char out[16384]; wchar_t args[200];
    if (W.arm) {
        { WB w(args, 200); w.s(L"/deviceenablewake \"").s(W.adapter).c('"'); }
        int r = ph_run(args, out, sizeof out);
        if (r != 0) { W.state = PHW_FAILED; WB w(W.msg, 160); w.s(L"Windows refused (powercfg said: "); for (int i = 0; out[i] && i < 90; i++) { char c = out[i]; if (c == '\r' || c == '\n') break; w.c((wchar_t)(u8)c); } w.s(L")."); __atomic_store_n(&W.busy, 0, __ATOMIC_SEQ_CST); return 0; }
    }
    int r = ph_run(L"/devicequery wake_armed", out, sizeof out);
    W.state = r != 0 ? PHW_FAILED : ph_has(out, W.adapter) ? PHW_ARMED : PHW_NOT_ARMED;
    if (r != 0) { WB w(W.msg, 160); w.s(L"Couldn't ask Windows (powercfg didn't run)."); }
    __atomic_store_n(&W.busy, 0, __ATOMIC_SEQ_CST);
    return 0;
}
static bool ph_claim() { LONG z = 0; return __atomic_compare_exchange_n(&W.busy, &z, 1, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }
static void wake_start(const wchar_t* adapter, bool arm) {
    if (!adapter || !adapter[0] || !ph_claim()) return;
    wcopy(W.adapter, 96, adapter); W.arm = arm; W.msg[0] = 0; W.state = PHW_CHECKING;
    DWORD id; HANDLE t = CreateThread(0, 0, wake_thread, 0, 0, &id); if (t) CloseHandle(t); else { W.state = PHW_FAILED; __atomic_store_n(&W.busy, 0, __ATOMIC_SEQ_CST); }
}
void playhost_wake_check(const wchar_t* adapter) { wake_start(adapter, false); }
void playhost_wake_arm(const wchar_t* adapter) { wake_start(adapter, true); }
int playhost_wake_state(wchar_t* msg, int cap) { if (msg && cap) wcopy(msg, cap, W.msg); return W.state; }
