// Decoding for the Network tab. Pure functions, no Windows calls, so they can be tested anywhere.
// Layouts and values: Windows SDK netioapi.h (MIB_IF_ROW2), iptypes.h, ifdef.h, ntddndis.h, wlanapi.h,
// windot11.h and wlantypes.h; addresses as RFC 5952 writes them.
#pragma once
#include "util.h"
#include "netinfo.h"

enum { IFT_ETHERNET = 6, IFT_PPP = 23, IFT_LOOPBACK = 24, IFT_WIFI = 71, IFT_TUNNEL = 131, IFT_WWAN = 243, IFT_WWAN2 = 244 };
enum { MED_UNSPECIFIED = 0, MED_WIRELESS_LAN = 1, MED_WIRELESS_WAN = 8, MED_NATIVE_80211 = 9, MED_BLUETOOTH = 10, MED_8023 = 14 };
enum { OPER_UP = 1, OPER_DOWN = 2, OPER_TESTING = 3, OPER_UNKNOWN = 4, OPER_DORMANT = 5, OPER_NOT_PRESENT = 6, OPER_LOWER_DOWN = 7 };
enum { NLM_V4_NOTRAFFIC = 0x1, NLM_V6_NOTRAFFIC = 0x2, NLM_V4_SUBNET = 0x10, NLM_V4_LOCAL = 0x20, NLM_V4_INTERNET = 0x40,
       NLM_V6_SUBNET = 0x100, NLM_V6_LOCAL = 0x200, NLM_V6_INTERNET = 0x400 };

inline u16 nf_rd16(const u8* p) { return (u16)(p[0] | (p[1] << 8)); }
inline u32 nf_rd32(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
inline u64 nf_rd64(const u8* p) { return (u64)nf_rd32(p) | ((u64)nf_rd32(p + 4) << 32); }

// ---- addresses
inline void nf_ipv4(const u8* a, wchar_t* out, int cap) { WB w(out, cap); w.u(a[0]).c('.').u(a[1]).c('.').u(a[2]).c('.').u(a[3]); }
// RFC 5952: lowercase, no leading zeros, the longest run of two or more zero groups (the first on a tie) as "::".
inline void nf_ipv6(const u8* a, wchar_t* out, int cap) {
    u16 g[8]; for (int i = 0; i < 8; i++) g[i] = (u16)((a[2 * i] << 8) | a[2 * i + 1]);
    int bs = -1, bl = 0;
    for (int i = 0; i < 8;) {
        if (g[i]) { i++; continue; }
        int j = i; while (j < 8 && !g[j]) j++;
        if (j - i > bl && j - i >= 2) { bs = i; bl = j - i; }
        i = j;
    }
    WB w(out, cap);
    const char* hx = "0123456789abcdef";
    for (int i = 0; i < 8; i++) {
        if (i == bs) { w.s(L"::"); i += bl - 1; continue; }
        if (i && !(bs >= 0 && i == bs + bl)) w.c(':');
        u16 v = g[i]; bool started = false;
        for (int sh = 12; sh >= 0; sh -= 4) { int d = (v >> sh) & 15; if (d || started || sh == 0) { w.c((wchar_t)hx[d]); started = true; } }
    }
}
inline void nf_mask(int prefix, wchar_t* out, int cap) {
    u32 m = prefix <= 0 ? 0 : prefix >= 32 ? 0xFFFFFFFFu : ~0u << (32 - prefix);
    u8 b[4] = {(u8)(m >> 24), (u8)(m >> 16), (u8)(m >> 8), (u8)m};
    nf_ipv4(b, out, cap);
}
inline void nf_mac(const u8* m, int len, wchar_t* out, int cap) {
    WB w(out, cap);
    for (int i = 0; i < len; i++) { if (i) w.c('-'); w.hex(m[i], 2); }
}
// A locally administered address: set by software, as Wi-Fi's random hardware addresses are.
inline bool nf_mac_local(const u8* m, int len) { return len == 6 && (m[0] & 0x02); }
inline bool nf_same(const u8* a, const u8* b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return false; return true; }

// What kind of address: v4 169.254/16 (no DHCP answer), v6 link-local, unique local, temporary (privacy), public.
enum { NK_V4, NK_V4_AUTO, NK_V6_LINK, NK_V6_ULA, NK_V6_TEMP, NK_V6_GLOBAL };
inline int nf_ip_kind(const u8* a, bool v6, int suffixOrigin) {
    if (!v6) return (a[0] == 169 && a[1] == 254) ? NK_V4_AUTO : NK_V4;
    if (a[0] == 0xFE && (a[1] & 0xC0) == 0x80) return NK_V6_LINK;
    if ((a[0] & 0xFE) == 0xFC) return NK_V6_ULA;
    if (suffixOrigin == 5) return NK_V6_TEMP;   // IpSuffixOriginRandom
    return NK_V6_GLOBAL;
}
// An IPv4 address that only means something inside a network (RFC 1918, carrier-grade NAT, automatic).
inline bool nf_v4_private(const u8* a) {
    return a[0] == 10 || (a[0] == 172 && (a[1] & 0xF0) == 16) || (a[0] == 192 && a[1] == 168) || (a[0] == 169 && a[1] == 254) ||
           (a[0] == 100 && (a[1] & 0xC0) == 64);
}
inline const wchar_t* nf_ip_kind_name(int k) {
    switch (k) {
    case NK_V4: return L"IPv4";                     case NK_V4_AUTO: return L"IPv4, automatic (no DHCP reply)";
    case NK_V6_LINK: return L"IPv6, link-local";    case NK_V6_ULA: return L"IPv6, unique local";
    case NK_V6_TEMP: return L"IPv6, temporary";     default: return L"IPv6, public";
    }
}
inline const wchar_t* nf_origin(int prefixOrigin, int suffixOrigin) {   // where the address came from
    if (prefixOrigin == 3 || suffixOrigin == 3) return L"DHCP";
    if (prefixOrigin == 1) return L"Set manually";
    if (prefixOrigin == 4) return suffixOrigin == 5 ? L"Router, random" : L"Router";
    if (prefixOrigin == 2) return L"Automatic";
    if (suffixOrigin == 4) return L"From the hardware address";
    return L"Other";
}
// Address lifetime: "forever", "6 days", "23 hours", "40 minutes"
inline void nf_lifetime(WB& w, u32 sec) {
    if (sec == 0xFFFFFFFFu) { w.s(L"forever"); return; }
    if (sec >= 2 * 86400) w.u(sec / 86400).s(L" days");
    else if (sec >= 2 * 3600) w.u(sec / 3600).s(L" hours");
    else w.u(sec / 60).s(L" minutes");
}

// ---- interface row (MIB_IF_ROW2, 1352 bytes)
struct NfRow {
    u64 luid; u32 index; u8 guid[16]; wchar_t alias[64], desc[96];
    u8 mac[8], permMac[8]; int macLen, permMacLen;
    u32 mtu, type, tunnel, medium; u8 flags; int oper, admin, media; u64 tx, rx;
    u64 inOctets, inUcast, inNUcast, inDiscards, inErrors, inUnknown, outOctets, outUcast, outNUcast, outDiscards, outErrors;
};
inline bool nf_row(const u8* r, u32 n, NfRow& o) {
    mem_zero(&o, sizeof o);
    if (n < 1352) return false;
    o.luid = nf_rd64(r); o.index = nf_rd32(r + 8); for (int i = 0; i < 16; i++) o.guid[i] = r[12 + i];
    int k = 0; for (; k < 63 && nf_rd16(r + 28 + 2 * k); k++) o.alias[k] = (wchar_t)nf_rd16(r + 28 + 2 * k); o.alias[k] = 0;
    k = 0; for (; k < 95 && nf_rd16(r + 542 + 2 * k); k++) o.desc[k] = (wchar_t)nf_rd16(r + 542 + 2 * k); o.desc[k] = 0;
    o.macLen = (int)nf_rd32(r + 1056); if (o.macLen > 8) o.macLen = 8;
    for (int i = 0; i < o.macLen; i++) { o.mac[i] = r[1060 + i]; o.permMac[i] = r[1092 + i]; }
    o.permMacLen = o.macLen;
    o.mtu = nf_rd32(r + 1124); o.type = nf_rd32(r + 1128); o.tunnel = nf_rd32(r + 1132); o.medium = nf_rd32(r + 1140);
    o.flags = r[1152]; o.oper = (int)nf_rd32(r + 1156); o.admin = (int)nf_rd32(r + 1160); o.media = (int)nf_rd32(r + 1164);
    o.tx = nf_rd64(r + 1192); o.rx = nf_rd64(r + 1200);
    o.inOctets = nf_rd64(r + 1208); o.inUcast = nf_rd64(r + 1216); o.inNUcast = nf_rd64(r + 1224); o.inDiscards = nf_rd64(r + 1232);
    o.inErrors = nf_rd64(r + 1240); o.inUnknown = nf_rd64(r + 1248);
    o.outOctets = nf_rd64(r + 1280); o.outUcast = nf_rd64(r + 1288); o.outNUcast = nf_rd64(r + 1296); o.outDiscards = nf_rd64(r + 1304);
    o.outErrors = nf_rd64(r + 1312);
    return true;
}
// InterfaceAndOperStatusFlags bits
enum { NFF_HARDWARE = 0x01, NFF_FILTER = 0x02, NFF_CONNECTOR = 0x04, NFF_NOT_AUTH = 0x08, NFF_NOT_MEDIA = 0x10, NFF_PAUSED = 0x20, NFF_LOW_POWER = 0x40, NFF_ENDPOINT = 0x80 };

inline void nf_guid(const u8* g, wchar_t* out, int cap) {   // {6B29FC40-CA47-1067-B31D-00DD010662DA}
    WB w(out, cap);
    w.c('{').hex(nf_rd32(g), 8).c('-').hex(nf_rd16(g + 4), 4).c('-').hex(nf_rd16(g + 6), 4).c('-').hex(g[8], 2).hex(g[9], 2).c('-');
    for (int i = 10; i < 16; i++) w.hex(g[i], 2);
    w.c('}');
}

// ---- words
inline const wchar_t* nf_kind(const NetAdapter& a) {
    if (a.ifType == IFT_WIFI || a.medium == MED_NATIVE_80211 || a.medium == MED_WIRELESS_LAN) return a.hardware ? L"Wi-Fi" : L"Virtual Wi-Fi";   // Wi-Fi Direct
    if (a.medium == MED_BLUETOOTH) return L"Bluetooth";
    if (a.ifType == IFT_WWAN || a.ifType == IFT_WWAN2 || a.medium == MED_WIRELESS_WAN) return L"Mobile broadband";
    if (a.ifType == IFT_PPP) return L"Dial-up or VPN";
    if (a.ifType == IFT_ETHERNET && a.hardware) return L"Ethernet";
    if (!a.hardware) return wfind_ci(a.desc, L"VPN") || wfind_ci(a.desc, L"TAP") || wfind_ci(a.desc, L"WireGuard") || wfind_ci(a.desc, L"Tunnel") ? L"VPN" : L"Virtual";
    return L"Network";
}
inline const wchar_t* nf_status(const NetAdapter& a) {
    switch (a.oper) {
    case OPER_UP: return a.notAuthenticated ? L"Connected, not signed in" : L"Connected";
    case OPER_DOWN: return a.admin == 2 ? L"Turned off" : L"Disconnected";
    case OPER_LOWER_DOWN: return L"Disconnected";
    case OPER_DORMANT: return L"Waiting";
    case OPER_NOT_PRESENT: return L"Not present";
    case OPER_TESTING: return L"Testing";
    default: return L"Unknown";
    }
}
// 1 Gbps, 866.7 Mbps, 100 Mbps
inline void nf_speed(WB& w, u64 bps) {
    if (!bps || bps == ~0ull) { w.s(L"Unknown"); return; }
    double v; const wchar_t* u;
    if (bps >= 1000000000ull) { v = bps / 1e9; u = L" Gbps"; } else if (bps >= 1000000) { v = bps / 1e6; u = L" Mbps"; } else { v = bps / 1e3; u = L" Kbps"; }
    double r = v - (double)(u64)v;
    w.f(v, r < 0.05 || r > 0.95 ? 0 : 1).s(u);
}
inline const wchar_t* nf_category(int c) { return c == 0 ? L"Public" : c == 1 ? L"Private" : c == 2 ? L"Domain" : L"Unknown"; }
inline const wchar_t* nf_connectivity(u32 f) {
    bool v4 = f & NLM_V4_INTERNET, v6 = f & NLM_V6_INTERNET;
    if (v4 && v6) return L"Internet over IPv4 and IPv6";
    if (v4) return L"Internet over IPv4";
    if (v6) return L"Internet over IPv6";
    if (f & (NLM_V4_LOCAL | NLM_V6_LOCAL)) return L"Local network only, no internet";
    if (f & (NLM_V4_SUBNET | NLM_V6_SUBNET)) return L"This subnet only, no internet";
    if (f & (NLM_V4_NOTRAFFIC | NLM_V6_NOTRAFFIC)) return L"No traffic";
    return L"None";
}
inline bool nf_internet(u32 f) { return (f & (NLM_V4_INTERNET | NLM_V6_INTERNET)) != 0; }

// ---- Wi-Fi
inline int nf_band(u32 kHz) { u32 m = kHz / 1000; return m >= 2400 && m < 2500 ? 24 : m >= 5150 && m < 5925 ? 5 : m >= 5925 && m <= 7125 ? 6 : 0; }
inline const wchar_t* nf_band_name(int b) { return b == 24 ? L"2.4 GHz" : b == 5 ? L"5 GHz" : b == 6 ? L"6 GHz" : 0; }
inline int nf_channel(u32 kHz) {
    int m = (int)(kHz / 1000);
    if (m == 2484) return 14;
    if (m >= 2412 && m < 2484) return (m - 2407) / 5;
    if (m >= 5150 && m < 5925) return (m - 5000) / 5;
    if (m >= 5925 && m <= 7125) return (m - 5950) / 5;
    return 0;
}
inline const wchar_t* nf_wifi_standard(int phy, u32 kHz) {
    switch (phy) {
    case 11: return L"Wi-Fi 7 (802.11be)";
    case 10: return nf_band(kHz) == 6 ? L"Wi-Fi 6E (802.11ax)" : L"Wi-Fi 6 (802.11ax)";
    case 9: return L"WiGig (802.11ad)";
    case 8: return L"Wi-Fi 5 (802.11ac)";
    case 7: return L"Wi-Fi 4 (802.11n)";
    case 6: return L"802.11g";  case 5: return L"802.11b";  case 4: return L"802.11a";
    default: return 0;
    }
}
inline const wchar_t* nf_auth(int a) {
    switch (a) {
    case 1: return L"Open (no password)";   case 2: return L"Shared key (WEP)";
    case 3: return L"WPA-Enterprise";       case 4: return L"WPA-Personal";      case 5: return L"WPA (ad hoc)";
    case 6: return L"WPA2-Enterprise";      case 7: return L"WPA2-Personal";
    case 8: return L"WPA3-Enterprise 192-bit"; case 9: return L"WPA3-Personal";  case 10: return L"Enhanced Open (OWE)";
    case 11: return L"WPA3-Enterprise";
    default: return 0;
    }
}
inline const wchar_t* nf_cipher(int c) {
    switch (c) {
    case 0: return L"None";        case 1: return L"WEP (40-bit)";  case 2: return L"TKIP";  case 4: return L"AES (CCMP)";
    case 5: return L"WEP (104-bit)"; case 8: return L"AES (GCMP)";  case 9: return L"AES (GCMP-256)"; case 10: return L"AES (CCMP-256)";
    case 0x100: return L"Group cipher"; case 0x101: return L"WEP";
    default: return 0;
    }
}
// 0 fine, 1 weak (old encryption anyone can break), 2 none
inline int nf_wifi_risk(int auth, int cipher) {
    if (auth == 1 && cipher == 0) return 2;
    if (auth == 2 || auth == 3 || auth == 4 || auth == 5 || cipher == 1 || cipher == 2 || cipher == 5 || cipher == 0x101) return 1;
    return 0;
}
inline const wchar_t* nf_signal_word(int rssi, bool rssiOk, int quality) {
    if (rssiOk && rssi < 0) return rssi >= -55 ? L"Excellent" : rssi >= -65 ? L"Good" : rssi >= -75 ? L"Fair" : L"Weak";
    return quality >= 80 ? L"Excellent" : quality >= 60 ? L"Good" : quality >= 40 ? L"Fair" : L"Weak";
}
// Windows' signal quality from the signal strength: -100 dBm is 0%, -50 dBm and stronger is 100%.
inline int nf_rssi_quality(int rssi) { int q = 2 * (rssi + 100); return q < 0 ? 0 : q > 100 ? 100 : q; }
inline int nf_bars(int quality) { return quality >= 80 ? 4 : quality >= 60 ? 3 : quality >= 40 ? 2 : quality > 0 ? 1 : 0; }

// ---- driver details (the adapter's class key in the registry)
// "3-18-2026" or "03-18-2026" -> "2026-03-18"
inline void nf_driver_date(const wchar_t* s, wchar_t* out, int cap) {
    out[0] = 0; if (!s) return;
    int m = 0, d = 0, y = 0, i = 0;
    while (s[i] >= '0' && s[i] <= '9') m = m * 10 + (s[i++] - '0'); if (s[i++] != '-') return;
    while (s[i] >= '0' && s[i] <= '9') d = d * 10 + (s[i++] - '0'); if (s[i++] != '-') return;
    while (s[i] >= '0' && s[i] <= '9') y = y * 10 + (s[i++] - '0');
    if (y < 1990 || m < 1 || m > 12 || d < 1 || d > 31) return;
    WB w(out, cap); w.u((u64)y).c('-'); if (m < 10) w.c('0'); w.u((u64)m).c('-'); if (d < 10) w.c('0'); w.u((u64)d);
}
// "pci\ven_8086&dev_2725&subsys_00248086" -> bus "PCI Express", ids "8086:2725"
inline const wchar_t* nf_bus(const wchar_t* id) {
    if (wstarts_ci(id, L"pci\\")) return L"PCI Express";
    if (wstarts_ci(id, L"usb\\")) return L"USB";
    if (wstarts_ci(id, L"bth") || wfind_ci(id, L"bthenum")) return L"Bluetooth";
    if (wstarts_ci(id, L"sd\\")) return L"SDIO";
    return 0;
}
inline bool nf_hw_ids(const wchar_t* id, wchar_t* out, int cap) {
    const wchar_t* v = wfind_ci(id, L"ven_"); if (!v) v = wfind_ci(id, L"vid_");
    const wchar_t* d = wfind_ci(id, L"dev_"); if (!d) d = wfind_ci(id, L"pid_");
    if (!v || !d) return false;
    WB w(out, cap);
    for (int i = 4; i < 8 && v[i]; i++) w.c(v[i] >= 'a' && v[i] <= 'f' ? (wchar_t)(v[i] - 32) : v[i]);
    w.c(':');
    for (int i = 4; i < 8 && d[i]; i++) w.c(d[i] >= 'a' && d[i] <= 'f' ? (wchar_t)(d[i] - 32) : d[i]);
    return w.n == 9;
}

// Makers of network chips and adapters, by PCI or USB vendor ID.
inline const wchar_t* nf_vendor(u16 v) {
    switch (v) {
    case 0x8086: case 0x8087: return L"Intel";   case 0x10EC: case 0x0BDA: return L"Realtek";
    case 0x14E4: case 0x0A5C: return L"Broadcom";   case 0x168C: case 0x1969: case 0x17CB: case 0x0CF3: return L"Qualcomm";
    case 0x14C3: case 0x0E8D: return L"MediaTek";   case 0x1D6A: return L"Marvell (Aquantia)";   case 0x11AB: return L"Marvell";
    case 0x15B3: return L"NVIDIA (Mellanox)";   case 0x10DE: return L"NVIDIA";   case 0x1022: return L"AMD";
    case 0x0B95: return L"ASIX";   case 0x2357: return L"TP-Link";   case 0x2001: return L"D-Link";   case 0x0846: return L"NETGEAR";
    case 0x13B1: return L"Linksys";   case 0x05AC: case 0x106B: return L"Apple";   case 0x04E8: return L"Samsung";   case 0x18D1: return L"Google";
    case 0x12D1: return L"Huawei";   case 0x2C7C: return L"Quectel";   case 0x1199: return L"Sierra Wireless";   case 0x1EAC: return L"Quectel";
    case 0x1B21: return L"ASMedia";   case 0x1AB8: return L"Parallels";   case 0x15AD: return L"VMware";   case 0x80EE: return L"VirtualBox";
    case 0x1414: return L"Microsoft";   case 0x1AF4: return L"Red Hat (VirtIO)";
    default: return 0;
    }
}
inline u16 nf_hex16(const wchar_t* s) { u16 v = 0; for (int i = 0; i < 4 && s[i]; i++) { wchar_t c = s[i]; v = (u16)(v << 4 | (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0)); } return v; }

// ---- rates
inline double nf_rate(u64 prev, u64 cur, double sec) { return sec > 0 && cur >= prev ? (double)(cur - prev) / sec : 0; }

// ---- raw structures handed back by Windows (x64 layouts, pointers are 8 bytes)
inline const u8* nf_ptr(const u8* p, int off) { const u8* r; mem_copy(&r, p + off, sizeof r); return r; }
// A NUL-terminated UTF-16 string in memory (wchar_t is 16-bit on both targets, but don't rely on alignment)
inline void nf_wstr(const u8* s, wchar_t* out, int cap) {
    int k = 0;
    if (s) for (; k < cap - 1; k++) { u16 c = nf_rd16(s + 2 * k); if (!c) break; out[k] = (wchar_t)c; }
    out[k] = 0;
}
// UTF-8 bytes (a Wi-Fi network's name) to UTF-16; bad bytes become U+FFFD.
inline void nf_utf8(const u8* s, int n, wchar_t* out, int cap) {
    WB w(out, cap);
    for (int i = 0; i < n;) {
        u32 c = s[i], need = 0;
        if (c < 0x80) need = 0; else if ((c & 0xE0) == 0xC0) { need = 1; c &= 0x1F; } else if ((c & 0xF0) == 0xE0) { need = 2; c &= 0x0F; }
        else if ((c & 0xF8) == 0xF0) { need = 3; c &= 0x07; } else { w.c(0xFFFD); i++; continue; }
        if (need && i + (int)need >= n) { w.c(0xFFFD); break; }
        bool bad = false;
        for (u32 k = 1; k <= need; k++) { u8 b = s[i + k]; if ((b & 0xC0) != 0x80) { bad = true; break; } c = (c << 6) | (b & 0x3F); }
        if (bad) { w.c(0xFFFD); i++; continue; }
        i += 1 + need;
        if (c >= 0x10000) { if (w.n + 2 < cap) { c -= 0x10000; w.c((wchar_t)(0xD800 + (c >> 10))).c((wchar_t)(0xDC00 + (c & 0x3FF))); } }
        else w.c((wchar_t)c);
    }
}
// SOCKADDR_IN (family 2) or SOCKADDR_IN6 (family 23) to text. raw gets the 4 or 16 address bytes.
inline bool nf_sockaddr(const u8* sa, int len, wchar_t* out, int cap, u8* raw, bool& v6) {
    out[0] = 0;
    if (!sa || len < 8) return false;
    u16 fam = nf_rd16(sa);
    if (fam == 2 && len >= 16) { v6 = false; for (int i = 0; i < 4; i++) raw[i] = sa[4 + i]; nf_ipv4(raw, out, cap); return true; }
    if (fam == 23 && len >= 28) { v6 = true; for (int i = 0; i < 16; i++) raw[i] = sa[8 + i]; nf_ipv6(raw, out, cap); return true; }
    return false;
}
// SOCKET_ADDRESS: lpSockaddr@0, iSockaddrLength@8
inline bool nf_sockaddr_at(const u8* sock, wchar_t* out, int cap, u8* raw, bool& v6) { return nf_sockaddr(nf_ptr(sock, 0), (int)nf_rd32(sock + 8), out, cap, raw, v6); }

inline int nf_ip_rank(const NetIp& p) {   // the order addresses are listed in
    switch (p.kind) { case NK_V4: return 0; case NK_V4_AUTO: return 1; case NK_V6_GLOBAL: return 2; case NK_V6_TEMP: return 3; case NK_V6_ULA: return 4; default: return 5; }
}

// One IP_ADAPTER_ADDRESSES_LH (448 bytes). Fills the adapter's identity, addresses, gateways, DNS servers
// and DHCP server; the interface row (GetIfEntry2) fills in the rest.
enum { GAA_DHCP = 0x4, GAA_V4 = 0x80, GAA_V6 = 0x100 };
inline bool nf_gaa_one(const u8* a, NetAdapter& o) {
    u32 len = nf_rd32(a);
    if (len < 448) return false;
    o.ifIndex = nf_rd32(a + 4);
    const u8* name = nf_ptr(a, 16);
    if (name) { int k = 0; for (; k < 39 && name[k]; k++) o.guidStr[k] = (wchar_t)name[k]; o.guidStr[k] = 0; }
    nf_wstr(nf_ptr(a, 56), o.dnsSuffix, 64);
    nf_wstr(nf_ptr(a, 64), o.desc, 96);
    nf_wstr(nf_ptr(a, 72), o.alias, 64);
    o.macLen = (int)nf_rd32(a + 88); if (o.macLen > 8) o.macLen = 8;
    for (int i = 0; i < o.macLen; i++) o.mac[i] = a[80 + i];
    u32 fl = nf_rd32(a + 92);
    o.dhcp = fl & GAA_DHCP; o.ipv4On = fl & GAA_V4; o.ipv6On = fl & GAA_V6;
    o.mtu = nf_rd32(a + 96); o.ifType = nf_rd32(a + 100); o.oper = (int)nf_rd32(a + 104);
    o.txSpeed = nf_rd64(a + 184); o.rxSpeed = nf_rd64(a + 192);
    o.ipv4Metric = nf_rd32(a + 216); o.ipv6Metric = nf_rd32(a + 220); o.luid = nf_rd64(a + 224);
    o.tunnelType = nf_rd32(a + 272);
    u8 raw[16]; bool v6 = false;
    o.ipN = 0;
    for (const u8* u = nf_ptr(a, 24); u && o.ipN < NIP_MAX; u = nf_ptr(u, 8)) {
        NetIp& p = o.ip[o.ipN];
        if (!nf_sockaddr_at(u + 16, p.addr, 46, raw, v6)) continue;
        p.v6 = v6; p.origin = (int)nf_rd32(u + 32); p.suffix = (int)nf_rd32(u + 36); p.dad = (int)nf_rd32(u + 40);
        p.validSec = nf_rd32(u + 44); p.prefSec = nf_rd32(u + 48); p.prefix = u[56];
        p.kind = nf_ip_kind(raw, v6, p.suffix);
        mem_zero(p.raw, 16); for (int i = 0; i < (v6 ? 16 : 4); i++) p.raw[i] = raw[i];
        o.ipN++;
    }
    for (int i = 1; i < o.ipN; i++)   // stable insertion sort by kind
        for (int j = i; j > 0 && nf_ip_rank(o.ip[j]) < nf_ip_rank(o.ip[j - 1]); j--) { NetIp t = o.ip[j]; o.ip[j] = o.ip[j - 1]; o.ip[j - 1] = t; }
    o.gwN = 0; o.gw4Ok = false;
    for (const u8* g = nf_ptr(a, 208); g; g = nf_ptr(g, 8)) {
        wchar_t t[46];
        if (!nf_sockaddr_at(g + 16, t, 46, raw, v6)) continue;
        if (!v6 && !o.gw4Ok) { o.gw4 = nf_rd32(raw); o.gw4Ok = o.gw4 != 0; }
        if (o.gwN < NGW_MAX) wcopy(o.gw[o.gwN++], 46, t);
    }
    o.dnsN = 0;
    for (const u8* d = nf_ptr(a, 48); d && o.dnsN < NDNS_MAX; d = nf_ptr(d, 8)) {
        wchar_t t[46];
        if (!nf_sockaddr_at(d + 16, t, 46, raw, v6)) continue;
        if (v6 && wstarts_ci(t, L"fec0:0:0:ffff::")) continue;   // placeholders Windows lists when it has no IPv6 DNS server
        wcopy(o.dns[o.dnsN++], 46, t);
    }
    o.dhcpServer[0] = 0;
    if (o.dhcp) nf_sockaddr_at(a + 232, o.dhcpServer, 46, raw, v6);
    return true;
}

// WLAN_CONNECTION_ATTRIBUTES (604 bytes)
inline bool nf_wlan_conn(const u8* p, u32 n, NetAdapter& o) {
    if (n < 604) return false;
    o.wlanConn = nf_rd32(p) == 1;   // wlan_interface_state_connected
    nf_wstr(p + 8, o.profile, 64);
    u32 sl = nf_rd32(p + 520); if (sl > 32) sl = 32;
    nf_utf8(p + 524, (int)sl, o.ssid, 34);
    o.bssidOk = false;
    for (int i = 0; i < 6; i++) { o.bssid[i] = p[560 + i]; if (o.bssid[i]) o.bssidOk = true; }
    o.phy = (int)nf_rd32(p + 568); o.signal = (int)nf_rd32(p + 576);
    o.rxKbps = nf_rd32(p + 580); o.txKbps = nf_rd32(p + 584);
    o.oneX = nf_rd32(p + 592) != 0; o.auth = (int)nf_rd32(p + 596); o.cipher = (int)nf_rd32(p + 600);
    return true;
}
// WLAN_BSS_LIST: the entry for the access point we're on (centre frequency in kHz and its signal in dBm).
inline bool nf_bss_find(const u8* list, u32 bytes, const u8* bssid, u32& kHz, int& rssi) {
    if (bytes < 8) return false;
    u32 cnt = nf_rd32(list + 4);
    for (u32 i = 0; i < cnt && 8 + (i + 1) * 360 <= bytes; i++) {
        const u8* e = list + 8 + i * 360;
        if (!nf_same(e + 40, bssid, 6)) continue;
        kHz = nf_rd32(e + 92); rssi = (int)nf_rd32(e + 56);
        return kHz != 0;
    }
    return false;
}
// The centre frequency when Windows won't give the access point's details: only certain for 2.4 and 5 GHz
// with a radio older than Wi-Fi 6 (6 GHz reuses the channel numbers).
inline u32 nf_freq_guess(int ch, int phy) {
    if (ch <= 0 || phy >= 10 || phy <= 0) return 0;
    if (ch == 14) return 2484000;
    if (ch <= 13) return (u32)(2407 + 5 * ch) * 1000;
    if (ch >= 32 && ch <= 177) return (u32)(5000 + 5 * ch) * 1000;
    return 0;
}

// Ping summary over the recent replies.
struct NfPing { int got, lost, avg, lo, hi, jitter; };
inline NfPing nf_ping_stats(const short* h, int n) {
    NfPing r = {0, 0, 0, 0, 0, 0};
    int sum = 0, prev = -1, jsum = 0, jn = 0;
    for (int i = 0; i < n; i++) {
        if (h[i] < 0) { r.lost++; continue; }
        if (!r.got || h[i] < r.lo) r.lo = h[i];
        if (!r.got || h[i] > r.hi) r.hi = h[i];
        r.got++; sum += h[i];
        if (prev >= 0) { jsum += h[i] > prev ? h[i] - prev : prev - h[i]; jn++; }
        prev = h[i];
    }
    if (r.got) r.avg = (sum + r.got / 2) / r.got;
    if (jn) r.jitter = (jsum + jn / 2) / jn;
    return r;
}
// Push a value onto a fixed history, dropping the oldest.
inline void nf_push(float* h, int& n, int cap, float v) { if (n < cap) h[n++] = v; else { for (int i = 1; i < cap; i++) h[i - 1] = h[i]; h[cap - 1] = v; } }
inline void nf_push_s(short* h, int& n, int cap, short v) { if (n < cap) h[n++] = v; else { for (int i = 1; i < cap; i++) h[i - 1] = h[i]; h[cap - 1] = v; } }

// Adapter order: connected first, then real hardware, then Ethernet, Wi-Fi, others; then by name.
inline int nf_kind_rank(const NetAdapter& a) {
    const wchar_t* k = nf_kind(a);
    return weq(k, L"Ethernet") ? 0 : weq(k, L"Wi-Fi") ? 1 : weq(k, L"Mobile broadband") ? 2 : weq(k, L"Bluetooth") ? 4 : 3;
}
inline int nf_wcmp_ci(const wchar_t* a, const wchar_t* b) {
    for (;; a++, b++) { wchar_t x = wlower(*a), y = wlower(*b); if (x != y) return x < y ? -1 : 1; if (!x) return 0; }
}
inline bool nf_before(const NetAdapter& a, const NetAdapter& b) {
    bool ua = a.oper == OPER_UP, ub = b.oper == OPER_UP;
    if (ua != ub) return ua;
    if (a.hardware != b.hardware) return a.hardware;
    int ka = nf_kind_rank(a), kb = nf_kind_rank(b);
    if (ka != kb) return ka < kb;
    return nf_wcmp_ci(a.alias, b.alias) < 0;
}
