// What remote monitoring shares: one snapshot of this PC's readings (built by app.cpp every update), the last
// couple of minutes of them, and the two ways they're written out: JSON for the phone dashboard and scripts,
// and the Prometheus text format for monitoring systems. Portable, so the output is tested anywhere.
#pragma once
#include "streamx.h"
#include "rparse.h"
#include "alerts.h"
#include "laptopparse.h"

enum { LV_CPU, LV_CPUTEMP, LV_RAM, LV_GPU, LV_GPUTEMP, LV_DISK, LV_DOWN, LV_UP, LV_N };
enum { LV_HIST = 120, LV_DRIVES = 8, LV_FANS = 4, LV_PROF = 6, LV_BFANS = 8, LV_PING = 60 };
enum { LVN_CPUTEMP_FULL = 1, LVN_GPU_BATTERY = 2 };   // why a reading is missing (the dashboard says so)

struct LiveDrive { wchar_t name[64]; int health; bool tempOk; int tempC; int life; };   // health: SH_* (storage.h)
struct LiveFan { wchar_t name[64]; int gpu; int mode; int fixed, minPct, speed; int ct[5], cp[5]; };   // mode: 0 auto, 1 fixed, 2 curve (fanlogic.h's FAN_*); speed: % now, -1 not read
// One-tap actions the dashboard can send (POST /api/act?do=NAME&v=N). Restart and shut down need &c=1 as well.
enum { LA_NONE, LA_PROFILE, LA_POWER, LA_OVERLAY, LA_COMPACT, LA_LOCK, LA_SLEEP, LA_RESTART, LA_SHUTDOWN, LA_ABORT, LA_LAPMODE, LA_LAPAUTO, LA_LAPDESK, LA_MEDIA };
struct LiveProf { bool used; wchar_t sum[120]; };
struct LiveBoardFan { wchar_t name[40]; int rpm, maxRpm; int ctl, idx, mode, fixed, duty; int ct[5], cp[5]; };   // ctl: a Super I/O fan the dashboard may set (fan number idx, sent as gpu=10+idx); mode 0 BIOS, 1 fixed; duty % or -1   // a fan the laptop firmware reports (read only)
struct LiveSnap {
    wchar_t pc[64], version[16], cpuName[64], gpuName[64];
    u64 timeMs, uptimeSec; int interval;
    u32 have, notes;                     // have: bit per LV_* with a reading this update
    float v[LV_N];                       // %, °C, LV_DOWN and LV_UP in bytes per second
    u64 memUsed, memTotal;
    float cpuWarn, gpuWarn;              // °C where a temperature shows orange (red 8 °C above)
    bool batOk, batCharging, batAc; int batPct;
    bool spaceOk; wchar_t spaceDrive[4]; u64 spaceFree, spaceTotal;   // the Windows drive
    LiveDrive drive[LV_DRIVES]; int driveN;
    bool fanAllowed; LiveFan fan[LV_FANS]; int fanN;   // graphics-card fans the dashboard may control (when the switch in OSOVR is on)
    bool actAllowed, actPower;           // one-tap actions on / lock, sleep, restart and shut down on too
    int actPowerMode;                    // Windows power mode 0 efficiency, 1 balanced, 2 performance; -1 unknown
    bool actOverlay; int actProfile;     // overlay on; the profile last loaded (-1 none)
    LiveProf actProf[LV_PROF];
    int actPendingKind, actPendingSecs;  // a restart or shut down on its way (LA_RESTART / LA_SHUTDOWN), seconds left to cancel
    bool alertsOn; u32 alertsTotal; AlLog alerts;
    // the dashboard's cockpit, fan, program and network pages
    int fpsState;                        // FPSS_* (fps.h): 2 = counting; 3 = needs administrator
    bool wCpuOk, wGpuOk, wBatOk; float wCpu, wGpu, wBat;   // processor package, graphics board, and battery discharge, watts
    LiveBoardFan bfan[LV_BFANS]; int bfanN;
    bool pingOk; wchar_t pingName[64]; int pingMs; short ping[LV_PING]; int pingN;   // round trip to the router: the last reply, the last replies (-1 lost)
    bool mixAllowed;                     // programs (Suspend / Kill) and volume sliders on
    bool evtAllowed, dropAllowed;        // the event log page; the file drop folder
    bool pinOn;                          // the PIN guards actions
    bool scrAllowed;                     // the screen view (GET /api/screen) is switched on
    bool inpAllowed;                     // and the phone may control the mouse and keyboard (POST /api/input)
    bool wakeOk, wakeWired; u8 wakeMac[6], wakeBc[4];   // this PC's adapter that a Wake-on-LAN packet would reach, so another PC can wake it later
    char playLay[720]; char playMap[200];   // the on-screen controller and the button mapping (padlayout.h, padmap.h lines)
    bool profUsed[5]; wchar_t profName[5][24]; int profActive;   // the five controller profiles, and the one in use (-1: changed since loading)                   // the phone's on-screen controller as the user arranged it (padlayout.h's line); empty: the default
    bool playOn, playCtl, playAudio, playPad;   // game streaming (GET /api/play, a WebSocket): on; mouse and keyboard; sound; controllers
    // laptop firmware controls (laptop.h): only on a laptop, and only with the one-tap actions switch on
    bool lapOk; int lapVendor; LapMode lapMode[LAP_MODES]; int lapModeN, lapCur;   // the modes on offer and the one in force (-1 unknown)
    bool lapChargeOk, lapChargeFixed; int lapCharge;                              // Desk mode: can be set; the firmware picks the level; the limit now (100 none, -1 unknown)
    bool lapAuto, lapEngaged;                                                      // Auto mode on game launch: on; a game is in front
};
struct LiveHist { float v[LV_N][LV_HIST]; int n; };   // oldest first; NaN where there was no reading

inline float lv_nan() { return __builtin_nanf(""); }
inline void lv_push(LiveHist& h, const LiveSnap& s) {
    if (h.n == LV_HIST) { for (int k = 0; k < LV_N; k++) for (int i = 1; i < LV_HIST; i++) h.v[k][i - 1] = h.v[k][i]; h.n--; }
    for (int k = 0; k < LV_N; k++) h.v[k][h.n] = (s.have >> k) & 1 ? s.v[k] : lv_nan();
    h.n++;
}

inline const char* lv_health_key(int h) { return h == 1 ? "good" : h == 2 ? "caution" : h == 3 ? "bad" : "unknown"; }
inline const char* al_key(int k) {
    static const char* const n[AL_N] = {"cpu_hot", "gpu_hot", "crash", "drive", "space", "trend", "wear", "slow"};
    return k >= 0 && k < AL_N ? n[k] : "test";
}

// ---- fan control request: POST /api/fan?gpu=0&mode=auto|fixed|curve&pct=60. mode is 0 auto, 1 fixed, 2 curve (fanlogic.h).
inline bool lv_fan_parse(const char* q, int& gpu, int& mode, int& pct) {
    char v[16]; gpu = mode = pct = 0;
    if (!rp_param(q, "gpu", v, 16) || !v[0]) return false;
    for (const char* c = v; *c; c++) { if (*c < '0' || *c > '9' || c - v > 1) return false; gpu = gpu * 10 + (*c - '0'); }
    if (!rp_param(q, "mode", v, 16)) return false;
    if (rp_lower_eq(v, "auto", 5)) mode = 0; else if (rp_lower_eq(v, "fixed", 6)) mode = 1; else if (rp_lower_eq(v, "curve", 6)) mode = 2; else return false;
    if (mode == 1) {
        if (!rp_param(q, "pct", v, 16) || !v[0]) return false;
        for (const char* c = v; *c; c++) { if (*c < '0' || *c > '9' || c - v > 2) return false; pct = pct * 10 + (*c - '0'); }
        if (pct < 0 || pct > 100) return false;
    }
    return true;
}

// Optional curve for mode=curve: c=40:35,50:45,60:65,70:80,80:100 (five temperature:percent points, temperatures rising, 20..100 / 0..100).
inline bool lv_fan_curve_parse(const char* q, int* t, int* p) {
    char v[64]; if (!rp_param(q, "c", v, 64) || !v[0]) return false;
    const char* c = v;
    for (int i = 0; i < 5; i++) {
        int a = 0, b = 0, na = 0, nb = 0;
        while (*c >= '0' && *c <= '9' && na < 4) { a = a * 10 + (*c++ - '0'); na++; }
        if (!na || *c++ != ':') return false;
        while (*c >= '0' && *c <= '9' && nb < 4) { b = b * 10 + (*c++ - '0'); nb++; }
        if (!nb || a < 20 || a > 100 || b > 100) return false;
        if (i < 4) { if (*c++ != ',') return false; } else if (*c) return false;
        if (i && a <= t[i - 1]) return false;
        t[i] = a; p[i] = b;
    }
    return true;
}
inline void lv_curve_json(OB& o, const int* t, const int* p) { o.s(",\"curve\":["); for (int i = 0; i < 5; i++) { if (i) o.c(','); o.c('[').i(t[i]).c(',').i(p[i]).c(']'); } o.c(']'); }

// ---- action request: POST /api/act?do=profile&v=1 | power&v=0..2 | overlay&v=0|1 | compact | lock | sleep | restart&c=1 | shutdown&c=1 | abort
// Profile numbers are 1-based on the wire and 0-based in v. Returns false for anything else.
inline bool lv_act_parse(const char* q, int& kind, int& v) {
    char d[16], p[16]; kind = LA_NONE; v = 0;
    if (!rp_param(q, "do", d, 16) || !d[0]) return false;
    auto num = [&](int lo, int hi) -> bool {
        if (!rp_param(q, "v", p, 16) || !p[0]) return false;
        int x = 0; for (const char* c = p; *c; c++) { if (*c < '0' || *c > '9' || c - p > 1) return false; x = x * 10 + (*c - '0'); }
        if (x < lo || x > hi) return false; v = x; return true;
    };
    auto confirmed = [&]() { char c[8]; return rp_param(q, "c", c, 8) && c[0] == '1' && !c[1]; };
    if (rp_lower_eq(d, "profile", 8)) { if (!num(1, LV_PROF)) return false; v--; kind = LA_PROFILE; return true; }
    if (rp_lower_eq(d, "power", 6)) { if (!num(0, 2)) return false; kind = LA_POWER; return true; }
    if (rp_lower_eq(d, "overlay", 8)) { if (!num(0, 1)) return false; kind = LA_OVERLAY; return true; }
    if (rp_lower_eq(d, "lapmode", 8)) { if (!num(0, LAP_MODES - 1)) return false; kind = LA_LAPMODE; return true; }
    if (rp_lower_eq(d, "lapauto", 8)) { if (!num(0, 1)) return false; kind = LA_LAPAUTO; return true; }
    if (rp_lower_eq(d, "lapdesk", 8)) { if (!num(0, 1)) return false; kind = LA_LAPDESK; return true; }
    if (rp_lower_eq(d, "media", 6)) { if (!num(0, 3)) return false; kind = LA_MEDIA; return true; }   // 0 play/pause, 1 next, 2 previous, 3 stop
    if (rp_lower_eq(d, "compact", 8)) { kind = LA_COMPACT; return true; }
    if (rp_lower_eq(d, "lock", 5)) { kind = LA_LOCK; return true; }
    if (rp_lower_eq(d, "sleep", 6)) { kind = LA_SLEEP; return true; }
    if (rp_lower_eq(d, "abort", 6)) { kind = LA_ABORT; return true; }
    if (rp_lower_eq(d, "restart", 8)) { if (!confirmed()) return false; kind = LA_RESTART; return true; }
    if (rp_lower_eq(d, "shutdown", 9)) { if (!confirmed()) return false; kind = LA_SHUTDOWN; return true; }
    return false;
}
inline bool lv_act_is_power(int kind) { return kind == LA_LOCK || kind == LA_SLEEP || kind == LA_RESTART || kind == LA_SHUTDOWN || kind == LA_ABORT; }
// What needs the PIN on top of the key: power actions (cancelling a pending restart is the one exception), tuning profiles and
// the laptop's firmware modes, because those change how the hardware is driven.
inline bool lv_act_needs_pin(int kind) { return (lv_act_is_power(kind) && kind != LA_ABORT) || kind == LA_PROFILE || kind == LA_LAPMODE || kind == LA_LAPAUTO || kind == LA_LAPDESK; }

// ---- JSON (GET /api/live). Missing readings are null. hist adds the last LV_HIST updates.
inline void lv_num(OB& o, bool ok, double v, int dec) { if (ok && v == v) o.f(v, dec); else o.s("null"); }
inline void lv_json(OB& o, const LiveSnap& s, const LiveHist* h) {
    auto has = [&](int k) { return ((s.have >> k) & 1) != 0; };
    o.s("{\"app\":\"OSOVR\",\"version\":").js(s.version).s(",\"pc\":").js(s.pc);
    o.s(",\"time\":").u(s.timeMs).s(",\"uptime\":").u(s.uptimeSec).s(",\"interval\":").u((u64)s.interval);
    o.s(",\"cpu\":{\"name\":").js(s.cpuName).s(",\"load\":"); lv_num(o, has(LV_CPU), s.v[LV_CPU], 1);
    o.s(",\"temp\":"); lv_num(o, has(LV_CPUTEMP), s.v[LV_CPUTEMP], 1);
    o.s(",\"warn\":").f(s.cpuWarn, 0).s(",\"tempNeedsFullMode\":").s(s.notes & LVN_CPUTEMP_FULL ? "true" : "false").c('}');
    o.s(",\"memory\":{\"load\":"); lv_num(o, has(LV_RAM), s.v[LV_RAM], 1);
    o.s(",\"used\":").u(s.memUsed).s(",\"total\":").u(s.memTotal).c('}');
    o.s(",\"gpu\":");
    if (s.gpuName[0]) {
        o.s("{\"name\":").js(s.gpuName).s(",\"load\":"); lv_num(o, has(LV_GPU), s.v[LV_GPU], 1);
        o.s(",\"temp\":"); lv_num(o, has(LV_GPUTEMP), s.v[LV_GPUTEMP], 1);
        o.s(",\"warn\":").f(s.gpuWarn, 0).s(",\"asleepOnBattery\":").s(s.notes & LVN_GPU_BATTERY ? "true" : "false").c('}');
    } else o.s("null");
    o.s(",\"disk\":{\"active\":"); lv_num(o, has(LV_DISK), s.v[LV_DISK], 1); o.c('}');
    o.s(",\"network\":{\"down\":"); lv_num(o, has(LV_DOWN), s.v[LV_DOWN], 0);
    o.s(",\"up\":"); lv_num(o, has(LV_UP), s.v[LV_UP], 0); o.c('}');
    o.s(",\"battery\":");
    if (s.batOk) o.s("{\"percent\":").u((u64)(s.batPct < 0 ? 0 : s.batPct)).s(",\"charging\":").s(s.batCharging ? "true" : "false").s(",\"plugged\":").s(s.batAc ? "true" : "false").c('}');
    else o.s("null");
    o.s(",\"space\":");
    if (s.spaceOk) o.s("{\"drive\":").js(s.spaceDrive).s(",\"free\":").u(s.spaceFree).s(",\"total\":").u(s.spaceTotal).c('}');
    else o.s("null");
    o.s(",\"drives\":[");
    for (int i = 0; i < s.driveN && i < LV_DRIVES; i++) {
        const LiveDrive& d = s.drive[i];
        if (i) o.c(',');
        o.s("{\"name\":").js(d.name).s(",\"health\":\"").s(lv_health_key(d.health)).s("\",\"temp\":"); lv_num(o, d.tempOk, d.tempC, 0);
        o.s(",\"life\":"); lv_num(o, d.life >= 0, d.life, 0); o.c('}');
    }
    o.c(']');
    if (s.fanN || s.fanAllowed) {
        static const char* const mn[3] = {"auto", "fixed", "curve"};
        o.s(",\"fans\":{\"allowed\":").s(s.fanAllowed ? "true" : "false").s(",\"gpus\":[");
        for (int i = 0; i < s.fanN && i < LV_FANS; i++) {
            const LiveFan& f = s.fan[i]; if (i) o.c(',');
            o.s("{\"gpu\":").u((u64)f.gpu).s(",\"name\":").js(f.name).s(",\"mode\":\"").s(mn[f.mode < 0 || f.mode > 2 ? 0 : f.mode]).s("\",\"fixed\":").u((u64)f.fixed)
             .s(",\"min\":").u((u64)f.minPct).s(",\"speed\":"); lv_num(o, f.speed >= 0, f.speed, 0); lv_curve_json(o, f.ct, f.cp); o.c('}');
        }
        o.s("]}");
    }
    o.s(",\"alertsOn\":").s(s.alertsOn ? "true" : "false").s(",\"alertsTotal\":").u(s.alertsTotal).s(",\"alerts\":[");
    for (int i = s.alerts.n - 1, first = 1; i >= 0; i--, first = 0) {   // newest first
        const AlEntry& e = s.alerts.e[i];
        if (!first) o.c(',');
        o.s("{\"time\":").u(e.timeMs).s(",\"kind\":\"").s(al_key(e.kind)).s("\",\"title\":").js(e.title).s(",\"text\":").js(e.text).c('}');
    }
    o.c(']');
    o.s(",\"act\":{\"allowed\":").s(s.actAllowed ? "true" : "false");
    if (s.actAllowed) {
        o.s(",\"power\":").s(s.actPower ? "true" : "false").s(",\"powerMode\":").i(s.actPowerMode).s(",\"overlay\":").s(s.actOverlay ? "true" : "false")
         .s(",\"profile\":").i(s.actProfile).s(",\"profiles\":[");
        for (int i = 0, first = 1; i < LV_PROF; i++) {
            if (!s.actProf[i].used) continue;
            if (!first) o.c(','); first = 0;
            o.s("{\"slot\":").u((u64)(i + 1)).s(",\"detail\":").js(s.actProf[i].sum).c('}');
        }
        o.c(']');
        if (s.actPendingKind) o.s(",\"pending\":{\"kind\":\"").s(s.actPendingKind == LA_RESTART ? "restart" : "shutdown").s("\",\"secs\":").u((u64)(s.actPendingSecs < 0 ? 0 : s.actPendingSecs)).c('}');
    }
    o.c('}');
    o.s(",\"fps\":{\"state\":").u((u64)s.fpsState).c('}');
    o.s(",\"watts\":{\"cpu\":"); lv_num(o, s.wCpuOk, s.wCpu, 1); o.s(",\"gpu\":"); lv_num(o, s.wGpuOk, s.wGpu, 1); o.s(",\"battery\":"); lv_num(o, s.wBatOk, s.wBat, 1); o.c('}');
    o.s(",\"boardFans\":[");
    for (int i = 0; i < s.bfanN && i < LV_BFANS; i++) { if (i) o.c(','); o.s("{\"name\":").js(s.bfan[i].name).s(",\"rpm\":").i(s.bfan[i].rpm).s(",\"max\":").i(s.bfan[i].maxRpm);
        if (s.bfan[i].ctl) o.s(",\"ctl\":true,\"gpu\":").i(10 + s.bfan[i].idx).s(",\"mode\":\"").s(s.bfan[i].mode == 1 ? "fixed" : s.bfan[i].mode == 2 ? "curve" : "auto").s("\",\"fixed\":").i(s.bfan[i].fixed).s(",\"min\":20,\"duty\":").i(s.bfan[i].duty); lv_curve_json(o, s.bfan[i].ct, s.bfan[i].cp);
        o.c('}'); }
    o.c(']');
    o.s(",\"ping\":");
    if (s.pingOk) {
        o.s("{\"name\":").js(s.pingName).s(",\"ms\":").i(s.pingMs).s(",\"hist\":[");
        for (int i = 0; i < s.pingN && i < LV_PING; i++) { if (i) o.c(','); o.i(s.ping[i]); }
        o.s("]}");
    } else o.s("null");
    o.s(",\"mix\":{\"allowed\":").s(s.mixAllowed ? "true" : "false").s("},\"pin\":").s(s.pinOn ? "true" : "false").s(",\"scr\":").s(s.scrAllowed ? "true" : "false")
     .s(",\"play\":{\"on\":").s(s.playOn ? "true" : "false").s(",\"ctl\":").s(s.playCtl ? "true" : "false").s(",\"pad\":").s(s.playPad ? "true" : "false").s(",\"audio\":").s(s.playAudio ? "true" : "false");
    if (s.playMap[0]) { o.s(",\"map\":\""); for (int i = 0; s.playMap[i] && i < (int)sizeof s.playMap; i++) { char ch = s.playMap[i]; if (ch >= 0x20 && ch != '"' && ch != '\\') o.c(ch); } o.c('"'); }
    { bool any = false; for (int k = 0; k < 5; k++) any = any || s.profUsed[k];
      if (any) { o.s(",\"profs\":["); for (int k = 0; k < 5; k++) { if (k) o.c(','); if (s.profUsed[k]) o.js(s.profName[k]); else o.s("null"); } o.s("],\"prof\":").i(s.profActive < 0 || s.profActive > 4 ? -1 : s.profActive); } }
    if (s.playLay[0]) { o.s(",\"lay\":\""); for (int i = 0; s.playLay[i] && i < (int)sizeof s.playLay; i++) { char ch = s.playLay[i]; if (ch >= 0x20 && ch != '"' && ch != '\\') o.c(ch); } o.c('"'); }
    o.c('}');
    if (s.wakeOk) { char mt[18]; wol_mac_text(s.wakeMac, mt); o.s(",\"wake\":{\"mac\":\"").s(mt).s("\",\"bc\":\"").u(s.wakeBc[0]).c('.').u(s.wakeBc[1]).c('.').u(s.wakeBc[2]).c('.').u(s.wakeBc[3]).s("\",\"wired\":").s(s.wakeWired ? "true" : "false").c('}'); }
    o.s(",\"lap\":");
    if (s.lapOk) {
        o.s("{\"vendor\":").js(lap_vendor_name(s.lapVendor)).s(",\"modes\":[");
        for (int i = 0; i < s.lapModeN && i < LAP_MODES; i++) { if (i) o.c(','); o.s("{\"name\":").js(s.lapMode[i].name).s(",\"top\":").s(s.lapMode[i].top ? "true" : "false").s(",\"quiet\":").s(s.lapMode[i].quiet ? "true" : "false").c('}'); }
        o.s("],\"cur\":").i(s.lapCur).s(",\"auto\":").s(s.lapAuto ? "true" : "false").s(",\"engaged\":").s(s.lapEngaged ? "true" : "false");
        o.s(",\"charge\":");
        if (s.lapChargeOk) o.s("{\"fixed\":").s(s.lapChargeFixed ? "true" : "false").s(",\"limit\":").i(s.lapCharge).s(",\"cap\":").u((u64)LAP_CAP_DEFAULT).c('}'); else o.s("null");
        o.c('}');
    } else o.s("null");
    if (h) {
        static const char* const key[LV_N] = {"cpu", "cpuTemp", "ram", "gpu", "gpuTemp", "disk", "down", "up"};
        o.s(",\"history\":{\"step\":").u((u64)s.interval);
        for (int k = 0; k < LV_N; k++) {
            o.s(",\"").s(key[k]).s("\":[");
            for (int i = 0; i < h->n; i++) { if (i) o.c(','); float x = h->v[k][i]; lv_num(o, x == x, x, k >= LV_DOWN ? 0 : 1); }
            o.c(']');
        }
        o.c('}');
    }
    o.c('}');
}

// ---- Prometheus text format (GET /metrics). A reading that's missing is left out, as Prometheus expects.
inline void lv_metric_head(OB& o, const char* name, const char* help, const char* type = "gauge") {
    o.s("# HELP ").s(name).c(' ').s(help).s("\n# TYPE ").s(name).c(' ').s(type).c('\n');
}
inline void lv_metrics(OB& o, const LiveSnap& s) {
    auto has = [&](int k) { return ((s.have >> k) & 1) != 0; };
    lv_metric_head(o, "osovr_info", "This PC and the OSOVR version reporting it.");
    o.s("osovr_info{pc=").pl(s.pc).s(",version=").pl(s.version).s(",cpu=").pl(s.cpuName).s(",gpu=").pl(s.gpuName).s("} 1\n");
    lv_metric_head(o, "osovr_uptime_seconds", "Time since Windows started.");
    o.s("osovr_uptime_seconds ").u(s.uptimeSec).c('\n');
    struct One { int k; const char* name; const char* help; int dec; };
    static const One one[] = {
        {LV_CPU, "osovr_cpu_load_percent", "Processor load, all cores.", 1},
        {LV_CPUTEMP, "osovr_cpu_temperature_celsius", "Processor package temperature.", 1},
        {LV_RAM, "osovr_memory_load_percent", "Memory in use.", 1},
        {LV_GPU, "osovr_gpu_load_percent", "Graphics card load.", 1},
        {LV_GPUTEMP, "osovr_gpu_temperature_celsius", "Graphics card temperature.", 1},
        {LV_DISK, "osovr_disk_active_percent", "Time the busiest drive was busy.", 1},
        {LV_DOWN, "osovr_network_receive_bytes_per_second", "Network download rate, all adapters.", 0},
        {LV_UP, "osovr_network_transmit_bytes_per_second", "Network upload rate, all adapters.", 0},
    };
    for (const One& m : one) {
        if (!has(m.k)) continue;
        lv_metric_head(o, m.name, m.help);
        o.s(m.name);
        if ((m.k == LV_GPU || m.k == LV_GPUTEMP) && s.gpuName[0]) o.s("{gpu=").pl(s.gpuName).c('}');
        o.c(' ').f(s.v[m.k], m.dec).c('\n');
    }
    if (s.memTotal) {
        lv_metric_head(o, "osovr_memory_used_bytes", "Memory in use.");
        o.s("osovr_memory_used_bytes ").u(s.memUsed).c('\n');
        lv_metric_head(o, "osovr_memory_total_bytes", "Installed memory Windows can use.");
        o.s("osovr_memory_total_bytes ").u(s.memTotal).c('\n');
    }
    if (s.batOk) {
        lv_metric_head(o, "osovr_battery_percent", "Battery charge.");
        o.s("osovr_battery_percent ").u((u64)(s.batPct < 0 ? 0 : s.batPct)).c('\n');
        lv_metric_head(o, "osovr_battery_charging", "1 while the battery is charging.");
        o.s("osovr_battery_charging ").u(s.batCharging ? 1 : 0).c('\n');
    }
    if (s.spaceOk) {
        lv_metric_head(o, "osovr_volume_free_bytes", "Free space on the Windows drive.");
        o.s("osovr_volume_free_bytes{volume=").pl(s.spaceDrive).s("} ").u(s.spaceFree).c('\n');
        lv_metric_head(o, "osovr_volume_size_bytes", "Size of the Windows drive.");
        o.s("osovr_volume_size_bytes{volume=").pl(s.spaceDrive).s("} ").u(s.spaceTotal).c('\n');
    }
    if (s.driveN) {
        lv_metric_head(o, "osovr_drive_health", "Drive health: 0 good, 1 caution, 2 bad, -1 unknown.");
        for (int i = 0; i < s.driveN && i < LV_DRIVES; i++) {
            const LiveDrive& d = s.drive[i];
            o.s("osovr_drive_health{drive=").pl(d.name).s(",index=\"").u((u64)i).s("\"} ").i(d.health >= 1 && d.health <= 3 ? d.health - 1 : -1).c('\n');
        }
        bool any = false; for (int i = 0; i < s.driveN && i < LV_DRIVES; i++) if (s.drive[i].tempOk) any = true;
        if (any) {
            lv_metric_head(o, "osovr_drive_temperature_celsius", "Drive temperature.");
            for (int i = 0; i < s.driveN && i < LV_DRIVES; i++) {
                const LiveDrive& d = s.drive[i]; if (!d.tempOk) continue;
                o.s("osovr_drive_temperature_celsius{drive=").pl(d.name).s(",index=\"").u((u64)i).s("\"} ").i(d.tempC).c('\n');
            }
        }
    }
    lv_metric_head(o, "osovr_alerts_total", "Alerts raised since OSOVR started.", "counter");
    o.s("osovr_alerts_total ").u(s.alertsTotal).c('\n');
}
