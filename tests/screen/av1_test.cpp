// Checks OSOVR's AV1 encoder (src/av1enc.h): encodes a made-up desktop that changes from frame to frame, writes the stream and the encoder's own
// reconstruction, and av1_check.sh decodes the stream with ffmpeg and requires every pixel of every frame to match. Also times 1080p frames.
// Usage: av1_test out.obu out.yuv w h frames tiles [kbps]    |    av1_test --bench
#include <thread>
#include <atomic>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "util.h"
void* mem_alloc(usize n) { return calloc(1, n ? n : 1); }
void mem_free(void* p) { free(p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }
#include "av1enc.h"

static u32 rng = 12345; static u32 rnd() { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static int g_pat = 0;
static void paint(u32* px, int w, int h, int cw, int ch, int f) {   // a desktop: gradient, text-like glyphs, a moving window, a noisy photo, a clock
    if (g_pat == 1) { for (int i = 0; i < w * h; i++) px[i] = 0xFF4080C0u; return; }
    if (g_pat == 2) { for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) px[y * w + x] = 0xFF000000u | ((x * 4) << 16) | ((y * 5) << 8) | 0x40; return; }
    if (g_pat == 3) { rng = 5; for (int i = 0; i < w * h; i++) px[i] = 0xFF000000u | (rnd() & 0xFFFFFF); return; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        u32 v = 0;
        if (x < cw && y < ch) { int r = 30 + x * 60 / cw, g = 60 + y * 80 / ch, b = 120 + (x + y) % 40; v = 0xFF000000u | (r << 16) | (g << 8) | b; }
        px[(usize)y * w + x] = v;
    }
    rng = 777;
    for (int ty = 20; ty + 12 < ch / 2; ty += 16) for (int tx = 10; tx + 8 < cw / 2; tx += 9) {   // "text": 8x12 glyphs of on/off pixels
        u32 m = rnd(); if ((m & 7) == 0) continue;
        for (int y = 0; y < 12; y++) for (int x = 0; x < 7; x++) if ((rnd() & 3) == 0) px[(usize)(ty + y) * w + tx + x] = 0xFF101010u;
    }
    int wx = 40 + f * 7 % (cw / 2), wy = ch / 2 + (f * 3) % (ch / 4 + 1), ww = cw / 3, wh = ch / 4;   // a window being dragged
    for (int y = wy; y < wy + wh && y < ch; y++) for (int x = wx; x < wx + ww && x < cw; x++) px[(usize)y * w + x] = (y == wy || x == wx) ? 0xFF2266DDu : 0xFFF0F0F0u;
    rng = 99 + (f / 4);   // a "photo" that changes every fourth frame
    for (int y = ch * 3 / 4; y < ch; y++) for (int x = cw * 2 / 3; x < cw; x++) { u32 n = rnd(); px[(usize)y * w + x] = 0xFF000000u | (n & 0xFFFFFF); }
    for (int y = 4; y < 14 && y < ch; y++) for (int x = cw - 60; x < cw - 4; x++) if (x >= 0 && ((x + f) % 6) < 3) px[(usize)y * w + x] = 0xFFFFFF00u;   // a ticking clock
}
static double now() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }

static int run(const char* outH, const char* outY, int cw, int ch, int frames, int tiles, int kbps, bool bench) {
    static Av1Enc e; if (!av1_open(e, cw, ch, 120, kbps, av1_qidx_for_qp(20), tiles)) { printf("open failed\n"); return 1; }
    int nthr = getenv("THREADS") ? atoi(getenv("THREADS")) : 1;
    e.withTd = !getenv("NOTD"); if (getenv("NOADAPT")) e.adapt = false;
    int w = cw, h = ch;
    u32* px = (u32*)calloc((usize)w * h, 4); int cap = 8 << 20; u8* out = (u8*)malloc(cap);
    FILE* fh = outH ? fopen(outH, "wb") : 0; FILE* fy = outY ? fopen(outY, "wb") : 0;
    long long bytes = 0; int made = 0; double tEnc = 0, tFull = 0, tMax = 0; int keys = 0;
    for (int f = 0; f < frames; f++) {
        bool forceKey = (f == frames / 2);
        for (int pass = 0; pass < 2; pass++) {
            paint(px, w, h, cw, ch, f);
            double t0 = now();
            bool k = av1_begin(e, px, w, forceKey && pass == 0);
            if (nthr <= 1) { for (int s = 0; s < e.nTiles; s++) av1_tile(e, s); }
            else {
                std::atomic<int> next(0); std::vector<std::thread> th;
                auto work = [&]() { for (int s; (s = next++) < e.nTiles;) av1_tile(e, s); };
                for (int i = 1; i < nthr; i++) th.emplace_back(work);
                work(); for (auto& x : th) x.join();
            }
            bool key; int n = av1_end(e, out, cap, &key);
            double dt = now() - t0; tEnc += dt; if (dt > tMax) tMax = dt; if (!e.key && pass == 1) tFull = dt;
            if (n < 0) { printf("frame %d failed\n", f); return 1; }
            if (n > 0) {
                made++; bytes += n; if (key) keys++;
                if (fh) fwrite(out, 1, n, fh);
                if (fy) {
                    for (int y = 0; y < ch; y++) fwrite(e.rY + (usize)y * e.sy, 1, cw, fy);
                    for (int y = 0; y < (ch + 1) / 2; y++) fwrite(e.rU + (usize)y * e.sc, 1, (cw + 1) / 2, fy);
                    for (int y = 0; y < (ch + 1) / 2; y++) fwrite(e.rV + (usize)y * e.sc, 1, (cw + 1) / 2, fy);
                }
            }
            if (!k) break;
        }
    }
    if (fh) fclose(fh); if (fy) fclose(fy);
    printf("%dx%d %d tiles: %d frames made (%d key), %.1f KB a frame on average, %.2f ms a frame on average (worst %.2f), last frame %.2f ms, qidx now %d\n", cw, ch, e.nTiles, made, keys, bytes / 1024.0 / (made ? made : 1), tEnc * 1000 / (frames ? frames : 1), tMax * 1000, tFull * 1000, e.qidx);
    av1_close(e); free(px); free(out);
    (void)bench; return 0;
}
int main(int argc, char** argv) {
    if (getenv("PAT")) g_pat = atoi(getenv("PAT"));
    if (getenv("AV1LOG")) av1_log = 1;
    if (getenv("DBG")) av1_dbg = atoi(getenv("DBG"));
    if (argc > 1 && !strcmp(argv[1], "--bench")) return run(0, 0, getenv("W") ? atoi(getenv("W")) : 1920, getenv("H") ? atoi(getenv("H")) : 1080, 120, argc > 2 ? atoi(argv[2]) : 1, 20000, true);
    if (argc < 7) { printf("usage\n"); return 2; }
    return run(argv[1], argv[2], atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), atoi(argv[6]), argc > 7 ? atoi(argv[7]) : 10000, false);
}
