// The game overlay, the portable parts: its settings and their defaults, the counters it shows and their
// text, laying them out, the outline ("border") around the text, and blending it all into the picture the
// overlay window shows. Drawing the letters themselves is left to a raster backend (GDI in overlay_win.cpp,
// stb_truetype in the render test), so everything here is tested anywhere.
#pragma once
#include "util.h"

// ---- what it can show (left to right in this order)
enum { OV_FPS, OV_CPUTEMP, OV_CPU, OV_GPUTEMP, OV_GPU, OV_DOWN, OV_UP, OV_BATT, OV_WATTS, OV_LEFT, OV_N };
// The switches in the Overlay tab: network is one switch for download and upload; battery is one for the
// percent, the watts and the time left.
enum { OVS_FPS, OVS_CPUTEMP, OVS_CPU, OVS_GPUTEMP, OVS_GPU, OVS_NET, OVS_BATT, OVS_N };
inline u32 ov_items_of(u32 show) {
    u32 m = 0;
    for (int s = 0; s < OVS_NET; s++) if ((show >> s) & 1) m |= 1u << s;   // OVS_FPS..OVS_GPU line up with OV_FPS..OV_GPU
    if ((show >> OVS_NET) & 1) m |= (1u << OV_DOWN) | (1u << OV_UP);
    if ((show >> OVS_BATT) & 1) m |= (1u << OV_BATT) | (1u << OV_WATTS) | (1u << OV_LEFT);
    return m;
}
inline const wchar_t* ov_switch_name(int s) {
    static const wchar_t* const n[OVS_N] = {L"Frames per second", L"CPU temperature", L"CPU usage", L"GPU temperature", L"GPU usage", L"Network", L"Battery"};
    return s >= 0 && s < OVS_N ? n[s] : L"";
}
inline const wchar_t* ov_label(int k) {
    static const wchar_t* const n[OV_N] = {L"FPS", L"CPU", L"CPU", L"GPU", L"GPU", L"DOWN", L"UP", L"BATT", L"WATTS", L"LEFT"};
    return k >= 0 && k < OV_N ? n[k] : L"";
}

// ---- settings
#define OV_RGB(r, g, b) ((u32)(r) | ((u32)(g) << 8) | ((u32)(b) << 16))   // COLORREF order
enum { OVC_TL, OVC_TR, OVC_BL, OVC_BR };                                 // which corner of the screen
enum { OVW_ALWAYS, OVW_FULLSCREEN };                                     // when it shows
struct OvFont {
    wchar_t face[32];
    int size;            // pixels at 100% display scaling
    int weight;          // 100..900 (400 regular, 700 bold)
    int spacing;         // extra pixels between letters (can be negative)
    u32 color;           // numbers: FPS, usage and network (temperatures use the good/high colours)
    int border;          // outline around the letters, pixels (0 none, up to 10)
    u32 borderColor;
};
struct OvSettings {
    bool on;
    int when;            // OVW_*
    u32 show;            // OVS_* bits
    int corner;          // OVC_*
    int padTop, padBottom, padSide;   // pixels from the screen's edges
    int gap;             // pixels between counters
    int labelGap;        // pixels between a number and its label
    bool labels;         // show the labels under the numbers
    bool smooth;         // smooth (anti-aliased) letters; off keeps pixel fonts crisp
    bool capture;        // shows in screenshots, recordings and streams
    u8 order[OV_N];      // left-to-right order of the counters (a permutation of OV_*), set by dragging in the Overlay tab
    OvFont num, lab;
    u32 tempGood, tempHigh;           // temperature number colours
    int cpuHigh, gpuHigh;             // °C where a temperature counts as high
};
inline void ov_font_set(OvFont& f, const wchar_t* face, int size, u32 color, int border, u32 borderColor) {
    wcopy(f.face, 32, face); f.size = size; f.weight = 400; f.spacing = 0; f.color = color; f.border = border; f.borderColor = borderColor;
}
inline void ov_defaults(OvSettings& s) {
    mem_zero(&s, sizeof s);
    for (int i = 0; i < OV_N; i++) s.order[i] = (u8)i;
    s.on = false; s.when = OVW_ALWAYS;
    s.show = (1u << OVS_FPS) | (1u << OVS_CPUTEMP) | (1u << OVS_GPUTEMP);
    s.corner = OVC_TR; s.padTop = 2; s.padBottom = 2; s.padSide = 4; s.gap = 8; s.labelGap = 1;
    s.labels = true; s.smooth = false; s.capture = true;
    ov_font_set(s.num, L"Jersey 25", 30, OV_RGB(255, 255, 255), 2, OV_RGB(0, 0, 0));
    ov_font_set(s.lab, L"Press Start 2P", 8, OV_RGB(0, 0, 0), 0, OV_RGB(255, 255, 255));
    s.tempGood = OV_RGB(165, 234, 168);   // mint green
    s.tempHigh = OV_RGB(255, 104, 104);   // red
    s.cpuHigh = 85; s.gpuHigh = 80;
}
// Handheld mode's compact overlay: one slim row in the top-left corner over games, with the frame rate, the
// processor's temperature and the battery. Fonts and colours stay as they are.
inline void ov_handheld_preset(OvSettings& s) {
    OvSettings d; ov_defaults(d);
    s.on = true; s.when = OVW_FULLSCREEN; s.corner = OVC_TL; s.padTop = 6; s.padBottom = 6; s.padSide = 10;
    s.gap = 6; s.labelGap = 1; s.labels = true;
    s.show = (1u << OVS_FPS) | (1u << OVS_CPUTEMP) | (1u << OVS_BATT);
    s.num.size = 26; s.lab.size = 8;
    const u8 first[5] = {OV_FPS, OV_CPUTEMP, OV_WATTS, OV_BATT, OV_LEFT}; int n = 0; bool used[OV_N] = {};
    for (u8 k : first) { s.order[n++] = k; used[k] = true; }
    for (int k = 0; k < OV_N; k++) if (!used[k]) s.order[n++] = (u8)k;
}
inline int ov_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
inline u64 ov_order_pack(const OvSettings& s) { u64 v = 0; for (int i = 0; i < OV_N; i++) v |= (u64)(s.order[i] & 15) << (4 * i); return v; }
inline void ov_order_unpack(OvSettings& s, u64 v) {   // anything that isn't a full permutation falls back to the usual order
    u8 o[OV_N]; u32 seen = 0; bool ok = v != 0;
    for (int i = 0; i < OV_N && ok; i++) { o[i] = (u8)((v >> (4 * i)) & 15); if (o[i] >= OV_N || ((seen >> o[i]) & 1)) ok = false; else seen |= 1u << o[i]; }
    for (int i = 0; i < OV_N; i++) s.order[i] = ok ? o[i] : (u8)i;
}
inline void ov_sanitize(OvSettings& s) {   // after reading saved settings
    ov_order_unpack(s, ov_order_pack(s));
    s.when = ov_clamp(s.when, 0, 1); s.corner = ov_clamp(s.corner, 0, 3); s.show &= (1u << OVS_N) - 1;
    s.padTop = ov_clamp(s.padTop, 0, 1000); s.padBottom = ov_clamp(s.padBottom, 0, 1000); s.padSide = ov_clamp(s.padSide, 0, 1000);
    s.gap = ov_clamp(s.gap, 0, 200); s.labelGap = ov_clamp(s.labelGap, -20, 60);
    OvFont* f[2] = {&s.num, &s.lab};
    for (OvFont* x : f) {
        x->size = ov_clamp(x->size, 4, 200); x->weight = ov_clamp(x->weight, 100, 900); x->spacing = ov_clamp(x->spacing, -10, 40);
        x->border = ov_clamp(x->border, 0, 10); x->color &= 0xFFFFFF; x->borderColor &= 0xFFFFFF;
        if (!x->face[0]) wcopy(x->face, 32, x == &s.num ? L"Jersey 25" : L"Press Start 2P");
    }
    s.tempGood &= 0xFFFFFF; s.tempHigh &= 0xFFFFFF;
    s.cpuHigh = ov_clamp(s.cpuHigh, 40, 115); s.gpuHigh = ov_clamp(s.gpuHigh, 40, 115);
}

// ---- readings and the text each counter shows
struct OvFeed {
    u32 have;            // bit per OV_* with a reading
    float fps, cpuT, cpu, gpuT, gpu;
    float batPct, watts; int leftMin; bool charging;   // battery: percent, watts in or out, minutes left (or to full when charging; -1 unknown)
    double down, up;     // bytes per second
};
struct OvItem { int kind; wchar_t num[16], lab[8]; u32 color; };
// Network speeds in four characters or so: 0.4K, 38K, 310K, 4.2M, 1.1G (bytes per second, decimal).
inline void ov_rate(WB& w, double Bps) {
    if (!(Bps >= 0)) Bps = 0;
    double v = Bps / 1000; const wchar_t* u = L"K";
    if (v >= 999.5) { v /= 1000; u = L"M"; if (v >= 999.5) { v /= 1000; u = L"G"; } }
    w.f(v, v < 9.95 ? 1 : 0).s(u);
}
inline int ov_items(const OvSettings& s, const OvFeed& f, OvItem* out) {
    u32 want = ov_items_of(s.show);
    int n = 0;
    for (int j = 0; j < OV_N; j++) {
        int k = s.order[j];
        if (k >= OV_N || !((want >> k) & 1)) continue;
        OvItem& it = out[n++];
        it.kind = k; wcopy(it.lab, 8, ov_label(k)); it.color = s.num.color;
        WB w(it.num, 16);
        bool ok = (f.have >> k) & 1;
        if (!ok) { w.s(L"\x2014"); continue; }   // no reading: a dash
        switch (k) {
        case OV_FPS: { float v = f.fps < 0 ? 0 : f.fps; w.u((u64)(v + 0.5f)); break; }
        case OV_CPUTEMP: case OV_GPUTEMP: {
            float t = k == OV_CPUTEMP ? f.cpuT : f.gpuT; int hi = k == OV_CPUTEMP ? s.cpuHigh : s.gpuHigh;
            w.u((u64)(t < 0 ? 0 : t + 0.5f)).s(L"\x00B0");
            it.color = t + 0.5f >= hi ? s.tempHigh : s.tempGood;
            break; }
        case OV_CPU: case OV_GPU: { float v = k == OV_CPU ? f.cpu : f.gpu; int r = (int)(v + 0.5f); w.u((u64)ov_clamp(r, 0, 100)).c('%'); break; }
        case OV_BATT: { int r = (int)(f.batPct + 0.5f); r = ov_clamp(r, 0, 100); w.u((u64)r).c('%'); if (f.charging) wcopy(it.lab, 8, L"CHRG"); else if (r <= 20) it.color = s.tempHigh; break; }
        case OV_WATTS: w.f(f.watts, f.watts < 99.95f ? 1 : 0).c('W'); break;
        case OV_LEFT: if (f.leftMin < 0) w.s(L"\x2014"); else if (f.leftMin >= 60) w.u((u64)(f.leftMin / 60)).c(':').c((wchar_t)('0' + (f.leftMin % 60) / 10)).c((wchar_t)('0' + f.leftMin % 10)); else w.u((u64)f.leftMin).c('m');
            if (f.charging) wcopy(it.lab, 8, L"FULL"); break;
        case OV_DOWN: ov_rate(w, f.down); break;
        case OV_UP: ov_rate(w, f.up); break;
        }
    }
    return n;
}

// ---- drawing letters: what a raster backend provides
// which: 0 numbers, 1 labels. Coordinates are the top-left of the text's cell (as GDI's TextOut takes them).
struct OvRaster {
    void* ctx;
    void (*select)(void* ctx, int which, const OvFont& f, int px, bool smooth);
    int (*width)(void* ctx, int which, const wchar_t* s);                     // advance width, spacing included
    void (*metrics)(void* ctx, int which, int* capTop, int* baseline);        // where "0" (numbers) / "H" (labels) ink starts and sits, from the cell top
    void (*mask)(void* ctx, int which, const wchar_t* s, u8* cov, int w, int h, int x, int y);   // coverage 0..255, max-combined into cov
};

// ---- layout: counters side by side, each a number with its label centred under it
struct OvPlaced { int kind; int numX, numY, labX, labY, x0, x1; };   // cell top-left of each text; the column
struct OvLayout { int w, h; int n; OvPlaced p[OV_N]; int numPx, labPx, bN, bL; };
inline int ov_px(int size, float scale) { int v = (int)(size * scale + 0.5f); return v < 1 ? 1 : v; }
inline void ov_layout(const OvSettings& s, const OvItem* it, int n, OvRaster& r, float scale, OvLayout& L) {
    mem_zero(&L, sizeof L);
    L.numPx = ov_px(s.num.size, scale); L.labPx = ov_px(s.lab.size, scale);
    L.bN = s.num.border ? ov_px(s.num.border, scale) : 0; L.bL = s.lab.border ? ov_px(s.lab.border, scale) : 0;
    int gap = s.gap ? ov_px(s.gap, scale) : 0, lgap = (int)(s.labelGap * scale + (s.labelGap >= 0 ? 0.5f : -0.5f));
    r.select(r.ctx, 0, s.num, L.numPx, s.smooth);
    int nTop = 0, nBase = 0; r.metrics(r.ctx, 0, &nTop, &nBase);
    int lTop = 0, lBase = 0;
    if (s.labels) { r.select(r.ctx, 1, s.lab, L.labPx, s.smooth); r.metrics(r.ctx, 1, &lTop, &lBase); }
    int capN = nBase - nTop, capL = lBase - lTop;
    // rows: number capitals start below its outline; the label's below the number's outline and the gap
    int numCapY = L.bN, labCapY = numCapY + capN + L.bN + lgap + L.bL;
    int h = s.labels ? labCapY + capL + L.bL : numCapY + capN + L.bN;
    int x = 0, pad = L.bN > L.bL ? L.bN : L.bL;
    for (int i = 0; i < n; i++) {
        r.select(r.ctx, 0, s.num, L.numPx, s.smooth);
        int nw = r.width(r.ctx, 0, it[i].num);
        int lw = 0;
        if (s.labels) { r.select(r.ctx, 1, s.lab, L.labPx, s.smooth); lw = r.width(r.ctx, 1, it[i].lab); }
        int cw = (nw > lw ? nw : lw) + 2 * pad;
        if (i) x += gap;
        OvPlaced& p = L.p[L.n++];
        p.kind = it[i].kind; p.x0 = x; p.x1 = x + cw;
        p.numX = x + (cw - nw) / 2; p.numY = numCapY - nTop;
        p.labX = x + (cw - lw) / 2; p.labY = labCapY - lTop;
        x += cw;
    }
    L.w = x; L.h = h < 1 ? 1 : h;
    if (L.w < 1) L.w = 1;
}

// ---- the outline: grows a coverage mask by r pixels with a rounded-square brush (pixel fonts keep their
// chunky look; r = 1 is the full 3x3 square). Only the box bx0..bx1, by0..by1 (exclusive) is computed.
inline int ov_reach(int r, int dy) {   // how far the brush reaches sideways dy rows away
    int lim = r * (r + 1) - dy * dy, k = 0;
    while ((k + 1) * (k + 1) <= lim) k++;
    return lim < 0 ? -1 : k;
}
inline void ov_dilate(const u8* src, u8* dst, u8* tmp, int w, int h, int r, int bx0, int by0, int bx1, int by1) {
    if (bx0 < 0) bx0 = 0; if (by0 < 0) by0 = 0; if (bx1 > w) bx1 = w; if (by1 > h) by1 = h;
    for (int y = by0; y < by1; y++) for (int x = bx0; x < bx1; x++) dst[y * w + x] = 0;
    for (int dy = -r; dy <= r; dy++) {
        int k = ov_reach(r, dy < 0 ? -dy : dy);
        if (k < 0) continue;
        // tmp = horizontal max of src over [x-k, x+k], for the rows this dy reads
        for (int y = by0; y < by1; y++) {
            int sy = y + dy; if (sy < 0 || sy >= h) continue;
            const u8* s = src + sy * w; u8* t = tmp + y * w;
            for (int x = bx0; x < bx1; x++) {
                int a = x - k < 0 ? 0 : x - k, b = x + k >= w ? w - 1 : x + k; u8 m = 0;
                for (int i = a; i <= b; i++) if (s[i] > m) { m = s[i]; if (m == 255) break; }
                t[x] = m;
            }
            u8* d = dst + y * w;
            for (int x = bx0; x < bx1; x++) if (t[x] > d[x]) d[x] = t[x];
        }
    }
}
// Paints colour c (COLORREF) with coverage a over a premultiplied BGRA picture (0xAARRGGBB words).
inline void ov_over(u32* px, const u8* a, int w, int x0, int y0, int x1, int y1, u32 c) {
    u32 cr = c & 255, cg = (c >> 8) & 255, cb = (c >> 16) & 255;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            u32 s = a[y * w + x]; if (!s) continue;
            u32 d = px[y * w + x], inv = 255 - s;
            u32 da = d >> 24, dr = (d >> 16) & 255, dg = (d >> 8) & 255, db = d & 255;
            u32 oa = s + (da * inv + 127) / 255;
            u32 orr = (cr * s + 127) / 255 + (dr * inv + 127) / 255;
            u32 og = (cg * s + 127) / 255 + (dg * inv + 127) / 255;
            u32 ob = (cb * s + 127) / 255 + (db * inv + 127) / 255;
            px[y * w + x] = (oa << 24) | (orr << 16) | (og << 8) | ob;
        }
}

// ---- the whole picture
struct OvImage { int w, h; u32* px; u8* a; u8* b; u8* t; int cap; };   // px premultiplied BGRA; a, b, t scratch masks
inline bool ov_image_size(OvImage& im, int w, int h) {
    if (w * h > im.cap) {
        if (im.px) { mem_free(im.px); mem_free(im.a); mem_free(im.b); mem_free(im.t); }
        int c = w * h + 4096;
        im.px = (u32*)mem_alloc((usize)c * 4); im.a = (u8*)mem_alloc((usize)c); im.b = (u8*)mem_alloc((usize)c); im.t = (u8*)mem_alloc((usize)c);
        if (!im.px || !im.a || !im.b || !im.t) { im.cap = 0; return false; }
        im.cap = c;
    }
    im.w = w; im.h = h;
    for (int i = 0; i < w * h; i++) im.px[i] = 0;
    return true;
}
inline void ov_free(OvImage& im) { if (im.px) { mem_free(im.px); mem_free(im.a); mem_free(im.b); mem_free(im.t); } mem_zero(&im, sizeof im); }
// One text: its outline (when border > 0), then its letters.
inline void ov_text(OvImage& im, OvRaster& r, int which, const OvFont& f, int px, bool smooth, int border, const wchar_t* s, int x, int y, u32 color, int x0, int x1) {
    int w = im.w, h = im.h;
    for (int i = 0; i < w * h; i++) im.a[i] = 0;
    r.select(r.ctx, which, f, px, smooth);
    r.mask(r.ctx, which, s, im.a, w, h, x, y);
    int bx0 = x0 < 0 ? 0 : x0, bx1 = x1 > w ? w : x1;
    if (border > 0) {
        ov_dilate(im.a, im.b, im.t, w, h, border, bx0, 0, bx1, h);
        ov_over(im.px, im.b, w, bx0, 0, bx1, h, f.borderColor);
    }
    ov_over(im.px, im.a, w, bx0, 0, bx1, h, color);
}
inline bool ov_render(const OvSettings& s, const OvFeed& f, OvRaster& r, float scale, OvImage& im, OvLayout& L) {
    OvItem it[OV_N]; int n = ov_items(s, f, it);
    ov_layout(s, it, n, r, scale, L);
    if (!ov_image_size(im, L.w, L.h)) return false;
    for (int i = 0; i < L.n; i++) {
        const OvPlaced& p = L.p[i];
        ov_text(im, r, 0, s.num, L.numPx, s.smooth, L.bN, it[i].num, p.numX, p.numY, it[i].color, p.x0, p.x1);
        if (s.labels) ov_text(im, r, 1, s.lab, L.labPx, s.smooth, L.bL, it[i].lab, p.labX, p.labY, s.lab.color, p.x0, p.x1);
    }
    return true;
}

// ---- where on the screen: a corner of the monitor, pushed in by the padding (scaled with the display)
inline void ov_place(int corner, int padTop, int padBottom, int padSide, float scale, int mx0, int my0, int mx1, int my1, int w, int h, int& x, int& y) {
    int pt = (int)(padTop * scale + 0.5f), pb = (int)(padBottom * scale + 0.5f), ps = (int)(padSide * scale + 0.5f);
    bool right = corner == OVC_TR || corner == OVC_BR, bottom = corner == OVC_BL || corner == OVC_BR;
    x = right ? mx1 - ps - w : mx0 + ps;
    y = bottom ? my1 - pb - h : my0 + pt;
    if (x < mx0) x = mx0; if (y < my0) y = my0;   // a picture bigger than the screen starts at its edge
}
