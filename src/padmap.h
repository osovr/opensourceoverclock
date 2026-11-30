// Controller button mapping for game streaming: what each control on the viewer's controllers (a real one or the on-screen
// one) does on this PC. Plain arithmetic so the Linux tests can run it; the viewer (res/dash.html, padMapDecode / plMap)
// mirrors pad_map_decode and applies the map, since that's where the controllers are.
//   - Sources, in Xbox terms: A B X Y LB RB LT RT View Menu LS RS (stick clicks) Up Down Left Right Xbox.
//   - A target is the same control (the default), nothing, any Xbox control, a keyboard key or a mouse button.
//   - Sticks: swap them, invert either one's up/down, the left one as WASD or arrow keys, the right one as the mouse.
// It travels to the phone as one short text line (pad_map_encode), next to the on-screen controller's.
#pragma once
#include "util.h"
#include "rparse.h"
#include "padlayout.h"

enum { PMS_A, PMS_B, PMS_X, PMS_Y, PMS_LB, PMS_RB, PMS_LT, PMS_RT, PMS_VIEW, PMS_MENU, PMS_LS, PMS_RS, PMS_UP, PMS_DOWN, PMS_LEFT, PMS_RIGHT, PMS_XBOX, PMS_N };
enum { PMT_SAME = -1, PMT_NONE = 0, PMT_XBOX = 1 /* + source index */, PMT_KEY = 100 /* + virtual-key code */, PMT_MOUSE = 400 /* + 0 left, 1 right, 2 middle */ };
enum { PML_STICK, PML_WASD, PML_ARROWS };   // left stick
enum { PMR_STICK, PMR_MOUSE };              // right stick
struct PadMap { int t[PMS_N]; int swap, invL, invR, ls, rs, mouse; };   // mouse: how fast the right stick moves the mouse, 1-20

inline void pad_map_defaults(PadMap& m) { for (int i = 0; i < PMS_N; i++) m.t[i] = PMT_SAME; m.swap = m.invL = m.invR = 0; m.ls = PML_STICK; m.rs = PMR_STICK; m.mouse = 8; }
inline bool pad_map_target_ok(int t) { return t == PMT_SAME || t == PMT_NONE || (t >= PMT_XBOX && t < PMT_XBOX + PMS_N) || (t > PMT_KEY && t < PMT_KEY + 255) || (t >= PMT_MOUSE && t <= PMT_MOUSE + 2); }
inline void pad_map_clamp(PadMap& m) {
    for (int i = 0; i < PMS_N; i++) { if (!pad_map_target_ok(m.t[i])) m.t[i] = PMT_SAME; if (m.t[i] == PMT_XBOX + i) m.t[i] = PMT_SAME; }   // mapped to itself: the default
    m.swap = m.swap ? 1 : 0; m.invL = m.invL ? 1 : 0; m.invR = m.invR ? 1 : 0;
    m.ls = m.ls < 0 || m.ls > 2 ? 0 : m.ls; m.rs = m.rs < 0 || m.rs > 1 ? 0 : m.rs; m.mouse = m.mouse < 1 ? 1 : m.mouse > 20 ? 20 : m.mouse;
}
inline bool pad_map_is_default(const PadMap& m) {
    for (int i = 0; i < PMS_N; i++) if (m.t[i] != PMT_SAME) return false;
    return !m.swap && !m.invL && !m.invR && m.ls == PML_STICK && m.rs == PMR_STICK;
}
// Presets: 1 the Nintendo-style layout (the button on the right is A, the top one X).
inline void pad_map_preset(PadMap& m, int which) {
    pad_map_defaults(m);
    if (which == 1) { m.t[PMS_A] = PMT_XBOX + PMS_B; m.t[PMS_B] = PMT_XBOX + PMS_A; m.t[PMS_X] = PMT_XBOX + PMS_Y; m.t[PMS_Y] = PMT_XBOX + PMS_X; }
}
// "m1|t,t,...(17)|swap,invL,invR,ls,rs,mouse"
inline void pad_map_encode(const PadMap& m, OB& o) {
    o.s("m1|");
    for (int i = 0; i < PMS_N; i++) { if (i) o.c(','); o.i(m.t[i]); }
    o.c('|').i(m.swap).c(',').i(m.invL).c(',').i(m.invR).c(',').i(m.ls).c(',').i(m.rs).c(',').i(m.mouse);
}
inline bool pad_map_decode(const char* line, PadMap& m) {
    pad_map_defaults(m);
    if (!line || line[0] != 'm' || line[1] != '1' || line[2] != '|') return false;
    const char* e = line; while (*e) e++;
    PadFld sec[3]; int ns = pad_split(line + 3, e, '|', sec, 3);
    PadFld f[PMS_N];
    if (ns > 0) { int n = pad_split(sec[0].b, sec[0].e, ',', f, PMS_N); for (int i = 0; i < n; i++) pad_int(f[i], m.t[i]); }
    if (ns > 1) { int* g[6] = { &m.swap, &m.invL, &m.invR, &m.ls, &m.rs, &m.mouse }; int n = pad_split(sec[1].b, sec[1].e, ',', f, 6); for (int i = 0; i < n; i++) pad_int(f[i], *g[i]); }
    pad_map_clamp(m);
    return true;
}

// ---- controller profiles: five saved setups, each the on-screen controller and the mapping, with a name
enum { PADPROF_N = 5, PADPROF_NAME = 24 };
struct PadProfile { bool used; wchar_t name[PADPROF_NAME]; char pad[720]; char map[200]; };
