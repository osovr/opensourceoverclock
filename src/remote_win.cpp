// Remote monitoring's web server: Winsock (ws2_32.dll, loaded when it's turned on), one background thread,
// one connection at a time (a few phones polling every couple of seconds is nothing). Which networks it
// answers on comes from the IP Helper API (the adapters and their addresses) and the Network List Manager
// (whether Windows calls each network Private or Public).
#include "win.h"
#include "remote.h"
#include "dash.h"
#include "fps.h"
#include "netinfo.h"
#include "netparse.h"
#include "peerproto.h"
#include "streamx.h"
#include "tls.h"
#include "remoteext.h"
#include "dropname.h"
#include "csp.h"
#include "screen.h"
#include "livepipe.h"
#include "inputparse.h"
#include "gamestream.h"

template <class F> static F fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }
template <class F> static F vfn(void* obj, int idx) { return (F)(*(void***)obj)[idx]; }
static void rel(void* o) { if (o) vfn<ULONG (WINAPI*)(void*)>(o, 2)(o); }

// ---------------------------------------------------------------- random bytes
typedef LONG (WINAPI *GenRandom_t)(void*, u8*, ULONG, ULONG);
typedef BOOL (WINAPI *RtlGenRandom_t)(void*, ULONG);
bool sys_random(void* out, int n) {
    static GenRandom_t gen; static RtlGenRandom_t rtl; static bool tried;
    if (!tried) {
        tried = true;
        gen = fn<GenRandom_t>(sysdll(L"bcrypt.dll"), "BCryptGenRandom");
        rtl = fn<RtlGenRandom_t>(sysdll(L"advapi32.dll"), "SystemFunction036");
    }
    if (gen && gen(0, (u8*)out, (ULONG)n, 2 /* BCRYPT_USE_SYSTEM_PREFERRED_RNG */) == 0) return true;
    return rtl && rtl(out, (ULONG)n);
}

// ---------------------------------------------------------------- Winsock
typedef UINT_PTR SOCKET;
static const SOCKET BAD_SOCKET = (SOCKET)~(UINT_PTR)0;
struct SockIn { u16 family, port; u8 addr[4]; u8 zero[8]; };
struct FdSet { u32 count; SOCKET fd[64]; };
struct TimeVal { LONG sec, usec; };
enum { AF_INET4 = 2, SOCK_STREAM_ = 1, SOCK_DGRAM_ = 2, IPPROTO_TCP_ = 6, IPPROTO_UDP_ = 17, SOL_SOCKET_ = 0xFFFF, SO_RCVTIMEO_ = 0x1006, SO_SNDTIMEO_ = 0x1005, SO_RCVBUF_ = 0x1002, FIONBIO_ = (int)0x8004667E,
       SO_EXCLUSIVE = ~4, SO_BROADCAST_ = 0x0020, SO_REUSEADDR_ = 0x0004, TCP_NODELAY_ = 1, SD_SEND_ = 1, E_ADDRINUSE = 10048, E_ACCES = 10013, E_WOULDBLOCK = 10035 };
typedef int    (WINAPI *WSAStartup_t)(WORD, void*);
typedef int    (WINAPI *WSACleanup_t)(void);
typedef int    (WINAPI *WSAGetLastError_t)(void);
typedef SOCKET (WINAPI *socket_t)(int, int, int);
typedef int    (WINAPI *bind_t)(SOCKET, const void*, int);
typedef int    (WINAPI *listen_t)(SOCKET, int);
typedef SOCKET (WINAPI *accept_t)(SOCKET, void*, int*);
typedef int    (WINAPI *recv_t)(SOCKET, char*, int, int);
typedef int    (WINAPI *send_t)(SOCKET, const char*, int, int);
typedef int    (WINAPI *closesocket_t)(SOCKET);
typedef int    (WINAPI *select_t)(int, FdSet*, FdSet*, FdSet*, const TimeVal*);
typedef int    (WINAPI *setsockopt_t)(SOCKET, int, int, const char*, int);
typedef int    (WINAPI *getsockname_t)(SOCKET, void*, int*);
typedef int    (WINAPI *shutdown_t)(SOCKET, int);
typedef int    (WINAPI *sendto_t)(SOCKET, const char*, int, int, const void*, int);
typedef int    (WINAPI *recvfrom_t)(SOCKET, char*, int, int, void*, int*);
typedef int (WINAPI *ioctlsocket_t)(SOCKET, long, u32*);
typedef int (WINAPI *connect_t)(SOCKET, const void*, int);
typedef int (WINAPI *wsaioctl_t)(SOCKET, DWORD, void*, DWORD, void*, DWORD, DWORD*, void*, void*);
static struct {
    WSAStartup_t startup; WSACleanup_t cleanup; WSAGetLastError_t lastError; socket_t socket_; bind_t bind_; listen_t listen_;
    accept_t accept_; recv_t recv_; send_t send_; closesocket_t close; select_t select_; setsockopt_t setopt; getsockname_t sockname;
    shutdown_t shutdown_; sendto_t sendto_; recvfrom_t recvfrom_; ioctlsocket_t ioctl_; connect_t connect_;
    wsaioctl_t wsaioctl;   // optional: the connection's health for the stream's numbers (Windows 10 1703 and later)
    bool ok;
} S;
// Sockets are inheritable by default; the programs OSOVR starts (PowerShell for the media page) must not keep copies of them.
static void no_inherit(UINT_PTR s) { SetHandleInformation((HANDLE)s, 1 /* HANDLE_FLAG_INHERIT */, 0); }
static bool ws_load() {
    HMODULE m = sysdll(L"ws2_32.dll");
    S.startup = fn<WSAStartup_t>(m, "WSAStartup"); S.cleanup = fn<WSACleanup_t>(m, "WSACleanup");
    S.lastError = fn<WSAGetLastError_t>(m, "WSAGetLastError"); S.socket_ = fn<socket_t>(m, "socket");
    S.bind_ = fn<bind_t>(m, "bind"); S.listen_ = fn<listen_t>(m, "listen"); S.accept_ = fn<accept_t>(m, "accept");
    S.recv_ = fn<recv_t>(m, "recv"); S.send_ = fn<send_t>(m, "send"); S.close = fn<closesocket_t>(m, "closesocket");
    S.select_ = fn<select_t>(m, "select"); S.setopt = fn<setsockopt_t>(m, "setsockopt"); S.sockname = fn<getsockname_t>(m, "getsockname");
    S.shutdown_ = fn<shutdown_t>(m, "shutdown"); S.sendto_ = fn<sendto_t>(m, "sendto"); S.recvfrom_ = fn<recvfrom_t>(m, "recvfrom"); S.ioctl_ = fn<ioctlsocket_t>(m, "ioctlsocket"); S.connect_ = fn<connect_t>(m, "connect"); S.wsaioctl = fn<wsaioctl_t>(m, "WSAIoctl");
    S.ok = S.startup && S.cleanup && S.lastError && S.socket_ && S.bind_ && S.listen_ && S.accept_ && S.recv_ && S.send_ && S.close &&
           S.select_ && S.setopt && S.sockname && S.shutdown_ && S.sendto_ && S.recvfrom_ && S.ioctl_ && S.connect_;
    if (!S.ok) return false;
    alignas(8) u8 wsa[512];
    S.ok = S.startup(0x0202, wsa) == 0;
    return S.ok;
}

// ---------------------------------------------------------------- state
static struct {
    SRWLOCK lock;
    HANDLE thread, wake;
    volatile LONG stop;
    bool running;
    DevKey dev[DEV_MAX]; char devName[DEV_MAX][24]; u64 devCreated[DEV_MAX], devSeen[DEV_MAX]; unsigned devVer;   // paired devices; guarded by lock
    struct { bool used, asked; int state; char tok[30], code[30], name[24], match[5]; u8 ip[4]; u64 until; char id[12], sealed[80]; } pend;   // a phone waiting for approval (state 0 waiting, 1 allowed, 2 denied); guarded by lock
    u64 denyUntil; int denies; u8 denyIp[4]; u64 denyIpUntil;   // a denied phone's address is shut out for 10 minutes; 3 denials pause all enrolling
    char enrollCode[30]; u64 enrollUntil; int enrollFails; char mtoken[30];   // the QR code's one-use code, wrong tries on it, and the Prometheus token; guarded by lock
    LiveSnap snap; LiveHist hist; bool haveSnap;
    bool fanPending; FanCmd fanCmd;   // guarded by lock
    ActCmd act[4]; int actN;          // queued one-tap actions, oldest first; guarded by lock
    volatile u64 ftTick;           // GetTickCount64 of the last frame-time request
    char pin[PIN_DIGITS + 1]; PinGuard guard;      // the PIN for actions, and the wrong-guess counter; guarded by lock
    TicketSlot tk[TK_SLOTS];             // one-time download tickets; guarded by lock
    ChSlot ch[CH_SLOTS];                 // one-use challenge nonces for the NFT-HMAC login; guarded by lock
    AuditLog audit;                      // recent activity; guarded by lock
    RemoteStatus st;
    bool discoverOn, discoverTrust;      // guarded by lock; read by the worker thread each loop
    wchar_t pcName[32];                  // this PC's own name for the beacon, set once by the worker thread
} R;

// ---------------------------------------------------------------- LAN discovery (UDP)
enum { BEACON_PORT = 47990, BEACON_EVERY_MS = 4000 };
struct PeerSlot { u8 ip[4]; int port; char name[PEER_NAME_CAP + 1]; char key[48]; bool haveKey; bool pair; u64 lastTick; bool used; };
static PeerSlot g_peer[PEER_MAX]; static int g_peerN;   // worker thread only (writer); handle() reads it from the same thread
static SRWLOCK g_peerLock; static bool g_peerLockInit;

static void peer_seen(const u8* ip, const PeerBeacon& b, u64 now) {
    if (!g_peerLockInit) { InitializeSRWLock(&g_peerLock); g_peerLockInit = true; }
    AcquireSRWLockExclusive(&g_peerLock);
    int slot = -1, sameIp = 0, oldestSame = -1; u64 oldestSameTick = ~0ull;
    for (int i = 0; i < g_peerN; i++) {
        if (!g_peer[i].used || mem_cmp_ne(g_peer[i].ip, ip, 4)) continue;
        if (g_peer[i].port == b.port) { slot = i; break; }
        sameIp++; if (g_peer[i].lastTick < oldestSameTick) { oldestSameTick = g_peer[i].lastTick; oldestSame = i; }
    }
    if (slot < 0 && sameIp >= 2) slot = oldestSame;   // one address can't fill the list with invented ports
    if (slot < 0) {
        if (g_peerN < PEER_MAX) slot = g_peerN++;
        else {   // replace the oldest
            u64 oldest = ~0ull; for (int i = 0; i < PEER_MAX; i++) if (g_peer[i].lastTick < oldest) { oldest = g_peer[i].lastTick; slot = i; }
        }
    }
    PeerSlot& s = g_peer[slot];
    mem_copy(s.ip, ip, 4); s.port = b.port; s.used = true; s.lastTick = now;
    int i = 0; for (; b.name[i] && i < PEER_NAME_CAP; i++) s.name[i] = b.name[i]; s.name[i] = 0;
    s.haveKey = false; s.key[0] = 0; s.pair = b.trust;   // a beacon never carries a key
    ReleaseSRWLockExclusive(&g_peerLock);
}
int remote_peers(RemotePeer* out, int cap) {
    if (!g_peerLockInit) return 0;
    u64 now = GetTickCount64(); int n = 0;
    AcquireSRWLockExclusive(&g_peerLock);
    for (int i = 0; i < g_peerN && n < cap; i++) {
        if (!g_peer[i].used || now - g_peer[i].lastTick > PEER_STALE_MS) continue;
        RemotePeer& o = out[n++]; mem_copy(o.ip, g_peer[i].ip, 4); o.port = g_peer[i].port;
        acopy(o.name, 32, g_peer[i].name); o.haveKey = false; o.key[0] = 0; o.pair = g_peer[i].pair; o.ageMs = now - g_peer[i].lastTick;
    }
    ReleaseSRWLockExclusive(&g_peerLock);
    return n;
}
void remote_set_discover(bool on, bool trust) {
    AcquireSRWLockExclusive(&R.lock); R.discoverOn = on; R.discoverTrust = on && trust; ReleaseSRWLockExclusive(&R.lock);
}

static bool on_wine() { HMODULE h = GetModuleHandleW(L"ntdll.dll"); return h && GetProcAddress(h, "wine_get_version") != 0; }
static void set_state(int state, const wchar_t* why) {
    AcquireSRWLockExclusive(&R.lock);
    R.st.state = state; wcopy(R.st.why, 320, why ? why : L"");
    ReleaseSRWLockExclusive(&R.lock);
}

static u64 wall_ms() { FILETIME_ ft; GetSystemTimeAsFileTime(&ft); u64 v = ((u64)ft.hi << 32) | ft.lo; return v > 116444736000000000ULL ? (v - 116444736000000000ULL) / 10000ULL : 0; }
// The activity list also goes to a small file, so a restart doesn't wipe the record of who did what.
struct AuRec { u64 wall; u8 ip[4]; u8 kind; u8 pad; short arg; };
static_assert(sizeof(AuRec) == 16, "AuRec layout");
static void audit_file(wchar_t* out, int cap) {
    out[0] = 0; wchar_t d[260]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", d, 260);
    if (!n || n > 200) return;
    WB w(out, cap); w.s(d).s(L"\\osovr\\remote-activity.log");
}
static void audit_append(const AuRec& r) {
    wchar_t p[300]; audit_file(p, 300); if (!p[0]) return;
    static bool madeDir;   // the folder may not exist yet on a first run (the settings file is what usually makes it)
    if (!madeDir) { madeDir = true; wchar_t d[300]; wcopy(d, 300, p); int k = wlen(d); while (k > 0 && d[k - 1] != L'\\') k--; if (k > 0) { d[k - 1] = 0; CreateDirectoryW(d, 0); } }
    HANDLE h = CreateFileW(p, 0x4 /* FILE_APPEND_DATA */, 1, 0, 4 /* OPEN_ALWAYS */, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD wr = 0; WriteFile(h, &r, sizeof r, &wr, 0); CloseHandle(h);
}
static void audit_restore() {   // newest 32 records; the file is cut back to those so it can't grow without end
    wchar_t p[300]; audit_file(p, 300); if (!p[0]) return;
    HANDLE h = CreateFileW(p, GENERIC_READ, 1, 0, 3 /* OPEN_EXISTING */, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    LONGLONG sz = 0; GetFileSizeEx(h, &sz);
    static AuRec rec[AU_CAP]; int n = 0, head = 0; long long total = 0;   // a ring: only the newest AU_CAP records are kept
    static u8 chunk[4096 - 4096 % sizeof(AuRec)]; int have = 0;
    for (;;) {
        DWORD got = 0; if (!ReadFile(h, chunk + have, (DWORD)(sizeof chunk - have), &got, 0) || !got) break;
        have += (int)got;
        int used = 0; while (have - used >= (int)sizeof(AuRec)) { mem_copy(&rec[head], chunk + used, sizeof(AuRec)); head = (head + 1) % AU_CAP; total++; used += (int)sizeof(AuRec); }
        for (int i = used; i < have; i++) chunk[i - used] = chunk[i];
        have -= used;
    }
    n = total < AU_CAP ? (int)total : AU_CAP;
    static AuRec ord[AU_CAP]; for (int i = 0; i < n; i++) ord[i] = rec[(head - n + i + AU_CAP * 2) % AU_CAP];
    for (int i = 0; i < n; i++) rec[i] = ord[i];
    CloseHandle(h);
    AcquireSRWLockExclusive(&R.lock);
    R.audit.n = 0;
    for (int i = 0; i < n; i++) { AuditEv& e = R.audit.e[R.audit.n++]; e.tick = 0; e.wall = rec[i].wall; mem_copy(e.ip, rec[i].ip, 4); e.kind = rec[i].kind; e.arg = rec[i].arg; }
    ReleaseSRWLockExclusive(&R.lock);
    if (total > AU_CAP * 8) {
        HANDLE w = CreateFileW(p, GENERIC_WRITE, 0, 0, 2 /* CREATE_ALWAYS */, FILE_ATTRIBUTE_NORMAL, 0);
        if (w != INVALID_HANDLE_VALUE) { DWORD wr = 0; WriteFile(w, rec, (DWORD)(n * sizeof(AuRec)), &wr, 0); CloseHandle(w); }
    }
}
// to be called with the lock held
static void au_add_p(int kind, const u8* ip, int arg, u64 now) {
    au_add(R.audit, kind, ip, arg, now);
    AuditEv& e = R.audit.e[R.audit.n - 1]; e.wall = wall_ms();
    AuRec r; mem_zero(&r, sizeof r); r.wall = e.wall; mem_copy(r.ip, ip, 4); r.kind = (u8)kind; r.arg = (short)arg; audit_append(r);
}
static void audit(int kind, const u8* ip, int arg) {
    AcquireSRWLockExclusive(&R.lock); au_add_p(kind, ip, arg, GetTickCount64()); ReleaseSRWLockExclusive(&R.lock);
}
int remote_audit(AuditEv* out, int cap) {   // newest first
    if (!R.running) return 0;
    int n = 0;
    AcquireSRWLockExclusive(&R.lock);
    u64 nowT = GetTickCount64(), nowW = wall_ms();
    for (int i = R.audit.n - 1; i >= 0 && n < cap; i--) { out[n] = R.audit.e[i]; u64 ago = nowW > out[n].wall ? nowW - out[n].wall : 0; out[n].tick = nowT - ago; n++; }   // unsigned wrap is fine: callers subtract it from now
    ReleaseSRWLockExclusive(&R.lock);
    return n;
}
const char* remote_cert_fp() { return tls_fingerprint(); }

// ---------------------------------------------------------------- which local addresses may answer
// An address on an adapter whose network Windows calls Private or Domain, a Tailscale address (100.64/10;
// Tailscale checks who's on its network itself) and this PC (127/8).
enum { ALLOW_MAX = 16 };
static struct { u8 ip[ALLOW_MAX][4]; int n; } g_allow;   // the server thread's own copy

typedef ULONG (WINAPI *GAA_t)(ULONG, ULONG, void*, void*, ULONG*);
typedef HRESULT (WINAPI *CoInit_t)(void*, DWORD);
typedef void    (WINAPI *CoUninit_t)(void);
typedef HRESULT (WINAPI *CoCreate_t)(const GUID*, void*, DWORD, const GUID*, void**);
static struct { GAA_t gaa; CoCreate_t coCreate; CoUninit_t coUninit; bool com; void* nlm; u8* buf; ULONG cap; } N;
static const GUID kClsidNLM = {0xDCB00C01, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};
static const GUID kIidNLM   = {0xDCB00000, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};

static void net_load() {
    N.gaa = fn<GAA_t>(sysdll(L"iphlpapi.dll"), "GetAdaptersAddresses");
    HMODULE ole = sysdll(L"ole32.dll");
    CoInit_t init = fn<CoInit_t>(ole, "CoInitializeEx");
    N.coCreate = fn<CoCreate_t>(ole, "CoCreateInstance"); N.coUninit = fn<CoUninit_t>(ole, "CoUninitialize");
    if (init && N.coCreate && N.coUninit) N.com = init(0, 0 /* COINIT_MULTITHREADED */) >= 0;
}

// Private and domain networks, by adapter GUID ("{...}"). INetworkListManager: GetNetworkConnections 9.
// IEnumNetworkConnections: Next 8. INetworkConnection: GetNetwork 7, GetAdapterId 12. INetwork: GetCategory 18.
enum { PRIV_MAX = 16 };
static int private_adapters(wchar_t (*out)[40]) {
    if (!N.com) return -1;
    if (!N.nlm && N.coCreate(&kClsidNLM, 0, 0x17 /* CLSCTX_ALL */, &kIidNLM, &N.nlm) < 0) { N.nlm = 0; return -1; }
    void* en = 0; int n = 0;
    if (vfn<HRESULT (WINAPI*)(void*, void**)>(N.nlm, 9)(N.nlm, &en) < 0 || !en) return -1;
    for (int guard = 0; guard < 64 && n < PRIV_MAX; guard++) {
        void* conn = 0; ULONG got = 0;
        if (vfn<HRESULT (WINAPI*)(void*, ULONG, void**, ULONG*)>(en, 8)(en, 1, &conn, &got) != 0 || !got || !conn) break;
        GUID ad; void* net = 0; int cat = -1;
        if (vfn<HRESULT (WINAPI*)(void*, void**)>(conn, 7)(conn, &net) >= 0 && net) {
            vfn<HRESULT (WINAPI*)(void*, int*)>(net, 18)(net, &cat);
            rel(net);
        }
        if ((cat == 1 || cat == 2) && vfn<HRESULT (WINAPI*)(void*, GUID*)>(conn, 12)(conn, &ad) >= 0) nf_guid((const u8*)&ad, out[n++], 40);
        rel(conn);
    }
    rel(en);
    return n;
}
static bool guid_same(const wchar_t* a, const wchar_t* b) {
    int i = 0; for (; a[i] && b[i]; i++) if (wlower(a[i]) != wlower(b[i])) return false;
    return !a[i] && !b[i];
}
static bool is_ts(const u8* a) { return a[0] == 100 && (a[1] & 0xC0) == 64; }

static void refresh_networks() {
    static wchar_t priv[PRIV_MAX][40];
    int pn = private_adapters(priv);
    g_allow.n = 0;
    u8 lo[4] = {127, 0, 0, 1}; mem_copy(g_allow.ip[g_allow.n++], lo, 4);
    RemoteStatus s; mem_zero(&s, sizeof s);
    if (N.gaa) {
        if (!N.buf) { N.cap = 32 * 1024; N.buf = (u8*)mem_alloc(N.cap); }
        ULONG r = 111;
        for (int tries = 0; N.buf && tries < 4; tries++) {
            ULONG sz = N.cap;
            r = N.gaa(AF_INET4, 0x2 | 0x4 | 0x8 | 0x80 /* skip anycast, multicast, DNS; gateways */, 0, N.buf, &sz);
            if (r != 111 /* ERROR_BUFFER_OVERFLOW */) break;
            mem_free(N.buf); N.cap = sz + 4096; N.buf = (u8*)mem_alloc(N.cap);
        }
        static NetAdapter a;
        u32 bestMetric = 0xFFFFFFFF;
        for (const u8* p = r == 0 && N.buf ? N.buf : 0; p; p = nf_ptr(p, 8)) {
            mem_zero(&a, sizeof a);
            if (!nf_gaa_one(p, a) || a.oper != OPER_UP || a.ifType == IFT_LOOPBACK) continue;
            bool pv = false;
            for (int k = 0; k < pn; k++) if (guid_same(priv[k], a.guidStr)) pv = true;
            for (int i = 0; i < a.ipN; i++) {
                const NetIp& ip = a.ip[i];
                if (ip.v6) continue;
                bool ts = is_ts(ip.raw);
                if (ts && !s.tsOk) { s.tsOk = true; mem_copy(s.tsIp, ip.raw, 4); }
                if ((pv || ts) && g_allow.n < ALLOW_MAX) mem_copy(g_allow.ip[g_allow.n++], ip.raw, 4);
                // the address to show: a private adapter with a gateway (the home network), lowest metric first
                if (pv && !ts && ip.raw[0] != 169 && a.gw4Ok && a.ipv4Metric < bestMetric) {
                    bestMetric = a.ipv4Metric; s.ipOk = true; mem_copy(s.ip, ip.raw, 4); wcopy(s.adapter, 64, a.alias);
                }
                if (pv && !ts && !s.ipOk && ip.raw[0] != 169) { mem_copy(s.ip, ip.raw, 4); wcopy(s.adapter, 64, a.alias); s.ipOk = true; bestMetric = 0xFFFFFFFE; }
            }
            if (pv) s.privateN++;
        }
    }
    AcquireSRWLockExclusive(&R.lock);
    R.st.ipOk = s.ipOk; mem_copy(R.st.ip, s.ip, 4); wcopy(R.st.adapter, 64, s.adapter);
    R.st.tsOk = s.tsOk; mem_copy(R.st.tsIp, s.tsIp, 4); R.st.privateN = pn < 0 ? -1 : s.privateN;
    ReleaseSRWLockExclusive(&R.lock);
}
static bool local_allowed(const u8* a) {
    if (a[0] == 127) return true;
    for (int i = 0; i < g_allow.n; i++) if (!mem_cmp_ne(g_allow.ip[i], a, 4)) return true;
    return false;
}

// ---------------------------------------------------------------- answering
enum { OUT_CAP = 96 * 1024 };
static char g_out[OUT_CAP];      // the response
static char g_body[OUT_CAP];     // its body, before the headers go in front

static const void* resource(int id, DWORD& n) {
    HMODULE inst = GetModuleHandleW(0);
    HRSRC r = FindResourceW(inst, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10 /* RT_RCDATA */));
    HGLOBAL g = r ? LoadResource(inst, r) : 0;
    n = r ? SizeofResource(inst, r) : 0;
    return g ? LockResource(g) : 0;
}
// Connections waiting for their request. Browsers open spare connections they may never use, so each is
// read only when it has data, and dropped after a few seconds. An upload to the file drop folder stays open while its
// body streams to a ".part" file, then is renamed into place.
enum { CONN_MAX = 24, REQ_CAP = 4096, KEEP_IDLE_MS = 20000, DL_CHUNK = 32768 };
struct Conn {
    SOCKET s; u8 peer[4]; int n; u64 t0; char buf[REQ_CAP]; TlsConn tls;
    bool upActive; HANDLE upFile; u64 upLeft, upTotal; wchar_t upPart[300], upFinal[300], upName[110];
    const u8* xtra; int xtraN;   // plaintext that arrived with the headers but didn't fit in buf (an upload's first bytes)
    bool kept;                   // has answered a request and is waiting for the next one (HTTP keep-alive)
    bool dlActive; HANDLE dlFile; u64 dlLeft, dlTotal; wchar_t dlName[110];   // a download from the drop folder, sent a piece at a time between other requests
};
static Conn* g_curConn;
static bool g_playHand; static int g_playDev = -1;   // handle() accepted a game streaming WebSocket: the worker hands the connection to its own thread
static void xfer_json(OB& o);   // the downloads going out right now (defined once the connection table exists)
static TlsConn* g_curTls;   // the connection respond() is currently writing to, so it can route through TLS
static bool g_sendBad;      // a send failed (the other side went away)
// Keep-alive: the phone polls several times a second, and a fresh TLS handshake for every request cost far more than
// the request. handle() allows it for plain requests with no body; respond() then says so and the connection stays.
static bool g_keepAlive, g_replied;
static char g_xhdr[480];
static u64 g_scrLast;   // when the still picture was last asked for, to free its buffer once nobody is watching   // one extra response header line for the next respond() (the screen view's picture size and hash), cleared after use
static char g_origin[80];   // the request's Origin, when it is another OSOVR PC's page on this network (the only cross-origin reader allowed)
static void send_raw_all(SOCKET c, const char* p, int n) {
    while (n > 0) { int k = S.send_(c, p, n, 0); if (k <= 0) { g_sendBad = true; return; } p += k; n -= k; }
}
static void send_all(SOCKET c, const char* p, int n) {
    if (g_curTls) { tls_write(*g_curTls, p, n, [&](const char* d, int l) { send_raw_all(c, d, l); }); return; }
    send_raw_all(c, p, n);
}
// status 200/204/401/404/405; kind: 0 none, 1 JSON, 2 Prometheus text, 3 page, 4 font
static void respond(SOCKET c, int status, int kind, const char* body, int n, bool cors) {
    OB o(g_out, OUT_CAP);
    o.s("HTTP/1.1 ").u((u64)status).s(status == 200 ? " OK" : status == 202 ? " Accepted" : status == 204 ? " No Content" : status == 401 ? " Unauthorized" :
                                       status == 404 ? " Not Found" : status == 400 ? " Bad Request" : status == 403 ? " Forbidden" : status == 429 ? " Too Many Requests" : " Method Not Allowed").s("\r\n");
    if (kind == 1) o.s("Content-Type: application/json; charset=utf-8\r\n");
    if (kind == 2) o.s("Content-Type: text/plain; version=0.0.4; charset=utf-8\r\n");
    if (kind == 3) o.s("Content-Type: text/html; charset=utf-8\r\n"
                       "Content-Security-Policy: " CSP_PAGE "\r\n"
                       "X-Frame-Options: DENY\r\n");
    if (kind == 5) o.s("Content-Type: application/manifest+json; charset=utf-8\r\n");
    if (kind == 6) o.s("Content-Type: text/javascript; charset=utf-8\r\n");
    if (kind == 7) o.s("Content-Type: image/svg+xml\r\nCache-Control: max-age=86400\r\n");
    if (kind == 8) o.s("Content-Type: image/png\r\nCache-Control: max-age=86400\r\n");
    if (kind == 9) o.s("Content-Type: image/jpeg\r\n");
    if (kind == 10) o.s("Content-Type: application/octet-stream\r\n");
    if (kind == 4) o.s("Content-Type: font/ttf\r\nCache-Control: max-age=86400\r\n");
    else if (kind != 7 && kind != 8) o.s("Cache-Control: no-store\r\n");
    bool xo = cors && g_origin[0];   // answers to another page's script go only to a local-network OSOVR origin; no wildcard
    if (xo) o.s("Access-Control-Allow-Origin: ").s(g_origin).s("\r\nVary: Origin\r\n");
    if (status == 204 && xo) o.s("Access-Control-Allow-Methods: GET, POST\r\nAccess-Control-Allow-Headers: Authorization, Content-Type\r\n"
                                 "Access-Control-Allow-Private-Network: true\r\nAccess-Control-Max-Age: 600\r\n");
    if (g_xhdr[0]) { o.s(g_xhdr); g_xhdr[0] = 0; }
    if (status == 405) o.s("Allow: GET, POST, OPTIONS\r\n");
    o.s("X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n").s(g_keepAlive ? "Connection: keep-alive\r\nKeep-Alive: timeout=15\r\n" : "Connection: close\r\n").s("Content-Length: ").u((u64)n).s("\r\n\r\n");
    g_replied = true;
    send_all(c, g_out, o.n);
    if (n) send_all(c, body, n);
}
// Installable-page files. The key stays in the page's address (#key), which the page saves for its home-screen launch.
static const char PWA_MANIFEST[] =
    "{\"name\":\"OSOVR\",\"short_name\":\"OSOVR\",\"start_url\":\"/\",\"scope\":\"/\",\"display\":\"standalone\","
    "\"background_color\":\"#000000\",\"theme_color\":\"#000000\","
    "\"icons\":[{\"src\":\"/icon-256.png\",\"sizes\":\"256x256\",\"type\":\"image/png\",\"purpose\":\"any\"},{\"src\":\"/icon-512.png\",\"sizes\":\"512x512\",\"type\":\"image/png\",\"purpose\":\"any\"}]}";
static const char PWA_SW[] =
    "const C='osovr-shell-4',F=['/','/jersey.ttf','/stack.ttf','/pixel.ttf','/icon-128.png'];\n"
    "addEventListener('install',e=>{e.waitUntil(caches.open(C).then(c=>c.addAll(F)).then(()=>skipWaiting()))});\n"
    "addEventListener('activate',e=>{e.waitUntil(caches.keys().then(k=>Promise.all(k.filter(x=>x!==C).map(x=>caches.delete(x)))).then(()=>clients.claim()))});\n"
    "addEventListener('fetch',e=>{const u=new URL(e.request.url);if(e.request.method!=='GET'||u.origin!==location.origin||u.pathname.startsWith('/api/')||u.pathname==='/metrics')return;\n"
    "e.respondWith(fetch(e.request).then(r=>{if(r.ok){const k=r.clone();caches.open(C).then(c=>c.put(e.request,k))}return r}).catch(()=>caches.match(e.request,{ignoreSearch:true})))});\n";
static void json_error(SOCKET c, int status, const char* msg) {
    OB b(g_body, OUT_CAP); b.s("{\"error\":\"").s(msg).s("\"}");
    respond(c, status, 1, g_body, b.n, status != 401);   // a wrong or missing key gets no cross-origin answer: other websites can't even tell this is OSOVR
}

static void bump(bool served, const u8* peer, bool link = false) {
    AcquireSRWLockExclusive(&R.lock);
    if (served && link) { R.st.served++; R.st.linkServed++; R.st.linkTick = GetTickCount64(); }   // came through Tailscale on this PC
    else if (served) { R.st.served++; R.st.lastTick = GetTickCount64(); mem_copy(R.st.lastPeer, peer, 4); }
    else R.st.refused++;
    ReleaseSRWLockExclusive(&R.lock);
}
// Actions need the PIN shown on this PC (the p= parameter) on top of the access key. Five wrong guesses lock every PIN-guarded
// action (five minutes, then longer each time), and the PIN is replaced the moment a lock starts. Returns true when the request
// may go on; otherwise the answer has been sent.
static bool pin_gate(SOCKET c, const HttpReq& r, const u8* peer) {
    char p[PIN_DIGITS + 4]; rp_param(r.query, "p", p, PIN_DIGITS + 4);
    AcquireSRWLockExclusive(&R.lock);
    u64 now = GetTickCount64();
    int secs = pin_lock_secs(R.guard, now), res = PIN_LOCKED;
    bool newLock = false;
    if (!secs) res = p[0] ? pin_try(R.guard, p, R.pin, now) : PIN_BAD;
    if (res == PIN_LOCKED && !secs) { secs = pin_lock_secs(R.guard, now); newLock = true; }
    if (newLock) { u8 rb[4] = {0}; if (sys_random(rb, 4)) pin_make(rb, R.pin); else R.pin[0] = 0;   // no random numbers: fail closed (an empty PIN matches nothing) rather than make a guessable one
        au_add_p(AU_PINLOCK, peer, secs, now); }
    else if (res == PIN_WRONG) au_add_p(AU_PINBAD, peer, 0, now);
    ReleaseSRWLockExclusive(&R.lock);
    if (res == PIN_OK) return true;
    if (res == PIN_LOCKED) { char m[40]; OB o(m, 40); o.s("pin locked ").u((u64)secs); json_error(c, 429, m); }
    else json_error(c, 403, res == PIN_WRONG ? "pin wrong" : "pin needed");
    return false;
}
// ---- uploads to the file drop folder: the body streams to "<name>.part" and is renamed when it is all there
static void upload_finish(SOCKET c, Conn& u) {
    CloseHandle(u.upFile); u.upActive = false;
    if (!MoveFileExW(u.upPart, u.upFinal, 0)) { DeleteFileW(u.upPart); json_error(c, 500, "couldn't save the file"); return; }
    drop_mark(u.upFinal);   // "came from the network", so Windows warns before anything in it is run
    OB b(g_body, OUT_CAP); b.s("{\"ok\":true,\"name\":").js(u.upName).s(",\"bytes\":").u(u.upTotal).c('}');
    respond(c, 200, 1, g_body, b.n, true);
}
static bool upload_write(Conn& u, const u8* p, u64 n) {
    if (n > u.upLeft) n = u.upLeft;   // anything past the announced length is ignored
    while (n) {
        DWORD chunk = n > 1048576 ? 1048576 : (DWORD)n, w = 0;
        if (!WriteFile(u.upFile, p, chunk, &w, 0) || w != chunk) return false;
        p += chunk; n -= chunk; u.upLeft -= chunk;
    }
    return true;
}
// Starts an upload. Everything has been checked (key, PIN, switch); this checks the name and length, opens the file,
// writes what already arrived. Returns true when the connection should stay open for the rest of the body.
static bool upload_begin(SOCKET c, Conn& u, const char* req, int n, const char* nameUtf8) {
    wchar_t name[110];
    if (!drop_name(nameUtf8, name, 110)) { json_error(c, 400, "that file name isn't allowed"); return false; }
    int at = rp_body_at(req, n); long long cl = at >= 0 ? rp_content_length(req, at) : -1;
    if (cl < 0) { json_error(c, 400, "Content-Length needed"); return false; }
    if ((u64)cl > DROP_MAX_BYTES) { json_error(c, 400, "too big, the limit is 100 GB"); return false; }
    if (!drop_path(name, u.upFinal, 300, false) || !drop_path(name, u.upPart, 300, true)) { json_error(c, 500, "couldn't open the drop folder"); return false; }
    if (GetFileAttributesW(u.upFinal) != 0xFFFFFFFF) { json_error(c, 409, "a file with that name is already in the folder; delete it first"); return false; }
    {   // room for it first, with a little to spare
        wchar_t dir[300]; wcopy(dir, 300, u.upPart); int e = wlen(dir); while (e > 0 && dir[e - 1] != L'\\') e--; if (e > 0) dir[e - 1] = 0;
        ULONGLONG avail = 0, tot = 0, fr = 0;
        if (GetDiskFreeSpaceExW(dir, &avail, &tot, &fr) && avail < (u64)cl + 64ull * 1024 * 1024) { json_error(c, 400, "not enough free space on this PC for that file"); return false; }
    }
    DeleteFileW(u.upPart);   // a leftover from a crash (one still being written can't be deleted, and then the next line refuses)
    u.upFile = CreateFileW(u.upPart, GENERIC_WRITE, 0, 0, 1 /* CREATE_NEW: never takes over a half-written file */, 0x80 /* normal */, 0);
    if (u.upFile == INVALID_HANDLE_VALUE) { json_error(c, 500, "couldn't create the file"); return false; }
    wcopy(u.upName, 110, name); u.upTotal = (u64)cl; u.upLeft = (u64)cl; u.upActive = true;
    bool ok = upload_write(u, (const u8*)req + at, (u64)(n - at));
    if (ok && u.xtra && u.xtraN > 0) ok = upload_write(u, u.xtra, (u64)u.xtraN);
    if (!ok) { CloseHandle(u.upFile); DeleteFileW(u.upPart); u.upActive = false; json_error(c, 500, "couldn't write the file (disk full?)"); return false; }
    if (u.upLeft == 0) { upload_finish(c, u); return false; }
    return true;
}

// ---- pulling a file straight from another OSOVR PC. The phone only starts it (with this PC's PIN) and watches; this PC
// connects to the other one itself, over TLS with the other PC's access key, and writes the file into its own drop folder
// as "<name>.part", renamed when every byte is there. One at a time, on its own thread, so the dashboard keeps answering.
enum { PULL_IDLE = 0, PULL_RUN = 1, PULL_DONE = 2, PULL_FAIL = 3, PULL_BUF = 1 << 20 };
static struct {
    int state; u64 done, total; char err[96]; wchar_t name[110];   // guarded by R.lock
    u8 ip[4]; int port; char tk[TK_LEN + 1]; char fp[72]; char nm[130]; wchar_t wn[110];   // the job: written before the thread starts, read only by it
    volatile LONG cancel; HANDLE thread;
} PL;
static char g_pullBuf[PULL_BUF];
static bool pull_dead() { return R.stop || PL.cancel; }
static void pull_progress(u64 done, u64 total) { AcquireSRWLockExclusive(&R.lock); PL.done = done; PL.total = total; ReleaseSRWLockExclusive(&R.lock); }
struct PullCtx { SOCKET s; HANDLE f; bool tlsUp; };
static TlsConn g_pullTls;
// Returns 0 on success, otherwise what went wrong in words the person can act on.
static const char* pull_inner(PullCtx& x, char* why) {
    why[0] = 0;
    x.s = S.socket_(AF_INET4, SOCK_STREAM_, IPPROTO_TCP_);
    if (x.s == BAD_SOCKET) return "couldn't open a connection";
    no_inherit(x.s);
    SockIn a; mem_zero(&a, sizeof a); a.family = AF_INET4; a.port = (u16)(((PL.port & 0xFF) << 8) | (PL.port >> 8)); mem_copy(a.addr, PL.ip, 4);
    u32 nb = 1; S.ioctl_(x.s, FIONBIO_, &nb);   // connecting waits at most 6 seconds (and checks for Cancel)
    bool up = S.connect_(x.s, &a, sizeof a) == 0;
    if (!up && S.lastError() == E_WOULDBLOCK) {
        for (int i = 0; i < 12 && !up; i++) {
            if (pull_dead()) return "cancelled";
            FdSet w; w.count = 1; w.fd[0] = x.s; FdSet ex; ex.count = 1; ex.fd[0] = x.s; TimeVal tv; tv.sec = 0; tv.usec = 500000;
            int k = S.select_(0, 0, &w, &ex, &tv);
            if (k > 0) { up = w.count > 0; break; }
        }
    }
    nb = 0; S.ioctl_(x.s, FIONBIO_, &nb);
    if (!up) return "couldn't reach the other PC (is it on, and is OSOVR's Remote monitor on there?)";
    DWORD to = 15000; S.setopt(x.s, SOL_SOCKET_, SO_RCVTIMEO_, (const char*)&to, 4); S.setopt(x.s, SOL_SOCKET_, SO_SNDTIMEO_, (const char*)&to, 4);
    int big = 1 << 20; S.setopt(x.s, SOL_SOCKET_, SO_RCVBUF_, (const char*)&big, 4);
    int one = 1; S.setopt(x.s, IPPROTO_TCP_, TCP_NODELAY_, (const char*)&one, 4);
    SOCKET sk = x.s;
    auto rr = [sk](char* p, int cap) { return S.recv_(sk, p, cap, 0); };
    auto rs = [sk](const char* p, int n) { while (n > 0) { int k = S.send_(sk, p, n, 0); if (k <= 0) return; p += k; n -= k; } };
    tls_conn_reset(g_pullTls); TlsConn& t = g_pullTls;
    if (!tls_connect(t, rr, rs, PL.fp)) return "couldn't make a secure connection that matches the other PC's certificate (it may have been replaced: pair with it again)";
    x.tlsUp = true;
    char req[1536]; OB o(req, 1536);
    o.s("GET /api/drop/get?n="); rp_pct(o, PL.nm);   // the ticket stands in for the other PC's key: this PC never learns it
    o.s("&t=").s(PL.tk).s(" HTTP/1.1\r\nHost: ").u(PL.ip[0]).c('.').u(PL.ip[1]).c('.').u(PL.ip[2]).c('.').u(PL.ip[3]).c(':').u((u64)PL.port)
     .s("\r\nConnection: close\r\n\r\n");
    if (o.over) return "that file name is too long";
    tls_write(t, req, o.n, rs);
    if (t.failed) return "the other PC went away";
    // the answer's headers
    char hdr[4096]; int hn = 0, off = -1;
    while (off < 0) {
        if (pull_dead()) return "cancelled";
        int got = tls_pump_decrypt(t, rr, true);
        if (got < 0 || (got == 0 && t.failed)) return "the other PC closed the connection";
        if (got == 0) continue;
        int i = 0;
        for (; i < t.plainN; i++) {
            if (hn >= 4095) return "the other PC sent something unexpected";
            hdr[hn++] = (char)t.plain[i];
            if (hn >= 4 && hdr[hn - 1] == '\n' && hdr[hn - 2] == '\r' && hdr[hn - 3] == '\n' && hdr[hn - 4] == '\r') { off = i + 1; break; }
        }
        if (off < 0) t.plainN = 0;
    }
    hdr[hn] = 0;
    int status = rp_status_code(hdr, hn);
    if (status != 200) {
        char m[80]; rp_json_error((const char*)t.plain + off, t.plainN - off, m, 80);
        if (status == 401 || status == 403) return "the other PC refused the ticket (it lasts one minute and one download; try again)";
        if (m[0]) { OB e(why, 96); e.s("the other PC said: "); for (int i = 0; m[i]; i++) if ((u8)m[i] >= 0x20) e.c(m[i]); return why; }
        OB e(why, 96); e.s("the other PC answered ").u(status < 0 ? 0 : (u64)status); return why;
    }
    long long cl = rp_content_length(hdr, hn);
    if (cl < 0) return "the other PC didn't say how big the file is";
    u64 total = (u64)cl;
    if (total > DROP_MAX_BYTES) return "that file is over the 100 GB limit";
    wchar_t fin[300], part[300];
    if (!drop_path(PL.wn, fin, 300, false) || !drop_path(PL.wn, part, 300, true)) return "couldn't open this PC's drop folder";
    {   // room for it first, with a little to spare
        wchar_t dir[300]; wcopy(dir, 300, part); int e = wlen(dir); while (e > 0 && dir[e - 1] != L'\\') e--; if (e > 0) dir[e - 1] = 0;
        ULONGLONG avail = 0, tot = 0, fr = 0;
        if (GetDiskFreeSpaceExW(dir, &avail, &tot, &fr) && avail < total + 64ull * 1024 * 1024) return "not enough free space on this PC for that file";
    }
    if (GetFileAttributesW(fin) != 0xFFFFFFFF) return "a file with that name is already in this PC's drop folder; delete it first";
    DeleteFileW(part);
    x.f = CreateFileW(part, GENERIC_WRITE, 0, 0, 1 /* CREATE_NEW */, 0x80 | 0x08000000 /* normal, sequential */, 0);
    if (x.f == INVALID_HANDLE_VALUE) { x.f = 0; return "couldn't create the file in this PC's drop folder"; }
    u64 done = 0, lastReport = 0, lastTick = GetTickCount64(); u32 wb = 0; bool werr = false;
    pull_progress(0, total);
    auto flush = [&]() { if (wb) { DWORD w = 0; if (!WriteFile(x.f, g_pullBuf, wb, &w, 0) || w != wb) werr = true; wb = 0; } };
    auto take = [&](const u8* p, u64 n) {
        if (n > total - done) n = total - done;
        done += n;
        while (n && !werr) { u32 c = (u32)(n > (u64)(PULL_BUF - wb) ? (u64)(PULL_BUF - wb) : n); mem_copy(g_pullBuf + wb, p, c); wb += c; p += c; n -= c; if (wb == PULL_BUF) flush(); }
        u64 now = GetTickCount64();
        if (done - lastReport >= (4u << 20) || now - lastTick >= 400) { lastReport = done; lastTick = now; pull_progress(done, total); }
    };
    take(t.plain + off, (u64)(t.plainN - off)); t.plainN = 0;
    while (done < total && !werr) {
        if (pull_dead()) return "cancelled";
        int got = tls_pump_decrypt(t, rr, true);
        if (got < 0 || (got == 0 && t.failed)) break;
        if (got == 0) continue;
        take(t.plain, (u64)got); t.plainN = 0;
    }
    flush();
    if (werr) return "couldn't write the file (is the disk full?)";
    if (done < total) { OB e(why, 96); e.s("the connection dropped at ").u(done >> 20).s(" MB of ").u(total >> 20).s(" MB"); return why; }
    pull_progress(done, total);
    CloseHandle(x.f); x.f = 0;
    if (!MoveFileExW(part, fin, 0)) return "couldn't save the file";
    drop_mark(fin);
    return 0;
}
static DWORD WINAPI pull_worker(void*) {
    PullCtx x; x.s = BAD_SOCKET; x.f = 0; x.tlsUp = false;
    char why[96]; const char* err = pull_inner(x, why);
    if (x.tlsUp) tls_close(g_pullTls);
    if (x.s != BAD_SOCKET) S.close(x.s);
    if (x.f) { CloseHandle(x.f); wchar_t part[300]; if (drop_path(PL.wn, part, 300, true)) DeleteFileW(part); }   // never leaves half a file behind
    AcquireSRWLockExclusive(&R.lock);
    PL.state = err ? PULL_FAIL : PULL_DONE;
    int k = 0; if (err) for (; err[k] && k < 95; k++) PL.err[k] = err[k];
    PL.err[k] = 0;
    ReleaseSRWLockExclusive(&R.lock);
    return 0;
}
// Starts a pull from the request's ip, port, pt (a one-minute ticket the phone got from the other PC with that PC's PIN), pf (the
// other PC's certificate fingerprint, as the phone saw it when pairing) and n (the file's name). Answers the request.
static void pull_start(SOCKET c, const HttpReq& r, const char* nm, const wchar_t* wn) {
    char ipS[20], portS[8], pt[64], pf[80]; rp_param(r.query, "ip", ipS, 20); rp_param(r.query, "port", portS, 8); rp_param(r.query, "pt", pt, 64); rp_param(r.query, "pf", pf, 80);
    u8 ip[4]; int port = rp_port(portS);
    if (!rp_ipv4(ipS, ip) || !port) { json_error(c, 400, "the other PC's ip and port are needed"); return; }
    RemotePeer pr[PEER_MAX]; int pn = remote_peers(pr, PEER_MAX); bool seen = false;   // only a PC seen announcing itself on this network
    for (int i = 0; i < pn; i++) if (pr[i].port == port && !mem_cmp_ne(pr[i].ip, ip, 4)) seen = true;
    if (!seen) { json_error(c, 400, "this PC can't see that PC on the network"); return; }
    if (!rp_key_valid(pt)) { json_error(c, 400, "a ticket from the other PC is needed"); return; }
    if (!rp_fp_valid(pf)) { json_error(c, 400, "the other PC's certificate fingerprint is needed"); return; }
    if (PL.thread) {   // the last one has finished (or is about to)
        AcquireSRWLockExclusive(&R.lock); bool busy = PL.state == PULL_RUN; ReleaseSRWLockExclusive(&R.lock);
        if (busy) { json_error(c, 400, "a transfer is already running on this PC"); return; }
        WaitForSingleObject(PL.thread, 3000); CloseHandle(PL.thread); PL.thread = 0;
    }
    mem_copy(PL.ip, ip, 4); PL.port = port;
    { int k = 0; for (; pt[k] && k < TK_LEN; k++) PL.tk[k] = pt[k]; PL.tk[k] = 0; }
    { int k = 0; for (; pf[k] && k < 71; k++) PL.fp[k] = pf[k]; PL.fp[k] = 0; }
    { int k = 0; for (; nm[k] && k < 129; k++) PL.nm[k] = nm[k]; PL.nm[k] = 0; }
    wcopy(PL.wn, 110, wn); PL.cancel = 0;
    AcquireSRWLockExclusive(&R.lock); PL.state = PULL_RUN; PL.done = 0; PL.total = 0; PL.err[0] = 0; wcopy(PL.name, 110, wn); ReleaseSRWLockExclusive(&R.lock);
    DWORD id = 0; PL.thread = CreateThread(0, 0, pull_worker, 0, 0, &id);
    if (!PL.thread) { AcquireSRWLockExclusive(&R.lock); PL.state = PULL_IDLE; ReleaseSRWLockExclusive(&R.lock); json_error(c, 500, "couldn't start the transfer"); return; }
    SetThreadPriority(PL.thread, THREAD_PRIORITY_BELOW_NORMAL);
    OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true}"); respond(c, 200, 1, g_body, ok.n, true);
}
static int strlen_(const char* s) { int n = 0; while (s[n]) n++; return n; }
// ---------------------------------------------------------------- paired devices
static void r_init() { static bool init; if (!init) { init = true; InitializeSRWLock(&R.lock); } }
static void dev_clean_name(const char* in, char* out, int cap) {   // letters, digits and a few marks only; "Phone" if nothing is left
    int n = 0; bool sp = false;
    for (int i = 0; in[i] && n < cap - 1 && i < 60; i++) {
        char c = in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_') { if (sp && n) out[n++] = ' '; sp = false; if (n < cap - 1) out[n++] = c; }
        else sp = true;
    }
    if (!n) { const char* d = "Phone"; for (; d[n]; n++) out[n] = d[n]; }
    out[n] = 0;
}
// Makes a new device and gives back its id and key (the only time the key is shown). 0 ok, -1 no room, -2 no random numbers.
static int dev_add_locked(const char* name, char* idOut, char* keyOut) {   // the caller holds R.lock
    u8 rb[20]; if (!sys_random(rb, 20)) return -2;
    char nm[24]; dev_clean_name(name, nm, 24);
    int at = -1; for (int i = 0; i < DEV_MAX; i++) if (!R.dev[i].used) { at = i; break; }
    if (at < 0) return -1;
    char id[9]; hex_text(rb, 4, id);
    rp_key_text(rb + 4, 16, keyOut);
    DevKey& d = R.dev[at]; mem_zero(&d, sizeof d); d.used = true;
    for (int i = 0; i < 9; i++) d.id[i] = id[i];
    for (int i = 0; keyOut[i] && i < 29; i++) d.key[i] = keyOut[i];
    for (int i = 0; i < 24; i++) R.devName[at][i] = nm[i];
    R.devCreated[at] = wall_ms(); R.devSeen[at] = 0; R.devVer++;
    for (int i = 0; i < 9; i++) idOut[i] = id[i];
    return 0;
}
static int dev_add(const char* name, char* idOut, char* keyOut) { AcquireSRWLockExclusive(&R.lock); int e = dev_add_locked(name, idOut, keyOut); ReleaseSRWLockExclusive(&R.lock); return e; }
void remote_devices_load(const DevRec* r, int n) {
    r_init(); AcquireSRWLockExclusive(&R.lock);
    mem_zero(R.dev, sizeof R.dev);
    int at = 0;
    for (int i = 0; i < n && at < DEV_MAX; i++) {
        if (!rp_key_valid(r[i].key)) continue;
        DevKey& d = R.dev[at]; d.used = true;
        for (int k = 0; k < 9; k++) d.id[k] = r[i].id[k]; d.id[8] = 0;
        for (int k = 0; k < 29; k++) d.key[k] = r[i].key[k];
        for (int k = 0; k < 24; k++) R.devName[at][k] = r[i].name[k];
        R.devCreated[at] = r[i].created; R.devSeen[at] = 0; at++;
    }
    ReleaseSRWLockExclusive(&R.lock);
}
int remote_devices_dump(DevRec* out, int cap) {
    r_init(); int n = 0; AcquireSRWLockExclusive(&R.lock);
    for (int i = 0; i < DEV_MAX && n < cap; i++) if (R.dev[i].used) {
        for (int k = 0; k < 9; k++) out[n].id[k] = R.dev[i].id[k];
        for (int k = 0; k < 30; k++) out[n].key[k] = R.dev[i].key[k];
        for (int k = 0; k < 24; k++) out[n].name[k] = R.devName[i][k];
        out[n].created = R.devCreated[i]; n++;
    }
    ReleaseSRWLockExclusive(&R.lock); return n;
}
int remote_devices(DevInfo* out, int cap) {
    r_init(); int n = 0; u64 now = GetTickCount64(); AcquireSRWLockExclusive(&R.lock);
    for (int i = 0; i < DEV_MAX && n < cap; i++) if (R.dev[i].used) {
        for (int k = 0; k < 9; k++) out[n].id[k] = R.dev[i].id[k];
        for (int k = 0; k < 24; k++) out[n].name[k] = R.devName[i][k];
        out[n].created = R.devCreated[i]; out[n].seen = R.devSeen[i] != 0; out[n].seenAgoMs = R.devSeen[i] ? now - R.devSeen[i] : 0; n++;
    }
    ReleaseSRWLockExclusive(&R.lock); return n;
}
bool remote_revoke(const char* id) {
    r_init(); bool hit = false; AcquireSRWLockExclusive(&R.lock);
    for (int i = 0; i < DEV_MAX; i++) if (R.dev[i].used && ct_equal(R.dev[i].id, id, DEV_ID)) { mem_zero(&R.dev[i], sizeof R.dev[i]); mem_zero(R.devName[i], 24); hit = true; R.devVer++; }
    ReleaseSRWLockExclusive(&R.lock); return hit;
}
void remote_revoke_all() { r_init(); AcquireSRWLockExclusive(&R.lock); mem_zero(R.dev, sizeof R.dev); mem_zero(R.devName, sizeof R.devName); R.devVer++; R.enrollUntil = 0; ReleaseSRWLockExclusive(&R.lock); }
unsigned remote_devices_version() { r_init(); return R.devVer; }
bool remote_enroll_code(char* out, int* secsLeft) {
    r_init(); u64 now = GetTickCount64(); bool ok = true; AcquireSRWLockExclusive(&R.lock);
    if (!R.enrollCode[0] || R.enrollUntil <= now) {
        u8 rb[16]; if (sys_random(rb, 16)) { rp_key_text(rb, 16, R.enrollCode); R.enrollUntil = now + 600000; R.enrollFails = 0; } else { R.enrollCode[0] = 0; ok = false; }
    }
    if (ok) { for (int i = 0; i < 30; i++) out[i] = R.enrollCode[i]; if (secsLeft) *secsLeft = (int)((R.enrollUntil - now) / 1000); } else out[0] = 0;
    ReleaseSRWLockExclusive(&R.lock); return ok;
}
bool remote_pending(PendInfo& o) {
    r_init(); bool has = false; AcquireSRWLockExclusive(&R.lock);
    u64 now = GetTickCount64();
    if (R.pend.used && R.pend.state == 0 && R.pend.until > now && !R.pend.asked) {
        has = true; o.have = true; for (int i = 0; i < 24; i++) o.name[i] = R.pend.name[i]; mem_copy(o.ip, R.pend.ip, 4);
        for (int i = 0; i < 5; i++) o.match[i] = R.pend.match[i]; o.secsLeft = (int)((R.pend.until - now) / 1000); R.pend.asked = true;
    }
    ReleaseSRWLockExclusive(&R.lock); return has;
}
void remote_pending_answer(bool approve) {
    r_init(); AcquireSRWLockExclusive(&R.lock);
    if (R.pend.used && R.pend.state == 0 && R.pend.until > GetTickCount64()) {
        if (!approve) {
            R.pend.state = 2; u64 n = GetTickCount64();
            mem_copy(R.denyIp, R.pend.ip, 4); R.denyIpUntil = n + 600000;
            if (++R.denies >= 3) { R.denyUntil = n + 600000; R.denies = 0; R.enrollUntil = 0; R.enrollCode[0] = 0; }
        }
        else {
            char id[12], dk[40]; int e = dev_add_locked(R.pend.name, id, dk);
            if (e == 0) { enroll_seal(R.pend.code, dk, R.pend.sealed); for (int i = 0; i < 9; i++) R.pend.id[i] = id[i]; R.pend.state = 1; }
            else R.pend.state = 2;
        }
    }
    ReleaseSRWLockExclusive(&R.lock);
}
void remote_enroll_reset() { r_init(); AcquireSRWLockExclusive(&R.lock); R.enrollUntil = 0; R.denyUntil = 0; R.denyIpUntil = 0; R.denies = 0; /* the PC owner pressing New code lifts the pause */ ReleaseSRWLockExclusive(&R.lock); }
void remote_metrics_token(char* out) {
    r_init(); AcquireSRWLockExclusive(&R.lock);
    if (!R.mtoken[0]) { u8 rb[16]; if (sys_random(rb, 16)) { rp_key_text(rb, 16, R.mtoken); R.devVer++; } }
    for (int i = 0; i < 30; i++) out[i] = R.mtoken[i];
    ReleaseSRWLockExclusive(&R.lock);
}
void remote_set_metrics_token(const char* t) { r_init(); AcquireSRWLockExclusive(&R.lock); if (rp_key_valid(t)) { for (int i = 0; i < 29 && t[i]; i++) R.mtoken[i] = t[i]; } ReleaseSRWLockExclusive(&R.lock); }

// A whole request has arrived (or as much as fits): answer it.
static bool play_busy();
static void handle(SOCKET c, const u8* peer, const char* req, int n) {
    HttpReq r;
    if (!rp_parse(req, n, r)) return;   // not HTTP: just close
    g_origin[0] = 0; if (r.origin[0] && rp_origin_ok(r.origin)) { int k = 0; for (; r.origin[k] && k < 79; k++) g_origin[k] = r.origin[k]; g_origin[k] = 0; }
    { int at = rp_body_at(req, n); g_keepAlive = at == n && rp_content_length(req, at) <= 0 && !(g_curConn && g_curConn->xtraN); }   // nothing follows the headers
    bool get = !mem_cmp_ne(r.method, "GET", 4), options = !mem_cmp_ne(r.method, "OPTIONS", 8);
    bool api = !mem_cmp_ne(r.path, "/api/live", 10), metrics = !mem_cmp_ne(r.path, "/metrics", 9);
    bool fan = !mem_cmp_ne(r.path, "/api/fan", 9), act = !mem_cmp_ne(r.path, "/api/act", 9), post = !mem_cmp_ne(r.method, "POST", 5);
    bool ftr = !mem_cmp_ne(r.path, "/api/ft", 8), procs = !mem_cmp_ne(r.path, "/api/procs", 11), audio = !mem_cmp_ne(r.path, "/api/audio", 11);
    bool procAct = !mem_cmp_ne(r.path, "/api/proc", 10), vol = !mem_cmp_ne(r.path, "/api/vol", 9), pinChk = !mem_cmp_ne(r.path, "/api/pin", 9);
    bool peers = !mem_cmp_ne(r.path, "/api/peers", 11);
    auto is = [&](const char* lit) { int k = 0; while (lit[k]) k++; return !mem_cmp_ne(r.path, lit, (usize)k + 1); };
    bool mediaGet = is("/api/media"), mediaArt = is("/api/media/art"), mediaAct = is("/api/mediact"), events = is("/api/events");
    bool dropList = is("/api/drop"), dropGet = is("/api/drop/get"), dropPut = is("/api/drop/put"), dropDel = is("/api/drop/del");
    bool dropPull = is("/api/drop/pull"), dropPullSt = is("/api/drop/pullst"), dropXfer = is("/api/drop/xfer"), dropTicket = is("/api/drop/ticket");
    bool wakeR = is("/api/wake"), playR = is("/api/play"), streamR = is("/api/stream"), inputR = is("/api/input"), screenR = is("/api/screen"), chR = is("/api/challenge"), enrollR = is("/api/enroll"), pairR = is("/api/pair"), certR = is("/api/cert"), auditR = is("/api/audit");
    bool posts = wakeR || inputR || fan || act || procAct || vol || pinChk || mediaAct || dropPut || dropDel || dropPull || dropTicket || pairR || enrollR;
    bool link = r.fwd && peer[0] == 127;   // from the internet, through Tailscale Funnel on this PC
    if (options) { respond(c, 204, 0, 0, 0, true); return; }
    if (posts ? !post : !get) { respond(c, 405, 0, 0, 0, false); return; }
    if (!mem_cmp_ne(r.path, "/", 2) || !mem_cmp_ne(r.path, "/index.html", 12)) {
        DWORD sz = 0; const void* p = resource(3, sz);
        if (p) respond(c, 200, 3, (const char*)p, (int)sz, false); else respond(c, 404, 0, 0, 0, false);
        bump(true, peer, link); return;
    }
    if (!mem_cmp_ne(r.path, "/manifest.webmanifest", 22)) { respond(c, 200, 5, PWA_MANIFEST, (int)sizeof PWA_MANIFEST - 1, false); return; }
    if (!mem_cmp_ne(r.path, "/sw.js", 7)) { respond(c, 200, 6, PWA_SW, (int)sizeof PWA_SW - 1, false); return; }
    {   // the page icon: the app's chip with a bolt, a PNG from the executable's resources
        int id = !mem_cmp_ne(r.path, "/icon-128.png", 14) ? 5 : !mem_cmp_ne(r.path, "/icon-256.png", 14) ? 6 : !mem_cmp_ne(r.path, "/icon-512.png", 14) ? 7 : 0;
        if (id) { DWORD sz = 0; const void* p = resource(id, sz); if (p) respond(c, 200, 8, (const char*)p, (int)sz, false); else respond(c, 404, 0, 0, 0, false); return; }
    }
    if (!mem_cmp_ne(r.path, "/pixel.ttf", 11)) {
        DWORD sz = 0; const void* p = resource(4, sz);
        if (p) respond(c, 200, 4, (const char*)p, (int)sz, false); else respond(c, 404, 0, 0, 0, false);
        return;
    }
    if (!mem_cmp_ne(r.path, "/stack.ttf", 11)) {
        DWORD sz = 0; const void* p = resource(8, sz);
        if (p) respond(c, 200, 4, (const char*)p, (int)sz, false); else respond(c, 404, 0, 0, 0, false);
        return;
    }
    if (!mem_cmp_ne(r.path, "/jersey.ttf", 12)) {
        DWORD sz = 0; const void* p = resource(2, sz);
        if (p) respond(c, 200, 4, (const char*)p, (int)sz, false); else respond(c, 404, 0, 0, 0, false);
        return;
    }
    if (!api && !metrics && !posts && !wakeR && !ftr && !procs && !audio && !peers && !mediaGet && !mediaArt && !events && !dropList && !dropGet && !dropPullSt && !dropXfer && !certR && !auditR && !chR && !screenR && !streamR && !playR) { respond(c, 404, 0, 0, 0, false); return; }
    if (enrollR && link) { json_error(c, 403, "adding a phone isn't available through the public link: do it on your own network"); return; }
    if (enrollR) {   // a new phone shows the one-use code from the QR code and gets its own id and key. No login needed for this one.
        char ap[80], nm[40], tk[40]; ap[0] = 0; tk[0] = 0; rp_param(r.query, "a", ap, 80); rp_param(r.query, "name", nm, 40); rp_param(r.query, "t", tk, 40);
        if (tk[0]) {   // a phone that already showed the code is asking whether the PC allowed it yet
            int state = -1; char sealed[80], id[12], code[30], cf[72]; sealed[0] = 0; id[0] = 0; cf[0] = 0;
            AcquireSRWLockExclusive(&R.lock);
            if (R.pend.used && strlen_(tk) == 26 && ct_equal(R.pend.tok, tk, 26) && !mem_cmp_ne(R.pend.ip, peer, 4)) {
                if (R.pend.until <= GetTickCount64() && R.pend.state == 0) R.pend.state = 2;
                state = R.pend.state;
                if (state == 1) { for (int i = 0; i < 80; i++) sealed[i] = R.pend.sealed[i]; for (int i = 0; i < 12; i++) id[i] = R.pend.id[i]; for (int i = 0; i < 30; i++) code[i] = R.pend.code[i]; }
                if (state != 0) mem_zero(&R.pend, sizeof R.pend);   // answered: forget it
            }
            ReleaseSRWLockExclusive(&R.lock);
            if (state == 0) { OB b(g_body, OUT_CAP); b.s("{\"pending\":true}"); respond(c, 202, 1, g_body, b.n, true); return; }
            if (state == 1) {
                enroll_certmac(code, tls_fingerprint(), cf);
                OB b(g_body, OUT_CAP); b.s("{\"ok\":true,\"id\":\"").s(id).s("\",\"kx\":\"").s(sealed).s("\",\"cert\":\"").s(tls_fingerprint()).s("\",\"cf\":\"").s(cf).s("\"}");
                respond(c, 200, 1, g_body, b.n, true); audit(AU_PAIR, peer, 0); bump(true, peer, link); return;
            }
            json_error(c, 403, state == 2 ? "the PC did not allow this phone (or it took too long): show a new code and try again" : "that request isn't there any more: show a new code on the PC");
            return;
        }
        bool ok = false;
        AcquireSRWLockExclusive(&R.lock);
        bool live = R.enrollCode[0] && R.enrollUntil > GetTickCount64();
        if (live && strlen_(ap) == 64) { char want[72]; enroll_proof(R.enrollCode, want); ok = ct_equal(want, ap, 64); }
        char token[30], match[5]; token[0] = 0; int busy = 0;
        u64 nowT = GetTickCount64(); bool shut = R.denyUntil > nowT || (R.denyIpUntil > nowT && R.denyIp[0] == peer[0] && R.denyIp[1] == peer[1] && R.denyIp[2] == peer[2] && R.denyIp[3] == peer[3]);
        if (shut) { ok = false; busy = 4; }
        if (ok) {
            bool room = false; for (int i = 0; i < DEV_MAX; i++) if (!R.dev[i].used) room = true;
            if (!room) busy = 3;   // already 8 phones: say so now instead of asking the PC's owner about a phone that can't be added
            else if (R.pend.used && R.pend.until > GetTickCount64() && R.pend.state == 0) busy = 1;   // another phone is waiting: leave the code for later
            else {
                u8 rb[18]; if (!sys_random(rb, 18)) busy = 2;
                else {
                    mem_zero(&R.pend, sizeof R.pend); R.pend.used = true; rp_key_text(rb, 16, R.pend.tok);
                    for (int i = 0; i < 30; i++) { R.pend.code[i] = R.enrollCode[i]; token[i] = R.pend.tok[i]; }
                    char cn[24]; dev_clean_name(nm, cn, 24); for (int i = 0; i < 24; i++) R.pend.name[i] = cn[i];
                    mem_copy(R.pend.ip, peer, 4); R.pend.until = GetTickCount64() + 120000;
                    unsigned v = ((unsigned)rb[16] << 8 | rb[17]) % 10000; for (int i = 3; i >= 0; i--) { R.pend.match[i] = (char)('0' + v % 10); v /= 10; } R.pend.match[4] = 0;
                    for (int i = 0; i < 5; i++) match[i] = R.pend.match[i];
                    R.enrollUntil = 0; R.enrollCode[0] = 0;   // the code is spent the moment it is shown
                }
            }
        } else if (busy != 4 && ++R.enrollFails >= 5) { R.enrollUntil = 0; R.enrollCode[0] = 0; R.enrollFails = 0; }   // five wrong guesses throw the code away
        ReleaseSRWLockExclusive(&R.lock);
        if (busy) { json_error(c, 409, busy == 1 ? "another phone is waiting for approval on the PC: try again in a minute" : busy == 3 ? "this PC already has 8 phones: remove one in OSOVR first" : busy == 4 ? "enrolling is paused for a few minutes because a phone was denied on the PC" : "no random numbers for a key"); return; }
        if (!ok) { audit(AU_BADKEY, peer, 1); bump(false, peer); json_error(c, 403, "that code isn't valid any more: show a new one on the PC"); return; }
        OB b(g_body, OUT_CAP); b.s("{\"pending\":true,\"t\":\"").s(token).s("\",\"m\":\"").s(match).s("\"}");
        respond(c, 202, 1, g_body, b.n, true); bump(true, peer, link); return;
    }
    if (pairR) {   // another OSOVR PC's phone page gets its own id and key for this PC by typing the PIN shown here, when pairing is switched on
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        bool trust; AcquireSRWLockExclusive(&R.lock); trust = R.discoverTrust; ReleaseSRWLockExclusive(&R.lock);
        if (!trust) { json_error(c, 403, "pairing with a PIN is off on this PC"); return; }
        if (!pin_gate(c, r, peer)) return;
        char nm[40]; rp_param(r.query, "name", nm, 40);
        char id[12], dk[40]; int e = dev_add(nm, id, dk);
        if (e) { json_error(c, e == -1 ? 409 : 500, e == -1 ? "this PC already has 8 phones: remove one in OSOVR first" : "no random numbers for a key"); return; }
        OB b(g_body, OUT_CAP); b.s("{\"ok\":true,\"id\":\"").s(id).s("\",\"key\":\"").s(dk).s("\",\"cert\":\"").s(tls_fingerprint()).s("\"}");
        respond(c, 200, 1, g_body, b.n, true);
        audit(AU_PAIR, peer, 1); bump(true, peer, link); return;
    }
    if (chR) {   // step one of logging in: a one-use nonce for this address (see nft_auth in dashparse.h)
        u8 rb[16]; if (!sys_random(rb, 16)) { json_error(c, 500, "no random numbers"); return; }
        char nn[40]; AcquireSRWLockExclusive(&R.lock); ch_make(R.ch, rb, peer, GetTickCount64(), nn); ReleaseSRWLockExclusive(&R.lock);
        OB b(g_body, OUT_CAP); b.s("{\"n\":\"").s(nn).s("\"}"); respond(c, 200, 1, g_body, b.n, true); return;
    }
    // A download link carries a one-time ticket instead of the key (a browser's download can't send a header).
    bool ticketOk = false;
    if (dropGet && !link) {
        char tkn[40], tn[130]; rp_param(r.query, "t", tkn, 40); rp_param(r.query, "n", tn, 130);
        if (tkn[0]) { AcquireSRWLockExclusive(&R.lock); ticketOk = tk_use(R.tk, TK_SLOTS, tkn, tn, GetTickCount64()); ReleaseSRWLockExclusive(&R.lock); }
    }
    static LiveSnap snap; static LiveHist hist;
    bool have;
    bool wantHist = false; { char h[8]; wantHist = api && rp_param(r.query, "h", h, 8) && h[0] == '1'; }
    AcquireSRWLockExclusive(&R.lock);
    have = R.haveSnap;
    if (have) { snap = R.snap; if (wantHist) hist = R.hist; }
    ReleaseSRWLockExclusive(&R.lock);
    if (playR && !rp_ws_login(r)) { json_error(c, 400, "game streaming needs the osovr-play WebSocket"); return; }
    bool authed = ticketOk;
    bool removed = false;
    if (!authed && r.nft[0]) {
        u64 nowT = GetTickCount64();
        AcquireSRWLockExclusive(&R.lock);
        int at = nft_auth(R.ch, r.nft, R.dev, DEV_MAX, r.method, r.path, r.query, peer, nowT);
        if (at >= 0) { authed = true; R.devSeen[at] = nowT; g_playDev = at; }
        else { bool known = false; for (int i = 0; i < DEV_MAX; i++) if (R.dev[i].used && ct_equal(R.dev[i].id, r.nft, DEV_ID)) known = true; removed = !known; }
        ReleaseSRWLockExclusive(&R.lock);
    }
    // /metrics is read by Prometheus, which can only send one fixed header: it takes its own read-only token as a Bearer header (never in the address)
    if (!authed && metrics && r.auth[0]) { AcquireSRWLockExclusive(&R.lock); authed = R.mtoken[0] && rp_key_ok(r.auth, R.mtoken); ReleaseSRWLockExclusive(&R.lock); }
    if (!authed) {   // the key is 26 random letters (128 bits): guessing it isn't a worry, and it never crosses the network in the NFT-HMAC login
        { bool due; AcquireSRWLockExclusive(&R.lock); due = au_bad_due(R.audit, peer, GetTickCount64()); if (due) au_add_p(AU_BADKEY, peer, 0, GetTickCount64()); ReleaseSRWLockExclusive(&R.lock); }
        bump(false, peer);
        if (metrics) respond(c, 401, 0, 0, 0, false); else json_error(c, 401, removed ? "this phone was removed from the PC: scan a new code (key revoked)" : r.nft[0] || r.auth[0] ? "wrong key" : "key needed");
        return;
    }
    if (!have) { json_error(c, 404, "starting"); return; }
    if (playR) {   // game streaming: a WebSocket to the stream thread. Only when game streaming is switched on, the PIN every time, never through the public link
        if (link) { json_error(c, 403, "game streaming isn't available through the public link"); return; }
        if (!snap.playOn) { json_error(c, 403, "game streaming is off in OSOVR"); return; }
        if (!r.upgrade || !r.wsKey[0]) { json_error(c, 400, "a WebSocket upgrade is needed"); return; }
        if (!pin_gate(c, r, peer)) return;
        if (play_busy()) { json_error(c, 409, "someone else is streaming from this PC right now"); return; }
        char acc[32]; if (!ws_accept(r.wsKey, acc)) { json_error(c, 400, "bad WebSocket key"); return; }
        OB o(g_out, OUT_CAP);
        o.s("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: ").s(acc).s("\r\nSec-WebSocket-Protocol: osovr-play\r\n\r\n");
        send_all(c, g_out, o.n); g_replied = true;
        if (!g_sendBad) { g_playHand = true; audit(AU_PLAY, peer, 0); }
        bump(true, peer, link); return;
    }
    if (screenR) {   // the screen view: one JPEG of a monitor. Off unless switched on in OSOVR, PIN every time, never through the public link
        if (link) { json_error(c, 403, "the screen view isn't available through the public link"); return; }
        if (!snap.scrAllowed) { json_error(c, 403, "the screen view is off in OSOVR"); return; }
        if (!pin_gate(c, r, peer)) return;
        static u8 jpg[SCR_CAP];
        char v[16]; int mon = 0, w = 1280, q = 70; u32 prev = 0;
        if (rp_param(r.query, "mon", v, 16)) { mon = 0; for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 2; d++) mon = mon * 10 + (*d - '0'); }
        if (rp_param(r.query, "w", v, 16)) { w = 0; for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 5; d++) w = w * 10 + (*d - '0'); }
        if (rp_param(r.query, "q", v, 16)) { q = 0; for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 3; d++) q = q * 10 + (*d - '0'); }
        if (rp_param(r.query, "h", v, 16)) { for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 10; d++) prev = prev * 10 + (u32)(*d - '0'); }
        if (w < 160) w = 160; if (w > 2560) w = 2560; if (q < 20) q = 20; if (q > 95) q = 95;
        ScreenFrame sf; int k = screen_grab(mon, w, q, prev, jpg, SCR_CAP, sf);
        u64 nowT = GetTickCount64(); bool fresh;
        AcquireSRWLockExclusive(&R.lock); fresh = !R.st.screenTick || nowT - R.st.screenTick > 15000; R.st.screenTick = nowT; mem_copy(R.st.screenPeer, peer, 4); ReleaseSRWLockExclusive(&R.lock);
        if (fresh) audit(AU_SCREEN, peer, 0);   // once per viewing, not once per picture
        g_scrLast = nowT;
        if (k < 0) { json_error(c, 503, "can't capture the screen right now (the PC may be locked, or showing a sign-in or administrator prompt)"); return; }
        { OB hb(g_xhdr, sizeof g_xhdr); hb.s("X-Screen: w=").u((u64)sf.w).s(";h=").u((u64)sf.h).s(";hash=").u((u64)sf.hash).s(";mon=").u((u64)sf.mon).s(";n=").u((u64)sf.monN).s(";sw=").u((u64)sf.srcW).s(";sh=").u((u64)sf.srcH).s(";ctl=").u(snap.inpAllowed ? 1u : 0u).s("\r\n"); }
        if (k == 0) { respond(c, 204, 0, 0, 0, true); bump(true, peer, link); return; }
        respond(c, 200, 9, (const char*)jpg, k, true);
        bump(true, peer, link); return;
    }
    if (streamR) {   // the live screen view: whatever frames of the video the phone doesn't have yet (livepipe.h). The same switches and the same PIN as the still pictures
        if (link) { json_error(c, 403, "the screen view isn't available through the public link"); return; }
        if (!snap.scrAllowed) { json_error(c, 403, "the screen view is off in OSOVR"); return; }
        if (!pin_gate(c, r, peer)) return;
        static u8 pkt[SCR_CAP];
        char v[24]; int mon = 0, w = 1280, kb = 8000, codec = 0; bool wantKey = false; u64 after = 0;
        if (rp_param(r.query, "mon", v, 16)) { mon = 0; for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 2; d++) mon = mon * 10 + (*d - '0'); }
        if (rp_param(r.query, "w", v, 16)) { w = 0; for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 5; d++) w = w * 10 + (*d - '0'); }
        if (rp_param(r.query, "b", v, 16)) { kb = 0; for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 6; d++) kb = kb * 10 + (*d - '0'); }
        if (rp_param(r.query, "k", v, 16)) wantKey = v[0] == '1';
        if (rp_param(r.query, "c", v, 16)) codec = v[0] == '1' ? 1 : 0;
        if (rp_param(r.query, "a", v, 24)) { for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 18; d++) after = after * 10 + (u64)(*d - '0'); }
        if (w < 320) w = 320; if (w > (codec == 1 ? 3840 : 1920)) w = codec == 1 ? 3840 : 1920; if (kb < 300) kb = 300; if (kb > (codec == 1 ? 80000 : 30000)) kb = codec == 1 ? 80000 : 30000;
        u64 nowT = GetTickCount64(); bool fresh;
        AcquireSRWLockExclusive(&R.lock); fresh = !R.st.screenTick || nowT - R.st.screenTick > 15000; R.st.screenTick = nowT; mem_copy(R.st.screenPeer, peer, 4); ReleaseSRWLockExclusive(&R.lock);
        if (fresh) audit(AU_SCREEN, peer, 0);   // once per viewing, not once per request
        lp_ask(mon, w, kb, wantKey, codec);
        LpInfo li; int k = lp_fetch(after, pkt, SCR_CAP, li);
        if (li.err == 501 && !k) { json_error(c, 501, "the video encoder couldn't start (not enough memory)"); return; }
        if (li.err == 503 && !k) { json_error(c, 503, "can't capture the screen right now (the PC may be locked, or showing a sign-in or administrator prompt)"); return; }
        char nn[40]; nn[0] = 0;   // the nonce for the phone's next request, so the video needs no separate challenge round trip
        { u8 rb[16]; if (sys_random(rb, 16)) { AcquireSRWLockExclusive(&R.lock); ch_make(R.ch, rb, peer, GetTickCount64(), nn); ReleaseSRWLockExclusive(&R.lock); } }
        { OB hb(g_xhdr, sizeof g_xhdr); hb.s("X-Stream: w=").u((u64)li.w).s(";h=").u((u64)li.h).s(";cw=").u((u64)li.cw).s(";ch=").u((u64)li.ch).s(";mon=").u((u64)li.mon).s(";n=").u((u64)li.monN).s(";sw=").u((u64)li.srcW).s(";sh=").u((u64)li.srcH).s(";ctl=").u(snap.inpAllowed ? 1u : 0u)
            .s(";first=").u(li.first).s(";last=").u(li.last).s(";cnt=").u((u64)li.count).s(";rs=").u(li.resync ? 1u : 0u)
            .s(";fps=").u((u64)li.fps).s(";cap=").u((u64)li.capMs10).s(";enc=").u((u64)li.encMs10).s(";th=").u((u64)li.threads).s(";qp=").u((u64)li.qp).s(";run=").u(li.running ? 1u : 0u).s(";cd=").u((u64)li.codec).s(";lv=").u((u64)li.av1Level).s(";nx=").s(nn).s("\r\n"); }
        if (k == 0) { respond(c, 204, 0, 0, 0, true); bump(true, peer, link); return; }   // nothing new yet
        respond(c, 200, 10, (const char*)pkt, k, true);
        bump(true, peer, link); return;
    }
    if (inputR) {   // the phone's mouse and keyboard: with the screen view and its control switch both on, the PIN every time, never through the public link
        if (link) { json_error(c, 403, "remote control isn't available through the public link"); return; }
        if (!snap.scrAllowed || !snap.inpAllowed) { json_error(c, 403, "remote control is off in OSOVR"); return; }
        if (!pin_gate(c, r, peer)) return;
        char ev[640]; if (!rp_param(r.query, "e", ev, 640)) { json_error(c, 400, "e (the events) needed"); return; }
        InEv list[IN_MAX]; int n = input_parse(ev, list, IN_MAX);
        if (n < 0) { json_error(c, 400, "the events don't parse"); return; }
        char v[16]; int mon = 0; if (rp_param(r.query, "mon", v, 16)) for (const char* d = v; *d >= '0' && *d <= '9' && d - v < 2; d++) mon = mon * 10 + (*d - '0');
        int done = screen_input(mon, list, n);
        u64 nowT = GetTickCount64(); bool fresh;
        AcquireSRWLockExclusive(&R.lock); fresh = !R.st.inputTick || nowT - R.st.inputTick > 15000; R.st.inputTick = nowT; ReleaseSRWLockExclusive(&R.lock);
        if (fresh) audit(AU_INPUT, peer, 0);
        { char nn[40]; nn[0] = 0; u8 rb[16]; if (sys_random(rb, 16)) { AcquireSRWLockExclusive(&R.lock); ch_make(R.ch, rb, peer, GetTickCount64(), nn); ReleaseSRWLockExclusive(&R.lock); }
          OB hb(g_xhdr, sizeof g_xhdr); hb.s("X-Next: ").s(nn).s("\r\n"); }   // the nonce for the next batch of input
        OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true,\"n\":").u((u64)done).s("}");
        respond(c, 200, 1, g_body, ok.n, true);
        bump(true, peer, link); return;
    }
    if (fan) {   // the one thing that changes the PC: only when switched on in OSOVR, and never from the public link
        if (link) { json_error(c, 403, "fan control isn't available through the public link"); return; }
        if (!snap.fanAllowed) { json_error(c, 403, "fan control is off in OSOVR"); return; }
        if (!pin_gate(c, r, peer)) return;
        FanCmd fc; bool known = false;
        fc.hasCurve = 0; char cq[8];
        if (!lv_fan_parse(r.query, fc.gpu, fc.mode, fc.pct)) { json_error(c, 400, "gpu, mode (auto, fixed, curve) and pct (fixed only) needed"); return; }
        for (int i = 0; i < snap.fanN && i < LV_FANS; i++) if (snap.fan[i].gpu == fc.gpu) known = true;
        for (int i = 0; i < snap.bfanN && i < LV_BFANS; i++) if (snap.bfan[i].ctl && 10 + snap.bfan[i].idx == fc.gpu) known = true;
        if (fc.mode == 2 && rp_param(r.query, "c", cq, 4)) { if (!lv_fan_curve_parse(r.query, fc.ct, fc.cp)) { json_error(c, 400, "curve: five temperature:percent points with rising temperatures"); return; } fc.hasCurve = 1; }
        if (!known) { json_error(c, 400, "no such fan"); return; }
        AcquireSRWLockExclusive(&R.lock); R.fanCmd = fc; R.fanPending = true; ReleaseSRWLockExclusive(&R.lock);
        audit(AU_FAN, peer, fc.mode);
        OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true}");
        respond(c, 200, 1, g_body, ok.n, true);
        bump(true, peer, link); return;
    }
    if (wakeR) {   // Wake-on-LAN: this PC sends the magic packet for another PC on its network (one asleep can't wake itself)
        if (link) { json_error(c, 403, "waking PCs isn't available through the public link"); return; }
        if (!snap.actAllowed) { json_error(c, 403, "one-tap actions are off in OSOVR"); return; }
        char ms[40], bs[20]; u8 mac[6], bc[4] = {255, 255, 255, 255}; ms[0] = bs[0] = 0;
        if (!rp_param(r.query, "mac", ms, 40) || !wol_parse_mac(ms, mac)) { json_error(c, 400, "that isn't a network adapter's address (like AA:BB:CC:DD:EE:FF)"); return; }
        bool haveB = rp_param(r.query, "b", bs, 20) && bs[0];
        if (haveB) {   // the sleeping PC's own network broadcast address, as it reported it while awake: only private networks
            if (!rp_ipv4(bs, bc) || !(bc[0] == 10 || (bc[0] == 172 && (bc[1] & 0xF0) == 16) || (bc[0] == 192 && bc[1] == 168))) { json_error(c, 400, "the broadcast address must be on a private network"); return; }
        }
        if (!pin_gate(c, r, peer)) return;
        u8 pkt[102]; wol_packet(mac, pkt);
        SOCKET u = S.socket_(AF_INET4, SOCK_DGRAM_, IPPROTO_UDP_); int sent = 0;
        if (u != BAD_SOCKET) {
            no_inherit(u); int one = 1; S.setopt(u, SOL_SOCKET_, SO_BROADCAST_, (const char*)&one, 4);
            const u8 everyone[4] = {255, 255, 255, 255};
            for (int t = 0; t < (haveB ? 2 : 1); t++) for (int port = 9; port >= 7; port -= 2) {   // ports 9 and 7, the usual ones
                SockIn a; mem_zero(&a, sizeof a); a.family = AF_INET4; a.port = (u16)(port << 8); mem_copy(a.addr, t ? bc : everyone, 4);
                if (S.sendto_(u, (const char*)pkt, 102, 0, &a, sizeof a) == 102) sent++;
            }
            S.close(u);
        }
        if (!sent) { json_error(c, 500, "this PC couldn't send the wake-up packet"); return; }
        AcquireSRWLockExclusive(&R.lock); au_add_p(AU_ACT, peer, 99, GetTickCount64()); ReleaseSRWLockExclusive(&R.lock);
        OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true,\"sent\":").u((u64)sent).s("}"); respond(c, 200, 1, g_body, ok.n, true);
        bump(true, peer, link); return;
    }
    if (act) {   // one-tap actions: only when switched on in OSOVR, and never from the public link
        if (link) { json_error(c, 403, "actions aren't available through the public link"); return; }
        if (!snap.actAllowed) { json_error(c, 403, "one-tap actions are off in OSOVR"); return; }
        ActCmd ac;
        if (!lv_act_parse(r.query, ac.kind, ac.v)) { json_error(c, 400, "unknown action, or a missing value or confirmation"); return; }
        if (lv_act_is_power(ac.kind) && !snap.actPower) { json_error(c, 403, "lock, sleep, restart and shut down are off in OSOVR"); return; }
        if (lv_act_needs_pin(ac.kind) && !pin_gate(c, r, peer)) return;   // power, tuning profiles and laptop modes; cancelling a pending restart needs no PIN
        bool queued;
        AcquireSRWLockExclusive(&R.lock);
        queued = R.actN < 4; if (queued) { R.act[R.actN++] = ac; au_add_p(AU_ACT, peer, ac.kind, GetTickCount64()); }
        ReleaseSRWLockExclusive(&R.lock);
        if (!queued) { json_error(c, 400, "busy, try again"); return; }
        OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true}");
        respond(c, 200, 1, g_body, ok.n, true);
        bump(true, peer, link); return;
    }
    if (ftr) {   // frame times of the game in front, for the oscilloscope
        R.ftTick = GetTickCount64();
        static float ms[160]; int n = 0; unsigned long long seq = 0; float fps = 0;
        bool ok = fps_frametimes(ms, 160, &n, &seq, &fps);
        OB b(g_body, OUT_CAP); ft_json(b, snap.fpsState, ok, seq, fps, ms, n);
        respond(c, 200, 1, g_body, b.n, true); return;
    }
    if (peers) {   // other OSOVR PCs seen on the LAN (never their keys; pairing hands those out, with a PIN)
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        RemotePeer pr[PEER_MAX]; int pn = remote_peers(pr, PEER_MAX);
        OB b(g_body, OUT_CAP); b.c('[');
        for (int i = 0; i < pn; i++) {
            if (i) b.c(',');
            b.s("{\"name\":").js(pr[i].name).s(",\"ip\":\"").u((u64)pr[i].ip[0]).c('.').u((u64)pr[i].ip[1]).c('.').u((u64)pr[i].ip[2]).c('.').u((u64)pr[i].ip[3]).s("\",\"port\":").u((u64)pr[i].port);
            b.s(",\"key\":null,\"pair\":").s(pr[i].pair ? "true" : "false");
            b.c('}');
        }
        b.c(']');
        respond(c, 200, 1, g_body, b.n, true);
        bump(true, peer, link); return;
    }
    if (certR) {   // this PC's certificate fingerprint, to compare with the one shown on this PC's screen
        OB b(g_body, OUT_CAP); b.s("{\"ok\":true,\"cert\":\"").s(tls_fingerprint()).s("\"}");
        respond(c, 200, 1, g_body, b.n, true); return;
    }
    if (auditR) {   // who did what recently: wrong keys, wrong PINs, pairings, actions
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        AuditEv ev[20]; int en = remote_audit(ev, 20); u64 nowT = GetTickCount64();
        OB b(g_body, OUT_CAP); b.s("{\"ok\":true,\"ev\":[");
        for (int i = 0; i < en; i++) {
            if (i) b.c(',');
            b.s("{\"ago\":").u(nowT - ev[i].tick).s(",\"ip\":\"").u(ev[i].ip[0]).c('.').u(ev[i].ip[1]).c('.').u(ev[i].ip[2]).c('.').u(ev[i].ip[3]).s("\",\"k\":").u((u64)ev[i].kind).s(",\"a\":").i(ev[i].arg).c('}');
        }
        b.s("]}"); respond(c, 200, 1, g_body, b.n, true); return;
    }
    if (pinChk) {   // lets the phone check a PIN before it needs one
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        if (!pin_gate(c, r, peer)) return;
        OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true}"); respond(c, 200, 1, g_body, ok.n, true); return;
    }
    if (mediaGet || mediaArt || mediaAct) {   // now playing and the transport buttons: with one-tap actions, never through the public link
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        if (!snap.actAllowed) { json_error(c, 403, "one-tap actions are off in OSOVR"); return; }
        if (mediaAct) {
            int mk; long long ms;
            if (!media_cmd_parse(r.query, mk, ms)) { json_error(c, 400, "do (toggle, play, pause, next, prev, stop, seek) needed; seek needs v in milliseconds"); return; }
            if (!media_command(mk, ms)) { json_error(c, 400, "busy, try again"); return; }
            OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true}"); respond(c, 200, 1, g_body, ok.n, true); return;
        }
        if (mediaArt) {
            char k[24]; rp_param(r.query, "id", k, 24);
            if (!media_art(g_body, OUT_CAP, k)) { json_error(c, 404, "no cover art for that track"); return; }
            int n = 0; while (g_body[n]) n++;
            respond(c, 200, 1, g_body, n, true); return;
        }
        media_want();
        static char st[2048]; char ak[20]; u64 age = 0;
        OB b(g_body, OUT_CAP);
        if (!media_state(st, 2048, age, ak, 20)) { char why[160]; media_last_error(why, 160); b.s("{\"ok\":true,\"pending\":true,\"why\":\"").s(why).s("\"}"); }
        else { char aw[160]; media_art_error(aw, 160); b.s("{\"ok\":true,\"age\":").u(age).s(",\"artKey\":"); if (ak[0]) b.c('"').s(ak).c('"'); else b.s("null"); if (!ak[0] && aw[0]) b.s(",\"artWhy\":\"").s(aw).c('"'); b.s(",\"m\":").s(st).c('}'); }
        respond(c, 200, 1, g_body, b.n, true); return;
    }
    if (events) {
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        if (!snap.evtAllowed) { json_error(c, 403, "the event log is off in OSOVR"); return; }
        OB b(g_body, OUT_CAP);
        if (!events_json(b)) { json_error(c, 500, "couldn't read the event log"); return; }
        respond(c, 200, 1, g_body, b.n, true); return;
    }
    if (dropList || dropGet || dropPut || dropDel || dropPull || dropPullSt || dropXfer || dropTicket) {   // the file drop folder
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        if (!snap.dropAllowed) { json_error(c, 403, "the file drop folder is off in OSOVR"); return; }
        if (dropList) {
            OB b(g_body, OUT_CAP);
            if (!drop_list(b)) { json_error(c, 500, "couldn't read the drop folder"); return; }
            respond(c, 200, 1, g_body, b.n, true); return;
        }
        if (dropXfer) {   // downloads leaving this PC right now: the phone page shows their speed
            OB b(g_body, OUT_CAP); xfer_json(b); respond(c, 200, 1, g_body, b.n, true); return;
        }
        if (dropPullSt) {   // how a pull on this PC is going
            OB b(g_body, OUT_CAP);
            AcquireSRWLockExclusive(&R.lock);
            b.s("{\"ok\":true,\"state\":").u((u64)PL.state).s(",\"done\":").u(PL.done).s(",\"total\":").u(PL.total).s(",\"name\":").js(PL.state ? PL.name : L"").s(",\"err\":\"").s(PL.err).s("\"}");
            ReleaseSRWLockExclusive(&R.lock);
            respond(c, 200, 1, g_body, b.n, true); return;
        }
        char nm[130]; rp_param(r.query, "n", nm, 130);
        wchar_t wn[110];
        if (dropGet) {
            if (!ticketOk) { json_error(c, 403, "a download needs a one-time ticket (asked for with the PIN)"); return; }
            if (!drop_name(nm, wn, 110)) { json_error(c, 400, "that file name isn't allowed"); return; }
            u64 size = 0; HANDLE f = drop_open_read(wn, size);
            if (!f) { json_error(c, 404, "no such file"); return; }
            if (size > DROP_MAX_BYTES) { CloseHandle(f); json_error(c, 400, "that file is over the 100 GB limit"); return; }
            OB o(g_out, OUT_CAP);
            // The name was checked by drop_name; percent-encoded here so the browser saves the file under it (RFC 6266).
            o.s("HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Disposition: attachment; filename*=UTF-8''");
            rp_pct(o, nm);
            o.s("\r\nCache-Control: no-store\r\n"
                "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\nContent-Length: ").u(size).s("\r\n\r\n");
            g_keepAlive = false; g_sendBad = false; send_all(c, g_out, o.n);
            // The file itself goes out a piece at a time from the main loop, so a big download doesn't hold up every
            // other request (see download_step).
            if (g_curConn && size && !g_sendBad) { g_curConn->dlActive = true; g_curConn->dlFile = f; g_curConn->dlLeft = size; g_curConn->dlTotal = size; wcopy(g_curConn->dlName, 110, wn); }
            else CloseHandle(f);
            bump(true, peer, link); return;
        }
        if (!pin_gate(c, r, peer)) return;   // adding, deleting, fetching and sending files needs the PIN
        if (dropTicket) {
            if (!drop_name(nm, wn, 110)) { json_error(c, 400, "that file name isn't allowed"); return; }
            u64 sz = 0; HANDLE f = drop_open_read(wn, sz); if (!f) { json_error(c, 404, "no such file"); return; } CloseHandle(f);
            u8 rb[16]; char tkt[40]; if (!sys_random(rb, 16)) { json_error(c, 500, "no random numbers for a ticket"); return; }
            AcquireSRWLockExclusive(&R.lock); tk_make(R.tk, TK_SLOTS, rb, nm, GetTickCount64(), tkt); au_add_p(AU_TICKET, peer, 0, GetTickCount64()); ReleaseSRWLockExclusive(&R.lock);
            OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true,\"t\":\"").s(tkt).s("\",\"cert\":\"").s(tls_fingerprint()).s("\"}"); respond(c, 200, 1, g_body, ok.n, true); return;
        }
        if (dropPull) {
            char cx[4]; rp_param(r.query, "cancel", cx, 4);
            if (cx[0] == '1') {   // stop the running pull, or clear a finished one's result
                AcquireSRWLockExclusive(&R.lock); if (PL.state == PULL_RUN) PL.cancel = 1; else PL.state = PULL_IDLE; ReleaseSRWLockExclusive(&R.lock);
                OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true}"); respond(c, 200, 1, g_body, ok.n, true); return;
            }
            if (!drop_name(nm, wn, 110)) { json_error(c, 400, "that file name isn't allowed"); return; }
            audit(AU_PULL, peer, 0); pull_start(c, r, nm, wn); return;
        }
        if (dropDel) {
            if (!drop_name(nm, wn, 110)) { json_error(c, 400, "that file name isn't allowed"); return; }
            if (!drop_delete(wn)) { json_error(c, 404, "no such file"); return; }
            audit(AU_DELETE, peer, 0);
            OB ok(g_body, OUT_CAP); ok.s("{\"ok\":true}"); respond(c, 200, 1, g_body, ok.n, true); return;
        }
        g_keepAlive = false;   // a body follows these headers
        audit(AU_UPLOAD, peer, 0);
        if (g_curConn) upload_begin(c, *g_curConn, req, n, nm);   // leaves the connection open (upActive) while the body arrives
        return;
    }
    if (procs || audio || procAct || vol) {   // programs and volume: only when switched on in OSOVR, never through the public link
        if (link) { json_error(c, 403, "not available through the public link"); return; }
        if (!snap.mixAllowed) { json_error(c, 403, "programs and volume are off in OSOVR"); return; }
        OB b(g_body, OUT_CAP);
        if (procs) { static ProcList pl; if (!proc_top(pl)) { json_error(c, 500, "couldn't list programs"); return; } proc_json(b, pl); }
        else if (audio) { static AudioState as; audio_state(as); audio_json(b, as); }
        else if (vol) {
            int t, pct;
            if (!vol_cmd_parse(r.query, t, pct)) { json_error(c, 400, "t (master, game, discord, input, muteout, mutein) and v (0 to 100) needed"); return; }
            if (!audio_set(t, pct)) { json_error(c, 400, t == AV_MASTER || t >= AV_INPUT ? "couldn't set that" : "nothing is playing there"); return; }
            b.s("{\"ok\":true}");
        } else {
            int a; u32 pid; u64 ct;
            if (!proc_cmd_parse(r.query, a, pid, ct)) { json_error(c, 400, "do (kill, suspend, resume), pid and ct needed"); return; }
            if (!pin_gate(c, r, peer)) return;
            audit(AU_PROC, peer, a);
            int res = proc_act(a, pid, ct);
            if (res == PACT_GONE) { json_error(c, 404, "that program has already closed"); return; }
            if (res == PACT_PROTECTED) { json_error(c, 403, "Windows' own programs can't be touched"); return; }
            if (res == PACT_REFUSED) { json_error(c, 403, "Windows refused (the program may be protected)"); return; }
            b.s("{\"ok\":true}");
        }
        respond(c, 200, 1, g_body, b.n, true);
        bump(true, peer, link); return;
    }
    OB b(g_body, OUT_CAP);
    if (api) lv_json(b, snap, wantHist ? &hist : 0); else lv_metrics(b, snap);
    respond(c, 200, api ? 1 : 2, g_body, b.n, api);
    bump(true, peer, link);
}

static Conn g_conn[CONN_MAX]; static int g_connN;
static void play_begin(Conn& c, int dev);
static void xfer_json(OB& o) {
    o.s("{\"ok\":true,\"xfers\":[");
    bool first = true;
    for (int i = 0; i < g_connN; i++) {
        if (!g_conn[i].dlActive) continue;
        if (!first) o.c(','); first = false;
        o.s("{\"name\":").js(g_conn[i].dlName).s(",\"total\":").u(g_conn[i].dlTotal).s(",\"sent\":").u(g_conn[i].dlTotal - g_conn[i].dlLeft).c('}');
    }
    o.s("]}");
}
static void conn_drop(int i, bool graceful) {
    if (g_conn[i].dlActive) { CloseHandle(g_conn[i].dlFile); g_conn[i].dlActive = false; }
    if (g_conn[i].upActive) { CloseHandle(g_conn[i].upFile); DeleteFileW(g_conn[i].upPart); g_conn[i].upActive = false; }   // an unfinished upload leaves nothing behind
    tls_close(g_conn[i].tls);
    if (graceful) S.shutdown_(g_conn[i].s, SD_SEND_);   // the request was read in full, so this ends cleanly
    S.close(g_conn[i].s);
    g_conn[i] = g_conn[--g_connN];
}


// ---------------------------------------------------------------- game streaming: one WebSocket session at a time, on its own thread
// The stream thread owns the socket and its TLS state. It sends video, sound and the pointer as soon as the engine (gamestream.h)
// makes them, reads the viewer's input and settings, and adapts the bit rate to what the connection carries. When the graphics
// card path can't run, it falls back to OSOVR's own encoders (livepipe.h).
enum { PLAY_IN_CAP = 65536, PLAY_OUT_CAP = SCR_CAP + 64, CHAT_N = 12 };
struct PlaySess { SOCKET s; TlsConn tls; u8 peer[4]; char dev[24]; u8 in[PLAY_IN_CAP]; int inN; bool dead; };
static struct {
    SRWLOCK lock; bool init; HANDLE th; volatile LONG stop; bool active; u8 peer[4]; char dev[24]; u64 since; int kbps, sentKbps, rtt, mon, aw, ah, lossPm, profReq; bool hw, ctl;
    PlayChat chat[CHAT_N]; int chatN; u32 chatSeq; wchar_t out[4][160]; int outN;
} PS;
static void ps_init() { if (!PS.init) { PS.init = true; InitializeSRWLock(&PS.lock); } }
static bool play_busy() {   // a session is running (a finished one's thread is tidied away here)
    ps_init();
    if (PS.th) { DWORD code = 0; if (GetExitCodeThread(PS.th, &code) && code != 259 /* STILL_ACTIVE */) { CloseHandle(PS.th); PS.th = 0; } }
    AcquireSRWLockExclusive(&PS.lock); bool b = PS.active || PS.th; ReleaseSRWLockExclusive(&PS.lock); return b;
}
static void chat_add(bool mine, const wchar_t* t) {
    AcquireSRWLockExclusive(&PS.lock);
    if (PS.chatN == CHAT_N) { for (int i = 1; i < CHAT_N; i++) PS.chat[i - 1] = PS.chat[i]; PS.chatN--; }
    PlayChat& c = PS.chat[PS.chatN++]; c.mine = mine; wcopy(c.text, 160, t); c.tick = GetTickCount64(); PS.chatSeq++;
    ReleaseSRWLockExclusive(&PS.lock);
}
static u8 g_psOut[PLAY_OUT_CAP];
static bool ps_send(PlaySess& p, int op, const u8* a, int an, const u8* b, int bn) {
    if (p.dead) return false;
    int hn = ws_header(g_psOut, op, (u64)(an + bn));
    if (hn + an + bn > PLAY_OUT_CAP) return true;   // too big to send: skipped
    if (an) mem_copy(g_psOut + hn, a, (usize)an);
    if (bn) mem_copy(g_psOut + hn + an, b, (usize)bn);
    bool bad = false;
    tls_write(p.tls, (const char*)g_psOut, hn + an + bn, [&](const char* d, int l) { while (l > 0 && !bad) { int k = S.send_(p.s, d, l, 0); if (k <= 0) bad = true; else { d += k; l -= k; } } });
    if (bad || p.tls.failed) p.dead = true;
    return !p.dead;
}
static bool ps_text(PlaySess& p, const char* t, int n) { return ps_send(p, WS_TEXT, (const u8*)t, n, 0, 0); }
static void utf8_to_w(const char* s, wchar_t* out, int cap) {   // enough UTF-8 for chat (BMP only)
    int o = 0;
    for (int i = 0; s[i] && o < cap - 1; ) {
        u8 c = (u8)s[i]; u32 v; int k;
        if (c < 0x80) { v = c; k = 1; } else if ((c & 0xE0) == 0xC0) { v = c & 31; k = 2; } else if ((c & 0xF0) == 0xE0) { v = c & 15; k = 3; } else { v = '?'; k = 1; while (s[i + k] && ((u8)s[i + k] & 0xC0) == 0x80) k++; out[o++] = (wchar_t)v; i += k; continue; }
        bool ok = true; for (int j = 1; j < k; j++) { u8 d = (u8)s[i + j]; if ((d & 0xC0) != 0x80) { ok = false; break; } v = v << 6 | (d & 63); }
        out[o++] = ok ? (wchar_t)v : L'?'; i += ok ? k : 1;
    }
    out[o] = 0;
}
static int w_to_utf8(const wchar_t* s, char* out, int cap) {
    int o = 0;
    for (int i = 0; s[i] && o < cap - 4; i++) {
        u32 v = (u32)s[i];
        if (v < 0x80) out[o++] = (char)v;
        else if (v < 0x800) { out[o++] = (char)(0xC0 | v >> 6); out[o++] = (char)(0x80 | (v & 63)); }
        else { out[o++] = (char)(0xE0 | v >> 12); out[o++] = (char)(0x80 | (v >> 6 & 63)); out[o++] = (char)(0x80 | (v & 63)); }
    }
    out[o] = 0; return o;
}
static TcpHealth tcp_health(SOCKET s) {   // SIO_TCP_INFO, version 0
    TcpHealth h; h.ok = false; h.rttUs = 0; h.bytesOut = 0; h.bytesRetrans = 0;
    if (!S.wsaioctl) return h;
    DWORD ver = 0, got = 0; alignas(8) u8 info[96]; mem_zero(info, sizeof info);
    if (S.wsaioctl(s, 0xD8000027u, &ver, 4, info, 88, &got, 0, 0) != 0) return h;
    return tcp_info_read(info, (int)got);
}
static DWORD WINAPI play_thread(void* arg) {
    PlaySess& p = *(PlaySess*)arg;
    static u8 vbuf[SCR_CAP]; static u8 hdr[PM_VIDEO_HDR]; static u8 abuf[8192]; static u8 shp[128 * 128 * 4 + PM_SHAPE_HDR];
    GsCfg cfg; mem_zero(&cfg, sizeof cfg); bool started = false, fallback = false; u32 vAfter = 0, aAfter = 0, curShape = 0xFFFFFFFF; int lastCx = -1, lastCy = -1; bool lastVis = false;
    u64 lpAfter = 0; u64 lpAsk = 0; bool lpKey = true; int lpCodec = 0;
    int wantKbps = 20000, kbps = 20000; u64 secT = GetTickCount64(), sentBytes = 0, blockedUs = 0; int calm = 0; bool fixedRate = false; int dropped = 0; TcpHealth th0 = tcp_health(p.s);
    bool playCtl = false, playAudio = false, playPad = false; u64 permT = 0;
    { char m[400]; OB o(m, 400); o.s("{\"t\":\"hello\",\"pc\":\""); char nm[80]; w_to_utf8(R.pcName, nm, 80); char es[160]; pj_esc(nm, es, 160); o.s(es).s("\",\"mons\":");
      ScreenMon mm[SCR_MON_MAX]; o.u((u64)screen_monitors(mm, SCR_MON_MAX)).s("}"); ps_text(p, m, o.n); }
    while (!p.dead && !PS.stop && !R.stop) {
        u64 now = GetTickCount64();
        if (now - permT >= 500) {   // what OSOVR allows right now (switching game streaming off ends the session)
            permT = now; bool on;
            AcquireSRWLockExclusive(&R.lock); on = R.haveSnap && R.snap.playOn; playCtl = R.snap.playCtl; playAudio = R.snap.playAudio; playPad = R.snap.playPad; ReleaseSRWLockExclusive(&R.lock);
            if (!on) break;
            AcquireSRWLockExclusive(&PS.lock); PS.ctl = playCtl; ReleaseSRWLockExclusive(&PS.lock);
            if (started && cfg.audio != playAudio) { cfg.audio = playAudio; if (!fallback) gs_start(cfg); }
        }
        // ---- what the viewer sent
        FdSet rd; rd.count = 1; rd.fd[0] = p.s; TimeVal tv; tv.sec = 0; tv.usec = 0;
        if (S.select_(0, &rd, 0, 0, &tv) > 0) {
            int got = tls_pump_decrypt(p.tls, [&](char* b, int cap) { return S.recv_(p.s, b, cap, 0); }, true);
            if (got < 0) break;
            if (p.tls.plainN) { int take = p.tls.plainN; if (p.inN + take > PLAY_IN_CAP) { p.dead = true; break; } mem_copy(p.in + p.inN, p.tls.plain, (usize)take); p.inN += take; p.tls.plainN = 0; }
        }
        for (;;) {
            int op, at, pl, tot; bool fin;
            int r = ws_read(p.in, p.inN, PLAY_IN_CAP - 16, &op, &fin, &at, &pl, &tot);
            if (r < 0) { p.dead = true; break; }
            if (r == 0) break;
            const u8* m = p.in + at;
            if (op == WS_CLOSE) { ps_send(p, WS_CLOSE, m, pl > 2 ? 2 : pl, 0, 0); p.dead = true; break; }
            if (op == WS_PING) ps_send(p, WS_PONG, m, pl, 0, 0);
            else if (op == WS_BIN && fin) {
                PmIn e;
                if (playCtl && pm_parse_input(m, pl, e) && (e.t != PM_PAD || playPad)) gs_input(e, cfg.mon);
            } else if (op == WS_TEXT && fin) {
                const char* j = (const char*)m; char t[16]; long long v;
                if (pj_str(j, pl, "t", t, 16)) {
                    if (!mem_cmp_ne(t, "cfg", 4)) {
                        GsCfg c; mem_zero(&c, sizeof c);
                        c.mon = pj_num(j, pl, "mon", v) && v >= 0 && v < SCR_MON_MAX ? (int)v : 0;
                        c.w = pj_num(j, pl, "w", v) && v >= 320 && v <= 7680 ? (int)v : 1920;
                        c.fps = pj_num(j, pl, "fps", v) && v >= 10 && v <= 240 ? (int)v : 60;
                        c.kbps = pj_num(j, pl, "kbps", v) && v >= 1000 && v <= 150000 ? (int)v : 20000;
                        c.codecs = pj_num(j, pl, "codecs", v) && v > 0 && v < 8 ? (u32)v : 1u;
                        c.audio = playAudio; c.cursor = true;
                        fixedRate = pj_num(j, pl, "fixed", v) && v == 1;   // the viewer picked a bit rate and wants it kept, come what may
                        int aw = pj_num(j, pl, "aw", v) && v >= 0 && v <= 16384 ? (int)v : 0, ah = pj_num(j, pl, "ah", v) && v >= 0 && v <= 16384 ? (int)v : 0;   // the viewer's screen, in pixels, when it asks the PC to match its shape
                        AcquireSRWLockExclusive(&PS.lock); PS.aw = aw; PS.ah = ah; ReleaseSRWLockExclusive(&PS.lock);
                        bool restart = !started || c.mon != cfg.mon || c.w != cfg.w || c.fps != cfg.fps || c.codecs != cfg.codecs;
                        cfg = c; wantKbps = kbps = c.kbps;
                        if (restart) { gs_start(cfg); started = true; vAfter = 0; lpKey = true; lpCodec = (c.codecs & (1u << PC_AV1)) ? 1 : 0; }
                        else gs_bitrate(kbps);
                        AcquireSRWLockExclusive(&PS.lock); PS.mon = c.mon; PS.kbps = kbps; ReleaseSRWLockExclusive(&PS.lock);
                    } else if (!mem_cmp_ne(t, "key", 4)) { gs_key(); lpKey = true; }
                    else if (!mem_cmp_ne(t, "ping", 5) && pj_num(j, pl, "c", v)) {
                        char o2[120]; OB o(o2, 120); o.s("{\"t\":\"pong\",\"c\":").u((u64)v).s("}"); ps_text(p, o2, o.n);
                        long long rtt; if (pj_num(j, pl, "rtt", rtt) && rtt >= 0 && rtt < 100000) { AcquireSRWLockExclusive(&PS.lock); PS.rtt = (int)rtt; ReleaseSRWLockExclusive(&PS.lock); }
                    } else if (!mem_cmp_ne(t, "prof", 5) && pj_num(j, pl, "n", v) && v >= 0 && v < 5) { AcquireSRWLockExclusive(&PS.lock); PS.profReq = (int)v; ReleaseSRWLockExclusive(&PS.lock); }   // load controller profile n
                    else if (!mem_cmp_ne(t, "chat", 5)) { char msg[400]; if (pj_str(j, pl, "m", msg, 400) && msg[0]) { wchar_t w[160]; utf8_to_w(msg, w, 160); chat_add(false, w); } }
                }
            }
            for (int k = tot; k < p.inN; k++) p.in[k - tot] = p.in[k];   // the rest moves to the front (the ranges overlap)
            p.inN -= tot;
        }
        if (p.dead) break;
        // ---- chat typed on the PC
        { wchar_t q[4][160]; int qn = 0; AcquireSRWLockExclusive(&PS.lock); qn = PS.outN; for (int i = 0; i < qn; i++) wcopy(q[i], 160, PS.out[i]); PS.outN = 0; ReleaseSRWLockExclusive(&PS.lock);
          for (int i = 0; i < qn; i++) { char u[400], es[800]; w_to_utf8(q[i], u, 400); pj_esc(u, es, 800); char o2[900]; OB o(o2, 900); o.s("{\"t\":\"chat\",\"m\":\"").s(es).s("\"}"); ps_text(p, o2, o.n); } }
        if (!started) { Sleep(20); continue; }   // still waiting for the viewer's settings
        // ---- what the PC made
        u64 t0 = 0; { long long c; QueryPerformanceCounter(&c); t0 = (u64)c; }
        GsInfo gi; gs_info(gi);
        if (!gi.hw && gi.why[0] && !fallback) { fallback = true; lpKey = true; }   // the graphics card path didn't start: OSOVR's own encoder
        if (gi.hw && fallback) { fallback = false; vAfter = 0; }
        if (!fallback) {
            for (int k = 0; k < 8; k++) {
                u32 seq; bool key; u64 us; int codec, w, h;
                int n = gs_video(vAfter, vbuf, SCR_CAP, seq, key, us, codec, w, h);
                if (n == 0) break;
                if (vAfter && seq > vAfter + 1) dropped += (int)(seq - vAfter - 1);   // frames the PC made that never went out: the network couldn't keep up
                vAfter = seq; if (n < 0) { dropped++; continue; }
                pm_video_hdr(hdr, key, codec, seq, us, w, h);
                if (!ps_send(p, WS_BIN, hdr, PM_VIDEO_HDR, vbuf, n)) break;
                sentBytes += (u64)n;
            }
            int cx, cy; bool vis; u32 ss; gs_cursor(cx, cy, vis, ss);
            if (ss != curShape) { int w, h, hx, hy; int n = gs_shape(shp + PM_SHAPE_HDR, 128 * 128 * 4, w, h, hx, hy); if (n) { pm_shape_hdr(shp, w, h, hx, hy); ps_send(p, WS_BIN, shp, PM_SHAPE_HDR + n, 0, 0); } curShape = ss; }
            if (cx != lastCx || cy != lastCy || vis != lastVis) { u8 cm[PM_CURSOR_LEN]; pm_cursor(cm, vis, cx, cy); ps_send(p, WS_BIN, cm, PM_CURSOR_LEN, 0, 0); lastCx = cx; lastCy = cy; lastVis = vis; }
        } else {
            if (now - lpAsk >= 200 || lpKey) { lp_ask(cfg.mon, cfg.w > 1920 && lpCodec == 0 ? 1920 : cfg.w, kbps > 30000 && lpCodec == 0 ? 30000 : kbps, lpKey, lpCodec); lpAsk = now; lpKey = false; }
            LpInfo li; int n = lp_fetch(lpAfter, vbuf, SCR_CAP, li);
            if (n > 0) {   // repeated { u32 length, u8 key, the frame }
                u64 seq = li.resync ? li.first : lpAfter + 1;
                for (int o = 0; o + 5 <= n; ) {
                    int len = (int)pm_r32(vbuf + o); bool key = vbuf[o + 4] != 0; if (o + 5 + len > n) break;
                    pm_video_hdr(hdr, key, lpCodec == 1 ? PC_AV1 : PC_H264, (u32)seq, 0, li.cw, li.ch);
                    if (!ps_send(p, WS_BIN, hdr, PM_VIDEO_HDR, vbuf + o + 5, len)) break;
                    sentBytes += (u64)len; o += 5 + len; seq++;
                }
                lpAfter = li.last;
            }
        }
        if (cfg.audio) for (int k = 0; k < 16; k++) {
            u32 seq; u64 us; int rate; int n = gs_audio(aAfter, abuf + PM_AUDIO_HDR, (int)sizeof abuf - PM_AUDIO_HDR, seq, us, rate);
            if (n <= 0) break;
            aAfter = seq; pm_audio_hdr(abuf, 2, (u32)rate, us);
            if (!ps_send(p, WS_BIN, abuf, PM_AUDIO_HDR + n, 0, 0)) break;
        }
        { long long c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); if (f) blockedUs += (u64)((c - (long long)t0) * 1000000 / f); }
        // ---- once a second: the numbers for the viewer, and the bit rate the connection can carry
        if (now - secT >= 1000) {
            int sent = (int)(sentBytes * 8 / 1000);
            double busy = (double)blockedUs / 1e6;   // the share of the second spent sending
            if (fixedRate) { if (kbps != wantKbps) { kbps = wantKbps; gs_bitrate(kbps); } calm = 0; }
            else if (busy > 0.45 && kbps > 2000) { kbps = kbps * 3 / 4; if (kbps < 2000) kbps = 2000; gs_bitrate(kbps); calm = 0; }
            else if (busy < 0.15 && kbps < wantKbps) { if (++calm >= 4) { kbps = kbps * 11 / 10; if (kbps > wantKbps) kbps = wantKbps; gs_bitrate(kbps); calm = 0; } }
            else calm = 0;
            TcpHealth th1 = tcp_health(p.s); int lossPm = tcp_loss_pm(th0, th1); if (th1.ok) th0 = th1;
            char m[700]; OB o(m, 700);
            char enc[140]; w_to_utf8(fallback ? (lpCodec ? L"OSOVR AV1 (processor)" : L"OSOVR H.264 (processor)") : gi.enc, enc, 140); char ee[200]; pj_esc(enc, ee, 200);
            char why[300]; w_to_utf8(gi.why, why, 300); char we[400]; pj_esc(why, we, 400);
            o.s("{\"t\":\"stats\",\"fps\":").u((u64)(fallback ? 0 : gi.fps)).s(",\"w\":").u((u64)gi.w).s(",\"h\":").u((u64)gi.h).s(",\"sw\":").u((u64)gi.srcW).s(",\"codec\":").u((u64)(fallback ? (lpCodec ? PC_AV1 : PC_H264) : gi.codec))
             .s(",\"enc\":\"").s(ee).s("\",\"encMs\":").u((u64)gi.encMs10).s(",\"kbps\":").u((u64)kbps).s(",\"sent\":").u((u64)sent)
             .s(",\"hw\":").s(fallback ? "false" : "true").s(",\"audio\":").s(gi.audioOn && cfg.audio ? "true" : "false").s(",\"ctl\":").s(playCtl ? "true" : "false")
             .s(",\"pad\":").s(playPad ? "true" : "false").s(",\"vigem\":").s(gi.vigem ? "true" : "false").s(",\"mons\":").u((u64)gi.monN)
             .s(",\"fixed\":").s(fixedRate ? "true" : "false").s(",\"drop\":").u((u64)dropped).s(",\"busy\":").u((u64)(busy * 100)).s(",\"tcp\":").s(th1.ok ? "true" : "false").s(",\"loss\":").u((u64)lossPm).s(",\"trtt\":").u((u64)(th1.rttUs / 100))
             .s(",\"why\":\"").s(we).s("\"}");
            ps_text(p, m, o.n);
            AcquireSRWLockExclusive(&PS.lock); PS.kbps = kbps; PS.sentKbps = sent; PS.hw = !fallback; PS.lossPm = lossPm; ReleaseSRWLockExclusive(&PS.lock);
            secT = now; sentBytes = 0; blockedUs = 0; dropped = 0;
        }
        WaitForSingleObject(gs_event(), fallback ? 4 : 3);
    }
    gs_stop();
    if (!p.dead) { u8 cc[2] = {0x03, 0xE8}; ps_send(p, WS_CLOSE, cc, 2, 0, 0); }
    tls_close(p.tls); S.shutdown_(p.s, SD_SEND_); S.close(p.s);
    AcquireSRWLockExclusive(&PS.lock); PS.active = false; ReleaseSRWLockExclusive(&PS.lock);
    mem_free(&p);
    return 0;
}
static void play_begin(Conn& c, int dev) {
    ps_init();
    play_busy();
    PlaySess* p = (PlaySess*)mem_alloc(sizeof(PlaySess));
    if (!p) { tls_close(c.tls); S.close(c.s); return; }
    p->s = c.s; mem_copy(&p->tls, &c.tls, sizeof c.tls); p->tls.plainN = 0; mem_copy(p->peer, c.peer, 4);
    if (c.xtra && c.xtraN > 0 && c.xtraN <= PLAY_IN_CAP) { mem_copy(p->in, c.xtra, (usize)c.xtraN); p->inN = c.xtraN; }   // WebSocket frames that came in with the upgrade request
    AcquireSRWLockExclusive(&R.lock); if (dev >= 0 && dev < DEV_MAX) { for (int k = 0; k < 23; k++) p->dev[k] = R.devName[dev][k]; p->dev[23] = 0; } ReleaseSRWLockExclusive(&R.lock);
    DWORD t = 4000; S.setopt(c.s, SOL_SOCKET_, SO_SNDTIMEO_, (const char*)&t, 4);
    int big = 4 << 20; S.setopt(c.s, SOL_SOCKET_, 0x1001 /* SO_SNDBUF */, (const char*)&big, 4);
    AcquireSRWLockExclusive(&PS.lock);
    PS.active = true; PS.stop = 0; mem_copy(PS.peer, c.peer, 4); mem_copy(PS.dev, p->dev, 24); PS.since = GetTickCount64(); PS.kbps = PS.sentKbps = PS.rtt = 0; PS.aw = PS.ah = PS.lossPm = 0; PS.profReq = -1; PS.chatN = 0; PS.outN = 0; PS.chatSeq++;
    ReleaseSRWLockExclusive(&PS.lock);
    DWORD id = 0; PS.th = CreateThread(0, 0, play_thread, p, 0, &id);
    if (!PS.th) { tls_close(p->tls); S.close(p->s); mem_free(p); AcquireSRWLockExclusive(&PS.lock); PS.active = false; ReleaseSRWLockExclusive(&PS.lock); return; }
    SetThreadPriority(PS.th, 2);
}
void remote_play_status(PlayStatus& s) {
    ps_init(); mem_zero(&s, sizeof s);
    AcquireSRWLockExclusive(&PS.lock);
    s.active = PS.active; mem_copy(s.peer, PS.peer, 4); mem_copy(s.dev, PS.dev, 24); s.since = PS.since; s.kbps = PS.kbps; s.sentKbps = PS.sentKbps; s.rtt = PS.rtt; s.mon = PS.mon; s.hw = PS.hw; s.ctl = PS.ctl; s.chatSeq = PS.chatSeq; s.aw = PS.aw; s.ah = PS.ah; s.lossPm = PS.lossPm;
    ReleaseSRWLockExclusive(&PS.lock);
    if (s.active) gs_info(s.gs);
}
void remote_play_stop() { ps_init(); PS.stop = 1; }
int remote_play_take_profile() { ps_init(); AcquireSRWLockExclusive(&PS.lock); int k = PS.active ? PS.profReq : -1; PS.profReq = -1; ReleaseSRWLockExclusive(&PS.lock); return k; }
void remote_play_chat(const wchar_t* text) {
    ps_init(); if (!text || !text[0]) return;
    AcquireSRWLockExclusive(&PS.lock); bool on = PS.active; if (on && PS.outN < 4) wcopy(PS.out[PS.outN++], 160, text); ReleaseSRWLockExclusive(&PS.lock);
    if (on) chat_add(true, text);
}
int remote_play_chat_lines(PlayChat* out, int cap) {
    ps_init(); AcquireSRWLockExclusive(&PS.lock); int n = PS.chatN < cap ? PS.chatN : cap; for (int i = 0; i < n; i++) out[i] = PS.chat[PS.chatN - n + i]; ReleaseSRWLockExclusive(&PS.lock); return n;
}

// ---------------------------------------------------------------- listening
static SOCKET open_listener(int& port, int& err) {
    err = 0;
    for (int i = 0; i < RP_TRIES; i++) {
        SOCKET l = S.socket_(AF_INET4, SOCK_STREAM_, IPPROTO_TCP_);
        if (l == BAD_SOCKET) { err = S.lastError(); return BAD_SOCKET; }
        no_inherit(l);
        int one = 1; S.setopt(l, SOL_SOCKET_, SO_EXCLUSIVE, (const char*)&one, 4);   // no other program can share the port
        SockIn a; mem_zero(&a, sizeof a);
        a.family = AF_INET4; int p = RP_BASE + i; a.port = (u16)(((p & 0xFF) << 8) | (p >> 8));
        if (S.bind_(l, &a, sizeof a) == 0 && S.listen_(l, 8) == 0) { port = p; return l; }
        err = S.lastError();
        S.close(l);
        if (err != E_ADDRINUSE && err != E_ACCES) return BAD_SOCKET;
    }
    return BAD_SOCKET;
}
static SOCKET open_udp_beacon() {
    SOCKET u = S.socket_(AF_INET4, SOCK_DGRAM_, IPPROTO_UDP_);
    if (u == BAD_SOCKET) return BAD_SOCKET;
    no_inherit(u);
    int one = 1; S.setopt(u, SOL_SOCKET_, SO_BROADCAST_, (const char*)&one, 4); S.setopt(u, SOL_SOCKET_, SO_REUSEADDR_, (const char*)&one, 4);
    SockIn a; mem_zero(&a, sizeof a); a.family = AF_INET4; a.port = (u16)(((BEACON_PORT & 0xFF) << 8) | (BEACON_PORT >> 8));
    if (S.bind_(u, &a, sizeof a) != 0) { S.close(u); return BAD_SOCKET; }
    return u;
}
static void udp_broadcast_beacon(SOCKET u, int tcpPort, bool trust) {
    PeerBeacon b; mem_zero(&b, sizeof b); b.port = tcpPort; b.trust = trust;
    peer_name_sanitize(R.pcName[0] ? R.pcName : L"pc", b.name, PEER_NAME_CAP + 1);
    char line[PEER_LINE_CAP]; int n = peer_beacon_encode(b, line, PEER_LINE_CAP);
    if (n <= 0) return;
    SockIn to; mem_zero(&to, sizeof to); to.family = AF_INET4; to.port = (u16)(((BEACON_PORT & 0xFF) << 8) | (BEACON_PORT >> 8));
    to.addr[0] = to.addr[1] = to.addr[2] = to.addr[3] = 255;   // limited broadcast: this LAN segment only, never forwarded by a router
    S.sendto_(u, line, n, 0, &to, sizeof to);
}
static void udp_drain(SOCKET u, int selfPort) {
    for (int guard = 0; guard < 8; guard++) {
        SockIn from; int fl = sizeof from; char buf[PEER_LINE_CAP + 1];
        int got = S.recvfrom_(u, buf, PEER_LINE_CAP, 0, &from, &fl);
        if (got <= 0) return;
        buf[got] = 0;
        if (from.family != AF_INET4 || !rp_peer_ok(from.addr)) continue;
        PeerBeacon b;
        if (!peer_beacon_decode(buf, b)) continue;
        bool isSelf = false; for (int i = 0; i < g_allow.n; i++) if (!mem_cmp_ne(g_allow.ip[i], from.addr, 4) && b.port == selfPort) isSelf = true;
        if (isSelf) continue;   // our own broadcast, heard back
        peer_seen(from.addr, b, GetTickCount64());
    }
}
static DWORD WINAPI worker(void*) {
    net_load();
    if (!ws_load()) { set_state(RS_FAILED, L"Windows' network functions (ws2_32.dll) didn't load."); return 0; }
    if (!tls_server_init()) { wchar_t m[320], st[120]; tls_fail_step(st, 120); WB w(m, 320); w.s(L"Couldn't set up HTTPS (").s(st).s(L"), so the dashboard didn't start. Nothing is served over plain, unencrypted HTTP."); if (on_wine()) w.s(L" This looks like Wine or Winlator, whose Windows encryption layer (Schannel) can't make the certificate. The dashboard needs real Windows."); set_state(RS_FAILED, m); return 0; }
    { wchar_t nm[32]; DWORD cap = 32; if (GetComputerNameW(nm, &cap)) { AcquireSRWLockExclusive(&R.lock); wcopy(R.pcName, 32, nm); ReleaseSRWLockExclusive(&R.lock); } }
    SOCKET l = BAD_SOCKET; int port = 0;
    SOCKET u = BAD_SOCKET; u64 nextBeacon = 0;
    u64 nextNet = 0, retryAt = 0;
    while (!R.stop) {
        u64 now = GetTickCount64();
        if (g_scrLast && now - g_scrLast > 10000) { screen_release(); g_scrLast = 0; }
        if (now >= nextNet) { refresh_networks(); nextNet = now + 15000; }
        bool anywhere = g_allow.n > 1;   // something besides this PC itself
        bool wantDiscover; AcquireSRWLockExclusive(&R.lock); wantDiscover = R.discoverOn; ReleaseSRWLockExclusive(&R.lock);
        if (!anywhere || !wantDiscover) { if (u != BAD_SOCKET) { S.close(u); u = BAD_SOCKET; } }
        else if (u == BAD_SOCKET) u = open_udp_beacon();
        if (!anywhere) {
            if (l != BAD_SOCKET) { S.close(l); l = BAD_SOCKET; }
            set_state(RS_PAUSED, R.st.privateN < 0 ? L"Windows didn't say which networks are private, so it's waiting."
                                                   : L"Waiting for a private network. Windows calls the networks this PC is on Public.");
            WaitForSingleObject(R.wake, 3000);
            continue;
        }
        if (l == BAD_SOCKET) {
            if (now < retryAt) { WaitForSingleObject(R.wake, 1000); continue; }
            int err = 0;
            l = open_listener(port, err);
            if (l == BAD_SOCKET) {
                wchar_t why[160]; WB w(why, 160);
                if (err == E_ADDRINUSE || err == E_ACCES) w.s(L"Ports ").u(RP_BASE).s(L" to ").u(RP_BASE + RP_TRIES - 1).s(L" are all in use by other programs.");
                else w.s(L"Couldn't open a port (Winsock error ").u((u64)err).s(L").");
                set_state(RS_FAILED, why);
                retryAt = now + 15000;
                continue;
            }
            AcquireSRWLockExclusive(&R.lock); R.st.port = port; ReleaseSRWLockExclusive(&R.lock);
        }
        set_state(RS_ON, 0);
        if (u != BAD_SOCKET && now >= nextBeacon) {
            bool trust; AcquireSRWLockExclusive(&R.lock); trust = R.discoverTrust; ReleaseSRWLockExclusive(&R.lock);
            udp_broadcast_beacon(u, port, trust);
            nextBeacon = now + BEACON_EVERY_MS;
        }
        FdSet rd; rd.count = 0; rd.fd[rd.count++] = l;
        FdSet wr; wr.count = 0;   // downloads wait for room in their socket's send buffer
        if (u != BAD_SOCKET) rd.fd[rd.count++] = u;
        for (int i = 0; i < g_connN; i++) { rd.fd[rd.count++] = g_conn[i].s; if (g_conn[i].dlActive) wr.fd[wr.count++] = g_conn[i].s; }
        TimeVal tv; tv.sec = 1; tv.usec = 0;   // nothing here is on a clock finer than a second; select() wakes for any request
        int k = S.select_(0, &rd, wr.count ? &wr : 0, 0, &tv);
        if (k < 0) {
            while (g_connN) conn_drop(0, false);
            S.close(l); l = BAD_SOCKET;
            if (u != BAD_SOCKET) { S.close(u); u = BAD_SOCKET; }
            retryAt = now + 2000; continue;
        }
        auto ready = [&](SOCKET x) { for (u32 i = 0; i < rd.count; i++) if (rd.fd[i] == x) return true; return false; };
        if (k > 0 && u != BAD_SOCKET && ready(u)) udp_drain(u, port);
        if (k > 0 && wr.count) {
            for (int i = g_connN - 1; i >= 0; i--) {   // downloads: one piece each per pass
                Conn& c = g_conn[i]; bool can = false;
                for (u32 j = 0; j < wr.count; j++) if (wr.fd[j] == c.s) can = true;
                if (!c.dlActive || !can) continue;
                static char piece[DL_CHUNK]; DWORD want = c.dlLeft > DL_CHUNK ? (DWORD)DL_CHUNK : (DWORD)c.dlLeft, got = 0;
                if (!ReadFile(c.dlFile, piece, want, &got, 0) || !got) { conn_drop(i, false); continue; }
                g_curTls = &c.tls; g_sendBad = false; send_all(c.s, piece, (int)got); g_curTls = 0;
                if (g_sendBad || c.tls.failed) { conn_drop(i, false); continue; }
                c.dlLeft -= got; c.t0 = GetTickCount64();
                if (!c.dlLeft) conn_drop(i, true);
            }
        }
        if (k > 0) {
            for (int i = g_connN - 1; i >= 0; i--) {   // requests arriving
                Conn& c = g_conn[i];
                if (!ready(c.s)) continue;
                auto raw_recv = [&](char* p, int cap) { return S.recv_(c.s, p, cap, 0); };
                auto raw_send = [&](const char* p, int n) { send_raw_all(c.s, p, n); };
                bool mayRecv = true;   // select() promised one read on this socket; the handshake step may use it
                if (!c.tls.established) {
                    int r = tls_accept_step(c.tls, raw_recv, raw_send);
                    if (r < 0) { conn_drop(i, false); continue; }
                    if (r == 0) continue;   // handshake still in progress; wait for the next readable byte
                    mayRecv = false;
                }
                int got = tls_pump_decrypt(c.tls, raw_recv, mayRecv);
                if (got < 0) { conn_drop(i, false); continue; }
                if (got == 0) continue;
                if (c.dlActive) { c.tls.plainN = 0; continue; }   // nothing more is expected while a file is going out
                if (c.upActive) {   // the body of an upload: straight to its file
                    c.t0 = GetTickCount64();
                    bool wrote = upload_write(c, c.tls.plain, (u64)got); c.tls.plainN = 0;
                    if (!wrote) { g_curTls = &c.tls; json_error(c.s, 500, "couldn't write the file (disk full?)"); g_curTls = 0; conn_drop(i, false); continue; }
                    if (c.upLeft == 0) { g_curTls = &c.tls; upload_finish(c.s, c); g_curTls = 0; conn_drop(i, true); }
                    continue;
                }
                int take = got; if (c.n + take > REQ_CAP - 1) take = REQ_CAP - 1 - c.n;
                if (take > 0) mem_copy(c.buf + c.n, c.tls.plain, take);
                c.xtra = take < got ? c.tls.plain + take : 0; c.xtraN = got - take;   // the rest (only an upload's body needs it)
                c.n += take; c.buf[c.n] = 0;
                if (rp_complete(c.buf, c.n) || c.n >= REQ_CAP - 1) {
                    g_curTls = &c.tls; g_curConn = &c; g_sendBad = false; g_keepAlive = false; g_replied = false;
                    g_playHand = false; g_playDev = -1;
                    handle(c.s, c.peer, c.buf, c.n);
                    if (g_playHand) {   // the socket now belongs to the stream thread: off the table without closing it
                        g_playHand = false; g_curTls = 0; g_curConn = 0;
                        play_begin(c, g_playDev);
                        g_conn[i] = g_conn[--g_connN];
                        continue;
                    }
                    bool keep = g_keepAlive && g_replied && !g_sendBad && !c.tls.failed;
                    g_curTls = 0; g_curConn = 0; g_keepAlive = false; c.xtra = 0; c.xtraN = 0; c.tls.plainN = 0;
                    if (c.upActive || c.dlActive) { c.t0 = GetTickCount64(); continue; }   // an upload's body is on its way, or a download is going out
                    if (keep) { c.n = 0; c.buf[0] = 0; c.kept = true; c.t0 = GetTickCount64(); continue; }   // ready for the next request
                    conn_drop(i, true);
                } else { c.tls.plainN = 0; }
            }
            if (ready(l)) {   // a new connection
                SockIn peer; int pl = sizeof peer; mem_zero(&peer, sizeof peer);
                SOCKET c = S.accept_(l, &peer, &pl);
                if (c != BAD_SOCKET) {
                    no_inherit(c);
                    SockIn me; int ml = sizeof me; mem_zero(&me, sizeof me);
                    bool ok = peer.family == AF_INET4 && rp_peer_ok(peer.addr) && S.sockname(c, &me, &ml) == 0 && local_allowed(me.addr);
                    if (ok) { int same = 0; for (int q = 0; q < g_connN; q++) if (mem_cmp_ne((const char*)g_conn[q].peer, (const char*)peer.addr, 4) == 0) same++; if (same >= 8) ok = false; }   // one device can't use up every slot
                    if (!ok) { bump(false, peer.addr); S.close(c); }   // turned away before reading a byte
                    else {
                        if (g_connN == CONN_MAX) {   // full: an idle kept connection makes room before anything mid-transfer does
                            int v = 0; bool vIdle = false;
                            for (int q = 0; q < g_connN; q++) {
                                bool idle = !g_conn[q].upActive && !g_conn[q].dlActive;
                                if ((idle && !vIdle) || (idle == vIdle && g_conn[q].t0 < g_conn[v].t0)) { v = q; vIdle = idle; }
                            }
                            conn_drop(v, false);
                        }
                        DWORD t = 2000; S.setopt(c, SOL_SOCKET_, SO_SNDTIMEO_, (const char*)&t, 4);
                        DWORD rt = 3000; S.setopt(c, SOL_SOCKET_, SO_RCVTIMEO_, (const char*)&rt, 4);   // a backstop: no read may hold the loop for long
                        int one = 1; S.setopt(c, IPPROTO_TCP_, TCP_NODELAY_, (const char*)&one, 4);
                        Conn& n = g_conn[g_connN++]; n.s = c; mem_copy(n.peer, peer.addr, 4); n.n = 0; n.t0 = GetTickCount64(); n.buf[0] = 0; tls_conn_reset(n.tls); n.upActive = false; n.xtra = 0; n.xtraN = 0; n.kept = false; n.dlActive = false;
                    }
                }
            }
        }
        u64 t = GetTickCount64();
        for (int i = g_connN - 1; i >= 0; i--) if (t - g_conn[i].t0 > (g_conn[i].upActive || g_conn[i].dlActive ? 60000u : g_conn[i].kept ? (u64)KEEP_IDLE_MS : 5000u)) conn_drop(i, false);   // never sent a request, idle, or a transfer that stopped moving for a minute
    }
    while (g_connN) conn_drop(0, false);
    if (l != BAD_SOCKET) S.close(l);
    if (u != BAD_SOCKET) S.close(u);
    S.cleanup();
    if (N.nlm) { rel(N.nlm); N.nlm = 0; }
    if (N.com) N.coUninit();
    return 0;
}

// ---------------------------------------------------------------- the UI thread's side
void remote_start() {
    if (R.running) return;
    r_init();
    audit_restore();
    R.stop = 0;
    AcquireSRWLockExclusive(&R.lock);
    mem_zero(&R.st, sizeof R.st); R.st.state = RS_STARTING; R.fanPending = false; R.actN = 0;
    { u8 rb[4] = {0}; if (!sys_random(rb, 4)) rb[0] = (u8)GetTickCount64(); pin_make(rb, R.pin); mem_zero(&R.guard, sizeof R.guard); }
    R.hist.n = 0; R.haveSnap = false;
    ReleaseSRWLockExclusive(&R.lock);
    if (!R.wake) R.wake = CreateEventW(0, FALSE, FALSE, 0);
    DWORD id = 0;
    R.thread = R.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
    if (!R.thread) { set_state(RS_FAILED, L"Couldn't start the server thread."); return; }
    SetThreadPriority(R.thread, THREAD_PRIORITY_BELOW_NORMAL);
    R.running = true;
}
void remote_stop() {
    if (!R.running) return;
    R.stop = 1;
    remote_play_stop(); if (PS.th) { WaitForSingleObject(PS.th, 5000); CloseHandle(PS.th); PS.th = 0; }
    if (R.wake) SetEvent(R.wake);
    if (PL.thread) { WaitForSingleObject(PL.thread, 3000); CloseHandle(PL.thread); PL.thread = 0; }   // it checks R.stop between reads
    if (R.thread) { WaitForSingleObject(R.thread, 4000); CloseHandle(R.thread); R.thread = 0; }
    R.running = false;
    media_stop();
    AcquireSRWLockExclusive(&R.lock); R.st.state = RS_OFF; R.haveSnap = false; ReleaseSRWLockExclusive(&R.lock);
}
bool remote_running() { return R.running; }
void remote_feed(const LiveSnap& s) {
    if (!R.running) return;
    AcquireSRWLockExclusive(&R.lock);
    R.snap = s; R.haveSnap = true;
    lv_push(R.hist, s);
    ReleaseSRWLockExclusive(&R.lock);
}
bool remote_take_fan(FanCmd& c) {
    if (!R.running) return false;
    AcquireSRWLockExclusive(&R.lock);
    bool p = R.fanPending; if (p) { c = R.fanCmd; R.fanPending = false; }
    ReleaseSRWLockExclusive(&R.lock);
    return p;
}
bool remote_take_act(ActCmd& c) {
    if (!R.running) return false;
    AcquireSRWLockExclusive(&R.lock);
    bool p = R.actN > 0;
    if (p) { c = R.act[0]; for (int i = 1; i < R.actN; i++) R.act[i - 1] = R.act[i]; R.actN--; }
    ReleaseSRWLockExclusive(&R.lock);
    return p;
}
void remote_status(RemoteStatus& s) {
    if (!R.running) { mem_zero(&s, sizeof s); return; }
    AcquireSRWLockExclusive(&R.lock); s = R.st; ReleaseSRWLockExclusive(&R.lock);
}
void remote_pin(char* out) {   // the PIN to show on this PC's screen
    out[0] = 0;
    if (!R.running) return;
    AcquireSRWLockExclusive(&R.lock); for (int i = 0; i < PIN_DIGITS + 1; i++) out[i] = R.pin[i]; ReleaseSRWLockExclusive(&R.lock);
}
void remote_new_pin() {
    if (!R.running) return;
    u8 rb[4] = {0}; if (!sys_random(rb, 4)) rb[0] = (u8)GetTickCount64();
    AcquireSRWLockExclusive(&R.lock); pin_make(rb, R.pin); mem_zero(&R.guard, sizeof R.guard); ReleaseSRWLockExclusive(&R.lock);
}
bool remote_fps_wanted() { return R.running && R.ftTick && GetTickCount64() - R.ftTick < 20000; }
