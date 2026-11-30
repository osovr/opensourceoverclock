// System health readings through documented Windows interfaces, no driver: the event log (wevtapi.dll),
// Device Manager's device status (cfgmgr32.dll), the battery class driver, Windows Security Center
// (wscapi.dll and its product list), the registry keys Windows uses to mark a pending restart, and the
// power manager's processor clock limit. The slow ones run on one background thread.
#include "win.h"
#include "health.h"
#include "guard.h"
#include "healthparse.h"
#include "perfparse.h"

template <class F> static F fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }

// ---------------------------------------------------------------- event log
typedef HANDLE EVT_HANDLE;
typedef EVT_HANDLE (WINAPI *EvtQuery_t)(EVT_HANDLE, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL (WINAPI *EvtNext_t)(EVT_HANDLE, DWORD, EVT_HANDLE*, DWORD, DWORD, DWORD*);
typedef BOOL (WINAPI *EvtClose_t)(EVT_HANDLE);
typedef BOOL (WINAPI *EvtRender_t)(EVT_HANDLE, EVT_HANDLE, DWORD, DWORD, void*, DWORD*, DWORD*);
static struct { bool tried, ok; EvtQuery_t query; EvtNext_t next; EvtClose_t close; EvtRender_t render; } EV;
enum { EVT_QUERY_CHANNEL_PATH = 0x1, EVT_QUERY_REVERSE = 0x200, EVT_RENDER_XML = 1 };

struct EvSpec { int id; const wchar_t* channel; const wchar_t* filter; int days; };
static const EvSpec kEv[EV_COUNT] = {
    {EV_UNEXPECTED, L"System", L"Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=41", 30},
    {EV_BSOD, L"System", L"Provider[@Name='Microsoft-Windows-WER-SystemErrorReporting'] and EventID=1001", 30},
    {EV_WHEA_FATAL, L"System", L"Provider[@Name='Microsoft-Windows-WHEA-Logger'] and (Level=1 or Level=2)", 30},
    {EV_WHEA_CORR, L"System", L"Provider[@Name='Microsoft-Windows-WHEA-Logger'] and Level=3", 30},
    {EV_GPU_RESET, L"System", L"Provider[@Name='Display'] and EventID=4101", 30},
    {EV_DISK, L"System", L"((Provider[@Name='disk' or @Name='stornvme' or @Name='storahci' or @Name='iaStorAC' or @Name='iaStorAVC' or @Name='iaStorVD'] and (Level=1 or Level=2 or Level=3))"
                         L" or (Provider[@Name='Ntfs' or @Name='Microsoft-Windows-Ntfs'] and (Level=1 or Level=2)))", 30},
    {EV_SERVICE, L"System", L"Provider[@Name='Service Control Manager'] and (EventID=7031 or EventID=7034)", 30},
    {EV_UPDATE_FAIL, L"System", L"Provider[@Name='Microsoft-Windows-WindowsUpdateClient'] and EventID=20", 30},
    {EV_UPDATE_OK, L"System", L"Provider[@Name='Microsoft-Windows-WindowsUpdateClient'] and EventID=19", 90},
    {EV_APP_CRASH, L"Application", L"Provider[@Name='Application Error'] and EventID=1000", 7},
    {EV_APP_HANG, L"Application", L"Provider[@Name='Application Hang'] and EventID=1002", 7},
};

static SRWLOCK g_evLock;   // the health worker and the alerts worker both load it
static bool ev_load() {
    AcquireSRWLockExclusive(&g_evLock);
    if (EV.tried) { ReleaseSRWLockExclusive(&g_evLock); return EV.ok; }
    EV.tried = true;
    HMODULE m = sysdll(L"wevtapi.dll");
    EV.query = fn<EvtQuery_t>(m, "EvtQuery"); EV.next = fn<EvtNext_t>(m, "EvtNext");
    EV.close = fn<EvtClose_t>(m, "EvtClose"); EV.render = fn<EvtRender_t>(m, "EvtRender");
    EV.ok = EV.query && EV.next && EV.close && EV.render;
    ReleaseSRWLockExclusive(&g_evLock);
    return EV.ok;
}

// The short description of the newest event of a kind.
static void ev_describe(int id, const wchar_t* x, HEvent& out) {
    wchar_t t[160];
    if (hp_xml_attr(x, L"TimeCreated", L"SystemTime", t, 64)) hp_iso_sec(t, out.lastSec);
    WB w(out.detail, 96);
    switch (id) {
    case EV_UNEXPECTED: {
        u32 code = 0;
        if (hp_xml_data(x, L"BugcheckCode", t, 64) && hp_num_parse(t, code) && code) w.s(L"after a blue screen, stop code 0x").hex(code, 1);
        break; }
    case EV_BSOD: {
        u32 code = 0;
        if (hp_xml_data(x, L"param1", t, 160) && hp_num_parse(t, code)) {
            const wchar_t* n = hp_bugcheck_name(code);
            if (n) w.s(n).s(L" (0x").hex(code, 1).c(')'); else w.s(L"stop code 0x").hex(code, 1);
        }
        break; }
    case EV_WHEA_FATAL: case EV_WHEA_CORR: {
        int e = hp_xml_int(x, L"EventID"); const wchar_t* k = hp_whea_kind(e);
        if (k) w.s(L"from ").s(k); else if (e >= 0) w.s(L"event ").u((u64)e);
        break; }
    case EV_GPU_RESET:
        if (hp_xml_data(x, 0, t, 64) && t[0]) w.s(L"driver ").s(t);
        break;
    case EV_DISK: {
        wchar_t prov[48]; hp_xml_attr(x, L"Provider", L"Name", prov, 48);
        int e = hp_xml_int(x, L"EventID"); const wchar_t* k = hp_disk_event(prov, e);
        if (k) w.s(k); else w.s(prov).s(L" event ").u((u64)(e < 0 ? 0 : e));
        break; }
    case EV_SERVICE:
        if (hp_xml_data(x, L"param1", t, 96)) w.s(t);
        break;
    case EV_UPDATE_FAIL: case EV_UPDATE_OK:
        if (hp_xml_data(x, L"updateTitle", t, 160)) w.s(t);
        break;
    case EV_APP_CRASH: case EV_APP_HANG:
        if (hp_xml_data(x, L"AppName", t, 96) || hp_xml_data(x, 0, t, 96)) w.s(t);
        break;
    }
}

static void ev_query(const EvSpec& q, HealthInfo& h, wchar_t* xml, DWORD xmlChars) {
    HEvent& out = h.ev[q.id];
    mem_zero(&out, sizeof out);
    wchar_t qs[640]; WB w(qs, 640);
    w.s(L"*[System[").s(q.filter).s(L" and TimeCreated[timediff(@SystemTime) <= ").u((u64)q.days * 86400000ull).s(L"]]]");
    EVT_HANDLE rs = EV.query(0, q.channel, qs, EVT_QUERY_CHANNEL_PATH | EVT_QUERY_REVERSE);
    if (!rs) return;
    out.ok = true;
    struct { wchar_t name[64]; int n; } apps[24]; int appN = 0, rendered = 0;
    bool first = true;
    EVT_HANDLE ev[32]; DWORD got = 0;
    while (out.count < HE_MAX && EV.next(rs, 32, ev, 5000, 0, &got) && got) {
        for (DWORD i = 0; i < got; i++) {
            bool tally = q.id == EV_APP_CRASH && rendered < 200;
            if (first || tally) {
                DWORD used = 0, props = 0; xml[0] = 0;
                if (EV.render(0, ev[i], EVT_RENDER_XML, xmlChars * 2, xml, &used, &props)) {
                    xml[xmlChars - 1] = 0;
                    if (first) ev_describe(q.id, xml, out);
                    if (tally) {
                        wchar_t nm[64];
                        if ((hp_xml_data(xml, L"AppName", nm, 64) || hp_xml_data(xml, 0, nm, 64)) && nm[0]) {
                            int k = 0; while (k < appN && !weq(apps[k].name, nm)) k++;
                            if (k == appN && appN < 24) { wcopy(apps[appN].name, 64, nm); apps[appN].n = 0; appN++; }
                            if (k < appN) apps[k].n++;
                        }
                        rendered++;
                    }
                }
                first = false;
            }
            EV.close(ev[i]);
        }
        out.count += (int)got;
    }
    EV.close(rs);
    if (out.count > HE_MAX) out.count = HE_MAX;
    if (q.id == EV_APP_CRASH) {
        int best = -1; for (int k = 0; k < appN; k++) if (best < 0 || apps[k].n > apps[best].n) best = k;
        if (best >= 0) { wcopy(h.topApp, 64, apps[best].name); h.topAppN = apps[best].n; } else { h.topApp[0] = 0; h.topAppN = 0; }
    }
}

// Only the newest event of one kind (for alerts): no counting.
static bool ev_newest(const EvSpec& q, int days, HEvent& out) {
    mem_zero(&out, sizeof out);
    wchar_t qs[640]; WB w(qs, 640);
    w.s(L"*[System[").s(q.filter).s(L" and TimeCreated[timediff(@SystemTime) <= ").u((u64)days * 86400000ull).s(L"]]]");
    EVT_HANDLE rs = EV.query(0, q.channel, qs, EVT_QUERY_CHANNEL_PATH | EVT_QUERY_REVERSE);
    if (!rs) return false;
    out.ok = true;
    EVT_HANDLE ev = 0; DWORD got = 0;
    if (EV.next(rs, 1, &ev, 5000, 0, &got) && got) {
        const DWORD XN = 8192;
        wchar_t* xml = (wchar_t*)mem_alloc(XN * sizeof(wchar_t));
        DWORD used = 0, props = 0;
        if (xml && EV.render(0, ev, EVT_RENDER_XML, XN * 2, xml, &used, &props)) { xml[XN - 1] = 0; ev_describe(q.id, xml, out); out.count = 1; }
        if (xml) mem_free(xml);
        EV.close(ev);
    }
    EV.close(rs);
    return true;
}
bool health_newest_crash(int days, u64& sec, int& kind, wchar_t* detail, int cap) {
    sec = 0; kind = EV_UNEXPECTED; if (cap) detail[0] = 0;
    if (!ev_load()) return false;
    HEvent b, u;
    bool okB = ev_newest(kEv[EV_BSOD], days, b), okU = ev_newest(kEv[EV_UNEXPECTED], days, u);
    if (!okB && !okU) return false;
    // A blue screen restarts the PC (Kernel-Power 41 at start-up) and is reported a little later (WER 1001).
    bool useB = b.lastSec && (!u.lastSec || b.lastSec + 900 >= u.lastSec);
    const HEvent& e = useB ? b : u;
    sec = e.lastSec; kind = useB ? EV_BSOD : EV_UNEXPECTED; wcopy(detail, cap, e.detail);
    return true;
}

static void read_events(HealthInfo& h) {
    h.evOk = false;
    if (!ev_load()) return;
    const DWORD XN = 16384;
    wchar_t* xml = (wchar_t*)mem_alloc(XN * sizeof(wchar_t));
    if (!xml) return;
    for (int i = 0; i < EV_COUNT; i++) { ev_query(kEv[i], h, xml, XN); if (h.ev[i].ok) h.evOk = true; }
    mem_free(xml);
    h.nowSec = health_now_sec();
}

// ---------------------------------------------------------------- devices (cfgmgr32)
struct DevKey { GUID fmtid; DWORD pid; };
typedef DWORD (WINAPI *CmIdSize_t)(ULONG*, const wchar_t*, ULONG);
typedef DWORD (WINAPI *CmIdList_t)(const wchar_t*, wchar_t*, ULONG, ULONG);
typedef DWORD (WINAPI *CmLocate_t)(DWORD*, const wchar_t*, ULONG);
typedef DWORD (WINAPI *CmStatus_t)(ULONG*, ULONG*, DWORD, ULONG);
typedef DWORD (WINAPI *CmNodeProp_t)(DWORD, const DevKey*, ULONG*, BYTE*, ULONG*, ULONG);
typedef DWORD (WINAPI *CmIfSize_t)(ULONG*, const GUID*, const wchar_t*, ULONG);
typedef DWORD (WINAPI *CmIfList_t)(const GUID*, const wchar_t*, wchar_t*, ULONG, ULONG);
typedef DWORD (WINAPI *CmFirstLog_t)(usize*, DWORD, ULONG);
typedef DWORD (WINAPI *CmNextRes_t)(usize*, usize, ULONG, ULONG*, ULONG);
typedef DWORD (WINAPI *CmResSize_t)(ULONG*, usize, ULONG);
typedef DWORD (WINAPI *CmResData_t)(usize, void*, ULONG, ULONG);
typedef DWORD (WINAPI *CmFree_t)(usize);
static struct { CmFirstLog_t firstLog; CmNextRes_t nextRes; CmResSize_t resSize; CmResData_t resData; CmFree_t freeRes, freeLog; bool resOk; } CMR;
static struct { bool tried, ok; CmIdSize_t idSize; CmIdList_t idList; CmLocate_t locate; CmStatus_t status; CmNodeProp_t prop; CmIfSize_t ifSize; CmIfList_t ifList; } CM;
enum : u32 { CM_FILTER_PRESENT = 0x100, DN_HAS_PROBLEM_ = 0x400, DN_NO_SHOW_IN_DM_ = 0x40000000, PROB_DISABLED = 22, DEVPROP_STRING_ = 0x12 };
static const DevKey kFriendly = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 14};
static const DevKey kDesc     = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 2};
static const DevKey kClass    = {{0xA45C254E, 0xDF1C, 0x4EFD, {0x80, 0x20, 0x67, 0xD1, 0x46, 0xA8, 0x50, 0xE0}}, 9};
static const GUID kBatteryIf  = {0x72631E54, 0x78A4, 0x11D0, {0xBC, 0xF7, 0x00, 0xAA, 0x00, 0xB7, 0xB3, 0x2A}};

static bool cm_load() {
    if (CM.tried) return CM.ok;
    CM.tried = true;
    HMODULE m = sysdll(L"cfgmgr32.dll");
    CM.idSize = fn<CmIdSize_t>(m, "CM_Get_Device_ID_List_SizeW"); CM.idList = fn<CmIdList_t>(m, "CM_Get_Device_ID_ListW");
    CM.locate = fn<CmLocate_t>(m, "CM_Locate_DevNodeW"); CM.status = fn<CmStatus_t>(m, "CM_Get_DevNode_Status");
    CM.prop = fn<CmNodeProp_t>(m, "CM_Get_DevNode_PropertyW");
    CM.ifSize = fn<CmIfSize_t>(m, "CM_Get_Device_Interface_List_SizeW"); CM.ifList = fn<CmIfList_t>(m, "CM_Get_Device_Interface_ListW");
    CMR.firstLog = fn<CmFirstLog_t>(m, "CM_Get_First_Log_Conf"); CMR.nextRes = fn<CmNextRes_t>(m, "CM_Get_Next_Res_Des");
    CMR.resSize = fn<CmResSize_t>(m, "CM_Get_Res_Des_Data_Size"); CMR.resData = fn<CmResData_t>(m, "CM_Get_Res_Des_Data");
    CMR.freeRes = fn<CmFree_t>(m, "CM_Free_Res_Des_Handle"); CMR.freeLog = fn<CmFree_t>(m, "CM_Free_Log_Conf_Handle");
    CMR.resOk = CMR.firstLog && CMR.nextRes && CMR.resSize && CMR.resData && CMR.freeRes && CMR.freeLog;
    CM.ok = CM.idSize && CM.idList && CM.locate && CM.status && CM.prop && CM.ifSize && CM.ifList;
    return CM.ok;
}
static bool node_str(DWORD dn, const DevKey& k, wchar_t* out, int cap) {
    ULONG type = 0, sz = (ULONG)(cap * 2); out[0] = 0;
    if (CM.prop(dn, &k, &type, (BYTE*)out, &sz, 0) != 0 || type != DEVPROP_STRING_) { out[0] = 0; return false; }
    out[cap - 1] = 0; return out[0] != 0;
}
// The biggest memory range Windows assigned to a device (its biggest BAR), 0 if it can't be read.
static u64 dev_largest_mem(DWORD dn) {
    if (!CMR.resOk) return 0;
    usize lc = 0; u64 best = 0;
    if (CMR.firstLog(&lc, dn, 2 /* ALLOC_LOG_CONF */) != 0) return 0;
    usize rd = 0; ULONG rid = 0;
    if (CMR.nextRes(&rd, lc, 1 /* ResType_Mem */, &rid, 0) == 0) {
        for (int guard = 0; guard < 64 && rd; guard++) {
            ULONG sz = 0; u8 buf[512];
            if (CMR.resSize(&sz, rd, 0) == 0 && sz >= 32 && sz <= sizeof buf && CMR.resData(rd, buf, sz, 0) == 0) { u64 b = 0; if (pk_mem_res_bytes(buf, sz, b) && b > best) best = b; }
            usize nx = 0; DWORD r = CMR.nextRes(&nx, rd, 1, &rid, 0);
            CMR.freeRes(rd); rd = r == 0 ? nx : 0;
        }
        if (rd) CMR.freeRes(rd);
    }
    CMR.freeLog(lc);
    return best;
}
static u32 hex4(const wchar_t* s) { u32 v = 0; for (int i = 0; i < 4; i++) { wchar_t c = s[i]; u32 d = c >= '0' && c <= '9' ? (u32)(c - '0') : c >= 'A' && c <= 'F' ? (u32)(c - 'A' + 10) : c >= 'a' && c <= 'f' ? (u32)(c - 'a' + 10) : 99; if (d > 15) return 0; v = v * 16 + d; } return v; }
static void read_devices(HealthInfo& h) {
    h.devN = h.devProblems = h.devDisabled = h.devHidden = h.devTotal = 0; h.gpuBarN = 0;
    if (!cm_load()) return;
    ULONG len = 0;
    if (CM.idSize(&len, 0, CM_FILTER_PRESENT) != 0 || len < 2 || len > 4 * 1024 * 1024) return;
    wchar_t* list = (wchar_t*)mem_alloc((usize)len * 2 + 4);
    if (!list) return;
    if (CM.idList(0, list, len, CM_FILTER_PRESENT) == 0) {
        for (wchar_t* id = list; *id && id < list + len; id += wlen(id) + 1) {
            h.devTotal++;
            DWORD dn = 0; ULONG st = 0, prob = 0;
            if (CM.locate(&dn, id, 0) != 0 || CM.status(&st, &prob, dn, 0) != 0) continue;
            if (h.gpuBarN < 4 && wstarts_ci(id, L"PCI\\VEN_") && !(st & DN_HAS_PROBLEM_)) {   // a display adapter: how big is its window?
                wchar_t cls[32]; const wchar_t* dv = wfind_ci(id, L"&DEV_");
                if (dv && node_str(dn, kClass, cls, 32) && wstarts_ci(cls, L"Display")) {
                    u64 bytes = dev_largest_mem(dn);
                    if (bytes) { HGpuBar& g = h.gpuBar[h.gpuBarN++]; g.ven = hex4(id + 8); g.dev = hex4(dv + 5); g.bytes = bytes; }
                }
            }
            if (!(st & DN_HAS_PROBLEM_) || !prob) continue;
            if (st & DN_NO_SHOW_IN_DM_) { h.devHidden++; continue; }   // not listed in Device Manager either
            if (prob == PROB_DISABLED) { h.devDisabled++; continue; }
            h.devProblems++;
            if (h.devN >= 16) continue;
            HDevice& d = h.dev[h.devN++];
            if (!node_str(dn, kFriendly, d.name, 80) && !node_str(dn, kDesc, d.name, 80)) wcopy(d.name, 80, id);
            node_str(dn, kClass, d.cls, 32);
            d.code = (int)prob;
        }
    }
    mem_free(list);
}

// ---------------------------------------------------------------- battery
enum : DWORD { IOCTL_BATTERY_QUERY_TAG = 0x00294040, IOCTL_BATTERY_QUERY_INFORMATION = 0x00294044, IOCTL_BATTERY_QUERY_STATUS = 0x0029404C };
enum { BQ_INFO = 0, BQ_TEMPERATURE = 2, BQ_DEVICE_NAME = 4, BQ_MFG_DATE = 5, BQ_MFG_NAME = 6, BQ_SERIAL = 8 };
static bool bat_query(HANDLE hb, u32 tag, u32 level, void* out, DWORD n, DWORD* got) {
    u32 q[3] = {tag, level, 0};
    mem_zero(out, n); *got = 0;
    return DeviceIoControl(hb, IOCTL_BATTERY_QUERY_INFORMATION, q, sizeof q, out, n, got, 0) != 0;
}
static void read_battery(HBattery& b) {
    mem_zero(&b, sizeof b); b.cycles = -1;
    if (!cm_load()) return;
    ULONG len = 0;
    if (CM.ifSize(&len, &kBatteryIf, 0, 0) != 0 || len < 2 || len > 65536) return;
    wchar_t* list = (wchar_t*)mem_alloc((usize)len * 2 + 4);
    if (!list) return;
    if (CM.ifList(&kBatteryIf, 0, list, len, 0) == 0) {
        int seen = 0;
        for (wchar_t* p = list; *p && p < list + len && seen < 4; p += wlen(p) + 1, seen++) {
            HANDLE hb = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
            if (hb == INVALID_HANDLE_VALUE) continue;
            DWORD wait = 0, got = 0; u32 tag = 0;
            if (!DeviceIoControl(hb, IOCTL_BATTERY_QUERY_TAG, &wait, sizeof wait, &tag, sizeof tag, &got, 0) || !tag) { CloseHandle(hb); continue; }
            u8 buf[256]; HpBatInfo bi;
            if (!bat_query(hb, tag, BQ_INFO, buf, 36, &got) || !hp_battery_info(buf, got, bi) || !(bi.caps & 0x80000000u)) { CloseHandle(hb); continue; }
            bool firstOne = b.count == 0;
            b.count++;
            if (bi.caps & 0x40000000u) b.relative = true;
            if (bi.design && bi.design != 0xFFFFFFFFu) b.designMWh += bi.design;
            if (bi.full && bi.full != 0xFFFFFFFFu) b.fullMWh += bi.full;
            if (firstOne) {
                hp_chemistry(bi.chem, b.chem, 24);
                if (bi.cycles && bi.cycles != 0xFFFFFFFFu) b.cycles = (int)bi.cycles;
                if (bat_query(hb, tag, BQ_DEVICE_NAME, buf, sizeof buf - 2, &got)) { ((wchar_t*)buf)[got / 2 < 127 ? got / 2 : 127] = 0; wcopy(b.name, 48, (wchar_t*)buf); wtrim(b.name); }
                if (bat_query(hb, tag, BQ_MFG_NAME, buf, sizeof buf - 2, &got)) { ((wchar_t*)buf)[got / 2 < 127 ? got / 2 : 127] = 0; wcopy(b.maker, 48, (wchar_t*)buf); wtrim(b.maker); }
                if (bat_query(hb, tag, BQ_SERIAL, buf, sizeof buf - 2, &got)) { ((wchar_t*)buf)[got / 2 < 127 ? got / 2 : 127] = 0; wcopy(b.serial, 32, (wchar_t*)buf); wtrim(b.serial); }
                if (bat_query(hb, tag, BQ_MFG_DATE, buf, 4, &got) && got >= 4) {
                    int d = buf[0], m = buf[1], y = buf[2] | (buf[3] << 8);
                    if (y >= 1990 && y <= 2100 && m >= 1 && m <= 12 && d >= 1 && d <= 31) { b.mfgYear = y; b.mfgMonth = m; b.mfgDay = d; }
                }
                if (bat_query(hb, tag, BQ_TEMPERATURE, buf, 4, &got) && got >= 4) {
                    u32 k10 = hp_rd32(buf);                                  // tenths of a kelvin
                    if (k10 > 2732 && k10 < 2732 + 1000) { b.tempOk = true; b.tempC10 = (int)k10 - 2732; }
                }
            }
            u32 ws[5] = {tag, 0, 0, 0, 0}; u8 st[16]; mem_zero(st, sizeof st); HpBatStatus bs;
            if (DeviceIoControl(hb, IOCTL_BATTERY_QUERY_STATUS, ws, sizeof ws, st, sizeof st, &got, 0) && hp_battery_status(st, got, bs)) {
                if (bs.capacity != 0xFFFFFFFFu) b.nowMWh += bs.capacity;
                b.powerState |= bs.state;
                if ((u32)bs.rate != 0x80000000u) { b.rateOk = true; b.rateMW += bs.rate; }
                if (firstOne && bs.voltage != 0xFFFFFFFFu && bs.voltage) { b.voltOk = true; b.voltMV = bs.voltage; }
            }
            CloseHandle(hb);
        }
    }
    mem_free(list);
}

// ---------------------------------------------------------------- Windows Security Center
typedef HRESULT (WINAPI *WscHealth_t)(DWORD, int*);
typedef HRESULT (WINAPI *CoInit_t)(void*, DWORD);
typedef void    (WINAPI *CoUninit_t)(void);
typedef HRESULT (WINAPI *CoCreate_t)(const GUID*, void*, DWORD, const GUID*, void**);
typedef void    (WINAPI *SysFree_t)(WCHAR*);
static struct { bool tried; WscHealth_t health; CoInit_t init; CoUninit_t uninit; CoCreate_t create; SysFree_t sysFree; bool com; } SC;
static const GUID kClsidProductList = {0x17072F7B, 0x9ABE, 0x4A74, {0xA2, 0x61, 0x1E, 0xB7, 0x6B, 0x55, 0x10, 0x7A}};
static const GUID kIidProductList   = {0x722A338C, 0x6E8E, 0x4E72, {0xAC, 0x27, 0x14, 0x17, 0xFB, 0x0C, 0x81, 0xC2}};
template <class F> static F vfn(void* obj, int idx) { return (F)(*(void***)obj)[idx]; }
static void rel(void* o) { if (o) vfn<ULONG (WINAPI*)(void*)>(o, 2)(o); }

static void sc_load() {
    if (SC.tried) return;
    SC.tried = true;
    SC.health = fn<WscHealth_t>(sysdll(L"wscapi.dll"), "WscGetSecurityProviderHealth");
    HMODULE ole = sysdll(L"ole32.dll"), aut = sysdll(L"oleaut32.dll");
    SC.init = fn<CoInit_t>(ole, "CoInitializeEx"); SC.uninit = fn<CoUninit_t>(ole, "CoUninitialize");
    SC.create = fn<CoCreate_t>(ole, "CoCreateInstance"); SC.sysFree = fn<SysFree_t>(aut, "SysFreeString");
    if (SC.init && SC.uninit && SC.create && SC.sysFree) SC.com = SC.init(0, 2 /* COINIT_APARTMENTTHREADED */) >= 0;
}
// IWSCProductList (IDispatch + Initialize 7, get_Count 8, get_Item 9); IWscProduct (get_ProductName 7,
// get_ProductState 8, get_SignatureStatus 9).
static int sc_products(DWORD provider, HProduct* out, int max, bool sig) {
    if (!SC.com) return 0;
    void* list = 0;
    if (SC.create(&kClsidProductList, 0, 1 /* CLSCTX_INPROC_SERVER */, &kIidProductList, &list) < 0 || !list) return 0;
    int n = 0;
    if (vfn<HRESULT (WINAPI*)(void*, ULONG)>(list, 7)(list, provider) >= 0) {
        LONG cnt = 0;
        if (vfn<HRESULT (WINAPI*)(void*, LONG*)>(list, 8)(list, &cnt) >= 0)
            for (LONG i = 0; i < cnt && n < max; i++) {
                void* prod = 0;
                if (vfn<HRESULT (WINAPI*)(void*, ULONG, void**)>(list, 9)(list, (ULONG)i, &prod) < 0 || !prod) continue;
                HProduct& p = out[n]; mem_zero(&p, sizeof p); p.state = -1; p.sig = -1;
                WCHAR* name = 0;
                if (vfn<HRESULT (WINAPI*)(void*, WCHAR**)>(prod, 7)(prod, &name) >= 0 && name) { wcopy(p.name, 64, name); SC.sysFree(name); }
                int v = 0;
                if (vfn<HRESULT (WINAPI*)(void*, int*)>(prod, 8)(prod, &v) >= 0) p.state = v;
                if (sig && vfn<HRESULT (WINAPI*)(void*, int*)>(prod, 9)(prod, &v) >= 0) p.sig = v;
                rel(prod);
                if (p.name[0]) n++;
            }
    }
    rel(list);
    return n;
}
static void read_security(HSecurity& s) {
    mem_zero(&s, sizeof s); s.fw = s.av = s.au = s.uac = -1;
    sc_load();
    if (SC.health) {
        int v = 0;
        if (SC.health(0x1, &v) >= 0) { s.fw = v; s.ok = true; }
        if (SC.health(0x4, &v) >= 0) { s.av = v; s.ok = true; }
        if (SC.health(0x2, &v) >= 0) s.au = v;
        if (SC.health(0x20, &v) >= 0) s.uac = v;
    }
    s.avN = sc_products(0x4, s.avp, 4, true);
    s.fwN = sc_products(0x1, s.fwp, 4, false);
}

// ---------------------------------------------------------------- pending restart
static bool key_exists(const wchar_t* path) {
    HKEY k = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, path, 0, KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k); return true;
}
static void read_restart(HealthInfo& h) {
    h.rebootUpdates = key_exists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Component Based Servicing\\RebootPending") ||
                      key_exists(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\WindowsUpdate\\Auto Update\\RebootRequired");
    h.rebootFiles = false;
    HKEY k = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Session Manager", 0, KEY_READ | KEY_WOW64_64KEY, &k) == ERROR_SUCCESS) {
        DWORD type = 0, size = 0;
        if (RegQueryValueExW(k, L"PendingFileRenameOperations", 0, &type, 0, &size) == ERROR_SUCCESS && size > 4) h.rebootFiles = true;
        RegCloseKey(k);
    }
}

// ---------------------------------------------------------------- worker
static struct {
    SRWLOCK lock; HealthInfo pub;
    HANDLE thread, wake;
    volatile LONG stop, want, refresh;
    bool started;
    HealthInfo cur;
} W;

static void publish() {
    AcquireSRWLockExclusive(&W.lock);
    u64 seq = W.pub.seq + 1;
    W.pub = W.cur; W.pub.seq = seq;
    ReleaseSRWLockExclusive(&W.lock);
}

// Monitors: current refresh rate and the most the same resolution offers.
static void read_displays(HealthInfo& h) {
    h.dispN = 0;
    static u8 dd[840], dm[220];
    for (DWORD i = 0; i < 16 && h.dispN < 6; i++) {
        mem_zero(dd, sizeof dd); *(DWORD*)dd = 840;
        if (!EnumDisplayDevicesW(0, i, dd, 0)) break;
        DWORD flags = *(DWORD*)(dd + 324);
        if (!(flags & 1) || (flags & 8)) continue;          // attached to the desktop, not a mirroring driver
        const wchar_t* dev = (const wchar_t*)(dd + 4);
        mem_zero(dm, sizeof dm); *(WORD*)(dm + 68) = 220;
        if (!EnumDisplaySettingsW(dev, 0xFFFFFFFFu, dm)) continue;
        int bpp = (int)*(DWORD*)(dm + 168), w = (int)*(DWORD*)(dm + 172), hh = (int)*(DWORD*)(dm + 176), cur = (int)*(DWORD*)(dm + 184), mx = cur;
        for (DWORD m = 0; m < 2000; m++) {
            mem_zero(dm, sizeof dm); *(WORD*)(dm + 68) = 220;
            if (!EnumDisplaySettingsW(dev, m, dm)) break;
            int f = (int)*(DWORD*)(dm + 184);
            if ((int)*(DWORD*)(dm + 172) == w && (int)*(DWORD*)(dm + 176) == hh && (int)*(DWORD*)(dm + 168) == bpp && f > mx && f < 1000) mx = f;
        }
        if (cur <= 1) continue;                              // 0 and 1 mean "the hardware default"
        HDisplay& d = h.disp[h.dispN++];
        wcopy(d.name, 24, dev + (wstarts_ci(dev, L"\\\\.\\") ? 4 : 0)); d.w = w; d.h = hh; d.curHz = cur; d.maxHz = mx; d.primary = (flags & 4) != 0;
    }
}
static DWORD WINAPI worker(void*) {
    sc_load();   // COM on this thread for its whole life
    u64 tBat = 0, tDev = 0, tSec = 0, tEv = 0;
    bool firstPass = true;
    while (!W.stop) {
        u64 now = GetTickCount64();
        if (W.want) {
            bool all = __atomic_exchange_n(&W.refresh, 0, __ATOMIC_ACQ_REL) != 0 || firstPass;
            bool changed = false;
            if (all || now >= tBat) { read_battery(W.cur.bat); tBat = now + 10000; changed = true; }
            if (all || now >= tDev) { read_devices(W.cur); read_displays(W.cur); tDev = now + 30000; changed = true; }
            if (all || now >= tSec) { read_security(W.cur.sec); read_restart(W.cur); tSec = now + 60000; changed = true; }
            if (all || now >= tEv) { read_events(W.cur); tEv = now + 300000; changed = true; }
            if (all) W.cur.readTick = GetTickCount64();
            if (changed) { W.cur.state = HS_OK; publish(); }
            firstPass = false;
            WaitForSingleObject(W.wake, 1000);
        } else {
            WaitForSingleObject(W.wake, 60000);
            // shown again after a while: battery and devices at once, the rest on their own timers
            u64 t = GetTickCount64(); if (tBat > t) tBat = t; if (tDev > t) tDev = t;
        }
    }
    if (SC.com) SC.uninit();
    return 0;
}

void health_poll(bool want) {
    LONG was = W.want; W.want = want ? 1 : 0;
    if (want && !W.started) {
        W.started = true;
        InitializeSRWLock(&W.lock);
        W.pub.state = HS_STARTING;
        W.wake = CreateEventW(0, FALSE, FALSE, 0);
        DWORD id = 0;
        W.thread = W.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
        if (!W.thread) { W.pub.state = HS_FAILED; W.pub.seq = 1; return; }
        SetThreadPriority(W.thread, THREAD_PRIORITY_BELOW_NORMAL);
    } else if (want && !was && W.wake) SetEvent(W.wake);
}
bool health_get(HealthInfo& out) {
    if (!W.started) return false;
    AcquireSRWLockExclusive(&W.lock);
    bool newer = W.pub.seq != out.seq;
    if (newer) out = W.pub;
    ReleaseSRWLockExclusive(&W.lock);
    return newer;
}
void health_refresh() {
    if (!W.started) return;
    __atomic_store_n(&W.refresh, 1, __ATOMIC_RELEASE);
    if (W.wake) SetEvent(W.wake);
}
void health_stop() {
    if (!W.started) return;
    W.stop = 1;
    if (W.wake) SetEvent(W.wake);
    if (W.thread) { WaitForSingleObject(W.thread, 3000); CloseHandle(W.thread); W.thread = 0; }
}

// ---------------------------------------------------------------- quick reads for the UI thread
bool health_battery_live(HBattery& b) { read_battery(b); return b.count > 0; }
typedef LONG (WINAPI *CallNtPower_t)(int, void*, ULONG, void*, ULONG);
bool health_cpu_limit(int& pct) {
    static CallNtPower_t call; static bool tried;
    if (!tried) { tried = true; call = fn<CallNtPower_t>(sysdll(L"powrprof.dll"), "CallNtPowerInformation"); }
    if (!call) return false;
    // PROCESSOR_POWER_INFORMATION: Number, MaxMhz, CurrentMhz, MhzLimit, MaxIdleState, CurrentIdleState
    static u32 buf[256 * 6];
    mem_zero(buf, sizeof buf);
    if (call(11 /* ProcessorInformation */, 0, 0, buf, sizeof buf) != 0) return false;
    int lowest = 1000; bool any = false;
    for (int i = 0; i < 256; i++) {
        u32 mx = buf[i * 6 + 1], lim = buf[i * 6 + 3];
        if (!mx || !lim) continue;
        int p = (int)((u64)lim * 100 / mx);
        if (p < lowest) lowest = p;
        any = true;
    }
    if (!any) return false;
    pct = lowest > 100 ? 100 : lowest;
    return true;
}
u64 health_now_sec() {
    u64 ft = 0; GetSystemTimeAsFileTime(&ft);
    return ft / 10000000ull;
}

// ---------------------------------------------------------------- Safe-Mode Guard scan
static struct { volatile LONG state; GuardScan res; u64 since; HANDLE thread; } GS;   // state: 0 idle, 1 running, 2 done, 3 handed over

static void guard_fill(int kind, const wchar_t* x, GuardEvent& g) {
    wchar_t t[160]; u32 v = 0;
    if (hp_xml_attr(x, L"TimeCreated", L"SystemTime", t, 64)) hp_iso_sec(t, g.sec);
    switch (kind) {
    case GE_WHEA_FATAL: case GE_WHEA_CORR: {
        g.wheaId = hp_xml_int(x, L"EventID"); if (g.wheaId < 0) g.wheaId = 0;
        if (hp_xml_data(x, L"ApicId", t, 40) && hp_num_parse(t, v)) g.apic = (int)v;
        if (hp_xml_data(x, L"MciStat", t, 40) && guard_num64(t, g.mci)) g.haveMci = true;
        if (hp_xml_data(x, L"MCABank", t, 40) && t[0]) { if (t[0] < '0' || t[0] > '9') wcopy(g.bank, 40, t); }
        break; }
    case GE_BSOD:
        if (hp_xml_data(x, L"param1", t, 160) && hp_num_parse(t, v)) g.bugcheck = v;
        break;
    case GE_KERNEL41:
        if (hp_xml_data(x, L"BugcheckCode", t, 64) && hp_num_parse(t, v)) g.bugcheck = v;
        break;
    case GE_TDR:
        if (hp_xml_data(x, 0, t, 40)) wcopy(g.driver, 40, t);
        break;
    }
}
static DWORD WINAPI guard_scan_thread(void*) {
    GuardScan& r = GS.res; mem_zero(&r, sizeof r);
    if (ev_load()) {
        const DWORD XN = 16384;
        wchar_t* xml = (wchar_t*)mem_alloc(XN * sizeof(wchar_t));
        u64 now = health_now_sec();
        u64 span = GS.since && GS.since < now ? now - GS.since + 60 : 3 * 86400; if (span > 7 * 86400) span = 7 * 86400;
        static const int map[GE_KINDS] = {0, EV_UNEXPECTED, EV_BSOD, EV_WHEA_FATAL, EV_WHEA_CORR, EV_GPU_RESET};
        for (int k = GE_KERNEL41; k < GE_KINDS && xml; k++) {
            const EvSpec& q = kEv[map[k]];
            wchar_t qs[640]; WB w(qs, 640);
            w.s(L"*[System[").s(q.filter).s(L" and TimeCreated[timediff(@SystemTime) <= ").u(span * 1000ull).s(L"]]]");
            EVT_HANDLE rs = EV.query(0, q.channel, qs, EVT_QUERY_CHANNEL_PATH | EVT_QUERY_REVERSE);
            if (!rs) continue;
            GuardEvent g; mem_zero(&g, sizeof g); g.kind = k; g.apic = -1;
            EVT_HANDLE ev[16]; DWORD got = 0; bool first = true;
            while (g.count < 60 && EV.next(rs, 16, ev, 5000, 0, &got) && got) {
                for (DWORD i = 0; i < got; i++) {
                    if (first) {
                        DWORD used = 0, props = 0; xml[0] = 0;
                        if (EV.render(0, ev[i], EVT_RENDER_XML, XN * 2, xml, &used, &props)) { xml[XN - 1] = 0; guard_fill(k, xml, g); }
                        first = false;
                    }
                    EV.close(ev[i]);
                }
                g.count += (int)got;
            }
            EV.close(rs);
            if (g.count > 0) r.ev[r.n++] = g;
        }
        if (xml) mem_free(xml);
    }
    r.done = true;
    __atomic_store_n(&GS.state, 2, __ATOMIC_RELEASE);
    return 0;
}
void health_guard_scan_start(u64 sinceSec) {
    if (__atomic_load_n(&GS.state, __ATOMIC_ACQUIRE) == 1) return;
    if (GS.thread) { CloseHandle(GS.thread); GS.thread = 0; }
    GS.since = sinceSec; __atomic_store_n(&GS.state, 1, __ATOMIC_RELEASE);
    DWORD id = 0; GS.thread = CreateThread(0, 0, guard_scan_thread, 0, 0, &id);
    if (!GS.thread) { mem_zero(&GS.res, sizeof GS.res); GS.res.done = true; __atomic_store_n(&GS.state, 2, __ATOMIC_RELEASE); }
}
bool health_guard_scan_get(GuardScan& out) {
    if (__atomic_load_n(&GS.state, __ATOMIC_ACQUIRE) != 2) return false;
    out = GS.res; __atomic_store_n(&GS.state, 3, __ATOMIC_RELEASE);
    return true;
}
