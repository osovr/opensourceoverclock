// The game overlay's window: a layered, click-through, always-on-top popup on its own thread that never
// takes focus. Each quarter second it checks which program is in front and on which monitor, reads that
// program's frame rate (fps_win.cpp), and when the text changed draws the counters (ovparse.h, with GDI for
// the letters) into a premultiplied 32-bit bitmap that UpdateLayeredWindow shows with per-pixel alpha.
#include "win.h"
#include "overlay.h"
#include "fps.h"

template <class F> static F fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }

// ---------------------------------------------------------------- OSOVR's fonts
void overlay_fonts_load() {
    static bool done; if (done) return; done = true;
    HMODULE inst = GetModuleHandleW(0);
    static const int ids[3] = {2, 4, 8};   // Jersey 25, Press Start 2P, Stack Sans Headline (res/app.rc)
    for (int id : ids) {
        HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10 /* RT_RCDATA */));
        HGLOBAL g = r ? LoadResource(inst, r) : 0;
        void* p = g ? LockResource(g) : 0;
        DWORD n = r ? SizeofResource(inst, r) : 0, count = 0;
        if (p && n) AddFontMemResourceEx(p, n, 0, &count);
    }
}

// ---------------------------------------------------------------- letters with GDI (the raster backend)
struct GdiRas {
    HDC dc; HBITMAP bmp; HGDIOBJ oldBmp; u32* bits; int bw, bh;
    HFONT font[2]; wchar_t face[2][32]; int px[2], weight[2], spacing[2]; bool smooth[2];
    int capTop[2], base[2];
};
static bool gr_surface(GdiRas& g, int w, int h) {
    if (!g.dc) { g.dc = CreateCompatibleDC(0); if (!g.dc) return false; SetBkMode(g.dc, TRANSPARENT); SetTextColor(g.dc, RGB(255, 255, 255)); }
    if (g.bmp && w <= g.bw && h <= g.bh) return true;
    int nw = imax(w, g.bw), nh = imax(h, g.bh);
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = nw; bi.bmiHeader.biHeight = -nh;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = 0;
    HBITMAP b = CreateDIBSection(g.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    if (!b) return false;
    if (g.bmp) { SelectObject(g.dc, g.oldBmp); DeleteObject(g.bmp); }
    g.oldBmp = SelectObject(g.dc, b); g.bmp = b; g.bits = (u32*)bits; g.bw = nw; g.bh = nh;
    return true;
}
static void gr_free(GdiRas& g) {
    if (g.dc) { SelectObject(g.dc, GetStockObject(SYSTEM_FONT)); if (g.bmp) { SelectObject(g.dc, g.oldBmp); DeleteObject(g.bmp); } DeleteDC(g.dc); }
    for (int i = 0; i < 2; i++) if (g.font[i]) DeleteObject(g.font[i]);
    mem_zero(&g, sizeof g);
}
// Draws s white on black at (0,0) and returns its size.
static SIZE gr_draw(GdiRas& g, int which, const wchar_t* s) {
    SIZE sz; sz.cx = sz.cy = 0;
    int n = wlen(s);
    SelectObject(g.dc, g.font[which]); SetTextCharacterExtra(g.dc, g.spacing[which]);
    GetTextExtentPoint32W(g.dc, s, n, &sz);
    int w = sz.cx + g.px[which] / 2 + 4, h = sz.cy + 2;   // room for overhangs (italics, wide pixels)
    if (!gr_surface(g, w, h)) { sz.cx = sz.cy = 0; return sz; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) g.bits[y * g.bw + x] = 0;
    TextOutW(g.dc, 0, 0, s, n);
    GdiFlush();
    sz.cx = w; sz.cy = h;
    return sz;
}
static void gr_select(void* c, int which, const OvFont& f, int px, bool smooth) {
    GdiRas& g = *(GdiRas*)c;
    g.spacing[which] = f.spacing;
    if (g.font[which] && g.px[which] == px && g.weight[which] == f.weight && g.smooth[which] == smooth && weq(g.face[which], f.face)) return;
    if (!gr_surface(g, 16, 16)) return;
    if (g.font[which]) { SelectObject(g.dc, GetStockObject(SYSTEM_FONT)); DeleteObject(g.font[which]); }
    LOGFONTW lf; mem_zero(&lf, sizeof lf);
    lf.lfHeight = -px; lf.lfWeight = f.weight; lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = smooth ? 4 /* ANTIALIASED_QUALITY: grey, not ClearType's colour fringes */ : NONANTIALIASED_QUALITY;
    wcopy(lf.lfFaceName, 32, f.face);
    g.font[which] = CreateFontIndirectW(&lf);
    wcopy(g.face[which], 32, f.face); g.px[which] = px; g.weight[which] = f.weight; g.smooth[which] = smooth;
    // where the capitals (numbers: digits) start and sit, from the ink of "0" or "H"
    int sp = g.spacing[which]; g.spacing[which] = 0;
    SIZE sz = gr_draw(g, which, which ? L"H" : L"0");
    g.spacing[which] = sp;
    int top = -1, bot = -1;
    for (int y = 0; y < sz.cy; y++) for (int x = 0; x < sz.cx; x++) if ((g.bits[y * g.bw + x] & 255) >= 128) { if (top < 0) top = y; bot = y; break; }
    if (top < 0) { top = px / 5; bot = px * 4 / 5; }
    g.capTop[which] = top; g.base[which] = bot + 1;
}
static int gr_width(void* c, int which, const wchar_t* s) {
    GdiRas& g = *(GdiRas*)c; if (!g.dc || !g.font[which]) return 0;
    SelectObject(g.dc, g.font[which]); SetTextCharacterExtra(g.dc, g.spacing[which]);
    SIZE sz; sz.cx = 0; GetTextExtentPoint32W(g.dc, s, wlen(s), &sz);
    return sz.cx;
}
static void gr_metrics(void* c, int which, int* top, int* base) { GdiRas& g = *(GdiRas*)c; *top = g.capTop[which]; *base = g.base[which]; }
static void gr_mask(void* c, int which, const wchar_t* s, u8* cov, int w, int h, int x, int y) {
    GdiRas& g = *(GdiRas*)c; if (!g.font[which]) return;
    SIZE sz = gr_draw(g, which, s);
    for (int j = 0; j < sz.cy; j++) {
        int Y = y + j; if (Y < 0 || Y >= h) continue;
        for (int i = 0; i < sz.cx; i++) {
            int X = x + i; if (X < 0 || X >= w) continue;
            u8 v = (u8)(g.bits[j * g.bw + i] & 255);
            if (v > cov[Y * w + X]) cov[Y * w + X] = v;
        }
    }
}
static OvRaster gr_raster(GdiRas& g) { OvRaster r = {&g, gr_select, gr_width, gr_metrics, gr_mask}; return r; }

bool overlay_preview(const OvSettings& s, const OvFeed& f, float scale, OvImage& im, OvLayout& L) {
    static GdiRas g;
    overlay_fonts_load();
    OvRaster r = gr_raster(g);
    return ov_render(s, f, r, scale, im, L);
}

void overlay_blit_scaled(void* dc, const OvImage& im, int x, int y, int w, int h);
void overlay_blit(void* dc, const OvImage& im, int x, int y) { overlay_blit_scaled(dc, im, x, y, im.w, im.h); }
void overlay_blit_scaled(void* dc, const OvImage& im, int x, int y, int dw, int dh) {
    static HDC mdc; static HBITMAP bmp; static HGDIOBJ old; static u32* bits; static int bw, bh;
    if (!im.w || !im.h || !im.px) return;
    if (!mdc) mdc = CreateCompatibleDC(0);
    if (!mdc) return;
    if (!bmp || im.w > bw || im.h > bh) {
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        int nw = imax(im.w, bw), nh = imax(im.h, bh);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = nw; bi.bmiHeader.biHeight = -nh;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* p = 0; HBITMAP b = CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, &p, 0, 0);
        if (!b) return;
        if (bmp) { SelectObject(mdc, old); DeleteObject(bmp); }
        old = SelectObject(mdc, b); bmp = b; bits = (u32*)p; bw = nw; bh = nh;
    }
    for (int j = 0; j < im.h; j++) for (int i = 0; i < im.w; i++) bits[j * bw + i] = im.px[j * im.w + i];
    GdiFlush();
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    if (dw < 1 || dh < 1) return;
    int old2 = dw != im.w ? SetStretchBltMode((HDC)dc, 4 /* HALFTONE */) : 0;
    AlphaBlend((HDC)dc, x, y, dw, dh, mdc, 0, 0, im.w, im.h, bf);
    if (dw != im.w) SetStretchBltMode((HDC)dc, old2);
}

// ---------------------------------------------------------------- shared state
static struct {
    SRWLOCK lock; HANDLE thread; HWND hwnd; volatile LONG stop; bool started;
    OvSettings set; u32 setVer; OvFeed feed;
    OverlayStatus st;
} O;

// ---------------------------------------------------------------- the window thread
typedef HRESULT (WINAPI *GetDpiForMonitor_t)(HANDLE, int, UINT*, UINT*);
typedef BOOL (WINAPI *SetAffinity_t)(HWND, DWORD);
typedef HRESULT (WINAPI *QueryUNS_t)(int*);
struct MonInfo { DWORD cb; RECT mon, work; DWORD flags; };
static UINT mon_dpi(HANDLE m) {
    static GetDpiForMonitor_t f; static bool tried;
    if (!tried) { tried = true; f = fn<GetDpiForMonitor_t>(sysdll(L"shcore.dll"), "GetDpiForMonitor"); }
    UINT x = 96, y = 96;
    if (f && m && f(m, 0 /* MDT_EFFECTIVE_DPI */, &x, &y) == 0 && x) return x;
    return 96;
}
static int quns() {
    static QueryUNS_t q; static bool tried;
    if (!tried) { tried = true; q = fn<QueryUNS_t>(sysdll(L"shell32.dll"), "SHQueryUserNotificationState"); }
    int s = 0; return q && q(&s) == 0 ? s : 0;
}
// The program in front covers its whole monitor (full screen or borderless), and isn't the desktop.
static bool covers(HWND w, const RECT& m) {
    if (!w) return false;
    wchar_t cls[32]; cls[0] = 0; GetClassNameW(w, cls, 32);
    if (weq(cls, L"Progman") || weq(cls, L"WorkerW") || weq(cls, L"Shell_TrayWnd") || weq(cls, L"Shell_SecondaryTrayWnd")) return false;
    RECT r; if (!GetWindowRect(w, &r)) return false;
    return r.left <= m.left && r.top <= m.top && r.right >= m.right && r.bottom >= m.bottom;
}

static struct {
    GdiRas ras; OvImage im; OvLayout L;
    HDC mem; HBITMAP bmp; HGDIOBJ oldBmp; u32* bits; int bw, bh;
    bool shown, hidden; int x, y, w, h;
    OvItem last[OV_N]; int lastN; u32 lastVer; float lastScale;
    u64 lastTop; HWND lastFg; int affinity;
} W;

static bool win_surface(int w, int h) {
    if (!W.mem) W.mem = CreateCompatibleDC(0);
    if (!W.mem) return false;
    if (W.bmp && W.bw == w && W.bh == h) return true;
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = 0;
    HBITMAP b = CreateDIBSection(W.mem, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    if (!b) return false;
    if (W.bmp) { SelectObject(W.mem, W.oldBmp); DeleteObject(W.bmp); }
    W.oldBmp = SelectObject(W.mem, b); W.bmp = b; W.bits = (u32*)bits; W.bw = w; W.bh = h;
    return true;
}
static void hide() { if (W.shown && O.hwnd) ShowWindow(O.hwnd, SW_HIDE); W.shown = false; }
static void set_status(int state, bool excl, unsigned pid, bool fpsOk, float fps) {
    AcquireSRWLockExclusive(&O.lock);
    O.st.state = state; O.st.exclusive = excl; O.st.fgPid = pid; O.st.fpsOk = fpsOk; O.st.fps = fps;
    O.st.x = W.x; O.st.y = W.y; O.st.w = W.shown ? W.w : 0; O.st.h = W.shown ? W.h : 0;
    ReleaseSRWLockExclusive(&O.lock);
}

static void tick() {
    OvSettings s; OvFeed f; u32 ver;
    AcquireSRWLockExclusive(&O.lock); s = O.set; f = O.feed; ver = O.setVer; ReleaseSRWLockExclusive(&O.lock);
    HWND fg = GetForegroundWindow();
    DWORD pid = 0; if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) pid = 0;   // OSOVR itself: no game to count
    HANDLE mon = MonitorFromWindow(fg ? fg : O.hwnd, MONITOR_DEFAULTTOPRIMARY);
    MonInfo mi; mem_zero(&mi, sizeof mi); mi.cb = sizeof mi;
    if (!GetMonitorInfoW(mon, &mi)) { mi.mon.left = mi.mon.top = 0; mi.mon.right = GetSystemMetrics(0); mi.mon.bottom = GetSystemMetrics(1); }
    bool full = covers(fg, mi.mon), excl = full && quns() == 3 /* QUNS_RUNNING_D3D_FULL_SCREEN */;
    float fps = 0; bool fpsOk = false;
    if ((s.show >> OVS_FPS) & 1 && pid) fpsOk = fps_get(pid, fps);
    if (fpsOk) { f.fps = fps; f.have |= 1u << OV_FPS; } else f.have &= ~(1u << OV_FPS);
    if (W.hidden) { hide(); set_status(OVST_HOTKEY_HIDDEN, excl, pid, fpsOk, fps); return; }
    if (s.when == OVW_FULLSCREEN && !full) { hide(); set_status(OVST_WAITING_FULLSCREEN, excl, pid, fpsOk, fps); return; }
    float scale = (float)mon_dpi(mon) / 96.0f;
    OvItem it[OV_N]; mem_zero(it, sizeof it); int n = ov_items(s, f, it);
    bool same = n == W.lastN && ver == W.lastVer && scale == W.lastScale && !mem_cmp_ne(it, W.last, sizeof(OvItem) * (usize)n);
    if (!same || !W.shown) {
        OvRaster r = gr_raster(W.ras);
        if (!ov_render(s, f, r, scale, W.im, W.L) || !win_surface(W.im.w, W.im.h)) { hide(); set_status(OVST_FAILED, excl, pid, fpsOk, fps); return; }
        for (int i = 0; i < W.im.w * W.im.h; i++) W.bits[i] = W.im.px[i];
        mem_copy(W.last, it, sizeof(OvItem) * (usize)n); W.lastN = n; W.lastVer = ver; W.lastScale = scale;
    }
    int x, y;
    ov_place(s.corner, s.padTop, s.padBottom, s.padSide, scale, mi.mon.left, mi.mon.top, mi.mon.right, mi.mon.bottom, W.im.w, W.im.h, x, y);
    POINT dst = {x, y}, src = {0, 0}; SIZE size = {W.im.w, W.im.h};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(O.hwnd, 0, &dst, &size, W.mem, &src, 0, &bf, ULW_ALPHA);
    W.x = x; W.y = y; W.w = W.im.w; W.h = W.im.h;
    int aff = s.capture ? 0 : 0x11;   // WDA_NONE, WDA_EXCLUDEFROMCAPTURE (Windows 10 2004 and later)
    if (aff != W.affinity) {
        static SetAffinity_t sa; static bool tried;
        if (!tried) { tried = true; sa = fn<SetAffinity_t>(GetModuleHandleW(L"user32.dll"), "SetWindowDisplayAffinity"); }
        if (sa) sa(O.hwnd, (DWORD)aff);
        W.affinity = aff;
    }
    u64 now = GetTickCount64();
    if (!W.shown) { ShowWindow(O.hwnd, SW_SHOWNOACTIVATE); W.shown = true; }
    if (fg != W.lastFg || now - W.lastTop > 2000) {   // stay above windows that are always on top themselves
        SetWindowPos(O.hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        W.lastFg = fg; W.lastTop = now;
    }
    set_status(OVST_SHOWN, excl, pid, fpsOk, fps);
}

enum { WM_OV_POKE = 0x8020 };
static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_TIMER: tick(); return 0;
    case WM_OV_POKE: tick(); return 0;
    case WM_HOTKEY: W.hidden = !W.hidden; tick(); return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
static DWORD WINAPI thread_main(void*) {
    overlay_fonts_load();
    HINSTANCE inst = GetModuleHandleW(0);
    WNDCLASSEXW wc; mem_zero(&wc, sizeof wc);
    wc.cbSize = sizeof wc; wc.lpfnWndProc = wndproc; wc.hInstance = inst; wc.lpszClassName = L"osovrOverlay";
    RegisterClassExW(&wc);
    HWND h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                             wc.lpszClassName, L"OSOVR overlay", WS_POPUP, 0, 0, 1, 1, 0, 0, inst, 0);
    if (!h) { AcquireSRWLockExclusive(&O.lock); O.st.state = OVST_FAILED; ReleaseSRWLockExclusive(&O.lock); return 0; }
    O.hwnd = h;
    bool hk = RegisterHotKey(h, 1, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'O') != 0;
    AcquireSRWLockExclusive(&O.lock); O.st.hotkeyOk = hk; ReleaseSRWLockExclusive(&O.lock);
    set_timer_lazy(h, 1, 250, 25);
    tick();
    MSG msg;
    while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    if (hk) UnregisterHotKey(h, 1);
    gr_free(W.ras); ov_free(W.im);
    if (W.mem) { if (W.bmp) { SelectObject(W.mem, W.oldBmp); DeleteObject(W.bmp); } DeleteDC(W.mem); }
    W.mem = 0; W.bmp = 0; W.bits = 0; W.bw = W.bh = 0; W.shown = false; W.lastN = -1;
    O.hwnd = 0;
    return 0;
}

// ---------------------------------------------------------------- the UI thread's side
void overlay_apply(const OvSettings& s) {
    if (!O.started) { O.started = true; InitializeSRWLock(&O.lock); }
    AcquireSRWLockExclusive(&O.lock); O.set = s; O.setVer++; ReleaseSRWLockExclusive(&O.lock);
    if (s.on && ((s.show >> OVS_FPS) & 1)) fps_start(); else fps_stop();
    if (!s.on) { overlay_stop(); return; }
    if (!O.thread) {
        DWORD id = 0;
        // its own thread with a small stack: drawing never waits on the UI, and the UI never waits on it
        O.thread = CreateThread(0, 256 * 1024, thread_main, 0, STACK_SIZE_PARAM_IS_A_RESERVATION, &id);
        if (!O.thread) { AcquireSRWLockExclusive(&O.lock); O.st.state = OVST_FAILED; ReleaseSRWLockExclusive(&O.lock); }
    } else if (O.hwnd) PostMessageW(O.hwnd, WM_OV_POKE, 0, 0);
}
void overlay_feed(const OvFeed& f) {
    if (!O.started) return;
    AcquireSRWLockExclusive(&O.lock); O.feed = f; ReleaseSRWLockExclusive(&O.lock);
}
void overlay_status(OverlayStatus& s) {
    if (!O.started) { mem_zero(&s, sizeof s); return; }
    AcquireSRWLockExclusive(&O.lock); s = O.st; ReleaseSRWLockExclusive(&O.lock);
    if (!O.thread) s.state = OVST_OFF;
}
void overlay_stop() {
    if (!O.thread) return;
    for (int i = 0; i < 50 && !O.hwnd; i++) Sleep(10);   // just started: let it make its window
    if (O.hwnd) PostMessageW(O.hwnd, WM_CLOSE, 0, 0);
    WaitForSingleObject(O.thread, 2000);
    CloseHandle(O.thread); O.thread = 0;
    AcquireSRWLockExclusive(&O.lock); O.st.state = OVST_OFF; ReleaseSRWLockExclusive(&O.lock);
}
