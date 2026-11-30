// Immediate-mode GDI drawing for the dark UI: primitives, widgets and hit testing.
#pragma once
#include "win.h"
#include "util.h"

// ---- palette ----
// "Space": cool charcoal under frosted glass cards, as in the rocket logo, with silver-white (#EEF0F8) for selection and controls;
// orange (#FF8A2A) stays for warnings and markers. Glass = a cached, slowly drifting glow texture (see ambient_*) shown
// through translucent cards; the cards never re-blur anything per frame.
extern bool g_hiCon;   // Windows high contrast is on: a stricter palette (black, white, yellow)
#define UI_HC(n, h) (g_hiCon ? (h) : (n))
#define C_ONACCENT  RGB(17,17,21)     // text on yellow buttons and selected options
#define C_INK       UI_HC(RGB(247,247,251), RGB(255,255,255))
#define C_MUTED     UI_HC(RGB(180,180,184), RGB(235,235,235))
#define C_FIELD     UI_HC(RGB(19,19,23), RGB(0,0,0))
#define C_FIELD_NA  UI_HC(RGB(27,27,31), RGB(20,20,20))
#define C_LINE      UI_HC(RGB(62,62,66), RGB(190,190,190))
#define C_LINESOFT  UI_HC(RGB(45,45,49), RGB(120,120,120))
#define C_RAISE     UI_HC(RGB(45,45,49), RGB(30,30,30))
#define C_RAISE_HI  UI_HC(RGB(60,60,64), RGB(60,60,60))
#define C_EDGE      UI_HC(RGB(83,83,87), RGB(220,220,220))
#define C_WELL      UI_HC(RGB(17,17,21), RGB(0,0,0))
#define C_WELLLINE  UI_HC(RGB(48,48,52), RGB(150,150,150))
#define C_WELLINK   UI_HC(RGB(222,222,226), RGB(255,255,255))
#define C_WELLMUTED UI_HC(RGB(154,154,158), RGB(225,225,225))
#define C_STAT      RGB(247,247,251)
#define C_AMBER     RGB(238,240,248)
#define C_AMBER_DIM RGB(170,175,200)
#define C_ORANGE    RGB(150,162,214)
#define C_ECORE     RGB(46,196,166)   // efficient-core bars
#define C_PARKED    RGB(52,52,56)
#define C_SIGNAL    UI_HC(RGB(238,240,248), RGB(255,255,0))   // #EEF0F8: selection, buttons, sliders, curves
#define C_SIGNAL_HI UI_HC(RGB(255,255,255), RGB(255,255,160))
#define C_GOOD      UI_HC(RGB(46,196,166), RGB(60,255,170))
#define C_WARN      UI_HC(RGB(255,138,42), RGB(255,175,40))
#define C_BAD       UI_HC(RGB(255,92,108), RGB(255,120,130))
#define C_CARD      UI_HC(RGB(32,32,36), RGB(0,0,0))     // glass tint, drawn at about 50% over the glow
#define C_RAIL      UI_HC(RGB(21,21,25), RGB(0,0,0))
#define C_CHROME    UI_HC(RGB(21,21,25), RGB(0,0,0))
#define C_DESK      UI_HC(RGB(17,17,21), RGB(0,0,0))
#define C_TABSEL    UI_HC(RGB(45,45,49), RGB(50,50,0))
#define C_TABHOV    UI_HC(RGB(37,37,41), RGB(40,40,40))

enum Font { F_BODY, F_BODYB, F_BODYI, F_SMALL, F_SMALLB, F_TINY, F_H2, F_BIG, F_BIGUNIT, F_STAT, F_TITLE, F_BRAND, F_COUNT };

struct Hit { RECT r; int id, arg; bool enabled, hand; };

struct Ui {
    HDC dc; float scale; HFONT font[F_COUNT];
    HDC alphaDC; HBITMAP alphaBmp; unsigned* alphaPx;
    Hit hit[400]; int hitN;
    int hoverId, hoverArg;
    int clipTop, clipBottom;     // visible content band (hits outside are ignored)
    // glass: a half-resolution glow texture (bigger than the window so it can drift), shown through the cards
    HDC bgDC; HBITMAP bgBmp, bgOld; unsigned* bgPx; int bgW, bgH, bgWinW, bgWinH;
    int bgOx, bgOy;              // drift offset into the texture, window pixels
    int gridOx, gridOy;          // grid pan, window pixels (0..grid step)
    int cardN, cardDepth, cardStack[4]; int cardH[64]; bool cardMiss;
    // easing: values glide toward their targets by paint time, and a 60 Hz timer runs only while one is still moving
    int mouseX, mouseY; double fxK; bool fxStep, fxBusy;
    float bh[8]; int bhKey[8]; bool fxSpin;        // button hover blends (per button) and "something spins"
    HDC pcDC; HBITMAP pcBmp, pcOld; unsigned* pcPx; unsigned pieKey[8]; unsigned* pieBuf[8]; int pieN;   // donut charts: scratch bitmap and cache
    HDC rgDC; HBITMAP rgBmp, rgOld; unsigned* rgPx;   // scratch bitmap for the glowing score ring
    HDC rbDC; HBITMAP rbBmp, rbOld; unsigned* rbPx;   // scratch bitmap for the spinning border
    float hg[64];                                 // hover glow strength per card, 0..1
    double ulX, ulW, nvY; int nvGroup; bool fxInit;   // tab underline and side-list marker
    HDC spDC; HBITMAP spBmp, spOld; unsigned* spPx;   // the soft round glow sprite
    HDC icDC; HBITMAP icBmp, icOld; unsigned* icPx;   // 64 x 64 scratch for anti-aliased icons   // card heights from the last pass (glass is drawn before the content)
};
extern Ui U;

void tip_paint(int W, int H);
inline int S(double v) { return (int)(v * U.scale + (v >= 0 ? 0.5 : -0.5)); }
inline RECT R(int l, int t, int r, int b) { RECT x = {l, t, r, b}; return x; }
inline bool in_rect(const RECT& r, int x, int y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

void overlay_fonts_load();   // Jersey 25 and Press Start 2P from the exe, private to this process
void ui_make_fonts(float scale);
void ui_free_fonts();
void ui_alpha_init(HDC ref);

void fill(const RECT& r, COLORREF c);
void fill_alpha(const RECT& r, COLORREF c, int alpha);
void fill_alpha_round(const RECT& r, int radius, COLORREF c, int alpha);   // fill_alpha, clipped to a round rect
void frame(const RECT& r, COLORREF c);
void rrect(const RECT& r, int radius, COLORREF fillC, COLORREF border);
void rrect_edge(const RECT& r, int radius, COLORREF border);   // outline only
void hline(int x1, int x2, int y, COLORREF c);
void vline(int x, int y1, int y2, COLORREF c);
void line(int x1, int y1, int x2, int y2, COLORREF c, int width, bool dashed = false);
void circle(int cx, int cy, int r, COLORREF fillC, COLORREF border, int bw);
HPEN pen_get(int style, int width, COLORREF c);   // a cached pen: select it, draw, select the old one back; never delete it
// An antialiased progress ring (from 12 o'clock, clockwise) on a track, with a soft glow and a light wave that travels round it: wave = 0..1 of a lap.
void ring_glow(int cx, int cy, int r0, int r1, double frac, COLORREF col, COLORREF track, double wave);   // wave < 0: no wave (animations off)
int ring_glow_extent(int r1);   // half the side of the square ring_glow draws into (ring plus glow)
void ambient_build(HDC ref, int winW, int winH);   // (re)make the glow texture for a window size
void ambient_free();
bool ambient_moved(double seconds);                // true when the glow would land on different pixels than at the last paint
void ambient_drift(double seconds);                // slow drift of the glow; cheap (just offsets)
void ambient_paint(const RECT& r);                 // the glow behind r (no grid)
void ambient_grid(const RECT& r);                  // the faint grid, fading toward the edges
void glass(const RECT& r, int radius);
void card_glow(const RECT& r, int radius, double k);   // soft light following the pointer, inside a pane
struct PieSlice { double v; COLORREF c; };
void donut(int cx, int cy, int rOut, int rIn, const PieSlice* s, int n);   // smooth ring chart, first slice starts at 12 o'clock and runs clockwise
double btn_k(int id, int arg, bool hv);                 // 0..1 fade for a hovered control
void btn_ring(const RECT& r, int radius, double k);     // slowly turning gradient border
void btn_glow(const RECT& r, int radius, double k);     // soft light under the pointer, inside a control
double ease(double cur, double target, double snap);    // glide toward target (sets fxBusy until it arrives)             // a frosted pane: glow without grid, tinted
void draw_icon(int kind, int x, int y, int sz, COLORREF c);   // line icons for the tab bar
void gradient4(const RECT& r, COLORREF tl, COLORREF tr, COLORREF bl, COLORREF br);
COLORREF mix(COLORREF a, COLORREF b, double t);     // t=0 -> a, t=1 -> b

void text_caps(const wchar_t* s, RECT r, COLORREF c);   // small spaced capitals for field labels
void well(const RECT& r, int radius);                     // a borderless, slightly darker inset
void text(const wchar_t* s, RECT r, Font f, COLORREF c, UINT flags = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
int  text_w(const wchar_t* s, Font f);
int  text_h_wrap(const wchar_t* s, int width, Font f);
int  draw_wrap(const wchar_t* s, int x, int y, int width, Font f, COLORREF c);   // returns height

void add_hit(const RECT& r, int id, int arg, bool enabled = true, bool hand = true);
bool hovered(int id, int arg);

// ---- widgets (y is the running layout cursor) ----
int  button(int x, int y, const wchar_t* label, int id, int arg, bool primary, bool enabled, bool small_ = false, int icon = -1, int padX = -1);   // padX: total side padding in pixels, -1 for the usual
int  segmented(int x, int y, const wchar_t* const* items, int n, int sel, int id, bool enabled);
int  checkbox(int x, int y, const wchar_t* label, bool checked, int id, bool enabled);   // a box and its label; click sends arg 1 to turn on, 0 to turn off; returns the width
void badge(int x, int y, const wchar_t* label, COLORREF bg, COLORREF fg);

struct Layout { int left, right, y; };
void card_begin(Layout& L, const wchar_t* legend, int& top);
void card_end(Layout& L, int top);

enum { V_NONE = 0, V_NEEDS = 1, V_DOT_GOOD = 2, V_DOT_WARN = 4, V_DOT_BAD = 8, V_DOT_OFF = 16 };
struct Fields { Layout* L; int cols, col, rowTop, colW, gap; };
void fields_begin(Fields& F, Layout& L, int cols);
void field(Fields& F, int span, const wchar_t* label, const wchar_t* value, int flags = V_NONE);
void fields_end(Fields& F);

void notice(Layout& L, int kind, const wchar_t* textS);   // kind: 0 warn, 1 info, 2 good, 3 bad
void para(Layout& L, const wchar_t* s, COLORREF c, Font f = F_BODY);
void ui_anchor(int right, int top, int h);   // marks the last control drawn, so the help paragraph after it gets an (i) beside it
void tip_add(const wchar_t* s);   // text for the (i) beside the open card's title
void para_card(Layout& L, const wchar_t* s, COLORREF c, Font f);   // like para, but never moved into the card's (i) popover
