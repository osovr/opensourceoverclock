// MSI laptop embedded controller (EC): read only. Portable decoders for a dump of EC registers 0x60..0xFF.
// Register meanings that the msi-ec project documents (cooler boost 0x98 bit 7, firmware date 0xAC..0xBB, shift mode at
// 0xD2 or 0xF2, fan mode at 0xF4 on some firmware) are shown as such. The firmware version text at 0xA0 and the
// temperature / fan registers (0x68, 0x71, 0x80, 0x89) are NOT verified here: they are labelled "possible".
// Nothing in this file has run on a real MSI laptop yet; the dump exists so the real layout can be checked.
#pragma once
#include "util.h"

enum { MSIEC_LO = 0x60, MSIEC_HI = 0xFF };
// Writes are limited to what a real readout confirmed: Katana 15 B12VGK, firmware 1585EMS2.115. Readouts taken in MSI
// Center's Comfort (0xC1), Extreme Performance (0xC4) and Eco/Silent (0xC2) modes; Extreme also set bit 7 of 0x98 (cooler boost).
enum { MSIEC_SHIFT = 0xD2, MSIEC_SHIFT_ECO = 0xC2, MSIEC_SHIFT_COMFORT = 0xC1, MSIEC_SHIFT_TURBO = 0xC4, MSIEC_BOOST = 0x98 };

struct MsiEc {
    bool ok;            // the whole range was read
    u32 got;            // bytes read before stopping
    u8 r[256];
    bool have[256];     // which registers were read, twice, with the same value
    u32 unstable;       // registers that kept changing between reads (something else was using the controller)
};

inline bool msiec_printable(u8 c) { return c >= 0x20 && c < 0x7F; }

// ASCII text from regs [from, from+n), stopping at a zero byte. Returns false when any byte is not printable (or it is empty).
inline bool msiec_text(const MsiEc& e, u32 from, u32 n, wchar_t* out, int cap) {
    int k = 0; bool good = true;
    for (u32 i = 0; i < n && k < cap - 1; i++) {
        u8 c = e.r[from + i];
        if (c == 0) break;
        if (!msiec_printable(c)) { good = false; break; }
        out[k++] = (wchar_t)c;
    }
    out[k] = 0;
    return good && k > 0;
}
inline bool msiec_fw_version(const MsiEc& e, wchar_t* out, int cap) { return msiec_text(e, 0xA0, 12, out, cap); }
inline bool msiec_fw_date(const MsiEc& e, wchar_t* out, int cap) { return msiec_text(e, 0xAC, 16, out, cap); }
inline bool msiec_write_known(const MsiEc& e) {   // the firmware text matches the one the registers were checked on
    wchar_t t[40]; if (!msiec_fw_version(e, t, 40)) return false;
    const wchar_t* k = L"1585EMS2.115"; int i = 0;
    for (; k[i]; i++) if (t[i] != k[i]) return false;
    return t[i] == 0 && e.have[MSIEC_SHIFT] && e.have[MSIEC_BOOST];
}
// -1 none of the known modes, 0 Eco, 1 Comfort, 2 Extreme performance
inline int msiec_shift_index(const MsiEc& e) { return e.r[MSIEC_SHIFT] == MSIEC_SHIFT_ECO ? 0 : e.r[MSIEC_SHIFT] == MSIEC_SHIFT_COMFORT ? 1 : e.r[MSIEC_SHIFT] == MSIEC_SHIFT_TURBO ? 2 : -1; }
inline bool msiec_cooler_boost(const MsiEc& e) { return (e.r[0x98] & 0x80) != 0; }

// One line per 16 registers: "70: 00 01 ..." for the clipboard and the card.
inline void msiec_hexdump(const MsiEc& e, wchar_t* out, int cap) {
    WB w(out, cap);
    for (u32 a = MSIEC_LO; a <= MSIEC_HI; a += 16) {
        w.hex(a, 2).s(L":");
        for (u32 i = 0; i < 16; i++) { w.c(' '); if (e.have[a + i]) w.hex(e.r[a + i], 2); else w.s(L"--"); }
        w.s(L"\r\n");
    }
}
// The registers OSOVR reads, in this order: firmware text, cooler boost, the two temperatures, shift mode, fan mode.
// Nothing else is touched, so a read is 17 registers.
inline u32 msiec_wanted(u8* list, u32 max) {
    u32 n = 0;
    for (u32 a = 0xA0; a < 0xAC && n < max; a++) list[n++] = (u8)a;
    const u8 more[] = {0x98, 0x68, 0x80, 0xD2, 0xD4};
    for (u32 i = 0; i < sizeof more && n < max; i++) list[n++] = more[i];
    return n;
}
// Fan curves, read only. Layout as the msi-ec project describes it and as the readouts of this laptop fit: seven temperature
// steps and seven fan speed steps for the CPU fan and for the GPU fan, and one live fan reading byte beside each. Unverified here.
enum { MSIEC_CURVE_N = 7, MSIEC_CPU_TEMP0 = 0x6A, MSIEC_CPU_SPD0 = 0x72, MSIEC_GPU_TEMP0 = 0x82, MSIEC_GPU_SPD0 = 0x8A,
       MSIEC_CPU_LIVE = 0x71, MSIEC_GPU_LIVE = 0x89 };
inline u32 msiec_curve_wanted(u8* list, u32 max) {
    u32 n = 0;
    for (u32 i = 0; i < MSIEC_CURVE_N && n + 4 <= max; i++) {
        list[n++] = (u8)(MSIEC_CPU_TEMP0 + i); list[n++] = (u8)(MSIEC_CPU_SPD0 + i);
        list[n++] = (u8)(MSIEC_GPU_TEMP0 + i); list[n++] = (u8)(MSIEC_GPU_SPD0 + i);
    }
    if (n < max) list[n++] = MSIEC_CPU_LIVE;
    if (n < max) list[n++] = MSIEC_GPU_LIVE;
    return n;
}
// A curve reads as plausible when every point was read, temperatures rise and nothing is outside the ranges seen.
inline bool msiec_curve_ok(const MsiEc& e, bool gpu) {
    u32 t0 = gpu ? MSIEC_GPU_TEMP0 : MSIEC_CPU_TEMP0, s0 = gpu ? MSIEC_GPU_SPD0 : MSIEC_CPU_SPD0;
    for (u32 i = 0; i < MSIEC_CURVE_N; i++) {
        if (!e.have[t0 + i] || !e.have[s0 + i]) return false;
        if (e.r[t0 + i] > 110 || e.r[s0 + i] > 150) return false;
        if (i && e.r[t0 + i] < e.r[t0 + i - 1]) return false;
    }
    return true;
}
// Fan mode byte at 0xD4 on firmware 1585EMS2.115: 0x0D automatic, 0x8D advanced (the curves below only apply in advanced). Both seen in
// readouts taken with MSI Center set to Auto and to Advanced.
enum { MSIEC_FANMODE = 0xD4, MSIEC_FAN_AUTO = 0x0D, MSIEC_FAN_ADV = 0x8D };
inline int msiec_fan_index(const MsiEc& e) { return e.r[MSIEC_FANMODE] == MSIEC_FAN_AUTO ? 0 : e.r[MSIEC_FANMODE] == MSIEC_FAN_ADV ? 1 : -1; }
// The lowest fan speed OSOVR lets a curve point have at a given temperature. Every stock point of the Katana 15 B12VGK is above it.
inline u32 msiec_floor(u32 tempC) {
    return tempC < 60 ? 0 : tempC < 70 ? 25 : tempC < 75 ? 30 : tempC < 80 ? 35 : tempC < 85 ? 45 : tempC < 90 ? 60 : 75;
}
// May `next` replace `cur`? Only the speeds of the middle five points of each curve may differ; the first and last point and all
// temperatures stay as they are, speeds never fall as the temperature rises, none exceeds 100, and a changed point stays above the floor.
inline bool msiec_curve_safe(const MsiEc& cur, const MsiEc& next) {
    for (int g = 0; g < 2; g++) {
        u32 t0 = g ? MSIEC_GPU_TEMP0 : MSIEC_CPU_TEMP0, s0 = g ? MSIEC_GPU_SPD0 : MSIEC_CPU_SPD0;
        for (u32 i = 0; i < MSIEC_CURVE_N; i++) {
            if (next.r[t0 + i] != cur.r[t0 + i]) return false;
            u8 a = cur.r[s0 + i], b = next.r[s0 + i];
            if (b > 100) return false;
            if ((i == 0 || i == MSIEC_CURVE_N - 1) && a != b) return false;
            if (i && b < next.r[s0 + i - 1]) return false;
            if (a != b && b < msiec_floor(cur.r[t0 + i])) return false;
        }
    }
    return true;
}
// The text copied for support: what was read, decoded.
inline void msiec_report(const MsiEc& e, const wchar_t* product, wchar_t* out, int cap) {
    WB w(out, cap);
    wchar_t t[40];
    w.s(L"OSOVR MSI EC readout (17 registers, read only)\r\nLaptop: ").s(product).s(L"\r\n");
    w.s(L"Firmware text at 0xA0: ").s(msiec_fw_version(e, t, 40) ? t : L"(not text)").s(L"\r\n");
    w.s(L"Cooler boost byte 0x98 = 0x").hex(e.r[0x98], 2).s(msiec_cooler_boost(e) ? L" (bit 7 on)" : L" (bit 7 off)").s(L"\r\n");
    w.s(L"Possible CPU temp 0x68 = ").u(e.r[0x68]).s(L", GPU temp 0x80 = ").u(e.r[0x80]).s(L"\r\n");
    w.s(L"Shift mode 0xD2 = 0x").hex(e.r[0xD2], 2).s(L", fan mode 0xD4 = 0x").hex(e.r[0xD4], 2).s(L"\r\n");
    if (e.unstable) w.s(L"Registers that kept changing while read: ").u(e.unstable).s(L"\r\n");
}
