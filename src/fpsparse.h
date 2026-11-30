// Frames per second from Windows' graphics events, the portable parts: which events count as a frame, and
// the rate per program. It works the way PresentMon does (github.com/GameTechDev/PresentMon, MIT): DXGI's
// and Direct3D 9's own present events for the programs that use them, and the graphics kernel's present
// event for the rest (OpenGL, and Vulkan when the driver doesn't go through DXGI). fps_win.cpp listens.
#pragma once
#include "util.h"

// Providers (GUID bytes as Windows stores them) and the events that mark one present
static const u8 kFpsDxgi[16]   = {0x36, 0xC0, 0x11, 0xCA, 0x02, 0x01, 0x2D, 0x4A, 0xA6, 0xAD, 0xF0, 0x3C, 0xFE, 0xD5, 0xD3, 0xC9};   // Microsoft-Windows-DXGI {CA11C036-0102-4A2D-A6AD-F03CFED5D3C9}
static const u8 kFpsD3d9[16]   = {0x0A, 0xCA, 0x3A, 0x78, 0x0E, 0x79, 0x7F, 0x4D, 0x84, 0x51, 0xAA, 0x85, 0x05, 0x11, 0xC6, 0xB9};   // Microsoft-Windows-D3D9 {783ACA0A-790E-4D7F-8451-AA850511C6B9}
static const u8 kFpsDxgKrnl[16] = {0x5A, 0xC4, 0x2E, 0x80, 0x99, 0x1E, 0x83, 0x4B, 0x99, 0x20, 0x87, 0xC9, 0x82, 0x77, 0xBA, 0x9D};  // Microsoft-Windows-DxgKrnl {802EC45A-1E99-4B83-9920-87C98277BA9D}
enum { FPS_DXGI_PRESENT = 42, FPS_DXGI_PRESENT_MPO = 55, FPS_D3D9_PRESENT = 1, FPS_KRNL_PRESENT = 184 };
enum { FPS_NONE, FPS_RUNTIME, FPS_KERNEL };
inline bool fps_guid_eq(const u8* a, const u8* b) { for (int i = 0; i < 16; i++) if (a[i] != b[i]) return false; return true; }
inline int fps_kind(const u8* provider, u16 id) {
    if (fps_guid_eq(provider, kFpsDxgi)) return id == FPS_DXGI_PRESENT || id == FPS_DXGI_PRESENT_MPO ? FPS_RUNTIME : FPS_NONE;
    if (fps_guid_eq(provider, kFpsD3d9)) return id == FPS_D3D9_PRESENT ? FPS_RUNTIME : FPS_NONE;
    if (fps_guid_eq(provider, kFpsDxgKrnl)) return id == FPS_KRNL_PRESENT ? FPS_KERNEL : FPS_NONE;
    return FPS_NONE;
}

// Present times per program, newest last. Programs that use DXGI or Direct3D 9 also make kernel presents;
// their own events win, so nothing is counted twice.
enum { FPS_RING = 512, FPS_PROCS = 16 };
struct FpsRing { u64 t[FPS_RING]; int n, head; u64 cnt; };   // cnt: presents ever added   // head: where the next goes
struct FpsProc { u32 pid; FpsRing rt, kp; u64 last; };
struct FpsTable { FpsProc p[FPS_PROCS]; };
inline void fps_ring_add(FpsRing& r, u64 t) { r.cnt++; r.t[r.head] = t; r.head = (r.head + 1) % FPS_RING; if (r.n < FPS_RING) r.n++; }
inline u64 fps_ring_at(const FpsRing& r, int i) { return r.t[(r.head - r.n + i + FPS_RING) % FPS_RING]; }   // 0 oldest
inline void fps_add(FpsTable& T, u32 pid, int kind, u64 t) {
    if (kind == FPS_NONE || !pid) return;
    int slot = -1, stale = 0;
    for (int i = 0; i < FPS_PROCS; i++) {
        if (T.p[i].pid == pid) { slot = i; break; }
        if (T.p[i].last < T.p[stale].last) stale = i;
    }
    if (slot < 0) { slot = stale; mem_zero(&T.p[slot], sizeof T.p[slot]); T.p[slot].pid = pid; }   // the quietest makes room
    FpsProc& p = T.p[slot];
    fps_ring_add(kind == FPS_RUNTIME ? p.rt : p.kp, t);
    if (t > p.last) p.last = t;
}
// Frames per second over the last second of presents that ended no more than staleTicks before now.
inline bool fps_ring_rate(const FpsRing& r, u64 now, u64 freq, u64 staleTicks, float& fps) {
    if (r.n < 2) return false;
    u64 newest = fps_ring_at(r, r.n - 1);
    if (now > newest && now - newest > staleTicks) return false;
    int first = r.n - 1;
    while (first > 0 && newest - fps_ring_at(r, first - 1) <= freq) first--;
    int frames = r.n - 1 - first;
    if (frames < 1) return false;
    u64 span = newest - fps_ring_at(r, first);
    if (!span) return false;
    fps = (float)((double)frames * (double)freq / (double)span);
    return true;
}
inline bool fps_rate(const FpsTable& T, u32 pid, u64 now, u64 freq, float& fps) {
    for (int i = 0; i < FPS_PROCS; i++) {
        const FpsProc& p = T.p[i];
        if (p.pid != pid || !pid) continue;
        u64 stale = freq * 5 / 2;   // events arrive in batches up to a second late
        if (fps_ring_rate(p.rt, now, freq, stale, fps)) return true;
        return fps_ring_rate(p.kp, now, freq, stale, fps);
    }
    return false;
}

// The program to draw frame times for: the one in front when it is presenting, else whichever presented most
// recently (a phone browser is in front of nothing). -1 when nobody presented within staleTicks.
inline int fps_pick(const FpsTable& T, u32 fgPid, u64 now, u64 staleTicks) {
    int best = -1;
    for (int i = 0; i < FPS_PROCS; i++) {
        const FpsProc& p = T.p[i];
        if (!p.pid || (p.rt.n < 2 && p.kp.n < 2) || (now > p.last && now - p.last > staleTicks)) continue;
        if (p.pid == fgPid) return i;
        if (best < 0 || p.last > T.p[best].last) best = i;
    }
    return best;
}
// Lengths of the last frames in ms (oldest first), up to max, from the runtime events when the program has them.
inline int fps_ring_ft(const FpsRing& r, float* ms, int max, u64 freq) {
    int n = r.n - 1; if (n > max) n = max; if (n < 0) n = 0;
    for (int i = 0; i < n; i++) {
        int k = r.n - n + i;   // index of the later present of the pair
        ms[i] = (float)((double)(fps_ring_at(r, k) - fps_ring_at(r, k - 1)) * 1000.0 / (double)freq);
    }
    return n;
}
