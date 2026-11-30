// The phone's remote control (POST /api/input): the event list in the query's "e" value. Portable, so the tests can run it.
// Events are joined by "_". Each is a letter and its numbers:
//   m<x>,<y>   move the pointer; x and y are 0..10000 across the monitor being watched (left to right, top to bottom)
//   d<b> u<b>  mouse button down / up at the current spot; b is 0 left, 1 right, 2 middle
//   w<n> h<n>  scroll up/down or left/right; n is signed, 120 = one notch
//   t<hex>     type one character, as its UTF-16 code in hex (1 to 4 digits)
//   k<vk>      press and release a key, by its Windows virtual-key code (decimal)
//   v<vk> x<vk>  hold / release a key (Ctrl, Alt, Win and Shift while another key is pressed)
#pragma once
#include "util.h"

enum { IN_MOVE = 1, IN_DOWN, IN_UP, IN_WHEEL, IN_HWHEEL, IN_CHAR, IN_KEY, IN_KEYDOWN, IN_KEYUP, IN_MAX = 48 };
struct InEv { int t, a, b; };

// Parses up to `cap` events into `out`. Returns the count, or -1 when anything in the text isn't one of the above
// (nothing is injected from a list that doesn't parse whole).
inline int input_parse(const char* s, InEv* out, int cap) {
    int n = 0;
    if (!s || !s[0]) return 0;
    for (;;) {
        char c = *s++; InEv e; e.t = 0; e.a = e.b = 0;
        auto num = [&](int& v, bool hex, bool neg) -> bool {   // digits at s; false when there are none or too many
            int k = 0; long long x = 0; bool minus = false;
            if (neg && *s == '-') { minus = true; s++; }
            for (;; s++, k++) {
                int d = -1; char ch = *s;
                if (ch >= '0' && ch <= '9') d = ch - '0';
                else if (hex && ch >= 'a' && ch <= 'f') d = 10 + ch - 'a';
                else if (hex && ch >= 'A' && ch <= 'F') d = 10 + ch - 'A';
                if (d < 0) break;
                if (k >= (hex ? 4 : 6)) return false;
                x = x * (hex ? 16 : 10) + d;
            }
            if (!k) return false;
            v = (int)(minus ? -x : x); return true;
        };
        switch (c) {
            case 'm': e.t = IN_MOVE;  if (!num(e.a, false, false) || *s++ != ',' || !num(e.b, false, false) || e.a > 10000 || e.b > 10000) return -1; break;
            case 'd': e.t = IN_DOWN;  if (!num(e.a, false, false) || e.a > 2) return -1; break;
            case 'u': e.t = IN_UP;    if (!num(e.a, false, false) || e.a > 2) return -1; break;
            case 'w': e.t = IN_WHEEL;  if (!num(e.a, false, true) || e.a < -1200 || e.a > 1200) return -1; break;
            case 'h': e.t = IN_HWHEEL; if (!num(e.a, false, true) || e.a < -1200 || e.a > 1200) return -1; break;
            case 't': e.t = IN_CHAR;  if (!num(e.a, true, false) || e.a < 1) return -1; break;
            case 'k': e.t = IN_KEY;     if (!num(e.a, false, false) || e.a < 1 || e.a > 254) return -1; break;
            case 'v': e.t = IN_KEYDOWN; if (!num(e.a, false, false) || e.a < 1 || e.a > 254) return -1; break;
            case 'x': e.t = IN_KEYUP;   if (!num(e.a, false, false) || e.a < 1 || e.a > 254) return -1; break;
            default: return -1;
        }
        if (n >= cap || n >= IN_MAX) return -1;
        out[n++] = e;
        if (*s == 0) return n;
        if (*s++ != '_') return -1;
    }
}
