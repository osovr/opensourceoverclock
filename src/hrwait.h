#pragma once
// A high-resolution waitable timer (Windows 10 1803 and later): a wait that ends on time without raising the whole system's timer rate
// the way timeBeginPeriod(1) does. Older Windows has none: hr_open leaves h at 0 and the callers keep using Sleep and timeBeginPeriod.
struct HrWait { HANDLE h; };
inline void hr_open(HrWait& w) {
    w.h = 0; HMODULE k = GetModuleHandleW(L"kernel32.dll"); if (!k) return;
    typedef HANDLE (WINAPI *Create_t)(LPVOID, LPCWSTR, DWORD, DWORD);
    Create_t c = (Create_t)GetProcAddress(k, "CreateWaitableTimerExW");
    if (c) w.h = c(0, 0, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, 0x1F0003 /* TIMER_ALL_ACCESS */);
}
inline void hr_wait(const HrWait& w, int ms) {   // ms >= 1; falls back to Sleep
    if (w.h) {
        typedef BOOL (WINAPI *Set_t)(HANDLE, const long long*, LONG, LPVOID, LPVOID, BOOL);
        static Set_t s = (Set_t)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetWaitableTimer");
        long long due = -(long long)ms * 10000;   // relative, in 100 ns
        if (s && s(w.h, &due, 0, 0, 0, 0)) { WaitForSingleObject(w.h, (DWORD)ms + 8); return; }
    }
    Sleep((DWORD)ms);
}
inline void hr_close(HrWait& w) { if (w.h) { CloseHandle(w.h); w.h = 0; } }
