// orb.h -- the sidebar's orb: about 3,300 white dots on a sphere folded by six travelling waves, with the word "OSOVR"
// over it. Drawn into its own small premultiplied 32-bit bitmap and blitted with AlphaBlend, so the rest of the window is
// never repainted for it. Per dot: a sine table (no sin() calls), the wave sum, one rotation, one projection, one splat.
// Everything repeats every 20 s (each wave's time factor is a whole number), so the loop has no seam.
#pragma once
#include "win.h"
#include "ui.h"

struct Orb {
    enum { ROWS = 44, COLS = 76, N = ROWS * COLS, LUT = 1024 };
    int w, h, rad, cyo; bool word;               // bitmap size, sphere radius, how far below centre it sits, whether the name is drawn over it
    HDC dc; HBITMAP bmp, old; unsigned* px;
    float bx[N], by[N], bz[N];
    int* inkIdx; int inkN;                        // the letters' pixels that are not empty: the only ones the name pass has to touch
    unsigned char* knock; unsigned char* ink;    // 5 px clear border around the letters; the letters' own coverage
    float sinT[LUT];
    bool ready;
};

static const float ORB_TAU = 6.2831853f;

static float orb_sin_calc(double x) {            // Taylor series on [-pi, pi]; only used to fill the table
    const double PI = 3.14159265358979;
    while (x > PI) x -= 2 * PI; while (x < -PI) x += 2 * PI;
    double x2 = x * x, t = x, s = x;
    for (int k = 1; k < 10; k++) { t *= -x2 / ((2 * k) * (2 * k + 1)); s += t; }
    return (float)s;
}
static inline float orb_sin(const Orb& o, float x) {   // x in radians, any sign
    int i = (int)(x * (Orb::LUT / ORB_TAU) + 16384.0f) - 16384;   // the offset keeps the cast positive for x > -100 rad
    return o.sinT[i & (Orb::LUT - 1)];
}
static inline float orb_cos(const Orb& o, float x) { return orb_sin(o, x + 1.5707963f); }
static float orb_acos_calc(double v) {           // for the latitude rows, once: Newton on cos
    double a = 1.5707963 - v - v * v * v / 6;    // a decent first guess
    for (int k = 0; k < 8; k++) a += (orb_sin_calc(a + 1.5707963) - v) / orb_sin_calc(a);
    return (float)a;
}
static float orb_sqrt(float v) { if (v <= 0) return 0; float s = v > 1 ? v * 0.5f : 1; for (int i = 0; i < 5; i++) s = 0.5f * (s + v / s); return s; }

// scale = the window's DPI scale. The bitmap is w x h; the sphere has radius rad and sits cyo below the middle.
static void orb_init(Orb& o, int w, int h, int rad, int cyo, bool word) {
    o.w = w; o.h = h; o.rad = rad; o.cyo = cyo; o.word = word; o.ready = false;
    for (int i = 0; i < Orb::LUT; i++) o.sinT[i] = orb_sin_calc(i * (double)ORB_TAU / Orb::LUT);
    for (int r = 0, i = 0; r < Orb::ROWS; r++) {
        float v = (r + 0.5f) / Orb::ROWS, lat = orb_acos_calc(1.0 - 2.0 * v), sl = orb_sin_calc(lat), cl = orb_sin_calc(lat + 1.5707963);
        for (int c = 0; c < Orb::COLS; c++, i++) {
            float lon = (c + (r & 1) * 0.5f) / Orb::COLS * ORB_TAU;
            o.bx[i] = sl * orb_cos(o, lon); o.by[i] = cl; o.bz[i] = sl * orb_sin(o, lon);
        }
    }
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    bi.bmiHeader.biXPelsPerMeter = 0x0B0B;   // a tag only the Linux preview harness looks at
    void* bits = 0;
    o.dc = CreateCompatibleDC(0); o.bmp = CreateDIBSection(o.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0); o.px = (unsigned*)bits;
    o.old = (HBITMAP)SelectObject(o.dc, o.bmp);
    o.knock = (unsigned char*)mem_alloc((usize)w * h); o.ink = (unsigned char*)mem_alloc((usize)w * h); o.inkIdx = 0; o.inkN = 0;
    o.ready = o.px != 0;
}
static void orb_free(Orb& o) {
    if (o.dc) { SelectObject(o.dc, o.old); DeleteObject(o.bmp); DeleteDC(o.dc); }
    if (o.knock) mem_free(o.knock); if (o.ink) mem_free(o.ink); if (o.inkIdx) mem_free(o.inkIdx);
    o.dc = 0; o.bmp = 0; o.px = 0; o.knock = o.ink = 0; o.inkIdx = 0; o.inkN = 0; o.ready = false;
}

// The name, measured once per size: letters drawn white on black through the UI's own font, read back as coverage, then grown by
// `border` px (a square max filter, two passes) so no dot lands closer than that to a letter. Call after the fonts are built.
static void orb_build_word(Orb& o, const wchar_t* name, Font f, int border, int trackPx) {
    if (!o.ready || !o.word) return;
    int w = o.w, h = o.h;
    mem_zero(o.px, (usize)w * h * 4);
    HFONT old = (HFONT)SelectObject(o.dc, U.font[f]);
    SetBkMode(o.dc, TRANSPARENT); SetTextColor(o.dc, RGB(255, 255, 255)); SetTextCharacterExtra(o.dc, trackPx);
    SIZE sz; GetTextExtentPoint32W(o.dc, name, (int)wlen(name), &sz);
    int tw = (int)sz.cx + trackPx * ((int)wlen(name) - 1);
    int ty = (h - sz.cy) / 2 + o.cyo * 3 / 4 + (int)(2 * U.scale + 0.5);   // 2 px lower than centred on the sphere
    RECT r = R((w - tw) / 2, ty, (w - tw) / 2 + tw + 40, ty + sz.cy + 8);
    DrawTextW(o.dc, name, -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOCLIP);
    SetTextCharacterExtra(o.dc, 0); SelectObject(o.dc, old);
    for (int i = 0; i < w * h; i++) o.ink[i] = (unsigned char)((o.px[i] >> 8) & 255);   // grey on black: any channel is the coverage
    unsigned char* tmp = (unsigned char*)mem_alloc((usize)w * h);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {   // horizontal pass
        unsigned char m = 0; for (int k = -border; k <= border; k++) { int xx = x + k; if (xx >= 0 && xx < w && o.ink[y * w + xx] > m) m = o.ink[y * w + xx]; } tmp[y * w + x] = m; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {   // vertical pass
        unsigned char m = 0; for (int k = -border; k <= border; k++) { int yy = y + k; if (yy >= 0 && yy < h && tmp[yy * w + x] > m) m = tmp[yy * w + x]; } o.knock[y * w + x] = m; }
    mem_free(tmp);
    if (o.inkIdx) mem_free(o.inkIdx);
    o.inkIdx = (int*)mem_alloc((usize)w * h * sizeof(int)); o.inkN = 0;
    for (int i = 0; i < w * h; i++) if (o.ink[i]) o.inkIdx[o.inkN++] = i;
}

// The video's four moods, blended around the loop (hold, then blend): big soft folds, crumpled, wavy, a gentle ripple.
struct OrbWave { float d[3], f, w, p; };
static const OrbWave kOrbWaves[6] = {
    {{0.62f, 0.55f, 0.56f}, 1.00f, 1, 0.3f}, {{-0.48f, 0.80f, 0.36f}, 1.35f, -1, 1.7f}, {{0.20f, -0.30f, 0.93f}, 1.70f, 2, 2.9f},
    {{0.90f, 0.10f, -0.42f}, 2.20f, -2, 4.1f}, {{-0.35f, -0.62f, -0.70f}, 2.90f, 3, 5.3f}, {{0.05f, 0.99f, -0.10f}, 3.60f, -3, 0.9f},
};
static const float kOrbKeys[4][4] = { {0.30f, 1.25f, 0.25f, 0.15f}, {0.21f, 2.05f, 0.80f, 0.55f}, {0.15f, 1.85f, 0.45f, 0.40f}, {0.09f, 2.20f, 0.20f, 0.35f} };   // amp, freq, twist, hi

// One frame at time t (seconds). still = a fixed pose (animations off).
static void orb_render(Orb& o, double t, bool still) {
    if (!o.ready) return;
    const int w = o.w, h = o.h;
    mem_zero(o.px, (usize)w * h * 4);
    double ph = still ? 0.12 : t / 20.0; ph -= (double)(long long)ph;
    float tau = (float)(ph * ORB_TAU);
    float s4 = (float)ph * 4; int i0 = (int)s4 & 3, i1 = (i0 + 1) & 3; float fr = s4 - (int)s4; fr = (fr - 0.35f) / 0.65f; fr = fr < 0 ? 0 : fr > 1 ? 1 : fr; fr = fr * fr * (3 - 2 * fr);
    float m[4]; for (int k = 0; k < 4; k++) m[k] = kOrbKeys[i0][k] + (kOrbKeys[i1][k] - kOrbKeys[i0][k]) * fr;
    float amp = m[0], freq = m[1], twist = m[2];
    float wa[6], wf[6], wo[6], wsum = 0;
    float dn[6][3];
    for (int k = 0; k < 6; k++) {
        const OrbWave& q = kOrbWaves[k]; float l = orb_sqrt(q.d[0] * q.d[0] + q.d[1] * q.d[1] + q.d[2] * q.d[2]);
        for (int a = 0; a < 3; a++) dn[k][a] = q.d[a] / l;
        wa[k] = (k < 3 ? 1.0f : m[3]) * amp; wf[k] = q.f * freq * 3.2f; wo[k] = q.w * tau + q.p; wsum += wa[k] * wa[k];
    }
    float norm = amp / orb_sqrt(wsum > 1e-6f ? wsum : 1e-6f);
    float breathe = 1 + 0.035f * orb_sin(o, tau * 2);
    float yaw = tau, pitch = 0.32f + 0.12f * orb_sin(o, tau);
    float cyw = orb_cos(o, yaw), syw = orb_sin(o, yaw), cp = orb_cos(o, pitch), sp = orb_sin(o, pitch);
    float R = (float)o.rad, cx = w * 0.5f, cy = h * 0.5f + o.cyo - (float)(int)(3 * U.scale + 0.5);   // sphere 3 px higher; the name keeps its own position
    const unsigned FR = (46u * 255u) / 255u;     // C_ECORE teal, 46, 196, 166
    for (int i = 0; i < Orb::N; i++) {
        float x = o.bx[i], y = o.by[i], z = o.bz[i];
        float tw = twist * y * orb_sin(o, tau + y * 1.5f), ct = orb_cos(o, tw), st = orb_sin(o, tw);
        float xt = x * ct - z * st, zt = x * st + z * ct, d = 0;
        for (int k = 0; k < 6; k++) d += wa[k] * orb_sin(o, wf[k] * (dn[k][0] * xt + dn[k][1] * y + dn[k][2] * zt) + wo[k]);
        float r = breathe * (1 + d * norm);
        x = xt * r; y *= r; z = zt * r;
        float x1 = x * cyw - z * syw, z1 = x * syw + z * cyw, y2 = y * cp - z1 * sp, z2 = y * sp + z1 * cp;
        float pers = 3.2f / (3.2f + z2), sx = cx + x1 * R * pers, sy = cy - y2 * R * pers;
        int ix = (int)(sx - 0.5f), iy = (int)(sy - 0.5f);                    // bilinear splat: smooth motion, no shimmer
        if (ix < 0 || iy < 0 || ix + 1 >= w || iy + 1 >= h) continue;
        if (o.word && o.knock[(int)sy * w + (int)sx]) continue;             // nothing renders inside the letters' clear border
        bool front = z2 < 0;
        float fx = sx - 0.5f - ix, fy = sy - 0.5f - iy, a = front ? 0.95f : 0.30f;
        float sz = front ? 1.0f + (-z2) * 0.35f : 0.8f; a *= sz > 1.3f ? 1.3f : sz;   // nearer dots read a little bolder
        float wgt[4] = { (1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy };
        unsigned* p0 = o.px + iy * w + ix; unsigned* ps[4] = { p0, p0 + 1, p0 + w, p0 + w + 1 };
        for (int k = 0; k < 4; k++) {
            unsigned A = (unsigned)(wgt[k] * a * 255 + 0.5f), old = *ps[k], oa = old >> 24;
            unsigned na = oa + A > 255 ? 255 : oa + A;
            unsigned rr = ((old >> 16) & 255) + (A * 238 + 127) / 255, gg = ((old >> 8) & 255) + (A * 240 + 127) / 255, bb = (old & 255) + (A * 248 + 127) / 255;   // silver-white, #EEF0F8
            if (rr > na) rr = na; if (gg > na) gg = na; if (bb > na) bb = na;
            *ps[k] = (na << 24) | (rr << 16) | (gg << 8) | bb;               // premultiplied, saturating
        }
    }
    (void)FR;
    if (o.word) for (int n = 0; n < o.inkN; n++) {                            // the name on top, in the app's ink colour, premultiplied
        int i = o.inkIdx[n]; unsigned a = o.ink[i];
        unsigned old = o.px[i], ia = 255 - a;
        unsigned oa = old >> 24, rr = ((old >> 16) & 255), gg = ((old >> 8) & 255), bb = (old & 255);
        o.px[i] = ((a + oa * ia / 255) << 24) | ((247 * a / 255 + rr * ia / 255) << 16) | ((247 * a / 255 + gg * ia / 255) << 8) | (251 * a / 255 + bb * ia / 255);
    }
}
