#pragma once
// The fan guardian. Fan speeds OSOVR sets itself (graphics card fans, motherboard fans) stay where they were put if OSOVR stops
// without getting to clean up: killed in Task Manager, a hard crash, a freeze. So while any fan is under OSOVR's control, a second copy of
// the program ("--fanguard <pid>", run from its own file, opensourceoverclock-fanguard.exe in ProgramData, and started through a short-lived helper so it
// is nobody's child) waits on the first. If the first ends, or stops ticking for 45 s, the guardian hands the fans back.
#define FG_GPU 1u   // graphics card fans are in manual
#define FG_SIO 2u   // motherboard fans are in manual
#define FG_MSI 4u   // an MSI laptop's fan mode, curve, shift mode or Cooler Boost was changed by OSOVR
#define FG_LAP 8u   // a laptop's firmware thermal/fan mode (Dell, ASUS, Lenovo) was changed by OSOVR, or its Auto mode is holding the game mode
#define FG_CGPU 16u   // graphics card clocks: core/memory offsets, power limit, locked clock ceiling
#define FG_CPL 32u   // Intel package power limits (PL1/PL2)
#define FG_CAMD 64u   // AMD PPT/TDC/EDC, PBO scalar, Curve Optimizer
#define FG_CPOW 128u   // the Windows power plan's processor settings (minimum/maximum state, boost mode and the like)
#define FG_FANS (FG_GPU | FG_SIO | FG_MSI | FG_LAP)
#define FG_CLOCKS (FG_CGPU | FG_CPL | FG_CAMD | FG_CPOW)
typedef void (*FanGuardRestore)(unsigned flags);
// Parent side. Call about once a second with the kinds of fans now in manual (0: none). The guardian starts when that first becomes
// non-zero and ends itself a few seconds after it goes back to 0.
void fg_parent_update(const wchar_t* exePath, unsigned flags);
unsigned fg_parent_restored();   // counts the times the guardian handed the fans back while this program lived on (it had frozen): set them again
void fg_parent_close();          // clean exit: the fans are already back; tell the guardian there is nothing to do
// Guardian side: runs until the parent ends or no fan needs watching. restore(flags) hands the fans back. hint: what was in manual when it
// was started, for the case that the parent died before the guardian could open its section.
int fg_child_main(unsigned parentPid, FanGuardRestore restore, unsigned hint);
bool fg_origin(wchar_t* out, int cap);   // guardian side: where the program that started it lives (its pawnio folder is there)
int fg_hop_main();   // "--fanguard-hop <pid> <flags>": starts the guardian so that it is nobody's child (Task Manager and taskkill /t then can't take it along), and ends
