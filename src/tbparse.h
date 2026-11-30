// Taskbar stats: the small tiles OSOVR can show inside the Windows taskbar, next to the clock.
// Everything here is portable (sections, colours, number text, graph scaling, tile layout) so it can be
// tested anywhere; the window, the sampling and the drawing are in taskbar_win.cpp and tbdraw.h.
#pragma once
#include "util.h"

enum { TB_CPU, TB_CPUTEMP, TB_RAM, TB_GPU, TB_GPUTEMP, TB_DISK, TB_NET, TB_N };
enum { TB_ALL = (1 << TB_N) - 1, TB_HIST = 128 };

// Why a section can't show (the right-click menu says so next to it).
enum { TBN_CPUTEMP_FULL = 1, TBN_GPU_BATTERY = 2 };

// One update from the main thread. avail: sections this PC can show; fresh: sections with a reading now.
struct TbFeed {
    u32 avail, fresh, notes;
    float v[TB_N];             // CPU %, CPU °C, memory %, GPU %, GPU °C, disk active %; TB_NET unused
    double down, up;           // network, bytes per second
    float cpuWarn, gpuWarn;    // °C where a temperature turns orange
};

struct TbHist { float v[TB_HIST]; int n; };   // oldest first
inline void tb_push(TbHist& h, float x) {
    if (h.n < TB_HIST) { h.v[h.n++] = x; return; }
    for (int i = 1; i < TB_HIST; i++) h.v[i - 1] = h.v[i];
    h.v[TB_HIST - 1] = x;
}

inline const wchar_t* tb_label(int s) {
    static const wchar_t* const k[TB_N] = {L"CPU", L"CPU\x00B0", L"RAM", L"GPU", L"GPU\x00B0", L"DISK", L""};
    return s >= 0 && s < TB_N ? k[s] : L"";
}
inline const wchar_t* tb_menu_name(int s) {
    static const wchar_t* const k[TB_N] = {L"CPU load", L"CPU temperature", L"Memory", L"GPU load", L"GPU temperature",
                                           L"Disk activity", L"Network"};
    return s >= 0 && s < TB_N ? k[s] : L"";
}
inline bool tb_is_temp(int s) { return s == TB_CPUTEMP || s == TB_GPUTEMP; }

// ---- number text
// "28%", "61°C"; the network as "387 KB/s", "4.2 MB/s" (decimal units, like the rest of OSOVR)
inline void tb_value(WB& w, int s, float v) {
    int r = (int)(v + 0.5f); if (r < 0) r = 0;
    if (tb_is_temp(s)) w.u((u64)r).s(L"\x00B0" L"C");
    else w.u((u64)(r > 100 ? 100 : r)).c('%');
}
inline void tb_rate(WB& w, double Bps) {
    if (Bps < 0) Bps = 0;
    double v = Bps / 1000; const wchar_t* u = L" KB/s";
    if (v >= 999.5) { v /= 1000; u = L" MB/s"; if (v >= 999.5) { v /= 1000; u = L" GB/s"; } }
    w.f(v, v < 9.95 ? 1 : 0).s(u);
}

// ---- graph scale (lo..hi maps to the bottom..top of a tile's graph)
inline void tb_scale(int s, const TbHist& h, const TbHist* up, float& lo, float& hi) {
    if (s == TB_NET) {
        float m = 0;
        for (int i = 0; i < h.n; i++) if (h.v[i] > m) m = h.v[i];
        if (up) for (int i = 0; i < up->n; i++) if (up->v[i] > m) m = up->v[i];
        lo = 0; hi = (m < 50000 ? 50000 : m) * 1.1f;   // at least 50 KB/s, so idle noise stays flat
        return;
    }
    if (!tb_is_temp(s)) { lo = 0; hi = 100; return; }
    float a = 1e9f, b = -1e9f;
    for (int i = 0; i < h.n; i++) { if (h.v[i] < a) a = h.v[i]; if (h.v[i] > b) b = h.v[i]; }
    if (h.n == 0) { lo = 30; hi = 90; return; }
    lo = a - 3; hi = b + 3;
    if (hi - lo < 20) { float mid = (a + b) / 2; lo = mid - 10; hi = mid + 10; }   // small wobbles don't fill the graph
    if (lo < 0) { hi -= lo; lo = 0; }
}

// ---- colours (taskbar dark or light), as COLORREF (0x00BBGGRR)
#define TB_RGB(r, g, b) ((u32)(r) | ((u32)(g) << 8) | ((u32)(b) << 16))
struct TbTheme { u32 tile, label, value, dash, warn, bad, up, acc[TB_N]; bool light; int bw; u32 bcol; };   // bw, bcol: tile border width (px) and colour
inline TbTheme tb_theme(bool light) {
    TbTheme t;
    t.light = light;
    if (!light) {
        t.tile = TB_RGB(44, 44, 46); t.label = TB_RGB(158, 158, 162); t.value = TB_RGB(244, 244, 244); t.dash = TB_RGB(110, 110, 114);
        t.bw = 0; t.bcol = TB_RGB(110, 110, 114);   // no border unless asked for
        t.warn = TB_RGB(255, 138, 42); t.bad = TB_RGB(255, 84, 104); t.up = TB_RGB(255, 210, 63);
        u32 a[TB_N] = {TB_RGB(70, 211, 154), TB_RGB(255, 138, 42), TB_RGB(111, 168, 255), TB_RGB(180, 140, 255),
                       TB_RGB(255, 111, 145), TB_RGB(255, 210, 63), TB_RGB(70, 211, 154)};
        for (int i = 0; i < TB_N; i++) t.acc[i] = a[i];
    } else {
        t.tile = TB_RGB(252, 252, 252); t.label = TB_RGB(96, 96, 100); t.value = TB_RGB(24, 24, 26); t.dash = TB_RGB(160, 160, 164);
        t.bw = 1; t.bcol = TB_RGB(222, 222, 226);   // the light taskbar has always had a faint edge
        t.warn = TB_RGB(214, 100, 10); t.bad = TB_RGB(210, 40, 64); t.up = TB_RGB(176, 128, 0);
        u32 a[TB_N] = {TB_RGB(22, 150, 102), TB_RGB(214, 100, 10), TB_RGB(40, 108, 214), TB_RGB(122, 78, 214),
                       TB_RGB(210, 56, 106), TB_RGB(176, 128, 0), TB_RGB(22, 150, 102)};
        for (int i = 0; i < TB_N; i++) t.acc[i] = a[i];
    }
    return t;
}
// ---- the user's look: tile opacity, tile colour and each graph line's colour. A colour of TB_AUTO means
// "the theme's own" (which follows the taskbar being light or dark).
enum { TB_AUTO = 0x01000000 };   // outside the 0x00BBGGRR range
struct TbStyle { int opacity; u32 tile; u32 line[TB_N + 1]; int borderW, borderOpacity; u32 borderColor;
    wchar_t face[32]; int weight, size, spacing, outline; u32 textColor, outlineColor; };   // the font: face (empty = Jersey 25), weight, size in percent, letter spacing and outline in px, colours   // borderW: px, -1 = the theme's own; borderOpacity: percent, 0..100   // opacity: percent, 10..100; line[TB_N] is the network tile's upload line
inline TbStyle tb_style_default() {
    TbStyle s; s.opacity = 100; s.tile = TB_AUTO; s.borderW = -1; s.borderOpacity = 100; s.borderColor = TB_AUTO;
    s.face[0] = 0; s.weight = 400; s.size = 100; s.spacing = 0; s.outline = 0; s.textColor = TB_AUTO; s.outlineColor = TB_AUTO;
    for (int i = 0; i <= TB_N; i++) s.line[i] = TB_AUTO;
    return s;
}
inline TbTheme tb_apply_style(TbTheme t, const TbStyle& s) {
    if (s.tile != TB_AUTO) {
        t.tile = s.tile & 0xFFFFFF;
        int r = t.tile & 255, g = (t.tile >> 8) & 255, b = (t.tile >> 16) & 255;
        bool lightTile = (r * 299 + g * 587 + b * 114) / 1000 > 140;   // text that reads on the colour picked
        TbTheme ref = tb_theme(lightTile);
        t.label = ref.label; t.value = ref.value; t.dash = ref.dash; t.light = lightTile;
    }
    if (s.textColor != TB_AUTO) t.label = t.value = s.textColor & 0xFFFFFF;
    if (s.borderW >= 0) t.bw = s.borderW;
    if (s.borderColor != TB_AUTO) t.bcol = s.borderColor & 0xFFFFFF;
    for (int i = 0; i < TB_N; i++) if (s.line[i] != TB_AUTO) t.acc[i] = s.line[i] & 0xFFFFFF;
    if (s.line[TB_N] != TB_AUTO) t.up = s.line[TB_N] & 0xFFFFFF;
    return t;
}
inline u32 tb_mix(u32 a, u32 b, float t) {
    auto ch = [&](int sh) { float x = (float)((a >> sh) & 255), y = (float)((b >> sh) & 255); return (u32)(x + (y - x) * t + 0.5f) << sh; };
    return ch(0) | ch(8) | ch(16);
}
// The value's colour: temperatures turn orange at the warning point and red 8 °C above it; memory turns
// orange from 90% full.
inline u32 tb_value_color(const TbTheme& t, int s, float v, float cpuWarn, float gpuWarn) {
    if (tb_is_temp(s)) {
        float w = s == TB_CPUTEMP ? cpuWarn : gpuWarn;
        if (w > 0 && v >= w + 8) return t.bad;
        if (w > 0 && v >= w) return t.warn;
    }
    if (s == TB_RAM && v >= 90) return t.warn;
    return t.value;
}

// ---- layout: tiles side by side, small ones the same width, the network one wider
struct TbLayout {
    int n, sec[TB_N]; int x[TB_N], w[TB_N];   // x relative to the strip's left edge
    int width, height, gap, radius;
};
inline void tb_layout(TbLayout& L, u32 show, int tileH, int smallW, int netW, int gap, int radius) {
    mem_zero(&L, sizeof L);
    L.height = tileH; L.gap = gap; L.radius = radius;
    int x = 0;
    for (int s = 0; s < TB_N; s++) {
        if (!(show & (1u << s))) continue;
        int w = s == TB_NET ? netW : smallW;
        if (L.n) x += gap;
        L.sec[L.n] = s; L.x[L.n] = x; L.w[L.n] = w; L.n++;
        x += w;
    }
    L.width = x;
}
// Positions inside a tile, from its height. The tiles use Jersey 25, whose capitals are 750 of its 1230
// units per em tall and start 240 units below the top of the text cell (its Windows ascent is 990), so
// sizes are chosen by capital height. Rows, top to bottom: label, value, graph; the network tile puts its
// two lines where the label and the value go.
struct TbMetrics {
    int pad;
    int labelPx, valuePx, netPx;                 // em sizes in pixels
    int labelH, valueH, netH;                    // capital heights in pixels
    int labelCap, valueCap, net1Cap, net2Cap;    // where each row's capitals start
    int graphTop, graphBot;
};
inline int tb_em(int capPx) { return iround(capPx * 1230.0 / 750.0); }
inline int tb_cell_top(int capTop, int em) { return capTop - iround(em * 240.0 / 1230.0); }   // DT_TOP rectangle for capitals at capTop
inline TbMetrics tb_metrics(int h, float scale, int sizePct = 100) {
    TbMetrics m;
    m.pad = iround(7 * scale);
    double k = iclamp(sizePct, 50, 150) / 100.0;
    m.labelH = imax(5, iround(h * 0.19 * k)); m.valueH = imax(7, iround(h * 0.28 * k)); m.netH = imax(5, iround(h * 0.20 * k));
    int top = imax(2, iround(h * 0.10)), gap1 = imax(2, iround(h * 0.06)), gap2 = imax(2, iround(h * 0.09));
    int bot = h - imax(2, iround(h * 0.08));
    for (;;) {   // a very low taskbar: smaller values before a graph thinner than 4 px
        m.labelCap = top;
        m.valueCap = top + m.labelH + gap1;
        m.graphTop = m.valueCap + m.valueH + gap2;
        if (bot - m.graphTop >= 4 || m.valueH <= m.labelH) break;
        m.valueH--;
    }
    m.graphBot = bot;
    if (m.graphBot - m.graphTop < 3) m.graphTop = m.graphBot - 3;
    if (m.netH > m.valueH) m.netH = m.valueH;
    m.net1Cap = m.labelCap;                            // lines up with the labels
    m.net2Cap = m.valueCap + m.valueH - m.netH;        // bottom lines up with the values
    m.labelPx = tb_em(m.labelH); m.valuePx = tb_em(m.valueH); m.netPx = tb_em(m.netH);
    return m;
}
// The network arrows: as wide as 80% of the capitals (odd, so the point is centred), plus the gap after them.
inline int tb_arrow_w(int capH) { return (imax(5, iround(capH * 0.8)) | 1) + imax(2, iround(capH * 0.35)); }
// How many samples fit in a graph w pixels wide, one every step pixels.
inline int tb_points(int w, int step, int have) { int n = w / (step < 1 ? 1 : step) + 1; return n < have ? n : have; }
