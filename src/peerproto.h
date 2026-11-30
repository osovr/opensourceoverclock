// The wire format for OSOVR's LAN discovery beacon: a single UDP broadcast packet, ASCII, one line, that lets
// another copy of OSOVR (and only OSOVR: it carries a fixed tag) notice this PC. Sent and listened for only
// while remote monitoring is turned on; off by default like remote monitoring itself.
//   NFT1 <port> <pair 0|1> <name>
// <name> has spaces turned into underscores and anything outside A-Z a-z 0-9 _ . - dropped, capped at 24 bytes.
// <pair> says this PC will hand its access key to a phone that types the PIN shown on this PC's screen (GET /api/pair).
// The beacon itself never carries a key or anything else secret: older versions put the key in it, and a key found in a
// received beacon is thrown away. Everything on this network can read a broadcast, so nothing in it may be worth stealing.
#pragma once
#include "rparse.h"

enum { PEER_MAX = 12, PEER_NAME_CAP = 24, PEER_LINE_CAP = 96, PEER_STALE_MS = 20000 };

struct PeerBeacon { int port; bool trust; char name[PEER_NAME_CAP + 1]; char key[48]; bool haveKey; };   // key/haveKey stay empty: kept so older callers still compile

// Keeps letters, digits, underscore, dot and hyphen; a run of anything else (including a space) becomes one
// underscore. Always null-terminates within cap. Used both for this PC's own name before sending and (just as
// strictly) for a name decoded from the network, since that one came from someone else on the LAN.
inline void peer_name_sanitize(const wchar_t* wsrc, char* out, int cap) {
    int n = 0; bool gap = true;
    for (int i = 0; wsrc[i] && n < cap - 1; i++) {
        wchar_t c = wsrc[i];
        bool ok = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_' || c == L'.' || c == L'-';
        if (ok) { out[n++] = (char)c; gap = false; }
        else if (!gap && n < cap - 1) { out[n++] = '_'; gap = true; }
    }
    while (n && out[n - 1] == '_') n--;   // no trailing filler
    out[n] = 0;
    if (!n) { static const char d[] = "pc"; for (int i = 0; d[i] && i < cap - 1; i++) out[i] = d[i]; out[cap - 1 < 2 ? 0 : 2] = 0; }
}

// Builds the line to send. Returns the length written (not counting the null), or 0 if it wouldn't fit.
inline int peer_beacon_encode(const PeerBeacon& b, char* out, int cap) {
    OB o(out, cap);
    o.s("NFT1 ").u((u64)(b.port < 0 ? 0 : b.port)).c(' ').c(b.trust ? '1' : '0').c(' ').s(b.name[0] ? b.name : "pc");
    return o.over ? 0 : o.n;
}

// Parses a received line (NUL-terminated, from the network: never trust it further than this). false on anything
// that doesn't look like one of ours. A too-long or malformed key is dropped (haveKey stays false) rather than
// rejecting the whole beacon, so a peer without trust on still shows up by name.
inline bool peer_beacon_decode(const char* line, PeerBeacon& b) {
    mem_zero(&b, sizeof b);
    if (line[0] != 'N' || line[1] != 'F' || line[2] != 'T' || line[3] != '1' || line[4] != ' ') return false;
    int i = 5, port = 0, digits = 0;
    while (line[i] >= '0' && line[i] <= '9' && digits < 6) { port = port * 10 + (line[i] - '0'); i++; digits++; }
    if (!digits || line[i] != ' ') return false;
    i++;
    if (line[i] != '0' && line[i] != '1') return false;
    bool trust = line[i] == '1'; i++;
    if (line[i] != ' ') return false;
    i++;
    int n = 0;
    while (line[i] && line[i] != ' ' && n < PEER_NAME_CAP) {   // from the network: only letters, digits _ . - survive
        char c = line[i++];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-';
        b.name[n++] = ok ? c : '_';
    }
    if (!n) return false;
    b.name[n] = 0;
    // anything after the name (an old version's key) is ignored on purpose
    b.port = port > 0 && port < 65536 ? port : 0;
    b.trust = trust;
    return b.port != 0;
}
