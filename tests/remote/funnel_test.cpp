// Runs funnel_win.cpp, the real Funnel worker, on Linux against tests/remote/fake_tailscale.py: process,
// pipe, event and thread calls are mapped onto POSIX here. Walks it through every state.
// Usage (from the source root): funnel_test <scratch-dir>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "../../src/funnel_win.cpp"
extern char** environ;

void* mem_alloc(usize n) { return calloc(1, n ? n : 1); }
void* mem_realloc(void* p, usize n) { return realloc(p, n); }
void mem_free(void* p) { free(p); }
void mem_zero(void* p, usize n) { memset(p, 0, n); }
void mem_copy(void* d, const void* s, usize n) { memcpy(d, s, n); }

// ---- handles: one tagged struct for events, threads, pipes, files, processes and jobs
enum { K_EVENT = 1, K_THREAD, K_FD, K_PROC, K_JOB };
struct Obj { int kind; pthread_mutex_t m; pthread_cond_t c; bool set; pthread_t th; DWORD (WINAPI* fn)(void*); int fd; pid_t pid; int status; bool done; };
static Obj* mk(int kind) { Obj* o = (Obj*)calloc(1, sizeof(Obj)); o->kind = kind; o->fd = -1; pthread_mutex_init(&o->m, 0); pthread_cond_init(&o->c, 0); return o; }
ULONGLONG WINAPI GetTickCount64(void) { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000 + t.tv_nsec / 1000000; }
static pthread_mutex_t g_srw = PTHREAD_MUTEX_INITIALIZER;
void WINAPI InitializeSRWLock(SRWLOCK*) {}
void WINAPI AcquireSRWLockExclusive(SRWLOCK*) { pthread_mutex_lock(&g_srw); }
void WINAPI ReleaseSRWLockExclusive(SRWLOCK*) { pthread_mutex_unlock(&g_srw); }
HANDLE WINAPI CreateEventW(LPVOID, BOOL, BOOL, LPCWSTR) { return mk(K_EVENT); }
BOOL WINAPI SetEvent(HANDLE h) { Obj* o = (Obj*)h; pthread_mutex_lock(&o->m); o->set = true; pthread_cond_signal(&o->c); pthread_mutex_unlock(&o->m); return 1; }
static void* thread_main(void* p) { ((Obj*)p)->fn(0); return 0; }
HANDLE WINAPI CreateThread(void*, SIZE_T, DWORD (WINAPI* fn)(void*), void*, DWORD, DWORD*) { Obj* o = mk(K_THREAD); o->fn = fn; pthread_create(&o->th, 0, thread_main, o); return o; }
BOOL WINAPI SetThreadPriority(HANDLE, int) { return 1; }
static bool proc_poll(Obj* o) { if (!o->done) { int st; if (waitpid(o->pid, &st, WNOHANG) == o->pid) { o->done = true; o->status = WIFEXITED(st) ? WEXITSTATUS(st) : 1; } } return o->done; }
DWORD WINAPI WaitForSingleObject(HANDLE h, DWORD ms) {
    Obj* o = (Obj*)h;
    if (o->kind == K_THREAD) { pthread_join(o->th, 0); return 0; }
    if (o->kind == K_PROC) { u64 t0 = GetTickCount64(); while (!proc_poll(o)) { if (GetTickCount64() - t0 >= ms) return 258; usleep(5000); } return 0; }
    pthread_mutex_lock(&o->m);
    timespec t; clock_gettime(CLOCK_REALTIME, &t);
    t.tv_sec += ms / 1000; t.tv_nsec += (long)(ms % 1000) * 1000000; if (t.tv_nsec >= 1000000000) { t.tv_sec++; t.tv_nsec -= 1000000000; }
    while (!o->set) if (pthread_cond_timedwait(&o->c, &o->m, &t) == ETIMEDOUT) break;
    bool was = o->set; o->set = false;
    pthread_mutex_unlock(&o->m);
    return was ? 0 : 258;
}
BOOL WINAPI CloseHandle(HANDLE h) { Obj* o = (Obj*)h; if (o && o->kind == K_FD && o->fd >= 0) { close(o->fd); o->fd = -1; } return 1; }
DWORD WINAPI GetLastError(void) { return 0; }
// ---- files, environment
static char g_pf[512];   // stands in for Program Files
static void narrow(const wchar_t* w, char* out, int cap) { int i = 0; for (; w[i] && i < cap - 1; i++) out[i] = w[i] == '\\' ? '/' : (char)w[i]; out[i] = 0; }
DWORD WINAPI GetEnvironmentVariableW(LPCWSTR name, LPWSTR out, DWORD cap) {
    char n[64]; narrow(name, n, 64);
    if (strcmp(n, "ProgramFiles")) return 0;
    int i = 0; for (; g_pf[i] && i < (int)cap - 1; i++) out[i] = (wchar_t)g_pf[i]; out[i] = 0; return (DWORD)i;
}
DWORD WINAPI GetFileAttributesW(LPCWSTR p) { char n[600]; narrow(p, n, 600); struct stat s; if (stat(n, &s)) return 0xFFFFFFFF; return S_ISDIR(s.st_mode) ? 0x10 : 0x80; }
HANDLE WINAPI CreateFileW(LPCWSTR, DWORD, DWORD, LPVOID, DWORD, DWORD, HANDLE) { Obj* o = mk(K_FD); o->fd = open("/dev/null", O_RDONLY); return o; }
BOOL WINAPI ReadFile(HANDLE h, LPVOID b, DWORD n, DWORD* got, LPVOID) { ssize_t k = read(((Obj*)h)->fd, b, n); *got = k > 0 ? (DWORD)k : 0; return k >= 0; }
// ---- pipes and processes
BOOL WINAPI CreatePipe(HANDLE* r, HANDLE* w, void*, DWORD) { int fd[2]; if (pipe(fd)) return 0; Obj* a = mk(K_FD); a->fd = fd[0]; Obj* b = mk(K_FD); b->fd = fd[1]; *r = a; *w = b; return 1; }
BOOL WINAPI SetHandleInformation(HANDLE h, DWORD, DWORD) { fcntl(((Obj*)h)->fd, F_SETFD, FD_CLOEXEC); return 1; }
BOOL WINAPI PeekNamedPipe(HANDLE h, LPVOID, DWORD, DWORD*, DWORD* avail, DWORD*) { int n = 0; if (ioctl(((Obj*)h)->fd, FIONREAD, &n)) return 0; *avail = (DWORD)n; return 1; }
static int g_spawned, g_alive;
BOOL WINAPI CreateProcessW(LPCWSTR, LPWSTR cmd, void*, void*, BOOL, DWORD, LPVOID, LPCWSTR, void* si_, void* pi_) {
    StartInfo* si = (StartInfo*)si_; ProcInfo* pi = (ProcInfo*)pi_;
    char c[700]; narrow(cmd, c, 700);
    char* p = c; if (*p == '"') { p = strchr(p + 1, '"'); if (!p) return 0; p++; }   // skip the exe: run the fake instead
    static char script[600]; snprintf(script, sizeof script, "%s/fake_tailscale.py", g_pf);
    char* argv[16]; int n = 0; argv[n++] = (char*)"python3"; argv[n++] = script;
    for (char* t = strtok(p, " "); t && n < 15; t = strtok(0, " ")) argv[n++] = t;
    argv[n] = 0;
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, ((Obj*)si->in)->fd, 0);
    posix_spawn_file_actions_adddup2(&fa, ((Obj*)si->out)->fd, 1);
    posix_spawn_file_actions_adddup2(&fa, ((Obj*)si->err)->fd, 2);
    pid_t pid;
    if (posix_spawnp(&pid, "python3", &fa, 0, argv, environ)) return 0;
    posix_spawn_file_actions_destroy(&fa);
    Obj* o = mk(K_PROC); o->pid = pid; pi->process = o; pi->thread = mk(K_EVENT);
    g_spawned++;
    return 1;
}
BOOL WINAPI GetExitCodeProcess(HANDLE h, DWORD* code) { Obj* o = (Obj*)h; proc_poll(o); *code = o->done ? (DWORD)o->status : 259; return 1; }
BOOL WINAPI TerminateProcess(HANDLE h, UINT) { Obj* o = (Obj*)h; kill(o->pid, SIGKILL); waitpid(o->pid, 0, 0); o->done = true; o->status = 1; return 1; }
DWORD WINAPI ResumeThread(HANDLE) { return 1; }
HANDLE WINAPI CreateJobObjectW(void*, LPCWSTR) { return mk(K_JOB); }
BOOL WINAPI SetInformationJobObject(HANDLE, int, void*, DWORD) { return 1; }
BOOL WINAPI AssignProcessToJobObject(HANDLE, HANDLE) { return 1; }

// ---- the test
static char g_state[600], g_log[600];
static int fails, checks;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("FAIL %s (line %d)\n", msg, __LINE__); } else printf("ok   %s\n", msg); } while (0)
static void state(const char* json) { char tmp[700]; snprintf(tmp, sizeof tmp, "%s.tmp", g_state); FILE* f = fopen(tmp, "w"); fputs(json, f); fclose(f); rename(tmp, g_state); }
static bool wait_for(int st, int ms) { u64 t0 = GetTickCount64(); FunnelStatus s; while (GetTickCount64() - t0 < (u64)ms) { funnel_status(s); if (s.state == st) return true; usleep(20000); } return false; }
static int log_count(const char* what) { FILE* f = fopen(g_log, "r"); if (!f) return 0; char l[300]; int n = 0; while (fgets(l, sizeof l, f)) if (strstr(l, what)) n++; fclose(f); return n; }
static void log_clear() { FILE* f = fopen(g_log, "w"); if (f) fclose(f); }
static bool serve_has(const char* what) { FILE* f = fopen(g_state, "r"); char b[4096]; size_t n = f ? fread(b, 1, sizeof b - 1, f) : 0; if (f) fclose(f); b[n] = 0; return strstr(b, what) != 0; }
static void narrow_w(const wchar_t* w, char* o, int cap) { int i = 0; for (; w[i] && i < cap - 1; i++) o[i] = (char)w[i]; o[i] = 0; }

int main(int argc, char** argv) {
    const char* dir = argc > 1 ? argv[1] : "/tmp/osovr_funnel";
    snprintf(g_pf, sizeof g_pf, "%s/pf", dir); mkdir(dir, 0755); mkdir(g_pf, 0755);
    char cmd[1200]; snprintf(cmd, sizeof cmd, "cp tests/remote/fake_tailscale.py %s/ && rm -rf %s/Tailscale", g_pf, g_pf); if (system(cmd)) return 2;
    snprintf(g_state, sizeof g_state, "%s/state.json", dir); snprintf(g_log, sizeof g_log, "%s/calls.log", dir);
    setenv("FAKE_TS_STATE", g_state, 1); setenv("FAKE_TS_LOG", g_log, 1);
    state("{\"backend\":\"NeedsLogin\",\"funnelEnabled\":false,\"serve\":{}}"); log_clear();
    FunnelStatus s; char b[300];

    funnel_set(true, 8770);
    CHECK(wait_for(FN_NO_TAILSCALE, 3000), "not installed: says so");
    snprintf(cmd, sizeof cmd, "mkdir -p %s/Tailscale && touch %s/Tailscale/tailscale.exe", g_pf, g_pf); if (system(cmd)) return 2;
    funnel_retry();
    CHECK(wait_for(FN_SIGNED_OUT, 5000), "signed out: says so");
    funnel_status(s); narrow_w(s.why, b, 300); CHECK(strstr(b, "sign in") != 0, "signed out: tells you to sign in");
    state("{\"backend\":\"Running\",\"funnelEnabled\":false,\"serve\":{}}");
    funnel_retry();
    CHECK(wait_for(FN_APPROVE, 8000), "first time: waits for approval");
    funnel_status(s); narrow_w(s.approve, b, 300);
    CHECK(!strcmp(b, "https://login.tailscale.com/f/funnel?node=nTEST123") && s.approveSeq == 1, "first time: gives the approval page");
    state("{\"backend\":\"Running\",\"funnelEnabled\":true,\"serve\":{}}");   // you click Approve in the browser
    CHECK(wait_for(FN_ON, 8000), "approved: on");
    funnel_status(s); narrow_w(s.url, b, 300);
    CHECK(!strcmp(b, "https://steve-laptop.tail9f3c2.ts.net/") && s.fresh, "on: the public link");
    CHECK(serve_has("127.0.0.1:8770") && serve_has("AllowFunnel"), "on: Tailscale proxies to OSOVR's port");
    log_clear();
    funnel_set(false, 8770);
    CHECK(wait_for(FN_OFF, 5000), "turned off");
    CHECK(log_count("funnel --https=443 off") == 1 && !serve_has("8770"), "off: Tailscale stops sharing");

    // already on (from before, or set up by hand): shown without running it again
    state("{\"backend\":\"Running\",\"funnelEnabled\":true,\"serve\":{\"TCP\":{\"443\":{\"HTTPS\":true}},\"Web\":{\"steve-laptop.tail9f3c2.ts.net:443\":{\"Handlers\":{\"/\":{\"Proxy\":\"http://127.0.0.1:8770\"}}}},\"AllowFunnel\":{\"steve-laptop.tail9f3c2.ts.net:443\":true}}}");
    log_clear();
    funnel_set(true, 8770);
    CHECK(wait_for(FN_ON, 5000), "already on: on");
    CHECK(log_count("--bg") == 0, "already on: not run again");
    funnel_set(false, 8770); CHECK(wait_for(FN_OFF, 5000), "off again");

    // something else on the https address: left alone
    state("{\"backend\":\"Running\",\"funnelEnabled\":true,\"serve\":{\"Web\":{\"steve-laptop.tail9f3c2.ts.net:443\":{\"Handlers\":{\"/\":{\"Proxy\":\"http://127.0.0.1:3000\"}}}},\"AllowFunnel\":{\"steve-laptop.tail9f3c2.ts.net:443\":true}}}");
    log_clear();
    funnel_set(true, 8770);
    CHECK(wait_for(FN_TAKEN, 5000), "taken: says so");
    funnel_status(s); narrow_w(s.why, b, 300); CHECK(strstr(b, "127.0.0.1:3000") != 0, "taken: names what's there");
    CHECK(log_count("--bg") == 0 && log_count("off") == 0 && serve_has("3000"), "taken: not touched");
    funnel_set(false, 8770); CHECK(wait_for(FN_OFF, 5000), "off after taken");
    CHECK(serve_has("3000"), "taken: still there after OSOVR turns its sharing off");

    // OSOVR's server moved to another port: the old sharing goes, the new one comes
    state("{\"backend\":\"Running\",\"funnelEnabled\":true,\"serve\":{\"Web\":{\"steve-laptop.tail9f3c2.ts.net:443\":{\"Handlers\":{\"/\":{\"Proxy\":\"https+insecure://127.0.0.1:8771\"}}}},\"AllowFunnel\":{\"steve-laptop.tail9f3c2.ts.net:443\":true}}}");
    log_clear();
    funnel_set(true, 8770);
    CHECK(wait_for(FN_ON, 8000), "port moved: on");
    CHECK(log_count("off") == 1 && log_count("--bg https+insecure://127.0.0.1:8770") == 1 && serve_has("127.0.0.1:8770") && !serve_has("8771"), "port moved: re-pointed");

    // closing OSOVR turns off what it turned on
    funnel_set(false, 8770); CHECK(wait_for(FN_OFF, 5000), "off before failures");
    // a failure is shown with Tailscale's words, and Try again tries again
    state("{\"backend\":\"Running\",\"funnelEnabled\":true,\"serve\":{},\"fail\":\"Funnel not available; \\\"funnel\\\" node attribute not set\"}");
    log_clear();
    funnel_set(true, 8770);
    CHECK(wait_for(FN_FAILED, 5000), "failure: says so");
    funnel_status(s); narrow_w(s.why, b, 300); CHECK(strstr(b, "node attribute not set") != 0, "failure: Tailscale's words");
    state("{\"backend\":\"Running\",\"funnelEnabled\":true,\"serve\":{}}");
    usleep(300000); int before = log_count("--bg");
    funnel_retry();
    CHECK(wait_for(FN_ON, 8000) && log_count("--bg") == before + 1, "try again: on");

    // changing your mind while it waits for approval ends the waiting command
    funnel_set(false, 8770); CHECK(wait_for(FN_OFF, 5000), "off before cancel");
    state("{\"backend\":\"Running\",\"funnelEnabled\":false,\"serve\":{}}");
    funnel_set(true, 8770);
    CHECK(wait_for(FN_APPROVE, 8000), "waiting for approval again");
    funnel_set(false, 8770);
    CHECK(wait_for(FN_OFF, 3000), "cancelled while waiting: off");
    usleep(300000);
    snprintf(cmd, sizeof cmd, "pgrep -af '[f]ake_tailscale.py funnel --bg'"); CHECK(system(cmd) != 0, "cancelled: the waiting command ended");

    // Tailscale's service not running
    state("{\"backend\":\"Running\",\"daemon_down\":true,\"serve\":{}}");
    funnel_set(true, 8770);
    CHECK(wait_for(FN_SIGNED_OUT, 5000), "service down: says so");
    funnel_status(s); narrow_w(s.why, b, 300); CHECK(strstr(b, "service isn't running") != 0, "service down: says how to start it");

    // closing OSOVR
    state("{\"backend\":\"Running\",\"funnelEnabled\":true,\"serve\":{}}");
    funnel_retry();
    CHECK(wait_for(FN_ON, 8000), "on before closing");
    funnel_shutdown();
    CHECK(!serve_has("8770"), "closing OSOVR: sharing turned off");
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
