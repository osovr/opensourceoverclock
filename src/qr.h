// QR codes for the phone links in Settings (remote dashboard, alert subscription). Byte mode, error
// correction level M, versions 1 to 10 (up to 213 bytes), the smallest version that fits and the mask with
// the lowest penalty, as ISO/IEC 18004 describes. Pure code, tested by decoding the result with OpenCV.
// The structure follows Project Nayuki's reference QR generator (MIT); this is a compact rewrite.
#pragma once
#include "util.h"

enum { QR_MAXV = 10, QR_MAXN = 17 + 4 * QR_MAXV };
struct QrCode { int version, size, mask; u8 m[QR_MAXN * QR_MAXN]; u8 fn[QR_MAXN * QR_MAXN]; };   // m: dark modules; fn: function patterns
inline bool qr_dark(const QrCode& q, int x, int y) { return x >= 0 && y >= 0 && x < q.size && y < q.size && q.m[y * q.size + x]; }

// ---- Reed-Solomon over GF(256), polynomial 0x11D
inline u8 qr_mul(u8 x, u8 y) {
    int z = 0;
    for (int i = 7; i >= 0; i--) { z = (z << 1) ^ ((z >> 7) * 0x11D); z ^= ((y >> i) & 1) * x; }
    return (u8)z;
}
inline void qr_rs_divisor(int deg, u8* out) {
    for (int i = 0; i < deg; i++) out[i] = 0;
    out[deg - 1] = 1;
    u8 root = 1;
    for (int i = 0; i < deg; i++) {
        for (int j = 0; j < deg; j++) { out[j] = qr_mul(out[j], root); if (j + 1 < deg) out[j] ^= out[j + 1]; }
        root = qr_mul(root, 0x02);
    }
}
inline void qr_rs_remainder(const u8* data, int n, const u8* div, int deg, u8* out) {
    for (int i = 0; i < deg; i++) out[i] = 0;
    for (int k = 0; k < n; k++) {
        u8 f = data[k] ^ out[0];
        for (int i = 0; i + 1 < deg; i++) out[i] = out[i + 1];
        out[deg - 1] = 0;
        for (int i = 0; i < deg; i++) out[i] ^= qr_mul(div[i], f);
    }
}

// ---- tables for level M, versions 1..10
inline int qr_ecc_per_block(int v) { static const u8 t[11] = {0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26}; return t[v]; }
inline int qr_blocks(int v)        { static const u8 t[11] = {0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5}; return t[v]; }
inline int qr_raw_codewords(int v) {   // all codewords (data + error correction)
    int r = (16 * v + 128) * v + 64;
    if (v >= 2) { int na = v / 7 + 2; r -= (25 * na - 10) * na - 55; if (v >= 7) r -= 36; }
    return r / 8;
}
inline int qr_data_codewords(int v) { return qr_raw_codewords(v) - qr_ecc_per_block(v) * qr_blocks(v); }
inline int qr_align(int v, int* pos) {   // alignment pattern centres
    static const u8 t[11][3] = {{0}, {0}, {6, 18}, {6, 22}, {6, 26}, {6, 30}, {6, 34}, {6, 22, 38}, {6, 24, 42}, {6, 26, 46}, {6, 28, 50}};
    if (v < 2) return 0;
    int n = v >= 7 ? 3 : 2;
    for (int i = 0; i < n; i++) pos[i] = t[v][i];
    return n;
}

// ---- drawing
inline void qr_set(QrCode& q, int x, int y, bool dark, bool function) {
    q.m[y * q.size + x] = dark; if (function) q.fn[y * q.size + x] = 1;
}
inline void qr_format_bits(QrCode& q, int mask) {
    int data = (0 << 3) | mask;   // level M is 00
    int rem = data;
    for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = ((data << 10) | rem) ^ 0x5412, n = q.size;
    auto b = [&](int i) { return ((bits >> i) & 1) != 0; };
    for (int i = 0; i <= 5; i++) qr_set(q, 8, i, b(i), true);
    qr_set(q, 8, 7, b(6), true); qr_set(q, 8, 8, b(7), true); qr_set(q, 7, 8, b(8), true);
    for (int i = 9; i < 15; i++) qr_set(q, 14 - i, 8, b(i), true);
    for (int i = 0; i < 8; i++) qr_set(q, n - 1 - i, 8, b(i), true);
    for (int i = 8; i < 15; i++) qr_set(q, 8, n - 15 + i, b(i), true);
    qr_set(q, 8, n - 8, true, true);   // the dark module
}
inline void qr_function_patterns(QrCode& q) {
    int n = q.size;
    for (int i = 0; i < n; i++) { qr_set(q, 6, i, i % 2 == 0, true); qr_set(q, i, 6, i % 2 == 0, true); }
    int fc[3][2] = {{3, 3}, {n - 4, 3}, {3, n - 4}};
    for (int f = 0; f < 3; f++)
        for (int dy = -4; dy <= 4; dy++) for (int dx = -4; dx <= 4; dx++) {
            int x = fc[f][0] + dx, y = fc[f][1] + dy;
            if (x < 0 || y < 0 || x >= n || y >= n) continue;
            int d = imax(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
            qr_set(q, x, y, d != 2 && d != 4, true);
        }
    int pos[3], na = qr_align(q.version, pos);
    for (int i = 0; i < na; i++) for (int j = 0; j < na; j++) {
        if ((i == 0 && j == 0) || (i == 0 && j == na - 1) || (i == na - 1 && j == 0)) continue;   // the finder corners
        for (int dy = -2; dy <= 2; dy++) for (int dx = -2; dx <= 2; dx++)
            qr_set(q, pos[i] + dx, pos[j] + dy, imax(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy) != 1, true);
    }
    qr_format_bits(q, 0);   // reserves the area; drawn again with the chosen mask
    if (q.version >= 7) {
        int rem = q.version;
        for (int i = 0; i < 12; i++) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
        long bits = ((long)q.version << 12) | rem;
        for (int i = 0; i < 18; i++) {
            bool d = (bits >> i) & 1; int a = n - 11 + i % 3, b = i / 3;
            qr_set(q, a, b, d, true); qr_set(q, b, a, d, true);
        }
    }
}
inline bool qr_mask_bit(int mask, int x, int y) {
    switch (mask) {
    case 0: return (x + y) % 2 == 0;
    case 1: return y % 2 == 0;
    case 2: return x % 3 == 0;
    case 3: return (x + y) % 3 == 0;
    case 4: return (x / 3 + y / 2) % 2 == 0;
    case 5: return x * y % 2 + x * y % 3 == 0;
    case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
    default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
    }
}
inline void qr_apply_mask(QrCode& q, int mask) {
    for (int y = 0; y < q.size; y++) for (int x = 0; x < q.size; x++)
        if (!q.fn[y * q.size + x] && qr_mask_bit(mask, x, y)) q.m[y * q.size + x] ^= 1;
}
inline long qr_penalty(const QrCode& q) {
    int n = q.size; long p = 0, dark = 0;
    for (int pass = 0; pass < 2; pass++)   // rows, then columns
        for (int a = 0; a < n; a++) {
            int run = 0; bool last = false;
            for (int b = 0; b < n; b++) {
                bool c = pass ? qr_dark(q, a, b) : qr_dark(q, b, a);
                if (b && c == last) { run++; if (run == 5) p += 3; else if (run > 5) p++; } else { run = 1; last = c; }
            }
            for (int b = 0; b + 10 < n; b++) {   // 1:1:3:1:1 finder look-alikes with 4 light modules on one side
                static const u8 pa[11] = {1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0}, pb[11] = {0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1};
                bool ma = true, mb = true;
                for (int k = 0; k < 11; k++) { bool c = pass ? qr_dark(q, a, b + k) : qr_dark(q, b + k, a); if (c != (pa[k] != 0)) ma = false; if (c != (pb[k] != 0)) mb = false; }
                if (ma) p += 40;
                if (mb) p += 40;
            }
        }
    for (int y = 0; y + 1 < n; y++) for (int x = 0; x + 1 < n; x++) {
        bool c = qr_dark(q, x, y);
        if (c == qr_dark(q, x + 1, y) && c == qr_dark(q, x, y + 1) && c == qr_dark(q, x + 1, y + 1)) p += 3;
    }
    for (int i = 0; i < n * n; i++) dark += q.m[i];
    long total = (long)n * n, d = dark * 20 - total * 10; if (d < 0) d = -d;
    long k = (d + total - 1) / total - 1;   // each 5% the dark share is away from 50% (n is odd, so never exactly 50%)
    if (k > 0) p += k * 10;
    return p;
}

// Encodes text as a QR code. Returns false if it's longer than version 10 holds (213 bytes).
inline bool qr_encode(const char* text, int len, QrCode& q) {
    int v = 1;
    for (; v <= QR_MAXV; v++) { int bits = 4 + (v < 10 ? 8 : 16) + len * 8; if (bits <= qr_data_codewords(v) * 8) break; }
    if (v > QR_MAXV) return false;
    mem_zero(&q, sizeof q);
    q.version = v; q.size = 17 + 4 * v;
    // data codewords: mode 0100 (bytes), count, the bytes, terminator, padding
    static u8 data[256]; int cap = qr_data_codewords(v), nb = 0;
    for (int i = 0; i < 256; i++) data[i] = 0;
    auto put = [&](u32 val, int bits) { for (int i = bits - 1; i >= 0; i--) { if ((val >> i) & 1) data[nb >> 3] |= (u8)(0x80 >> (nb & 7)); nb++; } };
    put(4, 4); put((u32)len, v < 10 ? 8 : 16);
    for (int i = 0; i < len; i++) put((u8)text[i], 8);
    put(0, imin(4, cap * 8 - nb));
    nb = (nb + 7) / 8 * 8;
    u8 pad = 0xEC;
    while (nb < cap * 8) { put(pad, 8); pad ^= 0xEC ^ 0x11; }   // put advances nb
    // error correction per block, then interleave
    static u8 out[400], div[32], ecc[32], blk[8][160];
    int nbk = qr_blocks(v), el = qr_ecc_per_block(v), raw = qr_raw_codewords(v);
    int shortN = nbk - raw % nbk, shortLen = raw / nbk;
    qr_rs_divisor(el, div);
    for (int i = 0, k = 0; i < nbk; i++) {
        int dl = shortLen - el + (i < shortN ? 0 : 1);
        for (int j = 0; j < dl; j++) blk[i][j] = data[k + j];
        qr_rs_remainder(data + k, dl, div, el, ecc);
        k += dl;
        if (i < shortN) blk[i][dl++] = 0;   // a spacer so every block has the same length while interleaving
        for (int j = 0; j < el; j++) blk[i][dl + j] = ecc[j];
    }
    int no = 0;
    for (int i = 0; i <= shortLen; i++)
        for (int j = 0; j < nbk; j++)
            if (i != shortLen - el || j >= shortN) out[no++] = blk[j][i];
    // modules
    qr_function_patterns(q);
    int bit = 0, n = q.size;
    for (int right = n - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < n; vert++)
            for (int j = 0; j < 2; j++) {
                int x = right - j; bool up = ((right + 1) & 2) == 0; int y = up ? n - 1 - vert : vert;
                if (!q.fn[y * n + x] && bit < no * 8) { q.m[y * n + x] = (out[bit >> 3] >> (7 - (bit & 7))) & 1; bit++; }
            }
    }
    // the mask with the lowest penalty
    long best = -1; int bestMask = 0;
    for (int mk = 0; mk < 8; mk++) {
        qr_apply_mask(q, mk); qr_format_bits(q, mk);
        long pen = qr_penalty(q);
        if (best < 0 || pen < best) { best = pen; bestMask = mk; }
        qr_apply_mask(q, mk);   // undo
    }
    qr_apply_mask(q, bestMask); qr_format_bits(q, bestMask);
    q.mask = bestMask;
    return true;
}
