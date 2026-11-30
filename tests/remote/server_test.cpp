// Runs remote_win.cpp, the real server, on Linux: the Win32 calls it makes are mapped onto POSIX here
// (Winsock onto BSD sockets, threads and events onto pthreads), and the Network List Manager and
// GetAdaptersAddresses are faked as one Ethernet adapter on a private network. run_server_check.sh drives it
// with HTTP requests and the phone dashboard. Usage: server_test <seconds> [category]  (category 0 = Public)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#define NFT_TLS_STUB 1
#include "../../src/remote_win.cpp"

void* mem_alloc(usize n) { return calloc(1, n ? n : 1); }
void* mem_realloc(void* p, usize n) { return realloc(p, n); }
void mem_free(void* p) { free(p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }

#include "win_shim.h"
#include "../../src/drop_win.cpp"
#include "../../src/livepipe_win.cpp"
#include "gs_fake.h"
#include "../../src/padlayout.h"
#include "../../src/padmap.h"
// ---- time, locks, events, threads
ULONGLONG WINAPI GetTickCount64(void) { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static pthread_mutex_t g_srw = PTHREAD_MUTEX_INITIALIZER;
void WINAPI InitializeSRWLock(SRWLOCK*) {}
void WINAPI AcquireSRWLockExclusive(SRWLOCK*) { pthread_mutex_lock(&g_srw); }
void WINAPI ReleaseSRWLockExclusive(SRWLOCK*) { pthread_mutex_unlock(&g_srw); }
struct Obj { int kind; pthread_mutex_t m; pthread_cond_t c; bool set; pthread_t th; DWORD (WINAPI* fn)(void*); void* arg; volatile bool done; };
HANDLE WINAPI CreateEventW(LPVOID, BOOL, BOOL, LPCWSTR) {
    Obj* o = (Obj*)calloc(1, sizeof(Obj)); o->kind = 1; pthread_mutex_init(&o->m, 0); pthread_cond_init(&o->c, 0); return o;
}
BOOL WINAPI SetEvent(HANDLE h) { Obj* o = (Obj*)h; pthread_mutex_lock(&o->m); o->set = true; pthread_cond_signal(&o->c); pthread_mutex_unlock(&o->m); return 1; }
static void* thread_main(void* p) { Obj* o = (Obj*)p; o->fn(o->arg); o->done = true; return 0; }
BOOL WINAPI GetExitCodeThread(HANDLE h, DWORD* c) { Obj* o = (Obj*)h; *c = o->done ? 0 : 259; return 1; }
BOOL WINAPI QueryPerformanceCounter(long long* c) { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); *c = (long long)t.tv_sec * 1000000000ll + t.tv_nsec; return 1; }
BOOL WINAPI QueryPerformanceFrequency(long long* f) { *f = 1000000000ll; return 1; }
HANDLE WINAPI CreateThread(void*, SIZE_T, DWORD (WINAPI* fn)(void*), void* arg, DWORD, DWORD*) {
    Obj* o = (Obj*)calloc(1, sizeof(Obj)); o->kind = 2; o->fn = fn; o->arg = arg; pthread_create(&o->th, 0, thread_main, o); return o;
}
DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms) {
    Obj* o = (Obj*)h;
    if (o->kind == 2) { pthread_join(o->th, 0); return 0; }
    pthread_mutex_lock(&o->m);
    timespec t; clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += ms / 1000; t.tv_nsec += (long)(ms % 1000) * 1000000; if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
    while (!o->set) if (pthread_cond_timedwait(&o->c, &o->m, &t) == ETIMEDOUT) break;
    bool was = o->set; o->set = false;
    pthread_mutex_unlock(&o->m);
    return was ? 0 : 258;
}
BOOL WINAPI SetThreadPriority(HANDLE, int) { return 1; }
DWORD WINAPI GetActiveProcessorCount(WORD) { return 4; }
void WINAPI Sleep(DWORD ms) { usleep(ms * 1000); }
BOOL WINAPI CloseHandle(HANDLE) { return 1; }
DWORD WINAPI GetLastError(void) { return 0; }

// ---- resources: the page and the font, from the source tree
static char* g_res[4]; static DWORD g_resN[4];
static void load_res(int id, const char* path) {
    FILE* f = fopen(path, "rb"); if (!f) { fprintf(stderr, "missing %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    g_res[id] = (char*)malloc(n); g_resN[id] = (DWORD)fread(g_res[id], 1, n, f); fclose(f);
}
HMODULE WINAPI GetModuleHandleW(LPCWSTR) { return (HMODULE)1; }
HRSRC WINAPI FindResourceW(HMODULE, LPCWSTR id, LPCWSTR) { int i = (int)(usize)id; return i >= 0 && i < 4 && g_res[i] ? (HRSRC)(usize)i : 0; }
HGLOBAL WINAPI LoadResource(HMODULE, HRSRC r) { return (HGLOBAL)r; }
LPVOID WINAPI LockResource(HGLOBAL g) { return g_res[(int)(usize)g]; }
DWORD WINAPI SizeofResource(HMODULE, HRSRC r) { return g_resN[(int)(usize)r]; }

// ---- Winsock on BSD sockets
static int last_err() { return errno == EADDRINUSE ? 10048 : errno == EACCES ? 10013 : 10000 + errno; }
static int WINAPI w_startup(WORD, void*) { return 0; }
static int WINAPI w_cleanup(void) { return 0; }
static int WINAPI w_lasterror(void) { return last_err(); }
static SOCKET WINAPI w_socket(int, int type, int) { int s = socket(AF_INET, type == 2 ? SOCK_DGRAM : SOCK_STREAM, 0); return s < 0 ? BAD_SOCKET : (SOCKET)s; }
static int WINAPI w_bind(SOCKET s, const void* a, int n) { return bind((int)s, (const sockaddr*)a, (socklen_t)n); }
static int WINAPI w_listen(SOCKET s, int b) { return listen((int)s, b); }
static SOCKET WINAPI w_accept(SOCKET s, void* a, int* n) { socklen_t l = (socklen_t)*n; int c = accept((int)s, (sockaddr*)a, &l); *n = (int)l; return c < 0 ? BAD_SOCKET : (SOCKET)c; }
static int WINAPI w_recv(SOCKET s, char* b, int n, int) { return (int)recv((int)s, b, (size_t)n, 0); }
static int WINAPI w_send(SOCKET s, const char* b, int n, int) { return (int)send((int)s, b, (size_t)n, MSG_NOSIGNAL); }
static int WINAPI w_close(SOCKET s) { return close((int)s); }
static int WINAPI w_select(int, FdSet* r, FdSet*, FdSet*, const TimeVal* tv) {
    fd_set rs; FD_ZERO(&rs); int mx = 0;
    for (u32 i = 0; i < r->count; i++) { FD_SET((int)r->fd[i], &rs); if ((int)r->fd[i] > mx) mx = (int)r->fd[i]; }
    timeval t; t.tv_sec = tv->sec; t.tv_usec = tv->usec;
    int k = select(mx + 1, &rs, 0, 0, &t);
    u32 n = 0; if (k > 0) for (u32 i = 0; i < r->count; i++) if (FD_ISSET((int)r->fd[i], &rs)) r->fd[n++] = r->fd[i];
    r->count = n;
    return k;
}
static int WINAPI w_setsockopt(SOCKET s, int level, int name, const char* v, int n) {
    if (level == 0xFFFF && (name == 0x1005 || name == 0x1006)) {
        DWORD ms; memcpy(&ms, v, 4); timeval t; t.tv_sec = ms / 1000; t.tv_usec = (ms % 1000) * 1000;
        return setsockopt((int)s, SOL_SOCKET, name == 0x1005 ? SO_SNDTIMEO : SO_RCVTIMEO, &t, sizeof t);
    }
    if (level == 0xFFFF && name == SO_EXCLUSIVE) { int one = 1; return setsockopt((int)s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one); }
    if (level == 6 && name == 1) return setsockopt((int)s, IPPROTO_TCP, TCP_NODELAY, v, (socklen_t)n);
    return 0;
}
static int WINAPI w_getsockname(SOCKET s, void* a, int* n) { socklen_t l = (socklen_t)*n; int r = getsockname((int)s, (sockaddr*)a, &l); *n = (int)l; return r; }
static char g_wakeSeen[600];   // the last Wake-on-LAN packets sent: "<port>@<a.b.c.d>:<first 12 hex of the MAC part>;"
static int WINAPI w_sendto(SOCKET s, const char* b, int n, int, const void* a, int al) {
    if (n == 102) { const u8* ad = (const u8*)a; char l[80]; snprintf(l, sizeof l, "%d@%d.%d.%d.%d:", ad[2] << 8 | ad[3], ad[4], ad[5], ad[6], ad[7]);
        for (int i = 6; i < 12; i++) snprintf(l + strlen(l), 4, "%02X", (u8)b[i]); strcat(l, ";"); strncat(g_wakeSeen, l, sizeof g_wakeSeen - strlen(g_wakeSeen) - 1);
        return n; }   // never actually broadcast from the test machine
    return (int)sendto((int)s, b, (size_t)n, MSG_NOSIGNAL, (const sockaddr*)a, (socklen_t)al); }
static int WINAPI w_wsaioctl(SOCKET s, DWORD code, void*, DWORD, void* out, DWORD cap, DWORD* got, void*, void*) {   // SIO_TCP_INFO from Linux's own TCP_INFO
    if (code != 0xD8000027u || cap < 88) return -1;
    struct tcp_info ti; socklen_t l = sizeof ti; if (getsockopt((int)s, IPPROTO_TCP, TCP_INFO, &ti, &l) != 0) return -1;
    static u64 sentSoFar; sentSoFar += 1000000;   // glibc's tcp_info has no byte counters: a steady stand-in, with resent segments counted in MSS-sized pieces
    u8* o = (u8*)out; memset(o, 0, 88); u32 rtt = ti.tcpi_rtt; u64 bo = sentSoFar; u32 re = ti.tcpi_total_retrans * ti.tcpi_snd_mss;
    memcpy(o + 20, &rtt, 4); memcpy(o + 48, &bo, 8); memcpy(o + 68, &re, 4); *got = 88; return 0;
}
static int WINAPI w_recvfrom(SOCKET s, char* b, int n, int, void* a, int* al) { socklen_t l = al ? (socklen_t)*al : 0; int r = (int)recvfrom((int)s, b, (size_t)n, MSG_DONTWAIT, (sockaddr*)a, al ? &l : 0); if (al) *al = (int)l; return r; }
static int WINAPI w_ioctl(SOCKET s, long cmd, u32* v) { if ((u32)cmd == 0x8004667Eu) { int fl = fcntl((int)s, F_GETFL); return fcntl((int)s, F_SETFL, *v ? fl | O_NONBLOCK : fl & ~O_NONBLOCK); } return 0; }
static int WINAPI w_connect(SOCKET s, const void* a, int al) { return connect((int)s, (const sockaddr*)a, (socklen_t)al); }
static int WINAPI w_shutdown(SOCKET s, int how) { return shutdown((int)s, how == 1 ? SHUT_WR : SHUT_RDWR); }

// ---- the network: one Ethernet adapter, 192.168.77.5 with a gateway, on a network of category g_cat
static int g_cat = 1;
static const char* kGuid = "{6B29FC40-CA47-1067-B31D-00DD010662DA}";
static const u8 kGuidRaw[16] = {0x40, 0xFC, 0x29, 0x6B, 0x47, 0xCA, 0x67, 0x10, 0xB3, 0x1D, 0x00, 0xDD, 0x01, 0x06, 0x62, 0xDA};
static void p32(u8* b, int o, u32 v) { memcpy(b + o, &v, 4); }
static void pp(u8* b, int o, const void* p) { memcpy(b + o, &p, 8); }
static ULONG WINAPI fake_gaa(ULONG, ULONG, void*, void* buf, ULONG* sz) {
    const ULONG need = 2048;
    if (*sz < need) { *sz = need; return 111; }
    u8* b = (u8*)buf; memset(b, 0, need);
    u8 *ad = b, *name = b + 448, *fr = b + 512, *desc = b + 576, *uni = b + 704, *sa = b + 768, *gw = b + 800, *sg = b + 832, *suf = b + 848;
    strcpy((char*)name, kGuid);
    const char* f = "Ethernet"; for (int i = 0; f[i]; i++) fr[2 * i] = (u8)f[i];
    const char* d = "Realtek PCIe 2.5GbE"; for (int i = 0; d[i]; i++) desc[2 * i] = (u8)d[i];
    p32(ad, 0, 448); p32(ad, 4, 7); pp(ad, 16, name); pp(ad, 24, uni); pp(ad, 56, suf); pp(ad, 64, desc); pp(ad, 72, fr);
    p32(ad, 92, 0x80); p32(ad, 96, 1500); p32(ad, 100, 6); p32(ad, 104, 1); pp(ad, 208, gw); p32(ad, 216, 25);
    sa[0] = 2; sa[4] = 192; sa[5] = 168; sa[6] = 77; sa[7] = 5;
    pp(uni, 16, sa); p32(uni, 24, 16); p32(uni, 32, 3); p32(uni, 36, 3); p32(uni, 40, 4); uni[56] = 24;
    sg[0] = 2; sg[4] = 192; sg[5] = 168; sg[6] = 77; sg[7] = 1;
    pp(gw, 16, sg); p32(gw, 24, 16);
    return 0;
}
// COM: the Network List Manager with one connection on that adapter
struct Com { void** vt; };
static int g_enumAt;
static ULONG WINAPI c_release(void*) { return 0; }
static HRESULT WINAPI nlm_conns(void*, void** out);
static HRESULT WINAPI en_next(void*, ULONG, void** out, ULONG* got);
static HRESULT WINAPI conn_net(void*, void** out);
static HRESULT WINAPI conn_adapter(void*, GUID* g) { memcpy(g, kGuidRaw, 16); return 0; }
static HRESULT WINAPI net_cat(void*, int* c) { *c = g_cat; return 0; }
static void* vNlm[20], *vEn[20], *vConn[20], *vNet[20];
static Com oNlm = {vNlm}, oEn = {vEn}, oConn = {vConn}, oNet = {vNet};
static HRESULT WINAPI nlm_conns(void*, void** out) { g_enumAt = 0; *out = &oEn; return 0; }
static HRESULT WINAPI en_next(void*, ULONG, void** out, ULONG* got) { if (g_enumAt++) { *got = 0; return 1; } *out = &oConn; *got = 1; return 0; }
static HRESULT WINAPI conn_net(void*, void** out) { *out = &oNet; return 0; }
static HRESULT WINAPI co_init(void*, DWORD) { return 0; }
static void WINAPI co_uninit(void) {}
static HRESULT WINAPI co_create(const GUID*, void*, DWORD, const GUID*, void** out) { *out = &oNlm; return 0; }

#include <sys/random.h>
static LONG WINAPI w_rand(void*, u8* b, ULONG n, ULONG) { return getrandom(b, n, 0) == (ssize_t)n ? 0 : -1; }
HMODULE WINAPI LoadLibraryExW(LPCWSTR, HANDLE, DWORD) { return (HMODULE)1; }
FARPROC WINAPI GetProcAddress(HMODULE, LPCSTR n) {
    struct { const char* n; void* f; } t[] = {
        {"WSAStartup", (void*)w_startup}, {"WSACleanup", (void*)w_cleanup}, {"WSAGetLastError", (void*)w_lasterror}, {"socket", (void*)w_socket},
        {"bind", (void*)w_bind}, {"listen", (void*)w_listen}, {"accept", (void*)w_accept}, {"recv", (void*)w_recv}, {"send", (void*)w_send},
        {"closesocket", (void*)w_close}, {"select", (void*)w_select}, {"setsockopt", (void*)w_setsockopt}, {"getsockname", (void*)w_getsockname},
        {"shutdown", (void*)w_shutdown}, {"sendto", (void*)w_sendto}, {"recvfrom", (void*)w_recvfrom}, {"ioctlsocket", (void*)w_ioctl}, {"connect", (void*)w_connect}, {"WSAIoctl", (void*)w_wsaioctl}, {"GetAdaptersAddresses", (void*)fake_gaa}, {"CoInitializeEx", (void*)co_init},
        {"BCryptGenRandom", (void*)w_rand}, {"CoUninitialize", (void*)co_uninit}, {"CoCreateInstance", (void*)co_create}};
    for (auto& e : t) if (!strcmp(e.n, n)) return e.f;
    return 0;   // BCryptGenRandom and the rest: not needed here
}

// ---- a made-up PC whose readings move
static bool g_scr, g_inp, g_play, g_playCtl, g_playPad; static char g_playLay[720]; static char g_playMap[200]; static bool g_profOn;   // the Screen view and control switches, set by the test driver
static void snapshot(LiveSnap& s, int i) {
    mem_zero(&s, sizeof s); s.scrAllowed = g_scr; s.inpAllowed = g_scr && g_inp; s.playOn = g_play; s.playCtl = g_playCtl; s.playPad = g_playPad; s.playAudio = true; memcpy(s.playLay, g_playLay, sizeof g_playLay); memcpy(s.playMap, g_playMap, sizeof g_playMap);
    if (g_profOn) { s.profUsed[0] = s.profUsed[2] = true; wcopy(s.profName[0], 24, L"Shooter"); wcopy(s.profName[2], 24, L"Racing"); s.profActive = 0; }
    wcopy(s.pc, 64, L"TEST-PC"); wcopy(s.version, 16, L"0.11.0"); wcopy(s.cpuName, 64, L"AMD Ryzen 9 9950X"); wcopy(s.gpuName, 64, L"AMD Radeon RX 9070 XT");
    s.timeMs = 1761900000000ull + (u64)i * 1000; s.uptimeSec = 7200 + i; s.interval = 1;
    s.have = (1u << LV_N) - 1; s.actAllowed = true;   // one-tap actions on, power actions off
    double t = i / 6.0;
    s.v[LV_CPU] = (float)(30 + 25 * sin(t)); s.v[LV_CPUTEMP] = (float)(62 + 8 * sin(t * 0.5)); s.v[LV_RAM] = 38;
    s.v[LV_GPU] = (float)(70 + 25 * sin(t * 0.8)); s.v[LV_GPUTEMP] = (float)(66 + 6 * sin(t * 0.3)); s.v[LV_DISK] = (float)(5 + 4 * sin(t * 2));
    s.v[LV_DOWN] = (float)(900000 + 800000 * sin(t)); s.v[LV_UP] = (float)(90000 + 60000 * sin(t * 1.4));
    s.memTotal = 64ull << 30; s.memUsed = (u64)(s.memTotal * 0.38); s.cpuWarn = 85; s.gpuWarn = 95;
    s.spaceOk = true; wcopy(s.spaceDrive, 4, L"C:"); s.spaceFree = 1300000000000ull; s.spaceTotal = 2000000000000ull;
    s.driveN = 1; wcopy(s.drive[0].name, 64, L"Crucial T705 2TB"); s.drive[0].health = 1; s.drive[0].tempOk = true; s.drive[0].tempC = 51; s.drive[0].life = 100;
    s.alertsOn = true;
}

int main(int argc, char** argv) {
    int secs = argc > 1 ? atoi(argv[1]) : 30;
    if (argc > 2) g_cat = atoi(argv[2]);
    for (int i = 0; i < 20; i++) vNlm[i] = vEn[i] = vConn[i] = vNet[i] = (void*)c_release;
    vNlm[9] = (void*)nlm_conns; vEn[8] = (void*)en_next; vConn[7] = (void*)conn_net; vConn[12] = (void*)conn_adapter; vNet[18] = (void*)net_cat;
    load_res(3, "res/dash.html"); load_res(2, "res/fonts/Jersey25-Regular-subset.ttf");
    remote_start();
    remote_set_discover(true, argc > 3 && atoi(argv[3]) == 1);   // third argument 1: PIN pairing switched on
    static LiveSnap s;
    for (int i = 0; i < secs * 4; i++) {
        if (i % 4 == 0) { snapshot(s, i / 4); remote_feed(s); }
        if (const char* dir = getenv("NFT_TEST_DIR")) {   // the test driver talks to the app side through files in this folder
            char cf[300]; snprintf(cf, sizeof cf, "%s/ctl.in", dir);
            if (FILE* f = fopen(cf, "r")) {
                char line[200] = {0}; if (!fgets(line, sizeof line, f)) line[0] = 0; fclose(f); unlink(cf);
                char res[8192] = "ok"; char a[64] = {0};
                if (!strncmp(line, "screen", 6)) g_scr = line[7] == '1';
                else if (!strncmp(line, "control", 7)) g_inp = line[8] == '1';
                else if (!strncmp(line, "play ", 5)) g_play = line[5] == '1';
                else if (!strncmp(line, "playctl", 7)) g_playCtl = line[8] == '1';
                else if (!strncmp(line, "playpad", 7)) g_playPad = line[8] == '1';
                else if (!strncmp(line, "playmapoff", 10)) g_playMap[0] = 0;
                else if (!strncmp(line, "playmap", 7)) {   // A plays as B, B presses Space, LT clicks the left mouse button, the right stick moves the mouse
                    PadMap m; pad_map_defaults(m); m.t[PMS_A] = PMT_XBOX + PMS_B; m.t[PMS_B] = PMT_KEY + 32; m.t[PMS_LT] = PMT_MOUSE; m.rs = PMR_MOUSE; m.mouse = 10;
                    OB o(g_playMap, sizeof g_playMap); pad_map_encode(m, o); snprintf(res, sizeof res, "%s", g_playMap); }
                else if (!strncmp(line, "playprofs", 9)) g_profOn = true;
                else if (!strncmp(line, "playmapoff", 10)) g_playMap[0] = 0;
                else if (!strncmp(line, "profreq", 7)) snprintf(res, sizeof res, "%d", remote_play_take_profile());
                else if (!strncmp(line, "playlay", 7)) {   // a rearranged controller, made by the PC's own code: A bigger and white, Xbox hidden, half see-through, teal outlines, A moved
                    PadStyle st; pad_defaults(st); st.opacity = 50; st.cLine = 0x2EC4A6; st.border = 3; st.it[PK_A].size = 150; st.it[PK_A].color = 0xFFFFFF; st.it[PK_GD].hidden = 1; pad_move(st, PK_A, 600, 200); st.dead = 20;
                    OB o(g_playLay, sizeof g_playLay); pad_encode(st, o); snprintf(res, sizeof res, "%s", g_playLay); }
                else if (!strncmp(line, "playlogclear", 12)) g_playLog[0] = 0;
                else if (!strncmp(line, "playlog", 7)) snprintf(res, sizeof res, "%s", g_playLog);
                else if (!strncmp(line, "playstop", 8)) remote_play_stop();
                else if (!strncmp(line, "playchat ", 9)) { wchar_t w[160]; int k = 0; for (; line[9 + k] && line[9 + k] != '\n' && k < 159; k++) w[k] = (wchar_t)line[9 + k]; w[k] = 0; remote_play_chat(w); }
                else if (!strncmp(line, "playlines", 9)) { PlayChat c[12]; int n = remote_play_chat_lines(c, 12); char* o = res; o[0] = 0; for (int i = 0; i < n; i++) { char t[170]; int k = 0; for (; c[i].text[k] && k < 160; k++) t[k] = (char)c[i].text[k]; t[k] = 0; snprintf(o + strlen(o), sizeof res - strlen(o), "%s:%s|", c[i].mine ? "pc" : "viewer", t); } }
                else if (!strncmp(line, "playstatus", 10)) { PlayStatus ps; remote_play_status(ps); snprintf(res, sizeof res, "active=%d dev=%s aw=%d ah=%d", ps.active, ps.dev, ps.aw, ps.ah); }
                else if (!strncmp(line, "wakeseen", 8)) snprintf(res, sizeof res, "%s", g_wakeSeen);
                else if (!strncmp(line, "inputs", 6)) snprintf(res, sizeof res, "%s", g_inLog);
                else if (!strncmp(line, "revokeall", 9)) remote_revoke_all();
                else if (sscanf(line, "revoke %63s", a) == 1) snprintf(res, sizeof res, "%d", remote_revoke(a) ? 1 : 0);
                else if (!strncmp(line, "newcode", 7)) { remote_enroll_reset(); char c[40]; int s = 0; remote_enroll_code(c, &s); snprintf(res, sizeof res, "%s", c); }
                else if (!strncmp(line, "pending", 7)) { PendInfo pi; if (remote_pending(pi)) snprintf(res, sizeof res, "%s|%s|%u.%u.%u.%u", pi.name, pi.match, pi.ip[0], pi.ip[1], pi.ip[2], pi.ip[3]); else snprintf(res, sizeof res, "none"); }
                else if (!strncmp(line, "approve", 7)) remote_pending_answer(true);
                else if (!strncmp(line, "deny", 4)) remote_pending_answer(false);
                else if (!strncmp(line, "newpin", 6)) { remote_new_pin(); char pn[16]; remote_pin(pn); snprintf(res, sizeof res, "%s", pn); }
                char of[300]; snprintf(of, sizeof of, "%s/ctl.out", dir); FILE* o = fopen(of, "w"); if (o) { fputs(res, o); fclose(o); }
            }
        }
        if (i == 8) {
            if (const char* dir = getenv("NFT_TEST_DIR")) {
                char c[40]; int s = 0; remote_enroll_code(c, &s); char pn[16]; remote_pin(pn); char mt[40]; remote_metrics_token(mt);
                char of[300]; snprintf(of, sizeof of, "%s/info.txt", dir); FILE* o = fopen(of, "w");
                if (o) { fprintf(o, "%s %s %s %s\n", c, pn, mt, remote_cert_fp()); fclose(o); }
            }
            RemoteStatus st; remote_status(st);
            char ad[64]; int k = 0; for (; st.adapter[k] && k < 63; k++) ad[k] = (char)st.adapter[k]; ad[k] = 0;
            char why[160]; k = 0; for (; st.why[k] && k < 159; k++) why[k] = (char)st.why[k]; why[k] = 0;
            printf("STATUS state=%d port=%d ip=%d.%d.%d.%d adapter=%s private=%d why=%s\n", st.state, st.port, st.ip[0], st.ip[1], st.ip[2], st.ip[3], ad, st.privateN, why);
            fflush(stdout);
        }
        usleep(250000);
    }
    RemoteStatus st; remote_status(st);
    printf("FINAL served=%u refused=%u link=%u\n", st.served, st.refused, st.linkServed);
    remote_stop();
    remote_status(st);
    printf("STOPPED state=%d\n", st.state);
    return 0;
}
