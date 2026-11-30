// OSOVR's own H.264 encoder for the live screen view. Portable code (the Linux tests encode with it and check every pixel against ffmpeg's decoder),
// so the live view no longer depends on whichever encoder Windows happens to have. Constrained Baseline profile, CAVLC, no deblocking, one reference.
//
// Built for screen pictures, which are mostly still and change in patches:
//   - A macroblock (16 x 16 pixels) whose pixels haven't changed since the last frame is skipped (P_Skip: a few bits).
//   - A changed one is coded as the difference from what the phone already shows (inter 16x16, zero motion), at the frame's quantiser.
//   - While little changes, macroblocks coded coarsely earlier are coded again, finer, a few at a time, so a still screen sharpens to full quality.
//   - A key frame is a flat grey intra picture (eight bits a macroblock); the frame after it fills in the whole picture as a difference from grey.
// A frame is cut into horizontal slices that don't depend on each other, so each can be encoded on its own thread (avc_slice).
//
// Use: avc_open; per frame avc_begin, avc_slice for every slice (any thread, each once), avc_end; avc_close.
#pragma once
#include "util.h"
#include "avctab.h"

enum { AVC_SLICES_MAX = 16, AVC_MB_BYTES = 1100 };

struct AvcEnc {
    int w, h, cw, ch, mbw, mbh, fps, kbps, qpMin, qpMax;
    u8 *Y, *U, *V;              // the source picture, 4:2:0 (only changed macroblocks are converted)
    u8 *rY, *rU, *rV;           // what the decoder has: the reference for the next frame
    u32* prev;                  // the source BGRA of the last frame, to see which macroblocks changed
    u8* mbq;                    // per macroblock: the quantiser it was last coded at (0: still grey)
    u8* nz;                     // per macroblock this frame: 24 coefficient counts (16 luma in raster order, then 4 Cb, 4 Cr), for CAVLC's contexts
    u8* buf[AVC_SLICES_MAX]; int bufCap[AVC_SLICES_MAX], len[AVC_SLICES_MAX], coded[AVC_SLICES_MAX], changed[AVC_SLICES_MAX], refine[AVC_SLICES_MAX], cursor[AVC_SLICES_MAX];
    int slices, row0[AVC_SLICES_MAX + 1];
    int qp, frameNum, idrId, lastBytes; bool idr, full, needKey, over;
    const u32* src; int srcStride; int refineBudget;
};

// ---------------------------------------------------------------- bits
struct AvcBw { u8* p; int cap, n; u64 acc; int nb; bool over; };
inline void bw_put(AvcBw& b, u32 v, int len) {   // len <= 32
    if (len <= 0) return;
    b.acc = (b.acc << len) | (len == 32 ? v : (v & ((1u << len) - 1))); b.nb += len;
    while (b.nb >= 8) { b.nb -= 8; if (b.n < b.cap) b.p[b.n++] = (u8)(b.acc >> b.nb); else b.over = true; }
}
inline void bw_ue(AvcBw& b, u32 v) { u32 x = v + 1; int len = 0; for (u32 t = x; t; t >>= 1) len++; bw_put(b, 0, len - 1); bw_put(b, x, len); }
inline void bw_se(AvcBw& b, int v) { bw_ue(b, v > 0 ? (u32)(2 * v - 1) : (u32)(-2 * v)); }
inline void bw_trail(AvcBw& b) { bw_put(b, 1, 1); if (b.nb) bw_put(b, 0, 8 - b.nb); }
// a NAL unit: start code, header, then the payload with emulation prevention bytes (no 00 00 0x inside)
inline int avc_nal(u8* out, int cap, int type, int refIdc, const u8* rbsp, int n) {
    if (cap < n + n / 2 + 8) return -1;
    int o = 0; out[o++] = 0; out[o++] = 0; out[o++] = 0; out[o++] = 1; out[o++] = (u8)((refIdc << 5) | type);
    int zeros = 0;
    for (int i = 0; i < n; i++) {
        u8 c = rbsp[i];
        if (zeros >= 2 && c <= 3) { out[o++] = 3; zeros = 0; }
        out[o++] = c; zeros = c == 0 ? zeros + 1 : 0;
    }
    return o;
}

// ---------------------------------------------------------------- transforms and quantisation (8.5.12, and the usual encoder side of it)
static const u8 avc_zz[16] = { 0, 1, 4, 8, 5, 2, 3, 6, 9, 12, 13, 10, 7, 11, 14, 15 };   // zig-zag scan: scan position -> raster index
static const int avc_mf[6][3] = { { 13107, 5243, 8066 }, { 11916, 4660, 7490 }, { 10082, 4194, 6554 }, { 9362, 3647, 5825 }, { 8192, 3355, 5243 }, { 7282, 2893, 4559 } };
static const int avc_v[6][3] = { { 10, 16, 13 }, { 11, 18, 14 }, { 13, 20, 16 }, { 14, 23, 18 }, { 16, 25, 20 }, { 18, 29, 23 } };
static const u8 avc_qpc[52] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,29,30,31,32,32,33,34,34,35,35,36,36,37,37,37,38,38,38,39,39,39,39 };
inline int avc_pos(int i) { int r = i >> 2, c = i & 3; return ((r | c) & 1) == 0 ? 0 : ((r & c) & 1) ? 1 : 2; }   // a, b or c in the scaling tables

inline void avc_fdct(const int* d, int* o) {   // the forward core transform of a 4x4 block, raster order
    int t[16];
    for (int i = 0; i < 4; i++) {
        const int* r = d + i * 4; int a = r[0] + r[3], b = r[1] + r[2], c = r[1] - r[2], e = r[0] - r[3];
        t[i * 4] = a + b; t[i * 4 + 2] = a - b; t[i * 4 + 1] = 2 * e + c; t[i * 4 + 3] = e - 2 * c;
    }
    for (int j = 0; j < 4; j++) {
        int a = t[j] + t[12 + j], b = t[4 + j] + t[8 + j], c = t[4 + j] - t[8 + j], e = t[j] - t[12 + j];
        o[j] = a + b; o[8 + j] = a - b; o[4 + j] = 2 * e + c; o[12 + j] = e - 2 * c;
    }
}
inline void avc_idct(int* d) {   // the decoder's inverse transform, exactly as 8.5.12.2 (rows, then columns), result (x + 32) >> 6
    for (int i = 0; i < 4; i++) {
        int* r = d + i * 4; int e0 = r[0] + r[2], e1 = r[0] - r[2], e2 = (r[1] >> 1) - r[3], e3 = r[1] + (r[3] >> 1);
        r[0] = e0 + e3; r[1] = e1 + e2; r[2] = e1 - e2; r[3] = e0 - e3;
    }
    for (int j = 0; j < 4; j++) {
        int e0 = d[j] + d[8 + j], e1 = d[j] - d[8 + j], e2 = (d[4 + j] >> 1) - d[12 + j], e3 = d[4 + j] + (d[12 + j] >> 1);
        d[j] = (e0 + e3 + 32) >> 6; d[4 + j] = (e1 + e2 + 32) >> 6; d[8 + j] = (e1 - e2 + 32) >> 6; d[12 + j] = (e0 - e3 + 32) >> 6;
    }
}
inline int avc_quant(int w, int mf, int f, int qbits) { int a = w < 0 ? -w : w; int l = (int)(((long long)a * mf + f) >> qbits); if (l > 2000) l = 2000; return w < 0 ? -l : l; }
inline u8 avc_clip(int v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }

// ---------------------------------------------------------------- CAVLC (9.2)
// Writes one block of coefficients (n of them, in scan order); nC is the context (-1 for chroma DC). Returns the number of non-zero coefficients.
inline int avc_block(AvcBw& b, const int* c, int n, int nC) {
    int tc = 0, last = -1;
    for (int i = 0; i < n; i++) if (c[i]) { tc++; last = i; }
    int lv[16], run[16], k = 0;   // the non-zero coefficients from the highest frequency down, and the zeros just below each
    for (int i = last; i >= 0; i--) if (c[i]) { lv[k] = c[i]; int z = 0; for (int j = i - 1; j >= 0 && !c[j]; j--) z++; run[k] = z; k++; }
    int t1 = 0; while (t1 < tc && t1 < 3 && (lv[t1] == 1 || lv[t1] == -1)) t1++;
    if (nC < 0) bw_put(b, avc_chroma_dc_coeff_token_bits[tc * 4 + t1], avc_chroma_dc_coeff_token_len[tc * 4 + t1]);
    else { int t = nC < 2 ? 0 : nC < 4 ? 1 : nC < 8 ? 2 : 3; bw_put(b, avc_coeff_token_bits[t][tc * 4 + t1], avc_coeff_token_len[t][tc * 4 + t1]); }
    if (!tc) return 0;
    for (int i = 0; i < t1; i++) bw_put(b, lv[i] < 0 ? 1 : 0, 1);
    int sl = (tc > 10 && t1 < 3) ? 1 : 0;
    for (int i = t1; i < tc; i++) {
        int l = lv[i], code = l > 0 ? 2 * l - 2 : -2 * l - 1;
        if (i == t1 && t1 < 3) code -= 2;
        if (sl == 0) {
            if (code < 14) bw_put(b, 1, code + 1);
            else if (code < 30) { bw_put(b, 1, 15); bw_put(b, (u32)(code - 14), 4); }
            else { int s = code - 30; if (s > 4095) s = 4095; bw_put(b, 1, 16); bw_put(b, (u32)s, 12); }
        } else {
            if ((code >> sl) < 15) { bw_put(b, 1, (code >> sl) + 1); bw_put(b, (u32)(code & ((1 << sl) - 1)), sl); }
            else { int s = code - (15 << sl); if (s > 4095) s = 4095; bw_put(b, 1, 16); bw_put(b, (u32)s, 12); }
        }
        if (sl == 0) sl = 1;
        int a = l < 0 ? -l : l;
        if (a > (3 << (sl - 1)) && sl < 6) sl++;
    }
    if (tc < n) {
        int tz = last + 1 - tc;
        if (nC < 0) bw_put(b, avc_chroma_dc_total_zeros_bits[tc - 1][tz], avc_chroma_dc_total_zeros_len[tc - 1][tz]);
        else bw_put(b, avc_total_zeros_bits[tc - 1][tz], avc_total_zeros_len[tc - 1][tz]);
        int left = tz;
        for (int i = 0; i < tc - 1 && left > 0; i++) { int t = (left > 7 ? 7 : left) - 1; bw_put(b, avc_run_bits[t][run[i]], avc_run_len[t][run[i]]); left -= run[i]; }
    }
    return tc;
}
// Quantised levels whose magnitude CAVLC (Baseline: level_prefix at most 15) can't carry are clamped by avc_quant (2000 is far inside the limit).

// ---------------------------------------------------------------- parameter sets
inline int avc_headers(const AvcEnc& e, u8* out, int cap) {
    u8 rb[96]; AvcBw b; b.p = rb; b.cap = sizeof rb; b.n = 0; b.acc = 0; b.nb = 0; b.over = false;
    int level = e.w * e.h > 1280 * 720 * 1.2 ? 42 : 31;                 // 4.2 covers 1080p at 60 frames a second
    if ((e.w / 16) * (e.h / 16) > 8704) level = 51;
    bw_put(b, 66, 8); bw_put(b, 0xC0, 8); bw_put(b, (u32)level, 8);       // Baseline, constraint_set0 and 1 (Constrained Baseline)
    bw_ue(b, 0); bw_ue(b, 12);                                            // sps id; log2_max_frame_num - 4 (16 bits)
    bw_ue(b, 2);                                                          // pic_order_cnt_type 2: shown in decoding order
    bw_ue(b, 1); bw_put(b, 0, 1);                                         // one reference frame; no gaps in frame_num
    bw_ue(b, (u32)(e.mbw - 1)); bw_ue(b, (u32)(e.mbh - 1));
    bw_put(b, 1, 1); bw_put(b, 1, 1);                                     // frame_mbs_only; direct_8x8_inference
    bool crop = e.cw != e.w || e.ch != e.h;
    bw_put(b, crop ? 1 : 0, 1);
    if (crop) { bw_ue(b, 0); bw_ue(b, (u32)((e.w - e.cw) / 2)); bw_ue(b, 0); bw_ue(b, (u32)((e.h - e.ch) / 2)); }
    bw_put(b, 1, 1);                                                      // VUI:
    bw_put(b, 0, 1); bw_put(b, 0, 1);                                     //   no aspect ratio, no overscan info
    bw_put(b, 1, 1); bw_put(b, 5, 3); bw_put(b, 0, 1); bw_put(b, 1, 1);   //   video signal: unspecified format, limited range, colour description:
    bw_put(b, 6, 8); bw_put(b, 6, 8); bw_put(b, 6, 8);                    //   BT.601 (SMPTE 170M) primaries, transfer and matrix, as the colour conversion uses
    bw_put(b, 0, 1); bw_put(b, 0, 1); bw_put(b, 0, 1); bw_put(b, 0, 1); bw_put(b, 0, 1);   // chroma loc, timing, nal hrd, vcl hrd, pic_struct
    bw_put(b, 1, 1);                                                      //   bitstream restriction: nothing is reordered or held back
    bw_put(b, 1, 1); bw_ue(b, 0); bw_ue(b, 0); bw_ue(b, 0); bw_ue(b, 0); bw_ue(b, 0); bw_ue(b, 1);
    bw_trail(b);
    int o = avc_nal(out, cap, 7, 3, rb, b.n); if (o < 0) return -1;
    b.n = 0; b.acc = 0; b.nb = 0;
    bw_ue(b, 0); bw_ue(b, 0);                                             // pps id, sps id
    bw_put(b, 0, 1); bw_put(b, 0, 1); bw_ue(b, 0);                        // CAVLC; no field POC; one slice group
    bw_ue(b, 0); bw_ue(b, 0); bw_put(b, 0, 1); bw_put(b, 0, 2);           // one reference in each list; no weighted prediction
    bw_se(b, 0); bw_se(b, 0); bw_se(b, 0);                                // init qp 26, qs 26, chroma offset 0
    bw_put(b, 1, 1); bw_put(b, 0, 1); bw_put(b, 0, 1);                    // deblocking control present; no constrained intra; no redundant pictures
    bw_trail(b);
    int p = avc_nal(out + o, cap - o, 8, 3, rb, b.n); if (p < 0) return -1;
    return o + p;
}

// ---------------------------------------------------------------- open / close
inline void avc_close(AvcEnc& e) {
    void* p[] = { e.Y, e.U, e.V, e.rY, e.rU, e.rV, e.prev, e.mbq, e.nz };
    for (void* q : p) if (q) mem_free(q);
    for (int i = 0; i < AVC_SLICES_MAX; i++) if (e.buf[i]) mem_free(e.buf[i]);
    mem_zero(&e, sizeof e);
}
inline void avc_grey(AvcEnc& e) {   // what a decoder holds after a key frame
    for (int i = 0; i < e.w * e.h; i++) e.rY[i] = 128;
    for (int i = 0; i < e.w * e.h / 4; i++) { e.rU[i] = 128; e.rV[i] = 128; }
    mem_zero(e.mbq, (usize)e.mbw * e.mbh);
}
// w x h: the coded size (multiples of 16); cw x ch the picture inside it (even). slices: 1..16 (one per thread).
inline bool avc_open(AvcEnc& e, int w, int h, int cw, int ch, int fps, int kbps, int qpMin, int slices) {
    avc_close(e);
    if (w < 16 || h < 16 || (w & 15) || (h & 15) || cw > w || ch > h || cw < 2 || ch < 2 || (cw & 1) || (ch & 1) || w > 4096 || h > 2304) return false;
    e.w = w; e.h = h; e.cw = cw; e.ch = ch; e.mbw = w / 16; e.mbh = h / 16; e.fps = fps < 1 ? 60 : fps; e.kbps = kbps;
    e.qpMin = qpMin < 10 ? 10 : qpMin > 40 ? 40 : qpMin; e.qpMax = 44; e.qp = e.qpMin + 6;
    usize px = (usize)w * h;
    e.Y = (u8*)mem_alloc(px); e.U = (u8*)mem_alloc(px / 4); e.V = (u8*)mem_alloc(px / 4);
    e.rY = (u8*)mem_alloc(px); e.rU = (u8*)mem_alloc(px / 4); e.rV = (u8*)mem_alloc(px / 4);
    e.prev = (u32*)mem_alloc(px * 4); e.mbq = (u8*)mem_alloc((usize)e.mbw * e.mbh); e.nz = (u8*)mem_alloc((usize)e.mbw * e.mbh * 24);
    if (!e.Y || !e.U || !e.V || !e.rY || !e.rU || !e.rV || !e.prev || !e.mbq || !e.nz) { avc_close(e); return false; }
    if (slices < 1) slices = 1; if (slices > AVC_SLICES_MAX) slices = AVC_SLICES_MAX; if (slices > e.mbh) slices = e.mbh;
    e.slices = slices;
    for (int s = 0; s <= slices; s++) e.row0[s] = e.mbh * s / slices;
    for (int s = 0; s < slices; s++) {
        e.bufCap[s] = (e.row0[s + 1] - e.row0[s]) * e.mbw * AVC_MB_BYTES + 4096;
        e.buf[s] = (u8*)mem_alloc((usize)e.bufCap[s] * 2);   // the second half holds the slice before emulation prevention
        if (!e.buf[s]) { avc_close(e); return false; }
    }
    e.needKey = true;
    return true;
}
inline bool avc_matches(const AvcEnc& e, int w, int h, int cw, int ch) { return e.Y && e.w == w && e.h == h && e.cw == cw && e.ch == ch; }

// ---------------------------------------------------------------- one frame
// Starts a frame from `bgra` (w x h pixels, rows `stride` pixels apart; ignored for a key frame). key: make a key frame now.
// Returns true for a key frame (its slices are the grey intra picture; the next frame fills in everything).
inline bool avc_begin(AvcEnc& e, const u32* bgra, int stride, bool key) {
    e.src = bgra; e.srcStride = stride;
    e.idr = key || e.needKey; e.needKey = false;
    if (e.idr) { avc_grey(e); e.full = true; }
    mem_zero(e.nz, (usize)e.mbw * e.mbh * 24);
    int spare = (int)((long long)e.kbps * 125 / e.fps) - e.lastBytes;   // bytes this frame can spend on sharpening still parts
    e.refineBudget = e.idr || e.full ? 0 : spare > 0 ? spare / 300 : 0;
    if (e.refineBudget > e.mbw * e.mbh / 8) e.refineBudget = e.mbw * e.mbh / 8;
    return e.idr;
}

// Converts macroblock (mx, my) of the source to Y, U, V (BT.601, limited range).
inline void avc_convert(AvcEnc& e, int mx, int my) {
    for (int y = 0; y < 16; y++) {
        const u32* s = e.src + (usize)(my * 16 + y) * e.srcStride + mx * 16; u8* o = e.Y + (usize)(my * 16 + y) * e.w + mx * 16;
        for (int x = 0; x < 16; x++) { u32 p = s[x]; int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255; o[x] = (u8)(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16); }
    }
    for (int y = 0; y < 8; y++) {
        const u32* s0 = e.src + (usize)(my * 16 + y * 2) * e.srcStride + mx * 16; const u32* s1 = s0 + e.srcStride;
        u8* uo = e.U + (usize)(my * 8 + y) * (e.w / 2) + mx * 8; u8* vo = e.V + (usize)(my * 8 + y) * (e.w / 2) + mx * 8;
        for (int x = 0; x < 8; x++) {
            u32 a = s0[x * 2], b2 = s0[x * 2 + 1], c = s1[x * 2], d = s1[x * 2 + 1];
            int b = (a & 255) + (b2 & 255) + (c & 255) + (d & 255), g = ((a >> 8) & 255) + ((b2 >> 8) & 255) + ((c >> 8) & 255) + ((d >> 8) & 255), r = ((a >> 16) & 255) + ((b2 >> 16) & 255) + ((c >> 16) & 255) + ((d >> 16) & 255);
            uo[x] = (u8)(((-38 * r - 74 * g + 112 * b + 512) >> 10) + 128);
            vo[x] = (u8)(((112 * r - 94 * g - 18 * b + 512) >> 10) + 128);
        }
    }
}
// true when the macroblock's source pixels differ from the last frame's (and remembers the new ones)
inline bool avc_changed(AvcEnc& e, int mx, int my) {
    bool diff = false;
    for (int y = 0; y < 16; y++) {
        const u32* s = e.src + (usize)(my * 16 + y) * e.srcStride + mx * 16; u32* p = e.prev + (usize)(my * 16 + y) * e.w + mx * 16;
        if (!diff) { for (int x = 0; x < 16; x++) if (s[x] != p[x]) { diff = true; break; } }
        if (diff) mem_copy(p, s, 64);
    }
    return diff;
}

// The CAVLC context of a 4x4 block: the coefficient counts of the blocks left of and above it (8.6... 9.2.1), within this slice.
// k0: where this plane's counts start in a macroblock's 24 (0 luma, 16 Cb, 20 Cr); dim: blocks across (4 luma, 2 chroma).
inline int avc_nc(const AvcEnc& e, int mx, int my, int top, int k0, int dim, int bx, int by) {
    const u8* m = e.nz + ((usize)my * e.mbw + mx) * 24 + k0;
    int a = -1, b = -1;
    if (bx > 0) a = m[by * dim + bx - 1]; else if (mx > 0) a = m[-24 + by * dim + dim - 1];
    if (by > 0) b = m[(by - 1) * dim + bx]; else if (my > top) b = m[-(int)e.mbw * 24 + (dim - 1) * dim + bx];
    if (a >= 0 && b >= 0) return (a + b + 1) >> 1;
    return a >= 0 ? a : b >= 0 ? b : 0;
}

// Codes macroblock (mx, my) at quantiser qp as the difference from the reference. Returns false (and writes nothing) when nothing would be coded.
inline bool avc_mb(AvcEnc& e, AvcBw& b, int mx, int my, int top, int qp, int& qpPrev, int& skip) {
    int lum[16][16], cb[2][4][16], cdc[2][4], cbpL = 0, cbpC = 0;
    int q6 = qp / 6, qm = qp % 6, qb = 15 + q6, f = (1 << qb) / 6;
    const int W = e.w, Wc = e.w / 2;
    for (int k = 0; k < 16; k++) {   // luma, in luma4x4BlkIdx order
        int bx = (k >> 2 & 1) * 8 + (k & 1) * 4, by = (k >> 3) * 8 + (k >> 1 & 1) * 4, d[16], t[16];
        for (int y = 0; y < 4; y++) { usize at = (usize)(my * 16 + by + y) * W + mx * 16 + bx; for (int x = 0; x < 4; x++) d[y * 4 + x] = e.Y[at + x] - e.rY[at + x]; }
        avc_fdct(d, t); bool any = false;
        for (int i = 0; i < 16; i++) { int pos = avc_pos(i); lum[k][i] = avc_quant(t[i], avc_mf[qm][pos], f, qb); if (lum[k][i]) any = true; }
        if (any) cbpL |= 1 << (k >> 2);
    }
    int qc = avc_qpc[qp], c6 = qc / 6, cm = qc % 6, cqb = 15 + c6, cf = (1 << cqb) / 6; bool dcAny = false, acAny = false;
    for (int p = 0; p < 2; p++) {
        const u8* S = p ? e.V : e.U; const u8* R = p ? e.rV : e.rU; int dct[4][16];
        for (int k = 0; k < 4; k++) {
            int bx = (k & 1) * 4, by = (k >> 1) * 4, d[16];
            for (int y = 0; y < 4; y++) { usize at = (usize)(my * 8 + by + y) * Wc + mx * 8 + bx; for (int x = 0; x < 4; x++) d[y * 4 + x] = S[at + x] - R[at + x]; }
            avc_fdct(d, dct[k]);
            for (int i = 1; i < 16; i++) { cb[p][k][i] = avc_quant(dct[k][i], avc_mf[cm][avc_pos(i)], cf, cqb); if (cb[p][k][i]) acAny = true; }
            cb[p][k][0] = 0;
        }
        int f0 = dct[0][0] + dct[1][0] + dct[2][0] + dct[3][0], f1 = dct[0][0] - dct[1][0] + dct[2][0] - dct[3][0], f2 = dct[0][0] + dct[1][0] - dct[2][0] - dct[3][0], f3 = dct[0][0] - dct[1][0] - dct[2][0] + dct[3][0];
        int ff[4] = { f0, f1, f2, f3 };
        for (int i = 0; i < 4; i++) { cdc[p][i] = avc_quant(ff[i], avc_mf[cm][0], cf * 2, cqb + 1); if (cdc[p][i]) dcAny = true; }
    }
    cbpC = acAny ? 2 : dcAny ? 1 : 0;
    int cbp = cbpL | (cbpC << 4);
    if (!cbp) return false;
    // the macroblock layer
    bw_ue(b, (u32)skip); skip = 0;
    bw_ue(b, 0);                     // P_L0_16x16
    bw_se(b, 0); bw_se(b, 0);        // motion vector difference: none (the prediction is always zero motion)
    bw_ue(b, avc_inter_cbp_code[cbp]);
    int dq = qp - qpPrev; bw_se(b, dq); qpPrev = qp;
    u8* nz = e.nz + ((usize)my * e.mbw + mx) * 24;
    for (int k = 0; k < 16; k++) {
        int bx = (k >> 2 & 1) * 2 + (k & 1), by = (k >> 3) * 2 + (k >> 1 & 1);
        if (!(cbpL & (1 << (k >> 2)))) { nz[by * 4 + bx] = 0; continue; }
        int sc[16]; for (int i = 0; i < 16; i++) sc[i] = lum[k][avc_zz[i]];
        nz[by * 4 + bx] = (u8)avc_block(b, sc, 16, avc_nc(e, mx, my, top, 0, 4, bx, by));
    }
    if (cbpC) for (int p = 0; p < 2; p++) avc_block(b, cdc[p], 4, -1);
    for (int p = 0; p < 2; p++) for (int k = 0; k < 4; k++) {
        int bx = k & 1, by = k >> 1;
        if (cbpC != 2) { nz[16 + p * 4 + k] = 0; continue; }
        int sc[15]; for (int i = 0; i < 15; i++) sc[i] = cb[p][k][avc_zz[i + 1]];
        nz[16 + p * 4 + k] = (u8)avc_block(b, sc, 15, avc_nc(e, mx, my, top, 16 + p * 4, 2, bx, by));
    }
    // the reconstruction, exactly as a decoder makes it
    for (int k = 0; k < 16; k++) {
        if (!(cbpL & (1 << (k >> 2)))) continue;
        int bx = (k >> 2 & 1) * 8 + (k & 1) * 4, by = (k >> 3) * 8 + (k >> 1 & 1) * 4, d[16];
        for (int i = 0; i < 16; i++) d[i] = lum[k][i] * avc_v[qm][avc_pos(i)] * (1 << q6);
        avc_idct(d);
        for (int y = 0; y < 4; y++) { usize at = (usize)(my * 16 + by + y) * W + mx * 16 + bx; for (int x = 0; x < 4; x++) e.rY[at + x] = avc_clip(e.rY[at + x] + d[y * 4 + x]); }
    }
    if (cbpC) for (int p = 0; p < 2; p++) {
        u8* R = p ? e.rV : e.rU; const int* c = cdc[p];
        int g[4] = { c[0] + c[1] + c[2] + c[3], c[0] - c[1] + c[2] - c[3], c[0] + c[1] - c[2] - c[3], c[0] - c[1] - c[2] + c[3] };
        for (int k = 0; k < 4; k++) {
            int bx = (k & 1) * 4, by = (k >> 1) * 4, d[16];
            d[0] = (g[k] * (16 * avc_v[cm][0]) * (1 << c6)) >> 5;
            for (int i = 1; i < 16; i++) d[i] = cbpC == 2 ? cb[p][k][i] * avc_v[cm][avc_pos(i)] * (1 << c6) : 0;
            avc_idct(d);
            for (int y = 0; y < 4; y++) { usize at = (usize)(my * 8 + by + y) * Wc + mx * 8 + bx; for (int x = 0; x < 4; x++) R[at + x] = avc_clip(R[at + x] + d[y * 4 + x]); }
        }
    }
    return true;
}

// Encodes slice s of the frame started by avc_begin into its own buffer. Each slice touches only its own rows, so slices can run at once.
inline void avc_slice(AvcEnc& e, int s) {
    int top = e.row0[s], bot = e.row0[s + 1];
    u8* raw = e.buf[s] + e.bufCap[s];
    AvcBw b; b.p = raw; b.cap = e.bufCap[s]; b.n = 0; b.acc = 0; b.nb = 0; b.over = false;
    int sliceQp = e.idr ? 26 : e.qp;
    bw_ue(b, (u32)(top * e.mbw));                  // first_mb_in_slice
    bw_ue(b, e.idr ? 7 : 5);                       // I or P (every slice of the picture alike)
    bw_ue(b, 0);                                   // pps id
    bw_put(b, e.idr ? 0 : (u32)e.frameNum, 16);    // frame_num
    if (e.idr) bw_ue(b, (u32)e.idrId);
    else { bw_put(b, 0, 1); bw_put(b, 0, 1); }     // no override of the reference count; no list modification
    if (e.idr) { bw_put(b, 0, 1); bw_put(b, 0, 1); } else bw_put(b, 0, 1);   // dec_ref_pic_marking: sliding window
    bw_se(b, sliceQp - 26);
    bw_ue(b, 1);                                   // no deblocking
    int coded = 0, changed = 0;
    if (e.idr) {
        for (int i = (bot - top) * e.mbw; i > 0; i--) { bw_ue(b, 3); bw_ue(b, 0); bw_se(b, 0); bw_put(b, 1, 1); }   // I_16x16, DC prediction, nothing coded: flat grey
        coded = (bot - top) * e.mbw;
    } else {
        int skip = 0, qpPrev = sliceQp, budget = e.refineBudget * (bot - top) / e.mbh + 1, n = (bot - top) * e.mbw;
        // first pass: which macroblocks changed (converted now, marked 0x80), then which still ones to sharpen (0x40)
        for (int my = top; my < bot; my++) for (int mx = 0; mx < e.mbw; mx++) {
            u8& q = e.mbq[my * e.mbw + mx];
            if (avc_changed(e, mx, my) || e.full) { avc_convert(e, mx, my); q = (u8)(q | 0x80); changed++; }
        }
        if (changed * 4 > n || e.refineBudget <= 0) budget = 0;   // a lot is moving: spend everything on it
        int j = 0, start = e.cursor[s] % n;
        for (int got = 0; j < n && got < budget; j++) {
            int i = (start + j) % n; u8& q = e.mbq[top * e.mbw + i];
            if (!(q & 0x80) && (q == 0 || q > e.qpMin + 2)) { q = (u8)(q | 0x40); got++; }
        }
        e.cursor[s] = (start + j) % n;
        int fullQp = e.qp > e.qpMin + 4 ? e.qp : e.qpMin + 4;
        for (int my = top; my < bot; my++) for (int mx = 0; mx < e.mbw; mx++) {
            u8& q = e.mbq[my * e.mbw + mx];
            int want = (q & 0x80) ? (e.full ? fullQp : e.qp) : (q & 0x40) ? e.qpMin : 0;
            q &= 0x3F;
            if (!want) { skip++; continue; }
            if (avc_mb(e, b, mx, my, top, want, qpPrev, skip)) coded++; else skip++;
            q = (u8)want;
        }
        if (skip) bw_ue(b, (u32)skip);
    }
    bw_trail(b);
    e.coded[s] = coded; e.changed[s] = changed;
    if (b.over) { e.len[s] = -1; return; }
    e.len[s] = avc_nal(e.buf[s], e.bufCap[s], e.idr ? 5 : 1, e.idr ? 3 : 2, raw, b.n);
}

// Joins the slices into one access unit in out (a key frame starts with the SPS and PPS). Returns the byte count; 0 when nothing in the picture
// changed (no frame is made; the frame number isn't used up); -1 when it didn't fit (a key frame is made next).
inline int avc_end(AvcEnc& e, u8* out, int cap, bool* key) {
    *key = e.idr;
    int coded = 0, total = 0;
    for (int s = 0; s < e.slices; s++) { if (e.len[s] < 0) { e.needKey = true; return -1; } coded += e.coded[s]; }
    if (!e.idr && !coded) { e.full = false; return 0; }
    if (e.idr) { int h = avc_headers(e, out, cap); if (h < 0) return -1; total = h; }
    for (int s = 0; s < e.slices; s++) { if (total + e.len[s] > cap) { e.needKey = true; return -1; } mem_copy(out + total, e.buf[s], (usize)e.len[s]); total += e.len[s]; }
    if (e.idr) { e.idrId = (e.idrId + 1) & 0xFFFF; e.frameNum = 1; }
    else {
        e.frameNum = (e.frameNum + 1) & 0xFFFF;
        int budget = (int)((long long)e.kbps * 125 / e.fps);   // rate control: the next frame's quantiser from this one's size
        if (!e.full) {
            if (total > budget * 2) e.qp += 3; else if (total > budget + budget / 4) e.qp += 1;
            else if (total < budget / 2) e.qp -= 1;
            if (e.qp < e.qpMin) e.qp = e.qpMin; if (e.qp > e.qpMax) e.qp = e.qpMax;
        }
        e.full = false;
    }
    e.lastBytes = e.idr ? 0 : total;
    return total;
}
