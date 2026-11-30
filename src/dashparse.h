// The phone dashboard's extra pages, portable parts: the 6-digit PIN that guards actions, the process and
// volume requests, and the JSON for them and for the frame-time stream. No Windows calls, so tests run anywhere.
#pragma once
#include "rparse.h"
#include "sha256.h"

// ---- PIN: shown on this PC's screen next to the QR code. Anything that changes the PC (fans, power, tuning profiles, laptop
// modes, killing programs, adding or fetching files) needs it on top of the access key, so a phone that only scanned the
// code can look but not touch. Eight digits; five wrong guesses lock every PIN-guarded action, for longer each time in a row
// (5, 10, 20, 40, 60 minutes), and the PIN itself is replaced the moment a lockout starts, so guesses made before it are worthless.
struct PinGuard { int fails; int lockouts; u64 lockUntil; };
enum { PIN_OK, PIN_WRONG, PIN_LOCKED, PIN_BAD };
enum { PIN_TRIES = 5, PIN_LOCK_MS = 300000, PIN_LOCK_MAX_MS = 3600000, PIN_DIGITS = 8 };
inline bool pin_valid(const char* p) { for (int i = 0; i < PIN_DIGITS; i++) if (p[i] < '0' || p[i] > '9') return false; return p[PIN_DIGITS] == 0; }
inline void pin_make(const u8* r, char* out) {   // r: 4 random bytes; out: PIN_DIGITS + 1 characters
    u32 v = (u32)r[0] | ((u32)r[1] << 8) | ((u32)r[2] << 16) | ((u32)r[3] << 24);
    // 2^32 is not a multiple of a hundred million: the top sliver is folded back first, so no digit is noticeably favoured
    u32 lim = 0xFFFFFFFFu - (0xFFFFFFFFu % 100000000u);
    if (v >= lim) v %= lim;
    v %= 100000000u;
    for (int i = PIN_DIGITS - 1; i >= 0; i--) { out[i] = (char)('0' + v % 10); v /= 10; }
    out[PIN_DIGITS] = 0;
}
inline u64 pin_lock_ms(int lockouts) { u64 ms = PIN_LOCK_MS; for (int i = 1; i < lockouts && ms < PIN_LOCK_MAX_MS; i++) ms *= 2; return ms > PIN_LOCK_MAX_MS ? PIN_LOCK_MAX_MS : ms; }
inline int pin_try(PinGuard& g, const char* given, const char* pin, u64 nowMs) {
    if (g.lockUntil && nowMs < g.lockUntil) return PIN_LOCKED;
    if (g.lockUntil) { g.lockUntil = 0; g.fails = 0; }
    bool ok = pin_valid(given) && pin_valid(pin) && rp_key_ok(given, pin);
    if (ok) { g.fails = 0; g.lockouts = 0; return PIN_OK; }
    if (++g.fails >= PIN_TRIES) { g.lockouts++; g.lockUntil = nowMs + pin_lock_ms(g.lockouts); g.fails = 0; return PIN_LOCKED; }
    return pin_valid(given) ? PIN_WRONG : PIN_BAD;
}
inline int pin_lock_secs(const PinGuard& g, u64 nowMs) { return g.lockUntil > nowMs ? (int)((g.lockUntil - nowMs + 999) / 1000) : 0; }

// ---- one-time download tickets: the phone's browser downloads a drop file through a plain link, which can't carry the
// access key in a header. The phone asks for a ticket (key + PIN), and the link carries that instead: good for one
// download of that one file, for a minute.
enum { TK_SLOTS = 4, TK_LEN = 26, TK_LIFE_MS = 60000, TK_NAME_CAP = 130 };
struct TicketSlot { char t[TK_LEN + 1]; char name[TK_NAME_CAP]; u64 until; };
inline void tk_make(TicketSlot* s, int n, const u8* rnd16, const char* name, u64 nowMs, char* out) {
    int best = 0;
    for (int i = 0; i < n; i++) { if (!s[i].until || s[i].until < nowMs) { best = i; break; } if (s[i].until < s[best].until) best = i; }
    rp_key_text(rnd16, 16, out);   // 26 letters
    int k = 0; for (; out[k] && k < TK_LEN; k++) s[best].t[k] = out[k]; s[best].t[k] = 0;
    k = 0; for (; name[k] && k < TK_NAME_CAP - 1; k++) s[best].name[k] = name[k]; s[best].name[k] = 0;
    s[best].until = nowMs + TK_LIFE_MS;
}
// true when t is a live ticket for exactly this file name; the ticket is used up either way it matches
inline bool tk_use(TicketSlot* s, int n, const char* t, const char* name, u64 nowMs) {
    if (!t[0]) return false;
    for (int i = 0; i < n; i++) {
        if (!s[i].until || s[i].until < nowMs || !rp_key_ok(t, s[i].t)) continue;
        bool same = true; int k = 0; for (; s[i].name[k] || name[k]; k++) if (s[i].name[k] != name[k]) { same = false; break; }
        s[i].until = 0;
        return same;
    }
    return false;
}

// ---- recent activity: who did what, kept in memory (newest last) so the owner can see it on the PC and the phone
enum { AU_BADKEY = 1, AU_PINBAD, AU_PINLOCK, AU_PAIR, AU_ACT, AU_FAN, AU_PROC, AU_UPLOAD, AU_DELETE, AU_PULL, AU_TICKET, AU_VOL, AU_SCREEN, AU_INPUT, AU_PLAY };
enum { AU_CAP = 32 };
struct AuditEv { u64 tick; u64 wall; u8 ip[4]; int kind; int arg; };   // wall: milliseconds since 1970, to tell how long ago after a restart
struct AuditLog { AuditEv e[AU_CAP]; int n; u64 lastBad[4]; u8 badIp[4][4]; };
inline void au_add(AuditLog& a, int kind, const u8* ip, int arg, u64 now) {
    if (a.n == AU_CAP) { for (int i = 1; i < AU_CAP; i++) a.e[i - 1] = a.e[i]; a.n--; }
    AuditEv& e = a.e[a.n++]; e.tick = now; e.kind = kind; e.arg = arg; for (int i = 0; i < 4; i++) e.ip[i] = ip[i];
}
// bad-key attempts are logged once per address per ten seconds, so a flood can't push everything else out
inline bool au_bad_due(AuditLog& a, const u8* ip, u64 now) {
    for (int i = 0; i < 4; i++) if (a.lastBad[i] && !mem_cmp_ne(a.badIp[i], ip, 4)) { if (now - a.lastBad[i] < 10000) return false; a.lastBad[i] = now; return true; }
    int o = 0; for (int i = 1; i < 4; i++) if (a.lastBad[i] < a.lastBad[o]) o = i;
    a.lastBad[o] = now; mem_copy(a.badIp[o], ip, 4); return true;
}

// ---- programs
struct ProcRow { u32 pid; u64 ct; wchar_t name[40]; float cpu; u64 mem; bool susp; float disk; };   // disk: bytes read + written per second   // ct: creation time, so a reused pid isn't hit
enum { PR_N = 5, PR_ALL = 40 };
struct ProcList { bool ok; ProcRow byCpu[PR_N]; int nCpu; ProcRow byMem[PR_N]; int nMem; ProcRow all[PR_ALL]; int nAll; };   // all: the busiest PR_ALL, for the Apps page
enum { PA_NONE, PA_KILL, PA_SUSPEND, PA_RESUME };
inline bool proc_protected(const wchar_t* n) {   // never offered, never touched: Windows itself, this program, the shell
    static const wchar_t* const p[] = {L"system", L"registry", L"smss.exe", L"csrss.exe", L"wininit.exe", L"winlogon.exe", L"services.exe", L"lsass.exe", L"svchost.exe",
        L"dwm.exe", L"explorer.exe", L"fontdrvhost.exe", L"memcompression", L"system idle process", L"secure system", L"opensourceoverclock.exe", L"msmpeng.exe", L"sihost.exe", L"audiodg.exe",
        L"lsaiso.exe", L"ctfmon.exe", L"taskhostw.exe", L"runtimebroker.exe", L"spoolsv.exe", L"wudfhost.exe", L"conhost.exe", L"searchhost.exe",
        L"startmenuexperiencehost.exe", L"shellexperiencehost.exe", L"securityhealthservice.exe", L"securityhealthsystray.exe", L"sgrmbroker.exe",
        L"nissrv.exe", L"mssense.exe", L"senseir.exe", L"csfalconservice.exe", L"csfalconcontainer.exe", L"sentinelagent.exe",
        L"sentinelservicehost.exe", L"avgsvc.exe", L"avastsvc.exe", L"bdservicehost.exe", L"mbamservice.exe", L"ekrn.exe", L"coreserviceshell.exe",
        L"klnagent.exe", L"avp.exe", L"cb.exe", L"cylancesvc.exe", L"elastic-endpoint.exe", L"tailscaled.exe", L"tailscale-ipn.exe"};
    for (const wchar_t* q : p) { int i = 0; for (; q[i] && n[i]; i++) if (wlower(n[i]) != q[i]) break; if (!q[i] && !n[i]) return true; }
    return false;
}
inline bool dp_u64(const char* s, u64& v) { v = 0; int n = 0; for (; s[n]; n++) { if (s[n] < '0' || s[n] > '9' || n > 19) return false; v = v * 10 + (u64)(s[n] - '0'); } return n > 0; }
// POST /api/proc?do=kill|suspend|resume&pid=1234&ct=1331...
inline bool proc_cmd_parse(const char* q, int& act, u32& pid, u64& ct) {
    char d[16], a[24], c[24]; act = PA_NONE; pid = 0; ct = 0;
    if (!rp_param(q, "do", d, 16) || !rp_param(q, "pid", a, 24) || !rp_param(q, "ct", c, 24)) return false;
    u64 p; if (!dp_u64(a, p) || p == 0 || p > 0xFFFFFFFFull || !dp_u64(c, ct)) return false;
    pid = (u32)p;
    if (rp_lower_eq(d, "kill", 5)) act = PA_KILL; else if (rp_lower_eq(d, "suspend", 8)) act = PA_SUSPEND; else if (rp_lower_eq(d, "resume", 7)) act = PA_RESUME; else return false;
    return true;
}
inline void proc_row_json(OB& o, const ProcRow& r) {
    o.s("{\"pid\":").u(r.pid).s(",\"ct\":\"").u(r.ct).s("\",\"name\":").js(r.name).s(",\"cpu\":").f(r.cpu, 1).s(",\"mem\":").u(r.mem).s(",\"susp\":").s(r.susp ? "true" : "false").s(",\"disk\":").u((u64)(r.disk > 0 ? r.disk : 0)).c('}');
}
inline void proc_json(OB& o, const ProcList& l) {
    o.s("{\"ok\":").s(l.ok ? "true" : "false").s(",\"cpu\":[");
    for (int i = 0; i < l.nCpu && i < PR_N; i++) { if (i) o.c(','); proc_row_json(o, l.byCpu[i]); }
    o.s("],\"mem\":[");
    for (int i = 0; i < l.nMem && i < PR_N; i++) { if (i) o.c(','); proc_row_json(o, l.byMem[i]); }
    o.s("],\"all\":[");
    for (int i = 0; i < l.nAll && i < PR_ALL; i++) { if (i) o.c(','); proc_row_json(o, l.all[i]); }
    o.s("]}");
}

// ---- volume
struct AudioState { bool ok, muted; float master; bool gameOk; wchar_t gameName[40]; float game; bool discordOk; float discord; bool inOk, inMuted; float input; };
enum { AV_MASTER, AV_GAME, AV_DISCORD, AV_INPUT, AV_MUTE_OUT, AV_MUTE_IN };
// POST /api/vol?t=master|game|discord|input&v=0..100, or t=muteout|mutein&v=1 (mute) | 0 (unmute)
inline bool vol_cmd_parse(const char* q, int& target, int& pct) {
    char t[12], v[8]; pct = 0;
    if (!rp_param(q, "t", t, 12) || !rp_param(q, "v", v, 8) || !v[0]) return false;
    for (const char* c = v; *c; c++) { if (*c < '0' || *c > '9' || c - v > 2) return false; pct = pct * 10 + (*c - '0'); }
    if (pct > 100) return false;
    if (rp_lower_eq(t, "master", 7)) target = AV_MASTER; else if (rp_lower_eq(t, "game", 5)) target = AV_GAME; else if (rp_lower_eq(t, "discord", 8)) target = AV_DISCORD; else if (rp_lower_eq(t, "input", 6)) target = AV_INPUT; else if (rp_lower_eq(t, "muteout", 8)) target = AV_MUTE_OUT; else if (rp_lower_eq(t, "mutein", 7)) target = AV_MUTE_IN; else return false;
    return true;
}
inline void audio_json(OB& o, const AudioState& a) {
    o.s("{\"ok\":").s(a.ok ? "true" : "false");
    if (a.ok) {
        o.s(",\"master\":").f(a.master * 100, 0).s(",\"muted\":").s(a.muted ? "true" : "false");
        o.s(",\"game\":"); if (a.gameOk) o.s("{\"name\":").js(a.gameName).s(",\"v\":").f(a.game * 100, 0).c('}'); else o.s("null");
        o.s(",\"discord\":"); if (a.discordOk) o.s("{\"v\":").f(a.discord * 100, 0).c('}'); else o.s("null");
        o.s(",\"input\":"); if (a.inOk) o.s("{\"v\":").f(a.input * 100, 0).s(",\"muted\":").s(a.inMuted ? "true" : "false").c('}'); else o.s("null");
    }
    o.c('}');
}

// ---- frame times: the last frames' lengths in ms (oldest first) and how many frames there have been in all,
// so the page adds only the new ones to its trace.
inline void ft_json(OB& o, int state, bool ok, u64 seq, float fps, const float* ms, int n) {
    o.s("{\"state\":").u((u64)state).s(",\"ok\":").s(ok ? "true" : "false").s(",\"seq\":").u(seq).s(",\"fps\":").f(ok ? fps : 0, 1).s(",\"ft\":[");
    for (int i = 0; ok && i < n; i++) { if (i) o.c(','); o.f(ms[i], 2); }
    o.s("]}");
}

// ---- challenge protocol: the access key never crosses the network.
// 1. The phone asks GET /api/challenge and gets a random one-use nonce (32 hex digits, good for 30 seconds).
// 2. It sends its request with  Authorization: NFT-HMAC <nonce>.<proof>  where
//        proof = HMAC-SHA-256(key, nonce + "\n" + METHOD + "\n" + path + "?" + query)   (64 hex digits)
//    so the proof covers exactly this request: a copy can't be replayed (the nonce is used up) or changed (the
//    method, path and query are signed). The PC checks it against its own copy of the key.
enum { CH_SLOTS = 32, CH_PER_IP = 6, CH_LIFE_MS = 30000, CH_NONCE = 32, CH_PROOF = 64 };
struct ChSlot { char n[CH_NONCE + 1]; u8 ip[4]; u64 until; };
inline void ch_make(ChSlot* s, const u8* rnd16, const u8* ip, u64 now, char* out) {
    hex_text(rnd16, 16, out);
    int mine = 0, oldestMine = -1, oldest = 0, freeAt = -1;
    for (int i = 0; i < CH_SLOTS; i++) {
        bool live = s[i].until && s[i].until >= now;
        if (!live) { if (freeAt < 0) freeAt = i; continue; }
        if (s[i].until < s[oldest].until || !(s[oldest].until && s[oldest].until >= now)) oldest = i;
        if (!mem_cmp_ne(s[i].ip, ip, 4)) { mine++; if (oldestMine < 0 || s[i].until < s[oldestMine].until) oldestMine = i; }
    }
    int at = mine >= CH_PER_IP ? oldestMine : freeAt >= 0 ? freeAt : oldest;   // one device can't push everyone else's out
    for (int i = 0; i <= CH_NONCE; i++) s[at].n[i] = out[i];
    mem_copy(s[at].ip, ip, 4); s[at].until = now + CH_LIFE_MS;
}
// true when this nonce was issued to this address and is still live; it is used up either way
inline bool ch_take(ChSlot* s, const char* nonce, const u8* ip, u64 now) {
    for (int i = 0; i < CH_SLOTS; i++) {
        if (!s[i].until || s[i].until < now) continue;
        if (!ct_equal(s[i].n, nonce, CH_NONCE) || mem_cmp_ne(s[i].ip, ip, 4)) continue;
        s[i].until = 0; return true;
    }
    return false;
}
inline void nft_proof(const char* key, const char* nonce, const char* method, const char* path, const char* query, char* out64) {
    char msg[CH_NONCE + 8 + 64 + 512 + 8]; int n = 0;
    for (int i = 0; i < CH_NONCE; i++) msg[n++] = nonce[i];
    msg[n++] = '\n'; for (int i = 0; method[i] && n < 40 + 8; i++) msg[n++] = method[i];
    msg[n++] = '\n'; for (int i = 0; path[i]; i++) msg[n++] = path[i];
    msg[n++] = '?'; for (int i = 0; query[i]; i++) msg[n++] = query[i];
    int kl = 0; while (key[kl]) kl++;
    u8 mac[32]; hmac_sha256((const u8*)key, kl, msg, n, 0, 0, mac); hex_text(mac, 32, out64);
}
// One paired phone (or PC): an id the phone says it is, and the secret only it and this PC know.
enum { DEV_MAX = 8, DEV_ID = 8 };
struct DevKey { char id[DEV_ID + 1]; char key[30]; bool used; };
// Header: <id>.<nonce>.<proof>. Returns the index of the device whose proof checks out, or -1. The nonce is used up either way.
inline int nft_auth(ChSlot* s, const char* hdr, const DevKey* d, int nd, const char* method, const char* path, const char* query, const u8* ip, u64 now) {
    int L = 0; while (hdr[L] && L < 130) L++;
    if (L != DEV_ID + 1 + CH_NONCE + 1 + CH_PROOF || hdr[DEV_ID] != '.' || hdr[DEV_ID + 1 + CH_NONCE] != '.') return -1;
    char nonce[CH_NONCE + 1]; for (int i = 0; i < CH_NONCE; i++) nonce[i] = hdr[DEV_ID + 1 + i]; nonce[CH_NONCE] = 0;
    if (!ch_take(s, nonce, ip, now)) return -1;
    int at = -1;
    for (int i = 0; i < nd; i++) if (d[i].used && ct_equal(d[i].id, hdr, DEV_ID)) at = i;
    if (at < 0) return -1;
    char want[CH_PROOF + 1]; nft_proof(d[at].key, nonce, method, path, query, want);
    return ct_equal(want, hdr + DEV_ID + 1 + CH_NONCE + 1, CH_PROOF) ? at : -1;
}

// Enrollment without sending the code: the QR code's one-use code is a secret the phone and the PC share, and it never
// travels. The phone sends a proof of it (so a man in the middle of the TLS connection, who never saw the QR code, can't
// enroll or read the new key), and the PC sends the new key masked with a value only the two of them can make.
inline void enroll_proof(const char* code, char* out65) {
    u8 d[32]; int n = 0; while (code[n]) n++;
    hmac_sha256((const u8*)code, n, "nft-enroll-proof", 16, 0, 0, d); hex_text(d, 32, out65);
}
inline void enroll_seal(const char* code, const char* key, char* outHex) {   // hex of key XOR mask, 2 digits per character
    u8 d[32]; int n = 0; while (code[n]) n++;
    hmac_sha256((const u8*)code, n, "nft-enroll-key", 14, 0, 0, d);
    int k = 0; for (; key[k] && k < 32; k++) { u8 v = (u8)key[k] ^ d[k]; outHex[k * 2] = "0123456789abcdef"[v >> 4]; outHex[k * 2 + 1] = "0123456789abcdef"[v & 15]; }
    outHex[k * 2] = 0;
}
// The certificate fingerprint travels with a MAC made from the same QR code secret, so the phone can tell the PC said it (not someone in between).
inline void enroll_certmac(const char* code, const char* fp, char* out65) {
    u8 d[32]; int n = 0, f = 0; while (code[n]) n++; while (fp[f]) f++;
    hmac_sha256((const u8*)code, n, "nft-enroll-cert:", 16, fp, f, d); hex_text(d, 32, out65);
}
