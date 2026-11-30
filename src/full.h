// Full mode: hardware readings through the PawnIO driver and its signed modules (see README, section 2).
// Everything here runs only when the user picked full mode, PawnIO is installed and the app is elevated.
#pragma once
void full_set_home(const wchar_t* exePath);   // the guardian runs from a copy: its PawnIO module folder is next to the original program
#include "hwdata.h"
#include "spd.h"
#include "dramparse.h"
#include "msiec.h"

// Checks PawnIO, loads its library and the CPU module, reads static values (TjMax, units, limits).
void full_start(const CpuInfo& c, bool pawnioInstalled, bool elevated, FullInfo& f);
void full_stop();
// perCore: also read every core's temperature, clock and voltage (pins this thread to each core briefly).
void full_sample(const CpuInfo& c, FullInfo& f, FullLive& l, bool perCore);
// Intel package power limits. Return 0 on success or an error code.
int full_set_limits(FullInfo& f, double pl1W, double pl2W);
int full_write_limit_raw(FullInfo& f, u64 raw);
// AMD socket limits through the SMU mailbox. Loads RyzenSMU on first use. Return 0 on success, -1 not ready/not covered,
// -2 module missing, else the failing command's HRESULT. Values are watts and amps. The SMU can't be read back here.
int full_amd_limits_apply(FullInfo& f, u32 family, u32 model, int pptW, int tdcA, int edcA, wchar_t* why, int cap);
// PBO scalar (1x to 10x) on Ryzen 3000/5000. get returns 0 and fills *x; set writes then reads back (-5: read back differs).
int full_amd_scalar_get(FullInfo& f, u32 family, u32 model, int* x, wchar_t* why, int cap);
int full_amd_scalar_set(FullInfo& f, u32 family, u32 model, int x, wchar_t* why, int cap);
// Ryzen 7000 / 9000: Curve Optimizer (all cores, MP1 mailbox, read back and auto-reverted) and the fused stock PPT / TDC.
int full_amd_co_get(FullInfo& f, u32 family, u32 model, int* margin, wchar_t* why, int cap);
int full_amd_co_set_all(FullInfo& f, u32 family, u32 model, int margin, wchar_t* why, int cap);
int full_amd_stock_read(FullInfo& f, u32 family, u32 model, int* pptW, int* tdcA, wchar_t* why, int cap);
// Motherboard Super I/O through the LpcIO module (full mode). probe: once, fills s. sample: temperatures and fans.
// set_fan: pct 20..100 takes the fan over (the BIOS value is saved first); pct < 0 gives it back. Nuvoton NCT679x only.
// Returns 0 on success, -1 not available, -5 read-back differed (the BIOS value was put back).
void full_sio_probe(const FullInfo& f, SioInfo& s);
void full_sio_sample(const SioInfo& s, SioLive& l);
int full_sio_set_fan(SioInfo& s, int idx, int pct);
void full_sio_restore_all(SioInfo& s);
// Writes the saved BIOS value back (used after a crash: the values come from the settings file).
int full_sio_put_back(SioInfo& s, int idx, int mode, int cmd);
// One DDR5 module found on the SMBus, with its decoded base SPD fields.
struct SpdDevice { u8 addr; SpdInfo info; bool tempOk; double tempC; };   // tempC: the module's own sensor, read once when the modules were scanned
// Reads the SPD of every DDR5 module (through its SPD5118 hub) on a background thread. Only read
// transfers, plus page-select writes on DDR5 hubs. start: once per full-mode session (later calls do nothing
// while one runs). result: -2 while reading, -1 with `why` set when it couldn't, else the module count.
void full_spd_start();
int full_spd_result(SpdDevice* out, int max, wchar_t* why, int cap);
// Live DRAM timings of AMD Ryzen with DDR5 (Zen 4 / Zen 5), read from each memory channel's controller over SMN.
// Read only. Returns the number of channels decoded (0 when none looked valid), or -1 when this processor isn't
// covered (Intel, or AMD without DDR5) or full mode isn't running.
int full_dram_read(DramTimings* out, int max);
// Dell SMM: board fan speeds and temperature sensors. Fills d.present = false on non-Dell computers.
void dell_smm_sample(DellSmm& d);
// MSI laptop embedded controller, read only: registers 0x60..0xFF through the LpcACPIEC module. 0 ok, else a reason in `why`.
int full_msi_ec_read(MsiEc& e, wchar_t* why, int cap);
// The CPU and GPU fan curves and live fan bytes (30 registers), read only, same care as above.
int full_msi_curve_read(MsiEc& e, wchar_t* why, int cap);
// Writes one of the two confirmed controls and reads it back. shift: 0 Eco, 1 Comfort, 2 Extreme performance. boost: 0 off, 1 on (only bit 7 of 0x98 changes).
// Returns 0 when the read-back matched, else a reason in `why`.
int full_msi_set_shift(int which, wchar_t* why, int cap);
int full_msi_set_boost(int on, wchar_t* why, int cap);
// Fan mode: 0 automatic, 1 advanced (the byte at 0xD4).
int full_msi_set_fanmode(int adv, wchar_t* why, int cap);
// Writes the speeds of both fan curves (spd[0] CPU, spd[1] GPU). Re-reads everything first, refuses anything msiec_curve_safe
// refuses, writes only the points that changed, reads each back, and puts every touched point back if one doesn't take.
int full_msi_write_curve(const u8 spd[2][MSIEC_CURVE_N], wchar_t* why, int cap);
// Path of the official PawnIO installer shipped next to the app (pawnio\PawnIO_setup.exe), or 0.
const wchar_t* full_setup_path();
