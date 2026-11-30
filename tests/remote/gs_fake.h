// A stand-in for gamestream_win.cpp (the graphics card engine) on Linux, for play_check.py: a 1280 x 720 picture that changes every
// frame, encoded with OSOVR's own portable AV1 encoder (av1enc.h) at 30 frames a second, a 440 Hz tone as the sound, a pointer,
// and a log of every input the viewer sends (read back by the test driver).
#include "../../src/av1enc.h"
static struct { pthread_t th; volatile bool run; pthread_mutex_t m; GsCfg cfg; bool key; u8* v[64]; int vn[64]; bool vk[64]; u32 vseq;
                short a[64][960]; u32 aseq; int kbps; } GF = {0, false, PTHREAD_MUTEX_INITIALIZER};
static char g_playLog[8192]; static HANDLE g_gsEv;
static void* gf_main(void*) {
    const int W = 640, H = 360; static Av1Enc e; static u32 px[W * H]; static u8 pkt[1 << 20];
    av1_open(e, W, H, 30, 8000, av1_qidx_for_qp(26), 4); e.withTd = true;
    double ph = 0; u64 next = GetTickCount64();
    for (int f = 0; GF.run; f++) {
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) px[y * W + x] = 0xFF000000u | (u32)((x + f * 4) & 255) << 16 | (u32)(y & 255) << 8 | 0x60;
        for (int y = 150; y < 210; y++) for (int x = (f * 5) % 560; x < (f * 5) % 560 + 60; x++) px[y * W + x] = 0xFFFFFFFFu;
        pthread_mutex_lock(&GF.m); bool key = GF.key || f == 0; GF.key = false; pthread_mutex_unlock(&GF.m);
        bool isKey = av1_begin(e, px, W, key);
        for (int t = 0; t < e.nTiles; t++) av1_tile(e, t);
        bool k2 = false; int n = av1_end(e, pkt, sizeof pkt, &k2); if (k2) isKey = true;
        if (n > 0) { pthread_mutex_lock(&GF.m); u32 s = ++GF.vseq; int i = s % 64; free(GF.v[i]); GF.v[i] = (u8*)malloc(n); memcpy(GF.v[i], pkt, n); GF.vn[i] = n; GF.vk[i] = isKey; pthread_mutex_unlock(&GF.m); }
        for (int k = 0; k < 3; k++) {   // 3 x 10 ms of sound per 33 ms frame
            pthread_mutex_lock(&GF.m); u32 s = ++GF.aseq; short* d = GF.a[s % 64];
            for (int i = 0; i < 480; i++) { short v = (short)(6000 * sin(ph)); ph += 2 * 3.14159265 * 440 / 48000; d[i * 2] = d[i * 2 + 1] = v; }
            pthread_mutex_unlock(&GF.m);
        }
        SetEvent(g_gsEv);
        next += 33; u64 now = GetTickCount64(); if (next > now) usleep((useconds_t)(next - now) * 1000);
    }
    av1_close(e); return 0;
}
void gs_start(const GsCfg& c) {
    if (!g_gsEv) g_gsEv = CreateEventW(0, 0, 0, 0);
    pthread_mutex_lock(&GF.m); GF.cfg = c; GF.kbps = c.kbps; GF.key = true; pthread_mutex_unlock(&GF.m);
    char l[96]; snprintf(l, sizeof l, "cfg w%d f%d k%d c%u m%d;", c.w, c.fps, c.kbps, c.codecs, c.mon); strncat(g_playLog, l, sizeof g_playLog - strlen(g_playLog) - 1);
    if (!GF.run) { GF.run = true; pthread_create(&GF.th, 0, gf_main, 0); }
}
void gs_stop() { if (GF.run) { GF.run = false; pthread_join(GF.th, 0); } strncat(g_playLog, "stop;", sizeof g_playLog - strlen(g_playLog) - 1); }
void gs_key() { pthread_mutex_lock(&GF.m); GF.key = true; pthread_mutex_unlock(&GF.m); }
void gs_bitrate(int kbps) { if (GF.kbps != kbps) { char l[32]; snprintf(l, sizeof l, "rate%d;", kbps); strncat(g_playLog, l, sizeof g_playLog - strlen(g_playLog) - 1); } GF.kbps = kbps; }
HANDLE gs_event() { if (!g_gsEv) g_gsEv = CreateEventW(0, 0, 0, 0); return g_gsEv; }
int gs_video(u32 after, u8* out, int cap, u32& seq, bool& key, u64& us, int& codec, int& w, int& h) {
    pthread_mutex_lock(&GF.m); int r = 0;
    if (GF.vseq > after) { u32 want = after + 1; if (want + 60 < GF.vseq) want = GF.vseq; int i = want % 64;
        if (GF.v[i] && GF.vn[i] <= cap) { memcpy(out, GF.v[i], GF.vn[i]); r = GF.vn[i]; seq = want; key = GF.vk[i]; us = 0; codec = PC_AV1; w = 640; h = 360; } }
    pthread_mutex_unlock(&GF.m); return r;
}
int gs_audio(u32 after, u8* out, int cap, u32& seq, u64& us, int& rate) {
    pthread_mutex_lock(&GF.m); int r = 0;
    if (GF.aseq > after && cap >= 1920) { u32 want = after + 1; if (want + 60 < GF.aseq) want = GF.aseq; memcpy(out, GF.a[want % 64], 1920); r = 1920; seq = want; us = 0; rate = 48000; }
    pthread_mutex_unlock(&GF.m); return r;
}
bool gs_cursor(int& x, int& y, bool& vis, u32& s) { x = 640; y = 360; vis = true; s = 1; return true; }
int gs_shape(u8* rgba, int cap, int& w, int& h, int& hx, int& hy) { if (cap < 16 * 16 * 4) return 0; for (int i = 0; i < 256; i++) { rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = 255; rgba[i * 4 + 3] = 255; } w = h = 16; hx = hy = 0; return 1024; }
void gs_info(GsInfo& i) { memset(&i, 0, sizeof i); i.running = GF.run; i.hw = true; i.codec = PC_AV1; i.w = 640; i.h = 360; i.srcW = 640; i.srcH = 360; i.fps = 30; i.kbps = GF.kbps; i.audioOn = GF.cfg.audio; i.monN = 2; wcopy(i.enc, 64, L"Test AV1 encoder"); }
void gs_input(const PmIn& e, int) {
    char l[64];
    if (e.t == PM_PAD) snprintf(l, sizeof l, "pad%d b%d;", e.a, e.b); else snprintf(l, sizeof l, "%x:%d,%d;", e.t, e.a, e.b);
    if (strlen(g_playLog) + strlen(l) < sizeof g_playLog - 1) strcat(g_playLog, l);
}
void gs_release_input() {}
void gs_probe(GsProbe& o) { memset(&o, 0, sizeof o); o.state = 2; }
