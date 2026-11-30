// Alerts' slow parts on one background thread: sending to ntfy and Discord over HTTPS (WinHTTP, loaded the
// first time something is sent) and the event log check for crashes (health_win.cpp). The rules themselves
// run on the UI thread (app.cpp, with alerts.h).
#include "win.h"
#include "alerts.h"
#include "health.h"
#include "rparse.h"

template <class F> static F fn(HMODULE m, const char* name) { return m ? (F)GetProcAddress(m, name) : (F)0; }
static HMODULE sysdll(const wchar_t* n) { return LoadLibraryExW(n, 0, LOAD_LIBRARY_SEARCH_SYSTEM32); }

// ---------------------------------------------------------------- WinHTTP
typedef void* HINTERNET;
typedef HINTERNET (WINAPI *WhOpen_t)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef BOOL (WINAPI *WhTimeouts_t)(HINTERNET, int, int, int, int);
typedef HINTERNET (WINAPI *WhConnect_t)(HINTERNET, LPCWSTR, WORD, DWORD);
typedef HINTERNET (WINAPI *WhRequest_t)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR*, DWORD);
typedef BOOL (WINAPI *WhSend_t)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
typedef BOOL (WINAPI *WhReceive_t)(HINTERNET, LPVOID);
typedef BOOL (WINAPI *WhQuery_t)(HINTERNET, DWORD, LPCWSTR, LPVOID, DWORD*, DWORD*);
typedef BOOL (WINAPI *WhClose_t)(HINTERNET);
static struct {
    bool tried, ok; WhOpen_t open; WhTimeouts_t timeouts; WhConnect_t connect; WhRequest_t request; WhSend_t send;
    WhReceive_t receive; WhQuery_t query; WhClose_t close; HINTERNET session;
} H;
static bool wh_load() {
    if (H.tried) return H.ok;
    H.tried = true;
    HMODULE m = sysdll(L"winhttp.dll");
    H.open = fn<WhOpen_t>(m, "WinHttpOpen"); H.timeouts = fn<WhTimeouts_t>(m, "WinHttpSetTimeouts");
    H.connect = fn<WhConnect_t>(m, "WinHttpConnect"); H.request = fn<WhRequest_t>(m, "WinHttpOpenRequest");
    H.send = fn<WhSend_t>(m, "WinHttpSendRequest"); H.receive = fn<WhReceive_t>(m, "WinHttpReceiveResponse");
    H.query = fn<WhQuery_t>(m, "WinHttpQueryHeaders"); H.close = fn<WhClose_t>(m, "WinHttpCloseHandle");
    H.ok = H.open && H.timeouts && H.connect && H.request && H.send && H.receive && H.query && H.close;
    if (!H.ok) return false;
    // Windows' proxy settings, found automatically (Windows 8.1 and later), else the configured one
    H.session = H.open(L"OSOVR", 4 /* WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY */, 0, 0, 0);
    if (!H.session) H.session = H.open(L"OSOVR", 0 /* WINHTTP_ACCESS_TYPE_DEFAULT_PROXY */, 0, 0, 0);
    if (H.session) H.timeouts(H.session, 10000, 10000, 10000, 15000);
    H.ok = H.session != 0;
    return H.ok;
}
// POSTs a JSON body over HTTPS. Returns the HTTP status, or 0 with a reason when it never got one.
static int https_post(const wchar_t* host, const wchar_t* path, const char* body, int n, wchar_t* why, int cap) {
    WB w(why, cap);
    if (!wh_load()) { w.s(L"Windows' HTTP functions (winhttp.dll) didn't load."); return 0; }
    HINTERNET c = H.connect(H.session, host, 443, 0);
    if (!c) { w.s(L"Couldn't reach ").s(host).s(L" (error ").u(GetLastError()).s(L")."); return 0; }
    HINTERNET r = H.request(c, L"POST", path, 0, 0, 0, 0x00800000 /* WINHTTP_FLAG_SECURE */);
    int status = 0;
    if (r) {
        static const wchar_t hdr[] = L"Content-Type: application/json; charset=utf-8\r\n";
        if (H.send(r, hdr, (DWORD)-1, (LPVOID)body, (DWORD)n, (DWORD)n, 0) && H.receive(r, 0)) {
            DWORD code = 0, len = sizeof code;
            if (H.query(r, 19 | 0x20000000 /* WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER */, 0, &code, &len, 0)) status = (int)code;
        }
        if (!status) {
            DWORD e = GetLastError();
            if (e == 12002) w.s(L"No answer from ").s(host).s(L" (timed out).");
            else if (e == 12007) w.s(L"Couldn't find ").s(host).s(L". Is this PC online?");
            else if (e == 12029 || e == 12030) w.s(L"Couldn't connect to ").s(host).s(L".");
            else if (e >= 12037 && e <= 12045) w.s(L"The secure connection to ").s(host).s(L" failed (error ").u(e).s(L").");
            else w.s(L"Sending failed (error ").u(e).s(L").");
        }
        H.close(r);
    } else w.s(L"Couldn't start the request (error ").u(GetLastError()).s(L").");
    H.close(c);
    return status;
}

// ---------------------------------------------------------------- queue and results
enum { QN = 8 };
struct Msg { char topic[72]; wchar_t discord[256]; int kind; wchar_t title[64], text[520]; };
static struct {
    SRWLOCK lock; HANDLE thread, wake; volatile LONG stop; bool started;
    Msg q[QN]; int qn;
    PushResult res[PT_N];
    volatile LONG crashWanted; u64 crashSeq, crashSec; int crashKind; wchar_t crashDetail[96];
} A;

static void ntfy_send(const Msg& m, PushResult& out) {
    static const char* const tag[AL_N] = {"thermometer", "thermometer", "rotating_light", "warning", "floppy_disk", "chart_with_upwards_trend", "floppy_disk", "hourglass"};
    static char body[3072]; OB b(body, sizeof body);
    b.s("{\"topic\":\"").s(m.topic).s("\",\"title\":").js(m.title).s(",\"message\":").js(m.text);
    b.s(",\"priority\":").u(m.kind < 0 ? 3 : 4).s(",\"tags\":[\"").s(m.kind >= 0 && m.kind < AL_N ? tag[m.kind] : "white_check_mark").s("\"]}");
    out.http = https_post(L"ntfy.sh", L"/", body, b.n, out.why, 96);
    out.state = out.http >= 200 && out.http < 300 ? PS_OK : PS_FAILED;
    if (out.state == PS_FAILED && out.http) {
        WB w(out.why, 96); w.s(L"ntfy.sh answered ").u((u64)out.http);
        if (out.http == 429) w.s(L" (too many messages; try again later)");
        w.c('.');
    }
}
static void discord_send(const Msg& m, PushResult& out) {
    // https://discord.com/api/webhooks/... -> host and path
    const wchar_t* u = m.discord + 8;
    wchar_t host[64]; int k = 0;
    while (u[k] && u[k] != '/' && k < 63) { host[k] = u[k]; k++; }
    host[k] = 0;
    static const u32 colour[AL_N] = {0xFF8A2A, 0xFF8A2A, 0xFF3F5C, 0xFFD23F, 0xFFD23F, 0xFF8A2A, 0xFFD23F, 0xFFD23F};
    static char body[3072]; OB b(body, sizeof body);
    b.s("{\"username\":\"OSOVR\",\"allowed_mentions\":{\"parse\":[]},\"embeds\":[{\"title\":").js(m.title).s(",\"description\":").js(m.text);
    b.s(",\"color\":").u(m.kind >= 0 && m.kind < AL_N ? colour[m.kind] : 0x46D39A).s("}]}");
    out.http = https_post(host, u + k, body, b.n, out.why, 96);
    out.state = out.http >= 200 && out.http < 300 ? PS_OK : PS_FAILED;
    if (out.state == PS_FAILED && out.http) {
        WB w(out.why, 96); w.s(L"Discord answered ").u((u64)out.http);
        if (out.http == 401 || out.http == 404) w.s(L": the webhook was deleted or the link is wrong");
        else if (out.http == 429) w.s(L" (too many messages; try again later)");
        w.c('.');
    }
}

static DWORD WINAPI worker(void*) {
    while (!A.stop) {
        if (__atomic_exchange_n(&A.crashWanted, 0, __ATOMIC_ACQ_REL)) {
            u64 sec = 0; int kind = 0; wchar_t d[96];
            bool ok = health_newest_crash(7, sec, kind, d, 96);
            AcquireSRWLockExclusive(&A.lock);
            if (ok) { A.crashSec = sec; A.crashKind = kind; wcopy(A.crashDetail, 96, d); A.crashSeq++; }
            ReleaseSRWLockExclusive(&A.lock);
        }
        Msg m; bool have = false;
        AcquireSRWLockExclusive(&A.lock);
        if (A.qn) { m = A.q[0]; for (int i = 1; i < A.qn; i++) A.q[i - 1] = A.q[i]; A.qn--; have = true; }
        ReleaseSRWLockExclusive(&A.lock);
        if (!have) { WaitForSingleObject(A.wake, 60000); continue; }
        for (int t = 0; t < PT_N && !A.stop; t++) {
            bool on = t == PT_NTFY ? m.topic[0] != 0 : m.discord[0] != 0;
            if (!on) continue;
            AcquireSRWLockExclusive(&A.lock); A.res[t].state = PS_SENDING; ReleaseSRWLockExclusive(&A.lock);
            PushResult r; mem_zero(&r, sizeof r);
            if (t == PT_NTFY) ntfy_send(m, r); else discord_send(m, r);
            r.tick = GetTickCount64();
            AcquireSRWLockExclusive(&A.lock); A.res[t] = r; ReleaseSRWLockExclusive(&A.lock);
        }
    }
    if (H.session) { H.close(H.session); H.session = 0; }
    return 0;
}
static bool start() {
    if (A.started) return A.thread != 0;
    A.started = true;
    InitializeSRWLock(&A.lock);
    A.wake = CreateEventW(0, FALSE, FALSE, 0);
    DWORD id = 0;
    A.thread = A.wake ? CreateThread(0, 0, worker, 0, 0, &id) : 0;
    if (A.thread) SetThreadPriority(A.thread, THREAD_PRIORITY_BELOW_NORMAL);
    return A.thread != 0;
}

void alerts_push(const char* ntfyTopic, const wchar_t* discordUrl, int kind, const wchar_t* title, const wchar_t* text) {
    bool nt = ntfyTopic && al_topic_ok(ntfyTopic), dc = discordUrl && al_discord_url(discordUrl);
    if ((!nt && !dc) || !start()) return;
    AcquireSRWLockExclusive(&A.lock);
    if (A.qn == QN) { for (int i = 1; i < QN; i++) A.q[i - 1] = A.q[i]; A.qn--; }   // drop the oldest
    Msg& m = A.q[A.qn++]; mem_zero(&m, sizeof m);
    if (nt) { int k = 0; for (; ntfyTopic[k] && k < 71; k++) m.topic[k] = ntfyTopic[k]; m.topic[k] = 0; }
    if (dc) wcopy(m.discord, 256, discordUrl);
    m.kind = kind; wcopy(m.title, 64, title); wcopy(m.text, 520, text);
    if (nt) A.res[PT_NTFY].state = PS_SENDING;
    if (dc) A.res[PT_DISCORD].state = PS_SENDING;
    ReleaseSRWLockExclusive(&A.lock);
    SetEvent(A.wake);
}
void alerts_push_result(int which, PushResult& r) {
    if (!A.started || which < 0 || which >= PT_N) { mem_zero(&r, sizeof r); return; }
    AcquireSRWLockExclusive(&A.lock); r = A.res[which]; ReleaseSRWLockExclusive(&A.lock);
}
void alerts_crash_check() {
    if (!start()) return;
    __atomic_store_n(&A.crashWanted, 1, __ATOMIC_RELEASE);
    SetEvent(A.wake);
}
bool alerts_crash_get(u64& seq, u64& sec, int& kind, wchar_t* detail, int cap) {
    if (!A.started) return false;
    AcquireSRWLockExclusive(&A.lock);
    bool newer = A.crashSeq != seq;
    if (newer) { seq = A.crashSeq; sec = A.crashSec; kind = A.crashKind; wcopy(detail, cap, A.crashDetail); }
    ReleaseSRWLockExclusive(&A.lock);
    return newer;
}
void alerts_stop() {
    if (!A.started || !A.thread) return;
    A.stop = 1; SetEvent(A.wake);
    WaitForSingleObject(A.thread, 3000);   // a message still sending is given up on
    CloseHandle(A.thread); A.thread = 0;
}
