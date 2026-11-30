// Laptop firmware controls, the portable parts: recognising the maker, the cooling / performance modes each
// maker's firmware offers (and which of them is "top" for games and which is "quiet"), the Auto-game state
// machine, and the decoding of the firmware's replies. No Windows calls, so tests run anywhere.
//
// What is and isn't reachable without the maker's own app (see laptop.h):
//   Dell / Alienware  thermal modes and G-Mode through the AWCC WMI interface (fwsensors_win.cpp)
//   ASUS              thermal policy (Silent / Performance / Turbo) and the battery charge limit, ASUS WMI
//   Lenovo            Legion / LOQ / IdeaPad smart fan mode and, where the BIOS lists it, Conservation Mode
//   MSI, HP           recognised only: MSI's controls sit in the embedded controller (no PawnIO module for it
//                     is shipped) and HP's need a BIOS interface OSOVR doesn't call
#pragma once
#include "util.h"
#include "fwparse.h"

inline bool weq_ci(const wchar_t* a, const wchar_t* b) { return wstarts_ci(a, b) && wstarts_ci(b, a); }   // same text, any case

enum { LAPV_NONE, LAPV_DELL, LAPV_ASUS, LAPV_LENOVO, LAPV_MSI, LAPV_HP };
inline const wchar_t* lap_vendor_name(int v) {
    switch (v) { case LAPV_DELL: return L"Dell"; case LAPV_ASUS: return L"ASUS"; case LAPV_LENOVO: return L"Lenovo"; case LAPV_MSI: return L"MSI"; case LAPV_HP: return L"HP"; default: return L""; }
}
// From the firmware's system and board manufacturer strings.
inline int lap_vendor(const wchar_t* sysMfr, const wchar_t* boardMfr) {
    const wchar_t* f[2] = {sysMfr, boardMfr};
    for (const wchar_t* s : f) {
        if (!s || !s[0]) continue;
        if (wfind_ci(s, L"Dell") || wfind_ci(s, L"Alienware")) return LAPV_DELL;
        if (wfind_ci(s, L"ASUS")) return LAPV_ASUS;
        if (wfind_ci(s, L"LENOVO")) return LAPV_LENOVO;
        if (wfind_ci(s, L"Micro-Star") || weq(s, L"MSI") || wfind_ci(s, L"MSI ")) return LAPV_MSI;
        if (wfind_ci(s, L"Hewlett") || weq(s, L"HP") || wfind_ci(s, L"HP Inc")) return LAPV_HP;
    }
    return LAPV_NONE;
}
// SMBIOS chassis type (type 3, byte 5): portable, laptop, notebook, handheld, sub-notebook, tablet,
// convertible, detachable. Desktops, towers, mini PCs and all-in-ones are something else.
inline bool lap_chassis_is_laptop(int c) { return c == 8 || c == 9 || c == 10 || c == 11 || c == 14 || c == 30 || c == 31 || c == 32; }

// ---- the modes offered on screen: one list for every maker
enum { LAP_MODES = 8 };
struct LapMode { int native; wchar_t name[24]; bool top, quiet; };   // native: the maker's own code; top: the game mode; quiet: the desktop mode
enum { DELL_GMODE = 0xAB };

inline void lap_add(LapMode* m, int& n, int native, const wchar_t* name, bool top, bool quiet) {
    if (n >= LAP_MODES) return;
    m[n].native = native; wcopy(m[n].name, 24, name); m[n].top = top; m[n].quiet = quiet; n++;
}
// ASUS thermal policy (WMI device 0x00120075): 0 balanced ("Performance" in Armoury Crate), 1 Turbo, 2 Silent.
enum { ASUS_DEV_THERMAL = 0x00120075, ASUS_DEV_CHARGE = 0x00120057 };
inline int lap_asus_modes(LapMode* m) { int n = 0; lap_add(m, n, 2, L"Silent", false, true); lap_add(m, n, 0, L"Performance", false, false); lap_add(m, n, 1, L"Turbo", true, false); return n; }
// Lenovo smart fan mode (LENOVO_GAMEZONE_DATA): 1 quiet, 2 balanced, 3 performance (255 is custom, not offered).
inline int lap_lenovo_modes(LapMode* m) { int n = 0; lap_add(m, n, 1, L"Quiet", false, true); lap_add(m, n, 2, L"Balanced", false, false); lap_add(m, n, 3, L"Performance", true, false); return n; }
// Dell: the firmware's own list, then G-Mode when the game-shift switch answered. "Top" is G-Mode, else the
// firmware's Performance mode; "quiet" is Quiet, else Low power, else Balanced.
inline int lap_dell_modes(const unsigned char* prof, int profN, bool gmode, LapMode* m) {
    int n = 0;
    for (int i = 0; i < profN && i < 16; i++) {
        const wchar_t* nm = awcc_mode_name(prof[i]); if (!nm || prof[i] == DELL_GMODE) continue;
        bool dup = false; for (int k = 0; k < n; k++) if (weq(m[k].name, nm)) dup = true;
        if (!dup) lap_add(m, n, prof[i], nm, false, false);
    }
    if (gmode) lap_add(m, n, DELL_GMODE, L"G-Mode", false, false);
    int top = -1, quiet = -1;
    for (int i = 0; i < n; i++) {
        if (m[i].native == DELL_GMODE) top = i;
        else if (top < 0 && weq(m[i].name, L"Performance")) top = i;
        if (weq(m[i].name, L"Quiet")) quiet = i;
        else if (quiet < 0 && weq(m[i].name, L"Low power")) quiet = i;
    }
    if (quiet < 0) for (int i = 0; i < n; i++) if (weq(m[i].name, L"Balanced")) { quiet = i; break; }
    if (top >= 0) m[top].top = true;
    if (quiet >= 0) m[quiet].quiet = true;
    return n;
}
inline int lap_find_flag(const LapMode* m, int n, bool top) { for (int i = 0; i < n; i++) if (top ? m[i].top : m[i].quiet) return i; return -1; }
inline int lap_find_native(const LapMode* m, int n, int native) { for (int i = 0; i < n; i++) if (m[i].native == native) return i; return -1; }

// ---- Auto mode on game launch
// A program counts as a game when it covers its whole screen (or Windows says Direct3D full screen is running)
// and isn't one of the programs that go full screen for other reasons.
inline bool lap_game_exe_ok(const wchar_t* exe) {
    static const wchar_t* const no[] = {L"explorer.exe", L"opensourceoverclock.exe", L"applicationframehost.exe", L"searchhost.exe", L"startmenuexperiencehost.exe",
        L"shellexperiencehost.exe", L"lockapp.exe", L"logonui.exe", L"chrome.exe", L"msedge.exe", L"firefox.exe", L"brave.exe", L"opera.exe", L"vivaldi.exe",
        L"vlc.exe", L"mpv.exe", L"mpc-hc64.exe", L"powerpnt.exe", L"teams.exe", L"ms-teams.exe", L"zoom.exe", L"mstsc.exe", L"vmconnect.exe", L"wmplayer.exe", L"video.ui.exe"};
    if (!exe || !exe[0]) return false;
    for (const wchar_t* n : no) if (weq_ci(exe, n)) return false;
    return true;
}
struct LapAuto { bool engaged; u64 since, gone; };
enum { LAA_NONE, LAA_ENGAGE, LAA_RELEASE };
enum { LAP_ENGAGE_MS = 1000, LAP_RELEASE_MS = 1500 };   // a game seen for a second turns it on; a game gone for a second and a half turns it off
inline int lap_auto_step(LapAuto& a, bool game, u64 now) {
    if (game) {
        a.gone = 0; if (!a.since) a.since = now;
        if (!a.engaged && now - a.since >= LAP_ENGAGE_MS) { a.engaged = true; return LAA_ENGAGE; }
    } else {
        a.since = 0;
        if (a.engaged) {
            if (!a.gone) a.gone = now;
            if (now - a.gone >= LAP_RELEASE_MS) { a.engaged = false; a.gone = 0; return LAA_RELEASE; }
        }
    }
    return LAA_NONE;
}

// ---- Desk mode: cap the charge
enum { LAP_CAP_DEFAULT = 80, LAP_CAP_MIN = 60 };
inline int lap_cap_clamp(int p) { return p < LAP_CAP_MIN ? LAP_CAP_MIN : p > 100 ? 100 : p; }
// ASUS reply to a device-status read: bit 16 says the device exists, the low byte is its value. 0xFFFFFFFE: no such method.
inline bool lap_asus_status(u32 v, int* val) {
    if (v == 0xFFFFFFFEu || v == 0xFFFFFFFFu || !(v & 0x10000u)) return false;
    *val = (int)(v & 0xFF); return true;
}
// Lenovo BIOS setting text "ConservationMode,Enable" (some firmware adds ";" and more after it): 1 enabled, 0 disabled, -1 not this setting.
inline int lap_lenovo_setting(const wchar_t* s, const wchar_t* key) {
    if (!s) return -1;
    int i = 0; for (; key[i]; i++) if (wlower(s[i]) != wlower(key[i])) return -1;
    if (s[i] != ',') return -1;
    i++;
    const wchar_t* v = s + i;
    if (wlower(v[0]) == 'e' && wlower(v[1]) == 'n') return 1;   // Enable / Enabled
    if (wlower(v[0]) == 'd' && wlower(v[1]) == 'i') return 0;   // Disable / Disabled
    return -1;
}
