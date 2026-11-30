// GDI primitives and widgets. Stock DC brush/pen are used so drawing allocates no GDI objects
// except a few pens for thick or dashed lines.
#include "ui.h"

Ui U;

// ---- text measurement cache ----
// Layout measures the same labels many times per frame (every repaint lays the page out again). Widths and wrapped heights
// depend only on the text, the font and the wrap width, so they are kept in a small table keyed by a 64-bit hash of all
// three; any change of fonts (DPI, settings) empties it.
static unsigned g_fontGen = 1;
struct TmEnt { unsigned long long h; unsigned gen; int val; };
static TmEnt g_tm[1024];
static unsigned long long tm_hash(const wchar_t* s, int& n, int f, int width) {
    unsigned long long h = 1469598103934665603ull;
    int i = 0; for (; s[i]; i++) { h ^= (unsigned)s[i]; h *= 1099511628211ull; }
    n = i; h ^= (unsigned long long)(unsigned)f << 40 ^ (unsigned long long)(unsigned)(width + 1) << 8 ^ (unsigned long long)(unsigned)i << 52; h *= 1099511628211ull;
    return h | 1;   // never 0, the empty slot
}
static TmEnt* tm_find(unsigned long long h) {
    TmEnt* e = &g_tm[(h >> 7) & 1023];
    return e->h == h && e->gen == g_fontGen ? e : 0;
}
static void tm_put(unsigned long long h, int v) { TmEnt* e = &g_tm[(h >> 7) & 1023]; e->h = h; e->gen = g_fontGen; e->val = v; }

void ui_make_fonts(float scale) {
    ui_free_fonts();
    g_fontGen++;
    overlay_fonts_load();
    struct Spec { double px; int weight; bool italic; };
    static const Spec spec[F_COUNT] = {
        {14, FW_NORMAL, false},   // F_BODY
        {14, FW_SEMIBOLD, false}, // F_BODYB
        {14, FW_NORMAL, true},    // F_BODYI
        {12.5, FW_NORMAL, false}, // F_SMALL
        {12.5, FW_SEMIBOLD, false}, // F_SMALLB
        {11, FW_NORMAL, false},   // F_TINY
        {21, FW_SEMIBOLD, false}, // F_H2
        {62, FW_NORMAL, false},   // F_BIG (Stack Sans Headline, like the app name)
        {21, FW_NORMAL, false},   // F_BIGUNIT
        {26, FW_NORMAL, false},   // F_STAT (Stack Sans Headline)
        {32, FW_NORMAL, false},   // F_TITLE (serif page titles)
        {42, FW_NORMAL, false},   // F_BRAND (Stack Sans Headline, the app name in the header)
    };
    for (int i = 0; i < F_COUNT; i++) {
        LOGFONTW lf; mem_zero(&lf, sizeof lf);
        lf.lfHeight = -(LONG)(spec[i].px * scale + 0.5);
        lf.lfWeight = spec[i].weight; lf.lfItalic = spec[i].italic;
        bool brand = i == F_BRAND || i == F_BIG || i == F_STAT;   // the app name and every large number: Stack Sans Headline Bold
        // large type is always smoothed in grey, whatever Windows' ClearType setting: no colour fringes, no jagged edges (the font's gasp table allows it at every size)
        lf.lfCharSet = DEFAULT_CHARSET; lf.lfQuality = brand ? ANTIALIASED_QUALITY : CLEARTYPE_QUALITY;
        wcopy(lf.lfFaceName, 32, i == F_TITLE ? L"Georgia" : brand ? L"Stack Sans Headline" : L"Segoe UI");
        U.font[i] = CreateFontIndirectW(&lf);
    }
}
void ui_free_fonts() { for (int i = 0; i < F_COUNT; i++) if (U.font[i]) { DeleteObject(U.font[i]); U.font[i] = 0; } }

void ui_alpha_init(HDC ref) {
    if (U.alphaDC) return;
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = 1; bi.bmiHeader.biHeight = 1;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = 0;
    U.alphaDC = CreateCompatibleDC(ref);
    U.alphaBmp = CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    U.alphaPx = (unsigned*)bits;
    SelectObject(U.alphaDC, U.alphaBmp);
}

void fill(const RECT& r, COLORREF c) {
    SetDCBrushColor(U.dc, c);
    FillRect(U.dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
void fill_alpha(const RECT& r, COLORREF c, int alpha) {
    if (!U.alphaPx) { fill(r, c); return; }
    *U.alphaPx = ((unsigned)GetRValue(c) << 16) | ((unsigned)GetGValue(c) << 8) | GetBValue(c);
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, (BYTE)iclamp(alpha, 0, 255), 0};
    AlphaBlend(U.dc, r.left, r.top, r.right - r.left, r.bottom - r.top, U.alphaDC, 0, 0, 1, 1, bf);
}
// ---- GDI objects kept between frames ----
// A repaint draws the same pens and rounded clip shapes over and over; creating and deleting each one every frame is
// pure overhead. Small LRU caches hand back the same objects (pens are never left selected, and a clip region is copied
// by ExtSelectClipRgn, so an evicted one can always be deleted).
HPEN pen_get(int style, int width, COLORREF c) {
    struct K { int st, w; COLORREF c; HPEN p; unsigned use; };
    static K k[24]; static unsigned clk;
    int lru = 0;
    for (int i = 0; i < 24; i++) {
        if (k[i].p && k[i].st == style && k[i].w == width && k[i].c == c) { k[i].use = ++clk; return k[i].p; }
        if (k[i].use < k[lru].use) lru = i;
    }
    if (k[lru].p) DeleteObject(k[lru].p);
    k[lru].st = style; k[lru].w = width; k[lru].c = c; k[lru].p = CreatePen(style, width, c); k[lru].use = ++clk;
    return k[lru].p;
}
static HRGN rrgn_get(const RECT& r, int radius) {
    struct K { int l, t, rr, b, rad; HRGN g; unsigned use; };
    static K k[48]; static unsigned clk;
    int lru = 0;
    for (int i = 0; i < 48; i++) {
        if (k[i].g && k[i].l == r.left && k[i].t == r.top && k[i].rr == r.right && k[i].b == r.bottom && k[i].rad == radius) { k[i].use = ++clk; return k[i].g; }
        if (k[i].use < k[lru].use) lru = i;
    }
    if (k[lru].g) DeleteObject(k[lru].g);
    k[lru].l = r.left; k[lru].t = r.top; k[lru].rr = r.right; k[lru].b = r.bottom; k[lru].rad = radius;
    k[lru].g = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius * 2, radius * 2); k[lru].use = ++clk;
    return k[lru].g;
}

void frame(const RECT& r, COLORREF c) {
    fill(R(r.left, r.top, r.right, r.top + 1), c); fill(R(r.left, r.bottom - 1, r.right, r.bottom), c);
    fill(R(r.left, r.top, r.left + 1, r.bottom), c); fill(R(r.right - 1, r.top, r.right, r.bottom), c);
}
void rrect(const RECT& r, int radius, COLORREF fillC, COLORREF border) {
    HGDIOBJ ob = SelectObject(U.dc, GetStockObject(DC_BRUSH)), op = SelectObject(U.dc, GetStockObject(DC_PEN));
    SetDCBrushColor(U.dc, fillC); SetDCPenColor(U.dc, border);
    RoundRect(U.dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(U.dc, ob); SelectObject(U.dc, op);
}
void rrect_edge(const RECT& r, int radius, COLORREF border) {   // outline only
    HGDIOBJ ob = SelectObject(U.dc, GetStockObject(NULL_BRUSH)), op = SelectObject(U.dc, GetStockObject(DC_PEN));
    SetDCPenColor(U.dc, border);
    RoundRect(U.dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(U.dc, ob); SelectObject(U.dc, op);
}
void fill_alpha_round(const RECT& r, int radius, COLORREF c, int alpha) {   // like fill_alpha, but clipped to a round rect (radius = avSz/2 for a full circle)
    if (!U.alphaPx) { rrect(r, radius, c, c); return; }
    HRGN rg = rrgn_get(r, radius);
    int sv = SaveDC(U.dc);
    ExtSelectClipRgn(U.dc, rg, RGN_AND);
    fill_alpha(r, c, alpha);
    RestoreDC(U.dc, sv);
}

// ---- glass and ambient ----
// The glow is rendered once per window size into a half-resolution DIB 12% larger than the window. Drifting it
// is only a change of the source offset, so animating costs one StretchBlt per pane per frame, no per-pixel work.
static double sin_t(double turns) {   // sine of 2*pi*turns (parabola approximation, error under 1%)
    turns -= (double)(long long)turns; if (turns < 0) turns += 1;
    double sgn = 1; if (turns > 0.5) { turns -= 0.5; sgn = -1; }
    double y = 8 * turns * (1 - 2 * turns);        // 0..1 over half a turn
    return sgn * (y * (0.775 + 0.225 * y));
}
void ambient_free() {
    if (U.bgDC) { SelectObject(U.bgDC, U.bgOld); DeleteObject(U.bgBmp); DeleteDC(U.bgDC); }
    U.bgDC = 0; U.bgBmp = 0; U.bgPx = 0; U.bgWinW = U.bgWinH = 0;
}
void ambient_build(HDC ref, int winW, int winH) {
    if (U.bgDC && U.bgWinW == winW && U.bgWinH == winH) return;
    ambient_free();
    int mx = winW * 6 / 100, my = winH * 6 / 100;
    int tw = (winW + 2 * mx) / 2 + 2, th = (winH + 2 * my) / 2 + 2;
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = tw; bi.bmiHeader.biHeight = -th;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = 0;
    U.bgDC = CreateCompatibleDC(ref);
    U.bgBmp = CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    U.bgPx = (unsigned*)bits;
    U.bgOld = SelectObject(U.bgDC, U.bgBmp);
    U.bgW = tw; U.bgH = th; U.bgWinW = winW; U.bgWinH = winH; U.bgOx = mx; U.bgOy = my;
    // four soft glows (slate blue, steel, indigo, silver) over the desk colour, each fading out by 70% of its radius
    struct Blob { double cx, cy, rad; int r, g, b; double a; };
    const Blob bl[4] = {
        {0.12, 0.08, 0.42, 120, 128, 182, 0.24 * 0.6}, {0.88, 0.14, 0.38, 84, 92, 150, 0.24 * 0.6},
        {0.70, 0.96, 0.46, 62, 66, 128, 0.22 * 0.6},  {0.06, 0.90, 0.34, 200, 206, 232, 0.10 * 0.6} };
    for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
        double wx = (double)(x * 2 - mx) / winW, wyc = (double)(y * 2 - my) / winH;   // radii are in "vw": the y distance is rescaled to the width below
        double R_ = g_hiCon ? 0 : 19, G_ = g_hiCon ? 0 : 18, B_ = g_hiCon ? 0 : 17;   // high contrast: plain black, no glow
        for (int k = 0; k < (g_hiCon ? 0 : 4); k++) {
            double dx = wx - bl[k].cx, dy = (wyc - bl[k].cy) * winH / winW;
            double d2 = (dx * dx + dy * dy) / (bl[k].rad * bl[k].rad * 0.49);   // 1 at 70% of the radius
            if (d2 >= 1) continue;
            double t = 1 - d2; double a = bl[k].a * t * t * (3 - 2 * t);
            R_ += (bl[k].r - R_) * a; G_ += (bl[k].g - G_) * a; B_ += (bl[k].b - B_) * a;
        }
        static const unsigned char bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};   // ordered dither: no banding in the slow gradients
        double dth = (bayer[(y & 3) * 4 + (x & 3)] + 0.5) / 16.0;
        U.bgPx[y * tw + x] = ((unsigned)(R_ + dth) << 16) | ((unsigned)(G_ + dth) << 8) | (unsigned)(B_ + dth);
    }
}
static void drift_offsets(double sec, int& ox, int& oy) {
    int mx = U.bgWinW * 6 / 100, my = U.bgWinH * 6 / 100;
    ox = mx + (int)(sin_t(sec / 38.0) * mx * 0.8); oy = my + (int)(sin_t(sec / 29.0 + 0.25) * my * 0.8);
}
void ambient_drift(double sec) {   // glow: about 4% of the window over a 38 s sway; the grid stands still
    if (!U.bgDC) return;
    drift_offsets(sec, U.bgOx, U.bgOy);
    U.gridOx = 0; U.gridOy = 0;
}
bool ambient_moved(double sec) {   // would the glow land on different pixels than the last paint? (it is drawn at half size, so a 1 px step often shows nothing)
    if (!U.bgDC) return false;
    int ox, oy; drift_offsets(sec, ox, oy);
    return (ox >> 1) != (U.bgOx >> 1) || (oy >> 1) != (U.bgOy >> 1);
}
void ambient_paint(const RECT& r) {
    int w = r.right - r.left, h = r.bottom - r.top; if (w <= 0 || h <= 0) return;
    if (!U.bgDC) { fill(r, C_DESK); return; }
    SetStretchBltMode(U.dc, COLORONCOLOR);
    StretchBlt(U.dc, r.left, r.top, w, h, U.bgDC, (r.left + U.bgOx) / 2, (r.top + U.bgOy) / 2, (w + 1) / 2, (h + 1) / 2, SRCCOPY);
}
void ambient_grid(const RECT& r) {
    int step = S(56); const COLORREF gc = RGB(176, 190, 214);   // light blue-grey
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, hw = (r.right - r.left) / 2 + 1, hh = (r.bottom - r.top) / 2 + 1;
    auto fade = [](int d, int half) { double t = (double)d / half; double m = 1 - t * t; return m < 0 ? 0.0 : m; };
    for (int x = r.left + step - U.gridOx % step - step; x < r.right; x += step) {
        if (x < r.left) continue;
        int a = (int)(20 * fade(x > cx ? x - cx : cx - x, hw)); if (a > 0) fill_alpha(R(x, r.top, x + 1, r.bottom), gc, a);
    }
    for (int y = r.top + step - U.gridOy % step - step; y < r.bottom; y += step) {
        if (y < r.top) continue;
        int a = (int)(20 * fade(y > cy ? y - cy : cy - y, hh)); if (a > 0) fill_alpha(R(r.left, y, r.right, y + 1), gc, a);
    }
}
void glass(const RECT& r, int radius) {   // frosted: the glow (no grid) with a warm tint, clipped to rounded corners
    HRGN rg = rrgn_get(r, radius);
    int sv = SaveDC(U.dc);
    ExtSelectClipRgn(U.dc, rg, RGN_AND);
    ambient_paint(r);
    fill_alpha(r, C_CARD, 128);
    fill_alpha(R(r.left, r.top, r.right, r.top + 1), RGB(255, 255, 255), 36);   // lit top edge
    RestoreDC(U.dc, sv);
}

void text_caps(const wchar_t* str, RECT r, COLORREF c) {
    wchar_t up[96]; int n = 0; for (; str[n] && n < 95; n++) { wchar_t ch = str[n]; up[n] = (ch >= 'a' && ch <= 'z') ? (wchar_t)(ch - 32) : ch; } up[n] = 0;
    if (text_w(up, F_TINY) + S(0.8) * n > r.right - r.left) {   // too wide for its column: the long words shorten ("PACKAGE TEMPERATURE" becomes "PACKAGE TEMP") rather than being cut off
        static const wchar_t* const longW[2] = {L"TEMPERATURE", L"VOLTAGE"}; static const wchar_t* const shortW[2] = {L"TEMP", L"VOLTS"};
        for (int k = 0; k < 2; k++) {
            int ll = 0; while (longW[k][ll]) ll++;
            for (int i = 0; i + ll <= n; i++) {
                int j = 0; while (j < ll && up[i + j] == longW[k][j]) j++;
                if (j < ll) continue;
                int sl = 0; while (shortW[k][sl]) sl++;
                for (int m = 0; m < sl; m++) up[i + m] = shortW[k][m];
                for (int m = i + ll; m <= n; m++) up[m - (ll - sl)] = up[m];   // slide the rest left (includes the end mark)
                n -= ll - sl; break;
            }
        }
    }
    SetTextCharacterExtra(U.dc, S(0.8));
    text(up, r, F_TINY, c);
    SetTextCharacterExtra(U.dc, 0);
}
void well(const RECT& r, int radius) {
    HRGN rg = rrgn_get(r, radius);
    int sv = SaveDC(U.dc); ExtSelectClipRgn(U.dc, rg, RGN_AND);
    fill_alpha(r, RGB(0, 0, 0), 62);
    RestoreDC(U.dc, sv);
    rrect_edge(r, radius, C_LINESOFT);
}
static void sprite_make(HDC ref) {
    if (U.spDC) return;
    const int N = 128;
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = N; bi.bmiHeader.biHeight = -N;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    void* bits = 0;
    U.spDC = CreateCompatibleDC(ref); U.spBmp = CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    U.spPx = (unsigned*)bits; U.spOld = SelectObject(U.spDC, U.spBmp);
    for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) {   // premultiplied cool grey-blue, smooth falloff, peak 20%
        double dx = (x + 0.5) / (N / 2) - 1, dy = (y + 0.5) / (N / 2) - 1, d2 = dx * dx + dy * dy;
        double a = 0; if (d2 < 1) { double t = 1 - d2; a = 0.20 * t * t * (3 - 2 * t); }
        unsigned A = (unsigned)(a * 255 + 0.5);
        U.spPx[y * N + x] = (A << 24) | ((A * 170 / 255) << 16) | ((A * 175 / 255) << 8) | (A * 200 / 255);   // the cool grey-blue of C_AMBER_DIM, the card hover border
    }
}
void card_glow(const RECT& r, int radius, double k) {
    if (k < 0.02 || U.mouseX < 0) return;
    if (!U.spDC) sprite_make(U.dc);
    int R_ = S(220);
    HRGN rg = rrgn_get(r, radius);
    int sv = SaveDC(U.dc);
    ExtSelectClipRgn(U.dc, rg, RGN_AND);
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, (BYTE)(k * 255), AC_SRC_ALPHA};
    AlphaBlend(U.dc, U.mouseX - R_, U.mouseY - R_, R_ * 2, R_ * 2, U.spDC, 0, 0, 128, 128, bf);
    RestoreDC(U.dc, sv);
}
double ease(double cur, double target, double snap) {
    double d = target - cur; if (d < 0 ? -d < snap : d < snap) return target;
    if (U.fxStep) cur += d * U.fxK;
    U.fxBusy = true;
    return cur;
}

// ---- icons ----
// Each icon is a handful of strokes in a unit square. They are rasterised once per size with exact distance
// coverage (so the edges are smooth, unlike GDI pens), cached as 8-bit masks, and blended in any colour.
struct IcSeg { float x1, y1, x2, y2, hw; };
static IcSeg g_seg[480]; static int g_segN;
static void ic_ln(double a, double b, double c, double d, double hw = 0) { if (g_segN < 480) g_seg[g_segN++] = {(float)a, (float)b, (float)c, (float)d, (float)hw}; }
static void ic_dot(double x, double y) { ic_ln(x, y, x, y, 0.075); }
static void ic_arc(double cx, double cy, double rx, double ry, double t0, double t1) {   // turns; 0 = right, 0.25 = down
    double span = t1 - t0; if (span < 0) span = -span; int n = (int)(span * 28 + 0.5); if (n < 4) n = 4; double px = 0, py = 0;
    for (int i = 0; i <= n; i++) {
        double t = t0 + (t1 - t0) * i / n, ang = t;
        // sine/cosine through the parabola sine (turns)
        double sx = sin_t(ang + 0.25), sy = sin_t(ang);
        double x = cx + rx * sx, y = cy + ry * sy;
        if (i) ic_ln(px, py, x, y);
        px = x; py = y;
    }
}
static void ic_ci(double cx, double cy, double r) { ic_arc(cx, cy, r, r, 0, 1); }
static void ic_el(double cx, double cy, double rx, double ry) { ic_arc(cx, cy, rx, ry, 0, 1); }
static void ic_rr(double x1, double y1, double x2, double y2, double r) {
    ic_ln(x1 + r, y1, x2 - r, y1); ic_ln(x2, y1 + r, x2, y2 - r); ic_ln(x2 - r, y2, x1 + r, y2); ic_ln(x1, y2 - r, x1, y1 + r);
    ic_arc(x2 - r, y1 + r, r, r, 0.75, 1.0); ic_arc(x2 - r, y2 - r, r, r, 0.0, 0.25); ic_arc(x1 + r, y2 - r, r, r, 0.25, 0.5); ic_arc(x1 + r, y1 + r, r, r, 0.5, 0.75);
}
static void ic_build(int kind, int sz) {
    g_segN = 0;
    switch (kind) {
    case 0: ic_ln(.06, .5, .5, .1); ic_ln(.5, .1, .94, .5); ic_ln(.18, .42, .18, .9); ic_ln(.18, .9, .82, .9); ic_ln(.82, .9, .82, .42); ic_ln(.42, .9, .42, .64); ic_ln(.42, .64, .58, .64); ic_ln(.58, .64, .58, .9); break;
    case 1: ic_rr(.06, .12, .94, .70, .08); ic_ln(.5, .7, .5, .88); ic_ln(.28, .9, .72, .9); break;
    case 2: ic_ln(.08, .25, .2, .25); ic_ln(.44, .25, .92, .25); ic_ci(.32, .25, .12); ic_ln(.08, .5, .56, .5); ic_ln(.8, .5, .92, .5); ic_ci(.68, .5, .12);
            ic_ln(.08, .75, .3, .75); ic_ln(.54, .75, .92, .75); ic_ci(.42, .75, .12); break;
    case 3: ic_ln(.04, .55, .24, .55); ic_ln(.24, .55, .38, .14); ic_ln(.38, .14, .6, .9); ic_ln(.6, .9, .74, .5); ic_ln(.74, .5, .96, .5); break;
    case 4: ic_rr(.16, .04, .84, .96, .13); ic_ln(.4, .82, .6, .82); break;
    case 5: ic_ci(.5, .5, .27); ic_ci(.5, .5, .1);
            for (int i = 0; i < 8; i++) { double a = i / 8.0, cx = sin_t(a + .25), cy = sin_t(a); ic_ln(.5 + cx * .3, .5 + cy * .3, .5 + cx * .45, .5 + cy * .45, 0.065); } break;
    case 6: ic_ci(.43, .43, .3); ic_ln(.65, .65, .92, .92); break;
    case 7: ic_ci(.5, .5, .42); ic_ln(.5, .26, .5, .5); ic_ln(.5, .5, .68, .62); break;
    case 8: ic_ln(.5, .08, .5, .64); ic_ln(.3, .46, .5, .66); ic_ln(.7, .46, .5, .66); ic_ln(.12, .76, .12, .9); ic_ln(.12, .9, .88, .9); ic_ln(.88, .9, .88, .76); break;
    case 9: ic_rr(.24, .24, .76, .76, .06); ic_rr(.4, .4, .6, .6, .02);
            for (int i = 0; i < 3; i++) { double v = .36 + i * .14; ic_ln(v, .24, v, .08); ic_ln(v, .76, v, .92); ic_ln(.24, v, .08, v); ic_ln(.76, v, .92, v); } break;
    case 10: ic_ln(.5, .1, .92, .32); ic_ln(.92, .32, .5, .54); ic_ln(.5, .54, .08, .32); ic_ln(.08, .32, .5, .1);
             ic_ln(.08, .52, .5, .74); ic_ln(.5, .74, .92, .52); ic_ln(.08, .72, .5, .94); ic_ln(.5, .94, .92, .72); break;
    case 11: ic_rr(.08, .1, .92, .9, .08); ic_rr(.2, .24, .44, .48, .03); ic_ln(.58, .3, .8, .3); ic_ln(.58, .46, .8, .46); ic_ln(.2, .7, .8, .7); break;
    case 12: ic_rr(.04, .26, .96, .68, .06); for (int i = 0; i < 4; i++) { double v = .2 + i * .2; ic_ln(v, .38, v, .56); ic_ln(v, .68, v, .84); } break;
    case 13: ic_rr(.04, .2, .96, .78, .07); ic_ci(.36, .49, .15); ic_ln(.64, .4, .84, .4); ic_ln(.64, .58, .84, .58); ic_ln(.14, .78, .14, .9); break;
    case 14: ic_el(.5, .2, .34, .12); ic_ln(.16, .2, .16, .8); ic_ln(.84, .2, .84, .8); ic_arc(.5, .8, .34, .12, 0, .5); ic_arc(.5, .5, .34, .12, 0, .5); break;
    case 15: ic_ci(.5, .5, .42); if (sz >= 22) { ic_ln(.08, .5, .92, .5); ic_el(.5, .5, .18, .42); } else ic_el(.5, .5, .16, .42); break;
    case 16: ic_rr(.1, .1, .46, .46, .04); ic_rr(.54, .1, .9, .46, .04); ic_rr(.1, .54, .46, .9, .04); ic_rr(.54, .54, .9, .9, .04); break;
    case 17: ic_ln(.5, .04, .9, .2); ic_ln(.9, .2, .86, .62); ic_ln(.86, .62, .5, .96); ic_ln(.5, .96, .14, .62); ic_ln(.14, .62, .1, .2); ic_ln(.1, .2, .5, .04); ic_ln(.32, .5, .46, .64); ic_ln(.46, .64, .7, .36); break;
    case 18: ic_rr(.38, .06, .62, .64, .12); ic_ci(.5, .78, .18); ic_ln(.5, .32, .5, .72); break;
    case 19: ic_ln(.32, .24, .94, .24); ic_ln(.32, .5, .94, .5); ic_ln(.32, .76, .94, .76); ic_dot(.08, .24); ic_dot(.08, .5); ic_dot(.08, .76); break;
    case 20: ic_ci(.5, .5, .42); ic_ln(.5, .42, .5, .12); ic_ln(.57, .54, .84, .68); ic_ln(.43, .54, .16, .68); ic_dot(.5, .5); break;
    case 22: ic_ln(.5, .06, .94, .29); ic_ln(.94, .29, .5, .52); ic_ln(.5, .52, .06, .29); ic_ln(.06, .29, .5, .06); ic_dot(.5, .29);
             ic_ln(.06, .5, .5, .73); ic_ln(.5, .73, .94, .5); ic_ln(.06, .71, .5, .94); ic_ln(.5, .94, .94, .71); break;
    case 23: ic_rr(.04, .3, .84, .7, .08); ic_ln(.92, .43, .92, .57); ic_ln(.16, .5, .5, .5); break;   // a battery
    case 24: ic_ln(.32, .2, .62, .5); ic_ln(.62, .5, .32, .8); break;   // a chevron pointing right
    case 21: ic_ln(.14, .34, .5, .7); ic_ln(.5, .7, .86, .34); break;
    case 25: ic_ln(.14, .66, .5, .3); ic_ln(.5, .3, .86, .66); break;   // a chevron pointing up
    case 26: ic_ln(.26, .1, .74, .1); ic_ln(.74, .1, .74, .92); ic_ln(.74, .92, .5, .7); ic_ln(.5, .7, .26, .92); ic_ln(.26, .92, .26, .1); break;   // a bookmark: the profile selector
    case 27: ic_ci(.5, .5, .42); ic_ci(.5, .4, .14); ic_arc(.5, .88, .3, .3, .5, 1); break;   // a person in a circle: Account
    case 28: ic_ci(.42, .42, .28); ic_ln(.62, .62, .9, .9); break;   // a magnifying glass
    case 31: ic_ln(.68, .2, .38, .5); ic_ln(.38, .5, .68, .8); break;   // a chevron pointing left
    case 30: ic_ln(.36, .06, .64, .06); ic_ln(.42, .06, .42, .38); ic_ln(.58, .06, .58, .38); ic_ln(.42, .38, .12, .9); ic_ln(.58, .38, .88, .9); ic_ln(.12, .9, .88, .9); ic_ln(.26, .66, .74, .66); break;   // a flask: Tests
    case 29: ic_rr(.04, .28, .96, .76, .22); ic_ln(.2, .52, .38, .52); ic_ln(.29, .43, .29, .61); ic_dot(.66, .46); ic_dot(.78, .58); break;   // a gamepad: Game streaming
    default: break;
    }
}
static unsigned char g_icMask[64][48 * 48]; static int g_icKey[64]; static int g_icN;
static double ic_sqrt(double v) { if (v <= 0) return 0; double s = v > 1 ? v * 0.5 : 1; for (int i = 0; i < 6; i++) s = 0.5 * (s + v / s); return s; }
static const unsigned char* ic_mask(int kind, int sz) {
    int key = kind * 100 + sz;
    for (int i = 0; i < g_icN; i++) if (g_icKey[i] == key) return g_icMask[i];
    int slot = g_icN < 64 ? g_icN++ : 0; g_icKey[slot] = key;
    ic_build(kind, sz);
    double stroke = sz * 0.105; if (stroke < 1.6) stroke = 1.6; double hw0 = stroke / 2;
    // inset the glyph so strokes touching the unit-square edge are not clipped
    double pad = hw0 + 0.35, span = sz - 2 * pad;
    unsigned char* m = g_icMask[slot];
    for (int y = 0; y < sz; y++) for (int x = 0; x < sz; x++) {
        double px = x + 0.5, py = y + 0.5, cov = 0;
        for (int i = 0; i < g_segN; i++) {
            const IcSeg& g = g_seg[i];
            double ax = pad + g.x1 * span, ay = pad + g.y1 * span, bx = pad + g.x2 * span, by = pad + g.y2 * span, dx = bx - ax, dy = by - ay;
            double L2 = dx * dx + dy * dy, t = L2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / L2 : 0; t = t < 0 ? 0 : t > 1 ? 1 : t;
            double ex = px - (ax + dx * t), ey = py - (ay + dy * t);
            double hw = g.hw > 0 ? g.hw * sz : hw0, d2 = ex * ex + ey * ey, lim = (hw + 0.5) * (hw + 0.5);
            if (d2 >= lim) continue;
            double c = hw + 0.5 - ic_sqrt(d2); c = c < 0 ? 0 : c > 1 ? 1 : c;
            if (c > cov) cov = c;
        }
        m[y * sz + x] = (unsigned char)(cov * 255 + 0.5);
    }
    return m;
}
// ---- donut chart: ring with softly separated slices, rendered once per distinct input and cached ----
static double at_turns(double u, double v) {   // angle of (u right, v up) clockwise from 12 o'clock, in turns
    double au = u < 0 ? -u : u, av = v < 0 ? -v : v, q;
    if (au == 0 && av == 0) return 0;
    if (av >= au) { double r = au / av; q = r / (1 + 0.28125 * r * r); }
    else { double r = av / au; q = 1.5707963 - r / (1 + 0.28125 * r * r); }
    double th = v < 0 ? 3.1415927 - q : q;
    if (u < 0) th = 6.2831853 - th;
    return th / 6.2831853;
}
void donut(int cx, int cy, int rOut, int rIn, const PieSlice* sl, int n) {
    if (rOut > 120) rOut = 120;
    int d = rOut * 2 + 2;
    double tot = 0; for (int i = 0; i < n; i++) if (sl[i].v > 0) tot += sl[i].v;
    unsigned key = 2166136261u;
    auto mixk = [&](unsigned v) { key = (key ^ v) * 16777619u; };
    mixk((unsigned)rOut); mixk((unsigned)rIn); for (int i = 0; i < n; i++) { mixk((unsigned)(tot > 0 ? sl[i].v / tot * 100000 : 0)); mixk((unsigned)sl[i].c); }
    if (!key) key = 1;
    int slot = -1; for (int i = 0; i < U.pieN; i++) if (U.pieKey[i] == key) { slot = i; break; }
    if (slot < 0) {
        slot = U.pieN < 8 ? U.pieN++ : (int)(key % 8);
        if (!U.pieBuf[slot]) U.pieBuf[slot] = (unsigned*)mem_alloc(256 * 256 * 4);
        U.pieKey[slot] = key;
        unsigned* px = U.pieBuf[slot];
        double cum[16], acc = 0; int idx[16], m = 0;
        for (int i = 0; i < n && m < 16; i++) if (sl[i].v > 0 && tot > 0) { acc += sl[i].v / tot; cum[m] = acc; idx[m++] = i; }
        double c0 = d * 0.5;
        for (int y = 0; y < d; y++) for (int x = 0; x < d; x++) {
            double dx = x + 0.5 - c0, dy = y + 0.5 - c0, r = ic_sqrt(dx * dx + dy * dy);
            double cov = rOut + 0.5 - r, ci = r - rIn + 0.5;
            cov = cov < 0 ? 0 : cov > 1 ? 1 : cov; ci = ci < 0 ? 0 : ci > 1 ? 1 : ci; if (ci < cov) cov = ci;
            unsigned out = 0;
            if (cov > 0 && m > 0) {
                double t = at_turns(dx, -dy); int k = 0; while (k < m - 1 && t >= cum[k]) k++;
                if (m > 1) {   // a thin gap at each boundary
                    double best = 1e9;
                    for (int b = 0; b < m; b++) { double e = t - cum[b]; e = e < 0 ? -e : e; if (e > 0.5) e = 1 - e; if (e < best) best = e; }
                    double arc = best * 6.2831853 * r, g = (arc - 0.55) / 0.9; g = g < 0 ? 0 : g > 1 ? 1 : g; cov *= g;
                }
                COLORREF c = sl[idx[k]].c; unsigned a = (unsigned)(cov * 255 + 0.5);
                out = (a << 24) | ((GetRValue(c) * a / 255) << 16) | ((GetGValue(c) * a / 255) << 8) | (GetBValue(c) * a / 255);
            } else if (cov > 0) {   // nothing to show: a dim empty ring
                unsigned a = (unsigned)(cov * 255 + 0.5), v = 70 * a / 255;
                out = (a << 24) | (v << 16) | (v << 8) | v;
            }
            px[y * 256 + x] = out;
        }
    }
    if (!U.pcDC) {
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = 256; bi.bmiHeader.biHeight = -256;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = 0; U.pcDC = CreateCompatibleDC(U.dc); U.pcBmp = CreateDIBSection(U.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
        U.pcPx = (unsigned*)bits; U.pcOld = SelectObject(U.pcDC, U.pcBmp);
    }
    for (int y = 0; y < d; y++) mem_copy(U.pcPx + y * 256, U.pieBuf[slot] + y * 256, d * 4);
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(U.dc, cx - d / 2, cy - d / 2, d, d, U.pcDC, 0, 0, d, d, bf);
}

void draw_icon(int kind, int x, int y, int sz, COLORREF c) {
    if (sz > 48) sz = 48; if (sz < 8) sz = 8;
    const unsigned char* m = ic_mask(kind, sz);
    if (!U.icDC) {
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = 64; bi.bmiHeader.biHeight = -64;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = 0; U.icDC = CreateCompatibleDC(U.dc); U.icBmp = CreateDIBSection(U.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
        U.icPx = (unsigned*)bits; U.icOld = SelectObject(U.icDC, U.icBmp);
    }
    unsigned r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    for (int j = 0; j < sz; j++) for (int i = 0; i < sz; i++) {
        unsigned a = m[j * sz + i];
        U.icPx[j * 64 + i] = (a << 24) | ((r * a / 255) << 16) | ((g * a / 255) << 8) | (b * a / 255);
    }
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(U.dc, x, y, sz, sz, U.icDC, 0, 0, sz, sz, bf);
}
void hline(int x1, int x2, int y, COLORREF c) { fill(R(x1, y, x2, y + 1), c); }
void vline(int x, int y1, int y2, COLORREF c) { fill(R(x, y1, x + 1, y2), c); }
void line(int x1, int y1, int x2, int y2, COLORREF c, int width, bool dashed) {
    HGDIOBJ o;
    if (!dashed && width <= 1) { o = SelectObject(U.dc, GetStockObject(DC_PEN)); SetDCPenColor(U.dc, c); }   // a 1 px solid line: the DC pen, no object at all
    else o = SelectObject(U.dc, pen_get(dashed ? PS_DASH : PS_SOLID, dashed ? 1 : width, c));
    MoveToEx(U.dc, x1, y1, 0); LineTo(U.dc, x2, y2);
    SelectObject(U.dc, o);
}
void circle(int cx, int cy, int r, COLORREF fillC, COLORREF border, int bw) {
    HGDIOBJ op;
    if (bw <= 1) { op = SelectObject(U.dc, GetStockObject(DC_PEN)); SetDCPenColor(U.dc, border); }
    else op = SelectObject(U.dc, pen_get(PS_SOLID, bw, border));
    HGDIOBJ ob = SelectObject(U.dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(U.dc, fillC);
    Ellipse(U.dc, cx - r, cy - r, cx + r + 1, cy + r + 1);
    SelectObject(U.dc, op); SelectObject(U.dc, ob);
}
COLORREF mix(COLORREF a, COLORREF b, double t) {
    t = dclamp(t, 0, 1);
    return RGB(iround(GetRValue(a) + (GetRValue(b) - GetRValue(a)) * t),
               iround(GetGValue(a) + (GetGValue(b) - GetGValue(a)) * t),
               iround(GetBValue(a) + (GetBValue(b) - GetBValue(a)) * t));
}
void gradient4(const RECT& r, COLORREF tl, COLORREF tr, COLORREF bl, COLORREF br) {
    auto v = [](LONG x, LONG y, COLORREF c) { TRIVERTEX t; t.x = x; t.y = y; t.Red = (WORD)(GetRValue(c) << 8); t.Green = (WORD)(GetGValue(c) << 8); t.Blue = (WORD)(GetBValue(c) << 8); t.Alpha = 0; return t; };
    TRIVERTEX vx[4] = { v(r.left, r.top, tl), v(r.right, r.top, tr), v(r.right, r.bottom, br), v(r.left, r.bottom, bl) };
    GRADIENT_TRIANGLE tri[2] = { {0, 1, 2}, {0, 2, 3} };
    GradientFill(U.dc, vx, 4, tri, 2, GRADIENT_FILL_TRIANGLE);
}

void text(const wchar_t* s, RECT r, Font f, COLORREF c, UINT flags) {
    if (!s || !s[0]) return;
    HGDIOBJ o = SelectObject(U.dc, U.font[f]);
    SetTextColor(U.dc, c); SetBkMode(U.dc, TRANSPARENT);
    DrawTextW(U.dc, s, -1, &r, flags | DT_NOPREFIX);
    SelectObject(U.dc, o);
}
int text_w(const wchar_t* s, Font f) {
    if (!s || !s[0]) return 0;
    int n; unsigned long long h = tm_hash(s, n, (int)f, -1);
    if (TmEnt* e = tm_find(h)) return e->val;
    HGDIOBJ o = SelectObject(U.dc, U.font[f]);
    SIZE sz = {0, 0}; GetTextExtentPoint32W(U.dc, s, n, &sz);
    SelectObject(U.dc, o);
    tm_put(h, sz.cx);
    return sz.cx;
}
int text_h_wrap(const wchar_t* s, int width, Font f) {
    if (!s || !s[0]) return 0;
    int n; unsigned long long h = tm_hash(s, n, (int)f + 64, width);
    if (TmEnt* e = tm_find(h)) return e->val;
    RECT r = R(0, 0, width, 0);
    HGDIOBJ o = SelectObject(U.dc, U.font[f]);
    DrawTextW(U.dc, s, -1, &r, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
    SelectObject(U.dc, o);
    tm_put(h, r.bottom - r.top);
    return r.bottom - r.top;
}
int draw_wrap(const wchar_t* s, int x, int y, int width, Font f, COLORREF c) {
    int h = text_h_wrap(s, width, f);
    text(s, R(x, y, x + width, y + h), f, c, DT_LEFT | DT_WORDBREAK);
    return h;
}

void add_hit(const RECT& r, int id, int arg, bool enabled, bool hand) {
    if (U.hitN >= 400) return;
    if (r.bottom <= U.clipTop || r.top >= U.clipBottom) return;
    Hit& h = U.hit[U.hitN++];
    h.r = r;
    if (h.r.top < U.clipTop) h.r.top = U.clipTop;
    if (h.r.bottom > U.clipBottom) h.r.bottom = U.clipBottom;
    h.id = id; h.arg = arg; h.enabled = enabled; h.hand = hand;
}
bool hovered(int id, int arg) { return U.hoverId == id && U.hoverArg == arg; }

// ---- hover effects for buttons and fields: a glow that follows the pointer and a slowly turning teal / white / grey-blue border ----
double btn_k(int id, int arg, bool hv) {
    int key = id * 1000 + arg + 501, s = -1;
    for (int i = 0; i < 8; i++) if (U.bhKey[i] == key) { s = i; break; }
    if (s < 0) {
        if (!hv) return 0;
        for (int i = 0; i < 8 && s < 0; i++) if (!U.bhKey[i]) s = i;
        if (s < 0) s = 0;
        U.bhKey[s] = key; U.bh[s] = 0;
    }
    U.bh[s] = (float)ease(U.bh[s], hv ? 1.0 : 0.0, 0.02);
    double k = U.bh[s];
    if (!hv && k <= 0.0) U.bhKey[s] = 0;
    return k;
}
void btn_glow(const RECT& r, int radius, double k) {
    if (k < 0.02 || U.mouseX < 0) return;
    if (!U.spDC) sprite_make(U.dc);
    int R_ = S(90);
    HRGN rg = rrgn_get(r, radius);
    int sv = SaveDC(U.dc);
    ExtSelectClipRgn(U.dc, rg, RGN_AND);
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, (BYTE)(k * 235), AC_SRC_ALPHA};
    AlphaBlend(U.dc, U.mouseX - R_, U.mouseY - R_, R_ * 2, R_ * 2, U.spDC, 0, 0, 128, 128, bf);
    RestoreDC(U.dc, sv);
}
void btn_ring(const RECT& r, int radius, double k) {
    int w = r.right - r.left + 2, h = r.bottom - r.top + 2;
    if (k < 0.02) return;
    if (w > 640 || h > 80) { rrect_edge(r, radius, C_SIGNAL); return; }
    if (!U.rbDC) {
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = 640; bi.bmiHeader.biHeight = -80;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = 0; U.rbDC = CreateCompatibleDC(U.dc); U.rbBmp = CreateDIBSection(U.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
        U.rbPx = (unsigned*)bits; U.rbOld = SelectObject(U.rbDC, U.rbBmp);
    }
    static const int pal[5][3] = { {46, 196, 166}, {238, 240, 248}, {140, 154, 196}, {96, 214, 196}, {46, 196, 166} };   // teal, white, grey-blue, light teal: the app's own colours
    double t = (double)(GetTickCount64() % 3200) / 3200.0;   // one turn every 3.2 s
    mem_zero(U.rbPx, 640 * 80 * 4);   // clear the whole scratch bitmap, not just this call's w x h: a narrower clear left stale pixels
                                       // from an earlier, differently-sized button visible past the ring on some AlphaBlend implementations
    double hx = w * 0.5, hy = h * 0.5, bx = hx - 1 - radius, by = hy - 1 - radius, tw = 2.0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        double px = x + 0.5 - hx, py = y + 0.5 - hy, ax = px < 0 ? -px : px, ay = py < 0 ? -py : py;
        double qx = ax - bx, qy = ay - by, d;
        if (qx > 0 && qy > 0) d = ic_sqrt(qx * qx + qy * qy) - radius;
        else d = (qx > qy ? qx : qy) - radius;
        if (d < -tw - 1) continue;      // well inside the ring: nothing to draw (tested on the real distance: a box test skipped the ring itself near a circle's diagonals)
        double c1 = 1.0 - d, c2 = d + tw;   // solid across the 1 px edge line (d in [-1, 0]), 1 px of antialiasing either side
        c1 = c1 < 0 ? 0 : c1 > 1 ? 1 : c1; c2 = c2 < 0 ? 0 : c2 > 1 ? 1 : c2;
        double cov = (c1 < c2 ? c1 : c2) * k;
        if (cov <= 0) continue;
        // diamond angle around the centre -> position on the colour wheel
        double den = ax + ay; double pa = den > 0 ? py / den : 0;           // -1..1
        double q = px >= 0 ? pa : 2 - pa; q = q < 0 ? q + 4 : q;             // 0..4
        double f = q / 4 + t; f -= (double)(int)f; f *= 4;
        int i0 = (int)f; if (i0 > 3) i0 = 3; double u = f - i0;
        unsigned a = (unsigned)(cov * 255 + 0.5);
        unsigned rr = (unsigned)((pal[i0][0] + (pal[i0 + 1][0] - pal[i0][0]) * u) * a / 255);
        unsigned gg = (unsigned)((pal[i0][1] + (pal[i0 + 1][1] - pal[i0][1]) * u) * a / 255);
        unsigned bb = (unsigned)((pal[i0][2] + (pal[i0 + 1][2] - pal[i0][2]) * u) * a / 255);
        U.rbPx[y * 640 + x] = (a << 24) | (rr << 16) | (gg << 8) | bb;
    }
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(U.dc, r.left - 1, r.top - 1, w, h, U.rbDC, 0, 0, w, h, bf);
    U.fxSpin = true;
}

// ---- the health score ring: antialiased, with a glow and a light wave that travels round it ----
static double rg_sqrt(double v, double guess) { if (v <= 0) return 0; double s = guess; for (int i = 0; i < 3; i++) s = 0.5 * (s + v / s); return s; }
static double rg_atan(double t) {   // atan for 0..1 (error under 1e-5)
    double t2 = t * t;
    return t * (0.9998660 - t2 * (0.3302995 - t2 * (0.1801410 - t2 * (0.0851330 - t2 * 0.0208351))));
}
static double rg_atan2(double y, double x) {   // -pi..pi
    const double PI = 3.141592653589793;
    double ay = y < 0 ? -y : y, ax = x < 0 ? -x : x;
    if (ax == 0 && ay == 0) return 0;
    double v = ax >= ay ? rg_atan(ay / ax) : PI / 2 - rg_atan(ax / ay);
    if (x < 0) v = PI - v;
    return y < 0 ? -v : v;
}
static void rg_sincos(double a, double& s, double& c) {   // a in 0..2pi
    const double PI = 3.141592653589793;
    if (a > PI) a -= 2 * PI;
    double a2 = a * a, t = a, sum = a; 
    for (int i = 1; i < 9; i++) { t *= -a2 / ((2 * i) * (2 * i + 1)); sum += t; }
    s = sum; t = 1; sum = 1;
    for (int i = 1; i < 9; i++) { t *= -a2 / ((2 * i - 1) * (2 * i)); sum += t; }
    c = sum;
}
static double rg_clamp(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
// Everything but the wave is the same from frame to frame, so it is worked out once per size, score and colour: a finished
// "no wave" picture, and for every pixel the wave can light (sorted by angle) its colour without the wave and how much it
// changes at the wave's peak. Every pixel is linear in the wave's brightness, so a frame is one copy plus a blend over
// the 38% of the ring under the wave: no square roots or angles per frame.
struct RgPix { unsigned idx; unsigned short ang; short v0[4], dv[4]; };   // v0/dv: A R G B in 1/128ths of a level
static struct RgCache { int r0, r1, m, half; double frac; COLORREF col, track; unsigned* base; RgPix* px; int n, cap; } g_rg;
int ring_glow_extent(int r1) { int m = S(16), half = r1 + m; if (half > 200) half = 200; return half; }
static void rg_build(int r0, int r1, int m, int half, double frac, COLORREF col, COLORREF track, int STRIDE) {
    RgCache& c = g_rg;
    int sz = half * 2;
    if (c.base) mem_free(c.base);
    c.base = (unsigned*)mem_alloc(sz * sz * 4); mem_zero(c.base, sz * sz * 4);
    int cap = sz * sz; if (c.cap < cap) { if (c.px) mem_free(c.px); c.px = (RgPix*)mem_alloc(cap * (int)sizeof(RgPix)); c.cap = cap; }
    c.n = 0; c.r0 = r0; c.r1 = r1; c.m = m; c.half = half; c.frac = frac; c.col = col; c.track = track;
    const double PI2 = 6.283185307179586;
    bool full = frac >= 0.9995, any = frac > 0.0005;
    double rm = (r0 + r1) * 0.5, rr = (r1 - r0) * 0.5, c0x = 0, c0y = -rm, c1x = 0, c1y = 0;
    { double sn, cs; rg_sincos(frac * PI2, sn, cs); c1x = sn * rm; c1y = -cs * rm; }
    double cr = (double)(col & 255), cg = (double)((col >> 8) & 255), cb = (double)((col >> 16) & 255);
    double tr = (double)(track & 255), tg = (double)((track >> 8) & 255), tb = (double)((track >> 16) & 255);
    // the arc runs a little darker than its own colour and lifts towards white under the wave
    double br = cr + (tr - cr) * 0.14, bg = cg + (tg - cg) * 0.14, bb = cb + (tb - cb) * 0.14;
    double pr = cr + (255 - cr) * 0.38, pg = cg + (255 - cg) * 0.38, pb = cb + (255 - cb) * 0.38;
    double lo = (double)(r0 - m) * (r0 - m), hi = (double)(r1 + m) * (r1 + m);
    if (r0 - m < 0) lo = 0;
    for (int y = 0; y < sz; y++) for (int x = 0; x < sz; x++) {
        double px = x + 0.5 - half, py = y + 0.5 - half, r2 = px * px + py * py;
        if (r2 > hi || r2 < lo) continue;
        double r = rg_sqrt(r2, rm);
        double ring = rg_clamp((r - r0 < r1 - r ? r - r0 : r1 - r) + 0.5);
        double a = rg_atan2(px, -py) / PI2; if (a < 0) a += 1;
        bool inArc = any && (full || a <= frac);
        double dr = r < r0 ? r0 - r : r > r1 ? r - r1 : 0, dd = dr, aa = inArc ? ring : 0;
        if (any && !full) {
            double d0x = px - c0x, d0y = py - c0y, d1x = px - c1x, d1y = py - c1y;
            double e0 = d0x * d0x + d0y * d0y, e1 = d1x * d1x + d1y * d1y, e = e0 < e1 ? e0 : e1;
            if (e < (rr + m + 2) * (rr + m + 2)) {
                double dc = rg_sqrt(e, rr + 1);
                double cap2 = rg_clamp(rr - dc + 0.5); if (cap2 > aa) aa = cap2;
                if (!inArc) { dd = dc - rr; if (dd < 0) dd = 0; }
            } else if (!inArc) dd = (double)m;
        }
        if (!any) dd = m;
        double g0 = dd < m ? 1 - dd / m : 0; g0 = g0 * g0 * (any ? 1 : 0);
        // the pixel at wave brightness b, for b = 0 and b = 1 (glow under track under arc, premultiplied)
        double out[2][4];
        for (int k = 0; k < 2; k++) {
            double b = k, g = g0 * (0.26 + 0.30 * b);
            double ar = br + (pr - br) * b, ag2 = bg + (pg - bg) * b, ab = bb + (pb - bb) * b;
            double bgA = ring + (1 - ring) * g, bgR = ring * tr + (1 - ring) * g * cr, bgG = ring * tg + (1 - ring) * g * cg, bgB = ring * tb + (1 - ring) * g * cb;
            out[k][0] = (aa + (1 - aa) * bgA) * 255; out[k][1] = aa * ar + (1 - aa) * bgR; out[k][2] = aa * ag2 + (1 - aa) * bgG; out[k][3] = aa * ab + (1 - aa) * bgB;
        }
        unsigned idx = (unsigned)(y * sz + x);
        if (out[0][0] > 0.5) {
            unsigned ua = (unsigned)(out[0][0] + 0.5), ur = (unsigned)(out[0][1] + 0.5), ug = (unsigned)(out[0][2] + 0.5), ub = (unsigned)(out[0][3] + 0.5);
            if (ur > ua) ur = ua; if (ug > ua) ug = ua; if (ub > ua) ub = ua;
            c.base[idx] = (ua << 24) | (ur << 16) | (ug << 8) | ub;
        }
        bool moves = false; for (int k = 0; k < 4; k++) if (out[1][k] - out[0][k] > 0.25 || out[1][k] - out[0][k] < -0.25) moves = true;
        if (!moves) continue;
        RgPix& q = c.px[c.n++];
        q.idx = (unsigned)(y * STRIDE + x); q.ang = (unsigned short)(a * 65535.0 + 0.5);
        for (int k = 0; k < 4; k++) { q.v0[k] = (short)(out[0][k] * 128 + 0.5); q.dv[k] = (short)((out[1][k] - out[0][k]) * 128 + (out[1][k] >= out[0][k] ? 0.5 : -0.5)); }
    }
    // sort by angle (a radix pass on the 16-bit key), so a frame finds the lit stretch with two binary searches
    RgPix* tmp = (RgPix*)mem_alloc((c.n > 0 ? c.n : 1) * (int)sizeof(RgPix));
    static int cnt[256];
    for (int pass = 0; pass < 2; pass++) {
        RgPix* src = pass == 0 ? c.px : tmp; RgPix* dst = pass == 0 ? tmp : c.px; int sh = pass * 8;
        mem_zero(cnt, sizeof cnt);
        for (int i = 0; i < c.n; i++) cnt[(src[i].ang >> sh) & 255]++;
        for (int i = 0, sum = 0; i < 256; i++) { int t = cnt[i]; cnt[i] = sum; sum += t; }
        for (int i = 0; i < c.n; i++) dst[cnt[(src[i].ang >> sh) & 255]++] = src[i];
    }
    mem_free(tmp);
}
static int rg_lower(unsigned key) { int lo = 0, hi = g_rg.n; while (lo < hi) { int mid = (lo + hi) >> 1; if (g_rg.px[mid].ang < key) lo = mid + 1; else hi = mid; } return lo; }
static void rg_lit(int i0, int i1, double wave, unsigned* out) {
    for (int i = i0; i < i1; i++) {
        const RgPix& q = g_rg.px[i];
        double d = wave - q.ang / 65535.0; d -= (double)(int)d; if (d < 0) d += 1;
        double b = d < 0.30 ? 1 - d / 0.30 : d > 0.92 ? 1 - (1 - d) / 0.08 : 0;
        if (b <= 0) continue;
        b = b * b * (3 - 2 * b);
        int v[4]; for (int k = 0; k < 4; k++) { int t = (int)((q.v0[k] + q.dv[k] * b) * (1.0 / 128) + 0.5); v[k] = t < 0 ? 0 : t > 255 ? 255 : t; }
        if (v[1] > v[0]) v[1] = v[0]; if (v[2] > v[0]) v[2] = v[0]; if (v[3] > v[0]) v[3] = v[0];
        out[q.idx] = ((unsigned)v[0] << 24) | ((unsigned)v[1] << 16) | ((unsigned)v[2] << 8) | (unsigned)v[3];
    }
}
void ring_glow(int cx, int cy, int r0, int r1, double frac, COLORREF col, COLORREF track, double wave) {
    const int STRIDE = 400;
    int half = ring_glow_extent(r1), m = half - r1; if (m < 0) m = 0;
    int sz = half * 2;
    if (!U.rgDC) {
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = STRIDE; bi.bmiHeader.biHeight = -STRIDE;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = 0; U.rgDC = CreateCompatibleDC(U.dc); U.rgBmp = CreateDIBSection(U.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
        U.rgPx = (unsigned*)bits; U.rgOld = SelectObject(U.rgDC, U.rgBmp);
    }
    if (!U.rgPx) return;
    if (frac < 0) frac = 0; if (frac > 1) frac = 1;
    RgCache& c = g_rg;
    if (!c.base || c.r0 != r0 || c.r1 != r1 || c.m != m || c.half != half || c.frac != frac || c.col != col || c.track != track)
        rg_build(r0, r1, m, half, frac, col, track, STRIDE);
    for (int y = 0; y < sz; y++) mem_copy(U.rgPx + y * STRIDE, c.base + y * sz, sz * 4);
    if (wave >= 0 && c.n) {   // the lit stretch: from 30% of a lap behind the wave's head to 8% ahead of it
        wave -= (double)(int)wave;
        double s0 = wave - 0.30, s1 = wave + 0.08;
        auto run = [&](double a0, double a1) { if (a1 <= a0) return; rg_lit(rg_lower((unsigned)(a0 * 65535.0)), rg_lower((unsigned)(a1 * 65535.0) + 1), wave, U.rgPx); };
        if (s0 < 0) { run(s0 + 1, 1.0); run(0, s1); }
        else if (s1 > 1) { run(s0, 1.0); run(0, s1 - 1); }
        else run(s0, s1);
    }
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(U.dc, cx - half, cy - half, sz, sz, U.rgDC, 0, 0, sz, sz, bf);
}

int button(int x, int y, const wchar_t* label, int id, int arg, bool primary, bool enabled, bool small_, int icon, int padX) {
    Font f = small_ ? F_SMALLB : F_BODYB;
    int isz = S(small_ ? 14 : 16), iw = icon >= 0 ? isz + S(7) : 0;
    int w = text_w(label, f) + iw + (padX >= 0 ? padX : S(small_ ? 22 : 30)), h = S(small_ ? 28 : 34);
    RECT hr = R(x, y, x + w, y + h);
    bool hv = enabled && hovered(id, arg);
    double k = enabled ? btn_k(id, arg, hv) : 0;
    if (k > 0.5) y -= imax(1, S(1));                     // a small lift
    RECT r = R(x, y, x + w, y + h);
    // yellow filled for the main action; everything else is an outline that lights up under the pointer
    COLORREF bg = primary ? (hv ? C_SIGNAL_HI : C_SIGNAL) : (hv ? C_RAISE : C_CARD);
    COLORREF bd = primary ? bg : (hv ? C_MUTED : C_EDGE), fg = primary ? C_ONACCENT : C_INK;
    if (!enabled) { bg = mix(bg, C_DESK, 0.5); bd = mix(bd, C_DESK, 0.5); fg = mix(fg, C_DESK, 0.55); }
    if (primary || hv || !enabled) rrect(r, S(8), bg, bd);
    else { fill_alpha(r, C_CARD, 70); rrect_edge(r, S(8), bd); }
    if (!primary) btn_glow(r, S(8), k);
    RECT tr = R(r.left + iw, r.top, r.right, r.bottom);
    if (icon >= 0) draw_icon(icon, r.left + (w - iw - text_w(label, f)) / 2, y + (h - isz) / 2, isz, fg);
    text(label, tr, f, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    btn_ring(r, S(8), k);
    add_hit(hr, id, arg, enabled);
    ui_anchor(x + w, hr.top, h);
    return w;
}

int segmented(int x, int y, const wchar_t* const* items, int n, int sel, int id, bool enabled) {
    int h = S(32), x0 = x;
    int total = 0; int ws[8];
    for (int i = 0; i < n && i < 8; i++) { ws[i] = text_w(items[i], F_BODYB) + S(26); total += ws[i]; }
    fill_alpha(R(x0, y, x0 + total, y + h), C_DESK, 90);
    for (int i = 0; i < n && i < 8; i++) {
        RECT r = R(x, y, x + ws[i], y + h);
        bool on = i == sel, hv = enabled && hovered(id, i);
        // a switch resting on "Off" is drawn quiet: yellow means something is on or chosen
        bool off = on && n == 2 && items[i][0] == L'O' && items[i][1] == L'f' && items[i][2] == L'f' && !items[i][3];
        if (on) { COLORREF c = off ? C_RAISE_HI : C_SIGNAL; if (!enabled) c = mix(c, C_DESK, 0.55); rrect(R(r.left + S(2), r.top + S(2), r.right - S(2), r.bottom - S(2)), S(6), c, c); }
        else if (hv) fill_alpha(R(r.left + S(2), r.top + S(2), r.right - S(2), r.bottom - S(2)), RGB(255, 255, 255), 22);
        COLORREF fg = on && !off ? C_ONACCENT : C_INK;
        if (!enabled) fg = mix(fg, C_DESK, 0.55);
        text(items[i], r, on ? F_BODYB : F_BODY, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        add_hit(r, id, i, enabled);
        x += ws[i];
    }
    rrect_edge(R(x0, y, x0 + total, y + h), S(8), C_EDGE);
    ui_anchor(x0 + total, y, h);
    return total;
}

int checkbox(int x, int y, const wchar_t* label, bool checked, int id, bool enabled) {
    int b = S(22), tw = text_w(label, F_BODY), w = b + S(10) + tw, h = S(32);
    RECT hr = R(x, y, x + w + S(4), y + h);
    bool hv = enabled && hovered(id, checked ? 0 : 1);
    RECT bx = R(x, y + (h - b) / 2, x + b, y + (h - b) / 2 + b);
    COLORREF fill = checked ? C_SIGNAL : C_DESK, edge = checked ? C_SIGNAL : (hv ? C_MUTED : C_EDGE);
    if (!enabled) { fill = mix(fill, C_DESK, 0.55); edge = mix(edge, C_DESK, 0.55); }
    rrect(bx, S(5), fill, edge);
    if (checked) {   // the tick: two strokes, drawn with a pen so it stays crisp at any scale
        HPEN pen = CreatePen(PS_SOLID, S(2) < 2 ? 2 : S(2), enabled ? C_ONACCENT : mix(C_ONACCENT, C_DESK, 0.55));
        HGDIOBJ old = SelectObject(U.dc, pen);
        MoveToEx(U.dc, bx.left + b * 22 / 100, bx.top + b * 54 / 100, 0);
        LineTo(U.dc, bx.left + b * 42 / 100, bx.top + b * 73 / 100);
        LineTo(U.dc, bx.left + b * 78 / 100, bx.top + b * 30 / 100);
        SelectObject(U.dc, old); DeleteObject(pen);
    }
    COLORREF fg = C_INK; if (!enabled) fg = mix(fg, C_DESK, 0.55);
    text(label, R(x + b + S(10), y, x + w + S(4), y + h), F_BODY, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    add_hit(hr, id, checked ? 0 : 1, enabled);
    ui_anchor(x + w, y, h);
    return w;
}

void badge(int x, int y, const wchar_t* label, COLORREF bg, COLORREF fg) {
    int w = text_w(label, F_SMALLB) + S(12), h = S(20);
    rrect(R(x, y, x + w, y + h), S(3), bg, bg);
    text(label, R(x, y, x + w, y + h), F_SMALLB, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// The (i) info icon: a ring and an italic serif i as vector shapes (traced from the reference artwork), 4 x 4 supersampled, so it is crisp at any size.
static void draw_info_icon(int x, int y, int sz, COLORREF c) {
    static const short P[] = {262,276, 272,271, 334,265, 338,271, 332,300, 318,360, 322,378, 332,382, 344,376, 348,382, 340,396, 322,414, 300,425, 280,427, 265,418, 261,402, 266,380, 284,298, 270,286, 262,282};
    const int N = sizeof(P) / sizeof(P[0]) / 2;
    if (sz > 56) sz = 56; if (sz < 10) sz = 10;
    if (!U.icDC) {
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = 64; bi.bmiHeader.biHeight = -64;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = 0; U.icDC = CreateCompatibleDC(U.dc); U.icBmp = CreateDIBSection(U.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
        U.icPx = (unsigned*)bits; U.icOld = SelectObject(U.icDC, U.icBmp);
    }
    // The shape's coverage (4 x 4 samples a pixel against a ring, a dot and a stem) takes about 100 000 operations, and a page draws a dozen or more of
    // these every frame, so each size is worked out once and kept; drawing is then a colour multiply over a few hundred pixels.
    static unsigned char cover[57][64 * 64]; static bool have[57];
    unsigned char* cov = cover[sz];
    if (!have[sz]) {
        have[sz] = true;
        for (int j = 0; j < sz; j++) for (int i = 0; i < sz; i++) {
            int hit = 0;
            for (int v = 0; v < 4; v++) for (int u = 0; u < 4; u++) {
                double px = 306 + ((i + (u + 0.5) / 4) / sz - 0.5) * 404, py = 306 + ((j + (v + 0.5) / 4) / sz - 0.5) * 404;
                double dx = px - 306, dy = py - 306, d2 = dx * dx + dy * dy;
                bool in = (d2 <= 199.0 * 199.0 && d2 >= 171.0 * 171.0);
                if (!in) { double ex = px - 322, ey = py - 211; in = ex * ex + ey * ey <= 29.0 * 29.0; }   // the dot of the i
                if (!in) {   // even-odd point in polygon: the stem
                    bool o = false;
                    for (int k = 0, m = N - 1; k < N; m = k++) {
                        double xk = P[2 * k], yk = P[2 * k + 1], xm = P[2 * m], ym = P[2 * m + 1];
                        if (((yk > py) != (ym > py)) && px < (xm - xk) * (py - yk) / (ym - yk) + xk) o = !o;
                    }
                    in = o;
                }
                hit += in;
            }
            cov[j * 64 + i] = (unsigned char)(hit * 255 / 16);
        }
    }
    unsigned r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    for (int j = 0; j < sz; j++) for (int i = 0; i < sz; i++) {
        unsigned a = cov[j * 64 + i];
        U.icPx[j * 64 + i] = (a << 24) | ((r * a / 255) << 16) | ((g * a / 255) << 8) | (b * a / 255);
    }
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    AlphaBlend(U.dc, x, y, sz, sz, U.icDC, 0, 0, sz, sz, bf);
}
// Help text: a grey explanatory paragraph right under a control (a switch, a button) becomes a hover popover on an (i) beside that
// control; one with no control just above it (a card's introduction) goes to the (i) beside the card's title.
static wchar_t g_tip[4][1400]; static int g_tipLen[4], g_titleW[4];
static wchar_t g_pop[1400]; static bool g_popOn; static int g_popX, g_popY;
static struct { bool on, drawn; int x, cy, card, bottom; wchar_t tip[1400]; int n; } g_anc;
static int g_cardR[4];   // each open card's right edge, so an (i) never lands outside it
void ui_anchor(int right, int top, int h) {   // the last control drawn: where its (i) would go
    g_anc.on = U.cardDepth > 0; g_anc.drawn = false; g_anc.n = 0; g_anc.tip[0] = 0;
    g_anc.x = right + S(10); g_anc.cy = top + h / 2; g_anc.bottom = top + h; g_anc.card = U.cardDepth > 0 ? U.cardStack[(U.cardDepth - 1) & 3] : -1;
}
static bool anc_tip(int y, const wchar_t* s) {   // true: the paragraph went into the control's (i)
    if (!g_anc.on || U.cardDepth <= 0 || g_anc.card != U.cardStack[(U.cardDepth - 1) & 3] || y - g_anc.bottom > S(24) || y < g_anc.bottom - S(4)) return false;
    int& n = g_anc.n;
    if (n > 0 && n < 1390) g_anc.tip[n++] = ' ';
    while (*s && n < 1398) g_anc.tip[n++] = *s++;
    g_anc.tip[n] = 0;
    int cx = g_anc.x + S(8), cy = g_anc.cy, r = S(8);
    if (cx + r > g_cardR[(U.cardDepth - 1) & 3] - S(6)) return false;   // the control ends at the card's edge: the text goes to the (i) by the card's title instead
    bool hov = U.mouseY >= U.clipTop && U.mouseY < U.clipBottom && (U.mouseX - cx) * (U.mouseX - cx) + (U.mouseY - cy) * (U.mouseY - cy) <= (r + S(4)) * (r + S(4));
    if (!g_anc.drawn) { draw_info_icon(cx - S(8), cy - S(8), S(16), hov ? RGB(255, 255, 255) : RGB(128, 128, 134)); g_anc.drawn = true; }
    if (hov) { int k = 0; while (g_anc.tip[k] && k < 1399) { g_pop[k] = g_anc.tip[k]; k++; } g_pop[k] = 0; g_popOn = true; g_popX = cx + S(380) / 2; g_popY = cy + r; }
    return true;
}
void tip_add(const wchar_t* s) {
    int d = (U.cardDepth - 1) & 3; int& n = g_tipLen[d];
    if (n > 0 && n < 1390) g_tip[d][n++] = ' ';
    while (*s && n < 1398) g_tip[d][n++] = *s++;
    g_tip[d][n] = 0;
}
void tip_paint(int W, int H) {
    if (!g_popOn) return;
    g_popOn = false;
    int w = S(380); if (w > W - S(16)) w = W - S(16);
    int h = text_h_wrap(g_pop, w - S(24), F_SMALL) + S(20);
    int x = g_popX - w; if (x + w > W - S(8)) x = W - S(8) - w; if (x < S(8)) x = S(8);
    int y = g_popY + S(8); if (y + h > H - S(8)) y = g_popY - S(30) - h; if (y < S(8)) y = S(8);
    rrect(R(x, y, x + w, y + h), S(8), C_FIELD, C_LINE);
    draw_wrap(g_pop, x + S(12), y + S(10), w - S(24), F_SMALL, C_INK);
}
void card_begin(Layout& L, const wchar_t* legend, int& top) {
    top = L.y;
    int i = U.cardN++;
    U.cardStack[U.cardDepth & 3] = i; U.cardDepth++;
    g_cardR[(U.cardDepth - 1) & 3] = L.right;
    g_tipLen[(U.cardDepth - 1) & 3] = 0; g_titleW[(U.cardDepth - 1) & 3] = text_w(legend, F_BODYB); g_anc.on = false;
    // the pane is drawn before its content, so it uses the height measured on the previous pass
    if (i < 64 && U.cardH[i] > 0) {
        RECT cr = R(L.left, top, L.right, top + U.cardH[i]);
        glass(cr, S(14));
        bool in = U.mouseX >= cr.left && U.mouseX < cr.right && U.mouseY >= imax(cr.top, U.clipTop) && U.mouseY < imin(cr.bottom, U.clipBottom);
        U.hg[i] = (float)ease(U.hg[i], in ? 1.0 : 0.0, 0.02);
        card_glow(cr, S(14), U.hg[i]);
    }
    text(legend, R(L.left + S(14), L.y + S(11), L.right - S(14), L.y + S(31)), F_BODYB, C_INK);
    L.y += S(40);
}
void card_end(Layout& L, int top) {
    g_anc.on = false;
    { int d = (U.cardDepth - 1) & 3;
      if (U.cardDepth > 0 && g_tipLen[d] > 0) {
        int cx = L.right - S(14) - S(8), cy = top + S(21), r = S(8);
        bool hov = U.mouseY >= U.clipTop && U.mouseY < U.clipBottom && (U.mouseX - cx) * (U.mouseX - cx) + (U.mouseY - cy) * (U.mouseY - cy) <= (r + S(3)) * (r + S(3));
        COLORREF c = hov ? RGB(255,255,255) : RGB(128,128,134);
        draw_info_icon(cx - S(8), cy - S(8), S(16), c);
        if (hov) { int n = 0; while (g_tip[d][n] && n < 1399) { g_pop[n] = g_tip[d][n]; n++; } g_pop[n] = 0; g_popOn = true; g_popX = cx + r; g_popY = cy + r; }
        g_tipLen[d] = 0;
      } }
    L.y += S(16);
    RECT r = R(L.left, top, L.right, L.y);
    int i = U.cardDepth > 0 ? U.cardStack[--U.cardDepth & 3] : 63;
    if (i < 64 && U.cardH[i] != L.y - top) { U.cardH[i] = L.y - top; U.cardMiss = true; }
    rrect_edge(r, S(14), i < 64 && U.hg[i] > 0.01f ? mix(C_LINE, C_AMBER_DIM, U.hg[i] * 0.5) : C_LINE);
    L.y += S(16);
}

void fields_begin(Fields& F, Layout& L, int cols) {
    F.L = &L; F.cols = cols; F.col = 0; F.gap = S(12);
    int inner = (L.right - L.left) - S(28);
    F.colW = (inner - F.gap * (cols - 1)) / cols;
    F.rowTop = L.y;
}
void field(Fields& F, int span, const wchar_t* label, const wchar_t* value, int flags) {
    if (F.col + span > F.cols) { F.rowTop += S(58); F.col = 0; }
    int x = F.L->left + S(14) + F.col * (F.colW + F.gap);
    int w = span * F.colW + (span - 1) * F.gap;
    text_caps(label, R(x, F.rowTop, x + w, F.rowTop + S(18)), C_MUTED);
    RECT box = R(x, F.rowTop + S(21), x + w, F.rowTop + S(51));
    bool na = (flags & V_NEEDS) != 0;
    rrect(box, S(6), na ? C_FIELD_NA : C_FIELD, C_LINE);
    int tx = box.left + S(9);
    if (flags & (V_DOT_GOOD | V_DOT_WARN | V_DOT_BAD | V_DOT_OFF)) {
        COLORREF dc = (flags & V_DOT_GOOD) ? C_GOOD : (flags & V_DOT_WARN) ? C_WARN : (flags & V_DOT_BAD) ? C_BAD : C_MUTED;
        int cy = (box.top + box.bottom) / 2;
        circle(tx + S(4), cy, S(4), dc, dc, 1);
        tx += S(14);
    }
    text(value && value[0] ? value : L"Not reported", R(tx, box.top, box.right - S(8), box.bottom),
         na || !(value && value[0]) ? F_BODYI : F_BODY, na || !(value && value[0]) ? C_MUTED : C_INK);
    F.col += span;
}
void fields_end(Fields& F) { F.L->y = F.rowTop + S(58); }

void notice(Layout& L, int kind, const wchar_t* s) {
    COLORREF c = kind == 1 ? C_MUTED : kind == 2 ? C_GOOD : kind == 3 ? C_BAD : C_WARN;   // info stays neutral so it never reads as success
    int w = (L.right - L.left) - S(24) - S(3);
    int h = text_h_wrap(s, w, F_BODY) + S(20);
    RECT r = R(L.left, L.y, L.right, L.y + h);
    fill_alpha(r, c, 34);
    fill(R(r.left, r.top, r.left + S(3), r.bottom), c);
    draw_wrap(s, r.left + S(15), r.top + S(10), w, F_BODY, C_INK);
    L.y += h + S(12);
}
// The same paragraph, always on the card itself (never collected into the (i) popover): for text a reader has to see, like a fingerprint to compare.
void para_card(Layout& L, const wchar_t* s, COLORREF c, Font f) {
    L.y += draw_wrap(s, L.left, L.y, L.right - L.left, f, c) + S(8);
}
void para(Layout& L, const wchar_t* s, COLORREF c, Font f) {
    if (U.cardDepth > 0 && f == F_SMALL && (c == C_MUTED || c == C_WELLMUTED)) { if (!anc_tip(L.y, s)) tip_add(s); return; }
    L.y += draw_wrap(s, L.left, L.y, L.right - L.left, f, c) + S(8);
}

