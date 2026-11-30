// OSOVR's own AV1 encoder for the live screen view (the same job avcenc.h does for H.264, for phones that can decode AV1 and want 120 frames a second).
// Portable code: the Linux tests encode with it and compare every pixel against ffmpeg's decoders (dav1d and libaom).
//
// What it makes is a small, fast subset of AV1: profile 0, 8 bit 4:2:0, one reference frame, no loop filter, CDEF or restoration, no motion.
//   - A key frame is a flat grey picture (a few bits a 64x64 block); the frame after it fills in the whole picture as a difference from grey.
//   - Each frame is 8x8 "units". A unit whose pixels haven't changed is skipped; a changed one is coded as the difference from what the phone
//     already shows (zero motion, DCT residual, square 8/16/32 blocks), at the frame's quantiser. Quiet units coded coarsely earlier are sharpened later.
//   - Segmentation features pin every block to "last frame, zero motion", so a block costs a partition symbol, a skip flag and its coefficients.
//   - The picture is cut into tiles that are coded independently, one per thread (av1_tile).
//   - The encoder keeps the decoder's picture in one buffer and updates it with the decoder's exact integer inverse transform, so it never drifts.
// Use: av1_open; per frame av1_begin, av1_tile for every tile (any thread, each once), av1_end; av1_close.
#pragma once
#include "util.h"
#include "av1tab.h"

enum { AV1_TILES_MAX = 64, AV1_KEYQ = 90 };
static int av1_dbg = 0;   // test hook

// ---------------------------------------------------------------- bits (headers)
struct Av1Bw { u8* p; int cap, n; u32 acc; int nb; };
inline void ab_put(Av1Bw& b, u32 v, int len) {
    for (int i = len - 1; i >= 0; i--) {
        b.acc = (b.acc << 1) | ((v >> i) & 1);
        if (++b.nb == 8) { if (b.n < b.cap) b.p[b.n++] = (u8)b.acc; b.acc = 0; b.nb = 0; }
    }
}
inline void ab_align(Av1Bw& b) { while (b.nb) ab_put(b, 0, 1); }
inline void ab_trail(Av1Bw& b) { ab_put(b, 1, 1); ab_align(b); }

// ---------------------------------------------------------------- the range coder (the symbol encoder of the AV1 specification, as libaom and rav1e do it)
struct Av1Rc { u16* pre; int n, cap; u32 low, rng; int cnt; bool over; };
inline void rc_init(Av1Rc& r, u16* pre, int cap) { r.pre = pre; r.n = 0; r.cap = cap; r.low = 0; r.rng = 0x8000; r.cnt = -9; r.over = false; }
inline void rc_push(Av1Rc& r, u32 v) { if (r.n < r.cap) r.pre[r.n++] = (u16)v; else r.over = true; }
inline void rc_store(Av1Rc& r, u32 add, u32 rng) {
    u32 low = add + r.low; int c = r.cnt;
    int d = __builtin_clz(rng) - 16, s = c + d;
    if (s >= 0) {
        c += 16; u32 m = (1u << c) - 1;
        if (s >= 8) { rc_push(r, low >> c); low &= m; c -= 8; m >>= 8; }
        rc_push(r, low >> c); s = c + d - 24; low &= m;
    }
    r.low = low << d; r.rng = rng << d; r.cnt = s;
}
// symbol s of N, from a CDF as the specification writes it (increasing, cdf[N-1] = 32768, cdf[N] the adaptation counter)
static int av1_log = 0;   // test hook
inline void rc_sym(Av1Rc& r, int s, int N, const u16* cdf) {
#ifdef __linux__
    if (av1_log) fprintf(stderr, "E %d %d\n", N - 1, s);
#endif
    u32 R = r.rng;
    u32 fl = s > 0 ? 32768u - cdf[s - 1] : 32768u, fh = 32768u - cdf[s];
    u32 u = s > 0 ? (((R >> 8) * (fl >> 6)) >> 1) + 4u * (u32)(N - s) : R;
    u32 v = (((R >> 8) * (fh >> 6)) >> 1) + 4u * (u32)(N - 1 - s);
    rc_store(r, R - u, u - v);
}
static const u16 av1_half[3] = { 16384, 32768, 0 };
inline void rc_bit(Av1Rc& r, int b) { rc_sym(r, b, 2, av1_half); }
inline void rc_lit(Av1Rc& r, u32 v, int bits) { for (int i = bits - 1; i >= 0; i--) rc_bit(r, (v >> i) & 1); }
inline void cdf_upd(u16* c, int N, int s) {
    int cnt = c[N];
    int rate = 3 + (cnt > 15) + (cnt > 31) + (N >= 4 ? 2 : 1);
    int tmp = 0;
    for (int i = 0; i < N - 1; i++) {
        if (i == s) tmp = 32768;
        int v = c[i];
        if (tmp < v) c[i] = (u16)(v - ((v - tmp) >> rate)); else c[i] = (u16)(v + ((tmp - v) >> rate));
    }
    c[N] = (u16)(cnt + (cnt < 32));
}
// ends the tile: writes the bytes (carries resolved) to out, returns their count (-1: didn't fit)
inline int rc_done(Av1Rc& r, u8* out, int cap) {
    u32 l = r.low; int c = r.cnt, s = 10; u32 m = 0x3FFF;
    u32 e = ((l + m) & ~m) | (m + 1);
    s += c;
    if (s > 0) {
        u32 n = (1u << (c + 16)) - 1;
        do { rc_push(r, e >> (c + 16)); e &= n; s -= 8; c -= 8; n >>= 8; } while (s > 0);
    }
    if (r.over || r.n > cap) return -1;
    u32 carry = 0; int offs = r.n;
    while (offs > 0) { offs--; carry += r.pre[offs]; out[offs] = (u8)carry; carry >>= 8; }
    return r.n;
}

// ---------------------------------------------------------------- the probability tables a tile adapts as it goes
struct Av1Cdf {
    u16 part8[4][5], part16[4][11], part32[4][11], part64[4][11], skip[3][3], kfy[14], uvna[14], uvca[15], txt3[4][3];
    u16 txb[5][13][3], eob16[2][2][6], eob64[2][2][8], eob256[2][2][10], eob1024[2][12];
    u16 eobx[5][2][9][3], dcs[2][3][3], cbe[5][2][4][4], cb[5][2][42][5], br[5][2][21][5];
};
inline void av1_cdf_init(Av1Cdf& c, int cls) {
    mem_copy(c.part8, av1_d_part8, sizeof c.part8); mem_copy(c.part16, av1_d_part16, sizeof c.part16);
    mem_copy(c.part32, av1_d_part32, sizeof c.part32); mem_copy(c.part64, av1_d_part64, sizeof c.part64);
    mem_copy(c.skip, av1_d_skip, sizeof c.skip); mem_copy(c.kfy, av1_d_kfy, sizeof c.kfy);
    mem_copy(c.uvna, av1_d_uvna, sizeof c.uvna); mem_copy(c.uvca, av1_d_uvca, sizeof c.uvca); mem_copy(c.txt3, av1_d_txt3, sizeof c.txt3);
    mem_copy(c.txb, av1_d_txb[cls], sizeof c.txb); mem_copy(c.eob16, av1_d_eob16[cls], sizeof c.eob16);
    mem_copy(c.eob64, av1_d_eob64[cls], sizeof c.eob64); mem_copy(c.eob256, av1_d_eob256[cls], sizeof c.eob256);
    mem_copy(c.eob1024, av1_d_eob1024[cls], sizeof c.eob1024); mem_copy(c.eobx, av1_d_eobx[cls], sizeof c.eobx);
    mem_copy(c.dcs, av1_d_dcs[cls], sizeof c.dcs); mem_copy(c.cbe, av1_d_cbe[cls], sizeof c.cbe);
    mem_copy(c.cb, av1_d_cb[cls], sizeof c.cb); mem_copy(c.br, av1_d_br[cls], sizeof c.br);
}

// ---------------------------------------------------------------- tables built once: the inverse transform's cosines, the forward transform's matrices
static int av1_C[256], av1_S[256];
static float av1_odd[6][16][16];   // [log2 N][k][i]: the odd outputs of a DCT of length N from the differences b[i] = x[i] - x[N-1-i]
static bool av1_tabs_ready = false;
inline int av1_cosq(int a) {
    int a2 = a & 255;
    if (a2 <= 64) return av1_cos128[a2];
    if (a2 <= 128) return -av1_cos128[128 - a2];
    if (a2 <= 192) return -av1_cos128[a2 - 128];
    return av1_cos128[256 - a2];
}
inline void av1_init_tables() {
    if (av1_tabs_ready) return;
    for (int a = 0; a < 256; a++) { av1_C[a] = av1_cosq(a); av1_S[a] = av1_cosq(a - 64); }
    static const float sc[6] = { 0, 1.0f, 0.70710678f, 0.5f, 0.35355339f, 0.25f };   // sqrt(2 / N) for N = 2^lg
    for (int lg = 1; lg <= 5; lg++) {
        int N = 1 << lg, h = N / 2;
        for (int k = 0; k < h; k++) for (int i = 0; i < h; i++) {
            int m = ((2 * i + 1) * (2 * k + 1)) % (4 * N);           // angle m * pi / (2N), in units of pi / 128
            av1_odd[lg][k][i] = sc[lg] * (float)av1_cosq(m * (128 / (2 * N))) / 4096.0f;
        }
    }
    av1_tabs_ready = true;
}
inline void av1_fdct1(const float* x, float* u, int lg) {   // orthonormal DCT-II of length 2^lg
    int N = 1 << lg;
    if (N == 1) { u[0] = x[0]; return; }
    int h = N / 2; float a[16], b[16], ue[16];
    for (int i = 0; i < h; i++) { a[i] = x[i] + x[N - 1 - i]; b[i] = x[i] - x[N - 1 - i]; }
    av1_fdct1(a, ue, lg - 1);
    for (int k = 0; k < h; k++) {
        u[2 * k] = ue[k] * 0.70710678f;
        const float* m = av1_odd[lg][k]; float s = 0;
        for (int i = 0; i < h; i++) s += b[i] * m[i];
        u[2 * k + 1] = s;
    }
}
inline void av1_fdct2(float* f, int lg) {   // in place; result[i * n + j]: i the vertical frequency, j the horizontal one
    int n = 1 << lg; float t[32], o[32];
    for (int i = 0; i < n; i++) { av1_fdct1(f + i * n, o, lg); for (int j = 0; j < n; j++) f[i * n + j] = o[j]; }
    for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) t[i] = f[i * n + j];
        av1_fdct1(t, o, lg);
        for (int i = 0; i < n; i++) f[i * n + j] = o[i];
    }
}

// ---------------------------------------------------------------- the decoder's inverse transform (7.13.2 and 7.13.3 of the specification), integer exact
inline int av1_brev(int bits, int x) { int t = 0; for (int i = 0; i < bits; i++) t |= ((x >> i) & 1) << (bits - 1 - i); return t; }
inline int av1_r2(int x, int n) { return (x + (1 << (n - 1))) >> n; }
// The butterfly network of 7.13.2, recorded once per size as a flat op list so the hot loop does no index arithmetic.
struct Av1Op { short a, b; int c, s; u8 kind, flip; };   // kind 0: rotation, 1: add/sub with clamp
static Av1Op av1_ops[6][256]; static int av1_nops[6]; static u8 av1_perm[6][32];
struct Av1Rec {
    Av1Op* o; int k;
    void B(int a, int b, int ang, int flip) { Av1Op& p = o[k++]; p.kind = 0; p.a = (short)a; p.b = (short)b; p.c = av1_C[ang & 255]; p.s = av1_S[ang & 255]; p.flip = (u8)flip; }
    void H(int a, int b, int flip) { Av1Op& p = o[k++]; p.kind = 1; if (flip) { int t = a; a = b; b = t; } p.a = (short)a; p.b = (short)b; p.c = p.s = 0; p.flip = 0; }
};
inline void av1_record(int n) {
    Av1Rec R; R.o = av1_ops[n]; R.k = 0;
    int N = 1 << n; for (int i = 0; i < N; i++) av1_perm[n][i] = (u8)av1_brev(n, i);
    if (n >= 5) for (int i = 0; i < 8; i++) R.B(16 + i, 31 - i, 6 + (av1_brev(3, 7 - i) << 3), 0);
    if (n >= 4) for (int i = 0; i < 4; i++) R.B(8 + i, 15 - i, 12 + (av1_brev(2, 3 - i) << 4), 0);
    if (n >= 5) for (int i = 0; i < 8; i++) R.H(16 + 2 * i, 17 + 2 * i, i & 1);
    if (n >= 3) for (int i = 0; i < 2; i++) R.B(4 + i, 7 - i, 56 - 32 * i, 0);
    if (n >= 4) for (int i = 0; i < 4; i++) R.H(8 + 2 * i, 9 + 2 * i, i & 1);
    if (n >= 5) for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) R.B(30 - 4 * i - j, 17 + 4 * i + j, 24 + (j << 6) + ((1 - i) << 5), 1);
    for (int i = 0; i < 2; i++) R.B(2 * i, 2 * i + 1, 32 + 16 * i, 1 - i);
    if (n >= 3) for (int i = 0; i < 2; i++) R.H(4 + 2 * i, 5 + 2 * i, i);
    if (n >= 4) for (int i = 0; i < 2; i++) R.B(14 - i, 9 + i, 48 + 64 * i, 1);
    if (n >= 5) for (int i = 0; i < 4; i++) for (int j = 0; j < 2; j++) R.H(16 + 4 * i + j, 19 + 4 * i - j, i & 1);
    for (int i = 0; i < 2; i++) R.H(i, 3 - i, 0);
    if (n >= 3) R.B(6, 5, 32, 1);
    if (n >= 4) for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) R.H(8 + 4 * i + j, 11 + 4 * i - j, i);
    if (n >= 5) for (int i = 0; i < 4; i++) R.B(29 - i, 18 + i, 48 + (i >> 1) * 64, 1);
    if (n >= 3) for (int i = 0; i < 4; i++) R.H(i, 7 - i, 0);
    if (n >= 4) for (int i = 0; i < 2; i++) R.B(13 - i, 10 + i, 32, 1);
    if (n >= 5) for (int i = 0; i < 2; i++) for (int j = 0; j < 4; j++) R.H(16 + i * 8 + j, 23 + i * 8 - j, i);
    if (n >= 4) for (int i = 0; i < 8; i++) R.H(i, 15 - i, 0);
    if (n >= 5) for (int i = 0; i < 4; i++) R.B(27 - i, 20 + i, 32, 1);
    if (n >= 5) for (int i = 0; i < 16; i++) R.H(i, 31 - i, 0);
    av1_nops[n] = R.k;
}
static bool av1_ops_ready = false;
inline void av1_init_ops() { if (av1_ops_ready) return; for (int n = 2; n <= 5; n++) av1_record(n); av1_ops_ready = true; }
struct Av1Tx {
    int T[32];
    void idct(int n, int r) {   // n = log2 length (2..5), r = clamp range in bits
        int N = 1 << n, lim = 1 << (r - 1), cp[32];
        for (int i = 0; i < N; i++) cp[i] = T[i];
        const u8* pm = av1_perm[n]; for (int i = 0; i < N; i++) T[i] = cp[pm[i]];
        const Av1Op* o = av1_ops[n]; int cnt = av1_nops[n];
        for (int k = 0; k < cnt; k++, o++) {
            if (o->kind == 0) {
                int ta = T[o->a], tb = T[o->b];
                int x = (ta * o->c - tb * o->s + 2048) >> 12, y = (ta * o->s + tb * o->c + 2048) >> 12;
                if (o->flip) { T[o->a] = y; T[o->b] = x; } else { T[o->a] = x; T[o->b] = y; }
            } else {
                int x = T[o->a], y = T[o->b], p = x + y, q = x - y;
                T[o->a] = p < -lim ? -lim : p > lim - 1 ? lim - 1 : p;
                T[o->b] = q < -lim ? -lim : q > lim - 1 ? lim - 1 : q;
            }
        }
    }
};
// Adds the inverse transform of dq (n x n, [row][col], already dequantised) to the picture block at p (stride st); rows after maxRow are zero.
inline void av1_recon_block(u8* p, int st, const int* dq, int lg, int maxRow, bool dcOnly) {
    int n = 1 << lg, rowShift = lg == 2 ? 0 : lg == 3 ? 1 : 2;
    if (dcOnly) {   // one coefficient: every output of each 1-D pass is the same number (exact, see the butterfly network)
        int v = av1_r2(dq[0] * 2896, 12); v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
        v = rowShift ? av1_r2(v, rowShift) : v; v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
        int w = av1_r2(v * 2896, 12); w = w < -32768 ? -32768 : w > 32767 ? 32767 : w;
        int add = av1_r2(w, 4);
        for (int i = 0; i < n; i++) for (int j = 0; j < n; j++) { int x = p[i * st + j] + add; p[i * st + j] = (u8)(x < 0 ? 0 : x > 255 ? 255 : x); }
        return;
    }
    Av1Tx tx; int res[32 * 32];
    for (int i = 0; i < n; i++) {
        if (i > maxRow) { for (int j = 0; j < n; j++) res[i * n + j] = 0; continue; }
        for (int j = 0; j < n; j++) tx.T[j] = dq[i * n + j];
        tx.idct(lg, 16);
        for (int j = 0; j < n; j++) { int v = rowShift ? av1_r2(tx.T[j], rowShift) : tx.T[j]; res[i * n + j] = v < -32768 ? -32768 : v > 32767 ? 32767 : v; }
    }
    for (int j = 0; j < n; j++) {
        for (int i = 0; i < n; i++) tx.T[i] = res[i * n + j];
        tx.idct(lg, 16);
        for (int i = 0; i < n; i++) {
            int v = p[i * st + j] + av1_r2(tx.T[i], 4);
            p[i * st + j] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
    }
}

// ---------------------------------------------------------------- the encoder
struct Av1Enc;
struct Av1Tile {
    Av1Enc* e;
    Av1Rc rc; Av1Cdf cdf; bool adapt;
    u16* pre; u8* out; int cap, len;
    int r0, r1, c0, c1;                 // the tile, in 4x4 units
    u8 *aLevel[3], *aDc[3], *aSkip, *aLog2;   // above contexts, by absolute column in 4x4 units of the plane
    u8 lLevel[3][16], lDc[3][16], lSkip[16], lLog2[16];
    int coded, changed, cursor;
    float fb[1024]; int Q[3][1024]; int eob[3];
    u8 lv[1024 + 64];
};
struct Av1Enc {
    int cw, ch, fps, kbps, qMin, qMax;
    int miCols, miRows, sbCols, sbRows, uCols, uRows;
    int colsLog2, rowsLog2, tileCols, tileRows, nTiles, colStart[65], rowStart[65];
    int sy, sc;                          // plane strides
    u8 *Y, *U, *V;                       // the source picture (changed units only are converted)
    u8 *rY, *rU, *rV;                    // what the decoder has
    u32* prev; u8* mbq; u8* ufl;         // last source (BGRA), per unit: quantiser it was last coded at; per unit this frame: 1 changed, 2 to sharpen
    Av1Tile* tiles;
    int qidx, fq, cls, lastBytes, refineBudget;
    bool key, full, needKey, adapt, withTd;
    const u32* src; int srcStride;
};

inline int av1_tile_log2(int blk, int target) { int k = 0; while ((blk << k) < target) k++; return k; }
inline int av1_imin(int a, int b) { return a < b ? a : b; }
inline int av1_imax(int a, int b) { return a > b ? a : b; }

inline void av1_close(Av1Enc& e) {
    if (e.tiles) {
        for (int i = 0; i < e.nTiles; i++) { Av1Tile& t = e.tiles[i]; if (t.pre) mem_free(t.pre); if (t.out) mem_free(t.out); if (t.aLevel[0]) mem_free(t.aLevel[0]); }
        mem_free(e.tiles);
    }
    void* p[] = { e.Y, e.U, e.V, e.rY, e.rU, e.rV, e.prev, e.mbq, e.ufl };
    for (void* q : p) if (q) mem_free(q);
    mem_zero(&e, sizeof e);
}
// The quantiser index whose step matches H.264's quantiser qp (so the two encoders can share a rate setting).
inline int av1_qidx_for_qp(int qp) {
    double target = 5.0; for (int i = 0; i < qp; i++) target *= 1.122462;   // 8 * 0.625 * 2^(qp/6)
    int best = 4; double bd = 1e9;
    for (int q = 4; q < 256; q++) { double d = (double)av1_acq[q] - target; if (d < 0) d = -d; if (d < bd) { bd = d; best = q; } }
    return best;
}
// The AV1 level (seq_level_idx) that holds this picture size and frame rate: for the codec string 'av01.0.LLM.08'.
inline int av1_level_idx(int w, int h, int fps) {   // seq_level_idx 12 = 5.0 ... 17 = 6.1 (picture size and luma sample rate limits of Annex A)
    static const int idx[] = { 0, 1, 4, 5, 8, 9, 12, 13, 14, 15, 16, 17, 18 };
    static const long long pic[] = { 147456, 278784, 665856, 1065024, 2228224, 2228224, 8912896, 8912896, 8912896, 8912896, 35651584, 35651584, 35651584 };
    static const long long rate[] = { 4423680, 8363520, 19975680, 31950720, 66846720, 133693440, 267386880, 534773760, 1069547520, 1069547520, 1069547520, 2139095040, 4278190080 };
    for (int i = 0; i < 13; i++) if ((long long)w * h <= pic[i] && (long long)w * h * fps <= rate[i]) return idx[i];
    return 18;
}
// cw x ch: the picture (even sizes). tiles: about how many tiles (threads) to cut it into, 1..64. qMin: the finest quantiser index it may reach.
inline bool av1_open(Av1Enc& e, int cw, int ch, int fps, int kbps, int qMin, int tilesWanted) {
    av1_close(e); av1_init_tables(); av1_init_ops();
    if (cw < 16 || ch < 16 || cw > 4096 || ch > 2304) return false;
    e.cw = cw; e.ch = ch; e.fps = fps < 1 ? 60 : fps; e.kbps = kbps;
    e.qMin = qMin < 8 ? 8 : qMin > 200 ? 200 : qMin; e.qMax = 250; e.qidx = e.qMin + 30; if (e.qidx > e.qMax) e.qidx = e.qMax;
    e.miCols = 2 * ((cw + 7) >> 3); e.miRows = 2 * ((ch + 7) >> 3);
    e.sbCols = (e.miCols + 15) >> 4; e.sbRows = (e.miRows + 15) >> 4; e.uCols = e.miCols / 2; e.uRows = e.miRows / 2;
    e.sy = e.sbCols * 64; e.sc = e.sbCols * 32;
    usize py = (usize)e.sy * e.sbRows * 64, pc = (usize)e.sc * e.sbRows * 32;
    e.Y = (u8*)mem_alloc(py); e.U = (u8*)mem_alloc(pc); e.V = (u8*)mem_alloc(pc);
    e.rY = (u8*)mem_alloc(py); e.rU = (u8*)mem_alloc(pc); e.rV = (u8*)mem_alloc(pc);
    e.prev = (u32*)mem_alloc((usize)e.uCols * 8 * e.uRows * 8 * 4); e.mbq = (u8*)mem_alloc((usize)e.uCols * e.uRows); e.ufl = (u8*)mem_alloc((usize)e.uCols * e.uRows);
    if (!e.Y || !e.U || !e.V || !e.rY || !e.rU || !e.rV || !e.prev || !e.mbq || !e.ufl) { av1_close(e); return false; }
    // tile layout, exactly as the specification derives it from the increments we signal
    if (tilesWanted < 1) tilesWanted = 1; if (tilesWanted > AV1_TILES_MAX) tilesWanted = AV1_TILES_MAX;
    int maxCols = av1_tile_log2(1, av1_imin(e.sbCols, 64)), maxRows = av1_tile_log2(1, av1_imin(e.sbRows, 64));
    int minCols = av1_tile_log2(64, e.sbCols), minTiles = av1_imax(minCols, av1_tile_log2(2304, e.sbRows * e.sbCols));
    int tl2 = av1_tile_log2(1, tilesWanted);
    e.colsLog2 = av1_imax(minCols, av1_imin(maxCols, (tl2 + 1) / 2));
    int minRows = av1_imax(minTiles - e.colsLog2, 0);
    e.rowsLog2 = av1_imax(minRows, av1_imin(maxRows, tl2 - e.colsLog2 > 0 ? tl2 - e.colsLog2 : 0));
    int tw = (e.sbCols + (1 << e.colsLog2) - 1) >> e.colsLog2, i = 0;
    for (int s = 0; s < e.sbCols; s += tw) e.colStart[i++] = s << 4;
    e.tileCols = i; e.colStart[i] = e.miCols;
    int th = (e.sbRows + (1 << e.rowsLog2) - 1) >> e.rowsLog2; i = 0;
    for (int s = 0; s < e.sbRows; s += th) e.rowStart[i++] = s << 4;
    e.tileRows = i; e.rowStart[i] = e.miRows;
    e.nTiles = e.tileCols * e.tileRows;
    if (e.nTiles > AV1_TILES_MAX) { av1_close(e); return false; }
    e.tiles = (Av1Tile*)mem_alloc(sizeof(Av1Tile) * (usize)e.nTiles);
    if (!e.tiles) { av1_close(e); return false; }
    int ctxLen = e.sbCols * 16 + 32;
    for (int k = 0; k < e.nTiles; k++) {
        Av1Tile& t = e.tiles[k]; t.e = &e;
        t.r0 = e.rowStart[k / e.tileCols]; t.r1 = e.rowStart[k / e.tileCols + 1]; t.c0 = e.colStart[k % e.tileCols]; t.c1 = e.colStart[k % e.tileCols + 1];
        long long px = (long long)(t.r1 - t.r0 + 16) * (t.c1 - t.c0 + 16) * 16;
        t.cap = (int)(px + px / 2 + 4096);
        t.pre = (u16*)mem_alloc((usize)t.cap * 2); t.out = (u8*)mem_alloc((usize)t.cap);
        u8* a = (u8*)mem_alloc((usize)ctxLen * 8);
        if (!t.pre || !t.out || !a) { if (a) mem_free(a); av1_close(e); return false; }
        for (int p = 0; p < 3; p++) { t.aLevel[p] = a + (usize)ctxLen * p; t.aDc[p] = a + (usize)ctxLen * (3 + p); }
        t.aSkip = a + (usize)ctxLen * 6; t.aLog2 = a + (usize)ctxLen * 7;
    }
    e.adapt = true; e.needKey = true;
    return true;
}
inline bool av1_matches(const Av1Enc& e, int cw, int ch) { return e.Y && e.cw == cw && e.ch == ch; }

// ---------------------------------------------------------------- headers
inline int av1_leb(u8* o, u32 v) { int n = 0; do { u8 b = v & 127; v >>= 7; if (v) b |= 128; o[n++] = b; } while (v); return n; }
inline int av1_seq_obu(const Av1Enc& e, u8* out, int cap) {
    u8 pl[64]; Av1Bw b; b.p = pl; b.cap = 64; b.n = 0; b.acc = 0; b.nb = 0;
    int lvl = av1_level_idx(e.cw, e.ch, e.fps);
    ab_put(b, 0, 3); ab_put(b, 0, 1); ab_put(b, 0, 1);              // profile 0, not a still picture, full header
    ab_put(b, 0, 1);                                                // no timing info
    ab_put(b, 0, 1);                                                // no initial display delay
    ab_put(b, 0, 5);                                                // one operating point
    ab_put(b, 0, 12); ab_put(b, (u32)lvl, 5); if (lvl > 7) ab_put(b, 0, 1);   // all layers; level; main tier
    ab_put(b, 15, 4); ab_put(b, 15, 4);                             // 16 bits for the size fields
    ab_put(b, (u32)(e.cw - 1), 16); ab_put(b, (u32)(e.ch - 1), 16);
    ab_put(b, 0, 1);                                                // no frame ids
    ab_put(b, 0, 1);                                                // 64x64 superblocks
    ab_put(b, 0, 1); ab_put(b, 0, 1);                               // no filter intra, no intra edge filter
    ab_put(b, 0, 1); ab_put(b, 0, 1); ab_put(b, 0, 1); ab_put(b, 0, 1);   // no interintra, masked compound, warped motion, dual filter
    ab_put(b, 0, 1);                                                // no order hints
    ab_put(b, 0, 1); ab_put(b, 0, 1);                               // screen content tools: not chosen per frame, forced off
    ab_put(b, 0, 1); ab_put(b, 0, 1); ab_put(b, 0, 1);              // no superres, CDEF, restoration
    ab_put(b, 0, 1); ab_put(b, 0, 1);                               // 8 bit, not monochrome
    ab_put(b, 1, 1); ab_put(b, 6, 8); ab_put(b, 6, 8); ab_put(b, 6, 8);   // colour description: BT.601
    ab_put(b, 0, 1);                                                // limited range
    ab_put(b, 0, 2);                                                // chroma sample position unknown
    ab_put(b, 0, 1);                                                // no separate U/V deltas
    ab_put(b, 0, 1);                                                // no film grain
    ab_trail(b);
    if (cap < b.n + 4) return -1;
    int o = 0; out[o++] = (u8)((1 << 3) | 2); o += av1_leb(out + o, (u32)b.n);
    for (int i = 0; i < b.n; i++) out[o++] = pl[i];
    return o;
}
inline void av1_frame_hdr(const Av1Enc& e, Av1Bw& b, bool key) {
    ab_put(b, 0, 1);                                    // show_existing_frame
    ab_put(b, key ? 0 : 1, 2);                          // frame_type
    ab_put(b, 1, 1);                                    // show_frame
    if (!key) ab_put(b, 0, 1);                          // error_resilient_mode (a key frame's is implied)
    ab_put(b, e.adapt ? 0 : 1, 1);                      // disable_cdf_update
    ab_put(b, 0, 1);                                    // frame_size_override_flag
    if (!key) { ab_put(b, 0, 3); ab_put(b, 1, 8); }     // primary_ref_frame 0; refresh slot 0 only (a key frame's refresh is implied)
    if (key) ab_put(b, 0, 1);                           // render size = frame size
    else {
        for (int i = 0; i < 7; i++) ab_put(b, 0, 3);    // every reference is slot 0
        ab_put(b, 0, 1);                                // render size
        ab_put(b, 0, 1);                                // allow_high_precision_mv
        ab_put(b, 0, 1); ab_put(b, 0, 2);               // not switchable; EIGHTTAP
        ab_put(b, 0, 1);                                // is_motion_mode_switchable
    }
    if (e.adapt) ab_put(b, 1, 1);                       // disable_frame_end_update_cdf: the next frame starts from the key frame's tables
    // tile_info
    ab_put(b, 1, 1);                                    // uniform spacing
    { int maxC = av1_tile_log2(1, av1_imin(e.sbCols, 64)), minC = av1_tile_log2(64, e.sbCols), cur = minC;
      while (cur < maxC) { int more = cur < e.colsLog2; ab_put(b, (u32)more, 1); if (more) cur++; else break; }
      int minTiles = av1_imax(minC, av1_tile_log2(2304, e.sbRows * e.sbCols)), minR = av1_imax(minTiles - e.colsLog2, 0), maxR = av1_tile_log2(1, av1_imin(e.sbRows, 64));
      cur = minR;
      while (cur < maxR) { int more = cur < e.rowsLog2; ab_put(b, (u32)more, 1); if (more) cur++; else break; } }
    if (e.colsLog2 > 0 || e.rowsLog2 > 0) { ab_put(b, 0, e.colsLog2 + e.rowsLog2); ab_put(b, 3, 2); }   // context_update_tile_id; tile sizes in 4 bytes
    // quantization_params
    ab_put(b, (u32)e.fq, 8); ab_put(b, 0, 1); ab_put(b, 0, 1); ab_put(b, 0, 1); ab_put(b, 0, 1);   // base_q_idx; no deltas; no matrices
    // segmentation_params
    if (key) ab_put(b, 0, 1);
    else {
        ab_put(b, 1, 1); ab_put(b, 0, 1); ab_put(b, 1, 1);   // enabled; keep the map; new feature data
        for (int s = 0; s < 8; s++) for (int f = 0; f < 8; f++) {
            if (s == 0 && f == 5) { ab_put(b, 1, 1); ab_put(b, 1, 3); }   // segment 0: reference frame = LAST
            else if (s == 0 && f == 7) ab_put(b, 1, 1);                   // segment 0: global motion (zero)
            else ab_put(b, 0, 1);
        }
    }
    ab_put(b, 0, 1);                                    // delta_q_present
    ab_put(b, 0, 6); ab_put(b, 0, 6); ab_put(b, 0, 3); ab_put(b, 0, 1);   // loop filter: off; sharpness 0; no deltas
    ab_put(b, 0, 1);                                    // tx_mode: the largest
    if (!key) ab_put(b, 0, 1);                          // reference_select
    ab_put(b, 1, 1);                                    // reduced_tx_set
    if (!key) for (int i = 0; i < 7; i++) ab_put(b, 0, 1);   // no global motion
}

// ---------------------------------------------------------------- one frame
inline int av1_unit_changed(Av1Enc& e, int ux, int uy);
inline void av1_begin_cdf_class(Av1Enc& e) { e.cls = AV1_KEYQ <= 20 ? 0 : AV1_KEYQ <= 60 ? 1 : AV1_KEYQ <= 120 ? 2 : 3; }
inline bool av1_begin(Av1Enc& e, const u32* bgra, int stride, bool key) {
    e.src = bgra; e.srcStride = stride;
    e.key = key || e.needKey; e.needKey = false;
    av1_begin_cdf_class(e);
    if (e.key) {
        mem_zero(e.mbq, (usize)e.uCols * e.uRows);
        for (usize i = 0; i < (usize)e.sy * e.sbRows * 64; i++) e.rY[i] = 128;
        for (usize i = 0; i < (usize)e.sc * e.sbRows * 32; i++) { e.rU[i] = 128; e.rV[i] = 128; }
        e.full = true; e.fq = AV1_KEYQ;
    } else e.fq = e.qidx;
    int spare = (int)((long long)e.kbps * 125 / e.fps) - e.lastBytes;
    e.refineBudget = e.key || e.full ? 0 : spare > 0 ? spare / 100 : 0;
    int cap = e.uCols * e.uRows / 32; if (e.refineBudget > cap) e.refineBudget = cap;
    return e.key;
}

// ---- source: change detection and conversion (BT.601, limited range) of one 8x8 unit
inline bool av1_changed(Av1Enc& e, int ux, int uy) {
    bool diff = false; int pw = e.uCols * 8;
    for (int y = 0; y < 8; y++) {
        int sy = av1_imin(uy * 8 + y, e.ch - 1);
        const u32* s = e.src + (usize)sy * e.srcStride; u32* p = e.prev + (usize)(uy * 8 + y) * pw + ux * 8;
        for (int x = 0; x < 8; x++) { u32 v = s[av1_imin(ux * 8 + x, e.cw - 1)]; if (v != p[x]) { diff = true; p[x] = v; } }
    }
    return diff;
}
inline void av1_convert(Av1Enc& e, int ux, int uy) {
    int pw = e.uCols * 8;
    for (int y = 0; y < 8; y++) {
        const u32* p = e.prev + (usize)(uy * 8 + y) * pw + ux * 8; u8* o = e.Y + (usize)(uy * 8 + y) * e.sy + ux * 8;
        for (int x = 0; x < 8; x++) { u32 v = p[x]; int r = (v >> 16) & 255, g = (v >> 8) & 255, b = v & 255; o[x] = (u8)(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16); }
    }
    for (int y = 0; y < 4; y++) {
        const u32* p0 = e.prev + (usize)(uy * 8 + y * 2) * pw + ux * 8; const u32* p1 = p0 + pw;
        u8* uo = e.U + (usize)(uy * 4 + y) * e.sc + ux * 4; u8* vo = e.V + (usize)(uy * 4 + y) * e.sc + ux * 4;
        for (int x = 0; x < 4; x++) {
            u32 a = p0[x * 2], b2 = p0[x * 2 + 1], c = p1[x * 2], d = p1[x * 2 + 1];
            int b = (a & 255) + (b2 & 255) + (c & 255) + (d & 255), g = ((a >> 8) & 255) + ((b2 >> 8) & 255) + ((c >> 8) & 255) + ((d >> 8) & 255), r = ((a >> 16) & 255) + ((b2 >> 16) & 255) + ((c >> 16) & 255) + ((d >> 16) & 255);
            uo[x] = (u8)(((-38 * r - 74 * g + 112 * b + 512) >> 10) + 128);
            vo[x] = (u8)(((112 * r - 94 * g - 18 * b + 512) >> 10) + 128);
        }
    }
}

// ---- symbols
inline void av1_sym(Av1Tile& t, int s, u16* cdf, int N) { rc_sym(t.rc, s, N, cdf); if (t.adapt) cdf_upd(cdf, N, s); }
inline void av1_put_part(Av1Tile& t, int r, int c, int bsl, bool hasRows, bool hasCols, int part) {
    int availU = r > t.r0, availL = c > t.c0;
    int ctx = (availL && t.lLog2[r & 15] < bsl) * 2 + (availU && t.aLog2[c] < bsl);
    u16* cdf = bsl == 1 ? t.cdf.part8[ctx] : bsl == 2 ? t.cdf.part16[ctx] : bsl == 3 ? t.cdf.part32[ctx] : t.cdf.part64[ctx];
    int N = bsl == 1 ? 4 : 10;
    if (hasRows && hasCols) { av1_sym(t, part, cdf, N); return; }
    if (!hasRows && !hasCols) return;                       // the split is implied
    #define PR(k) ((k) == 0 ? (int)cdf[0] : (int)cdf[k] - (int)cdf[(k) - 1])
    int psum = hasCols ? PR(2) + PR(3) + PR(4) + PR(6) + PR(7) + PR(9)       // split_or_horz: vertical kinds count as the split
                       : PR(1) + PR(3) + PR(4) + PR(5) + PR(6) + PR(8);      // split_or_vert
    #undef PR
    u16 c3[3] = { (u16)(32768 - psum), 32768, 0 };
    rc_sym(t.rc, 1, 2, c3);                                 // always the split
}
inline void av1_mark(Av1Tile& t, int r, int c, int bsl, int skip) {
    int n = 1 << bsl;
    for (int i = 0; i < n; i++) { t.aLog2[c + i] = (u8)bsl; t.aSkip[c + i] = (u8)skip; t.lLog2[(r + i) & 15] = (u8)bsl; t.lSkip[(r + i) & 15] = (u8)skip; }
}
// a skipped block clears the level and dc contexts under it (reset_block_context)
inline void av1_reset_ctx(Av1Tile& t, int r, int c, int bsl) {
    int n = 1 << bsl;
    for (int i = 0; i < n; i++) { t.aLevel[0][c + i] = 0; t.aDc[0][c + i] = 0; t.lLevel[0][(r + i) & 15] = 0; t.lDc[0][(r + i) & 15] = 0; }
    for (int i = 0; i < n / 2; i++) for (int p = 1; p < 3; p++) { t.aLevel[p][c / 2 + i] = 0; t.aDc[p][c / 2 + i] = 0; t.lLevel[p][(r / 2 + i) & 15] = 0; t.lDc[p][(r / 2 + i) & 15] = 0; }
}

// ---- one transform block's coefficients (the syntax of coeffs() for a DCT_DCT block with the default scan)
inline const u16* av1_scan_of(int lg) { return lg == 2 ? av1_scan4 : lg == 3 ? av1_scan8 : lg == 4 ? av1_scan16 : av1_scan32; }
inline void av1_coeffs(Av1Tile& t, int plane, int x4, int y4, int lg, const int* Q, int eob) {
    Av1Enc& e = *t.e;
    int n = 1 << lg, w4 = n >> 2, txCtx = lg - 2, ptype = plane > 0;
    int maxX4 = plane ? e.miCols >> 1 : e.miCols, maxY4 = plane ? e.miRows >> 1 : e.miRows;
    // all_zero
    int ctx;
    if (plane == 0) ctx = 0;
    else {
        int above = 0, left = 0;
        for (int i = 0; i < w4; i++) if (x4 + i < maxX4) above |= t.aLevel[plane][x4 + i] | t.aDc[plane][x4 + i];
        for (int i = 0; i < w4; i++) if (y4 + i < maxY4) left |= t.lLevel[plane][(y4 + i) & 15] | t.lDc[plane][(y4 + i) & 15];
        ctx = 7 + (above != 0) + (left != 0);
    }
    av1_sym(t, eob == 0, t.cdf.txb[txCtx][ctx], 2);
    int cul = 0, dcCat = 0;
    if (eob) {
        if (plane == 0) av1_sym(t, 1, t.cdf.txt3[txCtx], 2);        // inter_tx_type: DCT_DCT out of {IDTX, DCT_DCT}
        const u16* scan = av1_scan_of(lg);
        int eobPt = eob < 2 ? eob : 31 - __builtin_clz((unsigned)(eob - 1)) + 2;
        if (lg == 2) av1_sym(t, eobPt - 1, t.cdf.eob16[ptype][0], 5);
        else if (lg == 3) av1_sym(t, eobPt - 1, t.cdf.eob64[ptype][0], 7);
        else if (lg == 4) av1_sym(t, eobPt - 1, t.cdf.eob256[ptype][0], 9);
        else av1_sym(t, eobPt - 1, t.cdf.eob1024[ptype], 11);
        if (eobPt >= 3) {
            int base = (1 << (eobPt - 2)) + 1, rem = eob - base, sh = eobPt - 3;
            av1_sym(t, (rem >> sh) & 1, t.cdf.eobx[txCtx][ptype][eobPt - 3], 2);
            for (int i = sh - 1; i >= 0; i--) rc_bit(t.rc, (rem >> i) & 1);
        }
        u8* lv = t.lv; mem_zero(lv, (usize)n * n);
        for (int c = eob - 1; c >= 0; c--) {
            int pos = scan[c], row = pos >> lg, col = pos & (n - 1);
            int level = Q[pos] < 0 ? -Q[pos] : Q[pos];
            if (c == eob - 1) {
                int cx = c == 0 ? 0 : c <= (n * n) / 8 ? 1 : c <= (n * n) / 4 ? 2 : 3;
                av1_sym(t, (level > 3 ? 3 : level) - 1, t.cdf.cbe[txCtx][ptype][cx], 3);
            } else {
                int mag = 0;
                for (int k = 0; k < 5; k++) {
                    int rr = row + av1_sigoff[0][k][0], cc = col + av1_sigoff[0][k][1];
                    if (rr < n && cc < n) { int v = lv[rr * n + cc]; mag += v > 3 ? 3 : v; }
                }
                int cx = pos == 0 ? 0 : av1_imin((mag + 1) >> 1, 4) + av1_cbo[txCtx][av1_imin(row, 4)][av1_imin(col, 4)];
                av1_sym(t, level > 3 ? 3 : level, t.cdf.cb[txCtx][ptype][cx], 4);
            }
            if (level > 2) {
                int mag = 0;
                for (int k = 0; k < 3; k++) {
                    int rr = row + av1_magoff[0][k][0], cc = col + av1_magoff[0][k][1];
                    if (rr < n && cc < n) { int v = lv[rr * n + cc]; mag += v > 15 ? 15 : v; }
                }
                mag = av1_imin((mag + 1) >> 1, 6);
                int cx = pos == 0 ? mag : (row < 2 && col < 2) ? mag + 7 : mag + 14;
                int rem = level - 3;
                for (int k = 0; k < 4; k++) {
                    int s = rem > 3 ? 3 : rem;
                    av1_sym(t, s, t.cdf.br[av1_imin(txCtx, 3)][ptype][cx], 4);
                    rem -= s; if (s < 3) break;
                }
            }
            lv[pos] = (u8)(level > 15 ? 15 : level);
        }
        for (int c = 0; c < eob; c++) {
            int pos = scan[c], q = Q[pos], level = q < 0 ? -q : q;
            if (!level) continue;
            int sign = q < 0;
            if (c == 0) {
                int dcs = 0;
                for (int i = 0; i < w4; i++) if (x4 + i < maxX4) { int d = t.aDc[plane][x4 + i]; dcs += d == 1 ? -1 : d == 2 ? 1 : 0; }
                for (int i = 0; i < w4; i++) if (y4 + i < maxY4) { int d = t.lDc[plane][(y4 + i) & 15]; dcs += d == 1 ? -1 : d == 2 ? 1 : 0; }
                av1_sym(t, sign, t.cdf.dcs[ptype][dcs < 0 ? 1 : dcs > 0 ? 2 : 0], 2);
            } else rc_bit(t.rc, sign);
            if (level > 14) {
                int v = level - 14, len = 32 - __builtin_clz((unsigned)v);
                for (int i = 0; i < len - 1; i++) rc_bit(t.rc, 0);
                for (int i = len - 1; i >= 0; i--) rc_bit(t.rc, (v >> i) & 1);
            }
            if (pos == 0) dcCat = sign ? 1 : 2;
            cul += level & 0xFFFFF;
        }
        if (cul > 63) cul = 63;
    }
    for (int i = 0; i < w4; i++) { t.aLevel[plane][x4 + i] = (u8)cul; t.aDc[plane][x4 + i] = (u8)dcCat; }
    for (int i = 0; i < w4; i++) { t.lLevel[plane][(y4 + i) & 15] = (u8)cul; t.lDc[plane][(y4 + i) & 15] = (u8)dcCat; }
}

// ---- a block: transform and quantise its three planes against what the decoder holds, update that picture, report whether anything is left to code
inline bool av1_quant_plane(Av1Tile& t, int plane, int px, int py, int lg, int* Q, int& eob) {
    Av1Enc& e = *t.e;
    int n = 1 << lg, st = plane ? e.sc : e.sy;
    const u8* S = plane == 0 ? e.Y : plane == 1 ? e.U : e.V;
    u8* R = plane == 0 ? e.rY : plane == 1 ? e.rU : e.rV;
    int vw = plane ? (e.cw + 1) >> 1 : e.cw, vh = plane ? (e.ch + 1) >> 1 : e.ch;
    float* f = t.fb;
    int dcq = av1_dcq[e.fq], acq = av1_acq[e.fq];
    float esum = 0;
    for (int i = 0; i < n; i++) {
        int yy = av1_imin(py + i, vh - 1);
        for (int j = 0; j < n; j++) { int xx = av1_imin(px + j, vw - 1); int d = (int)S[yy * st + xx] - (int)R[yy * st + xx]; f[i * n + j] = (float)d; esum += (float)(d * d); }
    }
    // the transform is orthonormal, so no coefficient exceeds sqrt(energy): below this nothing survives quantisation
    { float th = 0.074f * (float)(dcq < acq ? dcq : acq); if (esum < th * th) { eob = 0; return false; } }
    av1_fdct2(f, lg);
    float idc = 8.0f / dcq, iac = 8.0f / acq, rnd = 0.40f;
    const u16* scan = av1_scan_of(lg);
    int any = 0;
    for (int k = 0; k < n * n; k++) {
        float v = f[k] * (k == 0 ? idc : iac); int neg = v < 0; if (neg) v = -v;
        int l = (int)(v + rnd); if (l > 4000) l = 4000;
        Q[k] = neg ? -l : l; any |= l;
    }
    eob = 0;
    if (any) { for (int c = n * n - 1; c >= 0; c--) if (Q[scan[c]]) { eob = c + 1; break; } }
    if (!eob) return false;
    // reconstruct exactly as the decoder will
    int dq[1024], maxRow = 0, den = lg == 5 ? 2 : 1;
    for (int k = 0; k < n * n; k++) {
        if (!Q[k]) { dq[k] = 0; continue; }
        int q = Q[k] < 0 ? -Q[k] : Q[k]; int d = (int)(((long long)q * (k == 0 ? dcq : acq)) & 0xFFFFFF) / den;
        d = d > 32767 ? 32767 : d; if (Q[k] < 0) d = -d;
        dq[k] = d < -32768 ? -32768 : d; if ((k >> lg) > maxRow) maxRow = k >> lg;
    }
    bool dcOnly = true; for (int k = 1; k < n * n && dcOnly; k++) if (Q[k]) dcOnly = false;
    av1_recon_block(R + (usize)py * st + px, st, dq, lg, maxRow, dcOnly);
    return true;
}

inline void av1_unit_q(Av1Tile& t, int r, int c, int bsl) {   // bookkeeping after a block was dealt with: the quantiser each of its units now stands at
    Av1Enc& e = *t.e; int nu = 1 << (bsl - 1);
    for (int y = 0; y < nu; y++) for (int x = 0; x < nu; x++) {
        int ux = c / 2 + x, uy = r / 2 + y; if (ux >= e.uCols || uy >= e.uRows) continue;
        u8& q = e.mbq[uy * e.uCols + ux];
        if (e.ufl[uy * e.uCols + ux] || q == 0 || q > e.fq) q = (u8)e.fq;
    }
}

inline void av1_skip_sym(Av1Tile& t, int r, int c, int skip) {
    int ctx = (r > t.r0 ? t.aSkip[c] : 0) + (c > t.c0 ? t.lSkip[r & 15] : 0);
    av1_sym(t, skip, t.cdf.skip[ctx], 2);
}
inline void av1_node(Av1Tile& t, int r, int c, int bsl) {
    Av1Enc& e = *t.e;
    if (r >= e.miRows || c >= e.miCols) return;
    int num4 = 1 << bsl, half = num4 >> 1;
    bool hasRows = r + half < e.miRows, hasCols = c + half < e.miCols;
    int part = 3; bool code = false;
    if (e.key) { if (hasRows && hasCols) part = 0; }
    else if (hasRows && hasCols) {
        int nu = num4 / 2, cnt = 0, tot = 0;
        for (int y = 0; y < nu; y++) for (int x = 0; x < nu; x++) {
            int ux = c / 2 + x, uy = r / 2 + y; if (ux >= e.uCols || uy >= e.uRows) continue;
            tot++; if (e.ufl[uy * e.uCols + ux]) cnt++;
        }
        if (cnt == 0) part = 0;
        else if (bsl == 1) { part = 0; code = true; }
        else if (bsl <= ((av1_dbg & 4) ? 1 : (av1_dbg & 8) ? 2 : 3) && cnt * 4 >= tot * 3) { part = 0; code = true; }
    }
    if (part == 3) {
        av1_put_part(t, r, c, bsl, hasRows, hasCols, 3);
        av1_node(t, r, c, bsl - 1); av1_node(t, r, c + half, bsl - 1); av1_node(t, r + half, c, bsl - 1); av1_node(t, r + half, c + half, bsl - 1);
        return;
    }
    if (e.key) {   // a flat grey block: intra, DC prediction, nothing coded
        av1_put_part(t, r, c, bsl, true, true, 0);
        av1_skip_sym(t, r, c, 1);
        av1_sym(t, 0, t.cdf.kfy, 13);
        if (bsl == 4) av1_sym(t, 0, t.cdf.uvna, 13); else av1_sym(t, 0, t.cdf.uvca, 14);
        av1_mark(t, r, c, bsl, 1); av1_reset_ctx(t, r, c, bsl);
        return;
    }
    bool skip = true;
    if (code && (av1_dbg & 1)) code = false;
    if (code) {
        int lg = bsl + 2;   // luma transform size log2: block 8 -> 3
        int px = c * 4, py = r * 4; bool any = false;
        any |= av1_quant_plane(t, 0, px, py, lg, t.Q[0], t.eob[0]);
        any |= av1_quant_plane(t, 1, px / 2, py / 2, lg - 1, t.Q[1], t.eob[1]);
        any |= av1_quant_plane(t, 2, px / 2, py / 2, lg - 1, t.Q[2], t.eob[2]);
        skip = !any;
    }
    av1_put_part(t, r, c, bsl, true, true, 0);
    av1_skip_sym(t, r, c, skip);
    if (!skip) {
        int lg = bsl + 2;
        av1_coeffs(t, 0, c, r, lg, t.Q[0], t.eob[0]);
        av1_coeffs(t, 1, c / 2, r / 2, lg - 1, t.Q[1], t.eob[1]);
        av1_coeffs(t, 2, c / 2, r / 2, lg - 1, t.Q[2], t.eob[2]);
        t.coded++;
    } else av1_reset_ctx(t, r, c, bsl);
    av1_mark(t, r, c, bsl, skip);
    if (code) av1_unit_q(t, r, c, bsl);
}

// Encodes tile ti of the frame started with av1_begin. Any thread; every tile once; tiles are independent.
inline void av1_tile(Av1Enc& e, int ti) {
    Av1Tile& t = e.tiles[ti];
    t.adapt = e.adapt; t.coded = 0; t.changed = 0; t.len = 0;
    rc_init(t.rc, t.pre, t.cap);
    av1_cdf_init(t.cdf, e.cls);
    int ctxLen = e.sbCols * 16 + 32;
    for (int p = 0; p < 3; p++) { mem_zero(t.aLevel[p], (usize)ctxLen); mem_zero(t.aDc[p], (usize)ctxLen); }
    mem_zero(t.aSkip, (usize)ctxLen); mem_zero(t.aLog2, (usize)ctxLen);
    if (!e.key) {
        int ux0 = t.c0 / 2, ux1 = av1_imin(t.c1 / 2, e.uCols), uy0 = t.r0 / 2, uy1 = av1_imin(t.r1 / 2, e.uRows);
        int nUnits = (ux1 - ux0) * (uy1 - uy0);
        for (int uy = uy0; uy < uy1; uy++) for (int ux = ux0; ux < ux1; ux++) {
            bool ch = av1_changed(e, ux, uy);
            if (ch || e.full) { av1_convert(e, ux, uy); e.ufl[uy * e.uCols + ux] = 1; t.changed++; } else e.ufl[uy * e.uCols + ux] = 0;
        }
        int budget = e.refineBudget * nUnits / (e.uCols * e.uRows) + 1;
        if (t.changed * 4 > nUnits || e.refineBudget <= 0) budget = 0;
        int j = 0, start = nUnits ? t.cursor % nUnits : 0;
        for (int got = 0; j < nUnits && got < budget; j++) {
            int i = (start + j) % nUnits, ux = ux0 + i % (ux1 - ux0), uy = uy0 + i / (ux1 - ux0);
            int idx = uy * e.uCols + ux; u8 q = e.mbq[idx];
            if (!e.ufl[idx] && (q == 0 || q > e.fq + 6)) { e.ufl[idx] = 2; got++; }
        }
        t.cursor = nUnits ? (start + j) % nUnits : 0;
    }
    for (int r = t.r0; r < t.r1; r += 16) {
        mem_zero(t.lLevel, sizeof t.lLevel); mem_zero(t.lDc, sizeof t.lDc);
        for (int c = t.c0; c < t.c1; c += 16) av1_node(t, r, c, 4);
    }
    t.len = rc_done(t.rc, t.out, t.cap);
}

// Puts the frame's OBUs in out (a key frame starts with the sequence header; a temporal delimiter first when withTd). Returns the byte count;
// 0 when nothing changed (no frame is made); -1 when it didn't fit (a key frame is made next).
inline int av1_end(Av1Enc& e, u8* out, int cap, bool* key) {
    *key = e.key;
    int coded = 0;
    for (int i = 0; i < e.nTiles; i++) { if (e.tiles[i].len < 0) { e.needKey = true; return -1; } coded += e.tiles[i].coded; }
    if (!e.key && !coded && !(av1_dbg & 2)) { e.full = false; return 0; }
    u8 hdr[256]; Av1Bw b; b.p = hdr; b.cap = 256; b.n = 0; b.acc = 0; b.nb = 0;
    av1_frame_hdr(e, b, e.key); ab_align(b);
    int payload = b.n + (e.nTiles > 1 ? 1 : 0);
    for (int i = 0; i < e.nTiles; i++) payload += e.tiles[i].len + (i + 1 < e.nTiles ? 4 : 0);
    int o = 0;
    if (cap < payload + 64) { e.needKey = true; return -1; }
    if (e.withTd) { out[o++] = 0x12; out[o++] = 0; }
    if (e.key) { int s = av1_seq_obu(e, out + o, cap - o); if (s < 0) return -1; o += s; }
    out[o++] = (u8)((6 << 3) | 2); o += av1_leb(out + o, (u32)payload);
    for (int i = 0; i < b.n; i++) out[o++] = hdr[i];
    if (e.nTiles > 1) out[o++] = 0;                                  // tile_start_and_end_present_flag = 0, then alignment
    for (int i = 0; i < e.nTiles; i++) {
        Av1Tile& t = e.tiles[i];
        if (i + 1 < e.nTiles) { u32 sz = (u32)t.len - 1; out[o++] = (u8)sz; out[o++] = (u8)(sz >> 8); out[o++] = (u8)(sz >> 16); out[o++] = (u8)(sz >> 24); }
        mem_copy(out + o, t.out, (usize)t.len); o += t.len;
    }
    if (!e.key) {
        int budget = (int)((long long)e.kbps * 125 / e.fps);       // rate control: the next frame's quantiser from this one's size
        if (!e.full) {
            if (o > budget * 2) e.qidx += 15; else if (o > budget + budget / 4) e.qidx += 5; else if (o < budget / 2) e.qidx -= 5;
            if (e.qidx < e.qMin) e.qidx = e.qMin; if (e.qidx > e.qMax) e.qidx = e.qMax;
        }
        e.full = false; e.lastBytes = o;
    } else { e.full = true; e.lastBytes = 0; }
    return o;
}
