// Game streaming (the Play page): everything about the wire that doesn't touch Windows, so the Linux tests can run it.
//   - WebSocket (RFC 6455): the handshake answer (SHA-1 + base64), server frames, and reading the browser's masked frames.
//   - The stream's binary messages, PC to viewer: video packets, audio packets, the pointer's position and shape.
//   - The viewer's binary messages, viewer to PC: mouse (absolute and relative), buttons, wheel, keys, characters, a gamepad.
//   - The viewer's text messages (small JSON objects): settings, key frame requests, chat, ping. Read with a tiny field reader.
//   - Conversions: the pointer shape Windows gives (monochrome, colour, masked colour) to RGBA; float audio to 16-bit stereo;
//     a gamepad to keys and mouse when there is no virtual controller driver.
#pragma once
#include "util.h"

// ---------------------------------------------------------------- SHA-1 (only for the WebSocket handshake, as RFC 6455 requires)
struct Sha1 { u32 h[5]; u8 buf[64]; u64 len; int n; };
static inline u32 sha1_rl(u32 x, int k) { return (x << k) | (x >> (32 - k)); }
static inline void sha1_block(Sha1& s, const u8* p) {
    u32 w[80];
    for (int i = 0; i < 16; i++) w[i] = ((u32)p[i * 4] << 24) | ((u32)p[i * 4 + 1] << 16) | ((u32)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 80; i++) w[i] = sha1_rl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    u32 a = s.h[0], b = s.h[1], c = s.h[2], d = s.h[3], e = s.h[4];
    for (int i = 0; i < 80; i++) {
        u32 f, k;
        if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else { f = b ^ c ^ d; k = 0xCA62C1D6; }
        u32 t = sha1_rl(a, 5) + f + e + k + w[i];
        e = d; d = c; c = sha1_rl(b, 30); b = a; a = t;
    }
    s.h[0] += a; s.h[1] += b; s.h[2] += c; s.h[3] += d; s.h[4] += e;
}
inline void sha1(const void* data, int n, u8* out20) {
    Sha1 s; s.h[0] = 0x67452301; s.h[1] = 0xEFCDAB89; s.h[2] = 0x98BADCFE; s.h[3] = 0x10325476; s.h[4] = 0xC3D2E1F0; s.len = 0; s.n = 0;
    const u8* p = (const u8*)data; s.len = (u64)n;
    while (n > 0) { int take = 64 - s.n; if (take > n) take = n; for (int i = 0; i < take; i++) s.buf[s.n + i] = p[i]; s.n += take; p += take; n -= take; if (s.n == 64) { sha1_block(s, s.buf); s.n = 0; } }
    u64 bits = s.len * 8; s.buf[s.n++] = 0x80;
    if (s.n > 56) { while (s.n < 64) s.buf[s.n++] = 0; sha1_block(s, s.buf); s.n = 0; }
    while (s.n < 56) s.buf[s.n++] = 0;
    for (int i = 7; i >= 0; i--) s.buf[s.n++] = (u8)(bits >> (i * 8));
    sha1_block(s, s.buf);
    for (int i = 0; i < 5; i++) { out20[i * 4] = (u8)(s.h[i] >> 24); out20[i * 4 + 1] = (u8)(s.h[i] >> 16); out20[i * 4 + 2] = (u8)(s.h[i] >> 8); out20[i * 4 + 3] = (u8)s.h[i]; }
}
inline int b64_encode(const u8* p, int n, char* out) {   // standard alphabet with padding; returns the length (out gets a terminator)
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    int o = 0;
    for (int i = 0; i < n; i += 3) {
        u32 v = (u32)p[i] << 16 | (i + 1 < n ? (u32)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        out[o++] = t[v >> 18 & 63]; out[o++] = t[v >> 12 & 63];
        out[o++] = i + 1 < n ? t[v >> 6 & 63] : '='; out[o++] = i + 2 < n ? t[v & 63] : '=';
    }
    out[o] = 0; return o;
}

// ---------------------------------------------------------------- WebSocket
// The handshake answer for the browser's Sec-WebSocket-Key (24 characters of base64). out gets 28 characters and a terminator.
inline bool ws_accept(const char* key, char* out29) {
    int n = 0; while (key[n] && n < 64) n++;
    if (n < 16 || n > 40) return false;
    static const char G[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    char buf[80]; int m = 0;
    for (int i = 0; i < n; i++) buf[m++] = key[i];
    for (int i = 0; G[i]; i++) buf[m++] = G[i];
    u8 d[20]; sha1(buf, m, d); b64_encode(d, 20, out29); return true;
}
enum { WS_CONT = 0, WS_TEXT = 1, WS_BIN = 2, WS_CLOSE = 8, WS_PING = 9, WS_PONG = 10 };
// A server frame's header (servers never mask): returns its length, 2, 4 or 10 bytes.
inline int ws_header(u8* out, int op, u64 len) {
    out[0] = (u8)(0x80 | (op & 15));
    if (len < 126) { out[1] = (u8)len; return 2; }
    if (len < 65536) { out[1] = 126; out[2] = (u8)(len >> 8); out[3] = (u8)len; return 4; }
    out[1] = 127; for (int i = 0; i < 8; i++) out[2 + i] = (u8)(len >> (56 - i * 8)); return 10;
}
// Reads one frame from the browser at buf[0, n): 1 with the frame unmasked in place (payload at buf + *at, *plen bytes, *total
// bytes used up), 0 when it isn't all here yet, -1 when it breaks the rules (unmasked, a control frame over 125 bytes, or bigger than cap).
inline int ws_read(u8* buf, int n, int cap, int* op, bool* fin, int* at, int* plen, int* total) {
    if (n < 2) return 0;
    *fin = (buf[0] & 0x80) != 0; *op = buf[0] & 15;
    if (buf[0] & 0x70) return -1;                 // no extensions were agreed
    if (!(buf[1] & 0x80)) return -1;              // a browser always masks
    u64 len = buf[1] & 127; int h = 2;
    if (len == 126) { if (n < 4) return 0; len = (u64)buf[2] << 8 | buf[3]; h = 4; }
    else if (len == 127) { if (n < 10) return 0; len = 0; for (int i = 0; i < 8; i++) len = len << 8 | buf[2 + i]; h = 10; }
    if (*op >= 8 && (len > 125 || !*fin)) return -1;
    if (len > (u64)cap) return -1;
    if (n < h + 4 + (int)len) return 0;
    const u8* mk = buf + h; u8* p = buf + h + 4;
    for (int i = 0; i < (int)len; i++) p[i] ^= mk[i & 3];
    *at = h + 4; *plen = (int)len; *total = h + 4 + (int)len; return 1;
}

// ---------------------------------------------------------------- the stream's messages
enum { PM_VIDEO = 1, PM_AUDIO = 2, PM_CURSOR = 3, PM_SHAPE = 4 };                    // PC to viewer
enum { PM_MABS = 0x10, PM_MREL, PM_BTN, PM_WHEEL, PM_KEY, PM_CHAR, PM_PAD };       // viewer to PC
enum { PC_H264 = 0, PC_HEVC = 1, PC_AV1 = 2 };                                     // codecs
inline void pm_u16(u8* p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
inline void pm_u32(u8* p, u32 v) { for (int i = 0; i < 4; i++) p[i] = (u8)(v >> (i * 8)); }
inline void pm_u64(u8* p, u64 v) { for (int i = 0; i < 8; i++) p[i] = (u8)(v >> (i * 8)); }
inline u32 pm_r16(const u8* p) { return (u32)p[0] | (u32)p[1] << 8; }
inline int pm_s16(const u8* p) { return (int)(short)(u16)pm_r16(p); }
inline u32 pm_r32(const u8* p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
// The video message header: type, flags (1 key frame), codec, 0, sequence, capture time (microseconds on the PC's clock), width, height. 24 bytes.
enum { PM_VIDEO_HDR = 24, PM_AUDIO_HDR = 16, PM_CURSOR_LEN = 12, PM_SHAPE_HDR = 12 };
inline void pm_video_hdr(u8* p, bool key, int codec, u32 seq, u64 us, int w, int h) {
    p[0] = PM_VIDEO; p[1] = key ? 1 : 0; p[2] = (u8)codec; p[3] = 0; pm_u32(p + 4, seq); pm_u64(p + 8, us); pm_u16(p + 16, (u32)w); pm_u16(p + 18, (u32)h); pm_u32(p + 20, 0);
}
inline void pm_audio_hdr(u8* p, int ch, u32 rate, u64 us) { p[0] = PM_AUDIO; p[1] = (u8)ch; p[2] = p[3] = 0; pm_u32(p + 4, rate); pm_u64(p + 8, us); }
inline void pm_cursor(u8* p, bool vis, int x, int y) { p[0] = PM_CURSOR; p[1] = vis ? 1 : 0; p[2] = p[3] = 0; pm_u32(p + 4, (u32)x); pm_u32(p + 8, (u32)y); }
inline void pm_shape_hdr(u8* p, int w, int h, int hx, int hy) { p[0] = PM_SHAPE; p[1] = p[2] = p[3] = 0; pm_u16(p + 4, (u32)w); pm_u16(p + 6, (u32)h); pm_u16(p + 8, (u32)hx); pm_u16(p + 10, (u32)hy); }

// One input from the viewer, decoded and range-checked. Returns false for anything malformed (it is dropped).
struct PmIn { int t; int a, b, c; int pad[5]; };   // pad: buttons, triggers (lt << 8 | rt), lx, ly, rx, ry -> pad[0..4] + c
inline bool pm_parse_input(const u8* p, int n, PmIn& e) {
    mem_zero(&e, sizeof e);
    if (n < 1) return false;
    e.t = p[0];
    switch (e.t) {
        case PM_MABS:  if (n != 6) return false; e.a = (int)pm_r16(p + 2); e.b = (int)pm_r16(p + 4); return true;                 // 0..65535 across the monitor
        case PM_MREL:  if (n != 6) return false; e.a = pm_s16(p + 2); e.b = pm_s16(p + 4); return e.a > -4096 && e.a < 4096 && e.b > -4096 && e.b < 4096;
        case PM_BTN:   if (n != 3) return false; e.a = p[1]; e.b = p[2]; return e.a <= 4 && e.b <= 1;                               // 0 left 1 right 2 middle 3 back 4 forward; down
        case PM_WHEEL: if (n != 6) return false; e.a = pm_s16(p + 2); e.b = pm_s16(p + 4); return e.a >= -1200 && e.a <= 1200 && e.b >= -1200 && e.b <= 1200;
        case PM_KEY:   if (n != 4) return false; e.a = p[1]; e.b = (int)pm_r16(p + 2); return e.a <= 1 && e.b >= 1 && e.b <= 254;    // down, virtual key
        case PM_CHAR:  if (n != 4) return false; e.a = (int)pm_r16(p + 2); return e.a >= 1;
        case PM_PAD:   if (n != 14) return false;
            e.a = p[1]; e.b = (int)pm_r16(p + 2); e.c = (int)p[4] << 8 | p[5];
            e.pad[0] = pm_s16(p + 6); e.pad[1] = pm_s16(p + 8); e.pad[2] = pm_s16(p + 10); e.pad[3] = pm_s16(p + 12);
            return e.a < 4;
    }
    return false;
}

// ---------------------------------------------------------------- the viewer's text messages
// Finds "key": in a flat JSON object and reads a number (true) or a string (into out, up to cap - 1 characters, \" and \\ and
// \n unescaped, other escapes dropped). Enough for the few small messages the viewer sends; nothing nested is ever looked at.
inline const char* pj_find(const char* s, int n, const char* key) {
    int kl = 0; while (key[kl]) kl++;
    for (int i = 0; i + kl + 3 <= n; i++) {
        if (s[i] != '"') continue;
        bool same = true; for (int j = 0; j < kl; j++) if (s[i + 1 + j] != key[j]) { same = false; break; }
        if (!same || s[i + 1 + kl] != '"') continue;
        int j = i + 2 + kl; while (j < n && (s[j] == ' ' || s[j] == ':')) { if (s[j] == ':') { j++; while (j < n && s[j] == ' ') j++; return j < n ? s + j : 0; } j++; }
    }
    return 0;
}
inline bool pj_num(const char* s, int n, const char* key, long long& v) {
    const char* p = pj_find(s, n, key); if (!p) return false;
    const char* e = s + n; bool neg = false; if (p < e && *p == '-') { neg = true; p++; }
    if (p >= e || *p < '0' || *p > '9') return false;
    long long x = 0; int d = 0; while (p < e && *p >= '0' && *p <= '9') { x = x * 10 + (*p++ - '0'); if (++d > 15) return false; }
    v = neg ? -x : x; return true;
}
inline bool pj_str(const char* s, int n, const char* key, char* out, int cap) {
    const char* p = pj_find(s, n, key); if (!p || *p != '"') return false;
    const char* e = s + n; p++; int o = 0;
    while (p < e && *p != '"') {
        char c = *p++;
        if (c == '\\' && p < e) { char x = *p++; c = x == 'n' ? '\n' : x == '"' ? '"' : x == '\\' ? '\\' : x == '/' ? '/' : 0; if (x == 'u') { p += 4; if (p > e) return false; c = '?'; } }
        if (c && o < cap - 1) out[o++] = c;
    }
    if (p >= e) return false;
    out[o] = 0; return true;
}
// Writes s as a JSON string body (no quotes), escaping what must be; returns the length (capped at cap - 1).
inline int pj_esc(const char* s, char* out, int cap) {
    int o = 0;
    for (int i = 0; s[i] && o < cap - 7; i++) {
        u8 c = (u8)s[i];
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (c < 0x20) { static const char hx[] = "0123456789abcdef"; out[o++] = '\\'; out[o++] = 'u'; out[o++] = '0'; out[o++] = '0'; out[o++] = hx[c >> 4]; out[o++] = hx[c & 15]; }
        else out[o++] = (char)c;
    }
    out[o] = 0; return o;
}

// ---------------------------------------------------------------- the pointer's shape
// Windows' desktop duplication hands the pointer as one of three kinds (DXGI_OUTDUPL_POINTER_SHAPE_TYPE): 1 monochrome (1 bit AND
// mask over 1 bit XOR mask, the buffer twice the height), 2 colour (BGRA with alpha), 4 masked colour (BGRA whose alpha byte
// says "XOR with the screen" when 0xFF). A browser can't XOR with the picture, so XOR pixels draw as black or white (whichever
// reads on most screens: white with a dark edge), and "invert" pixels draw as a dark grey. Returns false for a shape over 128 px.
inline bool pm_shape_rgba(int type, int w, int h, int pitch, const u8* src, int srcLen, u8* out /* w*h*4 */) {
    if (w <= 0 || h <= 0 || w > 128 || h > 128 || pitch <= 0) return false;
    if (type == 1) {
        if (pitch * h * 2 > srcLen) return false;
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            int andB = src[y * pitch + x / 8] >> (7 - (x & 7)) & 1, xorB = src[(y + h) * pitch + x / 8] >> (7 - (x & 7)) & 1;
            u8* o = out + (y * w + x) * 4;
            if (andB && !xorB) { o[0] = o[1] = o[2] = o[3] = 0; }                  // transparent
            else if (!andB && !xorB) { o[0] = o[1] = o[2] = 0; o[3] = 255; }        // black
            else if (!andB && xorB) { o[0] = o[1] = o[2] = 255; o[3] = 255; }       // white
            else { o[0] = o[1] = o[2] = 40; o[3] = 200; }                            // invert: a dark grey
        }
        return true;
    }
    if (pitch * h > srcLen || pitch < w * 4) return false;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const u8* s = src + y * pitch + x * 4; u8* o = out + (y * w + x) * 4;
        if (type == 2) { o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = s[3]; }
        else {   // masked colour
            if (s[3] == 0xFF) { bool zero = !s[0] && !s[1] && !s[2]; if (zero) { o[0] = o[1] = o[2] = o[3] = 0; } else { o[0] = o[1] = o[2] = 40; o[3] = 200; } }
            else { o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = 255; }
        }
    }
    return true;
}

// ---------------------------------------------------------------- audio
// Interleaved float samples (any channel count) to 16-bit stereo: mono is doubled, more than two channels keep the front pair.
inline int pm_audio_s16(const float* in, int frames, int ch, short* out) {
    for (int i = 0; i < frames; i++) {
        float l = in[i * ch], r = ch > 1 ? in[i * ch + 1] : l;
        int a = (int)(l * 32767.0f), b = (int)(r * 32767.0f);
        out[i * 2] = (short)(a > 32767 ? 32767 : a < -32768 ? -32768 : a);
        out[i * 2 + 1] = (short)(b > 32767 ? 32767 : b < -32768 ? -32768 : b);
    }
    return frames * 2;
}

// ---------------------------------------------------------------- a gamepad without a virtual controller driver
// Xbox button bits (the XINPUT_GAMEPAD layout, which the viewer sends and the virtual controller takes as it is).
enum { XB_UP = 0x0001, XB_DOWN = 0x0002, XB_LEFT = 0x0004, XB_RIGHT = 0x0008, XB_START = 0x0010, XB_BACK = 0x0020, XB_LTHUMB = 0x0040,
       XB_RTHUMB = 0x0080, XB_LB = 0x0100, XB_RB = 0x0200, XB_GUIDE = 0x0400, XB_A = 0x1000, XB_B = 0x2000, XB_X = 0x4000, XB_Y = 0x8000 };
// The keyboard and mouse a pad stands for, when Windows has no virtual controller to feed: the left stick is W A S D, the right
// stick moves the mouse, the triggers are the mouse buttons, and the buttons are the keys most PC games use for the same jobs.
struct PadKeys { u16 held; bool w, a, s, d, lt, rt; };
struct PadOut { int kind; int a, b; };   // kind 1 key (a vk, b down), 2 mouse button (a 0 left 1 right, b down), 3 mouse move (a dx, b dy)
inline int pad_to_keys(PadKeys& st, int buttons, int lt, int rt, int lx, int ly, int rx, int ry, PadOut* out, int cap) {
    static const struct { u16 bit; u8 vk; } map[] = {
        {XB_A, 0x20 /* Space */}, {XB_B, 'C'}, {XB_X, 'R'}, {XB_Y, 'F'}, {XB_LB, 'Q'}, {XB_RB, 'E'}, {XB_START, 0x1B /* Esc */}, {XB_BACK, 0x09 /* Tab */},
        {XB_LTHUMB, 0xA0 /* Left Shift */}, {XB_RTHUMB, 'V'}, {XB_UP, 0x26}, {XB_DOWN, 0x28}, {XB_LEFT, 0x25}, {XB_RIGHT, 0x27} };
    int n = 0;
    auto put = [&](int k, int a, int b) { if (n < cap) { out[n].kind = k; out[n].a = a; out[n].b = b; n++; } };
    for (auto& m : map) { bool now = (buttons & m.bit) != 0, was = (st.held & m.bit) != 0; if (now != was) put(1, m.vk, now ? 1 : 0); }
    st.held = (u16)buttons;
    const int DZ = 9000;   // stick dead zone (of 32767)
    bool w = ly > DZ, s = ly < -DZ, a = lx < -DZ, d = lx > DZ;
    if (w != st.w) put(1, 'W', w); if (s != st.s) put(1, 'S', s); if (a != st.a) put(1, 'A', a); if (d != st.d) put(1, 'D', d);
    st.w = w; st.s = s; st.a = a; st.d = d;
    bool L = lt > 100, R = rt > 100;
    if (L != st.lt) put(2, 1, L); if (R != st.rt) put(2, 0, R);
    st.lt = L; st.rt = R;
    auto curve = [&](int v) { int m = v < 0 ? -v : v; if (m < 6000) return 0; double t = (double)(m - 6000) / (32767 - 6000); int px = (int)(t * t * 24 + 0.5); return v < 0 ? -px : px; };
    int dx = curve(rx), dy = curve(-ry);
    if (dx || dy) put(3, dx, dy);
    return n;
}

// ---------------------------------------------------------------- stream parameters on every key frame
// A graphics card's encoder may write the stream's parameter sets (H.264 SPS/PPS, HEVC VPS/SPS/PPS, the AV1 sequence header)
// only once, at the start. A viewer that joins later needs them in front of the key frame it starts from. pm_params_find copies
// them out of a frame (Annex B start codes for H.264 and HEVC, size-prefixed OBUs for AV1); pm_params_has says whether a frame
// already carries them.
inline int pm_nal_type(int codec, u8 b) { return codec == PC_HEVC ? (b >> 1) & 63 : b & 31; }
inline bool pm_is_param(int codec, int t) { return codec == PC_HEVC ? (t >= 32 && t <= 34) : (t == 7 || t == 8); }
// Calls f(start, len, type) for each NAL (Annex B) or OBU (AV1); start/len cover the whole unit including its start code or header.
template <class F> inline void pm_units(int codec, const u8* p, int n, F f) {
    if (codec == PC_AV1) {
        int i = 0;
        while (i < n) {
            u8 h = p[i]; int t = (h >> 3) & 15; bool ext = (h & 4) != 0, hasSize = (h & 2) != 0;
            int j = i + 1 + (ext ? 1 : 0); if (!hasSize || j > n) return;
            u64 sz = 0; int sh = 0; while (j < n) { u8 b = p[j++]; sz |= (u64)(b & 127) << sh; sh += 7; if (!(b & 128)) break; if (sh > 35) return; }
            if (j + (int)sz > n) return;
            f(i, j + (int)sz - i, t); i = j + (int)sz;
        }
        return;
    }
    int i = 0, start = -1, type = 0;
    while (i + 3 <= n) {
        int sc = (p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1) ? 3 : (i + 4 <= n && p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 0 && p[i + 3] == 1) ? 4 : 0;
        if (sc) { if (start >= 0) f(start, i - start, type); start = i; type = i + sc < n ? pm_nal_type(codec, p[i + sc]) : -1; i += sc; continue; }
        i++;
    }
    if (start >= 0) f(start, n - start, type);
}
inline bool pm_params_has(int codec, const u8* p, int n) {
    bool has = false;
    pm_units(codec, p, n, [&](int, int, int t) { if (codec == PC_AV1 ? t == 1 : pm_is_param(codec, t)) has = true; });
    return has;
}
inline int pm_params_find(int codec, const u8* p, int n, u8* out, int cap) {
    int o = 0;
    pm_units(codec, p, n, [&](int s, int len, int t) {
        if ((codec == PC_AV1 ? t == 1 : pm_is_param(codec, t)) && o + len <= cap) { for (int k = 0; k < len; k++) out[o + k] = p[s + k]; o += len; }
    });
    return o;
}
