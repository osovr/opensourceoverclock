// The phone's on-screen controller (game streaming): its look and where each control sits, as the user arranges it on the
// Game streaming page. Everything here is plain arithmetic so the Linux tests can run it, and the phone's viewer
// (res/dash.html, plPadApply / plPadLayout) mirrors pad_decode and pad_place line for line.
//   - Positions are the centre of each control on a reference phone screen of 844 x 390 (an iPhone 14 held sideways).
//   - On a real screen, controls in the left, middle or right third keep their distance from that side (the same for
//     top, middle and bottom), and everything scales with u = min(W / 844, H / 390), kept between 0.78 and 1.35.
//   - The settings travel to the phone as one short text line (pad_encode), inside the dashboard's live data.
#pragma once
#include "util.h"
#include "rparse.h"

enum { PK_LS, PK_RS, PK_DU, PK_DD, PK_DL, PK_DR, PK_Y, PK_B, PK_A, PK_X, PK_LT, PK_LB, PK_RT, PK_RB, PK_VW, PK_GD, PK_MN, PK_L3, PK_R3, PK_N };   // L3 and R3 come last so a line saved before they existed still reads the same
enum { PSH_STICK, PSH_DPAD, PSH_FACE, PSH_TRIG, PSH_BUMP, PSH_SMALL, PSH_GUIDE };
const int PAD_W = 844, PAD_H = 390;
const u32 PAD_AUTO = 0xFFFFFFFFu;   // a control's label colour: follow the Labels colour

struct PadItem { int x, y, size, alpha, hidden; u32 color; };   // centre (reference px), size % (40-250), opacity % (10-100), label colour 0xRRGGBB
struct PadStyle {
    int opacity;    // the whole controller, 10-100 %
    int fillA;      // how solid the inside of each control is, 0-100 %
    int lineA;      // how solid the outline is, 0-100 %
    int size;       // every control, 50-200 %
    int border;     // outline width, 0-8 px
    int round;      // corner roundness of the D-pad, bumpers and triggers, 0-100 %
    int knob;       // the stick's knob, 20-70 % of the stick
    int dead;       // stick dead zone, 0-40 %
    int labels, vibrate, dbl;   // show labels; buzz on press; double-tap a stick to click it in
    u32 cFill, cLine, cText, cPress;   // 0xRRGGBB
    PadItem it[PK_N];
};

inline int pad_shape(int k) {
    if (k == PK_L3 || k == PK_R3) return PSH_FACE;
    if (k == PK_GD) return PSH_GUIDE;
    return k <= PK_RS ? PSH_STICK : k <= PK_DR ? PSH_DPAD : k <= PK_X ? PSH_FACE : k == PK_LT || k == PK_RT ? PSH_TRIG : k == PK_LB || k == PK_RB ? PSH_BUMP : PSH_SMALL;
}
inline void pad_base(int k, int& w, int& h) {   // size at 100 %, reference px
    switch (pad_shape(k)) {
    case PSH_STICK: w = h = 120; break;
    case PSH_DPAD: case PSH_FACE: case PSH_TRIG: case PSH_BUMP: w = h = 54; break;   // every button is a circle by default
    case PSH_GUIDE: w = h = 42; break;
    default: w = 56; h = 30; break;   // View and Menu: a pill
    }
}
inline const char* pad_label(int k) {   // UTF-8; the D-pad's are arrows
    static const char* const t[PK_N] = { "", "", "", "", "", "", "Y", "B", "A", "X", "LT", "LB", "RT", "RB", "", "", "", "L3", "R3" };   // the D-pad, View, Xbox and Menu show drawn icons, not text
    return k >= 0 && k < PK_N ? t[k] : "";
}
inline u32 pad_default_color(int k) { (void)k; return PAD_AUTO; }   // every label follows the Labels colour
const int PAD_D_FILL = 0x000000, PAD_D_LINE = 0xB4B4B4, PAD_D_TEXT = 0xB8B8B8, PAD_D_PRESS = 0xFFFFFF;   // the default colours
inline u32 pad_label_color(const PadStyle& s, int k) { u32 c = s.it[k].color; return c == PAD_AUTO ? s.cText : c; }

// Laid out like the reference pad: triggers and bumpers in the top corners, the View, Xbox and Menu row between them, D-pad and
// face buttons in diamonds high on either side, the sticks low, and the stick clicks (L3, R3) in the bottom corners.
// The D-pad and face buttons stay inside the middle third of the height so their spacing holds on any screen shape.
inline void pad_default_item(int k, PadItem& it) {
    static const short xy[PK_N][2] = {
        { 193, 313 }, { 651, 313 },                              // sticks
        { 95, 150 }, { 95, 259 }, { 44, 205 }, { 147, 205 },     // D-pad up, down, left, right
        { 749, 150 }, { 800, 205 }, { 749, 259 }, { 697, 205 },  // Y B A X
        { 44, 86 }, { 147, 86 }, { 800, 86 }, { 697, 86 },       // LT LB RT RB
        { 353, 43 }, { 422, 43 }, { 491, 43 },                   // View Xbox Menu
        { 44, 344 }, { 800, 344 } };                             // L3 R3
    it.x = xy[k][0]; it.y = xy[k][1]; it.size = 100; it.alpha = 100; it.hidden = 0; it.color = pad_default_color(k);
}
inline void pad_defaults(PadStyle& s) {
    s.opacity = 100; s.fillA = 25; s.lineA = 70; s.size = 100; s.border = 1; s.round = 100; s.knob = 41; s.dead = 8;
    s.labels = 1; s.vibrate = 1; s.dbl = 1;
    s.cFill = PAD_D_FILL; s.cLine = PAD_D_LINE; s.cText = PAD_D_TEXT; s.cPress = PAD_D_PRESS;
    for (int k = 0; k < PK_N; k++) pad_default_item(k, s.it[k]);
}
inline int pad_ic(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
// The control's size on the reference screen.
inline void pad_item_size(const PadStyle& s, int k, double& w, double& h) {
    int bw, bh; pad_base(k, bw, bh); double f = s.it[k].size / 100.0 * s.size / 100.0;
    w = bw * f; h = bh * f;
}
// Keeps every value in range and every control on the reference screen.
inline void pad_clamp(PadStyle& s) {
    s.opacity = pad_ic(s.opacity, 10, 100); s.fillA = pad_ic(s.fillA, 0, 100); s.lineA = pad_ic(s.lineA, 0, 100); s.size = pad_ic(s.size, 50, 200);
    s.border = pad_ic(s.border, 0, 8); s.round = pad_ic(s.round, 0, 100); s.knob = pad_ic(s.knob, 20, 70); s.dead = pad_ic(s.dead, 0, 40);
    s.labels = s.labels ? 1 : 0; s.vibrate = s.vibrate ? 1 : 0; s.dbl = s.dbl ? 1 : 0;
    s.cFill &= 0xFFFFFF; s.cLine &= 0xFFFFFF; s.cText &= 0xFFFFFF; s.cPress &= 0xFFFFFF;
    for (int k = 0; k < PK_N; k++) {
        PadItem& it = s.it[k];
        it.size = pad_ic(it.size, 40, 250); it.alpha = pad_ic(it.alpha, 10, 100); it.hidden = it.hidden ? 1 : 0;
        if (it.color != PAD_AUTO) it.color &= 0xFFFFFF;
        double w, h; pad_item_size(s, k, w, h);
        int hw = (int)(w / 2 + 0.5), hh = (int)(h / 2 + 0.5);
        it.x = hw * 2 >= PAD_W ? PAD_W / 2 : pad_ic(it.x, hw, PAD_W - hw);
        it.y = hh * 2 >= PAD_H ? PAD_H / 2 : pad_ic(it.y, hh, PAD_H - hh);
    }
}
// Moves a control's centre, snapped to 2 px and kept on the screen.
inline void pad_move(PadStyle& s, int k, int x, int y) { if (k < 0 || k >= PK_N) return; s.it[k].x = x & ~1; s.it[k].y = y & ~1; pad_clamp(s); }

// Where a control lands on a W x H screen: left, top, width, height in that screen's pixels.
inline double pad_scale(double W, double H) { double u = W / PAD_W < H / PAD_H ? W / PAD_W : H / PAD_H; return u < 0.78 ? 0.78 : u > 1.35 ? 1.35 : u; }
inline void pad_place(const PadStyle& s, int k, double W, double H, double u, double& l, double& t, double& w, double& h) {
    pad_item_size(s, k, w, h); w *= u; h *= u;
    double x = s.it[k].x, y = s.it[k].y;
    double cx = x < PAD_W / 3.0 ? x * u : x > PAD_W * 2 / 3.0 ? W - (PAD_W - x) * u : W / 2 + (x - PAD_W / 2.0) * u;
    double cy = y < PAD_H / 3.0 ? y * u : y > PAD_H * 2 / 3.0 ? H - (PAD_H - y) * u : H / 2 + (y - PAD_H / 2.0) * u;
    l = cx - w / 2; t = cy - h / 2;
    if (l > W - w) l = W - w; if (l < 0) l = 0;
    if (t > H - h) t = H - h; if (t < 0) t = 0;
}
// Whether a control is drawn as a full circle (the stick, face buttons and guide always; the rest while their corners are fully round).
inline bool pad_is_round(const PadStyle& s, int k) {
    int sh = pad_shape(k); return sh == PSH_STICK || sh == PSH_FACE || sh == PSH_GUIDE || ((sh == PSH_DPAD || sh == PSH_TRIG || sh == PSH_BUMP) && s.round >= 100);
}
// The first two shown controls that cover each other on the reference screen (round ones by their real circles), or false.
inline bool pad_overlap(const PadStyle& s, int& ka, int& kb) {
    for (int a = 0; a < PK_N; a++) for (int b = a + 1; b < PK_N; b++) {
        if (s.it[a].hidden || s.it[b].hidden) continue;
        double la, ta, wa, ha, lb, tb, wb, hb; pad_place(s, a, PAD_W, PAD_H, 1, la, ta, wa, ha); pad_place(s, b, PAD_W, PAD_H, 1, lb, tb, wb, hb);
        if (!(la < lb + wb && lb < la + wa && ta < tb + hb && tb < ta + ha)) continue;
        bool ra = pad_is_round(s, a), rb = pad_is_round(s, b);
        if (ra && rb) { double dx = la + wa / 2 - lb - wb / 2, dy = ta + ha / 2 - tb - hb / 2, r = wa / 2 + wb / 2; if (dx * dx + dy * dy >= r * r) continue; }
        ka = a; kb = b; return true;
    }
    return false;
}
// Corner radii (top, bottom) for a control of w x h.
inline void pad_radii(const PadStyle& s, int k, double w, double h, double& rt, double& rb) {
    double half = (w < h ? w : h) / 2;
    switch (pad_shape(k)) {
    case PSH_STICK: case PSH_FACE: case PSH_SMALL: case PSH_GUIDE: rt = rb = half; break;
    case PSH_TRIG: rt = half * s.round / 100.0; rb = rt * 2 > half ? half : rt * 2; break;
    default: rt = rb = half * s.round / 100.0; break;
    }
}

// ---- the text line: "1|opacity,fill,line,size,border,round,knob,dead,labels,vibrate,dbl|FILL,LINE,TEXT,PRESS|x,y,size,alpha,hidden,COLOR;..."
inline void pad_hex(OB& o, u32 c) { static const char hx[] = "0123456789ABCDEF"; for (int i = 20; i >= 0; i -= 4) o.c(hx[(c >> i) & 15]); }
inline void pad_encode(const PadStyle& s, OB& o) {
    o.s("1|").i(s.opacity).c(',').i(s.fillA).c(',').i(s.lineA).c(',').i(s.size).c(',').i(s.border).c(',').i(s.round).c(',').i(s.knob).c(',').i(s.dead)
     .c(',').i(s.labels).c(',').i(s.vibrate).c(',').i(s.dbl).c('|');
    pad_hex(o, s.cFill); o.c(','); pad_hex(o, s.cLine); o.c(','); pad_hex(o, s.cText); o.c(','); pad_hex(o, s.cPress); o.c('|');
    for (int k = 0; k < PK_N; k++) {
        const PadItem& it = s.it[k]; if (k) o.c(';');
        o.i(it.x).c(',').i(it.y).c(',').i(it.size).c(',').i(it.alpha).c(',').i(it.hidden).c(',');
        if (it.color == PAD_AUTO) o.c('-'); else pad_hex(o, it.color);
    }
}
// Reads the line back. Anything missing or unreadable keeps its default; returns false when the line isn't one of ours.
// Fields are read between separators: ',' inside a group, ';' between controls, '|' between sections.
struct PadFld { const char* b; const char* e; };
inline int pad_split(const char* b, const char* e, char sep, PadFld* out, int max) {   // at most max fields
    int n = 0; const char* f = b;
    for (const char* p = b; ; p++) { if (p == e || *p == sep) { if (n < max) { out[n].b = f; out[n].e = p; n++; } f = p + 1; if (p == e) break; } }
    return n;
}
inline bool pad_int(PadFld f, int& v) {
    const char* p = f.b; bool neg = false; long long r = 0;
    if (p < f.e && *p == '-') { neg = true; p++; }
    if (p == f.e) return false;
    for (; p < f.e; p++) { if (*p < '0' || *p > '9') return false; if (r < 100000) r = r * 10 + (*p - '0'); }
    v = (int)(neg ? -r : r); return true;
}
inline bool pad_col(PadFld f, u32& c, bool autoOk) {
    if (autoOk && f.e - f.b == 1 && *f.b == '-') { c = PAD_AUTO; return true; }
    if (f.e - f.b != 6) return false;
    u32 v = 0;
    for (const char* p = f.b; p < f.e; p++) { char ch = *p; int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1; if (d < 0) return false; v = v << 4 | (u32)d; }
    c = v; return true;
}
// A line saved by an earlier version holding that version's default look (the shape-and-colour pad of 0.23.1 and before) is not the person's
// own design: it becomes the current default. Anything the person changed stays exactly as it was.
inline bool pad_is_v1_default(const PadStyle& s) {
    static const short xy[17][2] = { {90,194},{593,302},{257,241},{257,353},{201,297},{313,297},{731,128},{797,194},{731,260},{665,194},{66,28},{172,26},{778,28},{672,26},{342,24},{422,24},{502,24} };
    if (s.opacity != 100 || s.fillA != 28 || s.lineA != 42 || s.size != 100 || s.border != 2 || s.round != 40 || s.knob != 44 || s.dead != 8) return false;
    if (s.cFill != 0x0A0A0Eu || s.cLine != 0xFFFFFFu || s.cText != 0xFFFFFFu || s.cPress != 0xFFFFFFu) return false;
    for (int k = 0; k < 17; k++) {
        const PadItem& it = s.it[k]; u32 c = k == PK_A ? 0x5BE07Au : k == PK_B ? 0xFF6B6Bu : k == PK_X ? 0x66A6FFu : k == PK_Y ? 0xFFD24Au : PAD_AUTO;
        if (it.x != xy[k][0] || it.y != xy[k][1] || it.size != 100 || it.alpha != 100 || it.hidden || it.color != c) return false;
    }
    return true;
}
inline bool pad_decode(const char* line, PadStyle& s) {
    pad_defaults(s);
    if (!line || line[0] != '1' || line[1] != '|') return false;
    const char* e = line; while (*e) e++;
    PadFld sec[4]; int ns = pad_split(line + 2, e, '|', sec, 4);
    PadFld f[PK_N > 11 ? PK_N : 11];
    if (ns > 0) { int* g[11] = { &s.opacity, &s.fillA, &s.lineA, &s.size, &s.border, &s.round, &s.knob, &s.dead, &s.labels, &s.vibrate, &s.dbl };
        int n = pad_split(sec[0].b, sec[0].e, ',', f, 11); for (int i = 0; i < n; i++) pad_int(f[i], *g[i]); }
    if (ns > 1) { u32* c[4] = { &s.cFill, &s.cLine, &s.cText, &s.cPress };
        int n = pad_split(sec[1].b, sec[1].e, ',', f, 4); for (int i = 0; i < n; i++) pad_col(f[i], *c[i], false); }
    int nItems = 0;
    if (ns > 2) { PadFld it[PK_N]; int n = pad_split(sec[2].b, sec[2].e, ';', it, PK_N); nItems = n;
        for (int k = 0; k < n; k++) { PadItem& q = s.it[k]; int* g[5] = { &q.x, &q.y, &q.size, &q.alpha, &q.hidden };
            int m = pad_split(it[k].b, it[k].e, ',', f, 6); for (int i = 0; i < m && i < 5; i++) pad_int(f[i], *g[i]); if (m > 5) pad_col(f[5], q.color, true); } }
    if (nItems == 17 && pad_is_v1_default(s)) { pad_defaults(s); return true; }
    pad_clamp(s);
    return true;
}

#if defined(__x86_64__)
inline double pad_sqrt(double v) { if (!(v > 0)) return 0; double r; __asm__("sqrtsd %1, %0" : "=x"(r) : "x"(v)); return r; }   // one instruction, no C library
#else
inline double pad_sqrt(double v) { if (v <= 0) return 0; double r = v > 1 ? v : 1; for (int i = 0; i < 30; i++) r = 0.5 * (r + v / r); return r; }
#endif
// ---- drawing, for the Game streaming page's preview: composites the controls onto an opaque BGRA picture (stride in pixels).
// sel: the picked control (-1 none) gets a ring in selC; ghosts: hidden controls show faintly so they can still be picked.
inline double pad_sdf(double px, double py, double cx, double cy, double hw, double hh, double rt, double rb) {
    double r = py < cy ? rt : rb;
    double qx = (px < cx ? cx - px : px - cx) - (hw - r), qy = (py < cy ? cy - py : py - cy) - (hh - r);
    double mx = qx > 0 ? qx : 0, my = qy > 0 ? qy : 0;
    double inside = qx > qy ? qx : qy; if (inside > 0) inside = 0;
    return pad_sqrt(mx * mx + my * my) + inside - r;
}
inline void pad_blend(u32& px, u32 rgb, double a) {
    if (a <= 0) return; if (a > 1) a = 1;
    int r = (int)((px >> 16) & 255), g = (int)((px >> 8) & 255), b = (int)(px & 255);
    int R2 = (int)((rgb >> 16) & 255), G2 = (int)((rgb >> 8) & 255), B2 = (int)(rgb & 255);
    r += (int)((R2 - r) * a + (R2 > r ? 0.5 : -0.5)); g += (int)((G2 - g) * a + (G2 > g ? 0.5 : -0.5)); b += (int)((B2 - b) * a + (B2 > b ? 0.5 : -0.5));
    px = 0xFF000000u | (u32)r << 16 | (u32)g << 8 | (u32)b;
}
inline double pad_cov(double d) { return d <= -0.5 ? 1 : d >= 0.5 ? 0 : 0.5 - d; }
// ---- the drawn icons: the D-pad's chevrons, View and Menu's triangles, and the controller on the Xbox button. The phone draws the same shapes
// as SVG (res/dash.html, padIcon); the numbers below are the same numbers in both places.
inline double pad_abs(double v) { return v < 0 ? -v : v; }
// Google's Material icons (24 x 24, Apache 2.0): keyboard_arrow_up/down/left/right, arrow_left/right (View, Menu) and sports_esports (Xbox).
// The phone draws the same path data as SVG (res/dash.html, MI). Here each icon is rasterised once, to an 8-bit mask, and kept per size, so
// drawing an icon is a lookup. Sub-pixel placement is dropped on purpose: the mask is laid on whole pixels, which keeps the edges crisp.
enum { PI_UP, PI_DOWN, PI_LEFT, PI_RIGHT, PI_VIEW, PI_MENU, PI_GUIDE, PI_N };
static const char* const PAD_MI[PI_N] = {
    "M7.41 15.41L12 10.83l4.59 4.58L18 14l-6-6-6 6z",
    "M7.41 8.59L12 13.17l4.59-4.58L18 10l-6 6-6-6 1.41-1.41z",
    "M15.41 16.59L10.83 12l4.58-4.59L14 6l-6 6 6 6 1.41-1.41z",
    "M8.59 16.59L13.17 12 8.59 7.41 10 6l6 6-6 6-1.41-1.41z",
    "M14 7l-5 5 5 5V7z",
    "M10 17l5-5-5-5v10z",
    "M21.58,16.09l-1.09-7.66C20.21,6.46,18.52,5,16.53,5H7.47C5.48,5,3.79,6.46,3.51,8.43l-1.09,7.66 C2.2,17.63,3.39,19,4.94,19h0c0.68,0,1.32-0.27,1.8-0.75L9,16h6l2.25,2.25c0.48,0.48,1.13,0.75,1.8,0.75h0 C20.61,19,21.8,17.63,21.58,16.09z M11,11H9v2H8v-2H6v-1h2V8h1v2h2V11z M15,10c-0.55,0-1-0.45-1-1c0-0.55,0.45-1,1-1s1,0.45,1,1 C16,9.55,15.55,10,15,10z M17,13c-0.55,0-1-0.45-1-1c0-0.55,0.45-1,1-1s1,0.45,1,1C18,12.55,17.55,13,17,13z",
};
inline int pad_icon_of(int k) { return k >= PK_DU && k <= PK_DR ? PI_UP + (k == PK_DU ? 0 : k == PK_DD ? 1 : k == PK_DL ? 2 : 3) : k == PK_VW ? PI_VIEW : k == PK_MN ? PI_MENU : k == PK_GD ? PI_GUIDE : -1; }
// How big the 24-unit icon box is, as a fraction of the control's width (View and Menu: of its height).
inline double pad_icon_box(int icon, double w, double h) { return icon == PI_VIEW || icon == PI_MENU ? 1.05 * h : icon == PI_GUIDE ? 0.66 * w : 0.60 * w; }
struct PadPathEdges { double ax[768], ay[768], bx[768], by[768]; int n; };
inline void pad_edge(PadPathEdges& E, double x0, double y0, double x1, double y1) { if (E.n < 768 && y0 != y1) { E.ax[E.n] = x0; E.ay[E.n] = y0; E.bx[E.n] = x1; E.by[E.n] = y1; E.n++; } }
inline bool pad_pnum(const char*& p, double& v) {   // one SVG number: -12.5, .5, 1.99.9 is two numbers
    while (*p == ' ' || *p == ',') p++;
    const char* q = p; double sg = 1; if (*q == '-') { sg = -1; q++; } else if (*q == '+') q++;
    if (!((*q >= '0' && *q <= '9') || *q == '.')) return false;
    double n = 0; while (*q >= '0' && *q <= '9') n = n * 10 + (*q++ - '0');
    if (*q == '.') { q++; double f = 0.1; while (*q >= '0' && *q <= '9') { n += (*q++ - '0') * f; f *= 0.1; } }
    v = sg * n; p = q; return true;
}
// Turns SVG path data (M m L l H h V v C c S s Z z, which is all the icons use) into straight edges, curves in 10 steps each.
inline void pad_flatten(const char* d, PadPathEdges& E) {
    E.n = 0; double cx = 0, cy = 0, sx = 0, sy = 0, lx = 0, ly = 0; char cmd = 0; const char* p = d;
    for (;;) {
        while (*p == ' ' || *p == ',') p++;
        if (!*p) break;
        if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z')) cmd = *p++;
        bool rel = cmd >= 'a'; char c = (char)(rel ? cmd - 32 : cmd); double v[6];
        if (c == 'Z') { pad_edge(E, cx, cy, sx, sy); cx = sx; cy = sy; lx = cx; ly = cy; continue; }
        int na = c == 'C' ? 6 : c == 'S' ? 4 : (c == 'H' || c == 'V') ? 1 : 2;
        for (int i = 0; i < na; i++) if (!pad_pnum(p, v[i])) return;
        double ox = rel ? cx : 0, oy = rel ? cy : 0;
        if (c == 'M') { cx = sx = v[0] + ox; cy = sy = v[1] + oy; lx = cx; ly = cy; cmd = rel ? 'l' : 'L'; }
        else if (c == 'L' || c == 'H' || c == 'V') {
            double nx = c == 'V' ? cx : v[0] + ox, ny = c == 'H' ? cy : c == 'V' ? v[0] + oy : v[1] + oy;
            pad_edge(E, cx, cy, nx, ny); cx = nx; cy = ny; lx = cx; ly = cy;
        } else {
            double x1, y1, x2, y2, x3, y3;
            if (c == 'C') { x1 = v[0] + ox; y1 = v[1] + oy; x2 = v[2] + ox; y2 = v[3] + oy; x3 = v[4] + ox; y3 = v[5] + oy; }
            else { x1 = 2 * cx - lx; y1 = 2 * cy - ly; x2 = v[0] + ox; y2 = v[1] + oy; x3 = v[2] + ox; y3 = v[3] + oy; }
            double px = cx, py = cy;
            for (int i = 1; i <= 10; i++) {
                double t = i / 10.0, m = 1 - t, a = m * m * m, b = 3 * m * m * t, e = 3 * m * t * t, f = t * t * t;
                double nx = a * cx + b * x1 + e * x2 + f * x3, ny = a * cy + b * y1 + e * y2 + f * y3;
                pad_edge(E, px, py, nx, ny); px = nx; py = ny;
            }
            lx = x2; ly = y2; cx = x3; cy = y3;
        }
    }
    if (cx != sx || cy != sy) pad_edge(E, cx, cy, sx, sy);
}
// Fills the path (non-zero winding) into an N x N mask, the glyph's bounding box centred, the 24-unit box scaled to `box` pixels.
// 8 sub-rows a pixel, exact horizontal coverage.
inline void pad_raster(const char* d, double box, int N, unsigned char* mask) {
    static PadPathEdges E; pad_flatten(d, E);
    double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
    for (int i = 0; i < E.n; i++) { double xs[2] = { E.ax[i], E.bx[i] }, ys[2] = { E.ay[i], E.by[i] }; for (int j = 0; j < 2; j++) { if (xs[j] < x0) x0 = xs[j]; if (xs[j] > x1) x1 = xs[j]; if (ys[j] < y0) y0 = ys[j]; if (ys[j] > y1) y1 = ys[j]; } }
    double sc = box / 24.0, ox = N / 2.0 - (x0 + x1) / 2 * sc, oy = N / 2.0 - (y0 + y1) / 2 * sc;
    static float acc[160]; static double cr[192]; static int cd[192];
    for (int y = 0; y < N; y++) {
        for (int x = 0; x < N; x++) acc[x] = 0;
        for (int sub = 0; sub < 8; sub++) {
            double py = y + (sub + 0.5) / 8; int nc = 0;
            for (int i = 0; i < E.n && nc < 190; i++) {
                double ay = E.ay[i] * sc + oy, by = E.by[i] * sc + oy; int dir = 1;
                if (ay > by) { double t = ay; ay = by; by = t; dir = -1; }
                if (py < ay || py >= by) continue;
                double ax = E.ax[i] * sc + ox, bx = E.bx[i] * sc + ox; if (E.ay[i] > E.by[i]) { double t = ax; ax = bx; bx = t; }
                double x = ax + (bx - ax) * (py - ay) / (by - ay);
                int j = nc++; while (j > 0 && cr[j - 1] > x) { cr[j] = cr[j - 1]; cd[j] = cd[j - 1]; j--; } cr[j] = x; cd[j] = dir;
            }
            int w = 0;
            for (int i = 0; i + 1 < nc; i++) {
                w += cd[i]; if (!w) continue;   // inside between this crossing and the next
                double a = cr[i], b = cr[i + 1]; if (a < 0) a = 0; if (b > N) b = N;
                for (int x = (int)a; x < N && x < b; x++) { double l = x > a ? x : a, r = x + 1 < b ? x + 1 : b; if (r > l) acc[x] += (float)((r - l) / 8); }
            }
        }
        for (int x = 0; x < N; x++) { float v = acc[x] * 255.0f + 0.5f; mask[y * N + x] = (unsigned char)(v > 255 ? 255 : v); }
    }
}
// The mask for an icon at a given box size, rasterised the first time and kept (the last 12 are remembered). N: its side in pixels, even.
inline const unsigned char* pad_icon_mask(int icon, double box, int& N) {
    N = (int)(box + 0.5) + 2; N += N & 1; if (N > 128) N = 128; if (N < 4) N = 4;
    struct Ent { int icon, n; unsigned char m[128 * 128]; };
    static Ent cache[12]; static int next = 0;
    for (int i = 0; i < 12; i++) if (cache[i].icon == icon + 1 && cache[i].n == N) return cache[i].m;
    Ent& e = cache[next]; next = (next + 1) % 12; e.icon = icon + 1; e.n = N; pad_raster(PAD_MI[icon], box > N - 2 ? N - 2 : box, N, e.m);
    return e.m;
}

inline void pad_render(const PadStyle& s, u32* px, int W, int H, int stride, double u, double bscale, int sel, u32 selC, bool ghosts, u32 pressed = 0) {
    for (int k = 0; k < PK_N; k++) {
        const PadItem& it = s.it[k];
        if (it.hidden && !ghosts) continue;
        double l, t, w, h; pad_place(s, k, W, H, u, l, t, w, h);
        double rt, rb; pad_radii(s, k, w, h, rt, rb);
        double cx = l + w / 2, cy = t + h / 2, hw = w / 2, hh = h / 2;
        double op = s.opacity / 100.0 * it.alpha / 100.0 * (it.hidden ? 0.3 : 1.0);
        bool dn = (pressed >> k) & 1;
        double bw = s.border * bscale; if (s.border && bw < 1) bw = 1;
        double fa = (dn ? 0.34 : s.fillA / 100.0) * op, la = (dn ? 0.85 : s.lineA / 100.0) * op;
        u32 fc = dn ? s.cPress : s.cFill, lc = dn ? s.cPress : s.cLine;
        bool isSel = k == sel; double ring = 3 * bscale + 1;
        int x0 = (int)(l - ring - 2), x1 = (int)(l + w + ring + 2), y0 = (int)(t - ring - 2), y1 = (int)(t + h + ring + 2);
        if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > W) x1 = W; if (y1 > H) y1 = H;
        bool stick = pad_shape(k) == PSH_STICK; double kr = hw * s.knob / 100.0;
        for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
            double qx = x + 0.5, qy = y + 0.5;
            double d = pad_sdf(qx, qy, cx, cy, hw, hh, rt, rb);
            u32& p = px[y * stride + x];
            if (isSel) { double a = pad_cov(d - (ring + 1.5)) - pad_cov(d - 2.5); if (a > 0) pad_blend(p, selC, a); }
            if (d > 0.5) continue;
            double c = pad_cov(d);
            pad_blend(p, fc, c * fa);
            if (bw > 0) { double b = c - pad_cov(d + bw); if (b > 0) pad_blend(p, lc, b * la); }
            if (stick) {   // a thin inner ring, and a solid grey knob with a 5 x 5 grid of dots
                double r = pad_sqrt((qx - cx) * (qx - cx) + (qy - cy) * (qy - cy));
                double ci = pad_cov(pad_abs(r - hw * 0.69) - bw * 0.5); if (ci > 0 && bw > 0) pad_blend(p, lc, ci * 0.30 * op);
                double ck = pad_cov(r - kr);
                if (ck > 0) {
                    pad_blend(p, dn ? s.cPress : s.cText, ck * 0.88 * op);
                    double sp = 2 * kr * 0.103, gx = (qx - cx) / sp, gy = (qy - cy) / sp;
                    gx = gx < -2 ? -2 : gx > 2 ? 2 : (double)(long long)(gx + (gx < 0 ? -0.5 : 0.5)); gy = gy < -2 ? -2 : gy > 2 ? 2 : (double)(long long)(gy + (gy < 0 ? -0.5 : 0.5));
                    double dd = pad_sqrt((qx - cx - gx * sp) * (qx - cx - gx * sp) + (qy - cy - gy * sp) * (qy - cy - gy * sp)) - (2 * kr * 0.0165 + 0.35);
                    double cd = pad_cov(dd); if (cd > 0) pad_blend(p, 0x000000u, cd * ck * 0.40 * op);
                }
            }
        }
        int ic = pad_icon_of(k);
        if (s.labels && ic >= 0) {   // the icon: a lookup in the cached mask, laid on whole pixels
            int N; const unsigned char* m = pad_icon_mask(ic, pad_icon_box(ic, w, h), N);
            int icx = (int)(cx + 0.5), icy = (int)(cy + 0.5), h2 = N / 2; u32 col = pad_label_color(s, k);
            for (int y = 0; y < N; y++) { int py = icy - h2 + y; if (py < 0 || py >= H) continue;
                for (int x = 0; x < N; x++) { int pxx = icx - h2 + x; if (pxx < 0 || pxx >= W) continue; unsigned char a = m[y * N + x]; if (a) pad_blend(px[py * stride + pxx], col, a / 255.0 * op); } }
        }
    }
}
