// The live view's capture-and-encode thread (livepipe.h). It owns the screen capture surface and the encoder; nothing else touches them.
#include "win.h"
#include "livepipe.h"
#include "avcenc.h"
#include "av1enc.h"
#include "hrwait.h"

enum { RING = 64, FPS = 60, FPS_AV1 = 120, IDLE_MS = 10000, WORKERS_MAX = 8 };
struct Slot { u8* d; int n; u64 seq; bool key; };
static struct {
    SRWLOCK lock; bool running; HANDLE th;
    u64 lastAsk; int mon, w, kbps; bool keyReq;
    u64 nextSeq, base, last;   // base: the first frame since the encoder (re)started; last: the newest one
    Slot ring[RING]; ScreenFrame sf; int err;
    int fps, capMs10, encMs10, threads, qp, codec, curCodec, av1Level;
} L;

typedef UINT (WINAPI *TimePeriod_t)(UINT);
typedef DWORD (WINAPI *TimeGet_t)();

static AvcEnc g_enc;
static Av1Enc g_av1;
static volatile int g_useAv1;   // which encoder the workers feed this frame
// the slice workers: worker i encodes slices i, i + n, i + 2n... of the frame; the pipeline thread itself is worker 0
static struct { HANDLE th[WORKERS_MAX], go[WORKERS_MAX], done[WORKERS_MAX]; int n; volatile bool stop; } P;
static DWORD WINAPI pool_fn(void* a) {
    int i = (int)(usize)a;
    for (;;) {
        WaitForSingleObject(P.go[i], 0xFFFFFFFF);
        if (P.stop) break;
        if (g_useAv1) { for (int s = i; s < g_av1.nTiles; s += P.n) av1_tile(g_av1, s); }
        else for (int s = i; s < g_enc.slices; s += P.n) avc_slice(g_enc, s);
        SetEvent(P.done[i]);
    }
    return 0;
}
static void pool_start() {
    DWORD cpus = GetActiveProcessorCount(0xFFFF /* ALL_PROCESSOR_GROUPS */);
    int n = cpus > 1 ? (int)cpus - 1 : 1; if (n > WORKERS_MAX) n = WORKERS_MAX;   // leave one core for everything else
    P.n = 1; P.stop = false;
    for (int i = 1; i < n; i++) {
        P.go[i] = CreateEventW(0, 0, 0, 0); P.done[i] = CreateEventW(0, 0, 0, 0);
        DWORD id = 0; P.th[i] = (P.go[i] && P.done[i]) ? CreateThread(0, 0, pool_fn, (void*)(usize)i, 0, &id) : 0;
        if (!P.th[i]) { if (P.go[i]) CloseHandle(P.go[i]); if (P.done[i]) CloseHandle(P.done[i]); P.go[i] = P.done[i] = 0; break; }
        P.n = i + 1;
    }
}
static void pool_stop() {
    P.stop = true;
    for (int i = 1; i < P.n; i++) { SetEvent(P.go[i]); WaitForSingleObject(P.th[i], 5000); CloseHandle(P.th[i]); CloseHandle(P.go[i]); CloseHandle(P.done[i]); P.th[i] = P.go[i] = P.done[i] = 0; }
    P.n = 0;
}
static void pool_run() {   // every slice of the frame started by avc_begin
    for (int i = 1; i < P.n; i++) SetEvent(P.go[i]);
    if (g_useAv1) { for (int s = 0; s < g_av1.nTiles; s += P.n) av1_tile(g_av1, s); }
    else for (int s = 0; s < g_enc.slices; s += P.n) avc_slice(g_enc, s);
    for (int i = 1; i < P.n; i++) WaitForSingleObject(P.done[i], 0xFFFFFFFF);
}

static void ring_clear() { for (int i = 0; i < RING; i++) { if (L.ring[i].d) mem_free(L.ring[i].d); L.ring[i].d = 0; L.ring[i].n = 0; L.ring[i].seq = 0; } L.base = L.nextSeq; }
static void set_err(int e) { AcquireSRWLockExclusive(&L.lock); L.err = e; ReleaseSRWLockExclusive(&L.lock); }
static int qp_for(int kbps) { return kbps >= 20000 ? 18 : kbps >= 10000 ? 22 : kbps >= 4000 ? 26 : 30; }   // the finest quantiser the bit rate is worth

static DWORD WINAPI lp_thread(void*) {
    HMODULE mm = LoadLibraryExW(L"winmm.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    TimePeriod_t tb = mm ? (TimePeriod_t)GetProcAddress(mm, "timeBeginPeriod") : 0, te = mm ? (TimePeriod_t)GetProcAddress(mm, "timeEndPeriod") : 0;
    TimeGet_t tg = mm ? (TimeGet_t)GetProcAddress(mm, "timeGetTime") : 0;
    HrWait hr; hr_open(hr);
    if (!hr.h && tb) tb(1);   // without a high-resolution timer, Sleep(1) is only one millisecond when the system timer is raised
    auto ms = [&]() -> u64 { return tg ? (u64)tg() : GetTickCount64(); };
    u8* pkt = (u8*)mem_alloc(SCR_CAP);
    pool_start();
    AcquireSRWLockExclusive(&L.lock); L.threads = P.n; ReleaseSRWLockExclusive(&L.lock);
    u64 next = ms(), secT = ms(); int secN = 0; u32 capAvg = 0, encAvg = 0;   // averages in hundredths of a ms
    bool fill = false;   // the frame right after a key frame: made at once
    for (;;) {
        u64 t0 = ms();
        int mon, w, kb, codec; bool key;
        AcquireSRWLockExclusive(&L.lock);
        bool idle = !pkt || (i64)(GetTickCount64() - L.lastAsk) > IDLE_MS;
        mon = L.mon; w = L.w; kb = L.kbps; codec = L.codec; key = L.keyReq; L.keyReq = false;
        ReleaseSRWLockExclusive(&L.lock);
        if (idle) {   // nobody has asked for a while: let go of everything, then leave (unless somebody asked just now)
            avc_close(g_enc); av1_close(g_av1); L.curCodec = -1; screen_live_release();
            AcquireSRWLockExclusive(&L.lock);
            bool still = !pkt || (i64)(GetTickCount64() - L.lastAsk) > IDLE_MS;
            if (still) { ring_clear(); L.last = 0; L.running = false; L.fps = 0; }
            ReleaseSRWLockExclusive(&L.lock);
            if (still) break;
            continue;
        }
        ScreenFrame sf; const u8* bgra = 0;
        int g = screen_grab_bgra(mon, w, 0, &bgra, sf);   // every frame: the encoder itself sees what changed, macroblock by macroblock
        u64 t1 = ms();
        if (g < 0) { set_err(503); Sleep(250); next = ms(); continue; }
        bool isKey = false; int k = 0; bool k2 = false;
        if (codec != L.curCodec) {   // the viewer switched codecs (or this is the first frame): the other encoder goes, pictures of the old kind must not be mixed in
            avc_close(g_enc); av1_close(g_av1); L.curCodec = codec; key = true;
            AcquireSRWLockExclusive(&L.lock); ring_clear(); L.codec = codec; ReleaseSRWLockExclusive(&L.lock);
        }
        if (codec == 1) {
            if (!av1_matches(g_av1, sf.cw, sf.ch)) {
                if (!av1_open(g_av1, sf.cw, sf.ch, FPS_AV1, kb, av1_qidx_for_qp(qp_for(kb)), P.n * 2)) { set_err(501); Sleep(500); continue; }
                g_av1.withTd = true;
                AcquireSRWLockExclusive(&L.lock); ring_clear(); L.av1Level = av1_level_idx(sf.cw, sf.ch, FPS_AV1); ReleaseSRWLockExclusive(&L.lock);
                key = true;
            }
            g_av1.kbps = kb; g_av1.qMin = av1_qidx_for_qp(qp_for(kb)); if (g_av1.qidx < g_av1.qMin) g_av1.qidx = g_av1.qMin;
            isKey = av1_begin(g_av1, (const u32*)bgra, sf.w, key && !fill);
            g_useAv1 = 1; pool_run();
            k = av1_end(g_av1, pkt, SCR_CAP, &k2);
        } else {
            if (!avc_matches(g_enc, sf.w, sf.h, sf.cw, sf.ch)) {
                if (!avc_open(g_enc, sf.w, sf.h, sf.cw, sf.ch, FPS, kb, qp_for(kb), P.n * 2 > AVC_SLICES_MAX ? AVC_SLICES_MAX : P.n * 2)) { set_err(501); Sleep(500); continue; }
                AcquireSRWLockExclusive(&L.lock); ring_clear(); ReleaseSRWLockExclusive(&L.lock);   // pictures of another size must not be mixed in
                key = true;
            }
            g_enc.kbps = kb; g_enc.qpMin = qp_for(kb); if (g_enc.qp < g_enc.qpMin) g_enc.qp = g_enc.qpMin;
            isKey = avc_begin(g_enc, (const u32*)bgra, sf.w, key && !fill);
            g_useAv1 = 0; pool_run();
            k = avc_end(g_enc, pkt, SCR_CAP, &k2);
        }
        u64 t2 = ms();
        capAvg = (capAvg * 7 + (u32)(t1 - t0) * 100) / 8; encAvg = (encAvg * 7 + (u32)(t2 - t1) * 100) / 8;
        if (k > 0) {
            u8* copy = (u8*)mem_alloc((usize)k);
            if (copy) {
                mem_copy(copy, pkt, (usize)k);
                AcquireSRWLockExclusive(&L.lock);
                u64 seq = L.nextSeq++; Slot& s = L.ring[seq % RING];
                if (s.d) mem_free(s.d);
                s.d = copy; s.n = k; s.seq = seq; s.key = isKey; L.last = seq; L.sf = sf; L.err = 0;
                ReleaseSRWLockExclusive(&L.lock);
                secN++;
            }
        } else if (k == 0) { AcquireSRWLockExclusive(&L.lock); L.sf = sf; L.err = 0; ReleaseSRWLockExclusive(&L.lock); }
        u64 now = ms();
        if (now - secT >= 1000) {
            AcquireSRWLockExclusive(&L.lock); L.fps = secN; L.capMs10 = (int)(capAvg / 10); L.encMs10 = (int)(encAvg / 10); L.qp = codec == 1 ? g_av1.qidx : g_enc.qp; ReleaseSRWLockExclusive(&L.lock);
            secN = 0; secT = now;
        }
        fill = isKey;
        if (fill) continue;   // the picture after a key frame goes out right away
        if (codec == 1) next += 8 + ((next % 3) == 0 ? 1 : 0);   // 8, 8, 9 ms: 120 a second on average
        else next += 1000 / FPS + ((next % 3) == 0 ? 1 : 0);   // 16, 17, 17 ms: 60 a second on average
        if ((i64)(now - next) > 100) next = now;          // fell well behind: don't race to catch up
        for (;;) { i64 r = (i64)(next - ms()); if (r <= 0) break; if (hr.h) hr_wait(hr, (int)r); else Sleep(1); }   // one wake-up a frame, not one a millisecond
    }
    pool_stop();
    if (pkt) mem_free(pkt);
    if (!hr.h && te) te(1);
    hr_close(hr);
    return 0;
}

void lp_ask(int mon, int w, int kbps, bool key, int codec) {
    u64 now = GetTickCount64();
    AcquireSRWLockExclusive(&L.lock);
    L.lastAsk = now; L.mon = mon; L.w = w; L.kbps = kbps; L.codec = codec ? 1 : 0;
    if (key) L.keyReq = true;
    if (!L.running) {
        if (!L.nextSeq) { L.nextSeq = 1; L.base = 1; }
        L.running = true; L.err = 0; L.keyReq = true; DWORD id = 0;
        if (L.th) { CloseHandle(L.th); L.th = 0; }
        L.th = CreateThread(0, 0, lp_thread, 0, 0, &id);
        if (!L.th) { L.running = false; L.err = 503; }
    }
    ReleaseSRWLockExclusive(&L.lock);
}

int lp_fetch(u64 after, u8* out, int cap, LpInfo& info) {
    AcquireSRWLockExclusive(&L.lock);
    mem_zero(&info, sizeof info);
    info.w = L.sf.w; info.h = L.sf.h; info.cw = L.sf.cw; info.ch = L.sf.ch; info.mon = L.sf.mon; info.monN = L.sf.monN; info.srcW = L.sf.srcW; info.srcH = L.sf.srcH; info.err = L.err;
    info.fps = L.fps; info.capMs10 = L.capMs10; info.encMs10 = L.encMs10; info.threads = L.threads; info.qp = L.qp; info.running = L.running; info.codec = L.curCodec == 1 ? 1 : 0; info.av1Level = L.av1Level;
    int total = 0;
    if (L.base && L.last >= L.base) {
        u64 oldest = L.last + 1 > RING ? L.last + 1 - RING : 1; if (oldest < L.base) oldest = L.base;
        u64 start = after + 1; bool resync = false;
        if (after == 0 || start < oldest || after > L.last) {   // not continuous with what is kept: begin again at the newest key frame
            resync = true; start = 0;
            for (u64 s = L.last; s >= oldest && s > 0; s--) { const Slot& sl = L.ring[s % RING]; if (sl.seq == s && sl.key) { start = s; break; } }
            if (!start || L.last - start > 30) L.keyReq = true;   // none kept, or a long way back: have a fresh one made
        }
        if (start && start <= L.last) {
            for (u64 s = start; s <= L.last; s++) {
                const Slot& sl = L.ring[s % RING]; if (sl.seq != s) break;
                if (total + 5 + sl.n > cap) break;
                out[total] = (u8)sl.n; out[total + 1] = (u8)(sl.n >> 8); out[total + 2] = (u8)(sl.n >> 16); out[total + 3] = (u8)(sl.n >> 24); out[total + 4] = sl.key ? 1 : 0;
                mem_copy(out + total + 5, sl.d, (usize)sl.n); total += 5 + sl.n; info.count++;
            }
            if (info.count) { info.first = start; info.last = start + (u64)info.count - 1; info.resync = resync; }
        }
    }
    ReleaseSRWLockExclusive(&L.lock);
    return total;
}
