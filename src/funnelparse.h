// Sharing the phone dashboard outside your network through Tailscale Funnel, the portable parts: reading
// what the Tailscale command line prints (its JSON, and the lines it writes while turning Funnel on).
// funnel_win.cpp runs the commands. Tested on Linux with sample output.
#pragma once
#include "util.h"

// ---- a small JSON reader: calls back for every value that isn't an object or array, with its key path
enum { FJ_DEPTH = 8, FJ_KEY = 96 };
struct FjPath { char key[FJ_DEPTH][FJ_KEY]; int depth; };
// type: 's' string (val decoded, escapes simplified), 'b' true, 'f' false, 'n' number, '0' null
typedef void (*FjVisit)(void* ctx, const FjPath& path, char type, const char* val);
struct FjReader {
    const char* p; const char* e; FjVisit visit; void* ctx; FjPath path; bool bad;
    void ws() { while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++; }
    bool str(char* out, int cap) {   // at the opening quote
        if (p >= e || *p != '"') { bad = true; return false; }
        p++; int k = 0;
        while (p < e && *p != '"') {
            char c = *p++;
            if (c == '\\' && p < e) {
                char x = *p++;
                if (x == 'u') { int n = 0; while (n < 4 && p < e) { p++; n++; } c = '?'; }
                else c = x == 'n' ? '\n' : x == 't' ? '\t' : x == 'r' ? '\r' : x == 'b' || x == 'f' ? ' ' : x;
            }
            if (k < cap - 1) out[k++] = c;
        }
        if (k < cap) out[k] = 0;
        if (p >= e) { bad = true; return false; }
        p++;
        return true;
    }
    void value(int level) {
        ws();
        if (p >= e || bad || level > 64) { bad = true; return; }
        char c = *p;
        if (c == '{' || c == '[') {
            bool obj = c == '{'; p++;
            int idx = 0;
            for (;;) {
                ws();
                if (!idx && p < e && *p == (obj ? '}' : ']')) { p++; return; }   // empty; no closing right after a comma
                bool push = path.depth < FJ_DEPTH;
                if (obj) {
                    char k[FJ_KEY]; if (!str(k, FJ_KEY)) return;
                    if (push) wcopy8(path.key[path.depth], k);
                    ws(); if (p >= e || *p != ':') { bad = true; return; } p++;
                } else if (push) { char t[16]; int n = 0, v = idx; char r[16]; do { r[n++] = (char)('0' + v % 10); v /= 10; } while (v); int j = 0; while (n) t[j++] = r[--n]; t[j] = 0; wcopy8(path.key[path.depth], t); }
                if (push) path.depth++;
                value(level + 1);
                if (push) path.depth--;
                if (bad) return;
                idx++;
                ws();
                if (p < e && *p == ',') { p++; continue; }
                if (p < e && *p == (obj ? '}' : ']')) { p++; return; }
                bad = true; return;
            }
        }
        if (c == '"') { static char v[512]; if (str(v, sizeof v) && visit) visit(ctx, path, 's', v); return; }
        if (e - p >= 4 && !mem_cmp_ne(p, "true", 4)) { p += 4; if (visit) visit(ctx, path, 'b', "true"); return; }
        if (e - p >= 5 && !mem_cmp_ne(p, "false", 5)) { p += 5; if (visit) visit(ctx, path, 'f', "false"); return; }
        if (e - p >= 4 && !mem_cmp_ne(p, "null", 4)) { p += 4; if (visit) visit(ctx, path, '0', "null"); return; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            char v[32]; int k = 0;
            while (p < e && (*p == '-' || *p == '+' || *p == '.' || *p == 'e' || *p == 'E' || (*p >= '0' && *p <= '9'))) { if (k < 31) v[k++] = *p; p++; }
            v[k] = 0; if (visit) visit(ctx, path, 'n', v); return;
        }
        bad = true;
    }
    static void wcopy8(char* d, const char* s) { int i = 0; for (; s[i] && i < FJ_KEY - 1; i++) d[i] = s[i]; d[i] = 0; }
};
// Returns false when the text isn't one whole JSON value.
inline bool fj_walk(const char* s, int n, FjVisit visit, void* ctx) {
    FjReader r; r.p = s; r.e = s + n; r.visit = visit; r.ctx = ctx; r.path.depth = 0; r.bad = false;
    r.value(0);
    r.ws();
    return !r.bad && r.p == r.e;
}
inline bool fn_eq(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
inline bool fn_starts(const char* s, const char* p) { while (*p) { if (*s != *p) return false; s++; p++; } return true; }
inline bool fn_ends(const char* s, const char* t) { int a = 0, b = 0; while (s[a]) a++; while (t[b]) b++; return a >= b && fn_eq(s + a - b, t); }
inline const char* fn_find(const char* s, const char* p) { for (; *s; s++) if (fn_starts(s, p)) return s; return 0; }

// ---- `tailscale status --json`: is it running, and this PC's name on the tailnet
struct TsStatus { bool ok; char state[24]; char dnsName[128]; bool online; };   // state: BackendState ("Running", "NeedsLogin", "Stopped"...)
inline void ts_status_visit(void* ctx, const FjPath& p, char type, const char* v) {
    TsStatus& s = *(TsStatus*)ctx;
    if (p.depth == 1 && type == 's' && fn_eq(p.key[0], "BackendState")) { int i = 0; for (; v[i] && i < 23; i++) s.state[i] = v[i]; s.state[i] = 0; }
    if (p.depth == 2 && fn_eq(p.key[0], "Self")) {
        if (type == 's' && fn_eq(p.key[1], "DNSName")) {   // "laptop.tail1234.ts.net." -> without the final dot
            int i = 0; for (; v[i] && i < 127; i++) s.dnsName[i] = v[i]; s.dnsName[i] = 0;
            if (i && s.dnsName[i - 1] == '.') s.dnsName[i - 1] = 0;
        }
        if (fn_eq(p.key[1], "Online")) s.online = type == 'b';
    }
}
inline bool ts_status_parse(const char* json, int n, TsStatus& s) {
    mem_zero(&s, sizeof s);
    s.ok = fj_walk(json, n, ts_status_visit, &s) && s.state[0];
    return s.ok;
}

// ---- `tailscale funnel status --json`: what the PC's https address (port 443) serves, and whether Funnel
// opens it to the internet. OSOVR's own: a proxy to http://127.0.0.1 on one of its ports (8770-8779).
struct TsServe {
    bool ok;
    int proxyPort;        // the 127.0.0.1 port behind https on 443 (0: none, -1: something that isn't OSOVR's)
    bool funnel;          // AllowFunnel for :443
    bool other443;        // 443 serves something else (a folder, text, another program)
    char proxy[128];      // what it proxies to
};
inline int ts_local_port(const char* url) {   // http://127.0.0.1:8770 or localhost:8770 -> 8770
    const char* p = url;
    if (fn_starts(p, "https+insecure://")) p += 17; else if (fn_starts(p, "http://")) p += 7;   // https+insecure: OSOVR's own self-signed certificate
    if (fn_starts(p, "127.0.0.1:")) p += 10; else if (fn_starts(p, "localhost:")) p += 10; else return 0;
    int v = 0, n = 0; while (*p >= '0' && *p <= '9' && n < 6) { v = v * 10 + (*p++ - '0'); n++; }
    if (*p == '/') p++;
    return *p || !n ? 0 : v;
}
inline void ts_serve_visit(void* ctx, const FjPath& p, char type, const char* v) {
    TsServe& s = *(TsServe*)ctx;
    // Web -> "<host>:443" -> Handlers -> "<path>" -> Proxy | Path | Text
    if (p.depth == 5 && fn_eq(p.key[0], "Web") && fn_ends(p.key[1], ":443") && fn_eq(p.key[2], "Handlers")) {
        if (fn_eq(p.key[4], "Proxy") && type == 's') {
            int port = ts_local_port(v);
            int k = 0; for (; v[k] && k < 127; k++) s.proxy[k] = v[k]; s.proxy[k] = 0;
            bool mine = port >= 8770 && port <= 8779 && fn_eq(p.key[3], "/");
            if (mine && s.proxyPort == 0) s.proxyPort = port; else { s.other443 = true; if (!mine) s.proxyPort = -1; }
        } else if ((fn_eq(p.key[4], "Path") || fn_eq(p.key[4], "Text")) && type == 's' && v[0]) s.other443 = true;
    }
    if (p.depth == 2 && fn_eq(p.key[0], "AllowFunnel") && fn_ends(p.key[1], ":443") && type == 'b') s.funnel = true;
    // a TCP forwarder on 443 (no https handler) is someone else's too
    if (p.depth == 3 && fn_eq(p.key[0], "TCP") && fn_eq(p.key[1], "443") && (fn_eq(p.key[2], "TCPForward") || fn_eq(p.key[2], "TerminateTLS")) && type == 's' && v[0]) s.other443 = true;
}
inline bool ts_serve_parse(const char* json, int n, TsServe& s) {
    mem_zero(&s, sizeof s);
    int k = 0; while (k < n && (json[k] == ' ' || json[k] == '\r' || json[k] == '\n' || json[k] == '\t')) k++;
    if (k == n) { s.ok = true; return true; }   // nothing served: an empty answer
    s.ok = fj_walk(json, n, ts_serve_visit, &s);
    return s.ok;
}

// ---- lines the funnel command prints while it works
enum { TL_NONE, TL_APPROVE, TL_PUBLIC };
// A link to open: approving Funnel or HTTPS for the tailnet (login.tailscale.com), or the public address
// (https://<name>.ts.net). url gets the link.
inline int ts_line(const char* line, char* url, int cap) {
    const char* h = fn_find(line, "https://");
    if (!h) return TL_NONE;
    int k = 0; while (h[k] && h[k] != ' ' && h[k] != '\t' && h[k] != '\r' && h[k] != '\n' && h[k] != '"' && k < cap - 1) { url[k] = h[k]; k++; }
    url[k] = 0;
    while (k && (url[k - 1] == '.' || url[k - 1] == ',')) url[--k] = 0;
    if (fn_starts(url, "https://login.tailscale.com/")) return TL_APPROVE;
    const char* host = url + 8; const char* end = host; while (*end && *end != '/' && *end != ':') end++;
    if (end - host > 7 && !mem_cmp_ne(end - 7, ".ts.net", 7)) return TL_PUBLIC;
    return TL_NONE;
}
// The last meaningful line of what a command printed, for telling the user why it failed.
inline void ts_tail(const char* out, char* why, int cap) {
    why[0] = 0;
    const char* best = 0; int bestN = 0;
    for (const char* p = out; *p; ) {
        const char* s = p; while (*p && *p != '\n') p++;
        const char* e = p; if (*p) p++;
        while (s < e && (*s == ' ' || *s == '\t')) s++;
        while (e > s && (e[-1] == '\r' || e[-1] == ' ')) e--;
        if (e - s > 2) { best = s; bestN = (int)(e - s); }
    }
    if (!best) return;
    int k = 0; for (; k < bestN && k < cap - 1; k++) why[k] = best[k];
    why[k] = 0;
}
