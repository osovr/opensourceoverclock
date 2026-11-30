// The fan guardian: see fanguard.h.
#include "win.h"
#include "util.h"
#include "fanguard.h"

// 32 bytes in a named section both copies map. gbeat and gpid are the guardian's: it ticks gbeat once a second, so the parent can tell it
// is alive without holding a handle to it (the guardian is started through a short-lived helper, so it is nobody's child).
struct FgShared { u32 magic, beat, flags, restored, gbeat, gpid, spare[2]; };
static const u32 FG_MAGIC = 0x46474432;   // "FGD2"
typedef HANDLE (WINAPI *CreateMap_t)(HANDLE, LPVOID, DWORD, DWORD, DWORD, LPCWSTR);
typedef HANDLE (WINAPI *OpenMap_t)(DWORD, BOOL, LPCWSTR);
typedef LPVOID (WINAPI *MapView_t)(HANDLE, DWORD, DWORD, DWORD, usize);
struct SecInfo_ { DWORD cb; LPWSTR reserved, desktop, title; DWORD x, y, w, h, xChars, yChars, fill, flags; WORD show, reserved2; BYTE* reserved3; HANDLE in, out, err; };
struct ProcInfoFg_ { HANDLE process, thread; DWORD pid, tid; };
struct FileAttr_ { DWORD attrs; DWORD ct[2], at[2], wt[2]; DWORD hi, lo; };
static_assert(sizeof(SecInfo_) == 104, "STARTUPINFOW");

static void fg_name(wchar_t* out, int cap, DWORD pid) { WB w(out, cap); w.s(L"Local\\osovrFanGuard").u((u64)pid); }
static HMODULE k32() { return GetModuleHandleW(L"kernel32.dll"); }

static HANDLE g_map; static FgShared* g_sh; static ULONGLONG g_spawnAt;

static bool fg_open_parent(DWORD pid) {
    CreateMap_t cm = (CreateMap_t)GetProcAddress(k32(), "CreateFileMappingW"); MapView_t mv = (MapView_t)GetProcAddress(k32(), "MapViewOfFile");
    if (!cm || !mv) return false;
    wchar_t name[64]; fg_name(name, 64, pid);
    g_map = cm(INVALID_HANDLE_VALUE, 0, 0x04 /* PAGE_READWRITE */, 0, sizeof(FgShared), name);
    if (!g_map) return false;
    g_sh = (FgShared*)mv(g_map, 0xF001F /* FILE_MAP_ALL_ACCESS */, 0, 0, sizeof(FgShared));
    if (!g_sh) { CloseHandle(g_map); g_map = 0; return false; }
    g_sh->magic = FG_MAGIC; g_sh->flags = 0; g_sh->beat = (u32)GetTickCount64(); g_sh->restored = 0; g_sh->gbeat = 0; g_sh->gpid = 0;
    return true;
}
static bool fg_attr(const wchar_t* p, FileAttr_& a) {
    typedef BOOL (WINAPI *Get_t)(LPCWSTR, int, LPVOID);
    Get_t g = (Get_t)GetProcAddress(k32(), "GetFileAttributesExW"); if (!g) return false;
    return g(p, 0 /* GetFileExInfoStandard */, &a) != 0;
}
// The guardian runs from its own copy of the program, kept in ProgramData (made by this elevated copy, so ordinary users can read and run
// it but not change it), under a different name. Killing "opensourceoverclock.exe", or ending OSOVR's task in Task Manager, then doesn't take the
// guardian with it. Falls back to the program itself when the copy can't be made.
static bool fg_guard_copy(const wchar_t* exe, wchar_t* out, int cap) {
    wchar_t dir[260]; DWORD n = GetEnvironmentVariableW(L"ProgramData", dir, 200); if (!n || n > 200) return false;
    WB d(out, cap); d.s(dir).s(L"\\osovr"); CreateDirectoryW(out, 0);
    d.s(L"\\opensourceoverclock-fanguard.exe");
    FileAttr_ a, b;
    if (!fg_attr(exe, a)) return false;
    if (fg_attr(out, b) && a.lo == b.lo && a.hi == b.hi && a.wt[0] == b.wt[0] && a.wt[1] == b.wt[1]) return true;   // already the same file
    typedef BOOL (WINAPI *Copy_t)(LPCWSTR, LPCWSTR, BOOL);
    Copy_t cp = (Copy_t)GetProcAddress(k32(), "CopyFileW");
    if (!cp || !cp(exe, out, FALSE)) return false;
    return fg_attr(out, b) && a.lo == b.lo && a.hi == b.hi;
}
static bool fg_run(const wchar_t* exe, const wchar_t* args, bool breakaway) {
    wchar_t cmd[MAX_PATH * 2 + 64]; WB c(cmd, MAX_PATH * 2 + 64); c.c('"').s(exe).s(L"\" ").s(args);
    SecInfo_ si; mem_zero(&si, sizeof si); si.cb = sizeof si; si.flags = 0x1; si.show = SW_HIDE;
    ProcInfoFg_ pi; mem_zero(&pi, sizeof pi);
    DWORD fl = 0x08000000 /* CREATE_NO_WINDOW */ | (breakaway ? 0x01000000 /* CREATE_BREAKAWAY_FROM_JOB */ : 0);
    if (!CreateProcessW(exe, cmd, 0, 0, FALSE, fl, 0, 0, &si, &pi)) return false;
    CloseHandle(pi.thread); CloseHandle(pi.process);
    return true;
}
static void fg_spawn(const wchar_t* exe, unsigned flags) {
    g_spawnAt = GetTickCount64();
    wchar_t guard[MAX_PATH + 40], args[MAX_PATH + 96]; WB a(args, MAX_PATH + 96); a.s(L"--fanguard-hop ").u((u64)GetCurrentProcessId()).c(' ').u((u64)flags).s(L" \"").s(exe).c('"');
    const wchar_t* run = fg_guard_copy(exe, guard, MAX_PATH + 40) ? guard : exe;
    if (!fg_run(run, args, true) && !fg_run(run, args, false) && run != exe) fg_run(exe, args, false);
}
static bool fg_guardian_alive() { return g_sh && g_sh->gpid && (u32)GetTickCount64() - g_sh->gbeat < 5000; }
void fg_parent_update(const wchar_t* exe, unsigned flags) {
    if (!flags && !g_sh) return;
    if (!g_sh && !fg_open_parent(GetCurrentProcessId())) return;
    g_sh->flags = flags; g_sh->beat = (u32)GetTickCount64();
    if (flags && !fg_guardian_alive() && (!g_spawnAt || GetTickCount64() - g_spawnAt > 10000)) fg_spawn(exe, flags);   // never started, or someone ended it: start it again
}
unsigned fg_parent_restored() { return g_sh ? g_sh->restored : 0; }
void fg_parent_close() { if (g_sh) g_sh->flags = 0; }

static unsigned fg_num(const wchar_t*& p) {
    while (*p == ' ') p++;
    unsigned v = 0; while (*p >= '0' && *p <= '9') v = v * 10 + (unsigned)(*p++ - '0');
    return v;
}
int fg_hop_main() {   // "--fanguard-hop <pid> <flags>": start the guardian so that it is nobody's child, then end
    const wchar_t* c = GetCommandLineW(); const wchar_t* at = c ? wfind_ci(c, L"--fanguard-hop ") : 0; if (!at) return 1;
    at += 15; unsigned pid = fg_num(at), flags = fg_num(at); if (!pid) return 1;
    wchar_t exe[MAX_PATH]; if (!GetModuleFileNameW(0, exe, MAX_PATH)) return 1;
    wchar_t origin[MAX_PATH]; origin[0] = 0; { const wchar_t* q = at; while (*q == ' ') q++; if (*q == '"') { q++; int k = 0; while (*q && *q != '"' && k < MAX_PATH - 1) origin[k++] = *q++; origin[k] = 0; } }
    wchar_t args[MAX_PATH + 96]; WB a(args, MAX_PATH + 96); a.s(L"--fanguard ").u((u64)pid).c(' ').u((u64)flags); if (origin[0]) a.s(L" \"").s(origin).c('"');
    return fg_run(exe, args, true) || fg_run(exe, args, false) ? 0 : 1;
}

static void fg_give_back(FanGuardRestore restore, unsigned flags, bool parentGone) {
    // handing back is safe to repeat; when the parent is gone, a busy hardware driver gets two more tries
    for (int k = 0; k < (parentGone ? 3 : 1); k++) { restore(flags); if (k < 2 && parentGone) Sleep(3000); }
}
bool fg_origin(wchar_t* out, int cap) {   // the path of the program that started the guardian, from the command line: "--fanguard <pid> <flags> \"path\""
    const wchar_t* c = GetCommandLineW(); const wchar_t* at = c ? wfind_ci(c, L"--fanguard ") : 0; if (!at) return false;
    at += 11; fg_num(at); fg_num(at); while (*at == ' ') at++;
    if (*at != '"') return false;
    at++; int k = 0; while (*at && *at != '"' && k < cap - 1) out[k++] = *at++;
    out[k] = 0; return k > 0;
}
int fg_child_main(unsigned parentPid, FanGuardRestore restore, unsigned hint) {
    OpenMap_t om = (OpenMap_t)GetProcAddress(k32(), "OpenFileMappingW"); MapView_t mv = (MapView_t)GetProcAddress(k32(), "MapViewOfFile");
    if (!om || !mv) return 1;
    wchar_t name[64]; fg_name(name, 64, parentPid);
    HANDLE m = om(0xF001F, FALSE, name);
    if (!m) { if (hint) fg_give_back(restore, hint, true); return 0; }   // the parent is already gone, and its map with it: use what it had in manual when we were started
    FgShared* sh = (FgShared*)mv(m, 0xF001F, 0, 0, sizeof(FgShared)); if (!sh || sh->magic != FG_MAGIC) return 1;
    if (sh->gpid && sh->gpid != GetCurrentProcessId() && (u32)GetTickCount64() - sh->gbeat < 5000) return 0;   // another guardian is already on it
    sh->gpid = GetCurrentProcessId(); sh->gbeat = (u32)GetTickCount64();
    HANDLE p = OpenProcess(0x00100000 /* SYNCHRONIZE */ | 0x1000 /* PROCESS_QUERY_LIMITED_INFORMATION */, FALSE, parentPid);
    if (!p) { unsigned f = sh->flags ? sh->flags : hint; if (f) fg_give_back(restore, f, true); sh->gpid = 0; return 0; }   // it is already gone
    int idle = 0; ULONGLONG last = GetTickCount64();
    for (;;) {
        DWORD r = WaitForSingleObject(p, 1000);
        ULONGLONG now = GetTickCount64(); sh->gbeat = (u32)now;
        u32 flags = sh->flags;
        if (r == 0 /* WAIT_OBJECT_0 */) { unsigned f = flags ? flags : hint; if (f) fg_give_back(restore, f, true); sh->gpid = 0; return 0; }   // killed or crashed with fans in manual
        bool slept = now - last > 10000;   // the whole PC slept: the parent has not had a turn yet, so its heartbeat says nothing
        last = now;
        if (!slept && flags && (u32)now - sh->beat > 45000) {   // frozen: alive but not ticking
            fg_give_back(restore, flags, false); sh->flags = 0; sh->restored++; idle = 0; continue;
        }
        if (!flags) { if (++idle >= 3) { sh->gpid = 0; return 0; } } else idle = 0;
    }
}
