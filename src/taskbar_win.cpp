// Taskbar stats: a strip of live tiles inside the Windows taskbar, left of the notification area.
//
// How it sits in the taskbar, as TrafficMonitor does it: the strip is a layered window made a child of the
// taskbar ("Shell_TrayWnd" on Windows 11; its "ReBarWindow32" on Windows 10, where the task buttons are
// narrowed to make room). It has to be layered: Windows 11's taskbar has no drawing surface of its own for
// child windows, and only a layered child gets one. Being part of the taskbar, it hides with it in
// full-screen games and moves with it when it auto-hides. Between the tiles a key colour is transparent,
// so the taskbar shows through and clicks go to it. If Windows won't let the strip inside the taskbar, it
// floats just above it instead, and steps aside while a full-screen app runs or the taskbar is tucked away.
//
// Cost: the strip has its own thread that sleeps until there is something to do: a new set of readings
// (every update interval), a click, or a once-a-second check that the taskbar hasn't moved. Drawing goes into
// a small bitmap; the window only copies it. The readings themselves are taken on the main thread's timer
// with the cheapest calls Windows has (GetSystemTimes, the disk and network counters), and only for the
// tiles that are showing.
#include "win.h"
#include "taskbar.h"
#include "overlay.h"
#include "tbdraw.h"
#include "storparse.h"   // DISK_PERFORMANCE
#include "netinfo.h"
#include "netparse.h"    // MIB_IF_ROW2

template <class F> static F fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }

enum { WM_TB_FEED = WM_APP + 1, WM_TB_QUIT = WM_APP + 2, WM_TB_MASK = WM_APP + 3 };
enum { CMD_SEC = 100, CMD_OPEN = 200, CMD_OFF = 201 };

static struct {
    // shared with the main thread
    SRWLOCK lock; TbFeed feed; volatile LONG mask;
    HWND mainWnd; UINT mainMsg;
    HANDLE thread, ready; bool running, lockInit;
    // the strip's own thread
    HINSTANCE inst; HWND host, bar, tray, parent, notify, start, rebar, task;
    bool win11, light, leftAligned, widgets;
    TbFeed f; TbHist h[TB_N], up;
    TbStyle style; int ulw;     // style: the user's look (under lock). ulw: 0 untried, 1 per-pixel alpha works, 2 it failed: the colour key is used
    void* bits; HDC mem2; HBITMAP bmp2; void* bits2;
    TbTheme th; TbLayout L; TbMetrics m; TbFonts fonts; u32 shown; int tileH; float scale;
    bool fontSet; wchar_t fontFace[32]; int fontWeight, fontSize, fontSpacing, fontOutline; u32 fontOutCol;
    HDC mem; HBITMAP bmp; HGDIOBJ oldBmp, oldBmp2; int bw, bh;
    RECT pos; bool shownNow, embedded;
    int taskFull, taskNarrow;   // Windows 10: the task buttons' width before and after making room
    int ticks;
    TbStatus st;                // what the strip is doing, for Settings and the report (under lock)
} T;
static const u32 TB_KEY = TB_RGB(254, 0, 254);   // transparent between the tiles; no tile uses it

static void set_status(int state, int err) {
    AcquireSRWLockExclusive(&T.lock);
    T.st.state = state; if (err >= 0) T.st.err = err;
    T.st.win11 = T.win11; T.st.shown = T.shown;
    T.st.x = T.pos.left; T.st.y = T.pos.top; T.st.w = T.pos.right - T.pos.left; T.st.h = T.pos.bottom - T.pos.top;
    ReleaseSRWLockExclusive(&T.lock);
}

// ---------------------------------------------------------------- settings Windows keeps in the registry
static bool reg_dword(const wchar_t* path, const wchar_t* name, u32& out) {
    HKEY k = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, v = 0, sz = 4;
    bool ok = RegQueryValueExW(k, name, 0, &type, (BYTE*)&v, &sz) == ERROR_SUCCESS && type == REG_DWORD;
    RegCloseKey(k);
    if (ok) out = v;
    return ok;
}
// Light or dark taskbar, and on Windows 11 whether the taskbar is left-aligned with the Widgets button,
// which then sits just left of the notification area.
static bool read_settings() {
    u32 v = 0;
    bool light = reg_dword(L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", v) && v;
    u32 al = 1, da = 1;
    reg_dword(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarAl", al);
    reg_dword(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"TaskbarDa", da);
    bool changed = light != T.light || (al == 0) != T.leftAligned || (da != 0) != T.widgets || !T.th.tile;
    T.light = light; T.leftAligned = al == 0; T.widgets = da != 0;
    T.th = tb_theme(light);
    return changed;
}
// Jersey 25, carried in the exe (resource 2), made available to this process only: nothing is installed.
static void load_font() { overlay_fonts_load(); }   // Jersey 25, shared with the game overlay
typedef UINT (WINAPI *GetDpiForWindow_t)(HWND);
static UINT dpi_of(HWND h) {
    static GetDpiForWindow_t f; static bool tried;
    if (!tried) { tried = true; f = fn<GetDpiForWindow_t>(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"); }
    UINT d = f && h ? f(h) : 0;
    return d ? d : 96;
}

// ---------------------------------------------------------------- layout and drawing
static void buffer_free() {
    if (T.mem) { SelectObject(T.mem, T.oldBmp); DeleteObject(T.bmp); DeleteDC(T.mem); }
    if (T.mem2) { SelectObject(T.mem2, T.oldBmp2); DeleteObject(T.bmp2); DeleteDC(T.mem2); }
    T.mem = 0; T.bmp = 0; T.mem2 = 0; T.bmp2 = 0; T.bits = T.bits2 = 0; T.bw = T.bh = 0;
}
// Two 32-bit pictures of the strip: the first is drawn on (opaque, the key colour between the tiles); the second
// is what Windows shows when the strip can use per-pixel alpha (tile opacity).
static HBITMAP dib(HDC dc, int w, int h, void** bits) {
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    return CreateDIBSection(dc, &bi, DIB_RGB_COLORS, bits, 0, 0);
}
static void buffer(int w, int h) {
    if (T.mem && T.bw == w && T.bh == h) return;
    buffer_free();
    HDC sdc = GetDC(0);
    T.mem = CreateCompatibleDC(sdc); T.bmp = dib(sdc, w, h, &T.bits);
    T.mem2 = CreateCompatibleDC(sdc); T.bmp2 = dib(sdc, w, h, &T.bits2);
    ReleaseDC(0, sdc);
    T.oldBmp = SelectObject(T.mem, T.bmp); T.oldBmp2 = SelectObject(T.mem2, T.bmp2); T.bw = w; T.bh = h;
}
// Works out the tiles again when what's shown, the taskbar's height or its DPI changed. Returns true if so.
static bool relayout(int tileH, float scale) {
    u32 shown = (u32)T.mask & T.f.avail;
    TbStyle st;
    if (!T.lockInit) { InitializeSRWLock(&T.lock); T.lockInit = true; }
    AcquireSRWLockExclusive(&T.lock); st = T.style; ReleaseSRWLockExclusive(&T.lock);
    if (st.opacity <= 0) st = tb_style_default();
    bool sameFont = T.fontSet && weq(T.fontFace, st.face) && T.fontWeight == st.weight && T.fontSize == st.size && T.fontSpacing == st.spacing
                    && T.fontOutline == st.outline && T.fontOutCol == st.outlineColor;
    if (shown == T.shown && tileH == T.tileH && scale == T.scale && sameFont) return false;
    T.shown = shown; T.tileH = tileH; T.scale = scale;
    T.fontSet = true; wcopy(T.fontFace, 32, st.face); T.fontWeight = st.weight; T.fontSize = st.size; T.fontSpacing = st.spacing; T.fontOutline = st.outline; T.fontOutCol = st.outlineColor;
    T.m = tb_metrics(tileH, scale, st.size);
    if (T.mem) SelectObject(T.mem, GetStockObject(13 /* SYSTEM_FONT */));   // a font still selected can't be deleted
    tb_fonts_make(T.fonts, T.m, &st);
    HDC sdc = GetDC(0); HDC dc = CreateCompatibleDC(sdc);
    int sw = 0, nw = 0; tb_widths(dc, T.fonts, T.m, sw, nw);
    DeleteDC(dc); ReleaseDC(0, sdc);
    tb_layout(T.L, shown, tileH, sw, nw, iround(4 * scale), iround(5 * scale));
    if (!T.L.n) return true;
    buffer(T.L.width, T.L.height);
    return true;
}
static void render() {
    if (!T.bar || !T.mem || !T.L.n) return;
    RECT r; r.left = r.top = 0; r.right = T.bw; r.bottom = T.bh;
    SetDCBrushColor(T.mem, TB_KEY);   // see-through between and around the tiles
    FillRect(T.mem, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    TbStyle st;
    AcquireSRWLockExclusive(&T.lock); st = T.style; ReleaseSRWLockExclusive(&T.lock);
    if (st.opacity <= 0) st = tb_style_default();   // nothing set yet
    TbTheme th = tb_apply_style(T.th, st);
    TbDraw d = {&T.L, &T.m, &T.fonts, &th, &T.f, T.h, &T.up, T.scale};
    tb_draw(T.mem, d, 0, 0);
    if (T.ulw != 2 && T.bits && T.bits2) {
        // Per-pixel alpha: the key colour becomes clear; the tile colour takes the chosen opacity; anything drawn on
        // a tile (text, graphs) is opaque, the more so the further it is from the tile colour (soft edges stay soft).
        unsigned op = (unsigned)(iclamp(st.opacity, 10, 100) * 255 / 100), tr = th.tile & 255, tg = (th.tile >> 8) & 255, tb = (th.tile >> 16) & 255;
        bool bOn = th.bw > 0 && (th.bcol & 0xFFFFFF) != (th.tile & 0xFFFFFF);
        unsigned bop = (unsigned)(iclamp(st.borderOpacity, 0, 100) * 255 / 100), br = th.bcol & 255, bg = (th.bcol >> 8) & 255, bb = (th.bcol >> 16) & 255;
        const unsigned* src = (const unsigned*)T.bits; unsigned* dst = (unsigned*)T.bits2;
        for (int i = 0, n = T.bw * T.bh; i < n; i++) {
            unsigned p = src[i] & 0xFFFFFF;
            if (p == 0xFE00FE) { dst[i] = 0; continue; }   // TB_KEY: the same either way round
            unsigned r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
            if (bOn && r == br && g == bg && b == bb) { unsigned a = bop; dst[i] = (a << 24) | ((r * a / 255) << 16) | ((g * a / 255) << 8) | (b * a / 255); continue; }   // the border
            unsigned dr = r > tr ? r - tr : tr - r, dg = g > tg ? g - tg : tg - g, db = b > tb ? b - tb : tb - b;
            unsigned dm = dr > dg ? dr : dg; if (db > dm) dm = db; if (dm > 64) dm = 64;
            unsigned a = op + (255 - op) * dm / 64;
            dst[i] = (a << 24) | ((r * a / 255) << 16) | ((g * a / 255) << 8) | (b * a / 255);
        }
        POINT src0 = {0, 0}; SIZE sz = {T.bw, T.bh}; BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        if (UpdateLayeredWindow(T.bar, 0, 0, &sz, T.mem2, &src0, 0, &bf, ULW_ALPHA)) { T.ulw = 1; return; }
        if (T.ulw == 1) return;   // it worked before: a hiccup, try again next time
        T.ulw = 2; SetLayeredWindowAttributes(T.bar, TB_KEY, 0, LWA_COLORKEY);   // never worked here: the colour key, no tile opacity
    }
    InvalidateRect(T.bar, 0, FALSE);
}

// ---------------------------------------------------------------- the strip's place in the taskbar
// Windows 10: give the task buttons back the room the strip took.
static void give_back() {
    if (!T.win11 && T.task && T.rebar && IsWindow(T.task) && T.taskNarrow > 0) {
        RECT rb, rm;
        if (GetWindowRect(T.rebar, &rb) && GetWindowRect(T.task, &rm) && rm.right - rm.left == T.taskNarrow)
            MoveWindow(T.task, rm.left - rb.left, rm.top - rb.top, T.taskFull, rm.bottom - rm.top, TRUE);
    }
    T.taskNarrow = -1;
}
static void hide_bar() {
    if (T.bar && T.shownNow) ShowWindow(T.bar, SW_HIDE);
    T.shownNow = false;
}
static void drop_bar() {   // the taskbar went away (Explorer restarted): start again on the next tick
    if (T.bar && IsWindow(T.bar)) DestroyWindow(T.bar);
    T.bar = 0; T.shownNow = false; T.embedded = false;
}
typedef HRESULT (WINAPI *QueryUNS_t)(int*);
static bool fullscreen_app() {   // a game, a video or a presentation has the screen
    static QueryUNS_t q; static bool tried;
    if (!tried) { tried = true; q = fn<QueryUNS_t>(sysdll(L"shell32.dll"), "SHQueryUserNotificationState"); }
    int st = 0;
    return q && q(&st) >= 0 && (st == 2 || st == 3 || st == 4);   // busy, Direct3D full screen, presentation mode
}
static bool taskbar_tucked(const RECT& rt) {   // auto-hide has slid it (mostly) off the screen
    int cx = GetSystemMetrics(0 /* SM_CXSCREEN */), cy = GetSystemMetrics(1 /* SM_CYSCREEN */);
    int vh = imin(rt.bottom, cy) - imax(rt.top, 0), vw = imin(rt.right, cx) - imax(rt.left, 0);
    return vw <= 0 || vh * 4 < (rt.bottom - rt.top) * 3;
}
static void place() {
    if (!T.bar) return;
    if (!IsWindow(T.tray) || !IsWindow(T.parent)) { drop_bar(); set_status(TBS_WAITING, -1); return; }
    RECT rt; GetWindowRect(T.tray, &rt);
    int tw = rt.right - rt.left, th = rt.bottom - rt.top;
    float sc = dpi_of(T.tray) / 96.0f;
    if (th > tw) { hide_bar(); give_back(); set_status(TBS_HIDDEN_SIDE, -1); return; }   // side taskbars aren't supported
    if (!(T.f.avail & (u32)T.mask)) { hide_bar(); give_back(); return; }
    int x, y, h, ox = rt.left, oy = rt.top;   // ox, oy: the parent's top-left on the screen
    bool changed;
    if (T.win11) {
        int sh = th; RECT rs;
        if (T.start && GetWindowRect(T.start, &rs) && rs.bottom - rs.top > 0 && rs.bottom - rs.top <= th) sh = rs.bottom - rs.top;
        h = iclamp(sh - iround(8 * sc), iround(22 * sc), iround(44 * sc));
        changed = relayout(h, sc);
        int nx = 0; RECT rn;
        if (T.notify && GetWindowRect(T.notify, &rn) && rn.left > rt.left) nx = rn.left - rt.left;
        if (!nx) nx = tw - iround(280 * sc);
        if (T.leftAligned && T.widgets) nx -= iround(160 * sc);   // the Widgets button sits there
        x = nx - T.L.width - iround(6 * sc);
        y = (sh - h) / 2 + (th - sh);
    } else {
        RECT rb, rm;
        if (!GetWindowRect(T.rebar, &rb) || !GetWindowRect(T.task, &rm)) { hide_bar(); return; }
        ox = rb.left; oy = rb.top;
        int bh = rb.bottom - rb.top;
        h = iclamp(bh - iround(6 * sc), iround(20 * sc), iround(44 * sc));
        changed = relayout(h, sc);
        int mw = rm.right - rm.left, left = rm.left - rb.left;
        if (mw != T.taskNarrow) T.taskFull = mw;   // Explorer laid the buttons out again: that's their full width
        int narrow = T.taskFull - T.L.width - iround(4 * sc);
        if (narrow < 0) { hide_bar(); return; }
        if (narrow != mw) MoveWindow(T.task, left, rm.top - rb.top, narrow, rm.bottom - rm.top, TRUE);
        T.taskNarrow = narrow;
        x = left + narrow + iround(2 * sc);
        y = (bh - h) / 2;
    }
    if (!T.L.n) { hide_bar(); return; }
    if (T.embedded) {
        RECT np; np.left = x; np.top = y; np.right = x + T.L.width; np.bottom = y + h;
        if (!T.shownNow || mem_cmp_ne(&np, &T.pos, sizeof np))
            SetWindowPos(T.bar, HWND_TOP, x, y, T.L.width, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else   // stay above the taskbar's own content
            SetWindowPos(T.bar, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        T.pos = np;
    } else {
        // floating over the taskbar: out of the way of full-screen apps and an auto-hidden taskbar
        if (fullscreen_app() || taskbar_tucked(rt)) { hide_bar(); set_status(TBS_HIDDEN_FULLSCREEN, -1); return; }
        RECT np; np.left = ox + x; np.top = oy + y; np.right = np.left + T.L.width; np.bottom = np.top + h;
        SetWindowPos(T.bar, HWND_TOPMOST, np.left, np.top, T.L.width, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);   // above the taskbar, every time
        T.pos = np;
    }
    T.shownNow = true;
    set_status(T.embedded ? TBS_INSIDE : TBS_OVER, -1);
    if (changed) render();
}
static bool attach() {
    T.tray = FindWindowW(L"Shell_TrayWnd", 0);
    if (!T.tray) { set_status(TBS_NO_TASKBAR, -1); return false; }
    T.win11 = FindWindowExW(T.tray, 0, L"Windows.UI.Composition.DesktopWindowContentBridge", 0) != 0;
    T.notify = FindWindowExW(T.tray, 0, L"TrayNotifyWnd", 0);
    T.start = FindWindowExW(T.tray, 0, L"Start", 0);
    T.rebar = T.task = 0;
    if (!T.win11) {
        T.rebar = FindWindowExW(T.tray, 0, L"ReBarWindow32", 0);
        if (!T.rebar) T.rebar = FindWindowExW(T.tray, 0, L"WorkerW", 0);
        if (T.rebar) { T.task = FindWindowExW(T.rebar, 0, L"MSTaskSwWClass", 0); if (!T.task) T.task = FindWindowExW(T.rebar, 0, L"MSTaskListWClass", 0); }
        if (!T.task) { set_status(TBS_NO_TASKBAR, -1); return false; }
    }
    T.parent = T.win11 ? T.tray : T.rebar;
    // A layered tool window first, then into the taskbar.
    T.bar = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, L"osovrTaskbarStats", L"OSOVR",
                            WS_POPUP, 0, 0, 1, 1, 0, 0, T.inst, 0);
    if (!T.bar) { set_status(TBS_FAILED, (int)GetLastError()); return false; }
    if (T.ulw == 2) SetLayeredWindowAttributes(T.bar, TB_KEY, 0, LWA_COLORKEY);   // per-pixel alpha is tried on the first picture (render)
    else T.ulw = 0;
    SetParent(T.bar, T.parent);
    T.embedded = GetAncestor(T.bar, GA_PARENT) == T.parent;
    T.taskNarrow = -1; T.tileH = 0; T.shownNow = false; mem_zero(&T.pos, sizeof T.pos);
    set_status(TBS_WAITING, T.embedded ? 0 : (int)GetLastError());
    place();
    render();
    return true;
}

// ---------------------------------------------------------------- right-click menu
static void menu() {
    POINT pt; GetCursorPos(&pt);
    HMENU mn = CreatePopupMenu();
    if (!mn) return;
    u32 mask = (u32)T.mask, avail = T.f.avail;
    for (int s = 0; s < TB_N; s++) {
        bool av = (avail >> s) & 1;
        wchar_t t[64]; WB w(t, 64); w.s(tb_menu_name(s));
        if (!av) w.s(s == TB_CPUTEMP && (T.f.notes & TBN_CPUTEMP_FULL) ? L" (needs full mode)" : L" (not on this PC)");
        else if ((s == TB_GPU || s == TB_GPUTEMP) && (T.f.notes & TBN_GPU_BATTERY)) w.s(L" (paused on battery)");
        AppendMenuW(mn, MF_STRING | (av && ((mask >> s) & 1) ? MF_CHECKED : 0) | (av ? 0 : MF_GRAYED), CMD_SEC + s, t);
    }
    AppendMenuW(mn, MF_SEPARATOR, 0, 0);
    AppendMenuW(mn, MF_STRING, CMD_OPEN, L"Open OSOVR");
    AppendMenuW(mn, MF_STRING, CMD_OFF, L"Turn off the Taskbar overlay");
    SetForegroundWindow(T.host);   // so the menu closes when you click elsewhere
    int cmd = (int)TrackPopupMenu(mn, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, T.host, 0);
    PostMessageW(T.host, WM_NULL, 0, 0);
    DestroyMenu(mn);
    if (cmd >= CMD_SEC && cmd < CMD_SEC + TB_N) {
        u32 nm = mask ^ (1u << (cmd - CMD_SEC));
        if (!(nm & avail)) return;   // keep at least one tile, or there'd be nothing left to right-click
        T.mask = (LONG)nm;
        PostMessageW(T.mainWnd, T.mainMsg, TBM_MASK, (LPARAM)nm);
        place(); render();
    } else if (cmd == CMD_OPEN) PostMessageW(T.mainWnd, T.mainMsg, TBM_OPEN, 0);
    else if (cmd == CMD_OFF) PostMessageW(T.mainWnd, T.mainMsg, TBM_OFF, 0);
}

// ---------------------------------------------------------------- windows and thread
static void take_feed() {
    AcquireSRWLockExclusive(&T.lock);
    T.f = T.feed;
    ReleaseSRWLockExclusive(&T.lock);
    for (int s = 0; s < TB_N; s++) {
        if (!((T.f.fresh >> s) & 1)) continue;
        if (s == TB_NET) { tb_push(T.h[TB_NET], (float)T.f.down); tb_push(T.up, (float)T.f.up); }
        else tb_push(T.h[s], T.f.v[s]);
    }
    if (!T.bar && !attach()) return;
    place();
    render();
}
static LRESULT CALLBACK bar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        if (T.mem && T.ulw == 2) BitBlt(dc, 0, 0, T.bw, T.bh, T.mem, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0; }
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_LBUTTONUP: PostMessageW(T.mainWnd, T.mainMsg, TBM_OPEN, 0); return 0;
    case WM_RBUTTONUP: menu(); return 0;
    case WM_DESTROY: if (T.bar == h) { T.bar = 0; T.shownNow = false; T.embedded = false; } return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static LRESULT CALLBACK host_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_TB_FEED: take_feed(); return 0;
    case WM_TB_MASK: if (T.bar) { place(); render(); } return 0;
    case WM_TIMER:
        // once a second: back into a restarted taskbar, or follow it when it moved or changed size
        if (++T.ticks % 15 == 0 && read_settings()) T.tileH = 0;
        if (!T.bar) { if (T.f.avail) attach(); }
        else { bool force = T.tileH == 0; place(); if (force) render(); }
        return 0;
    case WM_SETTINGCHANGE: if (read_settings()) { T.tileH = 0; if (T.bar) { place(); render(); } } return 0;
    case WM_TB_QUIT: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static DWORD WINAPI tb_thread(void*) {
    T.inst = GetModuleHandleW(0);
    WNDCLASSEXW wc; mem_zero(&wc, sizeof wc);
    wc.cbSize = sizeof wc; wc.hInstance = T.inst;
    wc.lpfnWndProc = host_proc; wc.lpszClassName = L"osovrTaskbarHost";
    RegisterClassExW(&wc);
    wc.lpfnWndProc = bar_proc; wc.lpszClassName = L"osovrTaskbarStats"; wc.hCursor = LoadCursorW(0, IDC_ARROW);
    RegisterClassExW(&wc);
    load_font();
    T.host = CreateWindowExW(WS_EX_TOOLWINDOW, L"osovrTaskbarHost", L"OSOVR Taskbar overlay", WS_POPUP, 0, 0, 0, 0, 0, 0, T.inst, 0);
    read_settings();
    SetEvent(T.ready);
    if (!T.host) return 1;
    set_timer_lazy(T.host, 1, 1000, 100);
    MSG msg;
    while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    KillTimer(T.host, 1);
    give_back();
    if (T.bar) DestroyWindow(T.bar);
    T.bar = 0;
    buffer_free(); tb_fonts_free(T.fonts);   // the bitmap's DC first, so the fonts aren't selected anywhere
    DestroyWindow(T.host); T.host = 0;
    return 0;
}

void taskbar_start(HWND mainWnd, UINT msg, u32 sections) {
    T.mainWnd = mainWnd; T.mainMsg = msg; T.mask = (LONG)sections;
    if (T.running) { if (T.host) PostMessageW(T.host, WM_TB_MASK, 0, 0); return; }
    if (!T.lockInit) { InitializeSRWLock(&T.lock); T.lockInit = true; }
    for (int s = 0; s < TB_N; s++) T.h[s].n = 0;
    T.up.n = 0; mem_zero(&T.f, sizeof T.f); T.shown = 0; T.tileH = 0; T.L.n = 0; T.ticks = 0;
    mem_zero(&T.pos, sizeof T.pos); set_status(TBS_WAITING, 0);
    T.ready = CreateEventW(0, TRUE, FALSE, 0);
    DWORD id = 0;
    // 256 KB of address space for its stack; only the pages it touches use memory
    T.thread = T.ready ? CreateThread(0, 256 * 1024, tb_thread, 0, STACK_SIZE_PARAM_IS_A_RESERVATION, &id) : 0;
    if (T.thread) { WaitForSingleObject(T.ready, 2000); T.running = T.host != 0; }
    if (T.ready) { CloseHandle(T.ready); T.ready = 0; }
    if (T.thread && !T.running) { WaitForSingleObject(T.thread, 1000); CloseHandle(T.thread); T.thread = 0; }
}
void taskbar_stop() {
    if (!T.running) return;
    if (T.host) PostMessageW(T.host, WM_TB_QUIT, 0, 0);
    if (T.thread) { WaitForSingleObject(T.thread, 3000); CloseHandle(T.thread); T.thread = 0; }
    T.running = false;
    if (T.lockInit) { mem_zero(&T.pos, sizeof T.pos); set_status(TBS_OFF, 0); }
}
bool taskbar_running() { return T.running; }
void taskbar_status(TbStatus& out) {
    mem_zero(&out, sizeof out);
    if (!T.lockInit) return;
    AcquireSRWLockExclusive(&T.lock);
    out = T.st;
    ReleaseSRWLockExclusive(&T.lock);
}
void taskbar_set_sections(u32 sections) {
    T.mask = (LONG)sections;
    if (T.running && T.host) PostMessageW(T.host, WM_TB_MASK, 0, 0);
}
void taskbar_set_style(const TbStyle& s) {
    if (!T.lockInit) { InitializeSRWLock(&T.lock); T.lockInit = true; }
    AcquireSRWLockExclusive(&T.lock); T.style = s; ReleaseSRWLockExclusive(&T.lock);
    if (T.running && T.host) PostMessageW(T.host, WM_TB_MASK, 0, 0);
}
void taskbar_feed(const TbFeed& f) {
    if (!T.running || !T.host) return;
    AcquireSRWLockExclusive(&T.lock);
    T.feed = f;
    ReleaseSRWLockExclusive(&T.lock);
    PostMessageW(T.host, WM_TB_FEED, 0, 0);
}

// ---------------------------------------------------------------- readings (main thread)
static u64 ft64(const FILETIME_& f) { return ((u64)f.hi << 32) | f.lo; }
bool tb_cpu_load(float& pct) {
    static u64 pi, pk, pu; static bool have;
    FILETIME_ i, k, u;
    if (!GetSystemTimes(&i, &k, &u)) return false;
    u64 ni = ft64(i), nk = ft64(k), nu = ft64(u);
    bool ok = false;
    if (have && nk >= pk && nu >= pu && ni >= pi) {
        u64 di = ni - pi, dt = (nk - pk) + (nu - pu);   // kernel time includes idle time
        if (dt > 0 && di <= dt) { pct = (float)(100.0 * (double)(dt - di) / (double)dt); ok = true; }
    }
    pi = ni; pk = nk; pu = nu; have = true;
    return ok;
}

// The busiest physical disk's active time, from the counters Windows keeps per disk (the same ones Task
// Manager shows). Which disks exist is checked every 30 seconds; each reading opens and closes the disk
// without access rights, so it never keeps a USB drive from being ejected.
enum { TB_DISKS = 16, IOCTL_DISK_PERF = 0x00070020 };
static struct { int num[TB_DISKS], n; u64 nextScan; SpPerf prev[TB_DISKS]; bool have[TB_DISKS]; } D;
static HANDLE open_disk(int k) {
    wchar_t p[32]; WB w(p, 32); w.s(L"\\\\.\\PhysicalDrive").u((u64)k);
    return CreateFileW(p, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
}
bool tb_disk_active(float& pct) {
    u64 now = GetTickCount64();
    if (now >= D.nextScan) {
        D.nextScan = now + 30000;
        int num[TB_DISKS], n = 0; bool hv[TB_DISKS]; SpPerf pv[TB_DISKS];
        for (int k = 0; k < TB_DISKS; k++) {
            HANDLE h = open_disk(k);
            if (h == INVALID_HANDLE_VALUE) continue;
            CloseHandle(h);
            num[n] = k; hv[n] = false;
            for (int j = 0; j < D.n; j++) if (D.num[j] == k) { hv[n] = D.have[j]; pv[n] = D.prev[j]; }
            n++;
        }
        for (int i = 0; i < n; i++) { D.num[i] = num[i]; D.have[i] = hv[i]; if (hv[i]) D.prev[i] = pv[i]; }
        D.n = n;
    }
    bool any = false; float best = 0;
    for (int i = 0; i < D.n; i++) {
        HANDLE h = open_disk(D.num[i]);
        if (h == INVALID_HANDLE_VALUE) { D.have[i] = false; continue; }
        u8 b[96]; DWORD got = 0;
        bool ok = DeviceIoControl(h, IOCTL_DISK_PERF, 0, 0, b, sizeof b, &got, 0) != 0;
        CloseHandle(h);
        SpPerf p;
        if (!ok || !sp_perf_parse(b, got, p)) { D.have[i] = false; continue; }
        SpRates r;
        if (D.have[i] && sp_perf_rates(D.prev[i], p, r)) { if (!any || r.activePct > best) best = (float)r.activePct; any = true; }
        D.prev[i] = p; D.have[i] = true;
    }
    if (any) pct = best;
    return any;
}

// Every hardware network adapter together (Wi-Fi, Ethernet, mobile), from the interface counters. Virtual
// adapters and filter layers are left out so nothing counts twice. The adapter list is read every 30 s.
typedef DWORD (WINAPI *IfTable2_t)(void**);
typedef void  (WINAPI *FreeMib_t)(void*);
typedef DWORD (WINAPI *IfEntry2_t)(void*);
static struct { bool loaded; IfTable2_t table; FreeMib_t freeT; IfEntry2_t entry; u64 luid[8]; int n; u64 nextScan, in, out, tick; bool have; } NW;
bool tb_net_rates(double& down, double& up) {
    if (!NW.loaded) {
        NW.loaded = true;
        HMODULE m = sysdll(L"iphlpapi.dll");
        NW.table = fn<IfTable2_t>(m, "GetIfTable2"); NW.freeT = fn<FreeMib_t>(m, "FreeMibTable"); NW.entry = fn<IfEntry2_t>(m, "GetIfEntry2");
    }
    if (!NW.entry) return false;
    u64 now = GetTickCount64();
    if (now >= NW.nextScan && NW.table && NW.freeT) {
        NW.nextScan = now + 30000;
        void* t = 0;
        if (NW.table(&t) == 0 && t) {
            const u8* b = (const u8*)t;
            u32 cnt = nf_rd32(b);
            u64 l[8]; int n = 0;
            for (u32 i = 0; i < cnt && n < 8; i++) {
                NfRow r;
                if (!nf_row(b + 8 + (u64)i * 1352, 1352, r)) continue;   // MIB_IF_TABLE2: count, then 1352-byte rows from offset 8
                if (!(r.flags & NFF_HARDWARE) || (r.flags & NFF_FILTER) || r.type == IFT_LOOPBACK || r.type == IFT_TUNNEL) continue;
                l[n++] = r.luid;
            }
            NW.freeT(t);
            bool same = n == NW.n;
            for (int i = 0; same && i < n; i++) if (l[i] != NW.luid[i]) same = false;
            if (!same) { for (int i = 0; i < n; i++) NW.luid[i] = l[i]; NW.n = n; NW.have = false; }
        }
    }
    static u8 row[1352];
    u64 in = 0, out = 0;
    for (int i = 0; i < NW.n; i++) {
        mem_zero(row, sizeof row); mem_copy(row, &NW.luid[i], 8);
        if (NW.entry(row) != 0) continue;
        in += nf_rd64(row + 1208); out += nf_rd64(row + 1280);   // InOctets, OutOctets
    }
    bool ok = false;
    if (NW.have && now > NW.tick && in >= NW.in && out >= NW.out) {
        double s = (double)(now - NW.tick) / 1000.0;
        down = (double)(in - NW.in) / s; up = (double)(out - NW.out) / s; ok = true;
    }
    NW.in = in; NW.out = out; NW.tick = now; NW.have = true;
    return ok;
}
