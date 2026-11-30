#include <time.h>
#include <string>
#include <sys/stat.h>
#include <math.h>
// Preview harness: compiles the real UI (app.cpp + ui.cpp) on Linux against recording Win32/GDI stubs and
// fake hardware data, then dumps draw commands per tab for render.py to rasterize.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../../src/app.cpp"
#include "fontw.h"
#include "jerseyw.h"
#include "stackw.h"
#include "../../src/fwparse.h"
#include "../../src/storparse.h"
#include "../../src/healthparse.h"

// ---------------------------------------------------------------- runtime
void* mem_alloc(usize n) { return calloc(1, n ? n : 1); }
void* mem_realloc(void* p, usize n) { return realloc(p, n); }
void mem_free(void* p) { free(p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }

// ---------------------------------------------------------------- recording GDI
static FILE* OUT;
struct FontObj { int tag, px, weight; bool italic, jersey, serif, stack; };   // jersey: Jersey 25 (the taskbar stats)   // tag tells fonts and pens apart
struct PenObj { int tag, style, width; COLORREF c; };
enum { TAG_FONT = 0x464F4E54, TAG_PEN = 0x50454E21 };
enum { TOK_DCBRUSH = 1001, TOK_DCPEN, TOK_NULLBRUSH, TOK_NULLPEN };
static struct { FontObj* font; int brush; int pen; PenObj* penObj; COLORREF brushC, penC, textC; POINT cur; } D;
static const char* hex(COLORREF c) { static char b[4][8]; static int k; char* o = b[k++ & 3]; snprintf(o, 8, "#%02x%02x%02x", GetRValue(c), GetGValue(c), GetBValue(c)); return o; }
static void jstr(const wchar_t* s, int n) {
    fputc('"', OUT);
    for (int i = 0; s[i] && (n < 0 || i < n); i++) {
        unsigned c = (unsigned short)s[i];
        if (c == '"' || c == '\\') fprintf(OUT, "\\%c", c); else if (c < 32) fprintf(OUT, " "); else if (c < 128) fputc((int)c, OUT); else fprintf(OUT, "\\u%04x", c);
    }
    fputc('"', OUT);
}
static int charw(wchar_t ch, bool bold) {
    for (int i = 0; i < (int)(sizeof kChars / sizeof kChars[0]); i++) if (kChars[i] == ch) return kW[bold][i];
    return kW[bold]['n' - 32];
}
static int jerseyw(wchar_t ch, int px) {   // GDI rounds each glyph's advance to whole pixels
    for (int i = 0; i < (int)(sizeof kJerseyChars / sizeof kJerseyChars[0]); i++) if (kJerseyChars[i] == ch) return (kJerseyAdv[i] * px + 615) / 1230;
    return (570 * px + 615) / 1230;
}
static int stackw(wchar_t ch, int px) {
    for (int i = 0; i < (int)(sizeof kStackChars / sizeof kStackChars[0]); i++) if (kStackChars[i] == ch) return (kStackAdv[i] * px + 500) / 1000;
    return (560 * px + 500) / 1000;
}
static int strw(const wchar_t* s, int n, FontObj* f) {
    if (f->stack) { int t = 0; for (int i = 0; s[i] && (n < 0 || i < n); i++) t += stackw(s[i], f->px); return t; }
    if (f->jersey) { int t = 0; for (int i = 0; s[i] && (n < 0 || i < n); i++) t += jerseyw(s[i], f->px); return t; }
    long t = 0; for (int i = 0; s[i] && (n < 0 || i < n); i++) t += charw(s[i], f->weight >= 600);
    return (int)(t * f->px / 1000);
}
static int wrap_h(const wchar_t* s, int width, FontObj* f) {    // greedy word wrap, same rule as render.py
    int lines = 1, lineW = 0, n = wlen(s), i = 0, sp = strw(L" ", -1, f);
    while (i < n) {
        int j = i; while (j < n && s[j] != ' ') j++;
        int ww = strw(s + i, j - i, f);
        if (lineW && lineW + sp + ww > width) { lines++; lineW = ww; } else lineW += (lineW ? sp : 0) + ww;
        i = j + 1;
    }
    return lines * (int)(f->px * 1.33 + 0.5);
}

bool sync_req(const wchar_t*, const wchar_t*, const wchar_t*, const wchar_t*, const char*, int) { return false; }
int sync_take(char*, int, int*) { return 0; }
bool sync_busy() { return false; }
bool health_newest_crash(int, u64& sec, int& kind, wchar_t* d, int) { sec = 0; kind = 0; d[0] = 0; return true; }
static HDC g_avDC[16]; static unsigned* g_avBuf[16]; static int g_avN;
static HDC g_orbDC[2]; static unsigned* g_orbBuf[2]; static int g_orbW[2], g_orbH[2]; static char g_orbWord[2][1400]; static int g_orbN;   // the sidebar orb: its bitmap, and the name's text op, replayed when it is blended on
static HDC g_rgDC, g_pieDC, g_chipDC, g_rkDC, g_svDC, g_icDC, g_rbDC; static unsigned* g_chipBuf;
extern "C" {
HFONT WINAPI CreateFontIndirectW(const LOGFONTW* lf) { FontObj* f = new FontObj; f->tag = TAG_FONT; f->jersey = lf->lfFaceName[0] == 'J' && lf->lfFaceName[1] == 'e' && lf->lfFaceName[2] == 'r'; f->serif = lf->lfFaceName[0] == 'G' && lf->lfFaceName[1] == 'e'; f->stack = lf->lfFaceName[0] == 'S' && lf->lfFaceName[1] == 't' && lf->lfFaceName[2] == 'a'; f->px = -lf->lfHeight; f->weight = lf->lfWeight; f->italic = lf->lfItalic; return (HFONT)f; }
HGDIOBJ WINAPI GetStockObject(int i) { return (HGDIOBJ)(long)(i == DC_BRUSH ? TOK_DCBRUSH : i == DC_PEN ? TOK_DCPEN : i == NULL_BRUSH ? TOK_NULLBRUSH : TOK_NULLPEN); }
HPEN WINAPI CreatePen(int style, int width, COLORREF c) { PenObj* p = new PenObj; p->tag = TAG_PEN; p->style = style; p->width = width < 1 ? 1 : width; p->c = c; return (HPEN)p; }
static unsigned* g_padPxB; static int g_padBW, g_padBH; static HDC g_padDCB;   // the controller editor's preview picture
HGDIOBJ WINAPI SelectObject(HDC hdcSel, HGDIOBJ o) {
    if ((long)o == 30 || (long)o == 31) g_orbDC[(long)o - 30] = hdcSel;
    if ((long)o == 13) g_pieDC = hdcSel;
    if ((long)o == 15) g_rkDC = hdcSel;
    if ((long)o == 16) g_svDC = hdcSel;
    if ((long)o >= 100 && (long)o < 116) g_avDC[(long)o - 100] = hdcSel;
    if ((long)o == 14) g_chipDC = hdcSel;
    if ((long)o == 11) g_icDC = hdcSel;
    if ((long)o == 12) g_rbDC = hdcSel;
    if ((long)o == 17) g_rgDC = hdcSel;
    if ((long)o == 41) g_padDCB = hdcSel;
    long v = (long)o;
    if (v == TOK_DCBRUSH || v == TOK_NULLBRUSH) { int old = D.brush; D.brush = (int)v; return (HGDIOBJ)(long)old; }
    if (v == TOK_DCPEN || v == TOK_NULLPEN) { HGDIOBJ old = D.penObj ? (HGDIOBJ)D.penObj : (HGDIOBJ)(long)D.pen; D.pen = (int)v; D.penObj = 0; return old; }
    for (int i = 0; i < F_COUNT; i++) if (U.font[i] == o) { FontObj* old = D.font; D.font = (FontObj*)o; return (HGDIOBJ)old; }
    if (o && v > 4096 && ((FontObj*)o)->tag == TAG_FONT) { FontObj* old = D.font; D.font = (FontObj*)o; return (HGDIOBJ)old; }
    if (o && v > 4096) {   // a pen we created (fonts were matched above)
        HGDIOBJ old = D.penObj ? (HGDIOBJ)D.penObj : (HGDIOBJ)(long)D.pen; D.penObj = (PenObj*)o; D.pen = 0; return old;
    }
    return 0;
}
BOOL WINAPI DeleteObject(HGDIOBJ) { return TRUE; }
COLORREF WINAPI SetDCBrushColor(HDC, COLORREF c) { COLORREF o = D.brushC; D.brushC = c; return o; }
COLORREF WINAPI SetDCPenColor(HDC, COLORREF c) { COLORREF o = D.penC; D.penC = c; return o; }
COLORREF WINAPI SetTextColor(HDC, COLORREF c) { COLORREF o = D.textC; D.textC = c; return o; }
int WINAPI SetBkMode(HDC, int) { return 1; }
int WINAPI SetTextCharacterExtra(HDC, int) { return 0; }
static void pen_json() {
    if (D.penObj) fprintf(OUT, ",\"pen\":\"%s\",\"pw\":%d,\"dash\":%d", hex(D.penObj->c), D.penObj->width, D.penObj->style == PS_DASH);
    else if (D.pen == TOK_DCPEN) fprintf(OUT, ",\"pen\":\"%s\",\"pw\":1,\"dash\":0", hex(D.penC));
}
static void brush_json() { if (D.brush == TOK_DCBRUSH) fprintf(OUT, ",\"fill\":\"%s\"", hex(D.brushC)); }
int WINAPI FillRect(HDC, const RECT* r, HBRUSH) { fprintf(OUT, "{\"op\":\"rect\",\"r\":[%d,%d,%d,%d],\"fill\":\"%s\"}\n", r->left, r->top, r->right, r->bottom, hex(D.brushC)); return 1; }
BOOL WINAPI RoundRect(HDC, int l, int t, int r, int b, int w, int) { fprintf(OUT, "{\"op\":\"rrect\",\"r\":[%d,%d,%d,%d],\"rad\":%d", l, t, r, b, w / 2); brush_json(); pen_json(); fprintf(OUT, "}\n"); return 1; }
BOOL WINAPI Rectangle(HDC, int l, int t, int r, int b) { fprintf(OUT, "{\"op\":\"rrect\",\"r\":[%d,%d,%d,%d],\"rad\":0", l, t, r, b); brush_json(); pen_json(); fprintf(OUT, "}\n"); return 1; }
BOOL WINAPI Ellipse(HDC, int l, int t, int r, int b) { fprintf(OUT, "{\"op\":\"ellipse\",\"r\":[%d,%d,%d,%d]", l, t, r, b); brush_json(); pen_json(); fprintf(OUT, "}\n"); return 1; }
BOOL WINAPI MoveToEx(HDC, int x, int y, POINT*) { D.cur.x = x; D.cur.y = y; return 1; }
BOOL WINAPI LineTo(HDC, int x, int y) { fprintf(OUT, "{\"op\":\"poly\",\"pts\":[%d,%d,%d,%d],\"closed\":0", D.cur.x, D.cur.y, x, y); pen_json(); fprintf(OUT, "}\n"); D.cur.x = x; D.cur.y = y; return 1; }
static void pts_json(const POINT* p, int n) { fprintf(OUT, "\"pts\":["); for (int i = 0; i < n; i++) fprintf(OUT, "%s%d,%d", i ? "," : "", p[i].x, p[i].y); fprintf(OUT, "]"); }
BOOL WINAPI Polyline(HDC, const POINT* p, int n) { fprintf(OUT, "{\"op\":\"poly\",\"closed\":0,"); pts_json(p, n); pen_json(); fprintf(OUT, "}\n"); return 1; }
BOOL WINAPI Polygon(HDC, const POINT* p, int n) { fprintf(OUT, "{\"op\":\"poly\",\"closed\":1,"); pts_json(p, n); brush_json(); pen_json(); fprintf(OUT, "}\n"); return 1; }
BOOL WINAPI GetTextExtentPoint32W(HDC, LPCWSTR s, int n, SIZE* sz) { sz->cx = strw(s, n, D.font); sz->cy = (int)(D.font->px * 1.33); return 1; }
int WINAPI DrawTextW(HDC hdc, LPCWSTR s, int n, RECT* r, UINT fl) {
    for (int k = 0; k < 2; k++) if (g_orbBuf[k] && hdc == g_orbDC[k] && !(fl & DT_CALCRECT)) {   // the orb's name: record a faint box as coverage (so the clear border is tested) and keep the text op for later
        int w = g_orbW[k], h = g_orbH[k], tw = strw(s, n, D.font), th = (int)(D.font->px * 0.75);
        for (int y = r->top + (int)(D.font->px * 0.3); y < r->top + (int)(D.font->px * 0.3) + th; y++) for (int x = r->left; x < r->left + tw; x++) if (x >= 0 && y >= 0 && x < w && y < h) g_orbBuf[k][y * w + x] = 0x00282828;
        FILE* keep = OUT; char* buf = 0; size_t sz = 0; OUT = open_memstream(&buf, &sz);
        fprintf(OUT, "{\"op\":\"text\",\"r\":[%d,%d,%d,%d],\"px\":%d,\"w\":%d,\"it\":0,\"c\":\"#f7f7fb\",\"fl\":%u,\"face\":\"stack\",\"s\":", r->left, r->top, r->right, r->bottom, D.font->px, D.font->weight, fl);
        jstr(s, n); fprintf(OUT, "}\n"); fclose(OUT); OUT = keep; snprintf(g_orbWord[k], 1400, "%s", buf); free(buf); return 1; }
    if (fl & DT_CALCRECT) { int h = (fl & DT_WORDBREAK) ? wrap_h(s, r->right - r->left, D.font) : (int)(D.font->px * 1.33); r->bottom = r->top + h; return h; }
    fprintf(OUT, "{\"op\":\"text\",\"r\":[%d,%d,%d,%d],\"px\":%d,\"w\":%d,\"it\":%d,\"c\":\"%s\",\"fl\":%u,\"face\":\"%s\",\"s\":", r->left, r->top, r->right, r->bottom, D.font->px, D.font->weight, D.font->italic, hex(D.textC), fl, D.font->jersey ? "jersey" : D.font->stack ? "stack" : D.font->serif ? "serif" : "");
    jstr(s, n); fprintf(OUT, "}\n"); return 1;
}
BOOL WINAPI GradientFill(HDC, TRIVERTEX* v, ULONG, LPVOID, ULONG, ULONG) {
    auto c = [](const TRIVERTEX& t) { return RGB(t.Red >> 8, t.Green >> 8, t.Blue >> 8); };
    fprintf(OUT, "{\"op\":\"grad\",\"r\":[%d,%d,%d,%d],\"c\":[\"%s\",\"%s\",\"%s\",\"%s\"]}\n", v[0].x, v[0].y, v[2].x, v[2].y, hex(c(v[0])), hex(c(v[1])), hex(c(v[3])), hex(c(v[2])));
    return 1;
}
static unsigned g_alphaPx;
static unsigned* g_rgBuf; static unsigned* g_iconBuf; static unsigned* g_ringBuf; static unsigned* g_pieBuf; static unsigned* g_rkBuf; static unsigned* g_svBuf;
BOOL WINAPI AlphaBlend(HDC, int x, int y, int w, int h, HDC src, int, int, int, int, BLENDFUNCTION bf) {
    for (int k = 0; k < 2; k++) if (g_orbBuf[k] && src == g_orbDC[k]) {
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_orbBuf[k][j * g_orbW[k] + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); if (g_orbWord[k][0]) fputs(g_orbWord[k], OUT); return 1; }
    if (g_chipBuf && src == g_chipDC) {   // the app icon in the header: premultiplied RGBA, 96 px stride
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_chipBuf[j * 96 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    for (int k = 0; k < 16; k++) if (g_avBuf[k] && src == g_avDC[k]) {   // profile pictures: premultiplied RGBA, 304 px stride
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_avBuf[k][j * 304 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    if (g_svBuf && src == g_svDC) {   // the Saturn avatar: premultiplied RGBA, 296 px stride
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_svBuf[j * 296 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    if (g_rkBuf && src == g_rkDC) {   // the header rocket: premultiplied RGBA, 288 px stride
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_rkBuf[j * 288 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    if (g_pieBuf && src == g_pieDC) {   // a donut chart: premultiplied RGBA, 256 px stride
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_pieBuf[j * 256 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    if (g_iconBuf && src == g_icDC) {   // an icon: premultiplied RGBA, 64 px stride
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_iconBuf[j * 64 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    if (g_rgBuf && src == g_rgDC) {   // the score ring: premultiplied RGBA, 400 px stride
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_rgBuf[j * 400 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    if (g_ringBuf && src == g_rbDC) {   // the spinning border: premultiplied RGBA, 640 px stride (matched by DC identity, not size: it can be drawn as small as a round button)
        fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_ringBuf[j * 640 + i]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, v >> 24); }
        fprintf(OUT, "\"}\n"); return 1; }
    if (bf.AlphaFormat & 1) { fprintf(OUT, "{\"op\":\"glow\",\"r\":[%d,%d,%d,%d],\"a\":%d}\n", x, y, x + w, y + h, bf.SourceConstantAlpha); return 1; }
    COLORREF c = RGB((g_alphaPx >> 16) & 255, (g_alphaPx >> 8) & 255, g_alphaPx & 255);
    fprintf(OUT, "{\"op\":\"alpha\",\"r\":[%d,%d,%d,%d],\"c\":\"%s\",\"a\":%d}\n", x, y, x + w, y + h, hex(c), bf.SourceConstantAlpha); return 1;
}
static unsigned* g_bgBuf; static int g_bgBW, g_bgBH;
HBITMAP WINAPI CreateDIBSection(HDC, const BITMAPINFO* bi, UINT, void** bits, HANDLE, DWORD) {
    if (bi->bmiHeader.biXPelsPerMeter == 0x0D0D) { g_padBW = bi->bmiHeader.biWidth; g_padBH = -bi->bmiHeader.biHeight; free(g_padPxB); g_padPxB = (unsigned*)calloc((size_t)g_padBW * g_padBH, 4); *bits = g_padPxB; return (HBITMAP)41; }
    if (bi->bmiHeader.biXPelsPerMeter == 0x0C0C) { size_t n = (size_t)bi->bmiHeader.biWidth * (bi->bmiHeader.biHeight < 0 ? -bi->bmiHeader.biHeight : bi->bmiHeader.biHeight); *bits = calloc(n, 4); return (HBITMAP)18; }   // the score ring's snapshots
    if (bi->bmiHeader.biXPelsPerMeter == 0x0B0B) { int k = g_orbN++ & 1; g_orbW[k] = bi->bmiHeader.biWidth; g_orbH[k] = -bi->bmiHeader.biHeight; free(g_orbBuf[k]); g_orbBuf[k] = (unsigned*)calloc((size_t)g_orbW[k] * g_orbH[k], 4); g_orbWord[k][0] = 0; *bits = g_orbBuf[k]; return (HBITMAP)(long)(30 + k); }
    if (bi->bmiHeader.biWidth == 304) { int k = g_avN++ & 15; size_t n = (size_t)304 * (bi->bmiHeader.biHeight < 0 ? -bi->bmiHeader.biHeight : bi->bmiHeader.biHeight); free(g_avBuf[k]); g_avBuf[k] = (unsigned*)calloc(n, 4); *bits = g_avBuf[k]; return (HBITMAP)(long)(100 + k); }
    if (bi->bmiHeader.biWidth == 296) { size_t n = (size_t)296 * (bi->bmiHeader.biHeight < 0 ? -bi->bmiHeader.biHeight : bi->bmiHeader.biHeight); free(g_svBuf); g_svBuf = (unsigned*)calloc(n, 4); *bits = g_svBuf; return (HBITMAP)16; }
    if (bi->bmiHeader.biWidth == 288) { size_t n = (size_t)288 * (bi->bmiHeader.biHeight < 0 ? -bi->bmiHeader.biHeight : bi->bmiHeader.biHeight); free(g_rkBuf); g_rkBuf = (unsigned*)calloc(n, 4); *bits = g_rkBuf; return (HBITMAP)15; }
    if (bi->bmiHeader.biWidth == 96) { g_chipBuf = (unsigned*)calloc(96 * 96, 4); *bits = g_chipBuf; return (HBITMAP)14; }
    if (bi->bmiHeader.biWidth == 64) { g_iconBuf = (unsigned*)calloc(64 * 64, 4); *bits = g_iconBuf; return (HBITMAP)11; }   // icon scratch
    if (bi->bmiHeader.biWidth == 256) { g_pieBuf = (unsigned*)calloc(256 * 256, 4); *bits = g_pieBuf; return (HBITMAP)13; }
    if (bi->bmiHeader.biWidth == 400) { g_rgBuf = (unsigned*)calloc(400 * 400, 4); *bits = g_rgBuf; return (HBITMAP)17; }
    if (bi->bmiHeader.biWidth == 640) { g_ringBuf = (unsigned*)calloc(640 * 80, 4); *bits = g_ringBuf; return (HBITMAP)12; }
    if (bi->bmiHeader.biWidth == 128) { *bits = calloc(128 * 128, 4); return (HBITMAP)10; }   // the glow sprite
    if (bi->bmiHeader.biWidth > 1) { g_bgBW = bi->bmiHeader.biWidth; g_bgBH = bi->bmiHeader.biHeight < 0 ? -bi->bmiHeader.biHeight : bi->bmiHeader.biHeight;
        g_bgBuf = (unsigned*)calloc((size_t)g_bgBW * g_bgBH, 4); *bits = g_bgBuf; return (HBITMAP)9; }
    *bits = &g_alphaPx; return (HBITMAP)8; }
struct RgnObj { int l, t, r, b, rad; };
HRGN WINAPI CreateRoundRectRgn(int l, int t, int r, int b, int w, int) { RgnObj* o = new RgnObj{l, t, r, b, w / 2}; return (HRGN)o; }
int WINAPI ExtSelectClipRgn(HDC, HRGN rg, int) { RgnObj* o = (RgnObj*)rg; fprintf(OUT, "{\"op\":\"clip\",\"r\":[%d,%d,%d,%d],\"rad\":%d}\n", o->l, o->t, o->r, o->b, o->rad); return 1; }
int WINAPI SetStretchBltMode(HDC, int) { return 1; }
BOOL WINAPI StretchBlt(HDC, int dx, int dy, int dw, int dh, HDC, int sx, int sy, int sw, int sh, DWORD) {
    fprintf(OUT, "{\"op\":\"bg\",\"d\":[%d,%d,%d,%d],\"s\":[%d,%d,%d,%d]}\n", dx, dy, dw, dh, sx, sy, sw, sh); return 1; }
static int g_dcN = 16;
HDC WINAPI CreateCompatibleDC(HDC) { return (HDC)(long long)g_dcN++; }
HBITMAP WINAPI CreateCompatibleBitmap(HDC, int, int) { return (HBITMAP)24; }
BOOL WINAPI DeleteDC(HDC) { return 1; }
BOOL WINAPI BitBlt(HDC dst, int x, int y, int w, int h, HDC src, int sx, int sy, DWORD) {
    if (g_padPxB && src == g_padDCB) { fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, w, h);
        for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) { unsigned v = g_padPxB[(j + sy) * g_padBW + i + sx]; fprintf(OUT, "%02x%02x%02x%02x", (v >> 16) & 255, (v >> 8) & 255, v & 255, 255); }
        fprintf(OUT, "\"}\n"); return 1; } return 1; }
int WINAPI IntersectClipRect(HDC, int l, int t, int r, int b) { fprintf(OUT, "{\"op\":\"clip\",\"r\":[%d,%d,%d,%d],\"rad\":0}\n", l, t, r, b); return 1; }
int WINAPI SaveDC(HDC) { return 1; }
BOOL WINAPI RestoreDC(HDC, int) { fprintf(OUT, "{\"op\":\"unclip\"}\n"); return 1; }
HDC WINAPI BeginPaint(HWND, PAINTSTRUCT*) { return (HDC)32; }
BOOL WINAPI EndPaint(HWND, const PAINTSTRUCT*) { return 1; }
// unused-at-preview stubs
// stress test threads (not run in the preview)
unsigned long long __security_cookie = 0x2B992DDFA232ull;
DWORD WINAPI GetCurrentProcessId(void) { return 4242; } DWORD WINAPI GetSystemDirectoryW(LPWSTR b, UINT) { b[0] = 0; return 0; }
int WINAPI MultiByteToWideChar(UINT, DWORD, LPCSTR s, int n, LPWSTR o, int cap) {   // UTF-8 to UTF-16, as Windows does with code page 65001 (BMP only)
    const unsigned char* u = (const unsigned char*)s; int i = 0, k = 0;
    while (u[i] && k < cap - 1) {
        unsigned c = u[i];
        if (c < 0x80) { o[k++] = (wchar_t)c; i++; }
        else if ((c & 0xE0) == 0xC0 && u[i + 1]) { o[k++] = (wchar_t)(((c & 0x1F) << 6) | (u[i + 1] & 0x3F)); i += 2; }
        else if ((c & 0xF0) == 0xE0 && u[i + 1] && u[i + 2]) { o[k++] = (wchar_t)(((c & 0x0F) << 12) | ((u[i + 1] & 0x3F) << 6) | (u[i + 2] & 0x3F)); i += 3; }
        else { o[k++] = (wchar_t)c; i++; }
    }
    o[k] = 0; return k + 1;
}
extern "C++" {

// ---- stubs added for the benchmark card and the newer remote/secret APIs (nothing here runs real work)
static BenchRun g_benchFake[2]; static int g_benchFakeN = 0;
bool stab_run_start(int, bool, int, u64* r) { if (r) *r = 512ull << 20; return true; } void stab_run_stop() {} bool stab_run_active() { return false; } void stab_run_counts(u64* a, u64* b, u64* c, u64* d) { if (a) *a = 0; if (b) *b = 0; if (c) *c = 0; if (d) *d = 0; } int whea_count_recent(int) { return 0; }
int hist_file_load(HistRec*, int) { return 0; } bool hist_file_append(const HistRec&) { return true; } void hist_file_clear() {}
void bench_work_start(int) {} u64 bench_work_count() { return 0; } void bench_work_stop() {}
i64 bench_now() { return 1763000000; }
int bench_history_load(BenchRun* out, int max) { int n = g_benchFakeN < max ? g_benchFakeN : max; for (int i = 0; i < n; i++) out[i] = g_benchFake[i]; return n; }
bool bench_history_add(const BenchRun&) { return true; } void bench_history_clear() { g_benchFakeN = 0; }
bool bench_save_file(const char*, int, const wchar_t*, i64, wchar_t* p, int cap) { wcopy(p, cap, L"C:\\Users\\you\\Desktop\\osovr-benchmark-20251113-0213.html"); return true; }
bool secret_open(const wchar_t*, wchar_t*, int, bool*) { return false; } bool secret_seal(const wchar_t*, wchar_t*, int) { return false; }
void remote_devices_load(const DevRec*, int) {} int remote_devices_dump(DevRec*, int) { return 0; } int remote_devices(DevInfo*, int) { return 0; } unsigned remote_devices_version() { return 0; }
bool remote_revoke(const char*) { return false; } void remote_revoke_all() {} void remote_enroll_reset() {} bool remote_enroll_code(char* o, int* s) { strcpy(o, "abcdefghijklmnopqrstuvwxyz"); if (s) *s = 600; return true; }
void remote_metrics_token(char* o) { strcpy(o, "metricstoken"); } void remote_set_metrics_token(const char*) {} int remote_audit(AuditEv*, int) { return 0; } const char* remote_cert_fp() { return "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"; }
bool remote_pending(PendInfo&) { return false; } void remote_pending_answer(bool) {} void remote_start() {}
void stress_start(int) {}
void stress_stop() {}
bool stress_running() { return false; }
void guard_watch_arm(unsigned long long, GuardEmergency) {}
void guard_watch_disarm() {}
bool guard_watch_fired() { return false; }
void guard_watch_clear_fired() {}
void guard_watch_stop() {}
int guard_core_for_apic(const CpuInfo&, unsigned) { return -1; }
void health_guard_scan_start(u64) {}
bool health_guard_scan_get(GuardScan&) { return false; }
bool stress_pin_start(int) { return true; }
void stress_pin_stop() {}
bool autostart_get() { return true; }
bool autostart_set(const wchar_t*, bool) { return true; }
bool launch_task_handoff() { return false; }
extern "C" LONG RegOpenKeyExW(HKEY, LPCWSTR, DWORD, DWORD, HKEY*) { return 2; }   // no registry here: the installer's default mode is absent
extern "C" LONG RegQueryValueExW(HKEY, LPCWSTR, DWORD*, DWORD*, BYTE*, DWORD*) { return 2; }
extern "C" LONG RegCloseKey(HKEY) { return 0; }
int logon_task_set(const wchar_t*, bool) { return 0; }
bool tray_add(void*, unsigned, void*, const wchar_t*) { return true; }
void tray_remove(void*) {}
}
HMODULE WINAPI GetModuleHandleW(LPCWSTR) { return 0; }
HWND WINAPI GetForegroundWindow(void) { return 0; }
BOOL WINAPI GdiFlush(void) { return 1; }
HWND WINAPI GetAncestor(HWND, UINT) { return 0; }
HWND WINAPI GetWindow(HWND, UINT) { return 0; }
BOOL WINAPI GetWindowRect(HWND, RECT* r) { r->left = r->top = 0; r->right = r->bottom = 100; return 1; }
BOOL WINAPI IsWindowVisible(HWND) { return 1; }
HDC WINAPI GetDC(HWND) { return (HDC)32; }
int WINAPI ReleaseDC(HWND, HDC) { return 1; }
DWORD WINAPI GetModuleFileNameW(HMODULE, LPWSTR b, DWORD) { b[0] = 0; return 0; }
BOOL WINAPI GetExitCodeProcess(HANDLE, DWORD* c) { *c = 0; return 1; }
BOOL WINAPI ShellExecuteExW(SHELLEXECUTEINFOW*) { return 0; }
DWORD WINAPI WaitForSingleObject(HANDLE, DWORD) { return WAIT_TIMEOUT; }
LPWSTR WINAPI GetCommandLineW(void) { static wchar_t c[] = L"opensourceoverclock.exe"; return c; }
HMODULE WINAPI LoadLibraryExW(LPCWSTR, HANDLE, DWORD) { return 0; }
FARPROC WINAPI GetProcAddress(HMODULE, LPCSTR) { return 0; }
BOOL WINAPI FreeLibrary(HMODULE) { return 1; }
void WINAPI ExitProcess(UINT c) { exit((int)c); }
DWORD WINAPI GetPrivateProfileStringW(LPCWSTR, LPCWSTR, LPCWSTR d, LPWSTR o, DWORD n, LPCWSTR) { wcopy(o, (int)n, d); return 0; }
BOOL WINAPI WritePrivateProfileStringW(LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR) { return 1; }
DWORD WINAPI GetPrivateProfileSectionW(LPCWSTR, LPWSTR o, DWORD, LPCWSTR) { o[0] = 0; o[1] = 0; return 0; }
BOOL WINAPI WritePrivateProfileSectionW(LPCWSTR, LPCWSTR, LPCWSTR) { return 1; }
HANDLE WINAPI OpenProcess(DWORD, BOOL, DWORD) { return 0; }
BOOL WINAPI QueryFullProcessImageNameW(HANDLE, DWORD, LPWSTR, DWORD*) { return 0; }
BOOL WINAPI InvalidateRect(HWND, const RECT*, BOOL) { return 1; }
void WINAPI GetLocalTime(SYSTEMTIME* t) { memset(t, 0, sizeof *t); t->wYear = 2026; t->wMonth = 10; t->wDay = 29; }
int WINAPI WideCharToMultiByte(UINT, DWORD, LPCWSTR, int, LPSTR, int, LPCSTR, BOOL*) { return 0; }
HRESULT WINAPI SHGetFolderPathW(HWND, int, HANDLE, DWORD, LPWSTR p) { p[0] = 0; return 0; }
HANDLE WINAPI CreateFileW(LPCWSTR, DWORD, DWORD, LPVOID, DWORD, DWORD, HANDLE) { return INVALID_HANDLE_VALUE; }
BOOL WINAPI WriteFile(HANDLE, LPCVOID, DWORD, DWORD*, LPVOID) { return 0; }
BOOL WINAPI CloseHandle(HANDLE) { return 1; }
HANDLE WINAPI CreateThread(void*, SIZE_T, DWORD (WINAPI*)(void*), void*, DWORD, DWORD*) { return 0; }
HINSTANCE WINAPI ShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT) { return 0; }
int WINAPI MessageBoxW(HWND, LPCWSTR, LPCWSTR, UINT) { return 0; }
HANDLE WINAPI CreateMutexW(LPVOID, BOOL, LPCWSTR) { return 0; }
BOOL WINAPI DestroyWindow(HWND) { return 1; }
HWND WINAPI SetCapture(HWND) { return 0; }
BOOL WINAPI ReleaseCapture(void) { return 1; }
BOOL WINAPI CreateDirectoryW(LPCWSTR, LPVOID) { return 1; }
BOOL WINAPI MoveFileExW(LPCWSTR, LPCWSTR, DWORD) { return 1; }
DWORD WINAPI GetFileAttributesW(LPCWSTR) { return 0xFFFFFFFFUL; }
HWND WINAPI CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID) { return 0; }
LRESULT WINAPI DefWindowProcW(HWND, UINT, WPARAM, LPARAM) { return 0; }
LRESULT WINAPI DispatchMessageW(const MSG*) { return 0; }
BOOL WINAPI GetCursorPos(POINT*) { return 0; }
void WINAPI keybd_event(BYTE, BYTE, DWORD, ULONG_PTR) {}
short WINAPI GetKeyState(int) { return 0; }
DWORD WINAPI GetLastError(void) { return 0; }
BOOL WINAPI GetMessageW(MSG*, HWND, UINT, UINT) { return 0; }
BOOL WINAPI KillTimer(HWND, UINT_PTR) { return 1; }
HCURSOR WINAPI LoadCursorW(HINSTANCE, LPCWSTR) { return 0; }
HANDLE WINAPI LoadImageW(HINSTANCE, LPCWSTR, UINT, int, int, UINT) { return 0; }
void WINAPI PostQuitMessage(int) {}
WORD WINAPI RegisterClassExW(const WNDCLASSEXW*) { return 1; }
BOOL WINAPI ScreenToClient(HWND, POINT*) { return 0; }
HCURSOR WINAPI SetCursor(HCURSOR) { return 0; }
BOOL WINAPI SetDefaultDllDirectories(DWORD) { return 1; }
UINT_PTR WINAPI SetTimer(HWND, UINT_PTR, UINT, TIMERPROC) { return 1; }
void set_timer_lazy(HWND, UINT_PTR, UINT, ULONG) {}
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER) { return 0; }
BOOL WINAPI SetWindowPos(HWND, HWND, int, int, int, int, UINT) { return 1; }
BOOL WINAPI ShowWindow(HWND, int) { return 1; }
BOOL WINAPI SetForegroundWindow(HWND) { return 1; }
static ULONGLONG g_fakeNow = 0;   // when set (animation capture), the clock stands still at this time
ULONGLONG WINAPI GetTickCount64(void) { static ULONGLONG t = 0; if (g_fakeNow) return g_fakeNow; return t += 40; }
void WINAPI Sleep(DWORD) {}
BOOL WINAPI GetSystemPowerStatus(SYSTEM_POWER_STATUS* p) { memset(p, 0, sizeof *p); p->ACLineStatus = 1; return 1; }
BOOL WINAPI SystemParametersInfoW(UINT, UINT, LPVOID, UINT) { return 0; }
BOOL WINAPI TrackMouseEvent(TRACKMOUSEEVENT*) { return 1; }
BOOL WINAPI TranslateMessage(const MSG*) { return 1; }
BOOL WINAPI UpdateWindow(HWND) { return 1; }
}

// ---------------------------------------------------------------- fake hardware (Core i7-14700K + RTX 4070 SUPER + UHD 770)
static int g_tick;
void cpu_collect(CpuInfo& c) {
    mem_zero(&c, sizeof c);
    wcopy(c.vendor, 16, L"GenuineIntel"); wcopy(c.brand, 80, L"Intel Core i7-14700K");
    c.isIntel = true; c.family = 6; c.model = 0xB7; c.stepping = 1; c.baseMHz = 3400; c.maxMHz = 5600;
    wcopy(c.features, 200, L"x86-64, SSE2, SSE4.2, AVX, AVX2, AVX-VNNI, FMA3, AES, SHA, BMI2, VT-x");
    int lp = 0;
    for (int i = 0; i < 20; i++) {
        CoreInfo& k = c.core[i]; k.effClass = i < 8 ? 1 : 0;
        k.lp[k.lpCount++] = lp++; if (i < 8) k.lp[k.lpCount++] = lp++;
    }
    c.coreCount = c.cores = 20; c.threads = 28; c.pCores = 8; c.eCores = 12; c.hybrid = true;
    CacheInfo cs[] = {{1,2,48,12,64,8,1,2},{1,1,32,8,64,8,1,2},{2,0,2048,16,64,8,1,2},{1,2,32,8,64,12,2,1},{1,1,64,8,64,12,2,1},{2,0,4096,16,64,3,2,4},{3,0,33792,12,64,1,0,28}};
    for (CacheInfo& x : cs) c.cache[c.cacheCount++] = x;
    cpu_lookup_codename(c);
}
bool cpu_counters_open() { return true; }
void cpu_counters_close() {}
void cpu_counters_sample(const CpuInfo& c, CpuLive& l) {
    l.ready = true; l.busyCores = 0; l.fastestMHz = 0;
    for (int i = 0; i < c.coreCount; i++) {
        bool busy = ((i * 7 + g_tick) % 5) < 2 || i == 0;
        l.coreBusy[i] = busy; l.coreMHz[i] = i < 8 ? 5300 + (i * 37) % 300 : 4200 + (i * 13) % 100;
        if (busy) { l.busyCores++; if (l.coreMHz[i] > l.fastestMHz) { l.fastestMHz = l.coreMHz[i]; l.fastestCore = i; } }
    }
    l.avgEffMHz = 1576; l.totalLoad = 23;
}
void board_collect(BoardInfo& b) {
    mem_zero(&b, sizeof b); b.smbiosOk = true;
    wcopy(b.boardMfr, 64, L"Micro-Star International Co., Ltd."); wcopy(b.boardProduct, 64, L"MAG Z790 TOMAHAWK WIFI (MS-7D91)"); wcopy(b.boardVersion, 32, L"1.0");
    wcopy(b.sysProduct, 64, L"MS-7D91"); wcopy(b.biosVendor, 64, L"American Megatrends International, LLC."); wcopy(b.biosVersion, 64, L"1.H0"); wcopy(b.biosDate, 24, L"2026-03-18");
    wcopy(b.chipset, 96, L"Intel Z790");
    for (int i = 0; i < 2; i++) {
        Dimm& d = b.dimm[b.dimmCount++]; wcopy(d.locator, 32, i ? L"DIMMB2" : L"DIMMA2"); wcopy(d.bank, 32, L"BANK 0");
        wcopy(d.manufacturer, 48, L"G.Skill"); wcopy(d.part, 48, L"F5-6000J3038F16G"); wcopy(d.serial, 32, i ? L"0A41C7F9" : L"0A41C7E2");
        d.sizeMB = 16384; d.memType = 0x22; d.speed = 4800; d.confSpeed = 6000; d.confVoltage_mV = 1350; d.ranks = 1; d.formFactor = 9;
    }
    b.slots = 4; b.totalMB = 32768;
}
void os_collect(OsInfo& o) {
    mem_zero(&o, sizeof o);
    wcopy(o.product, 64, L"Windows 11 Pro"); wcopy(o.edition, 32, L"Professional"); wcopy(o.displayVersion, 16, L"25H2"); wcopy(o.build, 24, L"26200.6899");
    wcopy(o.arch, 32, L"x64"); wcopy(o.computer, 64, L"WORKSHOP-PC"); wcopy(o.installed, 24, L"2025-11-02"); wcopy(o.powerPlan, 64, L"Balanced");
    o.buildNum = 26200; o.secureBoot = 1; o.tpm = 20; o.hvci = 1; o.driverBlocklist = 1; o.elevated = getenv("STD_USER") == 0;
}
bool pawnio_check() { return getenv("PAWNIO") != 0; }
void crash_init(const wchar_t*, CrashCleanup) {}
void crash_step(const char*, long long) {}
static CpuPower g_pow;
bool cpu_power_read(CpuPower& p) {
    if (!g_pow.have[0]) { for (int i = 0; i < CP_COUNT; i++) g_pow.have[i] = true;
        u32 v[CP_COUNT] = {100, 5, 2, 0, 0, 33, 50, 100, 5}; for (int i = 0; i < CP_COUNT; i++) g_pow.ac[i] = g_pow.dc[i] = v[i]; }
    p = g_pow; return true;
}
int cpu_power_write(const CpuPower& p) { for (int i = 0; i < CP_COUNT; i++) if (p.have[i]) { g_pow.ac[i] = p.ac[i]; g_pow.dc[i] = p.dc[i]; } return 0; }
void cpu_power_plan_name(wchar_t* out, int cap) { wcopy(out, cap, L"Balanced"); }
void os_uptime_text(wchar_t* out, int cap) { wcopy(out, cap, L"2 days, 4 h 13 min 20 s"); }
void mem_sample(MemLive& m) { m.totalB = 34359738368ull - 400000000ull; m.availB = m.totalB * 61 / 100; m.loadPct = 39; }
int gpu_collect(GpuInfo* g, int) {
    GpuInfo& a = g[0]; mem_zero(&a, sizeof a);
    wcopy(a.name, 96, L"NVIDIA GeForce RTX 4070 SUPER"); wcopy(a.vendorName, 24, L"NVIDIA"); wcopy(a.driverVersion, 32, L"582.12"); wcopy(a.driverDate, 24, L"2026-09-30");
    a.vendorId = 0x10DE; a.deviceId = 0x2783; a.vramBytes = 12884901888ull; a.nv = true; a.busWidth = 192; a.pcieGenMax = 4; a.pcieWidthMax = 16;
    a.canOffsets = a.canPower = a.canFan = true; a.coreOffMin = -1000; a.coreOffMax = 1000; a.memOffMin = -2000; a.memOffMax = 6000;
    a.powDefMW = 220000; a.powMinMW = 125000; a.powMaxMW = 242000; a.fanCount = 2; a.fanMin = 30; a.fanMax = 100;
    GpuInfo& b = g[1]; mem_zero(&b, sizeof b);
    wcopy(b.name, 96, L"Intel UHD Graphics 770"); wcopy(b.vendorName, 24, L"Intel"); wcopy(b.driverVersion, 32, L"32.0.101.6913"); wcopy(b.driverDate, 24, L"2026-07-14");
    b.vendorId = 0x8086; b.deviceId = 0xA780; b.vramBytes = 134217728; b.integrated = true; b.kmt = true;
    return 2;
}
void gpu_sample(GpuInfo& g, GpuLive& l, int) {
    if (!g.nv) {
        if (!g.kmt) { l.ok = false; return; }
        l.ok = true;
        if (g.vendorId == 0x1002) {   // a discrete AMD card through Windows' readings
            l.tempC = 71; l.coreMHz = 2480; l.memMHz = 2500; l.fanRpm = 1650; l.fanPct[0] = 55; l.powerPermille = 812; l.loadPct = 93;
            l.have = GV_TEMP | GV_CORE | GV_MEM | GV_FANRPM | GV_FANPCT | GV_POWERPCT | GV_LOAD;
        } else { l.coreMHz = 650; l.loadPct = 4; l.have = GV_CORE | GV_LOAD; }   // Intel iGPU: clock only, as many report
        return;
    }
    l.have = GV_TEMP | GV_CORE | GV_MEM | GV_POWERW | GV_LOAD | GV_VRAM | GV_LIMIT | GV_FANPCT;
    l.ok = true; l.coreMHz = 2640; l.memMHz = 10501; l.tempC = 63; l.powerMW = 196400; l.powerLimitMW = 220000; l.loadPct = 88;
    l.vramUsed = 5368709120ull; l.vramTotal = g.vramBytes; l.fanPct[0] = l.fanPct[1] = 47; l.pcieGen = 4; l.pcieWidth = 16;
}
bool nvml_loaded() { return true; }
int nv_set_offsets(GpuInfo&, int, int) { return 0; }
int nv_clock_steps(GpuInfo&, u32* o, int cap) { int n = 0; for (u32 f = 210; f <= 2100 && n < cap; f += 15) o[n++] = f; return n; }
int nv_lock_clock(GpuInfo&, u32, u32) { return 0; }
int nv_lock_reset(GpuInfo&) { return 0; }
int nv_set_power(GpuInfo&, u32) { return 0; }
int nv_set_fan(GpuInfo&, u32, u32) { return 0; }
int nv_fan_auto(GpuInfo&, u32) { return 0; }
const wchar_t* vt_error_text(int) { return L"AMD's driver reported an error."; }
void vt_close() {}
int vt_set_voltage(GpuInfo&, int) { return 0; }
bool sp_hags_read(u32* v) { *v = 2; return true; }
int sp_hags_write(bool) { return 0; }
bool sp_timer_query(TimerInfo* t) { t->ok = true; t->minU = 156250; t->maxU = 5000; t->curU = 5000; t->held = true; return true; }
bool sp_timer_hold(bool) { return true; }
bool sp_timer_global_read(bool* on) { *on = false; return true; }
int sp_timer_global_write(bool) { return 0; }
int sp_l3_groups(L3Group* out, int) { out[0].mask = 0xFF; out[0].kb = 98304; out[1].mask = 0xFF00; out[1].kb = 32768; return 2; }
int sp_visible_apps(PinApp* out, int) { wcopy(out[0].name, 64, L"eldenring.exe"); wcopy(out[1].name, 64, L"cs2.exe"); return 2; }
int sp_pin_scan(const PinCfg&, int* t, int* r) { *t = 0; *r = 0; return 1; }
void sp_pin_restore() {}
int full_dram_read(DramTimings* out, int max) {
    if (max < 1) return 0;
    u32 r[UMC_N]; mem_zero(r, sizeof r);
    r[UMC_RATIO] = 3000u | (1u << 16) | (1u << 18);
    r[UMC_T1] = (36u << 24) | (36u << 16) | (96u << 8) | 30u; r[UMC_T2] = (36u << 24) | (36u << 16) | (132u << 8) | 132u;
    r[UMC_T3] = (12u << 24) | (12u << 8) | 8u; r[UMC_FAW] = 32; r[UMC_WTR] = (24u << 16) | (6u << 8) | 28u; r[UMC_WR] = 48; r[UMC_REFI] = 11700;
    r[UMC_RDRD] = (5u << 24) | (3u << 16) | (8u << 8) | 8u; r[UMC_WRWR] = (5u << 24) | (3u << 16) | (8u << 8) | 8u; r[UMC_RDWR] = (16u << 8) | 12u;
    r[UMC_RFC1] = (240u << 16) | 480u;
    dram_decode_ddr5(r, out[0]); return 1;
}
const wchar_t* nv_error_text(int) { return L"This card or driver doesn't support it."; }
const wchar_t* nvapi_error_text(int) { return L"The driver doesn't allow clock offsets on this GPU."; }
// full mode (PawnIO) stand-ins with plausible readings
void full_start(const CpuInfo& c, bool pi, bool el, FullInfo& f) {
    mem_zero(&f, sizeof f); f.intel = c.isIntel; f.amd = c.isAmd;
    if (!pi) { f.state = FS_NO_PAWNIO; return; }
    if (!el) { f.state = FS_NO_ADMIN; return; }
    f.state = FS_ON; f.tjMax = 100; f.powerUnitW = 0.125; f.energyUnitJ = 1.0 / 16384; f.pawnioVersion = 0x020200;
    f.haveLimits = true; f.limitRaw = f.origLimitRaw = intel_encode_limits((0x5Aull << 17) | (0x5Aull << 49), 0.125, 45, 115);
}
void full_stop() {}
void full_sample(const CpuInfo& c, FullInfo& f, FullLive& l, bool perCore) {
    mem_zero(&l, sizeof l); if (f.state != FS_ON) return;
    l.ok = true; l.pkgTempOk = true; l.pkgTemp = 78; l.powerOk = true; l.pkgW = 41.7;
    if (!perCore) return;
    l.coreTempOk = l.clocksOk = l.vidOk = true; l.vidP = 1.212; l.vidE = 1.081; l.hottestCore = -1;
    for (int i = 0; i < c.coreCount; i++) {
        bool p = c.core[i].effClass == 1;
        l.coreTemp[i] = p ? 68 + (i * 7) % 21 : 58 + (i * 5) % 9;
        l.coreMHz[i] = p ? 4500 + (i * 53) % 200 : 3500 + (i * 31) % 100;
        if (l.hottestCore < 0 || l.coreTemp[i] > l.hottest) { l.hottest = l.coreTemp[i]; l.hottestCore = i; }
    }
}
int full_amd_scalar_get(FullInfo&, u32, u32, int* x, wchar_t*, int) { *x = 1; return 0; }
int full_amd_scalar_set(FullInfo&, u32, u32, int, wchar_t*, int) { return 0; }
int full_amd_co_get(FullInfo&, u32, u32, int* m, wchar_t*, int) { *m = 0; return 0; }
int full_amd_co_set_all(FullInfo&, u32, u32, int, wchar_t*, int) { return 0; }
void full_sio_probe(const FullInfo&, SioInfo& s) { mem_zero(&s, sizeof s); s.state = 1; s.kind = SIO_NCT679X; wcopy(s.chip, 24, L"NCT6798D"); s.tempN = 5; s.fanN = 7; s.canControl = true; }
void full_sio_sample(const SioInfo& s, SioLive& l) { mem_zero(&l, sizeof l); l.ok = true; l.tempN = s.tempN; l.fanN = s.fanN; const double t[5] = {54, 38, 31, -1000, -1000}; for (int i = 0; i < 5; i++) l.temp[i] = t[i];
    const int r[7] = {1180, 940, 860, 0, -1, 1320, 2100}; for (int i = 0; i < 7; i++) { l.rpm[i] = r[i]; l.duty[i] = r[i] > 0 ? 40 + i * 5 : 0; } }
int full_sio_set_fan(SioInfo&, int, int) { return 0; }
void full_sio_restore_all(SioInfo&) {}
int full_sio_put_back(SioInfo&, int, int, int) { return 0; }
int full_amd_stock_read(FullInfo&, u32, u32, int* p, int* t, wchar_t*, int) { *p = 170; *t = 110; return 0; }
int full_amd_limits_apply(FullInfo&, u32, u32, int, int, int, wchar_t*, int) { return 0; }
int full_set_limits(FullInfo& f, double a, double b) { f.limitRaw = intel_encode_limits(f.limitRaw, f.powerUnitW, a, b); return 0; }
int full_write_limit_raw(FullInfo& f, u64 raw) { f.limitRaw = raw; return 0; }
const wchar_t* full_setup_path() { return L"C:\\osovr\\pawnio\\PawnIO_setup.exe"; }
void dell_smm_sample(DellSmm& d) { mem_zero(&d, sizeof d); }
int full_msi_curve_read(MsiEc& e, wchar_t* why, int cap) { mem_zero(&e, sizeof e); const u8 ct[7] = {0x37,0x40,0x49,0x4C,0x52,0x58,0x64}, cs[7] = {0,0x2B,0x30,0x36,0x3C,0x4B,0x55}, gt[7] = {0x37,0x3D,0x43,0x49,0x4F,0x53,0x63}; for (int i = 0; i < 7; i++) { e.r[0x6A+i]=ct[i]; e.r[0x72+i]=cs[i]; e.r[0x82+i]=gt[i]; e.r[0x8A+i]=cs[i]; e.have[0x6A+i]=e.have[0x72+i]=e.have[0x82+i]=e.have[0x8A+i]=true; } e.r[0x71]=0x2B; e.r[0x89]=0; e.have[0x71]=e.have[0x89]=true; e.ok=true; e.got=30; why[0]=0; (void)cap; return 0; }
int full_msi_set_shift(int, wchar_t* why, int) { why[0] = 0; return 0; }
int full_msi_set_boost(int, wchar_t* why, int) { why[0] = 0; return 0; }
int full_msi_set_fanmode(int, wchar_t* why, int) { why[0] = 0; return 0; }
int full_msi_write_curve(const u8[2][MSIEC_CURVE_N], wchar_t* why, int) { why[0] = 0; return 0; }
int full_msi_ec_read(MsiEc& e, wchar_t* why, int cap) { mem_zero(&e, sizeof e); e.ok = true; e.got = 0xA0; for (int i = 0x60; i < 0x100; i++) e.have[i] = true; const char* fw = "1585EMS2.115"; for (int i = 0; i < 12; i++) e.r[0xA0 + i] = (u8)fw[i]; const char* dt = "0822202413:42:27"; for (int i = 0; i < 16; i++) e.r[0xAC + i] = (u8)dt[i]; e.r[0x98] = 0x0D; e.r[0x68] = 52; e.r[0x71] = 38; e.r[0x80] = 47; e.r[0x89] = 30; e.r[0xD2] = 0xC1; e.r[0xF2] = 0xC1; e.r[0xF4] = 0x0D; e.r[0xD4] = 0x8D; why[0] = 0; (void)cap; return 0; }
void full_spd_start() {}
int full_spd_result(SpdDevice*, int, wchar_t* why, int cap) { WB w(why, cap); w.s(L"Preview: no SMBus."); return -1; }
// Windows GPU and energy-meter readings, Dell firmware sensors (fakes set by the shots)
void gpu_engine_sample(GpuInfo*, GpuLive*, int, int) {}
void gpu_engine_idle() {}
void gpu_engine_close() {}
static bool g_fakeEmi; static double g_fakeEmiW;
bool cpu_energy_open() { return g_fakeEmi; }
bool cpu_energy_sample(double* w) { if (!g_fakeEmi) return false; *w = g_fakeEmiW; return true; }
void cpu_energy_close() {}
static BoardSensors g_fakeBs;
void fw_sensors_poll(bool, int) {}
void fw_sensors_get(BoardSensors& out) { out = g_fakeBs; }
int fw_sensors_set_mode(int) { return 1; }
void fw_sensors_stop() {}
const wchar_t* fw_mode_name(int id) { return awcc_mode_name(id); }

// ---------------------------------------------------------------- storage (fake drives)
static StorInfo g_fakeSt;
void storage_poll(bool, bool) {}
bool storage_get(StorInfo& out) { if (out.seq == g_fakeSt.seq) return false; out = g_fakeSt; return true; }
void storage_rescan() {}
void storage_stop() {}
static void fake_attr(StorDisk& d, int id, int flags, int cur, int worst, int th, unsigned long long raw) {
    StorAttr& a = d.attr[d.attrN++]; a.id = (u8)id; a.flags = (u16)flags; a.cur = (u8)cur; a.worst = (u8)worst; a.thresh = (u8)th;
    for (int k = 0; k < 6; k++) a.raw[k] = (u8)(raw >> (8 * k));
}
static void fake_part(StorDisk& d, bool gpt, const char* guid, int mbr, unsigned long long off, unsigned long long len, const wchar_t* name) {
    StorPart& p = d.part[d.partN++]; d.partTotal = d.partN; p.number = (u32)d.partN; p.gpt = gpt; p.offset = off; p.length = len; p.mbrType = (u8)mbr;
    if (name) wcopy(p.name, 37, name);
    if (guid) { unsigned a, b, c, e; unsigned long long f; sscanf(guid, "%8x-%4x-%4x-%4x-%12llx", &a, &b, &c, &e, &f);
        p.gptType[0] = a; p.gptType[1] = a >> 8; p.gptType[2] = a >> 16; p.gptType[3] = a >> 24; p.gptType[4] = b; p.gptType[5] = b >> 8; p.gptType[6] = c; p.gptType[7] = c >> 8;
        p.gptType[8] = e >> 8; p.gptType[9] = e; for (int k = 0; k < 6; k++) p.gptType[10 + k] = (u8)(f >> (40 - 8 * k)); }
}
static void fake_disk_base(StorDisk& d, int num, const wchar_t* model, const wchar_t* serial, const wchar_t* fw, int bus, u64 size) {
    mem_zero(&d, sizeof d); d.num = num; wcopy(d.model, 64, model); wcopy(d.serial, 48, serial); wcopy(d.firmware, 24, fw); d.bus = bus; d.size = size;
    d.logSector = 512; d.physSector = 512; d.seekPenalty = d.trim = d.wcache = d.ncq = d.smartOn = -1; d.partStyle = 1;
    d.life = -1; d.powerOnHours = d.powerCycles = d.unsafeShutdowns = d.mediaErrors = d.errLog = -1; d.realloc = d.pending = d.uncorrectable = d.crcErrors = -1;
    d.perfOk = true;
}
static void fake_hist(StorDisk& d, double rd, double wr, double ph) {
    d.histN = SH_HIST;
    for (int i = 0; i < SH_HIST; i++) {
        double t = i + ph, burst = (i > 38 && i < 47) ? 6.0 : 1.0;
        d.histR[i] = (float)(rd * burst * (0.55 + 0.45 * sin(t * 0.31) * sin(t * 0.07 + 1)) + rd * 0.1);
        d.histW[i] = (float)(wr * (0.5 + 0.5 * sin(t * 0.19 + 2)) * (i % 9 == 0 ? 3 : 1));
        if (d.histR[i] < 0) d.histR[i] = 0; if (d.histW[i] < 0) d.histW[i] = 0;
    }
    d.rdBps = d.histR[SH_HIST - 1]; d.wrBps = d.histW[SH_HIST - 1];
}
static void fake_storage() {
    StorInfo& S_ = g_fakeSt; mem_zero(&S_, sizeof S_); S_.state = SST_OK; S_.seq = 1; S_.diskN = 4;
    const char* EFI = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B", *MSR = "E3C9E316-0B5C-4DB8-817D-F92DF00215AE";
    const char* BASIC = "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7", *REC = "DE94BBA4-06D1-4D40-A16A-BFD50179D6AC";
    {   StorDisk& d = S_.disk[0];
        fake_disk_base(d, 0, L"Samsung SSD 990 PRO 2TB", L"S6Z2NJ0W123456X", L"4B2QJXD7", BUS_NVME, 2000398934016ull);
        d.seekPenalty = 0; d.trim = 1; d.wcache = 1; d.nvmeId = true; d.pciVid = d.pciSsvid = 0x144D; d.nvmeVer = 0x00020000; d.nsCount = 1; d.nvmCap = 2000398934016ull;
        d.wcTempC = 82; d.ccTempC = 85; d.tempWarnC = 82; d.tempCritC = 85; d.pcieGen = 4; d.pcieWidth = 4; d.pcieMaxGen = 4; d.pcieMaxWidth = 4;
        d.healthSrc = SHS_NVME; d.health = SH_GOOD; d.tempOk = true; d.tempC = 44; d.sensN = 2; d.sensC[0] = 44; d.sensC[1] = 57;
        d.life = 98; d.pctUsed = 2; d.spare = 100; d.spareThresh = 10; d.powerOnHours = 3412; d.powerCycles = 1208; d.unsafeShutdowns = 37;
        d.mediaErrors = 0; d.errLog = 12; d.rwOk = true; d.bytesRead = 41216000000000ull; d.bytesWritten = 28704000000000ull;
        fake_part(d, true, EFI, 0, 1048576, 104857600, L"EFI system partition");
        fake_part(d, true, MSR, 0, 105906176, 16777216, L"Microsoft reserved partition");
        fake_part(d, true, BASIC, 0, 122683392, 1999540000000ull, L"Basic data partition");
        fake_part(d, true, REC, 0, 1999662683392ull, 734003200, L"");
        d.part[2].letter = 'C';
        fake_hist(d, 3.2e6, 1.4e6, 0); d.rdIops = 214; d.wrIops = 96; d.activePct = 4; d.respMs = 0.21; }
    {   StorDisk& d = S_.disk[1];
        fake_disk_base(d, 1, L"CT1000MX500SSD1", L"2117E59AD1C2", L"M3CR043", BUS_SATA, 1000204886016ull);
        d.seekPenalty = 0; d.trim = 1; d.wcache = 1; d.ataId = true; d.rpm = 1; d.formFactor = 3; d.sataCur = 3; d.sataMax = 3; d.ataWord222 = 0x11FF; d.ataWord80 = 0x0FF0; d.ncq = 1; d.smartOn = 1;
        d.physSector = 4096; d.healthSrc = SHS_SMART; d.health = SH_GOOD; d.tempOk = true; d.tempC = 36; d.predictOk = true; d.moreAsAdmin = true;
        fake_attr(d, 1, 0x2F, 100, 100, 0, 0); fake_attr(d, 5, 0x32, 100, 100, 0, 0); fake_attr(d, 9, 0x32, 100, 100, 0, 9876);
        fake_attr(d, 12, 0x32, 100, 100, 0, 2312); fake_attr(d, 171, 0x32, 100, 100, 0, 0); fake_attr(d, 172, 0x32, 100, 100, 0, 0);
        fake_attr(d, 173, 0x32, 94, 94, 0, 91); fake_attr(d, 174, 0x32, 100, 100, 0, 112); fake_attr(d, 180, 0x33, 0, 0, 0, 44);
        fake_attr(d, 183, 0x32, 100, 100, 0, 0); fake_attr(d, 184, 0x32, 100, 100, 0, 0); fake_attr(d, 187, 0x32, 100, 100, 0, 0);
        fake_attr(d, 194, 0x22, 64, 47, 0, 0x003500100024ull); fake_attr(d, 196, 0x32, 100, 100, 0, 0); fake_attr(d, 197, 0x32, 100, 100, 0, 0);
        fake_attr(d, 198, 0x30, 100, 100, 0, 0); fake_attr(d, 199, 0x32, 100, 100, 0, 0); fake_attr(d, 202, 0x30, 94, 94, 0, 6);
        fake_attr(d, 206, 0x0E, 100, 100, 0, 0); fake_attr(d, 246, 0x32, 100, 100, 0, 61234567890ull);
        d.life = sp_ata_life(d.attr, d.attrN, &d.lifeAttr); d.lifeEstimate = true;
        d.powerOnHours = 9876; d.powerCycles = 2312; d.realloc = 0; d.pending = 0; d.uncorrectable = 0; d.crcErrors = 0;
        fake_part(d, true, MSR, 0, 17408, 16759808, L"Microsoft reserved partition");
        fake_part(d, true, BASIC, 0, 16777216, 1000186000000ull, L"Basic data partition"); d.part[1].letter = 'D';
        fake_hist(d, 0.4e6, 0.05e6, 9); d.rdIops = 12; d.wrIops = 2; d.activePct = 1; d.respMs = 0.35; }
    {   StorDisk& d = S_.disk[2];
        fake_disk_base(d, 2, L"WDC WD40EZAZ-00SF3B0", L"WD-WX12D80KAZ1E", L"80.00A80", BUS_SATA, 4000787030016ull);
        d.seekPenalty = 1; d.trim = 0; d.wcache = 1; d.ataId = true; d.rpm = 5400; d.formFactor = 2; d.sataCur = 3; d.sataMax = 3; d.ataWord222 = 0x10FF; d.ataWord80 = 0x07F0; d.ncq = 1; d.smartOn = 1;
        d.physSector = 4096; d.healthSrc = SHS_SMART; d.health = SH_CAUTION; wcopy(d.healthWhy, 200, L"8 reallocated sectors"); d.tempOk = true; d.tempC = 38; d.predictOk = true; d.moreAsAdmin = true;
        fake_attr(d, 1, 0x2F, 200, 200, 0, 0); fake_attr(d, 3, 0x27, 176, 175, 0, 6175); fake_attr(d, 4, 0x32, 100, 100, 0, 1840);
        fake_attr(d, 5, 0x33, 200, 200, 0, 8); fake_attr(d, 7, 0x2E, 200, 200, 0, 0); fake_attr(d, 9, 0x32, 66, 66, 0, 25120);
        fake_attr(d, 10, 0x32, 100, 100, 0, 0); fake_attr(d, 12, 0x32, 100, 100, 0, 1795); fake_attr(d, 192, 0x32, 200, 200, 0, 211);
        fake_attr(d, 193, 0x32, 196, 196, 0, 13894); fake_attr(d, 194, 0x22, 112, 99, 0, 38); fake_attr(d, 196, 0x32, 200, 200, 0, 8);
        fake_attr(d, 197, 0x32, 200, 200, 0, 0); fake_attr(d, 198, 0x30, 100, 253, 0, 0); fake_attr(d, 199, 0x32, 200, 200, 0, 0); fake_attr(d, 200, 0x08, 100, 253, 0, 0);
        d.powerOnHours = 25120; d.powerCycles = 1795; d.realloc = 8; d.pending = 0; d.uncorrectable = 0; d.crcErrors = 0;
        fake_part(d, true, MSR, 0, 17408, 134200320, L"Microsoft reserved partition");
        fake_part(d, true, BASIC, 0, 135266304, 4000650000000ull, L"Basic data partition"); d.part[1].letter = 'F';
        fake_hist(d, 0.1e6, 0.6e6, 21); d.rdIops = 3; d.wrIops = 9; d.activePct = 6; d.respMs = 8.4; }
    {   StorDisk& d = S_.disk[3];
        fake_disk_base(d, 3, L"WD Elements 25A2", L"WX72DA9L5636", L"1021", BUS_USB, 2000365289472ull);
        wcopy(d.vendor, 24, L"WD"); d.external = true; d.hotplug = true; d.uas = true; wcopy(d.usbBridge, 16, L"1058:25A2"); d.wcache = 0; d.moreAsAdmin = true;
        d.partStyle = 1; fake_part(d, true, BASIC, 0, 1048576, 2000363192320ull, L"My Passport"); d.part[0].letter = 'E';
        fake_hist(d, 0, 0, 0); for (int i = 0; i < SH_HIST; i++) { d.histR[i] = 0; d.histW[i] = i > 50 ? 3.1e7f : 0; } d.rdBps = 0; d.wrBps = 3.1e7; d.wrIops = 238; d.activePct = 97; d.respMs = 4.1; }
    S_.volN = 4;
    struct { wchar_t l; const wchar_t* label; const wchar_t* fs; u64 total, free; int disk; bool win; } v[4] = {
        {'C', L"", L"NTFS", 1999540000000ull, 1210000000000ull, 0, true}, {'D', L"Games", L"NTFS", 1000186000000ull, 96000000000ull, 1, false},
        {'E', L"WD Elements", L"exFAT", 2000363192320ull, 1420000000000ull, 3, false}, {'F', L"Backup", L"NTFS", 4000650000000ull, 2310000000000ull, 2, false}};
    for (int i = 0; i < 4; i++) { StorVol& o = S_.vol[i]; o.letter = v[i].l; wcopy(o.label, 34, v[i].label); wcopy(o.fs, 16, v[i].fs); o.readable = true;
        o.total = v[i].total; o.free = v[i].free; o.disk[0] = v[i].disk; o.diskN = 1; o.windows = v[i].win; o.diskOff[0] = 0; }
    S_.emptySlots = 1;
}

// ---------------------------------------------------------------- system health (fake readings)
static HealthInfo g_fakeHl;
static const u64 kNow = 11644473600ull + 1793282709ull;   // 2026-10-29 14:05 UTC
void health_poll(bool) {}
bool health_get(HealthInfo& out) { if (out.seq == g_fakeHl.seq) return false; out = g_fakeHl; return true; }
void health_refresh() {}
void health_stop() {}
static int g_fakeLimit = 100;
bool health_cpu_limit(int& pct) { pct = g_fakeLimit; return true; }
bool health_battery_live(HBattery& b) { mem_zero(&b, sizeof b); return false; }
u64 health_now_sec() { return kNow; }
BOOL WINAPI K32GetPerformanceInfo(void* p, DWORD) {
    struct PI { DWORD cb, pad; SIZE_T ct, cl, cp, pt, pa, sc, kt, kp, kn, ps; DWORD h, pr, th; }* x = (PI*)p;
    x->ct = 5400000; x->cl = 9600000; x->ps = 4096; x->h = 112340; x->pr = 231; x->th = 3412; return TRUE;
}
static void fake_ev(int id, int count, u64 agoSec, const wchar_t* detail) {
    HEvent& e = g_fakeHl.ev[id]; e.ok = true; e.count = count; e.lastSec = count ? kNow - agoSec : 0; wcopy(e.detail, 96, detail ? detail : L"");
}
static void fake_health(bool trouble) {
    HealthInfo& h = g_fakeHl; mem_zero(&h, sizeof h);
    h.state = HS_OK; h.seq = trouble ? 2 : 1; h.nowSec = kNow; h.evOk = true; h.readTick = 0;
    for (int i = 0; i < EV_COUNT; i++) h.ev[i].ok = true;
    fake_ev(EV_UPDATE_OK, 7, 3 * 86400 + 600, L"2026-10 Cumulative Update for Windows 11 Version 25H2 for x64-based Systems (KB5066835)");
    fake_ev(EV_APP_CRASH, 3, 2 * 86400, L"Discord.exe"); wcopy(h.topApp, 64, L"Discord.exe"); h.topAppN = 2;
    h.devTotal = 187;
    HBattery& b = h.bat; b.count = 1; wcopy(b.name, 48, L"DELL 0WRDW25"); wcopy(b.maker, 48, L"SMP"); wcopy(b.chem, 24, L"Lithium-ion");
    b.designMWh = 86000; b.fullMWh = 74240; b.nowMWh = 52100; b.cycles = 213; b.mfgYear = 2023; b.mfgMonth = 5; b.mfgDay = 12;
    b.tempOk = true; b.tempC10 = 315; b.powerState = 1 | 4; b.rateOk = true; b.rateMW = 25300; b.voltOk = true; b.voltMV = 12610;
    h.gpuBarN = 1; h.gpuBar[0].ven = G.gpu[0].vendorId; h.gpuBar[0].dev = G.gpu[0].deviceId; h.gpuBar[0].bytes = trouble ? 256ull << 20 : 16ull << 30;
    h.dispN = 1; wcopy(h.disp[0].name, 24, L"DISPLAY1"); h.disp[0].w = 2560; h.disp[0].h = 1440; h.disp[0].curHz = trouble ? 60 : 165; h.disp[0].maxHz = 165; h.disp[0].primary = true;
    HSecurity& s = h.sec; s.ok = true; s.fw = 0; s.av = 0; s.au = 0; s.uac = 0;
    s.avN = 1; wcopy(s.avp[0].name, 64, L"Microsoft Defender Antivirus"); s.avp[0].state = 0; s.avp[0].sig = 1;
    s.fwN = 0;
    if (trouble) {
        fake_ev(EV_BSOD, 2, 5 * 3600, L"VIDEO_TDR_FAILURE (0x116)");
        fake_ev(EV_UNEXPECTED, 3, 5 * 3600, L"after a blue screen, stop code 0x116");
        fake_ev(EV_WHEA_CORR, 14, 26 * 3600, L"from the processor");
        fake_ev(EV_GPU_RESET, 6, 6 * 3600, L"driver nvlddmkm");
        fake_ev(EV_DISK, 1, 9 * 86400, L"read or write had to be retried");
        fake_ev(EV_UPDATE_FAIL, 1, 4 * 86400, L"2026-10 .NET Framework 3.5 and 4.8.1 for Windows 11 (KB5066131)");
        h.devProblems = 2; h.devN = 2;
        wcopy(h.dev[0].name, 80, L"PCI Simple Communications Controller"); wcopy(h.dev[0].cls, 32, L"Other devices"); h.dev[0].code = 28;
        wcopy(h.dev[1].name, 80, L"Realtek USB GbE Family Controller"); wcopy(h.dev[1].cls, 32, L"Net"); h.dev[1].code = 43;
        h.rebootUpdates = true; b.fullMWh = 49900; b.cycles = 811; b.powerState = 2; b.rateMW = -14200; b.nowMWh = 21800;
        s.avp[0].sig = 0;
    }
}

// ---------------------------------------------------------------- network (fake adapters)
static NetInfo g_fakeNet;
void net_poll(int) {}
bool net_get(NetInfo& out) { if (out.seq == g_fakeNet.seq) return false; out = g_fakeNet; return true; }
void net_refresh() {}
void net_stop() {}
static void fake_ip(NetAdapter& a, const wchar_t* addr, bool v6, int prefix, int kind, int origin, int suffix, u32 valid, const u8* raw = 0) {
    NetIp& p = a.ip[a.ipN++]; wcopy(p.addr, 46, addr); p.v6 = v6; p.prefix = prefix; p.kind = kind; p.origin = origin; p.suffix = suffix; p.dad = 4; p.validSec = valid; p.prefSec = valid;
    if (raw) for (int i = 0; i < 4; i++) p.raw[i] = raw[i];
}
static void fake_adv(NetAdapter& a, const wchar_t* n, const wchar_t* v) { NetAdv& x = a.adv[a.advN++]; wcopy(x.name, 40, n); wcopy(x.value, 40, v); }
static void fake_net_hist(NetAdapter& a, double baseR, double baseT, int burstAt) {
    a.histN = NH_HIST; a.rateOk = true;
    for (int i = 0; i < NH_HIST; i++) {
        double w = 0.6 + 0.4 * ((i * 37) % 11) / 10.0;
        double r = baseR * w, t = baseT * (0.5 + 0.5 * ((i * 53) % 7) / 6.0);
        if (burstAt >= 0 && i >= burstAt && i < burstAt + 14) { r = baseR * 40 * (1.0 - (i - burstAt) / 20.0); t = baseT * 6; }
        a.histR[i] = (float)r; a.histT[i] = (float)t;
    }
    a.rxBps = a.histR[NH_HIST - 1]; a.txBps = a.histT[NH_HIST - 1];
}
static void fake_network(int variant) {   // 0 normal, 1 location denied, 2 Ethernet plugged in
    NetInfo& N = g_fakeNet; mem_zero(&N, sizeof N);
    N.state = NS_OK; N.seq = 10 + variant; N.wlanApi = true;
    static const u8 lan[4] = {192, 168, 1, 23}, hv[4] = {172, 27, 144, 1}, eth[4] = {192, 168, 1, 40};
    {   NetAdapter& a = N.a[N.n++];
        a.luid = 0x47000000001ull; a.ifIndex = 17; wcopy(a.alias, 64, L"Wi-Fi"); wcopy(a.desc, 96, L"Intel(R) Wi-Fi 6E AX211 160MHz");
        wcopy(a.guidStr, 40, L"{6B29FC40-CA47-1067-B31D-00DD010662DA}");
        a.ifType = 71; a.medium = 9; a.hardware = true; a.connectorPresent = true; a.oper = 1; a.admin = 1; a.media = 1;
        u8 m[6] = {0x7A, 0x31, 0xC4, 0x0B, 0x9E, 0x12}, pm[6] = {0xA4, 0x5E, 0x60, 0x0B, 0xC1, 0x7F};
        for (int i = 0; i < 6; i++) { a.mac[i] = m[i]; a.permMac[i] = pm[i]; } a.macLen = a.permMacLen = 6;
        a.mtu = 1500; a.txSpeed = 1729000000ull; a.rxSpeed = 2401000000ull;
        a.dhcp = a.ipv4On = a.ipv6On = true; a.ipv4Metric = 35; a.ipv6Metric = 35;
        fake_ip(a, L"192.168.1.23", false, 24, NK_V4, 3, 3, 79200, lan);
        fake_ip(a, L"2600:1700:5a10:7e20:9c1d:44ab:13f0:8a21", true, 64, NK_V6_GLOBAL, 4, 4, 86400 * 14);
        fake_ip(a, L"2600:1700:5a10:7e20:4d8e:2c19:aa07:5b3e", true, 64, NK_V6_TEMP, 4, 5, 86400 * 6);
        fake_ip(a, L"fe80::9c1d:44ab:13f0:8a21", true, 64, NK_V6_LINK, 2, 4, 0xFFFFFFFFu);
        wcopy(a.gw[0], 46, L"192.168.1.1"); wcopy(a.gw[1], 46, L"fe80::1"); a.gwN = 2; a.gw4Ok = true;
        wcopy(a.dns[0], 46, L"192.168.1.1"); wcopy(a.dns[1], 46, L"2600:1700:5a10:7e20::1"); a.dnsN = 2;
        wcopy(a.dhcpServer, 46, L"192.168.1.1"); wcopy(a.dnsSuffix, 64, L"attlocal.net");
        a.nlmOk = true; wcopy(a.netName, 64, L"Hartley-5G"); a.category = 1; a.connectivity = NLM_V4_INTERNET | NLM_V6_INTERNET;
        a.inOctets = 48213990112ull; a.outOctets = 3920110321ull; a.inUcast = 41203311; a.inNUcast = 120443; a.outUcast = 18100223; a.outNUcast = 9932;
        a.inDiscards = 12; a.inErrors = 0; a.outDiscards = 0; a.outErrors = 0;
        fake_net_hist(a, 52000, 9000, 31);
        a.pingTried = a.pingOk = true; a.pingSent = 40; a.pingLost = 1;
        short ph[NP_HIST] = {3, 4, 3, 5, 3, 3, 12, 4, 3, 3, -1, 4, 3, 3, 5, 3, 4, 3, 3, 4}; for (int i = 0; i < NP_HIST; i++) a.pingHist[i] = ph[i]; a.pingHistN = NP_HIST; a.pingMs = 4;
        a.wifi = true; a.wlanConn = true; wcopy(a.ssid, 34, L"Hartley-5G"); wcopy(a.profile, 64, L"Hartley-5G");
        u8 b[6] = {0x9C, 0x53, 0x22, 0x10, 0x2A, 0x31}; for (int i = 0; i < 6; i++) a.bssid[i] = b[i]; a.bssidOk = true;
        a.phy = 10; a.signal = 88; a.rssi = -52; a.rssiOk = true; a.auth = 9; a.cipher = 4; a.rxKbps = 2401900; a.txKbps = 1729000; a.channel = 37; a.freqKHz = 6135000;
        a.drvTried = a.drvOk = true; wcopy(a.drvDesc, 96, L"Intel(R) Wi-Fi 6E AX211 160MHz"); wcopy(a.drvVersion, 32, L"23.110.0.5"); wcopy(a.drvDate, 16, L"2026-08-14");
        wcopy(a.drvProvider, 48, L"Intel"); wcopy(a.deviceId, 80, L"pci\\ven_8086&dev_51f0&subsys_00948086");
        fake_adv(a, L"802.11a/b/g Wireless Mode", L"Dual Band 802.11a/b/g"); fake_adv(a, L"802.11n/ac/ax Wireless Mode", L"802.11ax");
        fake_adv(a, L"ARP offload for WoWLAN", L"Enabled"); fake_adv(a, L"Channel Width for 2.4GHz", L"Auto"); fake_adv(a, L"Channel Width for 5GHz", L"Auto");
        fake_adv(a, L"Fat Channel Intolerant", L"Disabled"); fake_adv(a, L"GTK rekeying for WoWLAN", L"Enabled"); fake_adv(a, L"MIMO Power Save Mode", L"Auto SMPS");
        fake_adv(a, L"Mixed Mode Protection", L"RTS/CTS Enabled"); fake_adv(a, L"NS offload for WoWLAN", L"Enabled"); fake_adv(a, L"Packet Coalescing", L"Enabled");
        fake_adv(a, L"Preferred Band", L"3. Prefer 6GHz band"); fake_adv(a, L"Roaming Aggressiveness", L"3. Medium"); fake_adv(a, L"Sleep on WoWLAN Disconnect", L"Disabled");
        fake_adv(a, L"Throughput Booster", L"Disabled"); fake_adv(a, L"Transmit Power", L"5. Highest"); fake_adv(a, L"U-APSD support", L"Disabled");
        fake_adv(a, L"Wake on Magic Packet", L"Enabled"); fake_adv(a, L"Wake on Pattern Match", L"Enabled");
        if (variant == 1) {
            a.wlanDenied = true; a.ssid[0] = a.profile[0] = 0; a.bssidOk = false; a.phy = a.auth = a.cipher = 0; a.rxKbps = a.txKbps = 0; a.freqKHz = 0; a.netName[0] = 0;
            wcopy(a.netName, 64, L"Hartley-5G");
        }
        if (variant == 2) { a.oper = 2; a.media = 2; a.wlanConn = false; a.signal = 0; a.nlmOk = false; a.ipN = 1; a.ip[0] = a.ip[3]; a.gwN = 0; a.gw4Ok = false; a.dnsN = 0; a.dhcpServer[0] = 0; a.pingTried = false; a.histN = 0; a.rateOk = false; }
    }
    {   NetAdapter& a = N.a[N.n++];
        a.luid = 0x6000000002ull; a.ifIndex = 9; wcopy(a.alias, 64, L"Ethernet"); wcopy(a.desc, 96, L"Realtek Gaming 2.5GbE Family Controller");
        wcopy(a.guidStr, 40, L"{A1C4E2D0-31F7-4B8A-9E56-0C2D7F1B9A40}");
        a.ifType = 6; a.medium = 14; a.hardware = true; a.oper = 2; a.admin = 1; a.media = 2;
        u8 m[6] = {0x04, 0x7C, 0x16, 0x8A, 0x22, 0x5D}; for (int i = 0; i < 6; i++) a.mac[i] = a.permMac[i] = m[i]; a.macLen = a.permMacLen = 6;
        a.mtu = 1500; a.dhcp = a.ipv4On = a.ipv6On = true; a.ipv4Metric = 25; a.ipv6Metric = 25;
        fake_ip(a, L"fe80::5d1e:2b77:91c3:aa04", true, 64, NK_V6_LINK, 2, 4, 0xFFFFFFFFu);
        a.drvTried = a.drvOk = true; wcopy(a.drvDesc, 96, L"Realtek Gaming 2.5GbE Family Controller"); wcopy(a.drvVersion, 32, L"1125.21.903.2026"); wcopy(a.drvDate, 16, L"2026-09-03");
        wcopy(a.drvProvider, 48, L"Realtek"); wcopy(a.deviceId, 80, L"pci\\ven_10ec&dev_8125&subsys_86771043");
        fake_adv(a, L"Energy-Efficient Ethernet", L"Enabled"); fake_adv(a, L"Flow Control", L"Rx & Tx Enabled"); fake_adv(a, L"Interrupt Moderation", L"Enabled");
        fake_adv(a, L"Jumbo Frame", L"Disabled"); fake_adv(a, L"Receive Side Scaling", L"Enabled"); fake_adv(a, L"Speed & Duplex", L"Auto Negotiation");
        fake_adv(a, L"Network Address", L"Not set"); fake_adv(a, L"Wake on Magic Packet", L"Enabled");
        if (variant == 2) {
            a.oper = 1; a.media = 1; a.txSpeed = a.rxSpeed = 2500000000ull; a.ipN = 0;
            fake_ip(a, L"192.168.1.40", false, 24, NK_V4, 3, 3, 86000, eth);
            fake_ip(a, L"fe80::5d1e:2b77:91c3:aa04", true, 64, NK_V6_LINK, 2, 4, 0xFFFFFFFFu);
            wcopy(a.gw[0], 46, L"192.168.1.1"); a.gwN = 1; a.gw4Ok = true; wcopy(a.dns[0], 46, L"1.1.1.1"); wcopy(a.dns[1], 46, L"9.9.9.9"); a.dnsN = 2;
            wcopy(a.dhcpServer, 46, L"192.168.1.1"); wcopy(a.dnsSuffix, 64, L"attlocal.net");
            a.nlmOk = true; wcopy(a.netName, 64, L"Network 2"); a.category = 1; a.connectivity = NLM_V4_INTERNET | NLM_V6_LOCAL;
            a.inOctets = 912003321004ull; a.outOctets = 40112009311ull; a.inUcast = 701203311; a.inNUcast = 2120443; a.outUcast = 310100223; a.outNUcast = 19932;
            a.inErrors = 1904211; a.inDiscards = 3311; a.outErrors = 0;
            fake_net_hist(a, 1.2e6, 60000, 20);
            a.pingTried = a.pingOk = true; short ph[NP_HIST] = {1, 0, 1, 1, 0, 1, 2, 1, 0, 1, 1, 1, 0, 1, 1, 0, 1, 1, 1, 0}; for (int i = 0; i < NP_HIST; i++) a.pingHist[i] = ph[i]; a.pingHistN = NP_HIST;
        }
    }
    {   NetAdapter& a = N.a[N.n++];
        a.luid = 0x6000000003ull; a.ifIndex = 31; wcopy(a.alias, 64, L"vEthernet (Default Switch)"); wcopy(a.desc, 96, L"Hyper-V Virtual Ethernet Adapter");
        wcopy(a.guidStr, 40, L"{3F2E0B11-7C4D-4E2A-8B19-5D6C7E8F9012}");
        a.ifType = 6; a.medium = 0; a.hardware = false; a.oper = 1; a.admin = 1; a.media = 1;
        u8 m[6] = {0x00, 0x15, 0x5D, 0x01, 0x8C, 0x02}; for (int i = 0; i < 6; i++) a.mac[i] = a.permMac[i] = m[i]; a.macLen = a.permMacLen = 6;
        a.mtu = 1500; a.txSpeed = a.rxSpeed = 10000000000ull; a.ipv4On = a.ipv6On = true; a.ipv4Metric = 5000; a.ipv6Metric = 5000;
        fake_ip(a, L"172.27.144.1", false, 20, NK_V4, 1, 1, 0xFFFFFFFFu, hv);
        fake_ip(a, L"fe80::8d2c:4a1b:77e0:1f3d", true, 64, NK_V6_LINK, 2, 4, 0xFFFFFFFFu);
        a.nlmOk = true; a.netName[0] = 0; wcopy(a.netName, 64, L"Unidentified network"); a.category = 0; a.connectivity = NLM_V4_NOTRAFFIC | NLM_V6_NOTRAFFIC;
        a.inOctets = 1203312; a.outOctets = 2041120; a.rateOk = true; a.histN = 0;
        a.drvTried = a.drvOk = true; wcopy(a.drvDesc, 96, L"Hyper-V Virtual Ethernet Adapter"); wcopy(a.drvVersion, 32, L"10.0.26100.1"); wcopy(a.drvDate, 16, L"2006-06-21");
        wcopy(a.drvProvider, 48, L"Microsoft"); wcopy(a.deviceId, 80, L"vms_mp");
    }
    {   NetAdapter& a = N.a[N.n++];
        a.luid = 0x47000000004ull; a.ifIndex = 12; wcopy(a.alias, 64, L"Bluetooth Network Connection"); wcopy(a.desc, 96, L"Bluetooth Device (Personal Area Network)");
        a.ifType = 6; a.medium = 10; a.hardware = true; a.oper = 2; a.admin = 1; a.media = 2; a.mtu = 1500; a.dhcp = a.ipv4On = true;
        u8 m[6] = {0xA4, 0x5E, 0x60, 0x0B, 0xC1, 0x83}; for (int i = 0; i < 6; i++) a.mac[i] = a.permMac[i] = m[i]; a.macLen = a.permMacLen = 6;
        a.drvTried = true;
    }
    {   NetAdapter& a = N.a[N.n++];
        a.luid = 0x47000000005ull; a.ifIndex = 44; wcopy(a.alias, 64, L"Tailscale"); wcopy(a.desc, 96, L"Tailscale Tunnel");
        a.ifType = 53; a.hardware = false; a.oper = 1; a.admin = 1; a.media = 1; a.mtu = 1280; a.txSpeed = a.rxSpeed = 100000000000ull; a.ipv4On = a.ipv6On = true;
        static const u8 ts[4] = {100, 101, 102, 103};
        fake_ip(a, L"100.101.102.103", false, 32, NK_V4, 1, 1, 0xFFFFFFFFu, ts);
        fake_ip(a, L"fd7a:115c:a1e0::e801:6667", true, 128, NK_V6_ULA, 1, 1, 0xFFFFFFFFu);
        a.nlmOk = true; wcopy(a.netName, 64, L"Tailscale"); a.category = 0; a.connectivity = NLM_V4_SUBNET | NLM_V6_SUBNET;
        a.drvTried = true;
    }
    // the worker's order: connected, physical, kind, name
    for (int i = 1; i < N.n; i++) for (int j = i; j > 0 && nf_before(N.a[j], N.a[j - 1]); j--) { NetAdapter t = N.a[j]; N.a[j] = N.a[j - 1]; N.a[j - 1] = t; }
}

// ---------------------------------------------------------------- taskbar stats (the strip itself is drawn in its own shots)
static bool g_tbRunning;
void taskbar_start(HWND, UINT, u32) { g_tbRunning = true; }
void taskbar_stop() { g_tbRunning = false; }
bool taskbar_running() { return g_tbRunning; }
void taskbar_set_sections(u32) {}
void taskbar_feed(const TbFeed&) {}
void taskbar_set_style(const TbStyle&) {}
void taskbar_status(TbStatus& s) { memset(&s, 0, sizeof s); s.state = g_tbRunning ? TBS_INSIDE : TBS_OFF; s.win11 = true; }
bool tb_cpu_load(float& p) { p = 23; return true; }
bool tb_disk_active(float& p) { p = 7; return true; }
bool tb_net_rates(double& d, double& u) { d = 387000; u = 205000; return true; }
// ---------------------------------------------------------------- remote monitoring and alerts (no network in the preview)
static RemoteStatus g_rs; static bool g_rmRunning;
void remote_start(const char*) { g_rmRunning = true; }
void remote_stop() { g_rmRunning = false; }
void remote_set_discover(bool, bool) {}
int remote_peers(RemotePeer*, int) { return 0; }
void remote_set_key(const char*) {}
bool remote_running() { return g_rmRunning; }
bool remote_fps_wanted() { return false; }
void lap_init(bool, int, bool) {}
static LapView g_lapView;
void lap_view(LapView& v) { v = g_lapView; }
int lap_set_mode(int) { return 0; }
int lap_set_charge(int) { return 0; }
void lap_set_auto(bool) {}
void lap_watch(bool) {}
bool lap_is_laptop() { return false; }
void lap_stop() {}
void remote_pin(char* o) { o[0]='4'; o[1]='8'; o[2]='2'; o[3]='7'; o[4]=0; }
void remote_new_pin() {}
void fps_remote(bool) {}
bool fps_frametimes(float*, int, int* n, unsigned long long* seq, float* fps) { *n = 0; *seq = 0; *fps = 0; return false; }
bool fps_frametimes_pid(float*, int, int* n, unsigned long long* seq, float* fps, unsigned* pid) { *n = 0; *seq = 0; *fps = 0; *pid = 0; return false; }
int frame_file_load(FrameRec*, int) { return 0; } bool frame_file_append(const FrameRec&) { return true; } void frame_file_clear() {} void frame_proc_name(unsigned, char* o, int) { o[0] = 0; }
bool proc_top(ProcList& l, bool) { l.ok = false; l.nCpu = l.nMem = 0; return false; }
void full_set_home(const wchar_t*) {}
void fg_parent_update(const wchar_t*, unsigned) {}
unsigned fg_parent_restored() { return 0; }
void fg_parent_close() {}
int fg_child_main(unsigned, void (*)(unsigned), unsigned) { return 0; }
bool fg_origin(wchar_t*, int) { return false; }
int fg_hop_main() { return 0; }
BOOL WINAPI PeekMessageW(MSG*, HWND, UINT, UINT, UINT) { return 0; }
int proc_act(int, u32, u64) { return 0; }
void proc_release_all() {}
bool audio_state(AudioState& a) { a.ok = false; return false; }
bool audio_set(int, int) { return false; }
void remote_feed(const LiveSnap&) {}
bool remote_take_fan(FanCmd&) { return false; }
bool remote_take_act(ActCmd&) { return false; }
// ---- game streaming (fake): what the page shows with and without a session
static PlayStatus g_ps; static PlayChat g_pchat[4]; static int g_pchatN; static GsProbe g_probeFake = {2, {true, true, true}, {L"NVIDIA H.264 Encoder MFT", L"NVIDIA HEVC Encoder MFT", L"NVIDIA AV1 Encoder MFT"}, false};
void gs_probe(GsProbe& o) { o = g_probeFake; }
void remote_play_status(PlayStatus& s) { s = g_ps; }
void remote_play_stop() { g_ps.active = false; }
int remote_play_take_profile() { return -1; }
static PlayHostStatus g_phs; static int g_wakeSt = PHW_ARMED;
void playhost_tick(bool, int, int, int, bool, bool) {}
void playhost_status(PlayHostStatus& s) { s = g_phs; }
void playhost_stop() {}
void playhost_restore(const wchar_t*) {}
void playhost_wake_check(const wchar_t*) {}
void playhost_wake_arm(const wchar_t*) {}
int playhost_wake_state(wchar_t* m, int cap) { if (m && cap) m[0] = 0; return g_wakeSt; }
void remote_play_chat(const wchar_t*) {}
int remote_play_chat_lines(PlayChat* out, int cap) { int n = g_pchatN < cap ? g_pchatN : cap; for (int i = 0; i < n; i++) out[i] = g_pchat[i]; return n; }
void remote_status(RemoteStatus& s) { s = g_rs; if (!g_rmRunning) s.state = RS_OFF; }
bool sys_random(void* out, int n) { for (int i = 0; i < n; i++) ((u8*)out)[i] = (u8)(i * 73 + 41); return true; }
static PushResult g_push[PT_N];
void alerts_push(const char*, const wchar_t*, int, const wchar_t*, const wchar_t*) {}
void alerts_push_result(int w, PushResult& r) { r = g_push[w]; }
void alerts_crash_check() {}
bool alerts_crash_get(u64&, u64&, int&, wchar_t*, int) { return false; }
void alerts_stop() {}
int tray_notify(void*, unsigned, void*, bool, const wchar_t*, const wchar_t*, int) { return 0; }
// ---------------------------------------------------------------- game overlay: drawn with stb_truetype and the real fonts
#include "../overlay/stb_raster.h"
static OverlayStatus g_ovs; static int g_fpsState = FPSS_OFF;
void overlay_apply(const OvSettings&) {}
void overlay_feed(const OvFeed&) {}
void overlay_status(OverlayStatus& s) { s = g_ovs; }
void overlay_stop() {}
bool overlay_preview(const OvSettings& s, const OvFeed& f, float scale, OvImage& im, OvLayout& L) {
    OvRaster r = {0, s_select, s_width, s_metrics, s_mask};
    return ov_render(s, f, r, scale, im, L);
}
void overlay_blit(void*, const OvImage& im, int x, int y) {   // the picture itself, premultiplied RGBA in hex
    fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"px\":\"", x, y, im.w, im.h);
    for (int i = 0; i < im.w * im.h; i++) { u32 p = im.px[i]; fprintf(OUT, "%02x%02x%02x%02x", (p >> 16) & 255, (p >> 8) & 255, p & 255, p >> 24); }
    fprintf(OUT, "\"}\n");
}
void overlay_blit_scaled(void*, const OvImage& im, int x, int y, int w, int h) {
    fprintf(OUT, "{\"op\":\"image\",\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"dw\":%d,\"dh\":%d,\"px\":\"", x, y, im.w, im.h, w, h);
    for (int i = 0; i < im.w * im.h; i++) { u32 p = im.px[i]; fprintf(OUT, "%02x%02x%02x%02x", (p >> 16) & 255, (p >> 8) & 255, p & 255, p >> 24); }
    fprintf(OUT, "\"}\n");
}
void overlay_fonts_load() {}
int fps_state(unsigned* e) { if (e) *e = 0; return g_fpsState; }
void fps_stop() {}
unsigned fps_events() { return 0; }
HMENU WINAPI CreatePopupMenu(void) { return 0; }
int WINAPI GetSystemMetrics(int i) { return i == 0 ? 2560 : i == 1 ? 1440 : 0; }
BOOL WINAPI AppendMenuW(HMENU, UINT, UINT_PTR, LPCWSTR) { return 1; }
BOOL WINAPI TrackPopupMenu(HMENU, UINT, int, int, int, HWND, const RECT*) { return 0; }
BOOL WINAPI DestroyMenu(HMENU) { return 1; }
BOOL WINAPI PostMessageW(HWND, UINT, WPARAM, LPARAM) { return 1; }
UINT WINAPI RegisterWindowMessageW(LPCWSTR) { return 0xC100; }
BOOL WINAPI ChangeWindowMessageFilterEx(HWND, UINT, DWORD, void*) { return 1; }
static FunnelStatus g_fs;
void funnel_set(bool, int) {}
void funnel_retry() {}
void funnel_status(FunnelStatus& s) { s = g_fs; }
void funnel_shutdown() {}
BOOL WINAPI OpenClipboard(HWND) { return 0; }
BOOL WINAPI CloseClipboard(void) { return 1; }
BOOL WINAPI EmptyClipboard(void) { return 1; }
HANDLE WINAPI SetClipboardData(UINT, HANDLE) { return 0; }
HANDLE WINAPI GetClipboardData(UINT) { return 0; }
HGLOBAL WINAPI GlobalAlloc(UINT, SIZE_T) { return 0; }
void* WINAPI GlobalLock(HGLOBAL) { return 0; }
BOOL WINAPI GlobalUnlock(HGLOBAL) { return 1; }
DWORD WINAPI GetWindowThreadProcessId(HWND, DWORD* p) { if (p) *p = 0; return 0; }
HGLOBAL WINAPI GlobalFree(HGLOBAL) { return 0; }
BOOL WINAPI GetComputerNameW(LPWSTR b, DWORD* n) { wcopy(b, (int)*n, L"GAMING-PC"); return 1; }
BOOL WINAPI GetDiskFreeSpaceExW(LPCWSTR, ULONGLONG* a, ULONGLONG* t, ULONGLONG* f) { *a = *f = 412000000000ull; *t = 1000000000000ull; return 1; }
UINT WINAPI GetSystemWindowsDirectoryW(LPWSTR b, UINT) { wcopy(b, 16, L"C:\\Windows"); return 10; }
void WINAPI GetSystemTimeAsFileTime(void* p) { u64 t = (u64)kNow * 10000000ull; memcpy(p, &t, 8); }
BOOL WINAPI FileTimeToLocalFileTime(const void* a, void* b) { memcpy(b, a, 8); return 1; }
BOOL WINAPI FileTimeToSystemTime(const void* p, SYSTEMTIME* st) {   // enough for "Wed 22:41"
    u64 t; memcpy(&t, p, 8); u64 sec = t / 10000000ull, days = sec / 86400;
    memset(st, 0, sizeof *st); st->wDayOfWeek = (WORD)((days + 1) % 7); st->wHour = (WORD)(sec / 3600 % 24); st->wMinute = (WORD)(sec / 60 % 60);
    return 1;
}
BOOL WINAPI SetProcessWorkingSetSize(HANDLE, SIZE_T, SIZE_T) { return 1; }
BOOL WINAPI IsIconic(HWND) { return 0; }
HANDLE WINAPI GetCurrentProcess(void) { return (HANDLE)-1; }
static int g_pm = 1;
int cpu_power_mode_get() { return g_pm; }
int cpu_power_mode_set(int m) { g_pm = m; return 0; }
void nvml_close() {}
void hw_release_scratch() {}


// ---------------------------------------------------------------- taskbar stats strip on a mock taskbar
#include "../../src/tbdraw.h"
static void strip_hist(TbHist& h, float base, float amp, float k, int burstAt, float burst) {
    h.n = 0;
    for (int i = 0; i < 90; i++) {
        float v = base + amp * (0.55f * sinf(i * k) + 0.3f * sinf(i * k * 2.7f + 1.3f) + 0.15f * sinf(i * 0.9f + 0.4f));
        if (burstAt >= 0 && i >= burstAt && i < burstAt + 9) v += burst * (1.0f - (i - burstAt) / 12.0f);
        tb_push(h, v < 0 ? 0 : v);
    }
}
static void strip_shot(const char* outDir, const char* name, bool light, float sc, u32 mask, bool hot) {
    int H = iround(48 * sc), W = iround(980 * sc);
    char path[512]; snprintf(path, sizeof path, "%s/%s.jsonl", outDir, name);
    OUT = fopen(path, "w");
    fprintf(OUT, "{\"op\":\"size\",\"w\":%d,\"h\":%d}\n", W, H);
    HDC dc = (HDC)16;
    // the taskbar, with a mock notification area and clock on the right
    SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, light ? RGB(238, 238, 240) : RGB(28, 28, 30));
    RECT all = {0, 0, W, H}; FillRect(dc, &all, 0);
    SetDCBrushColor(dc, light ? RGB(222, 222, 226) : RGB(44, 44, 46));
    RECT edge = {0, 0, W, 1}; FillRect(dc, &edge, 0);
    COLORREF ink = light ? RGB(24, 24, 26) : RGB(240, 240, 240);
    int trayW = iround(205 * sc), tx = W - trayW;
    LOGFONTW clf; memset(&clf, 0, sizeof clf); clf.lfHeight = -iround(12 * sc); clf.lfWeight = FW_NORMAL; wcopy(clf.lfFaceName, 32, L"Segoe UI");
    HFONT clk = CreateFontIndirectW(&clf);   // Windows' own clock, not the strip's font
    SelectObject(dc, clk); SetTextColor(dc, ink); SetBkMode(dc, TRANSPARENT);
    RECT c1 = {W - iround(96 * sc), iround(5 * sc), W - iround(10 * sc), iround(24 * sc)}; DrawTextW(dc, L"1:13 PM", -1, &c1, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    RECT c2 = {W - iround(96 * sc), iround(24 * sc), W - iround(10 * sc), iround(43 * sc)}; DrawTextW(dc, L"10/29/2026", -1, &c2, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    HPEN pen = CreatePen(PS_SOLID, imax(1, iround(1.3f * sc)), ink); SelectObject(dc, pen);
    int cy = H / 2, ax = tx + iround(14 * sc);
    POINT chev[3] = {{ax - iround(4 * sc), cy + iround(2 * sc)}, {ax, cy - iround(2 * sc)}, {ax + iround(4 * sc), cy + iround(2 * sc)}}; Polyline(dc, chev, 3);
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    for (int k = 0; k < 2; k++) { int ix = tx + iround((40 + 28 * k) * sc); RECT ic = {ix, cy - iround(6 * sc), ix + iround(14 * sc), cy + iround(6 * sc)}; (void)ic;
        POINT p[4] = {{ix, cy + iround(5 * sc)}, {ix + iround(7 * sc), cy - iround(6 * sc)}, {ix + iround(14 * sc), cy + iround(5 * sc)}, {ix, cy + iround(5 * sc)}}; Polyline(dc, p, 4); }
    // the strip
    TbTheme th = tb_theme(light);
    int h = iround(40 * sc);
    TbMetrics m = tb_metrics(h, sc);
    TbFonts f = {0, 0, 0}; tb_fonts_make(f, m);
    int sw = 0, nw = 0; tb_widths(dc, f, m, sw, nw);
    TbLayout L; tb_layout(L, mask, h, sw, nw, iround(4 * sc), iround(5 * sc));
    TbFeed fd; memset(&fd, 0, sizeof fd);
    fd.avail = TB_ALL; fd.fresh = mask; fd.cpuWarn = 90; fd.gpuWarn = 85;
    static TbHist hh[TB_N], up;
    strip_hist(hh[TB_CPU], hot ? 78 : 22, hot ? 16 : 14, 0.37f, 40, 30);
    strip_hist(hh[TB_CPUTEMP], hot ? 93 : 58, 4, 0.11f, 40, 10);
    strip_hist(hh[TB_RAM], 41, 1.2f, 0.05f, -1, 0);
    strip_hist(hh[TB_GPU], hot ? 96 : 18, hot ? 3 : 12, 0.29f, 55, 45);
    strip_hist(hh[TB_GPUTEMP], hot ? 84 : 52, 3, 0.09f, 55, 8);
    strip_hist(hh[TB_DISK], 4, 4, 0.8f, 62, 60);
    strip_hist(hh[TB_NET], 90000, 70000, 0.45f, 70, 1600000);
    strip_hist(up, 60000, 40000, 0.6f, 70, 300000);
    for (int k = 0; k < TB_NET; k++) fd.v[k] = hh[k].v[hh[k].n - 1];
    fd.down = 387000; fd.up = 205000;
    if (hot) { fd.v[TB_CPUTEMP] = 97; fd.v[TB_GPUTEMP] = 86; fd.v[TB_RAM] = 92; }
    int x = tx - L.width - iround(8 * sc), y = (H - h) / 2;
    TbDraw d = {&L, &m, &f, &th, &fd, hh, &up, sc};
    tb_draw(dc, d, x, y);
    fclose(OUT);
}
// ---------------------------------------------------------------- driver

// Fake Silicon Lottery results for the preview shots.
static void fake_bin(int n, bool intel, bool withVid) {
    BinState& s = G.bin; mem_zero(&s, sizeof s);
    G.cpu.isIntel = intel; G.cpu.coreCount = n; G.cpu.hybrid = false;
    for (int i = 0; i < n; i++) { G.cpu.core[i].lpCount = 1; G.cpu.core[i].lp[0] = i; G.cpu.core[i].effClass = 0; }
    static const double mhz[12] = {5425, 5550, 5500, 5375, 5600, 5450, 5525, 5350, 5475, 5575, 5400, 5500};
    static const double vid[12] = {1.31, 1.27, 1.29, 1.33, 1.24, 1.30, 1.28, 1.34, 1.30, 1.26, 1.32, 1.29};
    for (int i = 0; i < n; i++) {
        BinCore& c = s.res[i]; c.valid = true; c.sustMHz = mhz[i % 12]; c.peakMHz = c.sustMHz + 25; c.allMHz = c.sustMHz - 450 - (i % 3) * 25; c.peakTemp = 62 + i;
        if (withVid) { c.vid = vid[i % 12]; c.nPts = 4; for (int k = 0; k < 4; k++) { c.pts[k].mhz = c.sustMHz - 600 + k * 200 + (k == 3 ? 0 : 0); c.pts[k].volts = c.vid - 0.22 + k * 0.07 + (k == 3 ? 0.01 : 0); } }
    }
    s.plan = bin_plan(n); s.sum = bin_score(s.res, n); s.resN = n; s.have = true;
    WB w(s.msg, 400); w.s(L"Finished."); s.msgKind = 2;
}

int main(int argc, char** argv) {
    G.mouseX = G.mouseY = -1;
    if (getenv("ORB_BENCH")) {   // the orb's per-frame cost on one core: it must stay small enough for 60 fps inside the 1% CPU budget
        static Orb o; orb_init(o, 232, 168, 54, 8, false);
        timespec a, b; clock_gettime(CLOCK_MONOTONIC, &a); for (int i = 0; i < 600; i++) orb_render(o, i / 60.0, false); clock_gettime(CLOCK_MONOTONIC, &b);
        double ms = ((b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6) / 600; printf("orb_render: %.3f ms per frame, %.2f%% of one core at 60 fps\n", ms, ms * 60 / 10); return ms < 0.9 ? 0 : 1;
    }
    const char* outDir = argc > 1 ? argv[1] : ".";
    double scale = argc > 2 ? atof(argv[2]) : 1.0;
    os_collect(G.os); cpu_collect(G.cpu); board_collect(G.board); G.gpuN = gpu_collect(G.gpu, MAX_GPUS); mem_sample(G.mem);
    th_reset(G.th); G.tempRange = 1; G.mouseX = G.mouseY = -1;
    for (int i = 0; i < G.gpuN; i++) { G.fanLastSet[i] = -1; G.fanSt[i].applied = -1; gpu_sample(G.gpu[i], G.gl[i], GL_ALL);
        G.aPow[i] = G.dPow[i] = G.gl[i].powerLimitMW; }
    G.fanPt = -1; G.interval = 1; G.critC = 85;
    cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow; G.driverMode = 1;
    for (int i = 0; i < G.gpuN; i++) { FanSettings& s = G.fanSet[i]; curve_preset(s.curve, 1, 30); s.mode = FAN_AUTO; s.fixedPct = 60; s.hysteresisC = 3; s.downStep = 5; G.fanDraft[i] = s; }
    set_dpi((int)(96 * scale));
    fake_storage();
    fake_health(false);
    fake_network(0);
    struct Shot { const char* name; int tab; int h; void (*setup)(); };
    static Shot shots[] = {
        {"cpu", T_CPU, 800, 0}, {"cpu_tall", T_CPU, 1050, 0}, {"caches", T_CACHES, 800, 0}, {"board", T_BOARD, 800, 0}, {"memory", T_MEMORY, 800, 0},
        {"spd", T_SPD, 800, 0}, {"gpu", T_GPU, 800, 0}, {"os", T_OS, 800, 0}, {"sensors", T_SENSORS, 1100, 0},
        {"fans", T_FANS, 1500, []{ G.fanDraft[0].mode = FAN_CURVE; G.fanPt = 2; }},
        {"fans_fixed", T_FANS, 1100, []{ G.fanDraft[0].mode = FAN_FIXED; G.fanPt = -1; }},
        {"tuning", T_GPUTUNE, 1300, []{ G.dCore[0] = 120; G.dMem[0] = 500; }},
        {"tuning_test", T_GPUTUNE, 1300, []{ G.tuneGpu = 0; tune_apply(); G.tune.elapsed = 23; }},
        {"tuning_confirm", T_GPUTUNE, 1300, []{ G.tune.phase = 2; G.tune.confirmLeft = 11; G.tune.peakTemp = 71; G.tune.loadN = 60; G.tune.loadHigh = 12; }},
        {"cpu_small", T_CPU, 640, 0},
        {"search_gpu", T_CPU, 800, []{ G.qFocus = true; wcopy(G.q, 48, L"gpu"); G.qN = 3; G.mouseX = G.mouseY = -1; }},
        {"search", T_MEMORY, 800, []{ G.qFocus = true; wcopy(G.q, 48, L"mem"); G.qN = 3; G.mouseX = G.mouseY = -1; }},
        {"profile_menu", T_CPU, 800, []{ G.sprof[0].used = true; G.sprof[0].interval = 1; G.sprof[0].critC = 85; G.sprof[2].used = true; G.sprof[2].interval = 2; G.sprof[2].critC = 80; G.profSel = 0; G.profOpen = true; G.animOn = false; U.hoverId = H_PROFPICK; U.hoverArg = 2; G.mouseX = 900; G.mouseY = 190; }},
        {"profile_hover", T_CPU, 800, []{ G.profOpen = false; G.profSel = -1; G.animOn = false; U.hoverId = H_PROF; U.hoverArg = 0; G.mouseX = 1100; G.mouseY = 32; }},
        {"sb_search", T_CPU, 800, []{ G.qFocus = true; wcopy(G.q, 48, L"cpu"); G.qN = 3; G.animOn = false; }},
        {"sb_nomatch", T_CPU, 800, []{ G.qFocus = true; wcopy(G.q, 48, L"zzq"); G.qN = 3; G.animOn = false; }},
        {"sb_profile", T_CPU, 800, []{ G.sprof[0].used = true; G.profSel = 0; G.profOpen = true; G.animOn = false; }},
        {"sb_noprofile", T_CPU, 800, []{ G.profOpen = true; G.animOn = false; }},
        {"sb_short", T_CPU, 640, []{ G.animOn = false; }},
        {"sb_scrolled", T_CPU, 640, []{ G.animOn = false; G.sbScroll = 100000; }},
        {"sb_settings", T_SETTINGS, 1000, []{ G.animOn = false; }},
        {"rail_cpu", T_CPU, 800, []{ G.animOn = false; }},
        {"rail_fly", T_CPU, 800, []{ G.railFly = 2; G.animOn = false; U.hoverId = H_GROUP; U.hoverArg = 1; G.mouseX = 30; G.mouseY = 186; }},
        {"rail_tip", T_HEALTH, 800, []{ G.animOn = false; U.hoverId = H_GROUP; U.hoverArg = 4; G.mouseX = 30; G.mouseY = 324; }},
        {"rail_search", T_CPU, 800, []{ G.qFocus = true; wcopy(G.q, 48, L"fan"); G.qN = 3; G.animOn = false; }},
        {"rail_profile", T_CPU, 800, []{ G.sprof[0].used = true; G.profSel = 0; G.profOpen = true; G.animOn = false; }},
        {"btn_hover", T_SETTINGS, 1000, []{ G.profOpen = false; G.animOn = false; U.hoverId = H_SPROF_SAVE; U.hoverArg = 0; G.mouseX = 300; G.mouseY = 270; }},
        {"cpu_hover", T_CPU, 800, []{ G.mouseX = 640; G.mouseY = 330; G.animOn = false; }},
        {"cpu_t19", T_CPU, 800, []{ G.animOn = true; G.animT0 = GetTickCount64() - 19000; }},
        {"chooser", T_CPU, 1000, []{ G.driverMode = 0; }},
        {"chooser_full", T_CPU, 1000, []{ G.driverMode = 2; G.showChooser = true; G.os.pawnio = false; }},
        {"memory_full", T_MEMORY, 800, []{ G.driverMode = 2; G.showChooser = false; G.os.pawnio = true; }},
        {"cpu_full", T_CPU, 1150, []{ G.driverMode = 2; G.showChooser = false; G.os.pawnio = true; full_begin(); }},
        {"sensors_full", T_SENSORS, 1700, 0},
        {"sensors_filter", T_SENSORS, 800, []{ wcopy(G.senQ, 48, L"fan"); G.senQN = 3; }},
        {"sensors_fold", T_SENSORS, 800, []{ G.senQN = 0; G.senQ[0] = 0; G.senFold = 0x5; }},
        {"temps_full", T_TEMPS, 1100, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H"); G.full.state = FS_ON; G.full.tjMax = 100; G.full.powerUnitW = 0.125; G.driverMode = 2;
            G.gl[0].ok = true; G.gl[0].tempC = 61; G.gl[0].have = GV_TEMP; wcopy(G.gpu[0].name, 96, L"NVIDIA GeForce RTX 3060 Laptop GPU"); G.gpu[0].vendorId = 0x10DE; G.gpuN = 1; G.interval = 1;
            G.fl.ok = true; G.fl.pkgTempOk = true; G.fl.coreTempOk = true; G.fl.hottest = 88; G.fl.hottestCore = 0;
            // A 45-minute session: idle, then a game from minute 12 to 30 (graphics card unread for 3 minutes on
            // battery), then a stress test from minute 34 to 39.
            th_reset(G.th); G.thStart = 0; G.thStartLocal.wHour = 20; G.thStartLocal.wMinute = 15; G.thStartLocal.wSecond = 0; G.tempRange = 3;
            G.th.warn[TS_CPU] = G.th.warn[TS_CORE] = 90; G.th.warn[TS_GPU] = 85;
            for (int i = 0; i <= 2700; i++) {
                double t = i, n1 = 2.5 * sin(t * 0.21) + 1.5 * sin(t * 0.053 + 1), n2 = 1.8 * sin(t * 0.17 + 2);
                double cpu = 47 + n1, core = cpu + 5, gpu = 44 + 0.6 * n2;
                if (t >= 720 && t < 1800) { double r = (t - 720) < 90 ? (t - 720) / 90 : 1; cpu = 47 + 30 * r + n1; core = cpu + 8 + n2; gpu = 44 + 30 * r + n2; }
                if (t >= 2040 && t < 2340) { double r = (t - 2040) < 40 ? (t - 2040) / 40 : 1; cpu = 52 + 41 * r + n1 * 0.6; core = cpu + 5 + n2 * 0.5; }
                float v[TS_N] = {(float)cpu, (float)core, (float)gpu}; u8 ok = 7;
                if (t >= 1200 && t < 1380) ok &= ~(1 << TS_GPU);
                if (i == 2040) th_span_begin(G.th, (float)t);
                if (i == 2340) th_span_end(G.th, (float)t);
                th_add(G.th, (float)t, v, ok, 1);
            }
            G.thPrevT = 2700; G.fl.pkgTemp = 48; }},
        {"temps_30min", T_TEMPS, 1100, []{ G.tempRange = 1; G.mouseX = 760; G.mouseY = 330; }},
        {"tip_hover", T_SETTINGS, 1000, []{ G.mouseX = 1126; G.mouseY = 566; }},
        {"settings", T_SETTINGS, 2500, []{ G.tbOn = true; g_tbRunning = true; G.tbMask = TB_ALL & ~(1u << TB_GPUTEMP); G.bootAuto = true; G.bootTask = true; G.bootProfile = 0; G.minTaskbar = true; G.interval = 2;
            G.sprof[0].used = true; G.sprof[0].interval = 2; G.sprof[0].critC = 85; G.sprof[0].hasPl = true; G.sprof[0].pl1 = 60; G.sprof[0].pl2 = 115;
            G.sprof[0].gpu[0].used = true; G.sprof[0].gpu[0].vid = 0x10DE; G.sprof[0].gpu[0].did = 0x2560; G.sprof[0].gpu[0].core = 75; G.sprof[0].gpu[0].mem = 400;
            G.sprof[0].gpu[0].fan.mode = FAN_CURVE; curve_preset(G.sprof[0].gpu[0].fan.curve, 1, 30);
            G.sprof[1].used = true; G.sprof[1].interval = 1; G.sprof[1].critC = 90; G.sprof[1].gpu[0].used = true; G.sprof[1].gpu[0].vid = 0x10DE; G.sprof[1].gpu[0].did = 0x2560;
            G.sprofMsgKind = 1; WB m(G.sprofMsg, 260); m.s(L"Loaded profile 1. Press Apply on the CPU and GPU tabs to use those values."); }},
        {"play", T_PLAY, 1100, []{ G.gsOn = true; G.gsCtl = true; G.gsAudio = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true; g_ps.active = false; }},
        {"play_session", T_PLAY, 1500, []{ G.gsOn = true; G.gsCtl = true; G.gsAudio = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true;
            g_ps.active = true; g_ps.hw = true; g_ps.ctl = true; u8 pe[4] = {192, 168, 1, 40}; memcpy(g_ps.peer, pe, 4); strcpy(g_ps.dev, "Steve's Pixel"); g_ps.since = GetTickCount64() - 754000;
            g_ps.kbps = 30000; g_ps.sentKbps = 27400; g_ps.rtt = 6; g_ps.gs.w = 2560; g_ps.gs.h = 1440; g_ps.gs.fps = 120; g_ps.gs.codec = PC_AV1; wcopy(g_ps.gs.enc, 64, L"NVIDIA AV1 Encoder MFT"); g_ps.gs.encMs10 = 310; g_ps.gs.audioOn = true;
            g_pchatN = 2; g_pchat[0].mine = false; wcopy(g_pchat[0].text, 160, L"Can you start Elden Ring for me?"); g_pchat[1].mine = true; wcopy(g_pchat[1].text, 160, L"Launching it now, give it a minute."); G.chatFocus = true; wcopy(G.chat, 160, L"Controller working?"); G.chatN = 19; }},
        {"play_pad_editor", T_PLAY, 2200, []{ G.gsOn = true; G.gsCtl = true; G.gsAudio = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true; g_ps.active = false;
            pad_defaults(G.pad); G.padSel = PK_A; G.pad.it[PK_GD].hidden = 1; pad_changed(); G.scroll[T_PLAY] = 700; }},
        {"play_pad_default", T_PLAY, 2200, []{ G.gsOn = true; G.gsCtl = true; G.gsAudio = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true; g_ps.active = false;
            pad_defaults(G.pad); G.padSel = -1; pad_changed(); G.scroll[T_PLAY] = 700; }},
        {"play_pad_editor_narrow", T_PLAY, 2200, []{ G.gsOn = true; G.gsCtl = true; G.gsAudio = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true; g_ps.active = false;
            pad_defaults(G.pad); G.padSel = PK_A; G.pad.it[PK_GD].hidden = 1; pad_changed(); G.scroll[T_PLAY] = 700; }},
        {"play_pad_custom", T_PLAY, 2200, []{ G.gsOn = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true; g_ps.active = false;
            pad_defaults(G.pad); G.pad.opacity = 70; G.pad.fillA = 45; G.pad.cFill = 0x102A3A; G.pad.cLine = 0x2EC4A6; G.pad.border = 3; G.pad.round = 100; G.pad.size = 110;
            G.pad.it[PK_RS].x = 640; G.pad.it[PK_RS].y = 290; G.pad.it[PK_A].size = 140; G.pad.it[PK_A].color = 0xFFFFFF; G.padSel = PK_RS; pad_changed(); G.scroll[T_PLAY] = 1500; }},
        {"play_host", T_PLAY, 2400, []{ G.gsOn = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true; G.gsMatch = true; G.gsBlank = true;
            g_ps.active = true; g_ps.hw = true; g_ps.aw = 2400; g_ps.ah = 1080; g_ps.lossPm = 4; g_ps.gs.w = 2400; g_ps.gs.h = 1080; g_ps.gs.fps = 120; g_ps.gs.codec = PC_AV1; strcpy(g_ps.dev, "Steve's Pixel"); g_ps.since = GetTickCount64() - 95000;
            g_phs.match = PHM_ON; g_phs.fromW = 2560; g_phs.fromH = 1440; g_phs.toW = 2400; g_phs.toH = 1080; g_phs.hz = 144; g_phs.blank = PHB_ON; g_wakeSt = PHW_NOT_ARMED; G.os.elevated = true; }},
        {"play_host_narrow", T_PLAY, 2400, []{ G.gsOn = true; G.gsPad = true; G.rmOn = true; g_rmRunning = true; G.gsMatch = true; G.gsBlank = true;
            g_ps.active = true; g_ps.hw = true; g_ps.aw = 2400; g_ps.ah = 1080; g_ps.lossPm = 4; g_ps.gs.w = 2400; g_ps.gs.h = 1080; g_ps.gs.fps = 120; g_ps.gs.codec = PC_AV1; strcpy(g_ps.dev, "Steve's Pixel"); g_ps.since = GetTickCount64() - 95000;
            g_phs.match = PHM_ON; g_phs.fromW = 2560; g_phs.fromH = 1440; g_phs.toW = 2400; g_phs.toH = 1080; g_phs.hz = 144; g_phs.blank = PHB_ON; g_wakeSt = PHW_NOT_ARMED; G.os.elevated = true; }},
        {"play_profiles", T_PLAY, 5600, []{ G.gsOn = true; G.gsPad = true; G.gsCtl = true; G.rmOn = true; g_rmRunning = true; g_ps.active = false; G.gsMatch = false; G.gsBlank = false; g_phs.match = 0; g_phs.blank = 0; g_wakeSt = PHW_ARMED;
            pad_defaults(G.pad); G.padSel = -1; pad_map_defaults(G.map); G.map.t[PMS_B] = PMT_KEY + 32; G.map.t[PMS_LT] = PMT_MOUSE; G.map.rs = PMR_MOUSE; G.mapPick = PMS_RB;
            for (int k = 0; k < PADPROF_N; k++) { G.prof[k].used = false; WB n(G.prof[k].name, PADPROF_NAME); n.s(L"Profile ").u((u64)k + 1); }
            G.prof[0].used = true; wcopy(G.prof[0].name, PADPROF_NAME, L"Shooter"); G.prof[2].used = true; wcopy(G.prof[2].name, PADPROF_NAME, L"Racing"); G.profActive = 0; G.profEdit = 2; wcopy(G.profBuf, PADPROF_NAME, L"Racing wheel"); G.profBufN = 12;
            pad_changed(); G.profActive = 0; G.mouseX = 668; G.mouseY = 750; }},
        {"play_profiles_narrow", T_PLAY, 5600, []{ G.gsOn = true; G.gsPad = true; G.gsCtl = true; G.rmOn = true; g_rmRunning = true; g_ps.active = false; G.gsMatch = false; G.gsBlank = false; g_phs.match = 0; g_phs.blank = 0; g_wakeSt = PHW_ARMED;
            pad_defaults(G.pad); G.padSel = -1; pad_map_defaults(G.map); G.map.t[PMS_B] = PMT_KEY + 32; G.map.t[PMS_LT] = PMT_MOUSE; G.map.rs = PMR_MOUSE; G.mapPick = PMS_RB;
            for (int k = 0; k < PADPROF_N; k++) { G.prof[k].used = false; WB n(G.prof[k].name, PADPROF_NAME); n.s(L"Profile ").u((u64)k + 1); }
            G.prof[0].used = true; wcopy(G.prof[0].name, PADPROF_NAME, L"Shooter"); G.prof[2].used = true; wcopy(G.prof[2].name, PADPROF_NAME, L"Racing"); G.profActive = 0; G.profEdit = 2; wcopy(G.profBuf, PADPROF_NAME, L"Racing wheel"); G.profBufN = 12;
            pad_changed(); G.profActive = 0; G.mouseX = 668; G.mouseY = 750; }},
        {"remote", T_REMOTE, 900, []{ G.tbOn = false; g_tbRunning = false; G.sprofMsg[0] = 0;
            G.rmOn = true; g_rmRunning = true;
            mem_zero(&g_rs, sizeof g_rs); g_rs.state = RS_ON; g_rs.port = 8770; g_rs.ipOk = true; u8 ip[4] = {192, 168, 1, 23}; memcpy(g_rs.ip, ip, 4);
            wcopy(g_rs.adapter, 64, L"Wi-Fi"); g_rs.privateN = 1; g_rs.served = 214; g_rs.lastTick = GetTickCount64() - 3000; u8 pe[4] = {192, 168, 1, 40}; memcpy(g_rs.lastPeer, pe, 4);
            g_rs.tsOk = true; u8 ts[4] = {100, 101, 24, 7}; memcpy(g_rs.tsIp, ts, 4);
            G.rmScreen = true; g_rs.screenTick = GetTickCount64() - 1500; memcpy(g_rs.screenPeer, pe, 4);
            G.alOn = true; G.alRules = AL_ALL; G.alNtfy = true; strcpy(G.alTopic, "osovr-fy3k2q7wnd8b5hzm");
            wcopy(G.alDiscord, 256, L"https://discord.com/api/webhooks/1301234567890123456/AbCdEfGhIjKlMnOpQrStUvWxYz");
            g_push[PT_NTFY].state = PS_OK; g_push[PT_NTFY].tick = GetTickCount64() - 12000;
            g_push[PT_DISCORD].state = PS_FAILED; wcopy(g_push[PT_DISCORD].why, 96, L"Discord answered 404: the webhook was deleted or the link is wrong.");
            mem_zero(&G.alLog, sizeof G.alLog);
            al_log_add(G.alLog, (u64)(kNow - 11644473600ull - 86400 * 2) * 1000, AL_CRASH, L"Blue screen", L"GAMING-PC restarted after a blue screen, Wed 22:41: DPC_WATCHDOG_VIOLATION (0x133).");
            al_log_add(G.alLog, (u64)(kNow - 11644473600ull - 1500) * 1000, AL_GPU_HOT, L"GPU too hot", L"GAMING-PC: the graphics card has been at 88\x00B0" L"C or more for a minute (now 89\x00B0" L"C).");
            G.fnOn = true; mem_zero(&g_fs, sizeof g_fs); g_fs.state = FN_ON; wcopy(g_fs.url, 160, L"https://steve-laptop.tail9f3c2.ts.net/");
            g_fs.fresh = true; g_fs.onTick = GetTickCount64() - 90000; g_rs.linkServed = 3; g_rs.linkTick = GetTickCount64() - 40000;
            G.scroll[T_REMOTE] = 0; }},
        {"remote_discover", T_REMOTE, 1200, []{ G.rmDiscover = true; G.rmTrust = true; G.scroll[T_REMOTE] = 500; }},
        {"remote_funnel_approve", T_REMOTE, 1300, []{ g_fs.state = FN_APPROVE; wcopy(g_fs.approve, 200, L"https://login.tailscale.com/f/funnel?node=nTEST123"); g_fs.approveSeq = 1;
            G.scroll[T_REMOTE] = 0; }},
        {"remote_funnel_failed", T_REMOTE, 1300, []{ g_fs.state = FN_FAILED;
            wcopy(g_fs.why, 220, L"Tailscale couldn't turn on Funnel. Tailscale said: \x201C" L"error: Funnel not available; \"funnel\" node attribute not set\x201D"); G.scroll[T_REMOTE] = 0; }},
        {"remote_screen", T_REMOTE, 2900, []{ G.tbOn = false; g_tbRunning = false; G.rmOn = true; g_rmRunning = true; G.rmAct = true; G.rmScreen = true;
            mem_zero(&g_rs, sizeof g_rs); g_rs.state = RS_ON; g_rs.port = 8770; g_rs.ipOk = true; u8 ip[4] = {192, 168, 1, 23}; memcpy(g_rs.ip, ip, 4);
            wcopy(g_rs.adapter, 64, L"Wi-Fi"); g_rs.privateN = 1; u8 pe[4] = {192, 168, 1, 40}; g_fakeNow = 100000; g_rs.screenTick = 98500; memcpy(g_rs.screenPeer, pe, 4); }},
        {"remote_paused", T_REMOTE, 1500, []{ G.rmOn = true; mem_zero(&g_rs, sizeof g_rs); g_rs.state = RS_PAUSED; g_rs.privateN = 0;
            wcopy(g_rs.why, 160, L"Waiting for a private network. Windows calls the networks this PC is on Public.");
            G.fnOn = false; G.alOn = false; G.alNtfy = false; G.alDiscord[0] = 0; mem_zero(g_push, sizeof g_push); mem_zero(&G.alLog, sizeof G.alLog); G.scroll[T_REMOTE] = 0; }},
        {"battery", T_BATTERY, 1000, []{ G.handheld = true; G.hhDetected = true; wcopy(G.hhName, 64, L"ROG Ally RC71L"); G.hhBatOk = G.hhHave = true;
            wcopy(G.hhBat.name, 48, L"ASUS-ROG-Ally"); wcopy(G.hhBat.chem, 24, L"Lithium-ion"); G.hhBat.designMWh = 40000; G.hhBat.cycles = 112; G.hhBat.tempOk = true; G.hhBat.tempC10 = 318; G.hhBat.voltOk = true; G.hhBat.voltMV = 7640; G.hhBat.fullMWh = 38600; G.hhBat.nowMWh = 27800; G.hhBat.rateOk = true; G.hhBat.rateMW = -11400;
            mem_zero(&G.hhE, sizeof G.hhE); hh_step(G.hhE, true, -11400, 27800, 40000, 70, -1, false, false, 1000); G.ov.on = true; }},
        {"battery_charging", T_BATTERY, 1000, []{ G.handheld = true; G.hhBatOk = G.hhHave = true; G.ov.on = false;
            G.hhBat.fullMWh = 40000; G.hhBat.nowMWh = 12000; G.hhBat.rateOk = true; G.hhBat.rateMW = 25300;
            mem_zero(&G.hhE, sizeof G.hhE); hh_step(G.hhE, true, 25300, 12000, 40000, 30, -1, true, true, 1000); }},
        {"settings_reset", T_SETTINGS, 2800, []{ g_rsArm = H_RS_CLOCKS; g_rsArmT = g_fakeNow ? g_fakeNow : 0; }},
        {"settings_handheld", T_SETTINGS, 900, []{ G.handheld = true; G.hhDetected = true; wcopy(G.hhName, 64, L"ROG Ally RC71L"); G.scroll[T_SETTINGS] = 0; }},
        {"overlay", T_OVERLAY, 2900, []{ ov_defaults(G.ov); G.ov.on = true; mem_zero(&g_ovs, sizeof g_ovs); g_ovs.state = OVST_SHOWN; g_ovs.hotkeyOk = true;
            g_ovs.fpsOk = true; g_ovs.fps = 144; g_fpsState = FPSS_ON; G.scroll[T_OVERLAY] = 0; }},
        {"overlay_off", T_OVERLAY, 500, []{ ov_defaults(G.ov); G.ov.on = false; }},
        {"overlay_dragged", T_OVERLAY, 1100, []{ ov_defaults(G.ov); G.ov.on = true; G.ov.show = (1u << OVS_N) - 1; G.ov.corner = OVC_BL; G.ov.padBottom = 190; G.ov.padSide = 420;
            G.ov.order[0] = OV_GPUTEMP; G.ov.order[3] = OV_FPS; G.scroll[T_OVERLAY] = 760; }},
        {"overlay_all", T_OVERLAY, 3300, []{ ov_defaults(G.ov); G.ov.on = true; G.ov.show = (1u << OVS_N) - 1; G.ov.corner = OVC_BL; G.ov.padBottom = 190; G.ov.padSide = 420;
            G.ov.order[0] = OV_GPUTEMP; G.ov.order[3] = OV_FPS; G.scroll[T_OVERLAY] = 0; }},
        {"overlay_custom", T_OVERLAY, 1400, []{ G.ovStyleOpen = true; G.ov.show = (1u << OVS_N) - 1; G.ov.corner = OVC_BL; G.ov.padBottom = 24; G.ov.padSide = 24;
            wcopy(G.ov.num.face, 32, L"Press Start 2P"); G.ov.num.size = 16; G.ov.num.border = 3; G.ov.num.color = OV_RGB(255, 210, 63);
            G.ov.lab.color = OV_RGB(255, 255, 255); G.ov.lab.border = 2; G.ov.lab.borderColor = 0; G.ov.labelGap = 4;
            g_ovs.exclusive = true; g_fpsState = FPSS_NEED_ADMIN; G.os.elevated = false; }},
        {"benchmark_report", T_TESTS, 2900, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H");
            BenchRun a; memset(&a, 0, sizeof a); a.when = 1763000000; a.label = BL_BEFORE; strcpy(a.cpu, "Intel Core i7-12700H"); a.single = 112.4; a.multi = 1530.2; a.mhz = 3650; a.tempC = 94; a.powerW = 115; a.threads = 20; a.flags = BF_POWER | BF_TEMP | BF_THROTTLE;
            BenchRun c = a; c.when += 1800; c.label = BL_AFTER; c.multi = 1604.9; c.single = 113.0; c.mhz = 3870; c.tempC = 84; c.powerW = 96; c.flags = BF_POWER | BF_TEMP;
            g_benchFake[0] = a; g_benchFake[1] = c; g_benchFakeN = 2; G.bench.loaded = false; G.scroll[T_TESTS] = 0; }},
        {"stability_result", T_TESTS, 2900, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H"); G.stab.on = false; G.stab.done = true; G.stab.loadSel = 1; stab_reset(G.stab.st); for (int i = 0; i < 1500; i++) stab_sample(G.stab.st, 1, i < 400 ? 4400 : 4350, 82); stab_errors(G.stab.st, 0, 3); G.stab.verdict = stab_verdict(G.stab.st); stab_text_wide(G.stab.msg, 700); G.stab.msgKind = 3; G.scroll[T_TESTS] = 1700; }},
        {"stability_running", T_TESTS, 2900, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H"); G.stab.on = true; G.stab.total = 1800; G.stab.ramBytes = 512ull << 20; stab_reset(G.stab.st); for (int i = 0; i < 540; i++) stab_sample(G.stab.st, 1, 4400, 84); G.stab.last = GetTickCount64(); G.scroll[T_TESTS] = 1700; }},
        {"history_trends", T_TEMPS, 2400, []{ G.hloaded = true; G.hrecN = 0; i64 now = bench_now();
            for (int d = 29; d >= 0; d--) for (int k = 0; k < 40; k++) { HistRec& x = g_hrec[G.hrecN++]; memset(&x, 0, sizeof x); x.t = now - d * 86400 + k * 300; x.cpuAvg = 58 + (d < 8 ? 7.0f : 0) + (k % 5); x.cpuMax = x.cpuAvg + 14; x.gpuAvg = 50; x.gpuMax = 62; x.load = 45; x.power = 40; x.flags = 15; }
            G.hdaysFor = G.htrendFor = -1; G.scroll[T_TEMPS] = 900; }},
        {"cputune_full", T_CPUTUNE, 1900, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H"); G.pl1Draft = 60; G.pl2Draft = 115; pl_msg(1, L"Maximum sustained: the long-term limit raised to the boost limit, so boost lasts as long as cooling allows. Click Apply."); }},
        {"amd_limits", T_CPUTUNE, 1900, []{ wcopy(G.cpu.brand, 80, L"AMD Ryzen 7 5800X3D"); G.cpu.isIntel = false; G.cpu.isAmd = true; G.cpu.family = 0x19; G.cpu.model = 0x21; G.full.intel = false; G.full.amd = true; G.full.state = FS_ON; G.ppt = 142; G.tdc = 95; G.edc = 140; G.scalar = 4; G.scalarOrig = 1; G.scalarNow = 4; smu_msg(2, L"Sent. The SMU accepted all three limits. They last until Windows restarts."); }},
        {"amd_limits_raphael", T_CPUTUNE, 1500, []{ wcopy(G.cpu.brand, 80, L"AMD Ryzen 9 7950X"); G.cpu.isIntel = false; G.cpu.isAmd = true; G.cpu.family = 0x19; G.cpu.model = 0x62; G.full.intel = false; G.full.amd = true; G.full.state = FS_ON; G.smuMsg[0] = 0; }},
        {"amd_limits_zen5", T_CPUTUNE, 2100, []{ wcopy(G.cpu.brand, 80, L"AMD Ryzen 9 9950X"); G.cpu.isIntel = false; G.cpu.isAmd = true; G.cpu.family = 0x1A; G.cpu.model = 0x44; G.full.intel = false; G.full.amd = true; G.full.state = FS_ON; G.coKnown = true; G.coOrig = 0; G.coNow = -15; G.co = -15; G.stockPpt = 200; G.stockTdc = 160; smu_msg(2, L"Sent and confirmed by reading it back. It lasts until Windows restarts."); }},
        {"gpu_lock", T_GPUTUNE, 1500, []{ G.tune.phase = 0; G.tune.msg[0] = 0; G.gpu[0].nv = true; G.os.elevated = true; G.lockApplied[0] = 1695; G.lockN[0] = 0; }},
        {"sio_fans", T_FANS, 2600, []{ full_end(); G.driverMode = 2; G.full.state = FS_ON; G.os.elevated = true; full_sio_probe(G.full, G.sio); full_sio_sample(G.sio, G.sioL); G.sioSel = 1; G.sioSet[1].mode = FAN_CURVE; G.sioDraft[1] = G.sioSet[1]; G.sioPre[1] = 1; G.scroll[T_FANS] = 700; }},
        {"binning_amd", T_TESTS, 3400, []{ full_end(); G.driverMode = 1; fake_bin(8, false, false); G.scroll[T_TESTS] = 0; }},
        {"binning_intel", T_TESTS, 3400, []{ full_end(); G.driverMode = 1; fake_bin(12, true, true); G.scroll[T_TESTS] = 0; }},
        {"binning_running", T_TESTS, 1900, []{ fake_bin(8, false, false); G.bin.have = false; G.bin.on = true; G.bin.stage = 3; G.bin.elapsed = 70; G.bin.nowMHz = 5480; G.bin.msg[0] = 0; G.scroll[T_TESTS] = 600; }},
        {"safe_preview", T_FANS, 1900, []{ G.pv.t.on = true; G.pv.t.left = 9; G.pv.mask = PV_FAN; wcopy(G.pv.what, 160, L"the fan curve"); }},
        {"safe_stock", T_CPUTUNE, 1500, []{ full_end(); G.driverMode = 1; G.gd.safe = true; G.gd.banner = 1;
            wcopy(G.gd.reason, 320, L"WHEA Cache Hierarchy Error on Core 5 \x2014 Vcore likely too low for that core's clock. Active at the time: processor power settings, fan curve.");
            wcopy(G.gd.extra, 260, L"Reset to stock: fan curves to automatic, processor power settings. The startup profile and auto mode won't run until you leave Safe stock mode."); }},
        {"safe_reverted", T_FANS, 1500, []{ G.pv.t.on = false; wcopy(G.pv.note, 300, L"Reverted: the fan curve is back to what it was, because there was no answer within 15 seconds."); G.pv.noteUntil = GetTickCount64() + 600000; }},
        {"stress_running", T_TESTS, 1900, []{ G.stress.on = true; G.stress.total = 300; G.stress.elapsed = 42; G.stress.msg[0] = 0;
            G.fl.ok = true; G.fl.pkgTempOk = true; G.fl.pkgTemp = 91; G.fl.coreTempOk = true; G.fl.hottest = 89; G.fl.hottestCore = 2; }},
        {"stress_stopped", T_TESTS, 1900, []{ int sel = G.stress.lenSel; mem_zero(&G.stress, sizeof G.stress); G.stress.lenSel = sel;
            G.stress.on = true; G.stress.total = 300; G.tab = T_TESTS; G.minimized = false;
            G.fl.ok = true; G.fl.pkgTempOk = true; G.fl.coreTempOk = true; G.fl.hottestCore = 2;
            G.fl.pkgTemp = 100; G.fl.hottest = 74; stress_tick(1);                          // package spike: ignored
            G.fl.pkgTemp = 97; G.fl.hottest = 96; for (int i = 0; i < 6 && G.stress.on; i++) stress_tick(1); }},
        {"tests", T_TESTS, 1900, []{ }},
        {"perf_card", T_CPUTUNE, 2600, []{ full_end(); G.driverMode = 1; G.spInit = true; G.spHagsHave = true; G.spHags = 2; G.spTimerHold = true; G.spL3n = sp_l3_groups(G.spL3, 8); G.spPcore = 0;
            G.spPin.mode = PIN_VCACHE; G.spPin.n = 2; wcopy(G.spPin.rule[0], 64, L"eldenring.exe"); wcopy(G.spPin.rule[1], 64, L"cs2.exe"); G.spPinLive = 1; G.scroll[T_CPUTUNE] = 1500; }},
        {"cputune_free", T_CPUTUNE, 1500, []{ full_end(); G.driverMode = 1; }},
        {"gputune_laptop", T_GPUTUNE, 1200, []{ GpuInfo& g = G.gpu[0]; wcopy(g.name, 96, L"NVIDIA GeForce RTX 3060 Laptop GPU"); g.laptop = true; g.offsetsVia = 2;
            g.coreOffMin = -1000; g.coreOffMax = 1000; g.memOffMin = -1000; g.memOffMax = 1000; g.canPower = false; g.canFan = false; g.maxCoreMHz = 2100;
            G.tune.phase = 0; G.tune.msg[0] = 0; G.aCore[0] = G.aMem[0] = 0; tune_use_recommended(); }},
        {"gputune_locked", T_GPUTUNE, 900, []{ GpuInfo& g = G.gpu[0]; g.canOffsets = false; g.offsetsVia = 0; g.nvapiOffErr = -104; g.nvmlOffErr = 3; G.tune.msg[0] = 0; }},
        {"gputune_amd", T_GPUTUNE, 1000, []{ GpuInfo& g = G.gpu[0]; wcopy(g.name, 96, L"AMD Radeon RX 7800 XT"); g.vendorId = 0x1002; g.nv = false; g.laptop = false; g.vtKind = VT_AMD;
            g.canOffsets = true; g.offsetsVia = 3; g.coreOffMin = -500; g.coreOffMax = 300; g.memOffMin = -100; g.memOffMax = 150; g.maxCoreMHz = 2430;
            g.canPower = true; g.powerPct = true; g.powMinMW = od8_pct_to_mw(-10); g.powMaxMW = od8_pct_to_mw(15); g.powDefMW = 100000;
            G.dCore[0] = G.aCore[0] = -100; G.dMem[0] = G.aMem[0] = 50; G.dPow[0] = od8_pct_to_mw(5); G.aPow[0] = 100000; G.tune.msg[0] = 0; G.tuneGpu = 0; }},
        {"gputune_intel", T_GPUTUNE, 1000, []{ GpuInfo& g = G.gpu[0]; wcopy(g.name, 96, L"Intel Arc A770 Graphics"); g.vendorId = 0x8086; g.vtKind = VT_INTEL; g.powerPct = false;
            g.canOffsets = true; g.coreOffMin = -300; g.coreOffMax = 300; g.memOffMin = g.memOffMax = 0; g.maxCoreMHz = 2400;
            g.canPower = true; g.powMinMW = 100000; g.powMaxMW = 250000; g.powDefMW = 190000;
            g.canVolt = true; g.voltMin = -150; g.voltMax = 50; G.dVolt[0] = -40;
            G.dCore[0] = G.aCore[0] = 0; G.dMem[0] = G.aMem[0] = 0; G.dPow[0] = 210000; G.aPow[0] = 190000; G.tune.msg[0] = 0; G.tuneGpu = 0; }},
        {"spd_timings", T_SPD, 1500, []{ G.cpu.isAmd = true; G.full.state = FS_ON; }},
        {"gpu_intel", T_GPU, 800, []{ full_end(); G.driverMode = 1; G.gpuN = 2; G.selGpu = 1; }},
        {"gpu_amd", T_GPU, 800, []{ GpuInfo& b = G.gpu[1]; wcopy(b.name, 96, L"AMD Radeon RX 7800 XT"); wcopy(b.vendorName, 24, L"AMD");
            wcopy(b.driverVersion, 32, L"32.0.21025.1024"); b.vendorId = 0x1002; b.deviceId = 0x747E; b.vramBytes = 17179869184ull; b.integrated = false;
            b.kmtTempWarnDC = 1100; b.kmtFanMaxRpm = 3000; G.selGpu = 1; }},
        {"cpu_emi", T_CPU, 1000, []{ g_fakeEmi = true; g_fakeEmiW = 42.7; }},
        {"sensors_dell", T_SENSORS, 1700, []{ G.dell = true; wcopy(G.board.sysMfr, 64, L"Dell Inc.");
            BoardSensors& b = g_fakeBs; mem_zero(&b, sizeof b); b.state = BSS_OK; b.source = BS_DDV; b.curProf = -1; b.lastSetErr = -1; b.seq = 3;
            b.tempN = 4; wcopy(b.temp[0].label, 32, L"CPU"); b.temp[0].c = 58; wcopy(b.temp[1].label, 32, L"Video"); b.temp[1].c = 51;
            wcopy(b.temp[2].label, 32, L"SODIMM"); b.temp[2].c = 44; wcopy(b.temp[3].label, 32, L"Ambient"); b.temp[3].c = 38;
            b.fanN = 2; wcopy(b.fan[0].label, 40, L"CPU fan"); b.fan[0].rpm = 3410; wcopy(b.fan[1].label, 40, L"Video fan"); b.fan[1].rpm = 3180; }},
        {"board_dell", T_BOARD, 800, 0},
        {"network", T_NETWORK, 3500, []{ fake_network(0); G.selNicLuid = 0x47000000001ull; }},
        {"network_denied", T_NETWORK, 2300, []{ fake_network(1); G.selNicLuid = 0x47000000001ull; }},
        {"network_wifi_off", T_NETWORK, 2200, []{ fake_network(2); G.selNicLuid = 0x47000000001ull; }},
        {"network_ethernet", T_NETWORK, 2800, []{ fake_network(2); G.selNicLuid = 0x6000000002ull; }},
        {"network_virtual", T_NETWORK, 2400, []{ fake_network(0); G.selNicLuid = 0x6000000003ull; }},
        {"network_small", T_NETWORK, 640, []{ fake_network(0); G.selNicLuid = 0x47000000001ull; }},
        {"at_cpu_idle", T_CPUTUNE, 700, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H"); }},
        {"at_cpu_run", T_CPUTUNE, 700, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H"); AtUi& a = G.at; mem_zero(&a, sizeof a); a.kind = 1; a.on = true; a.route = 1; a.n = 4; a.rung = 2; a.rungT = 31; a.measuring = true; a.val[0] = 65; a.val[1] = 74; a.val[2] = 84; a.val[3] = 97; }},
        {"at_cpu_done", T_CPUTUNE, 1100, []{ wcopy(G.cpu.brand, 80, L"Intel Core i7-12700H"); AtUi& a = G.at; mem_zero(&a, sizeof a); a.kind = 1; a.done = true; a.route = 1; a.n = 4; a.rung = 4; a.chosen = 2; a.undoable = true; a.goal = AT_FASTER;
            int w[4] = {65, 74, 84, 97}; double sc[4] = {100, 105.5, 109.8, 0}; double tp[4] = {78, 82, 88, 95}; double wt[4] = {65, 74, 84, 0};
            for (int i = 0; i < 4; i++) { a.val[i] = w[i]; a.r[i].score = sc[i]; a.r[i].tempC = tp[i]; a.r[i].tempOk = true; a.r[i].watts = wt[i]; a.r[i].wattsOk = i < 3; a.r[i].bad = i == 3 ? AT_BAD_HOT : AT_OK; }
            WB m(a.msg, 560); m.s(L"Done. +9.8% sustained speed, peak 10 \x00B0" L"C hotter, 19 W more power. The new limits last until Windows restarts. Undo puts it back."); a.msgKind = 2; }},
        {"at_gpu_idle", T_GPUTUNE, 700, []{ }},
        {"at_gpu_run", T_GPUTUNE, 800, []{ AtUi& a = G.at; mem_zero(&a, sizeof a); a.kind = 2; a.on = true; a.gpu = 0; a.stage = 0; a.n = 9; a.rung = 4; a.rungT = 22; a.coreVal[4] = 60; G.gl[0].loadPct = 97; G.gl[0].tempC = 71; }},
        {"at_gpu_wait", T_GPUTUNE, 800, []{ AtUi& a = G.at; mem_zero(&a, sizeof a); a.kind = 2; a.on = true; a.gpu = 0; a.stage = 1; a.n = 7; a.rung = 2; a.waitT = 40; a.memVal[2] = 200; G.gl[0].loadPct = 3; }},
        {"at_gpu_done", T_GPUTUNE, 800, []{ AtUi& a = G.at; mem_zero(&a, sizeof a); a.kind = 2; a.done = true; a.undoable = true; a.gpu = 0; WB m(a.msg, 560); m.s(L"Done. Core +105 MHz, memory +600 MHz. Each result was backed off one step from the last that held up. It lasts until the driver or the PC restarts: save a profile in Settings to bring it back. Undo puts the card back."); a.msgKind = 2; }},
        {"offer_banner2", T_CPU, 760, []{ G.driverMode = 1; G.offerFull = true; }},
        {"offer_banner", T_CPU, 700, []{ G.driverMode = 1; G.offerFull = true; }},
        {"offer_off", T_CPU, 300, []{ G.offerFull = false; }},
        {"hc_health", T_HEALTH, 900, []{ g_hiCon = true; }},
        {"hc_settings", T_SETTINGS, 900, []{ g_hiCon = true; U.bgWinW = -1; }},
        {"hc_off", T_CPU, 300, []{ g_hiCon = false; U.bgWinW = -1; }},
        {"kb_slider", T_GPUTUNE, 800, []{ g_kbOn = true; g_kbId = H_SLIDER; g_kbArg = SL_CORE; }},
        {"kb_off", T_CPU, 300, []{ g_kbOn = false; }},
        {"health", T_HEALTH, 3900, []{ G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD; }},
        {"health_trouble", T_HEALTH, 4200, []{ fake_health(true); g_fakeLimit = 82; G.cpuPow.have[CP_BOOST] = true; G.cpuPow.ac[CP_BOOST] = 0; G.cpuPow.have[CP_MAXSTATE] = true; G.cpuPow.ac[CP_MAXSTATE] = 80; G.board.dimm[0].confSpeed = 4800; G.board.dimm[0].speed = 6000; }},
        {"health_w0", T_HEALTH, 700, []{ G.animOn = true; G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD; g_fakeNow = 100000; }},
        {"health_w1", T_HEALTH, 700, []{ G.animOn = true; G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD; g_fakeNow = 102500; }},
        {"health_w2", T_HEALTH, 700, []{ G.animOn = true; G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD; g_fakeNow = 105000; }},
        {"health_w3", T_HEALTH, 700, []{ G.animOn = true; G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD; g_fakeNow = 107500; }},
        {"health_wt", T_HEALTH, 700, []{ G.animOn = true; fake_health(true); g_fakeNow = 101250; }},
        {"health_full", T_HEALTH, 700, []{ G.animOn = true; G.driverMode = 2; G.os.pawnio = true; G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD; g_fakeNow = 103750; }},
        {"health_small", T_HEALTH, 640, []{ g_fakeNow = 0; }},
        {"storage", T_STORAGE, 2250, []{ G.selDiskNum = 0; fake_health(false); g_fakeLimit = 100; }},
        {"storage_sata", T_STORAGE, 2700, []{ G.selDiskNum = 1; }},
        {"storage_hdd", T_STORAGE, 1100, []{ G.selDiskNum = 2; }},
        {"storage_usb", T_STORAGE, 1500, []{ G.selDiskNum = 3; }},
        {"fans_dell", T_FANS, 1500, []{ BoardSensors& b = g_fakeBs; b.source = BS_AWCC;
            wcopy(b.fan[0].label, 40, L"CPU fan"); wcopy(b.fan[1].label, 40, L"GPU fan"); b.fan[0].maxRpm = b.fan[1].maxRpm = 5400;
            b.profN = 5; unsigned char ids[5] = {0xA3, 0xA2, 0xA0, 0xA1, 0xA4}; for (int i = 0; i < 5; i++) b.prof[i] = ids[i];
            b.curProf = 0xA1; b.lastSetErr = 0; G.thermalAsked = -1;
            LapView& v = g_lapView; mem_zero(&v, sizeof v); G.lapOn = true; G.lapVendor = LAPV_DELL; v.laptop = true; v.vendor = LAPV_DELL; v.state = LAPS_OK; v.lastErr = -1; v.charge = -1;
            v.modeN = lap_dell_modes(b.prof, b.profN, true, v.mode); v.cur = 2; }},
        {"laptop_dell", T_LAPTOP, 900, []{ LapView& v = g_lapView; mem_zero(&v, sizeof v); G.lapOn = true; G.lapVendor = LAPV_DELL; v.laptop = true; v.vendor = LAPV_DELL; v.state = LAPS_OK; v.lastErr = 0; v.charge = -1; G.lapAsked = true;
            unsigned char ids[4] = {0xA3, 0xA0, 0xA4, 0xA2}; v.modeN = lap_dell_modes(ids, 4, true, v.mode); v.cur = 4; v.autoOn = true; v.autoEngaged = true; wcopy(G.board.sysProduct, 64, L"Alienware m16 R2"); }},
        {"laptop_asus", T_LAPTOP, 900, []{ LapView& v = g_lapView; mem_zero(&v, sizeof v); G.lapOn = true; G.lapVendor = LAPV_ASUS; v.laptop = true; v.vendor = LAPV_ASUS; v.state = LAPS_OK; v.lastErr = -1;
            v.modeN = lap_asus_modes(v.mode); v.cur = 1; v.chargeOk = true; v.charge = 80; G.lapAsked = false; wcopy(G.board.sysProduct, 64, L"ROG Zephyrus G14 GA403"); }},
        {"taskbar_font", T_TASKBAR, 1200, []{ G.tbOn = true; G.scroll[T_TASKBAR] = 330; G.tbStyle = tb_style_default(); wcopy(G.tbStyle.face, 32, L"Consolas"); G.tbStyle.outline = 1; G.tbStyle.spacing = 2; }},
        {"taskbar_tab", T_TASKBAR, 800, []{ G.tbOn = true; G.scroll[T_TASKBAR] = 0; }},
        {"taskbar_look", T_TASKBAR, 1500, []{ G.tbOn = true; G.scroll[T_TASKBAR] = 520; G.tbStyle = tb_style_default(); G.tbStyle.tile = RGB(40, 30, 90); G.tbStyle.opacity = 70; G.tbStyle.line[0] = RGB(255, 90, 160); G.tbStyle.borderW = 2; G.tbStyle.borderOpacity = 60; }},
        {"laptop_msi_ec", T_LAPTOP, 2200, []{ LapView& v = g_lapView; mem_zero(&v, sizeof v); G.lapOn = true; G.lapVendor = LAPV_MSI; v.laptop = true; v.vendor = LAPV_MSI; v.state = LAPS_UNSUPPORTED; v.cur = -1; v.charge = -1; v.lastErr = -1; G.full.state = FS_ON; G.os.elevated = true; wcopy(G.board.sysProduct, 64, L"Katana 15 B12V"); msi_read(); g_msiCv.asked = true; g_msiCv.rc = full_msi_curve_read(g_msiCv.e, g_msiCv.why, 240); msi_fan_load(); g_mf.draft[0][2] = 0x2F; g_mf.draft[1][3] = 0x3F; g_mf.sel = 2; }},
        {"laptop_msi_details", T_LAPTOP, 2600, []{ g_msiDetails = true; }},
        {"laptop_msi", T_LAPTOP, 700, []{ LapView& v = g_lapView; mem_zero(&v, sizeof v); G.lapOn = true; G.lapVendor = LAPV_MSI; v.laptop = true; v.vendor = LAPV_MSI; v.state = LAPS_UNSUPPORTED; v.cur = -1; v.charge = -1; v.lastErr = -1; wcopy(G.board.sysProduct, 64, L"Stealth 16 AI Studio"); }},
        {"settings_profiles", T_SETTINGS, 3800, []{ for (int k = 0; k < 2; k++) { sprof_capture(k); } G.gpOn = true; G.gpOn = true; G.gpN = 2; wcopy(G.gp[0].exe, 64, L"Cyberpunk2077.exe"); G.gp[0].prof = 0; wcopy(G.gp[1].exe, 64, L"eldenring.exe"); G.gp[1].prof = 1; G.gpActive = 0; wcopy(G.gpLast, 64, L"Helldivers2.exe"); G.gpLastN = 5; wcopy(G.gpMsg, 220, L"Cyberpunk2077.exe started: profile 1 is on, graphics card included. Your settings come back when it closes."); G.wkOn = true; G.alOn = true; G.alNtfy = true; strcpy(G.alTopic, "OSOVR-3XKQ9Z7M2RTA"); }},
    };
    if (getenv("GIF_SEARCH")) {   // Home -> click the search box, type "temp", click the Temperatures result, then sit on that page (about 20 s)
        char dir[512]; snprintf(dir, sizeof dir, "%s/gif", outDir); mkdir(dir, 0755);
        for (Shot& sh : shots) if (!strcmp(sh.name, "temps_full")) sh.setup();
        G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD;
        G.railFly = 0; G.sbScroll = 0; G.navShut = 0; G.qFocus = false; G.qN = 0; G.q[0] = 0; G.profOpen = false; G.profSel = -1; U.hoverId = 0;
        G.tab = T_HEALTH; G.W = (int)(1180 * scale); G.H = (int)(800 * scale); G.tempRange = 3;
        sample(0, true); sample(0, true); g_tick++;
        g_fakeNow = 3000000; G.thStart = g_fakeNow - 2700 * 1000ULL; G.animOn = true; G.animT0 = g_fakeNow - 3000;
        OUT = fopen("/dev/null", "w");
        for (int k = 0; k < 150; k++) { g_fakeNow += 16; G.mouseX = G.mouseY = -1; paint(); }
        const double pi2 = 6.2831853; const int nA = 66, nB = 70, total = nA + nB;
        FILE* dur = fopen((std::string(dir) + "/durations.txt").c_str(), "w");
        auto smooth = [](double u) { u = u < 0 ? 0 : u > 1 ? 1 : u; return u * u * (3 - 2 * u); };
        for (int k = 0; k < total; k++) {
            int step = k < nA ? 83 : 200; g_fakeNow += step; fprintf(dur, "%d\n", step);
            double mx, my; int down = 0; U.hoverId = 0; U.hoverArg = 0;
            const double sx0 = 400, sy0 = 400, fx = 520, fy = 31, rx = 470, ry = 114;
            if (k < 10) { double u = k / 10.0; mx = sx0 - 140 * u; my = sy0 + 60 * sin(pi2 * u * 0.5); }
            else if (k < 28) { double u = smooth((k - 10) / 18.0), a = sx0 - 140, b = sy0 + 0; mx = a + (fx - a) * u; my = b + (fy - b) * u; }
            else if (k < 56) { mx = fx; my = fy; }
            else if (k < 66) { double u = smooth((k - 56) / 8.0); mx = fx + (rx - fx) * u; my = fy + (ry - fy) * u; }
            else { mx = rx + 40 * smooth((k - 66) / 20.0); my = ry + 300 * smooth((k - 66) / 20.0); }
            if (k >= 24 && k < 56) { U.hoverId = H_SEARCH; U.hoverArg = 0; }
            if (k == 28) G.qFocus = true;
            if (k >= 28 && k < 32) down = 1 + (k - 28);
            const wchar_t* word = L"temp"; int typed = k < 34 ? 0 : k < 38 ? 1 : k < 42 ? 2 : k < 46 ? 3 : 4;
            if (k < 66) { G.qN = typed; for (int i = 0; i < typed; i++) G.q[i] = word[i]; G.q[typed] = 0; }
            if (k >= 58 && k < 66) { U.hoverId = H_SEARCHGO; U.hoverArg = T_TEMPS; }
            if (k == 66) { search_go(T_TEMPS); }
            if (k >= 66 && k < 70) down = 1 + (k - 66);
            if (k >= 66) { G.qFocus = false; G.qN = 0; G.q[0] = 0; }
            G.mouseX = (int)(mx * scale); G.mouseY = (int)(my * scale);
            fclose(OUT);
            char path[600]; snprintf(path, sizeof path, "%s/f%03d.jsonl", dir, k);
            OUT = fopen(path, "w"); fprintf(OUT, "{\"op\":\"size\",\"w\":%d,\"h\":%d}\n", G.W, G.H);
            paint(); fprintf(OUT, "{\"op\":\"cursor\",\"x\":%d,\"y\":%d,\"down\":%d}\n", G.mouseX, G.mouseY, down); fclose(OUT); OUT = fopen("/dev/null", "w");
            snprintf(path, sizeof path, "%s/f%03d.bgraw", dir, k);
            if (g_bgBuf) { FILE* f = fopen(path, "wb"); int hd[2] = {g_bgBW, g_bgBH}; fwrite(hd, 4, 2, f); fwrite(g_bgBuf, 4, (size_t)g_bgBW * g_bgBH, f); fclose(f); }
        }
        fclose(dur); fclose(OUT); g_fakeNow = 0;
        printf("gif frames ok\n"); return 0;
    }
    if (getenv("GIF_PAGE")) {   // animation capture: GIF_PAGE=<tab index>, 5 seconds at 12 frames a second into <out>/gif
        char dir[512]; snprintf(dir, sizeof dir, "%s/gif", outDir); mkdir(dir, 0755);
        G.railFly = 0; G.sbScroll = 0; G.navShut = 0; G.qFocus = false; G.qN = 0; G.q[0] = 0; G.profOpen = false; G.profSel = -1; U.hoverId = 0;
        G.tab = atoi(getenv("GIF_PAGE")); G.W = (int)(1180 * scale); G.H = (int)(800 * scale);
        G.selDiskNum = 0; G.st.disk[2].health = SH_GOOD;
        sample(0, true); sample(0, true); g_tick++;
        g_fakeNow = 100000; G.animOn = true; G.animT0 = g_fakeNow - 3000;
        OUT = fopen("/dev/null", "w");
        for (int k = 0; k < 150; k++) { g_fakeNow += 16; G.mouseX = G.mouseY = -1; paint(); }
        const int frames = 60; const double pi2 = 6.2831853;
        for (int k = 0; k < frames; k++) {
            g_fakeNow += 83; double t = k / (double)frames;
            // 0-0.9 s: pointer drifts over the cards; then it glides to the Profile button, rests on it, clicks, and the menu stays open
            double mx, my; int down = 0, clickAt = 36;
            const double bx = 1088, by = 31;
            if (k < 12) { double u = k / 12.0; mx = 380 + 360 * u; my = 360 + 120 * sin(pi2 * u * 0.5); }
            else if (k < 32) { double u = (k - 12) / 20.0; u = u * u * (3 - 2 * u); double sx = 380 + 360, sy = 360 + 0; mx = sx + (bx - sx) * u; my = sy + (by - sy) * u; }
            else { mx = bx; my = by; }
            bool over = k >= 30;
            if (k >= clickAt) G.profOpen = true;
            if (k >= clickAt && k < clickAt + 4) down = 1 + (k - clickAt);
            G.sprof[0].used = G.sprof[1].used = true; G.sprof[0].interval = 1; G.sprof[0].critC = 85; G.sprof[1].interval = 2; G.sprof[1].critC = 80;
            U.hoverId = over ? H_PROF : 0; U.hoverArg = 0;
            G.mouseX = (int)(mx * scale); G.mouseY = (int)(my * scale);
            fclose(OUT);
            char path[600]; snprintf(path, sizeof path, "%s/f%03d.jsonl", dir, k);
            OUT = fopen(path, "w"); fprintf(OUT, "{\"op\":\"size\",\"w\":%d,\"h\":%d}\n", G.W, G.H);
            paint(); fprintf(OUT, "{\"op\":\"cursor\",\"x\":%d,\"y\":%d,\"down\":%d}\n", G.mouseX, G.mouseY, down); fclose(OUT); OUT = fopen("/dev/null", "w");
            snprintf(path, sizeof path, "%s/f%03d.bgraw", dir, k);
            if (g_bgBuf) { FILE* f = fopen(path, "wb"); int hd[2] = {g_bgBW, g_bgBH}; fwrite(hd, 4, 2, f); fwrite(g_bgBuf, 4, (size_t)g_bgBW * g_bgBH, f); fclose(f); }
        }
        fclose(OUT); g_fakeNow = 0;
        printf("gif frames ok\n"); return 0;
    }
    for (Shot& s : shots) {
        g_fakeNow = 0;
        if (getenv("ONLY") && strcmp(getenv("ONLY"), s.name)) continue;   // ONLY=<shot name>: render just that one
        G.railFly = 0; G.sbScroll = 0; G.navShut = 0; G.qFocus = false; G.qN = 0; G.q[0] = 0; G.profOpen = false; G.profSel = -1; U.hoverId = 0; U.hoverArg = 0;
        if (s.setup) s.setup();
        G.tab = s.tab; G.W = (int)(1180 * scale); G.H = (int)(s.h * scale);
        if (!strcmp(s.name, "cpu_small")) G.W = (int)(1000 * scale);
        if (!strncmp(s.name, "rail_", 5)) G.W = (int)(840 * scale);
        { size_t nl = strlen(s.name); if (nl > 7 && !strcmp(s.name + nl - 7, "_narrow")) G.W = (int)(620 * scale); }
        if (getenv("PV_W")) G.W = (int)(atoi(getenv("PV_W")) * scale);
        sample(0, true); sample(0, true); g_tick++;
        char path[512]; snprintf(path, sizeof path, "%s/%s.jsonl", outDir, s.name);
        OUT = fopen("/dev/null", "w"); for (int k = 0; k < 150; k++) paint(); fclose(OUT);   // let the eased values settle, as they do in a second of real use
        OUT = fopen(path, "w");
        fprintf(OUT, "{\"op\":\"size\",\"w\":%d,\"h\":%d}\n", G.W, G.H);
        paint();
        fclose(OUT);
        snprintf(path, sizeof path, "%s/%s.bgraw", outDir, s.name);
        if (g_bgBuf) { FILE* f = fopen(path, "wb"); int hd[2] = {g_bgBW, g_bgBH}; fwrite(hd, 4, 2, f); fwrite(g_bgBuf, 4, (size_t)g_bgBW * g_bgBH, f); fclose(f); }
    }
    strip_shot(outDir, "taskbar_dark", false, (float)scale, TB_ALL & ~(1u << TB_GPUTEMP), false);
    strip_shot(outDir, "taskbar_all", false, (float)scale, TB_ALL, false);
    strip_shot(outDir, "taskbar_light", true, (float)scale, TB_ALL & ~(1u << TB_GPUTEMP), false);
    strip_shot(outDir, "taskbar_hot", false, (float)scale, TB_ALL, true);
    strip_shot(outDir, "taskbar_150", false, (float)scale * 1.5f, TB_ALL & ~(1u << TB_GPUTEMP), false);
    printf("ok\n");
    return 0;
}
