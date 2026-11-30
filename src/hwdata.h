// Hardware data model shared by the collectors, the UI and the report. Portable (no Windows types).
#pragma once
#include "util.h"

enum { MAX_LP = 256, MAX_CORES = 256, MAX_CACHES = 24, MAX_DIMMS = 16, MAX_GPUS = 8, MAX_FANS = 4 };

struct CacheInfo {
    int level;        // 1..3
    int type;         // 0 unified, 1 instruction, 2 data
    u32 sizeKB;
    int ways, line;
    int count;        // how many instances of this cache
    int coreKind;     // 0 shared / not hybrid, 1 performance, 2 efficient
    int sharedBy;     // logical processors per instance
};

struct CoreInfo {
    int effClass;     // higher = faster core on hybrid parts
    int lpCount;
    int lp[8];        // logical processor indices (group*64 + bit)
};

struct CpuInfo {
    wchar_t vendor[16], brand[80], codename[48], process[24], socket[32];
    u32 family, model, stepping;      // display family/model (extended folded in)
    int cores, threads, pCores, eCores;
    bool hybrid;
    u32 baseMHz, maxMHz;              // 0 = unknown
    wchar_t features[200];
    CoreInfo core[MAX_CORES]; int coreCount;
    CacheInfo cache[MAX_CACHES]; int cacheCount;
    int lpToCore[MAX_LP];
    bool isIntel, isAmd;
};

struct CpuLive {
    bool ready;                       // counters need two samples
    double lpPerf[MAX_LP];            // % processor performance (can exceed 100)
    double lpUtil[MAX_LP];            // % processor utility
    double coreMHz[MAX_CORES];
    bool coreBusy[MAX_CORES];
    int fastestCore; double fastestMHz, avgEffMHz, totalLoad; int busyCores;
};

struct Dimm {
    wchar_t locator[32], bank[32], manufacturer[48], part[48], serial[32];
    u32 sizeMB; int memType; u32 speed, confSpeed; u32 confVoltage_mV; int ranks; int formFactor;
};

struct BoardInfo {
    wchar_t sysMfr[64], sysProduct[64], boardMfr[64], boardProduct[64], boardVersion[32];
    wchar_t biosVendor[64], biosVersion[64], biosDate[24];
    wchar_t chipset[96];
    Dimm dimm[MAX_DIMMS]; int dimmCount;      // populated modules
    int slots;                                // total sockets reported
    u64 totalMB;
    bool smbiosOk;
    int chassis;                              // SMBIOS chassis type (3 desktop, 10 notebook ...), 0 unknown
};

struct OsInfo {
    wchar_t product[64], edition[32], displayVersion[16], build[24], arch[32], computer[64], installed[24], powerPlan[64];
    u32 major, minor, buildNum, ubr;
    int secureBoot;     // -1 unknown, 0 off, 1 on
    int tpm;            // 0 none, 12 = 1.2, 20 = 2.0, -1 unknown
    int hvci;           // memory integrity: -1 unknown, 0 off, 1 on
    int driverBlocklist;// -1 unknown, 0 off, 1 on
    bool elevated;
    bool pawnio;        // PawnIO driver service is installed
};
bool pawnio_check();     // re-checks whether the PawnIO service is installed

struct MemLive { u64 totalB, availB; u32 loadPct; };

struct GpuInfo {
    wchar_t name[96], vendorName[24], driverVersion[32], driverDate[24];
    u32 vendorId, deviceId, subsysId;
    u64 vramBytes;
    bool integrated;
    // NVIDIA (NVML)
    bool nv; void* nvDev;
    u32 busWidth, pcieGenMax, pcieWidthMax;
    // NVAPI (the interface MSI Afterburner uses; works on most GeForce laptops where NVML can't set offsets)
    void* nvapiGpu; int nvapiVer;        // physical GPU handle, PSTATES20 structure version that worked
    int offsetsVia;                      // 0 none, 1 NVML, 2 NVAPI
    int nvmlOffErr, nvapiOffErr;         // why each route can't set offsets (0 = fine or not tried)
    u32 maxCoreMHz;                      // top boost clock reported by the driver
    bool laptop;                         // mobile part (name says Laptop / Max-Q / Mobile)
    // tuning ranges and defaults
    bool canOffsets, canPower, canFan;
    int coreOffMin, coreOffMax, memOffMin, memOffMax;
    u32 powDefMW, powMinMW, powMaxMW;
    u32 fanCount, fanMin, fanMax;
    // Vendor tuning libraries for non-NVIDIA cards (gpuvendor.h): AMD ADL Overdrive8 or Intel IGCL.
    int vtKind;                          // VT_* (VT_NVIDIA only labels the NVIDIA route; the other routes use nv/nvapi above)
    int vtIndex;                         // AMD: ADL adapter index
    void* vtHandle; void* vtFan;         // Intel: device and first fan handles
    int vtErr;                           // why tuning isn't available (0 = fine or not tried), vendor error encoding
    bool canVolt; int voltMin, voltMax;   // Intel: GPU voltage offset in mV (negative = undervolt)
    bool vtWaived;                       // Intel: the overclocking waiver was accepted in this run
    bool powerPct;                       // the power limit is a percentage around stock, shown as such (AMD)
    int vtCoreDef, vtMemDef;             // AMD: stock top clocks, MHz (Overdrive8 stores absolute limits)
    int vtFanT0, vtFanT1, vtFanS0, vtFanS1;   // AMD: allowed fan curve temperature and speed ranges
    // Windows' own GPU readings (D3DKMT adapter perf data): any vendor's driver can fill them. Used for
    // AMD and Intel cards, and for NVIDIA when NVIDIA's library isn't available.
    bool kmt; u32 kmtAdapter; u32 luidLow; int luidHigh;
    u32 kmtFanMaxRpm;                    // 0 = not reported
    u32 kmtTempWarnDC;                   // throttle temperature in 0.1 deg C, 0 = not reported
    int kmtNodeSize, kmtNodeFails;       // engine-clock query size that works for this card (0 = not found yet)
};

// Which GpuLive values are real readings (NVIDIA's library fills them all; Windows' readings vary by driver).
enum { GV_TEMP = 1, GV_CORE = 2, GV_MEM = 4, GV_POWERW = 8, GV_POWERPCT = 16, GV_LOAD = 32, GV_FANPCT = 64,
       GV_FANRPM = 128, GV_VRAM = 256, GV_LIMIT = 512 };
struct GpuLive {
    bool ok;
    u32 have;                            // GV_* bits
    u32 fanRpm, powerPermille;           // Windows readings: fan RPM, power as tenths of a percent of the card's limit
    u32 coreMHz, memMHz, tempC, powerMW, powerLimitMW, loadPct, memLoadPct, pcieGen, pcieWidth;
    u64 vramUsed, vramTotal;
    u32 fanPct[MAX_FANS];
    int coreOff, memOff;
    int lastErr;
    bool limitOk; u64 limitReasons;      // NVIDIA: why clocks are held back (GPU_LIMIT_* bits)
};
// NVML clock limit reasons (nvmlClocksThrottleReason*)
enum : u64 { GPU_LIMIT_IDLE = 0x1, GPU_LIMIT_APP = 0x2, GPU_LIMIT_POWER = 0x4, GPU_LIMIT_HW = 0x8, GPU_LIMIT_SYNC = 0x10,
             GPU_LIMIT_SW_THERMAL = 0x20, GPU_LIMIT_HW_THERMAL = 0x40, GPU_LIMIT_POWER_BRAKE = 0x80, GPU_LIMIT_DISPLAY = 0x100 };

const wchar_t* mem_type_name(int t);
void cpu_lookup_codename(CpuInfo& c);               // fills codename/process/socket if known
void cpu_clean_brand(wchar_t* brand);
bool smbios_parse(const unsigned char* table, u32 len, BoardInfo& b);

// ---------------------------------------------------------------- laptop firmware sensors (no driver)
// Dell laptops answer two WMI interfaces in their firmware: DDV (most models since about 2020: fan RPM and
// labelled temperatures) and AWCC (G-series and Alienware: temperatures, fan RPM and thermal modes).
enum { BS_NONE, BS_DDV, BS_AWCC };
enum { BSS_STARTING, BSS_OK, BSS_ABSENT, BSS_DENIED, BSS_FAILED };
struct BoardFan  { wchar_t label[40]; int rpm, maxRpm; };      // maxRpm 0 = not reported
struct BoardTemp { wchar_t label[32]; int c; };
struct BoardSensors {
    int state;                           // BSS_*
    int source;                          // BS_* that supplies the fans and temperatures
    int fanN; BoardFan fan[8];
    int tempN; BoardTemp temp[16];
    int profN; unsigned char prof[16];   // thermal modes the firmware lists (AWCC)
    int curProf;                         // current mode ID, -1 unknown
    int gmode;                           // Dell game-shift switch: -1 not there, 0 off, 1 on (G-Mode needs it)
    int lastSetErr;                      // result of the last mode change: 0 ok, 1 refused, -1 none yet
    int setDone;                         // request ID of the last mode change the worker finished
    unsigned long long seq;              // bumps on every completed read
    unsigned long long tick;             // GetTickCount64 when it was published
};

// ---------------------------------------------------------------- full mode (PawnIO)
// Why full-mode readings are or aren't available, in the order the checks run.
enum { FS_OFF, FS_NO_PAWNIO, FS_NO_ADMIN, FS_NO_LIB, FS_NO_MODULES, FS_UNSUPPORTED, FS_FAILED, FS_ON };
struct FullInfo {
    int state; wchar_t detail[220];
    u32 pawnioVersion;                   // (major << 16) | (minor << 8) | patch
    bool intel, amd;
    int tjMax;                           // Intel throttle temperature
    int tctlOffset; u32 ccdBase; int ccdCount; int ccdIndex[8];   // AMD
    bool svi2;                           // AMD VID readable
    double energyUnitJ;
    // Intel package power limits (MSR_PKG_POWER_LIMIT)
    bool haveLimits; double powerUnitW; u64 limitRaw, origLimitRaw;
    bool haveMmio; u64 mmioLimitRaw;     // the copy firmware also keeps in the memory controller
    bool smuReady;                       // AMD: RyzenSMU module loaded and answering
    u32 smuVersion;                      // AMD SMU firmware version, 0 when unknown
};
// Dell SMM readings (DellSMM module, Dell computers only). Fan speed is a percentage of the fan's rated
// maximum, since the raw value's scale is not published. -1 marks a value that could not be read.
struct DellSmm {
    bool present;
    int fanN, fanPct[4];
    int tempN, tempC[8];
};

struct FullLive {
    bool ok;
    bool pkgTempOk; double pkgTemp;
    bool coreTempOk; double coreTemp[MAX_CORES]; double hottest; int hottestCore;
    int ccdN; double ccdTemp[8];
    bool clocksOk; double coreMHz[MAX_CORES];
    double coreVid[MAX_CORES];           // per-core VID in volts where the chip reports one (Intel), else 0
    bool vidOk; double vidP, vidE;       // E only on hybrid parts
    bool powerOk; double pkgW;
    DellSmm dell;
};

// Motherboard Super I/O (LpcIO module). state: 0 not probed, 1 found, 2 none found, 3 failed (why says why).
struct SioInfo {
    int state, kind; wchar_t chip[24], why[200];
    int tempN, fanN; bool canControl, newerPwm; u32 base;
    bool origSaved[8]; u8 origMode[8], origCmd[8];   // the BIOS's own fan setting for each fan OSOVR has taken over
};
struct SioLive {
    bool ok; int tempN, fanN;
    double temp[8];                       // -1000 where a sensor gives no reading
    int rpm[8], duty[8];                  // rpm -1: no reading; duty -1: unknown (ITE)
};

// Recommended NVIDIA offset window (see gpu_recommend in hwportable.cpp).
struct GpuRec { int coreLo, coreHi, memLo, memHi; const wchar_t* family; bool known; };
GpuRec gpu_recommend(const wchar_t* name, bool laptop);
