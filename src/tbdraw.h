// Drawing the taskbar stats tiles with plain GDI. Shared by taskbar_win.cpp and the preview renderer, so it
// only uses calls both have: fonts, RoundRect, FillRect, DrawTextW, Polygon and Polyline with DC brushes and
// pens. Text is Jersey 25 (a blocky sports face OSOVR carries inside the exe), smoothed, sized by the
// height of its capitals.
#pragma once
#include "tbparse.h"

struct TbFonts { HFONT label, value, net; int spacing, outline; u32 outlineCol; };

static HFONT tb_font(int px, int weight, const wchar_t* face = 0) {
    LOGFONTW lf; mem_zero(&lf, sizeof lf);
    lf.lfHeight = -px; lf.lfWeight = weight; lf.lfCharSet = DEFAULT_CHARSET; lf.lfQuality = CLEARTYPE_QUALITY;
    wcopy(lf.lfFaceName, 32, face && face[0] ? face : L"Jersey 25");
    return CreateFontIndirectW(&lf);
}
static void tb_fonts_free(TbFonts& f) {
    if (f.label) DeleteObject(f.label);
    if (f.value) DeleteObject(f.value);
    if (f.net) DeleteObject(f.net);
    f.label = f.value = f.net = 0;
}
static void tb_fonts_make(TbFonts& f, const TbMetrics& m, const TbStyle* st = 0) {
    tb_fonts_free(f);
    const wchar_t* face = st ? st->face : 0; int w = st ? iclamp(st->weight, 100, 900) : FW_NORMAL;
    f.label = tb_font(m.labelPx, w, face);
    f.value = tb_font(m.valuePx, w, face);
    f.net = tb_font(m.netPx, w, face);
    f.spacing = st ? iclamp(st->spacing, -5, 20) : 0; f.outline = st ? iclamp(st->outline, 0, 6) : 0;
    f.outlineCol = st && st->outlineColor != TB_AUTO ? (st->outlineColor & 0xFFFFFF) : 0;
}
static int g_tbSpacing;   // letter spacing of the fonts being measured (set by tb_widths)
static int tb_text_w(HDC dc, HFONT f, const wchar_t* s) {
    SelectObject(dc, f); SIZE sz; sz.cx = 0;
    GetTextExtentPoint32W(dc, s, wlen(s), &sz);
    return sz.cx + g_tbSpacing * wlen(s);
}
// Tile widths that fit the widest value each can show, so the tiles never change size as numbers change.
static void tb_widths(HDC dc, const TbFonts& f, const TbMetrics& m, int& smallW, int& netW) {
    g_tbSpacing = f.spacing;
    int a = imax(tb_text_w(dc, f.value, L"100%"), tb_text_w(dc, f.value, L"100\x00B0" L"C"));
    a = imax(a, imax(tb_text_w(dc, f.label, L"DISK"), tb_text_w(dc, f.label, L"GPU\x00B0")));
    smallW = a + 2 * m.pad + m.pad / 2;
    netW = tb_arrow_w(m.netH) + tb_text_w(dc, f.net, L"999 KB/s") + 2 * m.pad;   // arrow and a gap, then the number
}

static void tb_graph(HDC dc, int x0, int x1, int y0, int y1, const TbHist& h, float lo, float hi, u32 col, u32 tile,
                     bool area, int step, int penW) {
    int n = tb_points(x1 - x0, step, h.n);
    if (n < 2) return;
    static POINT p[TB_HIST + 2];
    float span = hi > lo ? hi - lo : 1;
    for (int i = 0; i < n; i++) {
        float v = h.v[h.n - n + i];
        float t = (v - lo) / span; if (t < 0) t = 0; if (t > 1) t = 1;
        p[i].x = x1 - (n - 1 - i) * step;
        p[i].y = y1 - iround(t * (y1 - y0));
    }
    if (area) {
        p[n].x = p[n - 1].x; p[n].y = y1; p[n + 1].x = p[0].x; p[n + 1].y = y1;
        HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH)), op = SelectObject(dc, GetStockObject(NULL_PEN));
        SetDCBrushColor(dc, tb_mix(tile, col, 0.30f));
        Polygon(dc, p, n + 2);
        SelectObject(dc, ob); SelectObject(dc, op);
    }
    HPEN pen = CreatePen(PS_SOLID, penW, col); HGDIOBJ o = SelectObject(dc, pen);
    Polyline(dc, p, n);
    SelectObject(dc, o); DeleteObject(pen);
}

struct TbDraw {
    const TbLayout* L; const TbMetrics* m; const TbFonts* f; const TbTheme* th; const TbFeed* feed;
    const TbHist* h; const TbHist* up;   // h: one history per section (h[TB_NET] is the download)
    float scale;
};
// Text whose capitals start at capTop, in a font of em size em.
static void tb_text(HDC dc, const TbFonts& F, HFONT f, u32 col, const wchar_t* s, int x0, int capTop, int em, int x1) {
    SelectObject(dc, f);
    if (F.spacing) SetTextCharacterExtra(dc, F.spacing);
    RECT r; r.left = x0; r.top = tb_cell_top(capTop, em); r.right = x1; r.bottom = r.top + em * 2;
    if (F.outline > 0) {   // the outline: the letters again in its colour, shifted around the real ones
        SetTextColor(dc, F.outlineCol);
        for (int dy = -F.outline; dy <= F.outline; dy++) for (int dx = -F.outline; dx <= F.outline; dx++) {
            if (!dx && !dy) continue;
            RECT o = r; o.left += dx; o.right += dx; o.top += dy; o.bottom += dy;
            DrawTextW(dc, s, -1, &o, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        }
    }
    SetTextColor(dc, col);
    DrawTextW(dc, s, -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    if (F.spacing) SetTextCharacterExtra(dc, 0);
}
// A solid arrow as tall as the capitals next to it (Jersey 25 has none); tb_arrow_w is the room it takes.
static void tb_arrow(HDC dc, int x, int capTop, int capH, bool up, u32 col) {
    int w = imax(5, iround(capH * 0.8)) | 1, s = imax(2, iround(capH * 0.26));
    if ((w - s) & 1) s++;                                  // stem centred exactly
    int head = (w + 1) / 2, sl = x + (w - s) / 2, sr = sl + s, cx2 = 2 * x + w;   // cx2: twice the centre, for an exact apex
    int t = capTop, b = capTop + capH;
    POINT p[7];
    if (!up) {
        int hy = b - head;
        p[0].x = sl; p[0].y = t; p[1].x = sr; p[1].y = t; p[2].x = sr; p[2].y = hy; p[3].x = x + w; p[3].y = hy;
        p[4].x = cx2 / 2; p[4].y = b; p[5].x = x; p[5].y = hy; p[6].x = sl; p[6].y = hy;
    } else {
        int hy = t + head;
        p[0].x = sl; p[0].y = b; p[1].x = sr; p[1].y = b; p[2].x = sr; p[2].y = hy; p[3].x = x + w; p[3].y = hy;
        p[4].x = cx2 / 2; p[4].y = t; p[5].x = x; p[5].y = hy; p[6].x = sl; p[6].y = hy;
    }
    HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH)), op = SelectObject(dc, GetStockObject(NULL_PEN));
    SetDCBrushColor(dc, col);
    Polygon(dc, p, 7);
    SelectObject(dc, ob); SelectObject(dc, op);
}
// Draws every tile with its top-left corner at (ox, oy) in the DC.
static void tb_draw(HDC dc, const TbDraw& d, int ox, int oy) {
    const TbLayout& L = *d.L; const TbMetrics& m = *d.m; const TbTheme& th = *d.th; const TbFeed& fd = *d.feed;
    SetBkMode(dc, TRANSPARENT);
    int step = imax(1, iround(d.scale)), penW = imax(1, iround(d.scale * 1.1f));
    for (int i = 0; i < L.n; i++) {
        int s = L.sec[i], x0 = ox + L.x[i], x1 = x0 + L.w[i], y0 = oy, y1 = oy + L.height;
        HGDIOBJ ob = SelectObject(dc, GetStockObject(DC_BRUSH)), op = SelectObject(dc, GetStockObject(DC_PEN));
        int bw = imin(th.bw, imin(x1 - x0, y1 - y0) / 2 - 1);
        if (bw > 0) {   // the border: the whole tile in its colour, then the tile colour inset by its width
            SetDCBrushColor(dc, th.bcol); SetDCPenColor(dc, th.bcol);
            RoundRect(dc, x0, y0, x1, y1, 2 * L.radius, 2 * L.radius);
            int r2 = imax(0, L.radius - bw);
            SetDCBrushColor(dc, th.tile); SetDCPenColor(dc, th.tile);
            RoundRect(dc, x0 + bw, y0 + bw, x1 - bw, y1 - bw, 2 * r2, 2 * r2);
        } else {
            SetDCBrushColor(dc, th.tile); SetDCPenColor(dc, th.tile);
            RoundRect(dc, x0, y0, x1, y1, 2 * L.radius, 2 * L.radius);
        }
        SelectObject(dc, ob); SelectObject(dc, op);
        bool fresh = (fd.fresh >> s) & 1;
        int tx = x0 + m.pad, gx0 = x0 + m.pad - iround(2 * d.scale), gx1 = x1 - m.pad + iround(2 * d.scale);
        float lo, hi;
        if (s != TB_NET) {
            tb_text(dc, *d.f, d.f->label, th.label, tb_label(s), tx, y0 + m.labelCap, m.labelPx, x1);
            wchar_t v[16]; WB w(v, 16);
            if (fresh) tb_value(w, s, fd.v[s]); else w.s(L"\x2014");
            u32 vc = fresh ? tb_value_color(th, s, fd.v[s], fd.cpuWarn, fd.gpuWarn) : th.dash;
            tb_text(dc, *d.f, d.f->value, vc, v, tx, y0 + m.valueCap, m.valuePx, x1);
            tb_scale(s, d.h[s], 0, lo, hi);
            tb_graph(dc, gx0, gx1, y0 + m.graphTop, y0 + m.graphBot, d.h[s], lo, hi, th.acc[s], th.tile, true, step, penW);
        } else {
            // two lines: download (green arrow), upload (yellow arrow)
            int ya = y0 + m.net1Cap, yb = y0 + m.net2Cap, aw = tb_arrow_w(m.netH);
            tb_arrow(dc, tx, ya, m.netH, false, th.acc[TB_NET]);
            tb_arrow(dc, tx, yb, m.netH, true, th.up);
            wchar_t a[24], b[24]; WB wa(a, 24), wb(b, 24);
            if (fresh) { tb_rate(wa, fd.down); tb_rate(wb, fd.up); } else { wa.s(L"\x2014"); wb.s(L"\x2014"); }
            tb_text(dc, *d.f, d.f->net, fresh ? th.value : th.dash, a, tx + aw, ya, m.netPx, x1);
            tb_text(dc, *d.f, d.f->net, fresh ? th.value : th.dash, b, tx + aw, yb, m.netPx, x1);
            tb_scale(TB_NET, d.h[TB_NET], d.up, lo, hi);
            tb_graph(dc, gx0, gx1, y0 + m.graphTop, y0 + m.graphBot, d.h[TB_NET], lo, hi, th.acc[TB_NET], th.tile, true, step, penW);
            tb_graph(dc, gx0, gx1, y0 + m.graphTop, y0 + m.graphBot, *d.up, lo, hi, th.up, th.tile, false, step, penW);
        }
    }
}
