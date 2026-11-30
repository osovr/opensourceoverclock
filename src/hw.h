// Windows hardware collectors. Everything here is driver-free: CPUID, Windows performance counters,
// SMBIOS, the registry, Windows' GPU and energy-meter interfaces, and NVIDIA's NVML (loaded only when an
// NVIDIA card is present).
#pragma once
#include "hwdata.h"

void cpu_collect(CpuInfo& c);
bool cpu_counters_open();
void cpu_counters_sample(const CpuInfo& c, CpuLive& l);
void cpu_counters_close();

void board_collect(BoardInfo& b);
void os_collect(OsInfo& o);
void os_uptime_text(wchar_t* out, int cap);
void mem_sample(MemLive& m);

int  gpu_collect(GpuInfo* g, int max);           // returns count
enum { GL_BASIC = 1, GL_FANS = 2, GL_OFFSETS = 4, GL_PCIE = 8, GL_ALL = 15,
       GL_LIGHT = 16 };   // GL_LIGHT: only temperature and load (two NVML calls), for background readings
void gpu_sample(GpuInfo& g, GpuLive& l, int what);
bool nvml_loaded();
int  nv_set_offsets(GpuInfo& g, int coreMHz, int memMHz);   // 0 = ok, else NVML error code
int  nv_set_power(GpuInfo& g, u32 mW);
int  nv_clock_steps(GpuInfo& g, u32* out, int cap);   // supported graphics clocks (MHz, ascending) at the top memory clock; 0 = none
int  nv_lock_clock(GpuInfo& g, u32 minMHz, u32 maxMHz); // 0 = ok, else NVML error code
int  nv_lock_reset(GpuInfo& g);
int  nv_set_fan(GpuInfo& g, u32 fan, u32 pct);
int  nv_fan_auto(GpuInfo& g, u32 fan);
const wchar_t* nv_error_text(int code);       // NVML (positive) and NVAPI (negative) codes
const wchar_t* nvapi_error_text(int code);
void nvml_close();
// AMD (ADL Overdrive8) and Intel (IGCL) tuning through the vendors' own user-mode libraries. Called with the
// card list after the NVIDIA and Windows readings are attached; fills canOffsets/canPower/canFan and the
// ranges, or vtErr when the library is missing or the driver doesn't allow tuning. Returns the error text
// for any code the vt_* calls return.
void vt_attach(GpuInfo* g, int n);
bool vt_read_offsets(GpuInfo& g, int* core, int* mem);
int  vt_set_offsets(GpuInfo& g, int coreMHz, int memMHz);
int  vt_set_power(GpuInfo& g, u32 mW);
int  vt_set_voltage(GpuInfo& g, int mV);   // Intel IGCL voltage offset; 0 puts stock back
int  vt_set_fan(GpuInfo& g, u32 fan, u32 pct);
int  vt_fan_auto(GpuInfo& g, u32 fan);
const wchar_t* vt_error_text(int code);
void vt_close();
// GPU load for cards read through Windows (AMD, Intel): Task Manager's "GPU Engine" counters, 3D engines,
// collected on a background thread. sample: keep collecting and copy the latest loads into l. idle: pause
// (the counters are released after 15 s). close: stop the thread (exit).
void gpu_engine_sample(GpuInfo* g, GpuLive* l, int n, int intervalSec);
void gpu_engine_idle();
void gpu_engine_close();

// CPU package power without a driver: Windows' Energy Meter Interface (RAPL package channel, Windows 11 on
// Intel). sample returns false until two readings exist or when this PC has no such meter.
bool cpu_energy_open();
bool cpu_energy_sample(double* watts);
void cpu_energy_close();

// CPU tuning through Windows' own processor power settings (active power plan). No driver involved.
// Windows applies the plain settings to efficiency class 0 (E-cores on hybrid chips, every core otherwise)
// and the "1" variants to efficiency class 1 (P-cores on hybrid chips).
enum { CP_MAXSTATE, CP_MINSTATE, CP_BOOST, CP_FREQ, CP_FREQ1, CP_EPP, CP_EPP1, CP_MAXSTATE1, CP_MINSTATE1, CP_PARKMIN, CP_PARKMAX, CP_COUNT };
struct CpuPower { bool have[CP_COUNT]; u32 ac[CP_COUNT], dc[CP_COUNT]; };
bool cpu_power_read(CpuPower& p);                        // probes each setting on the active plan
int  cpu_power_write(const CpuPower& p);                 // writes AC and DC values, re-applies the plan; 0 = ok
void cpu_power_plan_name(wchar_t* out, int cap);
// Windows power mode: 0 best power efficiency, 1 balanced, 2 best performance; -1 unknown, -2 not on this Windows.
int cpu_power_mode_get();
int cpu_power_mode_set(int mode);   // 0 = ok
void hw_release_scratch();                       // frees the device-walk buffer after startup
