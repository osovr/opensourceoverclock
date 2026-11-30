// CPU stress test: one busy thread per logical processor, so temperatures and clocks can be watched under
// full load. Runs only between stress_start and stress_stop, with normal Windows threads and no driver.
#pragma once

// Starts `threads` busy threads (at most 64). Does nothing if they're already running.
void stress_start(int threads);
// Stops the threads and waits for them to finish (a few milliseconds).
void stress_stop();
bool stress_running();
// One busy thread pinned to logical processor `lp` (group*64 + bit), for measuring a single core's boost.
// Independent of stress_start. Returns false if the thread couldn't start.
bool stress_pin_start(int lp);
void stress_pin_stop();

// Protective-stop decision, kept free of Windows calls so it can be tested.
// One reading never stops the test: when every core jumps to the short-term power limit, Intel laptop chips
// often touch their throttle point for a moment, and a single bad sample would look the same. The temperature
// has to stay at or above `lim` for `holdSecs`, over two readings or more. When both are read, the package
// sensor and the hottest core must agree (the package normally reads within a few degrees of the hottest core);
// a package reading over the limit while the cores are well below it is counted as a spike and ignored.
struct StressHot { double secs; int n; int spikes; double spikePkg, spikeCore; };
inline bool stress_hot_step(StressHot& h, bool hp, double pkg, bool hc, double core, double lim, double dt, double holdSecs) {
    bool hot = false;
    if (hp && hc) {
        hot = pkg >= lim && core >= lim - 3;
        if (pkg >= lim && !hot) { h.spikes++; if (pkg > h.spikePkg) { h.spikePkg = pkg; h.spikeCore = core; } }
    } else if (hp) hot = pkg >= lim;
    else if (hc) hot = core >= lim;
    if (hot) { h.secs += dt; h.n++; } else { h.secs = 0; h.n = 0; }
    return h.n >= 2 && h.secs >= holdSecs;
}
