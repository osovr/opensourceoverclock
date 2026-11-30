// Decoding for Dell's firmware sensor interfaces. Pure functions, no Windows calls, so they can be tested.
// DDV buffer formats and labels: Linux dell-wmi-ddv. AWCC operations and mode IDs: Linux alienware-wmi.
#pragma once
#include "util.h"
#include "hwdata.h"

// ---- DDV (method 32 FanSensorInformation, 34 ThermalSensorInformation)
// Fan entries: type (u8), RPM (u16 little endian). Thermal entries: type (u8), now, min, max (s8), unknown (u8).
// Both lists end with a single 0xFF.
inline const wchar_t* ddv_fan_label(u8 t) {
    static const wchar_t* const k[8] = {L"CPU fan", L"System fan", L"Video fan", L"Power supply fan", L"Chipset fan",
                                        L"Memory fan", L"PCI fan", L"Drive fan"};
    static const wchar_t* const dock[4] = {L"Dock system fan", L"Dock video fan", L"Dock power supply fan", L"Dock chipset fan"};
    if (t < 8) return k[t];
    if (t >= 0x11 && t <= 0x14) return dock[t - 0x11];
    return L"Fan";
}
inline const wchar_t* ddv_temp_label(u8 t) {
    switch (t) {
    case 0x00: return L"CPU";        case 0x11: return L"Video";      case 0x22: return L"Memory";
    case 0x33: return L"Other";      case 0x44: return L"Ambient";    case 0x52: return L"SODIMM";
    case 0x55: return L"Drive";      case 0x62: return L"SODIMM 2";   case 0x73: return L"Northbridge";
    case 0x83: return L"Charger";    case 0xBB: return L"Memory 3";   default: return L"Sensor";
    }
}
// Appends " 2", " 3"... to a label already used earlier in the list.
template <class T> inline void label_unique(T* list, int n, wchar_t* label, int cap) {
    int dup = 1;
    for (int i = 0; i < n; i++) if (weq(list[i].label, label)) dup++;
    if (dup > 1) { wchar_t t[48]; WB w(t, 48); w.s(label).c(' ').u((u64)dup); wcopy(label, cap, t); }
}
// Returns the entry count, or -1 when the buffer doesn't have the expected shape.
inline int ddv_parse_fans(const u8* b, int n, BoardFan* out, int max) {
    if (n < 1 || n % 3 != 1 || b[n - 1] != 0xFF) return -1;
    int c = 0;
    for (int i = 0; i + 3 <= n - 1 && c < max; i += 3) {
        BoardFan& f = out[c];
        wcopy(f.label, 40, ddv_fan_label(b[i]));
        label_unique(out, c, f.label, 40);
        f.rpm = b[i + 1] | (b[i + 2] << 8); f.maxRpm = 0;
        c++;
    }
    return c;
}
inline int ddv_parse_temps(const u8* b, int n, BoardTemp* out, int max) {
    if (n < 1 || n % 5 != 1 || b[n - 1] != 0xFF) return -1;
    int c = 0;
    for (int i = 0; i + 5 <= n - 1 && c < max; i += 5) {
        int now = (int)(signed char)b[i + 1];
        if (now <= 0 || now > 125) continue;            // no reading on this sensor
        BoardTemp& t = out[c];
        wcopy(t.label, 32, ddv_temp_label(b[i]));
        label_unique(out, c, t.label, 32);
        t.c = now;
        c++;
    }
    return c;
}

// ---- AWCC (Thermal_Information 20, Thermal_Control 21, GetFanSensors 19)
// Each call takes one u32: byte 0 is the operation, the next bytes its arguments.
enum { AWCC_SYS_DESC = 0x02, AWCC_RES_ID = 0x03, AWCC_TEMP = 0x04, AWCC_FAN_RPM = 0x05, AWCC_FAN_MAX = 0x09,
       AWCC_CUR_MODE = 0x0B, AWCC_SET_MODE = 0x01, AWCC_FAN_SENSOR_COUNT = 0x01, AWCC_FAN_SENSOR_ID = 0x02 };
enum { AWCC_SENSOR_CPU = 0x01, AWCC_SENSOR_GPU = 0x06 };
inline u32 awcc_arg(u32 op, u32 a1 = 0, u32 a2 = 0) { return (op & 0xFF) | ((a1 & 0xFF) << 8) | ((a2 & 0xFF) << 16); }
inline bool awcc_failed(u32 v) { return v == 0xFFFFFFFFu || v == 0xFFFFFFFEu; }
// Thermal mode IDs OSOVR offers. Custom (0x00) is manual fan control and G-Mode (0xAB) also needs Dell's
// game-shift switch, so neither is offered.
inline const wchar_t* awcc_mode_name(int id) {
    switch (id) {
    case 0x96: return L"Quiet";       case 0x97: return L"Balanced";    case 0x98: return L"Balanced performance";
    case 0x99: return L"Performance"; case 0xA0: return L"Balanced";    case 0xA1: return L"Balanced performance";
    case 0xA2: return L"Cool";        case 0xA3: return L"Quiet";       case 0xA4: return L"Performance";
    case 0xA5: return L"Low power";   default: return 0;
    }
}
// System description (op 0x02): counts of fans, temperature sensors, unknown resources and modes in bytes 0-3.
struct AwccDesc { int fans, temps, unknown, modes; };
inline bool awcc_desc(u32 v, AwccDesc& d) {
    d.fans = v & 0xFF; d.temps = (v >> 8) & 0xFF; d.unknown = (v >> 16) & 0xFF; d.modes = (v >> 24) & 0xFF;
    return !awcc_failed(v) && d.fans <= 16 && d.temps <= 16 && d.unknown <= 16 && d.modes <= 16;
}
