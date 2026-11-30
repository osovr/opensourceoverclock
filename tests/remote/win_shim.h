// Win32 file, time and environment calls the server makes, on POSIX; and do-nothing versions of the other modules it
// links to (programs, audio, media, events, frame times). Wide names are cut down to ASCII, which is all the tests use.
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
static void w2a(const wchar_t* w, char* o, int cap) { int i = 0; for (; w[i] && i < cap - 1; i++) o[i] = w[i] == '\\' ? '/' : (char)w[i]; o[i] = 0; }
static void a2w(const char* a, wchar_t* o, int cap) { int i = 0; for (; a[i] && i < cap - 1; i++) o[i] = (wchar_t)(u8)a[i]; o[i] = 0; }
// handles are the file descriptor plus one, so that 0 can mean "failed" like the real INVALID/NULL checks expect
HANDLE WINAPI CreateFileW(LPCWSTR n, DWORD access, DWORD, LPVOID, DWORD disp, DWORD, HANDLE) {
    char p[600]; w2a(n, p, 600);
    int fl = (access & 0x40000000u) ? O_WRONLY : (access & 0x4u) ? (O_WRONLY | O_APPEND) : O_RDONLY;
    if (disp == 1) fl |= O_CREAT | O_EXCL; else if (disp == 2) fl |= O_CREAT | O_TRUNC; else if (disp == 4) fl |= O_CREAT;
    int fd = open(p, fl, 0644);
    return fd < 0 ? (HANDLE)(intptr_t)-1 : (HANDLE)(intptr_t)(fd + 1);
}
BOOL WINAPI WriteFile(HANDLE h, LPCVOID b, DWORD n, DWORD* w, LPVOID) { ssize_t k = write((int)(intptr_t)h - 1, b, n); if (w) *w = k < 0 ? 0 : (DWORD)k; return k >= 0; }
BOOL WINAPI ReadFile(HANDLE h, LPVOID b, DWORD n, DWORD* r, LPVOID) { ssize_t k = read((int)(intptr_t)h - 1, b, n); if (r) *r = k < 0 ? 0 : (DWORD)k; return k >= 0; }
BOOL WINAPI GetFileSizeEx(HANDLE h, LONGLONG* s) { struct stat st; if (fstat((int)(intptr_t)h - 1, &st)) return 0; *s = st.st_size; return 1; }
BOOL WINAPI MoveFileExW(LPCWSTR a, LPCWSTR b, DWORD) { char x[600], y[600]; w2a(a, x, 600); w2a(b, y, 600); return rename(x, y) == 0; }
BOOL WINAPI DeleteFileW(LPCWSTR n) { char p[600]; w2a(n, p, 600); return unlink(p) == 0; }
DWORD WINAPI GetFileAttributesW(LPCWSTR n) { char p[600]; w2a(n, p, 600); struct stat st; if (stat(p, &st)) return 0xFFFFFFFFu; return S_ISDIR(st.st_mode) ? 0x10 : 0x80; }
BOOL WINAPI GetDiskFreeSpaceExW(LPCWSTR, ULONGLONG* a, ULONGLONG* t, ULONGLONG* f) { if (a) *a = 50ull << 30; if (t) *t = 100ull << 30; if (f) *f = 50ull << 30; return 1; }
BOOL WINAPI SetHandleInformation(HANDLE, DWORD, DWORD) { return 1; }
void WINAPI GetSystemTimeAsFileTime(void* ft) { timespec t; clock_gettime(CLOCK_REALTIME, &t); u64 v = ((u64)t.tv_sec + 11644473600ull) * 10000000ull + t.tv_nsec / 100; memcpy(ft, &v, 8); }
void WINAPI GetLocalTime(SYSTEMTIME* s) { time_t t = time(0); tm g; gmtime_r(&t, &g); memset(s, 0, sizeof *s); s->wYear = (WORD)(g.tm_year + 1900); s->wMonth = (WORD)(g.tm_mon + 1); s->wDay = (WORD)g.tm_mday; s->wHour = (WORD)g.tm_hour; s->wMinute = (WORD)g.tm_min; s->wSecond = (WORD)g.tm_sec; }
DWORD WINAPI GetEnvironmentVariableW(LPCWSTR n, LPWSTR out, DWORD cap) {
    char k[64]; w2a(n, k, 64); const char* v = getenv(k); if (!v) return 0;
    int len = (int)strlen(v); if ((DWORD)len + 1 > cap) return (DWORD)len + 1; a2w(v, out, (int)cap); return (DWORD)len;
}
BOOL WINAPI GetComputerNameW(LPWSTR o, DWORD* n) { a2w("TEST-PC", o, (int)*n); *n = 7; return 1; }
bool proc_top(ProcList&, bool) { return false; }
int proc_act(int, u32, u64) { return 0; }
bool audio_state(AudioState&) { return false; }
bool audio_set(int, int) { return false; }
void media_want() {}
bool media_state(char*, int, u64&, char*, int) { return false; }
bool media_art(char*, int, const char*) { return false; }
bool media_command(int, long long) { return false; }
void media_stop() {}
bool events_json(OB&) { return false; }
bool fps_frametimes(float*, int, int*, unsigned long long*, float*) { return false; }
#include <dirent.h>
BOOL WINAPI CreateDirectoryW(LPCWSTR n, LPVOID) { char p[600]; w2a(n, p, 600); return mkdir(p, 0755) == 0; }
int WINAPI MultiByteToWideChar(UINT, DWORD, LPCSTR s, int n, LPWSTR o, int cap) {
    int len = n < 0 ? (int)strlen(s) + 1 : n; if (!o) return len; if (len > cap) return 0;
    for (int i = 0; i < len; i++) { if ((u8)s[i] >= 0x80) return 0; o[i] = (wchar_t)(u8)s[i]; } return len;
}
int WINAPI WideCharToMultiByte(UINT, DWORD, LPCWSTR s, int n, LPSTR o, int cap, LPCSTR, BOOL*) {
    int len = n < 0 ? 0 : n; if (n < 0) { while (s[len]) len++; len++; } if (!o) return len; if (len > cap) return 0;
    for (int i = 0; i < len; i++) o[i] = (char)s[i]; return len;
}
struct FindCtx { DIR* d; char dir[600]; };
static bool find_next(FindCtx* f, WIN32_FIND_DATAW* fd) {
    dirent* e = readdir(f->d); if (!e) return false;
    char full[1300]; snprintf(full, sizeof full, "%s/%s", f->dir, e->d_name); struct stat st; memset(fd, 0, sizeof *fd);
    if (stat(full, &st)) st.st_mode = 0, st.st_size = 0, st.st_mtime = 0;
    fd->dwFileAttributes = S_ISDIR(st.st_mode) ? 0x10 : 0x80; fd->nFileSizeLow = (DWORD)st.st_size; fd->nFileSizeHigh = (DWORD)((u64)st.st_size >> 32);
    u64 ft = ((u64)st.st_mtime + 11644473600ull) * 10000000ull; fd->ftLastWriteTime.lo = (DWORD)ft; fd->ftLastWriteTime.hi = (DWORD)(ft >> 32);
    a2w(e->d_name, fd->cFileName, 260); return true;
}
HANDLE WINAPI FindFirstFileW(LPCWSTR pat, WIN32_FIND_DATAW* fd) {
    char p[600]; w2a(pat, p, 600); int n = (int)strlen(p); if (n >= 2 && p[n - 1] == '*' && p[n - 2] == '/') p[n - 2] = 0;
    FindCtx* f = (FindCtx*)calloc(1, sizeof *f); f->d = opendir(p); strcpy(f->dir, p);
    if (!f->d || !find_next(f, fd)) { if (f->d) closedir(f->d); free(f); return (HANDLE)(intptr_t)-1; }
    return f;
}
BOOL WINAPI FindNextFileW(HANDLE h, WIN32_FIND_DATAW* fd) { return find_next((FindCtx*)h, fd); }
BOOL WINAPI FindClose(HANDLE h) { FindCtx* f = (FindCtx*)h; closedir(f->d); free(f); return 1; }
// The screen view: two made-up monitors, a picture that doesn't change (so the unchanged-picture answer can be tested)
#include "screen.h"
#include "jpegenc.h"
int screen_monitors(ScreenMon* o, int cap) { o[0] = {0, 0, 1920, 1080, true}; if (cap > 1) { o[1] = {1920, 0, 1280, 1024, false}; return 2; } return 1; }
int screen_grab(int mon, int maxW, int q, u32 prev, u8* out, int cap, ScreenFrame& f) {
    if (mon < 0 || mon > 1) mon = 0;
    int sw = mon ? 1280 : 1920, sh = mon ? 1024 : 1080, w = maxW < sw ? maxW : sw, h = sh * w / sw;
    static u8 px[2560 * 1600 * 3]; u32 hs = 2166136261u + (u32)mon;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { u8* p = px + ((usize)y * w + x) * 3; p[0] = (u8)(x * 255 / w); p[1] = (u8)(y * 255 / h); p[2] = (u8)(mon * 90 + ((x / 16 + y / 16) & 1) * 60); hs = (hs ^ p[0] ^ ((u32)p[1] << 8) ^ ((u32)p[2] << 16)) * 16777619u; }
    f.w = w; f.h = h; f.srcW = sw; f.srcH = sh; f.mon = mon; f.monN = 2; f.hash = hs;
    if (hs == prev && prev) return 0;
    int k = jpeg_encode(px, w, h, q, out, cap); return k > 0 ? k : -1;
}
void screen_release() {}
// The live view: a made-up 1920 x 1080 desktop where a window moves and a clock ticks every frame
#include "inputparse.h"
static u32* g_live; static int g_liveF;
int screen_grab_bgra(int mon, int maxW, u32, const u8** bgra, ScreenFrame& f) {
    (void)maxW; const int cw = 1920, ch = 1080, w = 1920, h = 1088;
    if (!g_live) g_live = (u32*)calloc((usize)w * h, 4);
    int fr = g_liveF++;
    for (int y = 0; y < ch; y++) for (int x = 0; x < cw; x++) g_live[(usize)y * w + x] = 0xFF000000u | ((u32)(40 + x / 24) << 16) | ((u32)(60 + y / 18) << 8) | (u32)(((x / 32 + y / 32) & 1) ? 150 : 120);
    for (int ty = 40; ty < 500; ty += 18) for (int tx = 40; tx < 900; tx += 10) for (int y = 0; y < 12; y++) for (int x = 0; x < 7; x++) if (((tx * 7 + ty * 3 + x * 5 + y * 11) % 7) < 2) g_live[(usize)(ty + y) * w + tx + x] = 0xFF101010u;
    int wx = 200 + (fr * 6) % 900, wy = 560;
    for (int y = wy; y < wy + 300; y++) for (int x = wx; x < wx + 600; x++) g_live[(usize)y * w + x] = (y < wy + 30) ? 0xFF2266DDu : 0xFFF2F2F2u;
    for (int y = 8; y < 24; y++) for (int x = 1800; x < 1900; x++) if (((x + fr) % 8) < 4) g_live[(usize)y * w + x] = 0xFFFFFF00u;
    f.w = w; f.h = h; f.cw = cw; f.ch = ch; f.srcW = cw; f.srcH = ch; f.mon = mon < 0 || mon > 1 ? 0 : mon; f.monN = 2; f.hash = (u32)fr + 1;
    *bgra = (const u8*)g_live; return 1;
}
void screen_live_release() {}
static char g_inLog[300]; static int g_inN;
int screen_input(int, const InEv* ev, int n) {   // remembers the events, for the test driver to read back
    for (int i = 0; i < n; i++) { char one[24]; snprintf(one, sizeof one, "%c%d,%d ", "?mduwhtkvx"[ev[i].t <= 9 ? ev[i].t : 0], ev[i].a, ev[i].b); if (strlen(g_inLog) + strlen(one) < sizeof g_inLog - 1) strcat(g_inLog, one); g_inN++; }
    return n;
}
void media_art_error(char* o, int cap) { if (cap > 0) o[0] = 0; }
void media_last_error(char* o, int cap) { if (cap > 0) o[0] = 0; }
