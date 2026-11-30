// Alerts: when OSOVR tells you something needs attention, even while its window is closed to the
// notification area. The rules here are portable and tested; app.cpp feeds them readings and sends the
// messages (a Windows notification, and optionally ntfy or a Discord webhook for your phone).
#pragma once
#include "util.h"

enum { AL_CPU_HOT, AL_GPU_HOT, AL_CRASH, AL_DRIVE, AL_SPACE, AL_TREND, AL_WEAR, AL_SLOW, AL_N };
enum { AL_ALL = (1 << AL_N) - 1 };
inline const wchar_t* al_name(int k) {
    static const wchar_t* const n[AL_N] = {L"CPU too hot", L"GPU too hot", L"Crash or blue screen", L"Drive health", L"Low disk space", L"Running hotter", L"Drive wear", L"PC running slow"};
    return k >= 0 && k < AL_N ? n[k] : L"";
}

// A temperature that stays at or above its limit for sustainMs alerts once, then not again within cooldownMs.
// It counts as over again only after dropping 5 degrees below the limit.
struct AlTemp { bool over, active; u64 since, lastFired; };
inline bool al_temp_step(AlTemp& s, bool ok, float v, float limit, u64 now, u64 sustainMs, u64 cooldownMs) {
    if (!ok) { s.over = false; return false; }   // no reading: don't count the time
    if (v >= limit) {
        if (!s.over) { s.over = true; s.since = now; }
        if (!s.active && now - s.since >= sustainMs) {
            s.active = true;
            if (!s.lastFired || now - s.lastFired >= cooldownMs) { s.lastFired = now ? now : 1; return true; }
        }
    } else {
        s.over = false;
        if (v < limit - 5) s.active = false;
    }
    return false;
}
// Free space on the Windows drive: alerts under 5% or 5 GB, clears above 8% and 8 GB.
struct AlSpace { bool active; u64 lastFired; };
inline bool al_space_step(AlSpace& s, u64 freeB, u64 totalB, u64 now, u64 cooldownMs) {
    if (!totalB) return false;
    double pct = 100.0 * (double)freeB / (double)totalB;
    bool low = pct < 5 || freeB < 5000000000ull, ok = pct > 8 && freeB > 8000000000ull;
    if (low && !s.active) {
        s.active = true;
        if (!s.lastFired || now - s.lastFired >= cooldownMs) { s.lastFired = now ? now : 1; return true; }
    } else if (ok) s.active = false;
    return false;
}
// A remembered baseline that a value is measured against: unset (0) takes the first value; a fall of `need` or more
// from it fires once and moves the baseline down. Rising values move it up quietly. Used for drive life left.
inline bool al_drop_step(int& base, int now, int need) {
    if (now <= 0) return false;
    if (base <= 0 || now > base) { base = now; return false; }
    if (base - now >= need) { base = now; return true; }
    return false;
}
// "Running hotter than before" fires at most once per cooldown, and only when the trend says so.
inline bool al_trend_step(u64& lastFired, bool hotter, u64 now, u64 cooldownMs) {
    if (!hotter) return false;
    if (lastFired && now - lastFired < cooldownMs) return false;
    lastFired = now ? now : 1; return true;
}
// The CPU's temperature limit for alerts: just under its own maximum when full mode knows it, else 95 °C.
inline float al_cpu_limit(int tjMax) { return tjMax >= 60 && tjMax <= 115 ? (float)(tjMax - 1) : 95.0f; }

// The last few alerts, newest last (shown in Settings and on the phone dashboard).
enum { AL_LOG = 12 };
struct AlEntry { u64 timeMs; int kind; wchar_t title[48], text[160]; };
struct AlLog { AlEntry e[AL_LOG]; int n; };
inline void al_log_add(AlLog& L, u64 timeMs, int kind, const wchar_t* title, const wchar_t* text) {
    if (L.n == AL_LOG) { for (int i = 1; i < AL_LOG; i++) L.e[i - 1] = L.e[i]; L.n--; }
    AlEntry& e = L.e[L.n++];
    e.timeMs = timeMs; e.kind = kind; wcopy(e.title, 48, title); wcopy(e.text, 160, text);
}

// Milliseconds since 1970 (what browsers use) from Windows file time (100 ns since 1601).
inline u64 al_unix_ms(u64 fileTime) { return fileTime > 116444736000000000ull ? (fileTime - 116444736000000000ull) / 10000 : 0; }

// ntfy topic names and Discord webhook URLs
inline bool al_discord_url(const wchar_t* u) {
    return wstarts_ci(u, L"https://discord.com/api/webhooks/") || wstarts_ci(u, L"https://discordapp.com/api/webhooks/") ||
           wstarts_ci(u, L"https://ptb.discord.com/api/webhooks/") || wstarts_ci(u, L"https://canary.discord.com/api/webhooks/");
}
inline bool al_topic_ok(const char* t) {   // ntfy allows letters, digits, - and _, up to 64
    int n = 0;
    for (; t[n]; n++) { char c = t[n]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false; }
    return n >= 1 && n <= 64;
}

// ---- alerts_win.cpp: one background thread sends alerts to a phone and looks in the event log for crashes.
// ntfy: posted to https://ntfy.sh as JSON (the ntfy app subscribes to the topic). Discord: a webhook. Each
// message names the PC. Nothing else is sent, and nothing is sent unless one of them is set up.
enum { PT_NTFY, PT_DISCORD, PT_N };
enum { PS_IDLE, PS_SENDING, PS_OK, PS_FAILED };
struct PushResult { int state, http; wchar_t why[96]; u64 tick; };   // the last message to one service
// kind: AL_* or -1 for a test message
void alerts_push(const char* ntfyTopic, const wchar_t* discordUrl, int kind, const wchar_t* title, const wchar_t* text);
void alerts_push_result(int which, PushResult& r);
// The newest blue screen or unexpected restart in the last week: asks the worker, the answer comes later.
void alerts_crash_check();
// seq: bumps with each finished check. sec: seconds since 1601 (0: none); kind EV_BSOD or EV_UNEXPECTED.
bool alerts_crash_get(u64& seq, u64& sec, int& kind, wchar_t* detail, int cap);
void alerts_stop();
