// Fan curve evaluation and the per-tick controller step. Portable so it can be unit-tested.
#pragma once
#include "util.h"

enum { FAN_AUTO = 0, FAN_FIXED = 1, FAN_CURVE = 2 };
enum { CURVE_PTS = 5 };

struct FanCurve { int t[CURVE_PTS]; int p[CURVE_PTS]; };   // temperature (°C) ascending, speed (%)

inline double curve_eval(const FanCurve& c, double temp) {
    if (temp <= c.t[0]) return c.p[0];
    for (int i = 1; i < CURVE_PTS; i++) {
        if (temp <= c.t[i]) {
            double span = (double)(c.t[i] - c.t[i - 1]);
            return span <= 0 ? c.p[i] : c.p[i - 1] + (c.p[i] - c.p[i - 1]) * (temp - c.t[i - 1]) / span;
        }
    }
    return c.p[CURVE_PTS - 1];
}

struct FanSettings {
    int mode;          // FAN_AUTO / FAN_FIXED / FAN_CURVE
    int fixedPct;
    FanCurve curve;
    int hysteresisC;   // ignore downward swings smaller than this
    int downStep;      // max % drop per second (slow down gently)
};

struct FanState {
    double applied;    // last commanded speed, -1 = card in control
    double setAtTemp;  // temperature when the speed was last raised
    double lostSec;    // seconds without a temperature reading
};

// Returns the speed to command (minPct..100) or -1 to hand control back to the card.
// critC: full-speed override; minPct: lowest speed the card accepts; dt: seconds since last step.
inline int fan_step(const FanSettings& s, FanState& st, bool tempOk, double temp, int critC, int minPct, double dt) {
    if (s.mode == FAN_AUTO) { st.applied = -1; st.lostSec = 0; return -1; }
    if (!tempOk) {
        st.lostSec += dt;
        if (st.lostSec >= 3.0) { st.applied = 100; return 100; }        // sensor lost for 3 s: full speed
        return st.applied < 0 ? -1 : iround(st.applied);
    }
    st.lostSec = 0;
    double want = s.mode == FAN_FIXED ? (double)s.fixedPct : curve_eval(s.curve, temp);
    if (temp >= critC) want = 100;
    want = dclamp(want, (double)minPct, 100.0);
    if (st.applied < 0) { st.applied = want; st.setAtTemp = temp; return iround(want); }
    if (want >= st.applied) {                                            // speed up right away
        st.applied = want; st.setAtTemp = temp;
    } else if (temp <= st.setAtTemp - s.hysteresisC || s.mode == FAN_FIXED) {
        double step = s.downStep > 0 ? s.downStep * (dt > 0 ? dt : 1) : 100;
        st.applied = want > st.applied - step ? want : st.applied - step;    // slow down gently
        if (st.applied <= want + 0.01) st.setAtTemp = temp;
    }
    return iround(st.applied);
}

inline void curve_preset(FanCurve& c, int which, int minPct) {
    static const int T[3][CURVE_PTS] = {{40, 55, 65, 75, 85}, {35, 50, 62, 72, 82}, {30, 45, 55, 65, 75}};
    static const int P[3][CURVE_PTS] = {{30, 35, 45, 65, 100}, {30, 40, 55, 75, 100}, {40, 55, 70, 90, 100}};
    for (int i = 0; i < CURVE_PTS; i++) { c.t[i] = T[which][i]; c.p[i] = P[which][i] < minPct ? minPct : P[which][i]; }
}

// Keep points ordered by temperature with at least 1 °C between them and speeds within limits.
inline void curve_fix(FanCurve& c, int minPct) {
    for (int i = 0; i < CURVE_PTS; i++) {
        c.t[i] = iclamp(c.t[i], 20, 100);
        c.p[i] = iclamp(c.p[i], minPct, 100);
        if (i && c.t[i] <= c.t[i - 1]) c.t[i] = c.t[i - 1] + 1;
    }
    for (int i = CURVE_PTS - 1; i >= 0; i--) if (c.t[i] > 100 - (CURVE_PTS - 1 - i)) c.t[i] = 100 - (CURVE_PTS - 1 - i);
}
