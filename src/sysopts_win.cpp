// Start-with-Windows (per-user Run key) and the notification-area icon.
#include "win.h"
#include "util.h"
#include "sysopts.h"

#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"
#define RUN_VALUE L"OSOVR"
#define TRAY_ID 1

bool autostart_get() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_QUERY_VALUE, &k) != 0) return false;
    DWORD type = 0, bytes = 0;
    LONG r = RegQueryValueExW(k, RUN_VALUE, 0, &type, 0, &bytes);
    RegCloseKey(k);
    return r == 0 && type == REG_SZ;
}

bool autostart_set(const wchar_t* exePath, bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) != 0) return false;
    LONG r;
    if (on) {
        wchar_t cmd[MAX_PATH + 4];
        WB w(cmd, MAX_PATH + 4); w.c('"').s(exePath).c('"');
        r = RegSetValueExW(k, RUN_VALUE, 0, REG_SZ, (const BYTE*)cmd, (DWORD)((wlen(cmd) + 1) * 2));
    } else {
        r = RegDeleteValueW(k, RUN_VALUE);
        if (r == 2) r = 0;   // ERROR_FILE_NOT_FOUND: already off
    }
    RegCloseKey(k);
    return r == 0;
}

// ---- elevated sign-in task (Task Scheduler)
#define SEE_MASK_NOCLOSEPROCESS_ 0x40
static void xml_text(WB& w, const wchar_t* s) {   // escapes &, < and > for the task XML
    for (; *s; s++) {
        if (*s == '&') w.s(L"&amp;"); else if (*s == '<') w.s(L"&lt;"); else if (*s == '>') w.s(L"&gt;"); else w.c(*s);
    }
}
static int run_schtasks(const wchar_t* args) {
    SHELLEXECUTEINFOW e; mem_zero(&e, sizeof e);
    wchar_t st[MAX_PATH + 20]; UINT sn = GetSystemDirectoryW(st, MAX_PATH);   // the real one, never one found by searching the PATH
    if (!sn || sn >= MAX_PATH) return -1;
    { WB p(st + sn, 20); p.s(L"\\schtasks.exe"); }
    e.cbSize = sizeof e; e.fMask = SEE_MASK_NOCLOSEPROCESS_; e.lpVerb = L"open"; e.lpFile = st; e.lpParameters = args; e.nShow = SW_HIDE;
    if (!ShellExecuteExW(&e) || !e.hProcess) return -1;
    DWORD code = (DWORD)-1;
    if (WaitForSingleObject(e.hProcess, 20000) == WAIT_OBJECT_0) GetExitCodeProcess(e.hProcess, &code);
    CloseHandle(e.hProcess);
    return (int)code;
}
bool launch_task_handoff() {
    HKEY k; DWORD v = 0, n = sizeof v, ty = 0; bool on = false;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OSOVR", 0, KEY_READ | KEY_WOW64_64KEY, &k) == 0) {
        on = RegQueryValueExW(k, L"LaunchTask", 0, &ty, (BYTE*)&v, &n) == 0 && ty == 4 /* REG_DWORD */ && v == 1;
        RegCloseKey(k);
    }
    if (!on) return false;
    HANDLE tok = 0; bool elevated = false;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
        TOKEN_ELEVATION te = {0}; DWORD rl = 0;
        if (GetTokenInformation(tok, TokenElevation, &te, sizeof te, &rl)) elevated = te.TokenIsElevated != 0;
        CloseHandle(tok);
    }
    if (elevated) return false;
    if (HANDLE m = OpenMutexW(0x100000 /* SYNCHRONIZE */, FALSE, L"Local\\osovr")) { CloseHandle(m); return false; }   // already open: the normal path says so
    if (GetLastError() == 5 /* ACCESS_DENIED: an elevated copy owns it */) return false;
    wchar_t ini[MAX_PATH + 40]; ini[0] = 0;
    if (SHGetFolderPathW(0, CSIDL_LOCAL_APPDATA, 0, 0, ini) < 0) return false;
    { int l = 0; while (ini[l]) l++; WB w(ini + l, MAX_PATH + 40 - l); w.s(L"\\osovr\\settings.ini"); }
    if (GetPrivateProfileIntW(L"app", L"driverMode", 0, ini) == 1) return false;   // driver-free mode needs no administrator rights
    return run_schtasks(L"/Run /TN \"OSOVR Launch\"") == 0;
}
struct SecBlob { DWORD cb; BYTE* p; };
typedef BOOL (WINAPI *CryptProt_t)(SecBlob*, const wchar_t*, SecBlob*, void*, void*, DWORD, SecBlob*);
typedef BOOL (WINAPI *CryptUnprot_t)(SecBlob*, wchar_t**, SecBlob*, void*, void*, DWORD, SecBlob*);
static HMODULE crypt_dll() { static HMODULE m = LoadLibraryExW(L"crypt32.dll", 0, 0x800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */); return m; }
bool secret_seal(const wchar_t* plain, wchar_t* out, int cap) {
    out[0] = 0; HMODULE m = crypt_dll(); if (!m) return false;
    CryptProt_t f = (CryptProt_t)GetProcAddress(m, "CryptProtectData"); if (!f) return false;
    int n = 0; while (plain[n]) n++;
    if (!n) return true;   // nothing to protect: stored as empty
    SecBlob in = { (DWORD)(n * 2), (BYTE*)plain }, o = { 0, 0 };
    if (!f(&in, 0, 0, 0, 0, 1 /* no prompts */, &o) || !o.p) return false;
    bool ok = (int)o.cb * 2 + 7 <= cap;
    if (ok) {
        static const wchar_t hexd[] = L"0123456789abcdef"; const wchar_t* pre = L"dpapi:"; int k = 0;
        for (; pre[k]; k++) out[k] = pre[k];
        for (DWORD i = 0; i < o.cb; i++) { out[k++] = hexd[o.p[i] >> 4]; out[k++] = hexd[o.p[i] & 15]; }
        out[k] = 0;
    }
    LocalFree((HANDLE)o.p); return ok;
}
bool secret_open(const wchar_t* s, wchar_t* out, int cap, bool* legacy) {
    out[0] = 0; if (legacy) *legacy = false;
    if (!s[0]) return true;
    const wchar_t* pre = L"dpapi:"; int k = 0; while (pre[k] && s[k] == pre[k]) k++;
    if (pre[k]) { int i = 0; for (; s[i] && i < cap - 1; i++) out[i] = s[i]; out[i] = 0; if (legacy) *legacy = true; return true; }
    int hl = 0; while (s[6 + hl]) hl++;
    if (hl < 2 || (hl & 1) || hl / 2 > 4096) return false;
    BYTE* b = (BYTE*)mem_alloc((usize)hl / 2); if (!b) return false;
    bool ok = true;
    for (int i = 0; i < hl / 2 && ok; i++) {
        int v = 0; for (int j = 0; j < 2; j++) { wchar_t c = s[6 + i * 2 + j]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (d < 0) ok = false; v = v * 16 + d; }
        b[i] = (BYTE)v;
    }
    HMODULE m = crypt_dll(); CryptUnprot_t f = m ? (CryptUnprot_t)GetProcAddress(m, "CryptUnprotectData") : 0;
    if (ok && f) {
        SecBlob in = { (DWORD)(hl / 2), b }, o = { 0, 0 };
        if (f(&in, 0, 0, 0, 0, 1, &o) && o.p) {
            int n = (int)(o.cb / 2); if (n < cap) { for (int i = 0; i < n; i++) out[i] = ((wchar_t*)o.p)[i]; out[n] = 0; } else ok = false;
            LocalFree((HANDLE)o.p);
        } else ok = false;
    } else ok = false;
    mem_free(b); return ok;
}
int logon_task_set(const wchar_t* exePath, bool on) {
    if (!on) return run_schtasks(L"/Delete /TN \"OSOVR\" /F");
    {   // The task runs this file with the highest rights, so the file must sit where a normal user can't replace it.
        wchar_t pf[MAX_PATH + 20]; UINT wn = GetSystemWindowsDirectoryW(pf, MAX_PATH); bool ok = false;
        if (wn >= 3 && wn < MAX_PATH) {
            const wchar_t* sub[2] = { L"\\Program Files\\", L"\\Program Files (x86)\\" };
            for (int k = 0; k < 2 && !ok; k++) {
                wchar_t pre[MAX_PATH + 40]; WB w(pre, MAX_PATH + 40); w.c(pf[0]).c(':').s(sub[k]);
                int pl = 0; while (pre[pl]) pl++;
                int i = 0; for (; i < pl && exePath[i]; i++) { wchar_t a = exePath[i], b = pre[i]; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) break; }
                ok = i == pl;
            }
        }
        if (!ok) return -2;
    }
    wchar_t dom[128], user[128];
    if (!GetEnvironmentVariableW(L"USERDOMAIN", dom, 128)) dom[0] = 0;
    if (!GetEnvironmentVariableW(L"USERNAME", user, 128)) return -1;
    wchar_t uid[260]; { WB w(uid, 260); if (dom[0]) w.s(dom).c('\\'); w.s(user); }
    // At sign-in, as this user, with the highest rights the account has. Unlike schtasks' defaults it also
    // starts on battery, keeps running when the laptop unplugs, has no time limit, and runs at normal priority.
    wchar_t* x = (wchar_t*)mem_alloc(8192 * sizeof(wchar_t));
    WB w(x, 8192);
    w.c(0xFEFF).s(L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n");
    w.s(L"<RegistrationInfo><Description>Starts OSOVR when you sign in and applies your startup profile.</Description></RegistrationInfo>\r\n");
    w.s(L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>"); xml_text(w, uid); w.s(L"</UserId><Delay>PT5S</Delay></LogonTrigger></Triggers>\r\n");
    w.s(L"<Principals><Principal id=\"Author\"><UserId>"); xml_text(w, uid);
    w.s(L"</UserId><LogonType>InteractiveToken</LogonType><RunLevel>HighestAvailable</RunLevel></Principal></Principals>\r\n");
    w.s(L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy><DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
        L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries><AllowHardTerminate>true</AllowHardTerminate><StartWhenAvailable>false</StartWhenAvailable>"
        L"<AllowStartOnDemand>true</AllowStartOnDemand><Enabled>true</Enabled><Hidden>false</Hidden><ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"
        L"<Priority>5</Priority></Settings>\r\n");
    w.s(L"<Actions Context=\"Author\"><Exec><Command>"); xml_text(w, exePath); w.s(L"</Command><Arguments>--logon</Arguments></Exec></Actions>\r\n</Task>\r\n");
    wchar_t path[MAX_PATH + 40]; DWORD n = GetTempPathW(MAX_PATH, path);
    if (!n || n >= MAX_PATH) { mem_free(x); return -1; }
    u64 qc = (u64)(size_t)&qc * 0x9E3779B97F4A7C15ull;   // a name nobody can guess ahead of time (stack address is randomized)
    { WB p(path + n, MAX_PATH + 40 - (int)n); p.s(L"osovr-task-").u(qc ^ GetTickCount64() ^ ((u64)GetCurrentProcessId() << 40)).s(L".xml"); }
    // Created new (never over something that's already there) and kept open for reading only by others while
    // Task Scheduler reads it, so nobody can change it between writing and use.
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, 0, 1 /* CREATE_NEW */, FILE_ATTRIBUTE_NORMAL, 0);
    bool wrote = false;
    if (f != INVALID_HANDLE_VALUE) { DWORD wr = 0; wrote = WriteFile(f, x, (DWORD)(w.n * 2), &wr, 0) && wr == (DWORD)(w.n * 2); }
    mem_free(x);
    if (!wrote) { if (f != INVALID_HANDLE_VALUE) { CloseHandle(f); DeleteFileW(path); } return -1; }
    wchar_t args[MAX_PATH + 120]; { WB a(args, MAX_PATH + 120); a.s(L"/Create /TN \"OSOVR\" /XML \"").s(path).s(L"\" /F"); }
    int r = run_schtasks(args);
    CloseHandle(f); DeleteFileW(path);
    return r;
}

// NOTIFYICONDATAW as Windows Vista and later read it (976 bytes on x64).
struct NotifyIconDataW {
    DWORD cbSize; HWND hWnd; UINT uID; UINT uFlags; UINT uCallbackMessage; HICON hIcon;
    wchar_t szTip[128]; DWORD dwState; DWORD dwStateMask; wchar_t szInfo[256];
    UINT uVersion; wchar_t szInfoTitle[64]; DWORD dwInfoFlags; unsigned char guidItem[16]; HICON hBalloonIcon;
};
static_assert(sizeof(NotifyIconDataW) == 976, "NOTIFYICONDATAW layout");
#define NIM_ADD 0
#define NIM_DELETE 2
#define NIF_MESSAGE 1
#define NIF_ICON 2
#define NIF_TIP 4

bool tray_add(void* hwnd, unsigned msg, void* instance, const wchar_t* tip) {
    NotifyIconDataW d; mem_zero(&d, sizeof d);
    d.cbSize = sizeof d; d.hWnd = (HWND)hwnd; d.uID = TRAY_ID;
    d.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP; d.uCallbackMessage = msg;
    d.hIcon = (HICON)LoadImageW((HINSTANCE)instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(49), GetSystemMetrics(50), LR_DEFAULTCOLOR);
    wcopy(d.szTip, 128, tip);
    return Shell_NotifyIconW(NIM_ADD, &d) != 0;
}
int tray_notify(void* hwnd, unsigned msg, void* instance, bool haveIcon, const wchar_t* title, const wchar_t* text, int level) {
    int added = 0;
    if (!haveIcon) { if (!tray_add(hwnd, msg, instance, L"OSOVR")) return -1; added = 1; }
    NotifyIconDataW d; mem_zero(&d, sizeof d);
    d.cbSize = sizeof d; d.hWnd = (HWND)hwnd; d.uID = TRAY_ID;
    d.uFlags = 0x10 /* NIF_INFO */;
    wcopy(d.szInfoTitle, 64, title); wcopy(d.szInfo, 256, text);
    d.dwInfoFlags = level >= 2 ? 3 /* NIIF_ERROR */ : level == 1 ? 2 /* NIIF_WARNING */ : 1 /* NIIF_INFO */;
    if (Shell_NotifyIconW(1 /* NIM_MODIFY */, &d)) return added;
    if (added || !tray_add(hwnd, msg, instance, L"OSOVR")) return -1;   // the icon was gone: put it back and try once more
    return Shell_NotifyIconW(1, &d) ? 1 : -1;
}
void tray_remove(void* hwnd) {
    NotifyIconDataW d; mem_zero(&d, sizeof d);
    d.cbSize = sizeof d; d.hWnd = (HWND)hwnd; d.uID = TRAY_ID;
    Shell_NotifyIconW(NIM_DELETE, &d);
}
