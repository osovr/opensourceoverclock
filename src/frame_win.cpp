// %LOCALAPPDATA%\osovr\frames.log: one text line per play session (see frame.h).
#include "win.h"
#include "util.h"
#include "framerun.h"

static bool frame_path(wchar_t* out, int cap) {
    out[0] = 0; wchar_t d[260]; DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", d, 260);
    if (!n || n > 200) return false;
    WB w(out, cap); w.s(d).s(L"\\osovr\\frames.log"); return true;
}
static void frame_mkdir(const wchar_t* p) { wchar_t d[300]; wcopy(d, 300, p); int k = wlen(d); while (k > 0 && d[k - 1] != L'\\') k--; if (k > 0) { d[k - 1] = 0; CreateDirectoryW(d, 0); } }
static char g_fbuf[1 << 17];   // 128 KB: 300 lines of about 100 bytes
int frame_file_load(FrameRec* out, int max) {
    wchar_t p[300]; if (!frame_path(p, 300)) return 0;
    HANDLE h = CreateFileW(p, GENERIC_READ, 1, 0, 3 /* OPEN_EXISTING */, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int n = 0, have = 0;
    for (;;) {
        DWORD got = 0; if (!ReadFile(h, g_fbuf + have, (DWORD)(sizeof g_fbuf - 1 - have), &got, 0) || !got) break;
        have += (int)got; g_fbuf[have] = 0;
        int used = 0;
        for (int i = 0; i < have; i++) if (g_fbuf[i] == '\n') {
            g_fbuf[i] = 0; FrameRec r;
            if (frame_parse(g_fbuf + used, r)) { if (n < max) out[n++] = r; else { for (int k = 1; k < max; k++) out[k - 1] = out[k]; out[max - 1] = r; } }
            used = i + 1;
        }
        for (int i = used; i < have; i++) g_fbuf[i - used] = g_fbuf[i];
        have -= used;
        if (have >= (int)sizeof g_fbuf - 1) have = 0;   // a line longer than the buffer: not ours, drop it
    }
    CloseHandle(h);
    return n;
}
bool frame_file_append(const FrameRec& r) {
    wchar_t p[300]; if (!frame_path(p, 300)) return false;
    static bool made; if (!made) { made = true; frame_mkdir(p); }
    char ln[200]; if (!frame_line(r, ln, 200)) return false; int k = 0; while (ln[k]) k++;
    HANDLE h = CreateFileW(p, 0x4 /* FILE_APPEND_DATA */, 1, 0, 4 /* OPEN_ALWAYS */, FILE_ATTRIBUTE_NORMAL, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0; BOOL ok = WriteFile(h, ln, (DWORD)k, &wr, 0); CloseHandle(h); return ok && wr == (DWORD)k;
}
void frame_file_clear() { wchar_t p[300]; if (frame_path(p, 300)) DeleteFileW(p); }
void frame_proc_name(unsigned pid, char* out, int cap) {
    char tmp[260]; tmp[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) { wchar_t p[260]; DWORD n = 260; if (QueryFullProcessImageNameW(h, 0, p, &n)) { int s = 0; for (int i = 0; p[i]; i++) if (p[i] == L'\\' || p[i] == L'/') s = i + 1; int k = 0; for (int i = s; p[i] && k < 259; i++) tmp[k++] = p[i] < 128 ? (char)p[i] : '_'; tmp[k] = 0; } CloseHandle(h); }
    if (!tmp[0]) { tmp[0] = 'g'; tmp[1] = 'a'; tmp[2] = 'm'; tmp[3] = 'e'; tmp[4] = 0; }
    char safe[40]; frame_name(safe, tmp); int k = 0; while (safe[k] && k < cap - 1) { out[k] = safe[k]; k++; } out[k] = 0;
}
