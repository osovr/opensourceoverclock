// Decoding of the CPU registers full mode reads through PawnIO. Portable and side-effect free, so it is
// unit-tested on Linux. Bit layouts:
//   Intel: Software Developer's Manual vol. 4 (model-specific registers).
//   AMD:   Processor Programming Reference for families 17h/19h/1Ah, plus the SMN thermal registers
//          documented by the Linux k10temp driver.
#pragma once
#include "util.h"

// ---------------------------------------------------------------- Intel
enum : u32 {
    MSR_IA32_PERF_STATUS = 0x198, MSR_IA32_THERM_STATUS = 0x19C, MSR_IA32_TEMPERATURE_TARGET = 0x1A2,
    MSR_IA32_PACKAGE_THERM_STATUS = 0x1B1, MSR_RAPL_POWER_UNIT = 0x606, MSR_PKG_POWER_LIMIT = 0x610,
    MSR_PKG_ENERGY_STATUS = 0x611,
};

// Throttle temperature (TjMax) from IA32_TEMPERATURE_TARGET bits 23:16. 0 means not reported.
inline int intel_tjmax(u64 v) { return (int)((v >> 16) & 0xFF); }

// Digital thermal sensor: IA32_THERM_STATUS / IA32_PACKAGE_THERM_STATUS. Bit 31 = reading valid,
// bits 22:16 = degrees below TjMax. Returns false when the reading isn't valid.
inline bool intel_dts_temp(u64 v, int tjMax, double* out) {
    if (!(v & (1ull << 31)) || tjMax <= 0) return false;
    *out = (double)(tjMax - (int)((v >> 16) & 0x7F));
    return true;
}

// IA32_PERF_STATUS: bits 15:8 = current ratio, bits 47:32 = requested core voltage in 1/8192 V.
inline double intel_ratio_mhz(u64 v, double bclkMHz) { return (double)((v >> 8) & 0xFF) * bclkMHz; }
inline double intel_vid_volts(u64 v) { return (double)((v >> 32) & 0xFFFF) / 8192.0; }

// RAPL units (MSR_RAPL_POWER_UNIT): power = 1/2^bits[3:0] W, energy = 1/2^bits[12:8] J.
inline double rapl_power_unit(u64 v) { return 1.0 / (double)(1u << (v & 0xF)); }
inline double rapl_energy_unit(u64 v) { return 1.0 / (double)(1u << ((v >> 8) & 0x1F)); }
// Energy counters are 32 bits wide and wrap.
inline double rapl_delta_joules(u32 prev, u32 now, double unit) { return (double)(u32)(now - prev) * unit; }

// MSR_PKG_POWER_LIMIT: PL1 bits 14:0, enable 15, clamp 16, window 23:17; PL2 bits 46:32, enable 47,
// clamp 48, window 55:49; lock 63. Values are in power units.
struct PowerLimits { double pl1W, pl2W; bool pl1On, pl2On, locked; };
inline PowerLimits intel_decode_limits(u64 v, double unitW) {
    PowerLimits p;
    p.pl1W = (double)(v & 0x7FFF) * unitW; p.pl1On = (v >> 15) & 1;
    p.pl2W = (double)((v >> 32) & 0x7FFF) * unitW; p.pl2On = (v >> 47) & 1;
    p.locked = (v >> 63) & 1;
    return p;
}
// Replaces only the two power values and switches both limits on; time windows and clamp bits are kept.
inline u64 intel_encode_limits(u64 v, double unitW, double pl1W, double pl2W) {
    u64 a = (u64)(pl1W / unitW + 0.5), b = (u64)(pl2W / unitW + 0.5);
    if (a > 0x7FFF) a = 0x7FFF;
    if (b > 0x7FFF) b = 0x7FFF;
    v &= ~((u64)0x7FFF | (0x7FFFull << 32));
    v |= a | (b << 32) | (1ull << 15) | (1ull << 47);
    return v;
}

// ---------------------------------------------------------------- AMD (Zen, families 17h-1Ah)
enum : u32 {
    MSR_AMD_HW_PSTATE_STATUS = 0xC0010293, MSR_AMD_PWR_UNIT = 0xC0010299, MSR_AMD_PKG_ENERGY_STAT = 0xC001029B,
    MSR_AMD_PSTATE_STATUS = 0xC0010063,   // CurPstate in bits 2:0: which P-state definition is active
    MSR_AMD_PSTATE_DEF0 = 0xC0010064,     // P-state definitions 0..7 follow, one per MSR
    SMN_THM_TCON_CUR_TMP = 0x00059800,
};

// Tctl from SMN 0x59800 (as Linux k10temp reads it): bits 31:21 in 1/8 degree; bit 19, or bits 17:16 both
// set, select the range that is offset by -49 degrees.
inline double amd_tctl(u32 v) {
    double t = (double)(v >> 21) * 0.125;
    if ((v & (1u << 19)) || ((v >> 16) & 3) == 3) t -= 49.0;
    return t;
}
// Older Ryzen parts report Tctl above the real die temperature by a fixed amount (k10temp's table).
inline int amd_tctl_offset(const wchar_t* brand) {
    static const struct { const wchar_t* s; int off; } t[] = {
        {L"Ryzen 5 1600X", 20}, {L"Ryzen 7 1700X", 20}, {L"Ryzen 7 1800X", 20}, {L"Ryzen 7 2700X", 10},
        {L"Threadripper 19", 27}, {L"Threadripper 29", 27}};
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) if (wfind_ci(brand, t[i].s)) return t[i].off;
    return 0;
}
// Per-CCD temperature register: bits 10:0 in 1/8 degree, offset -49; bit 11 = valid.
inline bool amd_ccd_temp(u32 v, double* out) {
    if (!(v & 0x800)) return false;
    double t = (double)(v & 0x7FF) * 0.125 - 49.0;
    if (t < -20 || t > 150) return false;
    *out = t;
    return true;
}
// Address of the first CCD temperature register (0x59800 + per-model offset, as in k10temp), or 0 if
// the model has none or is unknown. Further CCDs follow every 4 bytes.
inline u32 amd_ccd_temp_base(u32 family, u32 model) {
    if (family == 0x17) return (model == 0x31 || model == 0x60 || model == 0x68 || model == 0x71 || model == 0xA0) ? 0x00059954 : 0;
    if (family == 0x19) {
        if (model <= 0x01 || model == 0x08 || model == 0x21 || (model >= 0x50 && model <= 0x5F)) return 0x00059954;
        if ((model >= 0x10 && model <= 0x1F) || (model >= 0x40 && model <= 0x4F) || (model >= 0xA0 && model <= 0xAF)) return 0x00059B00;
        if (model >= 0x60 && model <= 0x7F) return 0x00059B08;
        return 0;
    }
    if (family == 0x1A) return (model <= 0x2F || (model >= 0x40 && model <= 0x4F) || (model >= 0x70 && model <= 0x7F)) ? 0x00059B08 : 0;
    return 0;
}
// Core clock from a P-state definition (C001_0064 + CurPstate, families 17h/19h): FID bits 7:0, DFS divisor
// bits 13:8 in eighths, clock = FID / divisor * 200 MHz. Family 1Ah: FID bits 11:0 in 5 MHz steps, read from
// MSR_AMD_HW_PSTATE_STATUS instead.
inline double amd_pstate_mhz(u64 v, u32 family) {
    if (family >= 0x1A) return (double)(v & 0xFFF) * 5.0;
    u32 fid = (u32)(v & 0xFF), did = (u32)((v >> 8) & 0x3F);
    if (!did) return 0;
    return (double)fid / (double)did * 200.0;
}
// Requested core voltage (VID), bits 21:14, SVI2 encoding: 1.55 V - VID * 6.25 mV. Only valid on SVI2 parts.
inline bool amd_vid_is_svi2(u32 family, u32 model) {
    if (family == 0x17) return true;
    if (family == 0x19) return model <= 0x2F || (model >= 0x50 && model <= 0x5F);   // Zen 3 desktop/server/APU
    return false;
}
// VID bits 21:14 in a P-state definition (SVI2): 1.55 V - VID * 6.25 mV. Only valid on SVI2 parts.
inline double amd_vid_volts(u64 v) { return 1.55 - (double)((v >> 14) & 0xFF) * 0.00625; }
