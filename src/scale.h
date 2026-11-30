// Area-average downscaling of BGRA pictures for the live screen view. Portable (the unit tests run it). Every output pixel is the plain average of the
// block of source pixels it covers, so small text stays crisp and readable and nothing shimmers; far cheaper than GDI's HALFTONE stretch.
#pragma once
#include "util.h"

// src: sw x sh pixels (stride sw). dst: tw x th pixels, rows `dstStride` pixels apart. Needs sw <= 8192. Not thread safe (one scratch row).
inline bool box_scale(const u32* src, int sw, int sh, u32* dst, int dstStride, int tw, int th) {
    static u32 cs[8192 * 3]; static int x0[8193], x1[8193];
    if (sw < 1 || sh < 1 || tw < 1 || th < 1 || sw > 8192 || tw > 8192) return false;
    for (int x = 0; x < tw; x++) {
        int a = (int)((long long)x * sw / tw), b = (int)((long long)(x + 1) * sw / tw); if (b <= a) b = a + 1; if (b > sw) b = sw; if (a >= b) a = b - 1;
        x0[x] = a; x1[x] = b;
    }
    for (int y = 0; y < th; y++) {
        int ya = (int)((long long)y * sh / th), yb = (int)((long long)(y + 1) * sh / th); if (yb <= ya) yb = ya + 1; if (yb > sh) yb = sh; if (ya >= yb) ya = yb - 1;
        for (int i = 0; i < sw * 3; i++) cs[i] = 0;
        for (int r = ya; r < yb; r++) {
            const u32* s = src + (usize)r * sw; u32* c = cs;
            for (int x = 0; x < sw; x++, c += 3) { u32 p = s[x]; c[0] += p & 255; c[1] += (p >> 8) & 255; c[2] += (p >> 16) & 255; }
        }
        u32* o = dst + (usize)y * dstStride; u32 rows = (u32)(yb - ya);
        for (int x = 0; x < tw; x++) {
            u32 b = 0, g = 0, r = 0; for (int i = x0[x]; i < x1[x]; i++) { b += cs[i * 3]; g += cs[i * 3 + 1]; r += cs[i * 3 + 2]; }
            u32 n = (u32)(x1[x] - x0[x]) * rows, h = n / 2;
            o[x] = 0xFF000000u | (((r + h) / n) << 16) | (((g + h) / n) << 8) | ((b + h) / n);
        }
    }
    return true;
}
