// Portable helpers (no CRT): wide strings, number formatting, a tiny growable array.
// Builds for Windows (wchar_t is 16-bit) and for Linux unit tests with -fshort-wchar.
#pragma once
typedef unsigned long long u64;
typedef long long i64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
typedef __SIZE_TYPE__ usize;

void* mem_alloc(usize n);            // zeroed
void* mem_realloc(void* p, usize n);
void  mem_free(void* p);
void  mem_zero(void* p, usize n);
void  mem_copy(void* d, const void* s, usize n);

// ---------- wide strings ----------
inline int wlen(const wchar_t* s) { int n = 0; if (s) while (s[n]) n++; return n; }
inline void wcopy(wchar_t* d, int cap, const wchar_t* s) {
    int i = 0; if (cap <= 0) return;
    if (s) for (; s[i] && i < cap - 1; i++) d[i] = s[i];
    d[i] = 0;
}
inline void wcat(wchar_t* d, int cap, const wchar_t* s) { int n = wlen(d); wcopy(d + n, cap - n, s); }
inline bool weq(const wchar_t* a, const wchar_t* b) {
    if (!a || !b) return a == b;
    while (*a && *a == *b) { a++; b++; } return *a == *b;
}
inline wchar_t wlower(wchar_t c) { return (c >= 'A' && c <= 'Z') ? (wchar_t)(c + 32) : c; }
inline bool wstarts_ci(const wchar_t* s, const wchar_t* p) {
    if (!s || !p) return false;
    while (*p) { if (wlower(*s) != wlower(*p)) return false; s++; p++; } return true;
}
inline const wchar_t* wfind_ci(const wchar_t* s, const wchar_t* p) {
    if (!s || !p || !*p) return 0;
    for (; *s; s++) if (wstarts_ci(s, p)) return s;
    return 0;
}
inline void acopy(wchar_t* d, int cap, const char* s, int n = -1) {   // ASCII/Latin-1 to wide
    int i = 0; if (cap <= 0) return;
    if (s) for (; (n < 0 || i < n) && s[i] && i < cap - 1; i++) d[i] = (wchar_t)(unsigned char)s[i];
    d[i] = 0;
}
inline void wtrim(wchar_t* s) {
    int n = wlen(s), a = 0;
    while (n > 0 && (s[n-1] == ' ' || s[n-1] == '\t' || s[n-1] == '\r' || s[n-1] == '\n')) s[--n] = 0;
    while (s[a] == ' ' || s[a] == '\t') a++;
    if (a) { int i = 0; while (s[a + i]) { s[i] = s[a + i]; i++; } s[i] = 0; }
}
inline void wcollapse_spaces(wchar_t* s) {     // "Intel(R)  Core(TM)" -> single spaces
    int r = 0, w = 0; bool sp = false;
    for (; s[r]; r++) { if (s[r] == ' ') { if (!sp && w) s[w++] = ' '; sp = true; } else { s[w++] = s[r]; sp = false; } }
    while (w && s[w-1] == ' ') w--; s[w] = 0;
}
inline void wremove(wchar_t* s, const wchar_t* pat) {   // remove every occurrence (case-sensitive)
    int pl = wlen(pat); if (!pl) return;
    int r = 0, w = 0, n = wlen(s);
    while (r < n) {
        int k = 0; while (k < pl && s[r + k] == pat[k]) k++;
        if (k == pl) { r += pl; continue; }
        s[w++] = s[r++];
    }
    s[w] = 0;
}
inline bool wis_blank(const wchar_t* s) {
    if (!s) return true;
    for (; *s; s++) if (*s != ' ' && *s != '0' && *s != '\t') return false;
    return true;
}

// ---------- string builder over a fixed buffer ----------
struct WB {
    wchar_t* p; int cap; int n;
    WB(wchar_t* buf, int c) : p(buf), cap(c), n(0) { if (cap > 0) p[0] = 0; }
    WB& s(const wchar_t* t) { if (t) while (*t && n < cap - 1) p[n++] = *t++; p[n] = 0; return *this; }
    WB& c(wchar_t ch) { if (n < cap - 1) p[n++] = ch; p[n] = 0; return *this; }
    WB& a(const char* t) { if (t) while (*t && n < cap - 1) p[n++] = (wchar_t)(unsigned char)*t++; p[n] = 0; return *this; }
    WB& u(u64 v) { wchar_t t[24]; int k = 0; do { t[k++] = (wchar_t)('0' + v % 10); v /= 10; } while (v); while (k) c(t[--k]); return *this; }
    WB& i(i64 v) { if (v < 0) { c('-'); return u((u64)(-v)); } return u((u64)v); }
    WB& signed_(i64 v) { if (v > 0) c('+'); else if (v < 0) c(0x2212); return u((u64)(v < 0 ? -v : v)); }   // +120 / −40
    WB& th(u64 v) {    // thousands separators: 15,840
        wchar_t t[32]; int k = 0, g = 0;
        do { if (g == 3) { t[k++] = ','; g = 0; } t[k++] = (wchar_t)('0' + v % 10); v /= 10; g++; } while (v);
        while (k) c(t[--k]); return *this;
    }
    WB& f(double v, int dec, bool sep = false) {   // fixed decimals, rounded half away from zero
        if (v != v) return s(L"0");
        if (v < 0) { c('-'); v = -v; }
        u64 m = 1; for (int k = 0; k < dec; k++) m *= 10;
        u64 x = (u64)(v * (double)m + 0.5);
        u64 ip = x / m, fp = x % m;
        if (sep) th(ip); else u(ip);
        if (dec > 0) {
            c('.'); wchar_t t[20]; for (int k = dec - 1; k >= 0; k--) { t[k] = (wchar_t)('0' + fp % 10); fp /= 10; }
            for (int k = 0; k < dec; k++) c(t[k]);
        }
        return *this;
    }
    WB& hex(u64 v, int digits) {
        const char* hx = "0123456789ABCDEF"; wchar_t t[20]; int k = 0;
        do { t[k++] = (wchar_t)hx[v & 15]; v >>= 4; } while (v || k < digits);
        while (k) c(t[--k]); return *this;
    }
};

inline bool mem_cmp_ne(const void* a, const void* b, usize n) {
    const unsigned char* x = (const unsigned char*)a; const unsigned char* y = (const unsigned char*)b;
    for (usize i = 0; i < n; i++) if (x[i] != y[i]) return true;
    return false;
}

inline int iround(double v) { return v < 0 ? (int)(v - 0.5) : (int)(v + 0.5); }
inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double dclamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int imin(int a, int b) { return a < b ? a : b; }

// ---------- growable array (POD only) ----------
template <class T> struct Vec {
    T* d = 0; int n = 0, cap = 0;
    void push(const T& v) {
        if (n == cap) { int nc = cap ? cap * 2 : 8; d = (T*)mem_realloc(d, sizeof(T) * (usize)nc); cap = nc; }
        mem_copy(&d[n++], &v, sizeof(T));
    }
    T& operator[](int i) { return d[i]; }
    const T& operator[](int i) const { return d[i]; }
    void clear() { n = 0; }
    void free_() { mem_free(d); d = 0; n = cap = 0; }
};
