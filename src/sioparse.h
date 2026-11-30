// Motherboard Super I/O chips (Nuvoton NCT679x, ITE IT8686 / IT8688 / IT8689) read through PawnIO's LpcIO module.
// Portable: chip tables, register maps and decoders only. Register numbers follow LibreHardwareMonitor's drivers for
// these chips; nothing here has been run on a real board by OSOVR.
#pragma once
#include "util.h"

enum { SIO_NONE = 0, SIO_NCT679X = 1, SIO_ITE868X = 2 };
enum { SIO_MAX_TEMP = 8, SIO_MAX_FAN = 8 };

// Nuvoton chip from the two ID registers (0x20 / 0x21). Returns the name or 0 when it isn't an NCT679x we handle.
// *fans gets the number of fan channels.
inline const wchar_t* sio_nuvoton_chip(u32 id, u32 rev, int* fans) {
    *fans = 6;
    if (id == 0xC8 && rev == 0x03) return L"NCT6791D";
    if (id == 0xC9 && rev == 0x11) return L"NCT6792D";
    if (id == 0xC9 && rev == 0x13) return L"NCT6792DA";
    if (id == 0xD1 && rev == 0x21) return L"NCT6793D";
    if (id == 0xD3 && rev == 0x52) return L"NCT6795D";
    if (id == 0xD4 && rev == 0x23) return L"NCT6796D";
    if (id == 0xD4 && rev == 0x2A) { *fans = 7; return L"NCT6796D-R"; }
    if (id == 0xD4 && rev == 0x51) { *fans = 7; return L"NCT6797D"; }
    if (id == 0xD4 && rev == 0x2B) { *fans = 7; return L"NCT6798D"; }
    if (id == 0xD8 && rev == 0x02) { *fans = 7; return L"NCT6799D"; }
    return 0;
}
// ITE chip from the 16-bit ID register. All three have 16-bit fan counters.
inline const wchar_t* sio_ite_chip(u32 id, int* temps) {
    *temps = 6;
    if (id == 0x8686) { *temps = 7; return L"IT8686E"; }
    if (id == 0x8688) return L"IT8688E";
    if (id == 0x8689) return L"IT8689E";
    return 0;
}

// ---- Nuvoton NCT679x hardware-monitor registers: bank in the high byte, register in the low byte ----
inline int nct_temp_n() { return 5; }
inline u32 nct_temp_reg(int i)  { static const u32 r[5] = {0x073, 0x075, 0x077, 0x079, 0x07B}; return r[i]; }
inline u32 nct_temp_half(int i) { static const u32 r[5] = {0x074, 0x076, 0x078, 0x07A, 0x07C}; return r[i]; }   // bit 7 = +0.5
inline const wchar_t* nct_temp_name(int i) { static const wchar_t* const n[5] = {L"CPUTIN", L"SYSTIN", L"AUXTIN0", L"AUXTIN1", L"AUXTIN2"}; return n[i]; }
inline u32 nct_fan_count_reg(int i) { static const u32 r[7] = {0x4B0, 0x4B2, 0x4B4, 0x4B6, 0x4B8, 0x4BA, 0x4CC}; return r[i]; }
inline u32 nct_pwm_out_reg(int i, bool newer) {
    static const u32 a[7] = {0x001, 0x003, 0x011, 0x013, 0x015, 0x017, 0x029};
    static const u32 b[7] = {0x001, 0x003, 0x011, 0x013, 0x015, 0xA09, 0xB09};
    return newer ? b[i] : a[i];
}
inline u32 nct_pwm_cmd_reg(int i)  { static const u32 r[7] = {0x109, 0x209, 0x309, 0x809, 0x909, 0xA09, 0xB09}; return r[i]; }
inline u32 nct_mode_reg(int i)     { static const u32 r[7] = {0x102, 0x202, 0x302, 0x802, 0x902, 0xA02, 0xB02}; return r[i]; }
inline bool nct_newer_pwm_map(const wchar_t* name) {   // NCT6797D / NCT6798D / NCT6799D
    return name[0] == L'N' && name[1] == L'C' && name[2] == L'T' && name[3] == L'6' && name[4] == L'7' && name[5] == L'9' && (name[6] == L'7' || name[6] == L'8' || name[6] == L'9');
}

// Temperature in °C from the integer register and the half-degree register; -1000 when it isn't a reading.
inline double nct_temp(u32 whole, u32 half) {
    int v = ((int)(signed char)whole) * 2 + (int)((half >> 7) & 1);
    double t = 0.5 * v;
    return (t > 0 && t <= 125) ? t : -1000;
}
// Fan speed from the 13-bit count registers (high byte, low byte). -1: no reading, 0: stopped.
inline int nct_fan_rpm(u32 high, u32 low) {
    int count = (int)((high << 5) | (low & 0x1F));
    if (count >= 0x1FFF) return 0;
    if (count < 0x15) return -1;
    return (int)(1.35e6 / count + 0.5);
}
inline int nct_duty_pct(u32 pwm) { return (int)(pwm / 2.55 + 0.5); }
inline u32 nct_pwm_from_pct(int pct) { if (pct < 0) pct = 0; if (pct > 100) pct = 100; return (u32)(pct * 255 / 100); }

// ---- ITE IT868x environment controller (index/data at base+5 / base+6) ----
inline u32 ite_temp_reg(int i) { return 0x29u + (u32)i; }
inline u32 ite_fan_lo(int i)  { static const u32 r[6] = {0x0D, 0x0E, 0x0F, 0x80, 0x82, 0x4C}; return r[i]; }
inline u32 ite_fan_hi(int i)  { static const u32 r[6] = {0x18, 0x19, 0x1A, 0x81, 0x83, 0x4D}; return r[i]; }
inline double ite_temp(u32 v) { int t = (int)(signed char)v; return (t > 0 && t < 127) ? (double)t : -1000; }
inline int ite_fan_rpm(u32 lo, u32 hi) {
    u32 v = lo | (hi << 8);
    if (v <= 0x3F) return -1;
    if (v >= 0xFFFF) return 0;
    return (int)(1.35e6 / (double)(v * 2) + 0.5);
}

// Manual fan limits: never below this, so a pump or CPU fan can't be stopped by a mis-set curve.
enum { SIO_MIN_PCT = 20 };
