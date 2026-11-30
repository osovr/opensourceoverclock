// Vendor tuning interfaces for AMD (ADL Overdrive8) and Intel (IGCL, "Intel Graphics Control Library").
// Both are user-mode libraries shipped with the graphics driver, so no extra kernel driver is involved.
// This header holds the structure layouts (mirrors of AMD's adl_structures.h and Intel's igcl_api.h, checked
// against the real headers by tests/vendor_layout.cpp) and the pure conversions, so they are testable
// anywhere. The calls themselves are in gpuvendor_win.cpp.
#pragma once
#include "util.h"
#include "fanlogic.h"

enum { VT_NONE = 0, VT_NVIDIA = 1, VT_AMD = 2, VT_INTEL = 3 };

// ------------------------------------------------------------------------------------------ Intel IGCL
struct IgclInitArgs {            // ctl_init_args_t, 36 bytes
    u32 Size; u8 Version; u8 pad0[3];
    u32 AppVersion, flags, SupportedVersion;
    u32 uid1; u16 uid2, uid3; u8 uid4[8];
};
struct IgclOcControl {           // ctl_oc_control_info_t, 48 bytes
    bool bSupported, bRelative, bReference; u8 pad0; int units;
    double min, max, step, def, reference;
};
struct IgclOcProps {             // ctl_oc_properties_t, 440 bytes
    u32 Size; u8 Version; bool bSupported; u8 pad0[2];
    IgclOcControl gpuFreq, gpuVolt, vramFreq, vramVolt, power, temp, vramSpeed, vfVolt, vfFreq;
};
struct IgclFanSpeed { u32 Size; u8 Version; u8 pad0[3]; int speed; int units; };               // 16 bytes
struct IgclFanPoint { u32 Size; u8 Version; u8 pad0[3]; u32 temperature; IgclFanSpeed speed; };  // 28 bytes
enum { IGCL_FAN_PAIRS = 32 };
struct IgclFanTable { u32 Size; u8 Version; u8 pad0[3]; int numPoints; IgclFanPoint table[IGCL_FAN_PAIRS]; };   // 908 bytes
struct IgclFanProps { u32 Size; u8 Version; bool canControl; u8 pad0[2]; u32 supportedModes, supportedUnits; int maxRPM, maxPoints; };   // 24 bytes
struct IgclAdapterProps {        // ctl_device_adapter_properties_t, 320 bytes; only the fields used are named
    u32 Size; u8 Version; u8 pad0[3];
    void* pDeviceID; u32 device_id_size; u8 pad1[44];
    u32 pci_vendor_id, pci_device_id; u8 pad2[248];
};
enum { IGCL_UNITS_MHZ = 0, IGCL_UNITS_WATTS = 4, IGCL_UNITS_MILLIWATTS = 10, IGCL_UNITS_PERCENT = 11 };
enum { IGCL_FAN_UNITS_RPM = 0, IGCL_FAN_UNITS_PERCENT = 1 };
enum { IGCL_FAN_MODE_FIXED = 1, IGCL_FAN_MODE_TABLE = 2 };

// Power limit in the units the driver reports -> milliwatts and back.
inline u32 igcl_to_mw(double v, int units) {
    if (v < 0) v = 0;
    return (u32)(units == IGCL_UNITS_MILLIWATTS ? v + 0.5 : units == IGCL_UNITS_WATTS ? v * 1000.0 + 0.5 : 0);
}
inline double igcl_from_mw(u32 mw, int units) { return units == IGCL_UNITS_MILLIWATTS ? (double)mw : (double)mw / 1000.0; }

// A flat fan table (the same speed at every temperature) is how a fixed speed is requested from drivers that
// only take tables.
inline void igcl_flat_table(IgclFanTable& t, int pct, u32 structSize) {
    mem_zero(&t, sizeof t);
    t.Size = structSize; t.numPoints = 2;
    static const u32 temps[2] = { 20, 100 };
    for (int i = 0; i < 2; i++) {
        t.table[i].Size = sizeof(IgclFanPoint);
        t.table[i].temperature = temps[i];
        t.table[i].speed.Size = sizeof(IgclFanSpeed);
        t.table[i].speed.speed = pct;
        t.table[i].speed.units = IGCL_FAN_UNITS_PERCENT;
    }
}

// ------------------------------------------------------------------------------------------ AMD ADL
// Overdrive8 setting ids (ADLOD8SettingId) used here.
enum { VT_OD8_GFXCLK_FMAX = 0, VT_OD8_UCLK_FMAX = 8, VT_OD8_POWER_PERCENTAGE = 9, VT_OD8_FAN_CURVE_T1 = 19, VT_OD8_FAN_CURVE_S1 = 20,
       VT_OD8_FAN_CURVE_PTS = 5, VT_OD8_FAN_ZERORPM = 15, VT_OD8_ID_MAX = 256 };
struct AdlOd8Range { int featureID, minValue, maxValue, defaultValue; };   // ADLOD8SingleInitSetting, 16 bytes
// The driver may know more settings than the SDK this was written against, so output buffers are generous.
struct AdlOd8Init    { int count, caps; AdlOd8Range tbl[VT_OD8_ID_MAX]; };
struct AdlOd8Current { int count; int tbl[VT_OD8_ID_MAX]; };
struct AdlOd8SetOne  { int value, requested, reset; };
struct AdlOd8Set     { int count; AdlOd8SetOne tbl[VT_OD8_ID_MAX]; };
struct AdlAdapterInfo {          // AdapterInfo (Windows layout), 1572 bytes
    int iSize, iAdapterIndex; char strUDID[256];
    int iBusNumber, iDeviceNumber, iFunctionNumber, iVendorID;
    char strAdapterName[256], strDisplayName[256];
    int iPresent, iExist;
    char strDriverPath[256], strDriverPathExt[256], strPNPString[256];
    int iOSDisplayIndex;
};

// "PCI\VEN_1002&DEV_73BF&..." -> 0x73BF, 0 if absent.
inline u32 adl_pnp_device(const char* pnp) {
    for (int i = 0; pnp[i] && pnp[i + 1] && pnp[i + 2] && pnp[i + 3] && pnp[i + 4]; i++) {
        if (pnp[i] == 'D' && pnp[i + 1] == 'E' && pnp[i + 2] == 'V' && pnp[i + 3] == '_') {
            u32 v = 0; int n = 0;
            for (int k = i + 4; n < 4; k++, n++) {
                char c = pnp[k]; u32 d;
                if (c >= '0' && c <= '9') d = (u32)(c - '0');
                else if (c >= 'A' && c <= 'F') d = (u32)(c - 'A' + 10);
                else if (c >= 'a' && c <= 'f') d = (u32)(c - 'a' + 10);
                else return 0;
                v = v * 16 + d;
            }
            return v;
        }
    }
    return 0;
}

// Overdrive8 stores clocks as absolute limits; the tuning page works with offsets from stock.
inline int od8_to_offset(int value, int def) { return value - def; }
inline int od8_from_offset(int offset, int def, int lo, int hi) { int v = def + offset; return v < lo ? lo : v > hi ? hi : v; }
// The power limit is a percentage around 0 (-10..+15). The page works in milliwatts, so it is shown as
// 100 W + the percentage, with 100 W standing for stock.
inline u32 od8_pct_to_mw(int pct) { return (u32)((100 + pct) * 1000); }
inline int od8_mw_to_pct(u32 mw) { return (int)((mw + 500) / 1000) - 100; }

// Fixes a fan speed by writing the same speed at all five curve points, spaced across the temperature range
// the driver allows. tMin/tMax/sMin/sMax come from the init table of the first and last points.
struct Od8FanPlan { int temp[VT_OD8_FAN_CURVE_PTS], speed[VT_OD8_FAN_CURVE_PTS]; };
inline void od8_flat_fan(Od8FanPlan& p, int pct, int tMin, int tMax, int sMin, int sMax) {
    if (pct < sMin) pct = sMin; if (pct > sMax) pct = sMax;
    if (tMax < tMin) tMax = tMin;
    for (int i = 0; i < VT_OD8_FAN_CURVE_PTS; i++) {
        p.temp[i] = tMin + (tMax - tMin) * i / (VT_OD8_FAN_CURVE_PTS - 1);
        p.speed[i] = pct;
    }
}


