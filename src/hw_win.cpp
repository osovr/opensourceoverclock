// Windows hardware collectors (driver-free).
#include "win.h"
#include "hw.h"
#include "emiparse.h"
#include "gpuvendor.h"

template <class F> static F load_fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sys_dll(const wchar_t* name) { return LoadLibraryExW(name, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }

// ---------------- registry helpers ----------------
static bool reg_str(HKEY root, const wchar_t* path, const wchar_t* name, wchar_t* out, int cap) {
    out[0] = 0; HKEY k;
    if (RegOpenKeyExW(root, path, 0, KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return false;
    DWORD type = 0, bytes = (DWORD)((cap - 1) * 2);
    LONG r = RegQueryValueExW(k, name, 0, &type, (BYTE*)out, &bytes);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) { out[0] = 0; return false; }
    out[bytes / 2 < (DWORD)cap ? bytes / 2 : cap - 1] = 0;
    wtrim(out);
    return true;
}
static bool reg_num(HKEY root, const wchar_t* path, const wchar_t* name, u64* out) {
    HKEY k;
    if (RegOpenKeyExW(root, path, 0, KEY_READ | KEY_WOW64_64KEY, &k) != ERROR_SUCCESS) return false;
    BYTE buf[8] = {0}; DWORD type = 0, bytes = 8;
    LONG r = RegQueryValueExW(k, name, 0, &type, buf, &bytes);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS) return false;
    u64 v = 0; for (DWORD i = 0; i < bytes && i < 8; i++) v |= (u64)buf[i] << (8 * i);
    if (type == REG_DWORD || type == REG_QWORD || type == REG_BINARY) { *out = v; return true; }
    return false;
}

// ---------------- CPU ----------------
static void cpuid(u32 leaf, u32 sub, u32 r[4]) {
    __asm__ volatile("cpuid" : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3]) : "a"(leaf), "c"(sub));
}

static int popcount64(u64 v) { int n = 0; while (v) { v &= v - 1; n++; } return n; }

void cpu_collect(CpuInfo& c) {
    mem_zero(&c, sizeof c);
    u32 r[4];
    cpuid(0, 0, r);
    u32 maxLeaf = r[0];
    char v[13]; *(u32*)(v) = r[1]; *(u32*)(v + 4) = r[3]; *(u32*)(v + 8) = r[2]; v[12] = 0;
    acopy(c.vendor, 16, v);
    c.isIntel = weq(c.vendor, L"GenuineIntel");
    c.isAmd = weq(c.vendor, L"AuthenticAMD");

    cpuid(1, 0, r);
    u32 eax1 = r[0], ecx1 = r[2], edx1 = r[3];
    u32 fam = (eax1 >> 8) & 0xF, mod = (eax1 >> 4) & 0xF;
    c.stepping = eax1 & 0xF;
    c.family = fam == 0xF ? fam + ((eax1 >> 20) & 0xFF) : fam;
    c.model = (fam == 6 || fam == 0xF) ? (((eax1 >> 16) & 0xF) << 4) + mod : mod;

    cpuid(0x80000000, 0, r);
    u32 maxExt = r[0];
    if (maxExt >= 0x80000004) {
        char b[49];
        for (u32 i = 0; i < 3; i++) { cpuid(0x80000002 + i, 0, r); for (int k = 0; k < 4; k++) *(u32*)(b + i * 16 + k * 4) = r[k]; }
        b[48] = 0;
        acopy(c.brand, 80, b);
        cpu_clean_brand(c.brand);
    }
    u32 ebx7 = 0, edx7 = 0, eax7_1 = 0;
    if (maxLeaf >= 7) { cpuid(7, 0, r); ebx7 = r[1]; edx7 = r[3]; cpuid(7, 1, r); eax7_1 = r[0]; }
    u32 ecxE = 0, edxE = 0;
    if (maxExt >= 0x80000001) { cpuid(0x80000001, 0, r); ecxE = r[2]; edxE = r[3]; }

    WB f(c.features, 200);
    auto add = [&](bool on, const wchar_t* name) { if (!on) return; if (f.n) f.s(L", "); f.s(name); };
    add(edxE & (1u << 29), L"x86-64");
    add(edx1 & (1u << 26), L"SSE2");
    add(ecx1 & (1u << 20), L"SSE4.2");
    add(ecx1 & (1u << 28), L"AVX");
    add(ebx7 & (1u << 5),  L"AVX2");
    add(ebx7 & (1u << 16), L"AVX-512");
    add(eax7_1 & (1u << 4), L"AVX-VNNI");
    add(ecx1 & (1u << 12), L"FMA3");
    add(ecx1 & (1u << 25), L"AES");
    add(ebx7 & (1u << 29), L"SHA");
    add(ebx7 & (1u << 8),  L"BMI2");
    add(ecx1 & (1u << 5),  L"VT-x");
    add(ecxE & (1u << 2),  L"AMD-V");

    if (c.isIntel && maxLeaf >= 0x16) { cpuid(0x16, 0, r); c.baseMHz = r[0] & 0xFFFF; c.maxMHz = r[1] & 0xFFFF; }
    if (!c.baseMHz) {
        u64 mhz = 0;
        if (reg_num(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"~MHz", &mhz)) c.baseMHz = (u32)mhz;
    }
    (void)edx7;

    // topology: cores, efficiency classes, caches
    for (int i = 0; i < MAX_LP; i++) c.lpToCore[i] = -1;
    DWORD len = 0;
    GetLogicalProcessorInformationEx(RelationAll, 0, &len);
    unsigned char* buf = len ? (unsigned char*)mem_alloc(len) : 0;
    if (buf && GetLogicalProcessorInformationEx(RelationAll, (SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*)buf, &len)) {
        int maxEff = 0, minEff = 255;
        for (DWORD off = 0; off < len;) {   // pass 1: cores
            auto* e = (SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*)(buf + off);
            if (!e->Size) break;
            if (e->Relationship == RelationProcessorCore && c.coreCount < MAX_CORES) {
                CoreInfo& core = c.core[c.coreCount];
                core.effClass = e->Processor.EfficiencyClass;
                int gc = e->Processor.GroupCount ? e->Processor.GroupCount : 1;
                for (int g = 0; g < gc; g++) {
                    const GROUP_AFFINITY& ga = e->Processor.GroupMask[g];
                    for (int bit = 0; bit < 64; bit++) if (ga.Mask & (1ull << bit)) {
                        int lp = ga.Group * 64 + bit;
                        if (lp < MAX_LP) { c.lpToCore[lp] = c.coreCount; if (core.lpCount < 8) core.lp[core.lpCount++] = lp; }
                        c.threads++;
                    }
                }
                if (core.effClass > maxEff) maxEff = core.effClass;
                if (core.effClass < minEff) minEff = core.effClass;
                c.coreCount++;
            }
            off += e->Size;
        }
        c.cores = c.coreCount;
        c.hybrid = c.coreCount > 0 && maxEff != minEff;
        for (int i = 0; i < c.coreCount; i++) { if (!c.hybrid || c.core[i].effClass == maxEff) c.pCores++; else c.eCores++; }

        for (DWORD off = 0; off < len;) {   // pass 2: caches
            auto* e = (SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*)(buf + off);
            if (!e->Size) break;
            if (e->Relationship == RelationCache && e->Cache.Type != CacheTrace) {
                const CACHE_RELATIONSHIP& ch = e->Cache;
                int gc = ch.GroupCount ? ch.GroupCount : 1;
                int sharedBy = 0, kindP = 0, kindE = 0;
                for (int g = 0; g < gc; g++) {
                    const GROUP_AFFINITY& ga = ch.GroupMask[g];
                    sharedBy += popcount64(ga.Mask);
                    for (int bit = 0; bit < 64; bit++) if (ga.Mask & (1ull << bit)) {
                        int lp = ga.Group * 64 + bit; int ci = lp < MAX_LP ? c.lpToCore[lp] : -1;
                        if (ci < 0) continue;
                        if (!c.hybrid || c.core[ci].effClass == maxEff) kindP++; else kindE++;
                    }
                }
                int kind = !c.hybrid ? 0 : (kindP && kindE ? 0 : (kindP ? 1 : 2));
                int type = ch.Type == CacheInstruction ? 1 : ch.Type == CacheData ? 2 : 0;
                u32 kb = ch.CacheSize / 1024;
                int found = -1;
                for (int i = 0; i < c.cacheCount; i++) {
                    CacheInfo& x = c.cache[i];
                    if (x.level == ch.Level && x.type == type && x.sizeKB == kb && x.ways == ch.Associativity && x.coreKind == kind) { found = i; break; }
                }
                if (found >= 0) c.cache[found].count++;
                else if (c.cacheCount < MAX_CACHES) {
                    CacheInfo& x = c.cache[c.cacheCount++];
                    x.level = ch.Level; x.type = type; x.sizeKB = kb; x.ways = ch.Associativity == 0xFF ? 0 : ch.Associativity;
                    x.line = ch.LineSize; x.count = 1; x.coreKind = kind; x.sharedBy = sharedBy;
                }
            }
            off += e->Size;
        }
        // order: performance, efficient, shared; then level; data before instruction
        for (int i = 0; i < c.cacheCount; i++) for (int j = i + 1; j < c.cacheCount; j++) {
            auto key = [](const CacheInfo& x) { int k = x.coreKind == 0 ? 3 : x.coreKind; return k * 100 + x.level * 10 + (x.type == 2 ? 0 : x.type == 1 ? 1 : 2); };
            if (key(c.cache[j]) < key(c.cache[i])) { CacheInfo t = c.cache[i]; c.cache[i] = c.cache[j]; c.cache[j] = t; }
        }
    }
    mem_free(buf);
    if (!c.threads) c.threads = c.cores = 1;
    cpu_lookup_codename(c);
}

// ---- Windows performance counters (PDH) for live clocks ----
typedef LONG (WINAPI *PdhOpenQueryW_t)(LPCWSTR, DWORD_PTR, HANDLE*);
typedef LONG (WINAPI *PdhAddEnglishCounterW_t)(HANDLE, LPCWSTR, DWORD_PTR, HANDLE*);
typedef LONG (WINAPI *PdhCollectQueryData_t)(HANDLE);
typedef LONG (WINAPI *PdhCloseQuery_t)(HANDLE);
struct PdhItem { LPWSTR name; DWORD status; DWORD pad; union { LONG l; double d; LONGLONG ll; }; };
static_assert(sizeof(PdhItem) == 24, "PDH_FMT_COUNTERVALUE_ITEM_W");
typedef LONG (WINAPI *PdhGetFormattedCounterArrayW_t)(HANDLE, DWORD, DWORD*, DWORD*, PdhItem*);
#define PDH_FMT_DOUBLE 0x00000200
#define PDH_FMT_NOCAP100 0x00008000
#define PDH_MORE_DATA ((LONG)0x800007D2)

static struct {
    HMODULE dll; HANDLE q, perf, util;
    PdhOpenQueryW_t open; PdhAddEnglishCounterW_t add;
    PdhCollectQueryData_t collect; PdhGetFormattedCounterArrayW_t array; PdhCloseQuery_t close;
    PdhItem* items; DWORD itemsBytes; int samples;
} P;

static bool pdh_load() {
    if (!P.dll) P.dll = sys_dll(L"pdh.dll");
    if (!P.open) {
        P.open = load_fn<PdhOpenQueryW_t>(P.dll, "PdhOpenQueryW");
        P.add = load_fn<PdhAddEnglishCounterW_t>(P.dll, "PdhAddEnglishCounterW");
        P.collect = load_fn<PdhCollectQueryData_t>(P.dll, "PdhCollectQueryData");
        P.array = load_fn<PdhGetFormattedCounterArrayW_t>(P.dll, "PdhGetFormattedCounterArrayW");
        P.close = load_fn<PdhCloseQuery_t>(P.dll, "PdhCloseQuery");
    }
    return P.open && P.add && P.collect && P.array && P.close;
}

bool cpu_counters_open() {
    if (P.q) return true;
    if (!pdh_load()) return false;
    if (P.open(0, 0, &P.q) != 0) { P.q = 0; return false; }
    if (P.add(P.q, L"\\Processor Information(*)\\% Processor Performance", 0, &P.perf) != 0 ||
        P.add(P.q, L"\\Processor Information(*)\\% Processor Utility", 0, &P.util) != 0) {
        P.close(P.q); P.q = 0; return false;
    }
    P.collect(P.q); P.samples = 1;
    return true;
}

void cpu_counters_close() {
    if (P.q && P.close) P.close(P.q);
    P.q = 0; P.samples = 0;
    mem_free(P.items); P.items = 0; P.itemsBytes = 0;
}

static int parse_instance(const wchar_t* n) {   // "0,12" -> 12, "1,3" -> 67, "_Total" -> -1
    if (!n) return -1;
    int g = 0, i = 0, k = 0;
    if (n[k] < '0' || n[k] > '9') return -1;
    while (n[k] >= '0' && n[k] <= '9') g = g * 10 + (n[k++] - '0');
    if (n[k++] != ',') return -1;
    if (n[k] < '0' || n[k] > '9') return -1;
    while (n[k] >= '0' && n[k] <= '9') i = i * 10 + (n[k++] - '0');
    return g * 64 + i;
}

static bool read_array(HANDLE counter, double* out, double* total) {
    DWORD bytes = P.itemsBytes, count = 0;
    LONG r = P.array(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, P.items);
    if (r == PDH_MORE_DATA) {
        mem_free(P.items); P.items = (PdhItem*)mem_alloc(bytes + 256); P.itemsBytes = bytes + 256;
        bytes = P.itemsBytes;
        r = P.array(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, P.items);
    }
    if (r != 0) return false;
    for (DWORD i = 0; i < count; i++) {
        if (P.items[i].status > 1) continue;
        int lp = parse_instance(P.items[i].name);
        if (lp >= 0 && lp < MAX_LP) out[lp] = P.items[i].d;
        else if (P.items[i].name && weq(P.items[i].name, L"_Total")) *total = P.items[i].d;
    }
    return true;
}

void cpu_counters_sample(const CpuInfo& c, CpuLive& l) {
    if (!P.q && !cpu_counters_open()) { l.ready = false; return; }
    if (P.collect(P.q) != 0) { l.ready = false; return; }
    P.samples++;
    if (P.samples < 2) { l.ready = false; return; }
    double tPerf = 0, tUtil = 0;
    if (!read_array(P.perf, l.lpPerf, &tPerf) || !read_array(P.util, l.lpUtil, &tUtil)) { l.ready = false; return; }
    double base = c.baseMHz ? (double)c.baseMHz : 0;
    l.fastestCore = -1; l.fastestMHz = 0; l.busyCores = 0;
    double effSum = 0; int lpN = 0;
    for (int ci = 0; ci < c.coreCount; ci++) {
        const CoreInfo& core = c.core[ci];
        double mhz = 0; bool busy = false;
        for (int k = 0; k < core.lpCount; k++) {
            int lp = core.lp[k];
            double m = base * l.lpPerf[lp] / 100.0;
            double u = dclamp(l.lpUtil[lp], 0, 100);
            if (m > mhz) mhz = m;
            if (u >= 5) busy = true;
            effSum += m * u / 100.0; lpN++;
        }
        l.coreMHz[ci] = mhz; l.coreBusy[ci] = busy;
        if (busy) l.busyCores++;
    }
    for (int pass = 0; pass < 2 && l.fastestCore < 0; pass++)
        for (int ci = 0; ci < c.coreCount; ci++)
            if ((pass == 1 || l.coreBusy[ci]) && l.coreMHz[ci] > l.fastestMHz) { l.fastestMHz = l.coreMHz[ci]; l.fastestCore = ci; }
    l.avgEffMHz = lpN ? effSum / lpN : 0;
    l.totalLoad = dclamp(tUtil, 0, 100);
    l.ready = true;
}

// ---------------- device registry walk (GPUs and chipset) ----------------
typedef DWORD (WINAPI *CM_Locate_DevNodeW_t)(DWORD*, LPCWSTR, ULONG);
static const wchar_t* kDisplayClass = L"{4d36e968-e325-11ce-bfc1-08002be10318}";
static const wchar_t* kSystemClass  = L"{4d36e97d-e325-11ce-bfc1-08002be10318}";

static u32 hex4(const wchar_t* s) {
    u32 v = 0;
    for (int i = 0; i < 4 && s[i]; i++) {
        wchar_t ch = s[i]; v <<= 4;
        if (ch >= '0' && ch <= '9') v |= ch - '0'; else if (ch >= 'a' && ch <= 'f') v |= ch - 'a' + 10; else if (ch >= 'A' && ch <= 'F') v |= ch - 'A' + 10;
    }
    return v;
}
static void desc_after_semicolon(wchar_t* s) {   // "@oem12.inf,%x%;Intel(R) Z790 LPC" -> "Intel(R) Z790 LPC"
    int n = wlen(s);
    for (int i = n - 1; i >= 0; i--) if (s[i] == ';') { int k = 0; i++; while (s[i]) s[k++] = s[i++]; s[k] = 0; break; }
    wtrim(s);
}

struct PciDev { wchar_t instance[200]; wchar_t desc[128]; wchar_t driverKey[96]; u32 ven, dev, subsys; bool display, system; };

static int walk_pci(PciDev* out, int max) {
    HMODULE cfg = sys_dll(L"cfgmgr32.dll");
    auto locate = load_fn<CM_Locate_DevNodeW_t>(cfg, "CM_Locate_DevNodeW");
    HKEY root; int n = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Enum\\PCI", 0, KEY_READ | KEY_WOW64_64KEY, &root) != ERROR_SUCCESS) return 0;
    wchar_t devKey[160];
    for (DWORD i = 0; n < max; i++) {
        DWORD dl = 160;
        if (RegEnumKeyExW(root, i, devKey, &dl, 0, 0, 0, 0) != ERROR_SUCCESS) break;
        // only vendors we care about keeps the walk short: display adapters of any vendor, chipset of Intel/AMD
        HKEY dk;
        if (RegOpenKeyExW(root, devKey, 0, KEY_READ | KEY_WOW64_64KEY, &dk) != ERROR_SUCCESS) continue;
        wchar_t inst[96];
        for (DWORD j = 0; n < max; j++) {
            DWORD il = 96;
            if (RegEnumKeyExW(dk, j, inst, &il, 0, 0, 0, 0) != ERROR_SUCCESS) break;
            wchar_t path[300]; WB p(path, 300); p.s(L"SYSTEM\\CurrentControlSet\\Enum\\PCI\\").s(devKey).c('\\').s(inst);
            wchar_t cls[48];
            if (!reg_str(HKEY_LOCAL_MACHINE, path, L"ClassGUID", cls, 48)) continue;
            bool disp = wstarts_ci(cls, kDisplayClass), sys = wstarts_ci(cls, kSystemClass);
            if (!disp && !sys) continue;
            PciDev& d = out[n];
            mem_zero(&d, sizeof d);
            WB id(d.instance, 200); id.s(L"PCI\\").s(devKey).c('\\').s(inst);
            if (locate) { DWORD node = 0; if (locate(&node, d.instance, 0) != 0) continue; }   // skip devices not present
            reg_str(HKEY_LOCAL_MACHINE, path, L"DeviceDesc", d.desc, 128); desc_after_semicolon(d.desc);
            reg_str(HKEY_LOCAL_MACHINE, path, L"Driver", d.driverKey, 96);
            const wchar_t* v = wfind_ci(devKey, L"VEN_"); const wchar_t* dv = wfind_ci(devKey, L"DEV_"); const wchar_t* ss = wfind_ci(devKey, L"SUBSYS_");
            d.ven = v ? hex4(v + 4) : 0; d.dev = dv ? hex4(dv + 4) : 0;
            d.subsys = ss ? ((hex4(ss + 7) << 16) | hex4(ss + 11)) : 0;
            d.display = disp; d.system = sys;
            n++;
        }
        RegCloseKey(dk);
    }
    RegCloseKey(root);
    return n;
}

static PciDev* g_pci; static int g_pciCount = -1;
static void ensure_pci() { if (g_pciCount >= 0) return; g_pci = (PciDev*)mem_alloc(sizeof(PciDev) * 256); g_pciCount = walk_pci(g_pci, 256); }
void hw_release_scratch() { mem_free(g_pci); g_pci = 0; g_pciCount = -1; }

static void chipset_from_pci(wchar_t* out, int cap) {
    out[0] = 0; ensure_pci();
    for (int i = 0; i < g_pciCount; i++) {
        PciDev& d = g_pci[i];
        if (!d.system || d.ven != 0x8086) continue;
        const wchar_t* lpc = wfind_ci(d.desc, L" LPC"); if (!lpc) lpc = wfind_ci(d.desc, L" eSPI");
        if (!lpc) continue;
        wchar_t t[128]; wcopy(t, 128, d.desc); wremove(t, L"(R)"); wcollapse_spaces(t);
        const wchar_t* l2 = wfind_ci(t, L" LPC"); if (!l2) l2 = wfind_ci(t, L" eSPI");
        if (l2) t[l2 - t] = 0;
        if (wstarts_ci(t, L"Intel ")) { WB w(out, cap); w.s(L"Intel ").s(t + 6); } else wcopy(out, cap, t);
        return;
    }
    for (int i = 0; i < g_pciCount; i++) if (g_pci[i].system && g_pci[i].ven == 0x1022) { wcopy(out, cap, L"AMD (model not identified)"); return; }
}

// ---------------- board / memory ----------------
void board_collect(BoardInfo& b) {
    mem_zero(&b, sizeof b);
    const DWORD RSMB = 0x52534D42;
    UINT sz = GetSystemFirmwareTable(RSMB, 0, 0, 0);
    if (sz > 8) {
        unsigned char* buf = (unsigned char*)mem_alloc(sz);
        if (GetSystemFirmwareTable(RSMB, 0, buf, sz) == sz) {
            u32 len = (u32)buf[4] | ((u32)buf[5] << 8) | ((u32)buf[6] << 16) | ((u32)buf[7] << 24);
            if (len > sz - 8) len = sz - 8;
            smbios_parse(buf + 8, len, b);
        }
        mem_free(buf);
    }
    chipset_from_pci(b.chipset, 96);
}

void mem_sample(MemLive& m) {
    MEMORYSTATUSEX s; mem_zero(&s, sizeof s); s.dwLength = sizeof s;
    if (GlobalMemoryStatusEx(&s)) { m.totalB = s.ullTotalPhys; m.availB = s.ullAvailPhys; m.loadPct = s.dwMemoryLoad; }
}

// ---------------- OS ----------------
static void civil_date(u64 unixSec, wchar_t* out, int cap) {
    i64 z = (i64)(unixSec / 86400) + 719468;
    i64 era = z / 146097; i64 doe = z - era * 146097;
    i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    i64 y = yoe + era * 400; i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    i64 mp = (5 * doy + 2) / 153; i64 d = doy - (153 * mp + 2) / 5 + 1; i64 m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    WB w(out, cap); w.u((u64)y).c('-'); if (m < 10) w.c('0'); w.u((u64)m).c('-'); if (d < 10) w.c('0'); w.u((u64)d);
}

typedef LONG (WINAPI *RtlGetVersion_t)(RTL_OSVERSIONINFOW*);
typedef LONG (WINAPI *NtQuerySystemInformation_t)(ULONG, void*, ULONG, ULONG*);
typedef BOOL (WINAPI *IsWow64Process2_t)(HANDLE, WORD*, WORD*);
typedef UINT (WINAPI *Tbsi_GetDeviceInfo_t)(UINT, void*);
typedef DWORD (WINAPI *PowerGetActiveScheme_t)(HKEY, GUID**);
typedef DWORD (WINAPI *PowerReadFriendlyName_t)(HKEY, const GUID*, const GUID*, const GUID*, BYTE*, DWORD*);

void os_collect(OsInfo& o) {
    mem_zero(&o, sizeof o);
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (auto rgv = load_fn<RtlGetVersion_t>(nt, "RtlGetVersion")) {
        RTL_OSVERSIONINFOW v; mem_zero(&v, sizeof v); v.dwOSVersionInfoSize = sizeof v;
        if (rgv(&v) == 0) { o.major = v.dwMajorVersion; o.minor = v.dwMinorVersion; o.buildNum = v.dwBuildNumber; }
    }
    const wchar_t* cv = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    reg_str(HKEY_LOCAL_MACHINE, cv, L"ProductName", o.product, 64);
    reg_str(HKEY_LOCAL_MACHINE, cv, L"EditionID", o.edition, 32);
    if (!reg_str(HKEY_LOCAL_MACHINE, cv, L"DisplayVersion", o.displayVersion, 16)) reg_str(HKEY_LOCAL_MACHINE, cv, L"ReleaseId", o.displayVersion, 16);
    u64 ubr = 0; reg_num(HKEY_LOCAL_MACHINE, cv, L"UBR", &ubr); o.ubr = (u32)ubr;
    if (o.buildNum >= 22000 && wstarts_ci(o.product, L"Windows 10")) { o.product[8] = '1'; o.product[9] = '1'; }   // registry still says 10
    { WB b(o.build, 24); b.u(o.buildNum); if (o.ubr) b.c('.').u(o.ubr); }
    u64 inst = 0; if (reg_num(HKEY_LOCAL_MACHINE, cv, L"InstallDate", &inst) && inst) civil_date(inst, o.installed, 24);

    wcopy(o.arch, 32, L"x64");
    if (auto w2 = load_fn<IsWow64Process2_t>(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2")) {
        WORD proc = 0, native = 0;
        if (w2(GetCurrentProcess(), &proc, &native) && native == 0xAA64) wcopy(o.arch, 32, L"ARM64, running x64 emulation");
    }
    DWORD cn = 64; if (!GetComputerNameW(o.computer, &cn)) o.computer[0] = 0;

    u64 sb = 0;
    o.secureBoot = reg_num(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State", L"UEFISecureBootEnabled", &sb) ? (sb ? 1 : 0) : -1;

    o.tpm = -1;
    if (HMODULE tbs = sys_dll(L"tbs.dll")) {
        if (auto info = load_fn<Tbsi_GetDeviceInfo_t>(tbs, "Tbsi_GetDeviceInfo")) {
            u32 di[4] = {1, 0, 0, 0};
            UINT r = info(sizeof di, di);
            o.tpm = r == 0 ? (di[1] == 2 ? 20 : di[1] == 1 ? 12 : -1) : 0;
        }
        FreeLibrary(tbs);
    }

    o.hvci = -1;
    if (auto nqsi = load_fn<NtQuerySystemInformation_t>(nt, "NtQuerySystemInformation")) {
        ULONG ci[2] = {8, 0};
        if (nqsi(103, ci, 8, 0) == 0) o.hvci = (ci[1] & 0x400) ? 1 : 0;   // CODEINTEGRITY_OPTION_HVCI_KMCI_ENABLED
    }
    u64 bl = 0;
    if (reg_num(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\CI\\Config", L"VulnerableDriverBlocklistEnable", &bl)) o.driverBlocklist = bl ? 1 : 0;
    else o.driverBlocklist = o.buildNum >= 22621 ? 1 : -1;   // on by default since Windows 11 22H2

    if (HMODULE pp = sys_dll(L"powrprof.dll")) {
        auto act = load_fn<PowerGetActiveScheme_t>(pp, "PowerGetActiveScheme");
        auto rd = load_fn<PowerReadFriendlyName_t>(pp, "PowerReadFriendlyName");
        GUID* g = 0;
        if (act && rd && act(0, &g) == 0 && g) {
            DWORD bytes = sizeof(o.powerPlan) - 2;
            if (rd(0, g, 0, 0, (BYTE*)o.powerPlan, &bytes) != 0) o.powerPlan[0] = 0;
            LocalFree(g);
        }
        FreeLibrary(pp);
    }

    HANDLE tok = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        TOKEN_ELEVATION te = {0}; DWORD rl = 0;
        if (GetTokenInformation(tok, TokenElevation, &te, sizeof te, &rl)) o.elevated = te.TokenIsElevated != 0;
        CloseHandle(tok);
    }
    o.pawnio = pawnio_check();
}

bool pawnio_check() {
    bool found = false;
    if (SC_HANDLE scm = OpenSCManagerW(0, 0, SC_MANAGER_CONNECT)) {
        if (SC_HANDLE s = OpenServiceW(scm, L"PawnIO", SERVICE_QUERY_STATUS)) { found = true; CloseServiceHandle(s); }
        CloseServiceHandle(scm);
    }
    if (!found) {   // some setups (Wine layers, a restart still pending) have the installer's entry before the service shows up
        HKEY k;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PawnIO", 0, KEY_READ | KEY_WOW64_64KEY, &k) == 0) { found = true; RegCloseKey(k); }
    }
    return found;
}

// ---------------- CPU tuning via power settings ----------------
typedef DWORD (WINAPI *PowerReadValueIndex_t)(HKEY, const GUID*, const GUID*, const GUID*, DWORD*);
typedef DWORD (WINAPI *PowerWriteValueIndex_t)(HKEY, const GUID*, const GUID*, const GUID*, DWORD);
typedef DWORD (WINAPI *PowerSetActiveScheme_t)(HKEY, const GUID*);
static const GUID kSubProcessor = {0x54533251, 0x82be, 0x4824, {0x96, 0xc1, 0x47, 0xb6, 0x0b, 0x74, 0x0d, 0x00}};
static const GUID kCpuSetting[CP_COUNT] = {
    {0xbc5038f7, 0x23e0, 0x4960, {0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xec}},   // PROCTHROTTLEMAX
    {0x893dee8e, 0x2bef, 0x41e0, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4c}},   // PROCTHROTTLEMIN
    {0xbe337238, 0x0d82, 0x4146, {0xa9, 0x60, 0x4f, 0x37, 0x49, 0xd4, 0x70, 0xc7}},   // PERFBOOSTMODE
    {0x75b0ae3f, 0xbce0, 0x45a7, {0x8c, 0x89, 0xc9, 0x61, 0x1c, 0x25, 0xe1, 0x00}},   // PROCFREQMAX
    {0x75b0ae3f, 0xbce0, 0x45a7, {0x8c, 0x89, 0xc9, 0x61, 0x1c, 0x25, 0xe1, 0x01}},   // PROCFREQMAX1 (class 1 = P-cores)
    {0x36687f9e, 0xe3a5, 0x4dbf, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x63}},   // PERFEPP
    {0x36687f9e, 0xe3a5, 0x4dbf, {0xb1, 0xdc, 0x15, 0xeb, 0x38, 0x1c, 0x68, 0x64}},   // PERFEPP1 (class 1 = P-cores)
    {0xbc5038f7, 0x23e0, 0x4960, {0x96, 0xda, 0x33, 0xab, 0xaf, 0x59, 0x35, 0xed}},   // PROCTHROTTLEMAX1 (class 1 = P-cores)
    {0x893dee8e, 0x2bef, 0x41e0, {0x89, 0xc6, 0xb5, 0x5d, 0x09, 0x29, 0x96, 0x4d}},   // PROCTHROTTLEMIN1 (class 1 = P-cores)
    {0x0cc5b647, 0xc1df, 0x4637, {0x89, 0x1a, 0xde, 0xc3, 0x5c, 0x31, 0x85, 0x83}},   // CPMINCORES (core parking: least % of cores kept unparked)
    {0xea062031, 0x0e34, 0x4ff1, {0x9b, 0x6d, 0xeb, 0x10, 0x59, 0x33, 0x40, 0x28}},   // CPMAXCORES (core parking: most % of cores allowed unparked)
};   // a setting this Windows lacks fails to read and is simply left out
static struct {
    HMODULE dll; PowerGetActiveScheme_t active; PowerReadValueIndex_t readAc, readDc; PowerWriteValueIndex_t writeAc, writeDc;
    PowerSetActiveScheme_t setActive; PowerReadFriendlyName_t name;
} PW;
static bool pw_load() {
    if (PW.dll) return PW.active != 0;
    PW.dll = sys_dll(L"powrprof.dll");
    PW.active = load_fn<PowerGetActiveScheme_t>(PW.dll, "PowerGetActiveScheme");
    PW.readAc = load_fn<PowerReadValueIndex_t>(PW.dll, "PowerReadACValueIndex");
    PW.readDc = load_fn<PowerReadValueIndex_t>(PW.dll, "PowerReadDCValueIndex");
    PW.writeAc = load_fn<PowerWriteValueIndex_t>(PW.dll, "PowerWriteACValueIndex");
    PW.writeDc = load_fn<PowerWriteValueIndex_t>(PW.dll, "PowerWriteDCValueIndex");
    PW.setActive = load_fn<PowerSetActiveScheme_t>(PW.dll, "PowerSetActiveScheme");
    PW.name = load_fn<PowerReadFriendlyName_t>(PW.dll, "PowerReadFriendlyName");
    if (!PW.readAc || !PW.readDc || !PW.writeAc || !PW.writeDc || !PW.setActive) PW.active = 0;
    return PW.active != 0;
}
bool cpu_power_read(CpuPower& p) {
    mem_zero(&p, sizeof p);
    if (!pw_load()) return false;
    GUID* scheme = 0;
    if (PW.active(0, &scheme) != 0 || !scheme) return false;
    bool any = false;
    for (int i = 0; i < CP_COUNT; i++) {
        DWORD a = 0, d = 0;
        if (PW.readAc(0, scheme, &kSubProcessor, &kCpuSetting[i], &a) == 0 && PW.readDc(0, scheme, &kSubProcessor, &kCpuSetting[i], &d) == 0) {
            p.have[i] = true; p.ac[i] = a; p.dc[i] = d; any = true;
        }
    }
    LocalFree(scheme);
    return any;
}
int cpu_power_write(const CpuPower& p) {
    if (!pw_load()) return -1;
    GUID* scheme = 0;
    DWORD e = PW.active(0, &scheme);
    if (e != 0 || !scheme) return (int)(e ? e : 1);
    int err = 0;
    for (int i = 0; i < CP_COUNT && !err; i++) {
        if (!p.have[i]) continue;
        e = PW.writeAc(0, scheme, &kSubProcessor, &kCpuSetting[i], p.ac[i]);
        if (!e) e = PW.writeDc(0, scheme, &kSubProcessor, &kCpuSetting[i], p.dc[i]);
        if (e) err = (int)e;
    }
    if (!err) err = (int)PW.setActive(0, scheme);   // re-applying the plan makes the new values take effect now
    LocalFree(scheme);
    return err;
}
// Windows power mode (Settings > System > Power > Power mode). Windows implements it as an "overlay" on the
// active plan; these powrprof functions are what the Settings page calls. Missing on old Windows versions.
typedef DWORD (WINAPI *PowerGetOverlay_t)(GUID*);
typedef DWORD (WINAPI *PowerSetOverlay_t)(const GUID*);   // takes the GUID by value: on x64 that is passed by address
static const GUID kOverlay[3] = {
    {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0x8a, 0x7a}},   // best power efficiency
    {0x00000000, 0x0000, 0x0000, {0, 0, 0, 0, 0, 0, 0, 0}},                            // balanced (no overlay)
    {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}},   // best performance
};
static const GUID kOverlayBetterPerf = {0x3af9b8d9, 0x7c97, 0x431d, {0xad, 0x78, 0x34, 0xa8, 0xbf, 0xea, 0x43, 0x9f}};   // Windows 10's middle setting
static bool guid_eq(const GUID& a, const GUID& b) { return !mem_cmp_ne(&a, &b, sizeof(GUID)); }
int cpu_power_mode_get() {
    if (!pw_load()) return -2;
    auto get = load_fn<PowerGetOverlay_t>(PW.dll, "PowerGetActualOverlayScheme");
    if (!get) get = load_fn<PowerGetOverlay_t>(PW.dll, "PowerGetEffectiveOverlayScheme");
    if (!get || !load_fn<PowerSetOverlay_t>(PW.dll, "PowerSetActiveOverlayScheme")) return -2;
    GUID g; mem_zero(&g, sizeof g);
    if (get(&g) != 0) return -1;
    for (int k = 0; k < 3; k++) if (guid_eq(g, kOverlay[k])) return k;
    return guid_eq(g, kOverlayBetterPerf) ? 1 : -1;
}
int cpu_power_mode_set(int mode) {
    if (mode < 0 || mode > 2 || !pw_load()) return -1;
    auto set = load_fn<PowerSetOverlay_t>(PW.dll, "PowerSetActiveOverlayScheme");
    if (!set) return -1;
    return (int)set(&kOverlay[mode]);
}

void cpu_power_plan_name(wchar_t* out, int cap) {
    out[0] = 0;
    if (!pw_load() || !PW.name) return;
    GUID* scheme = 0;
    if (PW.active(0, &scheme) != 0 || !scheme) return;
    DWORD bytes = (DWORD)(cap - 1) * 2;
    if (PW.name(0, scheme, 0, 0, (BYTE*)out, &bytes) != 0) out[0] = 0;
    LocalFree(scheme);
}

void os_uptime_text(wchar_t* out, int cap) {
    u64 s = GetTickCount64() / 1000;
    u64 d = s / 86400, h = (s / 3600) % 24, m = (s / 60) % 60, sec = s % 60;
    WB w(out, cap);
    if (d) w.u(d).s(d == 1 ? L" day, " : L" days, ");
    w.u(h).s(L" h ").u(m).s(L" min ").u(sec).s(L" s");
}

// ---------------- GPUs: registry + NVML ----------------
typedef int nvmlReturn_t;
typedef void* nvmlDevice_t;
struct nvmlPciInfo_t { char busIdLegacy[16]; u32 domain, bus, device, pciDeviceId, pciSubSystemId; char busId[32]; };
struct nvmlUtilization_t { u32 gpu, memory; };
struct nvmlMemory_t { u64 total, free_, used; };
static_assert(sizeof(nvmlPciInfo_t) == 68, "nvmlPciInfo_t");

static struct {
    HMODULE dll; bool ok;
    nvmlReturn_t (*Init)(void); nvmlReturn_t (*Shutdown)(void);
    nvmlReturn_t (*GetCount)(u32*); nvmlReturn_t (*GetHandle)(u32, nvmlDevice_t*);
    nvmlReturn_t (*GetName)(nvmlDevice_t, char*, u32);
    nvmlReturn_t (*GetPci)(nvmlDevice_t, nvmlPciInfo_t*);
    nvmlReturn_t (*GetClock)(nvmlDevice_t, int, u32*);
    nvmlReturn_t (*GetTemp)(nvmlDevice_t, int, u32*);
    nvmlReturn_t (*GetPower)(nvmlDevice_t, u32*);
    nvmlReturn_t (*GetEnfLimit)(nvmlDevice_t, u32*);
    nvmlReturn_t (*GetLimitRange)(nvmlDevice_t, u32*, u32*);
    nvmlReturn_t (*GetLimitDefault)(nvmlDevice_t, u32*);
    nvmlReturn_t (*SetLimit)(nvmlDevice_t, u32);
    nvmlReturn_t (*GetUtil)(nvmlDevice_t, nvmlUtilization_t*);
    nvmlReturn_t (*GetMem)(nvmlDevice_t, nvmlMemory_t*);
    nvmlReturn_t (*GetBusWidth)(nvmlDevice_t, u32*);
    nvmlReturn_t (*GetPcieGen)(nvmlDevice_t, u32*); nvmlReturn_t (*GetPcieWidth)(nvmlDevice_t, u32*);
    nvmlReturn_t (*GetPcieGenMax)(nvmlDevice_t, u32*); nvmlReturn_t (*GetPcieWidthMax)(nvmlDevice_t, u32*);
    nvmlReturn_t (*GetNumFans)(nvmlDevice_t, u32*);
    nvmlReturn_t (*GetFan)(nvmlDevice_t, u32, u32*);
    nvmlReturn_t (*GetFanRange)(nvmlDevice_t, u32*, u32*);
    nvmlReturn_t (*SetFan)(nvmlDevice_t, u32, u32);
    nvmlReturn_t (*SetFanAuto)(nvmlDevice_t, u32);
    nvmlReturn_t (*GetGpcOff)(nvmlDevice_t, int*); nvmlReturn_t (*SetGpcOff)(nvmlDevice_t, int);
    nvmlReturn_t (*GetMemOff)(nvmlDevice_t, int*); nvmlReturn_t (*SetMemOff)(nvmlDevice_t, int);
    nvmlReturn_t (*GetGpcRange)(nvmlDevice_t, int*, int*); nvmlReturn_t (*GetMemRange)(nvmlDevice_t, int*, int*);
    nvmlReturn_t (*DriverVersion)(char*, u32);
    nvmlReturn_t (*GetMaxClock)(nvmlDevice_t, int, u32*);
    nvmlReturn_t (*SetLocked)(nvmlDevice_t, u32, u32); nvmlReturn_t (*ResetLocked)(nvmlDevice_t);
    nvmlReturn_t (*GetSupGfx)(nvmlDevice_t, u32, u32*, u32*); nvmlReturn_t (*GetSupMem)(nvmlDevice_t, u32*, u32*);
    nvmlReturn_t (*GetLimitReasons)(nvmlDevice_t, u64*);   // why clocks are below their maximum (bit flags)
} N;

static bool nvml_open() {
    if (N.ok) return true;
    if (!N.dll) N.dll = sys_dll(L"nvml.dll");
    if (!N.dll) N.dll = LoadLibraryExW(L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll", 0, 0x100 | 0x800 /* only its own folder and System32 for what it depends on, never this folder */);
    if (!N.dll) return false;
#define NV(field, name) N.field = load_fn<decltype(N.field)>(N.dll, name)
    NV(Init, "nvmlInit_v2"); NV(Shutdown, "nvmlShutdown");
    NV(GetCount, "nvmlDeviceGetCount_v2"); NV(GetHandle, "nvmlDeviceGetHandleByIndex_v2");
    NV(GetName, "nvmlDeviceGetName"); NV(GetPci, "nvmlDeviceGetPciInfo_v3");
    NV(GetClock, "nvmlDeviceGetClockInfo"); NV(GetTemp, "nvmlDeviceGetTemperature");
    NV(GetPower, "nvmlDeviceGetPowerUsage"); NV(GetEnfLimit, "nvmlDeviceGetEnforcedPowerLimit");
    NV(GetLimitRange, "nvmlDeviceGetPowerManagementLimitConstraints"); NV(GetLimitDefault, "nvmlDeviceGetPowerManagementDefaultLimit");
    NV(SetLimit, "nvmlDeviceSetPowerManagementLimit");
    NV(GetUtil, "nvmlDeviceGetUtilizationRates"); NV(GetMem, "nvmlDeviceGetMemoryInfo");
    NV(GetBusWidth, "nvmlDeviceGetMemoryBusWidth");
    NV(GetPcieGen, "nvmlDeviceGetCurrPcieLinkGeneration"); NV(GetPcieWidth, "nvmlDeviceGetCurrPcieLinkWidth");
    NV(GetPcieGenMax, "nvmlDeviceGetMaxPcieLinkGeneration"); NV(GetPcieWidthMax, "nvmlDeviceGetMaxPcieLinkWidth");
    NV(GetNumFans, "nvmlDeviceGetNumFans"); NV(GetFan, "nvmlDeviceGetFanSpeed_v2"); NV(GetFanRange, "nvmlDeviceGetMinMaxFanSpeed");
    NV(SetFan, "nvmlDeviceSetFanSpeed_v2"); NV(SetFanAuto, "nvmlDeviceSetDefaultFanSpeed_v2");
    NV(GetGpcOff, "nvmlDeviceGetGpcClkVfOffset"); NV(SetGpcOff, "nvmlDeviceSetGpcClkVfOffset");
    NV(GetMemOff, "nvmlDeviceGetMemClkVfOffset"); NV(SetMemOff, "nvmlDeviceSetMemClkVfOffset");
    NV(GetGpcRange, "nvmlDeviceGetGpcClkMinMaxVfOffset"); NV(GetMemRange, "nvmlDeviceGetMemClkMinMaxVfOffset");
    NV(DriverVersion, "nvmlSystemGetDriverVersion"); NV(GetMaxClock, "nvmlDeviceGetMaxClockInfo");
    NV(GetLimitReasons, "nvmlDeviceGetCurrentClocksThrottleReasons");
    NV(SetLocked, "nvmlDeviceSetGpuLockedClocks"); NV(ResetLocked, "nvmlDeviceResetGpuLockedClocks");
    NV(GetSupGfx, "nvmlDeviceGetSupportedGraphicsClocks"); NV(GetSupMem, "nvmlDeviceGetSupportedMemoryClocks");
#undef NV
    if (!N.Init || !N.GetCount || !N.GetHandle || N.Init() != 0) { FreeLibrary(N.dll); N.dll = 0; return false; }
    N.ok = true;
    return true;
}
bool nvml_loaded() { return N.ok; }
void nvml_close() { if (N.ok && N.Shutdown) N.Shutdown(); N.ok = false; }

// ---------------------------------------------------------------- NVAPI (clock offsets)
// NVIDIA's driver API, reached through the single export nvapi_QueryInterface(id). Function ids and
// structure layouts are from NVIDIA's public NVAPI SDK headers (nvapi.h, nvapi_interface.h). Offsets are
// set per performance state with NvAPI_GPU_SetPstates20, the same call MSI Afterburner uses; it works on
// most GeForce laptops, where NVML's offset functions report "not supported".
typedef int NvStatus;
typedef void* (*nvapi_QueryInterface_t)(u32);
enum { NVAPI_MAX_PSTATES20 = 16, NVAPI_MAX_PSTATE20_CLOCKS = 8, NVAPI_MAX_PSTATE20_VOLTS = 4 };
struct NvDelta { int value, min, max; };                                   // NV_GPU_PERF_PSTATES20_PARAM_DELTA
struct NvClockEntry {                                                      // NV_GPU_PSTATE20_CLOCK_ENTRY_V1
    u32 domainId, typeId, editable;                                        // editable: bit 0
    NvDelta freqDelta_kHz;
    u32 data[5];                                                           // single freq or range (min, max, volt domain, min/max uV)
};
struct NvVoltEntry { u32 domainId, editable, volt_uV; NvDelta voltDelta_uV; };   // NV_GPU_PSTATE20_BASE_VOLTAGE_ENTRY_V1
struct NvPstate { u32 pstateId, editable; NvClockEntry clocks[NVAPI_MAX_PSTATE20_CLOCKS]; NvVoltEntry baseVoltages[NVAPI_MAX_PSTATE20_VOLTS]; };
struct NvPstates20 {                                                       // NV_GPU_PERF_PSTATES20_INFO_V2/V3
    u32 version, editable, numPstates, numClocks, numBaseVoltages;
    NvPstate pstates[NVAPI_MAX_PSTATES20];
    struct { u32 numVoltages; NvVoltEntry voltages[NVAPI_MAX_PSTATE20_VOLTS]; } ov;
};
static_assert(sizeof(NvClockEntry) == 44, "NV_GPU_PSTATE20_CLOCK_ENTRY_V1");
static_assert(sizeof(NvVoltEntry) == 24, "NV_GPU_PSTATE20_BASE_VOLTAGE_ENTRY_V1");
static_assert(sizeof(NvPstate) == 456, "pstate");
static_assert(__builtin_offsetof(NvPstates20, ov) == 0x1C94, "NV_GPU_PERF_PSTATES20_INFO_V1 size");
static_assert(sizeof(NvPstates20) == 0x1CF8, "NV_GPU_PERF_PSTATES20_INFO_V2 size");
enum { NV_CLOCK_GRAPHICS = 0, NV_CLOCK_MEMORY = 4 };
static const u32 kPstatesVersions[3] = { 0x31CF8, 0x21CF8, 0x11C94 };     // V3, V2, V1 (size | version << 16)

static struct {
    HMODULE dll; bool ok;
    NvStatus (*Initialize)();
    NvStatus (*EnumPhysicalGPUs)(void** handles, u32* count);
    NvStatus (*GetPCIIdentifiers)(void* gpu, u32* deviceId, u32* subSystemId, u32* revisionId, u32* extDeviceId);
    NvStatus (*GetPstates20)(void* gpu, NvPstates20* info);
    NvStatus (*SetPstates20)(void* gpu, NvPstates20* info);
} NA;
static NvPstates20 g_ps;   // 7.4 KB, too big for the stack in a probe loop; only used on the UI thread

static bool nvapi_open() {
    if (NA.ok) return true;
    if (NA.dll) return false;   // tried before and failed
    NA.dll = sys_dll(L"nvapi64.dll");
    if (!NA.dll) return false;
    auto qi = load_fn<nvapi_QueryInterface_t>(NA.dll, "nvapi_QueryInterface");
    if (!qi) return false;
    NA.Initialize = (NvStatus (*)())qi(0x0150E828);
    NA.EnumPhysicalGPUs = (NvStatus (*)(void**, u32*))qi(0xE5AC921F);
    NA.GetPCIIdentifiers = (NvStatus (*)(void*, u32*, u32*, u32*, u32*))qi(0x2DDFB66E);
    NA.GetPstates20 = (NvStatus (*)(void*, NvPstates20*))qi(0x6FF81213);
    NA.SetPstates20 = (NvStatus (*)(void*, NvPstates20*))qi(0x0F4DAE6B);
    if (!NA.Initialize || !NA.EnumPhysicalGPUs || !NA.GetPstates20 || NA.Initialize() != 0) return false;
    NA.ok = true;
    return true;
}

// Reads the P0 (full performance) graphics and memory offsets and their allowed ranges. Returns an NVAPI
// status; on success *ver holds the structure version this driver accepted.
static NvStatus nvapi_read(void* gpu, int* ver, int* coreOff, int* coreMin, int* coreMax, bool* coreEdit,
                           int* memOff, int* memMin, int* memMax, bool* memEdit) {
    NvStatus st = -1;
    for (int k = 0; k < 3; k++) {
        if (*ver && (u32)*ver != kPstatesVersions[k]) continue;
        mem_zero(&g_ps, sizeof g_ps); g_ps.version = kPstatesVersions[k];
        st = NA.GetPstates20(gpu, &g_ps);
        if (st == 0) { *ver = (int)kPstatesVersions[k]; break; }
    }
    if (st != 0) return st;
    *coreEdit = *memEdit = false;
    if (g_ps.numPstates == 0 || g_ps.numPstates > NVAPI_MAX_PSTATES20 || g_ps.numClocks > NVAPI_MAX_PSTATE20_CLOCKS) return -1;
    const NvPstate* p0 = 0;
    for (u32 i = 0; i < g_ps.numPstates; i++) if (g_ps.pstates[i].pstateId == 0) { p0 = &g_ps.pstates[i]; break; }
    if (!p0) return -1;
    for (u32 c = 0; c < g_ps.numClocks; c++) {
        const NvClockEntry& e = p0->clocks[c];
        int v = e.freqDelta_kHz.value / 1000, lo = e.freqDelta_kHz.min / 1000, hi = e.freqDelta_kHz.max / 1000;
        bool ed = (e.editable & 1) && hi > lo;
        if (e.domainId == NV_CLOCK_GRAPHICS) { *coreOff = v; *coreMin = lo; *coreMax = hi; *coreEdit = ed; }
        else if (e.domainId == NV_CLOCK_MEMORY) { *memOff = v; *memMin = lo; *memMax = hi; *memEdit = ed; }
    }
    return 0;
}

// Writes P0 offsets. Overclocking tools commonly send the V1 structure for this; drivers that only take the
// newer layout answer "incompatible structure version" (-9), and then the version reading worked with is used.
static NvStatus nvapi_write(void* gpu, int ver, int coreMHz, bool core, int memMHz, bool mem) {
    if (!NA.SetPstates20) return -1;
    NvStatus st = -9;
    const u32 tryVer[2] = { 0x11C94, (u32)ver };
    for (int k = 0; k < 2 && st == -9; k++) {
        if (k == 1 && tryVer[1] == tryVer[0]) break;
        mem_zero(&g_ps, sizeof g_ps);
        g_ps.version = tryVer[k]; g_ps.numPstates = 1; g_ps.numClocks = 0;
        NvPstate& p = g_ps.pstates[0]; p.pstateId = 0;
        if (core) { NvClockEntry& e = p.clocks[g_ps.numClocks++]; e.domainId = NV_CLOCK_GRAPHICS; e.freqDelta_kHz.value = coreMHz * 1000; }
        if (mem) { NvClockEntry& e = p.clocks[g_ps.numClocks++]; e.domainId = NV_CLOCK_MEMORY; e.freqDelta_kHz.value = memMHz * 1000; }
        if (!g_ps.numClocks) return 0;
        st = NA.SetPstates20(gpu, &g_ps);
    }
    return st;
}

// Finds NVAPI's handle for each NVIDIA card and prefers NVAPI for offsets when the driver allows them there.
static void nvapi_attach(GpuInfo* g, int n) {
    if (!nvapi_open()) { for (int i = 0; i < n; i++) if (g[i].vendorId == 0x10DE) g[i].nvapiOffErr = -6; return; }
    void* handles[64]; u32 count = 0;
    if (NA.EnumPhysicalGPUs(handles, &count) != 0) return;
    bool used[MAX_GPUS] = {false};
    int nvCards = 0; for (int i = 0; i < n; i++) if (g[i].vendorId == 0x10DE) nvCards++;
    for (u32 k = 0; k < count && k < 64; k++) {
        u32 did = 0, sub = 0, rev = 0, ext = 0;
        // Matching by PCI id only matters with several NVIDIA cards; with one (every laptop) it's skipped.
        bool haveId = nvCards > 1 && NA.GetPCIIdentifiers && NA.GetPCIIdentifiers(handles[k], &did, &sub, &rev, &ext) == 0;
        int slot = -1;
        for (int i = 0; i < n; i++) {
            if (used[i] || g[i].vendorId != 0x10DE) continue;
            if (haveId ? (did >> 16) == g[i].deviceId : nvCards == 1) { slot = i; break; }
        }
        if (slot < 0) continue;
        used[slot] = true;
        GpuInfo& x = g[slot];
        x.nvapiGpu = handles[k];
        int ver = 0, co = 0, cmin = 0, cmax = 0, mo = 0, mmin = 0, mmax = 0; bool ce = false, me = false;
        NvStatus st = nvapi_read(x.nvapiGpu, &ver, &co, &cmin, &cmax, &ce, &mo, &mmin, &mmax, &me);
        if (st != 0) { x.nvapiOffErr = st; continue; }
        x.nvapiVer = ver;
        if (!ce) { x.nvapiOffErr = -104; continue; }   // NVAPI_NOT_SUPPORTED: the driver locks offsets here
        x.offsetsVia = 2; x.canOffsets = true;
        x.coreOffMin = cmin; x.coreOffMax = cmax;
        if (me) { x.memOffMin = mmin; x.memOffMax = mmax; } else { x.memOffMin = x.memOffMax = 0; }
        x.nvapiOffErr = 0;
    }
}

const wchar_t* nvapi_error_text(int e) {
    switch (e) {
        case 0:    return L"OK";
        case -3:   return L"This NVIDIA driver doesn't implement it.";
        case -5:   return L"The driver rejected the value.";
        case -6:   return L"NVIDIA's driver interface (NVAPI) isn't available.";
        case -9:   return L"This NVIDIA driver uses a newer interface version.";
        case -104: return L"The driver doesn't allow clock offsets on this GPU.";
        case -137: return L"Windows denied permission. Run the app as administrator.";
        default:   return L"The NVIDIA driver returned an error.";
    }
}

const wchar_t* nv_error_text(int e) {
    if (e >= 0x70000000) return vt_error_text(e);   // AMD and Intel libraries (gpuvendor_win.cpp)
    if (e < -1) return nvapi_error_text(e);   // NVAPI statuses are negative, NVML's positive
    switch (e) {
        case 0:  return L"OK";
        case 2:  return L"The driver rejected the value as invalid.";
        case 3:  return L"This card or driver doesn't support it.";
        case 4:  return L"Windows denied permission. Run the app as administrator.";
        case 13: return L"This NVIDIA driver is too old for it.";
        case 15: return L"The GPU stopped responding (driver reset).";
        case -1: return L"The NVIDIA driver didn't accept the change.";
        default: return L"The NVIDIA driver returned an error.";
    }
}

static void vendor_name(u32 ven, wchar_t* out, int cap) {
    wcopy(out, cap, ven == 0x10DE ? L"NVIDIA" : ven == 0x1002 ? L"AMD" : ven == 0x8086 ? L"Intel" : ven == 0x1414 ? L"Microsoft" : L"Other");
}

static void nvml_attach(GpuInfo* g, int n);
static void kmt_attach(GpuInfo* g, int n);
static void kmt_sample(GpuInfo& g, GpuLive& l);

int gpu_collect(GpuInfo* g, int max) {
    ensure_pci();
    int n = 0;
    for (int i = 0; i < g_pciCount && n < max; i++) {
        PciDev& d = g_pci[i];
        if (!d.display) continue;
        GpuInfo& x = g[n]; mem_zero(&x, sizeof x);
        x.vendorId = d.ven; x.deviceId = d.dev; x.subsysId = d.subsys;
        vendor_name(d.ven, x.vendorName, 24);
        wcopy(x.name, 96, d.desc);
        if (d.driverKey[0]) {
            wchar_t path[200]; WB p(path, 200); p.s(L"SYSTEM\\CurrentControlSet\\Control\\Class\\").s(d.driverKey);
            wchar_t desc[96];
            if (reg_str(HKEY_LOCAL_MACHINE, path, L"DriverDesc", desc, 96) && desc[0]) wcopy(x.name, 96, desc);
            reg_str(HKEY_LOCAL_MACHINE, path, L"DriverVersion", x.driverVersion, 32);
            reg_str(HKEY_LOCAL_MACHINE, path, L"DriverDate", x.driverDate, 24);
            if (wlen(x.driverDate) >= 8 && x.driverDate[1] == '-') { wchar_t t[24]; WB w(t, 24); w.c('0').s(x.driverDate); wcopy(x.driverDate, 24, t); }
            if (wlen(x.driverDate) == 10 && x.driverDate[2] == '-') {   // 3-18-2026 / 03-18-2026 -> 2026-03-18
                wchar_t t[11] = { x.driverDate[6], x.driverDate[7], x.driverDate[8], x.driverDate[9], '-', x.driverDate[0], x.driverDate[1], '-', x.driverDate[3], x.driverDate[4], 0 };
                wcopy(x.driverDate, 24, t);
            }
            u64 vram = 0;
            if (reg_num(HKEY_LOCAL_MACHINE, path, L"HardwareInformation.qwMemorySize", &vram) ||
                reg_num(HKEY_LOCAL_MACHINE, path, L"HardwareInformation.MemorySize", &vram)) x.vramBytes = vram;
        }
        wremove(x.name, L"(R)"); wremove(x.name, L"(TM)"); wcollapse_spaces(x.name);
        x.integrated = (x.vendorId == 0x8086 || x.vendorId == 0x1002) && x.vramBytes < (2ull << 30);
        n++;
    }
    bool anyNv = false;
    for (int i = 0; i < n; i++) if (g[i].vendorId == 0x10DE) {
        anyNv = true;
        g[i].laptop = wfind_ci(g[i].name, L"Laptop") || wfind_ci(g[i].name, L"Max-Q") || wfind_ci(g[i].name, L"Mobile");
    }
    if (anyNv) {
        if (nvml_open()) nvml_attach(g, n);
        nvapi_attach(g, n);
        for (int i = 0; i < n; i++) if (g[i].vendorId == 0x10DE)
            g[i].laptop = g[i].laptop || wfind_ci(g[i].name, L"Laptop") || wfind_ci(g[i].name, L"Max-Q") || wfind_ci(g[i].name, L"Mobile");
    }
    kmt_attach(g, n);
    vt_attach(g, n);   // AMD and Intel tuning libraries (gpuvendor_win.cpp)
    return n;
}

static void nvml_attach(GpuInfo* g, int n) {
    char drv[80] = {0};
    if (N.DriverVersion) N.DriverVersion(drv, sizeof drv);
    u32 count = 0; N.GetCount(&count);
    bool used[MAX_GPUS] = {false};
    for (u32 k = 0; k < count; k++) {
        nvmlDevice_t dev = 0;
        if (N.GetHandle(k, &dev) != 0) continue;
        nvmlPciInfo_t pci; mem_zero(&pci, sizeof pci);
        u32 ven = 0x10DE, did = 0;
        if (N.GetPci && N.GetPci(dev, &pci) == 0) { ven = pci.pciDeviceId & 0xFFFF; did = pci.pciDeviceId >> 16; }
        int slot = -1;
        for (int i = 0; i < n; i++) if (!used[i] && g[i].vendorId == ven && (did == 0 || g[i].deviceId == did)) { slot = i; break; }
        if (slot < 0) continue;
        used[slot] = true;
        GpuInfo& x = g[slot];
        x.nv = true; x.nvDev = dev;
        char nm[96] = {0};
        if (N.GetName && N.GetName(dev, nm, sizeof nm) == 0 && nm[0]) acopy(x.name, 96, nm);
        if (drv[0]) acopy(x.driverVersion, 32, drv);
        nvmlMemory_t mi; if (N.GetMem && N.GetMem(dev, &mi) == 0 && mi.total) x.vramBytes = mi.total;
        if (N.GetBusWidth) N.GetBusWidth(dev, &x.busWidth);
        if (N.GetPcieGenMax) N.GetPcieGenMax(dev, &x.pcieGenMax);
        if (N.GetPcieWidthMax) N.GetPcieWidthMax(dev, &x.pcieWidthMax);
        u32 lo = 0, hi = 0;
        if (N.GetLimitRange && N.GetLimitRange(dev, &lo, &hi) == 0 && hi > lo && N.SetLimit) {
            x.canPower = true; x.powMinMW = lo; x.powMaxMW = hi;
            if (!N.GetLimitDefault || N.GetLimitDefault(dev, &x.powDefMW) != 0) x.powDefMW = hi;
        }
        int a = 0, b = 0;
        int re = N.GetGpcRange ? N.GetGpcRange(dev, &a, &b) : 13;
        if (re == 0 && b > a && N.SetGpcOff) { x.canOffsets = true; x.offsetsVia = 1; x.coreOffMin = a; x.coreOffMax = b; }
        else x.nvmlOffErr = re ? re : 3;
        if (x.canOffsets && N.GetMemRange && N.GetMemRange(dev, &a, &b) == 0 && b > a && N.SetMemOff) { x.memOffMin = a; x.memOffMax = b; }
        u32 mx = 0; if (N.GetMaxClock && N.GetMaxClock(dev, 0, &mx) == 0) x.maxCoreMHz = mx;
        u32 fans = 0;
        if (N.GetNumFans && N.GetNumFans(dev, &fans) == 0 && fans) {
            x.fanCount = fans > MAX_FANS ? MAX_FANS : fans;
            u32 fmin = 0, fmax = 100;
            if (N.GetFanRange && N.GetFanRange(dev, &fmin, &fmax) == 0) { x.fanMin = fmin; x.fanMax = fmax ? fmax : 100; } else { x.fanMin = 30; x.fanMax = 100; }
            x.canFan = N.SetFan && N.SetFanAuto;
        }
        x.integrated = false;
    }
}

void gpu_sample(GpuInfo& g, GpuLive& l, int what) {
    if (!g.nv || !N.ok) {
        if (g.kmt && (what & (GL_BASIC | GL_FANS | GL_LIGHT))) kmt_sample(g, l);
        else if (!g.kmt) { l.ok = false; l.lastErr = -1; }
        if ((what & GL_OFFSETS) && g.vtKind >= VT_AMD) vt_read_offsets(g, &l.coreOff, &l.memOff);
        return;
    }
    nvmlDevice_t d = g.nvDev;
    int err = 0;
    if ((what & GL_LIGHT) && !(what & GL_BASIC)) {   // background: just temperature and load
        u32 v = 0; nvmlUtilization_t u;
        int e = N.GetTemp ? N.GetTemp(d, 0, &v) : -1;
        if (e == 0) l.tempC = v; else err = e;
        if (N.GetUtil && N.GetUtil(d, &u) == 0) l.loadPct = u.gpu;
        l.lastErr = err; l.ok = err == 0;
        if (l.ok) l.have |= GV_TEMP | GV_LOAD;
        if (!(what & (GL_FANS | GL_OFFSETS | GL_PCIE))) return;
    }
    if (what & GL_BASIC) {
        u32 v = 0;
        int e = N.GetClock ? N.GetClock(d, 0, &v) : -1;
        if (e == 0) l.coreMHz = v; else err = e;
        if (N.GetClock && N.GetClock(d, 2, &v) == 0) l.memMHz = v;
        if (N.GetTemp && N.GetTemp(d, 0, &v) == 0) l.tempC = v;
        if (N.GetPower && N.GetPower(d, &v) == 0) l.powerMW = v;
        if (N.GetEnfLimit && N.GetEnfLimit(d, &v) == 0) l.powerLimitMW = v;
        nvmlUtilization_t u; if (N.GetUtil && N.GetUtil(d, &u) == 0) { l.loadPct = u.gpu; l.memLoadPct = u.memory; }
        nvmlMemory_t m; if (N.GetMem && N.GetMem(d, &m) == 0) { l.vramUsed = m.used; l.vramTotal = m.total; }
        u64 r = 0; l.limitOk = N.GetLimitReasons && N.GetLimitReasons(d, &r) == 0; l.limitReasons = l.limitOk ? r : 0;
    }
    if ((what & GL_FANS) && N.GetFan) for (u32 f = 0; f < g.fanCount; f++) { u32 v = 0; if (N.GetFan(d, f, &v) == 0) l.fanPct[f] = v; }
    if (what & GL_OFFSETS) {
        if (g.offsetsVia == 2 && NA.ok) {
            int ver = g.nvapiVer, co = 0, a, b, mo = 0, c, d2; bool e1, e2;
            if (nvapi_read(g.nvapiGpu, &ver, &co, &a, &b, &e1, &mo, &c, &d2, &e2) == 0) { l.coreOff = co; l.memOff = mo; }
        } else { if (N.GetGpcOff) N.GetGpcOff(d, &l.coreOff); if (N.GetMemOff) N.GetMemOff(d, &l.memOff); }
    }
    if (what & GL_PCIE) { if (N.GetPcieGen) N.GetPcieGen(d, &l.pcieGen); if (N.GetPcieWidth) N.GetPcieWidth(d, &l.pcieWidth); }
    l.lastErr = err;
    l.ok = err == 0;
    if (l.ok && (what & GL_BASIC)) l.have = GV_TEMP | GV_CORE | GV_MEM | GV_POWERW | GV_LOAD | GV_VRAM | GV_LIMIT | (g.fanCount ? GV_FANPCT : 0);
}

// Clock ceiling: the supported graphics clocks at the top memory clock, and a lock between the lowest step and the chosen one.
// With a negative offset this gives the flat "capped clock, lower voltage" curve many undervolts aim for.
int nv_clock_steps(GpuInfo& g, u32* out, int cap) {
    if (g.vtKind >= VT_AMD || !N.ok || !g.nvDev || !N.GetSupMem || !N.GetSupGfx) return 0;
    u32 mc = 16, mem[16] = {};
    if (N.GetSupMem(g.nvDev, &mc, mem) != 0 || !mc) return 0;
    u32 top = 0; for (u32 i = 0; i < mc; i++) if (mem[i] > top) top = mem[i];
    static u32 all[256]; u32 n = 256;
    if (N.GetSupGfx(g.nvDev, top, &n, all) != 0 || !n) return 0;
    for (u32 i = 1; i < n; i++) { u32 v = all[i]; int k = (int)i - 1; while (k >= 0 && all[k] > v) { all[k + 1] = all[k]; k--; } all[k + 1] = v; }   // ascending
    int m = 0; for (u32 i = 0; i < n && m < cap; i++) if (i == 0 || all[i] != all[i - 1]) out[m++] = all[i];
    return m;
}
int nv_lock_clock(GpuInfo& g, u32 minMHz, u32 maxMHz) { return (g.vtKind < VT_AMD && N.ok && N.SetLocked && g.nvDev) ? N.SetLocked(g.nvDev, minMHz, maxMHz) : -1; }
int nv_lock_reset(GpuInfo& g) { return (g.vtKind < VT_AMD && N.ok && N.ResetLocked && g.nvDev) ? N.ResetLocked(g.nvDev) : -1; }
int nv_set_offsets(GpuInfo& g, int core, int mem) {
    if (!g.canOffsets) return -1;
    if (g.vtKind >= VT_AMD) return vt_set_offsets(g, core, mem);
    if (g.offsetsVia == 2) return NA.ok ? nvapi_write(g.nvapiGpu, g.nvapiVer, core, true, mem, g.memOffMax > g.memOffMin) : -1;
    if (!N.ok) return -1;
    int r = N.SetGpcOff(g.nvDev, core);
    if (r == 0 && g.memOffMax > g.memOffMin) r = N.SetMemOff(g.nvDev, mem);
    return r;
}
int nv_set_power(GpuInfo& g, u32 mW) { if (g.vtKind >= VT_AMD) return vt_set_power(g, mW); return (N.ok && g.canPower) ? N.SetLimit(g.nvDev, mW) : -1; }
int nv_set_fan(GpuInfo& g, u32 fan, u32 pct) { if (g.vtKind >= VT_AMD) return vt_set_fan(g, fan, pct); return (N.ok && g.canFan) ? N.SetFan(g.nvDev, fan, pct) : -1; }
int nv_fan_auto(GpuInfo& g, u32 fan) { if (g.vtKind >= VT_AMD) return vt_fan_auto(g, fan); return (N.ok && g.canFan) ? N.SetFanAuto(g.nvDev, fan) : -1; }

// ---------------------------------------------------------------- GPUs: Windows' own readings (D3DKMT)
// D3DKMTQueryAdapterInfo with the adapter perf-data queries is the source of Task Manager's GPU temperature.
// Any vendor's driver can fill it, so it covers AMD and Intel cards (and NVIDIA without NVIDIA's library).
// Values and layouts from d3dkmthk.h (Windows Driver Kit); sizes checked below.
typedef u32 D3DKMT_HANDLE;
struct KmtAdapterInfo { D3DKMT_HANDLE hAdapter; LUID luid; ULONG numSources; BOOL moveRegions; };
struct KmtEnum2 { ULONG num; KmtAdapterInfo* adapters; };
struct KmtQuery { D3DKMT_HANDLE hAdapter; UINT type; void* data; UINT size; };
struct KmtDeviceIds { UINT physIndex, ven, dev, subVen, subSys, rev, bus; };
struct alignas(8) KmtAdapterPerf { UINT physIndex; u64 memHz, memHzMax, memHzMaxOC, memBytes, pcieBytes; ULONG fanRpm, power, temp; BYTE powered; };
struct alignas(8) KmtAdapterCaps { UINT physIndex; u64 maxMemBw, maxPcieBw; ULONG maxFanRpm, tempMax, tempWarn; };
struct alignas(8) KmtNodePerf { UINT node, physIndex; u64 hz, hzMax, hzMaxOC; ULONG mv, mvMax, mvMaxOC; u64 maxLatency, reserved; };
static_assert(sizeof(KmtAdapterInfo) == 20, "D3DKMT_ADAPTERINFO");
static_assert(sizeof(KmtEnum2) == 16, "D3DKMT_ENUMADAPTERS2");
static_assert(sizeof(KmtQuery) == 24, "D3DKMT_QUERYADAPTERINFO");
static_assert(sizeof(KmtDeviceIds) == 28, "D3DKMT_QUERY_DEVICE_IDS");
static_assert(sizeof(KmtAdapterPerf) == 64, "D3DKMT_ADAPTER_PERFDATA");
static_assert(sizeof(KmtAdapterCaps) == 40, "D3DKMT_ADAPTER_PERFDATACAPS");
static_assert(sizeof(KmtNodePerf) == 64, "D3DKMT_NODE_PERFDATA");
enum { KMTQAI_DEVICEIDS = 31, KMTQAI_NODEPERF = 61, KMTQAI_ADAPTERPERF = 62, KMTQAI_ADAPTERPERF_CAPS = 63 };
typedef LONG (WINAPI *KmtEnumAdapters2_t)(KmtEnum2*);
typedef LONG (WINAPI *KmtQueryAdapterInfo_t)(const KmtQuery*);
typedef LONG (WINAPI *KmtCloseAdapter_t)(const D3DKMT_HANDLE*);
static struct { KmtEnumAdapters2_t enumA; KmtQueryAdapterInfo_t query; KmtCloseAdapter_t close; } K;

static bool kmt_query(D3DKMT_HANDLE h, UINT type, void* data, UINT size) {
    KmtQuery q = {h, type, data, size};
    return K.query(&q) >= 0;
}

static void kmt_attach(GpuInfo* g, int n) {
    HMODULE gdi = sys_dll(L"gdi32.dll");
    K.enumA = load_fn<KmtEnumAdapters2_t>(gdi, "D3DKMTEnumAdapters2");
    K.query = load_fn<KmtQueryAdapterInfo_t>(gdi, "D3DKMTQueryAdapterInfo");
    K.close = load_fn<KmtCloseAdapter_t>(gdi, "D3DKMTCloseAdapter");
    if (!K.enumA || !K.query || !K.close) return;
    KmtEnum2 e = {0, 0};
    if (K.enumA(&e) < 0 || !e.num || e.num > 256) return;
    e.adapters = (KmtAdapterInfo*)mem_alloc(sizeof(KmtAdapterInfo) * e.num);
    if (K.enumA(&e) < 0) { mem_free(e.adapters); return; }
    for (ULONG a = 0; a < e.num; a++) {
        D3DKMT_HANDLE h = e.adapters[a].hAdapter;
        bool kept = false;
        KmtDeviceIds ids; mem_zero(&ids, sizeof ids);
        if (kmt_query(h, KMTQAI_DEVICEIDS, &ids, sizeof ids)) {
            for (int i = 0; i < n; i++) {
                GpuInfo& x = g[i];
                // NVIDIA's library reads its cards more fully, and leaving them alone keeps a sleeping laptop GPU asleep
                if (x.kmt || (x.nv && N.ok) || x.vendorId != ids.ven || x.deviceId != ids.dev) continue;
                KmtAdapterPerf p; mem_zero(&p, sizeof p);
                if (kmt_query(h, KMTQAI_ADAPTERPERF, &p, sizeof p)) {
                    x.kmt = true; x.kmtAdapter = h; kept = true;
                    x.luidLow = e.adapters[a].luid.LowPart; x.luidHigh = e.adapters[a].luid.HighPart;
                    KmtAdapterCaps c; mem_zero(&c, sizeof c);
                    if (kmt_query(h, KMTQAI_ADAPTERPERF_CAPS, &c, sizeof c)) { x.kmtFanMaxRpm = c.maxFanRpm; x.kmtTempWarnDC = c.tempWarn; }
                }
                break;
            }
        }
        if (!kept) K.close(&h);
    }
    mem_free(e.adapters);
}

static void kmt_sample(GpuInfo& g, GpuLive& l) {
    KmtAdapterPerf p; mem_zero(&p, sizeof p);
    if (!kmt_query(g.kmtAdapter, KMTQAI_ADAPTERPERF, &p, sizeof p)) { l.ok = false; l.lastErr = -2; return; }
    u32 have = l.have & GV_LOAD;   // load comes from the GPU engine counters (gpu_engine_sample)
    // A zero temperature or power is a value the driver doesn't report, not a reading.
    if (p.temp > 0 && p.temp < 1500) { l.tempC = (p.temp + 5) / 10; have |= GV_TEMP; }
    if (p.memHz || p.memHzMax) { l.memMHz = (u32)((p.memHz + 500000) / 1000000); have |= GV_MEM; }
    if (p.power > 0 && p.power <= 2000) { l.powerPermille = p.power; have |= GV_POWERPCT; }
    if (p.fanRpm || g.kmtFanMaxRpm) {
        l.fanRpm = p.fanRpm; have |= GV_FANRPM;
        if (g.kmtFanMaxRpm) { u32 pct = p.fanRpm * 100u / g.kmtFanMaxRpm; l.fanPct[0] = pct > 100 ? 100 : pct; have |= GV_FANPCT; }
    }
    // Engine clock: node 0 is the 3D engine. The structure grew a Reserved field; older Windows wants the
    // shorter size. Each card remembers the size that worked; a card whose driver refuses both is asked
    // again only now and then.
    if (g.kmtNodeFails < 3 || (++g.kmtNodeFails % 30) == 0) {
        KmtNodePerf nd; mem_zero(&nd, sizeof nd);
        UINT sizes[2] = {sizeof(KmtNodePerf), sizeof(KmtNodePerf) - 8};
        bool ok = false;
        for (int k = 0; k < 2 && !ok; k++) {
            if (g.kmtNodeSize && g.kmtNodeSize != (int)sizes[k]) continue;
            if (kmt_query(g.kmtAdapter, KMTQAI_NODEPERF, &nd, sizes[k])) { ok = true; g.kmtNodeSize = (int)sizes[k]; }
        }
        if (ok) g.kmtNodeFails = 0; else if (g.kmtNodeFails < 3) g.kmtNodeFails++;
        if (ok && (nd.hz || nd.hzMax)) { l.coreMHz = (u32)((nd.hz + 500000) / 1000000); have |= GV_CORE; }
    }
    l.have = have; l.ok = true; l.lastErr = 0;
}

// GPU load, the way Task Manager shows it: the "GPU Engine" counters, 3D engines summed per adapter.
// Instance names look like pid_1234_luid_0x00000000_0x0000D1A3_phys_0_eng_0_engtype_3D. That counter set
// has an instance per process and engine, and collecting it can take a while, so a worker thread does it.
static struct {
    SRWLOCK lock; HANDLE thread, wake; volatile LONG stop, want, intervalMs;
    int n; u32 lo[MAX_GPUS]; u32 hi[MAX_GPUS]; bool use[MAX_GPUS];      // which adapters to sum (UI writes)
    u32 load[MAX_GPUS]; bool seen[MAX_GPUS]; u64 seq;                    // results (worker writes)
    bool started;
} GE;
static bool hex_after(const wchar_t* s, const wchar_t* tag, u32* out, const wchar_t** end) {
    const wchar_t* p = wfind_ci(s, tag);
    if (!p) return false;
    p += wlen(tag);
    u32 v = 0; int k = 0;
    for (; k < 8; k++) {
        wchar_t ch = p[k]; u32 d;
        if (ch >= '0' && ch <= '9') d = ch - '0'; else if (ch >= 'a' && ch <= 'f') d = ch - 'a' + 10; else if (ch >= 'A' && ch <= 'F') d = ch - 'A' + 10; else break;
        v = (v << 4) | d;
    }
    if (!k) return false;
    *out = v; *end = p + k;
    return true;
}
static DWORD WINAPI gpu_engine_worker(void*) {
    HANDLE q = 0, c = 0; int samples = 0; u64 idleSince = 0;
    while (!GE.stop) {
        if (!GE.want) {
            if (q && GetTickCount64() - idleSince > 15000) {   // release when not needed; old loads don't carry over
                P.close(q); q = 0; samples = 0;
                AcquireSRWLockExclusive(&GE.lock); GE.seq = 0; ReleaseSRWLockExclusive(&GE.lock);
            }
            WaitForSingleObject(GE.wake, 5000);
            continue;
        }
        idleSince = GetTickCount64();
        if (!q) {
            if (P.open(0, 0, &q) != 0) { q = 0; WaitForSingleObject(GE.wake, 5000); continue; }
            if (P.add(q, L"\\GPU Engine(*engtype_3D)\\Utilization Percentage", 0, &c) != 0) { P.close(q); q = 0; GE.want = 0; continue; }
            samples = 0;
        }
        if (P.collect(q) == 0 && ++samples >= 2) {
            DWORD bytes = 0, count = 0;
            if (P.array(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, 0) == PDH_MORE_DATA && bytes) {
                bytes += 4096;
                PdhItem* items = (PdhItem*)mem_alloc(bytes);
                if (P.array(c, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, items) == 0) {
                    u32 lo[MAX_GPUS], hi[MAX_GPUS]; bool use[MAX_GPUS]; int n;
                    AcquireSRWLockExclusive(&GE.lock);
                    n = GE.n; for (int i = 0; i < n; i++) { lo[i] = GE.lo[i]; hi[i] = GE.hi[i]; use[i] = GE.use[i]; }
                    ReleaseSRWLockExclusive(&GE.lock);
                    double sum[MAX_GPUS] = {0}; bool seen[MAX_GPUS] = {false};
                    for (DWORD k = 0; k < count; k++) {
                        if (items[k].status > 1 || !items[k].name) continue;
                        u32 h = 0, l = 0; const wchar_t* e = 0;
                        if (!hex_after(items[k].name, L"luid_0x", &h, &e) || !hex_after(e, L"_0x", &l, &e)) continue;
                        for (int i = 0; i < n; i++) if (use[i] && lo[i] == l && hi[i] == h) { sum[i] += items[k].d; seen[i] = true; break; }
                    }
                    AcquireSRWLockExclusive(&GE.lock);
                    for (int i = 0; i < n; i++) { double v = sum[i] > 100 ? 100 : sum[i]; GE.load[i] = (u32)(v + 0.5); GE.seen[i] = seen[i]; }
                    GE.seq++;
                    ReleaseSRWLockExclusive(&GE.lock);
                }
                mem_free(items);
            }
        }
        WaitForSingleObject(GE.wake, (DWORD)(GE.intervalMs > 0 ? GE.intervalMs : 1000));
    }
    if (q) P.close(q);
    return 0;
}
void gpu_engine_sample(GpuInfo* g, GpuLive* l, int n, int intervalSec) {
    bool any = false;
    for (int i = 0; i < n; i++) if (g[i].kmt && !(g[i].nv && N.ok)) any = true;
    if (!any) return;
    if (!GE.started) {
        if (!pdh_load()) return;   // loads PDH on this thread, so the worker only calls it
        GE.started = true;
        InitializeSRWLock(&GE.lock);
        GE.wake = CreateEventW(0, FALSE, FALSE, 0);
        DWORD id = 0;
        GE.thread = GE.wake ? CreateThread(0, 0, gpu_engine_worker, 0, 0, &id) : 0;
        if (GE.thread) SetThreadPriority(GE.thread, THREAD_PRIORITY_BELOW_NORMAL);
    }
    if (!GE.thread) return;
    GE.intervalMs = (intervalSec < 1 ? 1 : intervalSec) * 1000;
    AcquireSRWLockExclusive(&GE.lock);
    if (n > MAX_GPUS) n = MAX_GPUS;
    GE.n = n;
    for (int i = 0; i < n; i++) { GE.lo[i] = g[i].luidLow; GE.hi[i] = (u32)g[i].luidHigh; GE.use[i] = g[i].kmt && !(g[i].nv && N.ok); }
    if (GE.seq) for (int i = 0; i < n; i++) {
        if (!GE.use[i]) continue;
        if (GE.seen[i]) { l[i].loadPct = GE.load[i]; l[i].have |= GV_LOAD; } else l[i].have &= ~GV_LOAD;
    }
    ReleaseSRWLockExclusive(&GE.lock);
    if (!GE.want) { GE.want = 1; SetEvent(GE.wake); }
}
void gpu_engine_idle() { GE.want = 0; }
void gpu_engine_close() {
    if (!GE.thread) return;
    GE.stop = 1; SetEvent(GE.wake);
    WaitForSingleObject(GE.thread, 2000);
    CloseHandle(GE.thread); GE.thread = 0;
}

// ---------------------------------------------------------------- CPU package power: Energy Meter Interface
// Windows exposes energy meters through the EMI device interface (emi.h). On Intel PCs with Windows 11 the
// processor's own driver publishes the RAPL counters there (channel RAPL_Package0_PKG), readable without
// administrator rights. Energy is in picowatt-hours, time in 100 ns units.
typedef DWORD (WINAPI *CM_Get_Device_Interface_List_SizeW_t)(ULONG*, GUID*, LPCWSTR, ULONG);
typedef DWORD (WINAPI *CM_Get_Device_Interface_ListW_t)(GUID*, LPCWSTR, WCHAR*, ULONG, ULONG);
#define IOCTL_EMI_GET_VERSION       0x224000   // CTL_CODE(FILE_DEVICE_UNKNOWN, 0, METHOD_BUFFERED, FILE_READ_ACCESS)
#define IOCTL_EMI_GET_METADATA_SIZE 0x224004
#define IOCTL_EMI_GET_METADATA      0x224008
#define IOCTL_EMI_GET_MEASUREMENT   0x22400C
static struct { HANDLE h; int ver, ch, chCount; u64 lastE, lastT; bool have, tried; double lastW; } E;

static bool emi_try(const wchar_t* path) {
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, 0, OPEN_EXISTING, 0, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD got = 0; u16 ver = 0; u32 msz = 0;
    bool ok = DeviceIoControl(h, IOCTL_EMI_GET_VERSION, 0, 0, &ver, sizeof ver, &got, 0) && ver >= 1 &&
              DeviceIoControl(h, IOCTL_EMI_GET_METADATA_SIZE, 0, 0, &msz, sizeof msz, &got, 0) && msz >= 8 && msz <= 65536;
    int ch = -1, count = 0;
    if (ok) {
        u8* md = (u8*)mem_alloc(msz);
        if (DeviceIoControl(h, IOCTL_EMI_GET_METADATA, 0, 0, md, msz, &got, 0) && got <= msz) ch = emi_pkg_channel(md, got, ver, &count);
        mem_free(md);
    }
    if (!ok || ch < 0) { CloseHandle(h); return false; }
    E.h = h; E.ver = ver; E.ch = ch; E.chCount = count; E.have = false;
    return true;
}
bool cpu_energy_open() {
    if (E.h) return true;
    if (E.tried) return false;
    E.tried = true;
    HMODULE cfg = sys_dll(L"cfgmgr32.dll");
    auto size = load_fn<CM_Get_Device_Interface_List_SizeW_t>(cfg, "CM_Get_Device_Interface_List_SizeW");
    auto list = load_fn<CM_Get_Device_Interface_ListW_t>(cfg, "CM_Get_Device_Interface_ListW");
    if (!size || !list) return false;
    GUID meter = {0x45BD8344, 0x7ED6, 0x49CF, {0xA4, 0x40, 0xC2, 0x76, 0xC9, 0x33, 0xB0, 0x53}};   // GUID_DEVICE_ENERGY_METER
    ULONG len = 0;
    if (size(&len, &meter, 0, 0) != 0 || len < 2 || len > 1u << 20) return false;
    WCHAR* buf = (WCHAR*)mem_alloc(len * sizeof(WCHAR));
    if (list(&meter, 0, buf, len, 0) == 0)
        for (WCHAR* p = buf; *p && !E.h; p += wlen(p) + 1) emi_try(p);
    mem_free(buf);
    return E.h != 0;
}
bool cpu_energy_sample(double* watts) {
    if (!E.h && !cpu_energy_open()) return false;
    u8 local[64 * 16];
    DWORD want = (DWORD)(E.ver == 1 ? 16 : 16 * E.chCount), got = 0;
    u8* buf = want <= sizeof local ? local : (u8*)mem_alloc(want);
    bool read = DeviceIoControl(E.h, IOCTL_EMI_GET_MEASUREMENT, 0, 0, buf, want, &got, 0) && got >= (DWORD)(16 * E.ch + 16);
    u64 e = read ? emi_rd64(buf + 16 * E.ch) : 0, t = read ? emi_rd64(buf + 16 * E.ch + 8) : 0;
    if (buf != local) mem_free(buf);
    if (!read) return false;
    bool ok = false;
    double w = 0;
    if (E.have && emi_watts(E.lastE, E.lastT, e, t, &w)) { E.lastW = w; ok = true; }
    else if (E.have && t == E.lastT && E.lastW > 0) ok = true;   // same sample as last time: keep the last value
    if (t != E.lastT) { E.lastE = e; E.lastT = t; }
    E.have = true;
    if (ok) *watts = E.lastW;
    return ok;
}
void cpu_energy_close() { if (E.h) CloseHandle(E.h); E.h = 0; E.have = false; E.tried = false; }
