// Game streaming extras that don't touch Windows, so the Linux tests can run them:
//   - Wake-on-LAN: reading a MAC address and building the magic packet (6 x 0xFF, then the MAC 16 times).
//   - Resolution matching: which of the monitor's modes best fits the viewer's screen shape.
//   - The connection's health from Windows (SIO_TCP_INFO, TCP_INFO_v0): round trip and how much had to be sent again.
#pragma once
#include "util.h"

// ---------------------------------------------------------------- Wake-on-LAN
// "AA:BB:CC:DD:EE:FF", "aa-bb-cc-dd-ee-ff" or "aabbccddeeff". Not all zero, not broadcast, not multicast.
inline bool wol_parse_mac(const char* s, u8* mac) {
    if (!s) return false;
    int n = 0, nib = -1; bool sep = false;
    for (int i = 0; s[i]; i++) {
        char c = s[i]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) { if ((c == ':' || c == '-') && nib < 0 && n > 0 && n < 6 && !sep) { sep = true; continue; } return false; }
        sep = false;
        if (n >= 6) return false;
        if (nib < 0) nib = d; else { mac[n++] = (u8)(nib << 4 | d); nib = -1; }
    }
    if (n != 6 || nib >= 0) return false;
    bool zero = true, ff = true; for (int i = 0; i < 6; i++) { if (mac[i]) zero = false; if (mac[i] != 0xFF) ff = false; }
    return !zero && !ff && !(mac[0] & 1);
}
inline void wol_mac_text(const u8* mac, char* out) {   // 18 bytes: AA:BB:CC:DD:EE:FF
    static const char hx[] = "0123456789ABCDEF";
    for (int i = 0; i < 6; i++) { out[i * 3] = hx[mac[i] >> 4]; out[i * 3 + 1] = hx[mac[i] & 15]; out[i * 3 + 2] = i < 5 ? ':' : 0; }
}
inline void wol_packet(const u8* mac, u8* out102) {
    for (int i = 0; i < 6; i++) out102[i] = 0xFF;
    for (int r = 0; r < 16; r++) for (int i = 0; i < 6; i++) out102[6 + r * 6 + i] = mac[i];
}
// The directed broadcast address of an IPv4 network (address and prefix length); the all-ones address if the prefix is unusable.
inline void wol_bcast(const u8* ip, int prefix, u8* out) {
    if (prefix < 8 || prefix > 30) { out[0] = out[1] = out[2] = out[3] = 255; return; }
    u32 a = (u32)ip[0] << 24 | (u32)ip[1] << 16 | (u32)ip[2] << 8 | ip[3], m = prefix ? ~0u << (32 - prefix) : 0, b = (a & m) | ~m;
    out[0] = (u8)(b >> 24); out[1] = (u8)(b >> 16); out[2] = (u8)(b >> 8); out[3] = (u8)b;
}

// ---------------------------------------------------------------- resolution matching
struct DispMode { int w, h, hz; };
// The mode whose shape is closest to aw:ah (either way round: a phone held sideways), at the current refresh rate, no
// more pixels than now, at least 720 lines. -1 when nothing fits within 3% or it wouldn't be a real improvement on now.
inline int disp_pick(const DispMode* m, int n, int curW, int curH, int curHz, int aw, int ah) {
    if (aw <= 0 || ah <= 0 || curW <= 0 || curH <= 0) return -1;
    if (ah > aw) { int t = aw; aw = ah; ah = t; }
    double want = (double)aw / ah, nowErr = (double)curW / curH / want - 1; if (nowErr < 0) nowErr = -nowErr;
    int best = -1; double bestErr = 1e9; long long bestA = 0;
    for (int i = 0; i < n; i++) {
        if (m[i].w <= 0 || m[i].h < 720 || m[i].w < m[i].h) continue;
        if (curHz > 1 && (m[i].hz < curHz - 1 || m[i].hz > curHz + 1)) continue;
        long long area = (long long)m[i].w * m[i].h; if (area > (long long)curW * curH * 21 / 20) continue;
        double e = (double)m[i].w / m[i].h / want - 1; if (e < 0) e = -e;
        if (e < bestErr - 1e-9 || (e < bestErr + 1e-9 && area > bestA)) { best = i; bestErr = e; bestA = area; }
    }
    if (best < 0 || bestErr > 0.03 || bestErr > nowErr - 0.02) return -1;
    return best;
}

// ---------------------------------------------------------------- the connection's health (TCP_INFO_v0, 88 bytes)
struct TcpHealth { u32 rttUs; u64 bytesOut; u32 bytesRetrans; bool ok; };
inline TcpHealth tcp_info_read(const u8* p, int n) {
    TcpHealth h; h.rttUs = 0; h.bytesOut = 0; h.bytesRetrans = 0; h.ok = false;
    if (n < 72) return h;
    auto r32 = [&](int o) { return (u32)p[o] | (u32)p[o + 1] << 8 | (u32)p[o + 2] << 16 | (u32)p[o + 3] << 24; };
    h.rttUs = r32(20); h.bytesOut = (u64)r32(48) | (u64)r32(52) << 32; h.bytesRetrans = r32(68); h.ok = true;
    return h;
}
// Per mille of the bytes sent in this stretch that had to be sent again (a stand-in for packet loss on a TCP stream).
inline int tcp_loss_pm(const TcpHealth& a, const TcpHealth& b) {
    if (!a.ok || !b.ok || b.bytesOut <= a.bytesOut || b.bytesRetrans < a.bytesRetrans) return 0;
    u64 out = b.bytesOut - a.bytesOut, re = b.bytesRetrans - a.bytesRetrans;
    u64 pm = re * 1000 / out; return pm > 1000 ? 1000 : (int)pm;
}
