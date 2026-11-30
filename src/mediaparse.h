#pragma once
// The dashboard's media command parsing, kept portable so the Linux tests can run it.
#include "rparse.h"
enum { MD_TOGGLE, MD_PLAY, MD_PAUSE, MD_NEXT, MD_PREV, MD_STOP, MD_SEEK, MD_KINDS };
inline bool media_cmd_parse(const char* q, int& kind, long long& ms) {
    char d[12], v[16]; rp_param(q, "do", d, 12); rp_param(q, "v", v, 16); ms = 0;
    static const char* names[MD_KINDS] = { "toggle", "play", "pause", "next", "prev", "stop", "seek" };
    kind = -1;
    for (int i = 0; i < MD_KINDS; i++) { int n = 0; while (names[i][n]) n++; if (rp_lower_eq(d, names[i], n + 1)) kind = i; }
    if (kind < 0) return false;
    if (kind == MD_SEEK) {
        if (!v[0]) return false;
        long long x = 0; int n = 0; for (const char* c = v; *c; c++, n++) { if (*c < '0' || *c > '9' || n > 9) return false; x = x * 10 + (*c - '0'); }
        ms = x;
    }
    return true;
}

