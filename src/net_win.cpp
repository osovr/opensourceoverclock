// Network adapter readings through documented Windows interfaces: the IP Helper API (iphlpapi.dll:
// GetAdaptersAddresses, GetIfEntry2, the ICMP echo functions), the Native Wi-Fi API (wlanapi.dll), the Network
// List Manager (COM), and the network adapter class key in the registry for the driver and its advanced
// settings. Everything runs on one background thread; the UI thread only copies the results.
#include "win.h"
#include "netinfo.h"
#include "netparse.h"

template <class F> static F fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }
template <class F> static F vfn(void* obj, int idx) { return (F)(*(void***)obj)[idx]; }
static void rel(void* o) { if (o) vfn<ULONG (WINAPI*)(void*)>(o, 2)(o); }
static bool guid_eq(const u8* a, const GUID& b) { return !mem_cmp_ne(a, &b, 16); }

// ---------------------------------------------------------------- the APIs, loaded once on the worker
typedef ULONG (WINAPI *GAA_t)(ULONG, ULONG, void*, void*, ULONG*);
typedef DWORD (WINAPI *IfEntry2_t)(void*);
typedef HANDLE (WINAPI *IcmpCreate_t)(void);
typedef BOOL  (WINAPI *IcmpClose_t)(HANDLE);
typedef DWORD (WINAPI *IcmpEcho_t)(HANDLE, u32, void*, WORD, void*, void*, DWORD, DWORD);
typedef DWORD (WINAPI *WlanOpen_t)(DWORD, void*, DWORD*, HANDLE*);
typedef DWORD (WINAPI *WlanClose_t)(HANDLE, void*);
typedef DWORD (WINAPI *WlanEnum_t)(HANDLE, void*, void**);
typedef DWORD (WINAPI *WlanQuery_t)(HANDLE, const GUID*, int, void*, DWORD*, void**, int*);
typedef DWORD (WINAPI *WlanBss_t)(HANDLE, const GUID*, const void*, int, BOOL, void*, void**);
typedef void  (WINAPI *WlanFree_t)(void*);
typedef HRESULT (WINAPI *CoInit_t)(void*, DWORD);
typedef void    (WINAPI *CoUninit_t)(void);
typedef HRESULT (WINAPI *CoCreate_t)(const GUID*, void*, DWORD, const GUID*, void**);
typedef void    (WINAPI *SysFree_t)(WCHAR*);
typedef HRESULT (WINAPI *LoadIndirect_t)(LPCWSTR, LPWSTR, UINT, void**);

static struct {
    GAA_t gaa; IfEntry2_t ifEntry; IcmpCreate_t icmpCreate; IcmpClose_t icmpClose; IcmpEcho_t icmpEcho;
    WlanOpen_t wOpen; WlanClose_t wClose; WlanEnum_t wEnum; WlanQuery_t wQuery; WlanBss_t wBss; WlanFree_t wFree;
    CoInit_t coInit; CoUninit_t coUninit; CoCreate_t coCreate; SysFree_t sysFree; LoadIndirect_t loadIndirect;
    bool com; HANDLE wlan, icmp; void* nlm;
} A;

static void load_apis() {
    HMODULE ip = sysdll(L"iphlpapi.dll");
    A.gaa = fn<GAA_t>(ip, "GetAdaptersAddresses"); A.ifEntry = fn<IfEntry2_t>(ip, "GetIfEntry2");
    A.icmpCreate = fn<IcmpCreate_t>(ip, "IcmpCreateFile"); A.icmpClose = fn<IcmpClose_t>(ip, "IcmpCloseHandle");
    A.icmpEcho = fn<IcmpEcho_t>(ip, "IcmpSendEcho");
    HMODULE wl = sysdll(L"wlanapi.dll");   // not there on Server installs without the Wireless LAN feature
    A.wOpen = fn<WlanOpen_t>(wl, "WlanOpenHandle"); A.wClose = fn<WlanClose_t>(wl, "WlanCloseHandle");
    A.wEnum = fn<WlanEnum_t>(wl, "WlanEnumInterfaces"); A.wQuery = fn<WlanQuery_t>(wl, "WlanQueryInterface");
    A.wBss = fn<WlanBss_t>(wl, "WlanGetNetworkBssList"); A.wFree = fn<WlanFree_t>(wl, "WlanFreeMemory");
    HMODULE ole = sysdll(L"ole32.dll"), aut = sysdll(L"oleaut32.dll");
    A.coInit = fn<CoInit_t>(ole, "CoInitializeEx"); A.coUninit = fn<CoUninit_t>(ole, "CoUninitialize");
    A.coCreate = fn<CoCreate_t>(ole, "CoCreateInstance"); A.sysFree = fn<SysFree_t>(aut, "SysFreeString");
    A.loadIndirect = fn<LoadIndirect_t>(sysdll(L"shlwapi.dll"), "SHLoadIndirectString");
    if (A.coInit && A.coUninit && A.coCreate && A.sysFree) A.com = A.coInit(0, 0 /* COINIT_MULTITHREADED */) >= 0;
}
static void open_wlan() {
    if (A.wlan || !A.wOpen || !A.wQuery || !A.wEnum || !A.wFree) return;
    static u64 next;   // the WLAN service isn't running on PCs without Wi-Fi: ask again only now and then
    u64 now = GetTickCount64(); if (now < next) return; next = now + 30000;
    DWORD neg = 0; HANDLE h = 0;
    if (A.wOpen(2, 0, &neg, &h) == ERROR_SUCCESS) A.wlan = h;
}

// ---------------------------------------------------------------- worker state
static struct {
    SRWLOCK lock; NetInfo pub;
    HANDLE thread, wake;
    volatile LONG stop, level, refresh;
    bool started;
    NetInfo cur;
} W;

static void publish() {
    AcquireSRWLockExclusive(&W.lock);
    u64 seq = W.pub.seq + 1;
    W.pub = W.cur; W.pub.seq = seq;
    ReleaseSRWLockExclusive(&W.lock);
}

// ---------------------------------------------------------------- interface rows
static u8 g_row[1352];
// counters: also read the traffic counters and work out the rates (the 1-second pass)
static bool read_row(NetAdapter& a, bool counters, u64 now) {
    if (!A.ifEntry) return false;
    mem_zero(g_row, sizeof g_row);
    mem_copy(g_row, &a.luid, 8);
    if (!a.luid) mem_copy(g_row + 8, &a.ifIndex, 4);
    if (A.ifEntry(g_row) != ERROR_SUCCESS) return false;
    NfRow r; if (!nf_row(g_row, sizeof g_row, r)) return false;
    mem_copy(a.guid, r.guid, 16);
    a.hardware = r.flags & NFF_HARDWARE; a.connectorPresent = r.flags & NFF_CONNECTOR; a.notAuthenticated = r.flags & NFF_NOT_AUTH;
    a.paused = r.flags & NFF_PAUSED; a.lowPower = r.flags & NFF_LOW_POWER;
    a.medium = r.medium; a.oper = r.oper; a.admin = r.admin; a.media = r.media;
    a.permMacLen = r.permMacLen; mem_copy(a.permMac, r.permMac, 8);
    if (r.tx) a.txSpeed = r.tx;
    if (r.rx) a.rxSpeed = r.rx;
    if (!counters) return true;
    u64 pin = a.inOctets, pout = a.outOctets, pt = a.cntTick;
    a.inOctets = r.inOctets; a.outOctets = r.outOctets; a.inUcast = r.inUcast; a.inNUcast = r.inNUcast;
    a.outUcast = r.outUcast; a.outNUcast = r.outNUcast; a.inDiscards = r.inDiscards; a.inErrors = r.inErrors;
    a.outDiscards = r.outDiscards; a.outErrors = r.outErrors; a.inUnknown = r.inUnknown;
    a.cntTick = now;
    if (pt && now > pt && now - pt <= 5000 && a.inOctets >= pin && a.outOctets >= pout) {
        double sec = (now - pt) / 1000.0;
        a.rxBps = nf_rate(pin, a.inOctets, sec); a.txBps = nf_rate(pout, a.outOctets, sec); a.rateOk = true;
        int n0 = a.histN;
        nf_push(a.histR, a.histN, NH_HIST, (float)a.rxBps); nf_push(a.histT, n0, NH_HIST, (float)a.txBps);
    } else {
        // first read, a counter reset, or the tab was closed for a while: start the chart again
        a.rateOk = false; a.rxBps = a.txBps = 0; a.histN = 0;
    }
    return true;
}

// What the next rebuild keeps from the previous one (things that are read on their own timers).
static void carry(NetAdapter& n, const NetAdapter& o) {
    n.inOctets = o.inOctets; n.outOctets = o.outOctets; n.inUcast = o.inUcast; n.inNUcast = o.inNUcast;
    n.outUcast = o.outUcast; n.outNUcast = o.outNUcast; n.inDiscards = o.inDiscards; n.inErrors = o.inErrors;
    n.outDiscards = o.outDiscards; n.outErrors = o.outErrors; n.inUnknown = o.inUnknown;
    n.rateOk = o.rateOk; n.rxBps = o.rxBps; n.txBps = o.txBps; n.cntTick = o.cntTick;
    mem_copy(n.histR, o.histR, sizeof n.histR); mem_copy(n.histT, o.histT, sizeof n.histT); n.histN = o.histN;
    n.pingTried = o.pingTried; n.pingOk = o.pingOk; n.pingMs = o.pingMs; n.pingSent = o.pingSent; n.pingLost = o.pingLost;
    mem_copy(n.pingHist, o.pingHist, sizeof n.pingHist); n.pingHistN = o.pingHistN;
    n.wifi = o.wifi; n.wlanConn = o.wlanConn; n.wlanDenied = o.wlanDenied;
    wcopy(n.ssid, 34, o.ssid); wcopy(n.profile, 64, o.profile); mem_copy(n.bssid, o.bssid, 6); n.bssidOk = o.bssidOk;
    n.phy = o.phy; n.signal = o.signal; n.rssi = o.rssi; n.auth = o.auth; n.cipher = o.cipher; n.rssiOk = o.rssiOk; n.oneX = o.oneX;
    n.rxKbps = o.rxKbps; n.txKbps = o.txKbps; n.channel = o.channel; n.freqKHz = o.freqKHz;
    n.nlmOk = o.nlmOk; wcopy(n.netName, 64, o.netName); n.category = o.category; n.connectivity = o.connectivity;
    n.drvTried = o.drvTried; n.drvOk = o.drvOk;
    wcopy(n.drvDesc, 96, o.drvDesc); wcopy(n.drvVersion, 32, o.drvVersion); wcopy(n.drvDate, 16, o.drvDate);
    wcopy(n.drvProvider, 48, o.drvProvider); wcopy(n.deviceId, 80, o.deviceId);
    mem_copy(n.adv, o.adv, sizeof n.adv); n.advN = o.advN;
}

// ---------------------------------------------------------------- adapter list (GetAdaptersAddresses)
enum { GAA_SKIP_ANYCAST = 0x2, GAA_SKIP_MULTICAST = 0x4, GAA_INCLUDE_GATEWAYS = 0x80, ERR_BUFFER_OVERFLOW = 111, ERR_NO_DATA = 232 };
enum { NALL = 40 };
static u8* g_gaa; static ULONG g_gaaCap;
static NetAdapter g_all[NALL];
static int g_order[NALL];

static bool rebuild() {
    if (!A.gaa) return false;
    if (!g_gaa) { g_gaaCap = 48 * 1024; g_gaa = (u8*)mem_alloc(g_gaaCap); if (!g_gaa) return false; }
    ULONG flags = GAA_SKIP_ANYCAST | GAA_SKIP_MULTICAST | GAA_INCLUDE_GATEWAYS, r = 0;
    for (int tries = 0; tries < 4; tries++) {
        ULONG sz = g_gaaCap;
        r = A.gaa(0 /* AF_UNSPEC */, flags, 0, g_gaa, &sz);
        if (r != ERR_BUFFER_OVERFLOW) break;
        u8* nb = (u8*)mem_alloc(sz + 4096); if (!nb) return false;
        mem_free(g_gaa); g_gaa = nb; g_gaaCap = sz + 4096;
    }
    int n = 0;
    if (r == ERROR_SUCCESS) {
        for (const u8* a = g_gaa; a && n < NALL; a = nf_ptr(a, 8)) {
            u32 type = nf_rd32(a + 100);
            if (type == IFT_LOOPBACK || type == IFT_TUNNEL) continue;
            NetAdapter& x = g_all[n]; mem_zero(&x, sizeof x);
            if (!nf_gaa_one(a, x)) continue;
            read_row(x, false, 0);
            n++;
        }
    } else if (r != ERR_NO_DATA) return false;
    // order, and keep the first NA_MAX
    for (int i = 0; i < n; i++) g_order[i] = i;
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && nf_before(g_all[g_order[j]], g_all[g_order[j - 1]]); j--) { int t = g_order[j]; g_order[j] = g_order[j - 1]; g_order[j - 1] = t; }
    NetInfo& c = W.cur;
    static NetAdapter keep[NA_MAX];
    int kn = n < NA_MAX ? n : NA_MAX;
    for (int i = 0; i < kn; i++) {
        NetAdapter& dst = keep[i]; dst = g_all[g_order[i]];
        for (int j = 0; j < c.n; j++) if (c.a[j].luid == dst.luid) { carry(dst, c.a[j]); break; }
        if (!dst.guidStr[0]) nf_guid(dst.guid, dst.guidStr, 40);
    }
    for (int i = 0; i < kn; i++) c.a[i] = keep[i];
    c.n = kn; c.hidden = n - kn;
    return true;
}

// ---------------------------------------------------------------- Wi-Fi
enum { WOP_CURRENT_CONNECTION = 7, WOP_CHANNEL = 8, WOP_RSSI = 0x10000102, ERR_ACCESS_DENIED = 5 };
static void read_wifi(NetInfo& c) {
    open_wlan();
    c.wlanApi = A.wlan != 0;
    if (!A.wlan) return;
    void* list = 0;
    if (A.wEnum(A.wlan, 0, &list) != ERROR_SUCCESS || !list) return;
    const u8* L = (const u8*)list;
    u32 cnt = nf_rd32(L);
    for (int i = 0; i < c.n; i++) c.a[i].wifi = false;
    for (u32 k = 0; k < cnt && k < 16; k++) {
        const u8* it = L + 8 + k * 532;
        GUID g; mem_copy(&g, it, 16);
        NetAdapter* a = 0;
        for (int i = 0; i < c.n; i++) if (guid_eq(c.a[i].guid, g)) { a = &c.a[i]; break; }
        if (!a) continue;
        a->wifi = true;
        u32 state = nf_rd32(it + 528);
        u8 oldBssid[6]; mem_copy(oldBssid, a->bssid, 6); u32 oldFreq = a->freqKHz;
        DWORD sz = 0; void* data = 0; int vt = 0;
        DWORD r = A.wQuery(A.wlan, &g, WOP_CURRENT_CONNECTION, 0, &sz, &data, &vt);
        a->wlanDenied = r == ERR_ACCESS_DENIED;
        bool got = r == ERROR_SUCCESS && data && nf_wlan_conn((const u8*)data, sz, *a);
        if (!got) {
            a->wlanConn = a->wlanDenied && state == 1;   // connected, but Windows won't say to what
            a->ssid[0] = a->profile[0] = 0; a->bssidOk = false; mem_zero(a->bssid, 6);
            a->phy = a->auth = a->cipher = 0; a->rxKbps = a->txKbps = 0; a->oneX = false;
            if (!a->wlanDenied) a->signal = 0;
        }
        if (a->wlanConn) {
            DWORD s2 = 0; void* d2 = 0;
            a->channel = 0;
            if (A.wQuery(A.wlan, &g, WOP_CHANNEL, 0, &s2, &d2, &vt) == ERROR_SUCCESS && d2 && s2 >= 4) a->channel = (int)nf_rd32((const u8*)d2);
            if (d2) A.wFree(d2);
            d2 = 0; a->rssiOk = false;
            if (A.wQuery(A.wlan, &g, WOP_RSSI, 0, &s2, &d2, &vt) == ERROR_SUCCESS && d2 && s2 >= 4) {
                a->rssi = (int)nf_rd32((const u8*)d2); a->rssiOk = a->rssi < 0 && a->rssi > -120;
            }
            if (d2) A.wFree(d2);
            if (!got && a->rssiOk) a->signal = nf_rssi_quality(a->rssi);   // details withheld: the strength still comes through
            // the access point's frequency: from Windows' list of nearby access points (no new scan), once per access point
            if (got && a->bssidOk && (!oldFreq || !nf_same(oldBssid, a->bssid, 6)) && A.wBss) {
                const u8* p = (const u8*)data; void* bl = 0;
                a->freqKHz = 0;
                if (A.wBss(A.wlan, &g, p + 520, (int)nf_rd32(p + 556), nf_rd32(p + 588) != 0, 0, &bl) == ERROR_SUCCESS && bl) {
                    u32 f = 0; int rs = 0;
                    if (nf_bss_find((const u8*)bl, nf_rd32((const u8*)bl), a->bssid, f, rs)) a->freqKHz = f;
                    A.wFree(bl);
                }
            } else if (!got) a->freqKHz = 0;
            if (!a->freqKHz) a->freqKHz = nf_freq_guess(a->channel, a->phy);
        } else { a->channel = 0; a->rssiOk = false; a->freqKHz = 0; a->signal = 0; }
        if (data) A.wFree(data);
    }
    A.wFree(list);
}

// ---------------------------------------------------------------- the network each adapter is on (Network List Manager)
static const GUID kClsidNLM = {0xDCB00C01, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};
static const GUID kIidNLM   = {0xDCB00000, 0x570F, 0x4A9B, {0x8D, 0x69, 0x19, 0x9F, 0xDB, 0xA5, 0x72, 0x3B}};
// INetworkListManager: GetNetworkConnections 9. IEnumNetworkConnections: Next 8. INetworkConnection: GetNetwork 7,
// GetConnectivity 10, GetAdapterId 12. INetwork: GetName 7, GetCategory 18. (netlistmgr.h; IDispatch takes 0-6)
static void read_nlm(NetInfo& c) {
    for (int i = 0; i < c.n; i++) c.a[i].nlmOk = false;
    if (!A.com) return;
    if (!A.nlm && A.coCreate(&kClsidNLM, 0, 0x17 /* CLSCTX_ALL */, &kIidNLM, &A.nlm) < 0) { A.nlm = 0; return; }
    void* en = 0;
    if (vfn<HRESULT (WINAPI*)(void*, void**)>(A.nlm, 9)(A.nlm, &en) < 0 || !en) return;
    for (int guard = 0; guard < 64; guard++) {
        void* conn = 0; ULONG got = 0;
        if (vfn<HRESULT (WINAPI*)(void*, ULONG, void**, ULONG*)>(en, 8)(en, 1, &conn, &got) != 0 || !got || !conn) break;
        GUID ad;
        if (vfn<HRESULT (WINAPI*)(void*, GUID*)>(conn, 12)(conn, &ad) >= 0) {
            for (int i = 0; i < c.n; i++) {
                NetAdapter& a = c.a[i];
                if (!guid_eq(a.guid, ad)) continue;
                int cy = 0;
                if (vfn<HRESULT (WINAPI*)(void*, int*)>(conn, 10)(conn, &cy) >= 0) a.connectivity = (u32)cy;
                void* net = 0;
                a.netName[0] = 0; a.category = -1;
                if (vfn<HRESULT (WINAPI*)(void*, void**)>(conn, 7)(conn, &net) >= 0 && net) {
                    WCHAR* name = 0;
                    if (vfn<HRESULT (WINAPI*)(void*, WCHAR**)>(net, 7)(net, &name) >= 0 && name) { wcopy(a.netName, 64, name); A.sysFree(name); }
                    int cat = -1;
                    if (vfn<HRESULT (WINAPI*)(void*, int*)>(net, 18)(net, &cat) >= 0) a.category = cat;
                    rel(net);
                }
                a.nlmOk = true;
                break;
            }
        }
        rel(conn);
    }
    rel(en);
}

// ---------------------------------------------------------------- gateway round trip (ICMP echo)
static void ping_gateways(NetInfo& c) {
    if (!A.icmpEcho) return;
    if (!A.icmp) { HANDLE h = A.icmpCreate ? A.icmpCreate() : INVALID_HANDLE_VALUE; if (h == INVALID_HANDLE_VALUE) return; A.icmp = h; }
    int done = 0;
    for (int i = 0; i < c.n && done < 3 && !W.stop; i++) {
        NetAdapter& a = c.a[i];
        if (a.oper != OPER_UP || !a.gw4Ok) { a.pingTried = false; a.pingHistN = 0; a.pingSent = a.pingLost = 0; continue; }
        static u8 req[32] = {'n', 'f', 'o', 't', 'u', 'n', 'e'};
        static u8 reply[40 + 32 + 64];
        DWORD n = A.icmpEcho(A.icmp, a.gw4, req, sizeof req, 0, reply, sizeof reply, 1000);
        a.pingTried = true; a.pingSent++;
        if (n && nf_rd32(reply + 4) == 0 /* IP_SUCCESS */) {
            a.pingOk = true; a.pingMs = (int)nf_rd32(reply + 8);
            nf_push_s(a.pingHist, a.pingHistN, NP_HIST, (short)(a.pingMs > 30000 ? 30000 : a.pingMs));
        } else { a.pingLost++; nf_push_s(a.pingHist, a.pingHistN, NP_HIST, -1); }
        done++;
    }
}

// ---------------------------------------------------------------- driver and its advanced settings (registry)
static const wchar_t* kNetClass = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";

static bool reg_str(HKEY k, const wchar_t* name, wchar_t* out, int cap) {
    out[0] = 0;
    DWORD type = 0, size = (DWORD)(cap - 1) * 2;
    if (RegQueryValueExW(k, name, 0, &type, (BYTE*)out, &size) != ERROR_SUCCESS) { out[0] = 0; return false; }
    if (type == REG_SZ || type == REG_EXPAND_SZ) { out[size / 2 < (DWORD)cap ? size / 2 : cap - 1] = 0; return out[0] != 0; }
    if (type == REG_DWORD && size == 4) { u32 v; mem_copy(&v, out, 4); WB w(out, cap); w.u(v); return true; }
    out[0] = 0; return false;
}
// "@%SystemRoot%\system32\drivers\x.sys,-100" or "@oem3.inf,%name%;Fallback" -> the text it stands for
static void indirect(wchar_t* s, int cap) {
    if (s[0] != '@') return;
    wchar_t t[128];
    if (A.loadIndirect && A.loadIndirect(s, t, 128, 0) >= 0 && t[0]) { wcopy(s, cap, t); return; }
    const wchar_t* semi = 0; for (const wchar_t* p = s; *p; p++) if (*p == ';') semi = p;
    if (semi) { wcopy(t, 128, semi + 1); wcopy(s, cap, t); } else s[0] = 0;
}
static void read_advanced(HKEY dev, NetAdapter& a) {
    a.advN = 0;
    HKEY params = 0;
    if (RegOpenKeyExW(dev, L"Ndi\\params", 0, KEY_READ, &params) != ERROR_SUCCESS) return;
    for (DWORD i = 0; i < 128 && a.advN < NADV_MAX; i++) {
        wchar_t kw[64]; DWORD kl = 64;
        if (RegEnumKeyExW(params, i, kw, &kl, 0, 0, 0, 0) != ERROR_SUCCESS) break;
        HKEY p = 0;
        if (RegOpenKeyExW(params, kw, 0, KEY_READ, &p) != ERROR_SUCCESS) continue;
        wchar_t desc[128], val[64], type[16], text[128];
        if (reg_str(p, L"ParamDesc", desc, 128)) indirect(desc, 128);
        if (desc[0]) {
            if (!reg_str(dev, kw, val, 64)) reg_str(p, L"Default", val, 64);
            reg_str(p, L"Type", type, 16);
            wcopy(text, 128, val);
            if (wstarts_ci(type, L"enum")) {
                HKEY e = 0;
                if (RegOpenKeyExW(p, L"enum", 0, KEY_READ, &e) == ERROR_SUCCESS) {
                    wchar_t t[128];
                    if (reg_str(e, val, t, 128)) { indirect(t, 128); if (t[0]) wcopy(text, 128, t); }
                    RegCloseKey(e);
                }
            }
            if (!text[0]) wcopy(text, 128, L"Not set");
            NetAdv& v = a.adv[a.advN++];
            wcopy(v.name, 40, desc); wcopy(v.value, 40, text);
        }
        RegCloseKey(p);
    }
    RegCloseKey(params);
    for (int i = 1; i < a.advN; i++)
        for (int j = i; j > 0 && nf_wcmp_ci(a.adv[j].name, a.adv[j - 1].name) < 0; j--) { NetAdv t = a.adv[j]; a.adv[j] = a.adv[j - 1]; a.adv[j - 1] = t; }
}
static void read_driver(NetAdapter& a) {
    a.drvTried = true; a.drvOk = false;
    if (!a.guidStr[0]) return;
    HKEY cls = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kNetClass, 0, KEY_READ | KEY_WOW64_64KEY, &cls) != ERROR_SUCCESS) return;
    for (DWORD i = 0; i < 512; i++) {
        wchar_t name[16]; DWORD nl = 16;
        LONG r = RegEnumKeyExW(cls, i, name, &nl, 0, 0, 0, 0);
        if (r != ERROR_SUCCESS) { if (r == 234 /* ERROR_MORE_DATA */) continue; break; }
        if (nl != 4) continue;   // 0000, 0001, ... ("Properties" isn't one)
        HKEY d = 0;
        if (RegOpenKeyExW(cls, name, 0, KEY_READ, &d) != ERROR_SUCCESS) continue;
        wchar_t id[48];
        if (reg_str(d, L"NetCfgInstanceId", id, 48) && nf_wcmp_ci(id, a.guidStr) == 0) {
            wchar_t date[24];
            reg_str(d, L"DriverDesc", a.drvDesc, 96);
            reg_str(d, L"DriverVersion", a.drvVersion, 32);
            if (reg_str(d, L"DriverDate", date, 24)) nf_driver_date(date, a.drvDate, 16);
            reg_str(d, L"ProviderName", a.drvProvider, 48);
            reg_str(d, L"MatchingDeviceId", a.deviceId, 80);
            a.drvOk = a.drvDesc[0] || a.drvVersion[0];
            read_advanced(d, a);
            RegCloseKey(d);
            break;
        }
        RegCloseKey(d);
    }
    RegCloseKey(cls);
}

// ---------------------------------------------------------------- worker
static DWORD WINAPI worker(void*) {
    load_apis();
    u64 tList = 0, tWifi = 0, tPing = 0, tNlm = 0;
    bool first = true;
    while (!W.stop) {
        u64 now = GetTickCount64();
        int lv = W.level;
        if (lv > 0) {
            bool all = __atomic_exchange_n(&W.refresh, 0, __ATOMIC_ACQ_REL) != 0 || first;
            NetInfo& c = W.cur;
            if (all || now >= tList) {
                bool ok = rebuild(); tList = now + 5000;
                if (!ok && first) { c.state = NS_FAILED; publish(); first = false; WaitForSingleObject(W.wake, 5000); continue; }
                if (all) tWifi = tNlm = tPing = 0;
            }
            for (int i = 0; i < c.n; i++) read_row(c.a[i], true, now);
            if (now >= tWifi) { read_wifi(c); tWifi = now + 2000; }
            if (first) { c.state = NS_OK; publish(); }   // show the list now; the network, driver and ping follow
            if (lv >= 2) {
                if (now >= tNlm) { read_nlm(c); tNlm = now + 5000; }
                for (int i = 0; i < c.n && !W.stop; i++) if (!c.a[i].drvTried) read_driver(c.a[i]);
                if (now >= tPing) { ping_gateways(c); tPing = now + (lv >= 3 ? 1000 : 3000); }   // level 3: the phone dashboard's jitter graph
            }
            c.state = NS_OK; publish();
            first = false;
            u64 spent = GetTickCount64() - now;
            WaitForSingleObject(W.wake, spent >= 990 ? 10 : (DWORD)(1000 - spent));
        } else {
            WaitForSingleObject(W.wake, 60000);
        }
    }
    if (A.nlm) rel(A.nlm);
    if (A.icmp && A.icmpClose) A.icmpClose(A.icmp);
    if (A.wlan && A.wClose) A.wClose(A.wlan, 0);
    if (A.com) A.coUninit();
    return 0;
}

void net_poll(int level) {
    LONG was = W.level; W.level = level;
    if (level > 0 && !W.started) {
        W.started = true;
        InitializeSRWLock(&W.lock);
        W.pub.state = NS_STARTING;
        W.wake = CreateEventW(0, FALSE, FALSE, 0);
        DWORD id = 0;
        W.thread = W.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
        if (!W.thread) { W.pub.state = NS_FAILED; W.pub.seq = 1; return; }
        SetThreadPriority(W.thread, THREAD_PRIORITY_BELOW_NORMAL);
    } else if (level > was && W.wake) SetEvent(W.wake);
}
bool net_get(NetInfo& out) {
    if (!W.started) return false;
    AcquireSRWLockExclusive(&W.lock);
    bool newer = W.pub.seq != out.seq;
    if (newer) out = W.pub;
    ReleaseSRWLockExclusive(&W.lock);
    return newer;
}
void net_refresh() {
    if (!W.started) return;
    __atomic_store_n(&W.refresh, 1, __ATOMIC_RELEASE);
    if (W.wake) SetEvent(W.wake);
}
void net_stop() {
    if (!W.started) return;
    W.stop = 1;
    if (W.wake) SetEvent(W.wake);
    if (W.thread) { WaitForSingleObject(W.thread, 3000); CloseHandle(W.thread); W.thread = 0; }
}
