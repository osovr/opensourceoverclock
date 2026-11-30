// Crash reporter. Runs inside the unhandled-exception filter, so it uses only static buffers (it may be
// running on an almost exhausted stack) and calls nothing that allocates from the heap.
#include "win.h"
#include "util.h"
#include "crash.h"

typedef void* (WINAPI *RtlLookupFunctionEntry_t)(u64 pc, u64* imageBase, void* history);
typedef void* (WINAPI *RtlVirtualUnwind_t)(DWORD type, u64 imageBase, u64 pc, void* fn, void* ctx, void** handlerData, u64* frame, void* ctxPointers);
typedef LONG (WINAPI *RtlGetVersionC_t)(RTL_OSVERSIONINFOW*);

enum { STEPS = 32, CTX_SIZE = 0x4D0 };
// x64 CONTEXT offsets
enum { C_EFLAGS = 0x44, C_RAX = 0x78, C_RCX = 0x80, C_RDX = 0x88, C_RBX = 0x90, C_RSP = 0x98, C_RBP = 0xA0, C_RSI = 0xA8,
       C_RDI = 0xB0, C_R8 = 0xB8, C_R9 = 0xC0, C_R10 = 0xC8, C_R11 = 0xD0, C_R12 = 0xD8, C_R13 = 0xE0, C_R14 = 0xE8,
       C_R15 = 0xF0, C_RIP = 0xF8 };

static struct {
    const wchar_t* version; CrashCleanup cleanup;
    RtlLookupFunctionEntry_t lookup; RtlVirtualUnwind_t unwind; RtlGetVersionC_t getVersion;
    const char* step[STEPS]; long long stepArg[STEPS]; u64 stepTick[STEPS]; int stepN;
    u64 startTick; volatile LONG busy;
} CR;

alignas(16) static unsigned char g_ctx[CTX_SIZE];
static char g_out[64 * 1024];
static int g_len;
static wchar_t g_path[MAX_PATH + 80], g_msg[MAX_PATH + 400];

// ---------------------------------------------------------------- tiny text output into g_out
static void o_s(const char* s) { while (*s && g_len < (int)sizeof g_out - 1) g_out[g_len++] = *s++; }
static void o_c(char c) { if (g_len < (int)sizeof g_out - 1) g_out[g_len++] = c; }
static void o_ws(const wchar_t* s, int n = -1) {
    if (n < 0) n = wlen(s);
    if (n <= 0) return;
    int room = (int)sizeof g_out - 1 - g_len; if (room <= 0) return;
    int w = WideCharToMultiByte(CP_UTF8, 0, s, n, g_out + g_len, room, 0, 0);
    if (w > 0) g_len += w;
}
static void o_u(u64 v) { char b[24]; int i = 0; do { b[i++] = (char)('0' + v % 10); v /= 10; } while (v); while (i) o_c(b[--i]); }
static void o_hex(u64 v, int digits) {
    static const char* const H = "0123456789ABCDEF";
    char b[16]; int i = 0; do { b[i++] = H[v & 15]; v >>= 4; } while (v || i < digits); while (i) o_c(b[--i]);
}
static void o_x(u64 v) { o_s("0x"); o_hex(v, 1); }
static void o_2(u32 v) { if (v < 10) o_c('0'); o_u(v); }
static void o_nl() { o_s("\r\n"); }

// ---------------------------------------------------------------- process introspection without imports
static u64 teb(u32 off) { u64 v; __asm__ volatile("movq %%gs:(%1), %0" : "=r"(v) : "r"((u64)off)); return v; }
static u64 rd64(const unsigned char* p, u32 off) { u64 v; mem_copy(&v, p + off, 8); return v; }
static void wr64(unsigned char* p, u32 off, u64 v) { mem_copy(p + off, &v, 8); }

struct Mod { u64 base; u32 size; const wchar_t* name; int nameLen; };
// Walks the loader's in-memory module list (PEB -> Ldr -> InMemoryOrderModuleList).
template <typename F> static void for_each_module(F f) {
    u64 peb = teb(0x60); if (!peb) return;
    u64 ldr = *(u64*)(peb + 0x18); if (!ldr) return;
    u64 head = ldr + 0x20, link = *(u64*)head;
    for (int guard = 0; link && link != head && guard < 512; guard++, link = *(u64*)link) {
        u64 e = link - 0x10;
        Mod m; m.base = *(u64*)(e + 0x30); m.size = *(u32*)(e + 0x40);
        m.nameLen = *(unsigned short*)(e + 0x58) / 2; m.name = *(const wchar_t**)(e + 0x60);
        if (!m.name) m.nameLen = 0;
        if (f(m)) return;
    }
}
static bool find_module(u64 addr, Mod& out) {
    bool found = false;
    for_each_module([&](const Mod& m) { if (addr >= m.base && addr < m.base + m.size) { out = m; found = true; return true; } return false; });
    return found;
}
static void o_addr(u64 a) {
    Mod m;
    o_s("0x"); o_hex(a, 16);
    if (find_module(a, m)) { o_s("  "); o_ws(m.name, m.nameLen); o_s("+0x"); o_hex(a - m.base, 1); }
}

static const char* exception_name(u32 code) {
    switch (code) {
    case 0xC0000005: return "access violation";
    case 0xC00000FD: return "stack overflow";
    case 0xC0000094: return "integer divide by zero";
    case 0xC0000095: return "integer overflow";
    case 0xC000001D: return "illegal instruction";
    case 0xC0000096: return "privileged instruction";
    case 0xC000008C: return "array bounds exceeded";
    case 0xC000008E: return "float divide by zero";
    case 0xC0000090: return "invalid float operation";
    case 0xC0000006: return "in-page error (file or disk read failed)";
    case 0xC0000409: return "fail fast / stack buffer overrun";
    case 0xC0000374: return "heap corruption";
    case 0x80000003: return "breakpoint";
    case 0x80000004: return "single step";
    default: return "unknown";
    }
}

static void build_report(EXCEPTION_POINTERS* ep) {
    const unsigned char* er = (const unsigned char*)((void**)ep)[0];      // EXCEPTION_RECORD*
    const unsigned char* cx = (const unsigned char*)((void**)ep)[1];      // CONTEXT*
    u32 code = 0, flags = 0, nparams = 0; u64 addr = 0, info0 = 0, info1 = 0;
    if (er) {
        mem_copy(&code, er, 4); mem_copy(&flags, er + 4, 4); addr = rd64(er, 16); mem_copy(&nparams, er + 24, 4);
        if (nparams > 0) info0 = rd64(er, 32);
        if (nparams > 1) info1 = rd64(er, 40);
    }
    if (cx) mem_copy(g_ctx, cx, CTX_SIZE); else mem_zero(g_ctx, CTX_SIZE);

    SYSTEMTIME st; GetLocalTime(&st);
    g_len = 0;
    o_s("OSOVR "); o_ws(CR.version); o_s(" - crash report"); o_nl();
    o_s("Time: "); o_u(st.wYear); o_c('-'); o_2(st.wMonth); o_c('-'); o_2(st.wDay); o_c(' ');
    o_2(st.wHour); o_c(':'); o_2(st.wMinute); o_c(':'); o_2(st.wSecond); o_s(" (local)"); o_nl();
    u64 self = (u64)GetModuleHandleW(0);
    if (self) { u32 lfanew = *(u32*)(self + 0x3C); o_s("App build stamp: "); o_hex(*(u32*)(self + lfanew + 8), 8); o_s("  (matches opensourceoverclock.map)"); o_nl(); }
    if (CR.getVersion) {
        RTL_OSVERSIONINFOW v; mem_zero(&v, sizeof v); v.dwOSVersionInfoSize = sizeof v;
        if (CR.getVersion(&v) == 0) { o_s("Windows: "); o_u(v.dwMajorVersion); o_c('.'); o_u(v.dwMinorVersion); o_c('.'); o_u(v.dwBuildNumber); o_nl(); }
    }
    o_s("Running for: "); o_u((GetTickCount64() - CR.startTick) / 1000); o_s(" s"); o_nl();
    o_s("Process / thread: "); o_u(teb(0x40)); o_s(" / "); o_u(teb(0x48)); o_nl(); o_nl();

    o_s("Exception: "); o_x(code); o_s(" ("); o_s(exception_name(code)); o_s(")");
    if (code == 0xC0000005 && nparams >= 2) { o_s(info0 == 0 ? ", reading " : info0 == 1 ? ", writing " : ", executing "); o_x(info1); }
    o_nl();
    o_s("Flags: "); o_x(flags); o_nl();
    o_s("At:   "); o_addr(addr); o_nl(); o_nl();

    static const struct { const char* n; u32 off; } regs[] = {
        {"RIP", C_RIP}, {"RSP", C_RSP}, {"RBP", C_RBP}, {"RAX", C_RAX}, {"RBX", C_RBX}, {"RCX", C_RCX}, {"RDX", C_RDX},
        {"RSI", C_RSI}, {"RDI", C_RDI}, {"R8 ", C_R8}, {"R9 ", C_R9}, {"R10", C_R10}, {"R11", C_R11}, {"R12", C_R12},
        {"R13", C_R13}, {"R14", C_R14}, {"R15", C_R15}};
    o_s("Registers:"); o_nl();
    for (unsigned i = 0; i < sizeof regs / sizeof regs[0]; i++) {
        o_s("  "); o_s(regs[i].n); o_s(" "); o_hex(rd64(g_ctx, regs[i].off), 16);
        if ((i % 3) == 2) o_nl();
    }
    u32 efl; mem_copy(&efl, g_ctx + C_EFLAGS, 4); o_s("  EFL "); o_hex(efl, 8); o_nl(); o_nl();

    u64 stackBase = teb(0x08), stackLimit = teb(0x10);
    u64 rsp0 = rd64(g_ctx, C_RSP);
    o_s("Call stack:"); o_nl();
    {
        u64 prevRsp = 0;
        for (int i = 0; i < 48; i++) {
            u64 pc = rd64(g_ctx, C_RIP), rsp = rd64(g_ctx, C_RSP);
            if (i > 0 && (pc == 0 || rsp <= prevRsp)) break;
            if (rsp < stackLimit || rsp >= stackBase) break;
            o_s("  "); if (i < 10) o_c(' '); o_u((u64)i); o_s("  "); o_addr(pc); o_nl();
            prevRsp = rsp;
            u64 imageBase = 0; void* fn = (CR.lookup && pc) ? CR.lookup(pc, &imageBase, 0) : 0;
            if (fn && CR.unwind) { void* hd = 0; u64 frame = 0; CR.unwind(0, imageBase, pc, fn, g_ctx, &hd, &frame, 0); }
            else {   // leaf function or no unwind data: the return address is on top of the stack
                if (rsp + 8 > stackBase) break;
                wr64(g_ctx, C_RIP, *(u64*)rsp); wr64(g_ctx, C_RSP, rsp + 8);
            }
        }
    }
    o_nl();

    o_s("Stack values that point into loaded modules (raw scan):"); o_nl();
    if (rsp0 >= stackLimit && rsp0 < stackBase) {
        int hits = 0;
        for (u64 p = rsp0 & ~7ull; p + 8 <= stackBase && p < rsp0 + 16384 && hits < 40; p += 8) {
            u64 v = *(u64*)p; Mod m;
            if (v > 0x10000 && find_module(v, m)) { o_s("  [rsp+0x"); o_hex(p - rsp0, 1); o_s("] "); o_addr(v); o_nl(); hits++; }
        }
    }
    o_nl();

    o_s("Recent steps (oldest first):"); o_nl();
    int n = CR.stepN < STEPS ? CR.stepN : STEPS;
    for (int k = 0; k < n; k++) {
        int i = (CR.stepN - n + k) % STEPS;
        u64 ms = CR.stepTick[i] - CR.startTick;
        o_s("  +"); o_u(ms / 1000); o_c('.'); o_u((ms % 1000) / 100); o_s(" s  "); o_s(CR.step[i]);
        if (CR.stepArg[i]) { o_s(" "); if (CR.stepArg[i] < 0) { o_c('-'); o_u((u64)(-CR.stepArg[i])); } else o_u((u64)CR.stepArg[i]); }
        o_nl();
    }
    o_nl();

    o_s("Loaded modules:"); o_nl();
    for_each_module([](const Mod& m) {
        o_s("  "); o_hex(m.base, 16); o_s("  "); o_hex(m.size, 8); o_s("  "); o_ws(m.name, m.nameLen); o_nl();
        return false;
    });
}

// Tries the CrashReport folder next to the exe first, then %LOCALAPPDATA%\osovr\CrashReport.
static HANDLE open_report_file() {
    SYSTEMTIME st; GetLocalTime(&st);
    for (int attempt = 0; attempt < 2; attempt++) {
        WB p(g_path, MAX_PATH + 80);
        if (attempt == 0) {
            wchar_t exe[MAX_PATH]; DWORD n = GetModuleFileNameW(0, exe, MAX_PATH);
            if (!n || n >= MAX_PATH) continue;
            while (n && exe[n - 1] != '\\') n--;
            exe[n] = 0; p.s(exe).s(L"CrashReport");
        } else {
            wchar_t dir[MAX_PATH]; dir[0] = 0;
            if (SHGetFolderPathW(0, CSIDL_LOCAL_APPDATA, 0, 0, dir) != 0) continue;
            p.s(dir).s(L"\\osovr"); CreateDirectoryW(g_path, 0); p.s(L"\\CrashReport");
        }
        CreateDirectoryW(g_path, 0);
        p.s(L"\\crash-").u(st.wYear);
        auto two = [&](u32 v) { if (v < 10) p.c('0'); p.u(v); };
        two(st.wMonth); two(st.wDay); p.c('-'); two(st.wHour); two(st.wMinute); two(st.wSecond); p.s(L".txt");
        HANDLE f = CreateFileW(g_path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
        if (f != INVALID_HANDLE_VALUE) return f;
    }
    g_path[0] = 0;
    return INVALID_HANDLE_VALUE;
}

static LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep) {
    if (__sync_val_compare_and_swap(&CR.busy, 0, 1) != 0) return EXCEPTION_EXECUTE_HANDLER;   // crashed while reporting
    u32 code = 0; if (ep && ((void**)ep)[0]) mem_copy(&code, ((void**)ep)[0], 4);
    build_report(ep);
    HANDLE f = open_report_file();
    if (f != INVALID_HANDLE_VALUE) { DWORD wr = 0; WriteFile(f, g_out, (DWORD)g_len, &wr, 0); CloseHandle(f); }
    if (CR.cleanup) CR.cleanup();
    if (code == 0xC00000FD) return EXCEPTION_EXECUTE_HANDLER;   // too little stack left for a dialog
    WB m(g_msg, MAX_PATH + 400);
    m.s(L"OSOVR ran into a problem and has to close.\r\n\r\n");
    if (g_path[0]) m.s(L"A crash report was saved here:\r\n").s(g_path).s(L"\r\n\r\n");
    else m.s(L"The crash report couldn't be saved.\r\n\r\n");
    m.s(L"GPU fans were handed back to the card and any untested GPU settings were undone.");
    if (g_path[0]) m.s(L"\r\n\r\nOpen the folder now?");
    int r = MessageBoxW(0, g_msg, L"OSOVR", (g_path[0] ? MB_YESNO : MB_OK) | MB_ICONERROR | MB_SETFOREGROUND);
    if (r == IDYES) {
        WB a(g_msg, MAX_PATH + 400); a.s(L"/select,\"").s(g_path).c('"');
        ShellExecuteW(0, L"open", L"explorer.exe", g_msg, 0, SW_SHOWNORMAL);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void crash_init(const wchar_t* appVersion, CrashCleanup cleanup) {
    CR.version = appVersion; CR.cleanup = cleanup; CR.startTick = GetTickCount64();
    HMODULE nt = GetModuleHandleW(L"ntdll.dll");
    if (nt) {
        CR.lookup = (RtlLookupFunctionEntry_t)GetProcAddress(nt, "RtlLookupFunctionEntry");
        CR.unwind = (RtlVirtualUnwind_t)GetProcAddress(nt, "RtlVirtualUnwind");
        CR.getVersion = (RtlGetVersionC_t)GetProcAddress(nt, "RtlGetVersion");
    }
    SetUnhandledExceptionFilter(crash_filter);
}

void crash_step(const char* what, long long arg) {
    int i = CR.stepN % STEPS;
    CR.step[i] = what; CR.stepArg[i] = arg; CR.stepTick[i] = GetTickCount64();
    CR.stepN++;
}
