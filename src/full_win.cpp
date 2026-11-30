// Full mode: PawnIO host and CPU readers.
//
// PawnIO (https://pawnio.eu) is a signed kernel driver that only runs small modules signed by its author.
// This file loads the user-mode library PawnIOLib.dll from PawnIO's install folder, loads the module this
// processor needs from the pawnio folder next to the exe (IntelMSR.bin or AMDFamily17.bin, plus
// IntelMCHBAR.bin when present), and calls the module's functions. Every register access goes through
// those modules, which only allow the registers they list. Nothing here runs unless the user chose full
// mode, PawnIO is installed and the app runs as administrator.
#include "win.h"
#include "util.h"
#include "full.h"
#include "smuparse.h"
#include "sioparse.h"
#include "cpuregs.h"

#define LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR 0x00000100

typedef HRESULT (WINAPI *pio_version_t)(ULONG*);
typedef HRESULT (WINAPI *pio_open_t)(HANDLE*);
typedef HRESULT (WINAPI *pio_load_t)(HANDLE, const unsigned char*, SIZE_T);
typedef HRESULT (WINAPI *pio_execute_t)(HANDLE, const char*, const u64*, SIZE_T, u64*, SIZE_T, SIZE_T*);
typedef HRESULT (WINAPI *pio_close_t)(HANDLE);

static struct {
    HMODULE lib; pio_version_t version; pio_open_t open; pio_load_t load; pio_execute_t exec; pio_close_t close;
    HANDLE cpu, mchbar, pciMutex, smb, smbMutex, smu, lpc, isaMutex;
    bool intel; u32 family, model;
    u32 lastEnergy; u64 lastEnergyTick; bool haveEnergy;
} FX;

static wchar_t g_setupPath[MAX_PATH + 40];

// ---------------------------------------------------------------- files and paths
static wchar_t g_home[MAX_PATH];
void full_set_home(const wchar_t* exePath) { wcopy(g_home, MAX_PATH, exePath ? exePath : L""); }
static void exe_dir(wchar_t* out, int cap) {   // with trailing backslash
    DWORD n;
    if (g_home[0]) { n = (DWORD)wlen(g_home); if (n >= (DWORD)cap) { out[0] = 0; return; } wcopy(out, cap, g_home); }
    else n = GetModuleFileNameW(0, out, (DWORD)cap);
    if (!n || n >= (DWORD)cap) { out[0] = 0; return; }
    while (n && out[n - 1] != '\\') n--;
    out[n] = 0;
}
static bool file_exists(const wchar_t* path) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return false;
    CloseHandle(f);
    return true;
}
// Reads a whole module file (at most 4 MB). Caller frees with mem_free.
static unsigned char* read_file(const wchar_t* path, u32* size) {
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, 0);
    if (f == INVALID_HANDLE_VALUE) return 0;
    LONGLONG len = 0; unsigned char* buf = 0;
    if (GetFileSizeEx(f, &len) && len > 0 && len <= 4 * 1024 * 1024) {
        buf = (unsigned char*)mem_alloc((usize)len);
        DWORD got = 0;
        if (!ReadFile(f, buf, (DWORD)len, &got, 0) || got != (DWORD)len) { mem_free(buf); buf = 0; }
        else *size = (u32)len;
    }
    CloseHandle(f);
    return buf;
}
// Module files live in the pawnio folder next to the exe. Unzipping a PawnIO.Modules release there often
// creates a subfolder, so one level of subfolders is searched too.
static void module_path(const wchar_t* name, wchar_t* out, int cap) {
    exe_dir(out, cap);
    int n = wlen(out);                       // WB clears its buffer, so append after the folder path
    { WB w(out + n, cap - n); w.s(L"pawnio\\").s(name).s(L".bin"); }
    if (file_exists(out)) return;
    wchar_t pattern[MAX_PATH + 40]; wcopy(pattern, MAX_PATH + 40, out);
    int pn = n; { WB w(pattern + pn, MAX_PATH + 40 - pn); w.s(L"pawnio\\*"); }
    WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == '.') continue;
        wchar_t cand[MAX_PATH + 80]; wcopy(cand, MAX_PATH + 80, out);
        WB w(cand + n, MAX_PATH + 80 - n); w.s(L"pawnio\\").s(fd.cFileName).c('\\').s(name).s(L".bin");
        if (file_exists(cand)) { wcopy(out, cap, cand); break; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

const wchar_t* full_setup_path() {
    exe_dir(g_setupPath, MAX_PATH);
    int n = wlen(g_setupPath);
    WB w(g_setupPath + n, MAX_PATH + 40 - n); w.s(L"pawnio\\PawnIO_setup.exe");
    return file_exists(g_setupPath) ? g_setupPath : 0;
}

// ---------------------------------------------------------------- PawnIO library
static bool lib_load(wchar_t* why, int cap) {
    if (FX.lib) return true;
    wchar_t dir[MAX_PATH]; dir[0] = 0;
    HKEY k;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PawnIO", 0, KEY_READ | KEY_WOW64_64KEY, &k) == 0) {
        DWORD type = 0, bytes = sizeof(dir) - 2;
        if (RegQueryValueExW(k, L"InstallLocation", 0, &type, (BYTE*)dir, &bytes) != 0 || type != 1) dir[0] = 0;
        else dir[bytes / 2 < MAX_PATH ? bytes / 2 : MAX_PATH - 1] = 0;
        RegCloseKey(k);
    }
    wchar_t path[MAX_PATH + 40];
    for (int attempt = 0; attempt < 2 && !FX.lib; attempt++) {
        WB p(path, MAX_PATH + 40);
        if (attempt == 0) { if (!dir[0]) continue; p.s(dir); }
        else { wchar_t pf[MAX_PATH]; pf[0] = 0; if (SHGetFolderPathW(0, CSIDL_PROGRAM_FILES, 0, 0, pf) != 0) continue; p.s(pf).s(L"\\PawnIO"); }
        if (p.n && path[p.n - 1] != '\\') p.c('\\');
        p.s(L"PawnIOLib.dll");
        FX.lib = LoadLibraryExW(path, 0, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    }
    if (!FX.lib) { WB w(why, cap); w.s(L"PawnIO's library (PawnIOLib.dll) wasn't found in its folder. Reinstalling PawnIO usually fixes this."); return false; }
    FX.version = (pio_version_t)GetProcAddress(FX.lib, "pawnio_version");
    FX.open = (pio_open_t)GetProcAddress(FX.lib, "pawnio_open");
    FX.load = (pio_load_t)GetProcAddress(FX.lib, "pawnio_load");
    FX.exec = (pio_execute_t)GetProcAddress(FX.lib, "pawnio_execute");
    FX.close = (pio_close_t)GetProcAddress(FX.lib, "pawnio_close");
    if (!FX.open || !FX.load || !FX.exec || !FX.close) {
        FreeLibrary(FX.lib); FX.lib = 0;
        WB w(why, cap); w.s(L"This PawnIO version's library doesn't have the functions OSOVR needs. Update PawnIO.");
        return false;
    }
    return true;
}

// Loads one module into its own handle. Returns 0 and fills `why` on failure; `missing` is set when the
// module file isn't there.
static HANDLE module_load(const wchar_t* name, wchar_t* why, int cap, bool* missing) {
    *missing = false;
    wchar_t path[MAX_PATH + 40]; module_path(name, path, MAX_PATH + 40);
    u32 size = 0; unsigned char* blob = read_file(path, &size);
    if (!blob) {
        *missing = true;
        WB w(why, cap); w.s(L"The PawnIO module file ").s(name).s(L".bin isn't in the pawnio folder. Get the signed modules from github.com/namazso/PawnIO.Modules/releases and unzip them there.");
        return 0;
    }
    HANDLE h = 0;
    HRESULT hr = FX.open(&h);
    if (hr < 0 || !h) {
        mem_free(blob);
        WB w(why, cap); w.s(L"The PawnIO driver didn't open (error 0x").hex((u32)hr, 8).s(L"). Restarting Windows after installing PawnIO usually fixes this.");
        return 0;
    }
    hr = FX.load(h, blob, size);
    mem_free(blob);
    if (hr < 0) {
        FX.close(h);
        WB w(why, cap); w.s(L"PawnIO refused the ").s(name).s(L" module (error 0x").hex((u32)hr, 8).s(L"). The module file may be damaged or not the signed release.");
        return 0;
    }
    return h;
}

static bool call1(HANDLE h, const char* fn, u64 in, u64* out) {
    if (!h) return false;
    u64 o = 0; SIZE_T got = 0;
    HRESULT hr = FX.exec(h, fn, &in, 1, &o, 1, &got);
    if (hr < 0 || got != 1) return false;
    *out = o;
    return true;
}
static bool rdmsr(u32 reg, u64* v) { return call1(FX.cpu, "ioctl_read_msr", reg, v); }

// AMD SMN reads go through PCI config space, which other monitoring tools also use; they coordinate on
// this named mutex.
static bool smn_read(u32 addr, u32* v) {
    if (FX.pciMutex && WaitForSingleObject(FX.pciMutex, 100) != WAIT_OBJECT_0) return false;
    u64 o = 0;
    bool ok = call1(FX.cpu, "ioctl_read_smn", addr, &o);
    if (FX.pciMutex) ReleaseMutex(FX.pciMutex);
    if (ok) *v = (u32)o;
    return ok;
}

// ---------------------------------------------------------------- DRAM timings (AMD memory controller)
int full_dram_read(DramTimings* out, int max) {
    if (!FX.cpu || FX.intel || !dram_cpu_supported(FX.family, FX.model)) return -1;
    int n = 0;
    for (int ch = 0; ch < 4 && n < max; ch++) {
        u32 r[UMC_N]; bool ok = true;
        for (int k = 0; k < UMC_N && ok; k++) ok = smn_read(((u32)ch << 20) | kUmcAddr[k], &r[k]);
        if (!ok || !dram_decode_ddr5(r, out[n])) continue;   // a channel that isn't populated reads as zeros
        n++;
    }
    return n;
}

// ---------------------------------------------------------------- SPD over SMBus
// The scan takes a second or two (hundreds of SMBus transfers), so it runs on its own thread. The worker
// keeps its own copy of the module handle, library entry point and mutex, so full_stop can't pull them out
// from under it; if the worker ever fails to stop in time, those are left open rather than freed.
static struct {
    HANDLE thread, smb, mutex; pio_execute_t exec;
    volatile LONG cancel, busy;
    int n; SpdDevice res[4]; wchar_t why[260];
} SP = {0, 0, 0, 0, 0, 0, -1, {}, {0}};

// The SMBus controller is shared with the firmware and other tools, which take this named mutex.
// Hold it for each transfer.
static bool smb_byte(u8 addr, int write, u8 cmd, u8* val) {
    if (!SP.smb || !SP.exec) return false;
    if (SP.mutex && WaitForSingleObject(SP.mutex, 200) != WAIT_OBJECT_0) return false;
    u64 in[5] = {(u64)addr, (u64)write, (u64)cmd, 2 /* I2C_SMBUS_BYTE_DATA */, write ? (u64)*val : 0};
    u64 o[1] = {0}; SIZE_T got = 0;
    HRESULT hr = SP.exec(SP.smb, "ioctl_smbus_xfer", in, 5, o, write ? 0 : 1, &got);
    if (SP.mutex) ReleaseMutex(SP.mutex);
    if (hr < 0) return false;
    if (!write) { if (got < 1) return false; *val = (u8)o[0]; }
    return true;
}

// Reads the first 640 bytes of a DDR5 SPD image through its SPD5118 hub (Linux spd5118 driver). The hub
// identifies itself in MR0/MR1 (0x51, 0x18), which read the same on any page, and only then is anything
// written, so a DDR4 EEPROM or another device never gets a write. MR11 (0x0B) bits 2:0 select the 128-byte
// page shown at registers 0x80..0xFF. The hub is always left on page 0, as Linux leaves it.
static bool spd5_read(u8 addr, u8* img) {
    u8 mr0 = 0, mr1 = 0, mr11 = 0;
    if (!smb_byte(addr, 0, 0x00, &mr0) || mr0 != 0x51 || !smb_byte(addr, 0, 0x01, &mr1) || mr1 != 0x18) return false;
    if (!smb_byte(addr, 0, 0x0B, &mr11)) return false;
    bool ok = true;
    for (int page = 0; page < 5 && ok; page++) {
        u8 sel = (u8)((mr11 & 0x08) | page);
        ok = smb_byte(addr, 1, 0x0B, &sel);
        for (int i = 0; ok && i < 128; i++) ok = !__atomic_load_n(&SP.cancel, __ATOMIC_RELAXED) && smb_byte(addr, 0, (u8)(0x80 + i), &img[page * 128 + i]);
        if (ok && page == 0 && img[2] != 0x12) ok = false;   // not DDR5 after all
    }
    u8 back = (u8)(mr11 & 0x08);
    for (int tries = 0; tries < 5; tries++) { u8 v = back; if (smb_byte(addr, 1, 0x0B, &v)) break; Sleep(50); }   // worker thread
    return ok;
}

static DWORD WINAPI spd_worker(void*) {
    int n = 0;
    u8 img[640];
    for (u8 addr = 0x50; addr <= 0x57 && n < 4 && !__atomic_load_n(&SP.cancel, __ATOMIC_RELAXED); addr++) {
        if (!spd5_read(addr, img)) continue;
        SpdInfo info;
        if (!spd5_decode(img, 640, info)) continue;
        SP.res[n].addr = addr; SP.res[n].info = info; SP.res[n].tempOk = false; SP.res[n].tempC = 0;
        {   u8 cfg = 1, lo = 0, hi = 0;   // MR26 bit 0 set = the sensor is switched off; only reads here, nothing is written
            if (smb_byte(addr, 0, 0x1A, &cfg) && !(cfg & 1) && smb_byte(addr, 0, 0x31, &lo) && smb_byte(addr, 0, 0x32, &hi)) SP.res[n].tempOk = spd5_temp_c(lo, hi, &SP.res[n].tempC);
        }
        n++;
    }
    if (!n) { WB w(SP.why, 260); w.s(L"No DDR5 memory modules answered on the SMBus. DDR4 and soldered memory aren't read."); }
    SP.n = n;
    __atomic_store_n(&SP.busy, 0, __ATOMIC_RELEASE);   // publishes n, res and why
    return 0;
}
void full_spd_start() {
    if (SP.thread || __atomic_load_n(&SP.busy, __ATOMIC_ACQUIRE)) return;
    SP.n = -1; SP.why[0] = 0;
    if (!FX.lib || !FX.exec) { WB w(SP.why, 260); w.s(L"Full mode isn't running."); return; }
    if (!FX.smb) {
        bool missing = false;
        FX.smb = module_load(L"SmbusI801", SP.why, 260, &missing);
        if (!FX.smb) return;
        FX.smbMutex = CreateMutexW(0, FALSE, L"Global\\Access_SMBUS.HTP.Method");
    }
    SP.smb = FX.smb; SP.mutex = FX.smbMutex; SP.exec = FX.exec;
    SP.cancel = 0; __atomic_store_n(&SP.busy, 1, __ATOMIC_RELEASE);
    DWORD id = 0;
    SP.thread = CreateThread(0, 0, spd_worker, 0, 0, &id);
    if (!SP.thread) { SP.busy = 0; WB w(SP.why, 260); w.s(L"Couldn't start reading the memory modules."); }
}
int full_spd_result(SpdDevice* out, int max, wchar_t* why, int cap) {
    if (__atomic_load_n(&SP.busy, __ATOMIC_ACQUIRE)) return -2;
    if (SP.n < 0) { wcopy(why, cap, SP.why[0] ? SP.why : L"Not read yet."); return -1; }
    int n = SP.n < max ? SP.n : max;
    for (int i = 0; i < n; i++) out[i] = SP.res[i];
    if (!n) wcopy(why, cap, SP.why);
    return n;
}
// Returns false when the worker didn't finish in time (its handles must then stay open).
static bool spd_stop() {
    if (!SP.thread) return true;
    __atomic_store_n(&SP.cancel, 1, __ATOMIC_RELAXED);
    bool done = WaitForSingleObject(SP.thread, 5000) == WAIT_OBJECT_0;   // the scan checks the flag between bytes
    if (!done) return false;
    CloseHandle(SP.thread); SP.thread = 0; SP.busy = 0; SP.n = -1;
    SP.smb = 0; SP.mutex = 0; SP.exec = 0;
    return true;
}

// ---------------------------------------------------------------- Dell SMM
// The DellSMM module only loads on Dell firmware. Requests are register sets (eax, ebx) and the answer is in
// the low 16 bits of eax: 0xFFFF means the request failed. Fan nominal speed 0x04A3 (ebx = fan | state << 8), fan speed
// 0x02A3 (ebx = fan), temperature 0x10A3 (ebx = sensor, value in the low byte, 0x99 = busy, try later).
static HANDLE g_dsm;
static int g_dsmState;                 // 0 not tried, 1 loaded, 2 unavailable
static int g_dfanN = -1, g_dfanIdx[4], g_dtempN = -1, g_dtempIdx[8];
static u32 g_dfanMax[4];

static bool dell_req(u32 eax, u32 ebx, u32* outEax) {
    u64 in[6] = {(u64)eax, 0, 0, (u64)ebx, 0, 0};
    u64 o[6] = {0, 0, 0, 0, 0, 0}; SIZE_T got = 0;
    HRESULT hr = FX.exec(g_dsm, "ioctl_query_smm", in, 6, o, 6, &got);
    if (hr < 0 || got != 6) return false;
    // Firmware that doesn't implement a request leaves eax as it was (Linux dell-smm-hwmon treats it as a failure).
    if ((o[0] & 0xFFFF) == (eax & 0xFFFF)) return false;
    *outEax = (u32)o[0];
    return true;
}
// A fan exists when its speed reads. Its full speed is the highest nominal speed over the speed states
// (ebx = fan | state << 8; Linux dell-smm-hwmon asks states 0 to 3).
static bool dell_fan_speed(u32 idx, u32* raw) {
    u32 v = 0;
    if (!dell_req(0x02A3, idx, &v) || (v & 0xFFFF) == 0xFFFF) return false;
    *raw = v & 0xFFFF;
    return true;
}
static u32 dell_fan_nominal_max(u32 idx) {
    u32 best = 0;
    for (u32 st = 0; st <= 3; st++) {
        u32 v = 0;
        if (dell_req(0x04A3, idx | (st << 8), &v) && (v & 0xFFFF) != 0xFFFF && (v & 0xFFFF) > best) best = v & 0xFFFF;
    }
    return best;
}
static bool dell_temp(u32 idx, int* c) {
    u32 v = 0;
    if (!dell_req(0x10A3, idx, &v) || (v & 0xFFFF) == 0xFFFF) return false;
    u32 b = v & 0xFF;
    if (b == 0x99 || b > 127) return false;   // 0x99: sensor busy; the next sample tries again
    *c = (int)b;
    return true;
}

void dell_smm_sample(DellSmm& d) {
    mem_zero(&d, sizeof d);
    d.fanN = 0; d.tempN = 0;
    if (g_dsmState == 0) {
        g_dsmState = 2;
        if (FX.lib && FX.exec) {
            wchar_t ignore[220]; bool missing = false;
            g_dsm = module_load(L"DellSMM", ignore, 220, &missing);
            if (g_dsm) g_dsmState = 1;
        }
    }
    if (g_dsmState != 1) return;
    if (g_dfanN < 0) {                 // find the fans and sensors once
        g_dfanN = 0; g_dtempN = 0;
        for (u32 i = 0; i < 4; i++) { u32 r; if (dell_fan_speed(i, &r)) { g_dfanMax[g_dfanN] = dell_fan_nominal_max(i); g_dfanIdx[g_dfanN++] = (int)i; } }
        for (u32 i = 0; i < 8; i++) { int c; if (dell_temp(i, &c)) g_dtempIdx[g_dtempN++] = (int)i; }
    }
    d.present = true;
    d.fanN = g_dfanN; d.tempN = g_dtempN;
    for (int i = 0; i < g_dfanN; i++) {
        u32 r = 0; int p = -1;
        if (g_dfanMax[i] && dell_fan_speed((u32)g_dfanIdx[i], &r)) { u32 q = r * 100u / g_dfanMax[i]; p = q > 100 ? 100 : (int)q; }
        d.fanPct[i] = p;
    }
    for (int i = 0; i < g_dtempN; i++) { int c = -1; if (!dell_temp((u32)g_dtempIdx[i], &c)) c = -1; d.tempC[i] = c; }
}

// ---------------------------------------------------------------- per-core work
struct Pin { GROUP_AFFINITY old; bool saved; };
static bool pin_to(int lp, Pin& p) {
    GROUP_AFFINITY ga; mem_zero(&ga, sizeof ga);
    ga.Group = (WORD)(lp / 64); ga.Mask = 1ull << (lp % 64);
    GROUP_AFFINITY prev;
    if (!SetThreadGroupAffinity(GetCurrentThread(), &ga, &prev)) return false;
    if (!p.saved) { p.old = prev; p.saved = true; }
    return true;
}
static void unpin(Pin& p) { if (p.saved) SetThreadGroupAffinity(GetCurrentThread(), &p.old, 0); p.saved = false; }

// ---------------------------------------------------------------- MSI embedded controller (read only)
// The LpcACPIEC module only passes ports 0x62 (data) and 0x66 (command / status). The ACPI EC protocol runs here:
// wait for the input buffer to empty (status bit 1), send 0x80 (read) to 0x66, send the address to 0x62, wait for the
// output buffer to fill (status bit 0), read 0x62. Windows' own ACPI driver uses the same controller, so the whole
// exchange is held under the named mutex the module documents and has a hard time limit.
static HANDLE g_ec;
static int g_ecState;                  // 0 not tried, 1 loaded, 2 unavailable
static bool ec_in(u64 port, u32* v) {
    u64 in[1] = {port}, o[1] = {0}; SIZE_T got = 0;
    if (FX.exec(g_ec, "ioctl_pio_read", in, 1, o, 1, &got) < 0 || got != 1) return false;
    *v = (u32)(o[0] & 0xFF); return true;
}
static bool ec_out(u64 port, u32 v) {
    u64 in[2] = {port, (u64)v}, o[1] = {0}; SIZE_T got = 0;
    return FX.exec(g_ec, "ioctl_pio_write", in, 2, o, 0, &got) >= 0;
}
static bool ec_wait(u32 mask, bool wantSet, ULONGLONG deadline) {
    for (int spins = 0;; spins++) {
        u32 st;
        if (!ec_in(0x66, &st)) return false;
        if (((st & mask) != 0) == wantSet) return true;
        if (GetTickCount64() > deadline) return false;
        if (spins > 10) Sleep(1);   // don't hammer the status port
    }
}
static bool ec_read_reg(u32 addr, u8* v, ULONGLONG deadline) {
    u32 b;
    if (!ec_wait(0x02, false, deadline) || !ec_out(0x66, 0x80)) return false;
    if (!ec_wait(0x02, false, deadline) || !ec_out(0x62, addr)) return false;
    if (!ec_wait(0x01, true, deadline) || !ec_in(0x62, &b)) {
        // The address went out but the answer was late. Leave the controller tidy: if the byte shows up shortly, take it so it
        // isn't left in the output buffer for Windows' driver to find.
        Sleep(30);
        u32 st; if (ec_in(0x66, &st) && (st & 0x01)) ec_in(0x62, &b);
        return false;
    }
    *v = (u8)b; return true;
}
// Windows' own ACPI driver (and MSI Center's service) talk to the same controller and don't take our mutex, so a read can come
// back with another exchange's byte. A value counts only when two reads in a row agree.
static bool ec_read_stable(u32 addr, u8* v, ULONGLONG deadline, bool* flaky) {
    *flaky = false;
    for (int t = 0; t < 2; t++) {
        u8 a, b;
        if (!ec_read_reg(addr, &a, deadline)) return false;
        if (!ec_read_reg(addr, &b, deadline)) return false;
        if (a == b) { *v = a; return true; }
    }
    *flaky = true; return false;
}
// ACPI EC write: 0x81 to the command port, the address, then the data, each after the input buffer has emptied.
static bool ec_write_reg(u32 addr, u32 val, ULONGLONG deadline) {
    if (!ec_wait(0x02, false, deadline) || !ec_out(0x66, 0x81)) return false;
    if (!ec_wait(0x02, false, deadline) || !ec_out(0x62, addr)) return false;
    if (!ec_wait(0x02, false, deadline) || !ec_out(0x62, val)) return false;
    return ec_wait(0x02, false, deadline);
}
static HANDLE ec_lock(wchar_t* why, int cap, int* rc) {
    if (g_ecState != 1) { WB w(why, cap); w.s(L"Read the controller first (the PawnIO module has to load)."); *rc = -1; return 0; }
    HANDLE mtx = CreateMutexW(0, FALSE, L"Global\\Access_EC");
    if (mtx) {
        DWORD r = WaitForSingleObject(mtx, 500);
        if (r != WAIT_OBJECT_0 && r != 0x80UL) { CloseHandle(mtx); WB w(why, cap); w.s(L"The controller was busy (another program holds it). Try again."); *rc = -2; return 0; }
    }
    *rc = 0; return mtx ? mtx : (HANDLE)1;
}
static void ec_unlock(HANDLE m) { if (m && m != (HANDLE)1) { ReleaseMutex(m); CloseHandle(m); } }
// Reads the register, lets `fn` pick the new value, writes it and checks it by reading again.
static int ec_change(u32 addr, u8 newVal, u8 keepMask, bool (*valid)(u8), wchar_t* why, int cap) {
    int rc; HANDLE m = ec_lock(why, cap, &rc); if (!m) return rc;
    ULONGLONG deadline = GetTickCount64() + 3000;
    u8 cur = 0, back = 0; int res = 0;
    bool flaky;
    if (!ec_read_stable(addr, &cur, deadline, &flaky)) { res = flaky ? -6 : -3; if (flaky) { WB w(why, cap); w.s(L"The controller's value kept changing (MSI Center or Windows is using it). Nothing was written; try again."); } }
    else if (valid && !valid(cur)) { res = -7; WB w(why, cap); w.s(L"The controller holds 0x").hex(cur, 2).s(L" here, which OSOVR hasn't seen on this firmware. Nothing was written."); }
    else {
        u8 want = (u8)((cur & keepMask) | (newVal & ~keepMask));
        if (!ec_write_reg(addr, want, deadline) || !ec_read_stable(addr, &back, deadline, &flaky)) res = -4;
        else if (back != want) { res = -5; WB w(why, cap); w.s(L"The controller didn't keep the change (wrote 0x").hex(want, 2).s(L", it reads 0x").hex(back, 2).s(L")."); }
    }
    ec_unlock(m);
    if (res == -3 || res == -4) { WB w(why, cap); w.s(L"The controller stopped answering."); }
    if (res == 0) why[0] = 0;
    return res;
}
static bool boost_valid(u8 cur) { u8 lo = cur & 0x7F; return lo == 0x02 || lo == 0x06; }   // the only values seen at 0x98 (0x02; 0x86 with boost on)
int full_msi_set_shift(int which, wchar_t* why, int cap) {
    return ec_change(MSIEC_SHIFT, which == 2 ? MSIEC_SHIFT_TURBO : which == 0 ? MSIEC_SHIFT_ECO : MSIEC_SHIFT_COMFORT, 0x00, 0, why, cap);
}
int full_msi_set_boost(int on, wchar_t* why, int cap) {
    return ec_change(MSIEC_BOOST, on ? 0x80 : 0x00, 0x7F, boost_valid, why, cap);
}
static bool fanmode_valid(u8 cur) { return cur == MSIEC_FAN_AUTO || cur == MSIEC_FAN_ADV; }
int full_msi_set_fanmode(int adv, wchar_t* why, int cap) {
    return ec_change(MSIEC_FANMODE, adv ? MSIEC_FAN_ADV : MSIEC_FAN_AUTO, 0x00, fanmode_valid, why, cap);
}
static bool ec_read_retry(u32 a, u8* v, ULONGLONG deadline) {
    bool fl;
    for (int t = 0; t < 3; t++) {
        if (t) Sleep(60);
        if (ec_read_stable(a, v, GetTickCount64() + 250, &fl)) return true;
        if (GetTickCount64() > deadline) break;
    }
    return false;
}
int full_msi_write_curve(const u8 spd[2][MSIEC_CURVE_N], wchar_t* why, int cap) {
    int rc; HANDLE m = ec_lock(why, cap, &rc); if (!m) return rc;
    ULONGLONG deadline = GetTickCount64() + 15000;
    static MsiEc cur, nxt;
    mem_zero(&cur, sizeof cur);
    int res = 0;
    u8 want[48]; u32 nw = 0;
    for (u32 a = 0xA0; a < 0xAC; a++) want[nw++] = (u8)a;
    want[nw++] = MSIEC_SHIFT; want[nw++] = MSIEC_BOOST; want[nw++] = MSIEC_FANMODE;
    nw += msiec_curve_wanted(want + nw, 48 - nw);
    for (u32 k = 0; k < nw && !res; k++) {
        if (k) Sleep(10);
        u8 v; if (ec_read_retry(want[k], &v, deadline)) { cur.r[want[k]] = v; cur.have[want[k]] = true; } else res = -3;
    }
    if (res) { WB w(why, cap); w.s(L"The controller was busy, so nothing was written. Close MSI Center and try again."); }
    else if (!msiec_write_known(cur)) { res = -7; WB w(why, cap); w.s(L"This isn't the firmware OSOVR checked the fan curve on. Nothing was written."); }
    else if (!fanmode_valid(cur.r[MSIEC_FANMODE]) || !msiec_curve_ok(cur, false) || !msiec_curve_ok(cur, true)) { res = -7; WB w(why, cap); w.s(L"The controller's fan values don't look like the ones OSOVR expects. Nothing was written."); }
    else {
        nxt = cur;
        for (int g = 0; g < 2; g++) for (u32 i = 0; i < MSIEC_CURVE_N; i++) nxt.r[(g ? MSIEC_GPU_SPD0 : MSIEC_CPU_SPD0) + i] = spd[g][i];
        if (!msiec_curve_safe(cur, nxt)) { res = -8; WB w(why, cap); w.s(L"That curve isn't allowed (speeds must not fall as it gets hotter, and stay above OSOVR's minimum for each temperature). Nothing was written."); }
    }
    if (!res) {
        u8 done[16]; u32 nd = 0; bool bad = false;
        for (int g = 0; g < 2 && !bad; g++) for (u32 i = 1; i + 1 < MSIEC_CURVE_N && !bad; i++) {
            u32 a = (g ? MSIEC_GPU_SPD0 : MSIEC_CPU_SPD0) + i;
            if (cur.r[a] == nxt.r[a]) continue;
            done[nd++] = (u8)a;
            u8 back = 0xFF; Sleep(20);
            if (!ec_write_reg(a, nxt.r[a], deadline) || !ec_read_retry(a, &back, deadline) || back != nxt.r[a]) bad = true;
        }
        if (bad) {
            for (u32 k = 0; k < nd; k++) { Sleep(20); ec_write_reg(done[k], cur.r[done[k]], GetTickCount64() + 1000); }
            res = -5; WB w(why, cap); w.s(L"The controller didn't keep a change, so OSOVR put the points it had touched back. Check the curve below.");
        }
    }
    ec_unlock(m);
    if (res == 0) why[0] = 0;
    return res;
}
static int ec_read_list(MsiEc& e, const u8* want, u32 nw, wchar_t* why, int cap) {
    mem_zero(&e, sizeof e);
    if (g_ecState == 0) {
        g_ecState = 2;
        if (FX.lib && FX.exec) {
            bool missing = false;
            g_ec = module_load(L"LpcACPIEC", why, cap, &missing);
            if (g_ec) g_ecState = 1;
        } else { WB w(why, cap); w.s(L"Full mode isn't running."); }
    }
    if (g_ecState != 1) { if (!why[0]) { WB w(why, cap); w.s(L"The LpcACPIEC module didn't load."); } return -1; }
    HANDLE mtx = CreateMutexW(0, FALSE, L"Global\\Access_EC");
    if (mtx) {
        DWORD r = WaitForSingleObject(mtx, 500);   // WAIT_ABANDONED also means we own it now
        if (r != WAIT_OBJECT_0 && r != 0x80UL /*WAIT_ABANDONED*/) { CloseHandle(mtx); WB w(why, cap); w.s(L"The controller was busy (another program holds it). Try again."); return -2; }
    }
    ULONGLONG overall = GetTickCount64() + 8000 + nw * 20;
    u32 failed = 0;
    // Only the registers OSOVR uses (17), one at a time with a short pause so Windows' own driver gets its turns.
    for (u32 k = 0; k < nw; k++) {
        u32 a = want[k];
        if (k) Sleep(15);
        // Each register gets up to three tries of a quarter second each; a busy controller (Windows or MSI Center using it)
        // costs a register, not the whole read.
        bool got = false, flaky = false; u8 v = 0;
        for (int t = 0; t < 3 && !got && GetTickCount64() < overall; t++) {
            if (t) Sleep(60);
            got = ec_read_stable(a, &v, GetTickCount64() + 250, &flaky);
        }
        if (got) { e.r[a] = v; e.have[a] = true; e.got++; }
        else { failed++; if (flaky) e.unstable++; }
    }
    if (mtx) { ReleaseMutex(mtx); CloseHandle(mtx); }
    e.ok = failed == 0;
    if (failed) { WB w(why, cap); w.s(L"The controller was busy: ").u(failed).s(L" of ").u(nw).s(L" registers couldn't be read. Press the button again (it's the same controller that Windows and MSI Center use)."); return -3; }
    why[0] = 0;
    return 0;
}

int full_msi_ec_read(MsiEc& e, wchar_t* why, int cap) { u8 want[24]; u32 nw = msiec_wanted(want, 24); return ec_read_list(e, want, nw, why, cap); }
int full_msi_curve_read(MsiEc& e, wchar_t* why, int cap) { u8 want[40]; u32 nw = msiec_curve_wanted(want, 40); return ec_read_list(e, want, nw, why, cap); }

// ---------------------------------------------------------------- start / stop
void full_stop() {
    bool spdDone = spd_stop();   // if the SPD worker is somehow still running, it keeps its handle and the library
    if (FX.smu && FX.close) { FX.close(FX.smu); FX.smu = 0; }
    if (FX.lpc && FX.close) { FX.close(FX.lpc); FX.lpc = 0; }
    if (FX.isaMutex) { CloseHandle(FX.isaMutex); FX.isaMutex = 0; }
    if (FX.cpu && FX.close) FX.close(FX.cpu);
    if (FX.mchbar && FX.close) FX.close(FX.mchbar);
    if (spdDone && FX.smb && FX.close) FX.close(FX.smb);
    if (g_dsm && FX.close) FX.close(g_dsm);
    g_dsm = 0; g_dsmState = 0; g_dfanN = -1; g_dtempN = -1;
    if (g_ec && FX.close) FX.close(g_ec);
    g_ec = 0; g_ecState = 0;
    if (spdDone && FX.smbMutex) CloseHandle(FX.smbMutex);
    if (FX.pciMutex) CloseHandle(FX.pciMutex);
    if (spdDone && FX.lib) FreeLibrary(FX.lib);
    mem_zero(&FX, sizeof FX);
}

void full_start(const CpuInfo& c, bool pawnioInstalled, bool elevated, FullInfo& f) {
    full_stop();
    mem_zero(&f, sizeof f);
    f.intel = c.isIntel; f.amd = c.isAmd;
    if (!pawnioInstalled) { f.state = FS_NO_PAWNIO; return; }
    if (!elevated) { f.state = FS_NO_ADMIN; return; }
    if (!c.isIntel && !c.isAmd) { f.state = FS_UNSUPPORTED; WB w(f.detail, 220); w.s(L"Full mode reads Intel and AMD processors; this one is neither."); return; }
    if (c.isAmd && (c.family < 0x17 || c.family > 0x1A)) { f.state = FS_UNSUPPORTED; WB w(f.detail, 220); w.s(L"Full mode reads AMD Ryzen (Zen) and newer processors."); return; }
    if (!lib_load(f.detail, 220)) { f.state = FS_NO_LIB; return; }
    if (FX.version) { ULONG v = 0; if (FX.version(&v) >= 0) f.pawnioVersion = v; }
    FX.intel = c.isIntel; FX.family = c.family; FX.model = c.model;
    bool missing = false;
    FX.cpu = module_load(c.isIntel ? L"IntelMSR" : L"AMDFamily17", f.detail, 220, &missing);
    if (!FX.cpu) { f.state = missing ? FS_NO_MODULES : FS_FAILED; return; }

    u64 v = 0;
    if (c.isIntel) {
        f.tjMax = rdmsr(MSR_IA32_TEMPERATURE_TARGET, &v) ? intel_tjmax(v) : 0;
        if (f.tjMax < 50 || f.tjMax > 130) f.tjMax = 100;   // not reported: 100 is the usual value
        if (rdmsr(MSR_RAPL_POWER_UNIT, &v)) { f.powerUnitW = rapl_power_unit(v); f.energyUnitJ = rapl_energy_unit(v); }
        if (f.powerUnitW > 0 && rdmsr(MSR_PKG_POWER_LIMIT, &v)) { f.haveLimits = true; f.limitRaw = f.origLimitRaw = v; }
        // Optional: the firmware's copy of the limits in the memory controller (MCHBAR + 0x59A0).
        bool m = false; wchar_t ignore[220];
        FX.mchbar = module_load(L"IntelMCHBAR", ignore, 220, &m);
        if (FX.mchbar && f.powerUnitW > 0 && call1(FX.mchbar, "ioctl_read_qword", 0x59A0, &v)) {
            PowerLimits p = intel_decode_limits(v, f.powerUnitW);
            if (p.pl1W >= 1 && p.pl1W <= 4096) { f.haveMmio = true; f.mmioLimitRaw = v; }
        }
    } else {
        if (rdmsr(MSR_AMD_PWR_UNIT, &v)) f.energyUnitJ = rapl_energy_unit(v);
        FX.pciMutex = CreateMutexW(0, FALSE, L"Global\\Access_PCI");
        f.tctlOffset = amd_tctl_offset(c.brand);
        f.svi2 = amd_vid_is_svi2(c.family, c.model);
        f.ccdBase = amd_ccd_temp_base(c.family, c.model);
        if (f.ccdBase) for (int i = 0; i < 8; i++) {
            u32 r = 0; double t;
            if (smn_read(f.ccdBase + 4u * (u32)i, &r) && amd_ccd_temp(r, &t)) f.ccdIndex[f.ccdCount++] = i;
        }
    }
    f.state = FS_ON;
}

// ---------------------------------------------------------------- sampling
static void sample_power(FullInfo& f, FullLive& l, u32 reg) {
    u64 v = 0;
    if (f.energyUnitJ <= 0 || !rdmsr(reg, &v)) return;
    u64 now = GetTickCount64(); u32 e = (u32)v;
    if (FX.haveEnergy && now > FX.lastEnergyTick) {
        double s = (double)(now - FX.lastEnergyTick) / 1000.0;
        double w = rapl_delta_joules(FX.lastEnergy, e, f.energyUnitJ) / s;
        if (w >= 0 && w < 2000) { l.powerOk = true; l.pkgW = w; }
    }
    FX.lastEnergy = e; FX.lastEnergyTick = now; FX.haveEnergy = true;
}

void full_sample(const CpuInfo& c, FullInfo& f, FullLive& l, bool perCore) {
    mem_zero(&l, sizeof l);
    if (f.state != FS_ON || !FX.cpu) return;
    l.ok = true; l.hottestCore = -1;
    u64 v = 0; double t = 0;
    int maxE = 0; for (int i = 0; i < c.coreCount; i++) if (c.core[i].effClass > maxE) maxE = c.core[i].effClass;

    if (FX.intel) {
        if (rdmsr(MSR_IA32_PACKAGE_THERM_STATUS, &v) && intel_dts_temp(v, f.tjMax, &t)) { l.pkgTempOk = true; l.pkgTemp = t; }
        sample_power(f, l, MSR_PKG_ENERGY_STATUS);
        if (perCore && c.coreCount > 0) {
            Pin pin; mem_zero(&pin, sizeof pin);
            int temps = 0, clocks = 0;
            for (int i = 0; i < c.coreCount && i < MAX_CORES; i++) {
                if (!c.core[i].lpCount || !pin_to(c.core[i].lp[0], pin)) continue;
                if (rdmsr(MSR_IA32_THERM_STATUS, &v) && intel_dts_temp(v, f.tjMax, &t)) {
                    l.coreTemp[i] = t; temps++;
                    if (l.hottestCore < 0 || t > l.hottest) { l.hottest = t; l.hottestCore = i; }
                }
                if (rdmsr(MSR_IA32_PERF_STATUS, &v)) {
                    l.coreMHz[i] = intel_ratio_mhz(v, 100.0); clocks++;
                    double vid = intel_vid_volts(v);
                    if (vid > 0.2 && vid < 2.0) {
                        l.coreVid[i] = vid;
                        bool perf = !c.hybrid || c.core[i].effClass == maxE;
                        if (perf) { if (vid > l.vidP) l.vidP = vid; } else if (vid > l.vidE) l.vidE = vid;
                        l.vidOk = true;
                    }
                }
            }
            unpin(pin);
            l.coreTempOk = temps > 0; l.clocksOk = clocks > 0;
        }
    } else {
        u32 r = 0;
        if (smn_read(SMN_THM_TCON_CUR_TMP, &r)) { l.pkgTempOk = true; l.pkgTemp = amd_tctl(r) - f.tctlOffset; }
        for (int k = 0; k < f.ccdCount; k++)
            if (smn_read(f.ccdBase + 4u * (u32)f.ccdIndex[k], &r) && amd_ccd_temp(r, &t)) l.ccdTemp[l.ccdN++] = t;
        sample_power(f, l, MSR_AMD_PKG_ENERGY_STAT);
        if (perCore && c.coreCount > 0) {
            Pin pin; mem_zero(&pin, sizeof pin);
            int clocks = 0;
            for (int i = 0; i < c.coreCount && i < MAX_CORES; i++) {
                if (!c.core[i].lpCount || !pin_to(c.core[i].lp[0], pin)) continue;
                // Zen 3 and older: the active P-state's definition gives the clock and voltage. Zen 4 and newer
                // (family 1Ah) report the clock in the hardware P-state status register instead.
                if (FX.family >= 0x1A) {
                    if (rdmsr(MSR_AMD_HW_PSTATE_STATUS, &v)) {
                        double mhz = amd_pstate_mhz(v, FX.family);
                        if (mhz > 0 && mhz < 10000) { l.coreMHz[i] = mhz; clocks++; }
                    }
                } else {
                    u64 st = 0, def = 0;
                    if (rdmsr(MSR_AMD_PSTATE_STATUS, &st) &&
                        rdmsr(MSR_AMD_PSTATE_DEF0 + (u32)(st & 7), &def) && (def >> 63)) {
                        double mhz = amd_pstate_mhz(def, FX.family);
                        if (mhz > 0 && mhz < 10000) { l.coreMHz[i] = mhz; clocks++; }
                        if (f.svi2) { double vid = amd_vid_volts(def); if (vid > 0.2 && vid < 1.6 && vid > l.vidP) { l.vidP = vid; l.vidOk = true; } }
                    }
                }
            }
            unpin(pin);
            l.clocksOk = clocks > 0;
        }
    }
}

// ---------------------------------------------------------------- Intel power limits
int full_write_limit_raw(FullInfo& f, u64 raw) {
    if (f.state != FS_ON || !FX.intel || !f.haveLimits) return -1;
    if (intel_decode_limits(f.limitRaw, f.powerUnitW).locked) return -2;
    u64 in[2] = {MSR_PKG_POWER_LIMIT, raw}; SIZE_T got = 0;
    HRESULT hr = FX.exec(FX.cpu, "ioctl_write_msr", in, 2, 0, 0, &got);
    u64 now = 0;
    if (rdmsr(MSR_PKG_POWER_LIMIT, &now)) f.limitRaw = now;
    if (hr < 0) return (int)hr;
    const u64 fields = 0x7FFFull | (0x7FFFull << 32);
    return (now & fields) == (raw & fields) ? 0 : -3;   // -3: the processor kept its own values
}
int full_set_limits(FullInfo& f, double pl1W, double pl2W) {
    if (f.powerUnitW <= 0) return -1;
    return full_write_limit_raw(f, intel_encode_limits(f.limitRaw, f.powerUnitW, pl1W, pl2W));
}

// ---------------------------------------------------------------- AMD socket limits and PBO scalar (SMU mailbox)
static bool smu_cmd(u32 cmd, u32 arg, u32* res) {
    u64 in[7] = {cmd, arg, 0, 0, 0, 0, 0}, out[6] = {}; SIZE_T got = 0;
    HRESULT hr = FX.exec(FX.smu, "ioctl_send_smu_command", in, 7, out, 6, &got);
    if (hr < 0) return false;
    if (res) *res = (u32)out[0];
    return true;
}
static bool smu_send(u32 cmd, u32 arg) { return smu_cmd(cmd, arg, 0); }
// Loads RyzenSMU on first use and checks it before anything is written. Returns 0 when ready.
static int smu_ensure(FullInfo& f, const SmuLimitSet& set, wchar_t* why, int cap) {
    if (f.state != FS_ON || !FX.cpu || FX.intel || !set.ok) return -1;
    if (FX.smu) return 0;
    bool missing = false;
    FX.smu = module_load(L"RyzenSMU", why, cap, &missing);
    if (!FX.smu) return missing ? -2 : -1;
    // Version query doubles as a sanity check that the mailbox answers before any limit is written.
    u64 in[1] = {0}, out[1] = {}; SIZE_T got = 0;
    if (FX.pciMutex) WaitForSingleObject(FX.pciMutex, 200);
    HRESULT hr = FX.exec(FX.smu, "ioctl_get_smu_version", in, 0, out, 1, &got);
    if (FX.pciMutex) ReleaseMutex(FX.pciMutex);
    if (hr < 0) { FX.close(FX.smu); FX.smu = 0; WB w(why, cap); w.s(L"The SMU didn't answer its version query, so nothing was written."); return (int)hr; }
    f.smuVersion = (u32)out[0];
    // The module works out its own codename (it also tells Raphael from Dragon Range, which CPUID alone can't).
    // Only write when it agrees with what this app expected, so a mix-up can't send the wrong generation's commands.
    u64 cn = 0xFFFF; SIZE_T got2 = 0; u64 none[1] = {0};
    HRESULT hr2 = FX.exec(FX.smu, "ioctl_get_code_name", none, 0, &cn, 1, &got2);
    if (hr2 < 0 || (int)cn != set.codename) {
        FX.close(FX.smu); FX.smu = 0; WB w(why, cap);
        w.s(L"The SMU module identifies this processor differently than OSOVR expected (it may be a laptop-class variant), so nothing was written.");
        return -1;
    }
    f.smuReady = true;
    return 0;
}
int full_amd_limits_apply(FullInfo& f, u32 family, u32 model, int pptW, int tdcA, int edcA, wchar_t* why, int cap) {
    SmuLimitSet set = smu_limit_set(family, model);
    int r = smu_ensure(f, set, why, cap); if (r) return r;
    smu_sanitize(set, &pptW, &tdcA, &edcA);
    if (FX.pciMutex && WaitForSingleObject(FX.pciMutex, 500) != WAIT_OBJECT_0) { WB w(why, cap); w.s(L"Another tool is using the PCI bus right now. Try again."); return -1; }
    bool a = smu_send(set.cmdPpt, smu_mw(pptW)) || smu_send(set.cmdPpt, smu_mw(pptW));   // one retry: the mailbox can be busy
    bool b = a && smu_send(set.cmdTdc, smu_ma(tdcA));
    bool c = b && smu_send(set.cmdEdc, smu_ma(edcA));
    if (FX.pciMutex) ReleaseMutex(FX.pciMutex);
    if (!c) { WB w(why, cap); w.s(!a ? L"The SMU rejected the power limit." : !b ? L"The SMU rejected the TDC limit (power limit was applied)." : L"The SMU rejected the EDC limit (power and TDC limits were applied)."); return -3; }
    return 0;
}
// PBO scalar (Ryzen 3000 / 5000 only): readable, so the write is checked by reading it back.
int full_amd_scalar_get(FullInfo& f, u32 family, u32 model, int* x, wchar_t* why, int cap) {
    SmuLimitSet set = smu_limit_set(family, model);
    if (!set.cmdScalarGet) return -1;
    int r = smu_ensure(f, set, why, cap); if (r) return r;
    if (FX.pciMutex && WaitForSingleObject(FX.pciMutex, 500) != WAIT_OBJECT_0) return -1;
    u32 v = 0; bool ok = smu_cmd(set.cmdScalarGet, 0, &v);
    if (FX.pciMutex) ReleaseMutex(FX.pciMutex);
    if (!ok) return -3;
    *x = smu_scalar_norm(v);
    return *x >= 1 && *x <= 10 ? 0 : -4;   // anything else isn't a scalar reading
}
int full_amd_scalar_set(FullInfo& f, u32 family, u32 model, int x, wchar_t* why, int cap) {
    SmuLimitSet set = smu_limit_set(family, model);
    if (!set.cmdScalarSet) return -1;
    int r = smu_ensure(f, set, why, cap); if (r) return r;
    x = smu_clampi(x, 1, 10);
    if (FX.pciMutex && WaitForSingleObject(FX.pciMutex, 500) != WAIT_OBJECT_0) { WB w(why, cap); w.s(L"Another tool is using the PCI bus right now. Try again."); return -1; }
    bool ok = smu_send(set.cmdScalarSet, (u32)x * 100u);
    u32 v = 0; bool rd = ok && smu_cmd(set.cmdScalarGet, 0, &v);
    if (FX.pciMutex) ReleaseMutex(FX.pciMutex);
    if (!ok) { WB w(why, cap); w.s(L"The SMU rejected the PBO scalar."); return -3; }
    if (!rd || smu_scalar_norm(v) != x) { WB w(why, cap); w.s(L"The SMU accepted the scalar but reads back a different value, so it may not have taken effect (PBO may be off in the BIOS)."); return -5; }
    return 0;
}

// ---------------------------------------------------------------- MP1 mailbox and Curve Optimizer (Ryzen 7000 / 9000)
// The RyzenSMU module only drives one mailbox, but it lets us read and write the mailbox registers (0x3B10***). The
// MP1 mailbox is the same on Zen 3, 4 and 5 (ZenStates-Core): message 0x3B10530, response 0x3B1057C, arguments 0x3B109C4.
// The caller holds the PCI mutex.
static bool smu_reg_rd(u32 a, u32* v) {
    u64 in[1] = {a}, out[1] = {}; SIZE_T got = 0;
    if (FX.exec(FX.smu, "ioctl_read_smu_register", in, 1, out, 1, &got) < 0) return false;
    *v = (u32)out[0]; return true;
}
static bool smu_reg_wr(u32 a, u32 v) {
    u64 in[2] = {a, v}; SIZE_T got = 0;
    return FX.exec(FX.smu, "ioctl_write_smu_register", in, 2, 0, 0, &got) >= 0;
}
static bool mp1_wait(u32 rsp) {
    for (int i = 0; i < 8000; i++) { u32 v = 0; if (smu_reg_rd(rsp, &v) && v != 0) return true; }
    return false;
}
static bool mp1_cmd(u32 msg, u32 arg0) {
    const u32 MSG = 0x3B10530, RSP = 0x3B1057C, ARG = 0x3B109C4;
    if (!mp1_wait(RSP)) return false;                    // a previous command is still running
    if (!smu_reg_wr(RSP, 0)) return false;
    for (int i = 0; i < 6; i++) if (!smu_reg_wr(ARG + 4u * (u32)i, i == 0 ? arg0 : 0)) return false;
    if (!smu_reg_wr(MSG, msg)) return false;
    if (!mp1_wait(RSP)) return false;
    u32 st = 0; return smu_reg_rd(RSP, &st) && st == 1;   // 1 = OK
}
static bool co_read(const SmuLimitSet& set, int* m) {
    u32 raw = 0;
    if (!smu_cmd(set.cmdCoGet, 0, &raw)) return false;   // core mask 0: CCD 0, core 0
    int v = smu_co_decode(raw);
    if (v < set.coMin || v > set.coMax) return false;
    *m = v; return true;
}
static bool pci_lock() { return !FX.pciMutex || WaitForSingleObject(FX.pciMutex, 1000) == WAIT_OBJECT_0; }
static void pci_unlock() { if (FX.pciMutex) ReleaseMutex(FX.pciMutex); }

int full_amd_co_get(FullInfo& f, u32 family, u32 model, int* margin, wchar_t* why, int cap) {
    SmuLimitSet set = smu_limit_set(family, model);
    if (!set.mp1CoAll) return -1;
    int r = smu_ensure(f, set, why, cap); if (r) return r;
    if (!pci_lock()) return -1;
    bool ok = co_read(set, margin);
    pci_unlock();
    return ok ? 0 : -4;
}
// Sets the same Curve Optimizer offset on every core, then reads core 0 back. If the read-back differs, the previous
// value is written again.
int full_amd_co_set_all(FullInfo& f, u32 family, u32 model, int margin, wchar_t* why, int cap) {
    SmuLimitSet set = smu_limit_set(family, model);
    if (!set.mp1CoAll) return -1;
    int r = smu_ensure(f, set, why, cap); if (r) return r;
    margin = smu_clampi(margin, set.coMin, set.coMax);
    if (!pci_lock()) { WB w(why, cap); w.s(L"Another tool is using the PCI bus right now. Try again."); return -1; }
    int prev = 0, got = 0; int rc = 0;
    if (!co_read(set, &prev)) { WB w(why, cap); w.s(L"The current Curve Optimizer value couldn't be read, so nothing was changed."); rc = -4; }
    else if (!mp1_cmd(set.mp1CoAll, smu_co_arg(margin))) { WB w(why, cap); w.s(L"The SMU rejected the Curve Optimizer change."); rc = -3; }
    else if (!co_read(set, &got) || got != margin) {
        mp1_cmd(set.mp1CoAll, smu_co_arg(prev));
        WB w(why, cap); w.s(L"The SMU accepted the change but reads back a different value, so the previous value was put back."); rc = -5;
    }
    pci_unlock();
    return rc;
}
// Fused (stock) PPT and TDC, Ryzen 7000 / 9000. Can be locked on some boards.
int full_amd_stock_read(FullInfo& f, u32 family, u32 model, int* pptW, int* tdcA, wchar_t* why, int cap) {
    SmuLimitSet set = smu_limit_set(family, model);
    if (!set.cmdFusedPpt) return -1;
    int r = smu_ensure(f, set, why, cap); if (r) return r;
    if (!pci_lock()) return -1;
    u32 a = 0, b = 0;
    bool ok = smu_cmd(set.cmdFusedPpt, 0, &a) && smu_cmd(set.cmdFusedTdc, 0, &b);
    pci_unlock();
    *pptW = smu_limit_norm(a); *tdcA = smu_limit_norm(b);
    if (!ok || !*pptW || !*tdcA) { WB w(why, cap); w.s(L"This board didn't report the stock limits (some boards lock them)."); return -4; }
    return 0;
}

// ---------------------------------------------------------------- Super I/O (LpcIO module)
// All access holds the ISA-bus mutex other monitoring tools use. Config mode is entered, the hardware-monitor base
// address is read, config mode is left again, and from then on only the monitor's own index/data ports are used.
static bool lp_out(u32 port, u32 v) { u64 in[2] = {port, v}; SIZE_T g = 0; return FX.exec(FX.lpc, "ioctl_pio_outb", in, 2, 0, 0, &g) >= 0; }
static bool lp_in(u32 port, u32* v) { u64 in[1] = {port}, o[1] = {}; SIZE_T g = 0; if (FX.exec(FX.lpc, "ioctl_pio_inb", in, 1, o, 1, &g) < 0) return false; *v = (u32)o[0] & 0xFF; return true; }
static u32 sio_rd8(u32 reg) { u64 in[1] = {reg}, o[1] = {}; SIZE_T g = 0; FX.exec(FX.lpc, "ioctl_superio_inb", in, 1, o, 1, &g); return (u32)o[0] & 0xFF; }
static u32 sio_rd16(u32 reg) { u64 in[1] = {reg}, o[1] = {}; SIZE_T g = 0; FX.exec(FX.lpc, "ioctl_superio_inw", in, 1, o, 1, &g); return (u32)o[0] & 0xFFFF; }
static void sio_wr8(u32 reg, u32 v) { u64 in[2] = {reg, v}; SIZE_T g = 0; FX.exec(FX.lpc, "ioctl_superio_outb", in, 2, 0, 0, &g); }
static bool lp_slot(int slot) { u64 in[1] = {(u64)slot}; SIZE_T g = 0; return FX.exec(FX.lpc, "ioctl_select_slot", in, 1, 0, 0, &g) >= 0; }
static bool lp_bars() { SIZE_T g = 0; return FX.exec(FX.lpc, "ioctl_find_bars", 0, 0, 0, 0, &g) >= 0; }

static u32 nct_rd(u32 base, u32 addr) {
    lp_out(base + 5, 0x4E); lp_out(base + 6, addr >> 8); lp_out(base + 5, addr & 0xFF);
    u32 v = 0; lp_in(base + 6, &v); return v;
}
static void nct_wr(u32 base, u32 addr, u32 val) {
    lp_out(base + 5, 0x4E); lp_out(base + 6, addr >> 8); lp_out(base + 5, addr & 0xFF); lp_out(base + 6, val);
}
static u32 ite_rd(u32 base, u32 reg) { lp_out(base + 5, reg); u32 v = 0; lp_in(base + 6, &v); return v; }

static bool isa_lock(DWORD ms) { return !FX.isaMutex || WaitForSingleObject(FX.isaMutex, ms) == WAIT_OBJECT_0; }
static void isa_unlock() { if (FX.isaMutex) ReleaseMutex(FX.isaMutex); }

void full_sio_probe(const FullInfo& f, SioInfo& s) {
    mem_zero(&s, sizeof s);
    s.state = 2;
    if (f.state != FS_ON || !FX.lib) { s.state = 3; WB w(s.why, 200); w.s(L"Full mode isn't running."); return; }
    if (!FX.lpc) {
        bool missing = false;
        FX.lpc = module_load(L"LpcIO", s.why, 200, &missing);
        if (!FX.lpc) { s.state = 3; return; }
        FX.isaMutex = CreateMutexW(0, FALSE, L"Global\\Access_ISABUS.HTP.Method");
    }
    if (!isa_lock(1000)) { s.state = 3; WB w(s.why, 200); w.s(L"Another tool is using the motherboard's I/O bus. Try again."); return; }
    for (int slot = 0; slot < 2 && s.state != 1; slot++) {
        const u32 port = slot ? 0x4E : 0x2E;
        if (!lp_slot(slot)) continue;
        // Nuvoton: enter with 0x87 0x87, chip ID at 0x20 / 0x21.
        lp_out(port, 0x87); lp_out(port, 0x87);
        u32 id = sio_rd8(0x20), rev = sio_rd8(0x21); int nf = 0;
        const wchar_t* nm = sio_nuvoton_chip(id, rev, &nf);
        if (nm) {
            lp_bars(); sio_wr8(0x07, 0x0B);
            u32 base = 0, again = 0;
            if (sio_rd8(0x07) == 0x0B) { base = sio_rd16(0x60); Sleep(1); again = sio_rd16(0x60); }
            u32 lock = sio_rd8(0x28); if (base == again && (lock & 0x10)) sio_wr8(0x28, lock & ~0x10u);   // hardware-monitor I/O space lock
            lp_out(port, 0xAA);
            bool vendor = base == again && base >= 0x100 && nct_rd(base, 0x804F) == 0x5C && nct_rd(base, 0x004F) == 0xA3;
            if (vendor) {
                s.state = 1; s.kind = SIO_NCT679X; s.base = base; s.tempN = nct_temp_n(); s.fanN = nf; s.canControl = true;
                s.newerPwm = nct_newer_pwm_map(nm); wcopy(s.chip, 24, nm);
                break;
            }
            continue;
        }
        lp_out(port, 0xAA);
        if (slot != 0) continue;
        // ITE: enter with 0x87 0x01 0x55 0x55 (port 0x2E only), 16-bit chip ID at 0x20.
        lp_out(port, 0x87); lp_out(port, 0x01); lp_out(port, 0x55); lp_out(port, 0x55);
        u32 cid = sio_rd16(0x20); int tn = 0;
        const wchar_t* in = sio_ite_chip(cid, &tn);
        if (in) {
            lp_bars(); sio_wr8(0x07, 0x04);
            u32 base = 0, again = 0;
            if (sio_rd8(0x07) == 0x04) { base = sio_rd16(0x60); Sleep(1); again = sio_rd16(0x60); }
            sio_wr8(0x02, 0x02);   // leave config mode
            u32 vend = base == again && base >= 0x100 ? ite_rd(base, 0x58) : 0;
            if (base == again && base >= 0x100 && (vend == 0x90 || vend == 0x7F) && (ite_rd(base, 0x00) & 0x10)) {
                s.state = 1; s.kind = SIO_ITE868X; s.base = base; s.tempN = tn; s.fanN = 6; s.canControl = false; wcopy(s.chip, 24, in);
                break;
            }
        } else if ((cid >> 8) >= 0x86 && (cid >> 8) <= 0x88) sio_wr8(0x02, 0x02);   // looked like an ITE part: leave config mode
    }
    isa_unlock();
    if (s.state == 2) { WB w(s.why, 200); w.s(L"No supported Super I/O chip (Nuvoton NCT679x, ITE IT8686/8688/8689) answered on the standard ports. Many boards use an embedded controller instead."); }
}

void full_sio_sample(const SioInfo& s, SioLive& l) {
    mem_zero(&l, sizeof l);
    if (s.state != 1 || !FX.lpc || !isa_lock(50)) return;
    l.tempN = s.tempN; l.fanN = s.fanN;
    if (s.kind == SIO_NCT679X) {
        for (int i = 0; i < s.tempN; i++) l.temp[i] = nct_temp(nct_rd(s.base, nct_temp_reg(i)), nct_rd(s.base, nct_temp_half(i)));
        for (int i = 0; i < s.fanN; i++) {
            l.rpm[i] = nct_fan_rpm(nct_rd(s.base, nct_fan_count_reg(i)), nct_rd(s.base, nct_fan_count_reg(i) + 1));
            l.duty[i] = nct_duty_pct(nct_rd(s.base, nct_pwm_out_reg(i, s.newerPwm)));
        }
    } else if (s.kind == SIO_ITE868X) {
        for (int i = 0; i < s.tempN; i++) l.temp[i] = ite_temp(ite_rd(s.base, ite_temp_reg(i)));
        for (int i = 0; i < s.fanN; i++) { l.rpm[i] = ite_fan_rpm(ite_rd(s.base, ite_fan_lo(i)), ite_rd(s.base, ite_fan_hi(i))); l.duty[i] = -1; }
    }
    isa_unlock();
    l.ok = true;
}

int full_sio_set_fan(SioInfo& s, int idx, int pct) {
    if (s.state != 1 || s.kind != SIO_NCT679X || idx < 0 || idx >= s.fanN || !FX.lpc) return -1;
    if (!isa_lock(200)) return -1;
    int rc = 0;
    if (pct < 0) {
        if (s.origSaved[idx]) { nct_wr(s.base, nct_mode_reg(idx), s.origMode[idx]); nct_wr(s.base, nct_pwm_cmd_reg(idx), s.origCmd[idx]); s.origSaved[idx] = false; }
    } else {
        if (pct < SIO_MIN_PCT) pct = SIO_MIN_PCT;
        if (!s.origSaved[idx]) { s.origMode[idx] = (u8)nct_rd(s.base, nct_mode_reg(idx)); s.origCmd[idx] = (u8)nct_rd(s.base, nct_pwm_cmd_reg(idx)); s.origSaved[idx] = true; }
        u32 pwm = nct_pwm_from_pct(pct);
        nct_wr(s.base, nct_mode_reg(idx), 0);          // manual mode
        nct_wr(s.base, nct_pwm_cmd_reg(idx), pwm);
        if (nct_rd(s.base, nct_mode_reg(idx)) != 0 || nct_rd(s.base, nct_pwm_cmd_reg(idx)) != pwm) {
            nct_wr(s.base, nct_mode_reg(idx), s.origMode[idx]); nct_wr(s.base, nct_pwm_cmd_reg(idx), s.origCmd[idx]); s.origSaved[idx] = false; rc = -5;
        }
    }
    isa_unlock();
    return rc;
}
void full_sio_restore_all(SioInfo& s) { for (int i = 0; i < 8; i++) if (s.origSaved[i]) full_sio_set_fan(s, i, -1); }
int full_sio_put_back(SioInfo& s, int idx, int mode, int cmd) {
    if (s.state != 1 || s.kind != SIO_NCT679X || idx < 0 || idx >= s.fanN || !isa_lock(200)) return -1;
    nct_wr(s.base, nct_mode_reg(idx), (u32)mode); nct_wr(s.base, nct_pwm_cmd_reg(idx), (u32)cmd);
    isa_unlock(); return 0;
}
