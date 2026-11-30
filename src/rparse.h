// Remote monitoring, the portable parts: reading an HTTP request, the access key, which addresses may
// connect, and writing JSON and Prometheus text. No Windows calls, so they're tested anywhere.
#pragma once
#include "util.h"

// ---- HTTP request (only what the dashboard needs: GET, a path, a query, an Authorization header)
struct HttpReq { char method[8], path[64], query[512], auth[96], nft[112], origin[80]; bool fwd; char wsKey[40], wsProto[200]; bool upgrade; };   // ws*: a WebSocket upgrade   // fwd: passed on by a proxy (Tailscale Funnel, or any reverse proxy)
inline bool rp_lower_eq(const char* a, const char* b, int n) {
    for (int i = 0; i < n; i++) { char x = a[i], y = b[i]; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return false; }
    return true;
}
// buf holds the request up to the blank line (or what arrived). Returns false when it isn't a request line.
inline bool rp_parse(const char* buf, int n, HttpReq& r) {
    mem_zero(&r, sizeof r);
    int i = 0, k = 0;
    while (i < n && buf[i] != ' ' && k < 7) r.method[k++] = buf[i++];
    if (i >= n || buf[i] != ' ' || !k) return false;
    i++; k = 0;
    while (i < n && buf[i] != ' ' && buf[i] != '?' && buf[i] != '\r' && k < 63) r.path[k++] = buf[i++];
    if (!k || r.path[0] != '/') return false;
    if (i < n && buf[i] == '?') { i++; k = 0; while (i < n && buf[i] != ' ' && buf[i] != '\r' && k < 511) r.query[k++] = buf[i++]; }
    while (i < n && buf[i] != '\n') i++;   // the rest of the request line
    while (++i < n) {   // headers
        int s = i; while (i < n && buf[i] != '\n') i++;
        int e = i; if (e > s && buf[e - 1] == '\r') e--;
        if (e == s) break;   // blank line
        // Anything a reverse proxy adds marks the request as having come from further away than the address it connects from.
        static const char* const hints[] = {"x-forwarded-for:", "tailscale-funnel-request:", "forwarded:", "x-real-ip:", "cf-connecting-ip:", "x-forwarded-host:", "x-forwarded-proto:", "x-forwarded-port:", "via:", "true-client-ip:", "x-original-forwarded-for:"};
        for (const char* h : hints) { int hl = 0; while (h[hl]) hl++; if (e - s > hl && rp_lower_eq(buf + s, h, hl)) { r.fwd = true; break; } }
        if (e - s > 7 && rp_lower_eq(buf + s, "origin:", 7)) {
            int v = s + 7; while (v < e && buf[v] == ' ') v++;
            k = 0; while (v < e && k < 79) r.origin[k++] = buf[v++];
            r.origin[k] = 0;
        }
        auto hval = [&](const char* name, int nl, char* out, int cap) {   // a header's value, when this line is that header
            if (e - s <= nl || !rp_lower_eq(buf + s, name, nl)) return false;
            int v = s + nl; while (v < e && buf[v] == ' ') v++;
            int q = 0; while (v < e && q < cap - 1) out[q++] = buf[v++];
            out[q] = 0; return true;
        };
        hval("sec-websocket-key:", 18, r.wsKey, 40);
        hval("sec-websocket-protocol:", 23, r.wsProto, 200);
        { char up[16]; if (hval("upgrade:", 8, up, 16) && rp_lower_eq(up, "websocket", 9)) r.upgrade = true; }
        if (e - s > 15 && rp_lower_eq(buf + s, "authorization:", 14)) {
            int v = s + 14; while (v < e && buf[v] == ' ') v++;
            if (e - v > 7 && rp_lower_eq(buf + v, "bearer ", 7)) { v += 7; k = 0; while (v < e && k < 95) r.auth[k++] = buf[v++]; }
            else if (e - v > 9 && rp_lower_eq(buf + v, "nft-hmac ", 9)) { v += 9; k = 0; while (v < e && k < 111) r.nft[k++] = buf[v++]; }   // nonce.proof (see nft_auth)
        }
    }
    return true;
}
inline bool rp_complete(const char* buf, int n) {   // the blank line after the headers arrived
    for (int i = 3; i < n; i++) if (buf[i] == '\n' && buf[i - 1] == '\r' && buf[i - 2] == '\n') return true;
    return false;
}
// Where the body starts (just past the blank line), or -1 while the headers aren't all here.
inline int rp_body_at(const char* buf, int n) {
    for (int i = 3; i < n; i++) if (buf[i] == '\n' && buf[i - 1] == '\r' && buf[i - 2] == '\n') return i + 1;
    return -1;
}
// Content-Length from the headers in buf[0, hdrEnd): -1 if it's missing or isn't a plain number up to 120 billion (100 GB fits).
inline long long rp_content_length(const char* buf, int hdrEnd) {
    static const char name[] = "content-length:";
    for (int i = 0; i + 15 < hdrEnd; i++) {
        if (i && buf[i - 1] != '\n') continue;
        if (!rp_lower_eq(buf + i, name, 15)) continue;
        int j = i + 15; while (j < hdrEnd && buf[j] == ' ') j++;
        long long v = 0; int d = 0;
        while (j < hdrEnd && buf[j] >= '0' && buf[j] <= '9') { v = v * 10 + (buf[j] - '0'); if (++d > 12) return -1; j++; }
        while (j < hdrEnd && buf[j] == ' ') j++;
        if (!d || j >= hdrEnd || buf[j] != '\r' || v > 120000000000LL) return -1;
        return v;
    }
    return -1;
}
inline int rp_hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
// A query parameter's value, %XX decoded. "k=abc&x=1" -> "abc" for "k".
inline bool rp_param(const char* q, const char* name, char* out, int cap) {
    out[0] = 0;
    int nl = 0; while (name[nl]) nl++;
    for (const char* p = q; *p; ) {
        const char* s = p; while (*p && *p != '&') p++;
        if (p - s > nl && s[nl] == '=' && rp_lower_eq(s, name, nl)) {
            int k = 0;
            for (const char* v = s + nl + 1; v < p && k < cap - 1; v++) {
                if (*v == '%' && v + 2 < p && rp_hex(v[1]) >= 0 && rp_hex(v[2]) >= 0) { out[k++] = (char)(rp_hex(v[1]) * 16 + rp_hex(v[2])); v += 2; }
                else out[k++] = *v == '+' ? ' ' : *v;
            }
            out[k] = 0;
            return true;
        }
        if (*p) p++;
    }
    return false;
}
// Compares the key without stopping at the first difference, so the time taken says nothing about it.
inline bool rp_key_ok(const char* given, const char* key) {
    int lg = 0, lk = 0; while (given[lg]) lg++; while (key[lk]) lk++;
    if (!lk) return false;
    u32 d = (u32)(lg ^ lk);
    for (int i = 0; i < lk; i++) d |= (u32)((i < lg ? given[i] : 0) ^ key[i]);
    return d == 0;
}
// 16 random bytes as 26 lowercase base32 letters and digits (easy to read out, safe in a URL).
inline void rp_key_text(const u8* b, int n, char* out) {
    static const char a[] = "abcdefghijklmnopqrstuvwxyz234567";
    int bits = 0, k = 0; u32 acc = 0;
    for (int i = 0; i < n; i++) { acc = (acc << 8) | b[i]; bits += 8; while (bits >= 5) { out[k++] = a[(acc >> (bits - 5)) & 31]; bits -= 5; } }
    if (bits) out[k++] = a[(acc << (5 - bits)) & 31];
    out[k] = 0;
}
inline bool rp_fp_valid(const char* f) {   // a certificate fingerprint: 40 or 64 hex digits
    int n = 0;
    for (; f[n]; n++) { char c = f[n]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false; }
    return n == 40 || n == 64;
}
inline bool rp_key_valid(const char* k) {   // what rp_key_text makes, 20 to 40 characters
    int n = 0;
    for (; k[n]; n++) { char c = k[n]; if (!((c >= 'a' && c <= 'z') || (c >= '2' && c <= '7'))) return false; }
    return n >= 20 && n <= 40;
}
// Addresses allowed to connect: this PC, the local network (RFC 1918, link-local) and carrier-grade NAT
// (100.64/10, which Tailscale uses). Anything else is refused before reading a byte.
inline bool rp_peer_ok(const u8* a) {
    return a[0] == 127 || a[0] == 10 || (a[0] == 172 && (a[1] & 0xF0) == 16) || (a[0] == 192 && a[1] == 168) ||
           (a[0] == 169 && a[1] == 254) || (a[0] == 100 && (a[1] & 0xC0) == 64);
}

inline bool rp_ipv4(const char* s, u8* out);
// The browser's Origin header for a page served by another OSOVR PC: "https://", a local-network or Tailscale address, a
// port. Only those may read the API from another page (the Rigs page does); no other website gets a cross-origin answer.
inline bool rp_origin_ok(const char* o) {
    if (o[0] != 'h' || o[1] != 't' || o[2] != 't' || o[3] != 'p' || o[4] != 's' || o[5] != ':' || o[6] != '/' || o[7] != '/') return false;
    const char* s = o + 8; u8 a[4];
    char ip[20]; int n = 0; while (s[n] && s[n] != ':' && n < 19) { ip[n] = s[n]; n++; } ip[n] = 0;
    if (s[n] == ':') { const char* p = s + n + 1; int d = 0; if (!*p) return false; for (; p[d]; d++) if (p[d] < '0' || p[d] > '9' || d > 4) return false; } else if (s[n]) return false;
    return rp_ipv4(ip, a) && rp_peer_ok(a);
}

// ---- text output into a byte buffer (UTF-8)
struct OB {
    char* p; int cap, n; bool over;
    OB(char* b, int c) : p(b), cap(c), n(0), over(false) { if (cap) p[0] = 0; }
    OB& c(char ch) { if (n < cap - 1) { p[n++] = ch; p[n] = 0; } else over = true; return *this; }
    OB& s(const char* t) { while (t && *t) c(*t++); return *this; }
    OB& u(u64 v) { char t[24]; int k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) c(t[--k]); return *this; }
    OB& i(i64 v) { if (v < 0) { c('-'); v = -v; } return u((u64)v); }
    OB& f(double v, int dec) {   // fixed decimals; NaN and infinities as 0
        if (!(v == v) || v > 1e15 || v < -1e15) v = 0;
        if (v < 0) { c('-'); v = -v; }
        double m = 1; for (int k = 0; k < dec; k++) m *= 10;
        u64 t = (u64)(v * m + 0.5);
        u(t / (u64)m);
        if (dec) { c('.'); u64 fr = t % (u64)m; char d[16]; for (int k = dec - 1; k >= 0; k--) { d[k] = (char)('0' + fr % 10); fr /= 10; } for (int k = 0; k < dec; k++) c(d[k]); }
        return *this;
    }
    // UTF-16 to UTF-8, escaped for a JSON string (quotes included)
    OB& js(const wchar_t* t) {
        c('"');
        for (int i = 0; t && t[i]; i++) {
            u32 ch = (u16)t[i];
            if (ch >= 0xD800 && ch < 0xDC00 && t[i + 1] >= 0xDC00 && t[i + 1] < 0xE000) { ch = 0x10000 + ((ch - 0xD800) << 10) + ((u16)t[i + 1] - 0xDC00); i++; }
            if (ch == '"' || ch == '\\') { c('\\'); c((char)ch); }
            else if (ch < 0x20) { s("\\u00"); c("0123456789abcdef"[ch >> 4]); c("0123456789abcdef"[ch & 15]); }
            else utf8(ch);
        }
        return c('"');
    }
    OB& utf8(u32 ch) {
        if (ch < 0x80) c((char)ch);
        else if (ch < 0x800) { c((char)(0xC0 | (ch >> 6))); c((char)(0x80 | (ch & 63))); }
        else if (ch < 0x10000) { c((char)(0xE0 | (ch >> 12))); c((char)(0x80 | ((ch >> 6) & 63))); c((char)(0x80 | (ch & 63))); }
        else { c((char)(0xF0 | (ch >> 18))); c((char)(0x80 | ((ch >> 12) & 63))); c((char)(0x80 | ((ch >> 6) & 63))); c((char)(0x80 | (ch & 63))); }
        return *this;
    }
    OB& w(const wchar_t* t) { for (int i = 0; t && t[i]; i++) utf8((u16)t[i]); return *this; }   // plain UTF-8, no escaping
    // a Prometheus label value: backslash, quote and newline escaped
    OB& pl(const wchar_t* t) {
        c('"');
        for (int i = 0; t && t[i]; i++) { u32 ch = (u16)t[i]; if (ch == '"' || ch == '\\') { c('\\'); c((char)ch); } else if (ch == '\n') s("\\n"); else if (ch >= 0x20) utf8(ch); }
        return c('"');
    }
};

// ---- a PC pulling a file straight from another PC (the phone only starts it)
// "HTTP/1.1 200 OK" -> 200; -1 when buf isn't a status line.
inline int rp_status_code(const char* buf, int n) {
    if (n < 12 || !rp_lower_eq(buf, "http/1.", 7) || buf[8] != ' ') return -1;
    int v = 0;
    for (int i = 9; i < 12; i++) { if (buf[i] < '0' || buf[i] > '9') return -1; v = v * 10 + (buf[i] - '0'); }
    return v;
}
// The message in {"error":"..."} (what the dashboard server sends with every refusal), copied without the quotes; false if there isn't one.
inline bool rp_json_error(const char* buf, int n, char* out, int cap) {
    static const char key[] = "\"error\":\"";
    out[0] = 0;
    for (int i = 0; i + 9 < n; i++) {
        if (buf[i] != '"' || !rp_lower_eq(buf + i, key, 9)) continue;
        int k = 0; for (int j = i + 9; j < n && buf[j] != '"' && buf[j] != '\\' && k < cap - 1; j++) out[k++] = buf[j];
        out[k] = 0; return k > 0;
    }
    return false;
}
// "192.168.1.20" -> four bytes; false for anything else (no names, no extra text).
inline bool rp_ipv4(const char* s, u8* out) {
    for (int part = 0; part < 4; part++) {
        int v = 0, d = 0;
        while (s[d] >= '0' && s[d] <= '9') { v = v * 10 + (s[d] - '0'); if (++d > 3 || v > 255) return false; }
        if (!d) return false;
        out[part] = (u8)v; s += d;
        if (part < 3) { if (*s != '.') return false; s++; }
    }
    return *s == 0;
}
// A port number 1 to 65535 from plain digits, or 0.
inline int rp_port(const char* s) {
    int v = 0, d = 0;
    for (; s[d] >= '0' && s[d] <= '9'; d++) { v = v * 10 + (s[d] - '0'); if (v > 65535) return 0; }
    return s[d] == 0 && d ? v : 0;
}
// The bytes of a UTF-8 name percent-encoded for a URL (letters, digits and . - _ stay as they are).
inline OB& rp_pct(OB& o, const char* s) {
    for (; *s; s++) {
        u8 ch = (u8)*s;
        bool plain = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '.' || ch == '-' || ch == '_';
        if (plain) o.c((char)ch); else o.c('%').c("0123456789ABCDEF"[ch >> 4]).c("0123456789ABCDEF"[ch & 15]);
    }
    return o;
}

// The login for a WebSocket (a browser can't add an Authorization header to one): the page offers two subprotocols,
// "osovr-play" and "nft.<id>.<nonce>.<proof>"; this copies the second into r.nft so the usual NFT-HMAC check runs.
inline bool rp_ws_login(HttpReq& r) {
    const char* p = r.wsProto; bool play = false; char tok[112]; tok[0] = 0;
    while (*p) {
        while (*p == ' ' || *p == ',') p++;
        int k = 0; char t[160];
        while (*p && *p != ',' && *p != ' ' && k < 159) t[k++] = *p++;
        t[k] = 0;
        if (k == 13 && rp_lower_eq(t, "osovr-play", 13)) play = true;
        else if (k > 4 && k < 115 && t[0] == 'n' && t[1] == 'f' && t[2] == 't' && t[3] == '.') { for (int i = 4; i <= k; i++) tok[i - 4] = t[i]; }
        while (*p && *p != ',') p++;
    }
    if (!play) return false;
    if (tok[0] && !r.nft[0]) for (int i = 0; i < 112; i++) { r.nft[i] = tok[i]; if (!tok[i]) break; }
    return true;
}
