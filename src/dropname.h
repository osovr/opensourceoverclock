#pragma once
// Which file names the dashboard's file drop folder accepts (UTF-8, as they arrive in the address). Strict on purpose:
// one plain file name, nothing that reaches another folder, a device, a stream or a hidden trick.
#include "util.h"
enum { DROPN_CAP = 100 };
inline bool dropn_reserved(const char* s) {   // CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or without an extension
    char b[8]; int n = 0;
    while (s[n] && s[n] != '.' && n < 7) { char c = s[n]; b[n] = (char)(c >= 'a' && c <= 'z' ? c - 32 : c); n++; }
    if (s[n] && s[n] != '.') return false;   // longer than any reserved name
    b[n] = 0;
    auto eq = [&](const char* t) { int i = 0; while (t[i] && b[i] == t[i]) i++; return !t[i] && !b[i]; };
    if (eq("CON") || eq("PRN") || eq("AUX") || eq("NUL")) return true;
    if (n == 4 && ((b[0] == 'C' && b[1] == 'O' && b[2] == 'M') || (b[0] == 'L' && b[1] == 'P' && b[2] == 'T')) && b[3] >= '1' && b[3] <= '9') return true;
    return false;
}
// Characters that reorder text on screen (U+200E/F, U+202A-E, U+2066-9), as UTF-8: they let "photo\u202Egpj.exe" look like "photoexe.jpg".
inline bool dropn_has_bidi(const char* s) {
    for (int i = 0; s[i]; i++) {
        unsigned char a = (unsigned char)s[i], b = (unsigned char)s[i + 1], c = b ? (unsigned char)s[i + 2] : 0;
        if (a == 0xE2 && b == 0x80 && (c == 0x8E || c == 0x8F || (c >= 0xAA && c <= 0xAE))) return true;
        if (a == 0xE2 && b == 0x81 && c >= 0xA6 && c <= 0xA9) return true;
    }
    return false;
}
// File types that Explorer acts on just by showing or opening the folder (shortcuts that can reach out to a network share,
// search connectors, themes), plus HTA applications. Programs and scripts are allowed (moving an installer is a normal use);
// the drop folder marks everything it receives as downloaded from the network, so Windows still warns before running them.
inline bool dropn_blocked_ext(const char* s) {
    int n = 0; while (s[n]) n++;
    int d = n; while (d > 0 && s[d - 1] != '.') d--;
    if (d == 0) return false;
    const char* e = s + d; int el = n - d;
    static const char* const bad[] = {"lnk", "url", "scf", "library-ms", "search-ms", "searchconnector-ms", "settingcontent-ms", "theme", "themepack", "pif", "hta", "appref-ms", "application", "gadget", "msc", "cpl"};
    for (const char* b : bad) {
        int bl = 0; while (b[bl]) bl++;
        if (bl != el) continue;
        bool same = true; for (int i = 0; i < bl; i++) { char x = e[i]; if (x >= 'A' && x <= 'Z') x += 32; if (x != b[i]) { same = false; break; } }
        if (same) return true;
    }
    return false;
}
inline bool dropn_ok(const char* s) {
    int n = 0;
    while (s[n]) {
        unsigned char c = (unsigned char)s[n];
        if (c < 0x20 || c == 0x7F) return false;
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return false;
        n++;
        if (n > DROPN_CAP) return false;
    }
    if (n == 0) return false;
    if (s[0] == ' ' || s[n - 1] == ' ' || s[n - 1] == '.') return false;   // Windows drops trailing dots and spaces silently
    if (s[0] == '.' ) return false;                                         // no hidden files, no "." or ".."
    if (dropn_has_bidi(s) || dropn_blocked_ext(s)) return false;
    return !dropn_reserved(s);
}
// the ".part" file an upload is written to until it is complete
inline bool dropn_is_part(const char* s) {
    int n = 0; while (s[n]) n++;
    return n >= 5 && s[n - 5] == '.' && (s[n - 4] | 32) == 'p' && (s[n - 3] | 32) == 'a' && (s[n - 2] | 32) == 'r' && (s[n - 1] | 32) == 't';
}
