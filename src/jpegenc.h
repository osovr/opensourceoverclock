// A small baseline JPEG encoder for the phone's screen view: 4:4:4 (no colour subsampling, so text stays sharp),
// the standard quantization and Huffman tables, quality 1..100. Portable and allocation free: the caller passes the
// output buffer. Float math only (no C library). Tested on Linux by decoding its output with PIL.
#pragma once
#include "util.h"

static const u8 JP_DC_L_N[16] = {0,1,5,1,1,1,1,1,1,0,0,0,0,0,0,0};
static const u8 JP_DC_L_V[12] = {0,1,2,3,4,5,6,7,8,9,10,11};
static const u8 JP_AC_L_N[16] = {0,2,1,3,3,2,4,3,5,5,4,4,0,0,1,125};
static const u8 JP_AC_L_V[162] = {1,2,3,0,4,17,5,18,33,49,65,6,19,81,97,7,34,113,20,50,129,145,161,8,35,66,177,193,21,82,209,240,36,51,98,114,130,9,10,22,23,24,25,26,37,38,39,40,41,42,52,53,54,55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,117,118,119,120,121,122,131,132,133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,225,226,227,228,229,230,231,232,233,234,241,242,243,244,245,246,247,248,249,250};
static const u8 JP_DC_C_N[16] = {0,3,1,1,1,1,1,1,1,1,1,0,0,0,0,0};
static const u8 JP_DC_C_V[12] = {0,1,2,3,4,5,6,7,8,9,10,11};
static const u8 JP_AC_C_N[16] = {0,2,1,2,4,4,3,4,7,5,4,4,0,1,2,119};
static const u8 JP_AC_C_V[162] = {0,1,2,3,17,4,5,33,49,6,18,65,81,7,97,113,19,34,50,129,8,20,66,145,161,177,193,9,35,51,82,240,21,98,114,209,10,22,36,52,225,37,241,23,24,25,26,38,39,40,41,42,53,54,55,56,57,58,67,68,69,70,71,72,73,74,83,84,85,86,87,88,89,90,99,100,101,102,103,104,105,106,115,116,117,118,119,120,121,122,130,131,132,133,134,135,136,137,138,146,147,148,149,150,151,152,153,154,162,163,164,165,166,167,168,169,170,178,179,180,181,182,183,184,185,186,194,195,196,197,198,199,200,201,202,210,211,212,213,214,215,216,217,218,226,227,228,229,230,231,232,233,234,242,243,244,245,246,247,248,249,250};

// Standard luminance and chrominance quantization tables (Annex K), natural order.
static const u8 JP_QY[64] = {16,11,10,16,24,40,51,61,12,12,14,19,26,58,60,55,14,13,16,24,40,57,69,56,14,17,22,29,51,87,80,62,18,22,37,56,68,109,103,77,24,35,55,64,81,104,113,92,49,64,78,87,103,121,120,101,72,92,95,98,112,100,103,99};
static const u8 JP_QC[64] = {17,18,24,47,99,99,99,99,18,21,26,66,99,99,99,99,24,26,56,99,99,99,99,99,47,66,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99,99};
static const u8 JP_ZZ[64] = {0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};

struct JpegOut { u8* p; int n, cap; bool bad; u32 bits; int nb; };
inline void jp_byte(JpegOut& o, u8 b) { if (o.n < o.cap) o.p[o.n++] = b; else o.bad = true; }
inline void jp_word(JpegOut& o, int v) { jp_byte(o, (u8)(v >> 8)); jp_byte(o, (u8)v); }
inline void jp_bits(JpegOut& o, u32 code, int len) {
    o.bits = (o.bits << len) | (code & ((1u << len) - 1)); o.nb += len;
    while (o.nb >= 8) { u8 b = (u8)(o.bits >> (o.nb - 8)); o.nb -= 8; jp_byte(o, b); if (b == 0xFF) jp_byte(o, 0); }
}
struct JpegHuff { u16 code[256]; u8 len[256]; };
inline void jp_huff_build(JpegHuff& h, const u8* counts, const u8* vals) {
    for (int i = 0; i < 256; i++) { h.code[i] = 0; h.len[i] = 0; }
    u32 code = 0; int k = 0;
    for (int l = 1; l <= 16; l++) { for (int i = 0; i < counts[l - 1]; i++) { h.code[vals[k]] = (u16)code; h.len[vals[k]] = (u8)l; k++; code++; } code <<= 1; }
}
inline void jp_dht(JpegOut& o, int tc, const u8* counts, const u8* vals, int nv) {
    jp_word(o, 0xFFC4); jp_word(o, 2 + 1 + 16 + nv); jp_byte(o, (u8)tc);
    for (int i = 0; i < 16; i++) jp_byte(o, counts[i]);
    for (int i = 0; i < nv; i++) jp_byte(o, vals[i]);
}
// One 8x8 float DCT pass (AAN); the scaling is folded into the quantizer below.
inline void jp_dct8(float* d, int s) {
    float d0 = d[0], d1 = d[s], d2 = d[2 * s], d3 = d[3 * s], d4 = d[4 * s], d5 = d[5 * s], d6 = d[6 * s], d7 = d[7 * s];
    float t0 = d0 + d7, t7 = d0 - d7, t1 = d1 + d6, t6 = d1 - d6, t2 = d2 + d5, t5 = d2 - d5, t3 = d3 + d4, t4 = d3 - d4;
    float t10 = t0 + t3, t13 = t0 - t3, t11 = t1 + t2, t12 = t1 - t2;
    d[0] = t10 + t11; d[4 * s] = t10 - t11;
    float z1 = (t12 + t13) * 0.707106781f; d[2 * s] = t13 + z1; d[6 * s] = t13 - z1;
    t10 = t4 + t5; t11 = t5 + t6; t12 = t6 + t7;
    float z5 = (t10 - t12) * 0.382683433f, z2 = t10 * 0.541196100f + z5, z4 = t12 * 1.306562965f + z5, z3 = t11 * 0.707106781f;
    float z11 = t7 + z3, z13 = t7 - z3;
    d[5 * s] = z13 + z2; d[3 * s] = z13 - z2; d[s] = z11 + z4; d[7 * s] = z11 - z4;
}
inline int jp_block(JpegOut& o, float* blk, const float* fq, int prevDc, const JpegHuff& dc, const JpegHuff& ac) {
    for (int r = 0; r < 8; r++) jp_dct8(blk + r * 8, 1);
    for (int c = 0; c < 8; c++) jp_dct8(blk + c, 8);
    int q[64];
    for (int i = 0; i < 64; i++) { float v = blk[JP_ZZ[i]] * fq[JP_ZZ[i]]; q[i] = (int)(v < 0 ? v - 0.5f : v + 0.5f); }
    int diff = q[0] - prevDc, a = diff < 0 ? -diff : diff, nbits = 0; while (a >> nbits) nbits++;
    jp_bits(o, dc.code[nbits], dc.len[nbits]); if (nbits) jp_bits(o, (u32)(diff < 0 ? diff - 1 : diff), nbits);
    int run = 0;
    for (int i = 1; i < 64; i++) {
        if (!q[i]) { run++; continue; }
        while (run > 15) { jp_bits(o, ac.code[0xF0], ac.len[0xF0]); run -= 16; }
        int v = q[i], m = v < 0 ? -v : v, nb = 0; while (m >> nb) nb++;
        int sym = (run << 4) | nb; jp_bits(o, ac.code[sym], ac.len[sym]); jp_bits(o, (u32)(v < 0 ? v - 1 : v), nb); run = 0;
    }
    if (run) jp_bits(o, ac.code[0], ac.len[0]);
    return q[0];
}
// rgb: w*h pixels, 3 bytes each (R, G, B), row after row. Returns the byte count, or 0 when out is too small.
inline int jpeg_encode(const u8* rgb, int w, int h, int quality, u8* out, int cap) {
    if (w < 1 || h < 1 || w > 65535 || h > 65535) return 0;
    if (quality < 1) quality = 1; if (quality > 100) quality = 100;
    int sc = quality < 50 ? 5000 / quality : 200 - quality * 2;
    u8 qy[64], qc[64];
    for (int i = 0; i < 64; i++) {
        int a = (JP_QY[i] * sc + 50) / 100, b = (JP_QC[i] * sc + 50) / 100;
        qy[i] = (u8)(a < 1 ? 1 : a > 255 ? 255 : a); qc[i] = (u8)(b < 1 ? 1 : b > 255 ? 255 : b);
    }
    static const float aasf[8] = {1.0f * 2.828427125f, 1.387039845f * 2.828427125f, 1.306562965f * 2.828427125f, 1.175875602f * 2.828427125f, 1.0f * 2.828427125f, 0.785694958f * 2.828427125f, 0.541196100f * 2.828427125f, 0.275899379f * 2.828427125f};
    float fy[64], fc[64];
    for (int r = 0, k = 0; r < 8; r++) for (int c = 0; c < 8; c++, k++) { fy[k] = 1.0f / (qy[k] * aasf[r] * aasf[c]); fc[k] = 1.0f / (qc[k] * aasf[r] * aasf[c]); }
    JpegOut o = {out, 0, cap, false, 0, 0};
    jp_word(o, 0xFFD8);
    jp_word(o, 0xFFE0); jp_word(o, 16); jp_byte(o, 'J'); jp_byte(o, 'F'); jp_byte(o, 'I'); jp_byte(o, 'F'); jp_byte(o, 0); jp_word(o, 0x0101); jp_byte(o, 0); jp_word(o, 1); jp_word(o, 1); jp_byte(o, 0); jp_byte(o, 0);
    jp_word(o, 0xFFDB); jp_word(o, 67); jp_byte(o, 0); for (int i = 0; i < 64; i++) jp_byte(o, qy[JP_ZZ[i]]);
    jp_word(o, 0xFFDB); jp_word(o, 67); jp_byte(o, 1); for (int i = 0; i < 64; i++) jp_byte(o, qc[JP_ZZ[i]]);
    jp_word(o, 0xFFC0); jp_word(o, 17); jp_byte(o, 8); jp_word(o, h); jp_word(o, w); jp_byte(o, 3);
    jp_byte(o, 1); jp_byte(o, 0x11); jp_byte(o, 0); jp_byte(o, 2); jp_byte(o, 0x11); jp_byte(o, 1); jp_byte(o, 3); jp_byte(o, 0x11); jp_byte(o, 1);
    jp_dht(o, 0x00, JP_DC_L_N, JP_DC_L_V, 12); jp_dht(o, 0x10, JP_AC_L_N, JP_AC_L_V, 162);
    jp_dht(o, 0x01, JP_DC_C_N, JP_DC_C_V, 12); jp_dht(o, 0x11, JP_AC_C_N, JP_AC_C_V, 162);
    jp_word(o, 0xFFDA); jp_word(o, 12); jp_byte(o, 3); jp_byte(o, 1); jp_byte(o, 0x00); jp_byte(o, 2); jp_byte(o, 0x11); jp_byte(o, 3); jp_byte(o, 0x11); jp_byte(o, 0); jp_byte(o, 63); jp_byte(o, 0);
    static JpegHuff dl, al, dcc, acc; jp_huff_build(dl, JP_DC_L_N, JP_DC_L_V); jp_huff_build(al, JP_AC_L_N, JP_AC_L_V); jp_huff_build(dcc, JP_DC_C_N, JP_DC_C_V); jp_huff_build(acc, JP_AC_C_N, JP_AC_C_V);
    int pY = 0, pCb = 0, pCr = 0;
    for (int by = 0; by < h; by += 8) for (int bx = 0; bx < w; bx += 8) {
        float Y[64], Cb[64], Cr[64];
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
            int sx = bx + x < w ? bx + x : w - 1, sy = by + y < h ? by + y : h - 1;   // the edge repeats
            const u8* p = rgb + ((usize)sy * w + sx) * 3; float r = p[0], g = p[1], b = p[2];
            Y[y * 8 + x] = 0.299f * r + 0.587f * g + 0.114f * b - 128.0f;
            Cb[y * 8 + x] = -0.168736f * r - 0.331264f * g + 0.5f * b;
            Cr[y * 8 + x] = 0.5f * r - 0.418688f * g - 0.081312f * b;
        }
        pY = jp_block(o, Y, fy, pY, dl, al); pCb = jp_block(o, Cb, fc, pCb, dcc, acc); pCr = jp_block(o, Cr, fc, pCr, dcc, acc);
    }
    if (o.nb) jp_bits(o, 0x7F, 8 - o.nb);   // pad the last byte with ones
    jp_word(o, 0xFFD9);
    return o.bad ? 0 : o.n;
}
