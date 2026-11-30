// Screen capture for the phone's screen view (screen.h). GDI only: BitBlt from the desktop into a scaled DIB, the mouse pointer
// drawn on top, then jpegenc.h. Runs on the remote server's thread, one request at a time.
#include "win.h"
#include "screen.h"
#include "jpegenc.h"
#include "inputparse.h"
#include "scale.h"

static ScreenMon g_mon[SCR_MON_MAX]; static int g_monN;
struct MonInfoS { DWORD cb; RECT mon, work; DWORD flags; };
static BOOL CALLBACK mon_cb(HANDLE m, HDC, RECT*, LPARAM) {
    if (g_monN >= SCR_MON_MAX) return 0;
    MonInfoS mi; mem_zero(&mi, sizeof mi); mi.cb = sizeof mi;
    if (!GetMonitorInfoW(m, &mi)) return 1;
    ScreenMon& s = g_mon[g_monN++]; s.x = mi.mon.left; s.y = mi.mon.top; s.w = mi.mon.right - mi.mon.left; s.h = mi.mon.bottom - mi.mon.top; s.primary = (mi.flags & 1) != 0;
    return 1;
}
int screen_monitors(ScreenMon* out, int cap) {
    g_monN = 0; EnumDisplayMonitors(0, 0, mon_cb, 0);
    for (int i = 1; i < g_monN; i++) if (g_mon[i].primary && !g_mon[0].primary) { ScreenMon t = g_mon[0]; g_mon[0] = g_mon[i]; g_mon[i] = t; }   // the primary first
    int n = g_monN < cap ? g_monN : cap;
    for (int i = 0; i < n; i++) out[i] = g_mon[i];
    return n;
}

enum { MAX_PIX = 2560 * 1600, LIVE_MAXW = 1920, LIVE_PIX = 1920 * 1344 };
static u8* g_rgb;    // the picture as RGB for the encoder; allocated on first use, freed by screen_release()
static u8* g_bgra;   // the picture as BGRA for the H.264 encoder (the live view)
void screen_release() { if (g_rgb) { mem_free(g_rgb); g_rgb = 0; } }

static void draw_cursor(HDC mem, const ScreenMon& s, int tw, int th, bool native) {   // the mouse pointer, which BitBlt doesn't capture
    CURSORINFO ci; mem_zero(&ci, sizeof ci); ci.cbSize = sizeof ci;
    if (!(GetCursorInfo(&ci) && (ci.flags & 1) && ci.hCursor && ci.ptScreenPos.x >= s.x && ci.ptScreenPos.x < s.x + s.w && ci.ptScreenPos.y >= s.y && ci.ptScreenPos.y < s.y + s.h)) return;
    ICONINFO ii; mem_zero(&ii, sizeof ii); int hx = 0, hy = 0;
    if (GetIconInfo(ci.hCursor, &ii)) { hx = (int)ii.xHotspot; hy = (int)ii.yHotspot; if (ii.hbmMask) DeleteObject(ii.hbmMask); if (ii.hbmColor) DeleteObject(ii.hbmColor); }
    if (native) { DrawIconEx(mem, ci.ptScreenPos.x - s.x - hx, ci.ptScreenPos.y - s.y - hy, ci.hCursor, 0, 0, 0, 0, 3 /* DI_NORMAL */); return; }   // at the monitor's own size
    int cs = GetSystemMetrics(13 /* SM_CXCURSOR */) * tw / s.w; if (cs < 14) cs = 14; if (cs > 48) cs = 48;
    int px = (ci.ptScreenPos.x - s.x) * tw / s.w - hx * cs / 32, py = (ci.ptScreenPos.y - s.y) * th / s.h - hy * cs / 32;
    DrawIconEx(mem, px, py, ci.hCursor, cs, cs, 0, 0, 3);
}

// The still picture (a JPEG): a scaled copy of the monitor, made fresh for each request.
static int grab(int mon, int maxW, int quality, u32 prevHash, u8* out, int cap, ScreenFrame& f) {
    ScreenMon m[SCR_MON_MAX]; int n = screen_monitors(m, SCR_MON_MAX);
    if (n < 1) return -1;
    if (mon < 0 || mon >= n) mon = 0;
    const ScreenMon& s = m[mon];
    if (s.w < 1 || s.h < 1) return -1;
    if (maxW < 160) maxW = 160;
    int tw = maxW < s.w ? maxW : s.w, th = (int)((long long)s.h * tw / s.w); if (th < 1) th = 1;
    while ((long long)tw * th > MAX_PIX) { tw = tw * 9 / 10; th = (int)((long long)s.h * tw / s.w); }
    f.w = tw; f.h = th; f.cw = tw; f.ch = th; f.srcW = s.w; f.srcH = s.h; f.mon = mon; f.monN = n; f.hash = 0;

    HDC scr = GetDC(0); if (!scr) return -1;
    HDC mem = CreateCompatibleDC(scr);
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = tw; bi.bmiHeader.biHeight = -th; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* bits = 0; HBITMAP dib = mem ? CreateDIBSection(scr, &bi, 0, &bits, 0, 0) : 0;
    int rc = -1;
    if (dib && bits) {
        HGDIOBJ old = SelectObject(mem, dib);
        SetStretchBltMode(mem, 4 /* HALFTONE: averages the pixels, so small text stays readable */);
        SetBrushOrgEx(mem, 0, 0, 0);
        bool ok = StretchBlt(mem, 0, 0, tw, th, scr, s.x, s.y, s.w, s.h, 0x00CC0020 /* SRCCOPY */ | 0x40000000 /* CAPTUREBLT: also layered windows, like the overlay */) != 0;
        if (ok) {
            draw_cursor(mem, s, tw, th, false);
            if (!g_rgb) g_rgb = (u8*)mem_alloc((usize)MAX_PIX * 3);
            if (g_rgb) {
                const u32* px = (const u32*)bits; u8* o = g_rgb; u32 h = 2166136261u; int total = tw * th;
                for (int i = 0; i < total; i++) { u32 v = px[i]; h = (h ^ v) * 16777619u; o[0] = (u8)(v >> 16); o[1] = (u8)(v >> 8); o[2] = (u8)v; o += 3; }
                f.hash = h;
                if (h == prevHash && prevHash) rc = 0;
                else { int k = jpeg_encode(g_rgb, tw, th, quality, out, cap); rc = k > 0 ? k : -1; }
            }
        }
        SelectObject(mem, old);
    }
    if (dib) DeleteObject(dib);
    if (mem) DeleteDC(mem);
    ReleaseDC(0, scr);
    return rc;
}

int screen_grab(int mon, int maxW, int quality, u32 prevHash, u8* out, int cap, ScreenFrame& f) { return grab(mon, maxW, quality, prevHash, out, cap, f); }

// The live view: the capture surface stays alive between frames (making one every frame was a good part of the cost), the monitor is copied with a plain
// BitBlt at its own size, the pointer drawn on it, and only a monitor wider than the limit is scaled (area-averaged, scale.h). All from one thread.
static struct { HDC mem; HBITMAP dib; HGDIOBJ old; void* bits; int w, h; } CAP;
static int g_bgraW, g_bgraH;   // the coded size the live buffer was last laid out for
static void cap_free() {
    if (CAP.mem) { if (CAP.old) SelectObject(CAP.mem, CAP.old); if (CAP.dib) DeleteObject(CAP.dib); DeleteDC(CAP.mem); }
    mem_zero(&CAP, sizeof CAP);
}
void screen_live_release() { cap_free(); if (g_bgra) { mem_free(g_bgra); g_bgra = 0; } g_bgraW = g_bgraH = 0; }

int screen_grab_bgra(int mon, int maxW, u32 prevHash, const u8** bgra, ScreenFrame& f) {
    ScreenMon m[SCR_MON_MAX]; int n = screen_monitors(m, SCR_MON_MAX);
    if (n < 1) return -1;
    if (mon < 0 || mon >= n) mon = 0;
    const ScreenMon& s = m[mon];
    if (s.w < 2 || s.h < 2 || s.w > 8192) return -1;
    if (maxW > LIVE_MAXW) maxW = LIVE_MAXW; if (maxW < 320) maxW = 320;
    int cw = s.w <= maxW ? s.w : maxW, ch = (int)((long long)s.h * cw / s.w); cw &= ~1; ch &= ~1; if (cw < 2) cw = 2; if (ch < 2) ch = 2;
    while ((long long)((cw + 15) & ~15) * ((ch + 15) & ~15) > LIVE_PIX) { cw = (cw * 9 / 10) & ~1; ch = ((int)((long long)s.h * cw / s.w)) & ~1; if (cw < 2) cw = 2; if (ch < 2) ch = 2; }
    int tw = (cw + 15) & ~15, th = (ch + 15) & ~15;
    f.w = tw; f.h = th; f.cw = cw; f.ch = ch; f.srcW = s.w; f.srcH = s.h; f.mon = mon; f.monN = n; f.hash = 0;

    HDC scr = GetDC(0); if (!scr) return -1;
    if (CAP.mem && (CAP.w != s.w || CAP.h != s.h)) cap_free();
    if (!CAP.mem) {
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = s.w; bi.bmiHeader.biHeight = -s.h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        CAP.mem = CreateCompatibleDC(scr); CAP.dib = CAP.mem ? CreateDIBSection(scr, &bi, 0, &CAP.bits, 0, 0) : 0;
        if (!CAP.dib || !CAP.bits) { cap_free(); ReleaseDC(0, scr); return -1; }
        CAP.old = SelectObject(CAP.mem, CAP.dib); CAP.w = s.w; CAP.h = s.h;
    }
    bool ok = BitBlt(CAP.mem, 0, 0, s.w, s.h, scr, s.x, s.y, 0x00CC0020 /* SRCCOPY; no CAPTUREBLT, which is several times slower (the desktop compositor already includes layered windows) */) != 0;
    ReleaseDC(0, scr);
    if (!ok) return -1;
    draw_cursor(CAP.mem, s, s.w, s.h, true);
    const u32* src = (const u32*)CAP.bits; long long total = (long long)s.w * s.h;
    u32 h = 2166136261u;
    for (long long i = 0; i < total; i += 3) h = (h ^ src[i]) * 16777619u;   // every third pixel is plenty to tell a change from none, and cheap
    for (long long i = total - 1; i >= 0 && i > total - 64; i--) h = (h ^ src[i]) * 16777619u;
    f.hash = h;
    if (h == prevHash && prevHash) return 0;
    if (!g_bgra) g_bgra = (u8*)mem_alloc((usize)LIVE_PIX * 4 + 4096);
    if (!g_bgra) return -1;
    if (g_bgraW != tw || g_bgraH != th) { mem_zero(g_bgra, (usize)tw * th * 4); g_bgraW = tw; g_bgraH = th; }   // the padding stays black
    u32* dst = (u32*)g_bgra;
    if (cw == s.w && ch == s.h) for (int y = 0; y < ch; y++) mem_copy(dst + (usize)y * tw, src + (usize)y * s.w, (usize)cw * 4);
    else if (!box_scale(src, s.w, s.h, dst, tw, cw, ch)) return -1;
    *bgra = g_bgra; return 1;
}

// ---------------------------------------------------------------- remote control: SendInput
// INPUT is 40 bytes on x64: the type, 4 bytes of padding, then the union (the mouse and keyboard forms are spelled out here).
struct MouseIn { DWORD type, pad; LONG dx, dy; DWORD data, flags, time, pad2; ULONG_PTR extra; };
struct KeyIn   { DWORD type, pad; WORD vk, scan; DWORD flags, time, pad2; ULONG_PTR extra; u8 tail[8]; };
typedef UINT (WINAPI *SendInput_t)(UINT, void*, int);
static bool is_extended_key(int vk) {   // the keys whose scan codes carry the 0xE0 prefix
    return (vk >= 0x21 && vk <= 0x28) || vk == 0x2D || vk == 0x2E || vk == 0x5B || vk == 0x5C || vk == 0x6F || vk == 0xA3 || vk == 0xA5;
}
int screen_input(int mon, const InEv* ev, int n) {
    static SendInput_t send; static bool tried; static int px = 5000, py = 5000;   // the pointer, as last placed
    if (!tried) { tried = true; HMODULE u = LoadLibraryExW(L"user32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32); send = u ? (SendInput_t)GetProcAddress(u, "SendInput") : 0; }
    if (!send) return 0;
    ScreenMon m[SCR_MON_MAX]; int mc = screen_monitors(m, SCR_MON_MAX);
    if (mc < 1) return 0;
    if (mon < 0 || mon >= mc) mon = 0;
    int vx = GetSystemMetrics(76), vy = GetSystemMetrics(77), vw = GetSystemMetrics(78), vh = GetSystemMetrics(79);   // the whole desktop: SM_X/YVIRTUALSCREEN, SM_CX/CYVIRTUALSCREEN
    if (vw < 2 || vh < 2) return 0;
    int done = 0;
    for (int i = 0; i < n; i++) {
        const InEv& e = ev[i];
        if (e.t == IN_MOVE || e.t == IN_DOWN || e.t == IN_UP || e.t == IN_WHEEL || e.t == IN_HWHEEL) {
            MouseIn mi; mem_zero(&mi, sizeof mi); mi.type = 0 /* INPUT_MOUSE */;
            if (e.t == IN_MOVE) { px = e.a; py = e.b; }
            long long ax = m[mon].x + (long long)px * (m[mon].w - 1) / 10000, ay = m[mon].y + (long long)py * (m[mon].h - 1) / 10000;
            mi.dx = (LONG)((ax - vx) * 65535 / (vw - 1)); mi.dy = (LONG)((ay - vy) * 65535 / (vh - 1));
            mi.flags = 0x0001 /* MOVE */ | 0x8000 /* ABSOLUTE */ | 0x4000 /* VIRTUALDESK */;   // every mouse event carries the position, so a click lands where the finger is
            if (e.t == IN_DOWN) mi.flags |= e.a == 0 ? 0x0002 : e.a == 1 ? 0x0008 : 0x0020;
            if (e.t == IN_UP)   mi.flags |= e.a == 0 ? 0x0004 : e.a == 1 ? 0x0010 : 0x0040;
            if (e.t == IN_WHEEL)  { mi.flags |= 0x0800; mi.data = (DWORD)(LONG)e.a; }
            if (e.t == IN_HWHEEL) { mi.flags |= 0x1000; mi.data = (DWORD)(LONG)e.a; }
            if (send(1, &mi, (int)sizeof mi) == 1) done++;
        } else {
            KeyIn k[2]; mem_zero(k, sizeof k); k[0].type = k[1].type = 1 /* INPUT_KEYBOARD */;
            int cnt = 0;
            if (e.t == IN_CHAR) { k[0].scan = (WORD)e.a; k[0].flags = 0x0004 /* UNICODE */; k[1].scan = (WORD)e.a; k[1].flags = 0x0004 | 0x0002 /* KEYUP */; cnt = 2; }
            else {
                DWORD ext = is_extended_key(e.a) ? 0x0001 : 0;
                k[0].vk = k[1].vk = (WORD)e.a; k[0].flags = ext; k[1].flags = ext | 0x0002;
                if (e.t == IN_KEY) cnt = 2;
                else if (e.t == IN_KEYDOWN) cnt = 1;
                else { k[0] = k[1]; cnt = 1; }
            }
            if (send((UINT)cnt, k, (int)sizeof k[0]) == (UINT)cnt) done++;
        }
    }
    return done;
}
static_assert(sizeof(MouseIn) == 40 && sizeof(KeyIn) == 40, "SendInput's INPUT is 40 bytes on x64");
