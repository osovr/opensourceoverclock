// SHA-256 and HMAC-SHA-256 (FIPS 180-4, RFC 2104), written for a program with no C runtime. Used by the phone
// dashboard's challenge protocol: the access key never crosses the network, only a one-use proof made from it.
#pragma once
#include "util.h"

struct Sha256 { u32 h[8]; u8 buf[64]; u64 len; int n; };
static const u32 SHA_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };
static inline u32 sha_rr(u32 x, int k) { return (x >> k) | (x << (32 - k)); }
static inline void sha_block(Sha256& s, const u8* p) {
    u32 w[64];
    for (int i = 0; i < 16; i++) w[i] = ((u32)p[i * 4] << 24) | ((u32)p[i * 4 + 1] << 16) | ((u32)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (int i = 16; i < 64; i++) {
        u32 s0 = sha_rr(w[i - 15], 7) ^ sha_rr(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = sha_rr(w[i - 2], 17) ^ sha_rr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = s.h[0], b = s.h[1], c = s.h[2], d = s.h[3], e = s.h[4], f = s.h[5], g = s.h[6], h = s.h[7];
    for (int i = 0; i < 64; i++) {
        u32 t1 = h + (sha_rr(e, 6) ^ sha_rr(e, 11) ^ sha_rr(e, 25)) + ((e & f) ^ (~e & g)) + SHA_K[i] + w[i];
        u32 t2 = (sha_rr(a, 2) ^ sha_rr(a, 13) ^ sha_rr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s.h[0] += a; s.h[1] += b; s.h[2] += c; s.h[3] += d; s.h[4] += e; s.h[5] += f; s.h[6] += g; s.h[7] += h;
}
inline void sha256_init(Sha256& s) {
    static const u32 iv[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    for (int i = 0; i < 8; i++) s.h[i] = iv[i];
    s.len = 0; s.n = 0;
}
inline void sha256_add(Sha256& s, const void* data, int n) {
    const u8* p = (const u8*)data; s.len += (u64)n;
    while (n > 0) {
        int take = 64 - s.n; if (take > n) take = n;
        for (int i = 0; i < take; i++) s.buf[s.n + i] = p[i];
        s.n += take; p += take; n -= take;
        if (s.n == 64) { sha_block(s, s.buf); s.n = 0; }
    }
}
inline void sha256_done(Sha256& s, u8* out32) {
    u64 bits = s.len * 8; u8 pad = 0x80; sha256_add(s, &pad, 1);
    u8 z = 0; while (s.n != 56) sha256_add(s, &z, 1);
    u8 L[8]; for (int i = 0; i < 8; i++) L[i] = (u8)(bits >> (56 - 8 * i));
    sha256_add(s, L, 8);
    for (int i = 0; i < 8; i++) { out32[i * 4] = (u8)(s.h[i] >> 24); out32[i * 4 + 1] = (u8)(s.h[i] >> 16); out32[i * 4 + 2] = (u8)(s.h[i] >> 8); out32[i * 4 + 3] = (u8)s.h[i]; }
}
inline void sha256(const void* data, int n, u8* out32) { Sha256 s; sha256_init(s); sha256_add(s, data, n); sha256_done(s, out32); }
// HMAC over up to three pieces of message, so callers don't have to join them first.
inline void hmac_sha256(const u8* key, int klen, const void* m1, int n1, const void* m2, int n2, u8* out32) {
    u8 k[64]; for (int i = 0; i < 64; i++) k[i] = 0;
    if (klen > 64) sha256(key, klen, k); else for (int i = 0; i < klen; i++) k[i] = key[i];
    u8 ip[64], op[64]; for (int i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    u8 inner[32]; Sha256 s; sha256_init(s); sha256_add(s, ip, 64); if (n1) sha256_add(s, m1, n1); if (n2) sha256_add(s, m2, n2); sha256_done(s, inner);
    sha256_init(s); sha256_add(s, op, 64); sha256_add(s, inner, 32); sha256_done(s, out32);
}
inline void hex_text(const u8* b, int n, char* out) { static const char d[] = "0123456789abcdef"; for (int i = 0; i < n; i++) { out[i * 2] = d[b[i] >> 4]; out[i * 2 + 1] = d[b[i] & 15]; } out[n * 2] = 0; }
// compares without stopping at the first difference
inline bool ct_equal(const char* a, const char* b, int n) { unsigned d = 0; for (int i = 0; i < n; i++) d |= (unsigned)(u8)a[i] ^ (unsigned)(u8)b[i]; return d == 0; }
