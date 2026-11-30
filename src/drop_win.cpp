// The file drop folder: one folder, "OSOVR drop" in the user's profile folder, that the dashboard can list, download
// from, add to and delete from, so a phone can carry files between PCs. Names are checked by dropname.h; nothing in the
// folder is ever opened or run by OSOVR. The routing, the key and the PIN checks are in remote_win.cpp.
#include "win.h"
#include "remoteext.h"
#include "dropname.h"

static bool folder(wchar_t* out, int cap) {
    wchar_t prof[260]; DWORD n = GetEnvironmentVariableW(L"USERPROFILE", prof, 260);
    if (!n || n >= 200) return false;
    wcopy(out, cap, prof); wcat(out, cap, L"\\osovr drop");
    CreateDirectoryW(out, 0);   // fine if it is already there
    DWORD a = GetFileAttributesW(out);
    return a != 0xFFFFFFFF && (a & FILE_ATTRIBUTE_DIRECTORY);
}
bool drop_name(const char* utf8, wchar_t* out, int cap) {
    if (!dropn_ok(utf8) || dropn_is_part(utf8)) return false;
    int n = MultiByteToWideChar(65001, 8 /* MB_ERR_INVALID_CHARS */, utf8, -1, out, cap);
    return n > 1;
}
bool drop_path(const wchar_t* name, wchar_t* out, int cap, bool part) {
    wchar_t dir[260]; if (!folder(dir, 260)) return false;
    if (wlen(dir) + 1 + wlen(name) + 5 >= cap) return false;
    wcopy(out, cap, dir); wcat(out, cap, L"\\"); wcat(out, cap, name); if (part) wcat(out, cap, L".part");
    return true;
}
bool drop_list(OB& b) {
    wchar_t dir[260]; if (!folder(dir, 260)) return false;
    wchar_t pat[300]; wcopy(pat, 300, dir); wcat(pat, 300, L"\\*");
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW(pat, &fd);
    b.s("{\"ok\":true,\"max\":").u(DROP_MAX_BYTES).s(",\"files\":[");
    int cnt = 0;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | 0x400 /* reparse point */)) continue;
            char u8[400]; if (WideCharToMultiByte(65001, 0, fd.cFileName, -1, u8, 400, 0, 0) <= 0) continue;
            if (!dropn_ok(u8) || dropn_is_part(u8)) continue;   // anything the dashboard couldn't name again stays out of the list
            u64 size = ((u64)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            u64 ft = ((u64)fd.ftLastWriteTime.hi << 32) | fd.ftLastWriteTime.lo;
            u64 ms = ft > 116444736000000000ULL ? (ft - 116444736000000000ULL) / 10000ULL : 0;   // 1601 to 1970, in milliseconds
            if (cnt) b.c(',');
            b.s("{\"n\":").js(fd.cFileName).s(",\"size\":").u(size).s(",\"t\":").u(ms).c('}');
            if (++cnt >= 60) break;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    b.s("]}");
    return !b.over;
}
HANDLE drop_open_read(const wchar_t* name, u64& size) {
    wchar_t path[300]; if (!drop_path(name, path, 300, false)) return 0;
    DWORD a = GetFileAttributesW(path);
    if (a == 0xFFFFFFFF || (a & (FILE_ATTRIBUTE_DIRECTORY | 0x400))) return 0;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | 0x2, 0, OPEN_EXISTING, 0, 0);
    if (f == INVALID_HANDLE_VALUE) return 0;
    LONGLONG sz = 0;
    if (!GetFileSizeEx(f, &sz) || sz < 0) { CloseHandle(f); return 0; }
    size = (u64)sz; return f;
}
void drop_mark(const wchar_t* fullPath) {
    wchar_t sp[340]; int n = 0;
    for (; fullPath[n] && n < 300; n++) sp[n] = fullPath[n];
    if (fullPath[n]) return;
    const wchar_t* sfx = L":Zone.Identifier"; for (int i = 0; sfx[i]; i++) sp[n++] = sfx[i];
    sp[n] = 0;
    HANDLE h = CreateFileW(sp, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);   // fails quietly on a file system without streams
    if (h == INVALID_HANDLE_VALUE) return;
    static const char z[] = "[ZoneTransfer]\r\nZoneId=3\r\n"; DWORD w = 0; WriteFile(h, z, (DWORD)(sizeof z - 1), &w, 0); CloseHandle(h);
}
bool drop_delete(const wchar_t* name) {
    wchar_t path[300]; if (!drop_path(name, path, 300, false)) return false;
    DWORD a = GetFileAttributesW(path);
    if (a == 0xFFFFFFFF || (a & FILE_ATTRIBUTE_DIRECTORY)) return false;
    return DeleteFileW(path) != 0;
}
