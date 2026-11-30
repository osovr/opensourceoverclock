// AMD and Intel graphics tuning through the vendors' own user-mode libraries (no kernel driver of ours):
//  - AMD: atiadlxx.dll (ADL, "AMD Display Library"), Overdrive8. Clock limits, power limit and fan curve.
//  - Intel: ControlLib.dll (IGCL, "Intel Graphics Control Library"). Frequency offset, power limit and fan.
// Both libraries are loaded only when a card of that vendor is present, and every entry point is looked up by
// name, so a driver without a function simply turns that control off. Structure layouts are in gpuvendor.h.
#include "win.h"
#include "hw.h"
#include "gpuvendor.h"

template <class F> static F fnp(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }

// Error codes handed back to the page: 0x7000'0000 | kind << 16 | low 16 bits of the vendor's own code.
static int vt_err(int kind, int code) { return 0x70000000 | (kind << 16) | (code & 0xFFFF); }
enum { E_NOLIB = 0x7001, E_NODEV = 0x7002, E_DISABLED = 0x7003, E_NOCTRL = 0x7004, E_NOTUNING = 0x7005 };

const wchar_t* vt_error_text(int code) {
    if (code < 0x70000000) return L"";
    int kind = (code >> 16) & 0xFF, c = code & 0xFFFF;
    if (c == E_NOLIB) return kind == VT_AMD ? L"AMD's driver library (atiadlxx.dll) isn't installed." : L"Intel's control library (ControlLib.dll) isn't installed.";
    if (c == E_NODEV) return L"The driver library doesn't list this card.";
    if (c == E_DISABLED) return L"Overdrive is switched off. Turn on manual tuning in AMD Software first.";
    if (c == E_NOCTRL) return L"The driver doesn't offer a control for this.";
    if (c == E_NOTUNING) return L"The driver doesn't allow tuning on this card.";
    if (kind == VT_AMD) {   // ADL: the code is the negated ADL_ERR_* value
        switch (c) {
            case 3: case 4: return L"AMD's driver rejected the value.";
            case 8: return L"AMD's driver doesn't support this on this card.";
            case 10: return L"The card is disabled.";
            case 23: return L"AMD's driver needs administrator rights for this.";
            case 26: case 27: return L"AMD's driver is busy. Try again in a moment.";
            default: return L"AMD's driver reported an error.";
        }
    }
    switch (c | 0x40000000) {   // IGCL result, low 16 bits
        case 0x40000003: return L"The Intel card stopped responding.";
        case 0x40000006: return L"Intel's driver needs administrator rights for this.";
        case 0x40000007: return L"Intel's driver says this isn't available.";
        case 0x4000000a: return L"Intel's driver doesn't support this on this card.";
        case 0x4000000b: return L"Intel's driver rejected the value.";
        default: return L"Intel's driver reported an error.";
    }
}

// ------------------------------------------------------------------------------------------------ AMD
typedef void* (__stdcall *AdlAlloc_t)(int);
typedef int (*AdlCreate_t)(AdlAlloc_t, int, void**);
typedef int (*AdlDestroy_t)(void*);
typedef int (*AdlNumAdapters_t)(void*, int*);
typedef int (*AdlAdapterInfo_t)(void*, AdlAdapterInfo*, int);
typedef int (*AdlOdCaps_t)(void*, int, int*, int*, int*);
typedef int (*AdlOd8Init_t)(void*, int, AdlOd8Init*);
typedef int (*AdlOd8Cur_t)(void*, int, AdlOd8Current*);
typedef int (*AdlOd8Set_t)(void*, int, AdlOd8Set*, AdlOd8Current*);

static struct AdlLib {
    HMODULE dll; bool tried, ok; void* ctx;
    AdlDestroy_t destroy; AdlOdCaps_t caps; AdlOd8Init_t init; AdlOd8Cur_t cur; AdlOd8Set_t set;
    AdlOd8Init initTbl[MAX_GPUS]; int initOf[MAX_GPUS]; int nInit;   // per tuned card, found by vtIndex
} A;

static void* __stdcall adl_alloc(int n) { return HeapAlloc(GetProcessHeap(), 0, (SIZE_T)(n > 0 ? n : 1)); }

static AdlOd8Init* adl_init_of(const GpuInfo& g) {
    for (int i = 0; i < A.nInit; i++) if (A.initOf[i] == g.vtIndex) return &A.initTbl[i];
    return 0;
}
static bool adl_has(const AdlOd8Init& t, int id) {
    if (id >= t.count || id >= VT_OD8_ID_MAX) return false;
    const AdlOd8Range& r = t.tbl[id];
    return r.featureID != 0 && (t.caps & r.featureID) && r.maxValue > r.minValue;
}

static void adl_attach(GpuInfo* g, int n) {
    int want = 0; for (int i = 0; i < n; i++) if (g[i].vendorId == 0x1002) want++;
    if (!want) return;
    A.tried = true;
    A.dll = LoadLibraryExW(L"atiadlxx.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!A.dll) { for (int i = 0; i < n; i++) if (g[i].vendorId == 0x1002) g[i].vtErr = vt_err(VT_AMD, E_NOLIB); return; }
    AdlCreate_t create = fnp<AdlCreate_t>(A.dll, "ADL2_Main_Control_Create");
    AdlNumAdapters_t numA = fnp<AdlNumAdapters_t>(A.dll, "ADL2_Adapter_NumberOfAdapters_Get");
    AdlAdapterInfo_t info = fnp<AdlAdapterInfo_t>(A.dll, "ADL2_Adapter_AdapterInfo_Get");
    A.destroy = fnp<AdlDestroy_t>(A.dll, "ADL2_Main_Control_Destroy");
    A.caps = fnp<AdlOdCaps_t>(A.dll, "ADL2_Overdrive_Caps");
    A.init = fnp<AdlOd8Init_t>(A.dll, "ADL2_Overdrive8_Init_Setting_Get");
    A.cur = fnp<AdlOd8Cur_t>(A.dll, "ADL2_Overdrive8_Current_Setting_Get");
    A.set = fnp<AdlOd8Set_t>(A.dll, "ADL2_Overdrive8_Setting_Set");
    if (!create || !numA || !info || !A.caps || !A.init || !A.cur || !A.set || create(adl_alloc, 1, &A.ctx) != 0) {
        for (int i = 0; i < n; i++) if (g[i].vendorId == 0x1002) g[i].vtErr = vt_err(VT_AMD, E_NOCTRL);
        return;
    }
    A.ok = true;
    int count = 0;
    if (numA(A.ctx, &count) != 0 || count <= 0 || count > 256) return;
    AdlAdapterInfo* ai = (AdlAdapterInfo*)HeapAlloc(GetProcessHeap(), 0x8 /*HEAP_ZERO_MEMORY*/, (SIZE_T)count * sizeof(AdlAdapterInfo));
    if (!ai) return;
    if (info(A.ctx, ai, count * (int)sizeof(AdlAdapterInfo)) == 0) {
        // One graphics card can appear once per display, so keep one entry per PCI bus number, in order.
        int bus[16]; int nb = 0;
        bool used[MAX_GPUS] = {false};
        for (int k = 0; k < count && nb < 16; k++) {
            if (ai[k].iVendorID != 0x1002) continue;
            bool seen = false; for (int b = 0; b < nb; b++) if (bus[b] == ai[k].iBusNumber) seen = true;
            if (seen) continue;
            bus[nb++] = ai[k].iBusNumber;
            u32 dev = adl_pnp_device(ai[k].strPNPString);
            int slot = -1;
            for (int i = 0; i < n; i++) if (!used[i] && g[i].vendorId == 0x1002 && (!dev || g[i].deviceId == dev)) { slot = i; break; }
            if (slot < 0) continue;
            used[slot] = true;
            GpuInfo& x = g[slot];
            int supported = 0, enabled = 0, version = 0;
            if (A.caps(A.ctx, ai[k].iAdapterIndex, &supported, &enabled, &version) != 0 || !supported || version < 8) { x.vtErr = vt_err(VT_AMD, E_NOTUNING); continue; }
            if (!enabled) { x.vtErr = vt_err(VT_AMD, E_DISABLED); continue; }
            if (A.nInit >= MAX_GPUS) continue;
            AdlOd8Init* t = &A.initTbl[A.nInit];
            mem_zero(t, sizeof *t);
            int r = A.init(A.ctx, ai[k].iAdapterIndex, t);
            if (r != 0) { x.vtErr = vt_err(VT_AMD, -r); continue; }
            A.initOf[A.nInit++] = ai[k].iAdapterIndex;
            x.vtKind = VT_AMD; x.vtIndex = ai[k].iAdapterIndex;
            if (adl_has(*t, VT_OD8_GFXCLK_FMAX)) {
                const AdlOd8Range& c = t->tbl[VT_OD8_GFXCLK_FMAX];
                x.canOffsets = true; x.offsetsVia = 3; x.vtCoreDef = c.defaultValue;
                x.coreOffMin = od8_to_offset(c.minValue, c.defaultValue); x.coreOffMax = od8_to_offset(c.maxValue, c.defaultValue);
                x.maxCoreMHz = (u32)c.defaultValue;
                if (adl_has(*t, VT_OD8_UCLK_FMAX)) {
                    const AdlOd8Range& m = t->tbl[VT_OD8_UCLK_FMAX];
                    x.vtMemDef = m.defaultValue;
                    x.memOffMin = od8_to_offset(m.minValue, m.defaultValue); x.memOffMax = od8_to_offset(m.maxValue, m.defaultValue);
                }
            }
            if (adl_has(*t, VT_OD8_POWER_PERCENTAGE)) {
                const AdlOd8Range& p = t->tbl[VT_OD8_POWER_PERCENTAGE];
                x.canPower = true; x.powerPct = true;
                x.powMinMW = od8_pct_to_mw(p.minValue); x.powMaxMW = od8_pct_to_mw(p.maxValue); x.powDefMW = od8_pct_to_mw(p.defaultValue);
            }
            if (adl_has(*t, VT_OD8_FAN_CURVE_T1) && adl_has(*t, VT_OD8_FAN_CURVE_S1)) {
                const AdlOd8Range& t0 = t->tbl[VT_OD8_FAN_CURVE_T1];
                const AdlOd8Range& t4 = t->tbl[VT_OD8_FAN_CURVE_T1 + 2 * (VT_OD8_FAN_CURVE_PTS - 1)];
                const AdlOd8Range& s0 = t->tbl[VT_OD8_FAN_CURVE_S1];
                const AdlOd8Range& s4 = t->tbl[VT_OD8_FAN_CURVE_S1 + 2 * (VT_OD8_FAN_CURVE_PTS - 1)];
                x.vtFanT0 = t0.minValue; x.vtFanT1 = t4.maxValue; x.vtFanS0 = s0.minValue; x.vtFanS1 = s4.maxValue;
                x.canFan = true; x.fanCount = 1;
                x.fanMin = (u32)(s0.minValue > 0 ? s0.minValue : 0); if (x.fanMin < 20) x.fanMin = 20;
                x.fanMax = (u32)(s4.maxValue > 0 ? s4.maxValue : 100);
            }
            if (!x.canOffsets && !x.canPower && !x.canFan) x.vtErr = vt_err(VT_AMD, E_NOTUNING);
        }
    }
    HeapFree(GetProcessHeap(), 0, ai);
}

// One Overdrive8 write: only the entries asked for are marked requested.
static int adl_apply(const GpuInfo& g, const int* ids, const int* vals, const bool* reset, int n) {
    if (!A.ok) return vt_err(VT_AMD, E_NOLIB);
    AdlOd8Init* t = adl_init_of(g); if (!t) return vt_err(VT_AMD, E_NODEV);
    static AdlOd8Set s; static AdlOd8Current c;
    mem_zero(&s, sizeof s); mem_zero(&c, sizeof c);
    s.count = t->count > VT_OD8_ID_MAX ? VT_OD8_ID_MAX : t->count;
    for (int i = 0; i < n; i++) {
        if (ids[i] >= s.count) return vt_err(VT_AMD, E_NOCTRL);
        s.tbl[ids[i]].value = vals[i]; s.tbl[ids[i]].requested = 1; s.tbl[ids[i]].reset = reset && reset[i] ? 1 : 0;
    }
    int r = A.set(A.ctx, g.vtIndex, &s, &c);
    return r == 0 || r == 1 ? 0 : vt_err(VT_AMD, -r);
}

// ---------------------------------------------------------------------------------------------- Intel
typedef u32 (*CtlInit_t)(IgclInitArgs*, void**);
typedef u32 (*CtlClose_t)(void*);
typedef u32 (*CtlEnum_t)(void*, u32*, void**);
typedef u32 (*CtlProps_t)(void*, IgclAdapterProps*);
typedef u32 (*CtlOcProps_t)(void*, IgclOcProps*);
typedef u32 (*CtlHandle_t)(void*);
typedef u32 (*CtlGetD_t)(void*, double*);
typedef u32 (*CtlSetD_t)(void*, double);
typedef u32 (*CtlEnumFans_t)(void*, u32*, void**);
typedef u32 (*CtlFanProps_t)(void*, IgclFanProps*);
typedef u32 (*CtlFanFixed_t)(void*, const IgclFanSpeed*);
typedef u32 (*CtlFanTable_t)(void*, const IgclFanTable*);

static struct IgclLib {
    HMODULE dll; bool tried, ok; void* api;
    CtlClose_t close; CtlHandle_t waiver, fanDefault;
    CtlGetD_t getOff, getPow, getVolt; CtlSetD_t setOff, setPow, setVolt; CtlFanFixed_t fanFixed; CtlFanTable_t fanTable;
    int powUnits[MAX_GPUS]; void* powOf[MAX_GPUS]; int nPow;
    bool fanFixedOk[MAX_GPUS], fanTableOk[MAX_GPUS]; void* fanOf[MAX_GPUS]; int nFan;
} I;

static int igcl_units_of(const GpuInfo& g) { for (int i = 0; i < I.nPow; i++) if (I.powOf[i] == g.vtHandle) return I.powUnits[i]; return IGCL_UNITS_WATTS; }
static int igcl_fan_slot(const GpuInfo& g) { for (int i = 0; i < I.nFan; i++) if (I.fanOf[i] == g.vtFan) return i; return -1; }

static void igcl_attach(GpuInfo* g, int n) {
    int want = 0; for (int i = 0; i < n; i++) if (g[i].vendorId == 0x8086) want++;
    if (!want) return;
    I.tried = true;
    // Only the system folder (the graphics driver puts it there). Never this program's own folder: a file dropped next to the program would run inside it.
    I.dll = LoadLibraryExW(L"ControlLib.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!I.dll) { for (int i = 0; i < n; i++) if (g[i].vendorId == 0x8086) g[i].vtErr = vt_err(VT_INTEL, E_NOLIB); return; }
    CtlInit_t init = fnp<CtlInit_t>(I.dll, "ctlInit");
    CtlEnum_t enumDev = fnp<CtlEnum_t>(I.dll, "ctlEnumerateDevices");
    CtlProps_t devProps = fnp<CtlProps_t>(I.dll, "ctlGetDeviceProperties");
    CtlOcProps_t ocProps = fnp<CtlOcProps_t>(I.dll, "ctlOverclockGetProperties");
    CtlEnumFans_t enumFans = fnp<CtlEnumFans_t>(I.dll, "ctlEnumFans");
    CtlFanProps_t fanProps = fnp<CtlFanProps_t>(I.dll, "ctlFanGetProperties");
    I.close = fnp<CtlClose_t>(I.dll, "ctlClose");
    I.waiver = fnp<CtlHandle_t>(I.dll, "ctlOverclockWaiverSet");
    I.getOff = fnp<CtlGetD_t>(I.dll, "ctlOverclockGpuFrequencyOffsetGet");
    I.setOff = fnp<CtlSetD_t>(I.dll, "ctlOverclockGpuFrequencyOffsetSet");
    I.getVolt = fnp<CtlGetD_t>(I.dll, "ctlOverclockGpuVoltageOffsetGet");
    I.setVolt = fnp<CtlSetD_t>(I.dll, "ctlOverclockGpuVoltageOffsetSet");
    I.getPow = fnp<CtlGetD_t>(I.dll, "ctlOverclockPowerLimitGet");
    I.setPow = fnp<CtlSetD_t>(I.dll, "ctlOverclockPowerLimitSet");
    I.fanDefault = fnp<CtlHandle_t>(I.dll, "ctlFanSetDefaultMode");
    I.fanFixed = fnp<CtlFanFixed_t>(I.dll, "ctlFanSetFixedSpeedMode");
    I.fanTable = fnp<CtlFanTable_t>(I.dll, "ctlFanSetSpeedTableMode");
    IgclInitArgs a; mem_zero(&a, sizeof a);
    a.Size = sizeof a; a.AppVersion = (1u << 16) | 1u;
    if (!init || !enumDev || !devProps || !ocProps || init(&a, &I.api) != 0 || !I.api) {
        for (int i = 0; i < n; i++) if (g[i].vendorId == 0x8086) g[i].vtErr = vt_err(VT_INTEL, E_NOCTRL);
        return;
    }
    I.ok = true;
    void* dev[8]; u32 count = 8;
    if (enumDev(I.api, &count, dev) != 0 || count == 0) return;
    if (count > 8) count = 8;
    bool used[MAX_GPUS] = {false};
    for (u32 k = 0; k < count; k++) {
        IgclAdapterProps p; mem_zero(&p, sizeof p);
        u8 luid[16] = {0};
        p.Size = sizeof p; p.pDeviceID = luid; p.device_id_size = 8;
        if (devProps(dev[k], &p) != 0 || p.pci_vendor_id != 0x8086) continue;
        int slot = -1;
        for (int i = 0; i < n; i++) if (!used[i] && g[i].vendorId == 0x8086 && g[i].deviceId == p.pci_device_id) { slot = i; break; }
        if (slot < 0) continue;
        used[slot] = true;
        GpuInfo& x = g[slot];
        IgclOcProps oc; mem_zero(&oc, sizeof oc); oc.Size = sizeof oc;
        u32 r = ocProps(dev[k], &oc);
        if (r != 0) { x.vtErr = vt_err(VT_INTEL, (int)r); continue; }
        x.vtKind = VT_INTEL; x.vtHandle = dev[k];
        if (!oc.bSupported) x.vtErr = vt_err(VT_INTEL, E_NOTUNING);
        else {
            if (oc.gpuFreq.bSupported && oc.gpuFreq.max > oc.gpuFreq.min && I.setOff && I.getOff) {
                x.canOffsets = true; x.offsetsVia = 3;
                x.coreOffMin = (int)oc.gpuFreq.min; x.coreOffMax = (int)oc.gpuFreq.max;
            }
            if (oc.power.bSupported && oc.power.max > oc.power.min && I.setPow && I.getPow &&
                (oc.power.units == IGCL_UNITS_WATTS || oc.power.units == IGCL_UNITS_MILLIWATTS) && I.nPow < MAX_GPUS) {
                x.canPower = true;
                x.powMinMW = igcl_to_mw(oc.power.min, oc.power.units); x.powMaxMW = igcl_to_mw(oc.power.max, oc.power.units);
                x.powDefMW = igcl_to_mw(oc.power.def, oc.power.units); if (!x.powDefMW) x.powDefMW = x.powMaxMW;
                I.powOf[I.nPow] = dev[k]; I.powUnits[I.nPow++] = oc.power.units;
            }
            if (oc.gpuVolt.bSupported && oc.gpuVolt.max > oc.gpuVolt.min && oc.gpuVolt.min < 0 && I.setVolt) {
                x.canVolt = true; x.voltMin = (int)oc.gpuVolt.min; x.voltMax = (int)oc.gpuVolt.max;
            }
            if (!x.canOffsets && !x.canPower && !x.canVolt) x.vtErr = vt_err(VT_INTEL, E_NOTUNING);
        }
        // Fans are separate from overclocking: a card can offer fan control even with offsets locked.
        void* fans[4]; u32 fc = 4;
        if (enumFans && fanProps && I.nFan < MAX_GPUS && enumFans(dev[k], &fc, fans) == 0 && fc > 0) {
            IgclFanProps fp; mem_zero(&fp, sizeof fp); fp.Size = sizeof fp;
            if (fanProps(fans[0], &fp) == 0 && fp.canControl) {
                bool fixed = (fp.supportedModes >> IGCL_FAN_MODE_FIXED) & 1 && I.fanFixed;
                bool table = (fp.supportedModes >> IGCL_FAN_MODE_TABLE) & 1 && I.fanTable;
                bool pct = (fp.supportedUnits >> IGCL_FAN_UNITS_PERCENT) & 1;
                if ((fixed || table) && pct && I.fanDefault) {
                    x.vtKind = VT_INTEL; x.vtFan = fans[0];
                    I.fanOf[I.nFan] = fans[0]; I.fanFixedOk[I.nFan] = fixed; I.fanTableOk[I.nFan] = table; I.nFan++;
                    x.canFan = true; x.fanCount = 1; x.fanMin = 30; x.fanMax = 100;
                }
            }
        }
    }
}

// ----------------------------------------------------------------------------------------------- shared
void vt_attach(GpuInfo* g, int n) { adl_attach(g, n); igcl_attach(g, n); }

bool vt_read_offsets(GpuInfo& g, int* core, int* mem) {
    if (g.vtKind == VT_AMD && A.ok) {
        AdlOd8Init* t = adl_init_of(g); if (!t) return false;
        static AdlOd8Current c; mem_zero(&c, sizeof c);
        if (A.cur(A.ctx, g.vtIndex, &c) != 0) return false;
        if (g.canOffsets && c.count > VT_OD8_GFXCLK_FMAX) *core = od8_to_offset(c.tbl[VT_OD8_GFXCLK_FMAX], g.vtCoreDef);
        if (g.memOffMax > g.memOffMin && c.count > VT_OD8_UCLK_FMAX) *mem = od8_to_offset(c.tbl[VT_OD8_UCLK_FMAX], g.vtMemDef);
        return true;
    }
    if (g.vtKind == VT_INTEL && I.ok && I.getOff && g.canOffsets) {
        double v = 0; if (I.getOff(g.vtHandle, &v) != 0) return false;
        *core = (int)(v < 0 ? v - 0.5 : v + 0.5); *mem = 0; return true;
    }
    return false;
}

int vt_set_offsets(GpuInfo& g, int core, int mem) {
    if (!g.canOffsets) return vt_err(g.vtKind, E_NOCTRL);
    if (g.vtKind == VT_AMD) {
        AdlOd8Init* t = adl_init_of(g); if (!t) return vt_err(VT_AMD, E_NODEV);
        int ids[2], vals[2], n = 0;
        const AdlOd8Range& c = t->tbl[VT_OD8_GFXCLK_FMAX];
        ids[n] = VT_OD8_GFXCLK_FMAX; vals[n++] = od8_from_offset(core, c.defaultValue, c.minValue, c.maxValue);
        if (g.memOffMax > g.memOffMin) {
            const AdlOd8Range& m = t->tbl[VT_OD8_UCLK_FMAX];
            ids[n] = VT_OD8_UCLK_FMAX; vals[n++] = od8_from_offset(mem, m.defaultValue, m.minValue, m.maxValue);
        }
        return adl_apply(g, ids, vals, 0, n);
    }
    if (g.vtKind == VT_INTEL && I.ok) {
        // Intel asks every overclocking user to accept its waiver once; pressing Apply on the tuning page,
        // which warns about this, is that acceptance.
        if (!g.vtWaived && I.waiver) { u32 w = I.waiver(g.vtHandle); if (w != 0) return vt_err(VT_INTEL, (int)w); g.vtWaived = true; }
        u32 r = I.setOff(g.vtHandle, (double)core);
        return r == 0 ? 0 : vt_err(VT_INTEL, (int)r);
    }
    return vt_err(g.vtKind, E_NOCTRL);
}

int vt_set_voltage(GpuInfo& g, int mV) {
    if (g.vtKind != VT_INTEL || !I.ok || !g.canVolt || !I.setVolt) return vt_err(g.vtKind, E_NOCTRL);
    if (mV < g.voltMin) mV = g.voltMin; if (mV > g.voltMax) mV = g.voltMax;
    if (!g.vtWaived && I.waiver) { u32 w = I.waiver(g.vtHandle); if (w != 0) return vt_err(VT_INTEL, (int)w); g.vtWaived = true; }
    u32 r = I.setVolt(g.vtHandle, (double)mV);
    return r == 0 ? 0 : vt_err(VT_INTEL, (int)r);
}

int vt_set_power(GpuInfo& g, u32 mW) {
    if (!g.canPower) return vt_err(g.vtKind, E_NOCTRL);
    if (g.vtKind == VT_AMD) {
        int id = VT_OD8_POWER_PERCENTAGE, v = od8_mw_to_pct(mW);
        return adl_apply(g, &id, &v, 0, 1);
    }
    if (g.vtKind == VT_INTEL && I.ok) {
        if (!g.vtWaived && I.waiver) { u32 w = I.waiver(g.vtHandle); if (w != 0) return vt_err(VT_INTEL, (int)w); g.vtWaived = true; }
        u32 r = I.setPow(g.vtHandle, igcl_from_mw(mW, igcl_units_of(g)));
        return r == 0 ? 0 : vt_err(VT_INTEL, (int)r);
    }
    return vt_err(g.vtKind, E_NOCTRL);
}

int vt_set_fan(GpuInfo& g, u32 fan, u32 pct) {
    (void)fan;
    if (!g.canFan) return vt_err(g.vtKind, E_NOCTRL);
    if (g.vtKind == VT_AMD) {
        AdlOd8Init* t = adl_init_of(g); if (!t) return vt_err(VT_AMD, E_NODEV);
        Od8FanPlan p; od8_flat_fan(p, (int)pct, g.vtFanT0, g.vtFanT1, g.vtFanS0, g.vtFanS1);
        int ids[2 * VT_OD8_FAN_CURVE_PTS], vals[2 * VT_OD8_FAN_CURVE_PTS], n = 0;
        for (int i = 0; i < VT_OD8_FAN_CURVE_PTS; i++) {
            ids[n] = VT_OD8_FAN_CURVE_T1 + 2 * i; vals[n++] = p.temp[i];
            ids[n] = VT_OD8_FAN_CURVE_S1 + 2 * i; vals[n++] = p.speed[i];
        }
        return adl_apply(g, ids, vals, 0, n);
    }
    if (g.vtKind == VT_INTEL && I.ok) {
        int s = igcl_fan_slot(g); if (s < 0) return vt_err(VT_INTEL, E_NODEV);
        u32 r;
        if (I.fanFixedOk[s]) { IgclFanSpeed sp; mem_zero(&sp, sizeof sp); sp.Size = sizeof sp; sp.speed = (int)pct; sp.units = IGCL_FAN_UNITS_PERCENT; r = I.fanFixed(g.vtFan, &sp); }
        else { IgclFanTable t; igcl_flat_table(t, (int)pct, sizeof t); r = I.fanTable(g.vtFan, &t); }
        return r == 0 ? 0 : vt_err(VT_INTEL, (int)r);
    }
    return vt_err(g.vtKind, E_NOCTRL);
}

int vt_fan_auto(GpuInfo& g, u32 fan) {
    (void)fan;
    if (!g.canFan) return vt_err(g.vtKind, E_NOCTRL);
    if (g.vtKind == VT_AMD) {
        int ids[2 * VT_OD8_FAN_CURVE_PTS], vals[2 * VT_OD8_FAN_CURVE_PTS]; bool rs[2 * VT_OD8_FAN_CURVE_PTS]; int n = 0;
        for (int i = 0; i < VT_OD8_FAN_CURVE_PTS; i++) {
            ids[n] = VT_OD8_FAN_CURVE_T1 + 2 * i; vals[n] = 0; rs[n++] = true;
            ids[n] = VT_OD8_FAN_CURVE_S1 + 2 * i; vals[n] = 0; rs[n++] = true;
        }
        return adl_apply(g, ids, vals, rs, n);
    }
    if (g.vtKind == VT_INTEL && I.ok && I.fanDefault) { u32 r = I.fanDefault(g.vtFan); return r == 0 ? 0 : vt_err(VT_INTEL, (int)r); }
    return vt_err(g.vtKind, E_NOCTRL);
}

void vt_close() {
    if (A.ok && A.destroy && A.ctx) A.destroy(A.ctx);
    A.ok = false;
    if (I.ok && I.close && I.api) I.close(I.api);
    I.ok = false;
}
