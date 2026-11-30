// OSOVR. Lean Win32 app: one window, one 1-second timer, GDI drawing.
// Sampling follows the visible tab, so a minimized window only does fan-curve work (if enabled).
#include "win.h"
#include "ui.h"
#include "orb.h"
#include "hw.h"
#include "fanlogic.h"
#include "crash.h"
#include "full.h"
#include "stress.h"
#include "benchrun.h"
#include "stabrun.h"
#include "autotune.h"
#include "histrun.h"
#include "framerun.h"
#include "slow.h"
#include "memguide.h"
#include "fwsensors.h"
#include "templog.h"
#include "sysopts.h"
#include "cpuregs.h"
#include "storage.h"
#include "storparse.h"
#include "health.h"
#include "healthparse.h"
#include "netinfo.h"
#include "netparse.h"
#include "taskbar.h"
#include "remote.h"
#include "padlayout.h"
#include "fanguard.h"
#include "padmap.h"
#include "playhost.h"
#include "streamx.h"
#include "qr.h"
#include "funnel.h"
#include "overlay.h"
#include "fps.h"
#include "handheld.h"
#include "gpuvendor.h"
#include "dramparse.h"
#include "perfparse.h"
#include "sysperf.h"
#include "dash.h"
#include "binparse.h"
#include "smuparse.h"
#include "sioparse.h"
#include "guard.h"
#include "laptop.h"

#define APP_NAME    L"OSOVR"
#define APP_VERSION L"0.1.0"
#define APP_VERSION_V L"v0.1.0"
#define APP_TITLE   APP_NAME L" " APP_VERSION
#define WM_TRAY 0x8001      // notification-area icon callbacks (WM_APP + 1)
#define WM_TBSTRIP 0x8010   // from the taskbar stats strip: TBM_OPEN, TBM_OFF, TBM_MASK   // the window title: "OSOVR 0.21.0"

enum { T_CPU, T_CACHES, T_BOARD, T_MEMORY, T_SPD, T_GPU, T_STORAGE, T_NETWORK, T_OS, T_HEALTH, T_SENSORS, T_TEMPS, T_FANS, T_CPUTUNE, T_GPUTUNE, T_REMOTE, T_OVERLAY, T_SETTINGS, T_BATTERY, T_LAPTOP, T_TASKBAR, T_PLAY, T_TESTS, NT };
// Vertical rhythm: the space one row takes up, by what is in it, so every page steps down the same way.
static const int ROW_BTN_PX = 46, ROW_SEG_PX = 42, ROW_SMALL_PX = 38;   // a button row, a label + selector row, a row of small buttons
#define ROW_BTN S(ROW_BTN_PX)
#define ROW_SEG S(ROW_SEG_PX)
#define ROW_SMALL S(ROW_SMALL_PX)
// The pages are grouped under six tabs along the top; a group with more than one page also gets a side list.
struct Group { const wchar_t* name; int icon; int n; int page[10]; };
// Runs one of Windows' own programs from its real folder, never one found by searching the PATH or this folder.
static HINSTANCE sys_run(HWND h, const wchar_t* exe, const wchar_t* args, int show, bool inWindowsDir = false) {
    wchar_t p[MAX_PATH + 24]; UINT n = inWindowsDir ? GetSystemWindowsDirectoryW(p, MAX_PATH) : GetSystemDirectoryW(p, MAX_PATH);
    if (!n || n >= MAX_PATH) return 0;
    { WB w(p + n, 24); w.c('\\').s(exe); }
    return ShellExecuteW(h, L"open", p, args, 0, show);
}
static const Group kGroups[7] = {
    { L"Home",           0, 1, { T_HEALTH } },
    { L"My PC",          1, 10, { T_CPU, T_CACHES, T_BOARD, T_MEMORY, T_SPD, T_GPU, T_STORAGE, T_NETWORK, T_BATTERY, T_OS } },
    { L"Tune",           2, 5, { T_GPUTUNE, T_CPUTUNE, T_FANS, T_LAPTOP, T_TESTS } },   // the Laptop page only exists on a laptop
    { L"Temperatures",   3, 2, { T_TEMPS, T_SENSORS } },
    { L"Overlay",        22, 2, { T_OVERLAY, T_TASKBAR } },
    { L"Remote",         4, 2, { T_REMOTE, T_PLAY } },
    { L"Settings",       5, 1, { T_SETTINGS } },
};
static const wchar_t* const kNavName[NT] = { L"Processor", L"Caches", L"Mainboard", L"Memory", L"Memory modules", L"Graphics card", L"Storage", L"Network", L"Windows",
    L"System health", L"All sensors", L"Graph", L"Fans", L"Processor tuning", L"Graphics tuning", L"Remote monitor", L"In-game overlay", L"Settings", L"Battery", L"Laptop", L"Taskbar overlay", L"Game streaming", L"Tests" };
static bool lap_page_hidden(int pg);
static int group_of(int page) { for (int g = 0; g < 7; g++) for (int i = 0; i < kGroups[g].n; i++) if (kGroups[g].page[i] == page) return g; return 0; }

enum {
    H_TAB = 1, H_GPUSEL, H_SLOT, H_INTERVAL, H_EXPORT, H_ELEVATE, H_SLIDER,
    H_TUNE_APPLY, H_TUNE_RESET, H_TUNE_KEEP, H_TUNE_REVERT, H_TUNE_CANCEL, H_TUNE_GPU,
    H_FAN_GPU, H_FAN_MODE, H_FAN_PRESET, H_FAN_APPLY, H_FAN_DISCARD,
    H_FAN_HYST, H_FAN_DOWN, H_FAN_PT, H_CRIT_MINUS, H_CRIT_PLUS, H_RESET_MINMAX,
    H_CPU_BOOST, H_CPU_APPLY, H_CPU_RESTORE,
    H_MODE_FREE, H_MODE_FULL, H_ENABLE_FULL, H_GET_PAWNIO, H_RECHECK, H_CHANGE_MODE, H_CLOSE_CHOOSER,
    H_INSTALL_PAWNIO, H_PL_APPLY, H_AMD_APPLY, H_AMD_SCALAR, H_AMD_SCALAR_UNDO, H_AMD_CO, H_AMD_CO_UNDO, H_AMD_STOCK, H_AMD_STOCK_APPLY, H_LOCK_APPLY, H_LOCK_RESET, H_SIO_SCAN, H_SIO_SEL, H_SIO_MODE, H_SIO_PRESET, H_SIO_SRC, H_SIO_APPLY, H_SIO_DISCARD, H_PL_RESTORE, H_PL_PRESET, H_POWER_MODE, H_TUNE_REC,
    H_BENCH_START, H_BENCH_STOP, H_BENCH_LABEL, H_BENCH_COPY, H_BENCH_SAVE, H_BENCH_CLEAR,
    H_SLOW_RUN, H_STAB_START, H_STAB_STOP, H_STAB_LEN, H_STAB_LOAD, H_STAB_COPY, H_MSI_READ, H_MSI_COPY, H_MSI_CURVE, H_MSI_SHIFT, H_MSI_BOOST, H_MSI_FANMODE, H_MSI_PT, H_MSI_CAPPLY, H_MSI_CDISCARD, H_MSI_CRESTORE, H_HIST_CLEAR, H_FRAME_CLEAR,
    H_STRESS_START, H_STRESS_STOP, H_STRESS_LEN, H_BIN_START, H_BIN_STOP, H_PV_KEEP, H_PV_REVERT, H_SAFE_LEAVE, H_TEMP_RANGE, H_TEMP_CSV,
    H_SPROF_SAVE, H_SPROF_LOAD, H_SPROF_DEL, H_SPROF_BOOT, H_BOOT_AUTO, H_TRAY_MODE, H_THERMAL, H_DISK, H_HTILE, H_HREFRESH, H_NIC, H_LOCSET, H_TB_ONOFF, H_TB_SEC, H_TB_COLOR, H_TB_RESET, H_TB_FONT, H_TB_WEIGHT, H_TB_FCOLOR,
    H_RM_ONOFF, H_RM_FAN, H_RM_ACT, H_RM_POW, H_RM_COPY, H_RM_NEWKEY, H_RM_REVOKE, H_RM_REVOKEALL, H_RM_COPYMETRICS, H_RM_MIX, H_RM_NEWPIN, H_RM_DISCOVER, H_RM_TRUST, H_RM_EVT, H_RM_DROP, H_RM_SCREEN, H_RM_INPUT, H_RM_SCRSTOP, H_AL_ONOFF, H_AL_RULE, H_AL_NTFY, H_AL_NTFY_NEW, H_AL_COPYTOPIC, H_AL_TEST,
    H_AL_DISCORD_PASTE, H_AL_DISCORD_DEL, H_RM_NETSET, H_FN_ONOFF, H_FN_COPY, H_FN_RETRY, H_FN_APPROVE, H_FN_GET,
    H_AL_NOTIFSET, H_OV_ONOFF, H_OV_WHEN, H_OV_SHOW, H_OV_CORNER, H_OV_FONT, H_OV_WEIGHT, H_OV_COLOR, H_OV_LABELS, H_OV_SMOOTH,
    H_OV_CAPTURE, H_OV_RESET, H_OV_WEIGHTL, H_SCROLL, H_CLOSE_MODE, H_START_MIN, H_EV_FANS, H_EV_CLOCKS, H_GOTO_TESTS, H_MSI_DETAILS, H_OV_STYLE, H_FOLD, H_HFOLD, H_AT_GOAL, H_AT_START, H_AT_STOP, H_AT_UNDO, H_RS_FANS, H_RS_CLOCKS, H_RS_OVERLAY, H_RS_TASKBAR, H_RS_ALERTS, H_RS_GENERAL, H_RS_ALL, H_GP_ONOFF, H_GP_ADD, H_GP_PROF, H_GP_P0, H_GP_P1, H_GP_P2, H_GP_P3, H_GP_P4, H_GP_P5, H_GP_P6, H_GP_P7, H_GP_DEL, H_WK_ONOFF, H_WK_NOW, H_HGO, H_OFFER_NO, H_SEN_FILTER, H_SEN_GROUP, H_GROUP, H_SEARCH, H_SEARCHGO, H_PROF, H_PROFPICK, H_OV_ITEM, H_OV_DRAG, H_HH_ONOFF, H_HH_COMPACT,
    H_SP_HAGS, H_SP_TIMER, H_SP_TGLOBAL, H_SP_PINMODE, H_SP_PICK, H_SP_ADD, H_SP_DEL, H_VOLT_APPLY, H_VOLT_RESET, H_LAP_MODE, H_LAP_AUTO, H_LAP_DESK,
    H_PLAY_ON, H_PLAY_CTL, H_PLAY_AUDIO, H_PLAY_PAD, H_PLAY_STOP, H_PLAY_CHAT, H_PLAY_SEND, H_PLAY_VIGEM, H_PLAY_PAIR,
    H_PAD_ITEM, H_PAD_BG, H_PAD_SEL, H_PAD_COLOR, H_PAD_LABELS, H_PAD_VIBRATE, H_PAD_DBL, H_PAD_HIDE, H_PAD_RITEM, H_PAD_RESET,   // the on-screen controller editor
    H_PLAY_MATCH, H_PLAY_BLANK, H_PLAY_WAKEARM, H_PLAY_WAKECHK,
    H_PROF_LOAD, H_PROF_SAVE, H_PROF_RENAME, H_PROF_CLEAR, H_PROF_FIELD, H_MAP_ROW, H_MAP_PICK, H_MAP_PRESET, H_MAP_SWAP, H_MAP_INVL, H_MAP_INVR, H_MAP_LS, H_MAP_RS,
};
enum { SL_CORE = 1, SL_MEM, SL_POW, SL_FANFIX, SL_CMAX, SL_CMIN, SL_CFREQ, SL_CFREQ1, SL_CEPP, SL_PL1, SL_PL2, SL_PPT, SL_TDC, SL_EDC, SL_SCALAR, SL_CO, SL_SIOFIX, SL_LOCK, SL_PARKMIN, SL_PARKMAX, SL_VOLT,
       SL_OV_NSIZE, SL_OV_NSPACE, SL_OV_NBORDER, SL_OV_LSIZE, SL_OV_LSPACE, SL_OV_LBORDER,
       SL_OV_PADT, SL_OV_PADB, SL_OV_PADS, SL_OV_GAP, SL_OV_LGAP, SL_OV_CPUHI, SL_OV_GPUHI, SL_TB_OPACITY, SL_TB_BORDER, SL_TB_BOPACITY, SL_TB_SIZE, SL_TB_SPACE, SL_TB_OUTLINE,
       SL_PAD_OPAC, SL_PAD_FILL, SL_PAD_LINE, SL_PAD_SIZE, SL_PAD_BORDER, SL_PAD_ROUND, SL_PAD_KNOB, SL_PAD_DEAD, SL_PAD_ISIZE, SL_PAD_IALPHA, SL_MAP_MOUSE, SL_COUNT };

struct SensorRow { const wchar_t* group; wchar_t name[48]; const wchar_t* unit; double v; int dec; int state; };   // state: 0 ok, 1 needs driver, 2 no data
struct TuneState {
    int phase;            // 0 idle, 1 testing, 2 waiting for keep/revert
    int gpu;
    int prevCore, prevMem; u32 prevPow;
    int newCore, newMem; u32 newPow;
    double elapsed, confirmLeft;
    int loadN, loadHigh; u32 peakTemp;
    wchar_t msg[360]; int msgKind;
};
// Saved CPU settings: Windows processor settings (per CP_ kind) and, when full mode gave them, PL1/PL2.
// A whole-program setup (Settings tab). Up to 6.
#define SPROF_N 6
struct SprofGpu { bool used; u32 vid, did; int core, mem; u32 pow; FanSettings fan; };
struct SettingsProfile { bool used; int interval, critC; bool haveCpu[CP_COUNT]; u32 cpuAc[CP_COUNT]; bool hasPl; int pl1, pl2; SprofGpu gpu[MAX_GPUS]; bool hasOv; OvSettings ov; };   // ov: the game overlay as it was, placement included
// Temperature history: one entry per sampling tick, newest at `head - 1`.
// CPU stress test run. total = 0 means "until stopped".
struct StressState { int lenSel; bool on; double elapsed, total, sumMHz, minMHz, maxMHz, peakTemp; int nMHz; int threads; wchar_t msg[400]; int msgKind;
                     StressHot hot; };   // time over the limit, and package readings ignored as spikes
// Stability test: CPU (and optionally RAM) under checked load, ending in Stable / Throttled / Unstable (stab.h).
struct StabUi { int lenSel, loadSel; bool on, done; ULONGLONG last; StabState st; StressHot hot; u64 ramBytes, blocks, passes; double total; wchar_t msg[700]; int msgKind, verdict; };
// CPU benchmark run (before/after reports). phase: 0 idle, 1 one thread, 2 all threads.
struct BenchState { int labelSel, phase; ULONGLONG phaseStart, rateStart; u64 cnt0; double single, sumMHz, minMHz, maxMHz, peakT, sumW; int nMHz, nW; bool tOk;
                    StressHot hot; BenchRun cur; BenchRun hist[BENCH_MAX]; int nHist; bool loaded; wchar_t msg[500]; int msgKind; };
// Silicon Lottery run: one pinned busy thread per core in turn, then every core together.
struct BinState { bool on, have; int stage; double t, elapsed; BinPlan plan; ULONGLONG last;
                  double sT[BIN_SAMP], sM[BIN_SAMP], sV[BIN_SAMP], sTmp[BIN_SAMP]; int ns;
                  double allSum[BIN_MAX]; int allN;
                  BinCore res[BIN_MAX]; int resN; BinSummary sum; double nowMHz, nowV;
                  StressHot hot; wchar_t msg[400]; int msgKind; };
// Safe Preview: a change to fans or power is on trial for 15 seconds. What it replaced is kept so it can come back.
struct PreviewState { PreviewTimer t; u32 mask, fanDirty; ULONGLONG deadline, last; FanSettings fan[MAX_GPUS]; int pm; CpuPower cpu; u64 plRaw; int lapCur;
                      wchar_t what[160]; wchar_t note[300]; ULONGLONG noteUntil; };
// Safe-Mode Guard: what the event log said about the last crash, and Safe stock mode.
struct GuardState { bool safe, ready, scanRun; int banner;   // banner: 0 none, 1 Safe stock mode, 2 information only
                    int bits, prevBits; u64 appliedSec, prevApplied; ULONGLONG readyBy;
                    wchar_t reason[320], extra[260]; };
struct SliderDef { RECT track; int min, max, step; };

// One-click tuner . kind 1 = processor, 2 = graphics card. The decisions live in autotune.h.
struct AtUi { int kind; bool on, done; int goal;
              int route;                  // processor: 0 Windows power plan, 1 Intel power limits
              int n, rung; double rungT, waitT; bool measuring; double mT, peakT, sumW; int nW; u64 mb0, ce0, re0;
              AtRung r[AT_MAX]; int val[AT_MAX]; StressHot hot;
              int chosen; bool undoable;
              u64 baseLimitRaw; CpuPower baseCpu;
              int gpu, stage, lastPass, nCore, nMem, coreVal[AT_MAX], memVal[AT_MAX], keepCore, keepMem; int baseCore, baseMem;
              wchar_t msg[560]; int msgKind; };
static void at_tick(double dt);
static void at_stop();
static void autotune_card(Layout& L, int kind);
static struct App {
    HINSTANCE inst; HWND hwnd; HANDLE mutex;
    int dpi, W, H; HDC memDC; HBITMAP memBmp; HGDIOBJ oldBmp; int bw, bh;
    CpuInfo cpu; CpuLive cpuL; BoardInfo board; OsInfo os; MemLive mem;
    GpuInfo gpu[MAX_GPUS]; GpuLive gl[MAX_GPUS]; int gpuN;
    int tab, scroll[NT], contentH[NT]; int groupLast[7];
    wchar_t q[48]; int qN; bool qFocus;   // header search
    int navShut, railFly, sbScroll; bool orbTimer; HDC orbBgDC; HBITMAP orbBgBmp; HGDIOBJ orbBgOld; int orbBgW, orbBgH;   // sidebar: a section closed by hand (group + 1), the rail's open flyout (group + 1), the menu's scroll, the orb's 60 fps timer and the picture behind it
    bool animOn; int fxTimer; bool profOpen; int profSel; ULONGLONG animT0, lastPaint, lastMoveInv, lastAct;       // glass: slow drift while the window is in front
    int selGpu, selSlot, tuneGpu, fanGpu;
    int interval; u64 tickN;
    bool minimized, hidden; int ringTimer; double maxSeenMHz, cpuIdleSec;   // hidden: minimized, on another desktop, or fully covered by the window in front
    SensorRow rows[128]; int rowN; double rmin[128], rmax[128]; bool rseen[128]; u32 rkey[128];   // rkey: which sensor a slot's min/max belong to
    FanSettings fanSet[MAX_GPUS], fanDraft[MAX_GPUS]; FanState fanSt[MAX_GPUS]; int fanLastSet[MAX_GPUS];
    int critC, fanPt; wchar_t fanMsg[360]; int fanMsgKind;
    int dCore[MAX_GPUS], dMem[MAX_GPUS]; u32 dPow[MAX_GPUS];
    int aCore[MAX_GPUS], aMem[MAX_GPUS]; u32 aPow[MAX_GPUS];
    TuneState tune; AtUi at;
    CpuPower cpuPow, cpuDraft, cpuOrig; bool cpuHaveOrig; wchar_t cpuMsg[300]; int cpuMsgKind; int cpuFreqTop;
    // game performance: HAGS, timer resolution, core pinning
    int dVolt[MAX_GPUS]; wchar_t voltMsg[200]; int voltMsgKind;
    bool spInit, spHagsHave, spTimerHold, spGlobalTimer, spPick; u32 spHags; u64 spPcore; L3Group spL3[8]; int spL3n;
    PinCfg spPin; int spPinLive, spPinRefused; PinApp spApps[10]; int spAppN; wchar_t spMsg[200]; int spMsgKind;
    SettingsProfile sprof[SPROF_N + 1]; wchar_t sprofMsg[260]; int sprofMsgKind;   // [SPROF_N]: what was running before a game profile took over (never saved)
    bool wkOn; u64 wkLast; wchar_t wkMsg[160];   // the weekly report : on, when the last one went (unix seconds)
    bool gpOn; struct { wchar_t exe[64]; int prof; } gp[8]; int gpN, gpActive; DWORD gpPid; HANDLE gpProc; wchar_t gpLast[64]; int gpLastN; wchar_t gpMsg[220];   // game profiles
    bool bootAuto, minTaskbar, trayIcon; wchar_t setMsg[260]; int setMsgKind;
    bool half;                            // update interval 0.5 s (interval stays 1 for the per-second work)
    bool handheld, hhDetected; wchar_t hhName[64];   // Handheld mode on; this machine is a known handheld, and which
    HhEst hhE; HBattery hhBat; bool hhBatOk, hhHave; u64 hhRead;   // battery estimator state
    bool closeMin, startMin, quitting;    // the close button minimizes; start minimized; really quitting (tray menu)
    int sbTop, sbH, sbThumbH, sbMax, sbGrab;   // the content's scroll bar, for dragging
    int bootProfile;                      // profile applied when Windows starts (-1 none); needs the sign-in task
    bool bootTask, atLogon, bootApplied;  // sign-in task registered; started by it (--logon); already applied
    u64 bootGuardTick;                    // tick when the startup apply counts as having survived
    StressState stress;
    BenchState bench;
    StabUi stab;
    int hrecN; HistAcc hacc; bool hloaded; HistDay hdays[30]; int hdaysN, hdaysFor; HistTrend htrend; int htrendFor;   // long-term history (hist.h)
    BinState bin;
    PreviewState pv;
    GuardState gd;
    TempHistory th;                       // temperatures for the whole session (templog.h)
    u64 thStart; SYSTEMTIME thStartLocal; float thPrevT; int tempRange; bool thCpuFw;
    bool cpuFresh, gpuFresh, onBattery;   // which readings were taken this tick
    int mouseX, mouseY; RECT tempPlot; wchar_t tempMsg[300]; int tempMsgKind;
    SliderDef slider[SL_COUNT];
    int driverMode; bool showChooser;   // 0 not chosen yet, 1 driver-free, 2 full (PawnIO)
    u32 lockStep[MAX_GPUS][256]; int lockN[MAX_GPUS], lockIdx[MAX_GPUS]; u32 lockApplied[MAX_GPUS]; wchar_t lockMsg[300]; int lockMsgKind;   // clock ceiling (NVML)
    SioInfo sio; SioLive sioL; FanSettings sioSet[8], sioDraft[8]; FanState sioSt[8]; int sioLast[8], sioSel, sioSrc, sioPre[8]; wchar_t sioMsg[300]; int sioMsgKind;   // motherboard fans (Super I/O)
    FullInfo full; FullLive fl;         // full mode: what started, latest readings
    DramTimings dram[4]; int dramN; u64 dramT;                          // live memory-controller timings (full mode, Ryzen DDR5)
    SpdDevice spd[4]; int spdN; bool spdStarted; wchar_t spdWhy[260];   // DDR5 SPD read over SMBus (full mode)
    bool dell; BoardSensors bs;          // Dell laptop firmware sensors (WMI, no driver)
    bool lapOn, lapAuto, lapAsked; int lapVendor;   // a laptop (chassis says so); Auto mode on game launch; the user changed a mode (so the result shows)
    StorInfo st; int selDiskNum;         // storage drives (storage_win.cpp); the selected drive's disk number
    NetInfo net; u64 selNicLuid;         // network adapters (net_win.cpp); the selected one
    TbStyle tbStyle;   // the Taskbar overlay's look: tile opacity, tile colour, graph line colours
    bool tbOn; u32 tbMask, tbAvail; bool tbGpuRead;   // taskbar stats: on, sections wanted, sections this PC has, GPU read this update
    // remote monitoring (remote_win.cpp) and alerts (alerts.h, alerts_win.cpp)
    bool rmAct, rmPow; int actPendKind; u64 actPendEnd;   // dashboard one-tap actions on; incl. lock/sleep/restart/shut down; a restart or shut down counting down
    bool rmMix; int pingSeen; short pingH[LV_PING]; int pingHN; u64 pingLuid;   // programs and volume on the dashboard; the router ping history it draws
    bool rmFan; bool rmOn; wchar_t rmMsg[200]; int rmMsgKind;   // on
    PadMap map; char mapLine[200]; PadProfile prof[PADPROF_N]; int profActive, profEdit, profBufN, mapPick; wchar_t profBuf[PADPROF_NAME];   // button mapping; the five controller profiles, the one in use (-1: changed since), the one being renamed, the control whose target is being picked
    PadStyle pad; int padSel; double padGrabX, padGrabY; char padLine[720];   // the phone's on-screen controller, the control picked in the editor, where it was grabbed, the line sent to the phone
    bool gsMatch, gsBlank; int wakeAd; wchar_t phDev[32];   // match the viewer's screen shape; blank this PC's screen; the adapter that can wake this PC (-1 none); the display whose mode is changed
    bool offerFull; bool senFocus; wchar_t senQ[48]; int senQN; u32 senFold;   // All sensors: the filter box and which groups are folded
    bool gsOn, gsCtl, gsAudio, gsPad, chatFocus; wchar_t chat[160]; int chatN; u32 chatSeen;   // game streaming: on, mouse and keyboard, sound, controllers; the chat line being typed
    bool rmEvt, rmDrop, rmScreen, rmInput;   // event log on the dashboard; the file drop folder; the screen view; and control of the mouse and keyboard from it
    unsigned long long rmPairUntil;   // GetTickCount64() when discovery / PIN pairing switch themselves off (0 = not counting)
    bool rmDiscover, rmTrust;   // let other OSOVR PCs on this network be found; also share this PC's own key with them
    bool fnOn, fnAsked; u32 fnOpenedSeq;  // share outside your network (Tailscale Funnel); just turned on; approval page opened
    OvSettings ov; bool ovDirty, ovStyleOpen; u32 ovCust[16];   // game overlay (overlay_win.cpp): settings, unsaved change, colour dialog's custom colours
    bool alNoteOk; u64 alNoteTick; int alNoteQuns;  // the last Windows notification: accepted, when, what Windows was doing
    bool alIcon; UINT msgTaskbarCreated;  // the notification-area icon kept while alerts are on; Explorer's "taskbar is back" message
    bool alOn; u32 alRules; bool alNtfy; char alTopic[48]; wchar_t alDiscord[256]; wchar_t alMsg[200]; int alMsgKind;
    AlTemp alCpu, alGpu; AlSpace alSpace; AlLog alLog; u32 alTotal;
    u64 alCrashSeen, alCrashSeq;          // the newest crash already told about (seconds since 1601); last check read
    u64 alNextCrash, alNextSpace, alNextDrive, alDriveUntil; bool alDriveWant;   // GetTickCount64 times
    bool spaceOk; u64 spaceFree, spaceTotal; wchar_t spaceDrive[4];   // the Windows drive
    bool trayTemp; u64 trayTempUntil;     // a notification-area icon added only to show an alert
    wchar_t pcName[64];
    HealthInfo hl; int hsecY[9]; char hfold[9];   // hfold: 0 follows the status (open only when something needs a look), 1 opened by the user, 2 closed by the user
    char fold[12];  // generic fold-away sections (Network, Remote monitor): 1 = open
            // system health readings (health_win.cpp); where each section starts
    bool cpuLimitOk; int cpuLimitPct;    // Windows' processor clock limit (thermal throttling)
    int thermalAsked, thermalReq;        // thermal mode change in flight: mode ID (-1 none) and its request ID
    bool emiOk; double emiW, powIdleSec;   // CPU package power from Windows' energy meter
    int ppt = 142, tdc = 95, edc = 140; bool smuApplied; u32 smuInitFam; int scalar = 1, scalarOrig, scalarNow; int co, coOrig, coNow; bool coKnown; int stockPpt, stockTdc; wchar_t smuMsg[260]; int smuMsgKind;   // AMD socket limits (W, A, A)
    int pl1Draft, pl2Draft, plTop; wchar_t plMsg[260]; int plMsgKind;   // Intel power limits (whole watts)
    HANDLE setupProc; int setupWatch; wchar_t setupMsg[260]; int setupMsgKind;          // PawnIO installer we started
    int dragId, dragArg;
    RECT chart;
    wchar_t iniPath[MAX_PATH], exePath[MAX_PATH], reportMsg[300];
} G;
static HistRec g_hrec[HIST_MAX_RECS];   // history records, oldest first (kept out of App so the exe stays small)

// ======================================================================= settings (INI)
static int ini_int(const wchar_t* sec, const wchar_t* key, int def) {
    wchar_t b[32]; GetPrivateProfileStringW(sec, key, L"", b, 32, G.iniPath);
    if (!b[0]) return def;
    int sign = 1, i = 0, v = 0; if (b[0] == '-') { sign = -1; i = 1; }
    for (; b[i] >= '0' && b[i] <= '9'; i++) v = v * 10 + (b[i] - '0');
    return v * sign;
}
static void ini_put(const wchar_t* sec, const wchar_t* key, i64 v) { wchar_t b[32]; WB w(b, 32); w.i(v); WritePrivateProfileStringW(sec, key, b, G.iniPath); }

static void fan_section(int i, wchar_t* out) {   // keyed by card model so a curve never lands on a different GPU
    WB w(out, 32); w.s(L"fan_").hex(G.gpu[i].vendorId, 4).hex(G.gpu[i].deviceId, 4).c('_').u((u64)i);
}
static void settings_load_sprof(int p);
static void ov_changed();
static void ov_push();
static void gp_load();
static void gp_tick();
static void wk_tick();
static void set_dpi(int dpi);
static void settings_load_remote();
static void settings_load_overlay();
static void ini_secret(const wchar_t* sec, const wchar_t* key, char* out, int cap);
static void ini_put_secret(const wchar_t* sec, const wchar_t* key, const wchar_t* v);
// Event handling (Settings): what the fan guardian hands back when OSOVR ends without cleaning up. Both default on.
static bool g_evFans = true, g_evClocks = true;
static bool g_lapTouched; static int g_lapTouchT;   // OSOVR changed the laptop's firmware mode (or Auto mode holds it); ticks since
static void lap_touch() { g_lapTouched = true; g_lapTouchT = 0; }
static int g_rsArm = -1;            // Settings > Reset: the button waiting for a second click (an H_RS_ id), or -1
static ULONGLONG g_rsArmT;
static wchar_t g_rsMsg[260]; static int g_rsMsgKind;
static bool rs_armed(int id) { return g_rsArm == id && GetTickCount64() - g_rsArmT < 6000; }
// Second-click confirm for the destructive buttons (Delete, Clear, Remove all, Back to defaults): the first click arms, the second within 6 s does it.
static int g_tuneKept = -1;   // 1 once a GPU tuning test has passed and been kept (settings.ini)
static int g_cfId = -1, g_cfArg = -1; static ULONGLONG g_cfT;
static bool cf_armed(int id, int arg = 0) { return g_cfId == id && g_cfArg == arg && GetTickCount64() - g_cfT < 6000; }
static bool cf_gate(int id, int arg = 0) { if (cf_armed(id, arg)) { g_cfId = -1; return true; } g_cfId = id; g_cfArg = arg; g_cfT = GetTickCount64(); return false; }
static const wchar_t* cf_lbl(const wchar_t* l, int id, int arg = 0) { return cf_armed(id, arg) ? L"Click again to confirm" : l; }
static void fg_rewrite_markers();
static void ev_load() { g_evFans = ini_int(L"events", L"resetFans", 1) != 0; g_evClocks = ini_int(L"events", L"resetClocks", 1) != 0; }
static void fans_load_settings() {   // the full-speed temperature and every graphics card's fan curve, from settings.ini
    G.critC = iclamp(ini_int(L"fans", L"fullspeed", 85), 70, 95);
    for (int i = 0; i < G.gpuN; i++) {
        FanSettings& s = G.fanSet[i]; wchar_t sec[32]; fan_section(i, sec);
        int minP = G.gpu[i].fanMin ? (int)G.gpu[i].fanMin : 30;
        curve_preset(s.curve, 1, minP);
        s.mode = iclamp(ini_int(sec, L"mode", FAN_AUTO), 0, 2);
        s.fixedPct = iclamp(ini_int(sec, L"fixed", 60), minP, 100);
        s.hysteresisC = iclamp(ini_int(sec, L"hysteresis", 3), 1, 5);
        s.downStep = iclamp(ini_int(sec, L"slowdown", 5), 2, 15);
        for (int k = 0; k < CURVE_PTS; k++) {
            wchar_t kt[8], kp[8]; WB a(kt, 8); a.c('t').u((u64)k); WB b(kp, 8); b.c('p').u((u64)k);
            s.curve.t[k] = ini_int(sec, kt, s.curve.t[k]); s.curve.p[k] = ini_int(sec, kp, s.curve.p[k]);
        }
        curve_fix(s.curve, minP);
        if (!G.gpu[i].canFan) s.mode = FAN_AUTO;
        G.fanDraft[i] = s;
    }
}
static void settings_load() {
    ev_load();
    G.interval = ini_int(L"app", L"interval", 1); if (G.interval != 2 && G.interval != 5) G.interval = 1;
    G.half = ini_int(L"app", L"half", 0) != 0; if (G.half) G.interval = 1;
    G.lapAuto = ini_int(L"laptop", L"auto", 0) == 1;
    G.handheld = ini_int(L"app", L"handheld", -1) == 1;   // -1: never chosen, so a known handheld turns it on below
    G.closeMin = ini_int(L"app", L"closeMinimizes", 0) != 0; G.startMin = ini_int(L"app", L"startMinimized", 0) != 0;
    G.driverMode = iclamp(ini_int(L"app", L"driverMode", 0), 0, 2);
    if (G.driverMode == 0) {   // a managed install (the installer) can choose the mode for every user; the key is writable only by administrators
        HKEY k; DWORD v = 0, n = sizeof v, ty = 0;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OSOVR", 0, KEY_READ | KEY_WOW64_64KEY, &k) == 0) {
            if (RegQueryValueExW(k, L"DefaultMode", 0, &ty, (BYTE*)&v, &n) == 0 && ty == 4 /* REG_DWORD */ && (v == 1 || v == 2)) G.driverMode = (int)v;
            RegCloseKey(k);
        }
    }
    if (G.driverMode == 0) { G.driverMode = 1; G.offerFull = ini_int(L"app", L"offerFull", 1) != 0; ini_put(L"app", L"driverMode", 1); }   // first run opens in driver-free mode; a banner offers full mode
    G.minTaskbar = ini_int(L"app", L"minTaskbar", 1) != 0;
    fans_load_settings();
    G.minTaskbar = ini_int(L"app", L"minTaskbar", 1) != 0;
    G.tbOn = ini_int(L"taskbar", L"on", 1) != 0;
    G.tbMask = (u32)ini_int(L"taskbar", L"show", TB_ALL) & TB_ALL; if (!G.tbMask) G.tbMask = TB_ALL;
    G.tbStyle = tb_style_default();
    G.tbStyle.opacity = iclamp(ini_int(L"taskbar", L"opacity", 100), 10, 100);
    G.tbStyle.borderW = iclamp(ini_int(L"taskbar", L"borderW", -1), -1, 6); G.tbStyle.borderOpacity = iclamp(ini_int(L"taskbar", L"borderOpacity", 100), 0, 100);
    { int c = ini_int(L"taskbar", L"borderColor", -1); G.tbStyle.borderColor = c < 0 ? (u32)TB_AUTO : (u32)c & 0xFFFFFF; }
    { int c = ini_int(L"taskbar", L"tile", -1); G.tbStyle.tile = c < 0 ? (u32)TB_AUTO : (u32)c & 0xFFFFFF; }
    for (int i = 0; i <= TB_N; i++) { wchar_t k[16]; WB w(k, 16); w.s(L"line").u((u64)i); int c = ini_int(L"taskbar", k, -1); G.tbStyle.line[i] = c < 0 ? (u32)TB_AUTO : (u32)c & 0xFFFFFF; }
    GetPrivateProfileStringW(L"taskbar", L"fontFace", L"", G.tbStyle.face, 32, G.iniPath);
    G.tbStyle.weight = iclamp(ini_int(L"taskbar", L"fontWeight", 400), 100, 900); G.tbStyle.size = iclamp(ini_int(L"taskbar", L"fontSize", 100), 50, 150);
    G.tbStyle.spacing = iclamp(ini_int(L"taskbar", L"fontSpacing", 0), -5, 20); G.tbStyle.outline = iclamp(ini_int(L"taskbar", L"fontOutline", 0), 0, 6);
    { int c = ini_int(L"taskbar", L"fontColor", -1); G.tbStyle.textColor = c < 0 ? (u32)TB_AUTO : (u32)c & 0xFFFFFF; }
    { int c = ini_int(L"taskbar", L"fontOutlineColor", -1); G.tbStyle.outlineColor = c < 0 ? (u32)TB_AUTO : (u32)c & 0xFFFFFF; }
    taskbar_set_style(G.tbStyle);
    for (int p = 0; p < SPROF_N; p++) settings_load_sprof(p);
    settings_load_remote();
    settings_load_overlay();
    gp_load();
}
static void ini_str(const wchar_t* sec, const wchar_t* key, wchar_t* out, int cap) { GetPrivateProfileStringW(sec, key, L"", out, (DWORD)cap, G.iniPath); }
static void ini_put_str(const wchar_t* sec, const wchar_t* key, const wchar_t* v) { WritePrivateProfileStringW(sec, key, v, G.iniPath); }
static u64 ini_u64(const wchar_t* sec, const wchar_t* key) {
    wchar_t b[32]; ini_str(sec, key, b, 32);
    u64 v = 0; for (int i = 0; b[i] >= '0' && b[i] <= '9' && i < 20; i++) v = v * 10 + (u64)(b[i] - '0');
    return v;
}
static void ini_put_u64(const wchar_t* sec, const wchar_t* key, u64 v) { wchar_t b[32]; WB w(b, 32); w.u(v); ini_put_str(sec, key, b); }
// ASCII settings (the access key, the ntfy topic)
// The secrets in settings.ini are sealed (see secret_seal); an older plain value is read once and sealed on the next save.
static bool g_secretsLegacy;
static void ini_secret(const wchar_t* sec, const wchar_t* key, char* out, int cap) {
    static wchar_t raw[2400], plain[300]; ini_str(sec, key, raw, 2400);
    bool legacy = false; out[0] = 0;
    if (!secret_open(raw, plain, 300, &legacy)) return;
    if (legacy) g_secretsLegacy = true;
    int i = 0; for (; plain[i] && plain[i] < 128 && i < cap - 1; i++) out[i] = (char)plain[i]; out[i] = 0;
}
static void ini_put_secret(const wchar_t* sec, const wchar_t* key, const wchar_t* v) {
    static wchar_t sealed[2400];
    if (!v[0]) { ini_put_str(sec, key, L""); return; }
    if (secret_seal(v, sealed, 2400)) ini_put_str(sec, key, sealed); else ini_put_str(sec, key, L"");   // never fall back to writing it in the clear
}
// Paired phones and PCs: each "id|key|name|created", sealed on its own, so removing one is just blanking its line.
static int a_len(const char* s) { int n = 0; while (s[n]) n++; return n; }
static void settings_save_devices() {
    DevRec r[DEV_MAX]; int n = remote_devices_dump(r, DEV_MAX);
    for (int i = 0; i < DEV_MAX; i++) {
        wchar_t k[8]; WB kb(k, 8); kb.c('d').u((u64)i);
        if (i >= n) { ini_put_str(L"devices", k, L""); continue; }
        wchar_t v[160]; WB w(v, 160); w.a(r[i].id).c('|').a(r[i].key).c('|').a(r[i].name).c('|').u(r[i].created);
        ini_put_secret(L"devices", k, v);
    }
    char mt[30]; remote_metrics_token(mt); { wchar_t mw[40]; acopy(mw, 40, mt); ini_put_secret(L"remote", L"metrics", mw); }
}
// Waiting on a background read from the app's own thread (the report export, when a page was never opened): a Sleep loop froze the window for up to
// several seconds, so Windows could call it "not responding". This keeps painting and the timers going, and nothing else, so a click can't start a second export.
static void wait_pumping(int ms) {
    ULONGLONG end = GetTickCount64() + (ULONGLONG)ms;
    do { MSG m; while (PeekMessageW(&m, 0, WM_PAINT, WM_PAINT, PM_REMOVE) || PeekMessageW(&m, 0, WM_TIMER, WM_TIMER, PM_REMOVE)) DispatchMessageW(&m); Sleep(16); } while (GetTickCount64() < end);
}
static void ini_narrow(const wchar_t* sec, const wchar_t* key, char* out, int cap) {   // an ASCII setting (the controller lines)
    wchar_t w[800]; ini_str(sec, key, w, 800); int i = 0; for (; w[i] && i < cap - 1; i++) out[i] = (char)(w[i] < 128 ? w[i] : '?'); out[i] = 0;
}
static void ini_put_narrow(const wchar_t* sec, const wchar_t* key, const char* v) { wchar_t w[800]; int i = 0; for (; v[i] && i < 799; i++) w[i] = (wchar_t)(u8)v[i]; w[i] = 0; ini_put_str(sec, key, w); }
static void prof_mark_changed() { if (G.profActive != -1) { G.profActive = -1; ini_put(L"play", L"profile", -1); } }   // the setup no longer matches the profile it came from
static bool g_padIniDirty, g_mapIniDirty;   // a slider being dragged changes the setup many times a second: the file is written once, when the mouse lets go
static void map_changed() {
    pad_map_clamp(G.map); OB o(G.mapLine, sizeof G.mapLine); pad_map_encode(G.map, o); prof_mark_changed();
    if (G.dragId == H_SLIDER) { g_mapIniDirty = true; return; }
    ini_put_narrow(L"play", L"buttons", G.mapLine);
}
static void prof_save_ini(int k) {
    PadProfile& pf = G.prof[k]; wchar_t sec[16]; WB w(sec, 16); w.s(L"controller").u((u64)k + 1);
    ini_put(sec, L"used", pf.used ? 1 : 0); ini_put_str(sec, L"name", pf.name); ini_put_narrow(sec, L"layout", pf.used ? pf.pad : ""); ini_put_narrow(sec, L"buttons", pf.used ? pf.map : "");
}
static void pad_changed();
static void prof_save(int k) {   // the setup in use into profile k
    if (k < 0 || k >= PADPROF_N) return; PadProfile& pf = G.prof[k];
    pf.used = true; int i = 0; for (; G.padLine[i] && i < (int)sizeof pf.pad - 1; i++) pf.pad[i] = G.padLine[i]; pf.pad[i] = 0;
    for (i = 0; G.mapLine[i] && i < (int)sizeof pf.map - 1; i++) pf.map[i] = G.mapLine[i]; pf.map[i] = 0;
    prof_save_ini(k); G.profActive = k; ini_put(L"play", L"profile", k);
}
static void prof_load(int k) {   // profile k becomes the setup in use (the phone picks it up with the next live update)
    if (k < 0 || k >= PADPROF_N || !G.prof[k].used) return;
    pad_decode(G.prof[k].pad, G.pad); pad_map_decode(G.prof[k].map, G.map); G.padSel = -1; G.mapPick = -1;
    pad_changed(); map_changed(); G.profActive = k; ini_put(L"play", L"profile", k);
}
static void pad_changed() {   // after any change in the controller editor: tidy, remember, and the phone picks it up with the next live update
    prof_mark_changed();
    pad_clamp(G.pad);
    OB o(G.padLine, sizeof G.padLine); pad_encode(G.pad, o);
    if (G.dragId == H_SLIDER) { g_padIniDirty = true; return; }
    wchar_t w[720]; int i = 0; for (; G.padLine[i] && i < 719; i++) w[i] = (wchar_t)(u8)G.padLine[i]; w[i] = 0;
    ini_put_str(L"play", L"controller", w);
}
static int* pad_slider_ref(int which) {
    PadStyle& p = G.pad; PadItem* it = G.padSel >= 0 && G.padSel < PK_N ? &p.it[G.padSel] : 0;
    switch (which) {
    case SL_PAD_OPAC: return &p.opacity; case SL_PAD_FILL: return &p.fillA; case SL_PAD_LINE: return &p.lineA; case SL_PAD_SIZE: return &p.size;
    case SL_PAD_BORDER: return &p.border; case SL_PAD_ROUND: return &p.round; case SL_PAD_KNOB: return &p.knob; case SL_PAD_DEAD: return &p.dead;
    case SL_PAD_ISIZE: return it ? &it->size : 0; case SL_PAD_IALPHA: return it ? &it->alpha : 0;
    }
    return 0;
}
static int* map_slider_ref(int which) { return which == SL_MAP_MOUSE ? &G.map.mouse : 0;
}
static void settings_save_remote() {
    settings_save_devices();
    ini_put(L"remote", L"on", G.rmOn ? 1 : 0); ini_put(L"remote", L"funnel", G.fnOn ? 1 : 0); ini_put(L"remote", L"fans", G.rmFan ? 1 : 0); ini_put(L"remote", L"mix", G.rmMix ? 1 : 0); ini_put(L"remote", L"actions", G.rmAct ? 1 : 0); ini_put(L"remote", L"powerActions", G.rmPow ? 1 : 0); ini_put(L"remote", L"discover", G.rmDiscover ? 1 : 0); ini_put(L"remote", L"trust", G.rmTrust ? 1 : 0); ini_put(L"remote", L"events", G.rmEvt ? 1 : 0); ini_put(L"remote", L"drop", G.rmDrop ? 1 : 0); ini_put(L"remote", L"screen", G.rmScreen ? 1 : 0); ini_put(L"remote", L"control", G.rmInput ? 1 : 0);
    ini_put(L"play", L"on", G.gsOn ? 1 : 0); ini_put(L"play", L"control", G.gsCtl ? 1 : 0); ini_put(L"play", L"sound", G.gsAudio ? 1 : 0); ini_put(L"play", L"pads", G.gsPad ? 1 : 0); ini_put(L"play", L"matchScreen", G.gsMatch ? 1 : 0); ini_put(L"play", L"blank", G.gsBlank ? 1 : 0);
    ini_put(L"alerts", L"on", G.alOn ? 1 : 0); ini_put(L"alerts", L"rules", G.alRules); ini_put(L"alerts", L"ntfy", G.alNtfy ? 1 : 0);
    { wchar_t tw[64]; acopy(tw, 64, G.alTopic); ini_put_secret(L"alerts", L"topic", tw); } ini_put_secret(L"alerts", L"discord", G.alDiscord);
    ini_put_u64(L"alerts", L"crashSeen", G.alCrashSeen);
}
static void settings_load_remote() {
    G.rmOn = ini_int(L"remote", L"on", 0) != 0;
    G.fnOn = ini_int(L"remote", L"funnel", 0) != 0;
    G.rmAct = ini_int(L"remote", L"actions", 0) != 0; G.rmPow = ini_int(L"remote", L"powerActions", 0) != 0;   // both off unless turned on
    G.rmMix = ini_int(L"remote", L"mix", 0) != 0;
    G.rmFan = ini_int(L"remote", L"fans", 0) != 0;   // off unless the person turned it on
    G.rmEvt = ini_int(L"remote", L"events", 0) != 0; G.rmDrop = ini_int(L"remote", L"drop", 0) != 0; G.rmScreen = ini_int(L"remote", L"screen", 0) != 0; G.rmInput = ini_int(L"remote", L"control", 0) != 0;
    G.gsOn = ini_int(L"play", L"on", 0) != 0; G.gsCtl = ini_int(L"play", L"control", 1) != 0; G.gsAudio = ini_int(L"play", L"sound", 1) != 0; G.gsPad = ini_int(L"play", L"pads", 1) != 0;
    G.gsMatch = ini_int(L"play", L"matchScreen", 0) != 0; G.gsBlank = ini_int(L"play", L"blank", 0) != 0;
    {   wchar_t d[32]; ini_str(L"play", L"changedDisplay", d, 32); if (d[0]) { playhost_restore(d); ini_put_str(L"play", L"changedDisplay", L""); } }   // a crash left a display at the viewer's resolution
    {   wchar_t w[720]; ini_str(L"play", L"controller", w, 720); char a[720]; int i = 0; for (; w[i] && i < 719; i++) a[i] = (char)(w[i] < 128 ? w[i] : '?'); a[i] = 0;
        pad_decode(a, G.pad); G.padSel = -1; OB o(G.padLine, sizeof G.padLine); pad_encode(G.pad, o); }
    {   char a[200]; ini_narrow(L"play", L"buttons", a, 200); pad_map_decode(a, G.map); OB o(G.mapLine, sizeof G.mapLine); pad_map_encode(G.map, o); G.mapPick = -1; G.profEdit = -1;
        for (int k = 0; k < PADPROF_N; k++) { PadProfile& pf = G.prof[k]; wchar_t sec[16]; WB w(sec, 16); w.s(L"controller").u((u64)k + 1);
            pf.used = ini_int(sec, L"used", 0) != 0; ini_str(sec, L"name", pf.name, PADPROF_NAME); ini_narrow(sec, L"layout", pf.pad, sizeof pf.pad); ini_narrow(sec, L"buttons", pf.map, sizeof pf.map);
            if (!pf.name[0]) { WB n(pf.name, PADPROF_NAME); n.s(L"Profile ").u((u64)k + 1); } }
        G.profActive = iclamp(ini_int(L"play", L"profile", -1), -1, PADPROF_N - 1); if (G.profActive >= 0 && !G.prof[G.profActive].used) G.profActive = -1; }
    G.rmDiscover = false; G.rmTrust = false;   // discovery and PIN pairing always start off: they switch themselves off after 15 minutes
    WritePrivateProfileStringW(L"remote", L"key", 0, G.iniPath);   // the single shared key of older versions is gone: phones pair again (see the changelog)
    {   DevRec recs[DEV_MAX]; int n = 0;
        for (int i = 0; i < DEV_MAX; i++) {
            wchar_t k[8]; WB kb(k, 8); kb.c('d').u((u64)i);
            char v[170]; ini_secret(L"devices", k, v, 170); if (!v[0]) continue;
            DevRec& d = recs[n]; mem_zero(&d, sizeof d); int p = 0, f = 0;   // id|key|name|created
            for (; v[p]; p++) { if (v[p] == '|') { f++; continue; } if (f == 0 && a_len(d.id) < 8) d.id[a_len(d.id)] = v[p]; else if (f == 1 && a_len(d.key) < 29) d.key[a_len(d.key)] = v[p]; else if (f == 2 && a_len(d.name) < 23) d.name[a_len(d.name)] = v[p]; else if (f == 3 && v[p] >= '0' && v[p] <= '9') d.created = d.created * 10 + (u64)(v[p] - '0'); }
            if (a_len(d.id) == 8 && rp_key_valid(d.key)) n++;
        }
        remote_devices_load(recs, n);
        char mt[32]; ini_secret(L"remote", L"metrics", mt, 32); if (rp_key_valid(mt)) remote_set_metrics_token(mt);
    }
    G.alOn = ini_int(L"alerts", L"on", 0) != 0;
    G.wkOn = ini_int(L"alerts", L"weekly", 0) != 0; G.wkLast = ini_u64(L"alerts", L"weeklyLast");
    G.alRules = (u32)ini_int(L"alerts", L"rules", AL_ALL) & AL_ALL;
    if (!ini_int(L"alerts", L"slowInit", 0)) { G.alRules |= 1u << AL_SLOW; ini_put(L"alerts", L"slowInit", 1); ini_put(L"alerts", L"rules", G.alRules); }   // the slow-PC alert is on for existing settings too
    G.alNtfy = ini_int(L"alerts", L"ntfy", 0) != 0;
    ini_secret(L"alerts", L"topic", G.alTopic, 48); if (!al_topic_ok(G.alTopic)) G.alTopic[0] = 0;
    { static char dc[260]; ini_secret(L"alerts", L"discord", dc, 260); acopy(G.alDiscord, 256, dc); if (!al_discord_url(G.alDiscord)) G.alDiscord[0] = 0; }
    G.alCrashSeen = ini_u64(L"alerts", L"crashSeen");
    if (g_secretsLegacy) { g_secretsLegacy = false; settings_save_remote(); }   // seal what an older version left in the clear
}
// [overlay]: the game overlay. Fonts as n... (numbers) and l... (labels).
static void ov_k(wchar_t* k, const wchar_t* pfx, const wchar_t* name) { WB w(k, 32); w.s(pfx).s(name); }
static void ov_font_k(wchar_t* k, const wchar_t* pfx, wchar_t pre, const wchar_t* name) { WB w(k, 32); w.s(pfx).c(pre).s(name); }
// One overlay setup into an ini section; pfx keeps profile keys apart from the section's own keys.
static void ov_put(const wchar_t* sec, const wchar_t* pfx, const OvSettings& s) {
    wchar_t k[32];
#define OVP(name, v) do { ov_k(k, pfx, name); ini_put(sec, k, v); } while (0)
    OVP(L"on", s.on ? 1 : 0); OVP(L"when", s.when); OVP(L"show", s.show); OVP(L"corner", s.corner); OVP(L"order", (u32)ov_order_pack(s)); OVP(L"orderhi", (u32)(ov_order_pack(s) >> 32));
    OVP(L"padTop", s.padTop); OVP(L"padBottom", s.padBottom); OVP(L"padSide", s.padSide);
    OVP(L"gap", s.gap); OVP(L"labelGap", s.labelGap); OVP(L"labels", s.labels ? 1 : 0);
    OVP(L"smooth", s.smooth ? 1 : 0); OVP(L"capture", s.capture ? 1 : 0);
    OVP(L"good", s.tempGood); OVP(L"high", s.tempHigh); OVP(L"cpuHigh", s.cpuHigh); OVP(L"gpuHigh", s.gpuHigh);
#undef OVP
    const OvFont* f[2] = {&s.num, &s.lab}; const wchar_t pre[2] = {'n', 'l'};
    for (int i = 0; i < 2; i++) {
        ov_font_k(k, pfx, pre[i], L"Face"); ini_put_str(sec, k, f[i]->face);
        ov_font_k(k, pfx, pre[i], L"Size"); ini_put(sec, k, f[i]->size);
        ov_font_k(k, pfx, pre[i], L"Weight"); ini_put(sec, k, f[i]->weight);
        ov_font_k(k, pfx, pre[i], L"Spacing"); ini_put(sec, k, f[i]->spacing);
        ov_font_k(k, pfx, pre[i], L"Color"); ini_put(sec, k, f[i]->color);
        ov_font_k(k, pfx, pre[i], L"Border"); ini_put(sec, k, f[i]->border);
        ov_font_k(k, pfx, pre[i], L"BorderColor"); ini_put(sec, k, f[i]->borderColor);
    }
}
static void ov_get(const wchar_t* sec, const wchar_t* pfx, OvSettings& s) {
    ov_defaults(s);
    wchar_t k[32];
#define OVG(name, d) (ov_k(k, pfx, name), ini_int(sec, k, d))
    s.on = OVG(L"on", 0) != 0; s.when = OVG(L"when", s.when); s.show = (u32)OVG(L"show", (int)s.show);
    s.corner = OVG(L"corner", s.corner); {   // two ints; an older file has only the first seven counters, and the battery ones follow them
        u64 lo = (u32)OVG(L"order", (int)(u32)ov_order_pack(s)); int hi = OVG(L"orderhi", -1);
        ov_order_unpack(s, hi == -1 ? ((lo & 0xFFFFFFFull) | (7ull << 28) | (8ull << 32) | (9ull << 36)) : (lo | ((u64)(u32)hi << 32)));
    }
    s.padTop = OVG(L"padTop", s.padTop); s.padBottom = OVG(L"padBottom", s.padBottom); s.padSide = OVG(L"padSide", s.padSide);
    s.gap = OVG(L"gap", s.gap); s.labelGap = OVG(L"labelGap", s.labelGap);
    s.labels = OVG(L"labels", 1) != 0; s.smooth = OVG(L"smooth", 0) != 0; s.capture = OVG(L"capture", 1) != 0;
    s.tempGood = (u32)OVG(L"good", (int)s.tempGood); s.tempHigh = (u32)OVG(L"high", (int)s.tempHigh);
    s.cpuHigh = OVG(L"cpuHigh", s.cpuHigh); s.gpuHigh = OVG(L"gpuHigh", s.gpuHigh);
#undef OVG
    OvFont* f[2] = {&s.num, &s.lab}; const wchar_t pre[2] = {'n', 'l'};
    for (int i = 0; i < 2; i++) {
        wchar_t face[32];
        ov_font_k(k, pfx, pre[i], L"Face"); ini_str(sec, k, face, 32); if (face[0]) wcopy(f[i]->face, 32, face);
        ov_font_k(k, pfx, pre[i], L"Size"); f[i]->size = ini_int(sec, k, f[i]->size);
        ov_font_k(k, pfx, pre[i], L"Weight"); f[i]->weight = ini_int(sec, k, f[i]->weight);
        ov_font_k(k, pfx, pre[i], L"Spacing"); f[i]->spacing = ini_int(sec, k, f[i]->spacing);
        ov_font_k(k, pfx, pre[i], L"Color"); f[i]->color = (u32)ini_int(sec, k, (int)f[i]->color);
        ov_font_k(k, pfx, pre[i], L"Border"); f[i]->border = ini_int(sec, k, f[i]->border);
        ov_font_k(k, pfx, pre[i], L"BorderColor"); f[i]->borderColor = (u32)ini_int(sec, k, (int)f[i]->borderColor);
    }
    ov_sanitize(s);
}
static void settings_save_overlay() {
    ov_put(L"overlay", L"", G.ov);
    for (int i = 0; i < 16; i++) { wchar_t k[24]; WB w(k, 24); w.s(L"custom").u((u64)i); ini_put(L"overlay", k, G.ovCust[i]); }
    G.ovDirty = false;
}
static void settings_load_overlay() {
    ov_get(L"overlay", L"", G.ov);
    G.ovStyleOpen = ini_int(L"overlay", L"styleOpen", 0) != 0;
    for (int i = 0; i < 16; i++) { wchar_t k[24]; WB w(k, 24); w.s(L"custom").u((u64)i); G.ovCust[i] = (u32)ini_int(L"overlay", k, 0xFFFFFF) & 0xFFFFFF; }
}
static void settings_save_taskbar() {
    ini_put(L"taskbar", L"on", G.tbOn ? 1 : 0); ini_put(L"taskbar", L"show", G.tbMask);
    ini_put(L"taskbar", L"opacity", G.tbStyle.opacity); ini_put(L"taskbar", L"borderW", G.tbStyle.borderW); ini_put(L"taskbar", L"borderOpacity", G.tbStyle.borderOpacity);
    ini_put(L"taskbar", L"borderColor", G.tbStyle.borderColor == TB_AUTO ? -1 : (int)G.tbStyle.borderColor);
    ini_put(L"taskbar", L"tile", G.tbStyle.tile == TB_AUTO ? -1 : (int)G.tbStyle.tile);
    ini_put_str(L"taskbar", L"fontFace", G.tbStyle.face); ini_put(L"taskbar", L"fontWeight", G.tbStyle.weight); ini_put(L"taskbar", L"fontSize", G.tbStyle.size);
    ini_put(L"taskbar", L"fontSpacing", G.tbStyle.spacing); ini_put(L"taskbar", L"fontOutline", G.tbStyle.outline);
    ini_put(L"taskbar", L"fontColor", G.tbStyle.textColor == TB_AUTO ? -1 : (int)G.tbStyle.textColor);
    ini_put(L"taskbar", L"fontOutlineColor", G.tbStyle.outlineColor == TB_AUTO ? -1 : (int)G.tbStyle.outlineColor);
    for (int i = 0; i <= TB_N; i++) { wchar_t k[16]; WB w(k, 16); w.s(L"line").u((u64)i); ini_put(L"taskbar", k, G.tbStyle.line[i] == TB_AUTO ? -1 : (int)G.tbStyle.line[i]); }
}
static int* tb_slider_ref(int which) { return which == SL_TB_OPACITY ? &G.tbStyle.opacity : which == SL_TB_BORDER ? &G.tbStyle.borderW : which == SL_TB_BOPACITY ? &G.tbStyle.borderOpacity : which == SL_TB_SIZE ? &G.tbStyle.size : which == SL_TB_SPACE ? &G.tbStyle.spacing : which == SL_TB_OUTLINE ? &G.tbStyle.outline : 0; }
static void tb_changed() { taskbar_set_style(G.tbStyle); settings_save_taskbar(); }
static void settings_save_app() { ini_put(L"app", L"handheld", G.handheld ? 1 : 0); ini_put(L"app", L"minTaskbar", G.minTaskbar ? 1 : 0); ini_put(L"app", L"interval", G.interval); ini_put(L"app", L"half", G.half ? 1 : 0);
    ini_put(L"app", L"closeMinimizes", G.closeMin ? 1 : 0); ini_put(L"app", L"startMinimized", G.startMin ? 1 : 0); ini_put(L"laptop", L"auto", G.lapAuto ? 1 : 0); ini_put(L"app", L"driverMode", G.driverMode); ini_put(L"fans", L"fullspeed", G.critC); }
static void settings_save_fan(int i) {
    FanSettings& s = G.fanSet[i]; wchar_t sec[32]; fan_section(i, sec);
    ini_put(sec, L"mode", s.mode); ini_put(sec, L"fixed", s.fixedPct); ini_put(sec, L"hysteresis", s.hysteresisC); ini_put(sec, L"slowdown", s.downStep);
    for (int k = 0; k < CURVE_PTS; k++) {
        wchar_t kt[8], kp[8]; WB a(kt, 8); a.c('t').u((u64)k); WB b(kp, 8); b.c('p').u((u64)k);
        ini_put(sec, kt, s.curve.t[k]); ini_put(sec, kp, s.curve.p[k]);
    }
}
static void cpu_orig_load() {   // the plan's values from before this app first changed them
    G.cpuHaveOrig = ini_int(L"cpu_original", L"saved", 0) != 0;
    if (!G.cpuHaveOrig) return;
    for (int i = 0; i < CP_COUNT; i++) {
        wchar_t kh[8], ka[8], kd[8]; WB a(kh, 8); a.c('h').u((u64)i); WB b(ka, 8); b.c('a').u((u64)i); WB c(kd, 8); c.c('d').u((u64)i);
        G.cpuOrig.have[i] = ini_int(L"cpu_original", kh, 0) != 0;
        G.cpuOrig.ac[i] = (u32)ini_int(L"cpu_original", ka, 0); G.cpuOrig.dc[i] = (u32)ini_int(L"cpu_original", kd, 0);
    }
}
static void cpu_orig_save() {
    ini_put(L"cpu_original", L"saved", 1);
    for (int i = 0; i < CP_COUNT; i++) {
        wchar_t kh[8], ka[8], kd[8]; WB a(kh, 8); a.c('h').u((u64)i); WB b(ka, 8); b.c('a').u((u64)i); WB c(kd, 8); c.c('d').u((u64)i);
        ini_put(L"cpu_original", kh, G.cpuOrig.have[i] ? 1 : 0); ini_put(L"cpu_original", ka, G.cpuOrig.ac[i]); ini_put(L"cpu_original", kd, G.cpuOrig.dc[i]);
    }
}

static u64 ini_hex(const wchar_t* sec, const wchar_t* key) {
    wchar_t b[40]; GetPrivateProfileStringW(sec, key, L"", b, 40, G.iniPath);
    u64 v = 0;
    for (int i = 0; b[i]; i++) {
        wchar_t c = b[i]; int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) break;
        v = (v << 4) | (u64)d;
    }
    return v;
}
static void ini_put_hex(const wchar_t* sec, const wchar_t* key, u64 v) { wchar_t b[24]; WB w(b, 24); w.hex(v, 16); WritePrivateProfileStringW(sec, key, b, G.iniPath); }

// ---- full mode (PawnIO) ----
static void pl_draft_from_current() {
    PowerLimits p = intel_decode_limits(G.full.limitRaw, G.full.powerUnitW);
    G.pl1Draft = iround(p.pl1W); G.pl2Draft = iround(p.pl2W);
}
// Starts full mode when it's chosen. The power limits found here are only "original" if this app hasn't
// changed them since Windows started: limits reset at every restart, so the saved original applies only
// while the current value is still the one this app wrote.
static void full_begin() {
    crash_step("start full mode");
    G.spdStarted = false; G.spdN = 0;
    full_start(G.cpu, G.os.pawnio, G.os.elevated, G.full);
    mem_zero(&G.fl, sizeof G.fl);
    if (G.full.state == FS_ON && G.full.haveLimits) {
        u64 applied = ini_hex(L"cpu_limits", L"applied"), orig = ini_hex(L"cpu_limits", L"original");
        if (orig && applied == G.full.limitRaw) G.full.origLimitRaw = orig;
        pl_draft_from_current();
    }
}
static void sio_ini_clear();
static void full_end() { if (G.sio.state == 1) { full_sio_restore_all(G.sio); sio_ini_clear(); } mem_zero(&G.sio, sizeof G.sio); full_stop(); mem_zero(&G.full, sizeof G.full); mem_zero(&G.fl, sizeof G.fl); G.spdStarted = false; G.spdN = 0; }


// ======================================================================= control: fans and tuning
// A card the app can control: NVIDIA through NVML/NVAPI, AMD through ADL Overdrive8, Intel through IGCL.
static bool gpu_ctl(const GpuInfo& g) { return g.nv || g.vtKind >= VT_AMD; }
static bool gpu_fan_ok(int i) { return i >= 0 && i < G.gpuN && gpu_ctl(G.gpu[i]) && G.gpu[i].canFan; }
static bool gpu_tune_ok(int i) { return i >= 0 && i < G.gpuN && gpu_ctl(G.gpu[i]) && (G.gpu[i].canOffsets || G.gpu[i].canPower); }
static bool gpu_is_nv(int i) { return i >= 0 && i < G.gpuN && (G.gpu[i].vendorId == 0x10DE || G.gpu[i].vtKind >= VT_AMD); }   // cards the tuning page lists
// Live readings: NVIDIA's library (nv) or Windows' own GPU readings (kmt).
static bool gpu_live(int i) { return i >= 0 && i < G.gpuN && (G.gpu[i].nv || G.gpu[i].kmt); }
// CPU package power: the processor through PawnIO in full mode, otherwise Windows' energy meter.
static bool cpu_power_now(double* w) {
    if (G.full.state == FS_ON && G.fl.powerOk) { *w = G.fl.pkgW; return true; }
    if (G.emiOk) { *w = G.emiW; return true; }
    return false;
}

// While any graphics card fan is in manual, settings.ini says so ([gpu_fans] dirty). A run that is ended with the guardian ended too
// leaves the fans where they were; the next start sees the marker and hands them back (fans_recover_start).
static bool g_gpuFanMark;
static void gpu_fan_mark(bool on) { if (on == g_gpuFanMark) return; g_gpuFanMark = on; ini_put(L"gpu_fans", L"dirty", on ? 1 : 0); }
static void fans_to_card(int i) {
    if (!gpu_fan_ok(i)) return;
    for (u32 f = 0; f < G.gpu[i].fanCount; f++) nv_fan_auto(G.gpu[i], f);
    G.fanLastSet[i] = -1; G.fanSt[i].applied = -1;
    bool any = false; for (int k = 0; k < G.gpuN; k++) if (G.fanLastSet[k] >= 0) any = true;
    if (!any) gpu_fan_mark(false);
}

// ---- motherboard fans (Super I/O) ----
static void sio_ini_clear() { for (int i = 0; i < 8; i++) { wchar_t k[8]; WB w(k, 8); w.c('m').u((u64)i); WritePrivateProfileStringW(L"sio_original", k, 0, G.iniPath); } ini_put(L"sio_original", L"dirty", 0); }
static void sio_ini_store(int i) {
    wchar_t km[8], kc[8]; WB a(km, 8); a.c('m').u((u64)i); WB b(kc, 8); b.c('c').u((u64)i);
    ini_put(L"sio_original", km, G.sio.origMode[i]); ini_put(L"sio_original", kc, G.sio.origCmd[i]); ini_put(L"sio_original", L"dirty", 1);
}
static void sio_ini_load_settings() {
    G.sioSrc = iclamp(ini_int(L"sio_fans", L"source", 0), 0, 1);
    for (int i = 0; i < 8; i++) {
        wchar_t km[12], kf[12], kp[12]; WB a(km, 12); a.s(L"mode").u((u64)i); WB b(kf, 12); b.s(L"fixed").u((u64)i); WB c(kp, 12); c.s(L"preset").u((u64)i);
        FanSettings& d = G.sioSet[i]; d.mode = FAN_AUTO; d.fixedPct = iclamp(ini_int(L"sio_fans", kf, 60), SIO_MIN_PCT, 100); d.hysteresisC = 3; d.downStep = 5;
        G.sioPre[i] = iclamp(ini_int(L"sio_fans", kp, 1), 0, 2); curve_preset(d.curve, G.sioPre[i], SIO_MIN_PCT);
        G.sioDraft[i] = d; G.sioLast[i] = -1; G.sioSt[i].applied = -1;
    }
}
static void sio_save(int i) {
    wchar_t km[12], kf[12], kp[12]; WB a(km, 12); a.s(L"mode").u((u64)i); WB b(kf, 12); b.s(L"fixed").u((u64)i); WB c(kp, 12); c.s(L"preset").u((u64)i);
    ini_put(L"sio_fans", km, G.sioSet[i].mode); ini_put(L"sio_fans", kf, G.sioSet[i].fixedPct); ini_put(L"sio_fans", kp, G.sioPre[i]); ini_put(L"sio_fans", L"source", G.sioSrc);
}
static void sio_msg(int kind, const wchar_t* a) { WB m(G.sioMsg, 300); m.s(a); G.sioMsgKind = kind; }
static void sio_release(int i) {
    if (G.sio.origSaved[i]) full_sio_set_fan(G.sio, i, -1);
    G.sioLast[i] = -1; G.sioSt[i].applied = -1;
    bool any = false; for (int k = 0; k < 8; k++) if (G.sio.origSaved[k]) any = true;
    if (!any) sio_ini_clear();
}
static bool sio_temp(double* t) {
    if (G.sioSrc == 0) { if (G.full.state == FS_ON && G.fl.pkgTempOk) { *t = G.fl.pkgTemp; return true; } return false; }
    for (int i = 0; i < G.gpuN; i++) if (G.gl[i].ok) { *t = (double)G.gl[i].tempC; return true; }
    return false;
}
static void sio_tick(double dt) {
    if (G.sio.state != 1 || !G.sio.canControl) return;
    double t = 0; bool ok = sio_temp(&t);
    for (int i = 0; i < G.sio.fanN && i < 8; i++) {
        FanSettings& s = G.sioSet[i];
        if (s.mode == FAN_AUTO) { if (G.sio.origSaved[i]) sio_release(i); continue; }
        if (!G.os.elevated) continue;
        int v = fan_step(s, G.sioSt[i], ok, t, G.critC, SIO_MIN_PCT, dt);
        if (v < 0) { sio_release(i); continue; }
        if (v == G.sioLast[i]) continue;
        bool first = !G.sio.origSaved[i];
        int rc = full_sio_set_fan(G.sio, i, v);
        if (rc) {
            s.mode = FAN_AUTO; G.sioDraft[i].mode = FAN_AUTO; sio_save(i); G.sioLast[i] = -1; G.sioSt[i].applied = -1;
            sio_msg(3, L"The fan controller didn't accept the speed, so that fan is back under the BIOS. This board may hand its fans to another chip.");
        } else { G.sioLast[i] = v; if (first) sio_ini_store(i); }
    }
}
static void sio_put_back_saved() {   // fans left in manual by a copy of OSOVR that ended: back to the modes saved when it took them
    if (!ini_int(L"sio_original", L"dirty", 0)) return;
    for (int i = 0; i < G.sio.fanN && i < 8; i++) {
        wchar_t km[8], kc[8]; WB a(km, 8); a.c('m').u((u64)i); WB b(kc, 8); b.c('c').u((u64)i);
        int m = ini_int(L"sio_original", km, -1), c = ini_int(L"sio_original", kc, -1);
        if (m >= 0 && c >= 0) full_sio_put_back(G.sio, i, m, c);
    }
    sio_ini_clear();
}
static void sio_scan() {
    if (G.full.state != FS_ON) { sio_msg(1, L"Turn on full mode first."); return; }
    if (!G.os.elevated) { sio_msg(0, L"Reading the motherboard chip needs administrator rights."); return; }
    full_sio_probe(G.full, G.sio);
    if (G.sio.state == 1) {
        sio_put_back_saved();   // OSOVR ended while it had fans in manual: give them back first
        sio_ini_load_settings(); G.sioMsg[0] = 0;
    } else sio_msg(1, G.sio.why);
}
static void fan_control_tick(double dt) {
    sio_tick(dt);
    for (int i = 0; i < G.gpuN; i++) {
        if (!gpu_fan_ok(i)) continue;
        FanSettings& s = G.fanSet[i];
        if (s.mode == FAN_AUTO) { if (G.fanLastSet[i] >= 0) fans_to_card(i); continue; }
        if (!G.os.elevated) continue;
        int minP = G.gpu[i].fanMin ? (int)G.gpu[i].fanMin : 30;
        int v = fan_step(s, G.fanSt[i], G.gl[i].ok, (double)G.gl[i].tempC, G.critC, minP, dt);
        if (v < 0) { fans_to_card(i); continue; }
        if (v == G.fanLastSet[i]) continue;
        int err = 0;
        for (u32 f = 0; f < G.gpu[i].fanCount; f++) { int e = nv_set_fan(G.gpu[i], f, (u32)v); if (e) err = e; }
        if (err) {
            fans_to_card(i);
            s.mode = FAN_AUTO; G.fanDraft[i].mode = FAN_AUTO; settings_save_fan(i);
            WB m(G.fanMsg, 360); m.s(L"Couldn't set the fan speed. ").s(nv_error_text(err)).s(L" The card is back on its own curve.");
            G.fanMsgKind = 3;
        } else { if (G.fanLastSet[i] < 0) gpu_fan_mark(true); G.fanLastSet[i] = v; }
    }
}

static void tune_set(int i, int core, int mem, u32 pow) {
    GpuInfo& g = G.gpu[i];
    if (g.canOffsets) nv_set_offsets(g, core, mem);
    if (g.canPower && pow) nv_set_power(g, pow);
}
static void tune_msg(int kind, const wchar_t* a, const wchar_t* b = 0) { WB m(G.tune.msg, 360); m.s(a); if (b) m.c(' ').s(b); G.tune.msgKind = kind; }

static void tune_revert(const wchar_t* why) {
    TuneState& t = G.tune; int i = t.gpu;
    tune_set(i, t.prevCore, t.prevMem, t.prevPow);
    G.dCore[i] = t.prevCore; G.dMem[i] = t.prevMem; G.dPow[i] = t.prevPow;
    t.phase = 0; 
    tune_msg(t.msgKind == 3 ? 3 : 1, why);
}
static void tune_apply() {
    if (G.at.on) return;   // a one-click tune is running
    int i = G.tuneGpu; if (!gpu_tune_ok(i)) return;
    TuneState& t = G.tune;
    if (!G.os.elevated) { tune_msg(0, L"Changing GPU settings needs administrator rights. Use Restart as administrator in the status bar."); return; }
    t.gpu = i; t.prevCore = G.aCore[i]; t.prevMem = G.aMem[i]; t.prevPow = G.aPow[i];
    t.newCore = G.dCore[i]; t.newMem = G.dMem[i]; t.newPow = G.dPow[i];
    GpuInfo& g = G.gpu[i];
    int e = 0;
    if (g.canOffsets) e = nv_set_offsets(g, t.newCore, t.newMem);
    if (!e && g.canPower && t.newPow != t.prevPow) e = nv_set_power(g, t.newPow);
    if (e) { tune_set(i, t.prevCore, t.prevMem, t.prevPow); tune_msg(3, L"The driver refused the change.", nv_error_text(e)); return; }
    if (g.canOffsets) {   // some laptop drivers accept the request but keep the stock clocks: check it took
        GpuLive chk; mem_zero(&chk, sizeof chk); gpu_sample(g, chk, GL_OFFSETS);
        bool memOk = g.memOffMax <= g.memOffMin || chk.memOff == t.newMem;
        if (chk.coreOff != t.newCore || !memOk) {
            tune_set(i, t.prevCore, t.prevMem, t.prevPow);
            tune_msg(3, L"The driver accepted the change but kept its own clocks, so nothing was applied. This GPU's maker may lock overclocking.");
            return;
        }
    }
    t.phase = 1; t.elapsed = 0; t.loadN = t.loadHigh = 0; t.peakTemp = 0; t.msg[0] = 0; 
}
static void tune_keep() {
    TuneState& t = G.tune; int i = t.gpu;
    G.aCore[i] = t.newCore; G.aMem[i] = t.newMem; G.aPow[i] = t.newPow;
    t.phase = 0; 
    tune_msg(2, L"Settings kept. They last until the driver restarts or you restart the PC.");
}
static void tune_tick(double dt) {
    TuneState& t = G.tune; if (!t.phase) return;
    GpuLive& l = G.gl[t.gpu];
    if (t.phase == 1) {
        t.elapsed += dt;
        if (!l.ok && l.lastErr) { t.msgKind = 3; tune_revert(L"The GPU stopped responding during the test, so the previous settings are back. Try smaller offsets."); return; }
        if (l.tempC >= 90) {
            wchar_t b[200]; WB w(b, 200); w.s(L"The GPU reached ").u(l.tempC).s(L" \x00B0" L"C during the test, so the previous settings are back.");
            t.msgKind = 3; tune_revert(b); return;
        }
        t.loadN++; if (l.loadPct >= 60) t.loadHigh++; if (l.tempC > t.peakTemp) t.peakTemp = l.tempC;
        if (t.elapsed >= 60) { t.phase = 2; t.confirmLeft = 15; }
    } else if (t.phase == 2) {
        t.confirmLeft -= dt;
        if (t.confirmLeft <= 0) { t.msgKind = 1; tune_revert(L"No answer in 15 seconds, so the previous settings are back."); }
    }
}

static void tune_reset_defaults() {
    if (G.at.on) return;   // a one-click tune is running
    int i = G.tuneGpu; if (!gpu_tune_ok(i)) return;
    if (!G.os.elevated) { tune_msg(0, L"Changing GPU settings needs administrator rights. Use Restart as administrator in the status bar."); return; }
    GpuInfo& g = G.gpu[i];
    u32 pw = g.canPower ? g.powDefMW : 0;
    int e = 0;
    if (g.canOffsets) e = nv_set_offsets(g, 0, 0);
    if (!e && g.canPower) e = nv_set_power(g, pw);
    if (e) { tune_msg(3, L"The driver refused the reset.", nv_error_text(e)); return; }
    G.aCore[i] = G.dCore[i] = 0; G.aMem[i] = G.dMem[i] = 0; G.aPow[i] = G.dPow[i] = pw;
    
    tune_msg(1, L"Back to the card's default clocks and power limit.");
}

// ---- game performance: HAGS, timer resolution, core pinning ----
static void sp_save() {
    ini_put(L"sysperf", L"timer", G.spTimerHold ? 1 : 0); ini_put(L"sysperf", L"pin", G.spPin.mode); ini_put(L"sysperf", L"n", G.spPin.n);
    for (int i = 0; i < PIN_MAX_RULES; i++) { wchar_t k[16]; WB w(k, 16); w.s(L"r").u((u64)i); ini_put_str(L"sysperf", k, i < G.spPin.n ? G.spPin.rule[i] : L""); }
}
static int sp_pin_possible(int mode) {   // 1 when this CPU can do the mode
    return mode == PIN_PCORE ? G.spPcore != 0 : mode == PIN_VCACHE ? pin_vcache_group(G.spL3, G.spL3n) >= 0 : 1;
}
static void sp_init() {
    G.spInit = true;
    G.spL3n = sp_l3_groups(G.spL3, 8);
    int eff[64]; for (int i = 0; i < 64; i++) eff[i] = -1;
    for (int i = 0; i < G.cpu.coreCount; i++) for (int k = 0; k < G.cpu.core[i].lpCount; k++) { int lp = G.cpu.core[i].lp[k]; if (lp >= 0 && lp < 64) eff[lp] = G.cpu.core[i].effClass; }
    G.spPcore = G.cpu.hybrid ? pin_pcore_mask(eff, 64) : 0;
    G.spPin.pcore = G.spPcore;
    G.spPin.mode = iclamp(ini_int(L"sysperf", L"pin", 0), 0, 2);
    G.spPin.n = 0;
    for (int i = 0; i < PIN_MAX_RULES; i++) { wchar_t k[16]; WB w(k, 16); w.s(L"r").u((u64)i); ini_str(L"sysperf", k, G.spPin.rule[G.spPin.n], 64); if (G.spPin.rule[G.spPin.n][0]) G.spPin.n++; }
    G.spHagsHave = sp_hags_read(&G.spHags);
    sp_timer_global_read(&G.spGlobalTimer);
    if (ini_int(L"sysperf", L"timer", 0)) G.spTimerHold = sp_timer_hold(true);
}
static void sp_tick() {
    if (!G.spInit || G.spPin.mode == PIN_OFF || G.spPin.n == 0 || (G.tickN % 3) != 0) return;
    int touched = 0, refused = 0;
    G.spPinLive = sp_pin_scan(G.spPin, &touched, &refused);
    if (refused) G.spPinRefused = refused;
}
static void sp_msg(int kind, const wchar_t* a, int err = 0) { WB m(G.spMsg, 200); m.s(a); if (err) m.s(L" Windows error ").u((u64)(u32)err).c('.'); G.spMsgKind = kind; }
static void sp_act(int id, int arg) {
    switch (id) {
    case H_SP_HAGS:
        if (!G.os.elevated) { sp_msg(0, L"Changing this needs administrator rights. Use Restart as administrator in the status bar."); break; }
        { int e = sp_hags_write(arg == 1); if (e) sp_msg(3, L"Windows refused the change.", e); else { G.spHags = arg == 1 ? 2 : 1; G.spHagsHave = true; sp_msg(2, L"Saved. Restart Windows for hardware GPU scheduling to switch."); } }
        break;
    case H_SP_TIMER:
        if (sp_timer_hold(arg == 1)) { G.spTimerHold = arg == 1; sp_save(); G.spMsg[0] = 0; } else sp_msg(3, L"Windows didn't accept the timer request.");
        break;
    case H_SP_TGLOBAL:
        if (!G.os.elevated) { sp_msg(0, L"Changing this needs administrator rights. Use Restart as administrator in the status bar."); break; }
        { int e = sp_timer_global_write(arg == 1); if (e) sp_msg(3, L"Windows refused the change.", e); else { G.spGlobalTimer = arg == 1; sp_msg(2, L"Saved. It applies after a restart of Windows."); } }
        break;
    case H_SP_PINMODE:
        if (arg != PIN_OFF && !sp_pin_possible(arg)) { sp_msg(0, arg == PIN_PCORE ? L"This CPU has one kind of core, so there are no P-cores to pick." : L"This CPU has no cache-heavy group of cores (3D V-Cache)."); break; }
        if (arg == PIN_OFF) sp_pin_restore();
        G.spPin.mode = arg; G.spPinLive = 0; G.spPinRefused = 0; G.spMsg[0] = 0; sp_save();
        break;
    case H_SP_PICK:
        G.spPick = !G.spPick; if (G.spPick) G.spAppN = sp_visible_apps(G.spApps, 10);
        break;
    case H_SP_ADD:
        if (arg >= 0 && arg < G.spAppN && G.spPin.n < PIN_MAX_RULES) {
            bool dup = false; for (int i = 0; i < G.spPin.n; i++) if (pin_name_match(G.spPin.rule[i], G.spApps[arg].name)) dup = true;
            if (!dup) wcopy(G.spPin.rule[G.spPin.n++], 64, G.spApps[arg].name);
            sp_save(); G.spPick = false;
        }
        break;
    case H_SP_DEL:
        if (arg >= 0 && arg < G.spPin.n) {
            sp_pin_restore();   // put every pinned game back; the rest are pinned again on the next tick
            for (int i = arg; i + 1 < G.spPin.n; i++) wcopy(G.spPin.rule[i], 64, G.spPin.rule[i + 1]);
            G.spPin.n--; sp_save();
        }
        break;
    }
}
static void perf_card(Layout& L) {
    int top; card_begin(L, L"Game performance", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"Windows-level switches that matter for frame pacing. None needs a driver or touches game files. Hardware GPU scheduling and the timer policy are Windows settings; pinning only changes which cores a game is allowed to run on, and it is undone when you remove the game or close this app.", C_MUTED, F_SMALL);
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    int x = L.left;
    // HAGS
    text(L"Hardware GPU scheduling", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
    int hs = hags_state(G.spHagsHave, G.spHags);
    segmented(x + S(190), L.y + S(2), offOn, 2, hs == 1 ? 1 : 0, H_SP_HAGS, hs >= 0 && G.os.elevated);
    L.y += S(38);
    para(L, hs < 0 ? L"This PC's GPU or Windows version doesn't offer the switch (it needs Windows 10 2004 or later and a recent GPU driver)." : L"Lets the GPU manage its own memory scheduling. It is a prerequisite for DLSS frame generation on some cards and helps latency in some games, hurts in a few. Takes a restart.", C_MUTED, F_SMALL);
    hline(x, L.right, L.y, C_LINESOFT); L.y += S(6);
    // timer
    TimerInfo ti; sp_timer_query(&ti);
    text(L"Timer resolution", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
    static const wchar_t* const tm[2] = {L"Windows default", L"Hold finest"};
    segmented(x + S(190), L.y + S(2), tm, 2, G.spTimerHold ? 1 : 0, H_SP_TIMER, ti.ok);
    L.y += S(38);
    if (ti.ok) {
        wchar_t t[200]; WB w(t, 200);
        auto ms = [&](u32 u) { int h = timer_hundredths_ms(u); w.u((u64)(h / 100)).c('.').c((wchar_t)('0' + (h / 10) % 10)).c((wchar_t)('0' + h % 10)); };
        w.s(L"Right now "); ms(ti.curU); w.s(L" ms. The finest this PC allows is "); ms(ti.maxU); w.s(L" ms and the idle default is "); ms(ti.minU); w.s(L" ms. A finer tick gives games steadier sleeps and frame limiters at a small idle-power cost.");
        para(L, t, C_MUTED, F_SMALL);
    }
    text(L"Applies to all programs", R(x + S(16), L.y, x + S(186), L.y + S(34)), F_BODY, C_MUTED);
    segmented(x + S(190), L.y + S(2), offOn, 2, G.spGlobalTimer ? 1 : 0, H_SP_TGLOBAL, G.os.elevated);
    L.y += S(38);
    para(L, L"Since Windows 11 a timer request only affects the program that makes it, so holding the finest tick here helps this app, not your game. The switch above restores the older behavior for every program (a restart is needed).", C_MUTED, F_SMALL);
    hline(x, L.right, L.y, C_LINESOFT); L.y += S(6);
    // pinning
    text(L"Pin games to", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
    static const wchar_t* const pm[3] = {L"Off", L"P-cores", L"V-Cache CCD"};
    segmented(x + S(190), L.y + S(2), pm, 3, G.spPin.mode, H_SP_PINMODE, true);
    L.y += S(38);
    wchar_t pt[260]; { WB w(pt, 260);
        if (G.spPcore) w.s(L"Hybrid CPU: P-cores are available. "); else w.s(L"This CPU has one kind of core. ");
        int v = pin_vcache_group(G.spL3, G.spL3n);
        if (v >= 0) { w.s(L"A V-Cache group of ").u((u64)(G.spL3[v].kb / 1024)).s(L" MB L3 was found. "); } else w.s(L"No 3D V-Cache group found. ");
        w.s(L"Games on your list are limited to that set while they run. Anti-cheat protected games usually block this, and are skipped."); }
    para(L, pt, C_MUTED, F_SMALL);
    for (int i = 0; i < G.spPin.n; i++) {
        text(G.spPin.rule[i], R(x + S(10), L.y, x + S(330), L.y + S(34)), F_BODY, C_INK);
        button(x + S(340), L.y + S(2), L"Remove", H_SP_DEL, i, false, true, true);
        L.y += S(34);
    }
    if (G.spPin.n < PIN_MAX_RULES) { button(x, L.y, G.spPick ? L"Cancel" : L"Add from running apps", H_SP_PICK, 0, false, true); L.y += ROW_BTN; }
    if (G.spPick) {
        if (!G.spAppN) para(L, L"No windowed programs found. Start the game first, then try again.", C_MUTED, F_SMALL);
        for (int i = 0; i < G.spAppN; i++) { button(x + S(10), L.y, G.spApps[i].name, H_SP_ADD, i, false, true, true); L.y += S(38); }
    }
    if (G.spPin.mode != PIN_OFF && G.spPin.n) {
        wchar_t st[160]; WB w(st, 160); w.u((u64)G.spPinLive).s(L" running program(s) pinned"); if (G.spPinRefused) w.s(L", ").u((u64)G.spPinRefused).s(L" refused by Windows");
        para(L, st, C_MUTED, F_SMALL);
    }
    if (G.spMsg[0]) notice(L, G.spMsgKind, G.spMsg);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

// ---- CPU tuning (Windows power settings) ----
static bool cpu_draft_changed() {
    for (int i = 0; i < CP_COUNT; i++) if (G.cpuPow.have[i] && G.cpuDraft.ac[i] != G.cpuPow.ac[i]) return true;
    return false;
}
static bool cpu_differs_from_orig() {
    if (!G.cpuHaveOrig) return false;
    for (int i = 0; i < CP_COUNT; i++) if (G.cpuOrig.have[i] && (G.cpuOrig.ac[i] != G.cpuPow.ac[i] || G.cpuOrig.dc[i] != G.cpuPow.dc[i])) return true;
    return false;
}
static void cpu_msg(int kind, const wchar_t* a, int err = 0) {
    WB m(G.cpuMsg, 300); m.s(a); if (err) m.s(L" Windows error ").u((u64)(u32)err).c('.'); G.cpuMsgKind = kind;
}
static void cpu_apply() {
    if (G.at.on) return;   // a one-click tune is running
    if (!G.os.elevated) { cpu_msg(0, L"Changing processor settings needs administrator rights. Use Restart as administrator in the status bar."); return; }
    if (!G.cpuHaveOrig) { G.cpuOrig = G.cpuPow; G.cpuHaveOrig = true; cpu_orig_save(); }
    CpuPower w = G.cpuDraft;
    if (w.ac[CP_MINSTATE] > w.ac[CP_MAXSTATE]) w.ac[CP_MINSTATE] = w.ac[CP_MAXSTATE];
    if (w.ac[CP_MINSTATE1] > w.ac[CP_MAXSTATE1]) w.ac[CP_MINSTATE1] = w.ac[CP_MAXSTATE1];
    if (w.ac[CP_PARKMIN] > w.ac[CP_PARKMAX]) w.ac[CP_PARKMIN] = w.ac[CP_PARKMAX];
    for (int i = 0; i < CP_COUNT; i++) { w.have[i] = G.cpuPow.have[i]; w.dc[i] = w.ac[i]; }   // same value plugged in and on battery
    int e = cpu_power_write(w);
    cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow;
    if (e) cpu_msg(3, L"Windows refused the change.", e);
    else {
        wchar_t plan[64]; cpu_power_plan_name(plan, 64);
        WB m(G.cpuMsg, 300); m.s(L"Applied to the ").s(plan[0] ? plan : L"active").s(L" power plan. It stays after a restart; Restore original undoes it."); G.cpuMsgKind = 2;
    }
}
static void cpu_restore() {
    if (G.at.on) return;   // a one-click tune is running
    if (!G.os.elevated) { cpu_msg(0, L"Changing processor settings needs administrator rights. Use Restart as administrator in the status bar."); return; }
    if (!G.cpuHaveOrig) return;
    CpuPower w = G.cpuOrig;
    for (int i = 0; i < CP_COUNT; i++) w.have[i] = w.have[i] && G.cpuPow.have[i];
    int e = cpu_power_write(w);
    cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow;
    if (e) cpu_msg(3, L"Windows refused the change.", e); else cpu_msg(1, L"The power plan's original processor settings are back.");
}

// ---- Intel package power limits (full mode). They reset at every Windows restart. ----
static int pl_top() {   // slider maximum in watts
    PowerLimits o = intel_decode_limits(G.full.origLimitRaw, G.full.powerUnitW);
    double top = o.pl1W > o.pl2W ? o.pl1W : o.pl2W;
    if (top >= 1000) return 400;                       // firmware set "no limit"
    int t = (int)(top * 1.25 / 5 + 0.999) * 5;
    return t < 30 ? 30 : t;
}
static void pl_msg(int kind, const wchar_t* a, int err = 0) {
    WB m(G.plMsg, 260); m.s(a); if (err) m.s(L" Error ").i(err).c('.'); G.plMsgKind = kind;
}
static void pl_apply() {
    if (G.at.on) return;   // a one-click tune is running
    if (!G.os.elevated) { pl_msg(0, L"Changing power limits needs administrator rights."); return; }
    int p1 = G.pl1Draft, p2 = G.pl2Draft; if (p1 > p2) p2 = p1;   // the long-term limit can't exceed the boost limit
    int e = full_set_limits(G.full, p1, p2);
    pl_draft_from_current();
    if (e == 0) {
        ini_put_hex(L"cpu_limits", L"original", G.full.origLimitRaw); ini_put_hex(L"cpu_limits", L"applied", G.full.limitRaw);
        pl_msg(2, L"Applied. These limits last until Windows restarts; Restore original undoes them sooner.");
    } else if (e == -2) pl_msg(0, L"Your BIOS locked these limits, so they can't change from Windows.");
    else if (e == -3) pl_msg(0, L"The processor kept its own values. Some laptops and BIOSes override power limits.");
    else pl_msg(3, L"The change didn't go through.", e);
}
static void pl_restore() {
    if (G.at.on) return;   // a one-click tune is running
    if (!G.os.elevated) { pl_msg(0, L"Changing power limits needs administrator rights."); return; }
    int e = full_write_limit_raw(G.full, G.full.origLimitRaw);
    pl_draft_from_current();
    ini_put_hex(L"cpu_limits", L"applied", G.full.limitRaw);
    if (e == 0) pl_msg(1, L"The original power limits are back."); else pl_msg(3, L"Couldn't restore the original limits.", e);
}

// ======================================================================= Safe-Mode Guard
static bool full_on();
static u64 ini_hex(const wchar_t* sec, const wchar_t* key);
static void ini_put_hex(const wchar_t* sec, const wchar_t* key, u64 v);
static void cpu_snap_save(const wchar_t* sec, const CpuPower& c) {
    for (int i = 0; i < CP_COUNT; i++) {
        wchar_t kh[8], ka[8], kd[8]; WB a(kh, 8); a.c('h').u((u64)i); WB b(ka, 8); b.c('a').u((u64)i); WB d(kd, 8); d.c('d').u((u64)i);
        ini_put(sec, kh, c.have[i] ? 1 : 0); ini_put(sec, ka, c.ac[i]); ini_put(sec, kd, c.dc[i]);
    }
}
static void cpu_snap_load(const wchar_t* sec, CpuPower& c) {
    mem_zero(&c, sizeof c);
    for (int i = 0; i < CP_COUNT; i++) {
        wchar_t kh[8], ka[8], kd[8]; WB a(kh, 8); a.c('h').u((u64)i); WB b(ka, 8); b.c('a').u((u64)i); WB d(kd, 8); d.c('d').u((u64)i);
        c.have[i] = ini_int(sec, kh, 0) != 0; c.ac[i] = (u32)ini_int(sec, ka, 0); c.dc[i] = (u32)ini_int(sec, kd, 0);
    }
}
static void pl_draft_from_current();
static void guard_clear_pending() { ini_put(L"guard", L"preview", 0); ini_put(L"guard", L"pvmask", 0); }

// Undoes whatever the preview changed, using only the snapshot. Safe to run on the watchdog thread when the
// window is frozen: it touches the fans, the power plan and the power limits, not the window.
static void guard_emergency() {
    PreviewState& p = G.pv;
    if (p.mask & PV_FAN) for (int i = 0; i < G.gpuN; i++) fans_to_card(i);
    if (p.mask & PV_CPU) { CpuPower w = p.cpu; for (int i = 0; i < CP_COUNT; i++) w.have[i] = w.have[i] && G.cpuPow.have[i]; cpu_power_write(w); }
    if (p.mask & PV_POWERMODE) cpu_power_mode_set(p.pm);
    if ((p.mask & PV_PL) && G.full.state == FS_ON && p.plRaw) full_write_limit_raw(G.full, p.plRaw);
    guard_clear_pending();
}
static void preview_note(const wchar_t* t) { WB w(G.pv.note, 300); w.s(t); G.pv.noteUntil = GetTickCount64() + 9000; }
// Called right before a fan, power-mode, processor-setting, power-limit or laptop-mode change: keeps what it
// replaces and starts the 15-second countdown. The window can still change it again, and the first snapshot stays.
static void preview_open(u32 kind, const wchar_t* what) {
    PreviewState& p = G.pv;
    if (!(p.mask & kind)) {
        switch (kind) {
        case PV_FAN: for (int i = 0; i < MAX_GPUS; i++) p.fan[i] = G.fanSet[i]; break;
        case PV_POWERMODE: p.pm = cpu_power_mode_get(); ini_put(L"guard", L"pm", p.pm); break;
        case PV_CPU: p.cpu = G.cpuPow; cpu_snap_save(L"guard_cpu", p.cpu); break;
        case PV_PL: p.plRaw = G.full.limitRaw; break;
        case PV_LAP: { LapView v; lap_view(v); p.lapCur = v.cur; } break;
        }
        wchar_t old[160]; wcopy(old, 160, p.what); WB w(p.what, 160); if (old[0]) w.s(old).s(L", "); w.s(what);
    }
    p.mask |= kind;
    p.note[0] = 0;
    pv_start(p.t); p.deadline = GetTickCount64() + (ULONGLONG)GUARD_PREVIEW_SECS * 1000; p.last = GetTickCount64();
    ini_put(L"guard", L"preview", 1); ini_put(L"guard", L"pvmask", (i64)p.mask); ini_put_str(L"guard", L"pvwhat", p.what);
    guard_watch_arm(p.deadline, guard_emergency);
}
static void preview_close() { guard_watch_disarm(); G.pv.t.on = false; G.pv.mask = 0; G.pv.fanDirty = 0; G.pv.what[0] = 0; guard_clear_pending(); }
static void preview_keep() {
    PreviewState& p = G.pv; if (!p.t.on) return;
    for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) if (p.fanDirty & (1u << i)) settings_save_fan(i);
    preview_close();
}
// why: 0 you pressed Revert, 1 no answer in time, 2 the window had stopped responding
static void preview_revert(int why) {
    PreviewState& p = G.pv; if (!p.mask) return;
    guard_watch_disarm();   // the window is answering after all (or the watchdog has already finished)
    u32 m = p.mask; wchar_t what[160]; wcopy(what, 160, p.what);
    guard_emergency();   // the hardware and the power plan, from the snapshot
    if (m & PV_FAN) {
        for (int i = 0; i < MAX_GPUS; i++) { G.fanSet[i] = p.fan[i]; G.fanDraft[i] = p.fan[i]; G.fanLastSet[i] = p.fan[i].mode == FAN_AUTO ? G.fanLastSet[i] : -2; G.fanSt[i].applied = -1; }
        fan_control_tick(0);   // the restored curve, or the card's own control
    }
    if (m & PV_CPU) { cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow; }
    if ((m & PV_PL) && G.full.state == FS_ON) pl_draft_from_current();
    if ((m & PV_LAP) && G.lapOn) { lap_set_mode(p.lapCur); lap_touch(); }
    preview_close();
    wchar_t b[300]; WB w(b, 300);
    w.s(L"Reverted: ").s(what).s(why == 0 ? L" is back to what it was." : why == 1 ? L" is back to what it was, because there was no answer within 15 seconds."
                                                                             : L" is back to what it was, because the window stopped responding.");
    preview_note(b);
}
static void preview_tick() {
    PreviewState& p = G.pv; if (!p.t.on) return;
    ULONGLONG now = GetTickCount64(); double dt = (double)(now - p.last) / 1000.0; p.last = now;
    if (now >= p.deadline + 1500 || guard_watch_fired()) { bool fired = guard_watch_fired(); guard_watch_clear_fired(); preview_revert(fired ? 2 : 1); return; }
    if (pv_step(p.t, dt) || now >= p.deadline) preview_revert(1);
}

// ---- tweaks in effect, and Safe stock mode ----
static int guard_bits_now() {
    int b = 0;
    for (int i = 0; i < G.gpuN; i++) {
        if (!gpu_tune_ok(i)) continue;
        bool pw = G.gpu[i].canPower && G.aPow[i] && G.gpu[i].powDefMW && G.aPow[i] != G.gpu[i].powDefMW;
        if (G.aCore[i] || G.aMem[i] || pw) b |= GB_GPU;
    }
    if (cpu_differs_from_orig()) b |= GB_CPU;
    if (full_on() && G.full.haveLimits && G.full.limitRaw != G.full.origLimitRaw) b |= GB_PL;
    for (int i = 0; i < G.gpuN; i++) if (gpu_fan_ok(i) && G.fanSet[i].mode != FAN_AUTO) b |= GB_FAN;
    if (G.lapAuto && G.lapOn) b |= GB_LAP;
    return b;
}
static void amd_restore_all();
static void safe_stock_apply(int bits) {
    GuardState& g = G.gd; wchar_t list[200]; WB l(list, 200); bool need = false;
    for (int i = 0; i < G.gpuN; i++) if (gpu_fan_ok(i) && G.fanSet[i].mode != FAN_AUTO) {
        G.fanSet[i].mode = FAN_AUTO; G.fanDraft[i] = G.fanSet[i]; settings_save_fan(i); fans_to_card(i);
    }
    if (bits & GB_FAN) l.s(L"fan curves to automatic, ");
    if (G.os.elevated) {
        if (cpu_differs_from_orig()) cpu_restore();
        if (full_on() && G.full.haveLimits && G.full.limitRaw != G.full.origLimitRaw) pl_restore();
        amd_restore_all();
        if (G.sio.state == 1) for (int k = 0; k < 8; k++) if (G.sioSet[k].mode != FAN_AUTO) { G.sioSet[k].mode = FAN_AUTO; G.sioDraft[k].mode = FAN_AUTO; sio_save(k); sio_release(k); }
        for (int i = 0; i < G.gpuN; i++) {
            if (!gpu_tune_ok(i)) continue;
            GpuInfo& gi = G.gpu[i];
            if (!(G.aCore[i] || G.aMem[i] || (gi.canPower && G.aPow[i] && G.aPow[i] != gi.powDefMW))) continue;
            if (gi.canOffsets) nv_set_offsets(gi, 0, 0);
            u32 pw = gi.canPower ? gi.powDefMW : 0; if (gi.canPower && pw) nv_set_power(gi, pw);
            G.aCore[i] = G.dCore[i] = 0; G.aMem[i] = G.dMem[i] = 0; G.aPow[i] = G.dPow[i] = pw;
        }
    } else if (bits & (GB_CPU | GB_PL | GB_GPU)) need = true;
    if (bits & GB_GPU) l.s(L"GPU offsets, ");
    if (bits & GB_CPU) l.s(L"processor power settings, ");
    if (bits & GB_PL) l.s(L"power limits, ");
    if (G.lapAuto) { G.lapAuto = false; if (G.lapOn) lap_set_auto(false); settings_save_app(); }
    if (bits & GB_LAP) l.s(L"laptop auto mode, ");
    if (G.pv.t.on) preview_revert(0);
    WB e(g.extra, 260);
    if (l.n >= 2) { l.n -= 2; l.p[l.n] = 0; e.s(L"Reset to stock: ").s(list).s(L". "); }
    else e.s(L"Nothing needed resetting. ");
    e.s(L"The startup profile and auto mode won't run until you leave Safe stock mode.");
    if (need) e.s(L" Some resets need administrator rights: use Restart as administrator, then leave and re-enter if needed.");
    ini_put_str(L"guard", L"extra", g.extra);
}
static void guard_engage(const wchar_t* reason, int bits) {
    GuardState& g = G.gd;
    g.safe = true; g.banner = 1; wcopy(g.reason, 320, reason);
    ini_put(L"guard", L"safe", 1); ini_put_str(L"guard", L"reason", g.reason);
    safe_stock_apply(bits);
}
static void guard_leave() {
    GuardState& g = G.gd; g.safe = false; g.banner = 0; g.reason[0] = g.extra[0] = 0;
    ini_put(L"guard", L"safe", 0); ini_put_str(L"guard", L"reason", L""); ini_put_str(L"guard", L"extra", L"");
}
// At start-up, before the window: finish a preview that never got an answer, restore Safe stock mode, and
// start the event-log pass.
static void guard_init() {
    GuardState& g = G.gd; mem_zero(&g, sizeof g);
    g.prevBits = ini_int(L"guard", L"bits", 0); g.prevApplied = ini_hex(L"guard", L"applied");
    g.safe = ini_int(L"guard", L"safe", 0) == 1;
    if (g.safe) { g.banner = 1; ini_str(L"guard", L"reason", g.reason, 320); ini_str(L"guard", L"extra", g.extra, 260); }
    g.readyBy = GetTickCount64() + 40000;
    if (ini_int(L"guard", L"preview", 0) == 1) {   // OSOVR or Windows stopped while a change was on trial
        u32 mask = (u32)ini_int(L"guard", L"pvmask", 0); wchar_t what[160]; ini_str(L"guard", L"pvwhat", what, 160);
        if ((mask & PV_CPU) && G.os.elevated) {
            CpuPower w; cpu_snap_load(L"guard_cpu", w);
            for (int i = 0; i < CP_COUNT; i++) w.have[i] = w.have[i] && G.cpuPow.have[i];
            cpu_power_write(w); cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow;
        }
        if (mask & PV_POWERMODE) cpu_power_mode_set(ini_int(L"guard", L"pm", 1));
        guard_clear_pending();
        wchar_t b[320]; WB w(b, 320);
        w.s(L"OSOVR or Windows stopped within 15 seconds of a change to ").s(what[0] ? what : L"your settings").s(L", so the change was rolled back. Boot loop guard: nothing is re-applied automatically.");
        guard_engage(b, g.prevBits | GB_FAN);
        g.ready = true; return;
    }
    if (g.safe) { G.lapAuto = false; ini_put(L"laptop", L"auto", 0); }
    g.scanRun = true;
    u64 seen = ini_hex(L"guard", L"seen"), now = health_now_sec();
    health_guard_scan_start(seen && seen < now ? seen : now - 86400);
}
static void guard_tick() {
    GuardState& g = G.gd;
    if (g.scanRun) {
        GuardScan sc;
        if (health_guard_scan_get(sc)) {
            g.scanRun = false; g.ready = true;
            u64 now = health_now_sec(); ini_put_hex(L"guard", L"seen", now);
            bool blame = false; int idx = guard_pick(sc.ev, sc.n, g.prevBits, g.prevApplied, &blame);
            if (idx >= 0) {
                const GuardEvent& e = sc.ev[idx];
                int core = e.apic >= 0 ? guard_core_for_apic(G.cpu, (unsigned)e.apic) : -1;
                wchar_t b[320]; WB w(b, 320); guard_diagnose(w, e, g.prevBits, core);
                if (blame) {
                    w.s(L". Active at the time: "); guard_bits_text(w, g.prevBits); w.c('.');
                    guard_engage(b, g.prevBits);
                } else if (g.safe) {
                    WB x(g.extra, 260); x.s(L"It happened again in Safe stock mode: ").s(b).s(L". The settings OSOVR applies are probably not the cause; look at BIOS overclock or memory profiles, cooling and the hardware.");
                } else {
                    wcopy(g.reason, 320, b); g.banner = 2;
                    WB x(g.extra, 260); x.s(L"OSOVR had no tweaks applied then, so nothing was changed.");
                }
            }
        } else if (GetTickCount64() > g.readyBy) { g.scanRun = false; g.ready = true; }
        return;
    }
    if (!g.ready) return;
    // Keep a note of which tweaks are in effect, so a crash tomorrow can be blamed on them (or not).
    int b = guard_bits_now();
    if (b != g.bits) {
        if (b & ~g.bits) { g.appliedSec = health_now_sec(); ini_put_hex(L"guard", L"applied", g.appliedSec); }
        g.bits = b; ini_put(L"guard", L"bits", b);
    }
}

static void lock_reset_all() { for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) if (G.lockApplied[i]) { nv_lock_reset(G.gpu[i]); G.lockApplied[i] = 0; } }
static void restore_all() {   // exit, crash, shutdown: hand fans back and undo an unconfirmed test
    lock_reset_all();
    if (G.pv.t.on) guard_emergency();   // a change still on trial goes back
    if (G.tune.phase) { tune_set(G.tune.gpu, G.tune.prevCore, G.tune.prevMem, G.tune.prevPow); G.tune.phase = 0; }
    at_stop();   // a one-click tune in progress goes back too
    for (int i = 0; i < G.gpuN; i++) if (G.fanLastSet[i] >= 0 || G.fanSet[i].mode != FAN_AUTO) fans_to_card(i);
    if (G.sio.state == 1) full_sio_restore_all(G.sio);   // motherboard fans too (a crash or a shutdown used to leave them in manual)
}

// ======================================================================= sampling
static bool full_on();
static void stress_tick(double dt);
static void bench_tick();
static void stab_tick(double dt);
static void bin_tick();
static void guard_tick();
static void preview_tick();
static void temps_record();
static void frame_tick();
static int tb_gpu();
static void live_update();
static bool remote_watched() {   // a phone has asked for something in the last 15 seconds
    if (!G.rmOn || !remote_running()) return false;
    static ULONGLONG at; static bool val;   // asked several times a tick: the answer is good for a fifth of a second
    ULONGLONG now = GetTickCount64(); if (at && now - at < 200) return val;
    RemoteStatus st; remote_status(st);
    val = st.state == RS_ON && (st.lastTick || st.linkTick) && now - (st.lastTick > st.linkTick ? st.lastTick : st.linkTick) < 15000; at = now;
    return val;
}
static bool live_gpu_wanted();
static void alerts_tick();
static void fanguard_tick();
static void fg_clean_exit();
static void fans_recover_start();
static void funnel_tick();
static void startup_profile_apply();
static int temp_gpu();
static void core_label(wchar_t* out, int cap, int core);
static void sensors_build() {
    G.rowN = 0;
    auto row = [](const wchar_t* group, const wchar_t* name, const wchar_t* unit, double v, int dec, int state) {
        if (G.rowN >= 128) return;
        SensorRow& r = G.rows[G.rowN++]; r.group = group; wcopy(r.name, 48, name); r.unit = unit; r.v = v; r.dec = dec; r.state = state;
    };
    bool c = G.cpuL.ready;
    row(L"Processor", L"Total load", L"%", G.cpuL.totalLoad, 0, c ? 0 : 2);
    row(L"Processor", L"Fastest core", L"MHz", G.cpuL.fastestMHz, 0, c ? 0 : 2);
    row(L"Processor", L"Average effective clock", L"MHz", G.cpuL.avgEffMHz, 0, c ? 0 : 2);
    {   // full mode readings (state 1 = needs full mode / PawnIO; 2 = no data yet)
        const FullLive& f = G.fl; bool on = full_on(); int st = on ? (f.ok ? 0 : 2) : 1;
        row(L"Processor", G.cpu.isAmd ? L"Temperature" : L"Package temperature", L"\x00B0" L"C", f.pkgTemp, 0, on && f.pkgTempOk ? 0 : on ? 2 : 1);
        { double pw = 0; bool pok = cpu_power_now(&pw); row(L"Processor", L"Package power", L"W", pw, 1, pok ? 0 : on ? 2 : 1); }
        row(L"Processor", G.cpu.hybrid ? L"Core voltage, P-cores" : L"Core voltage", L"V", f.vidP, 3, on && f.vidOk ? 0 : on ? 2 : 1);
        if (on && G.cpu.hybrid && f.vidE > 0) row(L"Processor", L"Core voltage, E-cores", L"V", f.vidE, 3, 0);
        if (on && f.coreTempOk) for (int i = 0; i < G.cpu.coreCount; i++) {
            wchar_t nm[32], lb[8]; core_label(lb, 8, i); WB w(nm, 32); w.s(L"Core ").s(lb).s(L" temperature");
            row(L"Processor", nm, L"\x00B0" L"C", f.coreTemp[i], 0, 0);
        }
        if (on) for (int k = 0; k < f.ccdN; k++) {
            wchar_t nm[32]; WB w(nm, 32); w.s(L"Core die ").u((u64)k + 1).s(L" temperature");
            row(L"Processor", nm, L"\x00B0" L"C", f.ccdTemp[k], 0, 0);
        }
        if (on && f.clocksOk) for (int i = 0; i < G.cpu.coreCount; i++) {
            wchar_t nm[32], lb[8]; core_label(lb, 8, i); WB w(nm, 32); w.s(L"Core ").s(lb).s(L" clock");
            row(L"Processor", nm, L"MHz", f.coreMHz[i], 0, 0);
        }
        (void)st;
    }
    row(L"Memory", L"In use", L"GB", (double)(G.mem.totalB - G.mem.availB) / 1073741824.0, 1, G.mem.totalB ? 0 : 2);
    row(L"Memory", L"Load", L"%", G.mem.loadPct, 0, G.mem.totalB ? 0 : 2);
    for (int i = 0; i < G.gpuN; i++) {
        if (!gpu_live(i)) continue;
        const wchar_t* gname = G.gpu[i].name;
        GpuLive& l = G.gl[i];
        if (G.gpu[i].nv) {   // NVIDIA's library: every reading exists once the first sample is in
            int st = l.ok ? 0 : 2;
            row(gname, L"Temperature", L"\x00B0" L"C", l.tempC, 0, st);
            row(gname, L"Board power", L"W", l.powerMW / 1000.0, 1, st);
            row(gname, L"Core clock", L"MHz", l.coreMHz, 0, st);
            row(gname, L"Memory clock", L"MHz", l.memMHz, 0, st);
            row(gname, L"Load", L"%", l.loadPct, 0, st);
            if (G.gpu[i].fanCount) { double f = 0; for (u32 k = 0; k < G.gpu[i].fanCount; k++) f += l.fanPct[k]; row(gname, L"Fans", L"%", f / G.gpu[i].fanCount, 0, st); }
            row(gname, L"Memory used", L"GB", l.vramUsed / 1073741824.0, 1, st);
            continue;
        }
        // Windows' readings: each driver shares a different set, so only the ones it reports get a row.
        if (!l.ok) { row(gname, L"Readings", L"", 0, 0, 2); continue; }
        int before = G.rowN;
        if (l.have & GV_TEMP) row(gname, L"Temperature", L"\x00B0" L"C", l.tempC, 0, 0);
        if (l.have & GV_POWERPCT) row(gname, L"Power, share of its limit", L"%", l.powerPermille / 10.0, 1, 0);
        if (l.have & GV_CORE) row(gname, L"Core clock", L"MHz", l.coreMHz, 0, 0);
        if (l.have & GV_MEM) row(gname, L"Memory clock", L"MHz", l.memMHz, 0, 0);
        if (l.have & GV_LOAD) row(gname, L"Load", L"%", l.loadPct, 0, 0);
        if (l.have & GV_FANRPM) row(gname, L"Fan", L"RPM", l.fanRpm, 0, 0);
        if (G.rowN == before) row(gname, L"Readings", L"", 0, 0, 3);
    }
    for (int i = 0; i < G.st.diskN; i++) {   // drive temperatures (read while this tab or Storage is open)
        const StorDisk& d = G.st.disk[i];
        if (!d.tempOk && !d.asleep) continue;
        wchar_t nm[48]; WB w(nm, 48); w.s(L"Disk ").u((u64)d.num).s(L", ").s(d.model);
        row(L"Storage", nm, L"\x00B0" L"C", d.tempC, 0, d.asleep || !d.tempOk ? 2 : 0);
    }
    for (int i = 0; i < G.net.n; i++) {   // connected network hardware (read while this tab or Network is open)
        const NetAdapter& a = G.net.a[i];
        if (a.oper != OPER_UP || !a.hardware) continue;
        wchar_t nm[48];
        { WB w(nm, 48); w.s(a.alias).s(L" download"); } row(L"Network", nm, L"Mbps", a.rxBps * 8 / 1e6, 2, a.rateOk ? 0 : 2);
        { WB w(nm, 48); w.s(a.alias).s(L" upload"); } row(L"Network", nm, L"Mbps", a.txBps * 8 / 1e6, 2, a.rateOk ? 0 : 2);
        if (a.wifi && a.wlanConn && a.signal > 0) { WB w(nm, 48); w.s(a.alias).s(L" signal"); row(L"Network", nm, L"%", a.signal, 0, 0); }
    }
    {   // laptop firmware (Dell, no driver), then Dell SMM through PawnIO, else nothing readable
        const BoardSensors& bs = G.bs; const DellSmm& sm = G.fl.dell;
        if (bs.state == BSS_OK && bs.source != BS_NONE) {
            for (int k = 0; k < bs.tempN; k++) row(L"Laptop (Dell firmware)", bs.temp[k].label, L"\x00B0" L"C", bs.temp[k].c, 0, bs.temp[k].c >= 0 ? 0 : 2);
            for (int k = 0; k < bs.fanN; k++) row(L"Laptop (Dell firmware)", bs.fan[k].label, L"RPM", bs.fan[k].rpm, 0, bs.fan[k].rpm >= 0 ? 0 : 2);
        } else if (full_on() && sm.present && (sm.tempN || sm.fanN)) {
            for (int k = 0; k < sm.tempN; k++) { wchar_t nm[24]; WB w(nm, 24); w.s(L"Sensor ").u((u64)k + 1); row(L"Laptop (Dell SMM)", nm, L"\x00B0" L"C", sm.tempC[k], 0, sm.tempC[k] >= 0 ? 0 : 2); }
            for (int k = 0; k < sm.fanN; k++) { wchar_t nm[24]; WB w(nm, 24); w.s(L"Fan ").u((u64)k + 1); row(L"Laptop (Dell SMM)", nm, L"% of max", sm.fanPct[k], 0, sm.fanPct[k] >= 0 ? 0 : 2); }
        } else row(L"Mainboard", L"Voltages and fan speeds", L"", 0, 0, bs.state == BSS_DENIED ? 4 : 3);
    }
    for (int k = 0; k < G.rowN; k++) {
        // Rows come and go (full mode, GPUs), so min/max follow the sensor's name, not its position.
        u32 key = 2166136261u;
        for (const wchar_t* q = G.rows[k].group; q && *q; q++) key = (key ^ (u32)*q) * 16777619u;
        for (const wchar_t* q = G.rows[k].name; *q; q++) key = (key ^ (u32)*q) * 16777619u;
        if (G.rkey[k] != key) { G.rkey[k] = key; G.rseen[k] = false; }
        if (G.rows[k].state) continue;
        double v = G.rows[k].v;
        if (!G.rseen[k]) { G.rmin[k] = G.rmax[k] = v; G.rseen[k] = true; }
        if (v < G.rmin[k]) G.rmin[k] = v; if (v > G.rmax[k]) G.rmax[k] = v;
    }
}

// A discrete laptop graphics card sleeps when it's idle, and reading it would wake it, so on battery it's
// only read while a tab that shows it is open (or a fan curve needs it).
static bool on_battery() { SYSTEM_POWER_STATUS ps; mem_zero(&ps, sizeof ps); return GetSystemPowerStatus(&ps) && ps.ACLineStatus == 0; }

// ---- can the window be seen? ----
// Minimized, hidden in the notification area, on another virtual desktop (cloaked), or completely covered by the window in
// front (a full-screen game, a maximized browser on the same monitor). DWM keeps sending paints to a covered window, so
// without this check every reading and repaint would still happen while nobody can see them.
static bool win_cloaked(HWND w) {
    typedef long (WINAPI *DwmAttr_t)(HWND, DWORD, void*, DWORD);
    static DwmAttr_t fnA; static bool tried;
    if (!tried) { tried = true; HMODULE m = LoadLibraryExW(L"dwmapi.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32); fnA = m ? (DwmAttr_t)GetProcAddress(m, "DwmGetWindowAttribute") : 0; }
    DWORD v = 0; return fnA && fnA(w, 14 /* DWMWA_CLOAKED */, &v, sizeof v) >= 0 && v != 0;
}
static bool win_hidden() {
    HWND me = G.hwnd; if (!me) return false;
    if (G.minimized || !IsWindowVisible(me) || IsIconic(me) || win_cloaked(me)) return true;
    HWND fg = GetForegroundWindow();
    if (!fg || fg == me || GetAncestor(fg, 2 /* GA_ROOT */) == me) return false;
    RECT fr, wr; if (!GetWindowRect(fg, &fr) || !GetWindowRect(me, &wr)) return false;
    if (fr.left > wr.left || fr.top > wr.top || fr.right < wr.right || fr.bottom < wr.bottom) return false;
    if (!IsWindowVisible(fg) || IsIconic(fg) || win_cloaked(fg)) return false;
    int n = 0; for (HWND w = GetWindow(me, 3 /* GW_HWNDPREV */); w && n < 4096; w = GetWindow(w, 3), n++) if (w == fg) return true;   // only a window above ours covers it (not the desktop)
    return false;
}
static bool g_visKick;   // seen again: fresh readings at the next drift tick (an eighth of a second), not at the next update
static void vis_update() {
    bool h = win_hidden();
    if (h == G.hidden) return;
    G.hidden = h;
    if (!h && G.hwnd) { g_visKick = true; InvalidateRect(G.hwnd, 0, FALSE); }
}

// While someone streams: the monitor's resolution and the blank screen (playhost.h). The changed display is noted in the
// settings file so a crash can't leave it at the phone's resolution.
static void play_host_tick() {
    {   int k = remote_play_take_profile(); if (k >= 0 && k < PADPROF_N && G.prof[k].used) { prof_load(k); if (G.tab == T_PLAY) InvalidateRect(G.hwnd, 0, FALSE); } }   // the viewer picked a profile
    PlayStatus ps; remote_play_status(ps);
    bool on = ps.active && G.gsOn;
    playhost_tick(on, ps.mon, ps.aw, ps.ah, G.gsMatch, G.gsBlank);
    PlayHostStatus hs; playhost_status(hs);
    if (!weq(hs.dev, G.phDev)) { wcopy(G.phDev, 32, hs.dev); ini_put_str(L"play", L"changedDisplay", hs.dev); }
}
// The adapter that would wake this PC: up, a real device, IPv4 with a gateway; wired before Wi-Fi.
static int wake_adapter() {
    int best = -1, bestScore = 0;
    for (int i = 0; i < G.net.n && i < NA_MAX; i++) {
        const NetAdapter& a = G.net.a[i];
        if (!a.hardware || a.oper != 1 || a.macLen != 6 || !a.gw4Ok) continue;
        bool v4 = false; for (int k = 0; k < a.ipN; k++) if (!a.ip[k].v6 && a.ip[k].kind == NK_V4) v4 = true;
        if (!v4) continue;
        int sc = a.ifType == 6 ? 3 : a.ifType == 71 ? 2 : 1;
        if (sc > bestScore) { best = i; bestScore = sc; }
    }
    return best;
}
static void sample(double dt, bool vis) {
    G.onBattery = on_battery(); G.cpuFresh = G.gpuFresh = false;
    bool needCpu = vis && (G.tab == T_CPU || G.tab == T_SENSORS || G.tab == T_TEMPS || G.tab == T_HEALTH || ((G.tab == T_CPUTUNE || G.tab == T_TESTS) && (G.stress.on || G.bin.on || G.bench.phase || G.stab.on || G.at.on)));
    if (needCpu) {
        cpu_counters_sample(G.cpu, G.cpuL); G.cpuIdleSec = 0;
        if (G.cpuL.ready && G.cpuL.fastestMHz > G.maxSeenMHz) G.maxSeenMHz = G.cpuL.fastestMHz;
    } else {
        G.cpuIdleSec += dt;
        if (G.cpuIdleSec > 15) { cpu_counters_close(); G.cpuL.ready = false; }   // release counters when no tab shows them
    }
    if (G.full.state == FS_ON) {   // every tick: the temperature history needs the package and hottest core
        crash_step("full mode sample");
        full_sample(G.cpu, G.full, G.fl, true);
        G.cpuFresh = G.fl.ok;
        if (G.sio.state == 1) full_sio_sample(G.sio, G.sioL);
        if (G.fl.clocksOk) for (int i = 0; i < G.cpu.coreCount; i++) if (G.fl.coreMHz[i] > G.maxSeenMHz) G.maxSeenMHz = G.fl.coreMHz[i];
    }
    lap_watch(G.lapOn && ((vis && (G.tab == T_LAPTOP || G.tab == T_CPUTUNE || G.tab == T_GPUTUNE)) || (G.rmAct && remote_watched())));
    bool boardTab = vis && (G.tab == T_FANS || G.tab == T_SENSORS || G.tab == T_BOARD || (G.lapOn && (G.tab == T_LAPTOP || G.tab == T_CPUTUNE || G.tab == T_GPUTUNE)));
    // Without full mode, a Dell laptop's own CPU sensor feeds the temperature history, so keep reading it.
    bool fwForTemps = !(G.full.state == FS_ON && G.fl.pkgTempOk);
    if (G.dell) { fw_sensors_poll(boardTab || fwForTemps || remote_watched(), G.interval); fw_sensors_get(G.bs); }
    // Older Dells without the WMI interface: Dell SMM through PawnIO, only once the WMI check has finished.
    if (G.full.state == FS_ON && boardTab && G.dell && G.bs.state != BSS_OK && G.bs.state != BSS_STARTING) dell_smm_sample(G.fl.dell);
    bool powTab = vis && (G.tab == T_CPU || G.tab == T_SENSORS || G.tab == T_CPUTUNE || G.tab == T_TESTS);
    if (powTab && !(G.full.state == FS_ON && G.fl.powerOk)) { G.emiOk = cpu_energy_sample(&G.emiW); G.powIdleSec = 0; }
    else if ((G.powIdleSec += dt) > 15) { cpu_energy_close(); G.emiOk = false; }   // a stale average would mislead
    if (vis && (G.tab == T_MEMORY || G.tab == T_SENSORS || G.tab == T_HEALTH)) mem_sample(G.mem);
    // Taskbar stats: the graphics card it shows (not a sleeping laptop card on battery, unless a tab reads it anyway)
    int tbg = live_gpu_wanted() ? tb_gpu() : -1;
    G.tbGpuRead = false;
    for (int i = 0; i < G.gpuN; i++) {
        if (!gpu_live(i)) continue;
        int what = 0;
        if (G.fanSet[i].mode != FAN_AUTO || (G.tune.phase && G.tune.gpu == i) || (G.at.on && G.at.kind == 2 && G.at.gpu == i) || (G.rmOn && G.rmFan && gpu_fan_ok(i))) what |= GL_BASIC | GL_FANS;
        if (vis && (G.tab == T_SENSORS || G.tab == T_TEMPS || G.tab == T_FANS || G.tab == T_GPUTUNE || G.tab == T_HEALTH || (G.tab == T_GPU && G.selGpu == i))) what |= GL_BASIC | GL_FANS;
        if (vis && G.tab == T_GPU && G.selGpu == i) what |= GL_PCIE;
        bool forTemps = i == temp_gpu() && (G.gpu[i].integrated || !G.onBattery || what);
        bool forStrip = i == tbg && (G.gpu[i].integrated || !G.onBattery || what);
        if ((forTemps || forStrip) && !what) what = GL_LIGHT;   // in the background, temperature and load are enough
        if (what) gpu_sample(G.gpu[i], G.gl[i], what);
        if (forTemps) G.gpuFresh = G.gl[i].ok && (G.gl[i].have & GV_TEMP);
        if (forStrip) G.tbGpuRead = G.gl[i].ok;
    }
    storage_poll((vis && (G.tab == T_STORAGE || G.tab == T_SENSORS || G.tab == T_HEALTH)) || G.alDriveWant, G.os.elevated);
    storage_get(G.st);
    health_poll(vis && G.tab == T_HEALTH);
    health_get(G.hl);
    net_poll(remote_watched() ? 3 : vis && G.tab == T_NETWORK ? 2 : vis && G.tab == T_SENSORS ? 1 : 0);
    net_get(G.net);
    play_host_tick();
    if (vis && (G.tab == T_HEALTH || G.tab == T_CPU)) G.cpuLimitOk = health_cpu_limit(G.cpuLimitPct);
    // AMD and Intel load comes from Windows' GPU engine counters, which cost more: only while something shows it
    bool tbEngine = tbg >= 0 && ((G.tbOn && (G.tbMask & (1u << TB_GPU))) || G.rmOn || (G.ov.on && ((G.ov.show >> OVS_GPU) & 1))) && !G.gpu[tbg].nv &&
                    (G.gpu[tbg].integrated || !G.onBattery);
    if ((vis && (G.tab == T_GPU || G.tab == T_SENSORS)) || tbEngine) gpu_engine_sample(G.gpu, G.gl, G.gpuN, G.interval);
    else gpu_engine_idle();
    if (vis && G.tab == T_SENSORS) sensors_build();
}

static void setup_done(bool restartWanted) {
    WB m(G.setupMsg, 260);
    if (restartWanted) { m.s(L"PawnIO is installed. Windows wants a restart before it works."); G.setupMsgKind = 0; }
    else { m.s(L"PawnIO is installed."); G.setupMsgKind = 2; }
    G.setupWatch = 0;
    if (G.driverMode == 2) { G.showChooser = false; full_begin(); }
    InvalidateRect(G.hwnd, 0, FALSE);
}
static u64 g_pwnNext, g_pwnGap;   // when setup_poll next looks for PawnIO, and how far apart the looks are
static void setup_poll() {   // the PawnIO installer we started: notice when it finishes, then keep looking for a while (its service can appear late)
    if (G.setupProc && WaitForSingleObject(G.setupProc, 0) == WAIT_OBJECT_0) {
        DWORD code = 1; GetExitCodeProcess(G.setupProc, &code); CloseHandle(G.setupProc); G.setupProc = 0;
        G.os.pawnio = pawnio_check();
        if (G.os.pawnio) { setup_done(code == 3010); return; }
        G.setupWatch = 30;
        WB m(G.setupMsg, 260); m.s(L"PawnIO's installer finished (code ").u(code).s(L"). Checking that Windows registered it..."); G.setupMsgKind = 1;
        InvalidateRect(G.hwnd, 0, FALSE);
        return;
    }
    bool lookAgain = G.setupWatch > 0;
    if (!lookAgain && !G.os.pawnio && G.driverMode == 2 && G.tickN >= g_pwnNext) {   // also catches a PawnIO installed outside OSOVR: 5 s, then 10, 20, 40, 60 s apart, and at once on coming back to the window
        lookAgain = true; g_pwnGap = g_pwnGap ? (g_pwnGap * 2 > 60 ? 60 : g_pwnGap * 2) : 5; g_pwnNext = G.tickN + g_pwnGap;
    }
    if (!lookAgain) return;
    bool watching = G.setupWatch > 0; if (watching) G.setupWatch--;
    if (pawnio_check()) { G.os.pawnio = true; setup_done(false); return; }
    if (watching && G.setupWatch == 0) {
        WB m(G.setupMsg, 260); m.s(L"PawnIO setup ended without installing, or Windows hasn't registered it yet. Restart OSOVR (or Windows) and try Change mode again."); G.setupMsgKind = 0;
        InvalidateRect(G.hwnd, 0, FALSE);
    }
}


static void tick() {
    G.tickN++;
    fanguard_tick();
    fans_recover_start();
    setup_poll();
    gp_tick();
    wk_tick();
    if (G.atLogon && !G.bootApplied && G.tickN >= 3) startup_profile_apply();
    if (G.bootGuardTick && G.tickN >= G.bootGuardTick) { G.bootGuardTick = 0; ini_put(L"startup", L"pending", 0); }
    alerts_tick();
    funnel_tick();
    if (G.ovDirty && (G.tickN & 1)) settings_save_overlay();
    bool vis = !G.hidden;   // minimized, on another desktop or fully covered: no window reads or repaints
    bool busy = G.tune.phase != 0 || G.stress.on || G.bin.on || G.bench.phase || G.stab.on || G.at.on || G.pv.t.on;
    bool due = busy || (!G.half && (G.tickN % (u64)G.interval) == 0);   // at 0.5 s the half-second timer samples
    if (G.half && !busy) fan_control_tick(1.0);   // fan curves keep their once-a-second pace
    // The drive list shows as soon as the first read finishes, whatever the update interval.
    if (vis && G.tab == T_STORAGE && !due && G.st.seq == 0 && storage_get(G.st)) InvalidateRect(G.hwnd, 0, FALSE);
    if (vis && G.tab == T_HEALTH && !due && health_get(G.hl)) { storage_get(G.st); InvalidateRect(G.hwnd, 0, FALSE); }
    if (vis && G.tab == T_NETWORK && !due && G.net.seq == 0 && net_get(G.net)) InvalidateRect(G.hwnd, 0, FALSE);
    if (!due) return;
    double dt = busy ? 1.0 : (double)G.interval;
    sample(dt, vis);
    live_update();
    fan_control_tick(dt);
    tune_tick(dt);
    stress_tick(dt);
    bench_tick();
    stab_tick(dt);
    at_tick(dt);
    bin_tick();
    preview_tick();
    guard_tick();
    sp_tick();
    temps_record();   // every tick, whatever the window is doing: the session's temperature history
    frame_tick();
    if (vis) InvalidateRect(G.hwnd, 0, FALSE);
}
// The 0.5 s update interval: readings and the shared live values twice a second (tuning tests, stress tests
// and fan curves stay on the one-second tick).
static void half_tick() {
    if (!G.half || G.tune.phase != 0 || G.stress.on) return;
    bool vis = !G.hidden;
    sample(0.5, vis);
    live_update();
    temps_record();
    frame_tick();
    if (vis) InvalidateRect(G.hwnd, 0, FALSE);
}
static void set_half_timer() { if (!G.hwnd) return; if (G.half) set_timer_lazy(G.hwnd, 2, 500, 50); else KillTimer(G.hwnd, 2); }

// ======================================================================= text helpers
static void fmt_mhz(wchar_t* b, int cap, double mhz) { WB w(b, cap); w.th((u64)(mhz + 0.5)).s(L" MHz"); }
static void fmt_gb(wchar_t* b, int cap, u64 bytes) {
    WB w(b, cap); double gb = bytes / 1073741824.0;
    if (gb >= 10 || gb == (double)(u64)gb) w.u((u64)(gb + 0.5)); else w.f(gb, 1);
    w.s(L" GB");
}
static void fmt_mb_size(wchar_t* b, int cap, u64 mb) { WB w(b, cap); if (mb >= 1024 && mb % 1024 == 0) w.u(mb / 1024).s(L" GB"); else if (mb >= 1024) w.f(mb / 1024.0, 1).s(L" GB"); else w.u(mb).s(L" MB"); }
static const wchar_t* onoff(int v, const wchar_t* on = L"On", const wchar_t* off = L"Off") { return v > 0 ? on : v == 0 ? off : L"Couldn't check"; }
static int dot(int v) { return v > 0 ? V_DOT_GOOD : v == 0 ? V_DOT_WARN : V_DOT_OFF; }


// ---- what to say about readings that need a driver, by mode and full-mode state ----
static int full_state() { return G.driverMode == 2 ? G.full.state : FS_OFF; }
static const wchar_t* drv_short(bool tight = false) {   // tight: for a narrow stat cell
    switch (full_state()) {
    case FS_OFF: return tight ? L"Full mode only" : L"Off in driver-free mode";
    case FS_NO_PAWNIO: return L"Needs PawnIO";
    case FS_NO_ADMIN: return L"Needs administrator";
    case FS_NO_MODULES: return L"Module files missing";
    case FS_UNSUPPORTED: return L"Not supported here";
    case FS_NO_LIB: case FS_FAILED: return L"PawnIO didn't start";
    default: return L"Not available";
    }
}
static const wchar_t* drv_long() {
    switch (full_state()) {
    case FS_OFF: return L"Driver-free mode skips these so anti-cheats have nothing to react to. Use Change mode in the status bar to switch to full mode.";
    case FS_NO_PAWNIO: return L"Full mode is on, but PawnIO isn't installed yet. Use Change mode in the status bar to install it.";
    case FS_NO_ADMIN: return L"PawnIO only answers programs running as administrator. Use Restart as administrator in the status bar.";
    case FS_ON: return L"PawnIO is working; this reading isn't available on this processor.";
    default: return G.full.detail;
    }
}
// Readings full mode will cover but this beta doesn't read yet (board sensors and fans, memory timings).
static bool full_on() { return full_state() == FS_ON; }
static void temps_card(Layout& L);

// ======================================================================= layout helpers
static void heading(Layout& L, const wchar_t* title, const wchar_t* sub) {
    text(title, R(L.left, L.y, L.right, L.y + S(46)), F_TITLE, C_INK);
    L.y += S(48);
    if (sub && sub[0]) { L.y += draw_wrap(sub, L.left, L.y, L.right - L.left, F_BODY, C_MUTED); }
    L.y += S(20);
}

// The large stat font when the value fits its column, else the next size down, so narrow windows shrink the type instead of cutting the number off.
static Font fit_font(const wchar_t* s, int w, Font f) { if (text_w(s, f) <= w) return f; if (text_w(s, F_H2) <= w) return F_H2; return F_BODYB; }
struct Table { Layout* L; int n; int x[10]; int w[10]; bool right[10]; bool fitted; };
static void table_begin(Table& T, Layout& L, int n, const int* pct, const bool* right) {
    T.L = &L; T.n = n; T.fitted = false; int inner = L.right - L.left, x = L.left;
    for (int i = 0; i < n; i++) { T.w[i] = inner * pct[i] / 100; T.x[i] = x; x += T.w[i]; T.right[i] = right[i]; }
    T.w[n - 1] += L.right - x;
}
// kind: 0 row, 1 header, 2 group. spanFrom >= 0: the cell at that column runs on across the columns after it (a reason where numbers would go).
static void table_row(Table& T, const wchar_t* const* cells, int kind, const bool* muted = 0, COLORREF ink = C_INK, int spanFrom = -1) {
    Layout& L = *T.L; int h = S(kind == 1 ? 30 : 31);
    if (kind == 1 && !T.fitted) {   // no column narrower than its own heading: the extra comes off the widest column, so narrow windows don't cut "Temperature" to "Temper..."
        T.fitted = true; int need[10];
        for (int i = 0; i < T.n; i++) need[i] = text_w(cells[i], F_SMALLB) + S(22);
        for (int i = 0; i < T.n; i++) if (T.w[i] < need[i]) {
            int j = -1, best = 0; for (int k = 0; k < T.n; k++) if (T.w[k] - need[k] > best) { best = T.w[k] - need[k]; j = k; }
            int take = need[i] - T.w[i]; if (j < 0 || take > best) continue;
            T.w[i] += take; T.w[j] -= take;
        }
        for (int i = 0, x = L.left; i < T.n; i++) { T.x[i] = x; x += T.w[i]; }
    }
    RECT r = R(L.left, L.y, L.right, L.y + h);
    fill(r, kind == 1 ? RGB(35,35,36) : kind == 2 ? RGB(29,29,30) : C_FIELD);
    hline(L.left, L.right, L.y + h - 1, C_LINESOFT);
    vline(L.left, L.y, L.y + h, C_LINE); vline(L.right - 1, L.y, L.y + h, C_LINE);
    if (kind == 1) hline(L.left, L.right, L.y, C_LINE);
    if (kind == 2) text(cells[0], R(L.left + S(10), L.y, L.right - S(10), L.y + h), F_SMALLB, C_INK);
    else for (int i = 0; i < T.n; i++) {
        bool m = muted && muted[i];
        int rx = T.x[i] + T.w[i];
        if (i == spanFrom) rx = L.right;
        else if (spanFrom >= 0 && i > spanFrom) break;
        text(cells[i], R(T.x[i] + S(10), L.y, rx - S(10), L.y + h), kind == 1 ? F_SMALLB : (m ? F_BODYI : F_BODY),
             kind == 1 || m ? C_MUTED : ink, (T.right[i] ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    L.y += h;
}
static void table_end(Table& T) { hline(T.L->left, T.L->right, T.L->y - 1, C_LINE); T.L->y += S(14); }

// bandLo..bandHi (when bandHi > bandLo) is drawn as a green window on the track: the recommended range.
static void slider_row(Layout& L, const wchar_t* label, int which, int mn, int mx, int step, int value, const wchar_t* valText, const wchar_t* rangeText, bool enabled,
                       int bandLo = 1, int bandHi = 0) {
    int x = L.left + S(14), right = L.right - S(14), h = S(38);
    int labW = S(190), valW = S(150), rngW = S(170), minTrack = S(150);
    if (right - x - labW - valW - rngW - S(12) < minTrack) {   // narrow window: give up the side note first, then squeeze the label and value, so the track never collapses
        rngW = imax(0, right - x - labW - valW - S(12) - minTrack);
        if (rngW < S(70)) { rngW = 0; valW = S(84); labW = imin(labW, imax(S(110), right - x - valW - S(12) - minTrack)); }
    }
    // A side note that doesn't fit beside the slider (or has no room at all) goes under the label instead of being cut off.
    bool below = rangeText && rangeText[0] && (rngW == 0 || text_w(rangeText, F_SMALL) > rngW - S(8));
    if (below) { rngW = 0; if (valW < S(150)) valW = S(84); }
    text(label, R(x, L.y, x + labW - S(8), L.y + h), F_BODY, enabled ? C_INK : C_MUTED, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    int tx = x + labW, tr = right - valW - rngW - S(12);
    RECT track = R(tx, L.y + h / 2 - S(3), tr, L.y + h / 2 + S(3));
    rrect(track, S(3), C_RAISE, C_EDGE);
    if (bandHi > bandLo && mx > mn) {
        int b0 = tx + (int)((tr - tx) * dclamp((double)(bandLo - mn) / (mx - mn), 0, 1));
        int b1 = tx + (int)((tr - tx) * dclamp((double)(bandHi - mn) / (mx - mn), 0, 1));
        if (b1 > b0) fill_alpha(R(b0, track.top - S(6), b1, track.bottom + S(6)), C_GOOD, 80);
    }
    double f = mx > mn ? (double)(value - mn) / (mx - mn) : 0;
    int kx = tx + (int)((tr - tx) * dclamp(f, 0, 1));
    if (enabled) rrect(R(tx, track.top, kx, track.bottom), S(3), C_SIGNAL, C_SIGNAL);
    circle(kx, L.y + h / 2, S(8), enabled ? (hovered(H_SLIDER, which) ? C_SIGNAL_HI : C_INK) : C_EDGE, enabled ? C_SIGNAL : C_EDGE, S(2));
    text(valText, R(tr, L.y, tr + valW, L.y + h), F_BODYB, enabled ? C_INK : C_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    if (rngW > 0) text(rangeText, R(right - rngW + S(12), L.y, right, L.y + h), F_SMALL, C_MUTED, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (which > 0 && which < SL_COUNT) { SliderDef& d = G.slider[which]; d.track = R(tx, L.y, tr, L.y + h); d.min = mn; d.max = mx; d.step = step; }
    add_hit(R(tx - S(10), L.y, tr + S(10), L.y + h), H_SLIDER, which, enabled);
    L.y += h;
    if (below) { text(rangeText, R(x, L.y - S(8), right, L.y + S(10)), F_SMALL, C_MUTED, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS); L.y += S(14); }
    hline(x, right, L.y, C_LINESOFT);
    L.y += S(4);
}

static void needs_admin_notice(Layout& L) {
    notice(L, 0, L"Changing settings here needs administrator rights. Readings still work. Use Restart as administrator in the status bar.");
}

// ======================================================================= tabs
static void tab_cpu(Layout& L) {
    CpuInfo& c = G.cpu; wchar_t sub[160]; WB s(sub, 160);
    if (c.hybrid) s.u((u64)c.pCores).s(L" performance cores and ").u((u64)c.eCores).s(L" efficient cores, ").u((u64)c.threads).s(L" threads");
    else s.u((u64)c.cores).s(c.cores == 1 ? L" core, " : L" cores, ").u((u64)c.threads).s(L" threads");
    heading(L, c.brand[0] ? c.brand : c.vendor, sub);
    if (G.cpuLimitOk && G.cpuLimitPct < 100) {
        wchar_t m[260]; WB w(m, 260); w.s(L"Windows is holding this processor to ").u((u64)G.cpuLimitPct).s(L"% of its rated clock right now. Heat, a power-saving plan or running on battery can cause this, and it makes everything slower until it clears.");
        notice(L, 0, m);
    }
    if (G.fl.ok && G.fl.pkgTempOk && G.fl.pkgTemp >= G.critC - 5) {
        wchar_t m[200]; WB w(m, 200); w.s(L"The processor is at ").u((u64)iround(G.fl.pkgTemp)).s(L" \x00B0" L"C, close to the point where it slows itself down. Check that the fans and vents are clear.");
        notice(L, 0, m);
    }

    int top; card_begin(L, L"Processor", top);
    Fields F; fields_begin(F, L, 6);
    const wchar_t* unk = L"Not in database yet";
    field(F, 2, L"Codename", c.codename[0] ? c.codename : unk, c.codename[0] ? 0 : V_NEEDS);
    field(F, 2, L"Socket", c.socket[0] ? c.socket : unk, c.socket[0] ? 0 : V_NEEDS);
    field(F, 2, L"Process", c.process[0] ? c.process : unk, c.process[0] ? 0 : V_NEEDS);
    wchar_t b1[40], b2[40];
    if (c.baseMHz) fmt_mhz(b1, 40, c.baseMHz); else b1[0] = 0;
    field(F, 2, L"Base clock", b1);
    if (c.maxMHz) { fmt_mhz(b2, 40, c.maxMHz); field(F, 2, L"Max boost", b2); }
    else { if (G.maxSeenMHz > 0) fmt_mhz(b2, 40, G.maxSeenMHz); else wcopy(b2, 40, L"Open this tab under load"); field(F, 2, L"Highest seen", b2, G.maxSeenMHz > 0 ? 0 : V_NEEDS); }
    field(F, 2, L"Vendor", c.isIntel ? L"Intel" : c.isAmd ? L"AMD" : c.vendor);
    wchar_t fa[12], mo[12], st[12], co[12], th[12];
    { WB w(fa, 12); w.hex(c.family, 1); } { WB w(mo, 12); w.hex(c.model, 1); } { WB w(st, 12); w.u(c.stepping); }
    { WB w(co, 12); if (c.hybrid) w.u((u64)c.pCores).s(L" P + ").u((u64)c.eCores).s(L" E"); else w.u((u64)c.cores); }
    { WB w(th, 12); w.u((u64)c.threads); }
    field(F, 1, L"Family", fa); field(F, 1, L"Model", mo); field(F, 1, L"Stepping", st);
    field(F, 1, L"Cores", co); field(F, 1, L"Threads", th); field(F, 1, L"Hybrid", c.hybrid ? L"Yes" : L"No");
    field(F, 6, L"Instructions", c.features);
    fields_end(F);
    card_end(L, top);

    card_begin(L, L"Clocks", top);
    int wx = L.left + S(14), wr = L.right - S(14), wy = L.y;
    int topH = S(132), meterH = S(150), wh = topH + meterH;
    RECT well = R(wx, wy, wr, wy + wh);
    ::well(well, S(10));
    CpuLive& l = G.cpuL;
    // Exact clocks come from the processor itself in full mode; otherwise they're estimated from counters.
    bool ex = full_on() && G.fl.clocksOk;
    double fastMHz = l.fastestMHz, avgMHz = l.avgEffMHz; int fastCore = l.fastestCore;
    if (ex) {
        fastMHz = 0; fastCore = -1; double sum = 0; int n = 0;
        for (int i = 0; i < c.coreCount; i++) { double m = G.fl.coreMHz[i]; if (m <= 0) continue; sum += m; n++; if (m > fastMHz) { fastMHz = m; fastCore = i; } }
        avgMHz = n ? sum / n : 0;
    }
    bool have = ex || l.ready;
    int px = wx + S(18), py = wy + S(16);
    text(L"Fastest core", R(px, py, px + S(120), py + S(20)), F_SMALL, C_WELLMUTED);
    badge(px + text_w(L"Fastest core", F_SMALL) + S(10), py, ex ? L"Exact" : L"Estimated", ex ? C_GOOD : C_AMBER_DIM, C_WELL);
    wchar_t big[24]; { WB w(big, 24); if (have) w.th((u64)(fastMHz + 0.5)); else w.s(L"\x2026"); }
    int bw_ = text_w(big, F_BIG);
    text(big, R(px, py + S(20), px + bw_ + S(4), py + S(86)), F_BIG, C_AMBER);
    text(L"MHz", R(px + bw_ + S(8), py + S(46), px + bw_ + S(80), py + S(78)), F_BIGUNIT, C_AMBER_DIM);
    wchar_t fc[64]; { WB w(fc, 64);
        if (!have) w.s(L"Measuring for a second");
        else if (fastCore >= 0) { const CoreInfo& k = c.core[fastCore]; int maxE = 0; for (int i = 0; i < c.coreCount; i++) if (c.core[i].effClass > maxE) maxE = c.core[i].effClass;
            w.s(!c.hybrid ? L"Core " : k.effClass == maxE ? L"Performance core " : L"Efficient core ").u((u64)fastCore); } }
    text(fc, R(px, py + S(88), px + S(320), py + S(108)), F_SMALL, C_WELLINK);

    int sx = wx + (wr - wx) * 42 / 100, sw = (wr - S(18) - sx) / 3;
    struct St { const wchar_t* k; wchar_t v[40]; bool na; } stats[6];
    mem_zero(stats, sizeof stats);
    stats[0].k = ex ? L"Average clock" : L"Average effective"; if (have) fmt_mhz(stats[0].v, 40, avgMHz); else wcopy(stats[0].v, 40, L"\x2026");
    stats[1].k = L"Base clock"; fmt_mhz(stats[1].v, 40, c.baseMHz);
    stats[2].k = L"Total load"; { WB w(stats[2].v, 40); if (l.ready) w.u((u64)(l.totalLoad + 0.5)).c('%'); else w.s(L"\x2026"); }
    stats[3].k = L"Busy cores"; { WB w(stats[3].v, 40); if (l.ready) w.u((u64)l.busyCores).s(L" of ").u((u64)c.coreCount); else w.s(L"\x2026"); }
    bool vidPE = full_on() && G.fl.vidOk && c.hybrid && G.fl.vidE > 0;
    stats[4].k = vidPE ? L"Core voltage, P / E" : L"Core voltage";
    if (full_on() && G.fl.vidOk) { WB w(stats[4].v, 40); if (vidPE) w.f(G.fl.vidP, 2).s(L" / ").f(G.fl.vidE, 2).s(L" V"); else w.f(G.fl.vidP, 3).s(L" V"); }
    else { wcopy(stats[4].v, 40, full_on() ? (G.fl.ok ? L"Not reported" : L"\x2026") : drv_short(true)); stats[4].na = true; }
    if (!full_on() && G.emiOk) { stats[4].k = L"Package power"; WB w(stats[4].v, 40); w.f(G.emiW, 1).s(L" W"); stats[4].na = false; }
    stats[5].k = c.isAmd ? L"Processor temperature" : L"Package temperature";
    if (full_on() && G.fl.pkgTempOk) { WB w(stats[5].v, 40); w.u((u64)iround(G.fl.pkgTemp)).s(L" \x00B0" L"C"); }
    else { wcopy(stats[5].v, 40, full_on() ? (G.fl.ok ? L"Not reported" : L"\x2026") : drv_short(true)); stats[5].na = true; }
    for (int i = 0; i < 6; i++) {
        int cx = sx + (i % 3) * sw, cy = py + (i / 3) * S(56);
        text_caps(stats[i].k, R(cx, cy, cx + sw - S(8), cy + S(18)), C_WELLMUTED);
        text(stats[i].v, R(cx, cy + S(18), cx + sw - S(8), cy + S(48)), stats[i].na ? (text_w(stats[i].v, F_BODYI) <= sw - S(8) ? F_BODYI : F_SMALL) : fit_font(stats[i].v, sw - S(8), F_STAT), stats[i].na ? C_WELLMUTED : C_STAT);
    }
    // per-core meter
    int my = wy + topH; hline(wx + S(18), wr - S(18), my, C_WELLLINE);
    int mx0 = wx + S(18), mw = wr - S(18) - mx0, n = c.coreCount ? c.coreCount : 1;
    int gap = n > 32 ? S(2) : S(4), barW = (mw - gap * (n - 1)) / n;
    int barTop = my + S(14), barBot = my + S(100);
    int maxE = 0; for (int i = 0; i < c.coreCount; i++) if (c.core[i].effClass > maxE) maxE = c.core[i].effClass;
    int eIdx = 0, pIdx = 0;
    for (int i = 0; i < c.coreCount; i++) {
        int bx = mx0 + i * (barW + gap);
        bool perf = !c.hybrid || c.core[i].effClass == maxE;
        double mhz = ex ? G.fl.coreMHz[i] : l.ready ? l.coreMHz[i] : 0;
        bool busy = ex ? (l.ready ? l.coreBusy[i] : mhz > 0) : l.ready && l.coreBusy[i];
        double scaleMax = c.maxMHz ? c.maxMHz * 1.05 : (G.maxSeenMHz > 0 ? G.maxSeenMHz * 1.05 : 6000);
        int hgt = busy ? (int)((barBot - barTop) * dclamp(mhz / scaleMax, 0.04, 1)) : S(5);
        fill(R(bx, barBot - hgt, bx + barW, barBot), busy ? (perf ? C_AMBER : C_ECORE) : C_PARKED);
        if (barW >= S(18)) {
            wchar_t lb[8]; WB w(lb, 8); if (c.hybrid) { w.c(perf ? 'P' : 'E').u((u64)(perf ? pIdx : eIdx)); } else w.u((u64)i);
            text(lb, R(bx - S(4), barBot + S(4), bx + barW + S(4), barBot + S(18)), F_TINY, C_WELLMUTED, DT_CENTER | DT_SINGLELINE);
        }
        if (perf) pIdx++; else eIdx++;
    }
    int ly = barBot + S(24), lx = mx0;
    struct Lg { COLORREF c; const wchar_t* t; } lg[3] = { {C_AMBER, c.hybrid ? L"Performance cores" : L"Busy cores"}, {C_ECORE, L"Efficient cores"}, {C_PARKED, L"Idle"} };
    for (int i = 0; i < 3; i++) {
        if (i == 1 && !c.hybrid) continue;
        fill(R(lx, ly + S(4), lx + S(10), ly + S(14)), lg[i].c);
        text(lg[i].t, R(lx + S(16), ly, lx + S(200), ly + S(18)), F_SMALL, C_WELLMUTED);
        lx += S(24) + text_w(lg[i].t, F_SMALL);
    }
    L.y = wy + wh + S(10);
    L.left += S(14); L.right -= S(14);
    { wchar_t m[400]; WB w(m, 400);
      if (ex) w.s(L"Clocks, voltage and temperature come straight from the processor through PawnIO. Voltage is what the processor requests (VID).");
      else { w.s(L"Clocks come from Windows performance counters, the same source Task Manager uses, so they're estimates. ");
             if (G.emiOk) w.s(L"Package power comes from Windows' energy meter. ");
             w.s(L"Exact clocks, core voltage and temperature need a driver. ").s(drv_long()); }
      para(L, m, C_MUTED, F_SMALL); }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
    if (full_on()) temps_card(L);
}

// Core label as the clock meter shows it: P0, E3 on hybrid parts, plain index otherwise.
static void core_label(wchar_t* out, int cap, int core) {
    const CpuInfo& c = G.cpu; WB w(out, cap);
    if (!c.hybrid) { w.u((u64)core); return; }
    int maxE = 0; for (int i = 0; i < c.coreCount; i++) if (c.core[i].effClass > maxE) maxE = c.core[i].effClass;
    bool perf = c.core[core].effClass == maxE; int idx = 0;
    for (int i = 0; i < core; i++) if ((c.core[i].effClass == maxE) == perf) idx++;
    w.c(perf ? 'P' : 'E').u((u64)idx);
}
static COLORREF temp_color(double t, int tj) { double lim = tj > 0 ? tj : 100; return t >= lim - 10 ? C_BAD : t >= lim - 25 ? C_AMBER : C_GOOD; }

static void temps_card(Layout& L) {   // full mode only
    const CpuInfo& c = G.cpu; const FullLive& f = G.fl; const FullInfo& fi = G.full;
    int top; card_begin(L, L"Temperatures and power", top);
    Fields F; fields_begin(F, L, 6);
    const wchar_t* waiting = f.ok ? L"Not reported" : L"\x2026";
    wchar_t a[48], b[48], d[48], e[48];
    { WB w(a, 48); if (f.pkgTempOk) w.u((u64)iround(f.pkgTemp)).s(L" \x00B0" L"C"); else w.s(waiting); }
    if (c.isIntel) {
        field(F, 2, L"Package", a, f.pkgTempOk ? 0 : V_NEEDS);
        { WB w(b, 48); if (f.coreTempOk && f.hottestCore >= 0) { wchar_t lb[8]; core_label(lb, 8, f.hottestCore); w.u((u64)iround(f.hottest)).s(L" \x00B0" L"C, core ").s(lb); } else w.s(waiting); }
        field(F, 2, L"Hottest core", b, f.coreTempOk ? 0 : V_NEEDS);
        { WB w(d, 48); w.u((u64)fi.tjMax).s(L" \x00B0" L"C"); }
        field(F, 2, L"Slows down to protect itself at", d);
    } else {
        field(F, 2, fi.tctlOffset ? L"Processor (Tdie)" : L"Processor (Tctl)", a, f.pkgTempOk ? 0 : V_NEEDS);
        for (int k = 0; k < f.ccdN && k < 8; k++) {
            wchar_t lab[24], val[24]; { WB w(lab, 24); w.s(L"Core die ").u((u64)k + 1); } { WB w(val, 24); w.u((u64)iround(f.ccdTemp[k])).s(L" \x00B0" L"C"); }
            field(F, 2, lab, val);
        }
    }
    double pw = 0; bool pok = cpu_power_now(&pw);
    { WB w(e, 48); if (pok) w.f(pw, 1).s(L" W"); else w.s(f.ok ? L"Measuring" : L"\x2026"); }
    field(F, 2, L"Package power", e, pok ? 0 : V_NEEDS);
    fields_end(F);
    if (c.isIntel && f.coreTempOk && c.coreCount > 0) {   // per-core temperature bars
        int wx = L.left + S(14), wr = L.right - S(14), wy = L.y, wh = S(128);
        ::well(R(wx, wy, wr, wy + wh), S(10));
        int mx0 = wx + S(18), mw = wr - S(18) - mx0, n = c.coreCount;
        int gap = n > 32 ? S(2) : S(4), barW = (mw - gap * (n - 1)) / n;
        int barTop = wy + S(30), barBot = wy + S(96);
        double tj = fi.tjMax > 0 ? fi.tjMax : 100;
        for (int i = 0; i < n; i++) {
            int bx = mx0 + i * (barW + gap); double t = f.coreTemp[i];
            int hgt = (int)((barBot - barTop) * dclamp((t - 20) / (tj - 20), 0.04, 1));
            fill(R(bx, barBot - hgt, bx + barW, barBot), temp_color(t, fi.tjMax));
            if (barW >= S(18)) {
                wchar_t v[8]; { WB w(v, 8); w.u((u64)iround(t)); }
                text(v, R(bx - S(6), barBot - hgt - S(17), bx + barW + S(6), barBot - hgt - S(2)), F_TINY, C_WELLINK, DT_CENTER | DT_SINGLELINE);
                wchar_t lb[8]; core_label(lb, 8, i);
                text(lb, R(bx - S(4), barBot + S(4), bx + barW + S(4), barBot + S(18)), F_TINY, C_WELLMUTED, DT_CENTER | DT_SINGLELINE);
            }
        }
        text(L"Degrees per core", R(mx0, wy + S(8), mx0 + S(200), wy + S(24)), F_SMALL, C_WELLMUTED);
        L.y = wy + wh + S(10);
    }
    L.left += S(14); L.right -= S(14);
    para(L, c.isIntel ? L"Read from each core's own thermal sensor through PawnIO. Power is the whole processor package."
                      : L"Read from the processor's thermal sensors through PawnIO. Power is the whole processor package.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static void tab_caches(Layout& L) {
    CpuInfo& c = G.cpu;
    u32 l3 = 0; for (int i = 0; i < c.cacheCount; i++) if (c.cache[i].level == 3) l3 += c.cache[i].sizeKB * (u32)c.cache[i].count;
    wchar_t sub[120]; WB s(sub, 120);
    if (l3) { s.s(L"L3: "); if (l3 >= 1024) s.f(l3 / 1024.0, l3 % 1024 ? 1 : 0).s(L" MB"); else s.u(l3).s(L" KB"); s.s(L" in total"); }
    heading(L, L"Caches", sub);
    static const int pct[6] = {20, 30, 14, 12, 12, 12};
    static const bool right[6] = {false, false, true, true, true, true};
    Table T; table_begin(T, L, 6, pct, right);
    const wchar_t* hdr[6] = {L"Level", L"Core type", L"Size", L"Ways", L"Line", L"Count"};
    table_row(T, hdr, 1);
    for (int i = 0; i < c.cacheCount; i++) {
        CacheInfo& x = c.cache[i];
        wchar_t lv[24], kind[48], sz[24], ways[12], ln[12], cnt[12];
        { WB w(lv, 24); w.c('L').u((u64)x.level); if (x.type == 2) w.s(L" data"); else if (x.type == 1) w.s(L" instruction"); }
        { WB w(kind, 48); w.s(x.coreKind == 1 ? L"Performance" : x.coreKind == 2 ? L"Efficient" : L"All cores");
          if (x.sharedBy > 2 && x.level >= 2) w.s(L", shared by ").u((u64)x.sharedBy).s(L" threads"); }
        { WB w(sz, 24); if (x.sizeKB >= 1024) w.f(x.sizeKB / 1024.0, x.sizeKB % 1024 ? 1 : 0).s(L" MB"); else w.u(x.sizeKB).s(L" KB"); }
        { WB w(ways, 12); if (x.ways) w.u((u64)x.ways); else w.s(L"Full"); }
        { WB w(ln, 12); w.u((u64)x.line).s(L" B"); } { WB w(cnt, 12); w.u((u64)x.count); }
        const wchar_t* cells[6] = {lv, kind, sz, ways, ln, cnt};
        table_row(T, cells, 0);
    }
    table_end(T);
}

static void tab_board(Layout& L) {
    BoardInfo& b = G.board;
    heading(L, b.boardProduct[0] ? b.boardProduct : (b.sysProduct[0] ? b.sysProduct : L"Mainboard"), b.chipset[0] ? b.chipset : L"Chipset not identified");
    int top; card_begin(L, L"Board", top);
    Fields F; fields_begin(F, L, 6);
    field(F, 3, L"Manufacturer", b.boardMfr); field(F, 3, L"Model", b.boardProduct);
    field(F, 2, L"Chipset", b.chipset); field(F, 2, L"Board revision", b.boardVersion);
    field(F, 2, L"System", b.sysProduct[0] ? b.sysProduct : b.sysMfr);
    wchar_t chip[80]; const wchar_t* cv = chip; int cf = 0;
    {
        const BoardSensors& bs = G.bs; WB w(chip, 80);
        if (bs.state == BSS_OK) {
            w.s(bs.source == BS_DDV ? L"Dell firmware (DDV)" : L"Dell firmware (AWCC)");
            if (bs.tempN || bs.fanN) w.s(L", ").u((u64)bs.tempN).s(L" temperatures, ").u((u64)bs.fanN).s(bs.fanN == 1 ? L" fan" : L" fans");
        } else if (full_on() && G.fl.dell.present && G.fl.dell.tempN > 0) w.s(L"Dell SMM, ").u((u64)G.fl.dell.tempN).s(L" temperature sensors");
        else if (G.dell && bs.state == BSS_STARTING) cv = L"\x2026";
        else if (bs.state == BSS_DENIED) { cv = L"Needs administrator"; cf = V_NEEDS; }
        else { cv = L"Not readable"; cf = V_NEEDS; }
    }
    field(F, 6, L"Sensor chip", cv, cf);
    fields_end(F); card_end(L, top);
    card_begin(L, L"BIOS", top);
    fields_begin(F, L, 6);
    field(F, 3, L"Vendor", b.biosVendor); field(F, 2, L"Version", b.biosVersion); field(F, 1, L"Date", b.biosDate);
    fields_end(F); card_end(L, top);
    if (!b.smbiosOk) notice(L, 0, L"Windows didn't return the firmware tables, so board details are missing.");
}

static void tab_memory(Layout& L) {
    BoardInfo& b = G.board;
    u32 conf = 0, rated = 0, mv = 0; int type = 0;
    for (int i = 0; i < b.dimmCount; i++) { if (b.dimm[i].confSpeed > conf) conf = b.dimm[i].confSpeed; if (b.dimm[i].speed > rated) rated = b.dimm[i].speed; if (!mv) mv = b.dimm[i].confVoltage_mV; if (!type) type = b.dimm[i].memType; }
    wchar_t title[48]; { WB w(title, 48); u64 mb = b.totalMB ? b.totalMB : G.mem.totalB / 1048576; fmt_mb_size(title, 48, mb); w.n = wlen(title); if (type) w.c(' ').s(mem_type_name(type)); }
    wchar_t sub[96]; { WB w(sub, 96); if (conf) w.s(L"Running at ").th(conf).s(L" MT/s"); }
    heading(L, title, sub);
    if (conf && rated && conf < rated) {
        wchar_t m[200]; WB w(m, 200); w.s(L"Your memory runs at ").th(conf).s(L" MT/s but the modules report ").th(rated).s(L" MT/s. XMP or EXPO may be off in BIOS.");
        notice(L, 0, m);
    } else if (conf && rated && conf > rated) {   // the modules' base (JEDEC) speed is lower: an XMP or EXPO profile is on
        wchar_t m[200]; WB w(m, 200); w.s(L"XMP or EXPO is on: running at ").th(conf).s(L" MT/s, above the modules' ").th(rated).s(L" MT/s base speed.");
        notice(L, 2, m);
    } else if (conf && rated) {
        wchar_t m[200]; WB w(m, 200); w.s(L"Memory is running at its rated ").th(rated).s(L" MT/s, so nothing is being left on the table.");
        notice(L, 2, m);
    }
    {   // plain-English checks on the way the modules are set up
        bool diffSize = false, diffSpeed = false;
        for (int i = 1; i < b.dimmCount; i++) { if (b.dimm[i].sizeMB != b.dimm[0].sizeMB) diffSize = true; if (b.dimm[i].confSpeed != b.dimm[0].confSpeed) diffSpeed = true; }
        if (b.dimmCount == 1 && b.slots >= 2) notice(L, 0, L"Only one memory module is installed, so memory runs in single channel. Adding a second matching module can nearly double memory bandwidth, which helps games and integrated graphics most.");
        else if (b.dimmCount >= 2 && (diffSize || diffSpeed)) notice(L, 1, diffSpeed ? L"The modules run at different speeds, so all of them are held to the slowest one. Matching modules (same size and speed) give the best result." : L"The modules are different sizes. That works, but only the matched part of the memory runs in dual channel; matching modules are faster.");
        if (G.mem.totalB && G.mem.loadPct >= 85) { wchar_t m[160]; WB w(m, 160); w.s(L"Memory is ").u((u64)G.mem.loadPct).s(L"% full right now. If programs feel slow, closing some, or adding memory, will help."); notice(L, 0, m); }
    }
    int top; card_begin(L, L"General", top);
    Fields F; fields_begin(F, L, 6);
    wchar_t a[48], m2[48], cs[48], dc[48], vv[48], use[64];
    field(F, 2, L"Type", type ? mem_type_name(type) : L"");
    if (b.totalMB) fmt_mb_size(a, 48, b.totalMB); else fmt_gb(a, 48, G.mem.totalB);
    field(F, 2, L"Installed", a);
    { WB w(m2, 48); if (b.slots) w.u((u64)b.dimmCount).s(L" of ").u((u64)b.slots).s(L" slots"); }
    field(F, 2, L"Modules", m2);
    { WB w(cs, 48); if (conf) w.th(conf).s(L" MT/s"); } field(F, 2, L"Configured speed", cs);
    { WB w(dc, 48); if (conf) w.f(conf / 2.0, 1, true).s(L" MHz"); } field(F, 2, L"DRAM clock", dc);
    { WB w(vv, 48); if (mv) w.f(mv / 1000.0, 2).s(L" V"); } field(F, 2, L"Voltage", vv);
    { WB w(use, 64); if (G.mem.totalB) { w.f((G.mem.totalB - G.mem.availB) / 1073741824.0, 1).s(L" of ").f(G.mem.totalB / 1073741824.0, 1).s(L" GB (").u(G.mem.loadPct).s(L"%)"); } }
    field(F, 6, L"In use right now", use);
    fields_end(F); card_end(L, top);
    card_begin(L, L"Timings", top);
    L.left += S(14); L.right -= S(14);
    notice(L, 1, L"The timings in use live in the memory controller, which OSOVR doesn't read. In full mode the SPD tab shows each DDR5 module's own base timings. Timings can only be changed in BIOS; changing them while Windows runs would crash the PC.");
    L.left -= S(14); L.right += S(14); L.y -= S(12);
    card_end(L, top);
}

// One DDR5 module read from its SPD. Only the base JEDEC fields are shown.
static const wchar_t* spd_module_name(int t) {
    switch (t) {
    case 1: return L"RDIMM"; case 2: return L"UDIMM"; case 3: return L"SO-DIMM"; case 4: return L"LRDIMM";
    case 5: return L"CUDIMM"; case 6: return L"CSO-DIMM"; case 7: return L"MRDIMM"; case 8: return L"CAMM2";
    case 10: return L"DDIMM"; case 11: return L"Soldered down"; default: return L"Unknown";
    }
}
static void spd_card(Layout& L, const SpdDevice& d, int idx) {
    const SpdInfo& s = d.info;
    wchar_t title[64]; { WB w(title, 64); w.s(L"DDR5 module ").u((u64)(idx + 1)).s(L", SMBus 0x").hex(d.addr, 2); }
    int top; card_begin(L, title, top);
    Fields F; fields_begin(F, L, 6);
    wchar_t ty[48], org[64], banks[64], dw[64], spd_mt[24], cas[32], tm1[80], tm2[80], part[40], ids[48], date[24], sn[16];
    { WB w(ty, 48); w.s(L"DDR5 ").s(spd_module_name(s.moduleType)); if (s.hybrid) w.s(L", hybrid"); }
    field(F, 2, L"Module type", ty);
    { WB w(org, 64); if (s.densityGb) w.u((u64)s.densityGb).s(L" Gb dies, x").u((u64)s.ioWidth); else w.s(L"Unknown density");
      w.s(L", ").u((u64)s.ranks).s(s.ranks == 1 ? L" rank" : L" ranks"); }
    field(F, 2, L"Organization", org);
    { WB w(banks, 64); w.u((u64)s.bankGroups).s(L" groups x ").u((u64)s.banksPerGroup).s(L" banks, ")
      .u((u64)s.rowBits).s(L" row bits, ").u((u64)s.colBits).s(L" column bits"); }
    field(F, 2, L"Banks and addressing", banks);
    { WB w(spd_mt, 24); if (s.baseMTs) w.u((u64)s.baseMTs).s(L" MT/s"); }
    field(F, 2, L"Base speed", spd_mt);
    { WB w(cas, 32); if (s.casMin) w.s(L"CL").u((u64)s.casMin).s(L" to CL").u((u64)s.casMax); }
    field(F, 2, L"CAS latencies", cas);
    { WB w(tm1, 80); w.s(L"tAA ").f(s.tAAps / 1000.0, 3).s(L" ns, tRCD ").f(s.tRCDps / 1000.0, 3).s(L" ns, tRP ").f(s.tRPps / 1000.0, 3).s(L" ns"); }
    field(F, 6, L"Base timings", tm1);
    { WB w(tm2, 80); w.s(L"tRAS ").f(s.tRASps / 1000.0, 3).s(L" ns, tRC ").f(s.tRCps / 1000.0, 3).s(L" ns, tWR ").f(s.tWRps / 1000.0, 3).s(L" ns"); }
    field(F, 6, L"Base timings (cont.)", tm2);
    { WB w(dw, 64); w.u((u64)s.busWidth).s(L" bits per sub-channel"); }
    field(F, 2, L"Data width", dw);
    for (int i = 0; i < 30; i++) part[i] = 0;
    { int k = 0; for (; s.part[k] && k < 30; k++) part[k] = (wchar_t)(unsigned char)s.part[k]; part[k] = 0; }
    field(F, 3, L"Part number", part);
    { WB w(ids, 48); w.s(L"module 0x").hex(s.moduleMfgId, 4).s(L", DRAM 0x").hex(s.dramMfgId, 4); }
    field(F, 3, L"Manufacturer IDs", ids);
    { WB w(date, 24); if (s.week) w.s(L"week ").u((u64)s.week).s(L", ").u((u64)s.year); }
    field(F, 2, L"Manufactured", date);
    { WB w(sn, 16); w.hex(s.serial, 8); }
    field(F, 2, L"Serial", sn);
    if (d.tempOk) { wchar_t tt[48]; WB w(tt, 48); w.f(d.tempC, 1).s(L" \x00B0""C when read"); field(F, 2, L"Module temperature", tt); }
    fields_end(F); card_end(L, top);
}

// Live timings from the memory controller (AMD Ryzen with DDR5, full mode). Read only.
static void dram_clk_ns(WB& w, int clk, int rate) { w.u((u64)clk); if (rate > 0) w.s(L" (").f(dram_ns(clk, rate), 1).s(L" ns)"); }
static void dram_card(Layout& L) {
    u64 now = GetTickCount64();
    if (G.dramT == 0 || now - G.dramT > 1500) { G.dramN = full_dram_read(G.dram, 4); G.dramT = now ? now : 1; }
    if (G.dramN < 0) {
        notice(L, 1, G.cpu.isAmd ? L"Live memory timings are read for Ryzen with DDR5 (Zen 4 and Zen 5). This processor isn't covered yet."
                                 : L"Live memory timings are read for Ryzen with DDR5 (Zen 4 and Zen 5). Intel processors aren't covered yet.");
        return;
    }
    if (G.dramN == 0) { notice(L, 1, L"The memory controller's timing registers didn't return plausible values, so none are shown."); return; }
    const DramTimings& t = G.dram[0]; int rt = t.dataRate;
    wchar_t sub[64]; { WB w(sub, 64); w.th((u64)rt).s(L" MT/s, ").u((u64)G.dramN).s(G.dramN == 1 ? L" channel read" : L" channels read"); }
    int top; card_begin(L, L"Live timings from the memory controller", top);
    Fields F; fields_begin(F, L, 6);
    wchar_t a[10][64];
    { WB w(a[0], 64); w.u((u64)t.cl).c('-').u((u64)t.rcdrd).c('-').u((u64)t.rp).c('-').u((u64)t.ras); }   field(F, 3, L"CL - tRCD - tRP - tRAS", a[0]);
    { WB w(a[1], 64); dram_clk_ns(w, t.rc, rt); }                                                         field(F, 3, L"tRC", a[1]);
    { WB w(a[2], 64); w.u((u64)t.rrds).s(L" / ").u((u64)t.rrdl); }                                         field(F, 2, L"tRRD short / long", a[2]);
    { WB w(a[3], 64); w.u((u64)t.faw); }                                                                  field(F, 2, L"tFAW", a[3]);
    { WB w(a[4], 64); w.u((u64)t.wtrs).s(L" / ").u((u64)t.wtrl); }                                         field(F, 2, L"tWTR short / long", a[4]);
    { WB w(a[5], 64); w.u((u64)t.wr).s(L" / ").u((u64)t.rtp); }                                            field(F, 2, L"tWR / tRTP", a[5]);
    field(F, 2, L"Command rate", t.cmd2t ? L"2T" : L"1T"); field(F, 2, L"Gear-down mode", t.gdm ? L"On" : L"Off");   // a full row of thirds, so every field lines up
    { WB w(a[6], 64); dram_clk_ns(w, t.rfc1, rt); }                                                        field(F, 3, L"tRFC", a[6]);
    { WB w(a[7], 64); dram_clk_ns(w, t.refi, rt); }                                                        field(F, 3, L"tREFI", a[7]);
    { WB w(a[8], 64); w.u((u64)t.rdrdscl).c('/').u((u64)t.rdrdsc).c('/').u((u64)t.rdrdsd).c('/').u((u64)t.rdrddd); } field(F, 3, L"tRDRD SCL / SC / SD / DD", a[8]);
    { WB w(a[9], 64); w.u((u64)t.wrwrscl).c('/').u((u64)t.wrwrsc).c('/').u((u64)t.wrwrsd).c('/').u((u64)t.wrwrdd); } field(F, 3, L"tWRWR SCL / SC / SD / DD", a[9]);
    fields_end(F);
    L.left += S(14); L.right -= S(14);
    if (G.spdN > 0 && G.spd[0].info.valid) {   // the running primary timings against what the module's SPD guarantees at JEDEC speed
        const SpdInfo& s = G.spd[0].info;
        wchar_t m[300]; WB w(m, 300);
        w.s(L"Against the module's JEDEC base timings: CL ").signed_(dram_vs_jedec_pct(t.cl, rt, s.tAAps)).s(L"%, tRCD ").signed_(dram_vs_jedec_pct(t.rcdrd, rt, s.tRCDps))
         .s(L"%, tRP ").signed_(dram_vs_jedec_pct(t.rp, rt, s.tRPps)).s(L"%, tRAS ").signed_(dram_vs_jedec_pct(t.ras, rt, s.tRASps)).s(L"% (minus means faster in nanoseconds).");
        para(L, m, C_MUTED, F_SMALL);
    }
    {   MgOut mg; mg_advise(t, mg);
        for (int i = 0; i < mg.n; i++) {
            para(L, mg.t[i].title, mg.t[i].level == MG_TUNE ? C_WARN : mg.t[i].level == MG_GOOD ? C_GOOD : C_INK, F_BODYB);
            para(L, mg.t[i].text, C_MUTED, F_SMALL);
        }
        para(L, L"This guide is a rule of thumb from the numbers above, not a measurement of this PC. Change one thing at a time in the BIOS, then run the stability test with memory on (Tune > Processor) to check it held. If the PC won't start, the BIOS falls back or you can clear CMOS.", C_MUTED, F_SMALL);
    }
    para(L, L"These are read only. The memory controller trains its timings at start-up, so they change in the BIOS (Ryzen's usual levers are tRFC, tREFI, tFAW, tRRD and tWR/tRTP, then the read and write turnaround timings). Change one thing at a time and run a memory stress test.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
static void tab_spd(Layout& L) {
    BoardInfo& b = G.board;
    wchar_t sub[64]; { WB w(sub, 64); if (b.slots) w.u((u64)b.dimmCount).s(L" of ").u((u64)b.slots).s(L" slots filled"); }
    heading(L, L"Memory modules", sub);
    if (!b.dimmCount) { notice(L, 0, L"No memory modules were reported by the firmware."); return; }
    if (G.selSlot >= b.dimmCount) G.selSlot = 0;
    const wchar_t* items[8]; int n = b.dimmCount > 8 ? 8 : b.dimmCount;
    for (int i = 0; i < n; i++) items[i] = b.dimm[i].locator[0] ? b.dimm[i].locator : L"Slot";
    segmented(L.left, L.y, items, n, G.selSlot, H_SLOT, true);
    L.y += ROW_BTN;
    if (G.full.state == FS_ON)
        notice(L, 1, L"Module shows what the firmware reports for this slot. The cards after it are read straight from the module's own SPD chip.");
    else
        notice(L, 1, L"Showing what the firmware reports for each slot. Full SPD details (base timings, part number, manufacture date) need full mode with PawnIO.");
    Dimm& d = b.dimm[G.selSlot];
    int top; card_begin(L, L"Module", top);
    Fields F; fields_begin(F, L, 6);
    wchar_t sz[24], sp[32], cs[32], rk[12], vv[16];
    fmt_mb_size(sz, 24, d.sizeMB);
    field(F, 2, L"Size", sz);
    field(F, 2, L"Type", mem_type_name(d.memType));
    field(F, 2, L"Form", d.formFactor == 0x0D ? L"SO-DIMM" : d.formFactor == 0x09 ? L"DIMM" : L"");
    field(F, 3, L"Manufacturer", d.manufacturer); field(F, 3, L"Part number", d.part);
    field(F, 2, L"Serial", d.serial);
    { WB w(sp, 32); if (d.speed) w.th(d.speed).s(L" MT/s"); } field(F, 2, L"Rated speed", sp);
    { WB w(cs, 32); if (d.confSpeed) w.th(d.confSpeed).s(L" MT/s"); } field(F, 2, L"Configured speed", cs);
    { WB w(rk, 12); if (d.ranks) w.u((u64)d.ranks); } field(F, 2, L"Ranks", rk);
    { WB w(vv, 16); if (d.confVoltage_mV) w.f(d.confVoltage_mV / 1000.0, 2).s(L" V"); } field(F, 2, L"Voltage", vv);
    field(F, 2, L"Bank", d.bank);
    fields_end(F); card_end(L, top);

    if (G.full.state != FS_ON) return;
    if (!G.spdStarted) { full_spd_start(); G.spdStarted = true; }
    G.spdN = full_spd_result(G.spd, 4, G.spdWhy, 260);
    dram_card(L);
    if (G.spdN == -2) { notice(L, 1, L"Reading the memory modules\x2026"); return; }
    if (G.spdN <= 0) { notice(L, G.spdN < 0 ? 0 : 1, G.spdWhy); return; }
    for (int i = 0; i < G.spdN; i++) spd_card(L, G.spd[i], i);
}

static void gpu_selector(Layout& L, int& sel, int hitId) {
    if (G.gpuN < 2) return;
    const wchar_t* items[MAX_GPUS]; wchar_t names[MAX_GPUS][40];
    for (int i = 0; i < G.gpuN; i++) { wcopy(names[i], 40, G.gpu[i].name); items[i] = names[i]; }
    segmented(L.left, L.y, items, G.gpuN, sel, hitId, true);
    L.y += S(46);
}

static void tab_gpu(Layout& L) {
    if (!G.gpuN) { heading(L, L"Graphics card", 0); notice(L, 0, L"No graphics adapters were found."); return; }
    if (G.selGpu >= G.gpuN) G.selGpu = 0;
    GpuInfo& g = G.gpu[G.selGpu]; GpuLive& l = G.gl[G.selGpu];
    wchar_t sub[120]; { WB w(sub, 120); w.s(g.vendorName).s(g.integrated ? L", integrated" : L", discrete"); if (g.driverVersion[0]) w.s(L", driver ").s(g.driverVersion); }
    heading(L, g.name, sub);
    gpu_selector(L, G.selGpu, H_GPUSEL);   // under the title, like the slot picker on Memory slots, so every page starts with its title at the same place
    int top; card_begin(L, L"Adapter", top);
    Fields F; fields_begin(F, L, 6);
    wchar_t id[24], vr[24], bw[24], pc[48];
    { WB w(id, 24); w.hex(g.vendorId, 4).c(' ').hex(g.deviceId, 4); }
    if (g.vramBytes) fmt_gb(vr, 24, g.vramBytes); else vr[0] = 0;
    { WB w(bw, 24); if (g.busWidth) w.u(g.busWidth).s(L"-bit"); }
    { WB w(pc, 48); if (g.nv && l.pcieGen) w.s(L"Gen ").u(l.pcieGen).s(L" \x00D7").u(l.pcieWidth).s(L" now, Gen ").u(g.pcieGenMax).s(L" \x00D7").u(g.pcieWidthMax).s(L" max"); }
    field(F, 2, L"Vendor", g.vendorName); field(F, 2, L"Device ID", id); field(F, 2, L"Memory", vr);
    field(F, 2, L"Driver version", g.driverVersion); field(F, 2, L"Driver date", g.driverDate);
    field(F, 2, L"Bus width", g.nv ? bw : L"Not reported", g.nv ? 0 : V_NEEDS);
    if (g.nv) field(F, 6, L"PCIe link", pc);
    fields_end(F); card_end(L, top);

    card_begin(L, L"Clocks", top);
    if (!g.nv && !g.kmt) {
        L.left += S(14); L.right -= S(14);
        notice(L, 1, L"This card's driver doesn't share live readings with Windows, so clocks and temperature can't be shown.");
        L.left -= S(14); L.right += S(14); L.y -= S(12);
        card_end(L, top); return;
    }
    auto has = [&](u32 bit) { return l.ok && (l.have & bit) != 0; };
    int wx = L.left + S(14), wr = L.right - S(14), wy = L.y, wh = S(140);
    ::well(R(wx, wy, wr, wy + wh), S(10));
    int px = wx + S(18), py = wy + S(16);
    text(L"Core clock", R(px, py, px + S(160), py + S(20)), F_SMALL, C_WELLMUTED);
    wchar_t big[24]; { WB w(big, 24); if (has(GV_CORE)) w.th(l.coreMHz); else w.s(l.ok ? L"\x2014" : L"\x2026"); }
    int bw_ = text_w(big, F_BIG);
    text(big, R(px, py + S(20), px + bw_ + S(4), py + S(86)), F_BIG, C_AMBER);
    if (has(GV_CORE)) text(L"MHz", R(px + bw_ + S(8), py + S(46), px + bw_ + S(80), py + S(78)), F_BIGUNIT, C_AMBER_DIM);
    const wchar_t* status;
    if (g.nv) {
        bool limited = l.ok && l.powerLimitMW && l.powerMW + 3000 >= l.powerLimitMW;
        status = l.ok ? (limited ? L"Held back by the power limit" : (l.loadPct > 20 ? L"Boosting under load" : L"Mostly idle")) : nv_error_text(l.lastErr);
    } else status = !l.ok ? (l.lastErr == -2 ? L"Windows didn't return readings for this card" : L"Reading\x2026")
                          : has(GV_LOAD) ? (l.loadPct > 20 ? L"Busy" : L"Mostly idle") : L"";
    text(status, R(px, py + S(90), px + S(340), py + S(110)), F_SMALL, C_WELLINK);
    int sx = wx + (wr - wx) * 42 / 100, sw = (wr - S(18) - sx) / 3;
    wchar_t v[6][40]; bool ok6[6];
    const wchar_t* k[6] = {L"Memory clock", L"Load", L"Temperature", g.nv ? L"Board power" : L"Power", g.nv ? L"Power limit" : L"Slows down at", L"Fans"};
    ok6[0] = has(GV_MEM); fmt_mhz(v[0], 40, l.memMHz);
    ok6[1] = has(GV_LOAD); { WB w(v[1], 40); w.u(l.loadPct).c('%'); }
    ok6[2] = has(GV_TEMP); { WB w(v[2], 40); w.u(l.tempC).s(L" \x00B0" L"C"); }
    if (g.nv) { ok6[3] = has(GV_POWERW); WB w(v[3], 40); w.f(l.powerMW / 1000.0, 0).s(L" W"); }
    else { ok6[3] = has(GV_POWERPCT); WB w(v[3], 40); w.f(l.powerPermille / 10.0, 0).s(L"% of limit"); }
    if (g.nv) { ok6[4] = has(GV_LIMIT); WB w(v[4], 40); w.f(l.powerLimitMW / 1000.0, 0).s(L" W"); }
    else { ok6[4] = g.kmtTempWarnDC > 0; WB w(v[4], 40); w.u((g.kmtTempWarnDC + 5) / 10).s(L" \x00B0" L"C"); }
    if (g.nv) { ok6[5] = l.ok; WB w(v[5], 40); if (g.fanCount) { u32 t = 0; for (u32 f = 0; f < g.fanCount; f++) t += l.fanPct[f]; w.u(t / g.fanCount).c('%'); } else w.s(L"None"); }
    else { ok6[5] = has(GV_FANRPM); WB w(v[5], 40); w.th(l.fanRpm).s(L" RPM"); }
    for (int i = 0; i < 6; i++) {
        int cx = sx + (i % 3) * sw, cy = py + (i / 3) * S(56);
        text_caps(k[i], R(cx, cy, cx + sw - S(8), cy + S(18)), C_WELLMUTED);
        const wchar_t* val = ok6[i] ? v[i] : (l.ok ? L"Not reported" : L"\x2026");
        text(val, R(cx, cy + S(18), cx + sw - S(8), cy + S(48)), ok6[i] ? fit_font(val, sw - S(8), F_STAT) : F_SMALL, ok6[i] ? C_STAT : C_WELLMUTED);
    }
    L.y = wy + wh + S(10);
    L.left += S(14); L.right -= S(14);
    para(L, g.nv ? L"Read through NVIDIA's own monitoring library, so no extra driver is needed."
                 : L"Read through Windows' own graphics interface, the same source as Task Manager's GPU readings, so no extra driver is needed. Each graphics driver decides which readings it shares.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

// ======================================================================= storage
static const wchar_t* health_word(int h) { return h == SH_GOOD ? L"Good" : h == SH_CAUTION ? L"Caution" : h == SH_BAD ? L"Bad" : L"Unknown"; }
static COLORREF health_col(int h) { return h == SH_GOOD ? C_GOOD : h == SH_CAUTION ? C_WARN : h == SH_BAD ? C_BAD : C_MUTED; }
// The drive's own warning temperature, else a comfortable limit: solid-state drives run warmer than hard drives.
static int disk_warn_c(const StorDisk& d) { return d.tempWarnC > 0 ? d.tempWarnC : sp_is_hdd(d) ? 55 : 70; }
static int disk_temp_flag(const StorDisk& d) { int w = disk_warn_c(d); return d.tempC >= w ? V_DOT_BAD : d.tempC >= w - 10 ? V_DOT_WARN : V_DOT_GOOD; }
static COLORREF disk_temp_col(const StorDisk& d) { int w = disk_warn_c(d); return d.tempC >= w ? C_BAD : d.tempC >= w - 10 ? C_AMBER : C_INK; }
static void deg_c(WB& w, int c) { w.i(c).s(L" \x00B0" L"C"); }
static void count_text(wchar_t* out, int cap, i64 v) { WB w(out, cap); if (v >= 0) w.th((u64)v); }
static void hours_text(wchar_t* out, int cap, i64 h) {
    WB w(out, cap); if (h < 0) return;
    w.th((u64)h).s(h == 1 ? L" hour" : L" hours");
    if (h >= 24 * 365) w.s(L" (").f(h / (24.0 * 365.25), 1).s(L" years)");
    else if (h >= 48) w.s(L" (").u((u64)(h / 24)).s(L" days)");
}
static void minutes_text(WB& w, u32 m) { if (m >= 120) w.th(m / 60).s(L" h ").u(m % 60).s(L" min"); else w.u(m).s(L" min"); }
static const StorDisk* disk_selected() {
    for (int i = 0; i < G.st.diskN; i++) if (G.st.disk[i].num == G.selDiskNum) return &G.st.disk[i];
    return G.st.diskN ? &G.st.disk[0] : 0;
}
static void disk_interface(wchar_t* out, int cap, const StorDisk& d) {
    WB w(out, cap);
    if (d.nvmeId || d.bus == BUS_NVME) {
        w.s(L"NVMe"); if (d.nvmeVer) { w.c(' '); sp_nvme_version(w, d.nvmeVer); }
        if (d.pcieGen && d.pcieWidth) {
            w.s(L", PCIe Gen ").u((u64)d.pcieGen).s(L" x").u((u64)d.pcieWidth);
            if (d.pcieMaxGen && d.pcieMaxWidth && (d.pcieMaxGen > d.pcieGen || d.pcieMaxWidth > d.pcieWidth))
                w.s(L" (drive supports Gen ").u((u64)d.pcieMaxGen).s(L" x").u((u64)d.pcieMaxWidth).c(')');
        }
        return;
    }
    if (d.bus == BUS_USB) {
        w.s(d.uas ? L"USB, UAS" : L"USB");
        if (d.usbBridge[0]) w.s(L", bridge ").s(d.usbBridge);
        if (d.innerModel[0] && d.sataCur) w.s(L", drive at ").s(sp_sata_speed(d.sataCur));
        return;
    }
    const wchar_t* ver = d.ataId ? sp_sata_version(d.ataWord222) : 0;
    w.s(ver ? ver : sp_bus_name(d.bus));
    const wchar_t* cur = sp_sata_speed(d.sataCur); const wchar_t* mx = sp_sata_speed(d.sataMax);
    if (cur) w.s(L" at ").s(cur);
    if (cur && mx && d.sataMax > d.sataCur) w.s(L" (drive supports ").s(mx).c(')');
    else if (!cur && mx) w.s(L", up to ").s(mx);
    if (d.ncq == 1) w.s(L", NCQ");
}
static const wchar_t* disk_connection(const StorDisk& d) {
    if (d.external) return d.removableMedia ? L"External, removable media" : L"External";
    if (d.removableMedia) return L"Removable media";
    return d.hotplug ? L"Internal, hot-pluggable port" : L"Internal";
}

static void storage_list(Layout& L, const StorDisk* sel) {
    static const int pct[6] = {8, 34, 17, 13, 12, 16};
    static const bool right[6] = {false, false, false, true, true, false};
    Table T; table_begin(T, L, 6, pct, right);
    const wchar_t* hdr[6] = {L"Disk", L"Model", L"Type", L"Capacity", L"Temperature", L"Health"};
    table_row(T, hdr, 1);
    for (int i = 0; i < G.st.diskN; i++) {
        const StorDisk& d = G.st.disk[i];
        int h = S(36); RECT r = R(L.left, L.y, L.right, L.y + h);
        bool on = &d == sel, hv = hovered(H_DISK, d.num);
        fill(r, on ? C_TABSEL : hv ? C_TABHOV : C_FIELD);
        if (on) fill(R(r.left, r.top, r.left + S(3), r.bottom), C_SIGNAL);
        hline(L.left, L.right, L.y + h - 1, C_LINESOFT); vline(L.left, L.y, L.y + h, C_LINE); vline(L.right - 1, L.y, L.y + h, C_LINE);
        auto cell = [&](int k, const wchar_t* t, Font f, COLORREF c) {
            text(t, R(T.x[k] + S(10), L.y, T.x[k] + T.w[k] - S(10), L.y + h), f, c, (T.right[k] ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        };
        wchar_t c0[12], c3[24], c4[16];
        { WB w(c0, 12); w.u((u64)d.num); }
        { WB w(c3, 24); sp_fmt_size(w, d.size, false); }
        bool tOk = d.tempOk && !d.asleep;
        { WB w(c4, 16); if (tOk) deg_c(w, d.tempC); else w.s(d.asleep ? L"Asleep" : L"\x2014"); }
        cell(0, c0, F_BODY, C_MUTED); cell(1, d.model, on ? F_BODYB : F_BODY, C_INK); cell(2, d.medium ? sp_medium_name(d.medium) : sp_kind(d), F_BODY, C_INK);
        cell(3, c3, F_BODY, C_INK); cell(4, c4, F_BODY, tOk ? disk_temp_col(d) : C_MUTED);
        bool known = d.healthSrc != SHS_NONE;
        COLORREF hc = known ? health_col(d.health) : C_EDGE;
        int hx = T.x[5] + S(10), cy = L.y + h / 2;
        circle(hx + S(4), cy, S(4), hc, hc, 1);
        text(known ? health_word(d.health) : d.asleep ? L"Asleep" : L"Not available", R(hx + S(16), L.y, T.x[5] + T.w[5] - S(10), L.y + h),
             F_BODY, known ? C_INK : C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        add_hit(r, H_DISK, d.num, true);
        L.y += h;
    }
    table_end(T);
}

static void storage_drive_card(Layout& L, const StorDisk& d) {
    wchar_t title[96]; { WB w(title, 96); w.s(L"Disk ").u((u64)d.num).s(L"  \x00B7  ").s(d.model); }
    int top; card_begin(L, title, top);
    Fields F; fields_begin(F, L, 6);
    wchar_t ty[64], cap[24], itf[120], mf[48], exact[40], sect[48], pt[48];
    { WB w(ty, 64); w.s(d.medium ? sp_medium_name(d.medium) : sp_kind(d)); if (d.rpm > 1) w.s(L", ").th((u64)d.rpm).s(L" RPM"); }
    field(F, 2, L"Type", ty);
    { WB w(cap, 24); sp_fmt_size(w, d.size, false); }
    field(F, 2, L"Capacity", cap);
    field(F, 2, L"Connection", disk_connection(d));
    field(F, 3, L"Model", d.model);
    field(F, 3, L"Serial number", d.serial);
    disk_interface(itf, 120, d);
    field(F, 4, L"Interface", itf);
    field(F, 2, L"Firmware", d.firmware);
    {   WB w(mf, 48);
        if (d.nvmeId && d.pciVid) { const wchar_t* v = sp_pci_vendor(d.pciVid); if (v) w.s(v); else w.s(L"PCI vendor ").hex(d.pciVid, 4); }
        else if (d.vendor[0]) w.s(d.vendor);
        else { const wchar_t* m = sp_ata_maker(d.model); if (m) w.s(m); } }
    field(F, 2, d.nvmeId ? L"Controller maker" : L"Maker", mf);
    { WB w(exact, 40); w.th(d.size).s(L" bytes"); }
    field(F, 2, L"Exact size", exact);
    { WB w(sect, 48); w.th(d.logSector).s(L" bytes"); if (d.physSector != d.logSector) w.s(L", ").th(d.physSector).s(L" physical"); }
    field(F, 2, L"Sector size", sect);
    {   WB w(pt, 48);
        if (d.partStyle == 1 || d.partStyle == 0) w.s(d.partStyle ? L"GPT, " : L"MBR, ").u((u64)d.partTotal).s(d.partTotal == 1 ? L" partition" : L" partitions");
        else if (d.partStyle == 2) w.s(L"None (raw disk)"); }
    field(F, 2, L"Partition table", pt);
    field(F, 2, L"Write cache", d.wcache < 0 ? L"" : d.wcache ? L"On" : L"Off");
    if (sp_is_hdd(d) && d.trim != 1) field(F, 2, L"TRIM", L"Not needed on hard drives");
    else field(F, 2, L"TRIM", d.trim < 0 ? L"" : d.trim ? L"On" : L"Off", d.trim == 1 ? V_DOT_GOOD : d.trim == 0 ? V_DOT_WARN : 0);
    if (d.ataId && !d.innerModel[0]) {
        const wchar_t* ff = sp_form_factor(d.formFactor); const wchar_t* sd = sp_ata_standard(d.ataWord80);
        field(F, 2, L"Form factor", ff ? ff : L"");
        field(F, 2, L"ATA standard", sd ? sd : L"");
        field(F, 2, L"SMART", d.smartOn < 0 ? L"" : d.smartOn ? L"On" : L"Off");
    }
    if (d.nvmeId) {
        wchar_t ns[16], tc[24], sv[48];
        { WB w(ns, 16); if (d.nsCount) w.u(d.nsCount); }
        field(F, 2, L"Namespaces", ns);
        { WB w(tc, 24); if (d.nvmCap && d.nvmCap != ~0ull) sp_fmt_size(w, d.nvmCap, false); }
        field(F, 2, L"Total flash capacity", tc);
        { WB w(sv, 48); if (d.pciSsvid) { const wchar_t* v = sp_pci_vendor(d.pciSsvid); if (v) w.s(v); else w.s(L"PCI vendor ").hex(d.pciSsvid, 4); } }
        field(F, 2, L"Subsystem vendor", sv);
    }
    if (d.innerModel[0]) {
        field(F, 3, L"Drive inside the enclosure", d.innerModel);
        field(F, 3, L"Its serial number", d.innerSerial);
    }
    fields_end(F); card_end(L, top);
}

static void storage_health_card(Layout& L, const StorDisk& d) {
    int top; card_begin(L, L"Health", top);
    int x0 = L.left + S(14), x1 = L.right - S(14);
    bool known = d.healthSrc != SHS_NONE;
    if (known) {   // the verdict, with the reasons behind anything short of good
        COLORREF c = health_col(d.health);
        wchar_t msg[260]; WB w(msg, 260);
        if (d.healthWhy[0]) { w.c(d.healthWhy[0] >= 'a' && d.healthWhy[0] <= 'z' ? (wchar_t)(d.healthWhy[0] - 32) : d.healthWhy[0]).s(d.healthWhy + 1).c('.'); }
        else w.s(d.health == SH_GOOD ? L"The drive reports no problems." : L"The drive's readings don't add up to a verdict.");
        int tw = x1 - x0 - S(176), th = text_h_wrap(msg, tw, F_BODY), bh = imax(S(58), th + S(24));
        RECT b = R(x0, L.y, x1, L.y + bh);
        fill_alpha(b, c, 30); fill(R(b.left, b.top, b.left + S(4), b.bottom), c);
        text(health_word(d.health), R(b.left + S(20), b.top, b.left + S(170), b.bottom), F_H2, c);
        draw_wrap(msg, b.left + S(170), b.top + (bh - th) / 2, tw, F_BODY, C_INK);
        L.y += bh + S(8);
        const wchar_t* src = d.healthSrc == SHS_NVME ? L"From the drive's NVMe health log."
                           : d.haveThresh ? L"From the drive's SMART attributes and thresholds."
                           : L"From the drive's SMART attributes, as Windows keeps them.";
        text(src, R(x0, L.y, x1, L.y + S(18)), F_SMALL, C_MUTED);
        L.y += S(28);
    }
    L.left += S(14); L.right -= S(14);
    if (d.asleep) notice(L, 1, L"This hard drive is asleep. OSOVR doesn't wake a drive just to read it; its readings come back when Windows uses it again.");
    else if (!known) {
        const wchar_t* why = d.bus == BUS_USB ? (G.st.elevated ? L"This USB enclosure doesn't pass on the drive's health data."
                                                               : L"Health data from USB drives needs administrator rights, because it is read through the enclosure. Use Restart as administrator in the status bar.")
                           : d.bus == BUS_RAID ? L"This drive sits behind a RAID controller, which doesn't pass on its health data."
                           : L"This drive doesn't share health data with Windows.";
        notice(L, 1, why);
    }
    L.left -= S(14); L.right += S(14);
    if (!known && !(d.tempOk && !d.asleep)) { L.y -= S(12); card_end(L, top); return; }
    Fields F; fields_begin(F, L, 6);
    wchar_t tp[24], lim[48], life[64], poh[48], pc[24], x1s[24], x2s[24], x3s[48], x4s[24], x5s[24], x6s[48];
    { WB w(tp, 24); if (d.tempOk && !d.asleep) deg_c(w, d.tempC); }
    field(F, 2, L"Temperature", tp, d.tempOk && !d.asleep ? disk_temp_flag(d) : 0);
    {   WB w(lim, 48);
        if (d.tempWarnC) { w.s(L"Warning "); deg_c(w, d.tempWarnC); }
        if (d.tempCritC) { if (w.n) w.s(L", critical "); else w.s(L"Critical "); deg_c(w, d.tempCritC); }
        if (!w.n) { w.s(L"Not stated; flagged from "); deg_c(w, disk_warn_c(d)); } }
    field(F, 2, L"Temperature limits", lim);
    if (d.healthSrc == SHS_NVME) {
        { WB w(life, 64); if (d.life >= 0) w.u((u64)d.life).s(L"% (").u(d.pctUsed).s(L"% of rated endurance used)"); }
        field(F, 2, L"Life remaining", life, d.life < 0 ? 0 : d.life > 10 ? V_DOT_GOOD : V_DOT_WARN);
        hours_text(poh, 48, d.powerOnHours); field(F, 2, L"Powered on", poh);
        count_text(pc, 24, d.powerCycles); field(F, 2, L"Power cycles", pc);
        count_text(x1s, 24, d.unsafeShutdowns); field(F, 2, L"Unsafe shutdowns", x1s);
        { WB w(x2s, 24); if (d.rwOk) sp_fmt_size(w, d.bytesRead, false); } field(F, 2, L"Data read", x2s);
        { WB w(x4s, 24); if (d.rwOk) sp_fmt_size(w, d.bytesWritten, false); } field(F, 2, L"Data written", x4s);
        { WB w(x3s, 48); w.u(d.spare).s(L"% (warns below ").u(d.spareThresh).s(L"%)"); }
        field(F, 2, L"Spare space", x3s, d.spare >= d.spareThresh ? V_DOT_GOOD : V_DOT_BAD);
        count_text(x5s, 24, d.mediaErrors); field(F, 2, L"Media errors", x5s, d.mediaErrors > 0 ? V_DOT_WARN : d.mediaErrors == 0 ? V_DOT_GOOD : 0);
        { wchar_t el[24]; count_text(el, 24, d.errLog); field(F, 2, L"Error log entries", el); }
        { WB w(x6s, 48); minutes_text(w, d.warnTempMin); w.s(L" warning, "); minutes_text(w, d.critTempMin); w.s(L" critical"); }
        field(F, 2, L"Time over temperature limits", x6s);
    } else if (d.healthSrc == SHS_SMART) {
        if (sp_is_ssd(d)) {
            WB w(life, 64);
            if (d.life >= 0) { w.u((u64)d.life).s(L"% (estimate, attribute ").hex((u64)d.lifeAttr, 2).c(')'); }
            field(F, 2, L"Life remaining", life, d.life < 0 ? 0 : d.life > 10 ? V_DOT_GOOD : V_DOT_WARN);
        } else { count_text(life, 64, sp_attr_count(d.attr, d.attrN, 193)); field(F, 2, L"Head load cycles", life); }
        hours_text(poh, 48, d.powerOnHours); field(F, 2, L"Powered on", poh);
        count_text(pc, 24, d.powerCycles); field(F, 2, L"Power cycles", pc);
        auto cnt = [&](const wchar_t* label, wchar_t* b, i64 v) { count_text(b, 24, v); field(F, 2, label, b, v > 0 ? V_DOT_WARN : v == 0 ? V_DOT_GOOD : 0); };
        cnt(L"Reallocated sectors", x1s, d.realloc); cnt(L"Pending sectors", x2s, d.pending);
        cnt(L"Unreadable sectors", x4s, d.uncorrectable);
        count_text(x5s, 24, d.crcErrors); field(F, 2, L"Interface CRC errors", x5s, d.crcErrors > 0 ? V_DOT_WARN : 0);
        field(F, 2, L"Failure prediction", !d.predictOk ? L"" : d.predictFail ? L"The drive predicts failure" : L"No failure predicted",
              !d.predictOk ? 0 : d.predictFail ? V_DOT_BAD : V_DOT_GOOD);
    }
    if (d.sensN > 1 && !d.asleep) {
        wchar_t ss[120]; WB w(ss, 120);
        for (int i = 0; i < d.sensN; i++) { if (i) w.s(L",  "); w.s(L"Sensor ").u((u64)i + 1).s(L": "); deg_c(w, d.sensC[i]); }
        field(F, 6, L"Temperature sensors", ss);
    }
    fields_end(F);
    if (d.moreAsAdmin && known) {
        L.left += S(14); L.right -= S(14);
        para(L, L"As administrator, OSOVR also reads the drive's SMART thresholds and identify data (form factor, link speed, rotation speed).", C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
    }
    card_end(L, top);
}

static double nice_ceil(double v) {   // 1, 2 or 5 times a power of ten, at or above v
    double p = 1; while (p * 10 <= v) p *= 10;
    return v <= p ? p : v <= 2 * p ? 2 * p : v <= 5 * p ? 5 * p : 10 * p;
}
static void rate_axis(WB& w, double v) {   // 0, 500 KB/s, 20 MB/s, 1.5 GB/s: short labels for round values
    if (v <= 0) { w.s(L"0"); return; }
    const wchar_t* u = L"B/s"; if (v >= 1e9) { v /= 1e9; u = L"GB/s"; } else if (v >= 1e6) { v /= 1e6; u = L"MB/s"; } else if (v >= 1e3) { v /= 1e3; u = L"KB/s"; }
    w.f(v, v == (double)(u64)v ? 0 : 1).c(' ').s(u);
}
static void activity_chart(Layout& L, const StorDisk& d) {
    int x0 = L.left + S(14), x1 = L.right - S(14);
    RECT c = R(x0, L.y, x1, L.y + S(150));
    fill(c, C_FIELD); frame(c, C_LINE);
    RECT pr = R(c.left + S(78), c.top + S(30), c.right - S(14), c.bottom - S(12));
    double mx = 0;
    for (int i = 0; i < d.histN; i++) { if (d.histR[i] > mx) mx = d.histR[i]; if (d.histW[i] > mx) mx = d.histW[i]; }
    double topV = nice_ceil(mx > 1e6 ? mx : 1e6);
    auto yOf = [&](double v) { return pr.bottom - (int)(v / topV * (pr.bottom - pr.top) + 0.5); };
    auto xOf = [&](int i) { return pr.right - (int)((double)(d.histN - 1 - i) / (SH_HIST - 1) * (pr.right - pr.left) + 0.5); };
    for (int g = 0; g <= 2; g++) {
        int y = yOf(topV * g / 2);
        hline(pr.left, pr.right, y, C_LINESOFT);
        wchar_t b[24]; WB w(b, 24); rate_axis(w, topV * g / 2);
        text(b, R(c.left, y - S(9), pr.left - S(8), y + S(9)), F_SMALL, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }
    text(L"Last minute", R(pr.left, c.top + S(6), pr.left + S(200), c.top + S(24)), F_SMALL, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    struct { const wchar_t* name; COLORREF col; } k[2] = {{L"Read", C_SIGNAL}, {L"Write", C_ORANGE}};
    int lx = pr.right;
    for (int s = 1; s >= 0; s--) {   // legend, right to left
        int tw = text_w(k[s].name, F_SMALL);
        lx -= tw; text(k[s].name, R(lx, c.top + S(6), lx + tw + S(2), c.top + S(24)), F_SMALL, C_INK, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        lx -= S(14); fill(R(lx, c.top + S(11), lx + S(8), c.top + S(19)), k[s].col);
        lx -= S(16);
    }
    if (d.histN < 2) return;
    static POINT poly[SH_HIST + 2];
    for (int s = 0; s < 2; s++) {
        const float* v = s == 0 ? d.histR : d.histW;
        int n = 0;
        for (int i = 0; i < d.histN; i++) poly[n++] = {xOf(i), yOf(v[i])};
        poly[n] = {poly[n - 1].x, pr.bottom}; poly[n + 1] = {poly[0].x, pr.bottom};
        HGDIOBJ ob = SelectObject(U.dc, GetStockObject(DC_BRUSH)), op = SelectObject(U.dc, GetStockObject(NULL_PEN));
        SetDCBrushColor(U.dc, mix(C_FIELD, k[s].col, 0.16)); Polygon(U.dc, poly, n + 2);
        SelectObject(U.dc, ob); SelectObject(U.dc, op);
    }
    for (int s = 0; s < 2; s++) {
        const float* v = s == 0 ? d.histR : d.histW;
        int n = 0;
        for (int i = 0; i < d.histN; i++) poly[n++] = {xOf(i), yOf(v[i])};
        HPEN pen = pen_get(PS_SOLID, imax(2, S(2)), k[s].col); HGDIOBJ o = SelectObject(U.dc, pen);
        Polyline(U.dc, poly, n);
        SelectObject(U.dc, o);
    }
    L.y = c.bottom;
}
static void storage_activity_card(Layout& L, const StorDisk& d) {
    int top; card_begin(L, L"Activity", top);
    if (!d.perfOk && !d.histN) {
        L.left += S(14); L.right -= S(14);
        para(L, L"Windows isn't keeping activity counters for this drive.", C_MUTED);
        L.left -= S(14); L.right += S(14);
        card_end(L, top); return;
    }
    Fields F; fields_begin(F, L, 6);
    wchar_t r1[24], r2[24], r3[16], r4[32], r5[32], r6[24];
    { WB w(r1, 24); if (d.perfOk) sp_fmt_rate(w, d.rdBps); }
    { WB w(r2, 24); if (d.perfOk) sp_fmt_rate(w, d.wrBps); }
    { WB w(r3, 16); if (d.perfOk) w.u((u64)iround(d.activePct)).c('%'); }
    field(F, 2, L"Reading", r1); field(F, 2, L"Writing", r2); field(F, 2, L"Active time", r3);
    fields_end(F);
    activity_chart(L, d);
    L.y += S(12);
    fields_begin(F, L, 6);
    { WB w(r4, 32); if (d.perfOk) w.th((u64)iround(d.rdIops)).s(L" per second"); }
    { WB w(r5, 32); if (d.perfOk) w.th((u64)iround(d.wrIops)).s(L" per second"); }
    { WB w(r6, 24); if (d.perfOk && (d.rdIops + d.wrIops) > 0) w.f(d.respMs, d.respMs < 10 ? 2 : 1).s(L" ms"); else if (d.perfOk) w.s(L"Idle"); }
    field(F, 2, L"Read operations", r4); field(F, 2, L"Write operations", r5); field(F, 2, L"Average response time", r6);
    fields_end(F);
    card_end(L, top);
}

// ---- storage: donut charts (this drive's layout, every volume's used space, and all drives side by side) ----
struct PieRow { wchar_t name[44]; wchar_t val[40]; COLORREF c; double v; };
static const COLORREF kPieCol[6] = { RGB(255,210,63), RGB(255,138,42), RGB(46,196,166), RGB(212,58,165), RGB(120,140,255), RGB(200,196,185) };
static int pie_cell(int x, int y, int w, const wchar_t* title, const PieRow* rows, int n, const wchar_t* center, const wchar_t* sub) {
    int dia = w < S(300) ? S(108) : S(132), rO = dia / 2, rI = rO * 64 / 100;   // a narrow cell gives the legend the room, so drive names are cut later
    text(title, R(x, y, x + w, y + S(22)), F_BODYB, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    int top = y + S(30), cx = x + rO, cy = top + rO;
    PieSlice sl[12]; int m = n > 12 ? 12 : n;
    for (int i = 0; i < m; i++) { sl[i].v = rows[i].v; sl[i].c = rows[i].c; }
    donut(cx, cy, rO, rI, sl, m);
    if (center && center[0]) {
        text(center, R(cx - rI, cy - S(20), cx + rI, cy + S(8)), F_BODYB, C_INK, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (sub && sub[0]) text(sub, R(cx - rI, cy + S(6), cx + rI, cy + S(24)), F_SMALL, C_MUTED, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    int lx = x + dia + S(20), lw = w - dia - S(20); bool two = lw < S(260); int rh = two ? S(38) : S(24), ly = top + imax(0, (dia - m * rh) / 2);
    for (int i = 0; i < m; i++) {
        int ry = ly + i * rh;
        circle(lx + S(5), ry + (two ? S(11) : rh / 2), S(5), rows[i].c, rows[i].c, 1);
        if (two) {
            text(rows[i].name, R(lx + S(18), ry, lx + lw, ry + S(22)), F_SMALL, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            text(rows[i].val, R(lx + S(18), ry + S(18), lx + lw, ry + S(36)), F_SMALL, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        } else {
            int vw = text_w(rows[i].val, F_SMALL);
            text(rows[i].name, R(lx + S(18), ry, lx + lw - vw - S(10), ry + rh), F_SMALL, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            text(rows[i].val, R(lx + lw - vw - S(4), ry, lx + lw, ry + rh), F_SMALL, C_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    return S(30) + imax(dia, m * rh) + S(22);
}
static void pie_val(PieRow& r, u64 bytes, double frac) {
    WB w(r.val, 40); sp_fmt_size(w, bytes, true); w.s(L"  "); if (frac > 0 && frac < 0.005) w.s(L"<1"); else w.u((u64)iround(frac * 100)); w.c('%');
}
static void storage_charts_card(Layout& L, const StorDisk& d) {
    // collect the cells: all drives (when there are several), this drive's layout, one per readable volume
    struct Cell { wchar_t title[64]; PieRow rows[12]; int n; wchar_t center[24], sub[16]; };
    static Cell cells[8];   // kept between paints: no heap traffic per frame
    mem_zero(cells, sizeof cells);   // a fresh, empty set each paint, as the heap copy was
    int nc = 0;
    const StorInfo& I = G.st;
    if (I.diskN > 1 && nc < 8) {
        Cell& c = cells[nc++]; WB t(c.title, 64); t.s(L"All drives");
        u64 tot = 0; for (int i = 0; i < I.diskN; i++) tot += I.disk[i].size;
        for (int i = 0; i < I.diskN && c.n < 12; i++) {
            PieRow& r = c.rows[c.n++]; r.c = kPieCol[i % 6]; r.v = (double)I.disk[i].size;
            WB nw(r.name, 44); nw.s(L"Disk ").u((u64)I.disk[i].num).s(L", ").s(sp_kind(I.disk[i]));   // the kind fits the legend; the model is in the table above
            pie_val(r, I.disk[i].size, tot ? (double)I.disk[i].size / (double)tot : 0);
        }
        WB cw(c.center, 24); sp_fmt_size(cw, tot, false); WB sw(c.sub, 16); sw.s(L"total");
    }
    if (d.partN && d.size && nc < 8) {
        Cell& c = cells[nc++]; WB t(c.title, 64); t.s(L"Disk ").u((u64)d.num).s(L" layout");
        u64 used = 0;
        for (int i = 0; i < d.partN && c.n < 11; i++) {
            const StorPart& p = d.part[i]; PieRow& r = c.rows[c.n++]; used += p.length; r.v = (double)p.length; r.c = kPieCol[i % 6];
            WB nw(r.name, 44); const wchar_t* ty = sp_part_type(p);
            if (p.letter) nw.c(p.letter).s(L": ");
            if (ty) nw.s(ty); else if (p.gpt && p.name[0]) nw.s(p.name); else nw.s(L"Partition ").u(p.number);
            pie_val(r, p.length, (double)p.length / (double)d.size);
        }
        if (d.size > used && (double)(d.size - used) / (double)d.size > 0.005 && c.n < 12) {
            PieRow& r = c.rows[c.n++]; r.c = C_EDGE; r.v = (double)(d.size - used); WB nw(r.name, 44); nw.s(L"Unallocated");
            pie_val(r, d.size - used, (double)(d.size - used) / (double)d.size);
        }
        WB cw(c.center, 24); sp_fmt_size(cw, d.size, false); WB sw(c.sub, 16); sw.s(d.partStyle == 1 ? L"GPT" : d.partStyle == 0 ? L"MBR" : L"disk");
    }
    for (int v = 0; v < I.volN && nc < 8; v++) {
        const StorVol& vo = I.vol[v]; bool on = false;
        for (int x = 0; x < vo.diskN; x++) if (vo.disk[x] == d.num) on = true;
        if (!on || !vo.readable || !vo.total) continue;
        Cell& c = cells[nc++]; WB t(c.title, 64); t.c(vo.letter).s(L":  ").s(vo.label[0] ? vo.label : L"Local disk"); if (vo.windows) t.s(L" (Windows)");
        double used = 1.0 - (double)vo.free / (double)vo.total; u64 ub = vo.total - vo.free;
        PieRow& a = c.rows[c.n++]; a.v = (double)ub; a.c = used >= 0.95 ? C_BAD : used >= 0.85 ? C_AMBER : C_SIGNAL; WB an(a.name, 44); an.s(L"Used"); pie_val(a, ub, used);
        PieRow& b = c.rows[c.n++]; b.v = (double)vo.free; b.c = RGB(74,70,66); WB bn(b.name, 44); bn.s(L"Free"); pie_val(b, vo.free, 1.0 - used);
        WB cw(c.center, 24); cw.u((u64)iround(used * 100)).c('%'); WB sw(c.sub, 16); sw.s(L"used");
    }
    if (!nc) return;
    int top; card_begin(L, L"Space", top);
    int x0 = L.left + S(14), wAll = L.right - L.left - S(28), gap = S(28);
    int per = wAll >= S(780) ? 3 : 2, cw2 = (wAll - gap * (per - 1)) / per;
    int y = L.y + S(4);
    for (int i = 0; i < nc; i += per) {
        int rowH = 0;
        for (int k = 0; k < per && i + k < nc; k++) {
            Cell& c = cells[i + k];
            int h = pie_cell(x0 + k * (cw2 + gap), y, cw2, c.title, c.rows, c.n, c.center, c.sub); if (h > rowH) rowH = h;
        }
        y += rowH;
    }
    L.y = y - S(8);
    card_end(L, top);
}

static void storage_volumes_card(Layout& L, const StorDisk& d) {
    int idx[SV_MAX], n = 0;
    for (int v = 0; v < G.st.volN; v++) for (int x = 0; x < G.st.vol[v].diskN; x++) if (G.st.vol[v].disk[x] == d.num) { idx[n++] = v; break; }
    if (!n) return;
    int top; card_begin(L, L"Volumes", top);
    Layout T0 = L; L.left += S(14); L.right -= S(14);
    static const int pct[6] = {10, 26, 13, 13, 13, 25};
    static const bool right[6] = {false, false, false, true, true, false};
    Table T; table_begin(T, L, 6, pct, right);
    const wchar_t* hdr[6] = {L"Volume", L"Label", L"File system", L"Size", L"Free", L"Used"};
    table_row(T, hdr, 1);
    for (int i = 0; i < n; i++) {
        const StorVol& v = G.st.vol[idx[i]];
        wchar_t c0[16], c1[48], c3[24], c4[24];
        { WB w(c0, 16); w.c(v.letter).c(':'); }
        { WB w(c1, 48); if (!v.readable) w.s(L"Locked or unreadable"); else w.s(v.label[0] ? v.label : L"Local disk"); if (v.windows) w.s(L" (Windows)"); }
        { WB w(c3, 24); if (v.readable) sp_fmt_size(w, v.total, true); }
        { WB w(c4, 24); if (v.readable) sp_fmt_size(w, v.free, true); }
        const wchar_t* cells[6] = {c0, c1, v.readable ? v.fs : L"", c3, c4, L""};
        bool muted[6] = {false, !v.readable, false, false, false, false};
        int y0 = L.y; table_row(T, cells, 0, muted);
        if (v.readable && v.total) {   // used share as a bar
            double used = 1.0 - (double)v.free / (double)v.total;
            int bx = T.x[5] + S(10), bw = T.w[5] - S(64), cy = y0 + S(31) / 2;
            RECT tr = R(bx, cy - S(4), bx + bw, cy + S(4));
            rrect(tr, S(3), C_RAISE, C_RAISE);
            int fx = bx + (int)(bw * dclamp(used, 0, 1));
            COLORREF col = used >= 0.95 ? C_BAD : used >= 0.85 ? C_AMBER : C_SIGNAL;
            if (fx > bx + S(2)) rrect(R(bx, tr.top, fx, tr.bottom), S(3), col, col);
            wchar_t pc[8]; WB w(pc, 8); w.u((u64)iround(used * 100)).c('%');
            text(pc, R(bx + bw + S(6), y0, T.x[5] + T.w[5] - S(8), y0 + S(31)), F_SMALL, C_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    table_end(T);
    L.left = T0.left; L.right = T0.right; L.y -= S(14);
    card_end(L, top);
}

static void storage_partitions_card(Layout& L, const StorDisk& d) {
    if (!d.partN) return;
    int top; card_begin(L, L"Partitions", top);
    Layout T0 = L; L.left += S(14); L.right -= S(14);
    static const int pct[5] = {10, 40, 16, 20, 14};
    static const bool right[5] = {false, false, true, true, false};
    Table T; table_begin(T, L, 5, pct, right);
    const wchar_t* hdr[5] = {L"Number", L"Type", L"Size", L"Starts at", L"Volume"};
    table_row(T, hdr, 1);
    for (int i = 0; i < d.partN; i++) {
        const StorPart& p = d.part[i];
        wchar_t c0[8], c1[64], c2[24], c3[24], c4[8];
        { WB w(c0, 8); w.u(p.number); }
        {   WB w(c1, 64); const wchar_t* t = sp_part_type(p);
            if (t) { w.s(t); if (p.gpt && p.name[0] && !wfind_ci(p.name, t)) w.s(L" (").s(p.name).c(')'); }
            else if (p.gpt && p.name[0]) w.s(p.name);
            else if (p.gpt) w.s(L"Other");
            else w.s(L"Type 0x").hex(p.mbrType, 2); }
        { WB w(c2, 24); sp_fmt_size(w, p.length, true); }
        { WB w(c3, 24); sp_fmt_size(w, p.offset, true); }
        { WB w(c4, 8); if (p.letter) w.c(p.letter).c(':'); }
        const wchar_t* cells[5] = {c0, c1, c2, c3, c4};
        table_row(T, cells, 0);
    }
    if (d.partTotal > d.partN) { wchar_t m[64]; WB w(m, 64); w.s(L"and ").u((u64)(d.partTotal - d.partN)).s(L" more"); const wchar_t* cells[5] = {L"", m, L"", L"", L""}; bool mu[5] = {false, true, false, false, false}; table_row(T, cells, 0, mu); }
    table_end(T);
    L.left = T0.left; L.right = T0.right; L.y -= S(14);
    card_end(L, top);
}

static void storage_smart_card(Layout& L, const StorDisk& d) {
    if (!d.attrN || d.asleep) return;
    int top; card_begin(L, L"SMART attributes", top);
    Layout T0 = L; L.left += S(14); L.right -= S(14);
    static const int pct[6] = {8, 40, 11, 11, 12, 18};
    static const bool right[6] = {false, false, true, true, true, true};
    Table T; table_begin(T, L, 6, pct, right);
    const wchar_t* hdr[6] = {L"ID", L"Attribute", L"Current", L"Worst", L"Threshold", L"Raw value"};
    table_row(T, hdr, 1);
    bool ssd = sp_is_ssd(d);
    for (int i = 0; i < d.attrN; i++) {
        const StorAttr& a = d.attr[i];
        wchar_t c0[8], c2[8], c3[8], c4[8], c5[32];
        { WB w(c0, 8); w.hex(a.id, 2); }
        { WB w(c2, 8); w.u(a.cur); } { WB w(c3, 8); w.u(a.worst); }
        { WB w(c4, 8); if (d.haveThresh) w.u(a.thresh); else w.s(L"\x2014"); }
        { WB w(c5, 32); sp_attr_raw_text(w, a); }
        const wchar_t* cells[6] = {c0, sp_attr_name(a.id, ssd), c2, c3, c4, c5};
        bool failing = d.haveThresh && a.thresh && a.thresh < 0xFE && a.cur && a.cur <= a.thresh;
        bool warnRaw = (a.id == 5 || a.id == 197 || a.id == 198) && (sp_raw48(a) & 0xFFFFFFFFu);
        table_row(T, cells, 0, 0, failing ? C_BAD : warnRaw ? C_WARN : C_INK);
    }
    table_end(T);
    L.y -= S(4);
    para(L, L"Current and worst are the drive's own 1 to 253 scale, where lower is worse; a drive reports trouble when one reaches its threshold. Meanings of vendor-specific attributes differ between makers.", C_MUTED, F_SMALL);
    L.left = T0.left; L.right = T0.right; L.y -= S(8);
    card_end(L, top);
}

static void tab_storage(Layout& L) {
    const StorInfo& S_ = G.st;
    wchar_t sub[160]; WB s(sub, 160);
    u64 total = 0; int ext = 0;
    for (int i = 0; i < S_.diskN; i++) { total += S_.disk[i].size; if (S_.disk[i].external) ext++; }
    if (S_.diskN) {
        s.u((u64)S_.diskN).s(S_.diskN == 1 ? L" drive, " : L" drives, "); sp_fmt_size(s, total, false); s.s(L" in total");
        if (ext) s.s(L", ").u((u64)ext).s(L" external");
        if (S_.emptySlots) s.s(L". ").u((u64)S_.emptySlots).s(S_.emptySlots == 1 ? L" card reader slot is empty" : L" card reader slots are empty");
    }
    heading(L, L"Storage", sub);
    if (S_.state == SST_FAILED) { notice(L, 0, L"The drive reader couldn't start."); return; }
    if (S_.seq == 0) { notice(L, 1, L"Reading your drives\x2026"); return; }
    if (!S_.diskN) { notice(L, 1, L"Windows didn't report any drives that can be read."); return; }
    const StorDisk* d = disk_selected();
    storage_list(L, d);
    if (!d) return;
    {   // plain-English notes about the selected drive
        if (d->tempOk && d->tempWarnC > 0 && d->tempC >= d->tempWarnC - 5) { wchar_t m[200]; WB w(m, 200); w.s(L"This drive is at ").u((u64)d->tempC).s(L" \x00B0" L"C, near the level where it slows down to protect itself. Better airflow around it helps."); notice(L, 0, m); }
        if (d->life >= 0 && d->life <= 20) { wchar_t m[200]; WB w(m, 200); w.s(L"Only ").u((u64)d->life).s(L"% of this drive's rated life is left. Keep a backup of anything important and plan to replace it."); notice(L, d->life <= 10 ? 3 : 0, m); }
        else if (d->mediaErrors > 0) notice(L, 0, L"The drive has reported media errors. Back up anything important.");
    }
    storage_drive_card(L, *d);
    storage_health_card(L, *d);
    storage_activity_card(L, *d);
    storage_charts_card(L, *d);
    storage_volumes_card(L, *d);
    storage_partitions_card(L, *d);
    storage_smart_card(L, *d);
}

// ======================================================================= network
static const NetAdapter* nic_selected() {
    for (int i = 0; i < G.net.n; i++) if (G.net.a[i].luid == G.selNicLuid) return &G.net.a[i];
    return G.net.n ? &G.net.a[0] : 0;
}
static bool nic_no_internet(const NetAdapter& a) { return a.oper == OPER_UP && a.hardware && a.nlmOk && !nf_internet(a.connectivity); }
static COLORREF nic_col(const NetAdapter& a) {
    if (a.oper != OPER_UP) return C_EDGE;
    return nic_no_internet(a) ? C_WARN : C_GOOD;
}
static const NetIp* nic_v4(const NetAdapter& a) { for (int i = 0; i < a.ipN; i++) if (!a.ip[i].v6) return &a.ip[i]; return 0; }
// Network speeds in bits, the way links and plans are sold: 940 Mbps, 4.6 Kbps
static void net_rate(WB& w, double Bps) {
    if (Bps < 1) { w.s(L"0 Kbps"); return; }
    double v = Bps * 8 / 1e3; const wchar_t* u = L" Kbps";
    if (v >= 999.5) { v /= 1e3; u = L" Mbps"; if (v >= 999.5) { v /= 1e3; u = L" Gbps"; } }
    w.f(v, v < 9.995 && u[1] != 'K' ? 2 : v < 99.95 ? 1 : 0).s(u);
}
static void net_axis(WB& w, double bits) {   // 0, 500 Kbps, 20 Mbps, 1 Gbps
    if (bits <= 0) { w.s(L"0"); return; }
    const wchar_t* u = L"bps"; if (bits >= 1e9) { bits /= 1e9; u = L"Gbps"; } else if (bits >= 1e6) { bits /= 1e6; u = L"Mbps"; } else if (bits >= 1e3) { bits /= 1e3; u = L"Kbps"; }
    w.f(bits, bits == (double)(u64)bits ? 0 : 1).c(' ').s(u);
}
static void nic_link_speed(WB& w, const NetAdapter& a) {
    if (a.oper != OPER_UP) return;
    if (a.rxSpeed && a.txSpeed && a.rxSpeed != a.txSpeed) { nf_speed(w, a.rxSpeed); w.s(L" down, "); nf_speed(w, a.txSpeed); w.s(L" up"); }
    else nf_speed(w, a.rxSpeed ? a.rxSpeed : a.txSpeed);
}
static void wifi_bars(int x, int y, int h, int bars, COLORREF on) {   // four rising bars, bottom-aligned at y + h
    int bw = imax(3, h / 4), gap = imax(2, h / 9);
    for (int i = 0; i < 4; i++) {
        int bh = h * (i + 1) / 4, bx = x + i * (bw + gap);
        COLORREF c = i < bars ? on : C_RAISE;
        rrect(R(bx, y + h - bh, bx + bw, y + h), imax(1, S(1)), c, c);
    }
}

static void network_list(Layout& L, const NetAdapter* sel) {
    static const int pct[5] = {27, 15, 22, 15, 21};
    static const bool right[5] = {false, false, false, true, false};
    Table T; table_begin(T, L, 5, pct, right);
    const wchar_t* hdr[5] = {L"Adapter", L"Type", L"Status", L"Speed", L"IPv4 address"};
    table_row(T, hdr, 1);
    for (int i = 0; i < G.net.n; i++) {
        const NetAdapter& a = G.net.a[i];
        int h = S(40); RECT r = R(L.left, L.y, L.right, L.y + h);
        bool on = &a == sel, hv = hovered(H_NIC, i);
        fill(r, on ? C_TABSEL : hv ? C_TABHOV : C_FIELD);
        if (on) fill(R(r.left, r.top, r.left + S(3), r.bottom), C_SIGNAL);
        hline(L.left, L.right, L.y + h - 1, C_LINESOFT); vline(L.left, L.y, L.y + h, C_LINE); vline(L.right - 1, L.y, L.y + h, C_LINE);
        auto cell = [&](int k, const wchar_t* t, Font f, COLORREF c, int dx = 0) {
            text(t, R(T.x[k] + S(10) + dx, L.y, T.x[k] + T.w[k] - S(10), L.y + h), f, c, (T.right[k] ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        };
        COLORREF dc = nic_col(a);
        circle(T.x[0] + S(14), L.y + h / 2, S(4), dc, dc, 1);
        // the name over the adapter's description
        text(a.alias, R(T.x[0] + S(26), L.y + S(4), T.x[0] + T.w[0] - S(10), L.y + S(22)), on ? F_BODYB : F_BODY, C_INK);
        text(a.desc, R(T.x[0] + S(26), L.y + S(21), T.x[0] + T.w[0] - S(10), L.y + S(37)), F_SMALL, C_MUTED);
        cell(1, nf_kind(a), F_BODY, a.hardware ? C_INK : C_MUTED);
        wchar_t st[64]; { WB w(st, 64); w.s(nf_status(a)); if (nic_no_internet(a)) w.s(L", no internet"); }
        cell(2, st, F_BODY, a.oper == OPER_UP ? (nic_no_internet(a) ? C_WARN : C_INK) : C_MUTED);
        wchar_t sp[32]; { WB w(sp, 32); if (a.oper == OPER_UP) nf_speed(w, a.rxSpeed > a.txSpeed ? a.rxSpeed : a.txSpeed); else w.s(L"\x2014"); }
        cell(3, sp, F_BODY, a.oper == OPER_UP ? C_INK : C_MUTED);
        const NetIp* v4 = nic_v4(a);
        cell(4, v4 ? v4->addr : L"\x2014", F_BODY, v4 && a.oper == OPER_UP ? C_INK : C_MUTED);
        add_hit(r, H_NIC, i, true);
        L.y += h;
    }
    table_end(T);
    if (G.net.hidden) {
        wchar_t m[80]; WB w(m, 80); w.s(L"and ").u((u64)G.net.hidden).s(G.net.hidden == 1 ? L" more adapter not listed" : L" more adapters not listed");
        L.y -= S(6); para(L, m, C_MUTED, F_SMALL);
    }
}

// The selected adapter: its state in words, then the four numbers that matter most right now.
static void network_overview(Layout& L, const NetAdapter& a) {
    wchar_t title[180]; { WB w(title, 180); w.s(a.alias); if (a.desc[0] && !weq(a.desc, a.alias)) w.s(L"  \x00B7  ").s(a.desc); }
    int top; card_begin(L, title, top);
    int x0 = L.left + S(14), x1 = L.right - S(14);
    bool up = a.oper == OPER_UP;
    COLORREF c = up ? (nic_no_internet(a) ? C_WARN : C_GOOD) : C_MUTED;
    wchar_t msg[300]; WB w(msg, 300);
    if (up) {
        if (a.wifi && a.ssid[0]) w.s(L"On the Wi-Fi network \x201C").s(a.ssid).s(L"\x201D");
        else if (a.nlmOk && weq(a.netName, L"Unidentified network")) w.s(L"On an unidentified network");
        else if (a.nlmOk && a.netName[0]) w.s(L"On the network \x201C").s(a.netName).s(L"\x201D");
        else w.s(L"Connected");
        if (a.nlmOk && a.category >= 0) w.s(L", which Windows treats as ").s(a.category == 0 ? L"public" : a.category == 1 ? L"private" : L"a domain network");
        w.s(L". ");
        if (a.nlmOk) { const wchar_t* cy = nf_connectivity(a.connectivity); w.s(cy).s(L"."); }
        if (a.notAuthenticated) w.s(L" Windows is waiting for this network to sign you in.");
    } else if (a.admin == 2) w.s(L"This adapter is turned off in Windows.");
    else if (a.wifi) w.s(L"Not connected to a Wi-Fi network.");
    else if (a.hardware && a.ifType == IFT_ETHERNET) w.s(L"No cable plugged in, or nothing answering at the other end.");
    else w.s(L"Not connected.");
    const wchar_t* word = up ? (nic_no_internet(a) ? L"No internet" : L"Connected") : a.admin == 2 ? L"Turned off" : L"Disconnected";
    int lw = imax(S(150), text_w(word, F_H2) + S(40));
    int tw = x1 - x0 - lw - S(20), th = text_h_wrap(msg, tw, F_BODY), bh = imax(S(58), th + S(24));
    RECT b = R(x0, L.y, x1, L.y + bh);
    fill_alpha(b, c, 30); fill(R(b.left, b.top, b.left + S(4), b.bottom), c);
    text(word, R(b.left + S(20), b.top, b.left + lw, b.bottom), F_H2, c);
    draw_wrap(msg, b.left + lw, b.top + (bh - th) / 2, tw, F_BODY, C_INK);
    L.y += bh + S(12);
    // tiles
    struct Tile { const wchar_t* label; wchar_t v[40]; wchar_t sub[48]; COLORREF col; int bars; } t[4];
    mem_zero(t, sizeof t);
    t[0].label = L"Download now"; t[1].label = L"Upload now";
    { WB v(t[0].v, 40); if (up && a.rateOk) net_rate(v, a.rxBps); else v.s(L"\x2014"); }
    { WB v(t[1].v, 40); if (up && a.rateOk) net_rate(v, a.txBps); else v.s(L"\x2014"); }
    t[0].col = C_SIGNAL; t[1].col = C_ORANGE;
    { WB s(t[0].sub, 48); sp_fmt_size(s, a.inOctets, false); s.s(L" received"); }
    { WB s(t[1].sub, 48); sp_fmt_size(s, a.outOctets, false); s.s(L" sent"); }
    if (a.wifi) {
        t[2].label = L"Wi-Fi signal";
        WB v(t[2].v, 40), s(t[2].sub, 48);
        if (up && a.signal > 0) {
            v.u((u64)a.signal).c('%'); t[2].bars = nf_bars(a.signal);
            s.s(nf_signal_word(a.rssi, a.rssiOk, a.signal)); if (a.rssiOk) s.s(L", ").i(a.rssi).s(L" dBm");
            t[2].col = a.signal >= 60 ? C_GOOD : a.signal >= 40 ? C_AMBER : C_WARN;
        } else { v.s(L"\x2014"); t[2].col = C_MUTED; }
    } else {
        t[2].label = L"Link speed";
        WB v(t[2].v, 40), s(t[2].sub, 48);
        if (up && (a.rxSpeed || a.txSpeed)) { nf_speed(v, a.rxSpeed > a.txSpeed ? a.rxSpeed : a.txSpeed); if (a.rxSpeed != a.txSpeed && a.rxSpeed && a.txSpeed) s.s(L"Down and up differ"); else s.s(a.hardware ? L"Negotiated with the other end" : L"As the virtual adapter reports"); }
        else v.s(L"\x2014");
        t[2].col = C_INK;
    }
    t[3].label = L"Router round trip";
    {   WB v(t[3].v, 40), s(t[3].sub, 48);
        NfPing ps = nf_ping_stats(a.pingHist, a.pingHistN);
        if (up && a.pingTried && ps.got) {
            if (a.pingHistN && a.pingHist[a.pingHistN - 1] >= 0) { int ms = a.pingHist[a.pingHistN - 1]; if (ms < 1) v.s(L"<1 ms"); else v.u((u64)ms).s(L" ms"); }
            else v.s(L"No reply");
            s.s(L"Average ").u((u64)ps.avg).s(L" ms"); if (ps.lost) s.s(L", ").u((u64)ps.lost).s(L" lost");
            t[3].col = ps.lost * 4 > ps.got + ps.lost || ps.avg >= 50 ? C_WARN : C_INK;
        } else if (up && a.pingTried) { v.s(L"No reply"); s.s(L"The router doesn't answer pings"); t[3].col = C_MUTED; }
        else if (up && !a.gw4Ok) { v.s(L"\x2014"); s.s(L"No IPv4 gateway"); t[3].col = C_MUTED; }
        else { v.s(L"\x2014"); t[3].col = C_MUTED; }
    }
    int gap = S(10), tw4 = (x1 - x0 - 3 * gap) / 4, h = S(84);
    for (int i = 0; i < 4; i++) {
        int x = x0 + i * (tw4 + gap);
        RECT r = R(x, L.y, x + tw4, L.y + h);
        ::well(r, S(8));
        text(t[i].label, R(x + S(14), L.y + S(10), x + tw4 - S(10), L.y + S(28)), F_SMALL, C_MUTED);
        int vx = x + S(14);
        if (t[i].bars) { wifi_bars(vx, L.y + S(34), S(20), t[i].bars, t[i].col); vx += S(36); }
        text(t[i].v, R(vx, L.y + S(28), x + tw4 - S(10), L.y + S(58)), fit_font(t[i].v, x + tw4 - S(10) - vx, F_STAT), t[i].col == C_MUTED ? C_MUTED : (i < 2 ? C_STAT : t[i].col));
        if (i < 2) fill(R(x + S(14), L.y + S(62), x + S(22), L.y + S(64)), t[i].col);
        text(t[i].sub, R(x + S(14) + (i < 2 ? S(14) : 0), L.y + S(56), x + tw4 - S(10), L.y + S(72)), F_SMALL, C_MUTED);
    }
    L.y += h + S(4);
    card_end(L, top);
}

static void network_connection_card(Layout& L, const NetAdapter& a) {
    int top; card_begin(L, L"Connection", top);
    Fields F; fields_begin(F, L, 6);
    bool up = a.oper == OPER_UP;
    wchar_t st[64], ls[64], mac[40], pm[40], mtu[16], idx[48], met[32];
    { WB w(st, 64); w.s(nf_status(a)); if (a.paused) w.s(L", paused"); if (a.lowPower) w.s(L", low power"); }
    field(F, 2, L"Status", st, up ? (nic_no_internet(a) ? V_DOT_WARN : V_DOT_GOOD) : V_DOT_OFF);
    field(F, 2, L"Type", nf_kind(a));
    field(F, 2, L"Adapter", a.hardware ? L"Physical hardware" : L"Virtual (software)");
    if (a.nlmOk) {
        field(F, 2, L"Network", a.netName[0] ? a.netName : (a.wifi && a.wlanDenied ? L"Hidden by Windows" : L""));
        field(F, 2, L"Network profile", a.category >= 0 ? nf_category(a.category) : L"", a.category == 0 ? 0 : 0);
        field(F, 2, L"Internet", nf_connectivity(a.connectivity), nf_internet(a.connectivity) ? V_DOT_GOOD : up && a.hardware ? V_DOT_WARN : 0);
    } else if (up) {
        field(F, 6, L"Network", L"Windows didn't say which network this is");
    }
    { WB w(ls, 64); nic_link_speed(w, a); }
    field(F, 2, L"Link speed", ls);
    { WB w(mtu, 16); if (a.mtu && a.mtu != ~0u) w.th(a.mtu).s(L" bytes"); }
    field(F, 2, L"Largest packet (MTU)", mtu);
    { WB w(met, 32); if (a.ipv4On) w.s(L"IPv4 ").u(a.ipv4Metric); if (a.ipv6On) { if (w.n) w.s(L", "); w.s(L"IPv6 ").u(a.ipv6Metric); } }
    field(F, 2, L"Route priority (metric)", met);
    { WB w(mac, 40); if (a.macLen) nf_mac(a.mac, a.macLen, mac, 40); }
    bool randomMac = a.macLen == 6 && a.permMacLen == 6 && !nf_same(a.mac, a.permMac, 6) && nf_mac_local(a.mac, 6);
    { WB w(pm, 40); if (randomMac) nf_mac(a.permMac, 6, pm, 40); }
    field(F, 2, L"Hardware (MAC) address", mac);
    if (randomMac) field(F, 2, L"Built-in address", pm);
    field(F, randomMac ? 2 : 4, L"Address in use", !a.macLen ? L"" : randomMac ? L"Random, for privacy" : a.hardware ? L"The adapter's own" : L"Set by software");
    { WB w(idx, 48); w.u(a.ifIndex); }
    field(F, 2, L"Interface index", idx);
    field(F, 4, L"Interface ID", a.guidStr);
    fields_end(F);
    card_end(L, top);
}

// Why Windows may list OSOVR under Location: reading the Wi-Fi details below is location access to Windows 11.
static void wifi_location_note(Layout& L) {
    L.left += S(14); L.right -= S(14);
    para(L, L"Windows may show OSOVR as using your location: it counts reading the Wi-Fi network's name, band and security as location access. OSOVR never reads where you are.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14); L.y -= S(8);
}
static void network_wifi_card(Layout& L, const NetAdapter& a) {
    if (!a.wifi) return;
    int top; card_begin(L, L"Wi-Fi", top);
    if (a.wlanDenied) {
        L.left += S(14); L.right -= S(14);
        notice(L, 0, L"Windows only tells apps which Wi-Fi network you're on, its security and its band when location access is on for desktop apps. Turn on Location services and \x201CLet desktop apps access your location\x201D, then come back. OSOVR never reads your location.");
        int bw = button(L.left, L.y, L"Open location settings", H_LOCSET, 0, false, true);
        (void)bw; L.y += S(32) + S(16);
        L.left -= S(14); L.right += S(14);
    }
    if (!a.wlanConn) {
        if (!a.wlanDenied) {
            L.left += S(14); L.right -= S(14); para(L, L"Not connected to a Wi-Fi network.", C_MUTED); L.left -= S(14); L.right += S(14);
            wifi_location_note(L); L.y += S(4);
        }
        L.y -= S(4); card_end(L, top); return;
    }
    Fields F; fields_begin(F, L, 6);
    wchar_t sig[64], std[40], band[48], sec[64], rate[64], bss[40], ch[16];
    { WB w(sig, 64); if (a.signal > 0) { w.u((u64)a.signal).s(L"%, ").s(nf_signal_word(a.rssi, a.rssiOk, a.signal)); if (a.rssiOk) w.s(L" (").i(a.rssi).s(L" dBm)"); } }
    field(F, 2, L"Signal", sig, a.signal >= 60 ? V_DOT_GOOD : a.signal >= 40 ? 0 : a.signal > 0 ? V_DOT_WARN : 0);
    if (a.wlanDenied) {   // only the signal and the channel come through
        { WB w(ch, 16); if (a.channel) w.u((u64)a.channel); }
        field(F, 2, L"Channel", ch);
        fields_end(F); card_end(L, top); return;
    }
    field(F, 2, L"Network name (SSID)", a.ssid);
    field(F, 2, L"Saved profile", a.profile);
    const wchar_t* s = nf_wifi_standard(a.phy, a.freqKHz);
    { WB w(std, 40); if (s) w.s(s); }
    field(F, 2, L"Standard", std);
    {   WB w(band, 48);
        const wchar_t* bn = nf_band_name(nf_band(a.freqKHz));
        if (bn) { w.s(bn).s(L", channel ").u((u64)(a.channel ? a.channel : nf_channel(a.freqKHz))); }
        else if (a.channel) w.s(L"Channel ").u((u64)a.channel); }
    field(F, 2, L"Band", band);
    { WB w(ch, 16); if (a.freqKHz) w.th(a.freqKHz / 1000).s(L" MHz"); }
    field(F, 2, L"Frequency", ch);
    int risk = a.auth ? nf_wifi_risk(a.auth, a.cipher) : -1;
    {   WB w(sec, 64); const wchar_t* au = nf_auth(a.auth); const wchar_t* ci = nf_cipher(a.cipher);
        if (au) { w.s(au); if (ci && a.cipher) w.s(L", ").s(ci); if (a.oneX) w.s(L", 802.1X"); } }
    field(F, 2, L"Security", sec, risk == 0 ? V_DOT_GOOD : risk == 1 ? V_DOT_WARN : risk == 2 ? V_DOT_BAD : 0);
    {   WB w(rate, 64);
        if (a.rxKbps || a.txKbps) { nf_speed(w, (u64)a.rxKbps * 1000); w.s(L" receive, "); nf_speed(w, (u64)a.txKbps * 1000); w.s(L" send"); } }
    field(F, 2, L"Radio rate", rate);
    { WB w(bss, 40); if (a.bssidOk) nf_mac(a.bssid, 6, bss, 40); }
    field(F, 2, L"Access point (BSSID)", bss);
    fields_end(F);
    if (risk >= 1) {
        L.left += S(14); L.right -= S(14);
        notice(L, risk == 2 ? 3 : 0, risk == 2 ? L"This network has no password and no encryption: anyone nearby can read what isn't otherwise encrypted, such as plain HTTP pages."
                                               : L"This network uses old Wi-Fi security that can be broken. If you run the router, switch it to WPA2 or WPA3 with AES.");
        L.left -= S(14); L.right += S(14); L.y -= S(4);
    }
    wifi_location_note(L);
    card_end(L, top);
}

// A card whose body folds away behind its title: "Show details" / "Hide" sits at the right of the title bar. Returns true when open.
// When closed the card is already finished, so the caller just returns.
static bool fold_card(Layout& L, int top, int idx, bool tipIcon) {
    bool open = G.fold[idx] != 0;
    const wchar_t* fl = open ? L"Hide" : L"Show details"; int fw = text_w(fl, F_SMALL);
    int rx = L.right - S(14) - (tipIcon && open ? S(30) : 0);
    text(fl, R(rx - fw - S(4), top + S(10), rx, top + S(30)), F_SMALL, hovered(H_FOLD, idx) ? C_INK : C_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    add_hit(R(L.left, top, L.right, top + S(38)), H_FOLD, idx, true);
    if (!open) { L.y = top + S(26); card_end(L, top); }
    return open;
}

static void network_addresses_card(Layout& L, const NetAdapter& a) {
    int top; card_begin(L, L"Addresses", top);
    if (!fold_card(L, top, 0, false)) return;
    Fields F; fields_begin(F, L, 6);
    const NetIp* v4 = nic_v4(a);
    wchar_t ip4[64], mask[24], gw[100], dh[80], dns[200];
    { WB w(ip4, 64); if (v4) { w.s(v4->addr).c('/').u((u64)v4->prefix); if (v4->kind == NK_V4_AUTO) w.s(L" (automatic)"); } }
    field(F, 2, L"IPv4 address", ip4, v4 && v4->kind == NK_V4_AUTO ? V_DOT_WARN : 0);
    { WB w(mask, 24); if (v4) nf_mask(v4->prefix, mask, 24); }
    field(F, 2, L"Subnet mask", mask);
    { WB w(gw, 100); for (int i = 0; i < a.gwN; i++) { if (i) w.s(L", "); w.s(a.gw[i]); } if (!a.gwN) w.s(L"None"); }
    field(F, 2, L"Default gateway", gw);
    {   WB w(dh, 80);
        if (!a.ipv4On) w.s(L"IPv4 is off");
        else if (a.dhcp) { w.s(L"On"); if (a.dhcpServer[0]) w.s(L", server ").s(a.dhcpServer); }
        else w.s(L"Off, set manually"); }
    field(F, 2, L"Automatic IPv4 (DHCP)", dh);
    { WB w(dns, 200); for (int i = 0; i < a.dnsN; i++) { if (i) w.s(L", "); w.s(a.dns[i]); } if (!a.dnsN) w.s(L"None"); }
    field(F, 4, L"DNS servers", dns);
    field(F, 2, L"DNS suffix", a.dnsSuffix[0] ? a.dnsSuffix : L"None");
    field(F, 2, L"IPv4", a.ipv4On ? L"On" : L"Off");
    field(F, 2, L"IPv6", a.ipv6On ? L"On" : L"Off");
    fields_end(F);
    if (v4 && v4->kind == NK_V4_AUTO) {
        L.left += S(14); L.right -= S(14);
        notice(L, 0, L"This adapter gave itself a 169.254 address because no DHCP server answered. It can only reach other devices on the same cable or Wi-Fi, not the internet.");
        L.left -= S(14); L.right += S(14);
    }
    if (a.ipN) {
        L.y += S(8);   // the same breathing room as between field rows
        Layout T0 = L; L.left += S(14); L.right -= S(14);
        static const int pct[5] = {38, 21, 8, 19, 14};
        static const bool right[5] = {false, false, true, false, true};
        Table T; table_begin(T, L, 5, pct, right);
        const wchar_t* hdr[5] = {L"Address", L"Kind", L"Prefix", L"Came from", L"Valid for"};
        table_row(T, hdr, 1);
        for (int i = 0; i < a.ipN; i++) {
            const NetIp& p = a.ip[i];
            wchar_t c2[8], c4[24];
            { WB w(c2, 8); w.c('/').u((u64)p.prefix); }
            { WB w(c4, 24); nf_lifetime(w, p.validSec); }
            const wchar_t* kind = nf_ip_kind_name(p.kind);
            if (p.dad == 3) kind = L"IPv6, retired (deprecated)";
            else if (p.dad == 1 || p.dad == 2) kind = p.v6 ? L"IPv6, not usable yet" : L"IPv4, not usable yet";
            const wchar_t* cells[5] = {p.addr, kind, c2, nf_origin(p.origin, p.suffix), c4};
            bool mu[5] = {false, p.kind == NK_V6_LINK, false, false, false};
            table_row(T, cells, 0, mu);
        }
        table_end(T);
        L.left = T0.left; L.right = T0.right; L.y -= S(14);
    }
    card_end(L, top);
}

static void network_chart(Layout& L, const NetAdapter& a) {
    int x0 = L.left + S(14), x1 = L.right - S(14);
    RECT c = R(x0, L.y, x1, L.y + S(160));
    fill(c, C_FIELD); frame(c, C_LINE);
    RECT pr = R(c.left + S(82), c.top + S(30), c.right - S(14), c.bottom - S(12));
    double mx = 0;
    for (int i = 0; i < a.histN; i++) { if (a.histR[i] > mx) mx = a.histR[i]; if (a.histT[i] > mx) mx = a.histT[i]; }
    double topV = nice_ceil(mx * 8 > 1e5 ? mx * 8 : 1e5);   // in bits per second, at least 100 Kbps
    auto yOf = [&](double Bps) { return pr.bottom - (int)(Bps * 8 / topV * (pr.bottom - pr.top) + 0.5); };
    auto xOf = [&](int i) { return pr.right - (int)((double)(a.histN - 1 - i) / (NH_HIST - 1) * (pr.right - pr.left) + 0.5); };
    for (int g = 0; g <= 2; g++) {
        int y = pr.bottom - (int)((pr.bottom - pr.top) * g / 2.0 + 0.5);
        hline(pr.left, pr.right, y, C_LINESOFT);
        wchar_t b[24]; WB w(b, 24); net_axis(w, topV * g / 2);
        text(b, R(c.left, y - S(9), pr.left - S(8), y + S(9)), F_SMALL, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }
    text(L"Last minute", R(pr.left, c.top + S(6), pr.left + S(200), c.top + S(24)), F_SMALL, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
    struct { const wchar_t* name; COLORREF col; } k[2] = {{L"Download", C_SIGNAL}, {L"Upload", C_ORANGE}};
    int lx = pr.right;
    for (int s = 1; s >= 0; s--) {
        int tw = text_w(k[s].name, F_SMALL);
        lx -= tw; text(k[s].name, R(lx, c.top + S(6), lx + tw + S(2), c.top + S(24)), F_SMALL, C_INK, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        lx -= S(14); fill(R(lx, c.top + S(11), lx + S(8), c.top + S(19)), k[s].col);
        lx -= S(16);
    }
    L.y = c.bottom;
    if (a.histN < 2) {
        text(a.oper == OPER_UP ? L"Collecting\x2026" : L"Not connected", pr, F_SMALL, C_MUTED, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        return;
    }
    static POINT poly[NH_HIST + 2];
    for (int s = 0; s < 2; s++) {
        const float* v = s == 0 ? a.histR : a.histT;
        int n = 0;
        for (int i = 0; i < a.histN; i++) poly[n++] = {xOf(i), yOf(v[i])};
        poly[n] = {poly[n - 1].x, pr.bottom}; poly[n + 1] = {poly[0].x, pr.bottom};
        HGDIOBJ ob = SelectObject(U.dc, GetStockObject(DC_BRUSH)), op = SelectObject(U.dc, GetStockObject(NULL_PEN));
        SetDCBrushColor(U.dc, mix(C_FIELD, k[s].col, 0.16)); Polygon(U.dc, poly, n + 2);
        SelectObject(U.dc, ob); SelectObject(U.dc, op);
    }
    for (int s = 0; s < 2; s++) {
        const float* v = s == 0 ? a.histR : a.histT;
        int n = 0;
        for (int i = 0; i < a.histN; i++) poly[n++] = {xOf(i), yOf(v[i])};
        HPEN pen = pen_get(PS_SOLID, imax(2, S(2)), k[s].col); HGDIOBJ o = SelectObject(U.dc, pen);
        Polyline(U.dc, poly, n);
        SelectObject(U.dc, o);
    }
}

static void network_traffic_card(Layout& L, const NetAdapter& a) {
    int top; card_begin(L, L"Traffic", top);
    network_chart(L, a);
    L.y += S(12);
    Fields F; fields_begin(F, L, 6);
    wchar_t r1[24], r2[24], p1[48], p2[48], e1[48], e2[48], d1[24], pg[120];
    { WB w(r1, 24); sp_fmt_size(w, a.inOctets, false); }
    { WB w(r2, 24); sp_fmt_size(w, a.outOctets, false); }
    field(F, 2, L"Received since it started", r1); field(F, 2, L"Sent since it started", r2);
    { WB w(d1, 24); w.th(a.inUnknown); }
    field(F, 2, L"Unknown protocols", d1);
    { WB w(p1, 48); w.th(a.inUcast + a.inNUcast).s(L" (").th(a.inNUcast).s(L" broadcast)"); }
    { WB w(p2, 48); w.th(a.outUcast + a.outNUcast); }
    field(F, 2, L"Packets received", p1); field(F, 2, L"Packets sent", p2);
    u64 errs = a.inErrors + a.outErrors;
    { WB w(e1, 48); w.th(a.inErrors).s(L" received, ").th(a.outErrors).s(L" sent"); }
    field(F, 2, L"Errors", e1, errs ? V_DOT_WARN : V_DOT_GOOD);
    { WB w(e2, 48); w.th(a.inDiscards).s(L" received, ").th(a.outDiscards).s(L" sent"); }
    field(F, 3, L"Discarded packets", e2);
    {   WB w(pg, 120);
        NfPing ps = nf_ping_stats(a.pingHist, a.pingHistN);
        if (a.pingTried && ps.got) {
            w.s(L"Average ").u((u64)ps.avg).s(L" ms, ").u((u64)ps.lo).s(L" to ").u((u64)ps.hi).s(L" ms, jitter ").u((u64)ps.jitter).s(L" ms; ")
             .u((u64)ps.lost).s(L" of ").u((u64)(ps.got + ps.lost)).s(L" lost");
        } else if (a.pingTried) w.s(L"No replies (some routers ignore pings)");
        else if (a.oper == OPER_UP && !a.gw4Ok) w.s(L"No IPv4 gateway to ask");
    }
    field(F, 3, L"Round trip to the router", pg);
    fields_end(F);
    if (errs && (a.inUcast + a.outUcast) && errs * 1000 > a.inUcast + a.outUcast) {
        L.left += S(14); L.right -= S(14);
        notice(L, 0, a.wifi ? L"More than one packet in a thousand had errors. On Wi-Fi this usually means interference or a weak signal; moving closer to the router or switching band can help."
                            : L"More than one packet in a thousand had errors. On a cable this usually points at a damaged cable, a loose plug or a bad port.");
        L.left -= S(14); L.right += S(14); L.y -= S(4);
    }
    L.left += S(14); L.right -= S(14);
    para(L, L"Counters run from when the adapter last started. The round trip is a small ping to your router every few seconds while this tab is open.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14); L.y -= S(8);
    card_end(L, top);
}

static void network_driver_card(Layout& L, const NetAdapter& a) {
    if (!a.drvTried) return;
    int top; card_begin(L, L"Hardware and driver", top);
    if (!fold_card(L, top, 1, false)) return;
    if (!a.drvOk) {
        L.left += S(14); L.right -= S(14);
        para(L, L"Windows doesn't list a driver for this adapter where apps can read it.", C_MUTED);
        L.left -= S(14); L.right += S(14); L.y -= S(4);
        card_end(L, top); return;
    }
    Fields F; fields_begin(F, L, 6);
    wchar_t ids[16], mk[48];
    bool idOk = nf_hw_ids(a.deviceId, ids, 16);
    { WB w(mk, 48); if (idOk) { const wchar_t* v = nf_vendor(nf_hex16(ids)); if (v) w.s(v); } }
    field(F, 4, L"Device", a.drvDesc[0] ? a.drvDesc : a.desc);
    field(F, 2, L"Driver from", a.drvProvider);
    if (a.hardware || idOk) {
        const wchar_t* bus = nf_bus(a.deviceId);
        field(F, 2, L"Chip maker", mk);
        field(F, 2, L"Connected through", bus ? bus : L"");
        field(F, 2, L"Hardware ID", idOk ? ids : L"");
    }
    field(F, 2, L"Driver version", a.drvVersion);
    field(F, 2, L"Driver date", a.drvDate);
    if (!a.hardware && !idOk) field(F, 2, L"Kind", L"Software adapter");
    field(F, 6, L"Device ID", a.deviceId);
    fields_end(F);
    card_end(L, top);
}

static void network_advanced_card(Layout& L, const NetAdapter& a) {
    if (!a.advN) return;
    int top; card_begin(L, L"Advanced driver settings", top);
    if (!fold_card(L, top, 2, true)) return;
    Layout T0 = L; L.left += S(14); L.right -= S(14);
    static const int pct[4] = {31, 19, 31, 19};
    static const bool right[4] = {false, false, false, false};
    Table T; table_begin(T, L, 4, pct, right);
    const wchar_t* hdr[4] = {L"Setting", L"Value", L"Setting", L"Value"};
    table_row(T, hdr, 1);
    int half = (a.advN + 1) / 2;
    for (int i = 0; i < half; i++) {
        const NetAdv& l = a.adv[i];
        const NetAdv* r = i + half < a.advN ? &a.adv[i + half] : 0;
        const wchar_t* cells[4] = {l.name, l.value, r ? r->name : L"", r ? r->value : L""};
        bool mu[4] = {false, false, false, false};
        table_row(T, cells, 0, mu);
    }
    table_end(T);
    L.y -= S(4);
    para(L, L"As the driver lists them in Device Manager (Properties, Advanced). OSOVR only reads them.", C_MUTED, F_SMALL);
    L.left = T0.left; L.right = T0.right; L.y -= S(8);
    card_end(L, top);
}

static void tab_network(Layout& L) {
    const NetInfo& N = G.net;
    wchar_t sub[200]; WB s(sub, 200);
    int up = 0, hw = 0; const NetAdapter* inet = 0;
    for (int i = 0; i < N.n; i++) { if (N.a[i].oper == OPER_UP) up++; if (N.a[i].hardware) hw++; if (!inet && N.a[i].oper == OPER_UP && N.a[i].nlmOk && nf_internet(N.a[i].connectivity)) inet = &N.a[i]; }
    if (N.seq && N.n) {
        s.u((u64)N.n + N.hidden).s(N.n + N.hidden == 1 ? L" adapter" : L" adapters");
        if (hw != N.n) s.s(L" (").u((u64)hw).s(L" physical)");
        s.s(L", ").u((u64)up).s(L" connected.");
        if (inet) s.s(L" Internet through ").s(inet->alias).c('.');
    }
    heading(L, L"Network", sub);
    if (N.state == NS_FAILED) { notice(L, 0, L"Windows didn't hand over its list of network adapters."); return; }
    if (N.seq == 0) { notice(L, 1, L"Reading your network adapters\x2026"); return; }
    if (!N.n) { notice(L, 1, L"Windows doesn't report any network adapters."); return; }
    const NetAdapter* a = nic_selected();
    network_list(L, a);
    if (!a) return;
    network_overview(L, *a);
    network_wifi_card(L, *a);
    network_connection_card(L, *a);
    network_addresses_card(L, *a);
    network_traffic_card(L, *a);
    network_driver_card(L, *a);
    network_advanced_card(L, *a);
}

static void tab_os(Layout& L) {
    OsInfo& o = G.os;
    wchar_t sub[80]; { WB w(sub, 80); if (o.displayVersion[0]) w.s(L"Version ").s(o.displayVersion).s(L", "); w.s(L"build ").s(o.build); }
    heading(L, o.product[0] ? o.product : L"Windows", sub);
    int top; card_begin(L, L"System", top);
    Fields F; fields_begin(F, L, 6);
    wchar_t up[64]; os_uptime_text(up, 64);
    field(F, 2, L"Edition", o.edition); field(F, 2, L"Version", o.displayVersion); field(F, 2, L"Build", o.build);
    field(F, 2, L"Architecture", o.arch); field(F, 2, L"Installed", o.installed); field(F, 2, L"Up for", up);
    field(F, 2, L"Computer name", o.computer); field(F, 2, L"Power plan", o.powerPlan);
    field(F, 2, L"This app runs as", o.elevated ? L"Administrator" : L"Standard user");
    fields_end(F); card_end(L, top);
    card_begin(L, L"Security", top);
    fields_begin(F, L, 6);
    field(F, 2, L"Secure Boot", onoff(o.secureBoot), dot(o.secureBoot));
    field(F, 2, L"TPM", o.tpm == 20 ? L"2.0" : o.tpm == 12 ? L"1.2" : o.tpm == 0 ? L"Not found" : L"Couldn't check", o.tpm == 20 ? V_DOT_GOOD : o.tpm < 0 ? V_DOT_OFF : V_DOT_WARN);
    field(F, 2, L"Memory integrity (HVCI)", onoff(o.hvci), dot(o.hvci));
    field(F, 3, L"Vulnerable driver blocklist", onoff(o.driverBlocklist), dot(o.driverBlocklist));
    field(F, 3, L"Hardware access mode", G.driverMode == 2 ? (G.os.pawnio ? L"Full, PawnIO installed" : L"Full, PawnIO not installed") : L"Driver free mode", G.driverMode == 2 ? (G.os.pawnio ? V_DOT_GOOD : V_DOT_OFF) : V_DOT_WARN);
    fields_end(F);
    if (G.cpu.isIntel && o.hvci == 1) {
        L.left += S(14); L.right -= S(14);
        para(L, L"With memory integrity on, Intel blocks CPU overclocking from Windows. The CPU tuning in this app goes through Windows' power settings, which still work.", C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
    }
    card_end(L, top);
}

static bool wcontains_ci(const wchar_t* hay, const wchar_t* needle);
static void tab_sensors(Layout& L) {
    heading(L, L"All sensors", L"Lowest and highest values are tracked while this tab is open. Readings this PC doesn't offer say why.");
    // the filter box (the same look as the chat box) and a count of what it leaves
    int bw = S(300); RECT nb = R(L.left, L.y, L.left + bw, L.y + S(34));
    fill_alpha_round(nb, S(8), C_DESK, 120); rrect_edge(nb, S(8), G.senFocus ? C_SIGNAL : hovered(H_SEN_FILTER, 0) ? C_MUTED : C_EDGE);
    RECT tr = R(nb.left + S(12), nb.top, nb.right - S(10), nb.bottom);
    if (G.senQN) text(G.senQ, tr, F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    else text(L"Filter sensors", tr, F_BODY, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (G.senFocus && ((GetTickCount64() / 530) & 1) == 0) { int cx = imin(nb.right - S(10), nb.left + S(12) + (G.senQN ? text_w(G.senQ, F_BODY) : 0) + 1); fill(R(cx, nb.top + S(8), cx + 1, nb.bottom - S(8)), C_INK); }
    add_hit(nb, H_SEN_FILTER, 0, true);
    U.fxSpin = U.fxSpin || G.senFocus;
    if (G.senQN) button(nb.right + S(8), L.y + S(2), L"Clear", H_SEN_FILTER, 1, false, true, true);
    L.y += S(46);
    static const int pct[4] = {46, 18, 18, 18};
    static const bool right[4] = {false, true, true, true};
    Table T; table_begin(T, L, 4, pct, right);
    const wchar_t* hdr[4] = {L"Sensor", L"Current", L"Lowest", L"Highest"};
    table_row(T, hdr, 1);
    bool filt = G.senQN > 0; int shown = 0, gi = -1;
    const wchar_t* lastGroup = 0; bool folded = false;
    for (int k = 0; k < G.rowN; k++) {
        SensorRow& r = G.rows[k];
        if (r.group != lastGroup) {
            lastGroup = r.group; gi++;
            folded = !filt && gi < 32 && ((G.senFold >> gi) & 1);
            bool any = !filt || wcontains_ci(r.group, G.senQ);
            for (int j = k; !any && j < G.rowN && G.rows[j].group == r.group; j++) any = wcontains_ci(G.rows[j].name, G.senQ);
            if (any) {
                int n = 0; for (int j = k; j < G.rowN && G.rows[j].group == r.group; j++) n++;
                RECT hr = R(L.left, L.y, L.right, L.y + S(31));
                const wchar_t* g[1] = {r.group}; table_row(T, g, 2);
                if (!filt) {
                    wchar_t t[24]; WB w(t, 24); if (folded) w.s(L"Show ").u((u64)n); else w.s(L"Hide");
                    text(t, R(hr.left + S(10), hr.top, hr.right - S(12), hr.bottom), F_SMALL, hovered(H_SEN_GROUP, gi) ? C_INK : C_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
                    add_hit(hr, H_SEN_GROUP, gi, true);
                }
            }
        }
        if (folded) continue;
        if (filt && !wcontains_ci(r.name, G.senQ) && !wcontains_ci(r.group, G.senQ)) continue;
        shown++;
        wchar_t nm[64], cur[32], lo[32], hi[32];
        { WB w(nm, 64); w.s(r.name); if (r.unit[0]) w.s(L", ").s(r.unit); }
        bool muted[4] = {false, r.state != 0, false, false};
        if (r.state == 1) { wcopy(cur, 32, drv_short()); lo[0] = hi[0] = 0; }
        else if (r.state == 3) { wcopy(cur, 32, L"Not available"); lo[0] = hi[0] = 0; }
        else if (r.state == 4) { wcopy(cur, 32, L"Needs administrator"); lo[0] = hi[0] = 0; }
        else if (r.state == 2) { wcopy(cur, 32, L"No data"); lo[0] = hi[0] = 0; }
        else {
            { WB w(cur, 32); w.f(r.v, r.dec, true); }
            { WB w(lo, 32); if (G.rseen[k]) w.f(G.rmin[k], r.dec, true); }
            { WB w(hi, 32); if (G.rseen[k]) w.f(G.rmax[k], r.dec, true); }
        }
        const wchar_t* cells[4] = {nm, cur, lo, hi};
        table_row(T, cells, 0, muted, C_INK, r.state != 0 ? 1 : -1);
    }
    table_end(T);
    if (filt && !shown) { notice(L, 1, L"No sensor matches that. Try part of a name, like fan or temp."); }
    button(L.left, L.y, L"Reset lowest and highest", H_RESET_MINMAX, 0, false, true);
    L.y += S(48);
}

// ---- fan curve chart ----
static void chart_plot(const RECT& c, int& pl, int& pt, int& pr, int& pb) { pl = c.left + S(48); pr = c.right - S(18); pt = c.top + S(16); pb = c.bottom - S(30); }
static int cx_of(int t, int pl, int pr) { return pl + (pr - pl) * (t - 20) / 80; }
static int cy_of(int p, int pt, int pb) { return pb - (pb - pt) * p / 100; }

static void draw_chart(Layout& L, int gi) {
    FanSettings& s = G.fanDraft[gi]; GpuInfo& g = G.gpu[gi];
    int minP = g.fanMin ? (int)g.fanMin : 30;
    RECT c = R(L.left + S(14), L.y, L.right - S(14), L.y + S(300));
    G.chart = c;
    fill(c, C_FIELD); frame(c, C_LINE);
    int pl, pt, pr, pb; chart_plot(c, pl, pt, pr, pb);
    // area under the curve first, so the bands and grid read on top of it
    POINT poly[CURVE_PTS + 4]; int n = 0;
    poly[n++] = {pl, pb}; poly[n++] = {pl, cy_of(s.curve.p[0], pt, pb)};
    for (int i = 0; i < CURVE_PTS; i++) poly[n++] = {cx_of(s.curve.t[i], pl, pr), cy_of(s.curve.p[i], pt, pb)};
    poly[n++] = {pr, cy_of(s.curve.p[CURVE_PTS - 1], pt, pb)}; poly[n++] = {pr, pb};
    {
        HGDIOBJ ob = SelectObject(U.dc, GetStockObject(DC_BRUSH)), op = SelectObject(U.dc, GetStockObject(NULL_PEN));
        SetDCBrushColor(U.dc, mix(C_FIELD, C_SIGNAL, 0.16)); Polygon(U.dc, poly, n);
        SelectObject(U.dc, ob); SelectObject(U.dc, op);
    }
    fill_alpha(R(pl, cy_of(minP, pt, pb), pr, pb), RGB(0,0,0), 90);          // below the card's minimum
    int cx = cx_of(G.critC, pl, pr);
    fill_alpha(R(cx, pt, pr, pb), C_BAD, 46);                                // full-speed zone
    for (int t = 20; t <= 100; t += 10) fill_alpha(R(cx_of(t, pl, pr), pt, cx_of(t, pl, pr) + 1, pb), RGB(255,255,255), t % 20 ? 10 : 22);
    for (int p = 0; p <= 100; p += 10) fill_alpha(R(pl, cy_of(p, pt, pb), pr, cy_of(p, pt, pb) + 1), RGB(255,255,255), p % 20 ? 10 : 22);
    for (int t = 20; t <= 100; t += 20) {
        wchar_t b[16]; WB w(b, 16); w.u((u64)t); if (t == 100) w.s(L" \x00B0" L"C");
        int x = cx_of(t, pl, pr);
        RECT lr = t == 100 ? R(x - S(60), pb + S(6), x + S(4), pb + S(24)) : R(x - S(30), pb + S(6), x + S(30), pb + S(24));
        text(b, lr, F_SMALL, C_MUTED, (t == 100 ? DT_RIGHT : DT_CENTER) | DT_SINGLELINE);
    }
    for (int p = 0; p <= 100; p += 20) { wchar_t b[8]; WB w(b, 8); w.u((u64)p).c('%'); int y = cy_of(p, pt, pb); text(b, R(c.left, y - S(9), pl - S(8), y + S(9)), F_SMALL, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER); }
    { wchar_t b[48]; WB w(b, 48); w.s(L"Card minimum, ").u((u64)minP).c('%'); int y = cy_of(minP / 2, pt, pb); text(b, R(pl + S(8), y - S(9), pr, y + S(9)), F_SMALL, C_MUTED); }
    text(L"Full speed", R(cx, pt + (pb - pt) / 2 - S(9), pr, pt + (pb - pt) / 2 + S(9)), F_SMALLB, C_BAD, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    {
        HPEN pen = pen_get(PS_SOLID, imax(2, S(2.5)), C_SIGNAL); HGDIOBJ o = SelectObject(U.dc, pen);
        Polyline(U.dc, poly + 1, n - 2);
        SelectObject(U.dc, o);
    }
    // current temperature marker
    GpuLive& l = G.gl[gi];
    if (l.ok && l.tempC >= 20) {
        int x = cx_of(iclamp((int)l.tempC, 20, 100), pl, pr);
        line(x, pt, x, pb, C_AMBER, 1, true);
        int y = cy_of(iround(curve_eval(s.curve, l.tempC)), pt, pb);
        circle(x, y, S(5), C_AMBER, C_FIELD, S(2));
        wchar_t b[32]; WB w(b, 32); w.s(L"Now ").u(l.tempC).s(L" \x00B0" L"C");
        bool flip = x > pr - S(120);
        text(b, R(flip ? x - S(130) : x + S(6), pb - S(24), flip ? x - S(6) : x + S(130), pb - S(6)), F_SMALLB, C_AMBER, (flip ? DT_RIGHT : DT_LEFT) | DT_SINGLELINE | DT_VCENTER);
    }
    for (int i = 0; i < CURVE_PTS; i++) {
        int x = cx_of(s.curve.t[i], pl, pr), y = cy_of(s.curve.p[i], pt, pb);
        bool sel = G.fanPt == i, hv = hovered(H_FAN_PT, i);
        circle(x, y, S(7), (sel || hv) ? RGB(62, 66, 78) : C_FIELD, sel ? C_INK : C_SIGNAL, imax(2, S(2.5)));
        add_hit(R(x - S(11), y - S(11), x + S(11), y + S(11)), H_FAN_PT, i, true, true);
        if (sel || (G.dragId == H_FAN_PT && G.dragArg == i)) {
            wchar_t b[32]; WB w(b, 32); w.u((u64)s.curve.t[i]).s(L" \x00B0" L"C, ").u((u64)s.curve.p[i]).c('%');
            bool flip = x > pr - S(140);
            int tw = text_w(b, F_SMALLB) + S(12), lx = flip ? x - S(12) - tw : x + S(12);
            RECT lb = R(lx, y - S(32), lx + tw, y - S(10));
            fill_alpha_round(lb, S(5), C_DESK, 235); rrect_edge(lb, S(5), C_LINE);   // a small tag, so the reading stays clear of the lines behind it
            text(b, lb, F_SMALLB, C_INK, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        }
    }
    L.y = c.bottom + S(8);
    text(L"Drag a point, or click it and use the arrow keys (Shift moves 5). Past the full-speed line the fans always run at 100%.",
         R(L.left + S(14), L.y, L.right - S(14), L.y + S(18)), F_SMALL, C_MUTED);
    L.y += S(28);
}

// ---- Laptop firmware controls: the maker's cooling / performance modes, Auto mode on game launch, Desk mode.
static bool lap_page_hidden(int pg) { return pg == T_LAPTOP && !G.lapOn; }
static const wchar_t* lap_no_modes_text(int vendor, int state) {
    if (state == LAPS_STARTING) return L"Reading the laptop's firmware\x2026";
    if (state == LAPS_DENIED) return L"Windows refused to let this app read the laptop's firmware. Restart as administrator (status bar) and try again.";
    if (state == LAPS_UNSUPPORTED) {
        if (vendor == LAPV_MSI) return L"MSI laptops keep their performance and fan modes in the embedded controller. OSOVR can only reach it through the MSI controller card below, not through this card.";
        if (vendor == LAPV_HP) return L"HP's Omen and Victus modes go through an HP BIOS interface that OSOVR doesn't call yet, so nothing here is switched on this laptop.";
        return L"This laptop's maker isn't one OSOVR has a firmware interface for.";
    }
    if (vendor == LAPV_DELL) return L"This Dell's firmware didn't list thermal modes (they come from the AWCC interface on Dell G-series and Alienware laptops).";
    if (vendor == LAPV_ASUS) return L"This ASUS laptop's firmware didn't answer the performance mode request.";
    if (vendor == LAPV_LENOVO) return L"This Lenovo laptop's firmware didn't answer the smart fan mode request (Legion, LOQ and IdeaPad Gaming models do).";
    return L"The laptop's firmware didn't answer.";
}
static const wchar_t* lap_no_charge_text(int vendor, bool fixedNote) {
    (void)fixedNote;
    if (vendor == LAPV_DELL) return L"Dell keeps its charge limit in the BIOS (Battery > Primary Battery Charge Configuration) and in Dell Power Manager. OSOVR can't set it without Dell's own provider, so set it there.";
    if (vendor == LAPV_ASUS) return L"This ASUS laptop's firmware didn't answer the charge limit request.";
    if (vendor == LAPV_LENOVO) return L"This Lenovo laptop's BIOS didn't list Conservation Mode, so there is no switch to offer.";
    if (vendor == LAPV_MSI) return L"MSI's battery charge threshold sits in the embedded controller. OSOVR does not write the charge limit.";
    return L"This laptop's maker has no charge limit OSOVR can reach.";
}
static void laptop_card(Layout& L, bool full) {
    if (!G.lapOn) return;
    LapView v; lap_view(v);
    if (!full && !(v.state == LAPS_OK && v.modeN)) return;   // on the tuning pages only when there is a mode to switch
    int top; wchar_t title[64]; { WB w(title, 64); const wchar_t* mk = lap_vendor_name(v.vendor); if (mk[0]) w.s(mk).c(' '); w.s(L"laptop mode"); }
    card_begin(L, title, top);
    L.left += S(14); L.right -= S(14);
    para(L, L"The cooling and power modes built into the laptop's firmware, switched directly. The maker's own app doesn't have to be installed or running. The laptop keeps the mode until you or that app change it.", C_MUTED, F_SMALL);
    if (v.state != LAPS_OK || !v.modeN) para(L, lap_no_modes_text(v.vendor, v.state), C_MUTED, F_SMALL);
    else {
        const wchar_t* items[LAP_MODES]; for (int i = 0; i < v.modeN; i++) items[i] = v.mode[i].name;
        segmented(L.left, L.y, items, v.modeN, v.cur, H_LAP_MODE, !v.busy);
        L.y += S(46);
        if (v.busy) para(L, L"Switching\x2026", C_MUTED, F_SMALL);
        else if (G.lapAsked && v.lastErr == 0) { wchar_t m[80]; WB w(m, 80); const wchar_t* cn = v.cur >= 0 ? v.mode[v.cur].name : L"the chosen"; w.s(L"Now in ").s(cn); if (!wfind_ci(cn, L"mode")) w.s(L" mode"); w.c('.'); notice(L, 2, m); }
        else if (G.lapAsked && v.lastErr > 0) notice(L, 0, G.os.elevated ? L"The laptop didn't accept that mode." : L"The laptop didn't accept that mode. Changing it may need administrator rights (Restart as administrator in the status bar).");
    }
    if (full && v.state == LAPS_OK && v.modeN) {
        static const wchar_t* const offOn[2] = {L"Off", L"On"};
        int ti = lap_find_flag(v.mode, v.modeN, true), qi = lap_find_flag(v.mode, v.modeN, false);
        hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
        text(L"Auto mode on game launch", R(L.left, L.y, L.left + S(260), L.y + S(34)), F_BODY, C_INK);
        segmented(L.left + S(270), L.y + S(2), offOn, 2, v.autoOn ? 1 : 0, H_LAP_AUTO, ti >= 0);
        L.y += S(38);
        wchar_t t[360]; WB w(t, 360);
        w.s(L"When a game goes full screen or borderless, switch to ").s(ti >= 0 ? v.mode[ti].name : L"the top mode");
        w.s(L" within about a second. About a second and a half after you leave it (Alt-Tab, or the game closes), go back to ").s(qi >= 0 ? v.mode[qi].name : L"the quiet mode");
        w.s(L". Browsers, video players and meeting apps don't count, and a mode you pick by hand during a game is left alone.");
        para(L, t, C_MUTED, F_SMALL);
        if (v.autoOn && v.autoEngaged) para(L, L"A game is in front right now, so the top mode is on.", C_INK, F_SMALL);
    }
    if (full) {
        hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
        if (v.chargeOk) {
            static const wchar_t* const offOn[2] = {L"Off", L"On"};
            wchar_t lab[64]; { WB w(lab, 64); if (v.chargeFixed) w.s(L"Desk mode: limit the charge"); else w.s(L"Desk mode: cap the charge at ").u((u64)LAP_CAP_DEFAULT).c('%'); }
            text(lab, R(L.left, L.y, L.left + S(260), L.y + S(34)), F_BODY, C_INK);
            bool capped = v.charge >= 0 && v.charge < 100;
            segmented(L.left + S(270), L.y + S(2), offOn, 2, capped ? 1 : 0, H_LAP_DESK, !v.busy && v.charge >= 0);
            L.y += S(38);
            wchar_t t[320]; WB w(t, 320);
            if (v.chargeFixed) w.s(L"For a laptop that stays plugged in. Lenovo's Conservation Mode stops the battery at the level the firmware sets (it doesn't say what it is), which keeps a battery that is never used from swelling or wearing out early.");
            else w.s(L"For a laptop that stays plugged in. The battery stops charging at ").u((u64)LAP_CAP_DEFAULT).s(L"%, which keeps a battery that is never used from swelling or wearing out early. Turn it off before a trip.");
            if (capped && !v.chargeFixed) w.s(L" The limit is on now (").u((u64)v.charge).s(L"%).");
            para(L, t, C_MUTED, F_SMALL);
        } else {
            text(L"Desk mode: cap the charge at 80%", R(L.left, L.y, L.right, L.y + S(30)), F_BODY, C_INK); L.y += S(30);
            para(L, v.state == LAPS_STARTING ? L"Reading the laptop's firmware\x2026" : lap_no_charge_text(v.vendor, false), C_MUTED, F_SMALL);
        }
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
// ---- MSI embedded controller readout (read only). Registers are shown raw so the real layout can be checked.
static bool clip_set(const wchar_t* t);
static struct MsiUi { bool asked; int rc; MsiEc e; wchar_t why[240]; } g_msi;
static void msi_read() { g_msi.asked = true; g_msi.why[0] = 0; g_msi.rc = full_msi_ec_read(g_msi.e, g_msi.why, 240); }
static struct { bool asked; int rc; MsiEc e; wchar_t why[240]; } g_msiCv;
static wchar_t g_msiWhy[240]; static int g_msiWr;   // g_msiWr: 0 nothing, 1 done, 2 failed
static bool g_msiDetails;   // Laptop > MSI controller: the technical readout is open
static void msi_orig_store();
static void msi_write(int kind, int v) {   // kind 0 shift mode, 1 cooler boost, 2 fan mode
    msi_orig_store();   // every MSI write keeps what the controller held (fan mode, curve, shift mode, Cooler Boost) for the guardian
    int rc = kind == 0 ? full_msi_set_shift(v, g_msiWhy, 240) : kind == 1 ? full_msi_set_boost(v, g_msiWhy, 240) : full_msi_set_fanmode(v, g_msiWhy, 240);
    g_msiWr = rc == 0 ? 1 : 2;
    wchar_t keep[240]; wcopy(keep, 240, g_msiWhy);
    msi_read();                                    // show what the controller says now
    wcopy(g_msiWhy, 240, keep);
}
// The fan curve editor: the speeds of the five middle points of each curve can be dragged up and down. Temperatures and the
// first and last point stay as the controller has them. Nothing is written until Apply.
static struct MsiFanUi { bool init, haveOrig; u8 temp[2][MSIEC_CURVE_N], cur[2][MSIEC_CURVE_N], draft[2][MSIEC_CURVE_N], orig[2][MSIEC_CURVE_N]; int sel, wr; RECT chart[2]; wchar_t why[240]; } g_mf = { false, false, {}, {}, {}, {}, -1, 0, {}, {} };
static void msi_fan_load() {
    const MsiEc& c = g_msiCv.e;
    if (g_msiCv.rc != 0 || !msiec_curve_ok(c, false) || !msiec_curve_ok(c, true)) return;
    for (int g = 0; g < 2; g++) for (int i = 0; i < MSIEC_CURVE_N; i++) {
        g_mf.temp[g][i] = c.r[(g ? MSIEC_GPU_TEMP0 : MSIEC_CPU_TEMP0) + i];
        g_mf.cur[g][i] = g_mf.draft[g][i] = c.r[(g ? MSIEC_GPU_SPD0 : MSIEC_CPU_SPD0) + i];
        if (!g_mf.haveOrig) g_mf.orig[g][i] = g_mf.cur[g][i];
    }
    g_mf.haveOrig = true; g_mf.init = true; g_mf.sel = -1;
}
static bool msi_fan_differs(const u8 a[2][MSIEC_CURVE_N], const u8 b[2][MSIEC_CURVE_N]) {
    for (int g = 0; g < 2; g++) for (int i = 0; i < MSIEC_CURVE_N; i++) if (a[g][i] != b[g][i]) return true;
    return false;
}
// What the MSI controller held before OSOVR first changed its fan mode or curve is kept in settings.ini ([msi_original]), so it can go back
// on exit, after a kill (the guardian does it) and after a freeze. The curve is 14 speeds, kept as 28 hex digits.
static bool g_msiOwn;
static void msi_orig_store() {
    if (g_msiOwn) return;
    if (ini_int(L"msi_original", L"dirty", 0)) { g_msiOwn = true; return; }   // an earlier run's originals stand: they are the real ones
    ini_put(L"msi_original", L"mode", g_msi.e.got ? msiec_fan_index(g_msi.e) : -1);
    if (g_mf.haveOrig) {
        wchar_t h[2 * MSIEC_CURVE_N * 2 + 1]; int n = 0;
        for (int g = 0; g < 2; g++) for (int i = 0; i < MSIEC_CURVE_N; i++) { u8 v = g_mf.orig[g][i]; h[n++] = (wchar_t)("0123456789ABCDEF"[v >> 4]); h[n++] = (wchar_t)("0123456789ABCDEF"[v & 15]); }
        h[n] = 0; WritePrivateProfileStringW(L"msi_original", L"curve", h, G.iniPath);
    } else WritePrivateProfileStringW(L"msi_original", L"curve", 0, G.iniPath);
    ini_put(L"msi_original", L"shift", g_msi.e.got ? msiec_shift_index(g_msi.e) : -1);
    ini_put(L"msi_original", L"boost", g_msi.e.got ? (msiec_cooler_boost(g_msi.e) ? 1 : 0) : -1);
    ini_put(L"msi_original", L"dirty", 1); g_msiOwn = true;
}
static void msi_restore_original() {   // needs full mode running; leaves the marker in place if the controller refused, so another try can follow
    if (!ini_int(L"msi_original", L"dirty", 0)) { g_msiOwn = false; return; }
    wchar_t why[240]; int bad = 0;
    wchar_t h[2 * MSIEC_CURVE_N * 2 + 4]; ini_str(L"msi_original", L"curve", h, 2 * MSIEC_CURVE_N * 2 + 4);
    int n = 0; while (h[n]) n++;
    if (n == 2 * MSIEC_CURVE_N * 2) {
        u8 spd[2][MSIEC_CURVE_N]; bool ok = true;
        for (int k = 0; k < 2 * MSIEC_CURVE_N && ok; k++) {
            int d[2]; for (int j = 0; j < 2; j++) { wchar_t c = h[k * 2 + j]; d[j] = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; if (d[j] < 0) ok = false; }
            if (ok) spd[k / MSIEC_CURVE_N][k % MSIEC_CURVE_N] = (u8)(d[0] * 16 + d[1]);
        }
        if (ok && full_msi_write_curve(spd, why, 240) != 0) bad = 1;
    }
    int mode = ini_int(L"msi_original", L"mode", -1);
    if (mode >= 0 && full_msi_set_fanmode(mode, why, 240) != 0) bad = 1;
    int shift = ini_int(L"msi_original", L"shift", -1), boost = ini_int(L"msi_original", L"boost", -1);
    if (shift >= 0 && full_msi_set_shift(shift, why, 240) != 0) bad = 1;
    if (boost >= 0 && full_msi_set_boost(boost, why, 240) != 0) bad = 1;
    if (!bad) { ini_put(L"msi_original", L"dirty", 0); g_msiOwn = false; }
}
static void msi_curve_apply(const u8 src[2][MSIEC_CURVE_N]) {
    msi_orig_store();
    u8 want[2][MSIEC_CURVE_N]; mem_copy(want, src, sizeof want);
    int rc = full_msi_write_curve(want, g_mf.why, 240);
    g_mf.wr = rc == 0 ? 1 : 2;
    wchar_t keep[240]; wcopy(keep, 240, g_mf.why);
    g_msiCv.asked = true; g_msiCv.why[0] = 0; g_msiCv.rc = full_msi_curve_read(g_msiCv.e, g_msiCv.why, 240);   // show what the controller holds now
    msi_fan_load();
    wcopy(g_mf.why, 240, keep);
}
static void msi_drag(int arg, int y) {
    int g = arg >> 4, i = arg & 15; if (g > 1 || i < 1 || i > MSIEC_CURVE_N - 2) return;
    const RECT& c = g_mf.chart[g]; int pt = c.top + S(30), pb = c.bottom - S(30);
    int p = iround(100.0 * (pb - y) / (pb - pt ? pb - pt : 1));
    int lo = (int)msiec_floor(g_mf.temp[g][i]), hi = 100;
    if (g_mf.draft[g][i - 1] > lo) lo = g_mf.draft[g][i - 1];
    if (g_mf.draft[g][i + 1] < hi) hi = g_mf.draft[g][i + 1];
    if (lo > hi) lo = hi;
    g_mf.draft[g][i] = (u8)iclamp(p, lo, hi);
}
static void msi_curve_editor(Layout& L, bool canEdit) {
    int gap = S(16), w = (L.right - L.left - gap) / 2, h = S(236);
    for (int g = 0; g < 2; g++) {
        RECT c = R(L.left + g * (w + gap), L.y, L.left + g * (w + gap) + w, L.y + h);
        g_mf.chart[g] = c;
        fill(c, C_FIELD); frame(c, C_LINE);
        text(g ? L"GPU fan" : L"CPU fan", R(c.left + S(10), c.top + S(6), c.right - S(8), c.top + S(24)), F_SMALLB, C_INK, DT_SINGLELINE);
        int pl = c.left + S(54), pr = c.right - S(26), pt = c.top + S(46), pb = c.bottom - S(30);   // room above 100% for the title and the top point's label
        for (int p = 0; p <= 100; p += 25) {
            int y = pb - (pb - pt) * p / 100;
            fill_alpha(R(pl - S(10), y, pr + S(10), y + 1), RGB(255, 255, 255), p % 50 ? 10 : 22);
            wchar_t b[8]; WB bw(b, 8); bw.u((u64)p).c('%'); text(b, R(c.left + S(4), y - S(9), pl - S(14), y + S(9)), F_SMALL, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
        }
        POINT pts[MSIEC_CURVE_N]; int xs[MSIEC_CURVE_N], ys[MSIEC_CURVE_N];
        for (int i = 0; i < MSIEC_CURVE_N; i++) {
            xs[i] = pl + (pr - pl) * i / (MSIEC_CURVE_N - 1); ys[i] = pb - (pb - pt) * g_mf.draft[g][i] / 100;
            pts[i] = { xs[i], ys[i] };
            wchar_t b[16]; WB bw(b, 16); bw.u(g_mf.temp[g][i]).s(L"\x00B0");
            text(b, R(xs[i] - S(24), pb + S(6), xs[i] + S(24), pb + S(24)), F_SMALL, C_MUTED, DT_CENTER | DT_SINGLELINE);
        }
        { HPEN pen = pen_get(PS_SOLID, imax(2, S(2.5)), C_SIGNAL); HGDIOBJ o = SelectObject(U.dc, pen); Polyline(U.dc, pts, MSIEC_CURVE_N); SelectObject(U.dc, o); }
        for (int i = 0; i < MSIEC_CURVE_N; i++) {
            int arg = g * 16 + i; bool edit = i >= 1 && i <= MSIEC_CURVE_N - 2;
            bool sel = g_mf.sel == arg, hv = hovered(H_MSI_PT, arg);
            if (!edit) { circle(xs[i], ys[i], S(4), C_MUTED, C_FIELD, S(1)); }
            else {
                circle(xs[i], ys[i], S(7), (sel || hv) ? RGB(62, 66, 78) : C_FIELD, canEdit ? (sel ? C_INK : C_SIGNAL) : C_MUTED, imax(2, S(2.5)));
                add_hit(R(xs[i] - S(12), ys[i] - S(12), xs[i] + S(12), ys[i] + S(12)), H_MSI_PT, arg, canEdit, true);
            }
            wchar_t b[8]; WB bw(b, 8); bw.u(g_mf.draft[g][i]).c('%');
            text(b, R(xs[i] - S(24), ys[i] - S(26), xs[i] + S(24), ys[i] - S(10)), F_SMALLB, g_mf.draft[g][i] != g_mf.cur[g][i] ? C_AMBER : C_INK, DT_CENTER | DT_SINGLELINE);
        }
    }
    L.y += h + S(8);
}
static void msi_copy() {
    if (!g_msi.asked || !g_msi.e.got) return;
    static wchar_t b[1800];
    msiec_report(g_msi.e, G.board.sysProduct[0] ? G.board.sysProduct : G.board.boardProduct, b, 1800);
    clip_set(b);
}
static void msi_card(Layout& L) {
    if (!G.lapOn || G.full.state != FS_ON) return;
    LapView v; lap_view(v); if (v.vendor != LAPV_MSI) return;
    int top; card_begin(L, L"MSI controller", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"Reads 17 registers of the laptop's embedded controller (the chip that runs the fans) through PawnIO, one at a time with pauses, and nothing else. Reading changes nothing. Windows' own driver and MSI Center share this chip, so a read is held to under three seconds and gives up if the controller is busy. Close MSI Center first if you can. Which register means what differs between MSI firmware versions, so the meanings below are only labelled where MSI's open-source msi-ec project documents them.", C_MUTED, F_SMALL);
    L.y += S(6);
    notice(L, 1, L"Close MSI Center before use.");
    button(L.left, L.y, L"Read the controller", H_MSI_READ, 0, true, G.os.elevated);
    L.y += S(46);
    if (g_msi.asked && g_msi.rc != 0) notice(L, 0, g_msi.why);
    if (g_msi.asked && g_msi.e.got) {
        const MsiEc& e = g_msi.e;
        if (e.unstable) { wchar_t m[200]; WB w(m, 200); w.u(e.unstable).s(L" registers kept changing while being read and show as \x2013 (something else, probably MSI Center, was using the controller). Read again, with MSI Center closed if it keeps happening."); notice(L, 1, m); }
        if (msiec_write_known(e)) {
            static const wchar_t* const modes[3] = {L"Eco-Silent", L"Balanced", L"Extreme Performance"};
            static const wchar_t* const offOn[2] = {L"Off", L"On"};
            hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
            // one control column for the three rows, past the longest label
            int col = L.left + imax(text_w(L"Cooler boost (fans at full speed)", F_BODY), text_w(L"Fan mode (Advanced uses the curves below)", F_BODY)) + S(24);
            text(L"Performance mode", R(L.left, L.y, col - S(8), L.y + S(34)), F_BODY, C_INK);
            segmented(col, L.y + S(2), modes, 3, msiec_shift_index(e), H_MSI_SHIFT, G.os.elevated);
            L.y += ROW_SEG;
            text(L"Cooler boost (fans at full speed)", R(L.left, L.y, col - S(8), L.y + S(34)), F_BODY, C_INK);
            segmented(col, L.y + S(2), offOn, 2, msiec_cooler_boost(e) ? 1 : 0, H_MSI_BOOST, G.os.elevated);
            L.y += ROW_SEG;
            if (e.have[MSIEC_FANMODE] && msiec_fan_index(e) >= 0) {
                static const wchar_t* const fm[2] = {L"Auto", L"Advanced"};
                text(L"Fan mode (Advanced uses the curves below)", R(L.left, L.y, col - S(8), L.y + S(34)), F_BODY, C_INK);
                segmented(col, L.y + S(2), fm, 2, msiec_fan_index(e), H_MSI_FANMODE, G.os.elevated);
                L.y += ROW_SEG;
            }
            para_card(L, L"Written straight to the controller and read back to check, like MSI Center does. The laptop keeps these settings until you or MSI Center change them, including after OSOVR closes. Only the controls on this page are offered, because only they were checked against real readouts of this firmware (1585EMS2.115). The Sport value is not touched.", C_MUTED, F_SMALL);
            if (g_msiWr == 1) notice(L, 2, L"Done. The controller shows the new value.");
            else if (g_msiWr == 2) notice(L, 0, g_msiWhy);
        } else para(L, L"No changes are offered: this firmware text isn't one OSOVR has checked a readout of.", C_MUTED, F_SMALL);
        hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
        text(L"Fan curves", R(L.left, L.y, L.left + S(260), L.y + S(34)), F_BODYB, C_INK);
        button(L.left + text_w(L"Fan curves", F_BODYB) + S(16), L.y, L"Read the fan curves", H_MSI_CURVE, 0, false, G.os.elevated);
        L.y += S(46);
        if (g_msiCv.asked && g_msiCv.rc != 0) notice(L, 0, g_msiCv.why);
        if (g_msiCv.asked && g_msiCv.e.got) {
            const MsiEc& c = g_msiCv.e;
            for (int g = 0; g < 2; g++)
                if (!msiec_curve_ok(c, g == 1)) para(L, g ? L"GPU fan curve: not read completely, press the button again." : L"CPU fan curve: not read completely, press the button again.", C_MUTED, F_SMALL);
            if (g_mf.init) {
                bool canEdit = G.os.elevated && msiec_write_known(g_msi.e);
                msi_curve_editor(L, canEdit);
                bool dirty = msi_fan_differs(g_mf.draft, g_mf.cur), moved = msi_fan_differs(g_mf.orig, g_mf.cur);
                int bx = L.left;
                bx += button(bx, L.y, L"Apply curve", H_MSI_CAPPLY, 0, true, canEdit && dirty) + S(8);
                bx += button(bx, L.y, L"Discard changes", H_MSI_CDISCARD, 0, false, dirty) + S(8);
                button(bx, L.y, L"Restore the curve first read here", H_MSI_CRESTORE, 0, false, canEdit && moved);
                L.y += S(46);
                if (g_mf.wr == 1) notice(L, 2, L"Done. The controller holds the new curve.");
                else if (g_mf.wr == 2) notice(L, 0, g_mf.why);
                if (msiec_fan_index(g_msi.e) == 0) notice(L, 1, L"Fan mode is Auto, so the controller ignores these curves. Switch Fan mode to Advanced above to use them.");
                para(L, L"Drag the middle five points of each curve up or down. The first and last point and every temperature stay as they are. A point can't go below the one before it, and each temperature has a minimum speed (25% from 60\x00B0, 30% from 70\x00B0, 35% from 75\x00B0, 45% from 80\x00B0, 60% from 85\x00B0) so a curve can't leave the fans off while it's hot. Nothing is written until Apply curve, and it is read back to check; if any point doesn't take, OSOVR puts back the ones it touched. Setting Fan mode to Auto hands control back to the laptop at any time.", C_MUTED, F_SMALL);
            }
        }
        // Technical details: what was read, for checking against another tool or another firmware. Folded away by default.
        hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
        {   int bw = button(L.left, L.y, g_msiDetails ? L"Hide technical details" : L"Show technical details", H_MSI_DETAILS, 0, false, true, true, g_msiDetails ? 25 : 21);
            (void)bw; L.y += ROW_SMALL; }
        if (g_msiDetails) {
            const MsiEc& e = g_msi.e; wchar_t t[240], a[40];
            { WB w(t, 240); w.s(L"Firmware text: ").s(msiec_fw_version(e, a, 40) ? a : L"(not text at 0xA0)"); para_card(L, t, C_MUTED, F_SMALL); }
            { WB w(t, 240); w.s(L"Cooler boost (0x98 bit 7): ").s(msiec_cooler_boost(e) ? L"on" : L"off").s(L"   Shift mode byte: 0x").hex(e.r[0xD2], 2).s(L" at 0xD2, fan mode byte 0x").hex(e.r[0xD4], 2).s(L" at 0xD4"); para_card(L, t, C_MUTED, F_SMALL); }
            { WB w(t, 240); w.s(L"Possible readings (unverified, compare with another tool): CPU ").u(e.r[0x68]).s(L"\x00B0" L"C, GPU ").u(e.r[0x80]).s(L"\x00B0" L"C"); para_card(L, t, C_MUTED, F_SMALL); }
            if (g_msiCv.asked && g_msiCv.e.got) {
                const MsiEc& c = g_msiCv.e;
                for (int g = 0; g < 2; g++) {
                    if (!msiec_curve_ok(c, g == 1)) continue;
                    wchar_t t2[300]; WB w(t2, 300); w.s(g ? L"GPU fan: " : L"CPU fan: ");
                    u32 t0 = g ? MSIEC_GPU_TEMP0 : MSIEC_CPU_TEMP0, s0 = g ? MSIEC_GPU_SPD0 : MSIEC_CPU_SPD0;
                    for (u32 i = 0; i < MSIEC_CURVE_N; i++) { if (i) w.s(L",  "); w.u(c.r[t0 + i]).s(L"\x00B0" L"C \x2192 ").u(c.r[s0 + i]).c('%'); }
                    para_card(L, t2, C_INK, F_SMALL);
                }
                { wchar_t t3[160]; WB w(t3, 160); w.s(L"Fan reading right now (possible): CPU ").u(c.have[MSIEC_CPU_LIVE] ? c.r[MSIEC_CPU_LIVE] : 0).s(L"%, GPU ").u(c.have[MSIEC_GPU_LIVE] ? c.r[MSIEC_GPU_LIVE] : 0).c('%'); para_card(L, t3, C_MUTED, F_SMALL); }
                para_card(L, L"Compare this table with how the fans actually behave and with MSI Center's fan page.", C_MUTED, F_SMALL);
            }
            para_card(L, L"Copy readout puts the raw registers on the clipboard, which is how other firmware versions get checked.", C_MUTED, F_SMALL);
            button(L.left, L.y, L"Copy readout", H_MSI_COPY, 0, false, true);
            L.y += ROW_BTN;
        }
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static void tab_laptop(Layout& L) {
    wchar_t sub[200]; { WB w(sub, 200); w.s(G.board.sysProduct[0] ? G.board.sysProduct : G.board.boardProduct).s(L". Cooling modes, Auto mode on game launch and Desk mode, straight through the firmware."); }
    heading(L, L"Laptop", sub);
    laptop_card(L, true);
    msi_card(L);
}

static void sio_card(Layout& L) {
    if (G.full.state != FS_ON) return;
    int top; card_begin(L, L"Motherboard fans (Super I/O chip)", top);
    int x = L.left + S(14);
    if (G.sio.state != 1) {
        para(L, L"Reads the motherboard's fan and temperature chip through PawnIO. Supported: Nuvoton NCT6791 to NCT6799 (read and control) and ITE IT8686/8688/8689 (read only). "
                L"Many boards use an embedded controller instead and won't show up.", C_MUTED, F_SMALL);
        L.y += S(6);
        button(x, L.y, L"Scan for the chip", H_SIO_SCAN, 0, true, G.os.elevated);
        L.y += S(46);
        if (G.sioMsg[0]) { notice(L, G.sioMsgKind, G.sioMsg); }
        card_end(L, top); return;
    }
    const SioLive& l = G.sioL;
    { wchar_t h[80]; WB w(h, 80); w.s(G.sio.chip).s(G.sio.canControl ? L": fans can be controlled" : L": read only"); text(h, R(x, L.y, L.right - S(14), L.y + S(20)), F_BODYB, C_INK); L.y += S(26); }
    if (l.ok) {
        wchar_t t[240]; WB w(t, 240); bool any = false;
        for (int i = 0; i < l.tempN; i++) if (l.temp[i] > -999) { if (any) w.s(L"   "); if (G.sio.kind == SIO_NCT679X) w.s(nct_temp_name(i)); else w.s(L"Temp ").u((u64)(i + 1)); w.c(' ').u((u64)(l.temp[i] + 0.5)).s(L" \x00B0" L"C"); any = true; }
        if (!any) w.s(L"No temperature readings");
        text(t, R(x, L.y, L.right - S(14), L.y + S(20)), F_SMALL, C_MUTED, DT_SINGLELINE | DT_END_ELLIPSIS); L.y += S(24);
    }
    L.left += S(14); L.right -= S(14);   // the table sits inside the card's padding, like every other table in a card
    static const int pct[4] = {28, 24, 18, 30}; static const bool right[4] = {false, true, true, false};
    Table T; table_begin(T, L, 4, pct, right);
    const wchar_t* hdr[4] = {L"Fan", L"Speed", L"Duty", L"Mode"}; table_row(T, hdr, 1);
    for (int i = 0; i < G.sio.fanN && i < 8; i++) {
        wchar_t nm[16], sp[20], du[12];
        { WB w(nm, 16); w.s(L"Fan ").u((u64)(i + 1)); }
        { WB w(sp, 20); if (l.ok && l.rpm[i] >= 0) w.th((u64)l.rpm[i]).s(L" RPM"); else w.c(0x2014); }
        { WB w(du, 12); if (l.ok && l.duty[i] >= 0) w.u((u64)l.duty[i]).c('%'); else w.c(0x2014); }
        const wchar_t* md = !G.sio.canControl ? L"Read only" : G.sioSet[i].mode == FAN_CURVE ? L"Curve" : G.sioSet[i].mode == FAN_FIXED ? L"Fixed" : L"BIOS";
        const wchar_t* cells[4] = {nm, sp, du, md};
        int rowTop = L.y; if (G.sioSel == i && G.sio.canControl) fill_alpha(R(L.left, rowTop, L.right, rowTop + S(31)), C_SIGNAL, 30);
        table_row(T, cells, 0);
        if (G.sio.canControl) add_hit(R(L.left, rowTop, L.right, L.y), H_SIO_SEL, i, true);
    }
    table_end(T);
    L.left -= S(14); L.right += S(14);
    if (!G.sio.canControl) { L.y += S(6); para(L, L"Fan control isn't offered for ITE chips: many boards let an embedded controller run those fans, and OSOVR can't tell which.", C_MUTED, F_SMALL); card_end(L, top); return; }
    if (G.sioMsg[0]) notice(L, G.sioMsgKind, G.sioMsg);
    int i = iclamp(G.sioSel, 0, G.sio.fanN - 1); FanSettings& d = G.sioDraft[i];
    L.y += S(8);
    { wchar_t h[24]; WB w(h, 24); w.s(L"Fan ").u((u64)(i + 1)); text(h, R(x, L.y, x + S(200), L.y + S(18)), F_SMALL, C_MUTED); }
    static const wchar_t* const modes[3] = {L"BIOS control", L"Fixed speed", L"Curve"};
    int segW = segmented(x, L.y + S(20), modes, 3, d.mode, H_SIO_MODE, G.os.elevated);
    int px = x + segW + S(28);
    text(L"Curve", R(px, L.y, px + S(100), L.y + S(18)), F_SMALL, C_MUTED);
    static const wchar_t* const pre[3] = {L"Quiet", L"Balanced", L"Performance"};
    int pw = segmented(px, L.y + S(20), pre, 3, G.sioPre[i], H_SIO_PRESET, G.os.elevated);
    px += pw + S(28);
    text(L"Follows", R(px, L.y, px + S(100), L.y + S(18)), F_SMALL, C_MUTED);
    static const wchar_t* const src[2] = {L"CPU", L"GPU"};
    segmented(px, L.y + S(20), src, 2, G.sioSrc, H_SIO_SRC, G.os.elevated);
    L.y += S(62);
    if (d.mode == FAN_FIXED) {
        wchar_t v[16], rg[32]; { WB w(v, 16); w.u((u64)d.fixedPct).c('%'); } { WB w(rg, 32); w.u((u64)SIO_MIN_PCT).s(L"% to 100%"); }
        L.left -= S(14); L.right += S(14);
        slider_row(L, L"Fixed speed", SL_SIOFIX, SIO_MIN_PCT, 100, 1, d.fixedPct, v, rg, G.os.elevated);
        L.left += S(14); L.right -= S(14);
        L.y += S(8);
    }
    bool dirty = mem_cmp_ne(&d, &G.sioSet[i], sizeof d);
    int bx = x;
    bx += button(bx, L.y, L"Apply", H_SIO_APPLY, 0, true, G.os.elevated && dirty) + S(8);
    button(bx, L.y, L"Discard changes", H_SIO_DISCARD, 0, false, dirty);
    L.y += ROW_BTN;
    para_card(L, L"Speeds never go below 20%, and full speed applies at the fail-safe temperature below. Manual speeds stay in the chip until Windows restarts or OSOVR hands them back, "
            L"which it does when you pick BIOS control, close the app or leave full mode. If OSOVR is killed, it restores them the next time you scan. "
            L"The names above are the chip's input names; how a board wires them varies.", C_MUTED, F_SMALL);
    card_end(L, top);
}
static void tab_fans(Layout& L) {
    const BoardSensors& bs = G.bs;
    bool fwFans = bs.state == BSS_OK && bs.fanN > 0;
    bool dellFans = !fwFans && G.fl.dell.present && G.fl.dell.fanN > 0;
    heading(L, L"Fans", fwFans || dellFans ? L"NVIDIA card fans can follow your own curve. Laptop fans are read from Dell's firmware."
                       : G.sio.state == 1 && G.sio.canControl ? L"NVIDIA card fans and the motherboard's fans can follow your own curves."
                       : G.sio.state == 1 ? L"NVIDIA card fans can follow your own curve. Motherboard fans are read from the board's fan chip."
                                           : L"NVIDIA card fans can follow your own curve. Board fans stay under BIOS control.");
    int nvFans = 0; for (int i = 0; i < G.gpuN; i++) if (gpu_fan_ok(i)) nvFans++;
    if (!G.os.elevated && nvFans) needs_admin_notice(L);
    if (G.fanMsg[0]) notice(L, G.fanMsgKind, G.fanMsg);
    static const int pct[6] = {34, 16, 15, 15, 9, 11};   // the fan's name gets the room: it is how you tell the rows apart
    static const bool right[6] = {false, false, false, false, true, true};
    Table T; table_begin(T, L, 6, pct, right);
    const wchar_t* hdr[6] = {L"Fan", L"Control", L"Follows", L"Mode", L"Target", L"Speed"};
    table_row(T, hdr, 1);
    for (int i = 0; i < G.gpuN; i++) {
        if (!gpu_ctl(G.gpu[i]) || !G.gpu[i].fanCount) continue;
        wchar_t nm[96], tg[16], sp[16], ctl[24];
        { WB w(nm, 96); w.s(G.gpu[i].name).s(L" (").u(G.gpu[i].fanCount).s(G.gpu[i].fanCount == 1 ? L" fan)" : L" fans)"); }
        FanSettings& s = G.fanSet[i];
        { WB w(tg, 16); if (s.mode != FAN_AUTO && G.fanLastSet[i] >= 0) w.u((u64)G.fanLastSet[i]).c('%'); else w.s(L"Card"); }
        { WB w(sp, 16); u32 t = 0; for (u32 f = 0; f < G.gpu[i].fanCount; f++) t += G.gl[i].fanPct[f];
          if (G.gpu[i].nv) { if (G.gl[i].ok) w.u(t / G.gpu[i].fanCount).c('%'); } else if (G.gl[i].have & GV_FANRPM) w.th(G.gl[i].fanRpm).s(L" RPM"); }
        wcopy(ctl, 24, !G.gpu[i].canFan ? L"Not supported" : G.gpu[i].nv ? L"NVIDIA library" : G.gpu[i].vtKind == VT_AMD ? L"AMD driver (ADL)" : L"Intel driver (IGCL)");
        const wchar_t* cells[6] = {nm, ctl, s.mode == FAN_CURVE ? L"GPU temperature" : s.mode == FAN_FIXED ? L"Nothing, fixed" : L"Card's own curve",
                                   s.mode == FAN_CURVE ? L"Curve" : s.mode == FAN_FIXED ? L"Fixed" : L"Card default", tg, sp};
        int rowTop = L.y;
        if (G.fanGpu == i) fill_alpha(R(L.left, rowTop, L.right, rowTop + S(31)), C_SIGNAL, 30);
        table_row(T, cells, 0);
        add_hit(R(L.left, rowTop, L.right, L.y), H_FAN_GPU, i, true);
    }
    for (int i = 0; i < G.gpuN; i++) {   // other cards: read only, through Windows
        if (gpu_ctl(G.gpu[i]) || !G.gpu[i].kmt || !(G.gl[i].have & GV_FANRPM)) continue;
        wchar_t nm[96], sp[24]; wcopy(nm, 96, G.gpu[i].name);
        { WB w(sp, 24); w.th(G.gl[i].fanRpm).s(L" RPM"); }
        const wchar_t* cells[6] = {nm, L"Windows (read only)", L"Card", L"Card default", L"", sp};
        bool m[6] = {false, true, false, false, false, false}; table_row(T, cells, 0, m);
    }
    if (fwFans) {
        for (int f = 0; f < bs.fanN; f++) {
            wchar_t sp[24];
            { WB w(sp, 24); if (bs.fan[f].rpm < 0) w.s(L"?"); else { w.th((u64)bs.fan[f].rpm).s(L" RPM"); } }
            const wchar_t* mode = bs.curProf >= 0 && fw_mode_name(bs.curProf) ? fw_mode_name(bs.curProf) : L"Firmware";
            const wchar_t* cells[6] = {bs.fan[f].label, L"Dell firmware", L"Laptop", mode, L"", sp};
            bool m[6] = {false, true, false, false, false, false}; table_row(T, cells, 0, m);
        }
    } else if (dellFans) {
        for (int f = 0; f < G.fl.dell.fanN; f++) {
            wchar_t nm[32], sp[16];
            { WB w(nm, 32); w.s(L"Board fan ").u((u64)(f + 1)); }
            { WB w(sp, 16); if (G.fl.dell.fanPct[f] >= 0) w.u((u64)G.fl.dell.fanPct[f]).c('%'); else w.s(L"?"); }
            const wchar_t* cells[6] = {nm, L"Dell firmware", L"BIOS", L"Read only", L"", sp};
            bool m[6] = {false, true, false, false, false, false}; table_row(T, cells, 0, m);
        }
    } else if (G.sio.state == 1) {   // the Super I/O chip was found: say so here too, and point to its card below
        wchar_t nm[64]; WB w(nm, 64); w.s(L"Board fans (").s(G.sio.chip).c(')');
        int man = 0; for (int k = 0; k < G.sio.fanN && k < 8; k++) if (G.sioSet[k].mode != FAN_AUTO) man++;
        wchar_t md[32]; { WB m(md, 32); if (man) m.u((u64)man).s(L" set by OSOVR"); else m.s(L"BIOS control"); }
        const wchar_t* cells[6] = {nm, L"Super I/O chip", man ? L"Your settings" : L"BIOS", md, L"", L""}; bool m[6] = {false, false, false, false, false, false}; table_row(T, cells, 0, m);
    } else { const wchar_t* cells[6] = {L"Board fans (CPU, case, pump)", bs.state == BSS_DENIED ? L"Needs administrator" : L"Not readable", L"BIOS", L"BIOS control", L"", L""}; bool m[6] = {false, true, false, false, false, false}; table_row(T, cells, 0, m); }
    table_end(T);
    laptop_card(L, false);
    sio_card(L);
    if (!nvFans) { notice(L, 1, L"Fan control works for NVIDIA cards, and for AMD and Intel cards whose driver allows it. Other fans follow their own driver or the BIOS."); return; }
    if (!gpu_fan_ok(G.fanGpu)) for (int i = 0; i < G.gpuN; i++) if (gpu_fan_ok(i)) { G.fanGpu = i; break; }
    int gi = G.fanGpu; GpuInfo& g = G.gpu[gi]; FanSettings& d = G.fanDraft[gi];
    int minP = g.fanMin ? (int)g.fanMin : 30;

    int top; card_begin(L, g.name, top);
    int x = L.left + S(14);
    text(L"Control", R(x, L.y, x + S(200), L.y + S(18)), F_SMALL, C_MUTED);
    static const wchar_t* const modes[3] = {L"Card default", L"Fixed speed", L"Curve"};
    int segW = segmented(x, L.y + S(20), modes, 3, d.mode, H_FAN_MODE, true);
    int px = x + segW + S(28);
    text(L"Start from", R(px, L.y, px + S(200), L.y + S(18)), F_SMALL, C_MUTED);
    px += button(px, L.y + S(20), L"Quiet", H_FAN_PRESET, 0, false, true, true) + S(6);
    px += button(px, L.y + S(20), L"Balanced", H_FAN_PRESET, 1, false, true, true) + S(6);
    button(px, L.y + S(20), L"Performance", H_FAN_PRESET, 2, false, true, true);
    L.y += S(62);
    if (d.mode == FAN_CURVE) draw_chart(L, gi);
    else if (d.mode == FAN_FIXED) {
        wchar_t v[16], rg[32]; { WB w(v, 16); w.u((u64)d.fixedPct).c('%'); } { WB w(rg, 32); w.u((u64)minP).s(L"% to 100%"); }
        slider_row(L, L"Fixed speed", SL_FANFIX, minP, 100, 1, d.fixedPct, v, rg, true);
        L.y += S(8);
    } else {
        RECT r = R(L.left + S(14), L.y, L.right - S(14), L.y + S(70));
        fill(r, RGB(29,29,30)); frame(r, C_EDGE);
        text(L"The card's built-in curve controls these fans, including stopping them when cool.", r, F_BODY, C_MUTED, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        L.y += S(84);
    }
    if (d.mode == FAN_CURVE) {
        int ox = L.left + S(14);
        text(L"Ignore swings under", R(ox, L.y, ox + S(200), L.y + S(18)), F_SMALL, C_MUTED);
        static const wchar_t* const hy[3] = {L"1 \x00B0" L"C", L"3 \x00B0" L"C", L"5 \x00B0" L"C"};
        int hsel = d.hysteresisC <= 1 ? 0 : d.hysteresisC <= 3 ? 1 : 2;
        int w1 = segmented(ox, L.y + S(20), hy, 3, hsel, H_FAN_HYST, true);
        int ox2 = ox + w1 + S(28);
        text(L"Slow down", R(ox2, L.y, ox2 + S(200), L.y + S(18)), F_SMALL, C_MUTED);
        static const wchar_t* const dn[3] = {L"Gently", L"Normally", L"Quickly"};
        int dsel = d.downStep <= 3 ? 0 : d.downStep <= 5 ? 1 : 2;
        segmented(ox2, L.y + S(20), dn, 3, dsel, H_FAN_DOWN, true);
        L.y += S(64);
    }
    bool dirty = mem_cmp_ne(&d, &G.fanSet[gi], sizeof d);
    int bx = L.left + S(14);
    bx += button(bx, L.y, L"Apply", H_FAN_APPLY, 0, true, dirty && G.os.elevated) + S(8);
    button(bx, L.y, L"Discard changes", H_FAN_DISCARD, 0, false, dirty);
    L.y += ROW_BTN;
    L.left += S(14); L.right -= S(14);
    para(L, L"Speeds below the card's minimum aren't accepted by the driver, so the curve can't go under it. "
            L"Pick Card default to let the card stop its fans when cool.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"Fail-safes", top);
    x = L.left + S(14);
    text(L"Full speed at", R(x, L.y, x + S(120), L.y + S(30)), F_BODY, C_INK);
    int sx2 = x + S(110);
    sx2 += button(sx2, L.y, L"\x2212", H_CRIT_MINUS, 0, false, G.critC > 70, true) + S(6);
    wchar_t ct[16]; { WB w(ct, 16); w.u((u64)G.critC).s(L" \x00B0" L"C"); }
    text(ct, R(sx2, L.y, sx2 + S(60), L.y + S(26)), F_BODYB, C_INK, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    sx2 += S(66);
    button(sx2, L.y, L"+", H_CRIT_PLUS, 0, false, G.critC < 95, true);
    L.y += ROW_SMALL;
    L.left += S(14); L.right -= S(14);
    para(L, L"\x2022 At or above that temperature the fans run at 100%, whatever the curve or fixed speed says.", C_INK);
    para(L, L"\x2022 If the GPU temperature can't be read for 3 seconds, the fans go to 100%.", C_INK);
    para(L, L"\x2022 When the app closes, crashes or Windows shuts down, the card goes back to its own curve.", C_INK);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static void lock_card(Layout& L, int i) {
    GpuInfo& g = G.gpu[i];
    if (g.vtKind >= VT_AMD || !g.nv) return;
    if (!G.lockN[i]) { G.lockN[i] = nv_clock_steps(g, G.lockStep[i], 256); G.lockIdx[i] = G.lockN[i] ? G.lockN[i] - 1 : 0; }
    if (!G.lockN[i]) return;
    int top; card_begin(L, L"Clock ceiling (flat V/F)", top);
    wchar_t v[40], rg[48]; int n = G.lockN[i]; int idx = iclamp(G.lockIdx[i], 0, n - 1);
    { WB w(v, 40); w.u((u64)G.lockStep[i][idx]).s(L" MHz"); WB r(rg, 48); r.u((u64)G.lockStep[i][0]).s(L" to ").u((u64)G.lockStep[i][n - 1]).s(L" MHz"); }
    slider_row(L, L"Highest clock", SL_LOCK, 0, n - 1, 1, idx, v, rg, G.os.elevated);
    L.y += S(8);
    int bx = L.left + S(14);
    bx += button(bx, L.y, L"Apply ceiling", H_LOCK_APPLY, 0, true, G.os.elevated) + S(8);
    button(bx, L.y, L"Remove ceiling", H_LOCK_RESET, 0, false, G.os.elevated && G.lockApplied[i]);
    L.y += S(46);
    L.left += S(14); L.right -= S(14);
    if (G.lockMsg[0]) notice(L, G.lockMsgKind, G.lockMsg);
    wchar_t m[500]; { WB w(m, 500);
        if (G.lockApplied[i]) w.s(L"Clocks are capped at ").u((u64)G.lockApplied[i]).s(L" MHz. ");
        w.s(L"NVIDIA doesn't publish its per-point voltage/frequency curve calls, so OSOVR can't draw that curve. This is the same effect most undervolts use: cap the highest clock, then pair it with a negative core offset above, and the card runs that clock at lower voltage. "
            L"The ceiling lasts until Windows or the driver restarts, and is removed when OSOVR closes. Not read back: NVML gives no way to ask what was locked."); }
    para(L, m, C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
static void tab_gpu_tune(Layout& L) {
    heading(L, L"Graphics tuning", L"Change your graphics card's clocks, power limit and fan through its maker's own driver library (NVIDIA, AMD or Intel). Every change runs a 60-second test and is undone unless you keep it. Settings last until the PC or the driver restarts.");
    laptop_card(L, false);
    int nNv = 0; for (int i = 0; i < G.gpuN; i++) if (gpu_is_nv(i)) nNv++;
    if (!nNv) {
        wchar_t m[420]; WB w(m, 420);
        w.s(L"No graphics card here allows tuning from this app.");
        for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].vtErr) { w.c(' ').s(G.gpu[i].name).s(L": ").s(vt_error_text(G.gpu[i].vtErr)); break; }
        w.s(L" AMD Software and Intel Graphics Software can still tune those cards.");
        notice(L, 1, m); return;
    }
    if (!G.os.elevated) needs_admin_notice(L);
    if (!gpu_is_nv(G.tuneGpu)) for (int i = 0; i < G.gpuN; i++) if (gpu_is_nv(i)) { G.tuneGpu = i; break; }
    if (nNv > 1 && !G.tune.phase) gpu_selector(L, G.tuneGpu, H_TUNE_GPU);
    int i = G.tuneGpu; GpuInfo& g = G.gpu[i]; GpuLive& l = G.gl[i];
    TuneState& t = G.tune; bool busy = t.phase != 0 || (G.at.on && G.at.kind == 2);
    GpuRec rec = gpu_recommend(g.name, g.laptop);
    autotune_card(L, 2);
    int top; card_begin(L, g.name, top);
    {   // what the card runs right now, in one line, before any control
        bool stock = !G.aCore[i] && !G.aMem[i] && (!g.canPower || !G.aPow[i] || G.aPow[i] == g.powDefMW) && !G.lockApplied[i];
        wchar_t st[200]; WB w(st, 200);
        if (busy) w.s(L"Testing new settings");
        else if (stock) w.s(L"Running at stock: the card's own clocks and power limit");
        else {
            w.s(L"Running your settings:");
            bool any = false;
            if (G.aCore[i]) { w.s(L" core ").signed_(G.aCore[i]).s(L" MHz"); any = true; }
            if (G.aMem[i]) { w.s(any ? L", memory " : L" memory ").signed_(G.aMem[i]).s(L" MHz"); any = true; }
            if (g.canPower && G.aPow[i] && G.aPow[i] != g.powDefMW) { w.s(any ? L", power " : L" power ").u((G.aPow[i] + 500) / 1000).s(L" W"); any = true; }
            if (G.lockApplied[i]) { w.s(any ? L", clock ceiling " : L" clock ceiling ").th((u64)G.lockApplied[i]).s(L" MHz"); }
        }
        int x = L.left + S(14); COLORREF dc = busy ? C_WARN : stock ? C_MUTED : C_GOOD;
        circle(x + S(4), L.y + S(11), S(4), dc, dc, 1);
        text(st, R(x + S(16), L.y, L.right - S(14), L.y + S(22)), F_BODY, C_INK);
        L.y += S(32);
    }
    if (g.vtKind == VT_INTEL) {
        L.left += S(14); L.right -= S(14);
        para_card(L, L"Intel's driver asks overclockers to accept its overclocking waiver (it may void the warranty). Clicking Apply and test counts as accepting it.", C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
    }
    if (g.canOffsets) {
        int cmn = imax(g.coreOffMin, -300), cmx = imin(g.coreOffMax, g.laptop ? 250 : 400);
        int mmn = imax(g.memOffMin, -1000), mmx = imin(g.memOffMax, 2000);
        wchar_t v[24], rg[48];
        { WB w(v, 24); w.signed_(G.dCore[i]).s(L" MHz"); } { WB w(rg, 48); w.signed_(cmn).s(L" to ").signed_(cmx).s(L" MHz"); }
        slider_row(L, L"Core clock", SL_CORE, cmn, cmx, 5, G.dCore[i], v, rg, !busy, g.vtKind >= VT_AMD ? 0 : rec.coreLo, g.vtKind >= VT_AMD ? 0 : rec.coreHi);
        if (g.memOffMax > g.memOffMin) {
            { WB w(v, 24); w.signed_(G.dMem[i]).s(L" MHz"); } { WB w(rg, 48); w.signed_(mmn).s(L" to ").signed_(mmx).s(L" MHz"); }
            slider_row(L, L"Memory clock", SL_MEM, mmn, mmx, 25, G.dMem[i], v, rg, !busy, g.vtKind >= VT_AMD ? 0 : rec.memLo, g.vtKind >= VT_AMD ? 0 : rec.memHi);
        }
        L.left += S(14); L.right -= S(14);
        wchar_t r1[260]; { WB w(r1, 260);
            if (g.vtKind >= VT_AMD) w.s(L"The range comes from the ").s(g.vtKind == VT_AMD ? L"AMD" : L"Intel").s(L" driver. Every chip differs, so raise one step at a time and test each.");
            else
            w.s(L"Green marks the window most ").s(rec.known ? rec.family : L"NVIDIA").s(g.laptop ? L" laptop GPUs" : L" cards").s(L" hold: ")
             .signed_(rec.coreLo).s(L" to ").signed_(rec.coreHi).s(L" MHz core, ").signed_(rec.memLo).s(L" to ").signed_(rec.memHi).s(L" MHz memory. Every chip differs, so test each step."); }
        para(L, r1, C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
    } else {
        L.left += S(14); L.right -= S(14);
        wchar_t m[360]; WB w(m, 360);
        if (g.vtKind >= VT_AMD) { w.s(L"This driver doesn't allow clock changes on this card"); if (g.vtErr) w.s(L". ").s(vt_error_text(g.vtErr)); }
        else {
        w.s(L"The NVIDIA driver doesn't allow clock offsets on this GPU");
        if (g.laptop) w.s(L"; some laptop makers lock them");
        w.c('.');
        }
        notice(L, 0, m);
        if (g.vtKind < VT_AMD) {   // what each driver library answered, for anyone checking
            wchar_t d[300]; WB dw(d, 300); dw.s(L"Driver answers: NVAPI: ").s(nvapi_error_text(g.nvapiOffErr ? g.nvapiOffErr : -104)).s(L" NVML: ").s(nv_error_text(g.nvmlOffErr ? g.nvmlOffErr : 3));
            L.y -= S(4); para_card(L, d, C_MUTED, F_SMALL);
        }
        L.left -= S(14); L.right += S(14);
    }
    if (g.canPower) {
        wchar_t v[40], rg[48];
        u32 def = g.powDefMW ? g.powDefMW : g.powMaxMW;
        if (g.powerPct) {   // AMD: a percentage around stock
            { WB w(v, 40); w.signed_(od8_mw_to_pct(G.dPow[i])).c('%'); }
            { WB w(rg, 48); w.signed_(od8_mw_to_pct(g.powMinMW)).s(L"% to ").signed_(od8_mw_to_pct(g.powMaxMW)).c('%'); }
        } else {
        { WB w(v, 40); w.u((G.dPow[i] + 500) / 1000).s(L" W (").u((u64)(G.dPow[i] * 100.0 / def + 0.5)).s(L"%)"); }
        { WB w(rg, 48); w.u(g.powMinMW / 1000).s(L" to ").u(g.powMaxMW / 1000).s(L" W"); }
        }
        slider_row(L, L"Power limit", SL_POW, (int)(g.powMinMW / 1000), (int)(g.powMaxMW / 1000), 1, (int)((G.dPow[i] + 500) / 1000), v, rg, !busy);
    } else {
        L.left += S(14); L.right -= S(14);
        para(L, g.laptop ? L"Power limit: set by the laptop (NVIDIA Dynamic Boost and the maker's settings), so it can't change from Windows."
                         : L"Power limit: this card doesn't allow changes from Windows.", C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
    }
    if (g.canVolt) {
        wchar_t v[40], rg[48];
        { WB w(v, 40); w.signed_(G.dVolt[i]).s(L" mV"); }
        { WB w(rg, 48); w.signed_(g.voltMin).s(L" to ").signed_(g.voltMax).s(L" mV"); }
        slider_row(L, L"Voltage offset (undervolt)", SL_VOLT, g.voltMin, g.voltMax, 5, G.dVolt[i], v, rg, t.phase == 0);
        L.left += S(14); L.right -= S(14);
        para_card(L, L"Lowering voltage cuts heat and power at the same clock, but too much freezes or crashes the card. Go down in small steps. Intel's driver forgets the value at restart, so a bad choice is undone by rebooting. It is applied right away and not stress-tested.", C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
        if (t.phase == 0) {
            int vx = L.left + S(14);
            vx += button(vx, L.y, L"Apply voltage", H_VOLT_APPLY, 0, true, G.os.elevated) + S(8);
            button(vx, L.y, L"Back to stock voltage", H_VOLT_RESET, 0, false, G.os.elevated);
            L.y += S(46);
        }
        if (G.voltMsg[0]) { L.left += S(14); L.right -= S(14); notice(L, G.voltMsgKind, G.voltMsg); L.left -= S(14); L.right += S(14); }
    }
    L.y += S(10);
    bool changed = G.dCore[i] != G.aCore[i] || G.dMem[i] != G.aMem[i] || (g.canPower && G.dPow[i] != G.aPow[i]);
    int bx = L.left + S(14);
    if (t.phase == 0) {
        bx += button(bx, L.y, L"Apply and test", H_TUNE_APPLY, 0, true, changed && G.os.elevated && gpu_tune_ok(i)) + S(8);
        if (g.canOffsets && g.vtKind < VT_AMD) bx += button(bx, L.y, L"Use recommended start", H_TUNE_REC, 0, false, true) + S(8);
        button(bx, L.y, L"Reset to defaults", H_TUNE_RESET, 0, false, G.os.elevated && gpu_tune_ok(i));
        L.y += S(46);
    }
    L.left += S(14); L.right -= S(14);
        if (t.phase == 1) {
            RECT box = R(L.left, L.y, L.right, L.y + S(118)); fill(box, C_FIELD); frame(box, C_LINE);
            text(L"Testing stability", R(box.left + S(14), box.top + S(10), box.right, box.top + S(32)), F_BODYB, C_INK);
            RECT bar = R(box.left + S(14), box.top + S(40), box.right - S(14), box.top + S(48));
            rrect(bar, S(4), C_PARKED, C_PARKED);
            rrect(R(bar.left, bar.top, bar.left + (int)((bar.right - bar.left) * dclamp(t.elapsed / 60.0, 0, 1)), bar.bottom), S(4), C_SIGNAL, C_SIGNAL);
            wchar_t s1[200]; WB w(s1, 200);
            w.u((u64)(60 - (int)t.elapsed)).s(L" s left.  Now: ").th(l.coreMHz).s(L" MHz, ").u(l.tempC).s(L" \x00B0" L"C, ").f(l.powerMW / 1000.0, 0).s(L" W, ").u(l.loadPct).s(L"% load");
            text(s1, R(box.left + S(14), box.top + S(56), box.right - S(14), box.top + S(76)), F_SMALL, C_INK);
            text(L"Run a game or benchmark now so the test happens under load.", R(box.left + S(14), box.top + S(78), box.right - S(160), box.top + S(98)), F_SMALL, C_MUTED);
            button(box.right - S(14) - (text_w(L"Cancel and revert", F_SMALLB) + S(20)), box.top + S(76), L"Cancel and revert", H_TUNE_CANCEL, 0, false, true, true);
            L.y = box.bottom + S(12);
        } else if (t.phase == 2) {
            RECT box = R(L.left, L.y, L.right, L.y + S(116)); fill(box, C_FIELD); frame(box, C_LINE);
            text(L"Test passed. Keep these settings?", R(box.left + S(14), box.top + S(10), box.right, box.top + S(32)), F_BODYB, C_INK);
            wchar_t s1[220]; WB w(s1, 220); w.s(L"Reverting in ").u((u64)(t.confirmLeft < 0 ? 0 : (int)(t.confirmLeft + 0.5))).s(L" seconds if there's no answer. Peak temperature ").u(t.peakTemp).s(L" \x00B0" L"C.");
            text(s1, R(box.left + S(14), box.top + S(34), box.right - S(14), box.top + S(54)), F_SMALL, C_MUTED);
            if (t.loadN && t.loadHigh * 2 < t.loadN)
                text(L"The GPU was mostly idle during the test, so it proves little.", R(box.left + S(14), box.top + S(52), box.right - S(14), box.top + S(70)), F_SMALLB, C_WARN);
            int kx = box.left + S(14);
            kx += button(kx, box.top + S(74), L"Keep settings", H_TUNE_KEEP, 0, true, true) + S(8);
            button(kx, box.top + S(74), L"Revert", H_TUNE_REVERT, 0, false, true);
            L.y = box.bottom + S(12);
        }
        if (t.msg[0] && t.phase == 0) notice(L, t.msgKind, t.msg);
        if (g.canOffsets) {
            if (g_tuneKept < 0) g_tuneKept = ini_int(L"gpu_tune", L"everKept", 0); int kept = g_tuneKept;   // the guide stays on the card until a first test has passed and been kept
            (kept ? para : para_card)(L, g.vtKind >= VT_AMD ? L"Finding your best offset: start at 0 and click Apply and test with a game running. If it passes, add 25 MHz and test again. The first time a test fails or a game crashes, go back one step. Clock offsets leave voltage alone, so the card's own protections still apply."
                  : L"Finding your best offset: start at the bottom of the green window and click Apply and test with a game running. If it passes, add 25 MHz and test again. The first time a test fails or a game crashes, go back one step. Voltage stays stock, so the card's own protections still apply.", C_MUTED, F_SMALL);
        }
    L.left -= S(14); L.right += S(14);
    // the card's facts, below the controls they explain
    hline(L.left + S(14), L.right - S(14), L.y, C_LINESOFT); L.y += S(10);
    {
        Fields F; fields_begin(F, L, 6);
        wchar_t f1[64], f2[64], f3[64];
        { WB w(f1, 64); if (g.maxCoreMHz) { w.th(g.maxCoreMHz).s(L" MHz"); if (G.aCore[i]) w.s(L" \x2192 ").th((u64)((int)g.maxCoreMHz + G.aCore[i])).s(L" MHz"); } else w.s(L"Not reported"); }
        field(F, 2, L"Top boost clock", f1, g.maxCoreMHz ? 0 : V_NEEDS);
        wcopy(f2, 64, g.vtKind == VT_AMD ? L"AMD driver (ADL Overdrive8)" : g.vtKind == VT_INTEL ? L"Intel driver (IGCL)" : g.offsetsVia == 2 ? L"NVAPI (as MSI Afterburner)" : g.offsetsVia == 1 ? L"NVML" : L"Locked by the driver");
        field(F, 2, L"Clock changes go through", f2, g.offsetsVia ? 0 : V_NEEDS);
        if (g.vtKind >= VT_AMD) { WB w(f3, 64); w.signed_(g.coreOffMin).s(L" to ").signed_(g.coreOffMax).s(L" MHz"); field(F, 2, L"Driver's core range", f3); }
        else { WB w(f3, 64); w.signed_(rec.coreLo).s(L" to ").signed_(rec.coreHi).s(L" MHz"); field(F, 2, L"Recommended core window", f3); }
        fields_end(F);
    }
    card_end(L, top);
    if (!busy) lock_card(L, i);
}

// ---- stress test (CPU tuning tab) ----
static const wchar_t* const kStressLen[3] = {L"1 minute", L"5 minutes", L"Until I stop"};
static const int kStressSecs[3] = {60, 300, 0};
// Clock across the cores right now: full mode's exact per-core clocks, else the driver-free average.
static double stress_now_mhz() {
    if (G.fl.clocksOk) {
        double sum = 0; int n = 0;
        for (int i = 0; i < G.cpu.coreCount; i++) if (G.fl.coreMHz[i] > 0) { sum += G.fl.coreMHz[i]; n++; }
        return n ? sum / n : 0;
    }
    return G.cpuL.ready ? G.cpuL.avgEffMHz : 0;
}
// How long the temperature must stay at or above the limit before the test stops itself.
static const double kStressHotSecs = 5;
// The temperature the test stops at to protect the processor: 95 °C, or 5 below the chip's own limit.
static double stress_limit_c() {
    double lim = 95;
    if (G.full.tjMax >= 80 && G.full.tjMax - 5 < lim) lim = G.full.tjMax - 5;
    return lim;
}
static void stress_finish(const wchar_t* lead, int kind) {
    StressState& s = G.stress;
    stress_stop(); s.on = false;
    WB w(s.msg, 400); w.s(lead);
    if (s.nMHz > 0) {
        double avg = s.sumMHz / s.nMHz;
        w.s(L" Average ").th((u64)iround(avg)).s(L" MHz.");
        if (s.maxMHz > 0 && s.minMHz < 0.85 * s.maxMHz)
            w.s(L" The clock fell to ").th((u64)iround(s.minMHz)).s(L" MHz under sustained load, so the processor is limiting itself (heat or power).");
        else w.s(L" The clock held steady.");
    }
    if (s.peakTemp > 0) w.s(L" Hottest ").u((u64)iround(s.peakTemp)).s(L" \x00B0" L"C.");
    if (s.hot.spikes)
        w.s(L" Ignored ").u((u64)s.hot.spikes).s(s.hot.spikes == 1 ? L" package reading" : L" package readings")
         .s(L" over the limit (up to ").u((u64)iround(s.hot.spikePkg)).s(L" \x00B0" L"C) while the hottest core read ")
         .u((u64)iround(s.hot.spikeCore)).s(L" \x00B0" L"C.");
    if (!G.fl.ok) w.s(L" Full mode shows temperatures and exact clocks.");
    s.msgKind = kind;
}
static void stress_begin() {
    StressState& s = G.stress;
    if (s.on) return;
    if (G.bench.phase || G.stab.on || G.at.on) { WB w(s.msg, 400); w.s(L"Stop the other test first."); s.msgKind = 3; return; }
    int sel = s.lenSel; mem_zero(&s, sizeof s); s.lenSel = sel;
    int threads = G.cpu.threads > 0 ? G.cpu.threads : 1;
    stress_start(threads);
    if (!stress_running()) { WB w(s.msg, 400); w.s(L"Couldn't start the test threads."); s.msgKind = 3; return; }
    s.on = true; s.threads = threads; s.total = kStressSecs[sel]; s.minMHz = 1e9;
    crash_step("stress start", threads);
}
static void stress_tick(double dt) {
    StressState& s = G.stress;
    if (!s.on) return;
    if (G.minimized || (G.tab != T_TESTS && G.tab != T_CPUTUNE && G.tab != T_CPU && G.tab != T_SENSORS && G.tab != T_TEMPS)) {
        stress_finish(L"Stopped because you left the CPU and temperature tabs.", 1); return;
    }
    s.elapsed += dt;
    double mhz = stress_now_mhz();
    // Protective stop: see stress_hot_step in stress.h.
    double lim = stress_limit_c();
    bool hp = G.fl.pkgTempOk, hc = G.fl.coreTempOk && G.fl.hottestCore >= 0;
    double pkg = G.fl.pkgTemp, core = G.fl.hottest;
    if (hp && pkg > s.peakTemp) s.peakTemp = pkg;
    if (hc && core > s.peakTemp) s.peakTemp = core;
    if (stress_hot_step(s.hot, hp, pkg, hc, core, lim, dt, kStressHotSecs)) {
        WB w(s.msg, 400); w.s(L"Stopped to protect the processor: ");
        if (hp) w.s(L"package ").u((u64)iround(pkg)).s(L" \x00B0" L"C");
        if (hp && hc) w.s(L", ");
        if (hc) w.s(L"hottest core ").u((u64)iround(core)).s(L" \x00B0" L"C");
        w.s(L", at or above ").u((u64)iround(lim)).s(L" \x00B0" L"C for ").u((u64)iround(s.hot.secs)).s(L" s, after ").u((u64)s.elapsed).s(L" s.");
        stress_stop(); s.on = false; s.msgKind = 3; return;
    }
    if (s.elapsed > 10 && mhz > 0) {   // the first seconds are the clock ramping up, so leave them out
        s.sumMHz += mhz; s.nMHz++;
        if (mhz < s.minMHz) s.minMHz = mhz;
        if (mhz > s.maxMHz) s.maxMHz = mhz;
    }
    if (s.total > 0 && s.elapsed >= s.total) stress_finish(L"Finished.", 2);
}
static void stress_card(Layout& L) {
    StressState& s = G.stress;
    int top; card_begin(L, L"Stress test", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"Loads every logical processor at full power, so you can see temperatures and whether clocks hold. It runs only while you keep it going, on normal Windows threads with no driver. Watch the Temperatures tab during the test.", C_MUTED, F_SMALL);
    if (!s.on) {
        int x = L.left;
        text(L"Length", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
        segmented(x + S(190), L.y + S(2), kStressLen, 3, s.lenSel, H_STRESS_LEN, true);
        L.y += ROW_SEG;
        int bx = L.left;
        button(bx, L.y, L"Start stress test", H_STRESS_START, 0, true, true);
        L.y += S(46);
    } else {
        wchar_t b[260]; WB w(b, 260);
        if (s.total > 0) w.s(L"Running, ").u((u64)(s.total - s.elapsed)).s(L" s left.");
        else w.s(L"Running until you stop it. ").u((u64)s.elapsed).s(L" s so far.");
        double mhz = stress_now_mhz();
        if (mhz > 0) w.s(L" Now ").th((u64)iround(mhz)).s(L" MHz");
        bool hp = G.fl.pkgTempOk, hc = G.fl.coreTempOk && G.fl.hottestCore >= 0;
        if (hp || hc) {
            w.s(mhz > 0 ? L", " : L" Now ");
            if (hp) w.s(L"package ").u((u64)iround(G.fl.pkgTemp)).s(L" \x00B0" L"C");
            if (hp && hc) w.s(L", ");
            if (hc) w.s(L"hottest core ").u((u64)iround(G.fl.hottest)).s(L" \x00B0" L"C");
            w.s(L". Stops itself if it stays at ").u((u64)iround(stress_limit_c())).s(L" \x00B0" L"C or more for ").u((u64)kStressHotSecs).s(L" s.");
        } else w.s(L". Temperatures need full mode.");
        para(L, b, C_INK, F_BODY);
        int bx = L.left;
        button(bx, L.y + S(4), L"Stop", H_STRESS_STOP, 0, true, true);
        L.y += S(46);
    }
    if (s.msg[0]) notice(L, s.msgKind, s.msg);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

// ---- Silicon Lottery (CPU tuning tab) ----

// ---- CPU benchmark and before/after reports (CPU tuning tab). See bench.h for the logic and the report text.
static const wchar_t* const kBenchLabels[3] = {L"Before", L"After", L"Other"};
static const double kBenchSingleSecs = 12, kBenchMultiSecs = 22, kBenchSkipSecs = 2;   // the first seconds are the clock ramping up
static bool clip_set(const wchar_t* t);
static void app_ver_a(char* o) { int k = 0; for (; APP_VERSION[k] && k < 15; k++) o[k] = (char)APP_VERSION[k]; o[k] = 0; }
static void bench_load() { if (!G.bench.loaded) { G.bench.nHist = bench_history_load(G.bench.hist, BENCH_MAX); G.bench.loaded = true; } }
static void bench_stop(const wchar_t* lead, int kind) {
    BenchState& b = G.bench; bench_work_stop(); b.phase = 0;
    WB w(b.msg, 500); w.s(lead); b.msgKind = kind;
}
static void bench_begin() {
    BenchState& b = G.bench;
    if (b.phase) return;
    if (G.stress.on || G.bin.on || G.stab.on || G.at.on || G.tune.phase != 0) { WB w(b.msg, 500); w.s(L"Finish or stop the other test first."); b.msgKind = 3; return; }
    int sel = b.labelSel; mem_zero(&b, sizeof b); b.labelSel = sel; b.loaded = false; bench_load();
    mem_zero(&b.cur, sizeof b.cur); b.cur.label = sel; b.cur.when = bench_now(); b.cur.threads = G.cpu.threads > 0 ? G.cpu.threads : 1;
    WideCharToMultiByte(65001, 0, G.cpu.brand, -1, b.cur.cpu, 63, 0, 0); b.cur.cpu[63] = 0;
    bench_work_start(1);
    b.phase = 1; b.phaseStart = GetTickCount64(); b.minMHz = 1e9;
    crash_step("benchmark start", b.cur.threads);
}
static void bench_finish() {
    BenchState& b = G.bench; bench_work_stop(); b.phase = 0;
    if (b.nMHz > 0) { b.cur.mhz = b.sumMHz / b.nMHz; if (b.maxMHz > 0 && b.minMHz < 0.85 * b.maxMHz) b.cur.flags |= BF_THROTTLE; }
    if (b.tOk) { b.cur.tempC = b.peakT; b.cur.flags |= BF_TEMP; }
    if (b.nW > 0) { b.cur.powerW = b.sumW / b.nW; b.cur.flags |= BF_POWER; }
    bool saved = bench_history_add(b.cur); b.loaded = false; bench_load();
    WB w(b.msg, 500); w.s(L"Finished: all threads ").f(b.cur.multi, 1).s(L", one thread ").f(b.cur.single, 1).s(L" (millions of steps per second).");
    if (b.cur.flags & BF_THROTTLE) w.s(L" The clock fell under load, so the processor is limiting itself (heat or power).");
    if (!saved) w.s(L" The result couldn't be saved to the history file.");
    b.msgKind = 2;
    if (b.cur.label == BL_BEFORE) b.labelSel = BL_AFTER;   // the next run is most likely the After
}
static void bench_tick() {
    BenchState& b = G.bench;
    if (!b.phase) return;
    if (G.minimized || G.tab != T_TESTS) { bench_stop(L"Stopped because you left the Tests page.", 1); return; }
    ULONGLONG now = GetTickCount64(); double t = (double)(now - b.phaseStart) / 1000.0;
    if (!b.rateStart && t >= kBenchSkipSecs) { b.rateStart = now; b.cnt0 = bench_work_count(); }
    if (b.phase == 2) {
        double lim = stress_limit_c();
        bool hp = G.fl.pkgTempOk, hc = G.fl.coreTempOk && G.fl.hottestCore >= 0; double pkg = G.fl.pkgTemp, core = G.fl.hottest;
        if (hp && pkg > b.peakT) { b.peakT = pkg; b.tOk = true; }
        if (hc && core > b.peakT) { b.peakT = core; b.tOk = true; }
        if (stress_hot_step(b.hot, hp, pkg, hc, core, lim, 1.0, kStressHotSecs)) {
            WB w(b.msg, 500); w.s(L"Stopped to protect the processor: it stayed at or above ").u((u64)iround(lim)).s(L" \x00B0" L"C. Nothing was saved."); bench_work_stop(); b.phase = 0; b.msgKind = 3; return;
        }
        if (t >= 4) {
            double mhz = stress_now_mhz(); if (mhz > 0) { b.sumMHz += mhz; b.nMHz++; if (mhz < b.minMHz) b.minMHz = mhz; if (mhz > b.maxMHz) b.maxMHz = mhz; }
            double w; if (cpu_power_now(&w) && w > 0) { b.sumW += w; b.nW++; }
        }
    }
    double total = b.phase == 1 ? kBenchSingleSecs : kBenchMultiSecs;
    if (t < total) return;
    double secs = b.rateStart ? (double)(now - b.rateStart) / 1000.0 : 0;
    double rate = secs > 0 ? (double)(bench_work_count() - b.cnt0) * BENCH_BATCH / secs / 1e6 : 0;
    if (rate <= 0) { bench_stop(L"The benchmark couldn't measure anything.", 3); return; }
    if (b.phase == 1) {
        b.cur.single = rate; bench_work_stop();
        bench_work_start(b.cur.threads);
        b.phase = 2; b.phaseStart = GetTickCount64(); b.rateStart = 0; b.cnt0 = 0; b.hot = StressHot(); b.minMHz = 1e9;
        return;
    }
    b.cur.multi = rate; bench_finish();
}
static bool bench_pair(BenchRun*& a, BenchRun*& c) {
    int ib, ia; bench_load();
    if (!bench_pick(G.bench.hist, G.bench.nHist, ib, ia)) return false;
    a = &G.bench.hist[ib]; c = &G.bench.hist[ia]; return true;
}
static void bench_copy() {
    BenchRun *a, *c; if (!bench_pair(a, c)) return;
    static char tx[4000]; OB o(tx, 4000); char ver[16]; app_ver_a(ver); bench_report_text(o, *a, *c, ver);
    static wchar_t wx[4200]; MultiByteToWideChar(65001, 0, tx, -1, wx, 4200);   // the CPU name may carry non-ASCII letters
    static wchar_t wc[4400]; int k = 0; for (int i = 0; wx[i] && k < 4396; i++) { if (wx[i] == L'\n') wc[k++] = L'\r'; wc[k++] = wx[i]; } wc[k] = 0;
    WB w(G.bench.msg, 500); G.bench.msgKind = clip_set(wc) ? 2 : 3;
    w.s(G.bench.msgKind == 2 ? L"Copied. Paste it into a post or a message." : L"Couldn't reach the clipboard.");
}
static void bench_save() {
    BenchRun *a, *c; if (!bench_pair(a, c)) return;
    static char hx[9000]; OB o(hx, 9000); char ver[16]; app_ver_a(ver); bench_report_html(o, *a, *c, ver);
    wchar_t path[300];
    WB w(G.bench.msg, 500);
    if (!o.over && bench_save_file(hx, o.n, L"html", c->when, path, 300)) {
        w.s(L"Saved to ").s(path).s(L". It opens in any browser."); G.bench.msgKind = 2;
        ShellExecuteW(G.hwnd, L"open", path, 0, 0, SW_SHOWNORMAL);
    } else { w.s(L"Couldn't save the report."); G.bench.msgKind = 3; }
}
static const wchar_t* test_busy_reason(bool stress, bool bench, bool stab, bool bin);
static void bench_card(Layout& L) {
    BenchState& b = G.bench; bench_load();
    int top; card_begin(L, L"Benchmark and before/after report", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"Measures what this processor actually gets done: 12 seconds on one thread, then 22 seconds on every thread, with clock, temperature and power noted. Run it as Before, change something (an undervolt, a power limit, a fan curve), run it as After, and OSOVR shows what the change did. Takes about 35 seconds and the PC runs flat out meanwhile.", C_MUTED, F_SMALL);
    if (!b.phase) {
        int x = L.left;
        text(L"Save this run as", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
        segmented(x + S(190), L.y + S(2), kBenchLabels, 3, b.labelSel, H_BENCH_LABEL, true);
        L.y += ROW_SEG;
        button(L.left, L.y, L"Start benchmark", H_BENCH_START, 0, true, !G.stress.on && !G.bin.on);
        L.y += S(46);
        if (const wchar_t* why = test_busy_reason(true, false, false, true)) para_card(L, why, C_MUTED, F_SMALL);
    } else {
        wchar_t s[200]; WB w(s, 200);
        double t = (double)(GetTickCount64() - b.phaseStart) / 1000.0, tot = b.phase == 1 ? kBenchSingleSecs : kBenchMultiSecs;
        w.s(b.phase == 1 ? L"Step 1 of 2, one thread: " : L"Step 2 of 2, every thread: ").u((u64)(t < tot ? tot - t : 0)).s(L" s left.");
        if (b.phase == 2) {
            double mhz = stress_now_mhz(); if (mhz > 0) w.s(L" Now ").th((u64)iround(mhz)).s(L" MHz");
            if (G.fl.pkgTempOk) w.s(mhz > 0 ? L", " : L" Now ").u((u64)iround(G.fl.pkgTemp)).s(L" \x00B0" L"C");
        }
        para(L, s, C_INK, F_BODY);
        button(L.left, L.y + S(4), L"Stop", H_BENCH_STOP, 0, true, true);
        L.y += S(46);
    }
    if (b.msg[0]) notice(L, b.msgKind, b.msg);
    BenchRun *ra, *rc;
    if (!b.phase && bench_pair(ra, rc)) {
        // the two runs side by side, with the change in its own column (the same numbers Copy summary puts in words)
        BenchDelta d = bench_compare(*ra, *rc);
        {   wchar_t h1[40], h2[40]; { WB w(h1, 40); w.s(L"Run 1: ").s(ra->label == BL_BEFORE ? L"Before" : ra->label == BL_AFTER ? L"After" : L"Other"); }
            { WB w(h2, 40); w.s(L"Run 2: ").s(rc->label == BL_BEFORE ? L"Before" : rc->label == BL_AFTER ? L"After" : L"Other"); }
            static const int pct[4] = {34, 22, 22, 22}; static const bool right[4] = {false, true, true, true};
            Table T; table_begin(T, L, 4, pct, right);
            const wchar_t* hdr[4] = {L"Result", h1, h2, L"Change"}; table_row(T, hdr, 1);
            auto sg = [](WB& w, double v, int dec, const wchar_t* unit) { w.c(v >= 0 ? L'+' : 0x2212).f(v >= 0 ? v : -v, dec).s(unit); };
            wchar_t c1[48], c2[48], c3[48];
            { WB a1(c1, 48); a1.f(ra->multi, 1); WB a2(c2, 48); a2.f(rc->multi, 1); WB a3(c3, 48); sg(a3, d.multiPct, 1, L"%"); a3.s(d.multiPct > 2 ? L" faster" : d.multiPct < -2 ? L" slower" : L" same");
              const wchar_t* r[4] = {L"Score, all threads", c1, c2, c3}; table_row(T, r, 0); }
            { WB a1(c1, 48); a1.f(ra->single, 1); WB a2(c2, 48); a2.f(rc->single, 1); WB a3(c3, 48); sg(a3, d.singlePct, 1, L"%");
              const wchar_t* r[4] = {L"Score, one thread", c1, c2, c3}; table_row(T, r, 0); }
            if (ra->mhz > 0 || rc->mhz > 0) {
                WB a1(c1, 48); if (ra->mhz > 0) { a1.th((u64)iround(ra->mhz)).s(L" MHz"); if (ra->flags & BF_THROTTLE) a1.s(L" *"); } else a1.c(0x2014);
                WB a2(c2, 48); if (rc->mhz > 0) { a2.th((u64)iround(rc->mhz)).s(L" MHz"); if (rc->flags & BF_THROTTLE) a2.s(L" *"); } else a2.c(0x2014);
                WB a3(c3, 48); if (ra->mhz > 0 && rc->mhz > 0) sg(a3, d.mhzPct, 1, L"%"); else a3.c(0x2014);
                const wchar_t* r[4] = {L"Clock under load", c1, c2, c3}; table_row(T, r, 0); }
            {   WB a1(c1, 48); if (ra->flags & BF_TEMP) a1.f(ra->tempC, 0).s(L" \x00B0" L"C"); else a1.c(0x2014);
                WB a2(c2, 48); if (rc->flags & BF_TEMP) a2.f(rc->tempC, 0).s(L" \x00B0" L"C"); else a2.c(0x2014);
                WB a3(c3, 48); if (d.temp) sg(a3, d.tempDiff, 0, L" \x00B0" L"C"); else a3.c(0x2014);
                const wchar_t* r[4] = {L"Peak temperature", c1, c2, c3}; table_row(T, r, 0); }
            {   WB a1(c1, 48); if (ra->flags & BF_POWER) a1.f(ra->powerW, 1).s(L" W"); else a1.c(0x2014);
                WB a2(c2, 48); if (rc->flags & BF_POWER) a2.f(rc->powerW, 1).s(L" W"); else a2.c(0x2014);
                WB a3(c3, 48); if (d.power) sg(a3, d.powerPct, 0, L"%"); else a3.c(0x2014);
                const wchar_t* r[4] = {L"Package power", c1, c2, c3}; table_row(T, r, 0); }
            if (d.power) {
                WB a1(c1, 48); a1.f(ra->multi / ra->powerW, 1); WB a2(c2, 48); a2.f(rc->multi / rc->powerW, 1); WB a3(c3, 48); sg(a3, d.effPct, 0, L"%");
                const wchar_t* r[4] = {L"Score per watt", c1, c2, c3}; table_row(T, r, 0); }
            table_end(T);
        }
        {   wchar_t m[260]; WB w(m, 260); char st[40]; wchar_t sw[40];
            w.s(L"Run 1 "); { OB o(st, 40); bench_stamp(o, ra->when); st[o.n < 39 ? o.n : 39] = 0; MultiByteToWideChar(65001, 0, st, -1, sw, 40); } w.s(sw);
            w.s(L", run 2 "); { OB o(st, 40); bench_stamp(o, rc->when); st[o.n < 39 ? o.n : 39] = 0; MultiByteToWideChar(65001, 0, st, -1, sw, 40); } w.s(sw).c('.');
            if ((ra->flags | rc->flags) & BF_THROTTLE) w.s(L" * The clock fell under load in that run (heat or power).");
            para_card(L, m, C_MUTED, F_SMALL); }
        int bx = L.left;
        bx += button(bx, L.y, L"Copy summary", H_BENCH_COPY, 0, true, true) + S(8);
        bx += button(bx, L.y, L"Save report page", H_BENCH_SAVE, 0, false, true) + S(8);
        button(bx, L.y, cf_lbl(L"Clear history", H_BENCH_CLEAR), H_BENCH_CLEAR, 0, cf_armed(H_BENCH_CLEAR), true);
        L.y += S(46);
    } else if (!b.phase && b.nHist == 1) para(L, L"One run is saved. Run it again after a change to compare.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
// ---- Stability test (CPU tuning tab). Logic and wording: stab.h; the checked workers: stab_win.cpp.
static const wchar_t* const kStabLen[3] = {L"2 minutes", L"10 minutes", L"30 minutes"};
static const int kStabSecs[3] = {120, 600, 1800};
static const wchar_t* const kStabLoad[2] = {L"Processor", L"Processor + memory"};
static void stab_text_wide(wchar_t* out, int cap) {
    char tx[700]; OB o(tx, 700); stab_text(o, G.stab.st); tx[o.n < 699 ? o.n : 699] = 0;
    MultiByteToWideChar(65001, 0, tx, -1, out, cap);
}
static void stab_finish(bool byUser) {
    StabUi& u = G.stab;
    if (!u.on) return;
    u64 ce, re, cb, rp; stab_run_counts(&ce, &re, &cb, &rp); stab_errors(u.st, ce, re); u.blocks = cb; u.passes = rp;
    stab_run_stop(); u.on = false; u.done = true;
    int w = whea_count_recent((int)u.st.elapsed + 10); if (w > 0) u.st.whea = w;
    u.verdict = stab_verdict(u.st);
    if (byUser && u.verdict == SV_STABLE) u.verdict = SV_SHORT;   // stopped early by you: only an error result is final
    if (byUser && u.verdict == SV_SHORT && u.st.elapsed >= STAB_MIN_SECS) u.verdict = stab_verdict(u.st);
    stab_text_wide(u.msg, 700);
    u.msgKind = u.verdict == SV_STABLE ? 2 : u.verdict == SV_UNSTABLE ? 3 : 1;
}
static void stab_begin() {
    StabUi& u = G.stab;
    if (u.on) return;
    if (G.stress.on || G.bench.phase || G.bin.on || G.tune.phase != 0) { WB w(u.msg, 700); w.s(L"Finish or stop the other test first."); u.msgKind = 3; return; }
    int ls = u.lenSel, ld = u.loadSel; mem_zero(&u, sizeof u); u.lenSel = ls; u.loadSel = ld;
    stab_reset(u.st); u.total = kStabSecs[ls];
    int threads = G.cpu.threads > 0 ? G.cpu.threads : 1;
    if (!stab_run_start(threads, ld == 1, 1024, &u.ramBytes)) { WB w(u.msg, 700); w.s(L"Couldn't start the test threads."); u.msgKind = 3; return; }
    u.on = true; u.last = GetTickCount64();
    if (ld == 1 && u.ramBytes == 0) { WB w(u.msg, 700); w.s(L"Not enough free memory to test, so only the processor is being tested."); u.msgKind = 1; }
    crash_step("stability test start", threads);
}
static void stab_tick(double dt) {
    StabUi& u = G.stab;
    if (!u.on) return;
    if (G.minimized || (G.tab != T_TESTS && G.tab != T_CPUTUNE && G.tab != T_CPU && G.tab != T_SENSORS && G.tab != T_TEMPS)) { stab_finish(true); WB w(u.msg, 700); w.s(L"Stopped because you left the Tests, CPU and temperature pages. "); { char tx[700]; OB o(tx, 700); stab_text(o, u.st); wchar_t wx[700]; MultiByteToWideChar(65001, 0, tx, -1, wx, 700); w.s(wx); } return; }
    double lim = stress_limit_c();
    bool hp = G.fl.pkgTempOk, hc = G.fl.coreTempOk && G.fl.hottestCore >= 0; double pkg = G.fl.pkgTemp, core = G.fl.hottest;
    double temp = 0; if (hp && pkg > temp) temp = pkg; if (hc && core > temp) temp = core;
    stab_sample(u.st, dt, stress_now_mhz(), temp);
    u64 ce, re, cb, rp; stab_run_counts(&ce, &re, &cb, &rp); stab_errors(u.st, ce, re); u.blocks = cb; u.passes = rp;
    if (stress_hot_step(u.hot, hp, pkg, hc, core, lim, dt, kStressHotSecs)) { u.st.protStop = true; stab_finish(false); return; }
    if (((u64)u.st.elapsed % 60) == 59) { int w = whea_count_recent((int)u.st.elapsed + 10); if (w > 0) u.st.whea = w; }
    if (u.st.elapsed >= u.total) stab_finish(false);
}
static void stab_copy() {
    StabUi& u = G.stab; if (!u.done) return;
    static wchar_t wc[900]; int k = 0; for (int i = 0; u.msg[i] && k < 880; i++) wc[k++] = u.msg[i]; wc[k] = 0;
    wchar_t b[1000]; WB w(b, 1000); w.s(G.cpu.brand).s(L": ").s(wc);
    G.stab.msgKind = clip_set(b) ? G.stab.msgKind : 3;
}
static void stab_card(Layout& L) {
    StabUi& u = G.stab;
    int top; card_begin(L, L"Stability test", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"Answers: \"Does this undervolt or overclock hold up?\" Every thread does calculations twice and compares them, memory is filled with patterns and read back, and Windows hardware errors are counted, while temperature and clock are tracked. The result is Stable, Throttled (running correctly but slowing itself) or Unstable (it made mistakes). It tests the processor and memory, not the graphics card.", C_MUTED, F_SMALL);
    if (!u.on) {
        int x = L.left;
        text(L"Length", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
        segmented(x + S(190), L.y + S(2), kStabLen, 3, u.lenSel, H_STAB_LEN, true);
        L.y += ROW_SEG;
        text(L"Test", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
        segmented(x + S(190), L.y + S(2), kStabLoad, 2, u.loadSel, H_STAB_LOAD, true);
        L.y += ROW_SEG;
        int bx = L.left;
        bx += button(bx, L.y, L"Start stability test", H_STAB_START, 0, true, !G.stress.on && !G.bin.on && !G.bench.phase) + S(8);
        if (u.done) button(bx, L.y, L"Copy result", H_STAB_COPY, 0, false, true);
        if (const wchar_t* why = test_busy_reason(true, true, false, true)) { L.y += ROW_BTN; para_card(L, why, C_MUTED, F_SMALL); L.y -= ROW_BTN; }
        L.y += S(46);
    } else {
        wchar_t b[300]; WB w(b, 300);
        w.s(L"Running, ").u((u64)(u.total > u.st.elapsed ? u.total - u.st.elapsed : 0)).s(L" s left.");
        double mhz = stress_now_mhz(); if (mhz > 0) w.s(L" Clock ").th((u64)iround(mhz)).s(L" MHz");
        if (u.st.peakTemp > 0) w.s(mhz > 0 ? L", hottest " : L" Hottest ").u((u64)iround(u.st.peakTemp)).s(L" \x00B0" L"C");
        w.s(L". Errors so far: ").u(u.st.cpuErr + u.st.ramErr).s(L". Checked ").th(u.blocks).s(L" calculations");
        if (u.ramBytes) w.s(L" and ").u(u.passes).s(L" memory passes over ").u(u.ramBytes >> 20).s(L" MB");
        w.c('.');
        para(L, b, u.st.cpuErr + u.st.ramErr ? C_BAD : C_INK, F_BODY);
        button(L.left, L.y + S(4), L"Stop", H_STAB_STOP, 0, true, true);
        L.y += S(46);
    }
    if (u.msg[0]) notice(L, u.msgKind, u.msg);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
// ======================================================================= one-click tuner
static void at_msg(int kind, const wchar_t* a, const wchar_t* b = 0) { WB m(G.at.msg, 560); m.s(a); if (b) m.c(' ').s(b); G.at.msgKind = kind; }
static bool at_other_busy() { return G.stress.on || G.bench.phase || G.bin.on || G.stab.on || G.tune.phase != 0 || G.pv.t.on; }

// Intel in full mode with limits the BIOS leaves open, and a temperature to watch: the tuner can step the power limit. Otherwise it steps Windows' own settings.
static bool at_pl_possible() {
    if (!(full_on() && G.cpu.isIntel && G.full.haveLimits && G.fl.pkgTempOk)) return false;
    PowerLimits cur = intel_decode_limits(G.full.limitRaw, G.full.powerUnitW);
    return !cur.locked && cur.pl1W < 1000;
}
// -- processor: apply one rung. Rung 0 puts back how the PC was when the tune began.
static int at_cpu_apply(int i) {
    AtUi& a = G.at;
    if (a.route == 1) {
        int e = i == 0 ? full_write_limit_raw(G.full, a.baseLimitRaw) : full_set_limits(G.full, a.val[i], a.val[i]);
        ini_put_hex(L"cpu_limits", L"applied", G.full.limitRaw);
        return e;
    }
    CpuPower w = i == 0 ? a.baseCpu : G.cpuPow;
    if (i > 0) { int boost = a.val[i] / 1000, epp = a.val[i] % 1000; if (G.cpuPow.have[CP_BOOST]) w.ac[CP_BOOST] = (u32)boost; if (G.cpuPow.have[CP_EPP]) w.ac[CP_EPP] = (u32)epp; }
    for (int k = 0; k < CP_COUNT; k++) { w.have[k] = w.have[k] && G.cpuPow.have[k]; w.dc[k] = w.ac[k]; }
    int e = cpu_power_write(w);
    cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow;
    return e;
}
static void at_rung_begin() {
    AtUi& a = G.at; a.rungT = 0; a.measuring = false; a.peakT = 0; a.sumW = 0; a.nW = 0; mem_zero(&a.hot, sizeof a.hot);
    u64 ce, re, cb, rp; stab_run_counts(&ce, &re, &cb, &rp); a.ce0 = ce; a.re0 = re;
}
static void at_cpu_end(bool aborted, const wchar_t* why) {
    AtUi& a = G.at;
    stab_run_stop(); a.on = false; a.done = !aborted;
    if (aborted) {   // everything goes back
        at_cpu_apply(0); a.undoable = false;
        at_msg(1, why); return;
    }
    int n = a.rung;   // rungs measured
    int pick = at_choose(a.goal, a.r, n);
    if (pick != n - 1 || a.r[n - 1].bad != AT_OK) {   // the last rung applied isn't the one to keep
        int e = at_cpu_apply(pick);
        if (e) { at_cpu_apply(0); a.undoable = false; at_msg(3, L"The last change didn't go through, so everything is back as it was."); return; }
    }
    a.chosen = pick; a.undoable = pick != 0;
    const AtRung& b = a.r[0]; const AtRung& c = a.r[pick];
    wchar_t m[560]; WB w(m, 560);
    if (pick == 0) {
        if (a.r[1 < n ? 1 : 0].bad == AT_BAD_ERR && n > 1) w.s(L"The first step made the processor produce wrong answers, so nothing was changed. Your settings are already the safe choice.");
        else if (n > 1 && a.r[1].bad == AT_BAD_HOT) w.s(L"The first step ran too hot, so nothing was changed. Better cooling would let this go further.");
        else w.s(a.goal == AT_FASTER ? L"Nothing to gain: the processor already runs as fast as it can at these settings." : L"Nothing to gain: lowering the limits cost more speed than it saved heat, so nothing was changed.");
        at_msg(1, m);
    } else {
        double gain = at_gain_pct(a.r, pick);
        if (a.goal == AT_FASTER) { w.s(L"Done. ").s(gain >= 0 ? L"+" : L"").f(gain, 1).s(L"% sustained speed"); }
        else { w.s(L"Done. Sustained speed ").f(100.0 + gain, 0).s(L"% of before"); }
        if (b.tempOk && c.tempOk) { double d = c.tempC - b.tempC; w.s(L", peak ").f(d < 0 ? -d : d, 0).s(d < 0 ? L" \x00B0" L"C cooler" : L" \x00B0" L"C hotter"); }
        if (b.wattsOk && c.wattsOk) { double d = c.watts - b.watts; w.s(L", ").f(d < 0 ? -d : d, 0).s(d < 0 ? L" W less power" : L" W more power"); }
        w.s(L". ").s(a.route == 1 ? L"The new limits last until Windows restarts." : L"Saved in your power plan.").s(L" Undo puts it back.");
        at_msg(2, m);
    }
    crash_step("one-click cpu tune done", pick);
}
static void at_cpu_next(int bad) {   // rung a.rung just ended
    AtUi& a = G.at;
    a.r[a.rung].bad = bad; a.rung++;
    if (a.rung < a.n && at_continue(a.goal, a.r, a.rung)) {
        int e = at_cpu_apply(a.rung);
        if (e) { at_cpu_end(false, 0); return; }   // couldn't go further: keep the best so far
        at_rung_begin(); return;
    }
    at_cpu_end(false, 0);
}
static void at_cpu_start() {
    AtUi& a = G.at; if (a.on) return;
    int goal = a.goal; mem_zero(&a, sizeof a); a.goal = goal; a.kind = 1;
    if (!G.os.elevated) { at_msg(0, L"Changing processor settings needs administrator rights. Use Restart as administrator in the status bar."); return; }
    if (at_other_busy()) { at_msg(3, L"Finish or stop the other test first."); return; }
    if (G.onBattery) { at_msg(1, L"Plug in the charger first. On battery the processor is held back, so the test would measure the wrong thing."); return; }
    if (at_pl_possible()) {
        PowerLimits cur = intel_decode_limits(G.full.limitRaw, G.full.powerUnitW);
        int w[AT_MAX]; a.n = at_pl_ladder(goal, iround(cur.pl1W), pl_top(), w);
        for (int i = 0; i < a.n; i++) a.val[i] = w[i];
        a.route = 1; a.baseLimitRaw = G.full.limitRaw;
        ini_put_hex(L"cpu_limits", L"original", G.full.origLimitRaw);
    } else {
        if (!G.cpuPow.have[CP_BOOST] && !G.cpuPow.have[CP_EPP]) { at_msg(1, L"Windows didn't expose the processor power settings on this PC, and the processor's own limits can't be changed here."); return; }
        int cb = G.cpuPow.have[CP_BOOST] ? (int)G.cpuPow.ac[CP_BOOST] : 1, ce = G.cpuPow.have[CP_EPP] ? (int)G.cpuPow.ac[CP_EPP] : 50;
        if (cb == 3) cb = 1; if (cb > 2) cb = 2;
        a.n = 0; for (int k = 0; k < 3; k++) { int v = at_plan_rung(goal, k, cb, ce); if (a.n && v == a.val[a.n - 1]) continue; a.val[a.n++] = v; }
        a.route = 0; a.baseCpu = G.cpuPow;
        if (!G.cpuHaveOrig) { G.cpuOrig = G.cpuPow; G.cpuHaveOrig = true; cpu_orig_save(); }
    }
    if (a.n < 2) { at_msg(1, L"There is no room to change this in the direction you picked: it is already at the end of its range."); return; }
    int threads = G.cpu.threads > 0 ? G.cpu.threads : 1; u64 rb = 0;
    if (!stab_run_start(threads, false, 1024, &rb)) { at_msg(3, L"Couldn't start the test threads."); return; }
    a.on = true; a.rung = 0; at_rung_begin();
    crash_step("one-click cpu tune start", a.n);
}
static void at_cpu_tick(double dt) {
    AtUi& a = G.at;
    if (G.minimized || G.tab != T_CPUTUNE) { at_cpu_end(true, L"Stopped because you left the Processor tuning page. Everything is back as it was."); return; }
    if (G.onBattery) { at_cpu_end(true, L"Stopped because the charger was unplugged. Everything is back as it was."); return; }
    double lim = stress_limit_c();
    bool hp = G.fl.pkgTempOk, hc = G.fl.coreTempOk && G.fl.hottestCore >= 0; double pkg = G.fl.pkgTemp, core = G.fl.hottest;
    double temp = 0; if (hp && pkg > temp) temp = pkg; if (hc && core > temp) temp = core;
    a.rungT += dt;
    u64 ce, re, cb, rp; stab_run_counts(&ce, &re, &cb, &rp);
    if (ce > a.ce0 || re > a.re0) { a.r[a.rung].score = 0; at_cpu_next(AT_BAD_ERR); return; }
    if (stress_hot_step(a.hot, hp, pkg, hc, core, lim, dt, kStressHotSecs)) { a.r[a.rung].score = 0; a.r[a.rung].tempC = temp; a.r[a.rung].tempOk = temp > 0; at_cpu_next(AT_BAD_HOT); return; }
    const double warm = 20, meas = 25;   // seconds: let the clocks settle, then measure
    if (!a.measuring && a.rungT >= warm) { a.measuring = true; a.mT = a.rungT; a.mb0 = cb; }
    if (a.measuring) {
        if (temp > a.peakT) a.peakT = temp;
        double wt; if (cpu_power_now(&wt)) { a.sumW += wt; a.nW++; }
    }
    if (a.measuring && a.rungT >= warm + meas) {
        AtRung& r = a.r[a.rung];
        r.score = (double)(cb - a.mb0) / (a.rungT - a.mT);
        r.tempOk = a.peakT > 0; r.tempC = a.peakT; r.wattsOk = a.nW > 0; r.watts = a.nW ? a.sumW / a.nW : 0;
        at_cpu_next(AT_OK);
    }
}

// -- graphics card: climb the core offset, then the memory offset, while a game keeps the card busy
static bool at_gpu_set(int i, int core, int mem) {   // applies and checks the driver kept it
    GpuInfo& g = G.gpu[i];
    if (nv_set_offsets(g, core, mem)) return false;
    GpuLive chk; mem_zero(&chk, sizeof chk); gpu_sample(g, chk, GL_OFFSETS);
    bool memOk = g.memOffMax <= g.memOffMin || chk.memOff == mem;
    return chk.coreOff == core && memOk;
}
static void at_gpu_publish(int i, int core, int mem) { G.aCore[i] = G.dCore[i] = core; G.aMem[i] = G.dMem[i] = mem; }
static void at_gpu_end(bool aborted, const wchar_t* why) {
    AtUi& a = G.at; int i = a.gpu;
    a.on = false; a.done = !aborted;
    if (aborted) { at_gpu_set(i, a.baseCore, a.baseMem); at_gpu_publish(i, a.baseCore, a.baseMem); a.undoable = false; at_msg(1, why); return; }
    if (!at_gpu_set(i, a.keepCore, a.keepMem)) { at_gpu_set(i, a.baseCore, a.baseMem); at_gpu_publish(i, a.baseCore, a.baseMem); a.undoable = false; at_msg(3, L"The driver refused the final settings, so the card is back as it was."); return; }
    at_gpu_publish(i, a.keepCore, a.keepMem);
    a.undoable = a.keepCore != a.baseCore || a.keepMem != a.baseMem;
    wchar_t m[560]; WB w(m, 560);
    if (!a.undoable) w.s(L"Nothing to gain safely: the first step already failed, so the card stays as it was.");
    else {
        w.s(L"Done. Core ").signed_(a.keepCore).s(L" MHz");
        if (G.gpu[i].memOffMax > G.gpu[i].memOffMin) w.s(L", memory ").signed_(a.keepMem).s(L" MHz");
        w.s(L". Each result was backed off one step from the last that held up. It lasts until the driver or the PC restarts: save a profile in Settings to bring it back. Undo puts the card back.");
    }
    at_msg(a.undoable ? 2 : 1, m);
    crash_step("one-click gpu tune done", a.keepCore);
}
static void at_gpu_stage_begin();
static void at_gpu_stage_done() {   // the current stage climbed as far as it could
    AtUi& a = G.at;
    int pick = at_gpu_pick(a.lastPass);
    if (a.stage == 0) {
        a.keepCore = a.coreVal[pick]; a.stage = 1;
        if (!at_gpu_set(a.gpu, a.keepCore, a.baseMem)) { a.keepCore = a.baseCore; }
        at_gpu_stage_begin();
    } else { a.keepMem = a.memVal[pick]; at_gpu_end(false, 0); }
}
static void at_gpu_stage_begin() {
    AtUi& a = G.at; int i = a.gpu; GpuInfo& g = G.gpu[i];
    if (a.stage == 1) {
        if (g.memOffMax <= g.memOffMin) { a.keepMem = a.baseMem; at_gpu_end(false, 0); return; }
        GpuRec rec = gpu_recommend(g.name, g.laptop);
        int hi = iclamp(rec.memHi, imax(g.memOffMin, -1000), imin(g.memOffMax, 2000));
        a.nMem = at_gpu_ladder(a.baseMem, hi, 100, a.memVal);
        if (a.nMem < 2) { a.keepMem = a.baseMem; at_gpu_end(false, 0); return; }
        a.n = a.nMem;
    } else a.n = a.nCore;
    a.rung = 1; a.lastPass = 0; a.rungT = 0; a.waitT = 0;
    bool ok = a.stage == 0 ? at_gpu_set(i, a.coreVal[1], a.baseMem) : at_gpu_set(i, a.keepCore, a.memVal[1]);
    if (!ok) {   // the driver kept its own clocks: nothing can be tuned
        a.r[1].bad = AT_BAD_DRIVER; at_gpu_stage_done();
    }
}
static void at_gpu_start() {
    AtUi& a = G.at; if (a.on) return;
    int goal = a.goal; mem_zero(&a, sizeof a); a.goal = goal; a.kind = 2;
    int i = G.tuneGpu;
    if (!gpu_tune_ok(i) || !G.gpu[i].canOffsets || G.gpu[i].vtKind >= VT_AMD) { at_msg(1, L"This card's offsets can't be changed from here, so there is nothing to tune."); return; }
    if (!G.os.elevated) { at_msg(0, L"Changing GPU settings needs administrator rights. Use Restart as administrator in the status bar."); return; }
    if (at_other_busy()) { at_msg(3, L"Finish or stop the other test first."); return; }
    GpuInfo& g = G.gpu[i]; GpuRec rec = gpu_recommend(g.name, g.laptop);
    a.gpu = i; a.baseCore = G.aCore[i]; a.baseMem = G.aMem[i];
    int hi = iclamp(rec.coreHi, imax(g.coreOffMin, -300), imin(g.coreOffMax, g.laptop ? 250 : 400));
    a.nCore = at_gpu_ladder(a.baseCore, hi, 15, a.coreVal);
    a.keepCore = a.baseCore; a.keepMem = a.baseMem; a.stage = 0; a.on = true;
    crash_step("one-click gpu tune start", i);
    if (a.nCore < 2) { a.stage = 0; a.lastPass = 0; at_gpu_stage_done(); return; }   // already at the top of the safe window: go on to memory
    at_gpu_stage_begin();
}
static void at_gpu_tick(double dt) {
    AtUi& a = G.at; int i = a.gpu; GpuLive& l = G.gl[i];
    if (!l.ok && l.lastErr) { a.r[a.rung].bad = AT_BAD_DRIVER; at_gpu_set(i, a.stage == 0 ? a.coreVal[a.lastPass] : a.keepCore, a.stage == 0 ? a.baseMem : a.memVal[a.lastPass]); at_gpu_stage_done(); return; }
    if (l.tempC >= 90) { a.r[a.rung].bad = AT_BAD_HOT; at_gpu_set(i, a.stage == 0 ? a.coreVal[a.lastPass] : a.keepCore, a.stage == 0 ? a.baseMem : a.memVal[a.lastPass]); at_gpu_stage_done(); return; }
    if (l.loadPct >= 60) { a.rungT += dt; a.waitT = 0; } else a.waitT += dt;
    if (a.waitT > 300) { at_gpu_end(true, L"Stopped: the card wasn't busy for five minutes, so nothing could be tested. Start a game, then try again. The card is back as it was."); return; }
    if (a.rungT >= 40) {   // this step held up under load
        a.r[a.rung].bad = AT_OK; a.lastPass = a.rung; a.rung++; a.rungT = 0;
        if (a.rung >= a.n) { at_gpu_stage_done(); return; }
        bool ok = a.stage == 0 ? at_gpu_set(i, a.coreVal[a.rung], a.baseMem) : at_gpu_set(i, a.keepCore, a.memVal[a.rung]);
        if (!ok) { a.r[a.rung].bad = AT_BAD_DRIVER; at_gpu_stage_done(); }
    }
}
static void at_stop() {   // the Stop button, leaving the page, closing the app
    AtUi& a = G.at; if (!a.on) return;
    if (a.kind == 1) at_cpu_end(true, L"Stopped. Everything is back as it was.");
    else at_gpu_end(true, L"Stopped. The card is back as it was.");
}
static void at_undo() {
    AtUi& a = G.at; if (a.on || !a.undoable) return;
    if (a.kind == 1) { if (!G.os.elevated) return; int e = at_cpu_apply(0); at_msg(e ? 3 : 1, e ? L"Couldn't put it back." : L"Back to how it was before the tune."); }
    else { if (!G.os.elevated) return; at_gpu_set(a.gpu, a.baseCore, a.baseMem); at_gpu_publish(a.gpu, a.baseCore, a.baseMem); at_msg(1, L"The card is back to how it was before the tune."); }
    a.undoable = false;
}
static void at_tick(double dt) {
    AtUi& a = G.at; if (!a.on) return;
    if (a.kind == 1) at_cpu_tick(dt); else at_gpu_tick(dt);
}


static void autotune_card(Layout& L, int kind) {
    AtUi& a = G.at; bool mine = a.kind == kind, running = a.on && mine;
    int top; card_begin(L, L"One-click tuning", top);
    L.left += S(14); L.right -= S(14);
    if (kind == 1) para(L, L"OSOVR tries the setting a step at a time, running every thread flat out for about 45 seconds per step, and keeps the best one that held up. It stops at the first step that gives wrong answers or runs too hot, and an unplugged charger, a closed page or Stop puts everything back. On Intel in full mode it steps the power limit; on anything else it steps Windows' boost and energy settings.", C_MUTED, F_SMALL);
    else para(L, L"With a game running, OSOVR raises the core clock offset 15 MHz at a time, then the memory offset 100 MHz at a time, giving each step 40 seconds of real load. It stops at the first step where the driver stops answering or the card gets too hot, then keeps the step before the last one that held up, as a margin. Voltage and the power limit are not touched.", C_MUTED, F_SMALL);
    if (!running) {
        int x = L.left;
        if (kind == 1) {
            static const wchar_t* const gl[2] = {L"Faster", L"Cooler and quieter"};
            text(L"Goal", R(x, L.y, x + S(186), L.y + S(34)), F_BODY, C_INK);
            segmented(x + S(190), L.y + S(2), gl, 2, a.goal, H_AT_GOAL, !G.at.on);
            L.y += ROW_SEG;
        }
        bool can = G.os.elevated && !at_other_busy() && !a.on && (kind == 1 ? true : gpu_tune_ok(G.tuneGpu));
        int bw = button(x, L.y, kind == 1 ? L"Tune my processor" : L"Find my best clocks", H_AT_START, 0, true, can);
        if (a.undoable && mine) button(x + bw + S(8), L.y, L"Undo", H_AT_UNDO, 0, false, G.os.elevated);
        L.y += S(46);
        wchar_t m[260]; WB w(m, 260);
        if (kind == 1) { w.s(at_pl_possible() ? L"This PC: Intel power limit, about 3 minutes." : L"This PC: Windows' boost and energy settings, about 2 minutes."); if (G.onBattery) w.s(L" Plug in the charger first."); }
        else { w.s(L"Start a game first and leave it running. Allow 10 to 20 minutes."); }
        para_card(L, m, C_MUTED, F_SMALL);
    } else {
        wchar_t m[260]; WB w(m, 260);
        double total = kind == 1 ? 45.0 : 40.0;
        if (kind == 1) {
            w.s(L"Step ").u((u64)(a.rung + 1)).s(L" of ").u((u64)a.n).s(L": ");
            if (a.route == 1) w.u((u64)a.val[a.rung]).s(a.rung == 0 ? L" W (as it is now)" : L" W"); else if (a.rung == 0) w.s(L"as it is now"); else w.s(L"boost ").s(a.val[a.rung] / 1000 == 2 ? L"aggressive" : L"on").s(L", energy ").u((u64)(a.val[a.rung] % 1000));
        } else {
            w.s(a.stage == 0 ? L"Core clock: step " : L"Memory clock: step ").u((u64)a.rung).s(L" of ").u((u64)(a.n - 1)).s(L", ");
            if (a.stage == 0) w.signed_(a.coreVal[a.rung]).s(L" MHz"); else w.signed_(a.memVal[a.rung]).s(L" MHz");
        }
        text(m, R(L.left, L.y, L.right, L.y + S(26)), F_BODY, C_INK, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS); L.y += S(30);
        double frac = (a.rung + dclamp(a.rungT / total, 0, 1)) / (double)(a.n > 0 ? a.n : 1); if (kind == 2) frac = (a.rung - 1 + dclamp(a.rungT / total, 0, 1)) / (double)(a.n > 1 ? a.n - 1 : 1);
        RECT tr = R(L.left, L.y, L.right, L.y + S(8)); rrect(tr, S(4), C_RAISE, C_EDGE);
        int fw = (int)((tr.right - tr.left) * dclamp(frac, 0, 1)); if (fw > S(8)) rrect(R(tr.left, tr.top, tr.left + fw, tr.bottom), S(4), C_SIGNAL, C_SIGNAL);
        L.y += S(18);
        wchar_t st[240]; WB sw(st, 240);
        if (kind == 2 && a.waitT > 3) sw.s(L"Waiting for a game: the card has to be busy (above 60%) for a step to count.");
        else if (kind == 1) { sw.s(a.measuring ? L"Measuring" : L"Letting the clocks settle").s(L". Temperature "); if (G.fl.pkgTempOk) sw.u((u64)iround(G.fl.pkgTemp)).s(L" \x00B0" L"C"); else sw.s(L"not read"); }
        else { GpuLive& gl = G.gl[a.gpu]; sw.s(L"Card load ").u((u64)gl.loadPct).s(L"%, ").u((u64)gl.tempC).s(L" \x00B0" L"C"); }
        text(st, R(L.left, L.y, L.right, L.y + S(22)), F_SMALL, C_MUTED, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS); L.y += S(28);
        button(L.left, L.y, L"Stop and put it back", H_AT_STOP, 0, false, true);
        L.y += S(46);
    }
    if (mine && !a.on && a.msg[0]) notice(L, a.msgKind, a.msg);
    if (mine && !a.on && kind == 1 && a.done && a.rung > 0) {   // what each step did
        static const int pct[5] = {30, 17, 17, 17, 19}; static const bool rt[5] = {false, true, true, true, false};
        Table T; table_begin(T, L, 5, pct, rt);
        const wchar_t* hdr[5] = {L"Setting", L"Speed", L"Peak temp", L"Power", L"Result"};
        table_row(T, hdr, 1);
        for (int i = 0; i < a.rung; i++) {
            wchar_t c0[56], c1[24], c2[24], c3[24]; const AtRung& r = a.r[i];
            { WB w(c0, 56); if (a.route == 1) { w.u((u64)a.val[i]).s(L" W"); if (i == 0) w.s(L" (before)"); } else if (i == 0) w.s(L"As it was"); else w.s(L"Boost ").s(a.val[i] / 1000 == 2 ? L"aggressive" : L"on").s(L", energy ").u((u64)(a.val[i] % 1000)); }
            { WB w(c1, 24); if (r.bad != AT_OK) w.s(L"\x2014"); else if (i == 0) w.s(L"100%"); else w.f(100.0 + at_gain_pct(a.r, i), 0).c('%'); }
            { WB w(c2, 24); if (r.tempOk) w.u((u64)iround(r.tempC)).s(L" \x00B0" L"C"); else w.s(L"\x2014"); }
            { WB w(c3, 24); if (r.wattsOk) w.u((u64)iround(r.watts)).s(L" W"); else w.s(L"\x2014"); }
            const wchar_t* res = i == a.chosen ? L"Kept" : r.bad == AT_BAD_ERR ? L"Wrong answers" : r.bad == AT_BAD_HOT ? L"Too hot" : L"Held up";
            const wchar_t* cells[5] = {c0, c1, c2, c3, res};
            bool mu[5] = {false, false, false, false, r.bad != AT_OK};
            table_row(T, cells, 0, mu);
        }
        table_end(T);
        L.y += S(8);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static void bin_cleanup() { stress_pin_stop(); stress_stop(); G.bin.on = false; }
static void bin_abort(const wchar_t* why, int kind) {
    BinState& s = G.bin; if (!s.on) return;
    bin_cleanup(); s.have = false;
    WB w(s.msg, 400); w.s(why); s.msgKind = kind;
}
static void bin_fail(const wchar_t* m) { WB w(G.bin.msg, 400); w.s(m); G.bin.msgKind = 3; }
static void bin_begin() {
    BinState& s = G.bin; if (s.on) return;
    mem_zero(&s, sizeof s);
    if (G.stress.on || G.stab.on || G.bench.phase || G.at.on) { bin_fail(L"Stop the other test first."); return; }
    if (G.tune.phase != 0) { bin_fail(L"Wait for the tuning test to finish first."); return; }
    if (!full_on() || !G.fl.clocksOk || G.cpu.coreCount < 1) { bin_fail(L"This needs full mode, which reads each core's clock."); return; }
    int cores = G.cpu.coreCount < BIN_MAX ? G.cpu.coreCount : BIN_MAX;
    s.plan = bin_plan(cores);
    if (!G.cpu.core[0].lpCount || !stress_pin_start(G.cpu.core[0].lp[0])) { bin_fail(L"Couldn't start the test thread."); return; }
    s.on = true; s.stage = 0; s.last = GetTickCount64();
    crash_step("silicon lottery start", cores);
}
static int bin_max_eff() { int m = 0; for (int i = 0; i < G.cpu.coreCount; i++) if (G.cpu.core[i].effClass > m) m = G.cpu.core[i].effClass; return m; }
static void bin_next_stage() {
    BinState& s = G.bin;
    s.stage++; s.t = 0; s.ns = 0;
    if (s.stage < s.plan.cores) {
        if (!G.cpu.core[s.stage].lpCount || !stress_pin_start(G.cpu.core[s.stage].lp[0])) bin_abort(L"Couldn't start the test thread.", 3);
        return;
    }
    stress_pin_stop();
    int th = G.cpu.threads > 0 ? G.cpu.threads : 1;
    stress_start(th);
    if (!stress_running()) bin_abort(L"Couldn't start the all-core load.", 3);
}
static void bin_done() {
    BinState& s = G.bin; int n = s.plan.cores;
    bin_cleanup();
    for (int i = 0; i < n; i++) s.res[i].allMHz = s.allN > 0 ? s.allSum[i] / s.allN : 0;
    s.sum = bin_score(s.res, n); s.resN = n; s.have = s.sum.anyValid;
    WB w(s.msg, 400);
    if (!s.have) { w.s(L"No usable clock readings, so there is nothing to rank."); s.msgKind = 3; return; }
    if (s.sum.basis == BASIS_FLAT) w.s(L"Finished. Every core held the same clock, within measurement noise, so they are all rated Gold. This chip has no standout cores.");
    else w.s(L"Finished.");
    s.msgKind = 2;
}
static void bin_tick() {
    BinState& s = G.bin; if (!s.on) return;
    ULONGLONG now = GetTickCount64(); double dt = (double)(now - s.last) / 1000.0; s.last = now; if (dt > 2) dt = 2;
    if (G.minimized || G.tab != T_TESTS) { bin_abort(L"Stopped because you left the Tests page.", 1); return; }
    if (!full_on() || !G.fl.clocksOk) { bin_abort(L"Stopped: full mode stopped reporting core clocks.", 3); return; }
    s.elapsed += dt; s.t += dt;
    double lim = stress_limit_c();
    bool hp = G.fl.pkgTempOk, hc = G.fl.coreTempOk && G.fl.hottestCore >= 0;
    double pkg = G.fl.pkgTemp, core = G.fl.hottest;
    if (stress_hot_step(s.hot, hp, pkg, hc, core, lim, dt, kStressHotSecs)) {
        wchar_t b[200]; WB w(b, 200); w.s(L"Stopped to protect the processor: ").u((u64)iround(hc ? core : pkg)).s(L" \x00B0" L"C for ").u((u64)iround(s.hot.secs)).s(L" s.");
        bin_abort(b, 3); return;
    }
    int n = s.plan.cores;
    if (s.stage < n) {
        int c = s.stage;
        s.nowMHz = G.fl.coreMHz[c]; s.nowV = G.fl.coreVid[c];
        if (s.ns < BIN_SAMP) {
            s.sT[s.ns] = s.t; s.sM[s.ns] = G.fl.coreMHz[c]; s.sV[s.ns] = G.fl.coreVid[c];
            s.sTmp[s.ns] = G.fl.coreTempOk ? G.fl.coreTemp[c] : 0; s.ns++;
        }
        if (s.t >= s.plan.slice) {
            bin_reduce(s.sT, s.sM, s.sV, s.sTmp, s.ns, s.plan.settle, s.res[c]);
            s.res[c].effClass = G.cpu.core[c].effClass;
            bin_next_stage();
        }
    } else {
        s.nowMHz = stress_now_mhz(); s.nowV = 0;
        if (s.t >= s.plan.settle) {
            for (int i = 0; i < n; i++) s.allSum[i] += G.fl.coreMHz[i];
            s.allN++;
        }
        if (s.t >= s.plan.allCore) bin_done();
    }
}
static COLORREF bin_tier_color(int t) {
    switch (t) { case TIER_PLATINUM: return RGB(176, 226, 255); case TIER_GOLD: return RGB(232, 192, 96); case TIER_SILVER: return RGB(190, 196, 206); default: return RGB(205, 127, 50); }
}
static void bin_core_label(wchar_t* out, int cap, int i) {
    WB w(out, cap); w.s(L"Core ").u((u64)i);
    if (G.cpu.hybrid) w.s(G.cpu.core[i].effClass == bin_max_eff() ? L" (P)" : L" (E)");
}
static void bin_plot(Layout& L) {
    BinState& s = G.bin;
    double xmn = 1e9, xmx = 0, ymn = 1e9, ymx = 0; int pts = 0;
    for (int i = 0; i < s.resN; i++) for (int k = 0; k < s.res[i].nPts; k++) {
        const BinPt& p = s.res[i].pts[k]; pts++;
        if (p.mhz < xmn) xmn = p.mhz; if (p.mhz > xmx) xmx = p.mhz; if (p.volts < ymn) ymn = p.volts; if (p.volts > ymx) ymx = p.volts;
    }
    if (pts < 2) return;
    if (xmx - xmn < 200) { double m = 0.5 * (xmx + xmn); xmn = m - 100; xmx = m + 100; }
    if (ymx - ymn < 0.04) { double m = 0.5 * (ymx + ymn); ymn = m - 0.02; ymx = m + 0.02; }
    int ph = S(190), pl = L.left + S(54), pr = L.right - S(12), pt = L.y + S(8), pb = L.y + ph - S(24);
    rrect(R(L.left, L.y, L.right, L.y + ph), S(8), C_WELL, C_WELLLINE);
    for (int g = 0; g <= 3; g++) {
        int y = pb - (pb - pt) * g / 3; line(pl, y, pr, y, C_WELLLINE, 1);
        wchar_t b[24]; WB w(b, 24); w.f(ymn + (ymx - ymn) * g / 3, 3).s(L" V");
        text(b, R(L.left + S(4), y - S(8), pl - S(4), y + S(8)), F_TINY, C_WELLMUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    }
    { wchar_t b[24]; WB w(b, 24); w.th((u64)iround(xmn)).s(L" MHz"); text(b, R(pl, pb + S(4), pl + S(120), pb + S(20)), F_TINY, C_WELLMUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE); }
    { wchar_t b[24]; WB w(b, 24); w.th((u64)iround(xmx)).s(L" MHz"); text(b, R(pr - S(120), pb + S(4), pr, pb + S(20)), F_TINY, C_WELLMUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE); }
    for (int i = 0; i < s.resN; i++) {
        const BinCore& c = s.res[i]; COLORREF col = bin_tier_color(c.tier); int px = 0, py = 0;
        for (int k = 0; k < c.nPts; k++) {
            int x = pl + (int)((c.pts[k].mhz - xmn) / (xmx - xmn) * (pr - pl));
            int y = pb - (int)((c.pts[k].volts - ymn) / (ymx - ymn) * (pb - pt));
            if (k) line(px, py, x, y, col, 2);
            px = x; py = y;
        }
        for (int k = 0; k < c.nPts; k++) {
            int x = pl + (int)((c.pts[k].mhz - xmn) / (xmx - xmn) * (pr - pl));
            int y = pb - (int)((c.pts[k].volts - ymn) / (ymx - ymn) * (pb - pt));
            circle(x, y, S(3), col, col, 0);
        }
    }
    L.y += ph + S(6);
}
static void binning_card_inner(Layout& L);
// Why a test's Start button is greyed out, in a line under it (0: it isn't).
static const wchar_t* test_busy_reason(bool stress, bool bench, bool stab, bool bin) {
    if (stress && G.stress.on) return L"The stress test is running. Stop it first, since two tests at once measure each other.";
    if (bench && G.bench.phase) return L"The benchmark is running. This can start when it finishes.";
    if (stab && G.stab.on) return L"The stability test is running. This can start when it finishes.";
    if (bin && G.bin.on) return L"Silicon lottery is running. This can start when it finishes.";
    return 0;
}
static void binning_card(Layout& L) {
    binning_card_inner(L);
}
static void binning_card_inner(Layout& L) {
    BinState& s = G.bin;
    int top; card_begin(L, L"Silicon lottery", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"Finds which cores of this chip are the best bins. It loads each core on its own for a few seconds, one after another, reads the clock that core holds (and its voltage where the chip reports one), then loads every core together. It takes about three minutes, runs only while you keep this tab open, and uses plain threads. Needs full mode.", C_MUTED, F_SMALL);
    if (!s.on) {
        wchar_t b[200]; { BinPlan p = bin_plan(G.cpu.coreCount < BIN_MAX ? G.cpu.coreCount : BIN_MAX); WB w(b, 200); w.s(L"Takes about ").u((u64)iround(p.total / 60.0 + 0.4)).s(L" min for ").u((u64)G.cpu.coreCount).s(L" cores. Stops itself if the processor reaches ").u((u64)iround(stress_limit_c())).s(L" \x00B0" L"C."); }
        para(L, b, C_INK, F_BODY);
        bool ok = full_on() && G.fl.clocksOk && !G.stress.on && G.tune.phase == 0;
        button(L.left, L.y, s.have ? L"Run again" : L"Start the scan", H_BIN_START, 0, true, ok);
        L.y += S(46);
        if (!ok) {   // say why the button is grey
            const wchar_t* why = !full_on() ? L"Needs full mode, which reads each core's own clock through PawnIO. Use Change mode in the status bar."
                               : !G.fl.clocksOk ? L"Waiting for the first per-core clock readings."
                               : G.stress.on ? L"The stress test is running. Stop it first."
                               : L"A graphics card test is running. This can start when it finishes.";
            para_card(L, why, C_MUTED, F_SMALL);
        }
    } else {
        wchar_t b[260]; WB w(b, 260);
        int n = s.plan.cores;
        if (s.stage < n) {
            wchar_t nm[32]; bin_core_label(nm, 32, s.stage);
            w.s(L"Testing ").s(nm).s(L", ").u((u64)(s.stage + 1)).s(L" of ").u((u64)n).s(L".");
        } else w.s(L"All cores together.");
        w.s(L" About ").u((u64)(s.plan.total > s.elapsed ? s.plan.total - s.elapsed : 0)).s(L" s left.");
        if (s.nowMHz > 0) { w.s(L" Now ").th((u64)iround(s.nowMHz)).s(L" MHz"); if (s.nowV > 0) w.s(L", ").f(s.nowV, 3).s(L" V"); w.c('.'); }
        para(L, b, C_INK, F_BODY);
        double fr = s.plan.total > 0 ? s.elapsed / s.plan.total : 0; if (fr > 1) fr = 1;
        RECT tr = R(L.left, L.y, L.right, L.y + S(8));
        rrect(tr, S(4), C_WELL, C_WELLLINE);
        if (fr > 0.01) rrect(R(tr.left, tr.top, tr.left + (int)((tr.right - tr.left) * fr), tr.bottom), S(4), C_SIGNAL, C_SIGNAL);
        L.y += S(18);
        button(L.left, L.y, L"Cancel", H_BIN_STOP, 0, true, true);
        L.y += S(46);
    }
    if (s.msg[0]) notice(L, s.msgKind, s.msg);
    if (!s.on && s.have) {
        int n = s.resN; bool amd = !G.cpu.isIntel;
        const wchar_t* basis = s.sum.basis == BASIS_BOTH ? L"Ranked by the clock each core held, with voltage as a tie-breaker." :
                               s.sum.basis == BASIS_VID ? L"Every core held the same clock, so they are ranked by voltage (lower is better)." :
                               s.sum.basis == BASIS_CLOCK ? L"Ranked by the clock each core held. This chip doesn't report a per-core voltage." : L"";
        if (basis[0]) para(L, basis, C_MUTED, F_SMALL);
        // Golden core map
        int tw = S(160), th = S(96), gap = S(8);
        int cols = (L.right - L.left + gap) / (tw + gap); if (cols < 1) cols = 1;
        for (int i = 0; i < n; i++) {
            const BinCore& c = s.res[i];
            int cx = L.left + (i % cols) * (tw + gap), cy = L.y + (i / cols) * (th + gap);
            COLORREF col = c.valid ? bin_tier_color(c.tier) : C_LINESOFT;
            rrect(R(cx, cy, cx + tw, cy + th), S(8), C_WELL, col);
            wchar_t b[64]; bin_core_label(b, 64, i);
            text(b, R(cx + S(10), cy + S(6), cx + tw - S(46), cy + S(26)), F_SMALLB, C_WELLINK);
            if (!c.valid) { text(L"No reading", R(cx + S(10), cy + S(30), cx + tw - S(8), cy + S(50)), F_SMALL, C_WELLMUTED); continue; }
            { wchar_t r[16]; WB w(r, 16); w.c('#').u((u64)c.rank); text(r, R(cx + tw - S(46), cy + S(6), cx + tw - S(10), cy + S(26)), F_SMALL, C_WELLMUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE); }
            text(bin_tier_name(c.tier), R(cx + S(10), cy + S(26), cx + tw - S(8), cy + S(48)), F_BODYB, col);
            { wchar_t m[64]; WB w(m, 64); w.th((u64)iround(c.sustMHz)).s(L" MHz"); if (c.vid > 0) w.s(L"  ").f(c.vid, 3).s(L" V"); text(m, R(cx + S(10), cy + S(48), cx + tw - S(8), cy + S(66)), F_SMALL, C_WELLINK); }
            if (amd) { wchar_t o[40]; WB w(o, 40); w.s(L"Curve Optimizer ").signed_(bin_co_counts(c.tier)); text(o, R(cx + S(10), cy + S(68), cx + tw - S(8), cy + S(88)), F_SMALL, C_WELLMUTED); }
            else if (c.allMHz > 0) { wchar_t o[40]; WB w(o, 40); w.s(L"All-core ").th((u64)iround(c.allMHz)).s(L" MHz"); text(o, R(cx + S(10), cy + S(68), cx + tw - S(8), cy + S(88)), F_SMALL, C_WELLMUTED); }
        }
        L.y += ((n + cols - 1) / cols) * (th + gap) + S(4);
        bool anyPts = false; for (int i = 0; i < n; i++) if (s.res[i].nPts >= 1) anyPts = true;
        if (anyPts) {
            text(L"Voltage against clock, one line per core. At the same clock, lower is better.", R(L.left, L.y, L.right, L.y + S(22)), F_SMALL, C_MUTED); L.y += S(24);
            bin_plot(L);
        }
        if (amd) {
            para(L, L"The Curve Optimizer offsets above are starting points, in counts (each is a few millivolts), for the Per Core setting in BIOS (Curve Optimizer) or in Ryzen Master. OSOVR can't set them. After changing them, run a long stress test and some light-load use, and back off by 2 to 5 counts on any crash, restart or hardware error. The core numbers follow Windows' order, which matches BIOS order on Ryzen.", C_INK, F_SMALL);
        } else {
            int w = bin_intel_mv(bin_weakest_tier(s.res, n));
            wchar_t b[420]; WB t(b, 420);
            t.s(L"Intel chips take one core voltage offset for all cores, so the weakest core sets the limit. A starting point for this chip is ").signed_(w).s(L" mV, in BIOS or Intel XTU. Many newer Intel chips lock undervolting, in which case it can't be changed. OSOVR can't set it. Test for stability after changing it and back off if anything crashes.");
            para(L, b, C_INK, F_SMALL);
        }
        para(L, L"This ranks the cores of this one chip against each other. It doesn't compare the chip with others, and it can't measure how far a core can really be undervolted. Only a stability test on each core shows that, and undervolting too far can crash or silently corrupt data.", C_MUTED, F_SMALL);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

// ---- temperatures tab ----
// The graphics card the temperature graph follows: an NVIDIA card first, then a discrete card Windows reads.
static int temp_gpu() {
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].nv) return i;
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].kmt && !G.gpu[i].integrated && (G.gl[i].have & GV_TEMP)) return i;
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].kmt && (G.gl[i].have & GV_TEMP)) return i;
    return -1;
}
static float temps_now() { return (float)((double)(GetTickCount64() - G.thStart) / 1000.0); }
static bool temp_ok(double v) { return v > 5 && v < 130; }   // anything else is a misread, not a temperature
// The CPU temperature from the laptop's own firmware (Dell), when full mode isn't reading the processor.
static bool fw_cpu_temp(double* v) {
    const BoardSensors& bs = G.bs;
    if (bs.state != BSS_OK || GetTickCount64() - bs.tick > (u64)G.interval * 2000 + 1500) return false;
    for (int k = 0; k < bs.tempN; k++) if (weq(bs.temp[k].label, L"CPU") && bs.temp[k].c > 0) { *v = bs.temp[k].c; return true; }
    return false;
}
static void temps_record() {
    TempHistory& h = G.th;
    float t = temps_now(), v[TS_N] = {0, 0, 0}; u8 ok = 0;
    bool full = full_on();
    if (full && G.cpuFresh && G.fl.pkgTempOk && temp_ok(G.fl.pkgTemp)) { v[TS_CPU] = (float)G.fl.pkgTemp; ok |= 1 << TS_CPU; G.thCpuFw = false; }
    else { double f; if (fw_cpu_temp(&f)) { v[TS_CPU] = (float)f; ok |= 1 << TS_CPU; G.thCpuFw = true; } }
    if (full && G.cpuFresh && G.fl.coreTempOk && G.fl.hottestCore >= 0 && temp_ok(G.fl.hottest)) { v[TS_CORE] = (float)G.fl.hottest; ok |= 1 << TS_CORE; }
    int gi = temp_gpu();
    if (gi >= 0 && G.gpuFresh && temp_ok(G.gl[gi].tempC)) { v[TS_GPU] = (float)G.gl[gi].tempC; ok |= 1 << TS_GPU; }
    // "Near the limit" lines: 10 below the processor's own limit, and 85 C for graphics cards (or 5 below
    // the temperature where the card says it starts slowing down).
    float cpuWarn = full && G.full.tjMax > 0 ? (float)(G.full.tjMax - 10) : 90.0f;
    h.warn[TS_CPU] = h.warn[TS_CORE] = cpuWarn;
    h.warn[TS_GPU] = gi >= 0 && G.gpu[gi].kmtTempWarnDC ? (float)G.gpu[gi].kmtTempWarnDC / 10.0f - 5 : 85.0f;
    float dt = h.samples ? t - G.thPrevT : 0;
    if (dt < 0 || dt > 60) dt = 0;   // a gap (sleep, a stall) doesn't count as time at any temperature
    if (G.stress.on) th_span_begin(h, t); else th_span_end(h, t);
    if (ok) { th_add(h, t, v, ok, dt); G.thPrevT = t; }
    /* long-term history: one 5-minute average at a time, appended to the history file */
    {   i64 hn = bench_now();
        if (!G.hloaded) { G.hrecN = hist_file_load(g_hrec, HIST_MAX_RECS); G.hloaded = true; hist_acc_reset(G.hacc, hn); }
        double pw = 0; bool pwOk = G.cpuFresh && full_on() && cpu_power_now(&pw);
        hist_acc_add(G.hacc, (ok & (1 << TS_CPU)) != 0, v[TS_CPU], (ok & (1 << TS_GPU)) != 0, v[TS_GPU], G.cpuFresh && G.cpuL.ready, G.cpuL.totalLoad, pwOk, pw);
        HistRec hr;
        if (hist_acc_take(G.hacc, hn, hr)) {
            if (G.hrecN >= HIST_MAX_RECS) { for (int q = 1; q < HIST_MAX_RECS; q++) g_hrec[q - 1] = g_hrec[q]; G.hrecN--; }
            g_hrec[G.hrecN++] = hr; hist_file_append(hr);
        }
    }
}

// ---- taskbar stats (taskbar_win.cpp): which graphics card, which sections this PC has, and each update's values
static int tb_gpu() {   // NVIDIA first, then a separate card, then any card Windows reads
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].nv) return i;
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].kmt && !G.gpu[i].integrated) return i;
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].kmt) return i;
    return -1;
}
static u32 tb_avail(u32* notes) {
    u32 a = (1u << TB_CPU) | (1u << TB_RAM) | (1u << TB_DISK) | (1u << TB_NET), n = 0;
    double t;
    if (full_on() || fw_cpu_temp(&t)) a |= 1u << TB_CPUTEMP; else n |= TBN_CPUTEMP_FULL;
    int gi = tb_gpu();
    if (gi >= 0) {
        a |= 1u << TB_GPU;
        if (G.gpu[gi].nv || (G.gl[gi].have & GV_TEMP)) a |= 1u << TB_GPUTEMP;
        if (!G.gpu[gi].integrated && G.onBattery) n |= TBN_GPU_BATTERY;
    }
    if (notes) *notes = n;
    return a;
}
// ---- one set of readings each update, shared by the taskbar tiles, remote monitoring and the alerts
static bool live_gpu_wanted() {
    return (G.tbOn && (G.tbMask & ((1u << TB_GPU) | (1u << TB_GPUTEMP)))) || G.rmOn || (G.alOn && (G.alRules & (1u << AL_GPU_HOT))) ||
           (G.ov.on && (G.ov.show & ((1u << OVS_GPUTEMP) | (1u << OVS_GPU))));
}
static float cpu_warn() { return full_on() && G.full.tjMax > 0 ? (float)(G.full.tjMax - 10) : 90.0f; }
static float gpu_warn(int gi) { return gi >= 0 && G.gpu[gi].kmtTempWarnDC ? (float)G.gpu[gi].kmtTempWarnDC / 10.0f - 5 : 85.0f; }
// Alerts: the CPU just under its own limit; a graphics card where it says it starts slowing down, else 88 °C.
static float cpu_alert_limit() { return al_cpu_limit(full_on() ? G.full.tjMax : 0); }
static float gpu_alert_limit(int gi) { return gi >= 0 && G.gpu[gi].kmtTempWarnDC ? (float)G.gpu[gi].kmtTempWarnDC / 10.0f : 88.0f; }
static u64 unix_ms_now() { u64 ft = 0; GetSystemTimeAsFileTime(&ft); return al_unix_ms(ft); }

static void space_read() {   // the Windows drive's free space
    wchar_t win[MAX_PATH]; UINT n = GetSystemWindowsDirectoryW(win, MAX_PATH);
    G.spaceOk = false;
    if (n < 3 || win[1] != ':') return;
    wchar_t root[4] = {win[0], ':', '\\', 0};
    ULONGLONG avail = 0, total = 0, fr = 0;
    if (!GetDiskFreeSpaceExW(root, &avail, &total, &fr) || !total) return;
    G.spaceOk = true; G.spaceFree = avail; G.spaceTotal = total;
    G.spaceDrive[0] = win[0]; G.spaceDrive[1] = ':'; G.spaceDrive[2] = 0;
}

static void alert_fire(int kind, const wchar_t* title, const wchar_t* text, int level);
static SlowOut g_slow; static bool g_slowHave; static ProcList g_slowProcs;   // "why is my PC slow" (slow_run below) feeds the PC running slow alert
static void slow_run();
// A fan request from the dashboard: the same as Apply on the Fans tab, for a card OSOVR can drive.
// One-tap actions from the dashboard (the server has already checked the key, the switches and the link).
static DWORD WINAPI sleep_thread(void*) {
    typedef BYTE (WINAPI *Suspend_t)(BYTE, BYTE, BYTE);
    HMODULE m = LoadLibraryExW(L"powrprof.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32);
    Suspend_t f = m ? (Suspend_t)GetProcAddress(m, "SetSuspendState") : 0;
    if (f) f(FALSE, FALSE, FALSE);   // sleep, not hibernate
    return 0;
}
static void sprof_apply(int p);
static int sprof_live(int p);
static void gp_load();
static void gp_restore(const wchar_t* why);
static void sprof_summary(wchar_t* out, int cap, const SettingsProfile& pr);
static void remote_act_apply(const ActCmd& c) {
    if (!G.rmAct) return;
    if (lv_act_is_power(c.kind) && !G.rmPow) return;
    switch (c.kind) {
    case LA_PROFILE: if (c.v >= 0 && c.v < SPROF_N && G.sprof[c.v].used) { sprof_apply(c.v); G.profSel = c.v; } break;
    case LA_POWER: if (c.v >= 0 && c.v <= 2) cpu_power_mode_set(c.v); break;
    case LA_OVERLAY: G.ov.on = c.v == 1; ov_changed(); break;
    case LA_COMPACT: ov_handheld_preset(G.ov); ov_changed(); break;
    case LA_MEDIA: {   // the keyboard's own media keys: whichever player Windows treats as current responds, exactly as with a keyboard
        static const BYTE vk[4] = { 0xB3 /* play/pause */, 0xB0 /* next */, 0xB1 /* previous */, 0xB2 /* stop */ };
        if (c.v >= 0 && c.v < 4) { keybd_event(vk[c.v], 0, 0, 0); keybd_event(vk[c.v], 0, 2 /* KEYEVENTF_KEYUP */, 0); }
    } break;
    case LA_LOCK: sys_run(0, L"rundll32.exe", L"user32.dll,LockWorkStation", SW_HIDE); break;
    case LA_SLEEP: { DWORD id = 0; HANDLE t = CreateThread(0, 0, sleep_thread, 0, 0, &id); if (t) CloseHandle(t); } break;
    case LA_RESTART: case LA_SHUTDOWN:   // 15 seconds' notice, so someone at the PC (or the phone) can still cancel
        sys_run(0, L"shutdown.exe", c.kind == LA_RESTART ? L"/r /t 15 /c \"OSOVR: restart requested from the dashboard. Cancel with shutdown /a.\""
                                                                         : L"/s /t 15 /c \"OSOVR: shut down requested from the dashboard. Cancel with shutdown /a.\"", SW_HIDE);
        G.actPendKind = c.kind; G.actPendEnd = GetTickCount64() + 15000; break;
    case LA_ABORT: sys_run(0, L"shutdown.exe", L"/a", SW_HIDE); G.actPendKind = 0; break;
    case LA_LAPMODE: if (G.lapOn) { lap_set_mode(c.v); lap_touch(); } break;
    case LA_LAPAUTO: if (G.lapOn) { G.lapAuto = c.v == 1; lap_set_auto(G.lapAuto); settings_save_app(); } break;
    case LA_LAPDESK: if (G.lapOn) lap_set_charge(c.v == 1 ? LAP_CAP_DEFAULT : 100); break;
    }
}
static void remote_fan_apply(const FanCmd& c) {
    if (c.gpu >= 10) {   // a motherboard (Super I/O) fan: fixed or back to the BIOS
        int k = c.gpu - 10;
        if (!G.rmFan || !G.os.elevated || G.sio.state != 1 || !G.sio.canControl || k < 0 || k >= G.sio.fanN || k >= 8) return;
        FanSettings f = G.sioSet[k];
        f.mode = c.mode == 1 ? FAN_FIXED : c.mode == 2 ? FAN_CURVE : FAN_AUTO;
        if (c.mode == 1) f.fixedPct = iclamp(c.pct, SIO_MIN_PCT, 100);
        if (c.mode == 2) { if (c.hasCurve) for (int q = 0; q < CURVE_PTS; q++) { f.curve.t[q] = c.ct[q]; f.curve.p[q] = c.cp[q]; } curve_fix(f.curve, SIO_MIN_PCT); }
        G.sioSet[k] = f; G.sioDraft[k] = f; G.sioSt[k].applied = -1; G.sioLast[k] = -1;
        sio_save(k);
        sio_msg(0, f.mode == FAN_AUTO ? L"Set from the dashboard: the BIOS controls this fan again." : L"Set from the dashboard: OSOVR now drives this fan and hands it back when it closes.");
        fan_control_tick(0);
        return;
    }
    int i = c.gpu;
    if (!G.rmFan || !G.os.elevated || !gpu_fan_ok(i)) return;
    int minP = G.gpu[i].fanMin ? (int)G.gpu[i].fanMin : 30;
    FanSettings f = G.fanSet[i];
    f.mode = c.mode == 1 ? FAN_FIXED : c.mode == 2 ? FAN_CURVE : FAN_AUTO;
    if (c.mode == 1) f.fixedPct = iclamp(c.pct, minP, 100);
    if (f.mode == FAN_CURVE && c.hasCurve) for (int q = 0; q < CURVE_PTS; q++) { f.curve.t[q] = c.ct[q]; f.curve.p[q] = c.cp[q]; }
    if (f.mode == FAN_CURVE) curve_fix(f.curve, minP);
    G.fanSet[i] = f; G.fanDraft[i] = f;
    G.fanLastSet[i] = f.mode == FAN_AUTO ? G.fanLastSet[i] : -2;
    settings_save_fan(i);
    WB m(G.fanMsg, 360); m.s(L"Set from the dashboard: ").s(G.gpu[i].name).s(f.mode == FAN_AUTO ? L", the card's own curve." : f.mode == FAN_CURVE ? L", your fan curve." : L", fixed at ");
    if (f.mode == FAN_FIXED) m.u((u64)f.fixedPct).c('%').c('.');
    G.fanMsgKind = 1;
    fan_control_tick(0);
}
static void hh_update();
// ---- Handheld mode: the battery's wattage and time left, read every second or so while anything shows them
static void hh_update() {
    bool need = G.handheld || G.tab == T_BATTERY || (G.ov.on && ((G.ov.show >> OVS_BATT) & 1));
    if (!need) return;
    u64 now = GetTickCount64();
    if (G.hhRead && now - G.hhRead < 900) return;
    G.hhRead = now;
    HBattery& b = G.hhBat;
    G.hhBatOk = health_battery_live(b);
    SYSTEM_POWER_STATUS ps; mem_zero(&ps, sizeof ps);
    bool psOk = GetSystemPowerStatus(&ps) != 0;
    if (!G.hhBatOk || !psOk) { G.hhHave = false; return; }
    bool charging = (b.powerState & 4) != 0 || (ps.BatteryFlag & 8) != 0, ac = ps.ACLineStatus == 1;
    u32 nowM = b.relative ? 0 : b.nowMWh, fullM = b.relative ? 0 : b.fullMWh;
    int winPct = ps.BatteryLifePercent <= 100 ? (int)ps.BatteryLifePercent : -1;
    int winSecs = ps.BatteryLifeTime != 0xFFFFFFFFu ? (int)ps.BatteryLifeTime : -1;
    hh_step(G.hhE, b.rateOk, b.rateMW, nowM, fullM, winPct, winSecs, charging, ac, now);
    G.hhHave = true;
}
static void live_update() {
    hh_update();
    fps_remote(G.rmOn && remote_running() && remote_fps_wanted());
    bool strip = G.tbOn && taskbar_running(), remote = G.rmOn && remote_running(), al = G.alOn, ovl = G.ov.on;
    if (!strip && !remote && !al && !ovl) return;
    TbFeed f; mem_zero(&f, sizeof f);
    f.avail = tb_avail(&f.notes);
    G.tbAvail = f.avail;
    u32 want = (strip ? G.tbMask : 0) | (remote ? (u32)TB_ALL : 0) | (al ? (1u << TB_CPUTEMP) | (1u << TB_GPUTEMP) : 0);
    if (ovl) {   // what the overlay shows (its frame rate it reads itself)
        u32 o = G.ov.show;
        if ((o >> OVS_CPUTEMP) & 1) want |= 1u << TB_CPUTEMP;
        if ((o >> OVS_CPU) & 1) want |= 1u << TB_CPU;
        if ((o >> OVS_GPUTEMP) & 1) want |= 1u << TB_GPUTEMP;
        if ((o >> OVS_GPU) & 1) want |= 1u << TB_GPU;
        if ((o >> OVS_NET) & 1) want |= 1u << TB_NET;
    }
    want &= f.avail;
    auto put = [&](int s, double v) { f.v[s] = (float)v; f.fresh |= 1u << s; };
    float v = 0; double t = 0, dn = 0, up = 0;
    if ((want >> TB_CPU) & 1 && tb_cpu_load(v)) put(TB_CPU, v);
    if ((want >> TB_CPUTEMP) & 1) {   // the same sources as the Temperatures tab
        if (full_on() && G.cpuFresh && G.fl.pkgTempOk && temp_ok(G.fl.pkgTemp)) put(TB_CPUTEMP, G.fl.pkgTemp);
        else if (fw_cpu_temp(&t)) put(TB_CPUTEMP, t);
    }
    if ((want >> TB_RAM) & 1) { mem_sample(G.mem); if (G.mem.totalB) put(TB_RAM, G.mem.loadPct); }
    int gi = tb_gpu();
    if (gi >= 0 && G.tbGpuRead) {
        const GpuLive& l = G.gl[gi];
        if ((want >> TB_GPU) & 1 && (l.have & GV_LOAD)) put(TB_GPU, l.loadPct);
        if ((want >> TB_GPUTEMP) & 1 && (l.have & GV_TEMP) && temp_ok(l.tempC)) put(TB_GPUTEMP, l.tempC);
    }
    if ((want >> TB_DISK) & 1 && tb_disk_active(v)) put(TB_DISK, v);
    if ((want >> TB_NET) & 1 && tb_net_rates(dn, up)) { f.down = dn; f.up = up; f.fresh |= 1u << TB_NET; }
    f.cpuWarn = cpu_warn(); f.gpuWarn = gpu_warn(gi);
    if (strip) taskbar_feed(f);
    if (ovl) {
        OvFeed of; mem_zero(&of, sizeof of);
        auto take = [&](int tb, int ov, float& dst) { if ((f.fresh >> tb) & 1) { dst = f.v[tb]; of.have |= 1u << ov; } };
        take(TB_CPUTEMP, OV_CPUTEMP, of.cpuT); take(TB_CPU, OV_CPU, of.cpu); take(TB_GPUTEMP, OV_GPUTEMP, of.gpuT); take(TB_GPU, OV_GPU, of.gpu);
        if ((f.fresh >> TB_NET) & 1) { of.down = f.down; of.up = f.up; of.have |= (1u << OV_DOWN) | (1u << OV_UP); }
        if (G.hhHave && G.hhE.pct >= 0) {
            of.have |= 1u << OV_BATT; of.batPct = (float)G.hhE.pct; of.charging = G.hhE.state == 2;
            if (G.hhE.haveW) { of.have |= 1u << OV_WATTS; of.watts = (float)(G.hhE.mW / 1000.0); }
            int m = of.charging ? G.hhE.fullMin : G.hhE.leftMin; of.leftMin = m;
            if (m >= 0 && G.hhE.state != 3) of.have |= 1u << OV_LEFT; else of.leftMin = -1;
        }
        overlay_feed(of);
    }

    if (al) {   // temperatures: a minute at the limit alerts, then quiet for half an hour
        u64 now = GetTickCount64();
        if (G.alRules & (1u << AL_CPU_HOT)) {
            float lim = cpu_alert_limit(), x = f.v[TB_CPUTEMP];
            if (al_temp_step(G.alCpu, (f.fresh >> TB_CPUTEMP) & 1, x, lim, now, 60000, 1800000)) {
                wchar_t b[200]; WB w(b, 200);
                w.s(G.pcName).s(L": the processor has been at ").u((u64)lim).s(L"\x00B0" L"C or more for a minute (now ").u((u64)(x + 0.5f)).s(L"\x00B0" L"C).");
                alert_fire(AL_CPU_HOT, L"CPU too hot", b, 1);
            }
        }
        if (G.alRules & (1u << AL_GPU_HOT)) {
            float lim = gpu_alert_limit(gi), x = f.v[TB_GPUTEMP];
            if (al_temp_step(G.alGpu, (f.fresh >> TB_GPUTEMP) & 1, x, lim, now, 60000, 1800000)) {
                wchar_t b[200]; WB w(b, 200);
                w.s(G.pcName).s(L": the graphics card has been at ").u((u64)lim).s(L"\x00B0" L"C or more for a minute (now ").u((u64)(x + 0.5f)).s(L"\x00B0" L"C).");
                alert_fire(AL_GPU_HOT, L"GPU too hot", b, 1);
            }
        }
    }

    if (remote) {   // what the phone dashboard, scripts and Prometheus read
        { FanCmd fc; if (remote_take_fan(fc)) remote_fan_apply(fc); }
        { ActCmd ac; int guard = 0; while (guard++ < 4 && remote_take_act(ac)) remote_act_apply(ac); }
        if (G.actPendKind && GetTickCount64() > G.actPendEnd + 3000) G.actPendKind = 0;
        static LiveSnap s; mem_zero(&s, sizeof s);
        s.fanAllowed = G.rmFan && G.os.elevated;
        s.actAllowed = G.rmAct; s.actPower = G.rmAct && G.rmPow;
        if (s.actAllowed) {
            int pm = cpu_power_mode_get(); s.actPowerMode = pm >= 0 && pm <= 2 ? pm : -1;
            s.actOverlay = G.ov.on; s.actProfile = G.profSel;
            for (int p = 0; p < SPROF_N && p < LV_PROF; p++) if (G.sprof[p].used) { s.actProf[p].used = true; sprof_summary(s.actProf[p].sum, 120, G.sprof[p]); }
            if (G.actPendKind) { s.actPendingKind = G.actPendKind; u64 now = GetTickCount64(); s.actPendingSecs = G.actPendEnd > now ? (int)((G.actPendEnd - now + 999) / 1000) : 0; }
        }
        for (int k = 0; k < G.gpuN && s.fanN < LV_FANS; k++) {
            if (!gpu_fan_ok(k)) continue;
            LiveFan& lf = s.fan[s.fanN++];
            wcopy(lf.name, 64, G.gpu[k].name); lf.gpu = k; lf.mode = G.fanSet[k].mode; lf.fixed = G.fanSet[k].fixedPct;
            lf.minPct = G.gpu[k].fanMin ? (int)G.gpu[k].fanMin : 30;
            for (int q = 0; q < 5; q++) { lf.ct[q] = G.fanSet[k].curve.t[q]; lf.cp[q] = G.fanSet[k].curve.p[q]; }
            u32 t = 0; for (u32 q = 0; q < G.gpu[k].fanCount; q++) t += G.gl[k].fanPct[q];
            lf.speed = G.gl[k].ok && G.gpu[k].fanCount ? (int)(t / G.gpu[k].fanCount) : -1;
        }
        wcopy(s.pc, 64, G.pcName); wcopy(s.version, 16, APP_VERSION); wcopy(s.cpuName, 64, G.cpu.brand);
        if (gi >= 0) wcopy(s.gpuName, 64, G.gpu[gi].name);
        s.timeMs = unix_ms_now(); s.uptimeSec = GetTickCount64() / 1000; s.interval = G.interval;
        static const int map[6] = {LV_CPU, LV_CPUTEMP, LV_RAM, LV_GPU, LV_GPUTEMP, LV_DISK};   // TB_CPU..TB_DISK
        for (int k = 0; k < 6; k++) if ((f.fresh >> k) & 1) { s.v[map[k]] = f.v[k]; s.have |= 1u << map[k]; }
        if ((f.fresh >> TB_NET) & 1) { s.v[LV_DOWN] = (float)f.down; s.v[LV_UP] = (float)f.up; s.have |= (1u << LV_DOWN) | (1u << LV_UP); }
        if (f.notes & TBN_CPUTEMP_FULL) s.notes |= LVN_CPUTEMP_FULL;
        if (f.notes & TBN_GPU_BATTERY) s.notes |= LVN_GPU_BATTERY;
        if (G.mem.totalB) { s.memTotal = G.mem.totalB; s.memUsed = G.mem.totalB - G.mem.availB; }
        s.cpuWarn = f.cpuWarn; s.gpuWarn = f.gpuWarn;
        SYSTEM_POWER_STATUS ps; mem_zero(&ps, sizeof ps);
        if (GetSystemPowerStatus(&ps) && ps.BatteryFlag != 255 && !(ps.BatteryFlag & 128) && ps.BatteryLifePercent <= 100) {
            s.batOk = true; s.batPct = ps.BatteryLifePercent; s.batCharging = (ps.BatteryFlag & 8) != 0; s.batAc = ps.ACLineStatus == 1;
        }
        if (G.spaceOk) { s.spaceOk = true; wcopy(s.spaceDrive, 4, G.spaceDrive); s.spaceFree = G.spaceFree; s.spaceTotal = G.spaceTotal; }
        for (int k = 0; k < G.st.diskN && s.driveN < LV_DRIVES; k++) {
            const StorDisk& d = G.st.disk[k]; LiveDrive& o = s.drive[s.driveN++];
            wcopy(o.name, 64, d.model); o.health = d.health; o.tempOk = d.tempOk; o.tempC = d.tempC; o.life = d.life;
        }
        s.alertsOn = G.alOn; s.alertsTotal = G.alTotal; s.alerts = G.alLog;
        s.mixAllowed = G.rmMix; s.evtAllowed = G.rmEvt; s.dropAllowed = G.rmDrop; s.scrAllowed = G.rmScreen; s.inpAllowed = G.rmScreen && G.rmInput; s.playOn = G.gsOn; s.playCtl = G.gsCtl; s.playAudio = G.gsAudio; s.playPad = G.gsPad; { int i = 0; for (; G.padLine[i] && i < (int)sizeof s.playLay - 1; i++) s.playLay[i] = G.padLine[i]; s.playLay[i] = 0; }
        { int i = 0; for (; G.mapLine[i] && i < (int)sizeof s.playMap - 1; i++) s.playMap[i] = G.mapLine[i]; s.playMap[i] = 0; }
        for (int k = 0; k < PADPROF_N; k++) { s.profUsed[k] = G.prof[k].used; wcopy(s.profName[k], PADPROF_NAME, G.prof[k].name); } s.profActive = G.profActive; s.pinOn = true; s.fpsState = fps_state(0);
        {   int w = wake_adapter(); s.wakeOk = w >= 0;
            if (w >= 0) { const NetAdapter& a = G.net.a[w]; mem_copy(s.wakeMac, a.mac, 6); s.wakeWired = a.ifType == 6;
                for (int k = 0; k < a.ipN; k++) if (!a.ip[k].v6 && a.ip[k].kind == NK_V4) { wol_bcast(a.ip[k].raw, a.ip[k].prefix, s.wakeBc); break; } } }
        if (G.lapOn && G.rmAct) {   // laptop firmware controls
            LapView lv; lap_view(lv);
            if (lv.state == LAPS_OK && (lv.modeN || lv.chargeOk)) {
                s.lapOk = true; s.lapVendor = lv.vendor; s.lapModeN = lv.modeN; s.lapCur = lv.cur;
                for (int k = 0; k < lv.modeN; k++) s.lapMode[k] = lv.mode[k];
                s.lapChargeOk = lv.chargeOk; s.lapChargeFixed = lv.chargeFixed; s.lapCharge = lv.charge; s.lapAuto = lv.autoOn; s.lapEngaged = lv.autoEngaged;
            }
        }
        { double w = 0; if (cpu_power_now(&w)) { s.wCpuOk = true; s.wCpu = (float)w; } }
        if (gi >= 0) { const GpuLive& gl = G.gl[gi]; if (gl.ok && (gl.have & GV_POWERW) && gl.powerMW) { s.wGpuOk = true; s.wGpu = (float)(gl.powerMW / 1000.0); } }
        if (G.hhHave && G.hhE.state == 1 && G.hhE.haveW) { s.wBatOk = true; s.wBat = (float)(G.hhE.mW / 1000.0); }
        if (G.dell && G.bs.state == BSS_OK) for (int k = 0; k < G.bs.fanN && s.bfanN < LV_BFANS; k++) {
            LiveBoardFan& bf = s.bfan[s.bfanN++]; wcopy(bf.name, 40, G.bs.fan[k].label); bf.rpm = G.bs.fan[k].rpm; bf.maxRpm = G.bs.fan[k].maxRpm;
        }
        // Motherboard fans from the Super I/O chip (full mode): the headers with a fan turning on them
        if (G.sio.state == 1 && G.sioL.ok) for (int k = 0; k < G.sio.fanN && k < 8 && s.bfanN < LV_BFANS; k++) {
            if (G.sioL.rpm[k] <= 0) continue;
            LiveBoardFan& bf = s.bfan[s.bfanN++]; { WB w(bf.name, 40); w.s(L"Fan ").u((u64)(k + 1)); } bf.rpm = G.sioL.rpm[k]; bf.maxRpm = 0;
            if (G.sio.canControl) { bf.ctl = 1; bf.idx = k; bf.mode = G.sioSet[k].mode == FAN_FIXED ? 1 : G.sioSet[k].mode == FAN_CURVE ? 2 : 0;
            for (int q = 0; q < 5; q++) { bf.ct[q] = G.sioSet[k].curve.t[q]; bf.cp[q] = G.sioSet[k].curve.p[q]; } bf.fixed = iclamp(G.sioSet[k].fixedPct, SIO_MIN_PCT, 100); bf.duty = G.sioL.duty[k]; }
        }
        for (int k = 0; k < G.net.n; k++) {   // the router round trip, kept longer than the Network tab keeps it
            const NetAdapter& na = G.net.a[k];
            if (!na.gw4Ok || !na.pingTried || na.pingHistN <= 0) continue;
            if (na.luid != G.pingLuid) { G.pingLuid = na.luid; G.pingHN = 0; G.pingSeen = 0; }
            if (na.pingSent != G.pingSeen) {
                G.pingSeen = na.pingSent;
                if (G.pingHN == LV_PING) { for (int q = 1; q < LV_PING; q++) G.pingH[q - 1] = G.pingH[q]; G.pingHN--; }
                G.pingH[G.pingHN++] = na.pingHist[na.pingHistN - 1];
            }
            s.pingOk = true; wcopy(s.pingName, 64, na.alias); s.pingMs = na.pingHist[na.pingHistN - 1];
            s.pingN = G.pingHN; for (int q = 0; q < G.pingHN; q++) s.ping[q] = G.pingH[q];
            break;
        }
        remote_feed(s);
    }
}

// ---- alerts: a Windows notification, the list in Settings (and on the dashboard), and the phone if set up
typedef HRESULT (WINAPI *QueryUNS_t)(int*);
static int quns_now() {   // what Windows is doing about notifications (QUNS_*): 2 busy, 3 exclusive full screen, 4 presenting, 6 quiet time
    static QueryUNS_t q; static bool tried;
    if (!tried) { tried = true; q = (QueryUNS_t)GetProcAddress(LoadLibraryExW(L"shell32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32), "SHQueryUserNotificationState"); }
    int v = 0; return q && q(&v) == 0 ? v : 0;
}
static void alert_fire(int kind, const wchar_t* title, const wchar_t* text, int level) {
    if (kind >= 0) { al_log_add(G.alLog, unix_ms_now(), kind, title, text); G.alTotal++; }
    bool had = G.trayIcon || G.trayTemp || G.alIcon;
    G.alNoteQuns = quns_now();
    int r = tray_notify(G.hwnd, WM_TRAY, G.inst, had, title, text, level);
    G.alNoteOk = r >= 0; G.alNoteTick = GetTickCount64();
    if (r == 1 && !had) { G.trayTemp = true; G.trayTempUntil = GetTickCount64() + 30000; }
    alerts_push(G.alNtfy ? G.alTopic : 0, G.alDiscord[0] ? G.alDiscord : 0, kind, title, text);   // phone and Discord
    if (!G.minimized) InvalidateRect(G.hwnd, 0, FALSE);
}
// "Wed 22:41" in local time, from seconds since 1601 (UTC)
static void local_when(WB& w, u64 sec) {
    u64 ft = sec * 10000000ull, lt = 0; SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(&ft, &lt) || !FileTimeToSystemTime(&lt, &st)) return;
    static const wchar_t* const day[7] = {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
    w.s(day[st.wDayOfWeek % 7]).c(' ');
    if (st.wHour < 10) w.c('0');
    w.u(st.wHour).c(':'); if (st.wMinute < 10) w.c('0'); w.u(st.wMinute);
}
// Drive health: each drive's verdict is remembered (by its identity), and getting worse alerts once.
static void drive_check() {
    if (!(G.alOn && (G.alRules & ((1u << AL_DRIVE) | (1u << AL_WEAR))))) return;
    for (int k = 0; k < G.st.diskN; k++) {
        const StorDisk& d = G.st.disk[k];
        if (d.health < SH_GOOD || d.health > SH_BAD || d.asleep) continue;
        wchar_t key[16]; { WB w(key, 16); w.c('d').hex(d.sig, 8); }
        int was = ini_int(L"alerts", key, 0);
        if (G.alRules & (1u << AL_WEAR)) if (d.life >= 0 && !d.lifeEstimate) {   // life left falling 5 points from what was last seen
            wchar_t wk[16]; { WB w(wk, 16); w.c('w').hex(d.sig, 8); }
            int base = ini_int(L"alerts", wk, 0), was0 = base;
            bool fire = al_drop_step(base, d.life, 5);
            if (base != was0) ini_put(L"alerts", wk, base);
            if (fire) { wchar_t b[200]; WB w(b, 200); w.s(G.pcName).s(L": ").s(d.model).s(L" has ").u((u64)d.life).s(L"% of its life left, down from ").u((u64)was0).s(L"%."); alert_fire(AL_WEAR, L"Drive wearing", b, 1); }
        }
        if (!(G.alRules & (1u << AL_DRIVE)) || d.health == was) continue;
        ini_put(L"alerts", key, d.health);
        if (d.health > was && d.health >= SH_CAUTION) {
            wchar_t b[200]; WB w(b, 200);
            w.s(G.pcName).s(L": ").s(d.model).s(d.health == SH_BAD ? L" is failing. " : L" needs a look. ").s(d.healthWhy);
            alert_fire(AL_DRIVE, d.health == SH_BAD ? L"Drive failing" : L"Drive health: caution", b, d.health == SH_BAD ? 2 : 1);
        }
    }
}
// Every tick (once a second): free space, crashes and drive health on their own timers.
// ---- the weekly report : a short summary of the last seven days, to the phone and Discord the alerts use
static bool wk_compose(wchar_t* title, int tcap, wchar_t* text, int cap) {
    { WB t(title, tcap); t.s(L"Weekly report: ").s(G.pcName[0] ? G.pcName : L"this PC"); }
    WB w(text, cap);
    i64 now = bench_now(), from = now - 7 * 86400;
    if (!G.hloaded) { G.hrecN = hist_file_load(g_hrec, HIST_MAX_RECS); G.hloaded = true; hist_acc_reset(G.hacc, now); }
    float cpu = -1, gpu = -1; double load = 0; int nl = 0;
    for (int i = 0; i < G.hrecN; i++) {
        const HistRec& r = g_hrec[i]; if (r.t < from) continue;
        if (r.cpuMax > cpu) cpu = r.cpuMax; if (r.gpuMax > gpu) gpu = r.gpuMax;
        if (r.load >= 0) { load += r.load; nl++; }
    }
    if (cpu > 0 || gpu > 0) {
        w.s(L"Hottest this week:");
        if (cpu > 0) w.s(L" processor ").u((u64)(cpu + 0.5f)).s(L"\x00B0" L"C");
        if (cpu > 0 && gpu > 0) w.c(',');
        if (gpu > 0) w.s(L" graphics card ").u((u64)(gpu + 0.5f)).s(L"\x00B0" L"C");
        w.c('.');
        if (nl) w.s(L" Average load ").u((u64)(load / nl + 0.5)).s(L"%.");
        w.s(L"\n");
    } else w.s(L"No temperatures were recorded this week (OSOVR wasn't running).\n");
    {   u64 sec = 0; int kind = 0; wchar_t d[96];
        if (health_newest_crash(7, sec, kind, d, 96) && sec) {
            w.s(kind == EV_BSOD ? L"Crash: a blue screen on " : L"Crash: a restart without shutting down on "); local_when(w, sec);
            if (kind == EV_BSOD && d[0]) w.s(L" (").s(d).c(')');
            w.s(L".\n");
        } else w.s(L"No crashes this week.\n");
    }
    {   int n = 0;
        for (int k = 0; k < G.st.diskN; k++) {
            const StorDisk& d = G.st.disk[k];
            bool bad = d.health == SH_CAUTION || d.health == SH_BAD; bool life = d.life > 0 && d.life <= 100;
            if (!bad && !life) continue;
            w.s(n ? L"; " : L"Drives: ").s(d.model);
            if (bad) w.s(L" needs a look"); else w.s(L" ").u((u64)d.life).s(L"% life left");
            n++;
        }
        if (n) w.s(L".\n");
    }
    w.s(L"Open OSOVR for the details.");
    return true;
}
static void wk_send(bool now) {
    if (!G.alNtfy && !G.alDiscord[0]) { if (now) wcopy(G.wkMsg, 160, L"Set up phone notifications or Discord above first."); return; }
    wchar_t t[64], b[520]; wk_compose(t, 64, b, 520);
    alerts_push(G.alNtfy ? G.alTopic : 0, G.alDiscord[0] ? G.alDiscord : 0, -1, t, b);
    G.wkLast = (u64)bench_now(); ini_put_u64(L"alerts", L"weeklyLast", G.wkLast);
    wcopy(G.wkMsg, 160, now ? L"Sent. It should arrive in a few seconds." : L"");
}
static void wk_tick() {
    if (!G.wkOn || (G.tickN % 60) != 7) return;   // checked once a minute
    u64 now = (u64)bench_now();
    if (!G.wkLast) { G.wkLast = now; ini_put_u64(L"alerts", L"weeklyLast", now); return; }   // the first one a week after turning it on
    if (now - G.wkLast >= 7 * 86400) wk_send(false);
}
static void alerts_tick() {
    u64 now = GetTickCount64();
    // While alerts are on, OSOVR keeps its icon in the notification area: Windows files each alert under
    // it, so one held back during a game or Do not disturb still waits in the notification centre.
    if (G.alOn && !G.trayIcon && !G.alIcon && G.hwnd && (G.tickN % 5) == 1) { G.alIcon = tray_add(G.hwnd, WM_TRAY, G.inst, L"OSOVR: alerts on"); if (G.alIcon) G.trayTemp = false; }
    if (!G.alOn && G.alIcon && !G.trayIcon) { tray_remove(G.hwnd); G.alIcon = false; }
    if (G.trayTemp && now >= G.trayTempUntil && !G.trayIcon && !G.alIcon) { tray_remove(G.hwnd); G.trayTemp = false; }
    if (!G.alOn && !G.rmOn) { G.alDriveWant = false; return; }
    if (now >= G.alNextSpace) {   // every 10 minutes, or every minute while the dashboard shows it
        space_read();
        G.alNextSpace = now + (G.rmOn ? 60000 : 600000);
        if (G.alOn && (G.alRules & (1u << AL_SPACE)) && G.spaceOk && al_space_step(G.alSpace, G.spaceFree, G.spaceTotal, now, 6 * 3600000ull)) {
            wchar_t b[200]; WB w(b, 200);
            w.s(G.pcName).s(L": ").s(G.spaceDrive).s(L" has ").f((double)G.spaceFree / 1e9, G.spaceFree < 10000000000ull ? 1 : 0).s(L" GB free (")
             .f(100.0 * (double)G.spaceFree / (double)G.spaceTotal, 0).s(L"%).");
            alert_fire(AL_SPACE, L"Low disk space", b, 1);
        }
    }
    if (G.alOn && (G.alRules & (1u << AL_TREND)) && G.hloaded && (G.tickN % 60) == 7) {   // history trend, checked about once a minute
        if (G.htrendFor != G.hrecN) { G.htrend = hist_trend(g_hrec, G.hrecN, bench_now()); G.htrendFor = G.hrecN; }
        i64 last = (i64)ini_int(L"alerts", L"trendAt", 0), wall = bench_now();
        if (hist_hotter(G.htrend) && (!last || wall - last >= 7 * 86400 || wall < last)) {
            ini_put(L"alerts", L"trendAt", (int)wall);
            wchar_t b[200]; WB w(b, 200); w.s(G.pcName).s(L" is running hotter than it did over the last few weeks, at the same load. Dust, thermal paste or a fan is the usual cause.");
            alert_fire(AL_TREND, L"Running hotter", b, 1);
        }
    }
    if (G.alOn && (G.alRules & (1u << AL_SLOW)) && (G.tickN % 60) == 23) {   // "why is my PC slow", run quietly once a minute; an alert only when the same cause holds for 3 checks in a row
        static int streak; static wchar_t lastTitle[72]; static ULONGLONG lastFire;
        slow_run();
        if (g_slow.n > 0 && g_slow.f[0].score >= 60) {
            if (streak > 0 && weq(lastTitle, g_slow.f[0].title)) streak++; else streak = 1;
            wcopy(lastTitle, 72, g_slow.f[0].title);
            ULONGLONG nowT = GetTickCount64();
            if (streak >= 3 && (!lastFire || nowT - lastFire > 30ull * 60000)) {
                lastFire = nowT; wchar_t b[460]; WB w(b, 460);
                w.s(G.pcName).s(L": ").s(g_slow.f[0].title).s(L". ").s(g_slow.f[0].text);
                alert_fire(AL_SLOW, L"PC running slow", b, 1);
            }
        } else streak = 0;
    }
    if (G.alOn && (G.alRules & (1u << AL_CRASH))) {   // the event log, every 10 minutes (first 30 s after starting)
        if (!G.alNextCrash) G.alNextCrash = now + 30000;
        if (now >= G.alNextCrash) { alerts_crash_check(); G.alNextCrash = now + 600000; }
        u64 sec = 0; int kind = 0; wchar_t d[96];
        if (alerts_crash_get(G.alCrashSeq, sec, kind, d, 96) && sec > G.alCrashSeen) {
            bool first = G.alCrashSeen == 0;   // never checked before: start from now
            G.alCrashSeen = first ? health_now_sec() : sec;
            settings_save_remote();
            if (!first) {
                wchar_t b[200]; WB w(b, 200);
                if (kind == EV_BSOD) { w.s(G.pcName).s(L" restarted after a blue screen, "); local_when(w, sec); if (d[0]) w.s(L": ").s(d); w.c('.'); }
                else { w.s(G.pcName).s(L" restarted without shutting down properly, "); local_when(w, sec); w.s(L". A power cut, a freeze or a held power button does this too."); }
                alert_fire(AL_CRASH, kind == EV_BSOD ? L"Blue screen" : L"Unexpected restart", b, 2);
            }
        }
    }
    bool drives = (G.alOn && (G.alRules & ((1u << AL_DRIVE) | (1u << AL_WEAR)))) || G.rmOn;   // a storage pass every 30 minutes
    if (!drives) { G.alDriveWant = false; return; }
    if (!G.alNextDrive) G.alNextDrive = now + (G.rmOn ? 3000 : 60000);
    if (!G.alDriveWant && now >= G.alNextDrive) { G.alDriveWant = true; G.alDriveUntil = now + 25000; }
    if (G.alDriveWant && now >= G.alDriveUntil) { G.alDriveWant = false; G.alNextDrive = now + 1800000; drive_check(); }
}

static void two_digits(WB& w, u32 v) { if (v < 10) w.c('0'); w.u(v); }
// Clock time of a moment in the session, from the local time the session started.
static void clock_text(wchar_t* out, int cap, float t, bool secs) {
    const SYSTEMTIME& st = G.thStartLocal;
    u32 x = ((u32)st.wHour * 3600 + st.wMinute * 60 + st.wSecond + (u32)(t + 0.5f)) % 86400;
    WB w(out, cap); two_digits(w, x / 3600); w.c(':'); two_digits(w, x / 60 % 60);
    if (secs) { w.c(':'); two_digits(w, x % 60); }
}
static void duration_text(wchar_t* out, int cap, float sec) {
    u32 s = (u32)(sec + 0.5f); WB w(out, cap);
    if (s >= 3600) { w.u(s / 3600).s(L" h"); if (s / 60 % 60) w.c(' ').u(s / 60 % 60).s(L" min"); }
    else if (s >= 60) { w.u(s / 60).s(L" min"); if (s % 60 && s < 600) w.c(' ').u(s % 60).s(L" s"); }
    else w.u(s).s(L" s");
}

struct TsMeta { const wchar_t* name; COLORREF col; };
static void temp_meta(TsMeta m[TS_N]) {
    m[TS_CPU].name = G.thCpuFw ? L"CPU (laptop sensor)" : L"CPU package"; m[TS_CPU].col = C_SIGNAL;
    m[TS_CORE].name = L"Hottest core"; m[TS_CORE].col = C_ORANGE;
    m[TS_GPU].name = L"Graphics card"; m[TS_GPU].col = RGB(212, 58, 165);
}
static const wchar_t* const kTempRanges[4] = {L"5 min", L"30 min", L"2 hours", L"Session"};
static const float kTempRangeSec[4] = {300, 1800, 7200, 0};
static void temp_window(float* t0, float* t1) {
    float now = G.th.samples ? G.th.lastT : 0, r = kTempRangeSec[iclamp(G.tempRange, 0, 3)];
    *t1 = now; *t0 = r > 0 && now > r ? now - r : 0;
    if (*t1 - *t0 < 60) *t1 = *t0 + 60;   // a fresh session still gets a minute of room
}

// The graph: one line per sensor (with a soft band showing the spread when a pixel covers many readings),
// stress tests shaded, the CPU limit marked, clock times along the bottom, and a guide that follows the mouse.
static void temps_chart(Layout& L, const TsMeta* m, float t0, float t1) {
    RECT c = R(L.left, L.y, L.right, L.y + S(320));
    fill(c, C_FIELD); frame(c, C_LINE);
    RECT pr = R(c.left + S(44), c.top + S(18), c.right - S(18), c.bottom - S(32));
    G.tempPlot = pr;
    int cols = imin(pr.right - pr.left, 1600);
    static ThPt pts[TS_N][1600]; int np[TS_N];
    float lo = 1e9f, hi = -1e9f;
    for (int s = 0; s < TS_N; s++) {
        np[s] = th_query(G.th, s, t0, t1, pts[s], cols);
        for (int k = 0; k < np[s]; k++) { if (pts[s][k].mn < lo) lo = pts[s][k].mn; if (pts[s][k].mx > hi) hi = pts[s][k].mx; }
    }
    // Vertical scale: snug around the readings in view, in tens, at least 30 degrees tall; the CPU limit joins
    // in once the readings get within 20 degrees of it.
    int tj = full_on() ? G.full.tjMax : 0;
    if (lo > hi) { lo = 30; hi = 80; }
    double ylo = dclamp((double)((int)((lo - 5) / 10) * 10), 0, 70), yhi = (double)(((int)(hi + 5) + 9) / 10 * 10);
    if (tj > 0 && hi >= tj - 20) yhi = imax((int)yhi, ((tj + 5) + 9) / 10 * 10);
    if (yhi - ylo < 30) yhi = ylo + 30;
    auto xOf = [&](float t) { return pr.left + (int)((double)(t - t0) / (t1 - t0) * (pr.right - pr.left) + 0.5); };
    auto yOf = [&](double v) { return pr.bottom - (int)((v - ylo) / (yhi - ylo) * (pr.bottom - pr.top) + 0.5); };
    // stress tests, under everything else
    for (int k = 0; k < G.th.spanN; k++) {
        float a = G.th.span[k].t0, b = G.th.span[k].t1 < 0 ? G.th.lastT : G.th.span[k].t1;
        if (b < t0 || a > t1) continue;
        int xa = imax(pr.left, xOf(a)), xb = imin(pr.right, imax(xOf(b), xa + 2));
        fill(R(xa, pr.top, xb, pr.bottom), mix(C_FIELD, C_AMBER, 0.08));
        if (xb - xa > S(70)) text(L"Stress test", R(xa + S(6), pr.top + S(4), xb, pr.top + S(20)), F_TINY, C_AMBER_DIM, DT_LEFT | DT_SINGLELINE);
    }
    // grid and labels
    int step = yhi - ylo > 60 ? 20 : 10;
    for (int g = (int)ylo; g <= (int)yhi; g += step) {
        int y = yOf(g);
        hline(pr.left, pr.right, y, C_LINESOFT);
        wchar_t b[8]; WB w(b, 8); w.u((u64)g).c(0x00B0);
        text(b, R(c.left, y - S(9), pr.left - S(8), y + S(9)), F_SMALL, C_MUTED, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }
    static const int kSteps[] = {60, 120, 300, 600, 900, 1800, 3600, 7200, 10800, 21600, 43200, 86400};
    int span = (int)(t1 - t0), tick = 86400;
    for (int k = 0; k < 12; k++) if ((double)kSteps[k] / span * (pr.right - pr.left) >= S(90)) { tick = kSteps[k]; break; }
    u32 base = (u32)G.thStartLocal.wHour * 3600 + G.thStartLocal.wMinute * 60 + G.thStartLocal.wSecond;
    for (long long a = ((long long)(base + t0) / tick + 1) * tick; a <= (long long)(base + t1); a += tick) {
        float t = (float)(a - (long long)base);
        int x = xOf(t);
        if (x < pr.left + S(16) || x > pr.right - S(16)) continue;
        vline(x, pr.top, pr.bottom, C_LINESOFT);
        wchar_t b[16]; clock_text(b, 16, t, false);
        text(b, R(x - S(40), pr.bottom + S(6), x + S(40), pr.bottom + S(24)), F_SMALL, C_MUTED, DT_CENTER | DT_SINGLELINE);
    }
    if (tj > 0 && tj >= ylo && tj <= yhi) {
        int y = yOf(tj);
        line(pr.left, y, pr.right, y, C_BAD, 1, true);
        wchar_t b[40]; WB w(b, 40); w.s(L"CPU limit ").u((u64)tj).s(L" \x00B0" L"C");
        text(b, R(pr.right - S(200), y - S(18), pr.right - S(4), y - S(2)), F_SMALL, C_BAD, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }
    // A break wherever readings are further apart than a few samples (the app was busy, the PC slept, the
    // sensor wasn't read).
    float gapMax = (float)imax(G.interval * 3, 6);
    { float colSec = (t1 - t0) / cols; if (colSec * 2.5f > gapMax) gapMax = colSec * 2.5f;
      if (!th_raw_covers(G.th, t0) && G.th.bucketSec * 2.5f > gapMax) gapMax = G.th.bucketSec * 2.5f; }
    static POINT poly[3200];
    int order[TS_N] = {TS_GPU, TS_CORE, TS_CPU};
    for (int oi = 0; oi < TS_N; oi++) {   // bands first, so every line stays on top
        int s = order[oi]; const ThPt* p = pts[s];
        for (int k = 0; k < np[s];) {
            int e = k; while (e + 1 < np[s] && p[e + 1].t - p[e].t <= gapMax) e++;
            bool spread = false; for (int q = k; q <= e; q++) if (p[q].mx - p[q].mn >= 1.0f) spread = true;
            if (spread && e > k) {
                int n = 0;
                for (int q = k; q <= e && n < 1600; q++) poly[n++] = {xOf(p[q].t), yOf(p[q].mx)};
                for (int q = e; q >= k && n < 3200; q--) poly[n++] = {xOf(p[q].t), yOf(p[q].mn)};
                HGDIOBJ ob = SelectObject(U.dc, GetStockObject(DC_BRUSH)), op = SelectObject(U.dc, GetStockObject(NULL_PEN));
                SetDCBrushColor(U.dc, mix(C_FIELD, m[s].col, 0.20)); Polygon(U.dc, poly, n);
                SelectObject(U.dc, ob); SelectObject(U.dc, op);
            }
            k = e + 1;
        }
    }
    for (int oi = 0; oi < TS_N; oi++) {
        int s = order[oi]; const ThPt* p = pts[s];
        if (!np[s]) continue;
        HPEN pen = pen_get(PS_SOLID, imax(2, S(2)), m[s].col); HGDIOBJ o = SelectObject(U.dc, pen);
        for (int k = 0; k < np[s];) {
            int e = k; while (e + 1 < np[s] && p[e + 1].t - p[e].t <= gapMax) e++;
            int n = 0;
            for (int q = k; q <= e && n < 1600; q++) poly[n++] = {xOf(p[q].t), yOf(p[q].avg)};
            if (n == 1) { poly[1] = poly[0]; poly[1].x += 1; n = 2; }
            Polyline(U.dc, poly, n);
            k = e + 1;
        }
        SelectObject(U.dc, o);
        const ThPt& last = p[np[s] - 1];
        if (G.th.lastT - last.t <= gapMax) circle(xOf(last.t), yOf(last.avg), S(4), m[s].col, C_FIELD, S(2));
    }
    // the guide under the mouse: time and each reading there
    if (G.mouseX >= pr.left && G.mouseX <= pr.right && G.mouseY >= pr.top && G.mouseY <= pr.bottom && G.th.samples) {
        float t = t0 + (float)(G.mouseX - pr.left) / (pr.right - pr.left) * (t1 - t0);
        if (t <= G.th.lastT + gapMax) {
            int x = G.mouseX;
            vline(x, pr.top, pr.bottom, C_EDGE);
            const ThPt* hit[TS_N]; int nHit = 0;
            for (int s = 0; s < TS_N; s++) {
                hit[s] = 0; float best = gapMax;
                for (int k = 0; k < np[s]; k++) { float d = pts[s][k].t > t ? pts[s][k].t - t : t - pts[s][k].t; if (d <= best) { best = d; hit[s] = &pts[s][k]; } }
                if (hit[s]) { nHit++; circle(xOf(hit[s]->t), yOf(hit[s]->avg), S(4), m[s].col, C_FIELD, S(2)); }
            }
            int bw = S(196), bh = S(30) + nHit * S(20), bx = x + S(14), by = pr.top + S(8);
            if (bx + bw > pr.right) bx = x - S(14) - bw;
            rrect(R(bx, by, bx + bw, by + bh), S(6), C_RAISE, C_EDGE);
            wchar_t tb[16]; clock_text(tb, 16, t, kTempRangeSec[iclamp(G.tempRange, 0, 3)] > 0 && kTempRangeSec[iclamp(G.tempRange, 0, 3)] <= 1800);
            text(tb, R(bx + S(12), by + S(6), bx + bw - S(10), by + S(24)), F_SMALLB, C_INK, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
            int ry = by + S(28);
            for (int s = 0; s < TS_N; s++) {
                if (!hit[s]) continue;
                fill(R(bx + S(12), ry + S(5), bx + S(20), ry + S(13)), m[s].col);
                text(m[s].name, R(bx + S(26), ry, bx + bw - S(60), ry + S(18)), F_SMALL, C_WELLINK, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
                wchar_t vb[24]; WB w(vb, 24); w.u((u64)iround(hit[s]->avg)).s(L" \x00B0" L"C");
                text(vb, R(bx + bw - S(70), ry, bx + bw - S(12), ry + S(18)), F_SMALLB, C_INK, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
                ry += S(20);
            }
        }
    }
    L.y = c.bottom + S(10);
}

// Days since 1970 to month and day (UTC).
static void hist_md(i64 z, int& m, int& d) {
    z += 719468; i64 era = (z >= 0 ? z : z - 146096) / 146097; i64 doe = z - era * 146097; i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100); i64 mp = (5 * doy + 2) / 153; d = (int)(doy - (153 * mp + 2) / 5 + 1); m = (int)(mp < 10 ? mp + 3 : mp - 9);
}
// Long-term temperature history and the "running hotter" comparison (Temperatures tab).
static void history_card(Layout& L) {
    int top; card_begin(L, L"History and trends", top);
    L.left += S(14); L.right -= S(14);
    if (G.hdaysFor != G.hrecN) { G.hdaysN = hist_days(g_hrec, G.hrecN, G.hdays, 30); G.hdaysFor = G.hrecN; }
    if (G.htrendFor != G.hrecN) { G.htrend = hist_trend(g_hrec, G.hrecN, bench_now()); G.htrendFor = G.hrecN; }
    para(L, L"OSOVR keeps a 5-minute average of the processor and graphics temperature for 90 days, in a small file on this PC (%LOCALAPPDATA%\\osovr\\history.log). It compares the last 7 days with the 3 weeks before, at a similar load, so a slow change shows.", C_MUTED, F_SMALL);
    if (G.hdaysN < 2) para(L, L"Not enough days recorded yet to draw a history. Leave OSOVR running (it can stay minimized).", C_INK, F_BODY);
    else {
        RECT c = R(L.left, L.y, L.right, L.y + S(150)); fill(c, C_FIELD); frame(c, C_LINE);
        int pl = c.left + S(40), pr = c.right - S(12), pt = c.top + S(12), pb = c.bottom - S(26);
        float hi = 60; for (int i = 0; i < G.hdaysN; i++) { if (G.hdays[i].cpuMax > hi) hi = G.hdays[i].cpuMax; if (G.hdays[i].gpuMax > hi) hi = G.hdays[i].gpuMax; }
        int top2 = ((int)hi / 10 + 1) * 10, bot = 20;
        for (int t = bot; t <= top2; t += 20) { int y = pb - (pb - pt) * (t - bot) / (top2 - bot); fill_alpha(R(pl, y, pr, y + 1), RGB(255, 255, 255), 22); wchar_t b[8]; WB w(b, 8); w.u((u64)t).c(0x00B0); text(b, R(c.left, y - S(9), pl - S(6), y + S(9)), F_SMALL, C_MUTED, DT_RIGHT | DT_SINGLELINE); }
        int n = G.hdaysN, bw = (pr - pl) / n; if (bw < 2) bw = 2;
        for (int i = 0; i < n; i++) {
            const HistDay& d = G.hdays[i]; int x = pl + (pr - pl) * i / n;
            int bx0 = x + bw / 5, bx1 = x + bw - bw / 5; if (bx1 - bx0 < 2) { bx0 = x; bx1 = x + bw - 1; }   // slim bars with air between the days
            if (d.nCpu) { int h1 = (pb - pt) * ((int)d.cpuAvg - bot) / (top2 - bot), h2 = (pb - pt) * ((int)d.cpuMax - bot) / (top2 - bot); if (h1 < 1) h1 = 1; if (h2 < h1) h2 = h1;
                fill_alpha(R(bx0, pb - h2, bx1, pb - h1), C_SIGNAL, 45); fill_alpha(R(bx0, pb - h1, bx1, pb), C_SIGNAL, 175); }
            if (d.nGpu) { int y = pb - (pb - pt) * ((int)d.gpuAvg - bot) / (top2 - bot); fill(R(x + S(1), y - 1, x + bw - S(1), y + 1), RGB(212, 58, 165)); }
        }
        int m0, d0, m1, d1; hist_md(G.hdays[0].day, m0, d0); hist_md(G.hdays[n - 1].day, m1, d1);
        wchar_t a[24], z[24]; { WB w(a, 24); w.u((u64)m0).c('/').u((u64)d0); } { WB w(z, 24); w.u((u64)m1).c('/').u((u64)d1); }
        text(a, R(pl, pb + S(4), pl + S(80), pb + S(22)), F_SMALL, C_MUTED, DT_LEFT | DT_SINGLELINE); text(z, R(pr - S(80), pb + S(4), pr, pb + S(22)), F_SMALL, C_MUTED, DT_RIGHT | DT_SINGLELINE);
        L.y += S(158);
        {   // a legend under the chart, the same way the graph above shows its lines
            int lx = L.left; int ly = L.y;
            auto key = [&](COLORREF col, int alpha, bool lineKey, const wchar_t* label) {
                if (lineKey) fill(R(lx, ly + S(8), lx + S(12), ly + S(10)), col); else fill_alpha(R(lx + S(2), ly + S(4), lx + S(10), ly + S(14)), col, alpha);
                lx += S(18); text(label, R(lx, ly, lx + text_w(label, F_SMALL) + S(4), ly + S(18)), F_SMALL, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER); lx += text_w(label, F_SMALL) + S(20);
            };
            key(C_SIGNAL, 175, false, L"Processor, daily average"); key(C_SIGNAL, 60, false, L"Processor, daily peak"); key(RGB(212, 58, 165), 255, true, L"Graphics card, daily average");
            L.y += S(26);
        }
    }
    { char tx[500]; OB o(tx, 500); hist_trend_text(o, G.htrend); tx[o.n < 499 ? o.n : 499] = 0; wchar_t wx[520]; MultiByteToWideChar(65001, 0, tx, -1, wx, 520); para(L, wx, hist_hotter(G.htrend) ? C_WARN : C_INK, F_BODY); }
    button(L.left, L.y, cf_lbl(L"Clear history", H_HIST_CLEAR), H_HIST_CLEAR, 0, cf_armed(H_HIST_CLEAR), G.hrecN > 0);
    L.y += S(46);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
static void tab_temps(Layout& L) {
    TempHistory& h = G.th; int gi = temp_gpu();
    TsMeta m[TS_N]; temp_meta(m);
    wchar_t sub[200]; { WB w(sub, 200); w.s(L"Recorded the whole time OSOVR is open, also while it's minimized. ");
      wchar_t a[16], d[32]; clock_text(a, 16, 0, false); duration_text(d, 32, h.samples ? h.lastT : temps_now());
      w.s(L"Recording since ").s(a).s(L", ").s(d).s(L" so far."); }
    heading(L, L"Graph", sub);
    int top; card_begin(L, L"Graph", top);
    L.left += S(14); L.right -= S(14);
    int segW = segmented(L.left, L.y, kTempRanges, 4, G.tempRange, H_TEMP_RANGE, true);
    (void)segW;
    int cw = text_w(L"Save as CSV", F_SMALLB) + S(20);
    button(L.right - cw, L.y + S(2), L"Save as CSV", H_TEMP_CSV, 0, false, h.samples > 0, true);
    L.y += ROW_BTN;
    float t0, t1; temp_window(&t0, &t1);
    temps_chart(L, m, t0, t1);
    // legend with the current readings
    int lx = L.left;
    for (int s = 0; s < TS_N; s++) {
        ThStat st; th_stats(h, s, t0, t1, st);
        if (!st.any && !st.nowOk) continue;
        rrect(R(lx, L.y + S(9), lx + S(10), L.y + S(19)), S(2), m[s].col, m[s].col);
        int nw = text_w(m[s].name, F_SMALL);
        text(m[s].name, R(lx + S(16), L.y, lx + S(16) + nw + S(4), L.y + S(28)), F_SMALL, C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        wchar_t vb[24]; WB w(vb, 24); if (st.nowOk) w.u((u64)iround(st.now)).s(L" \x00B0" L"C"); else w.s(L"not now");
        int vw = text_w(vb, F_SMALLB);
        text(vb, R(lx + S(22) + nw, L.y, lx + S(26) + nw + vw, L.y + S(28)), F_SMALLB, st.nowOk ? C_INK : C_MUTED, DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        lx += S(22) + nw + vw + S(28);
    }
    L.y += S(34);
    ThStat cpuSt; th_stats(h, TS_CPU, 0, h.lastT, cpuSt);
    if (!cpuSt.any && !cpuSt.nowOk)
        notice(L, 1, G.dell ? L"CPU temperatures need full mode (PawnIO), or Dell's firmware sensors, which this laptop didn't offer. Use Change mode in the status bar."
                            : L"CPU temperatures need full mode (PawnIO). Use Change mode in the status bar.");
    if (!cpuSt.any && !cpuSt.nowOk && G.driverMode == 1 && !G.dell) {
        L.y -= S(4); button(L.left, L.y, L"Turn on full mode", H_ENABLE_FULL, 0, true, !G.setupProc); L.y += S(46);
    }
    if (gi < 0) notice(L, 1, L"No graphics card on this PC reports its temperature, so none is shown.");
    else if (G.onBattery && !G.gpu[gi].integrated)
        para(L, L"On battery, the graphics card is read only while a tab that shows it is open, so it can sleep. Plugged in, it's recorded all the time.", C_MUTED, F_SMALL);
    if (G.tempMsg[0]) notice(L, G.tempMsgKind, G.tempMsg);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    // the numbers behind the graph
    static const wchar_t* const kWin[4] = {L"Last 5 minutes", L"Last 30 minutes", L"Last 2 hours", L"This session"};
    card_begin(L, kWin[iclamp(G.tempRange, 0, 3)], top);
    L.left += S(14); L.right -= S(14);
    static const int pct[5] = {28, 14, 22, 14, 22};
    static const bool right[5] = {false, true, true, true, true};
    Table T; table_begin(T, L, 5, pct, right);
    const wchar_t* hdr[5] = {L"Sensor", L"Now", L"Highest", L"Average", L"Time near its limit"};
    table_row(T, hdr, 1);
    int rows = 0;
    for (int s = 0; s < TS_N; s++) {
        ThStat st; th_stats(h, s, t0, t1, st);
        if (!st.any && !st.nowOk) continue;
        wchar_t now[24], hiB[40], avg[24], near_[48];
        { WB w(now, 24); if (st.nowOk) w.u((u64)iround(st.now)).s(L" \x00B0" L"C"); else w.s(L"Not now"); }
        { WB w(hiB, 40); if (st.any) { wchar_t ct[16]; clock_text(ct, 16, st.hiT, false); w.u((u64)iround(st.hi)).s(L" \x00B0" L"C at ").s(ct); } }
        { WB w(avg, 24); if (st.any) w.u((u64)iround(st.avg)).s(L" \x00B0" L"C"); }
        { WB w(near_, 48); if (st.aboveSec >= 1) { wchar_t d[32]; duration_text(d, 32, st.aboveSec); w.s(d); } else w.s(L"None"); }
        const wchar_t* cells[5] = {m[s].name, now, hiB, avg, near_};
        table_row(T, cells, 0);
        rows++;
    }
    if (!rows) { const wchar_t* cells[5] = {L"No temperatures recorded yet", L"", L"", L"", L""}; bool mu[5] = {true, false, false, false, false}; table_row(T, cells, 0, mu); }
    table_end(T);
    { wchar_t nb[200]; WB w(nb, 200);
      w.s(L"Near its limit: the CPU from ").u((u64)iround(h.warn[TS_CPU])).s(L" \x00B0" L"C");
      if (full_on() && G.full.tjMax > 0) w.s(L" (10 below its ").u((u64)G.full.tjMax).s(L" \x00B0" L"C limit)");
      w.s(L", the graphics card from ").u((u64)iround(h.warn[TS_GPU])).s(L" \x00B0" L"C.");
      para(L, nb, C_MUTED, F_SMALL); }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
    history_card(L);
}

// The session as a spreadsheet: one row per reading for about the last hour, and one per time bucket
// (averages) before that. Saved to Documents and shown in Explorer.
static void temps_save_csv() {
    TempHistory& h = G.th;
    TsMeta m[TS_N]; temp_meta(m);
    usize cap = (usize)(TH_RAW + TH_BUCKETS + 4) * 96;
    wchar_t* buf = (wchar_t*)mem_alloc(cap * sizeof(wchar_t));
    WB r(buf, (int)cap);
    r.s(L"Time,Seconds into session,").s(m[TS_CPU].name).s(L" (C),").s(m[TS_CORE].name).s(L" (C),").s(m[TS_GPU].name).s(L" (C),Stress test\r\n");
    auto in_stress = [&](float t) { for (int k = 0; k < h.spanN; k++) if (t >= h.span[k].t0 && (h.span[k].t1 < 0 || t <= h.span[k].t1)) return true; return false; };
    auto row = [&](float t, const float* v, u8 ok) {
        wchar_t ct[16]; clock_text(ct, 16, t, true);
        r.s(ct).c(',').f(t, 1);
        for (int s = 0; s < TS_N; s++) { r.c(','); if (ok >> s & 1) r.f(v[s], 1); }
        r.c(',').s(in_stress(t) ? L"yes" : L"").s(L"\r\n");
    };
    float rawStart = h.rawN ? th_raw_at(h, 0).t : 0;
    if (!th_raw_covers(h, 0))
        for (int k = 0; k < h.bN; k++) {
            float tm = (k + 0.5f) * h.bucketSec;
            if (tm >= rawStart) break;
            float v[TS_N]; u8 ok = 0;
            for (int s = 0; s < TS_N; s++) if (h.b[k].n[s]) { v[s] = h.b[k].sum[s] / h.b[k].n[s]; ok |= 1 << s; } else v[s] = 0;
            if (ok) row(tm, v, ok);
        }
    for (int k = 0; k < h.rawN; k++) { const ThPoint& p = th_raw_at(h, k); row(p.t, p.v, p.ok); }
    int n8 = WideCharToMultiByte(CP_UTF8, 0, buf, r.n, 0, 0, 0, 0);
    char* u8b = (char*)mem_alloc((usize)n8 + 4);
    u8b[0] = (char)0xEF; u8b[1] = (char)0xBB; u8b[2] = (char)0xBF;
    WideCharToMultiByte(CP_UTF8, 0, buf, r.n, u8b + 3, n8, 0, 0);
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t dir[MAX_PATH]; dir[0] = 0;
    SHGetFolderPathW(0, CSIDL_PERSONAL, 0, 0, dir);
    wchar_t path[MAX_PATH + 80]; WB p(path, MAX_PATH + 80);
    p.s(dir).s(L"\\osovr-temperatures-").u(st.wYear); two_digits(p, st.wMonth); two_digits(p, st.wDay); p.c('-');
    two_digits(p, st.wHour); two_digits(p, st.wMinute); two_digits(p, st.wSecond); p.s(L".csv");
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    bool ok = false;
    if (f != INVALID_HANDLE_VALUE) { DWORD wr = 0; ok = WriteFile(f, u8b, (DWORD)n8 + 3, &wr, 0) && wr == (DWORD)n8 + 3; CloseHandle(f); }
    mem_free(u8b); mem_free(buf);
    WB msg(G.tempMsg, 300);
    if (ok) {
        msg.s(L"Saved to your Documents folder as ").s(path + wlen(dir) + 1).c('.'); G.tempMsgKind = 2;
        wchar_t args[MAX_PATH + 100]; WB a(args, MAX_PATH + 100); a.s(L"/select,\"").s(path).c('"');
        sys_run(G.hwnd, L"explorer.exe", args, SW_SHOWNORMAL, true);
    } else { msg.s(L"Couldn't save the file to your Documents folder."); G.tempMsgKind = 0; }
}

// ---- saved setups: the Settings tab's profiles (whole program) ----
// A profile keeps everything OSOVR sets: update interval and full-speed temperature, CPU settings and power
// limits, and each graphics card's offsets, power limit and fan settings (cards are matched by vendor and
// device ID, so a profile still works if Windows renumbers them).
static void key_of(wchar_t* k, int cap, const wchar_t* pre, int a, const wchar_t* mid, int b) {
    WB w(k, cap); w.s(pre); if (a >= 0) w.u((u64)a); w.s(mid); if (b >= 0) w.u((u64)b);
}
// Profiles are shown as 1, 2, 3... in the order they are kept, even after one in the middle is deleted.
static u64 prof_num(int p) { u64 n = 1; for (int i = 0; i < p && i < SPROF_N; i++) if (G.sprof[i].used) n++; return n; }
static void sprof_section(wchar_t* sec, int p) { WB w(sec, 16); w.s(L"sprof").u((u64)p); }
static void sprof_fan_put(const wchar_t* sec, int g, const FanSettings& f) {
    wchar_t k[24];
    key_of(k, 24, L"g", g, L"mode", -1);  ini_put(sec, k, f.mode);
    key_of(k, 24, L"g", g, L"fixed", -1); ini_put(sec, k, f.fixedPct);
    key_of(k, 24, L"g", g, L"hyst", -1);  ini_put(sec, k, f.hysteresisC);
    key_of(k, 24, L"g", g, L"down", -1);  ini_put(sec, k, f.downStep);
    for (int i = 0; i < CURVE_PTS; i++) {
        key_of(k, 24, L"g", g, L"t", i); ini_put(sec, k, f.curve.t[i]);
        key_of(k, 24, L"g", g, L"p", i); ini_put(sec, k, f.curve.p[i]);
    }
}
static void sprof_fan_get(const wchar_t* sec, int g, FanSettings& f, int minP) {
    wchar_t k[24];
    key_of(k, 24, L"g", g, L"mode", -1);  f.mode = iclamp(ini_int(sec, k, FAN_AUTO), 0, 2);
    key_of(k, 24, L"g", g, L"fixed", -1); f.fixedPct = iclamp(ini_int(sec, k, 60), minP, 100);
    key_of(k, 24, L"g", g, L"hyst", -1);  f.hysteresisC = iclamp(ini_int(sec, k, 3), 1, 5);
    key_of(k, 24, L"g", g, L"down", -1);  f.downStep = iclamp(ini_int(sec, k, 5), 2, 15);
    curve_preset(f.curve, 1, minP);
    for (int i = 0; i < CURVE_PTS; i++) {
        key_of(k, 24, L"g", g, L"t", i); f.curve.t[i] = ini_int(sec, k, f.curve.t[i]);
        key_of(k, 24, L"g", g, L"p", i); f.curve.p[i] = ini_int(sec, k, f.curve.p[i]);
    }
    curve_fix(f.curve, minP);
}
static void settings_save_sprof(int p) {
    wchar_t sec[16]; sprof_section(sec, p);
    SettingsProfile& pr = G.sprof[p];
    if (!pr.used) { WritePrivateProfileStringW(sec, 0, 0, G.iniPath); return; }
    ini_put(sec, L"used", 1); ini_put(sec, L"interval", pr.interval); ini_put(sec, L"crit", pr.critC);
    ini_put(sec, L"pl", pr.hasPl ? 1 : 0); ini_put(sec, L"pl1", pr.pl1); ini_put(sec, L"pl2", pr.pl2);
    wchar_t k[24];
    for (int i = 0; i < CP_COUNT; i++) {
        key_of(k, 24, L"cpuh", i, L"", -1); ini_put(sec, k, pr.haveCpu[i] ? 1 : 0);
        key_of(k, 24, L"cpua", i, L"", -1); ini_put(sec, k, pr.cpuAc[i]);
    }
    for (int g = 0; g < MAX_GPUS; g++) {
        SprofGpu& s = pr.gpu[g];
        key_of(k, 24, L"g", g, L"used", -1); ini_put(sec, k, s.used ? 1 : 0);
        if (!s.used) continue;
        key_of(k, 24, L"g", g, L"vid", -1);  ini_put(sec, k, s.vid);
        key_of(k, 24, L"g", g, L"did", -1);  ini_put(sec, k, s.did);
        key_of(k, 24, L"g", g, L"core", -1); ini_put(sec, k, s.core);
        key_of(k, 24, L"g", g, L"mem", -1);  ini_put(sec, k, s.mem);
        key_of(k, 24, L"g", g, L"pow", -1);  ini_put(sec, k, s.pow);
        sprof_fan_put(sec, g, s.fan);
    }
    ini_put(sec, L"hasov", pr.hasOv ? 1 : 0);
    if (pr.hasOv) ov_put(sec, L"ov_", pr.ov);
}
static void settings_load_sprof(int p) {
    wchar_t sec[16]; sprof_section(sec, p);
    SettingsProfile& pr = G.sprof[p]; mem_zero(&pr, sizeof pr);
    pr.used = ini_int(sec, L"used", 0) != 0;
    if (!pr.used) return;
    pr.interval = ini_int(sec, L"interval", 1); if (pr.interval != 0 && pr.interval != 2 && pr.interval != 5) pr.interval = 1; pr.critC = ini_int(sec, L"crit", 85);
    pr.hasPl = ini_int(sec, L"pl", 0) != 0; pr.pl1 = ini_int(sec, L"pl1", 0); pr.pl2 = ini_int(sec, L"pl2", 0);
    wchar_t k[24];
    for (int i = 0; i < CP_COUNT; i++) {
        key_of(k, 24, L"cpuh", i, L"", -1); pr.haveCpu[i] = ini_int(sec, k, 0) != 0;
        key_of(k, 24, L"cpua", i, L"", -1); pr.cpuAc[i] = (u32)ini_int(sec, k, 0);
    }
    for (int g = 0; g < MAX_GPUS; g++) {
        SprofGpu& s = pr.gpu[g];
        key_of(k, 24, L"g", g, L"used", -1); s.used = ini_int(sec, k, 0) != 0;
        if (!s.used) continue;
        key_of(k, 24, L"g", g, L"vid", -1);  s.vid = (u32)ini_int(sec, k, 0);
        key_of(k, 24, L"g", g, L"did", -1);  s.did = (u32)ini_int(sec, k, 0);
        key_of(k, 24, L"g", g, L"core", -1); s.core = ini_int(sec, k, 0);
        key_of(k, 24, L"g", g, L"mem", -1);  s.mem = ini_int(sec, k, 0);
        key_of(k, 24, L"g", g, L"pow", -1);  s.pow = (u32)ini_int(sec, k, 0);
        sprof_fan_get(sec, g, s.fan, 30);
    }
    pr.hasOv = ini_int(sec, L"hasov", 0) != 0;
    if (pr.hasOv) ov_get(sec, L"ov_", pr.ov);
}
// Captures what the tabs show right now (drafts), so a profile is "the setup you're looking at".
static void sprof_capture(int p) {
    SettingsProfile& pr = G.sprof[p];
    mem_zero(&pr, sizeof pr); pr.used = true;
    pr.interval = G.half ? 0 : G.interval; pr.critC = G.critC;
    for (int i = 0; i < CP_COUNT; i++) { pr.haveCpu[i] = G.cpuPow.have[i]; pr.cpuAc[i] = G.cpuDraft.ac[i]; }
    if (full_on() && G.full.haveLimits) { pr.hasPl = true; pr.pl1 = G.pl1Draft; pr.pl2 = G.pl2Draft; }
    for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) {
        SprofGpu& s = pr.gpu[i];
        s.used = true; s.vid = G.gpu[i].vendorId; s.did = G.gpu[i].deviceId;
        s.core = G.dCore[i]; s.mem = G.dMem[i]; s.pow = G.dPow[i]; s.fan = G.fanDraft[i];
    }
    pr.hasOv = true; pr.ov = G.ov;
}
// Loads a profile. CPU and GPU values fill the drafts (press Apply on those tabs, as always); the update
// interval, full-speed temperature and fan settings take effect now.
static void sprof_apply(int p) {
    SettingsProfile& pr = G.sprof[p]; if (!pr.used) return;
    G.half = pr.interval == 0; G.interval = (pr.interval == 2 || pr.interval == 5) ? pr.interval : 1; set_half_timer();
    G.critC = iclamp(pr.critC, 70, 95);
    settings_save_app();
    for (int i = 0; i < CP_COUNT; i++) if (pr.haveCpu[i] && G.cpuPow.have[i]) G.cpuDraft.ac[i] = pr.cpuAc[i];
    G.cpuMsg[0] = 0;
    bool pl = false;
    if (pr.hasPl && full_on() && G.full.haveLimits) { G.pl1Draft = iclamp(pr.pl1, 5, 4096); G.pl2Draft = iclamp(pr.pl2, 5, 4096); pl = true; }
    int matched = 0, fans = 0;
    for (int i = 0; i < G.gpuN; i++) {
        int m = -1;
        for (int k = 0; k < MAX_GPUS && m < 0; k++)
            if (pr.gpu[k].used && pr.gpu[k].vid == G.gpu[i].vendorId && pr.gpu[k].did == G.gpu[i].deviceId) m = k;
        if (m < 0) continue;
        SprofGpu& s = pr.gpu[m]; GpuInfo& g = G.gpu[i]; matched++;
        G.dCore[i] = iclamp(s.core, imax(g.coreOffMin, -300), imin(g.coreOffMax, 300));
        G.dMem[i] = iclamp(s.mem, imax(g.memOffMin, -1000), imin(g.memOffMax, 1500));
        if (g.canPower && s.pow) G.dPow[i] = (u32)iclamp((int)s.pow, (int)g.powMinMW, (int)g.powMaxMW);
        int minP = g.fanMin ? (int)g.fanMin : 30;
        FanSettings f = s.fan; f.fixedPct = iclamp(f.fixedPct, minP, 100); curve_fix(f.curve, minP);
        if (!g.canFan) f.mode = FAN_AUTO;
        G.fanDraft[i] = f;
        if (gpu_fan_ok(i)) {
            G.fanSet[i] = f; G.fanLastSet[i] = f.mode == FAN_AUTO ? G.fanLastSet[i] : -2;
            settings_save_fan(i); fans++;
        }
    }
    if (pr.hasOv) { G.ov = pr.ov; ov_sanitize(G.ov); ov_changed(); }   // the overlay: on or off, what it shows, where it sits
    WB m(G.sprofMsg, 260);
    m.s(L"Loaded profile ").u(prof_num(p)).s(L". Press Apply on the CPU and GPU tabs to use those values.");
    if (fans) m.s(L" Fan settings are applied now.");
    if (pr.hasOv) m.s(L" The overlay is set up as saved.");
    if (pr.hasPl && !pl) m.s(L" Its power limits need full mode.");
    if (pl) m.s(L" Power limits are filled in.");
    if (!matched) m.s(L" None of its graphics cards is in this PC.");
    G.sprofMsgKind = 1;
}
// The startup profile, applied when the sign-in task starts OSOVR (--logon): everything the profile holds
// is applied for real, the way Apply on each tab would. If OSOVR or Windows stopped within two minutes of
// the last startup apply (an unstable GPU offset can do that), it's skipped once and the Settings tab says so,
// so a bad setting can't crash every sign-in.
static void startup_profile_apply() {
    int p = G.bootProfile;
    G.bootApplied = true;
    if (p < 0 || p >= SPROF_N || !G.sprof[p].used) return;
    if (G.gd.safe) { WB m(G.sprofMsg, 260); m.s(L"Profile ").u(prof_num(p)).s(L" wasn't applied at startup: Safe stock mode is on."); G.sprofMsgKind = 0; return; }
    if (ini_int(L"startup", L"pending", 0)) {
        ini_put(L"startup", L"pending", 0);
        WB m(G.sprofMsg, 260); m.s(L"Profile ").u(prof_num(p)).s(L" wasn't applied at startup this time: last time OSOVR or Windows stopped within two minutes of applying it. Load it yourself to try again.");
        G.sprofMsgKind = 0; return;
    }
    ini_put(L"startup", L"pending", 1);
    G.bootGuardTick = G.tickN + 120;
    int gpus = sprof_live(p);
    WB m(G.sprofMsg, 260);
    m.s(L"Applied profile ").u(prof_num(p)).s(L" at startup");
    if (!G.os.elevated) m.s(L", but without administrator rights only its fan and app settings could apply");
    else if (gpus) m.s(L", including its graphics card settings");
    m.c('.');
    G.sprofMsgKind = G.os.elevated ? 2 : 0;
}
// Everything a profile holds, applied for real the way Apply on each tab would. Returns how many graphics cards took its settings.
static int sprof_live(int p) {
    SettingsProfile& pr = G.sprof[p];
    sprof_apply(p);                                   // interval, full-speed temperature, fans; fills the drafts
    bool cpu = false; for (int i = 0; i < CP_COUNT; i++) if (pr.haveCpu[i]) cpu = true;
    if (cpu) cpu_apply();
    if (pr.hasPl && full_on() && G.full.haveLimits) pl_apply();
    int gpus = 0;
    for (int i = 0; i < G.gpuN; i++) {
        if (!gpu_tune_ok(i)) continue;
        bool inProfile = false;
        for (int k = 0; k < MAX_GPUS; k++) if (pr.gpu[k].used && pr.gpu[k].vid == G.gpu[i].vendorId && pr.gpu[k].did == G.gpu[i].deviceId) inProfile = true;
        if (!inProfile) continue;
        tune_set(i, G.dCore[i], G.dMem[i], G.dPow[i]);
        G.aCore[i] = G.dCore[i]; G.aMem[i] = G.dMem[i]; G.aPow[i] = G.dPow[i]; gpus++;
    }
    return gpus;
}
// ---- game profiles : a saved profile applied when a chosen game starts, and what ran before put back when it closes
static void gp_save() {
    ini_put(L"gameprof", L"on", G.gpOn ? 1 : 0); ini_put(L"gameprof", L"n", G.gpN);
    for (int i = 0; i < 8; i++) {
        wchar_t k[16]; { WB w(k, 16); w.s(L"exe").u((u64)i); }
        WritePrivateProfileStringW(L"gameprof", k, i < G.gpN ? G.gp[i].exe : 0, G.iniPath);
        { WB w(k, 16); w.s(L"prof").u((u64)i); } ini_put(L"gameprof", k, i < G.gpN ? G.gp[i].prof : -1);
    }
}
static void gp_load() {
    G.gpOn = ini_int(L"gameprof", L"on", 0) != 0; G.gpN = iclamp(ini_int(L"gameprof", L"n", 0), 0, 8); G.gpActive = -1;
    for (int i = 0; i < G.gpN; i++) {
        wchar_t k[16]; { WB w(k, 16); w.s(L"exe").u((u64)i); } ini_str(L"gameprof", k, G.gp[i].exe, 64);
        { WB w(k, 16); w.s(L"prof").u((u64)i); } G.gp[i].prof = iclamp(ini_int(L"gameprof", k, 0), 0, SPROF_N - 1);
    }
}
static bool exe_of(DWORD pid, wchar_t* out, int cap) {   // the program's file name, like "Game.exe"
    out[0] = 0;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid); if (!h) return false;
    wchar_t path[260]; DWORD n = 260; bool ok = QueryFullProcessImageNameW(h, 0, path, &n) != 0; CloseHandle(h);
    if (!ok) return false;
    const wchar_t* b = path; for (const wchar_t* q = path; *q; q++) if (*q == '\\' || *q == '/') b = q + 1;
    wcopy(out, cap, b); return out[0] != 0;
}
static bool gp_skip_exe(const wchar_t* e) {   // Windows' own programs and OSOVR are never a "game"
    static const wchar_t* const k[] = { L"explorer.exe", L"opensourceoverclock.exe", L"opensourceoverclock-fanguard.exe", L"ShellExperienceHost.exe", L"StartMenuExperienceHost.exe",
        L"SearchHost.exe", L"ApplicationFrameHost.exe", L"TextInputHost.exe", L"LockApp.exe", L"Taskmgr.exe", L"SystemSettings.exe" };
    for (const wchar_t* x : k) if (weq_ci(e, x)) return true;
    return false;
}
static void gp_restore(const wchar_t* why) {
    int r = G.gpActive; G.gpActive = -1;
    if (G.gpProc) { CloseHandle(G.gpProc); G.gpProc = 0; } G.gpPid = 0;
    if (r < 0 || !G.sprof[SPROF_N].used) return;
    sprof_live(SPROF_N); G.sprof[SPROF_N].used = false;
    WB m(G.gpMsg, 220); m.s(why).s(L" Your previous settings are back.");
}
static void gp_capture_running(SettingsProfile& pr) {   // what is applied now (not the drafts on the tabs)
    mem_zero(&pr, sizeof pr); pr.used = true;
    pr.interval = G.half ? 0 : G.interval; pr.critC = G.critC;
    for (int i = 0; i < CP_COUNT; i++) { pr.haveCpu[i] = G.cpuPow.have[i]; pr.cpuAc[i] = G.cpuPow.ac[i]; }
    if (full_on() && G.full.haveLimits) { pr.hasPl = true; pr.pl1 = G.pl1Draft; pr.pl2 = G.pl2Draft; }
    for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) {
        SprofGpu& g = pr.gpu[i]; g.used = true; g.vid = G.gpu[i].vendorId; g.did = G.gpu[i].deviceId;
        g.core = G.aCore[i]; g.mem = G.aMem[i]; g.pow = G.aPow[i]; g.fan = G.fanSet[i];
    }
    pr.hasOv = true; pr.ov = G.ov;
}
static void gp_tick() {
    if (G.gpActive >= 0) {   // a game profile is on: put things back when that game closes, or when the feature is turned off
        bool gone;
        if (G.gpProc) { DWORD code = 0; gone = !GetExitCodeProcess(G.gpProc, &code) || code != 259 /* STILL_ACTIVE */; }
        else { wchar_t e2[64]; gone = !exe_of(G.gpPid, e2, 64) || !weq_ci(e2, G.gp[G.gpActive].exe); }   // no handle (a protected game): look it up by its ID each second
        if (!G.gpOn) gp_restore(L"Game profiles are off.");
        else if (gone) { wchar_t b[120]; WB w(b, 120); w.s(G.gp[G.gpActive].exe).s(L" closed."); gp_restore(b); }
        return;
    }
    HWND fg = GetForegroundWindow(); if (!fg) return;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    if (!pid || pid == GetCurrentProcessId()) return;
    wchar_t e[64]; if (!exe_of(pid, e, 64) || gp_skip_exe(e)) return;
    if (weq_ci(e, G.gpLast)) G.gpLastN++; else { wcopy(G.gpLast, 64, e); G.gpLastN = 1; }   // the program most recently in front, offered as "Add"
    if (!G.gpOn) return;
    for (int i = 0; i < G.gpN; i++) {
        if (!weq_ci(e, G.gp[i].exe)) continue;
        int p = G.gp[i].prof;
        if (p < 0 || p >= SPROF_N || !G.sprof[p].used) return;
        if (G.gd.safe || G.tune.phase || G.at.on || G.stress.on || G.stab.on || G.bench.phase || G.bin.on) return;   // never in the middle of a test or in Safe stock mode
        gp_capture_running(G.sprof[SPROF_N]);
        G.gpProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        G.gpPid = pid; G.gpActive = i;
        int gpus = sprof_live(p);
        WB m(G.gpMsg, 220); m.s(e).s(L" started: profile ").u(prof_num(p)).s(L" is on");
        if (!G.os.elevated) m.s(L" (fans and app settings only: clocks need administrator rights)"); else if (gpus) m.s(L", graphics card included");
        m.s(L". Your settings come back when it closes.");
        return;
    }
}
static const wchar_t* schtasks_error(int r) { return r == -2 ? L"Not set up: the elevated start only works when OSOVR is in Program Files (a folder only an administrator can change). Otherwise anything able to replace the file would get administrator rights." : r == -1 ? L"Windows Task Scheduler couldn't be started." : L"Windows Task Scheduler refused the change."; }

static void sprof_summary(wchar_t* out, int cap, const SettingsProfile& pr) {
    WB w(out, cap); bool first = true;
    if (pr.hasPl) { w.s(L"CPU power "); w.u((u64)pr.pl1).s(L"/").u((u64)pr.pl2).s(L" W"); first = false; }
    for (int k = 0; k < MAX_GPUS; k++) {
        if (!pr.gpu[k].used) continue;
        if (!first) w.s(L"; ");
        w.s(L"GPU core "); w.signed_(pr.gpu[k].core); w.s(L" MHz, memory "); w.signed_(pr.gpu[k].mem).s(L" MHz");
        first = false; break;
    }
    for (int k = 0; k < MAX_GPUS; k++) {
        if (!pr.gpu[k].used) continue;
        if (pr.gpu[k].fan.mode == FAN_AUTO) break;
        if (!first) w.s(L"; ");
        w.s(pr.gpu[k].fan.mode == FAN_CURVE ? L"fan curve" : L"fixed fan speed");
        first = false; break;
    }
    if (first) w.s(L"no GPU or power settings");
    if (pr.hasOv) w.s(pr.ov.on ? L"; overlay on" : L"; overlay off");
    w.s(L"; updates every "); if (pr.interval == 0) w.s(L"0.5 s"); else w.u((u64)pr.interval).s(L" s");
}
static void tray_restore(HWND h);
static void live_update();
// Right-click on the notification-area icon: open, switch the always-running features, quit.
static void tray_menu(HWND h) {
    HMENU m = CreatePopupMenu(); if (!m) return;
    AppendMenuW(m, MF_STRING, 1, L"Open OSOVR");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING | (G.ov.on ? MF_CHECKED : 0), 2, L"In-game overlay");
    AppendMenuW(m, MF_STRING | (G.tbOn ? MF_CHECKED : 0), 3, L"Taskbar overlay");
    AppendMenuW(m, MF_STRING | (G.rmOn ? MF_CHECKED : 0), 4, L"Remote monitoring");
    AppendMenuW(m, MF_STRING | (G.alOn ? MF_CHECKED : 0), 5, L"Alerts");
    AppendMenuW(m, MF_SEPARATOR, 0, 0);
    AppendMenuW(m, MF_STRING, 9, L"Quit OSOVR");
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(h);   // so the menu closes when you click elsewhere
    int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_NONOTIFY, p.x, p.y, 0, h, 0);
    PostMessageW(h, WM_NULL, 0, 0);
    DestroyMenu(m);
    switch (cmd) {
    case 1: tray_restore(h); break;
    case 2: G.ov.on = !G.ov.on; ov_push(); G.ovDirty = true; break;
    case 3: G.tbOn = !G.tbOn; if (G.tbOn) { taskbar_start(h, WM_TBSTRIP, G.tbMask); live_update(); } else taskbar_stop(); settings_save_taskbar(); break;
    case 4:
        G.rmOn = !G.rmOn; if (G.rmOn) { remote_start(); remote_set_discover(G.rmDiscover, G.rmTrust); } else remote_stop(); settings_save_remote(); break;
    case 5:
        G.alOn = !G.alOn;
        if (G.alOn) { G.alCrashSeen = health_now_sec(); G.alNextSpace = 0; G.alNextCrash = 0; G.alNextDrive = 0; }
        settings_save_remote(); break;
    case 9: G.quitting = true; DestroyWindow(h); break;
    }
    InvalidateRect(h, 0, FALSE);
}
static void tray_restore(HWND h) {
    tray_remove(h); G.trayIcon = false; G.trayTemp = false; G.alIcon = false; G.minimized = false;   // alerts put theirs back
    ShowWindow(h, SW_SHOW); ShowWindow(h, SW_RESTORE); SetForegroundWindow(h);
    InvalidateRect(h, 0, FALSE);
}
// ======================================================================= system health
// Every check gets a state (fine, for information, worth a look, a problem), a value and, when it helps, a
// note in plain words on what it means and what to do. The score, the tiles and the sections all come from
// the same list, so they always agree.
enum { HC_TEMPS, HC_STABILITY, HC_STORAGE, HC_MEMORY, HC_POWER, HC_DEVICES, HC_SECURITY, HC_UPDATES, HC_PERF, HC_COUNT };
static const wchar_t* const kHcName[HC_COUNT] = {L"Temperatures", L"Stability", L"Storage", L"Memory", L"Battery and power",
                                                 L"Devices and drivers", L"Security", L"Updates and restarts", L"Performance"};
struct HCheck { int cat, state; wchar_t name[64], value[112], note[420]; };
static HCheck g_hc[112]; static int g_hcN;
static wchar_t g_hsum[HC_COUNT][96];      // one line per tile

static const int kHcOrder[HC_COUNT] = {HC_STABILITY, HC_TEMPS, HC_STORAGE, HC_MEMORY, HC_POWER, HC_PERF, HC_DEVICES, HC_SECURITY, HC_UPDATES};
static HCheck& hc_add(int cat, int state, const wchar_t* name) {
    static HCheck spare;
    HCheck& c = g_hcN < 112 ? g_hc[g_hcN++] : spare;
    c.cat = cat; c.state = state; wcopy(c.name, 64, name); c.value[0] = c.note[0] = 0;
    return c;
}
static COLORREF hk_col(int s) { return s == HK_BAD ? C_BAD : s == HK_WARN ? C_WARN : s == HK_OK ? C_GOOD : C_MUTED; }
static void sentence(WB& w, const wchar_t* s) {   // capitalised, ends with a full stop
    if (!s || !s[0]) return;
    if (w.n) w.c(' ');
    w.c(s[0] >= 'a' && s[0] <= 'z' ? (wchar_t)(s[0] - 32) : s[0]).s(s + 1);
    int n = wlen(s); if (s[n - 1] != '.') w.c('.');
}
struct PerfInfo { DWORD cb, pad; SIZE_T commitTotal, commitLimit, commitPeak, physTotal, physAvail, sysCache, kernelTotal, kernelPaged, kernelNonpaged, pageSize; DWORD handles, processes, threads; };
static_assert(sizeof(PerfInfo) == 104, "PERFORMANCE_INFORMATION");

// A check built from an event log query that couldn't run says so instead of "none".
static void hc_unread(HCheck& c, const HEvent& e) {
    if (e.ok) return;
    c.state = HK_INFO; wcopy(c.value, 112, L"Couldn't read Windows' records"); c.note[0] = 0;
}
static void health_events_line(WB& w, const HEvent& e, int days, u64 now) {
    w.u((u64)e.count).s(e.count >= HE_MAX ? L" or more" : L"").s(L" in ").u((u64)days).s(L" days");
    if (e.lastSec) { w.s(L", last "); hp_ago(w, now, e.lastSec); }
}

static void health_build() {
    g_hcN = 0;
    for (int c = 0; c < HC_COUNT; c++) g_hsum[c][0] = 0;
    const HealthInfo& H = G.hl;
    u64 now = H.nowSec ? H.nowSec : health_now_sec();
    wchar_t t[160];

    // ---------------- temperatures
    {
        int lim = full_on() && G.full.tjMax ? G.full.tjMax : 100;
        ThStat st; th_stats(G.th, TS_CPU, 0, G.th.lastT, st);
        WB sum(g_hsum[HC_TEMPS], 96);
        if (st.nowOk) {
            HCheck& c = hc_add(HC_TEMPS, HK_OK, L"Processor");
            WB v(c.value, 112); v.u((u64)iround(st.now)).s(L" \x00B0" L"C now, ").u((u64)iround(st.hi)).s(L" \x00B0" L"C highest this session");
            WB n(c.note, 300);
            if (st.now >= lim - 5) { c.state = HK_WARN; n.s(L"Running at its temperature limit (").u((u64)lim).s(L" \x00B0" L"C), so it is slowing itself down. Check that the cooler and fans work and the vents aren't blocked with dust."); }
            else if (st.aboveSec >= 300) { c.state = HK_WARN; n.s(L"Spent "); hp_duration(n, (u64)st.aboveSec); n.s(L" this session near its limit. Under long gaming or rendering sessions that costs speed; better airflow or a cooler mode helps."); }
            else if (st.hi >= lim - 5) { c.state = HK_INFO; wchar_t tb[16]; clock_text(tb, 16, st.hiT, false); n.s(L"Touched its limit at ").s(tb).s(L". Brief peaks under full load are normal for many recent processors."); }
            sum.s(L"Processor ").u((u64)iround(st.now)).s(L" \x00B0" L"C");
        } else {
            HCheck& c = hc_add(HC_TEMPS, HK_INFO, L"Processor");
            wcopy(c.value, 112, L"Not readable here");
            wcopy(c.note, 300, G.dell ? L"This laptop's firmware didn't report a processor temperature." : L"Processor temperature needs full mode with PawnIO (Change mode in the status bar), or a laptop that reports it.");
        }
        int gi = temp_gpu();
        if (gi >= 0 && gi < G.gpuN && G.gl[gi].ok && (G.gl[gi].have & GV_TEMP)) {
            ThStat gs; th_stats(G.th, TS_GPU, 0, G.th.lastT, gs);
            int glim = G.gpu[gi].kmtTempWarnDC ? (int)(G.gpu[gi].kmtTempWarnDC / 10) : 85;
            int nowT = (int)G.gl[gi].tempC;
            HCheck& c = hc_add(HC_TEMPS, HK_OK, L"Graphics card");
            WB v(c.value, 112); v.u((u64)nowT).s(L" \x00B0" L"C now");
            if (gs.any) v.s(L", ").u((u64)iround(gs.hi)).s(L" \x00B0" L"C highest this session");
            WB n(c.note, 300);
            if (nowT >= glim) { c.state = HK_WARN; n.s(G.gpu[gi].name).s(L" is at ").u((u64)nowT).s(L" \x00B0" L"C, where cards start to slow down. Clean its fans and check the case airflow."); }
            else if (gs.aboveSec >= 300) { c.state = HK_WARN; n.s(L"Spent "); hp_duration(n, (u64)gs.aboveSec); n.s(L" this session at 85 \x00B0" L"C or more."); }
            if (sum.n) sum.s(L", "); sum.s(L"graphics ").u((u64)nowT).s(L" \x00B0" L"C");
        }
        const StorDisk* hot = 0; int nT = 0;
        for (int i = 0; i < G.st.diskN; i++) { const StorDisk& d = G.st.disk[i]; if (d.tempOk && !d.asleep) { nT++; if (!hot || d.tempC - disk_warn_c(d) > hot->tempC - disk_warn_c(*hot)) hot = &d; } }
        if (hot) {
            HCheck& c = hc_add(HC_TEMPS, HK_OK, L"Drives");
            WB v(c.value, 112); v.s(L"Disk ").u((u64)hot->num).s(L" at ").u((u64)hot->tempC).s(L" \x00B0" L"C");
            if (nT > 1) v.s(L", the warmest of ").u((u64)nT);
            if (hot->tempC >= disk_warn_c(*hot)) { c.state = HK_WARN; WB n(c.note, 300); n.s(hot->model).s(L" is over ").u((u64)disk_warn_c(*hot)).s(L" \x00B0" L"C. Hot drives slow down and wear faster; give it airflow (an M.2 heatsink helps NVMe drives)."); }
        }
        if (!sum.n) sum.s(L"No temperatures readable");
    }

    // ---------------- stability (Windows' event log)
    {
        WB sum(g_hsum[HC_STABILITY], 96);
        if (!H.evOk) {
            HCheck& c = hc_add(HC_STABILITY, HK_INFO, L"Windows' event log");
            wcopy(c.value, 112, L"Couldn't be read"); sum.s(L"Event log not readable");
        } else {
            const HEvent& bs = H.ev[EV_BSOD];
            {   HCheck& c = hc_add(HC_STABILITY, bs.count ? HK_BAD : HK_OK, L"Blue screen crashes");
                WB v(c.value, 112); if (bs.count) health_events_line(v, bs, 30, now); else v.s(L"None in 30 days");
                if (bs.count) {
                    WB n(c.note, 300); n.s(L"Last stop code: ").s(bs.detail[0] ? bs.detail : L"not recorded").c('.');
                    u32 code = 0; const wchar_t* p = wfind_ci(bs.detail, L"0x");
                    if (p && hp_num_parse(p, code) && hp_bugcheck_hint(code)) { n.s(L" That is "); n.s(hp_bugcheck_hint(code)).c('.'); }
                    else n.s(L" Undo recent overclocks and update the drivers you changed last.");
                }
                hc_unread(c, bs); }
            const HEvent& un = H.ev[EV_UNEXPECTED];
            {   HCheck& c = hc_add(HC_STABILITY, un.count >= 3 ? HK_BAD : un.count ? HK_WARN : HK_OK, L"Unexpected shutdowns");
                WB v(c.value, 112); if (un.count) health_events_line(v, un, 30, now); else v.s(L"None in 30 days");
                if (un.count) { WB n(c.note, 300); n.s(L"Windows restarted without shutting down cleanly: a crash, a power cut, or the power button held down");
                    if (un.detail[0]) n.s(L" (the last one ").s(un.detail).c(')'); n.c('.'); }
                hc_unread(c, un); }
            const HEvent& wf = H.ev[EV_WHEA_FATAL]; const HEvent& wc = H.ev[EV_WHEA_CORR];
            if (wf.count) {
                HCheck& c = hc_add(HC_STABILITY, HK_BAD, L"Hardware errors, uncorrected");
                WB v(c.value, 112); health_events_line(v, wf, 30, now);
                WB n(c.note, 300); if (wf.detail[0]) n.s(L"The last one: ").s(wf.detail).s(L". ");
                n.s(L"The hardware hit errors it couldn't fix. Undo CPU, memory and graphics overclocks first, then check temperatures; if it continues, test the memory.");
            }
            if (wc.count) {
                HCheck& c = hc_add(HC_STABILITY, HK_WARN, L"Hardware errors, corrected");
                WB v(c.value, 112); health_events_line(v, wc, 30, now);
                WB n(c.note, 300); if (wc.detail[0]) n.s(L"The last one: ").s(wc.detail).s(L". ");
                n.s(L"The hardware caught and fixed these itself. A few are harmless; a steady stream usually means an unstable overclock or a part starting to fail.");
            }
            if (!wf.count && !wc.count) { HCheck& c = hc_add(HC_STABILITY, HK_OK, L"Hardware errors"); wcopy(c.value, 112, L"None in 30 days"); if (!wf.ok) hc_unread(c, wf); else hc_unread(c, wc); }
            const HEvent& gr = H.ev[EV_GPU_RESET];
            {   HCheck& c = hc_add(HC_STABILITY, gr.count ? HK_WARN : HK_OK, L"Graphics driver resets");
                WB v(c.value, 112); if (gr.count) health_events_line(v, gr, 30, now); else v.s(L"None in 30 days");
                if (gr.count) wcopy(c.note, 300, L"The graphics driver stopped responding and Windows restarted it (the screen goes black for a moment). Common causes: an unstable graphics overclock, an old driver, or heat.");
                hc_unread(c, gr); }
            const HEvent& ac = H.ev[EV_APP_CRASH];
            {   HCheck& c = hc_add(HC_STABILITY, ac.count >= 10 ? HK_WARN : ac.count ? HK_INFO : HK_OK, L"Program crashes");
                WB v(c.value, 112); if (ac.count) health_events_line(v, ac, 7, now); else v.s(L"None in 7 days");
                if (ac.count && H.topApp[0]) { WB n(c.note, 300); n.s(L"Most often: ").s(H.topApp);
                    if (H.topAppN > 1) n.s(L" (").u((u64)H.topAppN).s(L" times)");
                    n.s(L". Crashes of one program are usually that program's problem; updating or reinstalling it helps."); }
                hc_unread(c, ac); }
            const HEvent& ah = H.ev[EV_APP_HANG];
            if (ah.count) {
                HCheck& c = hc_add(HC_STABILITY, HK_INFO, L"Programs that stopped responding");
                WB v(c.value, 112); health_events_line(v, ah, 7, now);
                if (ah.detail[0]) { WB n(c.note, 300); n.s(L"Last: ").s(ah.detail).c('.'); }
            }
            const HEvent& sv = H.ev[EV_SERVICE];
            if (sv.count) {
                HCheck& c = hc_add(HC_STABILITY, sv.count >= 10 ? HK_WARN : HK_INFO, L"Services that stopped unexpectedly");
                WB v(c.value, 112); health_events_line(v, sv, 30, now);
                if (sv.detail[0]) { WB n(c.note, 300); n.s(L"Last: ").s(sv.detail).s(L". Windows usually restarts them on its own."); }
            }
            int crashes = bs.count + un.count;
            if (crashes) sum.u((u64)crashes).s(crashes == 1 ? L" crash or hard restart" : L" crashes or hard restarts").s(L" in 30 days");
            else sum.s(L"No crashes in 30 days");
        }
    }

    // ---------------- storage
    {
        WB sum(g_hsum[HC_STORAGE], 96);
        if (!G.st.seq) { HCheck& c = hc_add(HC_STORAGE, HK_INFO, L"Drives"); wcopy(c.value, 112, L"Reading\x2026"); sum.s(L"Reading drives\x2026"); }
        int good = 0, bad = 0;
        for (int i = 0; i < G.st.diskN; i++) {
            const StorDisk& d = G.st.disk[i];
            wchar_t nm[64]; { WB w(nm, 64); w.s(L"Disk ").u((u64)d.num).s(L", ").s(d.model); }
            bool known = d.healthSrc != SHS_NONE;
            int s = !known ? HK_INFO : d.health == SH_BAD ? HK_BAD : d.health == SH_CAUTION ? HK_WARN : d.health == SH_GOOD ? HK_OK : HK_INFO;
            HCheck& c = hc_add(HC_STORAGE, s, nm);
            WB v(c.value, 112);
            if (d.asleep && !known) v.s(L"Asleep, not woken to check");
            else if (!known) v.s(L"Health not reported");
            else { v.s(health_word(d.health)); if (d.life >= 0) v.s(L", ").u((u64)d.life).s(d.lifeEstimate ? L"% life left (estimate)" : L"% life left"); }
            WB n(c.note, 300);
            if (known && d.health != SH_GOOD) sentence(n, d.healthWhy);
            if (known && d.health == SH_BAD) n.s(L" Back up what's on it now.");
            else if (known && d.health == SH_CAUTION) n.s(L" Keep a backup and watch it on the Storage tab.");
            if (!known && d.bus == BUS_USB && !G.os.elevated) n.s(L"Run as administrator to read it through the enclosure.");
            if (s == HK_OK) good++; if (s == HK_BAD || s == HK_WARN) bad++;
        }
        const StorVol* win = 0;
        for (int v = 0; v < G.st.volN; v++) if (G.st.vol[v].windows) win = &G.st.vol[v];
        if (win && win->readable && win->total) {
            double pct = 100.0 * (double)win->free / (double)win->total;
            u64 gb = win->free / 1073741824ull;
            int s = (gb < 5 || pct < 5) ? HK_BAD : (gb < 15 || pct < 10) ? HK_WARN : HK_OK;
            HCheck& c = hc_add(HC_STORAGE, s, L"Free space on the Windows drive");
            WB v(c.value, 112); sp_fmt_size(v, win->free, true); v.s(L" free of "); sp_fmt_size(v, win->total, true); v.s(L" (").u((u64)iround(pct)).s(L"%)");
            if (s != HK_OK) wcopy(c.note, 300, L"Windows needs room for updates, the page file and temporary files; a nearly full system drive slows everything down. Settings > System > Storage shows what to clean up.");
        }
        {   wchar_t full[96]; WB f(full, 96); int nf = 0;
            for (int v = 0; v < G.st.volN; v++) {
                const StorVol& x = G.st.vol[v];
                if (x.windows || !x.readable || !x.total || x.total < 1073741824ull) continue;
                double pct = 100.0 * (double)x.free / (double)x.total;
                if (pct < 10) { if (nf++) f.s(L", "); f.c(x.letter).s(L": ").u((u64)iround(pct)).s(L"% free"); }
            }
            if (G.st.seq && G.st.volN > 1) {
                HCheck& c = hc_add(HC_STORAGE, nf ? HK_WARN : HK_OK, L"Other volumes");
                if (nf) { wcopy(c.value, 112, full); wcopy(c.note, 300, L"Almost full. Files on a full volume get fragmented and new ones may fail to save."); }
                else wcopy(c.value, 112, L"All have at least 10% free");
            }
        }
        if (H.evOk) {
            const HEvent& de = H.ev[EV_DISK];
            HCheck& c = hc_add(HC_STORAGE, de.count ? HK_WARN : HK_OK, L"Disk and file system errors");
            WB v(c.value, 112); if (de.count) health_events_line(v, de, 30, now); else v.s(L"None in 30 days");
            if (de.count) { WB n(c.note, 300); if (de.detail[0]) { n.s(L"Last: ").s(de.detail).s(L". "); }
                n.s(L"Windows logged trouble reading or writing a drive. Check the drives' health above; USB drives pulled out without ejecting also cause these."); }
            hc_unread(c, de);
        }
        if (G.st.seq) {
            if (bad) sum.u((u64)bad).s(bad == 1 ? L" drive needs a look" : L" drives need a look");
            else if (G.st.diskN) sum.u((u64)G.st.diskN).s(G.st.diskN == 1 ? L" drive" : L" drives").s(good == G.st.diskN ? L", all healthy" : L" checked");
        }
    }

    // ---------------- memory
    {
        WB sum(g_hsum[HC_MEMORY], 96);
        if (G.mem.totalB) {
            HCheck& c = hc_add(HC_MEMORY, G.mem.loadPct >= 90 ? HK_WARN : HK_OK, L"Memory in use");
            WB v(c.value, 112); v.f((double)(G.mem.totalB - G.mem.availB) / 1073741824.0, 1).s(L" of ").f(G.mem.totalB / 1073741824.0, 1).s(L" GB (").u(G.mem.loadPct).s(L"%)");
            if (G.mem.loadPct >= 90) wcopy(c.note, 300, L"Nearly full, so Windows is moving memory out to the drive, which slows everything down. Close programs and browser tabs you don't need.");
            sum.u(G.mem.loadPct).s(L"% in use");
        }
        PerfInfo pi; mem_zero(&pi, sizeof pi); pi.cb = sizeof pi;
        if (K32GetPerformanceInfo(&pi, sizeof pi) && pi.commitLimit && pi.pageSize) {
            double used = (double)pi.commitTotal * pi.pageSize, lim = (double)pi.commitLimit * pi.pageSize, pct = 100.0 * used / lim;
            HCheck& c = hc_add(HC_MEMORY, pct >= 90 ? HK_WARN : HK_OK, L"Memory promised to programs");
            WB v(c.value, 112); v.f(used / 1073741824.0, 1).s(L" of ").f(lim / 1073741824.0, 1).s(L" GB (").u((u64)iround(pct)).s(L"%)");
            if (pct >= 90) wcopy(c.note, 300, L"Programs have reserved almost all the memory Windows can hand out (memory plus page file). When it runs out, programs crash. Let Windows manage the page file size, or close programs.");
            else wcopy(c.note, 300, L"Memory plus the page file. Running out makes programs crash, so this should stay well under 100%.");
        }
        const BoardInfo& b = G.board;
        if (b.dimmCount) {
            u32 rated = 0, conf = 0;
            for (int i = 0; i < b.dimmCount; i++) { if (b.dimm[i].speed > rated) rated = b.dimm[i].speed; if (b.dimm[i].confSpeed && (!conf || b.dimm[i].confSpeed < conf)) conf = b.dimm[i].confSpeed; }
            if (rated && conf) {
                bool slow = conf * 100 < rated * 95;
                HCheck& c = hc_add(HC_MEMORY, slow ? HK_INFO : HK_OK, L"Memory speed");
                WB v(c.value, 112); v.th(conf).s(L" MT/s");
                if (slow) { v.s(L", modules rated for ").th(rated).s(L" MT/s"); wcopy(c.note, 300, L"The memory runs slower than its modules allow. Turning on XMP or EXPO in the BIOS runs it at the rated speed, if the board and processor support it."); }
                else v.s(L", the modules' rated speed");
            }
            HCheck& c = hc_add(HC_MEMORY, b.dimmCount == 1 && b.slots >= 2 ? HK_INFO : HK_OK, L"Memory modules");
            WB v(c.value, 112); v.u((u64)b.dimmCount).s(b.dimmCount == 1 ? L" module" : L" modules");
            if (b.slots) v.s(L" in ").u((u64)b.slots).s(L" slots");
            v.s(L", "); fmt_mb_size(t, 24, b.totalMB); v.s(t).s(L" in total");
            if (b.dimmCount == 1 && b.slots >= 2) wcopy(c.note, 300, L"One module runs in single channel. A second matching module doubles memory bandwidth, which helps games and integrated graphics.");
        }
        if (!sum.n) sum.s(L"Not read");
    }

    // ---------------- battery and power
    {
        WB sum(g_hsum[HC_POWER], 96);
        const HBattery& bt = H.bat;
        if (!bt.count) {
            HCheck& c = hc_add(HC_POWER, HK_INFO, L"Battery");
            wcopy(c.value, 112, L"None found (a desktop PC, or the battery isn't reported)");
            sum.s(L"No battery");
        } else {
            if (bt.designMWh && bt.fullMWh && !bt.relative) {
                int pct = (int)((u64)bt.fullMWh * 100 / bt.designMWh);
                int s = pct >= 80 ? HK_OK : pct >= 60 ? HK_WARN : HK_BAD;
                HCheck& c = hc_add(HC_POWER, s, L"Battery capacity");
                WB v(c.value, 112); v.u((u64)(pct > 100 ? 100 : pct)).s(L"% of new (").f(bt.fullMWh / 1000.0, 1).s(L" of ").f(bt.designMWh / 1000.0, 1).s(L" Wh)");
                if (s == HK_WARN) wcopy(c.note, 300, L"The battery holds noticeably less than when it was new. That's normal wear; it lasts less per charge.");
                if (s == HK_BAD) wcopy(c.note, 300, L"The battery is worn and holds little charge. Consider replacing it, especially if the laptop shuts off before 0%.");
                sum.u((u64)(pct > 100 ? 100 : pct)).s(L"% capacity");
            }
            {   HCheck& c = hc_add(HC_POWER, (bt.powerState & 8) ? HK_WARN : HK_INFO, L"Charge");
                WB v(c.value, 112);
                int lvl = bt.fullMWh ? (int)((u64)bt.nowMWh * 100 / bt.fullMWh) : -1;
                if (lvl > 100) lvl = 100;
                if (lvl >= 0) v.u((u64)lvl).s(L"%");
                if (bt.powerState & 4) { v.s(lvl >= 0 ? L", charging" : L"Charging"); if (bt.rateOk && bt.rateMW > 0) v.s(L" at ").f(bt.rateMW / 1000.0, 1).s(L" W"); }
                else if (bt.powerState & 2) {
                    v.s(lvl >= 0 ? L", on battery" : L"On battery");
                    if (bt.rateOk && bt.rateMW < 0) {
                        v.s(L", using ").f(-bt.rateMW / 1000.0, 1).s(L" W");
                        u64 min = (u64)bt.nowMWh * 60 / (u64)(-bt.rateMW);
                        if (min > 0 && min < 48 * 60) v.s(L", about ").u(min / 60).s(L" h ").u(min % 60).s(L" min left");
                    }
                } else if (bt.powerState & 1) v.s(lvl >= 0 ? L", plugged in" : L"Plugged in");
                if (bt.powerState & 8) wcopy(c.note, 300, L"Critically low. Plug in the charger.");
                if (lvl >= 0) { if (sum.n) sum.s(L", "); sum.u((u64)lvl).s(L"% charged"); } }
            if (bt.cycles >= 0) { HCheck& c = hc_add(HC_POWER, HK_INFO, L"Charge cycles"); WB v(c.value, 112); v.th((u64)bt.cycles);
                wcopy(c.note, 300, L"Full charge-equivalents so far. Laptop batteries are usually rated for 300 to 1,000."); }
            if (bt.tempOk) {
                HCheck& c = hc_add(HC_POWER, bt.tempC10 >= 500 ? HK_WARN : HK_OK, L"Battery temperature");
                WB v(c.value, 112); v.f(bt.tempC10 / 10.0, 1).s(L" \x00B0" L"C");
                if (bt.tempC10 >= 500) wcopy(c.note, 300, L"Hot. Heat ages batteries quickly; keep the laptop off soft surfaces and out of the sun.");
            }
            if (bt.maker[0] || bt.name[0]) {
                HCheck& c = hc_add(HC_POWER, HK_INFO, L"Battery");
                WB v(c.value, 112); v.s(bt.maker); if (bt.maker[0] && bt.name[0]) v.c(' '); v.s(bt.name);
                if (bt.chem[0]) v.s(L", ").s(bt.chem);
                if (bt.mfgYear) { v.s(L", made ").u((u64)bt.mfgYear).c('-'); two_digits(v, (u32)bt.mfgMonth); }
                if (bt.count > 1) v.s(L" (").u((u64)bt.count).s(L" batteries)");
            }
        }
        {   HCheck& c = hc_add(HC_POWER, HK_INFO, L"Power plan");
            WB v(c.value, 112); v.s(G.os.powerPlan[0] ? G.os.powerPlan : L"Unknown");
            int pm = cpu_power_mode_get();
            if (pm >= 0 && pm <= 2) v.s(L", power mode ").s(pm == 0 ? L"best power efficiency" : pm == 1 ? L"balanced" : L"best performance");
            if (G.onBattery) v.s(L", on battery"); }
    }

    // ---------------- devices and drivers
    {
        WB sum(g_hsum[HC_DEVICES], 96);
        if (!H.devTotal) { HCheck& c = hc_add(HC_DEVICES, HK_INFO, L"Device Manager"); wcopy(c.value, 112, L"Couldn't be checked"); }
        else if (!H.devProblems) { HCheck& c = hc_add(HC_DEVICES, HK_OK, L"Device Manager"); WB v(c.value, 112); v.s(L"All ").th((u64)H.devTotal).s(L" devices working"); sum.s(L"All devices working"); }
        else {
            for (int i = 0; i < H.devN; i++) {
                const HDevice& d = H.dev[i];
                HCheck& c = hc_add(HC_DEVICES, HK_WARN, d.name);
                WB v(c.value, 112); if (d.cls[0]) v.s(d.cls).s(L", "); v.s(L"code ").u((u64)d.code);
                WB n(c.note, 300); n.s(L"It ").s(hp_problem_text(d.code)).s(L". ");
                switch (d.code) {
                case 28: case 18: case 39: n.s(L"Install its driver from the PC or device maker's website, or from Windows Update's optional updates."); break;
                case 14: n.s(L"Restart the PC."); break;
                case 10: case 43: case 31: case 37: n.s(L"Unplug and reconnect it if you can, then update or reinstall its driver."); break;
                case 52: n.s(L"Get a signed driver from the maker."); break;
                default: n.s(L"Device Manager shows the details.");
                }
            }
            if (H.devProblems > H.devN) { HCheck& c = hc_add(HC_DEVICES, HK_WARN, L"More devices"); WB v(c.value, 112); v.u((u64)(H.devProblems - H.devN)).s(L" more with problems"); }
            sum.u((u64)H.devProblems).s(H.devProblems == 1 ? L" device with a problem" : L" devices with problems");
        }
        if (H.devHidden) { HCheck& c = hc_add(HC_DEVICES, HK_INFO, L"Hidden system devices"); WB v(c.value, 112); v.u((u64)H.devHidden).s(L" with a problem code");
            wcopy(c.note, 300, L"Devices Device Manager doesn't list unless you choose View > Show hidden devices. Usually leftovers and harmless."); }
        if (H.devDisabled) { HCheck& c = hc_add(HC_DEVICES, HK_INFO, L"Turned-off devices"); WB v(c.value, 112); v.u((u64)H.devDisabled).s(H.devDisabled == 1 ? L" device disabled in Device Manager" : L" devices disabled in Device Manager"); }
        for (int i = 0; i < G.gpuN; i++) {
            const GpuInfo& g = G.gpu[i];
            int days = hp_days_since(g.driverDate, now);
            HCheck& c = hc_add(HC_DEVICES, days > 365 ? HK_INFO : HK_OK, g.name);
            WB v(c.value, 112); v.s(L"Driver ").s(g.driverVersion[0] ? g.driverVersion : L"version unknown");
            if (g.driverDate[0]) v.s(L", ").s(g.driverDate);
            if (days > 365) { WB n(c.note, 300); n.s(L"The graphics driver is over ").u((u64)(days / 365)).s(days >= 730 ? L" years old." : L" year old.").s(L" Newer drivers fix crashes and often add performance in recent games."); }
        }
        if (G.board.biosDate[0]) {
            int days = hp_days_since(G.board.biosDate, now);
            HCheck& c = hc_add(HC_DEVICES, days > 3 * 365 ? HK_INFO : HK_OK, L"BIOS");
            WB v(c.value, 112); v.s(G.board.biosVersion).s(L", ").s(G.board.biosDate);
            if (days > 3 * 365) wcopy(c.note, 300, L"Over three years old. Board makers fix bugs and security problems in BIOS updates; get them only from the maker's support page.");
        }
        if (!sum.n) sum.s(H.devTotal ? L"Checked" : L"Not checked");
    }

    // ---------------- security
    {
        WB sum(g_hsum[HC_SECURITY], 96);
        const HSecurity& s = H.sec;
        auto product_text = [](WB& v, const HProduct& p, bool sig) {
            v.s(p.name).s(L": ").s(p.state == 0 ? L"on" : p.state == 1 ? L"off" : p.state == 2 ? L"snoozed" : p.state == 3 ? L"expired" : L"state unknown");
            if (sig && p.state == 0) v.s(p.sig == 1 ? L", up to date" : p.sig == 0 ? L", out of date" : L"");
        };
        {   int st = HK_INFO; HCheck& c = hc_add(HC_SECURITY, HK_INFO, L"Antivirus");
            WB v(c.value, 112);
            const HProduct* on = 0; for (int i = 0; i < s.avN; i++) if (s.avp[i].state == 0) { on = &s.avp[i]; break; }
            if (on) { product_text(v, *on, true); st = on->sig == 0 ? HK_WARN : HK_OK;
                      if (on->sig == 0) wcopy(c.note, 300, L"Its virus definitions are out of date. Open it and update, or check that Windows Update works."); }
            else if (s.avN) { product_text(v, s.avp[0], true); st = s.avp[0].state == 2 ? HK_WARN : HK_BAD;
                      wcopy(c.note, 300, L"No antivirus is protecting this PC right now. Turn it back on in Windows Security (or your antivirus)."); }
            else if (s.av == 0) { v.s(L"Protected"); st = HK_OK; }
            else if (s.av == 2) { v.s(L"Not protected"); st = HK_BAD; wcopy(c.note, 300, L"Windows Security reports no working antivirus."); }
            else v.s(L"Not reported");
            c.state = st;
            if (on) { sum.s(on->name); } else if (st == HK_BAD) sum.s(L"Antivirus off"); }
        {   int st = HK_INFO; HCheck& c = hc_add(HC_SECURITY, HK_INFO, L"Firewall");
            WB v(c.value, 112);
            const HProduct* on = 0; for (int i = 0; i < s.fwN; i++) if (s.fwp[i].state == 0) { on = &s.fwp[i]; break; }
            if (on) { product_text(v, *on, false); st = HK_OK; }
            else if (s.fw == 0) { v.s(L"On"); st = HK_OK; }
            else if (s.fw == 2) { v.s(L"Off"); st = HK_BAD; wcopy(c.note, 300, L"The firewall is off, so programs and devices on the network can reach this PC. Turn it on in Windows Security."); }
            else if (s.fwN) { product_text(v, s.fwp[0], false); st = HK_WARN; }
            else v.s(L"Not reported");
            c.state = st; }
        if (s.uac >= 0) {
            HCheck& c = hc_add(HC_SECURITY, s.uac == 0 ? HK_OK : s.uac == 2 ? HK_WARN : HK_INFO, L"User Account Control");
            wcopy(c.value, 112, s.uac == 0 ? L"On" : s.uac == 2 ? L"Off or lowered" : L"Not monitored");
            if (s.uac == 2) wcopy(c.note, 300, L"Programs can change the system without asking. Turn it back up in Control Panel > User Accounts.");
        }
        const OsInfo& o = G.os;
        {   HCheck& c = hc_add(HC_SECURITY, o.secureBoot == 1 ? HK_OK : HK_INFO, L"Secure Boot");
            wcopy(c.value, 112, o.secureBoot == 1 ? L"On" : o.secureBoot == 0 ? L"Off" : L"Couldn't check");
            if (o.secureBoot == 0) wcopy(c.note, 300, L"Secure Boot stops malware that loads before Windows. Windows 11 and some games' anti-cheat expect it; it's a BIOS setting."); }
        {   HCheck& c = hc_add(HC_SECURITY, o.tpm == 20 ? HK_OK : HK_INFO, L"TPM security chip");
            wcopy(c.value, 112, o.tpm == 20 ? L"Version 2.0" : o.tpm == 12 ? L"Version 1.2" : o.tpm == 0 ? L"Not found" : L"Couldn't check");
            if (o.tpm == 0 || o.tpm == 12) wcopy(c.note, 300, L"Windows 11, BitLocker and Windows Hello use TPM 2.0. On most PCs it's a BIOS setting (fTPM or PTT)."); }
        {   HCheck& c = hc_add(HC_SECURITY, o.hvci == 1 ? HK_OK : HK_INFO, L"Memory integrity");
            wcopy(c.value, 112, o.hvci == 1 ? L"On" : o.hvci == 0 ? L"Off" : L"Couldn't check");
            if (o.hvci == 0) wcopy(c.note, 300, L"Core isolation's memory integrity blocks malicious and vulnerable drivers. It can cost a little gaming performance."); }
        if (!sum.n) sum.s(L"Security checked");
    }

    // ---------------- updates and restarts
    {
        WB sum(g_hsum[HC_UPDATES], 96);
        {   HCheck& c = hc_add(HC_UPDATES, H.rebootUpdates ? HK_WARN : HK_OK, L"Restart for updates");
            wcopy(c.value, 112, H.rebootUpdates ? L"Needed" : L"Not needed");
            if (H.rebootUpdates) wcopy(c.note, 300, L"Windows installed updates that finish when you restart. Until then some fixes aren't active.");
            sum.s(H.rebootUpdates ? L"Restart needed" : L""); }
        if (H.rebootFiles) { HCheck& c = hc_add(HC_UPDATES, HK_INFO, L"Waiting for a restart"); wcopy(c.value, 112, L"A program's setup finishes at the next restart"); }
        if (H.evOk) {
            const HEvent& f = H.ev[EV_UPDATE_FAIL];
            HCheck& c = hc_add(HC_UPDATES, f.count ? HK_WARN : HK_OK, L"Failed updates");
            WB v(c.value, 112); if (f.count) health_events_line(v, f, 30, now); else v.s(L"None in 30 days");
            if (f.count) { WB n(c.note, 300); if (f.detail[0]) n.s(L"Last: ").s(f.detail).s(L". ");
                n.s(L"Windows Update usually retries. If one keeps failing, Settings > Windows Update > Update history has the error."); }
            hc_unread(c, f);
            const HEvent& ok = H.ev[EV_UPDATE_OK];
            HCheck& u = hc_add(HC_UPDATES, ok.count ? HK_OK : HK_WARN, L"Last installed update");
            WB uv(u.value, 112);
            if (ok.count && ok.lastSec) { hp_ago(uv, now, ok.lastSec); uv.s(L" (").u((u64)ok.count).s(ok.count == 1 ? L" update" : L" updates").s(L" in 90 days)");
                if (ok.detail[0]) wcopy(u.note, 300, ok.detail); }
            else { uv.s(L"None in 90 days"); wcopy(u.note, 300, L"Windows hasn't installed updates for three months. Check Settings > Windows Update."); }
            hc_unread(u, ok);
            if (!sum.n) { if (f.count) sum.s(L"An update failed"); else if (ok.count) sum.s(L"Up to date"); else sum.s(L"No recent updates"); }
        }
        {   u64 up = GetTickCount64() / 1000;
            HCheck& c = hc_add(HC_UPDATES, up > 14 * 86400ull ? HK_INFO : HK_OK, L"Time since restart");
            WB v(c.value, 112); hp_duration(v, up);
            if (up > 14 * 86400ull) wcopy(c.note, 300, L"A restart now and then applies updates and clears out memory that drivers leak. With Fast Startup on, Shut down doesn't reset this; Restart does."); }
        if (!sum.n) sum.s(L"Checked");
    }

    // ---------------- performance
    {
        WB sum(g_hsum[HC_PERF], 96);
        {   // the silent performance killers: each check says what it found and, if it's a problem, what to change
            int issues = 0; PkRes r; const BoardInfo& bd = G.board;
            auto add = [&](const wchar_t* name) { HCheck& c = hc_add(HC_PERF, r.state, name); wcopy(c.value, 112, r.value); wcopy(c.note, 420, r.note); if (r.state == HK_WARN) issues++; };
            {   u32 conf = 0, rated = 0; int type = 0; bool sodimm = false; const wchar_t* part = L"";
                for (int i = 0; i < bd.dimmCount; i++) {
                    const Dimm& d = bd.dimm[i];
                    if (d.confSpeed > conf) conf = d.confSpeed;
                    if (d.speed > rated) rated = d.speed;
                    if (!type) { type = d.memType; part = d.part; sodimm = d.formFactor == 0x0D; }
                }
                if (pk_ram(type, rated, conf, part, sodimm, r)) add(L"Memory speed (XMP / EXPO)");
            }
            for (int i = 0; i < G.gpuN; i++) {
                const GpuInfo& g = G.gpu[i]; const GpuLive& l = G.gl[i];
                wchar_t nm[96];
                u64 bar = 0; for (int k = 0; k < G.hl.gpuBarN; k++) if (G.hl.gpuBar[k].ven == g.vendorId && G.hl.gpuBar[k].dev == g.deviceId) bar = G.hl.gpuBar[k].bytes;
                if (pk_bar(g.vramBytes, bar, g.integrated, r)) add(G.gpuN > 1 ? (WB(nm, 96).s(L"Resizable BAR, ").s(g.name), nm) : L"Resizable BAR / Smart Access Memory");
                if (g.nv && l.ok && !g.integrated && pk_pcie((int)l.pcieGen, (int)l.pcieWidth, (int)g.pcieGenMax, (int)g.pcieWidthMax, (int)l.loadPct, r))
                    add(G.gpuN > 1 ? (WB(nm, 96).s(L"Graphics card link, ").s(g.name), nm) : L"Graphics card PCIe link");
            }
            for (int i = 0; i < G.hl.dispN; i++) {
                const HDisplay& d = G.hl.disp[i]; wchar_t nm[64]; WB w(nm, 64); w.s(L"Monitor refresh rate"); if (G.hl.dispN > 1) w.s(L", display ").u((u64)(i + 1));
                if (pk_refresh(d.curHz, d.maxHz, d.w, d.h, r)) add(nm);
            }
            {   const CpuPower& cp = G.cpuPow; int pm = cpu_power_mode_get();
                if (pk_power(cp.have[CP_MAXSTATE] ? (int)cp.ac[CP_MAXSTATE] : -1, cp.have[CP_BOOST] ? (int)cp.ac[CP_BOOST] : -1, cp.have[CP_FREQ] ? (int)cp.ac[CP_FREQ] : 0,
                             cp.have[CP_EPP] ? (int)cp.ac[CP_EPP] : -1, pm >= 0 ? pm : -1, r)) add(L"Power plan and boost clocks");
            }
            if (issues) sum.u((u64)issues).s(issues == 1 ? L" gaming issue" : L" gaming issues");
        }
        if (G.cpuLimitOk) {
            HCheck& c = hc_add(HC_PERF, G.cpuLimitPct < 100 ? HK_WARN : HK_OK, L"Processor clock limit");
            WB v(c.value, 112);
            if (G.cpuLimitPct < 100) { v.s(L"Held to ").u((u64)G.cpuLimitPct).s(L"% of its rated clock");
                wcopy(c.note, 300, L"Windows reports a thermal limit on the processor right now. Check the cooling; on a laptop, a quiet or cool mode can also do this."); }
            else v.s(L"Not limited");
            if (sum.n) sum.s(L", "); sum.s(G.cpuLimitPct < 100 ? L"Processor held back" : L"Processor not held back");
        }
        if (G.cpuL.ready) {
            HCheck& c = hc_add(HC_PERF, G.cpuL.totalLoad >= 90 ? HK_INFO : HK_OK, L"Processor load");
            WB v(c.value, 112); v.u((u64)iround(G.cpuL.totalLoad)).s(L"% busy");
            if (G.cpuL.totalLoad >= 90) wcopy(c.note, 300, L"Something is using nearly the whole processor. Task Manager's Processes tab shows what.");
        }
        for (int i = 0; i < G.gpuN; i++) {
            const GpuLive& l = G.gl[i];
            if (!G.gpu[i].nv || !l.ok || !l.limitOk) continue;
            u64 r = l.limitReasons;
            int s = HK_OK; const wchar_t* val = L"Running at full speed"; const wchar_t* note = 0;
            if (r & (GPU_LIMIT_HW_THERMAL | GPU_LIMIT_SW_THERMAL)) { s = HK_WARN; val = L"Slowed down by heat"; note = L"The card is lowering its clocks to stay cool. Clean its fans and check the case airflow."; }
            else if (r & (GPU_LIMIT_HW | GPU_LIMIT_POWER_BRAKE)) { s = HK_WARN; val = L"Slowed down by its hardware protection"; note = L"The card's own protection cut its clocks (power delivery or temperature). Check the power cables and the power supply."; }
            else if (r & GPU_LIMIT_POWER) { s = HK_INFO; val = L"At its power limit"; note = L"Normal under heavy load: the card boosts as far as its power limit allows."; }
            else if (r & GPU_LIMIT_IDLE) val = L"Idle";
            wchar_t nm[64]; WB w(nm, 64); w.s(G.gpu[i].name).s(L" limits");
            HCheck& c = hc_add(HC_PERF, s, nm); wcopy(c.value, 112, val); if (note) wcopy(c.note, 300, note);
        }
        PerfInfo pi; mem_zero(&pi, sizeof pi); pi.cb = sizeof pi;
        if (K32GetPerformanceInfo(&pi, sizeof pi)) {
            HCheck& c = hc_add(HC_PERF, HK_INFO, L"Running now");
            WB v(c.value, 112); v.th(pi.processes).s(L" programs and services, ").th(pi.threads).s(L" threads, ").th(pi.handles).s(L" handles");
        }
        if (!sum.n) sum.s(L"Checked");
    }
}

// A ring from 12 o'clock clockwise, frac of a full turn, without sin/cos (no maths library): the point is
// rotated step by step, with the step's sine and cosine from their series.
static void ring_arc(int cx, int cy, int r0, int r1, double frac, COLORREF col) {
    const int N = 144;
    int seg = (int)(frac * N + 0.5); if (seg <= 0) return; if (seg > N) seg = N;
    double d = 6.283185307179586 / N, d2 = d * d;
    double cd = 1 - d2 / 2 + d2 * d2 / 24 - d2 * d2 * d2 / 720, sd = d - d * d2 / 6 + d * d2 * d2 / 120 - d * d2 * d2 * d2 / 5040;
    static double xs[N + 1], ys[N + 1];
    double x = 0, y = -1;
    for (int i = 0; i <= seg; i++) { xs[i] = x; ys[i] = y; double nx = x * cd - y * sd, ny = x * sd + y * cd; x = nx; y = ny; }
    static POINT pts[2 * (N + 1)];
    int n = 0;
    for (int i = 0; i <= seg; i++) pts[n++] = {cx + (int)(xs[i] * r1 + (xs[i] < 0 ? -0.5 : 0.5)), cy + (int)(ys[i] * r1 + (ys[i] < 0 ? -0.5 : 0.5))};
    for (int i = seg; i >= 0; i--) pts[n++] = {cx + (int)(xs[i] * r0 + (xs[i] < 0 ? -0.5 : 0.5)), cy + (int)(ys[i] * r0 + (ys[i] < 0 ? -0.5 : 0.5))};
    HGDIOBJ ob = SelectObject(U.dc, GetStockObject(DC_BRUSH)), op = SelectObject(U.dc, GetStockObject(NULL_PEN));
    SetDCBrushColor(U.dc, col); Polygon(U.dc, pts, n);
    SelectObject(U.dc, ob); SelectObject(U.dc, op);
    if (seg < N) {   // round ends
        int rm = (r0 + r1) / 2, rr = (r1 - r0) / 2;
        circle(cx + (int)(xs[0] * rm), cy + (int)(ys[0] * rm), rr, col, col, 1);
        circle(cx + (int)(xs[seg] * rm), cy + (int)(ys[seg] * rm), rr, col, col, 1);
    }
}

static void hc_counts(int cat, int& ok, int& info, int& warn, int& bad) {
    ok = info = warn = bad = 0;
    for (int i = 0; i < g_hcN; i++) {
        if (cat >= 0 && g_hc[i].cat != cat) continue;
        int s = g_hc[i].state; if (s == HK_OK) ok++; else if (s == HK_INFO) info++; else if (s == HK_WARN) warn++; else bad++;
    }
}
static void hc_status(int cat, wchar_t* out, int cap, COLORREF& col) {
    int ok, info, warn, bad; hc_counts(cat, ok, info, warn, bad);
    WB w(out, cap);
    if (bad) { w.u((u64)bad).s(bad == 1 ? L" problem" : L" problems"); col = C_BAD; }
    else if (warn) { w.u((u64)warn).s(L" to look at"); col = C_WARN; }
    else if (!ok && info) { w.s(L"For your information"); col = C_MUTED; }
    else { w.s(L"All good"); col = C_GOOD; }
}

// The score ring's travelling wave goes once round per this many ms: the quickest of the health worker's own refresh timers (battery and power, every 10 s).
static const unsigned HEALTH_WAVE_MS = 10000;
// The score ring animates on its own: between full paints only its square is redrawn (20 a second), over a copy of
// what was behind it, and only that square goes to the screen. Each full paint takes three snapshots of the square: the
// background before the ring, the finished ring with its text, and the same square once everything else is painted.
// If the last two differ, something (a tooltip, a menu) lies over the ring, and full paints carry the animation instead.
static int nav_w();
struct Snap { HDC dc; HBITMAP bmp; HGDIOBJ old; unsigned* px; int w, h; };
static struct RingLive { bool drawn, partial; int cx, cy, r0, r1; double frac; COLORREF col; wchar_t sc[8]; RECT scR, lbR, vis; Snap bg, a, b; } RL;
static bool snap_ensure(Snap& s, int w, int h, HDC ref) {
    if (s.dc && s.w == w && s.h == h) return s.px != 0;
    if (s.dc) { SelectObject(s.dc, s.old); DeleteObject(s.bmp); DeleteDC(s.dc); s.dc = 0; s.px = 0; }
    if (w <= 0 || h <= 0) return false;
    BITMAPINFO bi; mem_zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    bi.bmiHeader.biXPelsPerMeter = 0x0C0C;   // marks a snapshot for the preview harness
    void* bits = 0; s.dc = CreateCompatibleDC(ref); s.bmp = CreateDIBSection(ref, &bi, DIB_RGB_COLORS, &bits, 0, 0);
    s.px = (unsigned*)bits; s.old = SelectObject(s.dc, s.bmp); s.w = w; s.h = h;
    return s.px != 0;
}
static void snap_free(Snap& s) { if (s.dc) { SelectObject(s.dc, s.old); DeleteObject(s.bmp); DeleteDC(s.dc); } s.dc = 0; s.px = 0; s.w = s.h = 0; }
static void ring_live_free() { snap_free(RL.bg); snap_free(RL.a); snap_free(RL.b); RL.drawn = RL.partial = false; }
static void snap_take(Snap& s) { BitBlt(s.dc, 0, 0, s.w, s.h, U.dc, RL.vis.left, RL.vis.top, SRCCOPY); }
static double ring_wave() { return G.animOn ? (double)(GetTickCount64() % HEALTH_WAVE_MS) / HEALTH_WAVE_MS : -1.0; }
static void ring_live_begin(int cx, int cy, int r0, int r1, double frac, COLORREF col) {
    RL.cx = cx; RL.cy = cy; RL.r0 = r0; RL.r1 = r1; RL.frac = frac; RL.col = col; RL.drawn = false;
    int half = ring_glow_extent(r1);
    RECT v = R(imax(cx - half, nav_w()), imax(cy - half, U.clipTop), imin(cx + half, G.W), imin(cy + half, U.clipBottom));
    RL.vis = v;
    int w = v.right - v.left, h = v.bottom - v.top;
    if (w <= 0 || h <= 0 || U.dc != G.memDC) return;
    if (!snap_ensure(RL.bg, w, h, U.dc) || !snap_ensure(RL.a, w, h, U.dc) || !snap_ensure(RL.b, w, h, U.dc)) return;
    snap_take(RL.bg); RL.drawn = true;
}
static void ring_live_text() {
    text(RL.sc, RL.scR, F_BIG, C_INK, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    text(L"health score", RL.lbR, F_TINY, C_MUTED, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}
static void ring_live_end() { if (RL.drawn) snap_take(RL.a); }
static void ring_live_check() {   // end of a full paint: is the ring still on top?
    RL.partial = false;
    if (!RL.drawn) return;
    snap_take(RL.b); GdiFlush();
    int n = RL.a.w * RL.a.h; const unsigned* p = RL.a.px; const unsigned* q = RL.b.px;
    for (int i = 0; i < n; i++) if (p[i] != q[i]) return;
    RL.partial = true;
}
static void ring_tick() {
    if (!RL.drawn || !RL.partial || !G.memDC || G.bw != G.W || G.bh != G.H || G.hidden || G.fxTimer) return;
    RECT v = RL.vis; int w = v.right - v.left, h = v.bottom - v.top;
    HDC old = U.dc; U.dc = G.memDC;
    BitBlt(G.memDC, v.left, v.top, w, h, RL.bg.dc, 0, 0, SRCCOPY);
    int sv = SaveDC(G.memDC); IntersectClipRect(G.memDC, v.left, v.top, v.right, v.bottom);
    ring_glow(RL.cx, RL.cy, RL.r0, RL.r1, RL.frac, RL.col, C_RAISE, ring_wave());
    ring_live_text();
    RestoreDC(G.memDC, sv); U.dc = old;
    HDC wd = GetDC(G.hwnd); BitBlt(wd, v.left, v.top, w, h, G.memDC, v.left, v.top, SRCCOPY); ReleaseDC(G.hwnd, wd);
}

static void health_hero(Layout& L) {
    int ok, info, warn, bad; hc_counts(-1, ok, info, warn, bad);
    int score = hp_score(bad, warn);
    COLORREF col = bad ? C_BAD : warn ? C_WARN : C_GOOD;
    int h = S(176);
    RECT card = R(L.left, L.y, L.right, L.y + h);
    rrect(card, S(12), mix(C_FIELD, col, 0.07), C_LINE);
    int cx = L.left + S(104), cy = L.y + h / 2, r1 = S(70), r0 = S(58);
    ring_live_begin(cx, cy, r0, r1, score / 100.0, col);
    ring_glow(cx, cy, r0, r1, score / 100.0, col, C_RAISE, ring_wave());
    { WB s(RL.sc, 8); s.u((u64)score); }
    RL.scR = R(cx - r0, cy - S(36), cx + r0, cy + S(26)); RL.lbR = R(cx - r0, cy + S(20), cx + r0, cy + S(38));
    ring_live_text();
    ring_live_end();
    int x = L.left + S(210), right = L.right - S(22), y = L.y + S(22);
    text(hp_verdict(bad, warn), R(x, y, right, y + S(30)), F_H2, col);
    y += S(36);
    struct { int n; const wchar_t* one; const wchar_t* many; COLORREF c; } k[4] = {
        {ok, L" fine", L" fine", C_GOOD}, {warn, L" to look at", L" to look at", C_WARN}, {bad, L" problem", L" problems", C_BAD}, {info, L" for your information", L" for your information", C_MUTED}};
    int lx = x;
    for (auto& e : k) {
        if (!e.n && e.c != C_GOOD) continue;
        wchar_t b[48]; WB w(b, 48); w.u((u64)e.n).s(e.n == 1 ? e.one : e.many);
        circle(lx + S(5), y + S(9), S(5), e.c, e.c, 1);
        text(b, R(lx + S(15), y, lx + S(15) + text_w(b, F_SMALLB) + S(4), y + S(18)), F_SMALLB, C_INK);
        lx += S(15) + text_w(b, F_SMALLB) + S(22);
    }
    y += S(30);
    // the most important findings, problems first
    int shown = 0;
    for (int pass = HK_BAD; pass >= HK_WARN && shown < 3; pass--)
        for (int i = 0; i < g_hcN && shown < 3; i++) {
            const HCheck& c = g_hc[i];
            if (c.state != pass) continue;
            wchar_t b[200]; WB w(b, 200); w.s(c.name).s(L": ").s(c.value);
            circle(x + S(4), y + S(10), S(4), hk_col(pass), hk_col(pass), 1);
            int cw = text_w(kHcName[c.cat], F_SMALL);
            text(kHcName[c.cat], R(x + S(16), y, x + S(16) + cw + S(2), y + S(20)), F_SMALL, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            text(b, R(x + S(28) + cw, y, right, y + S(20)), F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += S(24); shown++;
        }
    if (!shown) {
        draw_wrap(L"Nothing needs your attention. Each section below lists what was checked.", x, y, right - x, F_BODY, C_MUTED);
    }
    L.y += h + S(16);
}

static void health_tiles(Layout& L) {
    int gap = S(12), cols = 3, w = (L.right - L.left - gap * (cols - 1)) / cols, h = S(88);
    for (int k = 0; k < HC_COUNT; k++) {
        int c = kHcOrder[k], col = k % cols, row = k / cols;
        int x = L.left + col * (w + gap), y = L.y + row * (h + gap);
        RECT r = R(x, y, x + w, y + h);
        wchar_t st[48]; COLORREF sc; hc_status(c, st, 48, sc);
        bool hv = hovered(H_HTILE, c);
        rrect(r, S(10), hv ? C_TABHOV : C_FIELD, hv ? C_EDGE : C_LINE);
        rrect(R(x, y + S(14), x + S(4), y + h - S(14)), S(2), sc, sc);
        text(kHcName[c], R(x + S(18), y + S(12), x + w - S(12), y + S(32)), F_BODYB, C_INK);
        text(st, R(x + S(18), y + S(34), x + w - S(12), y + S(54)), F_SMALLB, sc);
        text(g_hsum[c], R(x + S(18), y + S(56), x + w - S(12), y + S(76)), F_SMALL, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        add_hit(r, H_HTILE, c, true);
    }
    L.y += 3 * h + 2 * gap + S(18);
}

static void health_section(Layout& L, int cat) {
    int top; card_begin(L, kHcName[cat], top);
    G.hsecY[cat] = top + G.scroll[T_HEALTH] - S(20);
    wchar_t st[48]; COLORREF sc; hc_status(cat, st, 48, sc);
    int bw = text_w(st, F_SMALLB) + S(12);
    badge(L.right - S(14) - bw, top + S(10), st, mix(C_FIELD, sc, 0.25), sc == C_MUTED ? C_INK : sc);
    int x0 = L.left + S(14), x1 = L.right - S(14), vx = x0 + (x1 - x0) * 38 / 100;
    bool firstRow = true, anyProblem = false;
    int hok, hinfo, hwarn, hbad; hc_counts(cat, hok, hinfo, hwarn, hbad);
    bool open = G.hfold[cat] == 1 || (G.hfold[cat] == 0 && hwarn + hbad > 0);   // a card that is all good folds to its title
    { const wchar_t* fl = open ? L"Hide" : L"Show details"; int fw = text_w(fl, F_SMALL);
      text(fl, R(L.right - S(14) - bw - S(12) - fw, top + S(10), L.right - S(14) - bw - S(12), top + S(30)), F_SMALL, hovered(H_HFOLD, cat) ? C_INK : C_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
      add_hit(R(L.left, top, L.right, top + S(38)), H_HFOLD, cat, true); }
    if (!open) { L.y = top + S(26); card_end(L, top); return; }
    for (int i = 0; i < g_hcN; i++) {
        const HCheck& c = g_hc[i];
        if (c.cat != cat) continue;
        if (!firstRow) hline(x0, x1, L.y, C_LINESOFT);
        firstRow = false;
        int y = L.y + S(8);
        COLORREF dc = hk_col(c.state);
        circle(x0 + S(5), y + S(10), S(5), dc, dc, 1);
        text(c.name, R(x0 + S(20), y, vx - S(12), y + S(20)), F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        COLORREF vc = c.state == HK_BAD ? C_BAD : c.state == HK_WARN ? C_WARN : C_INK;
        text(c.value, R(vx, y, x1, y + S(20)), c.state >= HK_WARN ? F_BODYB : F_BODY, vc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += S(22);
        if (c.note[0]) y += draw_wrap(c.note, vx, y, x1 - vx, F_SMALL, C_MUTED) + S(2);
        if (c.state >= HK_WARN) anyProblem = true;
        L.y = y + S(8);
    }
    if (anyProblem) {   // one way forward per card: the page where these can be looked into or fixed
        static const int kGo[HC_COUNT] = { T_TEMPS, T_TESTS, T_STORAGE, T_MEMORY, T_BATTERY, T_OS, T_OS, T_OS, T_CPU };
        static const wchar_t* const kGoLbl[HC_COUNT] = { L"Open Graph", L"Open Tests", L"Open Storage", L"Open Memory", L"Open Battery", L"Open Windows", L"Open Windows", L"Open Windows", L"Open Processor" };
        hline(x0, x1, L.y, C_LINESOFT); L.y += S(10);
        button(x0, L.y, kGoLbl[cat], H_HGO, kGo[cat], false, true, true); L.y += S(32);
    }
    card_end(L, top);
}

// ---- "Why is my PC slow?" (System health tab). Rules and wording: slow.h.
static void slow_run() {
    SlowIn in; mem_zero(&in, sizeof in);
    in.cpuOk = G.cpuL.ready; in.cpuLoad = G.cpuL.totalLoad;
    if (G.cpuL.ready && G.cpu.maxMHz) in.clockPct = 100.0 * G.cpuL.avgEffMHz / (double)G.cpu.maxMHz;
    in.tempWarn = cpu_warn();
    if (full_on() && G.fl.pkgTempOk && temp_ok(G.fl.pkgTemp)) { in.tempOk = true; in.cpuTemp = G.fl.pkgTemp; }
    else { double f; if (fw_cpu_temp(&f)) { in.tempOk = true; in.cpuTemp = f; } }
    mem_sample(G.mem); if (G.mem.totalB) { in.memOk = true; in.memPct = G.mem.loadPct; }
    if (G.spaceOk && G.spaceTotal) { in.spaceOk = true; in.spacePct = 100.0 * (double)G.spaceFree / (double)G.spaceTotal; }
    for (int k = 0; k < G.st.diskN; k++) { const StorDisk& d = G.st.disk[k]; if (!d.perfOk) continue; if (!in.diskOk || d.activePct > in.diskBusy) { in.diskOk = true; in.diskBusy = d.activePct; in.diskRespMs = d.respMs; } }
    int gi = temp_gpu();
    if (gi >= 0 && G.gl[gi].ok) { in.gpuOk = true; in.gpuLoad = G.gl[gi].loadPct; in.gpuTemp = G.gl[gi].tempC; in.gpuWarn = (u32)G.th.warn[TS_GPU]; }
    in.onBattery = G.onBattery;
    { SYSTEM_POWER_STATUS ps; mem_zero(&ps, sizeof ps); if (GetSystemPowerStatus(&ps)) in.batterySaver = (ps.SystemStatusFlag & 1) != 0; }
    if (proc_top(g_slowProcs, true)) {   // quick: this runs on the window's thread, so no 0.3 s wait for a second pass
        if (g_slowProcs.nCpu > 0) { wcopy(in.topName, 40, g_slowProcs.byCpu[0].name); in.topCpu = g_slowProcs.byCpu[0].cpu; }
        if (g_slowProcs.nMem > 0) { wcopy(in.memName, 40, g_slowProcs.byMem[0].name); in.memMB = (double)g_slowProcs.byMem[0].mem / 1048576.0; }
    }
    if (G.htrendFor != G.hrecN) { G.htrend = hist_trend(g_hrec, G.hrecN, bench_now()); G.htrendFor = G.hrecN; }
    in.trendHotter = hist_hotter(G.htrend); in.trendDiff = G.htrend.cpu && G.htrend.cpuDiff > G.htrend.gpuDiff ? G.htrend.cpuDiff : G.htrend.gpuDiff;
    { int ok, info, warn, bad; hc_counts(-1, ok, info, warn, bad); in.healthBad = bad; }
    slow_diagnose(in, g_slow); g_slowHave = true;
}
static void tab_health(Layout& L) {
    health_build();
    int ok, info, warn, bad; hc_counts(-1, ok, info, warn, bad);
    wchar_t sub[200]; WB s(sub, 200);
    if (G.hl.seq) {
        s.u((u64)g_hcN).s(L" checks");
        if (G.hl.readTick) { s.s(L", read "); hp_ago(s, GetTickCount64() / 1000, G.hl.readTick / 1000); }
        s.s(L". Windows' own records cover the last 30 days.");
    }
    int bw = text_w(L"Check again", F_BODYB) + S(20);
    button(L.right - bw, L.y, L"Check again", H_HREFRESH, 0, false, G.hl.seq != 0, false, -1, S(20));
    heading(L, L"System health", sub);
    if (G.hl.state == HS_FAILED) { notice(L, 0, L"The health checks couldn't start."); return; }
    if (!G.hl.seq) { notice(L, 1, L"Checking your system\x2026"); return; }
    health_hero(L);
    health_tiles(L);
    for (int k = 0; k < HC_COUNT; k++) health_section(L, kHcOrder[k]);
    para_card(L, L"Nothing here changes your PC: every check only reads. Stability, storage errors and updates come from Windows' event log, devices from Device Manager, security from Windows Security, and the battery from Windows' battery driver.", C_MUTED, F_SMALL);
}

// ---- Settings: remote monitoring and alerts
static bool clip_set(const wchar_t* t) {
    if (!OpenClipboard(G.hwnd)) return false;
    EmptyClipboard();
    int n = wlen(t); bool ok = false;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)(n + 1) * sizeof(wchar_t));
    if (g) {
        wchar_t* p = (wchar_t*)GlobalLock(g);
        if (p) { mem_copy(p, t, (usize)(n + 1) * sizeof(wchar_t)); GlobalUnlock(g); ok = SetClipboardData(CF_UNICODETEXT, g) != 0; }
        if (!ok) GlobalFree(g);
    }
    CloseClipboard();
    return ok;
}
static bool clip_get(wchar_t* out, int cap) {
    out[0] = 0;
    if (!OpenClipboard(G.hwnd)) return false;
    HANDLE g = GetClipboardData(CF_UNICODETEXT); bool ok = false;
    if (g) { const wchar_t* p = (const wchar_t*)GlobalLock(g); if (p) { wcopy(out, cap, p); GlobalUnlock(g); ok = true; } }
    CloseClipboard();
    wtrim(out);
    return ok;
}
static bool alerts_new_topic() {
    u8 b[10]; char t[20];
    if (!sys_random(b, 10)) return false;
    rp_key_text(b, 10, t);
    int k = 0; const char* pre = "OSOVR-"; for (; pre[k]; k++) G.alTopic[k] = pre[k];
    for (int i = 0; t[i] && k < 47; i++) G.alTopic[k++] = t[i];
    G.alTopic[k] = 0;
    return true;
}
static void ip_text(WB& w, const u8* ip) { w.u(ip[0]).c('.').u(ip[1]).c('.').u(ip[2]).c('.').u(ip[3]); }
// https://192.168.1.23:8770/#e=code (ts: the Tailscale address instead). The code is good for one phone, once, for ten minutes; it is not a key.
static bool remote_url(wchar_t* out, int cap, const RemoteStatus& st, bool ts) {
    WB w(out, cap); char code[32];
    if (!(ts ? st.tsOk : st.ipOk) || !st.port || !remote_enroll_code(code, 0)) return false;
    w.s(L"https://"); ip_text(w, ts ? st.tsIp : st.ip); w.c(':').u((u64)st.port).s(L"/#e=").a(code);
    return true;
}
static void ago_text(WB& w, u64 tick) {
    u64 s = (GetTickCount64() - tick) / 1000;
    if (s < 60) w.u(s).s(L" s ago"); else if (s < 3600) w.u(s / 60).s(L" min ago"); else w.u(s / 3600).s(L" h ago");
}
// A QR code (black on white, with the quiet zone it needs around it), mod pixels per module. Returns its size.
static int qr_box(int x, int y, int mod, const wchar_t* text, int slot) {
    static QrCode q[3]; static wchar_t last[3][200];
    if (!weq(last[slot], text)) {
        char a[200]; int n = 0; for (; text[n] && n < 199; n++) a[n] = (char)text[n]; a[n] = 0;
        if (!qr_encode(a, n, q[slot])) q[slot].size = 0;
        wcopy(last[slot], 200, text);
    }
    const QrCode& c = q[slot];
    if (!c.size) return 0;
    int quiet = 4, sz = (c.size + 2 * quiet) * mod;
    fill(R(x, y, x + sz, y + sz), RGB(255, 255, 255));
    for (int r = 0; r < c.size; r++)
        for (int k = 0; k < c.size; ) {
            if (!qr_dark(c, k, r)) { k++; continue; }
            int e = k; while (e < c.size && qr_dark(c, e, r)) e++;
            fill(R(x + (quiet + k) * mod, y + (quiet + r) * mod, x + (quiet + e) * mod, y + (quiet + r + 1) * mod), RGB(17, 17, 18));
            k = e;
        }
    return sz;
}

// Share outside your network: a public link through Tailscale Funnel (funnel_win.cpp).
static bool funnel_link(wchar_t* out, int cap) {
    FunnelStatus fs; funnel_status(fs);
    char code[32];
    if (fs.state != FN_ON || !fs.url[0] || !remote_enroll_code(code, 0)) return false;
    WB w(out, cap); w.s(fs.url).s(L"#e=").a(code);
    return true;
}
static void funnel_section(Layout& L, int x, const RemoteStatus& st) {
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    text(L"Share outside your network", R(x, L.y, x + S(280), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(290), L.y + S(2), offOn, 2, G.fnOn ? 1 : 0, H_FN_ONOFF, true);
    L.y += S(38);
    if (!G.fnOn) {
        para_card(L, L"A public https link through Tailscale Funnel, for someone who isn't on your network, like a friend in another state. They don't install anything; this PC needs Tailscale (free). Anyone with the link can watch, so share it only with people you trust. OSOVR turns it off when it closes.", C_MUTED, F_SMALL);
        return;
    }
    FunnelStatus fs; funnel_status(fs);
    if (st.state != RS_ON) { notice(L, 1, L"Starts once remote monitoring is running."); return; }
    wchar_t link[240];
    switch (fs.state) {
    case FN_ON:
        if (funnel_link(link, 240)) {
            int y0 = L.y, q = qr_box(L.left, y0, S(3), link, 2);
            int tx = L.left + q + S(20);
            text(L"Send this link (it has the key in it):", R(tx, y0, L.right, y0 + S(22)), F_SMALL, C_MUTED);
            text(link, R(tx, y0 + S(22), L.right, y0 + S(46)), F_BODYB, C_INK);
            button(tx, y0 + S(54), L"Copy public link", H_FN_COPY, 0, false, true, true);
            wchar_t b[200]; WB w(b, 200);
            if (st.linkServed) { w.s(L"Opened through it: last visit "); ago_text(w, st.linkTick); w.c('.'); }
            else w.s(L"Nobody has opened it yet.");
            int ty = y0 + S(92);
            ty += draw_wrap(b, tx, ty, L.right - tx, F_SMALL, C_MUTED) + S(6);
            if (fs.fresh && GetTickCount64() - fs.onTick < 600000)
                ty += draw_wrap(L"A brand-new link can take up to 10 minutes to start working while Tailscale sets up its address.", tx, ty, L.right - tx, F_SMALL, C_MUTED) + S(6);
            ty += draw_wrap(L"New key (above) locks out everyone who has the old link.", tx, ty, L.right - tx, F_SMALL, C_MUTED);
            L.y = imax(y0 + q, ty) + S(14);
        }
        break;
    case FN_APPROVE:
        notice(L, 0, L"Tailscale needs you to allow Funnel for your account (once). Its page opened in your browser: approve it there and the link shows up here.");
        button(L.left, L.y, L"Open the approval page", H_FN_APPROVE, 0, false, fs.approve[0] != 0, true);
        L.y += S(38);
        break;
    case FN_NO_TAILSCALE: {
        wchar_t b[300]; WB w(b, 300); w.s(fs.why).s(L" Install it, sign in, then click Try again.");
        notice(L, 0, b);
        int bx = L.left; bx += button(bx, L.y, L"Get Tailscale", H_FN_GET, 0, false, true, true) + S(6);
        button(bx, L.y, L"Try again", H_FN_RETRY, 0, false, true, true);
        L.y += S(38);
        break; }
    case FN_SIGNED_OUT: case FN_TAKEN: case FN_FAILED:
        notice(L, fs.state == FN_FAILED ? 3 : 0, fs.why);
        button(L.left, L.y, L"Try again", H_FN_RETRY, 0, false, true, true);
        L.y += S(38);
        break;
    default: notice(L, 1, L"Asking Tailscale for a public link\x2026"); break;
    }
}
// Each tick: tell the Funnel worker what's wanted, and open Tailscale's approval page once after you turn it on.
static void funnel_tick() {
    RemoteStatus st; remote_status(st);
    bool on = G.rmOn && G.fnOn;
    funnel_set(on, on && st.state == RS_ON ? st.port : 0);
    if (!on) return;
    FunnelStatus fs; funnel_status(fs);
    if (fs.state == FN_APPROVE && fs.approveSeq != G.fnOpenedSeq && fs.approve[0]) {
        if (G.fnAsked) ShellExecuteW(G.hwnd, L"open", fs.approve, 0, 0, SW_SHOWNORMAL);   // only right after you asked for it
        G.fnOpenedSeq = fs.approveSeq; G.fnAsked = false;
    }
}

// One switch on the Remote monitor tab: label, Off / On in a column shared by every row, and what it does underneath.
static void rm_switch(Layout& L, const wchar_t* label, const wchar_t* about, bool on, int id, bool aboutOnCard = false) {
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    int col = S(190);   // the same column as the switches on Settings, Tests and Tuning
    text(label, R(L.left, L.y, L.left + col - S(10), L.y + S(34)), F_BODY, C_INK, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    segmented(L.left + col, L.y + S(4), offOn, 2, on ? 1 : 0, id, true);
    L.y += S(38);
    (void)aboutOnCard; para(L, about, C_MUTED, F_SMALL);   // in the (i) beside the switch
}
// ---- Game streaming: settings, what this PC's graphics card can encode, and the session in progress (with chat)
static void play_codec_name(WB& w, int c) { w.s(c == PC_AV1 ? L"AV1" : c == PC_HEVC ? L"HEVC" : L"H.264"); }
// ---- the on-screen controller editor (Game streaming page): a phone-shaped preview where every control can be dragged,
// then the picked control's own size, opacity and label colour, then the look and feel of the whole controller.
static bool pick_color(u32& c);
static void swatch_row_end(Layout& L, int x);
static const wchar_t* const kPadName[PK_N] = { L"Left stick", L"Right stick", L"D-pad up", L"D-pad down", L"D-pad left", L"D-pad right", L"Y button", L"B button", L"A button", L"X button",
    L"Left trigger (LT)", L"Left bumper (LB)", L"Right trigger (RT)", L"Right bumper (RB)", L"View button", L"Xbox button", L"Menu button", L"Left stick click (L3)", L"Right stick click (R3)" };
static const wchar_t* const kPadChip[PK_N] = { L"Left stick", L"Right stick", L"Up", L"Down", L"Left", L"Right", L"Y", L"B", L"A", L"X", L"LT", L"LB", L"RT", L"RB", L"View", L"Xbox", L"Menu", L"L3", L"R3" };
static const wchar_t* const kPadLab[PK_N] = { L"", L"", L"", L"", L"", L"", L"Y", L"B", L"A", L"X", L"LT", L"LB", L"RT", L"RB", L"", L"", L"", L"L3", L"R3" };   // the rest are drawn icons (padlayout.h)
static HDC g_padDC; static HBITMAP g_padBmp; static HGDIOBJ g_padOld; static u32* g_padPx; static int g_padW, g_padH;
static RECT g_padBox; static double g_padU = 1; static char g_padKey[760]; static int g_padKeySel = -2, g_padKeyW;
static inline COLORREF pad_cr(u32 rgb) { return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255); }
static inline u32 pad_rgb(COLORREF c) { return ((u32)GetRValue(c) << 16) | ((u32)GetGValue(c) << 8) | GetBValue(c); }
static inline u32 pad_mix(u32 a, u32 b, double t) {
    int r = (int)(((a >> 16) & 255) + ((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t), g = (int)(((a >> 8) & 255) + ((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t), bb = (int)((a & 255) + ((int)(b & 255) - (int)(a & 255)) * t);
    return (u32)iclamp(r, 0, 255) << 16 | (u32)iclamp(g, 0, 255) << 8 | (u32)iclamp(bb, 0, 255);
}
static inline bool pad_same(const char* a, const char* b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static inline double pad_tri(double t) { t -= (double)(long long)t; if (t < 0) t += 1; return t < 0.5 ? t * 2 : 2 - t * 2; }
// A stand-in for a game: dusk sky, hills on the horizon, a field.
static u32 pad_backdrop(int x, int y, int W, int H) {
    double hy = H * 0.6, fx = (double)x / W;
    double ridge = hy - H * (0.05 + 0.09 * pad_tri(fx * 2.3 + 0.15) + 0.04 * pad_tri(fx * 6.1 + 0.4));
    if (y < ridge) { double t = y / ridge; return t < 0.7 ? pad_mix(0x2C3E6Au, 0x8C7A96u, t / 0.7) : pad_mix(0x8C7A96u, 0xE0A070u, (t - 0.7) / 0.3); }
    if (y < hy) return pad_mix(0x3A3F5Cu, 0x2E3348u, (y - ridge) / (hy - ridge + 1));
    double t = (y - hy) / (H - hy + 1), lane = fx - 0.5; if (lane < 0) lane = -lane;
    u32 g = pad_mix(0x4E6A3Cu, 0x24321Cu, t);
    return lane < 0.02 + t * 0.12 ? pad_mix(g, 0x8A7558u, 0.55) : g;   // a path into the distance
}
static void pad_preview(Layout& L) {
    int bez = S(12), pw = imin(L.right - L.left - 2 * bez, S(760)); if (pw < S(240)) pw = S(240);
    int ph = pw * PAD_H / PAD_W, x0 = L.left + bez;
    RECT frameR = R(x0 - bez, L.y, x0 + pw + bez, L.y + ph + 2 * bez);
    rrect(frameR, S(30), RGB(12, 12, 16), C_EDGE);
    RECT box = R(x0, L.y + bez, x0 + pw, L.y + bez + ph);
    if (!g_padDC || g_padW != pw || g_padH != ph) {   // the preview's own picture, remade when the window's width changes
        if (g_padDC) { SelectObject(g_padDC, g_padOld); DeleteObject(g_padBmp); DeleteDC(g_padDC); g_padDC = 0; }
        BITMAPINFO bi; mem_zero(&bi, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bi.bmiHeader.biWidth = pw; bi.bmiHeader.biHeight = -ph;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        bi.bmiHeader.biXPelsPerMeter = 0x0D0D;   // a tag only the Linux preview harness looks at
        void* bits = 0; g_padDC = CreateCompatibleDC(U.dc); g_padBmp = CreateDIBSection(U.dc, &bi, DIB_RGB_COLORS, &bits, 0, 0);
        if (!g_padDC || !g_padBmp || !bits) { if (g_padDC) DeleteDC(g_padDC); g_padDC = 0; L.y = frameR.bottom + S(10); return; }
        g_padOld = SelectObject(g_padDC, g_padBmp); g_padPx = (u32*)bits; g_padW = pw; g_padH = ph; g_padKeySel = -2;
    }
    double u = (double)pw / PAD_W;
    if (g_padKeySel != G.padSel || g_padKeyW != pw || !pad_same(g_padKey, G.padLine)) {   // draw again only when something changed
        for (int y = 0; y < ph; y++) for (int x = 0; x < pw; x++) g_padPx[y * pw + x] = 0xFF000000u | pad_backdrop(x, y, pw, ph);
        pad_render(G.pad, g_padPx, pw, ph, pw, u, u, G.padSel, pad_rgb(C_SIGNAL), true);
        int i = 0; for (; G.padLine[i] && i < (int)sizeof g_padKey - 1; i++) g_padKey[i] = G.padLine[i]; g_padKey[i] = 0;
        g_padKeySel = G.padSel; g_padKeyW = pw;
    }
    BitBlt(U.dc, box.left, box.top, pw, ph, g_padDC, 0, 0, SRCCOPY);
    add_hit(box, H_PAD_BG, 0, true, false);
    for (int k = 0; k < PK_N; k++) {
        const PadItem& it = G.pad.it[k];
        double l, t, w, h; pad_place(G.pad, k, pw, ph, u, l, t, w, h);
        RECT r = R(box.left + (int)l, box.top + (int)t, box.left + (int)(l + w + 0.5), box.top + (int)(t + h + 0.5));
        if (G.pad.labels && kPadLab[k][0]) {   // labels on top, mixed with the picture behind as much as the control is see-through
            double op = G.pad.opacity / 100.0 * it.alpha / 100.0 * (it.hidden ? 0.3 : 1.0);
            u32 bg = pad_backdrop((int)(l + w / 2), (int)(t + h / 2), pw, ph);
            Font f = (pad_shape(k) == PSH_FACE || pad_shape(k) == PSH_TRIG || pad_shape(k) == PSH_BUMP) && w >= S(34) ? F_BODYB : F_SMALLB;
            text(kPadLab[k], r, f, pad_cr(pad_mix(bg, pad_label_color(G.pad, k), op)), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (k != G.padSel && (hovered(H_PAD_ITEM, k) || (G.dragId == H_PAD_ITEM && G.dragArg == k))) {
            double rt, rb; pad_radii(G.pad, k, w, h, rt, rb); rrect_edge(R(r.left - S(2), r.top - S(2), r.right + S(2), r.bottom + S(2)), (int)rt + S(2), C_SIGNAL);
        }
        add_hit(r, H_PAD_ITEM, k, true);
    }
    g_padBox = box; g_padU = u;
    L.y = frameR.bottom + S(10);
}
static void pad_drag(int mx, int my) {
    int k = G.dragArg; if (k < 0 || k >= PK_N || g_padU <= 0) return;
    int x = iround((mx - g_padBox.left) / g_padU - G.padGrabX), y = iround((my - g_padBox.top) / g_padU - G.padGrabY);
    PadItem& it = G.pad.it[k]; int ox = it.x, oy = it.y;
    pad_move(G.pad, k, x, y);
    if (it.x != ox || it.y != oy) { OB o(G.padLine, sizeof G.padLine); pad_encode(G.pad, o); }   // saved when the mouse lets go
}
static void pad_swatch(int x, int y, const wchar_t* label, u32 rgb, int k, bool showDefault) {   // the overlay tab's colour row: 38 px tall, label 190 px wide
    int w = S(46), h = S(38), sh = S(26);
    text(label, R(x, y, x + S(190), y + h), F_BODY, C_INK);
    RECT r = R(x + S(190), y + (h - sh) / 2, x + S(190) + w, y + (h - sh) / 2 + sh);
    rrect(r, S(4), pad_cr(rgb), hovered(H_PAD_COLOR, k) ? C_SIGNAL : C_EDGE);
    add_hit(r, H_PAD_COLOR, k, true);
    if (showDefault) button(r.right + S(8), y + (h - S(28)) / 2, L"Default", H_PAD_COLOR, 100 + k, false, true, true);
}
static void pad_editor(Layout& L) {
    static const wchar_t* const showHide[2] = {L"Hide", L"Show"};
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    PadStyle& P = G.pad; int top, x = L.left + S(14);
    if (G.padSel >= PK_N) G.padSel = -1;
    card_begin(L, L"On-screen controller", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"What the controller looks like on a phone held sideways. Drag any control to move it, or click one to change it on its own; faint ones are hidden. A phone that's streaming picks up changes within a few seconds, even mid-game.", C_MUTED, F_SMALL);
    pad_preview(L);
    {   int a, b; if (pad_overlap(P, a, b)) { wchar_t m[160]; WB w(m, 160); w.s(L"The ").s(kPadName[a]).s(L" and the ").s(kPadName[b]).s(L" cover each other, so a press near where they meet could hit either."); notice(L, 0, m); } }
    {   // every control as a chip, so hidden ones can be picked too: equal-width chips in an even grid that fills the row
        static const int order[PK_N] = { PK_LS, PK_RS, PK_DU, PK_DD, PK_DL, PK_DR,  PK_Y, PK_B, PK_A, PK_X,  PK_LT, PK_LB, PK_RB, PK_RT,  PK_VW, PK_GD, PK_MN,  PK_L3, PK_R3 };
        static const int grp[5] = { 6, 4, 4, 3, 2 };   // sticks + D-pad, face buttons, shoulders, centre, stick clicks: one row each when it fits
        wchar_t nm[PK_N][32]; int maxw = 0, gap = S(6), avail = L.right - L.left;
        for (int k = 0; k < PK_N; k++) { WB w(nm[k], 32); w.s(kPadChip[k]); if (P.it[k].hidden) w.s(L" (hidden)"); maxw = imax(maxw, text_w(nm[k], F_SMALLB) + S(20)); }
        int cols = imax(1, imin(6, (avail + gap) / (maxw + gap)));
        if (cols == 5) cols = 4;   // groups of 6, 4, 4 and 3 split evenly into 6, 3 or 2 columns, or into 4 with one short row
        int cw = (avail - gap * (cols - 1)) / cols, i = 0, rowY = L.y;
        for (int g = 0; g < 5; g++) {
            int rws = (grp[g] + cols - 1) / cols, gc = (grp[g] + rws - 1) / rws;   // a group never leaves one chip alone on its last row
            for (int j = 0; j < grp[g]; j++, i++) {
                int k = order[i], cx = L.left + (j % gc) * (cw + gap), cy = rowY + (j / gc) * S(34);
                button(cx, cy, nm[k], H_PAD_SEL, k, G.padSel == k, true, true, -1, cw - text_w(nm[k], F_SMALLB));
            }
            rowY += rws * S(34);
        }
        L.y = rowY + S(8);
    }
    if (G.padSel >= 0) {
        int k = G.padSel; PadItem& it = P.it[k];
        wchar_t t[64]; WB tw(t, 64); tw.s(kPadName[k]); if (it.hidden) tw.s(L" \x2014 hidden on the phone");
        text(t, R(L.left, L.y, L.right, L.y + S(28)), F_BODYB, C_INK); L.y += S(30);
        L.left -= S(14); L.right += S(14);
        wchar_t v[32];
        { WB w(v, 32); w.u((u64)it.size).s(L"%"); slider_row(L, L"Size", SL_PAD_ISIZE, 40, 250, 5, it.size, v, L"of the usual size", true); }
        { WB w(v, 32); w.u((u64)it.alpha).s(L"%"); slider_row(L, L"Opacity", SL_PAD_IALPHA, 10, 100, 5, it.alpha, v, L"of this control", true); }
        if (pad_shape(k) != PSH_STICK) { pad_swatch(x, L.y, L"Label color", pad_label_color(P, k), 4, it.color != pad_default_color(k)); swatch_row_end(L, x); }
        L.y += S(6);
        {   const wchar_t* hl = it.hidden ? L"Show on the phone" : L"Hide on the phone"; const wchar_t* rl = L"Reset this control";
            int avail = (L.right - S(14)) - x, gap = S(8), bw = imax(text_w(hl, F_BODYB), text_w(rl, F_BODYB)) + S(30);
            if (bw * 2 + gap <= avail) {   // side by side, same width
                button(x, L.y, hl, H_PAD_HIDE, 0, false, true, false, -1, bw - text_w(hl, F_BODYB));
                button(x + bw + gap, L.y, rl, H_PAD_RITEM, 0, false, true, false, -1, bw - text_w(rl, F_BODYB));
                L.y += ROW_BTN;
            } else {   // too narrow: stacked, still the same width and left edge
                button(x, L.y, hl, H_PAD_HIDE, 0, false, true, false, -1, bw - text_w(hl, F_BODYB)); L.y += S(40);
                button(x, L.y, rl, H_PAD_RITEM, 0, false, true, false, -1, bw - text_w(rl, F_BODYB)); L.y += ROW_BTN;
            }
        }
        L.left += S(14); L.right -= S(14);
    } else para(L, L"Click a control in the preview, or one of the names above, to change its size, opacity or label color, or to hide it.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"Controller look", top);
    {   wchar_t v[32];
        { WB w(v, 32); w.u((u64)P.opacity).s(L"%"); slider_row(L, L"Overall opacity", SL_PAD_OPAC, 10, 100, 5, P.opacity, v, L"of every control", true); }
        { WB w(v, 32); w.u((u64)P.size).s(L"%"); slider_row(L, L"Size", SL_PAD_SIZE, 50, 200, 5, P.size, v, L"every control", true); }
        { WB w(v, 32); w.u((u64)P.fillA).s(L"%"); slider_row(L, L"Fill", SL_PAD_FILL, 0, 100, 5, P.fillA, v, L"inside each control", true); }
        { WB w(v, 32); w.u((u64)P.lineA).s(L"%"); slider_row(L, L"Outline strength", SL_PAD_LINE, 0, 100, 5, P.lineA, v, L"", true); }
        { WB w(v, 32); if (P.border) w.u((u64)P.border).s(L" px"); else w.s(L"None"); slider_row(L, L"Outline width", SL_PAD_BORDER, 0, 8, 1, P.border, v, L"", true); }
        { WB w(v, 32); w.u((u64)P.round).s(L"%"); slider_row(L, L"Corner roundness", SL_PAD_ROUND, 0, 100, 5, P.round, v, L"D-pad, bumpers, triggers", true); }
        { WB w(v, 32); w.u((u64)P.knob).s(L"%"); slider_row(L, L"Stick knob", SL_PAD_KNOB, 20, 70, 2, P.knob, v, L"of the stick", true); }
    }
    {   bool pair = L.right - S(14) - x >= S(760);   // two colours to a row only when the second one fits; otherwise one per row
        pad_swatch(x, L.y, L"Fill color", P.cFill, 0, P.cFill != (u32)PAD_D_FILL);
        if (pair) pad_swatch(x + S(430), L.y, L"Outline color", P.cLine, 1, P.cLine != (u32)PAD_D_LINE);
        swatch_row_end(L, x);
        if (!pair) { pad_swatch(x, L.y, L"Outline color", P.cLine, 1, P.cLine != (u32)PAD_D_LINE); swatch_row_end(L, x); }
        pad_swatch(x, L.y, L"Label color", P.cText, 2, P.cText != (u32)PAD_D_TEXT);
        if (pair) pad_swatch(x + S(430), L.y, L"Pressed color", P.cPress, 3, P.cPress != (u32)PAD_D_PRESS);
        swatch_row_end(L, x);
        if (!pair) { pad_swatch(x, L.y, L"Pressed color", P.cPress, 3, P.cPress != (u32)PAD_D_PRESS); swatch_row_end(L, x); } }
    text(L"Labels", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), showHide, 2, P.labels ? 1 : 0, H_PAD_LABELS, true);
    L.y += ROW_SEG;
    L.left += S(14); L.right -= S(14);
    para(L, L"Label color is used by every label and icon. Pick one control above to give just that one its own color.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"Controller feel", top);
    text(L"Vibrate on press", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, P.vibrate ? 1 : 0, H_PAD_VIBRATE, true);
    L.y += S(38);
    para(L, L"Some phones and browsers (iPhones among them) don't vibrate for web pages.", C_MUTED, F_SMALL);
    text(L"Double-tap a stick", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    {   static const wchar_t* const dt[2] = {L"Does nothing", L"Clicks it in (L3 / R3)"}; segmented(x + S(190), L.y + S(2), dt, 2, P.dbl ? 1 : 0, H_PAD_DBL, true); }
    L.y += ROW_SEG;
    {   wchar_t v[32]; WB w(v, 32); w.u((u64)P.dead).s(L"%"); slider_row(L, L"Stick dead zone", SL_PAD_DEAD, 0, 40, 1, P.dead, v, L"of the stick's reach ignored", true); }
    L.y += S(6);
    button(x, L.y, L"Back to defaults", H_PAD_RESET, 0, false, true);
    L.y += ROW_BTN;
    card_end(L, top);
}
// ---- controller profiles and button mapping (Game streaming page)
static const wchar_t* const kMapSrc[PMS_N] = { L"A", L"B", L"X", L"Y", L"LB", L"RB", L"LT", L"RT", L"View", L"Menu", L"Left stick click", L"Right stick click", L"D-pad up", L"D-pad down", L"D-pad left", L"D-pad right", L"Xbox" };
static const wchar_t* const kMapSrcShort[PMS_N] = { L"A", L"B", L"X", L"Y", L"LB", L"RB", L"LT", L"RT", L"View", L"Menu", L"L3", L"R3", L"Up", L"Down", L"Left", L"Right", L"Xbox" };
struct MapKey { int vk; const wchar_t* name; };
static const MapKey kMapKeys[] = { {32, L"Space"}, {13, L"Enter"}, {27, L"Esc"}, {9, L"Tab"}, {8, L"Backspace"}, {160, L"Shift"}, {162, L"Ctrl"}, {164, L"Alt"},
    {'W', L"W"}, {'A', L"A"}, {'S', L"S"}, {'D', L"D"}, {'Q', L"Q"}, {'E', L"E"}, {'R', L"R"}, {'F', L"F"}, {'G', L"G"}, {'C', L"C"}, {'V', L"V"}, {'Z', L"Z"}, {'X', L"X"}, {'B', L"B"}, {'T', L"T"}, {'M', L"M"}, {'I', L"I"}, {'H', L"H"},
    {'1', L"1"}, {'2', L"2"}, {'3', L"3"}, {'4', L"4"}, {'5', L"5"}, {38, L"\x2191"}, {40, L"\x2193"}, {37, L"\x2190"}, {39, L"\x2192"}, {116, L"F5"}, {122, L"F11"} };
static const int kMapKeyN = (int)(sizeof kMapKeys / sizeof kMapKeys[0]);
static void map_target_name(int src, int t, WB& w) {
    if (t == PMT_SAME) { w.s(kMapSrcShort[src]).s(L" (as is)"); return; }
    if (t == PMT_NONE) { w.s(L"Nothing"); return; }
    if (t >= PMT_XBOX && t < PMT_XBOX + PMS_N) { w.s(kMapSrcShort[t - PMT_XBOX]); return; }
    if (t >= PMT_MOUSE) { w.s(t == PMT_MOUSE ? L"Left click" : t == PMT_MOUSE + 1 ? L"Right click" : L"Middle click"); return; }
    int vk = t - PMT_KEY; for (int i = 0; i < kMapKeyN; i++) if (kMapKeys[i].vk == vk) { w.s(L"Key ").s(kMapKeys[i].name); return; }
    w.s(L"Key #").u((u64)vk);
}
static void prof_card(Layout& L) {
    int top; card_begin(L, L"Controller profiles", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"A profile keeps the on-screen controller's look and layout and the button mapping. Save here keeps the setup in use in that profile; Load brings a profile back. On the phone, the viewer's settings list the profiles, so you can switch mid-game. Gyro aim is set on each phone.", C_MUTED, F_SMALL);
    {   wchar_t m[96]; WB w(m, 96);
        if (G.profActive >= 0) w.s(L"In use: ").s(G.prof[G.profActive].name).s(L".");
        else w.s(L"The setup in use isn't saved in a profile yet.");
        text(m, R(L.left, L.y, L.right, L.y + S(26)), F_BODYB, C_INK); L.y += S(32); }
    for (int k = 0; k < PADPROF_N; k++) {
        PadProfile& pf = G.prof[k]; int y = L.y, x = L.left;
        wchar_t num[4]; { WB w(num, 4); w.u((u64)k + 1); }
        text(num, R(x, y, x + S(22), y + S(34)), F_BODYB, C_MUTED); x += S(26);
        const wchar_t* b2 = G.profEdit == k ? L"Done" : L"Rename";
        int bw0 = text_w(L"Load", F_SMALLB) + S(22), bw1 = text_w(L"Save here", F_SMALLB) + S(22), bw2 = text_w(b2, F_SMALLB) + S(22), bw3 = text_w(L"Clear", F_SMALLB) + S(22);   // the Clear slot is always reserved, so the buttons line up row to row
        int btnsW = bw0 + bw1 + bw2 + bw3 + S(6) * 3, room = L.right - x - btnsW - S(12);
        bool stack = room < S(110);   // too narrow to put the name and four buttons on one line: the buttons go on a second line under the name
        int nameW = stack ? L.right - x : imin(S(220), room);
        if (G.profEdit == k) {   // renaming: a text field, Enter keeps it, Esc cancels
            RECT nb = R(x, y + S(1), x + nameW, y + S(33));
            fill_alpha_round(nb, S(8), C_DESK, 120); rrect_edge(nb, S(8), C_SIGNAL);
            text(G.profBuf, R(nb.left + S(10), nb.top, nb.right - S(8), nb.bottom), F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (((GetTickCount64() / 530) & 1) == 0) { int cx = imin(nb.right - S(8), nb.left + S(10) + text_w(G.profBuf, F_BODY) + 1); fill(R(cx, nb.top + S(7), cx + 1, nb.bottom - S(7)), C_INK); }
            add_hit(nb, H_PROF_FIELD, k, true); U.fxSpin = true;
        } else {
            text(pf.used ? pf.name : L"Empty", R(x, y, x + nameW, y + S(34)), pf.used ? F_BODYB : F_BODYI, pf.used ? C_INK : C_MUTED);
            if (G.profActive == k) badge(x + imin(nameW - S(60), text_w(pf.name, F_BODYB) + S(10)), y + S(7), L"IN USE", C_SIGNAL, C_ONACCENT);
        }
        int bx = stack ? x : L.right - btnsW; int by = stack ? y + S(36) : y + S(3);
        bx += button(bx, by, L"Load", H_PROF_LOAD, k, false, pf.used && G.profActive != k, true) + S(6);
        bx += button(bx, by, L"Save here", H_PROF_SAVE, k, false, true, true) + S(6);
        bx += button(bx, by, b2, H_PROF_RENAME, k, false, true, true) + S(6);
        if (pf.used) button(bx, by, cf_lbl(L"Clear", H_PROF_CLEAR, k), H_PROF_CLEAR, k, cf_armed(H_PROF_CLEAR, k), true, true);
        L.y += stack ? S(76) : S(40);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
static void map_card(Layout& L) {
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    PadMap& M = G.map; int top, x = L.left + S(14);
    card_begin(L, L"Button mapping", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"The mapping applies to every controller on the viewer: a connected one and the on-screen one. A control mapped to a key or click presses it on this PC as long as it's held. Click what a control does now to change it.", C_MUTED, F_SMALL);
    {   int bx = L.left, w1 = text_w(L"Back to defaults", F_SMALLB) + S(22), w2 = text_w(L"Nintendo layout (A on the right)", F_SMALLB) + S(22);
        bx += button(bx, L.y, L"Back to defaults", H_MAP_PRESET, 0, false, !pad_map_is_default(M), true) + S(6);
        if (bx + w2 > L.right) { bx = L.left; L.y += S(34); }   // too narrow for both side by side
        button(bx, L.y, L"Nintendo layout (A on the right)", H_MAP_PRESET, 1, false, true, true);
        L.y += S(36); (void)w1; }
    para(L, L"Presets: the usual Xbox layout, or the one on Nintendo-style controllers, where the button on the right is A and the top one is X.", C_MUTED, F_SMALL);
    // every control, two to a row: what it does now; click to change it
    int per = (L.right - L.left - S(12)) / 2 >= S(340) ? 2 : 1;   // two to a row only when each half has room for the name and the longest answer
    int colW = (L.right - L.left - S(12 * (per - 1))) / per;
    for (int i = 0; i < PMS_N; i++) {
        int c = i % per, cx = L.left + c * (colW + S(12)), y = L.y;
        text(kMapSrc[i], R(cx, y, cx + S(150), y + S(34)), F_BODY, C_INK);
        wchar_t tn[48]; WB w(tn, 48); map_target_name(i, M.t[i], w);
        button(cx + S(150), y + S(3), tn, H_MAP_ROW, i, G.mapPick == i, true, true);
        if (c == per - 1 || i == PMS_N - 1) {
            L.y += S(38);
            if (G.mapPick >= 0 && (G.mapPick / per) == (i / per)) {   // the chooser, right under the row being changed
                int k = G.mapPick; wchar_t hd[64]; WB hw(hd, 64); hw.s(kMapSrc[k]).s(L" does:");
                text(hd, R(L.left, L.y, L.right, L.y + S(24)), F_BODYB, C_SIGNAL); L.y += S(26);
                auto chips = [&](const wchar_t* title, int n, int kind) {
                    text_caps(title, R(L.left, L.y, L.right, L.y + S(18)), C_MUTED); L.y += S(22);
                    int bx2 = L.left, by = L.y;
                    for (int j = 0; j < n; j++) {
                        int t; const wchar_t* nm;
                        if (kind == 0) { t = j == 0 ? PMT_SAME : j == 1 ? PMT_NONE : PMT_XBOX + j - 2; nm = j == 0 ? L"As is" : j == 1 ? L"Nothing" : kMapSrcShort[j - 2]; }
                        else if (kind == 1) { t = PMT_KEY + kMapKeys[j].vk; nm = kMapKeys[j].name; }
                        else { t = PMT_MOUSE + j; nm = j == 0 ? L"Left click" : j == 1 ? L"Right click" : L"Middle click"; }
                        bool sel = M.t[k] == t;
                        int bw = text_w(nm, F_SMALLB) + S(22);
                        if (bx2 + bw > L.right) { bx2 = L.left; by += S(32); }
                        button(bx2, by, nm, H_MAP_PICK, t + 1000, sel, true, true);
                        bx2 += bw + S(6);
                    }
                    L.y = by + S(36);
                };
                chips(L"CONTROLLER", PMS_N + 2, 0);
                chips(L"KEYBOARD", kMapKeyN, 1);
                chips(L"MOUSE", 3, 2);
                L.y += S(4);
            }
        }
    }
    L.y += S(6);
    L.left -= S(14); L.right += S(14);
    text(L"Swap the sticks", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, M.swap, H_MAP_SWAP, true); L.y += S(38);
    para(L, L"Left-handed (southpaw) play: the left stick does what the right one did, and the other way round.", C_MUTED, F_SMALL);
    {   static const wchar_t* const ls[3] = {L"Stick", L"W A S D keys", L"Arrow keys"};
        text(L"Left stick", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK); segmented(x + S(190), L.y + S(2), ls, 3, M.ls, H_MAP_LS, true); L.y += S(38);
        para(L, L"For games without controller support: the left stick presses the movement keys.", C_MUTED, F_SMALL); }
    {   static const wchar_t* const rs[2] = {L"Stick", L"Mouse"};
        text(L"Right stick", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK); segmented(x + S(190), L.y + S(2), rs, 2, M.rs, H_MAP_RS, true); L.y += S(38);
        para(L, L"Mouse: the right stick moves this PC's mouse, for aiming in games without controller support, or for the desktop.", C_MUTED, F_SMALL); }
    if (M.rs == PMR_MOUSE) { wchar_t v[16]; WB w(v, 16); w.u((u64)M.mouse); slider_row(L, L"Mouse speed", SL_MAP_MOUSE, 1, 20, 1, M.mouse, v, L"", true); }
    text(L"Invert left stick", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK); segmented(x + S(190), L.y + S(2), offOn, 2, M.invL, H_MAP_INVL, true); L.y += S(38);
    text(L"Invert right stick", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK); segmented(x + S(190), L.y + S(2), offOn, 2, M.invR, H_MAP_INVR, true); L.y += S(38);
    para(L, L"Invert turns up into down, as some flight and camera controls expect.", C_MUTED, F_SMALL);
    card_end(L, top);
}
static bool wtail_is(const wchar_t* a, const wchar_t* b) { while (*a && *b && *a == *b) { a++; b++; } return !*a && !*b; }
static void tab_play(Layout& L) {
    heading(L, L"Game streaming", L"Play this PC's games, or use its desktop, from a phone, a tablet or another computer's web browser, with sound, mouse, keyboard and controllers.");
    {   int top; card_begin(L, L"Streaming", top);
        L.left += S(14); L.right -= S(14);
        rm_switch(L, L"Game streaming", L"A paired phone or computer opens the dashboard and taps Play. Each connection needs the PIN shown on the Remote monitor page, only one device can stream at a time, and it never works through the public link. Turning this on also turns on the phone dashboard, whose encrypted connection it uses.", G.gsOn, H_PLAY_ON, true);
        rm_switch(L, L"Mouse and keyboard", L"The viewer can move the mouse, click and type on this PC, as you. Games that lock the mouse get relative movement, the way a real mouse moves.", G.gsCtl, H_PLAY_CTL, true);
        rm_switch(L, L"Controllers", L"A controller on the viewer's device, or the on-screen pad on a phone, plays as an Xbox controller when the ViGEmBus driver is installed, and as keyboard and mouse otherwise.", G.gsPad, H_PLAY_PAD, true);
        rm_switch(L, L"Sound", L"What this PC plays comes through on the viewer's device.", G.gsAudio, H_PLAY_AUDIO, true);
        if (G.gsOn) button(L.left, L.y, L"Pair a phone or computer", H_PLAY_PAIR, 0, false, true);
        if (G.gsOn) L.y += ROW_BTN;
        L.left -= S(14); L.right += S(14);
        card_end(L, top); }
    {   GsProbe pr; gs_probe(pr);
        int top; card_begin(L, L"This PC", top);
        Fields F; fields_begin(F, L, 6);
        static const int ord[3] = {PC_AV1, PC_HEVC, PC_H264};
        for (int k = 0; k < 3; k++) {
            int c = ord[k]; wchar_t lb[24]; { WB w(lb, 24); play_codec_name(w, c); w.s(L" encoder"); }
            wchar_t nm[64]; wcopy(nm, 64, pr.name[c]);   // the label already says "encoder": drop that word and "MFT" so the chip shows the maker and model
            for (int n = wlen(nm), cut = 1; cut && n > 0; ) { cut = 0; static const wchar_t* const suf[3] = {L" MFT", L" Encoder", L" Video"}; for (int q = 0; q < 3; q++) { int sl = wlen(suf[q]); if (n > sl && wtail_is(nm + n - sl, suf[q])) { nm[n -= sl] = 0; cut = 1; } } }
            const wchar_t* v = pr.state < 2 ? L"Checking\x2026" : pr.has[c] ? (nm[0] ? nm : L"On the graphics card") : L"Not on this graphics card";
            field(F, 2, lb, v, pr.state < 2 ? V_NONE : pr.has[c] ? V_DOT_GOOD : V_DOT_OFF);
        }
        field(F, 3, L"Virtual controller", pr.state < 2 ? L"Checking\x2026" : pr.vigem ? L"Installed: Xbox controllers" : L"Not installed: keyboard + mouse", pr.state < 2 ? V_NONE : pr.vigem ? V_DOT_GOOD : V_DOT_WARN);
        field(F, 3, L"If there is no hardware encoder", L"Uses the processor");
        fields_end(F);
        L.left += S(14); L.right -= S(14);
        if (pr.state == 2 && !pr.vigem) { button(L.left, L.y, L"Get ViGEmBus", H_PLAY_VIGEM, 0, false, true, true); L.y += ROW_SMALL; }
        L.left -= S(14); L.right += S(14);
        card_end(L, top); }
    {   int top; card_begin(L, L"While someone plays", top);   // what streaming does to this PC's own screen
        L.left += S(14); L.right -= S(14);
        rm_switch(L, L"Match the viewer's screen shape", L"When a viewer asks for it (\"Match this screen\" in the viewer's settings), the streamed monitor switches to its mode closest to the phone's shape, like 20:9, so the picture fills the phone with no black bars. It goes back when the stream ends, or the next time OSOVR starts if it was closed mid-stream. Only modes the monitor offers can be used: most laptop screens have none in a phone's shape. A custom resolution (NVIDIA Control Panel > Change resolution > Customize, or AMD Software > Display > Custom resolutions) adds one, as does a virtual display driver, which shows up here as another screen to stream.", G.gsMatch, H_PLAY_MATCH, true);
        PlayHostStatus hs; playhost_status(hs);
        if (G.gsMatch && hs.match != PHM_OFF) {
            wchar_t m[220]; WB w(m, 220); int kind = 1;
            switch (hs.match) {
            case PHM_WAITING: w.s(L"Waiting for the viewer to pick \"Match this screen\"."); break;
            case PHM_ON: w.s(L"Switched from ").u((u64)hs.fromW).s(L" \x00D7 ").u((u64)hs.fromH).s(L" to ").u((u64)hs.toW).s(L" \x00D7 ").u((u64)hs.toH).s(L" at ").u((u64)hs.hz).s(L" Hz for the viewer."); kind = 2; break;
            case PHM_NOFIT: w.s(L"This monitor has no mode close to the viewer's shape at ").u((u64)hs.hz).s(L" Hz, so it stays at ").u((u64)hs.fromW).s(L" \x00D7 ").u((u64)hs.fromH).s(L". Add a custom resolution (see above) to use one."); break;
            default: w.s(L"Windows didn't allow the change (code ").i(hs.err).s(L")."); kind = 3; break;
            }
            notice(L, kind, m);
        }
        rm_switch(L, L"Blank this PC's screen", L"Covers the streamed monitor with black while someone plays, so people near the PC can't watch, and the viewer still sees everything. Needs Windows 10 version 2004 or later. The PC's own mouse and keyboard keep working (behind the black). A game in exclusive full screen draws over it.", G.gsBlank, H_PLAY_BLANK, true);
        if (G.gsBlank && hs.blank == PHB_UNSUPPORTED) notice(L, 0, L"This version of Windows can't keep a window out of the stream, so the screen isn't blanked (the viewer would see black too).");
        L.left -= S(14); L.right += S(14);
        card_end(L, top); }
    {   int top; card_begin(L, L"Wake from the network", top);   // Wake-on-LAN: so a sleeping PC can be started from the phone
        L.left += S(14); L.right -= S(14);
        int w = wake_adapter();
        if (w < 0) para_card(L, L"No connected network adapter with an address was found, so there's nothing to wake this PC through yet.", C_MUTED, F_SMALL);
        else {
            const NetAdapter& a = G.net.a[w]; char mt[18]; wol_mac_text(a.mac, mt);
            Fields F; L.left -= S(14); L.right += S(14); fields_begin(F, L, 6);
            wchar_t mw[20]; acopy(mw, 20, mt);
            field(F, 3, L"Adapter", a.desc[0] ? a.desc : a.alias); field(F, 3, L"Address to wake (MAC)", mw);
            wchar_t st[160]; int ws = playhost_wake_state(st, 160);
            if (ws == PHW_UNKNOWN && G.tab == T_PLAY) playhost_wake_check(a.desc);   // ask Windows once
            const wchar_t* sv = ws == PHW_ARMED ? L"Allowed to wake this PC" : ws == PHW_NOT_ARMED ? L"Not allowed to wake this PC" : ws == PHW_FAILED ? st : L"Checking\x2026";
            field(F, 6, L"Windows", sv, ws == PHW_ARMED ? V_DOT_GOOD : ws == PHW_NOT_ARMED || ws == PHW_FAILED ? V_DOT_WARN : V_NONE);
            fields_end(F); L.left += S(14); L.right -= S(14);
            if (ws == PHW_NOT_ARMED || ws == PHW_FAILED) {
                if (G.os.elevated) { button(L.left, L.y, L"Let it wake this PC", H_PLAY_WAKEARM, 0, true, true, true); L.y += ROW_SMALL; }
                else para(L, L"Restart OSOVR as administrator to let the adapter wake this PC.", C_MUTED, F_SMALL);
            } else if (ws != PHW_CHECKING) { button(L.left, L.y, L"Check again", H_PLAY_WAKECHK, 0, false, true, true); L.y += ROW_SMALL; }
            if (a.ifType == 71) notice(L, 0, L"This PC is on Wi-Fi. Very few Wi-Fi adapters can wake a PC from sleep, and none from shut down: use an Ethernet cable for waking to work reliably.");
            para(L, L"How it works: a PC that's asleep can't answer anything, so another device on the same network sends it the wake-up packet. On the phone, open the dashboard of any other OSOVR PC that's awake (at home, or through Tailscale from away), go to Rigs, and tap Wake on this PC: it remembers this PC's address from the last time it saw it. That PC needs One-tap actions turned on, and the PIN. Waking from shut down also needs Wake-on-LAN turned on in the BIOS, and usually Fast startup turned off in Windows' power options. Lock, sleep, restart and shut down are on the dashboard's Control page.", C_MUTED, F_SMALL);
        }
        L.left -= S(14); L.right += S(14);
        card_end(L, top); }
    {   PlayStatus ps; remote_play_status(ps);
        int top; card_begin(L, L"Session", top);
        if (!ps.active) {
            L.left += S(14); L.right -= S(14);
            para_card(L, G.gsOn ? L"Nobody is streaming. On a paired phone or computer, open the dashboard and tap Play." : L"Game streaming is off.", C_MUTED, F_SMALL);
            L.left -= S(14); L.right += S(14);
        } else {
            Fields F; fields_begin(F, L, 6);
            wchar_t who[64], ip[24], dur[32], pic[48], fmt[96], rate[48], lag[48];
            { WB w(who, 64); if (ps.dev[0]) { for (int i = 0; ps.dev[i] && i < 23; i++) w.c((wchar_t)(u8)ps.dev[i]); } else w.s(L"A paired device"); }
            { WB w(ip, 24); w.u(ps.peer[0]).c('.').u(ps.peer[1]).c('.').u(ps.peer[2]).c('.').u(ps.peer[3]); }
            { WB w(dur, 32); u64 sec = (GetTickCount64() - ps.since) / 1000; if (sec >= 3600) w.u(sec / 3600).s(L" h "); w.u(sec / 60 % 60).s(L" min ").u(sec % 60).s(L" s"); }
            { WB w(pic, 48); if (ps.gs.w) w.u((u64)ps.gs.w).s(L" \x00D7 ").u((u64)ps.gs.h).s(L", ").u((u64)ps.gs.fps).s(L" fps"); else w.s(L"Starting\x2026"); }
            { WB w(fmt, 96); if (ps.hw) { play_codec_name(w, ps.gs.codec); if (ps.gs.enc[0]) w.s(L", ").s(ps.gs.enc); } else w.s(L"OSOVR's own encoder (processor)"); }
            { WB w(rate, 48); w.f(ps.sentKbps / 1000.0, 1).s(L" of ").f(ps.kbps / 1000.0, 0).s(L" Mbit/s"); }
            { WB w(lag, 48); if (ps.hw) w.f(ps.gs.encMs10 / 100.0, 1).s(L" ms to encode"); if (ps.rtt) { if (ps.hw) w.s(L", "); w.u((u64)ps.rtt).s(L" ms network"); } if (!ps.hw && !ps.rtt) w.s(L"\x2014"); }
            field(F, 2, L"Viewer", who); field(F, 2, L"Address", ip); field(F, 2, L"Streaming for", dur);
            field(F, 2, L"Picture", pic); field(F, 4, L"Format", fmt);
            field(F, 3, L"Bit rate", rate); field(F, 3, L"Delay", lag);
            field(F, 3, L"Controls this PC", ps.ctl ? L"Yes: mouse, keyboard and controllers" : L"No, it only watches", ps.ctl ? V_DOT_WARN : V_DOT_GOOD);
            field(F, 3, L"Sound", ps.gs.audioOn ? L"Streaming" : L"Off", ps.gs.audioOn ? V_DOT_GOOD : V_DOT_OFF);
            {   wchar_t vs[64], ls[48]; { WB w(vs, 64); if (ps.aw) w.u((u64)ps.aw).s(L" \x00D7 ").u((u64)ps.ah).s(L", asked to match"); else w.s(L"Not shared (fixed resolution)"); }
                { WB w(ls, 48); w.f(ps.lossPm / 10.0, 1).s(L"% of data sent again"); }
                field(F, 3, L"Viewer's screen", vs); field(F, 3, L"Connection", ls, ps.lossPm >= 20 ? V_DOT_WARN : V_DOT_GOOD); }
            fields_end(F);
            L.left += S(14); L.right -= S(14);
            button(L.left, L.y, L"Stop streaming", H_PLAY_STOP, 0, true, true);
            L.y += ROW_BTN + S(6);
            // chat: the recent lines, then a field to type in
            PlayChat cl[12]; int cn = remote_play_chat_lines(cl, 12);
            text_caps(L"CHAT", R(L.left, L.y, L.right, L.y + S(18)), C_MUTED); L.y += S(24);
            if (!cn) { text(L"No messages yet.", R(L.left, L.y, L.right, L.y + S(22)), F_SMALL, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE); L.y += S(28); }
            for (int i = 0; i < cn; i++) {
                const wchar_t* who2 = cl[i].mine ? L"You" : L"Viewer";
                int ww = text_w(who2, F_SMALLB) + S(10);
                text(who2, R(L.left, L.y, L.left + ww, L.y + S(22)), F_SMALLB, cl[i].mine ? C_MUTED : C_GOOD, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
                int h = imax(S(22), text_h_wrap(cl[i].text, L.right - L.left - ww, F_SMALL));
                text(cl[i].text, R(L.left + ww, L.y + S(2), L.right, L.y + h + S(2)), F_SMALL, C_INK, DT_LEFT | DT_WORDBREAK);
                L.y += h + S(4);
            }
            L.y += S(6);
            int bw = S(84); RECT nb = R(L.left, L.y, L.right - bw - S(8), L.y + S(34));   // the box and Send share one height and one row
            fill_alpha_round(nb, S(8), C_DESK, 120); rrect_edge(nb, S(8), G.chatFocus ? C_SIGNAL : hovered(H_PLAY_CHAT, 0) ? C_MUTED : C_EDGE);
            RECT tr = R(nb.left + S(12), nb.top, nb.right - S(10), nb.bottom);
            if (G.chatN) text(G.chat, tr, F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            else text(L"Message to the viewer", tr, F_BODY, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            if (G.chatFocus && ((GetTickCount64() / 530) & 1) == 0) { int cx = imin(nb.right - S(10), nb.left + S(12) + (G.chatN ? text_w(G.chat, F_BODY) : 0) + 1); fill(R(cx, nb.top + S(8), cx + 1, nb.bottom - S(8)), C_INK); }
            add_hit(nb, H_PLAY_CHAT, 0, true);
            button(L.right - bw, L.y, L"Send", H_PLAY_SEND, 0, G.chatN > 0, G.chatN > 0, false, -1, bw - text_w(L"Send", F_BODYB));
            L.y += S(46);
            L.left -= S(14); L.right += S(14);
            U.fxSpin = U.fxSpin || G.chatFocus;   // the caret blinks
        }
        card_end(L, top); }
    pad_editor(L);
    prof_card(L);
    map_card(L);
}
static void remote_card(Layout& L) {
    int top; card_begin(L, L"Phone dashboard", top);
    L.left += S(14); L.right -= S(14);
    rm_switch(L, L"Turn on", L"This PC on your phone, a tablet or another computer, in the web browser: temperatures, load, fans, drives and alerts. Encrypted (HTTPS), and it only reads unless you turn on a switch under \"What the phone may do\".", G.rmOn, H_RM_ONOFF);
    if (G.rmMsg[0]) notice(L, G.rmMsgKind, G.rmMsg);
    RemoteStatus st; mem_zero(&st, sizeof st);
    if (G.rmOn) {
        remote_status(st);
        wchar_t url[96];
        bool lan = st.state == RS_ON && remote_url(url, 96, st, false);
        bool have = lan || (st.state == RS_ON && remote_url(url, 96, st, true));   // only Tailscale: its address
        if (have) {
            int y0 = L.y, q = qr_box(L.left, y0, S(4), url, 0);
            int tx = L.left + q + S(20);
            text(L"Scan with your phone's camera, or open this link:", R(tx, y0, L.right, y0 + S(22)), F_SMALL, C_MUTED);
            text(url, R(tx, y0 + S(22), L.right, y0 + S(46)), F_BODYB, C_INK);
            int bx = tx;
            bx += button(bx, y0 + S(54), L"Copy link", H_RM_COPY, 0, false, true, true) + S(6);
            button(bx, y0 + S(54), L"New code", H_RM_NEWKEY, 0, false, true, true);
            wchar_t b[260]; WB w(b, 260);
            w.s(L"Answering on ").s(st.adapter[0] ? st.adapter : L"your network").s(L" (port ").u((u64)st.port).s(L").");
            if (st.lastTick) { w.s(L" Last visit from "); ip_text(w, st.lastPeer); w.c(' '); ago_text(w, st.lastTick); w.c('.'); }
            else w.s(L" Nothing has connected yet.");
            if (st.refused) w.s(L" Turned away: ").u(st.refused).c('.');
            int ty = y0 + S(92);
            ty += draw_wrap(b, tx, ty, L.right - tx, F_SMALL, C_MUTED) + S(6);
            ty += draw_wrap(L"The code works once, for one phone, for ten minutes. A phone that used it keeps its own key; remove it below to cut it off.", tx, ty, L.right - tx, F_SMALL, C_MUTED);
            L.y = imax(y0 + q, ty) + S(14);
            {   char pin[10]; remote_pin(pin);
                if (pin[0]) {
                    wchar_t pw[12]; for (int i = 0; i < 10; i++) pw[i] = (wchar_t)pin[i];
                    text(L"PIN for anything that changes this PC", R(L.left, L.y, L.left + S(280), L.y + S(34)), F_BODY, C_INK);
                    int px = L.left + S(290);
                    text(pw, R(px, L.y, px + S(140), L.y + S(34)), F_BODYB, C_SIGNAL);
                    button(px + S(150), L.y + S(2), L"New PIN", H_RM_NEWPIN, 0, false, true, true);
                    L.y += S(38);
                    para(L, L"The phone asks for it the first time you change fans, power, programs or files. Five wrong tries lock those actions for five minutes, then longer each time. It is not in the QR code, so someone who only scans the code can look but not change anything.", C_MUTED, F_SMALL);
                }
            }
            {   DevInfo dv[DEV_MAX]; int dn = remote_devices(dv, DEV_MAX);
                text(dn ? L"Paired phones and PCs" : L"No phone is paired yet. Scan the code above.", R(L.left, L.y, L.right, L.y + S(30)), F_BODYB, C_INK); L.y += S(32);
                for (int i = 0; i < dn; i++) {
                    wchar_t row[100]; WB rb(row, 100); rb.a(dv[i].name).s(L"  ·  ");
                    if (dv[i].seen) { rb.s(L"last used "); ago_text(rb, GetTickCount64() - dv[i].seenAgoMs); } else rb.s(L"not used yet");
                    int bw = text_w(L"Remove", F_SMALLB) + S(20);
                    text(row, R(L.left, L.y, L.right - bw - S(10), L.y + S(30)), F_SMALL, C_MUTED);
                    button(L.right - bw, L.y, L"Remove", H_RM_REVOKE, i, false, true, true); L.y += S(34);
                }
                if (dn > 1) { button(L.left, L.y, cf_lbl(L"Remove all", H_RM_REVOKEALL), H_RM_REVOKEALL, 0, cf_armed(H_RM_REVOKEALL), true, true); L.y += S(38); }
            }
            {   const char* fp = remote_cert_fp();   // compare this with what the phone shows before trusting a certificate warning
                if (fp && fp[0]) {   // for the careful: folded away so the page stays about pairing
                    button(L.left, L.y, G.fold[3] ? L"Hide the connection check" : L"Check the connection", H_FOLD, 3, false, true, true, G.fold[3] ? 25 : 21); L.y += ROW_SMALL;
                    if (G.fold[3]) {
                        wchar_t fw[100]; WB fb(fw, 100); fb.s(L"This PC's certificate: ");
                        for (int i = 0; fp[i] && i < 32; i++) { if (i && i % 4 == 0) fb.c(' '); fb.c((wchar_t)fp[i]); }
                        para_card(L, fw, C_MUTED, F_SMALL);
                        para_card(L, L"The first 32 characters of the certificate's fingerprint. The phone's dashboard shows the same code under Control; if they differ, don't continue.", C_MUTED, F_SMALL);
                    }
                }
                AuditEv ev[4]; int en = remote_audit(ev, 4);
                if (en) {
                    static const wchar_t* what[] = { L"event", L"wrong key", L"wrong PIN", L"PIN lock", L"paired", L"action", L"fans", L"program", L"upload", L"delete", L"file fetch", L"download ticket", L"volume", L"screen view", L"remote control", L"game streaming" };
                    u64 nowT = GetTickCount64();
                    for (int i = 0; i < en; i++) {
                        wchar_t row[120]; WB rb(row, 120); rb.s(L"Recent: "); rb.s(ev[i].kind >= 0 && ev[i].kind < 15 ? what[ev[i].kind] : L"event").s(L" from "); ip_text(rb, ev[i].ip); rb.c(' '); ago_text(rb, ev[i].tick);
                        (void)nowT; para(L, row, C_MUTED, F_SMALL);
                    }
                }
            }
            wchar_t tsu[96];
            if (lan && remote_url(tsu, 96, st, true)) {   // the same page over Tailscale, with its own Copy
                wchar_t t[220]; WB tb(t, 220); tb.s(L"Away from home through Tailscale: ").s(tsu);
                int bw = text_w(L"Copy", F_SMALLB) + S(20), tw = imin(text_w(t, F_SMALL), L.right - L.left - bw - S(12));
                text(t, R(L.left, L.y, L.left + tw + S(2), L.y + S(28)), F_SMALL, C_INK);
                button(L.left + tw + S(12), L.y + S(1), L"Copy", H_RM_COPY, 1, false, true, true);
                L.y += S(36);
            }
        } else if (st.state == RS_PAUSED) {
            wchar_t b[300]; WB w(b, 300);
            w.s(L"Paused. ").s(st.why).s(L" To use the dashboard at home, open Windows Settings, Network & internet, your connection, and set its network profile to Private.");
            notice(L, 0, b);
            button(L.left, L.y, L"Open network settings", H_RM_NETSET, 0, false, true, true);
            L.y += S(38);
        } else if (st.state == RS_FAILED) {
            wchar_t b[420]; WB w(b, 420); w.s(L"Couldn't start. ").s(st.why);
            notice(L, 3, b);
        } else if (st.state == RS_ON) notice(L, 0, L"No network address to show yet. Is this PC connected?");
        else notice(L, 1, L"Starting\x2026");
        para(L, L"Only devices on networks Windows calls Private can connect, and only with the key in the code. The first time, Windows Firewall may ask about OSOVR: allow it on private networks.", C_MUTED, F_SMALL);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
    if (!G.rmOn) return;

    card_begin(L, L"What the phone may do", top);
    L.left += S(14); L.right -= S(14);
    rm_switch(L, L"Fan control", L"Lets the dashboard set your graphics card's fans: the card's own curve, your curve, or a fixed speed. Needs OSOVR to run as administrator, and isn't available through the public link. OSOVR still takes over at full speed when the card reaches the full-speed temperature on the Fans tab.", G.rmFan, H_RM_FAN);
    if (G.rmFan && !G.os.elevated) notice(L, 0, L"OSOVR isn't running as administrator, so the dashboard can't change the fans yet.");
    rm_switch(L, L"Programs and volume", L"Adds the dashboard's Programs and Volume page: the five programs using the most processor and memory, with Suspend and Close buttons, and sliders for the master, game and Discord volume. Suspend and Close need the PIN. Windows' own programs and OSOVR are never offered. Not available through the public link.", G.rmMix, H_RM_MIX);
    rm_switch(L, L"One-tap actions", L"Lets the dashboard load a saved profile, switch Windows' power mode, turn the overlay or its compact layout on and off, and control and read what is playing. Not available through the public link.", G.rmAct, H_RM_ACT);
    if (G.rmAct) rm_switch(L, L"Power buttons", L"Adds these four buttons. Restart and shut down ask twice on the phone and wait 15 seconds, with a Cancel button, before they go. Anyone who has the access key can use them, so keep that in mind before turning this on.", G.rmPow, H_RM_POW);
    rm_switch(L, L"Event log", L"Lets the dashboard read this PC's recent critical and error entries from the Windows System and Application logs, and count failed sign-ins when OSOVR runs as administrator. Read only, and not available through the public link.", G.rmEvt, H_RM_EVT, true);
    rm_switch(L, L"File drop folder", L"Lets the dashboard list, download, add and delete files in one folder on this PC, \"OSOVR drop\" in your user folder, so a phone can carry files between your PCs. Adding or deleting needs the PIN. OSOVR never opens or runs anything in it, so open files yourself only if you trust them. Not available through the public link.", G.rmDrop, H_RM_DROP);
    rm_switch(L, L"Screen view", L"Lets a paired phone watch this PC's screen live: smooth video of one monitor at a time (H.264, from the encoder built into Windows) with pinch to zoom, or a picture every moment where the phone's browser can't play video. Every request needs the PIN. Whatever is on the screen can be seen, including passwords you type into plain text, so turn it off when you aren't using it. It can't see the sign-in screen or administrator prompts, and it isn't available through the public link.", G.rmScreen, H_RM_SCREEN);
    if (G.rmScreen) rm_switch(L, L"Control this PC", L"Adds a Control button to the phone's screen view: tap to click, hold to drag, two fingers to scroll or right-click, and a keyboard. Everything is typed and clicked as you, with no further prompt, so only turn this on if you trust every phone that has the access key and PIN. Windows won't let it control programs running as administrator unless OSOVR is too, and it can't reach the sign-in screen.", G.rmInput, H_RM_INPUT);
    if (G.rmScreen) {
        RemoteStatus rs; remote_status(rs);
        if (rs.screenTick && GetTickCount64() - rs.screenTick < 6000) {
            wchar_t sv[120]; WB sb(sv, 120); sb.s(L"A phone is watching this screen now ("); ip_text(sb, rs.screenPeer); sb.s(L").");
            notice(L, 1, sv);
            button(L.left, L.y, L"Stop viewing", H_RM_SCRSTOP, 1, false, true, true); L.y += ROW_SMALL;
        }
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"Other OSOVR PCs", top);
    L.left += S(14); L.right -= S(14);
    rm_switch(L, L"Find other PCs", L"A small, unencrypted broadcast on this network only (never routed off it) so the dashboard's Rigs page can list other PCs running OSOVR by name. Off by default.", G.rmDiscover, H_RM_DISCOVER);
    if (G.rmDiscover) rm_switch(L, L"Pair with a PIN", L"The broadcast never contains the access key. With this on, a phone on this network can ask for the key by typing the PIN shown on this PC (a different PC's dashboard lists it as ready to pair). Five wrong PINs lock it for a while. Leave it off if you would rather scan the QR code yourself.", G.rmTrust, H_RM_TRUST);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"Away from home, and scripts", top);
    L.left += S(14); L.right -= S(14);
    funnel_section(L, L.left, st);
    if (G.rmOn && remote_running()) {   // the scripts part of this card: the token sits with the text that explains it
        hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
        text(L"Token for Prometheus (read-only /metrics)", R(L.left, L.y, L.left + S(280), L.y + S(34)), F_BODY, C_INK);
        button(L.left + S(290), L.y + S(2), L"Copy token", H_RM_COPYMETRICS, 0, false, true, true); L.y += S(38);
    }
    para(L, L"For scripts and monitoring: /api/live returns JSON and /metrics the Prometheus format. /metrics takes the key as an Authorization: Bearer header; the rest sign each request instead of sending the key (see the README).", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static void alerts_card(Layout& L) {
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    int top; card_begin(L, L"Alerts", top);
    L.left += S(14); L.right -= S(14);
    int x = L.left;
    text(L"Watch for problems", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, G.alOn ? 1 : 0, H_AL_ONOFF, true);
    L.y += ROW_SEG;   // the switch is taller than the Discord button, so it gets the extra room that gives the text under it the same gap
    para(L, L"A Windows notification when something needs attention, and on your phone too if you set that up below. OSOVR checks while it's open, minimized or in the notification area.", C_WELLMUTED, F_SMALL);
    {   int bx = x, by = L.y;
        for (int k = 0; k < AL_N; k++) {
            const wchar_t* nm = al_name(k);
            int bw = text_w(nm, F_SMALLB) + S(20);
            if (bx + bw > L.right) { bx = x; by += S(32); }
            button(bx, by, nm, H_AL_RULE, k, G.alOn && ((G.alRules >> k) & 1), G.alOn, true);
            bx += bw + S(6);
        }
        L.y = by + S(38);
    }
    {   wchar_t b[420]; WB w(b, 420);
        int gi = tb_gpu(); u32 notes = 0; tb_avail(&notes);
        w.s(L"Too hot: a minute at ").u((u64)cpu_alert_limit()).s(L"\x00B0" L"C for the CPU");
        if (notes & TBN_CPUTEMP_FULL) w.s(L" (needs full mode)");
        w.s(L" or ").u((u64)gpu_alert_limit(gi)).s(L"\x00B0" L"C for the graphics card. Crashes: a blue screen or a restart without shutting down, told after Windows starts again. "
            L"Drive health: when a drive's health gets worse. Low disk space: under 5% or 5 GB free on the Windows drive.");
        para(L, b, C_WELLMUTED, F_SMALL);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
    card_begin(L, L"Phone and Discord", top);
    L.left += S(14); L.right -= S(14);
    // ntfy
    text(L"Send to my phone", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, G.alNtfy ? 1 : 0, H_AL_NTFY, G.alOn);
    L.y += ROW_SEG;
    if (G.alNtfy && G.alTopic[0]) {
        wchar_t u[96]; { WB w(u, 96); w.s(L"https://ntfy.sh/").a(G.alTopic); }
        int y0 = L.y, q = qr_box(L.left, y0, S(3), u, 1);
        int tx = L.left + q + S(20);
        wchar_t t[64]; acopy(t, 64, G.alTopic);
        int ty = y0;
        ty += draw_wrap(L"Install the free ntfy app, tap + to subscribe, and enter this topic (or scan the code):", tx, ty, L.right - tx, F_SMALL, C_WELLMUTED) + S(4);
        text(t, R(tx, ty, L.right, ty + S(24)), F_BODYB, C_INK); ty += S(30);
        int bx = tx;
        bx += button(bx, ty, L"Copy topic", H_AL_COPYTOPIC, 0, false, true, true) + S(6);
        button(bx, ty, L"New topic", H_AL_NTFY_NEW, 0, false, true, true);
        ty += S(34);
        ty += draw_wrap(L"Anyone who knows a topic can read it, so OSOVR makes a long random one. Alerts go through ntfy.sh and include this PC's name.", tx, ty, L.right - tx, F_SMALL, C_WELLMUTED);
        L.y = imax(y0 + q, ty) + S(4);
    } else {
        para(L, L"Free, no account: alerts arrive as phone notifications through ntfy.sh. Turn it on to get a topic to subscribe to.", C_WELLMUTED, F_SMALL);
    }
    L.y += S(6); hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
    text(L"Weekly report", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    {   int sx = x + S(190); sx += segmented(sx, L.y + S(2), offOn, 2, G.wkOn ? 1 : 0, H_WK_ONOFF, true) + S(10);
        button(sx, L.y + S(3), L"Send one now", H_WK_NOW, 0, false, G.alNtfy || G.alDiscord[0], true); }
    L.y += S(38);
    para(L, L"Once a week, to your phone and Discord: the hottest temperatures, any crash, and drives that need a look.", C_WELLMUTED, F_SMALL);
    if (G.wkMsg[0]) notice(L, 1, G.wkMsg);
    L.y += S(6); hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(8);
    text(L"Discord channel", R(x, L.y, x + S(190), L.y + S(32)), F_BODY, C_INK);
    if (G.alDiscord[0]) {
        wchar_t b[80]; WB w(b, 80);
        const wchar_t* u = G.alDiscord + 8; int k = 0;   // the host and the webhook's number, not its secret part
        int slash = 0; for (; u[k] && slash < 4; k++) { if (u[k] == '/') slash++; if (slash < 4) w.c(u[k]); }
        w.s(L"/\x2026");
        text(b, R(x + S(190), L.y, L.right - S(90), L.y + S(32)), F_BODY, C_INK);
        int bw = text_w(L"Remove", F_SMALLB) + S(20);
        button(L.right - bw, L.y + S(3), L"Remove", H_AL_DISCORD_DEL, 0, false, true, true);
        L.y += S(38);
    } else {
        button(x + S(190), L.y + S(2), L"Paste webhook link", H_AL_DISCORD_PASTE, 0, false, G.alOn, true);
        L.y += S(38);
        para(L, L"To post alerts in a Discord channel: in Discord, open the channel's settings, Integrations, Webhooks, New Webhook, Copy Webhook URL. Then click Paste webhook link here.", C_WELLMUTED, F_SMALL);
    }
    // test and results (the same card: the test sends to the phone, Discord and Windows)
    hline(x, L.right, L.y, C_LINESOFT); L.y += S(10);
    {   int bw = button(x, L.y, L"Send a test alert", H_AL_TEST, 0, false, true, true);
        wchar_t b[260]; WB w(b, 260);
        static const wchar_t* const nm[PT_N] = {L"ntfy", L"Discord"};
        for (int t = 0; t < PT_N; t++) {
            PushResult r; alerts_push_result(t, r);
            if (r.state == PS_IDLE) continue;
            if (w.n) w.s(L"  ");
            w.s(nm[t]).s(L": ");
            if (r.state == PS_SENDING) w.s(L"sending\x2026");
            else if (r.state == PS_OK) { w.s(L"sent "); ago_text(w, r.tick); w.c('.'); }
            else w.s(r.why);
        }
        if (w.n) text(b, R(x + bw + S(12), L.y, L.right, L.y + S(28)), F_SMALL, C_MUTED, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        L.y += ROW_SMALL;
    }
    if (G.alNoteTick) {   // what became of the last Windows notification
        wchar_t b[300]; WB w(b, 300);
        if (G.alNoteOk) { w.s(L"Windows notification: handed to Windows "); ago_text(w, G.alNoteTick); w.c('.'); }
        else w.s(L"Windows notification: Windows didn't take it (the notification area may not be ready yet).");
        int q = G.alNoteQuns;
        if (q == 2 || q == 3 || q == 4 || q == 6 || q == 7) w.s(L" Windows was holding notifications back then (a full-screen app, a presentation or quiet hours), so it waits in the notification centre (Windows+N).");
        para(L, b, G.alNoteOk ? C_MUTED : C_WARN, F_SMALL);
    }
    {   int bw = button(x, L.y, L"Windows notification settings", H_AL_NOTIFSET, 0, false, true, true);
        (void)bw; L.y += ROW_SMALL;
        para(L, L"Not seeing them? Windows keeps notifications out of sight while Do not disturb is on, which Windows 11 turns on by itself during games and full-screen apps; they wait in the notification centre. Check that notifications are on, and on for OSOVR, in Windows Settings > System > Notifications.", C_WELLMUTED, F_SMALL);
    }
    if (G.alMsg[0]) notice(L, G.alMsgKind, G.alMsg);
    // recent alerts
    if (G.alLog.n) {
        L.left -= S(14); L.right += S(14);
        card_end(L, top);
        card_begin(L, L"Recent alerts", top);
        L.left += S(14); L.right -= S(14);
        for (int i = G.alLog.n - 1, shown = 0; i >= 0 && shown < 5; i--, shown++) {
            const AlEntry& e = G.alLog.e[i];
            u64 ft = (e.timeMs * 10000ull + 116444736000000000ull) / 10000000ull;
            wchar_t when[24]; { WB w(when, 24); local_when(w, ft); }
            COLORREF dc = e.kind == AL_CRASH ? C_BAD : e.kind == AL_CPU_HOT || e.kind == AL_GPU_HOT ? C_WARN : C_AMBER;
            circle(L.left + S(5), L.y + S(10), S(4), dc, dc, 1);
            text(when, R(L.left + S(18), L.y, L.left + S(96), L.y + S(20)), F_SMALL, C_WELLMUTED);
            text(e.title, R(L.left + S(96), L.y, L.left + S(260), L.y + S(20)), F_BODYB, C_INK);
            int h = draw_wrap(e.text, L.left + S(260), L.y + S(1), L.right - L.left - S(260), F_SMALL, C_WELLMUTED);
            L.y += imax(S(22), h + S(6));
        }
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static void tab_remote(Layout& L) {
    heading(L, L"Remote monitor", L"See this PC on your phone or anywhere else. Alerts are in Settings.");
    remote_card(L);
}
// ---- the Overlay tab
static void ov_effective(OvSettings& e) { e = G.ov; }   // what the overlay actually draws
static void ov_push() { OvSettings e; ov_effective(e); overlay_apply(e); }
static void ov_changed() { ov_push(); G.ovDirty = true; }
static int* ov_slider_ref(int which) {
    OvSettings& o = G.ov;
    switch (which) {
    case SL_OV_NSIZE: return &o.num.size;    case SL_OV_NSPACE: return &o.num.spacing; case SL_OV_NBORDER: return &o.num.border;
    case SL_OV_LSIZE: return &o.lab.size;    case SL_OV_LSPACE: return &o.lab.spacing; case SL_OV_LBORDER: return &o.lab.border;
    case SL_OV_PADT: return &o.padTop;       case SL_OV_PADB: return &o.padBottom;     case SL_OV_PADS: return &o.padSide;
    case SL_OV_GAP: return &o.gap;           case SL_OV_LGAP: return &o.labelGap;
    case SL_OV_CPUHI: return &o.cpuHigh;     case SL_OV_GPUHI: return &o.gpuHigh;
    }
    return 0;
}
static u32* ov_color_ref(int k) {
    OvSettings& o = G.ov;
    switch (k) { case 0: return &o.num.color; case 1: return &o.num.borderColor; case 2: return &o.lab.color; case 3: return &o.lab.borderColor;
                 case 4: return &o.tempGood; case 5: return &o.tempHigh; }
    return 0;
}
// Windows' colour and font dialogs (comdlg32, loaded the first time one opens)
typedef BOOL (WINAPI *ChooseColor_t)(void*);
typedef BOOL (WINAPI *ChooseFont_t)(void*);
static HMODULE comdlg() { static HMODULE m; static bool tried; if (!tried) { tried = true; m = LoadLibraryExW(L"comdlg32.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32); } return m; }
static bool pick_color(u32& c) {
    ChooseColor_t f = (ChooseColor_t)GetProcAddress(comdlg(), "ChooseColorW");
    if (!f) return false;
    u8 cc[72]; mem_zero(cc, sizeof cc);   // CHOOSECOLORW
    u32 v = 72; mem_copy(cc + 0, &v, 4);
    u64 h = (u64)(usize)G.hwnd; mem_copy(cc + 8, &h, 8);
    mem_copy(cc + 24, &c, 4);
    u64 cust = (u64)(usize)G.ovCust; mem_copy(cc + 32, &cust, 8);
    v = 0x1 | 0x2 | 0x100; mem_copy(cc + 40, &v, 4);   // CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR
    if (!f(cc)) return false;
    mem_copy(&c, cc + 24, 4); c &= 0xFFFFFF;
    return true;
}
static bool pick_font(OvFont& of) {
    ChooseFont_t f = (ChooseFont_t)GetProcAddress(comdlg(), "ChooseFontW");
    if (!f) return false;
    LOGFONTW lf; mem_zero(&lf, sizeof lf);
    lf.lfHeight = -iround(of.size * U.scale); lf.lfWeight = of.weight; lf.lfCharSet = DEFAULT_CHARSET; wcopy(lf.lfFaceName, 32, of.face);
    u8 cf[104]; mem_zero(cf, sizeof cf);   // CHOOSEFONTW
    u32 v = 104; mem_copy(cf + 0, &v, 4);
    u64 h = (u64)(usize)G.hwnd; mem_copy(cf + 8, &h, 8);
    u64 plf = (u64)(usize)&lf; mem_copy(cf + 24, &plf, 8);
    v = 0x1 | 0x40 | 0x2000 | 0x10000 | 0x800000 | 0x01000000; mem_copy(cf + 36, &v, 4);   // screen fonts, from lf, size limits, must exist, no script box, no vertical fonts
    int mn = 4, mx = 96; mem_copy(cf + 92, &mn, 4); mem_copy(cf + 96, &mx, 4);
    if (!f(cf)) return false;
    int pt10 = 0; mem_copy(&pt10, cf + 32, 4);
    wcopy(of.face, 32, lf.lfFaceName); of.weight = iclamp(lf.lfWeight ? (int)lf.lfWeight : 400, 100, 900);
    if (pt10 > 0) of.size = iclamp(iround(pt10 / 10.0 * 96.0 / 72.0), 4, 200);   // points to pixels at 100%
    return true;
}
static void swatch(int x, int y, const wchar_t* label, u32 c, int k) {   // same row as the taskbar tab's colors: 38 px tall, label 190 px wide
    int w = S(46), h = S(38), sh = S(26);
    text(label, R(x, y, x + S(190), y + h), F_BODY, C_INK);
    RECT r = R(x + S(190), y + (h - sh) / 2, x + S(190) + w, y + (h - sh) / 2 + sh);
    bool hv = hovered(H_OV_COLOR, k);
    rrect(r, S(4), RGB(c & 255, (c >> 8) & 255, (c >> 16) & 255), hv ? C_SIGNAL : C_EDGE);
    add_hit(r, H_OV_COLOR, k, true);
}
static void swatch_row_end(Layout& L, int x) { L.y += S(38); hline(x, L.right - S(14), L.y, C_LINESOFT); L.y += S(4); }
static void ov_font_card(Layout& L, const wchar_t* title, int which) {
    OvFont& f = which ? G.ov.lab : G.ov.num;
    int top; card_begin(L, title, top);
    int x = L.left + S(14);
    text(L"Font", R(x, L.y, x + S(190), L.y + S(32)), F_BODY, C_INK);
    {   int bx = x + S(190);
        bx += button(bx, L.y + S(3), L"Select Font", H_OV_FONT, which * 10 + 2, false, true, true) + S(6);
        text(f.face, R(bx, L.y, L.right - S(14), L.y + S(32)), F_BODYB, C_INK);
    }
    L.y += S(38);
    static const wchar_t* const wn[5] = {L"Light", L"Regular", L"Semibold", L"Bold", L"Black"};
    static const int wv[5] = {300, 400, 600, 700, 900};
    int ws = 1; for (int i = 0; i < 5; i++) if (f.weight == wv[i]) ws = i;
    text(L"Weight", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), wn, 5, ws, which ? H_OV_WEIGHTL : H_OV_WEIGHT, true);
    L.y += ROW_SEG;
    wchar_t v[32], rg[48];
    { WB w(v, 32); w.u((u64)f.size).s(L" px"); WB r(rg, 48); r.s(which ? L"4 to 60, at 100% scaling" : L"8 to 120, at 100% scaling");
      slider_row(L, L"Size", which ? SL_OV_LSIZE : SL_OV_NSIZE, which ? 4 : 8, which ? 60 : 120, 1, f.size, v, rg, true); }
    { WB w(v, 32); if (f.spacing > 0) w.c('+'); w.i(f.spacing).s(L" px");
      slider_row(L, L"Letter spacing", which ? SL_OV_LSPACE : SL_OV_NSPACE, -5, 20, 1, f.spacing, v, L"between letters", true); }
    { WB w(v, 32); if (f.border) w.u((u64)f.border).s(L" px"); else w.s(L"None");
      slider_row(L, L"Border", which ? SL_OV_LBORDER : SL_OV_NBORDER, 0, 10, 1, f.border, v, L"outline around the letters", true); }
    L.y += S(6);
    swatch(x, L.y, L"Color", f.color, which ? 2 : 0);
    swatch(x + S(430), L.y, L"Border color", f.borderColor, which ? 3 : 1);
    swatch_row_end(L, x);
    if (!which) { L.left += S(14); L.right -= S(14); para(L, L"Frames per second, usage and network numbers use this color; temperatures use the colors below.", C_MUTED, F_SMALL); L.left -= S(14); L.right += S(14); }
    card_end(L, top);
}
// The overlay as drawn for the tab, kept for dragging: the picture, where its counters are, and where it sits.
static OvImage g_ovIm; static OvLayout g_ovLay; static bool g_ovOk, g_ovStale; static int g_ovLayX; static double g_ovK = 1.0;   // where the preview row starts and how much it was shrunk to fit
static RECT g_ovM; static double g_ovMs; static int g_ovTw, g_ovTh, g_ovSw, g_ovSh, g_ovGrabX, g_ovGrabY;
static void ov_preview_box(Layout& L) {
    OvImage& im = g_ovIm; OvLayout& lay = g_ovLay;
    OvFeed f; mem_zero(&f, sizeof f);
    f.have = (1u << OV_N) - 1; f.batPct = 78; f.watts = 11.4f; f.leftMin = 134; f.fps = 144; f.cpuT = 45; f.cpu = 37; f.gpuT = (float)G.ov.gpuHigh + 4; f.gpu = 98; f.down = 4250000; f.up = 310000;
    OvSettings eff; ov_effective(eff);
    bool ok = overlay_preview(eff, f, U.scale, im, lay);
    g_ovOk = ok; g_ovStale = false;
    int boxH = imax(S(130), (ok ? im.h : 0) + S(70));
    RECT box = R(L.left, L.y, L.right, L.y + boxH);
    gradient4(box, RGB(122, 156, 196), RGB(176, 196, 214), RGB(150, 112, 78), RGB(196, 150, 104));   // sky over warm ground: a stand-in for a game
    if (ok) {
        // real size when it fits; a row wider than the box is shown smaller, so it always stays inside the box
        int room = box.right - box.left - S(16); double k = im.w > room && im.w > 0 ? (double)room / im.w : 1.0;
        int dw = (int)(im.w * k + 0.5), dh = (int)(im.h * k + 0.5), x, y;
        ov_place(G.ov.corner, 0, 0, 0, U.scale, box.left + S(8), box.top + S(8), box.right - S(8), box.bottom - S(8), dw, dh, x, y);   // the corner only: the Position card below shows the padding to scale
        if (x + dw > box.right - S(8)) x = box.right - S(8) - dw; if (y + dh > box.bottom - S(8)) y = box.bottom - S(8) - dh;
        if (k < 1.0) overlay_blit_scaled(U.dc, im, x, y, dw, dh); else overlay_blit(U.dc, im, x, y);
        g_ovLayX = x; g_ovK = k;
        for (int i = 0; i < lay.n; i++) {   // each counter can be picked up and moved along the row
            int kd = lay.p[i].kind; bool dragging = G.dragId == H_OV_ITEM && G.dragArg == kd;
            RECT r = R(x + (int)(lay.p[i].x0 * k) - S(3), y - S(2), x + (int)(lay.p[i].x1 * k) + S(3), y + dh + S(2));
            if (dragging || hovered(H_OV_ITEM, kd)) { fill_alpha(r, RGB(255, 255, 255), dragging ? 70 : 38); frame(r, dragging ? C_SIGNAL : RGB(255, 255, 255)); }
            add_hit(r, H_OV_ITEM, kd, true);
        }
    } else text(L"The preview couldn't be drawn.", box, F_BODY, C_INK, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    frame(box, C_LINE);
    L.y += boxH + S(8);
    para(L, L"Drag a counter left or right to change the order.", C_MUTED, F_SMALL);
}
// A miniature of the whole screen: drag the overlay anywhere on it. It snaps to the nearest corner and keeps its
// distance from that corner's edges, so the same padding settings describe where it landed.
static void ov_position_editor(Layout& L, int x) {
    int sw = GetSystemMetrics(0), sh = GetSystemMetrics(1); if (sw < 640 || sh < 480) { sw = 1920; sh = 1080; }
    int mw = imin(S(540), L.right - S(14) - x), mh = imax(S(60), mw * sh / sw);
    RECT M = R(x, L.y, x + mw, L.y + mh);
    double m = (double)mw / sw;
    gradient4(M, RGB(46, 54, 66), RGB(62, 70, 84), RGB(40, 38, 44), RGB(54, 50, 58));
    add_hit(M, H_OV_DRAG, 0, true);
    int tw = 0, th = 0;
    if (g_ovOk) {
        tw = imax(S(6), (int)(g_ovIm.w * m + 0.5)); th = imax(S(4), (int)(g_ovIm.h * m + 0.5));
        int tx, ty; ov_place(G.ov.corner, G.ov.padTop, G.ov.padBottom, G.ov.padSide, U.scale * (float)m, M.left, M.top, M.right, M.bottom, tw, th, tx, ty);
        overlay_blit_scaled(U.dc, g_ovIm, tx, ty, tw, th);
        bool dragging = G.dragId == H_OV_DRAG;
        RECT t = R(tx - S(2), ty - S(2), tx + tw + S(2), ty + th + S(2));
        if (dragging || hovered(H_OV_DRAG, 0)) { fill_alpha(t, C_SIGNAL, dragging ? 60 : 30); frame(t, C_SIGNAL); }
        else frame(t, RGB(150, 150, 158));
        add_hit(t, H_OV_DRAG, 0, true);
    }
    frame(M, C_EDGE);
    g_ovM = M; g_ovMs = m; g_ovTw = tw; g_ovTh = th; g_ovSw = sw; g_ovSh = sh;
    L.y = M.bottom + S(8);
    static const wchar_t* const cn[4] = {L"Top left", L"Top right", L"Bottom left", L"Bottom right"};
    const OvSettings& o = G.ov; bool right = o.corner == OVC_TR || o.corner == OVC_BR, bottom = o.corner == OVC_BL || o.corner == OVC_BR;
    wchar_t b[160]; WB w(b, 160);
    w.s(cn[iclamp(o.corner, 0, 3)]).s(L": ").u((u64)(bottom ? o.padBottom : o.padTop)).s(bottom ? L" px up from the bottom, " : L" px down from the top, ")
     .u((u64)o.padSide).s(right ? L" px in from the right" : L" px in from the left");
    text(b, R(x, L.y, L.right, L.y + S(22)), F_BODYB, C_INK); L.y += S(24);
    int ix = L.left + S(14);
    L.left = ix; L.right -= S(14);
    para(L, L"Drag the overlay on the screen (or click where you want it). It snaps to the nearest corner. The sliders below fine-tune it.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    L.y += S(6);
}
// Moves the overlay to where the mouse has carried the miniature, picking the nearest corner.
static void ov_drag_place(int mx, int my) {
    if (!g_ovOk || g_ovMs <= 0) return;
    int tx = iclamp(mx - g_ovGrabX, g_ovM.left, imax(g_ovM.left, g_ovM.right - g_ovTw)), ty = iclamp(my - g_ovGrabY, g_ovM.top, imax(g_ovM.top, g_ovM.bottom - g_ovTh));
    double sx = (tx - g_ovM.left) / g_ovMs, sy = (ty - g_ovM.top) / g_ovMs;   // the overlay's top-left on the real screen, in pixels
    int w = g_ovIm.w, h = g_ovIm.h;
    bool right = sx + w / 2.0 > g_ovSw / 2.0, bottom = sy + h / 2.0 > g_ovSh / 2.0;
    double dx = right ? g_ovSw - sx - w : sx, dy = bottom ? g_ovSh - sy - h : sy;
    OvSettings& o = G.ov; OvSettings def; ov_defaults(def);
    int ps = iclamp(iround(dx / U.scale), 0, 1000), pv = iclamp(iround(dy / U.scale), 0, 1000);
    if (ps < 8) ps = def.padSide;     // near an edge: the usual small margin
    if (pv < 8) pv = bottom ? def.padBottom : def.padTop;
    int corner = bottom ? (right ? OVC_BR : OVC_BL) : (right ? OVC_TR : OVC_TL);
    bool same = o.corner == corner && o.padSide == ps && (bottom ? o.padBottom : o.padTop) == pv;
    o.corner = corner; o.padSide = ps; (bottom ? o.padBottom : o.padTop) = pv;
    if (!same) ov_changed();
}
// Moves the picked-up counter past its neighbour once the mouse crosses that neighbour's middle.
static void ov_drag_item(int mx) {
    OvLayout& lay = g_ovLay; if (!g_ovOk || g_ovStale) return;
    int idx = -1; for (int i = 0; i < lay.n; i++) if (lay.p[i].kind == G.dragArg) idx = i;
    if (idx < 0) return;
    int other = -1;
    if (idx > 0 && mx < g_ovLayX + (int)((lay.p[idx - 1].x0 + lay.p[idx - 1].x1) / 2 * g_ovK)) other = lay.p[idx - 1].kind;
    else if (idx < lay.n - 1 && mx > g_ovLayX + (int)((lay.p[idx + 1].x0 + lay.p[idx + 1].x1) / 2 * g_ovK)) other = lay.p[idx + 1].kind;
    if (other < 0) return;
    u8* o = G.ov.order; int a = -1, b = -1;
    for (int i = 0; i < OV_N; i++) { if (o[i] == G.dragArg) a = i; if (o[i] == other) b = i; }
    if (a < 0 || b < 0) return;
    u8 t = o[a]; o[a] = o[b]; o[b] = t;
    g_ovStale = true; ov_changed();
}

// ---- frame-time analysis of the game in front (frame.h): one saved line per play session
static FrameAcc g_facc; static unsigned g_fpid; static unsigned long long g_fseq; static ULONGLONG g_flast; static char g_fname[40];
static FrameRec g_frecs[FRAME_KEEP]; static int g_frecN; static bool g_floaded;
static void frame_finish() {
    if (g_fpid) {
        FrameStats st = frame_stats(g_facc);
        if (st.ok && st.secs >= 60 && st.frames >= 600) {
            FrameRec r; r.t = bench_now(); { int k = 0; for (; g_fname[k] && k < 39; k++) r.name[k] = g_fname[k]; r.name[k] = 0; } r.secs = st.secs; r.frames = st.frames; r.avgFps = st.avgFps; r.low1 = st.low1; r.low01 = st.low01; r.stutters = st.stutters; r.worstMs = st.worstMs;
            frame_file_append(r);
            if (g_frecN == FRAME_KEEP) { for (int k = 1; k < FRAME_KEEP; k++) g_frecs[k - 1] = g_frecs[k]; g_frecN--; }
            g_frecs[g_frecN++] = r;
        }
    }
    frame_reset(g_facc); g_fpid = 0; g_fseq = 0;
}
static void frame_tick() {
    if (!g_floaded) { g_floaded = true; g_frecN = frame_file_load(g_frecs, FRAME_KEEP); }
    ULONGLONG now = GetTickCount64();
    if (fps_state(0) != FPSS_ON) { if (g_fpid) frame_finish(); return; }
    static float ms[512]; int n = 0; unsigned long long seq = 0; float fps = 0; unsigned pid = 0;
    bool ok = fps_frametimes_pid(ms, 512, &n, &seq, &fps, &pid);
    if (ok && pid && n > 0) {
        if (pid != g_fpid || seq < g_fseq) { frame_finish(); g_fpid = pid; g_fseq = seq > (unsigned long long)n ? seq - n : 0; frame_proc_name(pid, g_fname, 40); g_flast = now; }
        unsigned long long fresh = seq - g_fseq; if (fresh > (unsigned long long)n) fresh = (unsigned long long)n;
        for (int i = n - (int)fresh; i < n; i++) frame_add(g_facc, ms[i]);
        if (fresh) { g_fseq = seq; g_flast = now; }
    }
    if (g_fpid && now - g_flast > 15000) frame_finish();   // the game closed or paused for a while: that session is over
}
static void frame_card(Layout& L) {
    int top; card_begin(L, L"Frame analysis", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"For games, OSOVR also measures how even the frames are: the average, the 1% and 0.1% lows (the frame rate of the slowest frames, which is what stutter feels like) and stutters. Sessions of a minute or more are saved on this PC, so you can see whether a driver or a tweak helped. Needs the frames-per-second counter above (it is on by default).", C_MUTED, F_SMALL);
    FrameStats st = frame_stats(g_facc);
    if (g_fpid && st.ok) {
        char cb[400]; OB o(cb, 400); o.s(g_fname).s(", now: "); frame_text(o, st);
        wchar_t wb[400]; int k = 0; for (; cb[k] && k < 399; k++) wb[k] = (unsigned char)cb[k]; wb[k] = 0;
        para(L, wb, C_INK, F_BODY);
    } else if (g_fpid) para(L, L"Reading frames\x2026 a few seconds of play are needed.", C_MUTED, F_BODY);
    else para(L, L"Start a game with the overlay's frame counter on; the numbers appear here.", C_MUTED, F_BODY);
    if (g_frecN) {
        para(L, L"Saved sessions, newest first", C_INK, F_BODYB);
        int shown = 0;
        for (int i = g_frecN - 1; i >= 0 && shown < 8; i--, shown++) {
            const FrameRec& r = g_frecs[i];
            char cb[300]; OB o(cb, 300); o.s(r.name).s(": ").f(r.avgFps, 0).s(" fps average, ").f(r.low1, 0).s(" 1% lows, ").f(r.low01, 0).s(" 0.1% lows, ").u((u64)r.stutters).s(r.stutters == 1 ? " stutter, " : " stutters, ").u((u64)(r.secs / 60)).s(" min. ");
            int pv; if (frame_prev(g_frecs, g_frecN, i, pv)) frame_compare_text(o, r, g_frecs[pv]);
            wchar_t wb[300]; int k = 0; for (; cb[k] && k < 299; k++) wb[k] = (unsigned char)cb[k]; wb[k] = 0;
            para(L, wb, C_MUTED, F_SMALL);
        }
        button(L.left, L.y, L"Clear saved sessions", H_FRAME_CLEAR, 0, false, true);
        L.y += S(46);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}
// ---- Taskbar overlay tab: the live tiles inside the Windows taskbar (taskbar_win.cpp), once part of Settings
static void tab_taskbar(Layout& L) {
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    heading(L, L"Taskbar overlay", L"Live tiles inside the Windows taskbar, next to the clock.");
    int top;
    int x = L.left + S(14);
    card_begin(L, L"Taskbar overlay", top);
    L.left += S(14); L.right -= S(14);
    text(L"Show on the taskbar", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, G.tbOn ? 1 : 0, H_TB_ONOFF, true);
    L.y += S(48);
    para(L, L"Live tiles next to the clock, each with a graph of recent readings. Pick them here or right-click them on the taskbar; click one to open OSOVR. They follow the status bar's update interval and keep going while OSOVR is minimized.", C_MUTED, F_SMALL);
    {   u32 notes = 0, av = tb_avail(&notes);
        int bx = x, by = L.y;
        for (int k = 0; k < TB_N; k++) {
            const wchar_t* nm = tb_menu_name(k);
            bool can = (av >> k) & 1, sel = can && ((G.tbMask >> k) & 1);
            int bw = text_w(nm, F_SMALLB) + S(20);
            if (bx + bw > L.right) { bx = x; by += S(32); }
            button(bx, by, nm, H_TB_SEC, k, sel, can, true);
            bx += bw + S(6);
        }
        L.y = by + S(34) + (G.tbOn ? S(12) : 0);
        if (G.tbOn) {   // what the strip is doing right now
            TbStatus ts; taskbar_status(ts);
            wchar_t b[200]; WB w(b, 200); int kind = 1;
            switch (ts.state) {
            case TBS_INSIDE: w.s(L"Showing inside the taskbar, left of the notification area."); kind = 2; break;
            case TBS_OVER: w.s(L"Showing just above the taskbar: Windows didn't let it inside (error ").u((u64)ts.err).s(L")."); kind = 2; break;
            case TBS_NO_TASKBAR: w.s(L"Can't find the Windows taskbar. OSOVR keeps looking."); kind = 0; break;
            case TBS_HIDDEN_SIDE: w.s(L"Hidden: taskbars on the side of the screen aren't supported."); break;
            case TBS_HIDDEN_FULLSCREEN: w.s(L"Hidden while a full-screen app runs or the taskbar is tucked away."); break;
            case TBS_FAILED: w.s(L"Couldn't create its window (error ").u((u64)ts.err).s(L")."); kind = 3; break;
            default: w.s(L"Starting\x2026"); break;
            }
            notice(L, kind, b);
        }
        if (notes & TBN_CPUTEMP_FULL) para(L, L"CPU temperature needs full mode (Change mode in the status bar).", C_MUTED, F_SMALL);
        if (notes & TBN_GPU_BATTERY) para(L, L"On battery, the graphics card tiles pause so a laptop's graphics card can sleep.", C_MUTED, F_SMALL);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"Font", top);
    {   const TbStyle& ts = G.tbStyle; int fx = L.left + S(14);
        text(L"Font", R(fx, L.y, fx + S(190), L.y + S(32)), F_BODY, C_INK);
        int bx = fx + S(190);
        bx += button(bx, L.y + S(3), L"Select Font", H_TB_FONT, 0, false, true, true) + S(6);
        if (ts.face[0]) bx += button(bx, L.y + S(3), L"Default", H_TB_FONT, 1, false, true, true) + S(6);
        text(ts.face[0] ? ts.face : L"Jersey 25", R(bx, L.y, L.right - S(14), L.y + S(32)), F_BODYB, C_INK);
        L.y += S(38);
        static const wchar_t* const wn[5] = {L"Light", L"Regular", L"Semibold", L"Bold", L"Black"};
        static const int wv[5] = {300, 400, 600, 700, 900};
        int ws = 1; for (int i = 0; i < 5; i++) if (ts.weight == wv[i]) ws = i;
        text(L"Weight", R(fx, L.y, fx + S(190), L.y + S(34)), F_BODY, C_INK);
        segmented(fx + S(190), L.y + S(2), wn, 5, ws, H_TB_WEIGHT, true);
        L.y += ROW_SEG;
        wchar_t v[32];
        { WB w(v, 32); w.u((u64)ts.size).s(L"%"); slider_row(L, L"Size", SL_TB_SIZE, 50, 150, 1, ts.size, v, L"of the normal text size", true); }
        { WB w(v, 32); if (ts.spacing > 0) w.c('+'); w.i(ts.spacing).s(L" px"); slider_row(L, L"Letter spacing", SL_TB_SPACE, -5, 20, 1, ts.spacing, v, L"between letters", true); }
        { WB w(v, 32); if (ts.outline) w.u((u64)ts.outline).s(L" px"); else w.s(L"None"); slider_row(L, L"Border", SL_TB_OUTLINE, 0, 6, 1, ts.outline, v, L"outline around the letters", true); }
        L.y += S(6);
        TbTheme th = tb_apply_style(tb_theme(false), ts);
        for (int c = 0; c < 2; c++) {
            bool outl = c == 1; u32 col = outl ? (ts.outlineColor == TB_AUTO ? 0 : ts.outlineColor) : th.value;
            bool isAuto = (outl ? ts.outlineColor : ts.textColor) == TB_AUTO;
            int cx = fx + c * S(430), rx = cx + S(190);
            text(outl ? L"Border color" : L"Color", R(cx, L.y, cx + S(190), L.y + S(38)), F_BODY, C_INK);
            RECT sr = R(rx, L.y + S(6), rx + S(46), L.y + S(32));
            bool hv = hovered(H_TB_FCOLOR, c);
            rrect(sr, S(4), RGB(col & 255, (col >> 8) & 255, (col >> 16) & 255), hv ? C_SIGNAL : C_EDGE);
            add_hit(sr, H_TB_FCOLOR, c, true);
            if (!isAuto) button(rx + S(54), L.y + S(5), L"Auto", H_TB_FCOLOR, 100 + c, false, true, true);
        }
        L.y += S(42);
    }
    card_end(L, top);

    card_begin(L, L"Appearance", top);
    {   wchar_t v[32]; WB w(v, 32); w.u((u64)G.tbStyle.opacity).s(L"%");
        slider_row(L, L"Tile opacity", SL_TB_OPACITY, 10, 100, 1, G.tbStyle.opacity, v, L"how solid the tiles are", true); }
    {   wchar_t v[32]; WB w(v, 32);
        if (G.tbStyle.borderW < 0) w.s(L"Auto"); else if (G.tbStyle.borderW == 0) w.s(L"None"); else w.u((u64)G.tbStyle.borderW).s(L" px");
        slider_row(L, L"Border thickness", SL_TB_BORDER, -1, 6, 1, G.tbStyle.borderW, v, L"Auto = as before", true); }
    {   wchar_t v[32]; WB w(v, 32); w.u((u64)G.tbStyle.borderOpacity).s(L"%");
        slider_row(L, L"Border opacity", SL_TB_BOPACITY, 0, 100, 1, G.tbStyle.borderOpacity, v, L"", true); }
    {   TbTheme th = tb_apply_style(tb_theme(false), G.tbStyle);
        static const wchar_t* const nm[TB_N + 3] = {L"Tile background", L"CPU graph", L"CPU temp graph", L"RAM graph", L"GPU graph", L"GPU temp graph", L"Disk graph", L"Download graph", L"Upload graph", L"Border color"};
        for (int k0 = 0; k0 < TB_N + 3; k0 += 2) {   // two colors a row; row height, divider and label-to-swatch gap are the slider rows'
            int h = S(38), pitch = imin(S(430), (L.right - S(14) - x) / 2);   // two columns that squeeze together in a narrow window instead of running off the card
            for (int c = 0; c < 2 && k0 + c < TB_N + 3; c++) {
                int kk = k0 + c, cx = x + c * pitch, rx = cx + S(190);
                u32 col = kk == 0 ? th.tile : kk == TB_N + 2 ? th.bcol : kk <= TB_N ? th.acc[kk - 1] : th.up;
                bool isAuto = (kk == 0 ? G.tbStyle.tile : kk == TB_N + 2 ? G.tbStyle.borderColor : G.tbStyle.line[kk - 1]) == TB_AUTO;
                text(nm[kk], R(cx, L.y, cx + S(190), L.y + h), F_BODY, C_INK);
                RECT sr = R(rx, L.y + (h - S(26)) / 2, rx + S(46), L.y + (h - S(26)) / 2 + S(26));
                bool hv = hovered(H_TB_COLOR, kk);
                rrect(sr, S(4), RGB(col & 255, (col >> 8) & 255, (col >> 16) & 255), hv ? C_SIGNAL : C_EDGE);
                add_hit(sr, H_TB_COLOR, kk, true);
                if (!isAuto) button(rx + S(54), L.y + (h - S(28)) / 2, L"Auto", H_TB_COLOR, 100 + kk, false, true, true);
            }
            L.y += h;
            hline(x, L.right - S(14), L.y, C_LINESOFT);
            L.y += S(4);
        }
    }
    L.left += S(14); L.right -= S(14);
    para(L, L"Auto follows the Windows light or dark taskbar. Pick a light tile color and the numbers switch to dark text so they stay readable.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    button(x, L.y, L"Back to defaults", H_TB_RESET, 0, false, true);
    L.y += ROW_BTN;
    card_end(L, top);
}

static void tab_overlay(Layout& L) {
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    const wchar_t* rl = cf_lbl(L"Back to defaults", H_OV_RESET);
    int rb = text_w(rl, F_BODYB) + S(30);   // the button's own width, so it ends on the cards' edge
    button(L.right - rb, L.y, rl, H_OV_RESET, 0, cf_armed(H_OV_RESET), true);
    if (G.handheld) { int cb = text_w(L"Compact overlay", F_BODYB) + S(30); button(L.right - rb - S(8) - cb, L.y, L"Compact overlay", H_HH_COMPACT, 0, true, true); }
    heading(L, L"In-game overlay", L"Frames per second, temperatures, usage and network on top of your games: windowed, borderless and full screen.");
    OvSettings& o = G.ov;
    int top; card_begin(L, L"In-game overlay", top);
    int x = L.left + S(14);
    text(L"Show the overlay", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, o.on ? 1 : 0, H_OV_ONOFF, true);
    L.y += S(38);
    static const wchar_t* const when[2] = {L"Always", L"Only over full-screen games"};
    text(L"When", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), when, 2, o.when, H_OV_WHEN, true);
    L.y += S(38);
    static const wchar_t* const cap[2] = {L"Show it", L"Leave it out"};
    text(L"Screenshots and streams", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), cap, 2, o.capture ? 0 : 1, H_OV_CAPTURE, true);
    L.y += ROW_SEG;
    L.left += S(14); L.right -= S(14);
    if (o.on) {
        OverlayStatus st; overlay_status(st);
        wchar_t b[360]; WB w(b, 360); int kind = 1;
        switch (st.state) {
        case OVST_SHOWN: w.s(L"Showing on the screen of the program in front."); if (st.hotkeyOk) w.s(L" Ctrl+Shift+O hides it."); kind = 2; break;
        case OVST_HOTKEY_HIDDEN: w.s(L"Hidden with Ctrl+Shift+O. Press it again to bring it back."); break;
        case OVST_WAITING_FULLSCREEN: w.s(L"Waiting for a full-screen or borderless game in front."); break;
        case OVST_FAILED: w.s(L"The overlay couldn't make its window."); kind = 3; break;
        default: w.s(L"Starting\x2026"); break;
        }
        notice(L, kind, b);
        if (st.exclusive) notice(L, 0, L"The game in front uses exclusive full screen, and Windows doesn't show any window over that. Switch the game to borderless or windowed, or untick \"Disable fullscreen optimizations\" in its .exe's Properties > Compatibility.");
        if (st.state != OVST_OFF && !st.hotkeyOk) para(L, L"Another program already uses Ctrl+Shift+O, so it can't hide the overlay.", C_MUTED, F_SMALL);
        if ((o.show >> OVS_FPS) & 1) {
            unsigned err = 0; int fs = fps_state(&err);
            if (fs == FPSS_NEED_ADMIN) {
                notice(L, 0, L"Frames per second need OSOVR to run as administrator: it reads Windows' graphics events, the way PresentMon and FrameView do. Nothing is added to the game.");
                if (!G.os.elevated) { button(L.left, L.y, L"Restart as administrator", H_ELEVATE, 0, true, true, true); L.y += S(38); }
            } else if (fs == FPSS_FAILED) { wchar_t e[160]; WB we(e, 160); we.s(L"Couldn't start reading Windows' graphics events (error ").u(err).s(L")."); notice(L, 3, e); }
            else if (fs == FPSS_ON && st.state == OVST_SHOWN) {
                wchar_t e[240]; WB we(e, 240);
                if (st.fpsOk) we.s(L"Frames per second for the program in front: ").u((u64)(st.fps + 0.5f)).c('.');
                else if (!fps_events()) we.s(L"No frame events have arrived yet. If the dash stays while a game runs, the game may be in exclusive full screen, or another frame-rate tool is already running.");
                else we.s(L"Reading frames now (").u(fps_events()).s(L" events seen), but none from the program in front, so it shows a dash.");
                para(L, e, C_MUTED, F_SMALL);
            }
        }
    }
    tip_add(L"It's a window of its own that clicks pass through: nothing is added to games. Windows shows it over windowed and borderless games and over most full-screen ones (Windows 10 and 11 run those through the desktop compositor). On graphics cards and drivers with multi-plane overlays, games keep their fastest way of showing frames with it on; without them, some full-screen games can add a little delay while it shows. Exclusive full screen doesn't allow any window on top.");
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"Counters", top);
    {   int bx = x, by = L.y;
        for (int k = 0; k < OVS_N; k++) {
            const wchar_t* nm = ov_switch_name(k);
            int bw = text_w(nm, F_SMALLB) + S(20);
            if (bx + bw > L.right - S(14)) { bx = x; by += S(32); }
            button(bx, by, nm, H_OV_SHOW, k, (o.show >> k) & 1, true, true);
            bx += bw + S(6);
        }
        L.y = by + S(40);
    }
    text(L"Labels under the numbers", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, o.labels ? 1 : 0, H_OV_LABELS, true);
    L.y += S(38);
    static const wchar_t* const sm[2] = {L"Crisp", L"Smooth"};
    text(L"Letter edges", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), sm, 2, o.smooth ? 1 : 0, H_OV_SMOOTH, true);
    L.y += S(38);
    card_end(L, top);

    card_begin(L, L"Preview and position", top);
    tip_add(L"Sample numbers (the GPU one is over its high temperature, to show that color), at the size they'll be on a screen with this window's display scaling. Below, drag the overlay to a corner or edge of the screen, or use the sliders for exact spacing.");
    L.left += S(14); L.right -= S(14);
    ov_preview_box(L);
    L.left -= S(14); L.right += S(14);
    L.y += S(10);
    ov_position_editor(L, x);
    {   wchar_t v[32];
        { WB w(v, 32); w.u((u64)o.padTop).s(L" px"); slider_row(L, L"Top padding", SL_OV_PADT, 0, 1000, 1, o.padTop, v, L"for the top corners", true); }
        { WB w(v, 32); w.u((u64)o.padBottom).s(L" px"); slider_row(L, L"Bottom padding", SL_OV_PADB, 0, 1000, 1, o.padBottom, v, L"for the bottom corners", true); }
        { WB w(v, 32); w.u((u64)o.padSide).s(L" px"); slider_row(L, L"Side padding", SL_OV_PADS, 0, 1000, 1, o.padSide, v, L"from the left or right edge", true); }
        { WB w(v, 32); w.u((u64)o.gap).s(L" px"); slider_row(L, L"Space between counters", SL_OV_GAP, 0, 80, 1, o.gap, v, L"", true); }
        { WB w(v, 32); if (o.labelGap > 0) w.c('+'); w.i(o.labelGap).s(L" px"); slider_row(L, L"Space under numbers", SL_OV_LGAP, -10, 30, 1, o.labelGap, v, L"before the labels", o.labels); }
    }
    card_end(L, top);

    // the type and colors: a lot of settings most people never touch, so they fold away (and stay open once you open them)
    {   int t3; card_begin(L, L"Text and colors", t3);
        L.left += S(14); L.right -= S(14);
        para_card(L, L"Fonts, sizes, borders and colors for the numbers and labels, and the temperatures where the color turns to High.", C_MUTED, F_SMALL);
        button(L.left, L.y, G.ovStyleOpen ? L"Hide text and color settings" : L"Show text and color settings", H_OV_STYLE, 0, false, true, true, G.ovStyleOpen ? 25 : 21); L.y += ROW_SMALL;
        L.left -= S(14); L.right += S(14);
        card_end(L, t3); }
    if (G.ovStyleOpen) {
    ov_font_card(L, L"Numbers", 0);
    ov_font_card(L, L"Labels", 1);

    card_begin(L, L"Temperature colors", top);
    swatch(x, L.y, L"Good", o.tempGood, 4);
    swatch(x + S(430), L.y, L"High", o.tempHigh, 5);
    swatch_row_end(L, x);
    {   wchar_t v[32];
        { WB w(v, 32); w.u((u64)o.cpuHigh).s(L" \x00B0" L"C"); slider_row(L, L"CPU high from", SL_OV_CPUHI, 50, 110, 1, o.cpuHigh, v, L"and above uses High", true); }
        { WB w(v, 32); w.u((u64)o.gpuHigh).s(L" \x00B0" L"C"); slider_row(L, L"GPU high from", SL_OV_GPUHI, 50, 110, 1, o.gpuHigh, v, L"and above uses High", true); }
    }
    card_end(L, top);
    }
    frame_card(L);   // the frame-time results come last: they fill in while a game runs
}

static void tab_battery(Layout& L) {
    heading(L, L"Battery", L"Charge, power draw and an estimate of the time left.");
    const HhEst& e = G.hhE;
    int top; card_begin(L, L"Battery", top);
    L.left += S(14); L.right -= S(14);
    if (!G.hhBatOk || !G.hhHave) {
        para(L, G.hhBatOk ? L"Waiting for the battery\x2026" : L"This PC has no battery that Windows can read, so there's nothing to estimate.", C_MUTED);
    } else {
        int h = S(160), cx = L.left + S(90), cy = L.y + h / 2, r1 = S(72), r0 = S(60);
        int pct = e.pct < 0 ? 0 : e.pct;
        bool chg = e.state == 2, full = e.state == 3;
        COLORREF col = chg ? C_GOOD : pct <= 15 ? C_BAD : pct <= 30 ? C_WARN : C_SIGNAL;
        ring_arc(cx, cy, r0, r1, 1.0, C_RAISE);
        ring_arc(cx, cy, r0, r1, pct / 100.0, col);
        wchar_t pc[8]; WB pw(pc, 8); if (e.pct >= 0) pw.u((u64)pct).c('%'); else pw.s(L"\x2014");
        text(pc, R(cx - r0, cy - S(24), cx + r0, cy + S(6)), F_H2, C_INK, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        text(chg ? L"charging" : full ? L"plugged in" : L"on battery", R(cx - r0, cy + S(8), cx + r0, cy + S(28)), F_TINY, C_MUTED, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        int x = L.left + S(200), colw = (L.right - x) / 2;
        wchar_t v[48];
        // power draw, and time left (or to full)
        { WB w(v, 48); if (e.haveW && (e.state != 3 || e.mW >= 500)) hh_watts(w, e.mW); else w.s(L"\x2014");
          text_caps(chg ? L"CHARGING AT" : L"POWER DRAW", R(x, L.y + S(18), x + colw, L.y + S(36)), C_MUTED);
          text(v, R(x, L.y + S(38), x + colw, L.y + S(84)), F_BIG, chg ? C_GOOD : C_INK); }
        { WB w(v, 48); int m = chg ? e.fullMin : e.leftMin; if (full) w.s(L"\x2014"); else hh_time(w, m, false);
          text_caps(chg ? L"TIME TO FULL" : L"TIME LEFT", R(x + colw, L.y + S(18), x + 2 * colw, L.y + S(36)), C_MUTED);
          text(v, R(x + colw, L.y + S(38), x + 2 * colw, L.y + S(84)), F_BIG, C_INK); }
        { WB w(v, 48); const HBattery& b = G.hhBat;
          if (!b.relative && b.fullMWh) w.f(b.nowMWh / 1000.0, 1).s(L" Wh of ").f(b.fullMWh / 1000.0, 1).s(L" Wh"); else w.s(L"Capacity isn't reported in watt-hours");
          text(v, R(x, L.y + S(104), L.right, L.y + S(128)), F_BODY, C_MUTED); }
        L.y += h + S(4);
        para(L, L"The estimate follows what the battery is delivering over the last half minute or so, so it settles a little after a game starts or you change the power mode, and it needs the battery to report its rate.", C_MUTED, F_SMALL);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    {   const HBattery& b = G.hhBat;
        if (G.hhBatOk) {
            card_begin(L, L"Details", top);
            Fields F; fields_begin(F, L, 3); wchar_t v[64];
            if (b.name[0]) field(F, 1, L"Battery", b.name);
            if (b.maker[0]) field(F, 1, L"Made by", b.maker);
            if (b.chem[0]) field(F, 1, L"Chemistry", b.chem);
            if (!b.relative && b.designMWh && b.fullMWh) { WB w(v, 64); w.u((u64)(b.fullMWh * 100ull / b.designMWh)).s(L"% of new (").f(b.fullMWh / 1000.0, 1).s(L" of ").f(b.designMWh / 1000.0, 1).s(L" Wh)"); field(F, 1, L"Capacity now", v); }
            if (b.cycles >= 0) { WB w(v, 64); w.u((u64)b.cycles); field(F, 1, L"Charge cycles", v); }
            if (b.tempOk) { WB w(v, 64); w.f(b.tempC10 / 10.0, 1).s(L" \x00B0" L"C"); field(F, 1, L"Temperature", v); }
            if (b.voltOk) { WB w(v, 64); w.f(b.voltMV / 1000.0, 2).s(L" V"); field(F, 1, L"Voltage", v); }
            fields_end(F); card_end(L, top);
        }
    }
}

static void tab_settings(Layout& L) {
    heading(L, L"Settings", L"Startup, the window, saved setups and alerts. Remote monitoring and the overlays have their own tabs.");
    int top;
    card_begin(L, L"General", top);
    L.left += S(14); L.right -= S(14);
    {   static const wchar_t* const iv[4] = {L"0.5 s", L"1 s", L"2 s", L"5 s"};
        text(L"Update every", R(L.left, L.y, L.left + S(190), L.y + S(34)), F_BODY, C_INK);
        segmented(L.left + S(190), L.y + S(2), iv, 4, G.half ? 0 : G.interval == 1 ? 1 : G.interval == 2 ? 2 : 3, H_INTERVAL, true);
        L.y += S(38);
        para(L, L"How often OSOVR reads the sensors. Faster is smoother but uses a little more processor time.", C_MUTED, F_SMALL);
        L.y += S(10); }
    int x = L.left;
    static const wchar_t* const offOn[2] = {L"Off", L"On"};
    static const wchar_t* const where[2] = {L"To taskbar", L"To notification area"};
    text(L"Start with Windows", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, G.bootAuto ? 1 : 0, H_BOOT_AUTO, true);
    L.y += S(38);
    if (G.bootTask) para(L, L"Starts OSOVR as administrator when you sign in, through Windows Task Scheduler, so it can apply your startup profile.", C_MUTED, F_SMALL);
    else para(L, L"Starts OSOVR when you sign in to Windows, for your account only and without administrator rights. You can also turn it off in Windows' Startup apps.", C_MUTED, F_SMALL);
    L.y += S(10);
    text(L"When minimized", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), where, 2, G.minTaskbar ? 0 : 1, H_TRAY_MODE, true);
    L.y += S(38);
    para(L, L"To taskbar is normal Windows minimizing. To notification area hides the window and leaves an icon by the clock; click it to bring OSOVR back, or right-click it for a menu. Temperature recording and fan control keep running while it's hidden.", C_MUTED, F_SMALL);
    L.y += S(10);
    static const wchar_t* const closeOpts[2] = {L"Quit OSOVR", L"Minimize"};
    text(L"When closed", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), closeOpts, 2, G.closeMin ? 1 : 0, H_CLOSE_MODE, true);
    L.y += S(38);
    para(L, G.closeMin ? L"The window's close button minimizes OSOVR the way When minimized says, so the in-game overlay, the Taskbar overlay, remote monitoring and alerts keep going. To quit, right-click the notification-area icon (or OSOVR on the taskbar) and choose Quit OSOVR."
                       : L"The window's close button quits OSOVR.", C_MUTED, F_SMALL);
    L.y += S(10);
    text(L"Start minimized", R(x, L.y, x + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(x + S(190), L.y + S(2), offOn, 2, G.startMin ? 1 : 0, H_START_MIN, true);
    L.y += S(38);
    para(L, L"Starts without showing the window, minimized the way When minimized says. Handy with Start with Windows.", C_MUTED, F_SMALL);
    L.y += S(10);
    {   int hx = L.left;
        static const wchar_t* const hOffOn[2] = {L"Off", L"On"};
        text(L"Handheld mode", R(hx, L.y, hx + S(190), L.y + S(34)), F_BODY, C_INK);
        segmented(hx + S(190), L.y + S(2), hOffOn, 2, G.handheld ? 1 : 0, H_HH_ONOFF, true);
        L.y += S(38);
        para(L, L"For a Windows handheld (ROG Ally, Legion Go, Steam Deck running Windows and the like). Makes buttons and text about 30% larger so they're easy to press and read on a small touch screen, and adds a Compact overlay button to the Overlay tab. The battery estimate is in My PC > Battery.", C_MUTED, F_SMALL);
        if (G.hhDetected) { wchar_t m[120]; WB w(m, 120); w.s(L"This PC looks like a handheld (").s(G.hhName).s(L")."); notice(L, 2, m); }
        else para(L, L"This PC doesn't look like a known handheld, but you can turn it on anyway.", C_MUTED, F_SMALL);
    }
    if (G.setMsg[0]) notice(L, G.setMsgKind, G.setMsg);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);


    card_begin(L, L"Profiles", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"A profile saves everything in OSOVR: the update interval and full-speed temperature, CPU settings and power limits, and each graphics card's offsets, power limit and fan settings. Loading one fills in the CPU and GPU values (press Apply on those tabs) and applies its fan settings right away. Load on startup applies a profile's settings every time Windows starts.", C_MUTED, F_SMALL);
    int used = 0; for (int p = 0; p < SPROF_N; p++) if (G.sprof[p].used) used++;
    if (G.sprofMsg[0]) notice(L, G.sprofMsgKind, G.sprofMsg);
    int bx = L.left;
    button(bx, L.y, L"Save current setup as profile", H_SPROF_SAVE, 0, false, used < SPROF_N);
    L.y += S(44);
    int shown = 0;
    for (int p = 0; p < SPROF_N; p++) {
        SettingsProfile& pr = G.sprof[p]; if (!pr.used) continue;
        wchar_t sum[200]; sprof_summary(sum, 200, pr);
        wchar_t b[260]; WB w(b, 260); w.s(L"Profile ").u(prof_num(p)).s(L": ").s(sum);
        bool boot = G.bootProfile == p;
        const wchar_t* bl = boot ? L"Loads on startup" : L"Load on startup";
        // Load sits in the same column on every row, whichever label the startup button shows.
        int bw1 = text_w(L"Load", F_SMALLB) + S(20), bw2 = text_w(L"Delete", F_SMALLB) + S(20);
        int bw3 = text_w(bl, F_SMALLB) + S(20), bw3max = text_w(L"Loads on startup", F_SMALLB) + S(20);
        int bx2 = L.right - bw2 - S(6) - bw3max - S(6) - bw1;
        text(b, R(L.left, L.y + S(1), bx2 - S(10), L.y + S(29)), F_BODY, C_INK, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);   // centred on the buttons beside it
        button(bx2, L.y + S(1), L"Load", H_SPROF_LOAD, p, false, true, true);
        button(L.right - bw2 - S(6) - bw3, L.y + S(1), bl, H_SPROF_BOOT, p, boot, true, true);
        { const wchar_t* dl = cf_lbl(L"Delete", H_SPROF_DEL, p); int dw = cf_armed(H_SPROF_DEL, p) ? text_w(dl, F_SMALLB) + S(20) : bw2; button(L.right - dw, L.y + S(1), dl, H_SPROF_DEL, p, cf_armed(H_SPROF_DEL, p), true, true); }
        L.y += S(34); shown++;
    }
    if (!shown) para(L, L"No saved profiles yet.", C_MUTED);
    else if (G.bootProfile >= 0) {
        wchar_t b[200]; WB w(b, 200);
        w.s(L"Profile ").u(prof_num(G.bootProfile)).s(L" is applied every time Windows starts. Click Loads on startup to stop that.");
        para(L, b, C_MUTED, F_SMALL);
    }
    {   // game profiles (inside the Profiles card)
        hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(10);
        text(L"Game profiles", R(L.left, L.y, L.right, L.y + S(26)), F_BODYB, C_INK); L.y += S(32);
        static const wchar_t* const goff[2] = {L"Off", L"On"};
        text(L"Switch profiles for games", R(L.left, L.y, L.left + S(190), L.y + S(34)), F_BODY, C_INK);
        segmented(L.left + S(190), L.y + S(2), goff, 2, G.gpOn ? 1 : 0, H_GP_ONOFF, true);
        L.y += S(38);
        para(L, L"When one of the games below comes to the front, its profile is applied for real: fans, processor settings and graphics card clocks (clocks need administrator rights). "
                L"What ran before comes back when the game closes. Nothing switches during a test or in Safe stock mode.", C_MUTED, F_SMALL);
        int usedN = 0; for (int p = 0; p < SPROF_N; p++) if (G.sprof[p].used) usedN++;
        for (int i = 0; i < G.gpN; i++) {
            int y = L.y; bool act = G.gpActive == i;
            if (act) circle(L.left + S(5), y + S(17), S(4), C_GOOD, C_GOOD, 1);
            text(G.gp[i].exe, R(L.left + S(16), y, L.left + S(184), y + S(34)), act ? F_BODYB : F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            // which saved profile: the profile numbers side by side, the chosen one lit
            static wchar_t nums[SPROF_N][4]; static const wchar_t* lab[SPROF_N]; int n = 0, sel = -1;
            for (int p = 0; p < SPROF_N; p++) if (G.sprof[p].used) { WB w(nums[n], 4); w.u(prof_num(p)); lab[n] = nums[n]; if (p == G.gp[i].prof) sel = n; n++; }
            int bx = L.left + S(190);
            if (n) bx += segmented(bx, y + S(2), lab, n, sel, H_GP_P0 + i, true) + S(8);
            const wchar_t* rl = cf_lbl(L"Remove", H_GP_DEL, i);
            button(bx, y + S(3), rl, H_GP_DEL, i, cf_armed(H_GP_DEL, i), true, true);
            L.y += S(38);
        }
        if (!usedN) para_card(L, L"Save a profile above first: a game profile switches to one of your saved profiles.", C_MUTED, F_SMALL);
        else if (G.gpN < 8) {
            bool have = G.gpLast[0] && G.gpLastN >= 3; for (int i = 0; have && i < G.gpN; i++) if (weq_ci(G.gp[i].exe, G.gpLast)) have = false;
            if (have) { wchar_t b[96]; WB w(b, 96); w.s(L"Add ").s(G.gpLast); button(L.left, L.y, b, H_GP_ADD, 0, false, true, true); L.y += S(38); }
            para_card(L, have ? L"That's the program you used last. To add another game, start it, switch back here, and it shows up on the button."
                              : L"Start a game, then switch back here: an Add button for it shows up.", C_MUTED, F_SMALL);
        }
        if (G.gpMsg[0]) notice(L, 1, G.gpMsg);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    card_begin(L, L"If OSOVR closes unexpectedly", top);
    L.left += S(14); L.right -= S(14);
    static const wchar_t* const evOO[2] = {L"Off", L"On"};
    text(L"Reset fans", R(L.left, L.y, L.left + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(L.left + S(190), L.y + S(2), evOO, 2, g_evFans ? 1 : 0, H_EV_FANS, true);
    L.y += S(38);
    para(L, L"Graphics card fans, motherboard fans, MSI and other laptop fan and thermal modes go back to what they were, even if OSOVR is ended in Task Manager, crashes or freezes. How it works: while any fan is under OSOVR's control, OSOVR starts a small hidden helper, opensourceoverclock-fanguard.exe (a copy of OSOVR kept in C:\\ProgramData\\osovr, with no window). It only watches OSOVR. If OSOVR ends without cleaning up, or stops responding for 45 seconds, the helper puts the fans back and ends itself a few seconds after nothing is left to watch. It is started so that ending OSOVR in Task Manager doesn't take it along. Uninstalling removes it.", C_MUTED, F_SMALL);
    L.y += S(8);
    text(L"Reset clocks", R(L.left, L.y, L.left + S(190), L.y + S(34)), F_BODY, C_INK);
    segmented(L.left + S(190), L.y + S(2), evOO, 2, g_evClocks ? 1 : 0, H_EV_CLOCKS, true);
    L.y += S(38);
    para(L, L"Graphics card core and memory offsets, power limit and clock ceiling, Intel and AMD power limits, PBO and Curve Optimizer, and the power plan's processor settings go back to what they were before OSOVR changed them. The same opensourceoverclock-fanguard.exe helper does this: OSOVR notes the original values in its settings file before each change, and the helper restores them if OSOVR is ended or freezes. A normal exit leaves your tuning as it is.", C_MUTED, F_SMALL);
    if (!G.os.elevated) { L.y += S(4); notice(L, 1, L"Neither can work without administrator rights, because nothing could have been changed without them. Use Restart as administrator in the status bar."); }
    else if (!g_evFans && !g_evClocks) { L.y += S(4); notice(L, 0, L"Both are off, so the helper isn't started. A fan or clock setting left by a crash stays until you change it back or restart Windows."); }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

    alerts_card(L);

    card_begin(L, L"Reset", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"Puts settings back to their defaults. Each button asks for a second click. Fans and clocks are handed back to the hardware first (administrator rights are needed for the clocks). Your account, paired phones and saved profiles are never touched.", C_MUTED, F_SMALL);
    L.y += S(6);
    struct RsRow { int id; const wchar_t* name; const wchar_t* what; };
    static const RsRow rows[6] = {
        {H_RS_FANS, L"Fans", L"Graphics card, motherboard and laptop fans go back to automatic; curves and the full-speed temperature return to defaults."},
        {H_RS_CLOCKS, L"Clocks", L"Graphics card offsets, power and clock limits, processor power plan settings, Intel and AMD power limits, PBO and Curve Optimizer."},
        {H_RS_OVERLAY, L"In-game overlay", L"Items, layout and style. Whether it is on stays as it is."},
        {H_RS_TASKBAR, L"Taskbar overlay", L"Items and style. Whether it is on stays as it is."},
        {H_RS_ALERTS, L"Alerts", L"Turns alerts off and clears the rules, the ntfy topic and the Discord webhook."},
        {H_RS_GENERAL, L"General", L"Update interval, close and minimize behavior, Start minimized and Event handling."},
    };
    int bw = text_w(L"Reset everything", F_BODYB); { int c = text_w(L"Click to confirm", F_BODYB); if (c > bw) bw = c; } bw += S(34);   // one width for every button, so the column lines up
    int cx = L.left + S(190);   // the control column, the same as the other settings rows
    for (int i = 0; i < 6; i++) {
        const RsRow& r = rows[i]; bool arm = rs_armed(r.id);
        const wchar_t* lbl = arm ? L"Click to confirm" : L"Reset";
        text(r.name, R(L.left, L.y, cx - S(8), L.y + S(34)), F_BODY, C_INK);
        button(cx, L.y, lbl, r.id, 0, arm, true, false, -1, bw - text_w(lbl, F_BODYB));
        L.y += S(36);
        para(L, r.what, C_MUTED, F_SMALL);
        L.y += S(8);
    }
    L.y += S(4);
    { bool arm = rs_armed(H_RS_ALL);
      text(L"Everything above", R(L.left, L.y, cx - S(8), L.y + S(34)), F_BODYB, C_INK);
      const wchar_t* lbl = arm ? L"Click to confirm" : L"Reset everything";
      button(cx, L.y, lbl, H_RS_ALL, 0, arm, true, false, -1, bw - text_w(lbl, F_BODYB));
      L.y += S(38); }
    if (g_rsMsg[0]) notice(L, g_rsMsgKind, g_rsMsg);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);

}

// ---- CPU tuning tab ----
static void power_mode_card(Layout& L) {
    int mode = cpu_power_mode_get();
    if (mode == -2) return;   // this Windows has no power modes
    int top; card_begin(L, L"Windows power mode", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"The same switch as Settings > System > Power. Best performance lets the processor boost harder and longer; Best power efficiency runs cooler and quieter. Works in both modes, no driver involved.", C_MUTED, F_SMALL);
    static const wchar_t* const pm[3] = {L"Best power efficiency", L"Balanced", L"Best performance"};
    segmented(L.left, L.y, pm, 3, mode, H_POWER_MODE, true);
    L.y += ROW_BTN;
    if (mode == -1) para(L, L"Windows reports a mode this app doesn't recognize. Picking one above replaces it.", C_MUTED, F_SMALL);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static bool intel_unlocked(const wchar_t* brand) {   // K, KF, KS and HX models allow multiplier changes
    for (const wchar_t* p = brand; *p; p++) {
        if (p[0] == 'K' && (p[1] == 0 || p[1] == ' ' || ((p[1] == 'F' || p[1] == 'S') && (p[2] == 0 || p[2] == ' '))) && p > brand && p[-1] >= '0' && p[-1] <= '9') return true;
        if (p[0] == 'H' && p[1] == 'X' && p > brand && p[-1] >= '0' && p[-1] <= '9') return true;
    }
    return false;
}


// ---- AMD socket limits (full mode, RyzenSMU). Reset at every restart; the SMU can't be read back, so there is no "now" value. ----
static void smu_msg(int kind, const wchar_t* a, int err = 0) {
    WB m(G.smuMsg, 260); m.s(a); if (err) m.s(L" Error ").i(err).c('.'); G.smuMsgKind = kind;
}
static void amd_apply() {
    if (G.at.on) return;   // a one-click tune is running
    if (!G.os.elevated) { smu_msg(0, L"Changing power limits needs administrator rights."); return; }
    wchar_t why[200]; why[0] = 0;
    int e = full_amd_limits_apply(G.full, G.cpu.family, G.cpu.model, G.ppt, G.tdc, G.edc, why, 200);
    if (e == 0) { G.smuApplied = true; smu_msg(2, L"Sent. The SMU accepted all three limits. They last until Windows restarts."); }
    else if (e == -2 || why[0]) smu_msg(0, why[0] ? why : L"The RyzenSMU module file isn't in the pawnio folder.");
    else smu_msg(3, L"The change didn't go through.", e);
}
static void scalar_apply(bool undo) {
    if (!G.os.elevated) { smu_msg(0, L"Changing PBO needs administrator rights."); return; }
    wchar_t why[200]; why[0] = 0; int cur = 0;
    if (!G.scalarOrig) {   // remember what it was before OSOVR's first change, so it can go back
        int e = full_amd_scalar_get(G.full, G.cpu.family, G.cpu.model, &cur, why, 200);
        if (e) { smu_msg(why[0] ? 0 : 3, why[0] ? why : L"The SMU didn't report the current PBO scalar, so nothing was changed.", why[0] ? 0 : e); return; }
        G.scalarOrig = cur;
    }
    int want = undo ? G.scalarOrig : G.scalar;
    int e = full_amd_scalar_set(G.full, G.cpu.family, G.cpu.model, want, why, 200);
    if (e == 0) { G.scalarNow = want; G.scalar = want; smu_msg(2, undo ? L"The PBO scalar is back to its original value." : L"Sent and confirmed by reading it back. It lasts until Windows restarts."); }
    else smu_msg(why[0] ? 0 : 3, why[0] ? why : L"The change didn't go through.", why[0] ? 0 : e);
}
static void co_apply(bool undo) {
    if (!G.os.elevated) { smu_msg(0, L"Changing the Curve Optimizer needs administrator rights."); return; }
    wchar_t why[200]; why[0] = 0; int cur = 0;
    if (!G.coKnown) {   // remember the value from before OSOVR's first change
        int e = full_amd_co_get(G.full, G.cpu.family, G.cpu.model, &cur, why, 200);
        if (e) { smu_msg(why[0] ? 0 : 3, why[0] ? why : L"The Curve Optimizer value couldn't be read, so nothing was changed.", why[0] ? 0 : e); return; }
        G.coOrig = cur; G.coKnown = true; G.coNow = cur;
    }
    int want = undo ? G.coOrig : G.co;
    int e = full_amd_co_set_all(G.full, G.cpu.family, G.cpu.model, want, why, 200);
    if (e == 0) { G.coNow = want; G.co = want; smu_msg(2, undo ? L"The Curve Optimizer is back to its original value." : L"Sent and confirmed by reading it back. It lasts until Windows restarts."); }
    else smu_msg(why[0] ? 0 : 3, why[0] ? why : L"The change didn't go through.", why[0] ? 0 : e);
}
static void stock_read() {
    wchar_t why[200]; why[0] = 0; int p = 0, t = 0;
    int e = full_amd_stock_read(G.full, G.cpu.family, G.cpu.model, &p, &t, why, 200);
    if (e) { smu_msg(why[0] ? 0 : 3, why[0] ? why : L"The stock limits couldn't be read.", why[0] ? 0 : e); return; }
    G.stockPpt = p; G.stockTdc = t; G.ppt = p; G.tdc = imin(t, G.edc);
    smu_msg(1, L"Stock limits read. The sliders now show them; EDC isn't reported, so it keeps its value.");
}
static void stock_apply() {
    if (!G.os.elevated) { smu_msg(0, L"Changing power limits needs administrator rights."); return; }
    SmuLimitSet set = smu_limit_set(G.cpu.family, G.cpu.model);
    if (!set.ok || !G.stockPpt) return;
    wchar_t why[200]; why[0] = 0;
    int e = full_amd_limits_apply(G.full, G.cpu.family, G.cpu.model, G.stockPpt, G.stockTdc, G.edc, why, 200);
    if (e == 0) { G.ppt = G.stockPpt; G.tdc = G.stockTdc; smu_msg(2, L"Stock PPT and TDC sent back (EDC was left as it is)."); }
    else smu_msg(why[0] ? 0 : 3, why[0] ? why : L"The change didn't go through.", why[0] ? 0 : e);
}
// Puts back what OSOVR changed through the SMU and can read back or remembers: PBO scalar, Curve Optimizer, stock PPT/TDC.
static void amd_restore_all() {
    if (!G.cpu.isAmd || !full_on() || !G.os.elevated) return;
    SmuLimitSet set = smu_limit_set(G.cpu.family, G.cpu.model);
    if (!set.ok) return;
    wchar_t why[200];
    if (G.scalarOrig && G.scalarNow && G.scalarNow != G.scalarOrig && full_amd_scalar_set(G.full, G.cpu.family, G.cpu.model, G.scalarOrig, why, 200) == 0) G.scalarNow = G.scalarOrig;
    if (G.coKnown && G.coNow != G.coOrig && full_amd_co_set_all(G.full, G.cpu.family, G.cpu.model, G.coOrig, why, 200) == 0) G.coNow = G.coOrig;
    if (G.stockPpt && G.smuApplied) full_amd_limits_apply(G.full, G.cpu.family, G.cpu.model, G.stockPpt, G.stockTdc, G.edc, why, 200);
}
static void amd_limits_body(Layout& L) {
    SmuLimitSet set = smu_limit_set(G.cpu.family, G.cpu.model);
    if (!set.ok) {
        wchar_t m[360]; WB w(m, 360); w.s(L"OSOVR can't change this Ryzen's limits yet. ").s(smu_unsupported_reason(G.cpu.family)).s(L" Use AMD Ryzen Master or your BIOS.");
        notice(L, 1, m); return;
    }
    if (G.smuInitFam != G.cpu.model + (G.cpu.family << 8)) { G.smuInitFam = G.cpu.model + (G.cpu.family << 8); G.ppt = set.defPpt; G.tdc = set.defTdc; G.edc = set.defEdc; G.scalar = 1; }
    smu_sanitize(set, &G.ppt, &G.tdc, &G.edc);
    L.left -= S(14); L.right += S(14);
    bool can = G.os.elevated;
    wchar_t v[40], rg[40];
    { WB w(v, 40); w.u((u64)G.ppt).s(L" W"); WB r(rg, 40); r.u((u64)set.pptMin).s(L" to ").u((u64)set.pptMax).s(L" W"); }
    slider_row(L, L"Package power (PPT)", SL_PPT, set.pptMin, set.pptMax, 1, G.ppt, v, rg, can);
    { WB w(v, 40); w.u((u64)G.tdc).s(L" A"); WB r(rg, 40); r.u((u64)set.tdcMin).s(L" to ").u((u64)set.tdcMax).s(L" A"); }
    slider_row(L, L"Sustained current (TDC)", SL_TDC, set.tdcMin, set.tdcMax, 1, G.tdc, v, rg, can);
    { WB w(v, 40); w.u((u64)G.edc).s(L" A"); WB r(rg, 40); r.u((u64)set.edcMin).s(L" to ").u((u64)set.edcMax).s(L" A"); }
    slider_row(L, L"Peak current (EDC)", SL_EDC, set.edcMin, set.edcMax, 1, G.edc, v, rg, can);
    L.y += S(8);
    int bx = L.left + S(14);
    button(bx, L.y, L"Apply limits", H_AMD_APPLY, 0, true, can);
    L.y += S(46);
    if (set.cmdScalarSet) {
        wchar_t sv[40], sr[40]; { WB w(sv, 40); w.u((u64)G.scalar).s(L"x"); WB r(sr, 40); r.s(L"1x to 10x"); }
        slider_row(L, L"PBO scalar", SL_SCALAR, 1, 10, 1, G.scalar, sv, sr, can);
        L.y += S(8);
        bx = L.left + S(14);
        bx += button(bx, L.y, L"Apply scalar", H_AMD_SCALAR, 0, true, can) + S(8);
        button(bx, L.y, L"Restore original", H_AMD_SCALAR_UNDO, 0, false, can && G.scalarOrig && G.scalarNow != G.scalarOrig);
        L.y += S(46);
    }
    if (set.mp1CoAll) {
        wchar_t cv[40], cr[40]; { WB w(cv, 40); if (G.co > 0) w.c('+'); w.i(G.co); WB r(cr, 40); r.s(L"-50 to +50"); }
        slider_row(L, L"Curve Optimizer (all cores)", SL_CO, set.coMin, set.coMax, 1, G.co, cv, cr, can);
        L.y += S(8);
        bx = L.left + S(14);
        bx += button(bx, L.y, L"Apply Curve Optimizer", H_AMD_CO, 0, true, can) + S(8);
        button(bx, L.y, L"Restore original", H_AMD_CO_UNDO, 0, false, can && G.coKnown && G.coNow != G.coOrig);
        L.y += S(46);
    }
    if (set.cmdFusedPpt) {
        bx = L.left + S(14);
        bx += button(bx, L.y, L"Read stock limits", H_AMD_STOCK, 0, false, can) + S(8);
        button(bx, L.y, L"Restore stock PPT / TDC", H_AMD_STOCK_APPLY, 0, false, can && G.stockPpt != 0);
        L.y += S(46);
    }
    L.left += S(14); L.right -= S(14);
    if (G.smuMsg[0]) notice(L, G.smuMsgKind, G.smuMsg);
    wchar_t m[1500]; { WB w(m, 1500);
        w.s(set.name).s(L". PPT is the total power the socket may draw, TDC the current it may sustain, EDC the peak current. Raising them only helps while cooling and the board's VRM keep up. ")
         .s(L"These sliders start at common stock-class values, not values read from your chip: the SMU can't be read back from here. Changes last until Windows restarts, which is also how to undo them. Safe Preview isn't used for these limits, since there is no original value to revert to. Curve Optimizer (Ryzen 7000 and 9000) shifts every core's voltage curve: negative is an undervolt, and too far can crash, so go in small steps (a read-back is checked and a mismatch is undone). The PBO scalar raises how far boost may exceed the limits; it only has an effect when PBO is on in the BIOS, and it is read back to confirm it took. On Ryzen 3000 and 5000 other tools also send a second enable command that OSOVR can't, so the read-back may differ there.");
    }
    para(L, m, C_MUTED, F_SMALL);
}

static void limits_card(Layout& L) {
    if (!G.cpu.isIntel && !G.cpu.isAmd) return;
    int top; card_begin(L, L"Processor power limits", top);
    L.left += S(14); L.right -= S(14);
    bool on = full_on();
    if (G.cpu.isIntel && !intel_unlocked(G.cpu.brand))
        para(L, L"Intel locks this processor's clock multipliers (only K, KF, KS and HX models are unlocked), so there's no +MHz setting. Its speed is decided by how much power it may draw and how cool it stays, which is what these limits control.", C_INK);
    if (!on) {
        wchar_t m[360]; WB w(m, 360); w.s(L"Changing power limits needs full mode. ").s(drv_long());
        notice(L, 1, m);
    } else if (!G.cpu.isIntel) {
        amd_limits_body(L);
    } else if (!G.full.haveLimits) {
        notice(L, 0, L"The processor didn't report its power limits.");
    } else {
        PowerLimits cur = intel_decode_limits(G.full.limitRaw, G.full.powerUnitW), org = intel_decode_limits(G.full.origLimitRaw, G.full.powerUnitW);
        L.left -= S(14); L.right += S(14);
        Fields F; fields_begin(F, L, 6);
        wchar_t a[40], b[40], c[40];
        { WB w(a, 40); w.f(cur.pl1W, 0).s(L" W / ").f(cur.pl2W, 0).s(L" W"); }
        field(F, 2, L"Now (long-term / boost)", a);
        double pw = 0; bool pok = cpu_power_now(&pw);
        { WB w(b, 40); if (pok) w.f(pw, 1).s(L" W"); else w.s(L"Measuring"); }
        field(F, 2, L"Drawing right now", b, pok ? 0 : V_NEEDS);
        { WB w(c, 40); if (G.fl.pkgTempOk) w.u((u64)iround(G.fl.pkgTemp)).s(L" \x00B0" L"C (limit ").u((u64)G.full.tjMax).s(L")"); else w.s(L"Measuring"); }
        field(F, 2, L"Temperature", c, G.fl.pkgTempOk ? 0 : V_NEEDS);
        fields_end(F);
        L.left += S(14); L.right -= S(14);
        if (cur.locked) notice(L, 0, L"Your BIOS locked these limits, so they can't change from Windows.");
        L.left -= S(14); L.right += S(14);
        G.plTop = pl_top();
        bool can = !cur.locked && G.os.elevated;
        wchar_t v[40], rg[40]; { WB w(rg, 40); w.s(L"5 to ").u((u64)G.plTop).s(L" W"); }
        int p1 = iclamp(G.pl1Draft, 5, G.plTop), p2 = iclamp(G.pl2Draft, 5, G.plTop);
        { WB w(v, 40); w.u((u64)G.pl1Draft).s(L" W"); if (G.pl1Draft > G.plTop) w.s(L" (no limit)"); }
        slider_row(L, L"Long-term limit (PL1)", SL_PL1, 5, G.plTop, 1, p1, v, rg, can);
        { WB w(v, 40); w.u((u64)G.pl2Draft).s(L" W"); if (G.pl2Draft > G.plTop) w.s(L" (no limit)"); }
        slider_row(L, L"Boost limit (PL2)", SL_PL2, 5, G.plTop, 1, p2, v, rg, can);
        L.y += S(8);
        int bx = L.left + S(14);
        static const wchar_t* const presets[3] = {L"Cooler and quieter", L"Default", L"Maximum sustained"};
        text(L"Presets", R(bx, L.y, bx + S(186), L.y + S(30)), F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        bx += S(190);   // the same control column as the sliders above
        for (int k = 0; k < 3; k++) bx += button(bx, L.y, presets[k], H_PL_PRESET, k, false, can) + S(8);
        L.y += ROW_BTN;
        bx = L.left + S(14);
        bool changedPl = iround(cur.pl1W) != G.pl1Draft || iround(cur.pl2W) != G.pl2Draft;
        bx += button(bx, L.y, L"Apply", H_PL_APPLY, 0, true, can && changedPl) + S(8);
        button(bx, L.y, L"Restore original", H_PL_RESTORE, 0, false, can && G.full.limitRaw != G.full.origLimitRaw);
        L.y += S(46);
        L.left += S(14); L.right -= S(14);
        if (G.plMsg[0]) notice(L, G.plMsgKind, G.plMsg);
        wchar_t m[400]; { WB w(m, 400);
            w.s(L"PL1 is the power the processor may draw indefinitely, PL2 the short boost above it. Raising them only helps while cooling keeps up; at ")
             .u((u64)G.full.tjMax).s(L" \x00B0" L"C it slows itself down regardless. Changes last until Windows restarts. Original: ").f(org.pl1W, 0).s(L" W / ").f(org.pl2W, 0).s(L" W.");
            if (G.full.haveMmio) { PowerLimits mm = intel_decode_limits(G.full.mmioLimitRaw, G.full.powerUnitW);
                if (iround(mm.pl1W) != iround(cur.pl1W) || iround(mm.pl2W) != iround(cur.pl2W))
                    w.s(L" Your firmware keeps a second copy (").f(mm.pl1W, 0).s(L" W / ").f(mm.pl2W, 0).s(L" W) and the lower values win, so raising past it may not help."); }
        }
        para(L, m, C_MUTED, F_SMALL);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}

static void tab_cpu_tune(Layout& L) {
    heading(L, L"Processor tuning", L"Windows' power mode and processor settings work in both modes. In full mode the processor's own power limits can change too; on laptops they decide most of the performance.");
    laptop_card(L, false);
    autotune_card(L, 1);
    power_mode_card(L);
    limits_card(L);
    int top; card_begin(L, G.cpu.brand[0] ? G.cpu.brand : L"Processor", top);
    {
        CpuPower& p = G.cpuDraft; bool any = false;
        for (int i = 0; i < CP_COUNT; i++) if (G.cpuPow.have[i]) any = true;
        L.left += S(14); L.right -= S(14);
        wchar_t plan[64]; cpu_power_plan_name(plan, 64);
        wchar_t intro[480]; { WB w(intro, 480); w.s(L"These are Windows' own processor power settings for the ").s(plan[0] ? plan : L"active").s(L" power plan. They shape boost and limits within stock behavior, need no driver and are anti-cheat safe. Raising clocks or voltage above stock is done in BIOS.");
            if (G.cpu.hybrid) w.s(L" The state and energy settings apply to P-cores and E-cores alike; clock caps are set per core type."); }
        para(L, intro, C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
        if (!any) { L.left += S(14); L.right -= S(14); notice(L, 0, L"Windows didn't expose processor power settings on this PC."); L.left -= S(14); L.right += S(14); }
        else {
            if (p.have[CP_BOOST]) {
                int x = L.left + S(14);
                text(L"Boost", R(x, L.y, x + S(190), L.y + S(38)), F_BODY, C_INK);
                static const wchar_t* const bm[3] = {L"Off", L"On", L"Aggressive"};
                u32 b = p.ac[CP_BOOST]; int sel = b == 0 ? 0 : (b == 1 || b == 3) ? 1 : 2;
                segmented(x + S(190), L.y + S(2), bm, 3, sel, H_CPU_BOOST, true);
                L.y += S(38); hline(x, L.right - S(14), L.y, C_LINESOFT); L.y += S(4);
            }
            wchar_t v[48], rg[48];
            if (p.have[CP_MAXSTATE]) {
                { WB w(v, 48); w.u(p.ac[CP_MAXSTATE]).c('%'); }
                slider_row(L, L"Maximum processor state", SL_CMAX, 50, 100, 1, (int)p.ac[CP_MAXSTATE], v, L"Lower runs cooler and slower", true);
            }
            if (p.have[CP_MINSTATE]) {
                { WB w(v, 48); w.u(p.ac[CP_MINSTATE]).c('%'); }
                slider_row(L, L"Minimum processor state", SL_CMIN, 0, 100, 1, (int)p.ac[CP_MINSTATE], v, L"Higher keeps clocks up at idle", true);
            }
            u32 boostTop = G.cpu.maxMHz ? G.cpu.maxMHz : (G.maxSeenMHz > 0 ? (u32)G.maxSeenMHz : 6000);
            G.cpuFreqTop = (int)((boostTop + 99) / 100 * 100) + 100;
            // On hybrid chips the plain cap (class 0) limits the E-cores and the "1" cap limits the P-cores.
            const int kinds[2] = {CP_FREQ1, CP_FREQ}; const int sls[2] = {SL_CFREQ1, SL_CFREQ};
            for (int k = 0; k < 2; k++) {
                if (!G.cpu.hybrid && k == 0) continue;
                if (!p.have[kinds[k]]) continue;
                u32 cap = p.ac[kinds[k]];
                { WB w(v, 48); if (cap == 0 || (int)cap >= G.cpuFreqTop) w.s(L"No limit"); else w.th(cap).s(L" MHz"); }
                { WB w(rg, 48); w.s(L"Stops boosting above this speed"); }
                slider_row(L, !G.cpu.hybrid ? L"Clock cap" : k == 0 ? L"P-core clock cap" : L"E-core clock cap",
                           sls[k], 800, G.cpuFreqTop, 100, cap == 0 ? G.cpuFreqTop : iclamp((int)cap, 800, G.cpuFreqTop), v, rg, true);
            }
            if (p.have[CP_EPP]) {
                { WB w(v, 48); w.u(p.ac[CP_EPP]); w.s(p.ac[CP_EPP] <= 20 ? L" (performance)" : p.ac[CP_EPP] >= 70 ? L" (efficiency)" : L" (balanced)"); }
                slider_row(L, L"Energy preference", SL_CEPP, 0, 100, 1, (int)p.ac[CP_EPP], v, L"0 is fastest, 100 saves power", true);
            }
            if (p.have[CP_PARKMAX]) {
                { WB w(v, 48); w.u(p.ac[CP_PARKMAX]).c('%'); }
                slider_row(L, L"Core parking: maximum", SL_PARKMAX, 0, 100, 1, (int)p.ac[CP_PARKMAX], v, L"100% means no core sleeps", true);
            }
            if (p.have[CP_PARKMIN]) {
                { WB w(v, 48); w.u(p.ac[CP_PARKMIN]).c('%'); }
                slider_row(L, L"Core parking: minimum", SL_PARKMIN, 0, 100, 1, (int)p.ac[CP_PARKMIN], v, L"Higher keeps more cores awake", true);
            }
            L.y += S(10);
            int bx = L.left + S(14);
            bx += button(bx, L.y, L"Apply", H_CPU_APPLY, 0, true, cpu_draft_changed() && G.os.elevated) + S(8);
            button(bx, L.y, L"Restore original", H_CPU_RESTORE, 0, false, cpu_differs_from_orig() && G.os.elevated);
            L.y += S(46);
        }
        L.left += S(14); L.right -= S(14);
        if (G.cpuMsg[0]) notice(L, G.cpuMsgKind, G.cpuMsg);
        if (G.cpu.isIntel && G.os.hvci == 1)
            para(L, L"Memory integrity is on, so Intel also blocks overclocking from Windows on this PC. The settings above still work because they go through Windows.", C_MUTED, F_SMALL);
        L.left -= S(14); L.right += S(14);
    }
    card_end(L, top);
    perf_card(L);
    card_begin(L, L"Also on other pages", top);
    L.left += S(14); L.right -= S(14);
    {   // two one-line pointers share a card: memory is BIOS only, and the tests have their own page
        u32 conf = 0; for (int k = 0; k < G.board.dimmCount; k++) if (G.board.dimm[k].confSpeed > conf) conf = G.board.dimm[k].confSpeed;
        wchar_t m[160]; { WB w(m, 160); w.s(L"Memory speed and timings are set in BIOS"); if (conf) w.s(L" (currently ").th(conf).s(L" MT/s)"); w.s(L"."); }
        text(m, R(L.left, L.y, L.right, L.y + S(34)), F_BODY, C_INK, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        L.y += S(38); hline(L.left, L.right, L.y, C_LINESOFT); L.y += S(6);
        int bw = text_w(L"Open Tests", F_BODYB) + S(36);
        text(L"Stress test, benchmark and stability test are on the Tests page.", R(L.left, L.y, L.right - bw - S(12), L.y + S(34)), F_BODY, C_INK, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        button(L.right - bw, L.y + S(2), L"Open Tests", H_GOTO_TESTS, 0, false, true);
        L.y += S(40);
    }
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
}


// Tune > Tests: the processor tests, in the order you'd use them after a change.
static void tab_tests(Layout& L) {
    heading(L, L"Tests", L"Check a change before you trust it. Each test runs while this page is open.");
    stress_card(L);
    bench_card(L);
    stab_card(L);
    binning_card(L);
}

// ======================================================================= hardware access mode chooser
static int option_card(int x, int y, int w, const wchar_t* title, const wchar_t* tag, COLORREF tagC, const wchar_t* const* lines, int nLines, bool current) {
    Layout L; L.left = x + S(18); L.right = x + w - S(18); L.y = y + S(16);
    text(title, R(L.left, L.y, L.right, L.y + S(26)), F_H2, C_INK); L.y += S(32);
    if (tag) { badge(L.left, L.y, tag, tagC, C_WELL); L.y += S(30); }
    for (int i = 0; i < nLines; i++) { wchar_t b[300]; WB t(b, 300); t.s(L"\x2022 ").s(lines[i]); L.y += draw_wrap(b, L.left, L.y, L.right - L.left, F_BODY, C_INK) + S(6); }
    (void)current;
    return L.y - y;
}

static void tab_chooser(Layout& L) {
    heading(L, L"How should the app read your hardware?", L"Pick a mode. You can change it any time with Change mode in the status bar.");
    int gap = S(16), w = (L.right - L.left - gap) / 2, y = L.y;
    static const wchar_t* const a[] = {
        L"No driver of any kind to install.",
        L"Full specs, live clocks, graphics readings for every brand, CPU tuning through Windows, NVIDIA GPU tuning and fan curves.",
        L"Also, where Windows offers them: CPU package power (Intel, Windows 11) and Dell laptop fans, temperatures and thermal modes. Not read: exact CPU temperature, core voltage, memory details.",
    };
    static const wchar_t* const b[] = {
        L"Adds CPU temperature, core voltage and exact clocks, plus the processor's power limits (PL1/PL2) you can change.",
        L"Uses the PawnIO driver. OSOVR runs PawnIO's official, signed installer for you.",
        L"Also reads DDR5 memory details from each module (SPD), and fans on older Dell laptops.",
    };
    int ha = option_card(L.left, y, w, L"Driver-free", 0, 0, a, 3, G.driverMode == 1);
    int hb = option_card(L.left + w + gap, y, w, L"Full sensors with PawnIO", 0, 0, b, 3, G.driverMode == 2);
    int h = imax(ha, hb);
    int bx = L.left + w + gap + S(18), stY = y + h + S(8);   // status line above the button; both cards' buttons share one row
    int stW = L.left + 2 * w + gap - S(18) - (bx + S(16));
    bool running = G.setupProc != 0, on = G.driverMode == 2 && G.os.pawnio && G.full.state == FS_ON;
    wchar_t sm[320]; COLORREF dot = C_MUTED; sm[0] = 0;
    if (on) { WB t(sm, 320); t.s(L"Full sensor mode is on and reading your hardware."); dot = C_GOOD; }
    else if (G.setupMsg[0]) { WB t(sm, 320); t.s(G.setupMsg); dot = G.setupMsgKind == 2 ? C_GOOD : G.setupMsgKind == 1 ? C_SIGNAL : C_WARN; }
    else if (G.driverMode == 2 && G.os.pawnio) { WB t(sm, 320); t.s(L"PawnIO is installed, but full sensor mode isn't reading yet: ").s(drv_long()); dot = C_WARN; }
    else { WB t(sm, 320); t.s(G.os.pawnio ? L"PawnIO is already installed on this PC." : L"PawnIO isn't installed yet. Windows will ask you to approve it once."); }
    int stH = imax(S(44), text_h_wrap(sm, stW, F_SMALL) + S(4)), btnY = stY + stH + S(2);   // the status grows with its words, the buttons move down with it
    circle(bx + S(4), stY + S(10), S(4), dot, dot, 1);
    text(sm, R(bx + S(16), stY + S(1), bx + S(16) + stW, stY + stH), F_SMALL, C_INK, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
    button(L.left + S(18), btnY, L"Driver-free mode", H_MODE_FREE, 0, G.driverMode != 1, G.driverMode != 1);
    button(bx, btnY, L"Full sensor mode", H_ENABLE_FULL, 0, !on, !on && !running);
    int cardH = btnY + S(34) + S(18) - y;
    for (int k = 0; k < 2; k++) {
        RECT r = R(L.left + k * (w + gap), y, L.left + k * (w + gap) + w, y + cardH);
        bool cur = G.driverMode == k + 1;
        HGDIOBJ ob = SelectObject(U.dc, GetStockObject(NULL_BRUSH)), op = SelectObject(U.dc, GetStockObject(DC_PEN));
        SetDCPenColor(U.dc, cur ? C_SIGNAL : C_LINE);
        RoundRect(U.dc, r.left, r.top, r.right, r.bottom, S(12), S(12));
        if (cur) RoundRect(U.dc, r.left + 1, r.top + 1, r.right - 1, r.bottom - 1, S(10), S(10));
        SelectObject(U.dc, ob); SelectObject(U.dc, op);
    }
    L.y = y + cardH + S(18);
    int top; card_begin(L, L"What is PawnIO?", top);
    L.left += S(14); L.right -= S(14);
    para(L, L"PawnIO is a free, open-source Windows kernel driver made by the developer namazso. Instead of giving apps raw access to hardware, "
            L"it runs small signed modules that each do one job, such as reading a CPU register or talking to a fan-control chip. "
            L"Monitoring tools like LibreHardwareMonitor, FanControl and OpenRGB use it.", C_INK);
    para(L, L"OSOVR runs the official signed installer that comes with it, after checking its signature. You can uninstall it whenever you like from Windows' installed apps, and this app works without it.", C_INK);
    L.left -= S(14); L.right += S(14);
    card_end(L, top);
    if (G.driverMode) { button(L.left, L.y, L"Back", H_CLOSE_CHOOSER, 0, false, true); L.y += S(48); }
}

// ======================================================================= frame: header, side list, status, content
static int hdr_h()  { return 0; }   // no header bar: the name, the search and the profile moved into the sidebar
static int foot_h() { return S(56); }
static const int kPageIcon[NT] = { 9, 10, 11, 12, 12, 13, 14, 15, 16, 17, 19, 18, 20, 9, 13, 4, 22, 5, 23, 0, 3, 29, 30 };   // ... Battery, Laptop, Taskbar overlay
static int nav_w() { return G.W < S(1000) ? S(74) : S(232); }   // the sidebar; under 1000 px it folds to a rail of icons
static int view_h() { return G.H - hdr_h() - foot_h(); }

static void pane(const RECT& r) { ambient_paint(r); fill_alpha(r, C_CARD, 128); }   // an edge-to-edge glass strip

static bool wcontains_ci(const wchar_t* hay, const wchar_t* needle) {
    auto lo = [](wchar_t c) { return (wchar_t)((c >= 'A' && c <= 'Z') ? c + 32 : c); };
    for (int i = 0; hay[i]; i++) { int j = 0; while (needle[j] && hay[i + j] && lo(hay[i + j]) == lo(needle[j])) j++; if (!needle[j]) return true; }
    return false;
}
// Words that also find a page in the header search (the page and tab names always do).
static const wchar_t* const kNavKeys[NT] = {
    L"cpu processor core cores threads clock speed boost intel amd ryzen model",
    L"cache l1 l2 l3 cpu",
    L"motherboard mainboard board bios chipset model",
    L"ram memory usage free speed ddr",
    L"ram dimm sticks slots spd xmp expo ddr timings modules",
    L"gpu graphics video card nvidia radeon geforce vram",
    L"disk drive ssd hdd nvme smart health space",
    L"network wifi wi-fi ethernet ip lan internet adapter speed ping",
    L"windows os version build system install",
    L"home health score problems crash crashes blue screen stability drivers updates security slow",
    L"sensors all readings filter voltage fan power temperature",
    L"graph chart temp temperature temperatures history heat thermal csv",
    L"fan fans cooling curve rpm speed noise quiet",
    L"cpu processor tune tuning power limit boost overclock undervolt game performance timer pinning",
    L"gpu graphics tune tuning overclock undervolt voltage offset power limit fan nvidia amd",
    L"remote monitor phone dashboard qr pair pairing pin tailscale share",
    L"overlay in-game game fps hud counters",
    L"settings reset defaults update interval startup alerts notifications discord ntfy profile minimize tray",
    L"battery watts charge power draw time left capacity wear cycles handheld",
    L"laptop g-mode gmode turbo thermal profile cooling quiet performance desk mode charge limit 80 conservation dell alienware asus rog lenovo legion msi hp auto game",
    L"taskbar overlay stats tiles clock cpu gpu temperature graph",
    L"game streaming stream play remote desktop control controller gamepad xbox chat sound",
    L"tests test stress benchmark bench stability stable undervolt overclock silicon lottery binning golden core before after report",
};
static int next_page(int cur, int dir) {   // Ctrl+Tab follows the sidebar's order and skips pages that aren't shown
    int order[NT], n = 0;
    for (int g = 0; g < 7; g++) for (int i = 0; i < kGroups[g].n; i++) { int pg = kGroups[g].page[i]; if (!lap_page_hidden(pg)) order[n++] = pg; }
    int at = 0; for (int i = 0; i < n; i++) if (order[i] == cur) at = i;
    return order[(at + (dir < 0 ? n - 1 : 1)) % n];
}
static bool search_hit(int pg) { if (lap_page_hidden(pg)) return false; return wcontains_ci(kNavName[pg], G.q) || wcontains_ci(kGroups[group_of(pg)].name, G.q) || wcontains_ci(kNavKeys[pg], G.q); }
static void search_go(int pg) { G.navShut = 0; G.railFly = 0; G.tab = pg; G.groupLast[group_of(pg)] = pg; G.qN = 0; G.q[0] = 0; G.qFocus = false; G.fanPt = -1; G.scroll[pg] = 0; sample(0, !G.minimized); }

// ======================================================================= the sidebar
// Header (the orb with the name over it, and the search), the menu (seven sections; the open one lists its pages), and the footer
// (profile selector, version, Account). Under 1000 px of window width it folds to a narrow rail of icons.
static Orb gOrb, gRailOrb; static int gOrbKey[2];
static bool rail_mode() { return G.W < S(1000); }   // below 1000 px the sidebar folds to a rail, so the page always keeps about 700 px
static int sb_orb_h() { return rail_mode() ? S(72) : S(168); }
static const int NAV_PITCH = 39, SUB_PITCH = 26;
static int sb_n(int g) { int n = 0; for (int i = 0; i < kGroups[g].n; i++) { int pg = kGroups[g].page[i]; if (!lap_page_hidden(pg)) n++; } return n; }   // pages listed under a section
static bool sb_open(int g) { return sb_n(g) > 1 && g == group_of(G.tab) && G.navShut != g + 1; }
static int sb_menu_top() { return S(214); }
static int sb_menu_bottom() { return G.H - foot_h() - S(34) - S(12); }
static int sb_menu_h() {   // the menu's own height, with the open section's pages
    int h = S(12);
    for (int g = 0; g < 7; g++) { h += S(NAV_PITCH); if (sb_open(g)) h += sb_n(g) * S(SUB_PITCH) + S(14) - S(1); }
    return h;
}
static void sb_clamp() { int over = sb_menu_h() - (sb_menu_bottom() - sb_menu_top()); G.sbScroll = iclamp(G.sbScroll, 0, over > 0 ? over : 0); }

// The orb bitmaps are rebuilt only when the window's size or scale changes.
static Orb& orb_get() {
    bool rail = rail_mode(); Orb& o = rail ? gRailOrb : gOrb; int w = nav_w(), h = sb_orb_h(), key = w * 7919 + h * 31 + S(1000);
    if (!o.ready || gOrbKey[rail] != key) {
        if (o.ready) orb_free(o);
        if (rail) orb_init(o, w, h, S(20), S(2), false); else { orb_init(o, w, h, S(54), S(8), true); orb_build_word(o, L"OSOVR", F_BRAND, S(5), (int)(-1.5 * U.scale)); }
        gOrbKey[rail] = key;
    }
    return o;
}
static double orb_clock() { return G.animOn ? (double)(GetTickCount64() - G.animT0) / 1000.0 : 0.0; }
static void orb_blit(HDC dc, Orb& o) {
    BLENDFUNCTION bf; bf.BlendOp = AC_SRC_OVER; bf.BlendFlags = 0; bf.SourceConstantAlpha = 255; bf.AlphaFormat = AC_SRC_ALPHA;
    AlphaBlend(dc, 0, 0, o.w, o.h, o.dc, 0, 0, o.w, o.h, bf);
}
// Between full paints the orb alone is redrawn (60 per second): put back what was behind it, blend the new frame, copy that strip to the window.
static void orb_tick() {
    if (!G.orbBgDC || !G.memDC || G.hidden) return;
    Orb& o = orb_get(); if (!o.ready || G.orbBgW != o.w || G.orbBgH != o.h) return;
    BitBlt(G.memDC, 0, 0, o.w, o.h, G.orbBgDC, 0, 0, SRCCOPY);
    orb_render(o, orb_clock(), !G.animOn); orb_blit(G.memDC, o);
    HDC wd = GetDC(G.hwnd); BitBlt(wd, 0, 0, o.w, o.h, G.memDC, 0, 0, SRCCOPY); ReleaseDC(G.hwnd, wd);
}
static void orb_set_timer() {   // 60 per second only while the window is in front and animations are on; otherwise nothing runs
    bool want = G.animOn && !G.hidden && GetForegroundWindow() == G.hwnd;
    if (want != G.orbTimer) { G.orbTimer = want; if (want) SetTimer(G.hwnd, 5, 16, 0); else KillTimer(G.hwnd, 5); }
}

// Search: an icon, the label or what was typed, a hint, and a 1 px line under it (2 px and brighter while typing).
static void sb_search_field(int x, int y, int w) {
    bool f = G.qFocus, hv = hovered(H_SEARCH, 0);
    COLORREF ic = f || hv ? C_INK : C_MUTED, hint = RGB(154, 154, 158);
    draw_icon(6, x, y + S(3), S(18), ic);
    RECT tr = R(x + S(28), y, x + w - S(56), y + S(24));
    if (G.qN) text(G.q, tr, F_BODY, C_INK); else text(L"Search", tr, F_BODY, C_MUTED);
    if (f && ((GetTickCount64() / 530) & 1) == 0) { int cx = x + S(28) + (G.qN ? text_w(G.q, F_BODY) : 0) + 1; fill(R(cx, y + S(4), cx + 1, y + S(21)), C_INK); }
    text(f ? L"Esc" : L"Ctrl F", R(x + w - S(56), y, x + w, y + S(24)), F_SMALL, hint, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    if (f) fill_alpha(R(x, y + S(28), x + w, y + S(30)), C_INK, 230); else fill_alpha(R(x, y + S(28), x + w, y + S(29)), RGB(255, 255, 255), hv ? 150 : 90);
    add_hit(R(x - S(2), y, x + w + S(2), y + S(30)), H_SEARCH, 0, true, false);
}

static void paint_sidebar() {
    bool rail = rail_mode(); int W0 = nav_w(), top = G.H - foot_h();
    RECT sr = R(0, 0, W0, G.H);
    ambient_paint(sr); fill_alpha(sr, C_DESK, 150);   // the page's frosted look, a little darker and more opaque
    vline(W0 - 1, 0, G.H, C_LINE);
    // the orb: remember what is behind it (for the 60 fps strip updates), then blend it on
    Orb& o = orb_get();
    if (o.ready) {
        if (!G.orbBgDC || G.orbBgW != o.w || G.orbBgH != o.h) {
            if (G.orbBgDC) { SelectObject(G.orbBgDC, G.orbBgOld); DeleteObject(G.orbBgBmp); DeleteDC(G.orbBgDC); }
            G.orbBgDC = CreateCompatibleDC(U.dc); G.orbBgBmp = CreateCompatibleBitmap(U.dc, o.w, o.h); G.orbBgOld = SelectObject(G.orbBgDC, G.orbBgBmp); G.orbBgW = o.w; G.orbBgH = o.h;
        }
        BitBlt(G.orbBgDC, 0, 0, o.w, o.h, U.dc, 0, 0, SRCCOPY);
        orb_render(o, orb_clock(), !G.animOn); orb_blit(U.dc, o);
    }
    COLORREF faint = RGB(154, 154, 158);
    if (rail) {
        int p = S(5), ix = (W0 - S(20)) / 2;
        { bool hv = hovered(H_SEARCH, 0); draw_icon(6, ix, S(90), S(20), hv || G.qFocus ? C_INK : C_MUTED); add_hit(R(p + S(8), S(82), W0 - p - S(8), S(118)), H_SEARCH, 0, true); }
        for (int g = 0; g < 7; g++) {
            int yy = S(140) + g * S(46); bool on = g == group_of(G.tab), hv = hovered(H_GROUP, g);
            RECT br = R(p + S(8), yy - S(8), W0 - p - S(8), yy + S(28));
            if (on || hv) fill_alpha_round(br, S(8), RGB(255, 255, 255), 22);
            if (on) {   // selected: a 1 px teal line along the bottom whose ends curve up 3 px, with a soft glow above it
                fill_alpha(R(br.left + S(3), br.bottom - S(5), br.right - S(3), br.bottom - S(1)), C_GOOD, 40);
                fill(R(br.left + S(3), br.bottom - imax(1, S(1)), br.right - S(3), br.bottom), RGB(120, 236, 210));
                fill(R(br.left, br.bottom - S(3), br.left + imax(1, S(1)), br.bottom - imax(1, S(1))), RGB(120, 236, 210)); fill(R(br.right - imax(1, S(1)), br.bottom - S(3), br.right, br.bottom - imax(1, S(1))), RGB(120, 236, 210)); }
            draw_icon(kGroups[g].icon, ix, yy, S(20), on || hv ? C_INK : C_MUTED);
            add_hit(br, H_GROUP, g, true);
        }
        draw_icon(26, ix, top - S(30), S(20), hovered(H_PROF, 0) || G.profOpen ? C_INK : C_MUTED); add_hit(R(p + S(8), top - S(38), W0 - p - S(8), top - S(4)), H_PROF, 0, true);
        fill_alpha(R(S(10), top, W0 - S(10), top + 1), RGB(255, 255, 255), 90);
        return;
    }
    sb_search_field(S(14), S(172), W0 - S(28));
    // ---- the menu, clipped between the header and the footer, scrolling when it doesn't fit
    int mt = sb_menu_top(), mb = sb_menu_bottom(); sb_clamp();
    int save = SaveDC(U.dc); IntersectClipRect(U.dc, 0, mt, W0 - 1, mb);
    int y = mt + S(12) - G.sbScroll; bool cut = sb_menu_h() > mb - mt;
    auto visible = [&](int a, int b) { return b > mt && a < mb; };
    for (int g = 0; g < 7; g++) {
        bool on = g == group_of(G.tab), hv = hovered(H_GROUP, g), open = sb_open(g);
        COLORREF fg = on || hv ? C_INK : C_MUTED;
        RECT br = R(S(12), y - S(8), W0 - S(12), y + S(28));
        if (on) fill_alpha_round(br, S(9), RGB(255, 255, 255), 14);
        if (hv) fill_alpha_round(br, S(9), RGB(255, 255, 255), 22);
        draw_icon(kGroups[g].icon, S(25), y, S(20), fg);
        bool chev = sb_n(g) > 1;
        text(kGroups[g].name, R(S(56), y - S(1), W0 - S(44), y + S(23)), on ? F_BODYB : F_BODY, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        if (chev) draw_icon(open ? 25 : 21, W0 - S(40), y + S(2), S(16), on ? C_INK : C_MUTED);   // open: the arrow points up
        if (visible(br.top, br.bottom)) add_hit(R(br.left, imax(br.top, mt), br.right, imin(br.bottom, mb)), H_GROUP, g, true);
        y += S(NAV_PITCH);
        if (!open) continue;
        y -= S(1); int ty = y - S(6), lastC = y;
        for (int i = 0; i < kGroups[g].n; i++) {
            int pg = kGroups[g].page[i]; if (lap_page_hidden(pg)) continue;
            bool sel = pg == G.tab, shv = !sel && hovered(H_TAB, pg);
            RECT sr2 = R(S(46), y - S(3), W0 - S(12), y + S(25)); int cy = y + S(11); lastC = cy;
            COLORREF c2 = sel || shv ? C_INK : C_MUTED;
            if (sel) { fill_alpha_round(sr2, S(8), C_TABSEL, 255); fill(R(S(46), y + S(4), S(46) + S(3), y + S(18)), C_GOOD); }   // the app's selected grey, with the teal marker
            else if (shv) fill_alpha_round(sr2, S(8), RGB(255, 255, 255), 22);
            fill_alpha(R(S(34), cy, S(44), cy + 1), RGB(255, 255, 255), 60);
            draw_icon(kPageIcon[pg], S(58), y + S(1), S(16), c2);
            text(kNavName[pg], R(S(84), y - S(1), W0 - S(36), y + S(23)), sel ? F_BODYB : F_BODY, c2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (visible(sr2.top, sr2.bottom)) add_hit(R(sr2.left, imax(sr2.top, mt), sr2.right, imin(sr2.bottom, mb)), H_TAB, pg, true);
            y += S(SUB_PITCH);
        }
        fill_alpha(R(S(34), ty, S(35), lastC + 1), RGB(255, 255, 255), 60);   // the tree line down the left
        y += S(14);
    }
    RestoreDC(U.dc, save);
    if (cut) {   // a thin scroll bar, and a fade at the cut edges
        int over = sb_menu_h() - (mb - mt), avail = mb - mt, th = imax(S(30), avail * avail / sb_menu_h()), tyy = mt + (avail - th) * G.sbScroll / imax(1, over);
        fill_alpha_round(R(W0 - S(6), tyy, W0 - S(4), tyy + th), S(1), RGB(255, 255, 255), 70);
        // a 28 px fade at each cut edge, solid at the edge, so a half-hidden row never shows as a sliver
        const int FN = 14; int fh = S(28);
        for (int k = 0; k < FN; k++) {
            int y0 = fh * k / FN, y1 = fh * (k + 1) / FN, al = imin(255, 255 * (FN - k) / (FN - 3));
            if (G.sbScroll < over) fill_alpha(R(0, mb - y1, W0 - S(8), mb - y0), RGB(21, 21, 24), al);
            if (G.sbScroll > 0) fill_alpha(R(0, mt + y0, W0 - S(8), mt + y1), RGB(21, 21, 24), al);
        }
    }
    // ---- footer: the profile selector (a tuning profile, so a bookmark), then the version
    {
        wchar_t pl[32]; WB pw(pl, 32); pw.s(L"Profile: "); if (G.profSel >= 0 && G.sprof[G.profSel].used) pw.u(prof_num(G.profSel)); else pw.s(L"Default");
        int py = top - S(34); bool phv = hovered(H_PROF, 0);
        draw_icon(26, S(14), py + S(7), S(18), phv || G.profOpen ? C_INK : C_MUTED);
        text(pl, R(S(42), py, W0 - S(40), top - S(4)), F_BODY, C_INK, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        draw_icon(G.profOpen ? 25 : 21, W0 - S(34), py + S(8), S(16), C_MUTED);
        add_hit(R(S(8), py, W0 - S(8), top - S(2)), H_PROF, 0, true);
        fill_alpha(R(S(16), top, W0 - S(16), top + (G.profOpen ? 2 : 1)), G.profOpen ? C_INK : RGB(255, 255, 255), G.profOpen ? 230 : 90);
        text(APP_VERSION_V, R(S(20), top, S(100), G.H), F_SMALL, faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
}

// The pieces that float over the page: search results, the profile list, the Account card, and in the rail the flyout of pages and the name tooltip.
static void paint_sidebar_popups() {
    bool rail = rail_mode(); int W0 = nav_w(), top = G.H - foot_h();
    if (rail && G.qFocus) { RECT pr = R(W0 + S(6), S(76), W0 + S(6) + S(300), S(122)); glass(pr, S(10)); fill_alpha_round(pr, S(10), C_DESK, 205); rrect_edge(pr, S(10), C_EDGE); sb_search_field(pr.left + S(14), pr.top + S(10), pr.right - pr.left - S(28)); }
    if (G.qFocus && G.qN) {   // results under the field
        int hits[NT], n = 0; for (int pg = 0; pg < NT; pg++) if (search_hit(pg)) hits[n++] = pg;
        int rh = S(36), pw = rail ? S(300) : imax(W0 - S(20), S(300)), ph = (n ? n : 1) * rh + S(8), px = rail ? W0 + S(6) : S(10), py = rail ? S(128) : S(206);
        RECT pr = R(px, py, px + pw, py + ph);
        glass(pr, S(10)); fill_alpha_round(pr, S(10), C_DESK, 215); rrect_edge(pr, S(10), C_EDGE);
        if (!n) text(L"No page matches", R(pr.left + S(16), pr.top + S(4), pr.right, pr.top + S(4) + rh), F_BODY, C_MUTED);
        for (int i = 0; i < n; i++) {
            RECT rr = R(pr.left + S(4), pr.top + S(4) + i * rh, pr.right - S(4), pr.top + S(4) + (i + 1) * rh);
            if (hovered(H_SEARCHGO, hits[i])) fill_alpha(rr, RGB(255, 255, 255), 24);
            draw_icon(kPageIcon[hits[i]], rr.left + S(10), rr.top + (rh - S(16)) / 2, S(16), C_ORANGE);
            text(kNavName[hits[i]], R(rr.left + S(36), rr.top, rr.right - S(6), rr.bottom), F_BODY, C_INK);
            text(kGroups[group_of(hits[i])].name, R(rr.left + S(36), rr.top, rr.right - S(12), rr.bottom), F_SMALL, C_MUTED, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            add_hit(rr, H_SEARCHGO, hits[i], true);
        }
    }
    if (G.profOpen) {   // the saved setups, listed above the selector (beside it in the rail)
        int rh = S(46), used = 0; for (int p = 0; p < SPROF_N; p++) if (G.sprof[p].used) used++;
        int rows = (used ? used : 1) + 2, pw2 = rail ? S(330) : W0 - S(16), ph = rows * rh + S(8);
        int px = rail ? W0 + S(6) : S(8), pb = rail ? top - S(4) : top - S(34) - S(6);
        RECT pr = R(px, pb - ph, px + pw2, pb);
        glass(pr, S(10)); fill_alpha_round(pr, S(10), C_DESK, 215); rrect_edge(pr, S(10), C_EDGE);
        int ry = pr.top + S(4);
        auto row = [&](int arg, const wchar_t* name, const wchar_t* sub, bool on, bool en, int ic) {
            RECT rr = R(pr.left + S(4), ry, pr.right - S(4), ry + rh); ry += rh;
            bool hv = en && hovered(H_PROFPICK, arg);
            if (hv) fill_alpha(rr, RGB(255, 255, 255), 24);
            COLORREF fg = en ? C_INK : C_MUTED;
            if (ic >= 0) draw_icon(ic, rr.left + S(12), rr.top + (rh - S(16)) / 2, S(16), on ? C_GOOD : C_ORANGE);
            int tx = rr.left + S(40);
            if (sub && sub[0]) {
                text(name, R(tx, rr.top + S(5), rr.right - S(10), rr.top + S(25)), on ? F_BODYB : F_BODY, on ? C_GOOD : fg, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                text(sub, R(tx, rr.top + S(24), rr.right - S(10), rr.bottom - S(3)), F_SMALL, C_MUTED, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            } else text(name, R(tx, rr.top, rr.right - S(10), rr.bottom), on ? F_BODYB : F_BODY, on ? C_GOOD : fg, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            add_hit(rr, H_PROFPICK, arg, en);
        };
        if (!used) { RECT rr = R(pr.left + S(4), ry, pr.right - S(4), ry + rh); ry += rh; text(L"No saved profiles yet", R(rr.left + S(16), rr.top, rr.right, rr.bottom), F_BODY, C_MUTED, DT_VCENTER | DT_SINGLELINE); }
        for (int p = 0; p < SPROF_N; p++) if (G.sprof[p].used) {
            wchar_t nm[24], sm[200]; WB nw(nm, 24); nw.s(L"Profile ").u(prof_num(p)); sprof_summary(sm, 200, G.sprof[p]);
            row(p, nm, sm, p == G.profSel, true, 17);
        }
        hline(pr.left + S(10), pr.right - S(10), ry + S(1), C_LINE);
        row(-1, L"Save current setup", 0, false, used < SPROF_N, 8);
        row(-2, L"Manage profiles\x2026", 0, false, true, 5);
    }
    if (rail && G.railFly > 0 && G.railFly <= 7) {   // the section's pages, beside its icon
        int g = G.railFly - 1, rh = S(36), n = sb_n(g), yy = S(140) + g * S(46) - S(8);
        RECT pr = R(W0 + S(6), yy, W0 + S(6) + S(230), yy + n * rh + S(8));
        glass(pr, S(10)); fill_alpha_round(pr, S(10), C_DESK, 215); rrect_edge(pr, S(10), C_EDGE);
        int k = 0;
        for (int i = 0; i < kGroups[g].n; i++) {
            int pg = kGroups[g].page[i]; if (lap_page_hidden(pg)) continue;
            RECT rr = R(pr.left + S(4), pr.top + S(4) + k * rh, pr.right - S(4), pr.top + S(4) + (k + 1) * rh); k++;
            bool sel = pg == G.tab;
            if (sel) { fill_alpha_round(rr, S(8), C_TABSEL, 255); fill(R(rr.left, rr.top + S(9), rr.left + S(3), rr.bottom - S(9)), C_GOOD); }
            else if (hovered(H_TAB, pg)) fill_alpha_round(rr, S(8), RGB(255, 255, 255), 22);
            COLORREF c2 = sel || hovered(H_TAB, pg) ? C_INK : C_MUTED;
            draw_icon(kPageIcon[pg], rr.left + S(14), rr.top + (rh - S(16)) / 2, S(16), c2);
            text(kNavName[pg], R(rr.left + S(40), rr.top, rr.right - S(30), rr.bottom), sel ? F_BODYB : F_BODY, c2, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            add_hit(rr, H_TAB, pg, true);
        }
    } else if (rail) {   // tooltip: the name of the icon under the pointer
        const wchar_t* nm = 0; int yc = 0;
        for (int g = 0; g < 7; g++) if (hovered(H_GROUP, g)) { nm = kGroups[g].name; yc = S(140) + g * S(46) + S(10); }
        if (hovered(H_SEARCH, 0) && !G.qFocus) { nm = L"Search  (Ctrl F)"; yc = S(100); }
        if (hovered(H_PROF, 0) && !G.profOpen) { nm = L"Profile"; yc = top - S(20); }
        if (nm) { int tw = text_w(nm, F_SMALL) + S(24); RECT tr = R(W0 + S(6), yc - S(15), W0 + S(6) + tw, yc + S(15)); glass(tr, S(8)); fill_alpha_round(tr, S(8), C_DESK, 215); rrect_edge(tr, S(8), C_EDGE); text(nm, tr, F_SMALL, C_INK, DT_CENTER | DT_VCENTER | DT_SINGLELINE); }
    }
}

static void paint_status() {
    int sh = foot_h(), top = G.H - sh;
    int x0 = nav_w(); pane(R(x0, top, G.W, G.H));
    hline(x0, G.W, top, C_LINE);
    int x = x0 + S(32), cy = top + sh / 2;
    auto sep = [&](int& xx) { xx += S(12); vline(xx, top + S(10), G.H - S(10), C_LINE); xx += S(12); };
    const wchar_t* drv = G.driverMode == 2 ? (G.full.state == FS_ON ? L"Full mode, reading through PawnIO" : G.full.state == FS_NO_ADMIN ? L"Full mode, needs administrator"
                                              : G.os.pawnio ? L"Full mode, PawnIO not reading" : L"Full mode, PawnIO not installed")
                       : G.driverMode == 1 ? L"Driver free mode" : L"Mode not chosen yet";
    COLORREF dc = G.driverMode == 2 ? C_GOOD : G.driverMode == 1 ? C_WARN : C_MUTED;   // full mode teal, driver free mode orange
    // In a narrow window the bar gives up its wording (a working full mode says just "Full mode") so nothing runs off the right edge.
    auto barEnd = [&](const wchar_t* d) {
        int e = x + S(14) + text_w(d, F_SMALL) + S(10);
        if (G.driverMode) e += text_w(L"Change mode", F_SMALLB) + S(21) + S(22);
        e += S(24) + (G.os.elevated ? text_w(L"Administrator", F_SMALL) : text_w(L"Restart as administrator", F_SMALLB) + S(22)) + S(24);
        return e;
    };
    // Export report keeps its place at the right: the wording gives way first (a long mode name becomes just "Full mode", then "Update every" goes), and only a very narrow window drops the button
    int ew = text_w(L"Export report", F_SMALLB) + S(22) + S(21);
    int room = G.W - S(32) - ew - S(24);
    if (barEnd(drv) > room) {
        if (G.driverMode == 2) drv = G.full.state == FS_ON ? L"Full mode" : G.full.state == FS_NO_ADMIN ? L"Full mode, no admin" : G.os.pawnio ? L"Full mode, not reading" : L"Full mode, no PawnIO";
    }
    bool showExport = barEnd(drv) <= room;
    circle(x + S(4), cy, S(4), dc, dc, 1);
    x += S(14); text(drv, R(x, top, x + text_w(drv, F_SMALL) + 4, G.H), F_SMALL, C_INK); x += text_w(drv, F_SMALL) + S(10);
    if (G.driverMode) x += button(x, cy - S(14), L"Change mode", H_CHANGE_MODE, 0, false, true, true, 7);
    sep(x);
    if (G.os.elevated) { text(L"Administrator", R(x, top, x + S(120), G.H), F_SMALL, C_INK); x += text_w(L"Administrator", F_SMALL); }
    else { x += button(x, cy - S(13), L"Restart as administrator", H_ELEVATE, 0, false, true, true); }
    if (showExport) { button(G.W - S(32) - ew, cy - S(14), L"Export report", H_EXPORT, 0, false, true, true, 8); }
}


static void offer_banner(Layout& L) {   // first run starts driver-free; this says what full mode adds, once, and can be dismissed for good
    if (!G.offerFull || G.driverMode != 1) return;
    int w = (L.right - L.left) - S(24) - S(3);
    const wchar_t* body = L"OSOVR is reading your PC without any driver, so the processor's temperature and power are blank. Full mode adds them, plus motherboard sensors and fan speeds, using PawnIO, a small signed driver. One click installs it (Windows asks you to approve it once), and you can switch back any time.";
    int hB = text_h_wrap(body, w, F_BODY), h = S(12) + S(26) + hB + S(54);
    RECT r = R(L.left, L.y, L.right, L.y + h);
    fill_alpha(r, C_SIGNAL, 28); fill(R(r.left, r.top, r.left + S(3), r.bottom), C_SIGNAL);
    int x = r.left + S(15), y = r.top + S(10);
    text(L"Want more sensors?", R(x, y, r.right - S(10), y + S(26)), F_BODYB, C_INK); y += S(28);
    draw_wrap(body, x, y, w, F_BODY, C_INK); y += hB + S(8);
    x += button(x, y, L"Turn on full mode", H_ENABLE_FULL, 0, true, !G.setupProc) + S(8);
    x += button(x, y, L"What does it install?", H_CHANGE_MODE, 0, false, true) + S(8);
    button(x, y, L"Not now", H_OFFER_NO, 0, false, true);
    L.y += h + S(12);
}
static void guard_banner(Layout& L) {
    GuardState& g = G.gd; if (!g.banner) return;
    COLORREF c = g.banner == 1 ? C_WARN : C_MUTED;
    int w = (L.right - L.left) - S(24) - S(3);
    const wchar_t* title = g.banner == 1 ? L"Safe stock mode is on" : L"Windows logged a hardware fault";
    int hR = text_h_wrap(g.reason, w, F_BODY), hE = g.extra[0] ? text_h_wrap(g.extra, w, F_SMALL) + S(6) : 0;
    int h = S(12) + S(26) + hR + hE + S(46);
    RECT r = R(L.left, L.y, L.right, L.y + h);
    fill_alpha(r, c, 34); fill(R(r.left, r.top, r.left + S(3), r.bottom), c);
    int x = r.left + S(15), y = r.top + S(10);
    text(title, R(x, y, r.right - S(10), y + S(26)), F_BODYB, c); y += S(28);
    draw_wrap(g.reason, x, y, w, F_BODY, C_INK); y += hR + S(4);
    if (g.extra[0]) { draw_wrap(g.extra, x, y, w, F_SMALL, C_MUTED); y += hE; }
    button(x, y + S(2), g.banner == 1 ? L"Leave Safe stock mode" : L"Dismiss", H_SAFE_LEAVE, 0, g.banner == 1, true);
    L.y += h + S(12);
}
// The 15-second Safe Preview card, floating above the status bar, or the note that follows a revert.
static void paint_guard_overlay() {
    PreviewState& p = G.pv;
    bool note = !p.t.on && p.note[0] && GetTickCount64() < p.noteUntil;
    if (!p.t.on && !note) { if (p.note[0] && !note) p.note[0] = 0; return; }
    int cw = imin(G.W - nav_w() - S(64), S(760)), ch = p.t.on ? S(92) : imax(S(44), text_h_wrap(p.note, cw - S(32), F_BODY) + S(24));   // a note is as tall as its text
    int x = nav_w() + (G.W - nav_w() - cw) / 2, y = G.H - foot_h() - ch - S(16);
    RECT r = R(x, y, x + cw, y + ch);
    glass(r, S(10)); fill_alpha_round(r, S(10), C_DESK, 225); rrect_edge(r, S(10), p.t.on ? C_SIGNAL : C_EDGE);
    if (!p.t.on) { int th = text_h_wrap(p.note, cw - S(32), F_BODY); draw_wrap(p.note, r.left + S(16), r.top + (ch - th) / 2, cw - S(32), F_BODY, C_INK); return; }
    wchar_t b[260]; WB w(b, 260); w.s(L"Keep changes to ").s(p.what).c('?');
    text(b, R(r.left + S(16), r.top + S(8), r.right - S(290), r.top + S(34)), F_BODYB, C_INK);
    { wchar_t t[200]; WB u(t, 200); u.s(L"Reverting in ").u((u64)(p.t.left + 0.99)).s(L" s unless you keep them. If the screen freezes, it reverts by itself.");
      text(t, R(r.left + S(16), r.top + S(34), r.right - S(290), r.top + S(58)), F_SMALL, C_MUTED); }
    RECT tr = R(r.left + S(16), r.bottom - S(18), r.right - S(290), r.bottom - S(10));
    rrect(tr, S(4), C_WELL, C_WELLLINE);
    double fr = p.t.left / GUARD_PREVIEW_SECS; fr = fr < 0 ? 0 : fr > 1 ? 1 : fr;
    if (fr > 0.02) rrect(R(tr.left, tr.top, tr.left + (int)((tr.right - tr.left) * fr), tr.bottom), S(4), C_SIGNAL, C_SIGNAL);
    int bx = r.right - S(276);
    bx += button(bx, r.top + S(24), L"Keep changes", H_PV_KEEP, 0, true, true) + S(8);
    button(bx, r.top + S(24), L"Revert now", H_PV_REVERT, 0, false, true);
}

static void paint_content() {
    int rw = nav_w();
    RECT cr = R(rw, hdr_h(), G.W, G.H - foot_h());
    int save = SaveDC(U.dc);
    IntersectClipRect(U.dc, cr.left, cr.top, cr.right, cr.bottom);
    U.clipTop = cr.top; U.clipBottom = cr.bottom;
    U.cardN = 0; U.cardDepth = 0;
    Layout L; L.left = cr.left + S(32); L.right = cr.right - S(32); L.y = cr.top + S(28) - G.scroll[G.tab];
    int startY = L.y;
    if (G.driverMode == 0 || G.showChooser) tab_chooser(L);
    else { guard_banner(L); offer_banner(L); { switch (G.tab) {
        case T_CPU: tab_cpu(L); break;        case T_CACHES: tab_caches(L); break;
        case T_BOARD: tab_board(L); break;    case T_MEMORY: tab_memory(L); break;
        case T_SPD: tab_spd(L); break;        case T_GPU: tab_gpu(L); break;
        case T_STORAGE: tab_storage(L); break;
        case T_NETWORK: tab_network(L); break;
        case T_HEALTH: tab_health(L); break;
        case T_OS: tab_os(L); break;          case T_SENSORS: tab_sensors(L); break;
        case T_TEMPS: tab_temps(L); break;   case T_FANS: tab_fans(L); break;
        case T_TESTS: tab_tests(L); break;
        case T_CPUTUNE: tab_cpu_tune(L); break;  case T_GPUTUNE: tab_gpu_tune(L); break;
        case T_REMOTE: tab_remote(L); break;      case T_OVERLAY: tab_overlay(L); break;      case T_TASKBAR: tab_taskbar(L); break;
        case T_SETTINGS: tab_settings(L); break;
        case T_BATTERY: tab_battery(L); break;
        case T_LAPTOP: tab_laptop(L); break;
        case T_PLAY: tab_play(L); break;
    } } }
    G.contentH[G.tab] = L.y - startY + S(24);
    int view = cr.bottom - cr.top;
    G.sbMax = 0;
    if (G.contentH[G.tab] > view) {   // the scroll bar: drag the thumb, or click the track to jump there
        int track = view - S(16), th = imax(S(30), track * view / G.contentH[G.tab]);
        int maxS = G.contentH[G.tab] - view, ty = cr.top + S(8) + (int)((double)(track - th) * G.scroll[G.tab] / (maxS ? maxS : 1));
        G.sbTop = cr.top + S(8); G.sbH = track; G.sbThumbH = th; G.sbMax = maxS;
        bool hv = hovered(H_SCROLL, 0) || hovered(H_SCROLL, 1) || G.dragId == H_SCROLL;
        if (hv) rrect(R(cr.right - S(13), G.sbTop, cr.right - S(3), G.sbTop + track), S(4), C_RAISE, C_RAISE);
        int w = hv ? S(8) : S(5);
        COLORREF tc = G.dragId == H_SCROLL ? C_SIGNAL : hv ? RGB(130, 130, 134) : RGB(90, 90, 92);
        rrect(R(cr.right - S(4) - w, ty, cr.right - S(4), ty + th), S(3), tc, tc);
        add_hit(R(cr.right - S(16), G.sbTop, cr.right, G.sbTop + track), H_SCROLL, 1, true, false);
        add_hit(R(cr.right - S(16), ty, cr.right, ty + th), H_SCROLL, 0, true, false);
    }
    RestoreDC(U.dc, save);
    U.clipTop = 0; U.clipBottom = G.H;
}

static void scroll_to_thumb(int y) {   // the thumb's top follows the mouse, less where it was grabbed
    int room = G.sbH - G.sbThumbH; if (room <= 0 || G.sbMax <= 0) return;
    double f = dclamp((double)(y - G.sbGrab - G.sbTop) / room, 0, 1);
    G.scroll[G.tab] = iround(f * G.sbMax);
}
// ---- keyboard focus: Tab and Shift+Tab walk the controls drawn on screen (the page first, then the sidebar and status bar); Space or Enter presses, Esc lets go
static bool g_kbOn; static int g_kbId, g_kbArg;
static bool kb_eligible(const Hit& h) { return h.enabled && h.id != H_SCROLL && h.id != H_OV_DRAG && h.r.bottom - h.r.top > S(8); }
static void kb_ring() {   // drawn after everything else, so it is never covered
    if (!g_kbOn) return;
    for (int i = 0; i < U.hitN; i++) { const Hit& h = U.hit[i]; if (h.id == g_kbId && h.arg == g_kbArg && kb_eligible(h)) {
        RECT r = h.r; r.left -= S(3); r.top -= S(3); r.right += S(3); r.bottom += S(3);
        frame(r, C_SIGNAL); r.left--; r.top--; r.right++; r.bottom++; frame(r, C_SIGNAL_HI); return; } }
}
static void kb_tab(int dir) {
    int cur = -1, n = U.hitN;
    if (g_kbOn) for (int i = 0; i < n; i++) if (U.hit[i].id == g_kbId && U.hit[i].arg == g_kbArg) { cur = i; break; }
    int i = cur;
    for (;;) {
        i += dir;
        if (i < 0 || i >= n) break;
        if (kb_eligible(U.hit[i])) { g_kbOn = true; g_kbId = U.hit[i].id; g_kbArg = U.hit[i].arg; return; }
    }
    // nothing further on this screen: move the page along first, then wrap round
    int maxS = imax(0, G.contentH[G.tab] - view_h());
    if (dir > 0 && G.scroll[G.tab] < maxS) { G.scroll[G.tab] = imin(maxS, G.scroll[G.tab] + view_h() * 8 / 10); g_kbOn = false; g_kbId = -1; }
    else if (dir < 0 && G.scroll[G.tab] > 0) { G.scroll[G.tab] = imax(0, G.scroll[G.tab] - view_h() * 8 / 10); g_kbOn = false; g_kbId = -1; }
    else { G.scroll[G.tab] = 0; g_kbOn = false; }
}
static void clamp_scroll() {
    int view = view_h();
    int maxS = imax(0, G.contentH[G.tab] - view);
    G.scroll[G.tab] = iclamp(G.scroll[G.tab], 0, maxS);
}

static void paint() {
    PAINTSTRUCT ps; HDC dc = BeginPaint(G.hwnd, &ps);
    if (!G.memDC || G.bw != G.W || G.bh != G.H) {
        if (G.memDC) { SelectObject(G.memDC, G.oldBmp); DeleteObject(G.memBmp); DeleteDC(G.memDC); }
        G.memDC = CreateCompatibleDC(dc); G.memBmp = CreateCompatibleBitmap(dc, imax(1, G.W), imax(1, G.H));
        G.oldBmp = SelectObject(G.memDC, G.memBmp); G.bw = G.W; G.bh = G.H; G.orbBgW = 0;   // the picture kept behind the orb is stale now
        ui_alpha_init(dc);
    }
    U.dc = G.memDC;
    ambient_build(dc, G.W, G.H);
    { ULONGLONG now = GetTickCount64(); double dt = G.lastPaint ? (double)(now - G.lastPaint) / 1000.0 : 0.016; G.lastPaint = now;
      if (dt > 0.05) dt = 0.05; if (dt < 0.004) dt = 0.004;
      U.fxK = dt * 16.0 > 0.7 ? 0.7 : dt * 16.0; }   // about a 60 ms glide, whatever the frame rate
    U.mouseX = G.mouseX; U.mouseY = G.mouseY; U.fxBusy = false; U.fxSpin = false;
    ambient_drift(G.animOn ? (double)(GetTickCount64() - G.animT0) / 1000.0 : 0.0);
    clamp_scroll();
    RL.drawn = false;
    for (int pass = 0; pass < 2; pass++) {   // a second pass only when a pane's height changed (tab switch, resize)
        U.hitN = 0; U.cardMiss = false; U.fxStep = pass == 0;
        ambient_paint(R(0, 0, G.W, G.H));
        ambient_grid(R(nav_w(), 0, G.W, G.H - foot_h()));
        paint_content();
        paint_sidebar();
        paint_status();
        paint_sidebar_popups();
        paint_guard_overlay();
        tip_paint(G.W, G.H);
        if (!U.cardMiss) break;
    }
    kb_ring();
    ring_live_check();
    if (!RL.drawn && RL.bg.dc) ring_live_free();   // off the Health tab: give the snapshots back
    // Only the part Windows asked for goes to the screen (the whole window after InvalidateRect(0), less when uncovered piece by piece).
    { RECT u = ps.rcPaint; if (u.right <= u.left || u.bottom <= u.top) u = R(0, 0, G.W, G.H);
      BitBlt(dc, u.left, u.top, u.right - u.left, u.bottom - u.top, G.memDC, u.left, u.top, SRCCOPY); }
    {   // easing at about 60 fps, a lone spinning border at about 30; the score ring at 20, by itself when nothing covers it
      bool anim = G.animOn && !G.hidden && GetForegroundWindow() == G.hwnd;
      int want = U.fxBusy ? 16 : U.fxSpin ? 33 : (anim && RL.drawn && !RL.partial) ? 50 : 0;
      if (G.hidden && !U.fxBusy) want = 0;
      if (want != G.fxTimer) { G.fxTimer = want; if (want) SetTimer(G.hwnd, 4, want, 0); else KillTimer(G.hwnd, 4); }
      int rw = (anim && RL.drawn && RL.partial && !want) ? 50 : 0;
      if (rw != G.ringTimer) { G.ringTimer = rw; if (rw) SetTimer(G.hwnd, 6, rw, 0); else KillTimer(G.hwnd, 6); } }
    EndPaint(G.hwnd, &ps);
}

// ======================================================================= report
static void export_report() {
    wchar_t* buf = (wchar_t*)mem_alloc(65536 * sizeof(wchar_t));
    WB r(buf, 65536);
    SYSTEMTIME st; GetLocalTime(&st);
    auto two = [&](WB& w, u32 v) { if (v < 10) w.c('0'); w.u(v); };
    r.s(APP_NAME).s(L" ").s(APP_VERSION).s(L" report, ").u(st.wYear).c('-'); two(r, st.wMonth); r.c('-'); two(r, st.wDay); r.c(' '); two(r, st.wHour); r.c(':'); two(r, st.wMinute); r.s(L"\r\n\r\n");
    CpuInfo& c = G.cpu;
    r.s(L"[Processor]\r\nName: ").s(c.brand).s(L"\r\nVendor: ").s(c.vendor).s(L"\r\nCodename: ").s(c.codename[0] ? c.codename : L"not in database").s(L"\r\nSocket: ").s(c.socket).s(L"\r\nProcess: ").s(c.process)
     .s(L"\r\nFamily/Model/Stepping: ").hex(c.family, 1).c('/').hex(c.model, 1).c('/').u(c.stepping)
     .s(L"\r\nCores/Threads: ").u((u64)c.cores).c('/').u((u64)c.threads);
    if (c.hybrid) r.s(L" (").u((u64)c.pCores).s(L" P + ").u((u64)c.eCores).s(L" E)");
    r.s(L"\r\nBase clock: ").u(c.baseMHz).s(L" MHz\r\nMax boost: "); if (c.maxMHz) r.u(c.maxMHz).s(L" MHz"); else r.s(L"not reported");
    r.s(L"\r\nInstructions: ").s(c.features).s(L"\r\nCaches:\r\n");
    for (int i = 0; i < c.cacheCount; i++) { CacheInfo& x = c.cache[i]; r.s(L"  L").u((u64)x.level).s(x.type == 2 ? L" data" : x.type == 1 ? L" instruction" : L"").s(L", ").u(x.sizeKB).s(L" KB x ").u((u64)x.count).s(x.coreKind == 1 ? L", performance cores" : x.coreKind == 2 ? L", efficient cores" : L"").s(L"\r\n"); }
    BoardInfo& b = G.board;
    r.s(L"\r\n[Mainboard]\r\nManufacturer: ").s(b.boardMfr).s(L"\r\nModel: ").s(b.boardProduct).s(L"\r\nRevision: ").s(b.boardVersion).s(L"\r\nChipset: ").s(b.chipset)
     .s(L"\r\nBIOS: ").s(b.biosVendor).s(L", ").s(b.biosVersion).s(L", ").s(b.biosDate).s(L"\r\n");
    r.s(L"\r\n[Memory]\r\nInstalled: ").u(b.totalMB).s(L" MB in ").u((u64)b.dimmCount).s(L" of ").u((u64)b.slots).s(L" slots\r\n");
    for (int i = 0; i < b.dimmCount; i++) { Dimm& d = b.dimm[i]; r.s(L"  ").s(d.locator).s(L": ").u(d.sizeMB).s(L" MB ").s(mem_type_name(d.memType)).s(L", ").s(d.manufacturer).c(' ').s(d.part).s(L", rated ").u(d.speed).s(L" MT/s, configured ").u(d.confSpeed).s(L" MT/s\r\n"); }
    r.s(L"\r\n[Graphics]\r\n");
    for (int i = 0; i < G.gpuN; i++) { GpuInfo& g = G.gpu[i]; r.s(g.name).s(L" (").hex(g.vendorId, 4).c(':').hex(g.deviceId, 4).s(L"), ").u(g.vramBytes / 1048576).s(L" MB, driver ").s(g.driverVersion).s(L" ").s(g.driverDate).s(L"\r\n"); }
    r.s(L"\r\n[Storage]\r\n");
    if (G.st.seq == 0) {   // never opened the Storage tab: read the drives now (a second or so)
        storage_poll(true, G.os.elevated);
        for (int k = 0; k < 40 && !storage_get(G.st); k++) wait_pumping(100);
    }
    if (!G.st.diskN) r.s(G.st.seq ? L"No drives reported\r\n" : L"Drives not read yet\r\n");
    for (int i = 0; i < G.st.diskN; i++) {
        const StorDisk& d = G.st.disk[i]; wchar_t itf[120]; disk_interface(itf, 120, d);
        r.s(L"Disk ").u((u64)d.num).s(L": ").s(d.model).s(L", ").s(sp_kind(d)).s(L", "); sp_fmt_size(r, d.size, false);
        r.s(L", ").s(itf).s(L", ").s(disk_connection(d)).s(L"\r\n  serial ").s(d.serial).s(L", firmware ").s(d.firmware);
        if (d.healthSrc != SHS_NONE) { r.s(L", health ").s(health_word(d.health)); if (d.healthWhy[0]) r.s(L" (").s(d.healthWhy).c(')'); }
        if (d.tempOk) { r.s(L", "); r.i(d.tempC).s(L" C"); }
        if (d.life >= 0) r.s(L", life ").u((u64)d.life).s(d.lifeEstimate ? L"% (estimated)" : L"%");
        if (d.powerOnHours >= 0) r.s(L", ").th((u64)d.powerOnHours).s(L" hours");
        if (d.rwOk) { r.s(L", written "); sp_fmt_size(r, d.bytesWritten, false); }
        if (d.asleep) r.s(L", asleep");
        r.s(L"\r\n");
    }
    for (int v = 0; v < G.st.volN; v++) {
        const StorVol& x = G.st.vol[v];
        r.s(L"  ").c(x.letter).s(L": ").s(x.readable ? x.label : L"(not readable)").s(L", ").s(x.fs).s(L", ");
        sp_fmt_size(r, x.total, true); r.s(L", "); sp_fmt_size(r, x.free, true); r.s(L" free, disk");
        for (int k = 0; k < x.diskN; k++) r.c(' ').u((u64)x.disk[k]);
        r.s(L"\r\n");
    }
    r.s(L"\r\n[Network]\r\n");   // no hardware addresses, network names or public addresses: reports get shared
    if (G.net.seq == 0) {
        net_poll(2);
        for (int k = 0; k < 40 && !net_get(G.net); k++) wait_pumping(100);
        for (int k = 0; k < 40; k++) {   // then the pass that adds the network and the drivers
            bool done = true; for (int i = 0; i < G.net.n; i++) if (!G.net.a[i].drvTried) done = false;
            if (done) break;
            wait_pumping(100); net_get(G.net);
        }
        net_poll(G.tab == T_NETWORK ? 2 : G.tab == T_SENSORS ? 1 : 0);
    }
    if (!G.net.n) r.s(G.net.seq ? L"No adapters reported\r\n" : L"Adapters not read yet\r\n");
    for (int i = 0; i < G.net.n; i++) {
        const NetAdapter& a = G.net.a[i];
        r.s(a.alias).s(L": ").s(a.desc).s(L", ").s(nf_kind(a)).s(a.hardware ? L"" : L" (virtual)").s(L", ").s(nf_status(a));
        if (a.oper == OPER_UP) { r.s(L", "); nic_link_speed(r, a); }
        r.s(L"\r\n");
        if (a.oper == OPER_UP) {
            r.s(L"  IPv4");
            bool any = false;
            for (int k = 0; k < a.ipN; k++) if (!a.ip[k].v6) { r.c(' ').s(nf_v4_private(a.ip[k].raw) ? a.ip[k].addr : L"(public address)").c('/').u((u64)a.ip[k].prefix); any = true; }
            if (!any) r.s(L" none");
            int v6g = 0, v6l = 0; for (int k = 0; k < a.ipN; k++) if (a.ip[k].v6) { if (a.ip[k].kind == NK_V6_LINK) v6l++; else v6g++; }
            r.s(L", IPv6 ").u((u64)v6g).s(L" routable + ").u((u64)v6l).s(L" link-local");
            r.s(L", DHCP ").s(a.dhcp ? L"on" : L"off").s(L", gateway ").u((u64)a.gwN).s(L", DNS");
            for (int k = 0; k < a.dnsN; k++) r.c(' ').s(a.dns[k]);
            if (a.mtu && a.mtu != ~0u) r.s(L", MTU ").u(a.mtu);
            r.s(L"\r\n");
            if (a.nlmOk) r.s(L"  Network: ").s(nf_category(a.category)).s(L", ").s(nf_connectivity(a.connectivity)).s(L"\r\n");
            if (a.wifi) {
                r.s(L"  Wi-Fi: ");
                if (a.wlanDenied) r.s(L"details hidden (location access off), ");
                const wchar_t* sd = nf_wifi_standard(a.phy, a.freqKHz); if (sd) r.s(sd).s(L", ");
                const wchar_t* bn = nf_band_name(nf_band(a.freqKHz)); if (bn) r.s(bn).s(L", ");
                if (a.channel) r.s(L"channel ").u((u64)a.channel).s(L", ");
                r.s(L"signal ").u((u64)a.signal).c('%'); if (a.rssiOk) r.s(L" (").i(a.rssi).s(L" dBm)");
                const wchar_t* au = nf_auth(a.auth); if (au) r.s(L", ").s(au);
                const wchar_t* ci = nf_cipher(a.cipher); if (ci && a.cipher) r.s(L", ").s(ci);
                if (a.rxKbps) r.s(L", rate ").u(a.rxKbps / 1000).c('/').u(a.txKbps / 1000).s(L" Mbps");
                r.s(L"\r\n");
            }
            r.s(L"  Traffic: "); sp_fmt_size(r, a.inOctets, false); r.s(L" in, "); sp_fmt_size(r, a.outOctets, false);
            r.s(L" out, errors ").th(a.inErrors).c('/').th(a.outErrors).s(L", discards ").th(a.inDiscards).c('/').th(a.outDiscards);
            NfPing ps = nf_ping_stats(a.pingHist, a.pingHistN);
            if (a.pingTried) { r.s(L", router "); if (ps.got) r.u((u64)ps.avg).s(L" ms, ").u((u64)ps.lost).s(L" of ").u((u64)(ps.got + ps.lost)).s(L" lost"); else r.s(L"no reply"); }
            r.s(L"\r\n");
        }
        if (a.drvOk) {
            wchar_t ids[16]; bool idOk = nf_hw_ids(a.deviceId, ids, 16); const wchar_t* bus = nf_bus(a.deviceId);
            r.s(L"  Driver: ").s(a.drvProvider).s(L", ").s(a.drvVersion).s(L", ").s(a.drvDate);
            if (bus) r.s(L", ").s(bus);
            if (idOk) r.c(' ').s(ids);
            r.s(L", ").u((u64)a.advN).s(L" advanced settings\r\n");
        }
    }
    {   TbStatus ts; taskbar_status(ts);
        static const wchar_t* const sn[] = {L"off", L"starting", L"taskbar not found", L"inside the taskbar", L"over the taskbar", L"hidden (side taskbar)", L"hidden (full screen or auto-hide)", L"window failed"};
        r.s(L"\r\n[Taskbar overlay]\r\n").s(G.tbOn ? L"On" : L"Off").s(L", ").s(sn[iclamp(ts.state, 0, 7)]);
        if (ts.err) r.s(L", error ").u((u64)ts.err);
        r.s(ts.win11 ? L", Windows 11 taskbar" : L", classic taskbar").s(L", at ").i(ts.x).c(',').i(ts.y).s(L" size ").i(ts.w).c('x').i(ts.h)
         .s(L", tiles 0x").hex(G.tbMask, 2).s(L" of 0x").hex(G.tbAvail, 2).s(L"\r\n");
    }
    {   // no addresses, keys, topics or webhooks: only whether things work
        RemoteStatus rs; remote_status(rs);
        static const wchar_t* const rn[5] = {L"off", L"starting", L"answering", L"paused", L"failed"};
        r.s(L"\r\n[Remote monitoring]\r\n").s(G.rmOn ? L"On" : L"Off");
        if (G.rmOn) {
            r.s(L", ").s(rn[iclamp(rs.state, 0, 4)]);
            if (rs.port) r.s(L", port ").u((u64)rs.port);
            r.s(L", private networks ").i(rs.privateN).s(rs.tsOk ? L", Tailscale" : L"").s(L", answered ").u(rs.served).s(L", turned away ").u(rs.refused);
            if (G.fnOn) {
                FunnelStatus fs; funnel_status(fs);
                static const wchar_t* const fn[8] = {L"off", L"starting", L"no Tailscale", L"Tailscale not connected", L"waiting for approval", L"on", L"address in use", L"failed"};
                r.s(L", public link ").s(fn[iclamp(fs.state, 0, 7)]).s(L", opened through it ").u(rs.linkServed);
                if (fs.why[0]) {   // OSOVR's words only: what Tailscale printed can name the PC on the internet
                    wchar_t w[220]; wcopy(w, 220, fs.why);
                    if (wchar_t* t = (wchar_t*)wfind_ci(w, L" Tailscale said:")) *t = 0;
                    r.s(L" (").s(w).c(')');
                }
            }
            if (rs.why[0]) r.s(L" (").s(rs.why).c(')');
        }
        r.s(L"\r\n[Alerts]\r\n").s(G.alOn ? L"On" : L"Off").s(L", rules 0x").hex(G.alRules, 2).s(G.alNtfy && G.alTopic[0] ? L", ntfy" : L"")
         .s(G.alDiscord[0] ? L", Discord" : L"").s(L", raised ").u(G.alTotal);
        for (int t = 0; t < PT_N; t++) {
            PushResult pr; alerts_push_result(t, pr);
            if (pr.state == PS_FAILED) r.s(t == PT_NTFY ? L", ntfy failed: " : L", Discord failed: ").s(pr.why);
        }
        r.s(L"\r\n");
        for (int i = 0; i < G.alLog.n; i++) r.s(L"  ").s(G.alLog.e[i].title).s(L"\r\n");   // the text names the PC
    }
    r.s(L"\r\n[System health]\r\n");
    if (G.hl.seq == 0) {   // never opened the tab: run the checks now (a few seconds at most)
        health_poll(true);
        for (int k = 0; k < 60 && !health_get(G.hl); k++) wait_pumping(100);
        health_poll(G.tab == T_HEALTH);
        G.cpuLimitOk = health_cpu_limit(G.cpuLimitPct); mem_sample(G.mem);
    }
    if (!G.hl.seq) r.s(L"Not checked\r\n");
    else {
        health_build();
        int hok, hinfo, hwarn, hbad; hc_counts(-1, hok, hinfo, hwarn, hbad);
        r.s(L"Score ").u((u64)hp_score(hbad, hwarn)).s(L": ").s(hp_verdict(hbad, hwarn)).s(L" (").u((u64)g_hcN).s(L" checks: ").u((u64)hok).s(L" fine, ")
         .u((u64)hwarn).s(L" to look at, ").u((u64)hbad).s(L" problems, ").u((u64)hinfo).s(L" for information)\r\n");
        static const wchar_t* const sw[4] = {L"ok", L"info", L"LOOK", L"PROBLEM"};
        for (int i = 0; i < g_hcN; i++) {
            const HCheck& c = g_hc[i];
            r.s(L"  [").s(sw[c.state]).s(L"] ").s(kHcName[c.cat]).s(L" / ").s(c.name).s(L": ").s(c.value);
            if (c.state >= HK_WARN && c.note[0]) r.s(L" - ").s(c.note);
            r.s(L"\r\n");
        }
    }
    OsInfo& o = G.os;
    r.s(L"\r\n[Windows]\r\n").s(o.product).s(L", ").s(o.displayVersion).s(L", build ").s(o.build).s(L", ").s(o.arch)
     .s(L"\r\nSecure Boot: ").s(onoff(o.secureBoot)).s(L"\r\nTPM: ").s(o.tpm == 20 ? L"2.0" : o.tpm == 12 ? L"1.2" : L"not found")
     .s(L"\r\nMemory integrity: ").s(onoff(o.hvci)).s(L"\r\nVulnerable driver blocklist: ").s(onoff(o.driverBlocklist)).s(L"\r\n");
    CpuPower& cp = G.cpuPow;
    r.s(L"\r\n[Tuning]\r\nHardware access mode: ").s(G.driverMode == 2 ? (G.os.pawnio ? L"full (PawnIO installed)" : L"full (PawnIO not installed)") : L"driver-free").s(L"\r\nCPU power settings, plugged in:");
    if (cp.have[CP_MAXSTATE]) r.s(L" max state ").u(cp.ac[CP_MAXSTATE]).c('%');
    if (cp.have[CP_MINSTATE]) r.s(L", min state ").u(cp.ac[CP_MINSTATE]).c('%');
    if (cp.have[CP_BOOST]) r.s(L", boost mode ").u(cp.ac[CP_BOOST]);
    if (cp.have[CP_FREQ]) { r.s(L", clock cap "); if (cp.ac[CP_FREQ]) r.u(cp.ac[CP_FREQ]).s(L" MHz"); else r.s(L"none"); }
    if (cp.have[CP_EPP]) r.s(L", energy preference ").u(cp.ac[CP_EPP]);
    r.s(L"\r\n");
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].nv)
        r.s(G.gpu[i].name).s(L": core offset ").signed_(G.aCore[i]).s(L" MHz, memory offset ").signed_(G.aMem[i]).s(L" MHz, power limit ").u(G.aPow[i] / 1000).s(L" W\r\n");
    for (int i = 0; i < G.gpuN; i++) if (G.gpu[i].vendorId == 0x10DE) {
        GpuInfo& g = G.gpu[i];
        r.s(L"  offsets via ").s(g.offsetsVia == 2 ? L"NVAPI" : g.offsetsVia == 1 ? L"NVML" : L"none")
         .s(L", core range ").i(g.coreOffMin).s(L"..").i(g.coreOffMax).s(L", memory range ").i(g.memOffMin).s(L"..").i(g.memOffMax)
         .s(L", NVAPI status ").i(g.nvapiOffErr).s(L" (structure ").hex((u32)g.nvapiVer, 1).s(L"), NVML status ").i(g.nvmlOffErr)
         .s(L", power limit ").s(g.canPower ? L"adjustable" : L"fixed").s(g.laptop ? L", laptop GPU" : L"").s(L", top boost ").u(g.maxCoreMHz).s(L" MHz\r\n");
    }
    for (int i = 0; i < G.gpuN; i++) {
        GpuInfo& g = G.gpu[i];
        r.s(g.name).s(L": live readings via ").s(g.nv ? L"NVML" : g.kmt ? L"Windows D3DKMT" : L"none");
        if (g.kmt && !g.nv) r.s(L", reported 0x").hex(G.gl[i].have, 3).s(L", fan max ").u(g.kmtFanMaxRpm).s(L" RPM");
        r.s(L"\r\n");
    }
    { double pw = 0; r.s(L"CPU energy meter: ").s(G.emiOk ? L"yes" : cpu_power_now(&pw) ? L"not needed" : L"no").s(L"\r\n"); }
    if (G.dell) {
        const BoardSensors& bs = G.bs;
        r.s(L"Dell firmware sensors: state ").u((u64)bs.state).s(L", source ").u((u64)bs.source).s(L", ").u((u64)bs.tempN).s(L" temperatures, ")
         .u((u64)bs.fanN).s(L" fans, ").u((u64)bs.profN).s(L" modes, current 0x").hex((u64)(bs.curProf & 0xFF), 2).s(L"\r\n");
    }
    {
        FullInfo& f = G.full;
        static const wchar_t* const st[] = {L"off", L"PawnIO not installed", L"needs administrator", L"PawnIO library missing", L"module files missing", L"processor not supported", L"failed", L"on"};
        r.s(L"\r\n[Full mode]\r\nState: ").s(st[iclamp(f.state, 0, 7)]);
        if (f.detail[0]) r.s(L" (").s(f.detail).s(L")");
        if (f.pawnioVersion) r.s(L", PawnIO ").u(f.pawnioVersion >> 16).c('.').u((f.pawnioVersion >> 8) & 0xFF).c('.').u(f.pawnioVersion & 0xFF);
        r.s(L"\r\n");
        if (f.state == FS_ON) {
            FullLive& l = G.fl;
            if (l.pkgTempOk) r.s(L"Package temperature: ").f(l.pkgTemp, 0).s(L" C\r\n");
            if (l.powerOk) r.s(L"Package power: ").f(l.pkgW, 1).s(L" W\r\n");
            if (l.vidOk) r.s(L"Core VID: ").f(l.vidP, 3).s(L" V").s(l.vidE > 0 ? L", E-cores " : L"");
            if (l.vidOk && l.vidE > 0) r.f(l.vidE, 3).s(L" V");
            if (l.vidOk) r.s(L"\r\n");
            if (f.intel) r.s(L"TjMax: ").u((u64)f.tjMax).s(L" C\r\n");
            if (f.haveLimits) {
                PowerLimits c = intel_decode_limits(f.limitRaw, f.powerUnitW), o = intel_decode_limits(f.origLimitRaw, f.powerUnitW);
                r.s(L"Power limits: PL1 ").f(c.pl1W, 1).s(L" W, PL2 ").f(c.pl2W, 1).s(L" W").s(c.locked ? L", locked" : L"")
                 .s(L" (original ").f(o.pl1W, 1).s(L" / ").f(o.pl2W, 1).s(L" W, raw ").hex(f.limitRaw, 16).s(L")\r\n");
                if (f.haveMmio) { PowerLimits m = intel_decode_limits(f.mmioLimitRaw, f.powerUnitW); r.s(L"Firmware copy (MCHBAR): ").f(m.pl1W, 1).s(L" / ").f(m.pl2W, 1).s(L" W\r\n"); }
            }
            if (f.amd) r.s(L"Tctl offset ").i(f.tctlOffset).s(L", CCD sensors ").i(f.ccdCount).s(L"\r\n");
        }
        int pm = cpu_power_mode_get();
        r.s(L"Windows power mode: ").s(pm == 0 ? L"best power efficiency" : pm == 1 ? L"balanced" : pm == 2 ? L"best performance" : pm == -2 ? L"not available" : L"other").s(L"\r\n");
    }
    int n8 = WideCharToMultiByte(CP_UTF8, 0, buf, r.n, 0, 0, 0, 0);
    char* u8 = (char*)mem_alloc((usize)n8 + 4);
    u8[0] = (char)0xEF; u8[1] = (char)0xBB; u8[2] = (char)0xBF;
    WideCharToMultiByte(CP_UTF8, 0, buf, r.n, u8 + 3, n8, 0, 0);
    wchar_t dir[MAX_PATH]; dir[0] = 0;
    SHGetFolderPathW(0, CSIDL_PERSONAL, 0, 0, dir);
    wchar_t path[MAX_PATH + 80]; WB p(path, MAX_PATH + 80);
    p.s(dir).s(L"\\osovr-report-").u(st.wYear); two(p, st.wMonth); two(p, st.wDay); p.c('-'); two(p, st.wHour); two(p, st.wMinute); two(p, st.wSecond); p.s(L".txt");
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, 0);
    bool ok = false;
    if (f != INVALID_HANDLE_VALUE) { DWORD wr = 0; ok = WriteFile(f, u8, (DWORD)n8 + 3, &wr, 0) && wr == (DWORD)n8 + 3; CloseHandle(f); }
    mem_free(u8); mem_free(buf);
    if (ok) { wchar_t args[MAX_PATH + 100]; WB a(args, MAX_PATH + 100); a.s(L"/select,\"").s(path).c('"'); sys_run(G.hwnd, L"explorer.exe", args, SW_SHOWNORMAL, true); }
    else MessageBoxW(G.hwnd, L"Couldn't save the report to your Documents folder.", APP_NAME, MB_OK | MB_ICONWARNING);
}

// ======================================================================= input
static int hit_at(int x, int y, int* arg, bool* enabled, bool* hand) {
    for (int i = U.hitN - 1; i >= 0; i--) {
        const Hit& h = U.hit[i];
        if (in_rect(h.r, x, y)) { *arg = h.arg; *enabled = h.enabled; *hand = h.hand; return h.id; }
    }
    return 0;
}

static int cpu_setting_of(int which) {
    return which == SL_CMAX ? CP_MAXSTATE : which == SL_CMIN ? CP_MINSTATE : which == SL_CFREQ ? CP_FREQ : which == SL_CFREQ1 ? CP_FREQ1 : which == SL_PARKMIN ? CP_PARKMIN : which == SL_PARKMAX ? CP_PARKMAX : CP_EPP;
}
static void cpu_slider_set(int which, int v) {
    int k = cpu_setting_of(which);
    if (k == CP_FREQ || k == CP_FREQ1) v = v >= G.cpuFreqTop ? 0 : v;   // far right = no limit
    G.cpuDraft.ac[k] = (u32)v;
    // State and energy sliders cover both core types; Windows keeps a separate copy for P-cores (class 1).
    int twin = k == CP_EPP ? CP_EPP1 : k == CP_MAXSTATE ? CP_MAXSTATE1 : k == CP_MINSTATE ? CP_MINSTATE1 : -1;
    if (twin >= 0 && G.cpuDraft.have[twin]) G.cpuDraft.ac[twin] = (u32)v;
    G.cpuMsg[0] = 0;
}
static int cpu_slider_get(int which) {
    int k = cpu_setting_of(which); u32 v = G.cpuDraft.ac[k];
    if ((k == CP_FREQ || k == CP_FREQ1) && v == 0) return G.cpuFreqTop;
    return (int)v;
}

static void set_slider_from_x(int which, int x) {
    SliderDef& d = G.slider[which];
    int w = d.track.right - d.track.left; if (w <= 0) return;
    double f = dclamp((double)(x - d.track.left) / w, 0, 1);
    int v = d.min + iround(f * (d.max - d.min) / d.step) * d.step;
    v = iclamp(v, d.min, d.max);
    if (int* q = tb_slider_ref(which)) { if (*q != v) { *q = v; tb_changed(); } return; }
    if (int* q = pad_slider_ref(which)) { if (*q != v) { *q = v; pad_changed(); } return; }
    if (int* q = map_slider_ref(which)) { if (*q != v) { *q = v; map_changed(); } return; }
    if (int* p = ov_slider_ref(which)) { if (*p != v) { *p = v; ov_changed(); } return; }
    int i = G.tuneGpu;
    if (which == SL_CORE) G.dCore[i] = v;
    else if (which == SL_MEM) G.dMem[i] = v;
    else if (which == SL_VOLT) { G.dVolt[i] = v; G.voltMsg[0] = 0; }
    else if (which == SL_POW) G.dPow[i] = (u32)v * 1000;
    else if (which == SL_FANFIX) G.fanDraft[G.fanGpu].fixedPct = v;
    else if (which == SL_SIOFIX) G.sioDraft[iclamp(G.sioSel, 0, 7)].fixedPct = v;
    else if (which == SL_LOCK) { G.lockIdx[iclamp(G.tuneGpu, 0, MAX_GPUS - 1)] = v; G.lockMsg[0] = 0; }
    else if (which == SL_PL1) { G.pl1Draft = v; G.plMsg[0] = 0; }
    else if (which == SL_PL2) { G.pl2Draft = v; G.plMsg[0] = 0; }
    else if (which == SL_PPT) { G.ppt = v; G.smuMsg[0] = 0; }
    else if (which == SL_TDC) { G.tdc = v; G.smuMsg[0] = 0; }
    else if (which == SL_EDC) { G.edc = v; G.smuMsg[0] = 0; }
    else if (which == SL_SCALAR) { G.scalar = v; G.smuMsg[0] = 0; }
    else if (which == SL_CO) { G.co = v; G.smuMsg[0] = 0; }
    else cpu_slider_set(which, v);
}
static void nudge_slider(int which, int dir) {
    int i = G.tuneGpu; SliderDef& d = G.slider[which];
    if (int* q = tb_slider_ref(which)) { *q = iclamp(*q + dir * d.step, d.min, d.max); tb_changed(); return; }
    if (int* q = pad_slider_ref(which)) { *q = iclamp(*q + dir * d.step, d.min, d.max); pad_changed(); return; }
    if (int* q = map_slider_ref(which)) { *q = iclamp(*q + dir * d.step, d.min, d.max); map_changed(); return; }
    if (int* p = ov_slider_ref(which)) { *p = iclamp(*p + dir * d.step, d.min, d.max); ov_changed(); return; }
    int cur = which == SL_CORE ? G.dCore[i] : which == SL_MEM ? G.dMem[i] : which == SL_VOLT ? G.dVolt[i] : which == SL_POW ? (int)(G.dPow[i] / 1000)
            : which == SL_FANFIX ? G.fanDraft[G.fanGpu].fixedPct : which == SL_SIOFIX ? G.sioDraft[iclamp(G.sioSel, 0, 7)].fixedPct : which == SL_LOCK ? G.lockIdx[iclamp(G.tuneGpu, 0, MAX_GPUS - 1)] : which == SL_PL1 ? G.pl1Draft : which == SL_PL2 ? G.pl2Draft : which == SL_PPT ? G.ppt : which == SL_TDC ? G.tdc : which == SL_EDC ? G.edc : which == SL_SCALAR ? G.scalar : which == SL_CO ? G.co : cpu_slider_get(which);
    int v = iclamp(cur + dir * d.step, d.min, d.max);
    if (which == SL_CORE) G.dCore[i] = v; else if (which == SL_MEM) G.dMem[i] = v; else if (which == SL_POW) G.dPow[i] = (u32)v * 1000;
    else if (which == SL_VOLT) { G.dVolt[i] = v; G.voltMsg[0] = 0; }
    else if (which == SL_FANFIX) G.fanDraft[G.fanGpu].fixedPct = v;
    else if (which == SL_SIOFIX) G.sioDraft[iclamp(G.sioSel, 0, 7)].fixedPct = v;
    else if (which == SL_LOCK) G.lockIdx[iclamp(G.tuneGpu, 0, MAX_GPUS - 1)] = v;
    else if (which == SL_PL1) G.pl1Draft = v; else if (which == SL_PL2) G.pl2Draft = v;
    else if (which == SL_PPT) G.ppt = v; else if (which == SL_TDC) G.tdc = v; else if (which == SL_EDC) G.edc = v; else if (which == SL_SCALAR) G.scalar = v; else if (which == SL_CO) G.co = v;
    else cpu_slider_set(which, v);
}

static void move_point(int i, int t, int p) {
    FanCurve& c = G.fanDraft[G.fanGpu].curve;
    int minP = G.gpu[G.fanGpu].fanMin ? (int)G.gpu[G.fanGpu].fanMin : 30;
    int lo = i ? c.t[i - 1] + 1 : 20, hi = i < CURVE_PTS - 1 ? c.t[i + 1] - 1 : 100;
    c.t[i] = iclamp(t, lo, hi); c.p[i] = iclamp(p, minP, 100);
}
static void drag_point(int i, int x, int y) {
    int pl, pt, pr, pb; chart_plot(G.chart, pl, pt, pr, pb);
    int t = 20 + iround(80.0 * (x - pl) / (pr - pl ? pr - pl : 1));
    int p = iround(100.0 * (pb - y) / (pb - pt ? pb - pt : 1));
    move_point(i, t, p);
}

static void restart_elevated() {
    CloseHandle(G.mutex); G.mutex = 0;
    HINSTANCE r = ShellExecuteW(G.hwnd, L"runas", G.exePath, 0, 0, SW_SHOWNORMAL);
    if ((INT_PTR)r > 32) { DestroyWindow(G.hwnd); return; }
    G.mutex = CreateMutexW(0, FALSE, L"Local\\osovr");
}

// Is this file signed with the signature intact (Windows' own Authenticode check)? With `org`, the certificate that signed it must also
// name exactly that organization, so a file signed by someone else, however validly, is refused (used for the PawnIO installer).
static bool file_signed_ok(const wchar_t* path, const wchar_t* org = 0) {
    struct FileInfo { DWORD cb; const wchar_t* path; HANDLE h; void* subj; } fi = { sizeof(FileInfo), path, 0, 0 };
    struct WData { DWORD cb; void* pol; void* sip; DWORD ui; DWORD rev; DWORD uni; void* file; DWORD act; HANDLE state; wchar_t* url; DWORD flags; DWORD ctx; void* sig; } wd;
    mem_zero(&wd, sizeof wd); wd.cb = sizeof wd; wd.ui = 2 /* none */; wd.uni = 1 /* file */; wd.file = &fi; wd.act = 1 /* verify */;
    static const GUID act = { 0x00AAC56B, 0xCD44, 0x11d0, { 0x8C, 0xC2, 0x00, 0xC0, 0x4F, 0xC2, 0x95, 0xEE } };
    HMODULE m = LoadLibraryExW(L"wintrust.dll", 0, 0x800 /* LOAD_LIBRARY_SEARCH_SYSTEM32 */); if (!m) return false;
    typedef LONG (WINAPI *WVT)(HWND, const GUID*, void*);
    typedef void* (WINAPI *PROVDATA)(HANDLE); typedef void* (WINAPI *PROVSGNR)(void*, DWORD, BOOL, DWORD); typedef void* (WINAPI *PROVCERT)(void*, DWORD);
    WVT f = (WVT)GetProcAddress(m, "WinVerifyTrust"); if (!f) { FreeLibrary(m); return false; }
    LONG r = f((HWND)INVALID_HANDLE_VALUE, &act, &wd);
    bool ok = r == 0;
    if (ok && org) {
        ok = false;
        PROVDATA pd = (PROVDATA)GetProcAddress(m, "WTHelperProvDataFromStateData"); PROVSGNR ps = (PROVSGNR)GetProcAddress(m, "WTHelperGetProvSignerFromChain"); PROVCERT pc = (PROVCERT)GetProcAddress(m, "WTHelperGetProvCertFromChain");
        HMODULE cr = LoadLibraryExW(L"crypt32.dll", 0, 0x800);
        typedef DWORD (WINAPI *NAMESTR)(const void*, DWORD, DWORD, void*, wchar_t*, DWORD);
        NAMESTR ns = cr ? (NAMESTR)GetProcAddress(cr, "CertGetNameStringW") : 0;
        if (pd && ps && pc && ns && wd.state) {
            void* d = pd(wd.state); void* sg = d ? ps(d, 0, FALSE, 0) : 0; void* ce = sg ? pc(sg, 0) : 0;   // the leaf certificate of the first signature
            const void* cert = ce ? *(const void**)((char*)ce + sizeof(void*)) : 0;   // CRYPT_PROVIDER_CERT { cbStruct; pCert; ... }
            wchar_t nm[80]; nm[0] = 0;
            if (cert && ns(cert, 3 /* CERT_NAME_ATTR_TYPE */, 0, (void*)"2.5.4.10" /* organization */, nm, 80)) {
                ok = true; int i = 0; for (; org[i]; i++) if (nm[i] != org[i]) { ok = false; break; }
                if (ok && nm[i]) ok = false;
            }
        }
        if (cr) FreeLibrary(cr);
    }
    wd.act = 2 /* close */; f((HWND)INVALID_HANDLE_VALUE, &act, &wd);
    FreeLibrary(m); return ok;
}
static void install_pawnio() {   // runs the official PawnIO installer shipped in the pawnio folder
    const wchar_t* setup = full_setup_path();
    if (!setup) { ShellExecuteW(G.hwnd, L"open", L"https://pawnio.eu/", 0, 0, SW_SHOWNORMAL); return; }
    if (G.setupProc) return;
    if (!file_signed_ok(setup, L"namazso")) {   // never hand an administrator prompt to a file whose signature is missing, broken, or not PawnIO's publisher
        WB m(G.setupMsg, 260); m.s(L"The installer's digital signature is missing, broken or isn't PawnIO's publisher, so it was not started. Download PawnIO again from pawnio.eu."); G.setupMsgKind = 0;
        ShellExecuteW(G.hwnd, L"open", L"https://pawnio.eu/", 0, 0, SW_SHOWNORMAL); return;
    }
    SHELLEXECUTEINFOW e; mem_zero(&e, sizeof e);
    e.cbSize = sizeof e; e.fMask = SEE_MASK_NOCLOSEPROCESS; e.hwnd = G.hwnd; e.lpVerb = L"runas";
    e.lpFile = setup; e.lpParameters = L"-install"; e.nShow = SW_SHOWNORMAL;
    WB m(G.setupMsg, 260);
    if (ShellExecuteExW(&e) && e.hProcess) { G.setupProc = e.hProcess; m.s(L"PawnIO's installer is running. This page updates when it finishes."); G.setupMsgKind = 1; }
    else { m.s(L"The installer didn't start. It needs you to approve the administrator prompt."); G.setupMsgKind = 0; }
}
static void pl_preset(int k) {   // 0 cooler, 1 default, 2 maximum sustained
    PowerLimits o = intel_decode_limits(G.full.origLimitRaw, G.full.powerUnitW);
    int top = pl_top();
    int p1 = iround(o.pl1W), p2 = iround(o.pl2W);
    if (p2 >= 1000) p2 = top;
    if (p1 >= 1000) p1 = top;
    if (k == 0) { p1 = imax(5, p1 * 7 / 10); p2 = imax(p1, p2 * 7 / 10); }
    else if (k == 2) { p1 = p2; }
    if (k == 1) { G.pl1Draft = iround(o.pl1W); G.pl2Draft = iround(o.pl2W); }
    else { G.pl1Draft = p1; G.pl2Draft = p2; }
    pl_msg(1, k == 0 ? L"Cooler and quieter: both limits at 70% of the original. Click Apply."
            : k == 1 ? L"Back to the original values. Click Apply."
                     : L"Maximum sustained: the long-term limit raised to the boost limit, so boost lasts as long as cooling allows. Click Apply.");
}
static void tune_use_recommended() {
    if (G.at.on) return;   // a one-click tune is running
    int i = G.tuneGpu; if (!gpu_is_nv(i) || G.gpu[i].vtKind >= VT_AMD) return;
    GpuInfo& g = G.gpu[i]; GpuRec r = gpu_recommend(g.name, g.laptop);
    if (!g.canOffsets) return;
    G.dCore[i] = iclamp(r.coreLo, imax(g.coreOffMin, -300), imin(g.coreOffMax, g.laptop ? 250 : 400));
    if (g.memOffMax > g.memOffMin) G.dMem[i] = iclamp(r.memLo, imax(g.memOffMin, -1000), imin(g.memOffMax, 2000));
    wchar_t b[220]; WB w(b, 220);
    w.s(L"Starting point set: ").signed_(G.dCore[i]).s(L" MHz core");
    if (g.memOffMax > g.memOffMin) w.s(L", ").signed_(G.dMem[i]).s(L" MHz memory");
    w.s(L". Start a game, then click Apply and test.");
    tune_msg(1, b);
}


// ---- Settings > Reset: each part back to its defaults, hardware included where OSOVR changed it ----
static bool rs_lap_send();
static void ini_drop_section(const wchar_t* sec) { WritePrivateProfileStringW(sec, 0, 0, G.iniPath); }
static void reset_fans_now(WB& note) {
    if (G.pv.t.on) preview_revert(0);
    for (int i = 0; i < G.gpuN; i++) if (gpu_fan_ok(i)) fans_to_card(i);   // graphics card fans back to automatic
    if (G.sio.state == 1) for (int k = 0; k < 8; k++) { G.sioSet[k].mode = FAN_AUTO; G.sioDraft[k].mode = FAN_AUTO; sio_release(k); }   // motherboard fans too
    if (G.os.elevated && full_on() && ini_int(L"msi_original", L"dirty", 0)) msi_restore_original();   // MSI laptop fan mode, curve, shift and Cooler Boost
    if (G.lapAuto) { G.lapAuto = false; if (G.lapOn) lap_set_auto(false); }
    if (G.os.elevated && G.lapOn && ini_int(L"fg_dirty", L"lap", 0)) { LapView v; lap_view(v); if (v.state == LAPS_OK && rs_lap_send()) { ini_put(L"fg_dirty", L"lap", 0); g_lapTouched = false; } }
    for (int i = 0; i < G.gpuN; i++) { wchar_t sec[32]; fan_section(i, sec); ini_drop_section(sec); }
    ini_drop_section(L"sio_fans"); ini_drop_section(L"fans");
    fans_load_settings(); sio_ini_load_settings();
    settings_save_app();
    fg_rewrite_markers();
    note.s(L"fan curves and modes");
}
static void reset_clocks_now(WB& note, bool& needAdmin) {
    if (G.pv.t.on) preview_revert(0);
    if (G.tune.phase) tune_revert(L"Reset: the previous settings are back.");
    at_stop();
    if (G.os.elevated) {
        for (int i = 0; i < G.gpuN; i++) {
            if (!gpu_tune_ok(i)) continue;
            GpuInfo& gi = G.gpu[i];
            if (gi.canOffsets) nv_set_offsets(gi, 0, 0);
            u32 pw = gi.canPower ? gi.powDefMW : 0; if (gi.canPower && pw) nv_set_power(gi, pw);
            nv_lock_reset(gi); G.lockApplied[i] = 0;
            G.aCore[i] = G.dCore[i] = 0; G.aMem[i] = G.dMem[i] = 0; G.aPow[i] = G.dPow[i] = pw;
        }
        if (cpu_differs_from_orig()) cpu_restore();
        if (full_on() && G.full.haveLimits && G.full.limitRaw != G.full.origLimitRaw) pl_restore();
        amd_restore_all(); G.smuApplied = false;
        pl_draft_from_current();
        fg_rewrite_markers();
    } else needAdmin = true;
    note.s(L"graphics card clocks and power, processor power settings and power limits");
}
static void reset_overlay_now(WB& note) {
    OvSettings d; ov_defaults(d); d.on = G.ov.on; G.ov = d;
    for (int k = 0; k < 16; k++) G.ovCust[k] = 0xFFFFFF;
    ov_changed(); settings_save_overlay();
    note.s(L"in-game overlay layout and style");
}
static void reset_taskbar_now(WB& note) {
    G.tbMask = TB_ALL; G.tbStyle = tb_style_default(); tb_changed();
    note.s(L"Taskbar overlay items and style");
}
static void reset_alerts_now(WB& note) {
    G.alOn = false; G.alRules = AL_ALL; G.alNtfy = false; G.alTopic[0] = 0; G.alDiscord[0] = 0; G.alMsg[0] = 0;
    settings_save_remote();
    note.s(L"alert rules and delivery targets");
}
static void reset_general_now(WB& note) {
    G.interval = 1; G.half = false; set_half_timer();
    G.closeMin = false; G.startMin = false; G.minTaskbar = true; G.setMsg[0] = 0;
    g_evFans = g_evClocks = true; ini_put(L"events", L"resetFans", 1); ini_put(L"events", L"resetClocks", 1);
    settings_save_app();
    note.s(L"update interval, window behavior and event handling");
}
static void reset_do(int id) {
    wchar_t buf[260]; WB note(buf, 260); bool needAdmin = false; bool all = id == H_RS_ALL;
    if (all || id == H_RS_FANS) reset_fans_now(note);
    if (all || id == H_RS_CLOCKS) { if (note.n) note.s(L", "); reset_clocks_now(note, needAdmin); }
    if (all || id == H_RS_OVERLAY) { if (note.n) note.s(L", "); reset_overlay_now(note); }
    if (all || id == H_RS_TASKBAR) { if (note.n) note.s(L", "); reset_taskbar_now(note); }
    if (all || id == H_RS_ALERTS) { if (note.n) note.s(L", "); reset_alerts_now(note); }
    if (all || id == H_RS_GENERAL) { if (note.n) note.s(L", "); reset_general_now(note); }
    WB m(g_rsMsg, 260); m.s(L"Back to defaults: ").s(buf).s(L".");
    g_rsMsgKind = 2;
    if (needAdmin) { m.s(L" Clocks and power limits need administrator rights, so those weren't touched: use Restart as administrator in the status bar."); g_rsMsgKind = 0; }
}
static void on_click(int id, int arg, int x, int y) {
    crash_step("click", (long long)id * 1000 + arg);
    if (id != H_SEARCH && id != H_SEARCHGO) G.qFocus = false;
    if (id != H_PLAY_CHAT && id != H_PLAY_SEND) G.chatFocus = false;
    if (id != H_SEN_FILTER) G.senFocus = false;
    if (G.profEdit >= 0 && id != H_PROF_FIELD && id != H_PROF_RENAME) G.profEdit = -1;   // clicking elsewhere drops the rename
    if (id != H_PROF && id != H_PROFPICK) G.profOpen = false;
    if (id < H_RS_FANS || id > H_RS_ALL) g_rsArm = -1;
    if (id != g_cfId) g_cfId = -1;
    if (id != H_GROUP) G.railFly = 0;
    switch (id) {
    case H_TAB: G.navShut = 0; G.tab = arg; G.groupLast[group_of(arg)] = arg; G.fanPt = -1; sample(0, !G.minimized); break;
    case H_SEARCH: G.qFocus = true; break;
    case H_PROF: G.profOpen = !G.profOpen; break;
    case H_PROFPICK:
        G.profOpen = false;
        if (arg >= 0) { sprof_apply(arg); G.profSel = arg; }
        else if (arg == -1) { int fr = -1; for (int p = 0; p < SPROF_N && fr < 0; p++) if (!G.sprof[p].used) fr = p; on_click(H_SPROF_SAVE, 0, x, y); if (fr >= 0 && G.sprof[fr].used) G.profSel = fr; }
        else { G.tab = T_SETTINGS; G.groupLast[group_of(T_SETTINGS)] = T_SETTINGS; G.fanPt = -1; sample(0, !G.minimized); }
        break;
    case H_SEARCHGO: if (arg >= 0) search_go(arg); else if (G.qN) { for (int pg = 0; pg < NT; pg++) if (search_hit(pg)) { search_go(pg); break; } } break;
    case H_GROUP: {   // a section: a single page opens it; a section with pages opens (or, if already open, folds) its list; in the rail the list is a flyout
        bool many = sb_n(arg) > 1, here = arg == group_of(G.tab);
        if (rail_mode() && many) { G.railFly = G.railFly == arg + 1 ? 0 : arg + 1; break; }
        if (many && here) { G.navShut = G.navShut == arg + 1 ? 0 : arg + 1; break; }
        int pg = arg == 6 ? T_SETTINGS : G.groupLast[arg] ? G.groupLast[arg] : kGroups[arg].page[0];   // Settings always opens on Settings
        G.navShut = 0; G.tab = pg; G.fanPt = -1; sample(0, !G.minimized); break; }
    case H_GPUSEL: G.selGpu = arg; break;
    case H_TUNE_GPU: G.tuneGpu = arg; G.tune.msg[0] = 0; break;
    case H_SLOT: G.selSlot = arg; break;
    case H_DISK: G.selDiskNum = arg; break;
    case H_HTILE: if (arg >= 0 && arg < 9) { G.hfold[arg] = 1; G.scroll[T_HEALTH] = G.hsecY[arg] + S(8); } break;
    case H_HFOLD: if (arg >= 0 && arg < 9) { int ok2, i2, w2, b2; hc_counts(arg, ok2, i2, w2, b2); bool wasOpen = G.hfold[arg] == 1 || (G.hfold[arg] == 0 && w2 + b2 > 0); G.hfold[arg] = wasOpen ? 2 : 1; } break;
    case H_FOLD: if (arg >= 0 && arg < 12) G.fold[arg] = !G.fold[arg]; break;
    case H_HREFRESH: health_refresh(); storage_rescan(); break;
    case H_NIC: if (arg >= 0 && arg < G.net.n) G.selNicLuid = G.net.a[arg].luid; break;
    case H_TB_ONOFF:
        G.tbOn = arg == 1;
        if (G.tbOn) { taskbar_start(G.hwnd, WM_TBSTRIP, G.tbMask); live_update(); } else taskbar_stop();
        settings_save_taskbar(); break;
    case H_TB_SEC:
        if (arg >= 0 && arg < TB_N) {
            u32 nm = G.tbMask ^ (1u << arg);
            if (nm & tb_avail(0)) { G.tbMask = nm; taskbar_set_sections(nm); settings_save_taskbar(); live_update(); }
        }
        break;
    case H_RM_ONOFF:
        G.rmMsg[0] = 0;
        if (arg == 1) {
            G.rmOn = true; remote_start(); remote_set_discover(G.rmDiscover, G.rmTrust); G.alNextSpace = 0; G.alNextDrive = 0;
        } else { G.rmOn = false; remote_stop(); }
        settings_save_remote(); break;
    case H_RM_COPY: {
        RemoteStatus st; remote_status(st); wchar_t u[96];
        bool got = arg == 1 ? remote_url(u, 96, st, true) : (remote_url(u, 96, st, false) || remote_url(u, 96, st, true));
        if (got && clip_set(u)) { wcopy(G.rmMsg, 200, L"Link copied. Send it to your phone, or paste it into another PC's dashboard with Add another PC."); G.rmMsgKind = 2; }
        break; }
    case H_FN_ONOFF:
        
        G.fnOn = arg == 1; G.fnAsked = G.fnOn; G.rmMsg[0] = 0;
        settings_save_remote(); funnel_tick(); break;
    case H_FN_COPY: {
        wchar_t u[240];
        if (funnel_link(u, 240) && clip_set(u)) { wcopy(G.rmMsg, 200, L"Public link copied. Send it to whoever should see this PC."); G.rmMsgKind = 2; }
        break; }
    case H_FN_RETRY: G.fnAsked = true; funnel_retry(); break;
    case H_FN_APPROVE: { FunnelStatus fs; funnel_status(fs); if (fs.approve[0]) ShellExecuteW(G.hwnd, L"open", fs.approve, 0, 0, SW_SHOWNORMAL); break; }
    case H_FN_GET: ShellExecuteW(G.hwnd, L"open", L"https://tailscale.com/download/windows", 0, 0, SW_SHOWNORMAL); break;
    case H_OV_ONOFF: G.ov.on = arg == 1; ov_changed(); break;
    case H_OV_WHEN: G.ov.when = iclamp(arg, 0, 1); ov_changed(); break;
    case H_OV_CAPTURE: G.ov.capture = arg == 0; ov_changed(); break;
    case H_OV_LABELS: G.ov.labels = arg == 1; ov_changed(); break;
    case H_OV_SMOOTH: G.ov.smooth = arg == 1; ov_changed(); break;
    case H_OV_SHOW: if (arg >= 0 && arg < OVS_N && true) { G.ov.show ^= 1u << arg; ov_changed(); } break;
    case H_OV_CORNER: G.ov.corner = iclamp(arg, 0, 3); ov_changed(); break;
    case H_OV_WEIGHT: case H_OV_WEIGHTL: {
        static const int wv[5] = {300, 400, 600, 700, 900};
        (id == H_OV_WEIGHT ? G.ov.num : G.ov.lab).weight = wv[iclamp(arg, 0, 4)]; ov_changed(); break; }
    case H_OV_FONT: {
        OvFont& f = arg / 10 ? G.ov.lab : G.ov.num; int k = arg % 10;
        if (k != 2 || !pick_font(f)) break;
        ov_changed(); break; }
    case H_TB_COLOR: {
        int k = arg % 100; bool autoIt = arg >= 100;
        if (k < 0 || k > TB_N + 2) break;
        u32* c = k == 0 ? &G.tbStyle.tile : k == TB_N + 2 ? &G.tbStyle.borderColor : &G.tbStyle.line[k - 1];
        if (autoIt) *c = TB_AUTO;
        else { TbTheme th = tb_apply_style(tb_theme(false), G.tbStyle); u32 v = k == 0 ? th.tile : k == TB_N + 2 ? th.bcol : k <= TB_N ? th.acc[k - 1] : th.up; if (!pick_color(v)) break; *c = v & 0xFFFFFF; }
        tb_changed(); break; }
    case H_TB_WEIGHT: { static const int wv[5] = {300, 400, 600, 700, 900}; G.tbStyle.weight = wv[iclamp(arg, 0, 4)]; tb_changed(); break; }
    case H_TB_FONT: {
        if (arg == 1) { G.tbStyle.face[0] = 0; G.tbStyle.weight = 400; tb_changed(); break; }   // back to Jersey 25
        OvFont f; mem_zero(&f, sizeof f); wcopy(f.face, 32, G.tbStyle.face[0] ? G.tbStyle.face : L"Jersey 25"); f.weight = G.tbStyle.weight; f.size = 14;
        if (!pick_font(f)) break;
        wcopy(G.tbStyle.face, 32, f.face); G.tbStyle.weight = f.weight; tb_changed(); break; }
    case H_TB_FCOLOR: {
        bool outl = (arg % 100) == 1; bool autoIt = arg >= 100; u32* c = outl ? &G.tbStyle.outlineColor : &G.tbStyle.textColor;
        if (autoIt) *c = TB_AUTO;
        else { TbTheme th = tb_apply_style(tb_theme(false), G.tbStyle); u32 v = outl ? (G.tbStyle.outlineColor == TB_AUTO ? 0 : G.tbStyle.outlineColor) : th.value; if (!pick_color(v)) break; *c = v & 0xFFFFFF; }
        tb_changed(); break; }
    case H_TB_RESET: G.tbStyle = tb_style_default(); tb_changed(); break;
    case H_OV_COLOR: { u32* c = ov_color_ref(arg); if (c && pick_color(*c)) ov_changed(); break; }
    case H_OV_RESET: { if (!cf_gate(id)) break; bool on = G.ov.on; ov_defaults(G.ov); G.ov.on = on; ov_changed(); break; }
    case H_AL_NOTIFSET: ShellExecuteW(G.hwnd, L"open", L"ms-settings:notifications", 0, 0, SW_SHOWNORMAL); break;
    case H_RM_NETSET: ShellExecuteW(G.hwnd, L"open", L"ms-settings:network-status", 0, 0, SW_SHOWNORMAL); break;
    case H_RM_FAN: G.rmFan = arg == 1; settings_save_remote(); break;
    case H_RM_ACT: G.rmAct = arg == 1; if (!G.rmAct) G.rmPow = false; settings_save_remote(); break;
    case H_RM_POW: G.rmPow = arg == 1 && G.rmAct; settings_save_remote(); break;
    case H_RM_MIX: G.rmMix = arg == 1; settings_save_remote(); break;
    case H_RM_EVT: G.rmEvt = arg == 1; settings_save_remote(); break;
    case H_RM_DROP: G.rmDrop = arg == 1; settings_save_remote(); break;
    case H_RM_SCREEN: G.rmScreen = arg == 1; if (!G.rmScreen) G.rmInput = false; settings_save_remote(); break;
    case H_RM_INPUT: G.rmInput = arg == 1; settings_save_remote(); break;
    case H_PLAY_ON:
        G.gsOn = arg == 1;
        if (G.gsOn && !G.rmOn) { G.rmOn = true; remote_start(); remote_set_discover(G.rmDiscover, G.rmTrust); }   // streaming rides on the dashboard's encrypted connection
        if (!G.gsOn) remote_play_stop();
        settings_save_remote(); break;
    case H_PLAY_CTL: G.gsCtl = arg == 1; settings_save_remote(); break;
    case H_PLAY_AUDIO: G.gsAudio = arg == 1; settings_save_remote(); break;
    case H_PLAY_PAD: G.gsPad = arg == 1; settings_save_remote(); break;
    case H_PLAY_STOP: remote_play_stop(); break;
    case H_PLAY_CHAT: G.chatFocus = true; break;
    case H_PLAY_SEND: if (G.chatN) { remote_play_chat(G.chat); G.chatN = 0; G.chat[0] = 0; } G.chatFocus = true; break;
    case H_PLAY_VIGEM: ShellExecuteW(G.hwnd, L"open", L"https://github.com/nefarius/ViGEmBus/releases", 0, 0, SW_SHOWNORMAL); break;
    case H_PAD_ITEM:
        G.padSel = arg; G.dragId = H_PAD_ITEM; G.dragArg = arg; SetCapture(G.hwnd);
        G.padGrabX = (x - g_padBox.left) / g_padU - G.pad.it[arg].x; G.padGrabY = (y - g_padBox.top) / g_padU - G.pad.it[arg].y; break;
    case H_PAD_BG: G.padSel = -1; break;
    case H_PAD_SEL: G.padSel = G.padSel == arg ? -1 : arg; break;
    case H_PAD_COLOR: {
        int k = arg % 100; bool def = arg >= 100;
        u32* c = k == 0 ? &G.pad.cFill : k == 1 ? &G.pad.cLine : k == 2 ? &G.pad.cText : k == 3 ? &G.pad.cPress : G.padSel >= 0 ? &G.pad.it[G.padSel].color : 0;
        if (!c) break;
        if (def) *c = k == 0 ? (u32)PAD_D_FILL : k == 1 ? (u32)PAD_D_LINE : k == 2 ? (u32)PAD_D_TEXT : k == 3 ? (u32)PAD_D_PRESS : pad_default_color(G.padSel);
        else { u32 cur = k == 4 ? pad_label_color(G.pad, G.padSel) : *c, v = pad_rgb(pad_cr(cur)); v = ((v & 255) << 16) | (v & 0xFF00) | ((v >> 16) & 255);   // to COLORREF order
            if (!pick_color(v)) break; *c = ((v & 255) << 16) | (v & 0xFF00) | ((v >> 16) & 255); }
        pad_changed(); break; }
    case H_PAD_LABELS: G.pad.labels = arg == 1; pad_changed(); break;
    case H_PAD_VIBRATE: G.pad.vibrate = arg == 1; pad_changed(); break;
    case H_PAD_DBL: G.pad.dbl = arg == 1; pad_changed(); break;
    case H_PAD_HIDE: if (G.padSel >= 0) { G.pad.it[G.padSel].hidden = !G.pad.it[G.padSel].hidden; pad_changed(); } break;
    case H_PAD_RITEM: if (G.padSel >= 0) { pad_default_item(G.padSel, G.pad.it[G.padSel]); pad_changed(); } break;
    case H_PAD_RESET: pad_defaults(G.pad); G.padSel = -1; pad_changed(); break;
    case H_PROF_LOAD: G.profEdit = -1; prof_load(arg); break;
    case H_PROF_SAVE: G.profEdit = -1; prof_save(arg); break;
    case H_PROF_RENAME:
        if (G.profEdit == arg) {   // Done
            if (G.profBufN) { wcopy(G.prof[arg].name, PADPROF_NAME, G.profBuf); prof_save_ini(arg); }
            G.profEdit = -1;
        } else { G.profEdit = arg; wcopy(G.profBuf, PADPROF_NAME, G.prof[arg].name); G.profBufN = (int)wlen(G.profBuf); }
        break;
    case H_PROF_FIELD: break;
    case H_PROF_CLEAR: { if (!cf_gate(id, arg)) break; PadProfile& pf = G.prof[arg]; pf.used = false; pf.pad[0] = pf.map[0] = 0; WB n(pf.name, PADPROF_NAME); n.s(L"Profile ").u((u64)arg + 1); prof_save_ini(arg); if (G.profActive == arg) prof_mark_changed(); G.profEdit = -1; break; }
    case H_MAP_ROW: G.mapPick = G.mapPick == arg ? -1 : arg; break;
    case H_MAP_PICK: if (G.mapPick >= 0) { G.map.t[G.mapPick] = arg - 1000; G.mapPick = -1; map_changed(); } break;
    case H_MAP_PRESET: { int keepMouse = G.map.mouse; pad_map_preset(G.map, arg); G.map.mouse = keepMouse; G.mapPick = -1; map_changed(); break; }
    case H_MAP_SWAP: G.map.swap = arg; map_changed(); break;
    case H_MAP_INVL: G.map.invL = arg; map_changed(); break;
    case H_MAP_INVR: G.map.invR = arg; map_changed(); break;
    case H_MAP_LS: G.map.ls = arg; map_changed(); break;
    case H_MAP_RS: G.map.rs = arg; map_changed(); break;
    case H_PLAY_MATCH: G.gsMatch = arg == 1; settings_save_remote(); break;
    case H_PLAY_BLANK: G.gsBlank = arg == 1; settings_save_remote(); break;
    case H_PLAY_WAKEARM: { int w = wake_adapter(); if (w >= 0) playhost_wake_arm(G.net.a[w].desc); break; }
    case H_PLAY_WAKECHK: { int w = wake_adapter(); if (w >= 0) playhost_wake_check(G.net.a[w].desc); break; }
    case H_PLAY_PAIR: G.tab = T_REMOTE; G.groupLast[group_of(T_REMOTE)] = T_REMOTE; G.scroll[T_REMOTE] = 0; break;
    case H_RM_SCRSTOP: G.rmScreen = false; G.rmInput = false; settings_save_remote(); break;
    case H_RM_DISCOVER: G.rmDiscover = arg == 1; if (!G.rmDiscover) G.rmTrust = false; G.rmPairUntil = G.rmDiscover ? GetTickCount64() + 15 * 60 * 1000 : 0; remote_set_discover(G.rmDiscover, G.rmTrust); settings_save_remote(); break;
    case H_RM_TRUST: G.rmTrust = arg == 1 && G.rmDiscover; if (G.rmTrust) G.rmPairUntil = GetTickCount64() + 15 * 60 * 1000; remote_set_discover(G.rmDiscover, G.rmTrust); settings_save_remote(); break;
    case H_RM_NEWPIN: remote_new_pin(); wcopy(G.rmMsg, 200, L"New PIN made. Phones that already entered the old one ask again."); G.rmMsgKind = 2; break;
    case H_RM_NEWKEY: remote_enroll_reset(); wcopy(G.rmMsg, 200, L"New code made. Phones already paired keep working; the old code does not."); G.rmMsgKind = 2; break;
    case H_RM_REVOKE: { DevInfo dv[DEV_MAX]; int n = remote_devices(dv, DEV_MAX);
        if (arg >= 0 && arg < n && remote_revoke(dv[arg].id)) { settings_save_devices(); wcopy(G.rmMsg, 200, L"Removed. That phone can't log in any more."); G.rmMsgKind = 2; }
        break; }
    case H_RM_REVOKEALL: if (!cf_gate(id)) break; remote_revoke_all(); settings_save_devices(); wcopy(G.rmMsg, 200, L"Every paired phone and PC was removed. Scan the code to pair again."); G.rmMsgKind = 2; break;
    case H_RM_COPYMETRICS: { char mt[32]; remote_metrics_token(mt); wchar_t w[40]; acopy(w, 40, mt); if (clip_set(w)) { wcopy(G.rmMsg, 200, L"Prometheus token copied. It only opens /metrics (read-only): send it as an Authorization: Bearer header."); G.rmMsgKind = 2; } break; }
    case H_AL_ONOFF:
        G.alOn = arg == 1; G.alMsg[0] = 0;
        if (G.alOn) {   // start fresh: only what happens from now on
            G.alCrashSeen = health_now_sec(); mem_zero(&G.alCpu, sizeof G.alCpu); mem_zero(&G.alGpu, sizeof G.alGpu); mem_zero(&G.alSpace, sizeof G.alSpace);
            G.alNextSpace = 0; G.alNextCrash = 0; G.alNextDrive = 0;
        }
        settings_save_remote(); break;
    case H_AL_RULE:
        if (arg >= 0 && arg < AL_N) {
            G.alRules ^= 1u << arg;
            if (arg == AL_CRASH && (G.alRules >> AL_CRASH) & 1) G.alCrashSeen = health_now_sec();
            settings_save_remote();
        }
        break;
    case H_AL_NTFY: 
        G.alNtfy = arg == 1; G.alMsg[0] = 0;
        if (G.alNtfy && !G.alTopic[0] && !alerts_new_topic()) G.alNtfy = false;
        settings_save_remote(); break;
    case H_AL_NTFY_NEW:
        if (alerts_new_topic()) { settings_save_remote(); wcopy(G.alMsg, 200, L"New topic made. Subscribe to it in the ntfy app; the old topic gets no more alerts."); G.alMsgKind = 2; }
        break;
    case H_AL_COPYTOPIC: { wchar_t t[64]; acopy(t, 64, G.alTopic); if (clip_set(t)) { wcopy(G.alMsg, 200, L"Topic copied."); G.alMsgKind = 2; } break; }
    case H_AL_TEST: {
        wchar_t b[200]; WB w(b, 200); w.s(G.pcName).s(L": alerts from OSOVR reach you here.");
        alert_fire(-1, L"Test alert", b, 0);
        G.alMsg[0] = 0;
        if (!(G.alNtfy && G.alTopic[0]) && !G.alDiscord[0]) { wcopy(G.alMsg, 200, L"Sent as a Windows notification. Set up ntfy or Discord above to get alerts on your phone too."); G.alMsgKind = 1; }
        break; }
    case H_AL_DISCORD_PASTE: {
        wchar_t u[300]; clip_get(u, 300);
        if (al_discord_url(u) && wlen(u) < 256) { wcopy(G.alDiscord, 256, u); settings_save_remote(); wcopy(G.alMsg, 200, L"Discord webhook saved. Send a test alert to check it."); G.alMsgKind = 2; }
        else { wcopy(G.alMsg, 200, L"The clipboard doesn't hold a Discord webhook link. In Discord, choose Copy Webhook URL, then click Paste webhook link again."); G.alMsgKind = 0; }
        break; }
    case H_AL_DISCORD_DEL: G.alDiscord[0] = 0; settings_save_remote(); wcopy(G.alMsg, 200, L"Discord webhook removed."); G.alMsgKind = 1; break;
    case H_LOCSET: ShellExecuteW(G.hwnd, L"open", L"ms-settings:privacy-location", 0, 0, SW_SHOWNORMAL); net_refresh(); break;
    case H_LAP_MODE: if (arg >= 0) { preview_open(PV_LAP, L"the laptop mode"); if (lap_set_mode(arg)) { G.lapAsked = true; lap_touch(); } else preview_close(); } break;
    case H_PV_KEEP: preview_keep(); break;
    case H_PV_REVERT: preview_revert(0); break;
    case H_SAFE_LEAVE: if (G.gd.safe) guard_leave(); else G.gd.banner = 0; break;
    case H_LAP_AUTO: G.lapAuto = arg == 1; lap_set_auto(G.lapAuto); settings_save_app(); break;
    case H_LAP_DESK: if (lap_set_charge(arg == 1 ? LAP_CAP_DEFAULT : 100)) G.lapAsked = true; break;
    case H_THERMAL:
        if (arg >= 0 && arg < G.bs.profN && G.thermalAsked < 0) {
            int req = fw_sensors_set_mode(G.bs.prof[arg]);
            if (req) { G.thermalAsked = G.bs.prof[arg]; G.thermalReq = req; }
        }
        break;
    case H_INTERVAL: G.half = arg == 0; G.interval = arg <= 1 ? 1 : arg == 2 ? 2 : 5; set_half_timer(); settings_save_app(); break;
    case H_EXPORT: export_report(); break;
    case H_ELEVATE: restart_elevated(); return;
    case H_SCROLL: {
        int room = G.sbH - G.sbThumbH;
        int ty = G.sbTop + (G.sbMax ? (int)((double)room * G.scroll[G.tab] / G.sbMax) : 0);
        G.sbGrab = arg == 0 ? y - ty : G.sbThumbH / 2;   // the track: jump so the thumb's middle is under the mouse
        G.dragId = H_SCROLL; SetCapture(G.hwnd);
        if (arg == 1) { scroll_to_thumb(y); clamp_scroll(); }
        break; }
    case H_OV_ITEM: G.dragId = H_OV_ITEM; G.dragArg = arg; SetCapture(G.hwnd); break;
    case H_OV_DRAG: {
        int tx = 0, ty = 0; OvSettings& o = G.ov;
        ov_place(o.corner, o.padTop, o.padBottom, o.padSide, U.scale * (float)g_ovMs, g_ovM.left, g_ovM.top, g_ovM.right, g_ovM.bottom, g_ovTw, g_ovTh, tx, ty);
        bool inside = x >= tx && x < tx + g_ovTw && y >= ty && y < ty + g_ovTh;
        g_ovGrabX = inside ? x - tx : g_ovTw / 2; g_ovGrabY = inside ? y - ty : g_ovTh / 2;   // a click elsewhere carries it by its middle
        G.dragId = H_OV_DRAG; SetCapture(G.hwnd); ov_drag_place(x, y); break; }
    case H_SLIDER: G.dragId = H_SLIDER; G.dragArg = arg; SetCapture(G.hwnd); set_slider_from_x(arg, x); break;
    case H_TUNE_APPLY: tune_apply(); break;
    case H_TUNE_RESET: tune_reset_defaults(); break;
    case H_TUNE_KEEP: tune_keep(); g_tuneKept = 1; ini_put(L"gpu_tune", L"everKept", 1); break;
    case H_TUNE_REVERT: G.tune.msgKind = 1; tune_revert(L"Previous settings are back."); break;
    case H_TUNE_CANCEL: G.tune.msgKind = 1; tune_revert(L"Test cancelled. Previous settings are back."); break;
    case H_FAN_GPU: if (gpu_fan_ok(arg)) { G.fanGpu = arg; G.fanPt = -1; } break;
    case H_FAN_MODE: G.fanDraft[G.fanGpu].mode = arg; G.fanMsg[0] = 0; break;
    case H_FAN_PRESET: { int minP = G.gpu[G.fanGpu].fanMin ? (int)G.gpu[G.fanGpu].fanMin : 30; curve_preset(G.fanDraft[G.fanGpu].curve, arg, minP); G.fanDraft[G.fanGpu].mode = FAN_CURVE; break; }
    case H_FAN_HYST: G.fanDraft[G.fanGpu].hysteresisC = arg == 0 ? 1 : arg == 1 ? 3 : 5; break;
    case H_FAN_DOWN: G.fanDraft[G.fanGpu].downStep = arg == 0 ? 3 : arg == 1 ? 5 : 15; break;
    case H_FAN_APPLY: {
        int i = G.fanGpu;
        bool trial = G.os.elevated && G.fanDraft[i].mode != FAN_AUTO;
        if (trial) { preview_open(PV_FAN, L"the fan curve"); G.pv.fanDirty |= 1u << i; }
        G.fanSet[i] = G.fanDraft[i]; G.fanSt[i].applied = G.fanSt[i].applied < 0 ? -1 : G.fanSt[i].applied; G.fanLastSet[i] = G.fanSet[i].mode == FAN_AUTO ? G.fanLastSet[i] : -2;
        if (!trial) settings_save_fan(i);   // a change on trial is saved when you keep it
        WB m(G.fanMsg, 360);
        if (G.fanSet[i].mode == FAN_AUTO) m.s(L"Done. The card's own curve controls its fans again.");
        else m.s(L"Applied. The app now drives these fans, and hands them back to the card when it closes.");
        G.fanMsgKind = 2;
        fan_control_tick(0);
        break; }
    case H_FAN_DISCARD: G.fanDraft[G.fanGpu] = G.fanSet[G.fanGpu]; G.fanPt = -1; break;
    case H_FAN_PT: G.fanPt = arg; G.dragId = H_FAN_PT; G.dragArg = arg; SetCapture(G.hwnd); break;
    case H_CRIT_MINUS: G.critC = iclamp(G.critC - 1, 70, 95); settings_save_app(); break;
    case H_CRIT_PLUS: G.critC = iclamp(G.critC + 1, 70, 95); settings_save_app(); break;
    case H_RESET_MINMAX: for (int k = 0; k < 128; k++) G.rseen[k] = false; break;
    case H_CPU_BOOST: G.cpuDraft.ac[CP_BOOST] = (u32)arg; G.cpuMsg[0] = 0; break;
    case H_SP_HAGS: case H_SP_TIMER: case H_SP_TGLOBAL: case H_SP_PINMODE: case H_SP_PICK: case H_SP_ADD: case H_SP_DEL: sp_act(id, arg); break;
    case H_VOLT_APPLY: case H_VOLT_RESET: {
        GpuInfo& g = G.gpu[G.tuneGpu]; int mv = id == H_VOLT_RESET ? 0 : G.dVolt[G.tuneGpu];
        int e = vt_set_voltage(g, mv);
        if (e) { WB m(G.voltMsg, 200); m.s(L"The driver refused the change. ").s(nv_error_text(e)); G.voltMsgKind = 3; }
        else { if (id == H_VOLT_RESET) G.dVolt[G.tuneGpu] = 0; WB m(G.voltMsg, 200); if (mv) m.s(L"Voltage offset applied. It lasts until Windows restarts."); else m.s(L"Stock voltage is back."); G.voltMsgKind = 2; }
        break; }
    case H_CPU_APPLY: if (G.os.elevated && cpu_draft_changed()) preview_open(PV_CPU, L"the processor settings"); cpu_apply(); break;
    case H_CPU_RESTORE: cpu_restore(); break;
    case H_BENCH_LABEL: if (!G.bench.phase) G.bench.labelSel = arg; break;
    case H_FRAME_CLEAR: frame_file_clear(); g_frecN = 0; break;
    case H_STAB_LEN: if (!G.stab.on) G.stab.lenSel = arg; break;
    case H_STAB_LOAD: if (!G.stab.on) G.stab.loadSel = arg; break;
    case H_STAB_START: stab_begin(); break;
    case H_AT_GOAL: if (!G.at.on) G.at.goal = arg; break;
    case H_AT_START: if (G.tab == T_GPUTUNE) at_gpu_start(); else at_cpu_start(); break;
    case H_AT_STOP: at_stop(); break;
    case H_AT_UNDO: at_undo(); break;
    case H_STAB_STOP: stab_finish(true); break;
    case H_STAB_COPY: stab_copy(); break;
    case H_MSI_READ: msi_read(); break;
    case H_MSI_COPY: msi_copy(); break;
    case H_MSI_CURVE: g_msiCv.asked = true; g_msiCv.why[0] = 0; g_msiCv.rc = full_msi_curve_read(g_msiCv.e, g_msiCv.why, 240); g_mf.wr = 0; msi_fan_load(); break;
    case H_MSI_SHIFT: case H_MSI_BOOST: case H_MSI_FANMODE: if (arg >= 0) msi_write(id == H_MSI_SHIFT ? 0 : id == H_MSI_BOOST ? 1 : 2, arg); break;
    case H_MSI_PT: g_mf.sel = arg; G.dragId = H_MSI_PT; G.dragArg = arg; SetCapture(G.hwnd); break;
    case H_MSI_CAPPLY: msi_curve_apply(g_mf.draft); break;
    case H_MSI_CDISCARD: mem_copy(g_mf.draft, g_mf.cur, sizeof g_mf.draft); g_mf.sel = -1; g_mf.wr = 0; break;
    case H_MSI_CRESTORE: mem_copy(g_mf.draft, g_mf.orig, sizeof g_mf.draft); msi_curve_apply(g_mf.orig); break;
    case H_HIST_CLEAR: if (!cf_gate(id)) break; hist_file_clear(); G.hrecN = 0; G.hdaysFor = -1; G.htrendFor = -1; G.hdaysN = 0; G.htrend = HistTrend(); break;
    case H_BENCH_START: bench_begin(); break;
    case H_BENCH_STOP: bench_stop(L"Stopped by you.", 1); break;
    case H_BENCH_COPY: bench_copy(); break;
    case H_BENCH_SAVE: bench_save(); break;
    case H_BENCH_CLEAR: if (!G.bench.phase && cf_gate(id)) { bench_history_clear(); G.bench.nHist = 0; G.bench.msg[0] = 0; } break;
    case H_STRESS_LEN: if (!G.stress.on) G.stress.lenSel = arg; break;
    case H_STRESS_START: stress_begin(); break;
    case H_STRESS_STOP: stress_finish(L"Stopped by you.", 1); break;
    case H_BIN_START: bin_begin(); break;
    case H_BIN_STOP: bin_abort(L"Stopped by you.", 1); break;
    case H_TEMP_RANGE: G.tempRange = iclamp(arg, 0, 3); break;
    case H_TEMP_CSV: temps_save_csv(); break;
    case H_SPROF_SAVE: {
        int free = -1; for (int p = 0; p < SPROF_N && free < 0; p++) if (!G.sprof[p].used) free = p;
        if (free < 0) { G.sprofMsgKind = 0; WB m(G.sprofMsg, 260); m.s(L"All 6 profiles are in use. Delete one first."); break; }
        sprof_capture(free); settings_save_sprof(free);
        G.sprofMsgKind = 2; WB m(G.sprofMsg, 260); m.s(L"Saved this setup as profile ").u(prof_num(free)).s(L".");
        break; }
    case H_SPROF_LOAD: sprof_apply(arg); G.profSel = arg; break;
    case H_SPROF_DEL:
        if (!cf_gate(id, arg)) break;
        if (G.profSel == arg) G.profSel = -1;
        G.sprof[arg].used = false; settings_save_sprof(arg); G.sprofMsg[0] = 0;
        if (G.bootProfile == arg) {   // nothing to apply any more; OSOVR itself still starts with Windows
            G.bootProfile = -1; ini_put(L"startup", L"profile", -1);
            G.sprofMsgKind = 1; WB m(G.sprofMsg, 260); m.s(L"Deleted. It was the startup profile, so nothing is applied at startup now; OSOVR still starts with Windows.");
        }
        break;
    case H_SPROF_BOOT: {
        WB m(G.sprofMsg, 260);
        if (!G.os.elevated) { m.s(L"Setting a startup profile needs administrator rights, because applying CPU and GPU settings at startup does. Use Restart as administrator in the status bar."); G.sprofMsgKind = 0; break; }
        if (G.bootProfile == arg) {   // turn it off: back to the plain Run entry if OSOVR should still start with Windows
            int r = logon_task_set(G.exePath, false);
            if (r != 0) { m.s(schtasks_error(r)); G.sprofMsgKind = 3; break; }
            G.bootTask = false; G.bootProfile = -1;
            if (G.bootAuto) G.bootAuto = autostart_set(G.exePath, true);
            m.s(L"Profile ").u(prof_num(arg)).s(L" no longer loads at startup."); G.sprofMsgKind = 1;
        } else {
            int r = G.bootTask ? 0 : logon_task_set(G.exePath, true);
            if (r != 0) { m.s(schtasks_error(r)); G.sprofMsgKind = 3; break; }
            autostart_set(G.exePath, false);   // the sign-in task starts OSOVR now; two starters would race
            G.bootTask = true; G.bootProfile = arg; G.bootAuto = true;
            m.s(L"Profile ").u(prof_num(arg)).s(L" now loads every time Windows starts. OSOVR starts as administrator when you sign in to apply it."); G.sprofMsgKind = 2;
        }
        ini_put(L"startup", L"profile", G.bootProfile); ini_put(L"startup", L"task", G.bootTask ? 1 : 0);
        break; }
    case H_BOOT_AUTO: {
        bool on = arg == 1;
        if (!on && G.bootTask) {   // turning off also removes the sign-in task and the startup profile
            if (!G.os.elevated) { WB m(G.setMsg, 260); m.s(L"OSOVR starts with Windows to apply a startup profile. Turning that off needs administrator rights: use Restart as administrator."); G.setMsgKind = 0; break; }
            int r = logon_task_set(G.exePath, false);
            if (r != 0) { WB m(G.setMsg, 260); m.s(schtasks_error(r)); G.setMsgKind = 3; break; }
            G.bootTask = false; G.bootProfile = -1;
            ini_put(L"startup", L"profile", -1); ini_put(L"startup", L"task", 0);
            autostart_set(G.exePath, false); G.bootAuto = false; G.setMsg[0] = 0;
            break;
        }
        if (on && G.bootTask) { G.bootAuto = true; break; }
        if (autostart_set(G.exePath, on)) { G.bootAuto = on; G.setMsg[0] = 0; }
        else { WB m(G.setMsg, 260); m.s(L"Windows didn't change the startup setting."); G.setMsgKind = 3; }
        break; }
    case H_CLOSE_MODE: G.closeMin = arg == 1; settings_save_app(); break;
    case H_START_MIN: G.startMin = arg == 1; settings_save_app(); break;
    case H_GOTO_TESTS: search_go(T_TESTS); break;
    case H_HGO: search_go(arg); break;
    case H_WK_ONOFF: G.wkOn = arg == 1; ini_put(L"alerts", L"weekly", G.wkOn ? 1 : 0); if (G.wkOn && !G.wkLast) { G.wkLast = (u64)bench_now(); ini_put_u64(L"alerts", L"weeklyLast", G.wkLast); } G.wkMsg[0] = 0; break;
    case H_WK_NOW: wk_send(true); break;
    case H_GP_ONOFF: G.gpOn = arg == 1; G.gpMsg[0] = 0; gp_save(); break;
    case H_GP_ADD: if (G.gpN >= 8 || !G.gpLast[0]) break;
        { int first = -1; for (int p = 0; p < SPROF_N && first < 0; p++) if (G.sprof[p].used) first = p; if (first < 0) break;
          wcopy(G.gp[G.gpN].exe, 64, G.gpLast); G.gp[G.gpN].prof = first; G.gpN++; G.gpOn = true; gp_save(); } break;
    case H_GP_PROF: if (arg < 0 || arg >= G.gpN) break;
        { int p = G.gp[arg].prof; for (int k = 1; k <= SPROF_N; k++) { int q = (p + k) % SPROF_N; if (q < 0) q = 0; if (G.sprof[q].used) { G.gp[arg].prof = q; break; } } gp_save(); } break;
    case H_GP_P0: case H_GP_P1: case H_GP_P2: case H_GP_P3: case H_GP_P4: case H_GP_P5: case H_GP_P6: case H_GP_P7: {
        int row = id - H_GP_P0; if (row >= G.gpN) break;
        for (int p = 0, n = 0; p < SPROF_N; p++) if (G.sprof[p].used) { if (n == arg) { G.gp[row].prof = p; gp_save(); break; } n++; }
        break; }
    case H_GP_DEL: if (arg < 0 || arg >= G.gpN || !cf_gate(id, arg)) break;
        if (G.gpActive == arg) gp_restore(L"That game was removed.");
        for (int i = arg; i < G.gpN - 1; i++) G.gp[i] = G.gp[i + 1];
        G.gpN--; if (G.gpActive > arg) G.gpActive--; gp_save(); break;
    case H_SEN_FILTER: if (arg == 1) { G.senQN = 0; G.senQ[0] = 0; } G.senFocus = true; break;
    case H_SEN_GROUP: if (arg >= 0 && arg < 32) G.senFold ^= 1u << arg; break;
    case H_MSI_DETAILS: g_msiDetails = !g_msiDetails; break;
    case H_OV_STYLE: G.ovStyleOpen = !G.ovStyleOpen; ini_put(L"overlay", L"styleOpen", G.ovStyleOpen ? 1 : 0); break;
    case H_RS_FANS: case H_RS_CLOCKS: case H_RS_OVERLAY: case H_RS_TASKBAR: case H_RS_ALERTS: case H_RS_GENERAL: case H_RS_ALL:
        if (rs_armed(id)) { g_rsArm = -1; reset_do(id); } else { g_rsArm = id; g_rsArmT = GetTickCount64(); g_rsMsg[0] = 0; }
        break;
    case H_EV_FANS: g_evFans = arg == 1; ini_put(L"events", L"resetFans", g_evFans ? 1 : 0); break;
    case H_EV_CLOCKS: g_evClocks = arg == 1; ini_put(L"events", L"resetClocks", g_evClocks ? 1 : 0); break;
    case H_TRAY_MODE: G.minTaskbar = arg == 0; settings_save_app(); G.setMsg[0] = 0; break;
    case H_MODE_FREE: G.driverMode = 1; G.showChooser = false; settings_save_app(); full_end(); break;
    case H_MODE_FULL: G.driverMode = 2; G.os.pawnio = pawnio_check(); G.showChooser = !G.os.pawnio; settings_save_app(); full_begin(); break;
    case H_ENABLE_FULL:
        G.driverMode = 2; G.os.pawnio = pawnio_check(); settings_save_app(); G.setupMsg[0] = 0;
        if (G.os.pawnio) { G.showChooser = false; full_begin(); }
        else { G.showChooser = true; install_pawnio(); }
        break;
    case H_GET_PAWNIO: ShellExecuteW(G.hwnd, L"open", L"https://pawnio.eu/", 0, 0, SW_SHOWNORMAL); break;
    case H_RECHECK: G.os.pawnio = pawnio_check(); if (G.os.pawnio) { G.showChooser = false; if (G.driverMode == 2) full_begin(); } break;
    case H_INSTALL_PAWNIO: install_pawnio(); break;
    case H_PL_APPLY: if (G.os.elevated && full_on() && G.full.haveLimits) preview_open(PV_PL, L"the power limits"); pl_apply(); break;
    case H_PL_RESTORE: pl_restore(); break;
    case H_AMD_APPLY: amd_apply(); break;
    case H_AMD_SCALAR: scalar_apply(false); break;
    case H_AMD_SCALAR_UNDO: scalar_apply(true); break;
    case H_AMD_CO: co_apply(false); break;
    case H_AMD_CO_UNDO: co_apply(true); break;
    case H_AMD_STOCK: stock_read(); break;
    case H_AMD_STOCK_APPLY: stock_apply(); break;
    case H_LOCK_APPLY: { int i = G.tuneGpu; if (!gpu_is_nv(i) || !G.lockN[i]) break; u32 mx = G.lockStep[i][iclamp(G.lockIdx[i], 0, G.lockN[i] - 1)];
        int e = nv_lock_clock(G.gpu[i], G.lockStep[i][0], mx);
        if (e) { WB m(G.lockMsg, 300); m.s(L"The driver refused the ceiling. ").s(nv_error_text(e)); G.lockMsgKind = 3; }
        else { G.lockApplied[i] = mx; WB m(G.lockMsg, 300); m.s(L"Ceiling set to ").u((u64)mx).s(L" MHz. Check stability before relying on it."); G.lockMsgKind = 2; } break; }
    case H_LOCK_RESET: { int i = G.tuneGpu; if (G.lockApplied[i]) { int e = nv_lock_reset(G.gpu[i]); if (!e) G.lockApplied[i] = 0; WB m(G.lockMsg, 300); if (e) m.s(L"Couldn't remove the ceiling. ").s(nv_error_text(e)); else m.s(L"Ceiling removed."); G.lockMsgKind = e ? 3 : 2; } break; }
    case H_SIO_SCAN: sio_scan(); break;
    case H_SIO_SEL: G.sioSel = iclamp(arg, 0, 7); G.sioMsg[0] = 0; break;
    case H_SIO_MODE: G.sioDraft[G.sioSel].mode = arg; G.sioMsg[0] = 0; break;
    case H_SIO_PRESET: G.sioPre[G.sioSel] = arg; curve_preset(G.sioDraft[G.sioSel].curve, arg, SIO_MIN_PCT); G.sioDraft[G.sioSel].mode = FAN_CURVE; break;
    case H_SIO_SRC: G.sioSrc = arg; for (int k = 0; k < 8; k++) { G.sioSt[k].applied = -1; G.sioLast[k] = -1; } break;
    case H_SIO_APPLY: { int i = G.sioSel; G.sioSet[i] = G.sioDraft[i]; G.sioSt[i].applied = -1; G.sioLast[i] = -1; sio_save(i);
        sio_msg(0, G.sioSet[i].mode == FAN_AUTO ? L"Done. The BIOS controls this fan again." : L"Applied. OSOVR now drives this fan and hands it back when it closes."); fan_control_tick(0); break; }
    case H_SIO_DISCARD: G.sioDraft[G.sioSel] = G.sioSet[G.sioSel]; break;
    case H_PL_PRESET: pl_preset(arg); break;
    case H_HH_ONOFF: G.handheld = arg == 1; settings_save_app(); set_dpi(G.dpi); G.fanPt = -1; break;
    case H_HH_COMPACT: ov_handheld_preset(G.ov); ov_changed(); break;
    case H_POWER_MODE: { if (arg != cpu_power_mode_get()) preview_open(PV_POWERMODE, L"the power mode"); int e = cpu_power_mode_set(arg); if (e) cpu_msg(3, L"Windows didn't switch the power mode.", e); } break;
    case H_TUNE_REC: tune_use_recommended(); break;
    case H_OFFER_NO: G.offerFull = false; ini_put(L"app", L"offerFull", 0); break;
    case H_CHANGE_MODE: G.offerFull = false; ini_put(L"app", L"offerFull", 0); G.showChooser = true; G.os.pawnio = pawnio_check(); G.scroll[G.tab] = 0; break;
    case H_CLOSE_CHOOSER: G.showChooser = false; break;
    }
    (void)y;
    fanguard_tick();   // whatever was just changed is on the guardian's list before the next second
    InvalidateRect(G.hwnd, 0, FALSE);
}

bool g_hiCon;
static float win_text_scale() {   // Settings > Accessibility > Text size (100% to 225%): the whole window follows it, up to 150%
    HKEY k; DWORD v = 100, n = sizeof v, ty = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Accessibility", 0, KEY_READ, &k) == 0) {
        if (RegQueryValueExW(k, L"TextScaleFactor", 0, &ty, (BYTE*)&v, &n) != 0 || ty != 4) v = 100;
        RegCloseKey(k);
    }
    return (float)iclamp((int)v, 100, 150) / 100.0f;
}
static void hc_refresh() { HIGHCONTRASTW hc; mem_zero(&hc, sizeof hc); hc.cbSize = sizeof hc; g_hiCon = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON); }
static void set_dpi(int dpi) {
    G.dpi = dpi ? dpi : 96; hc_refresh();
    U.scale = G.dpi / 96.0f * (G.handheld ? 1.3f : win_text_scale());   // Handheld mode: everything 30% larger; otherwise Windows' text size
    ui_make_fonts(U.scale);
}

static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    switch (m) {
    case WM_CREATE:
        G.hwnd = h; set_timer_lazy(h, 1, 1000, 100);   // readings: a tenth of a second either way can't be seen
        G.animOn = true; G.animT0 = GetTickCount64(); set_timer_lazy(h, 3, 125, 25);   // glass drift: 8 repaints a second, only while in front
        // Explorer runs without administrator rights: let its icon clicks and its "taskbar is back" message
        // reach OSOVR when OSOVR runs as administrator.
        G.msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        ChangeWindowMessageFilterEx(h, WM_TRAY, 1 /* MSGFLT_ALLOW */, 0);
        if (G.msgTaskbarCreated) ChangeWindowMessageFilterEx(h, G.msgTaskbarCreated, 1, 0);
        return 0;
    case WM_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP || LOWORD(lp) == WM_LBUTTONDBLCLK || LOWORD(lp) == 0x405 /* NIN_BALLOONUSERCLICK */) tray_restore(h);
        else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == 0x007B /* WM_CONTEXTMENU */) tray_menu(h);
        return 0;
    case WM_TBSTRIP:
        if (wp == TBM_OPEN) { if (G.trayIcon || IsIconic(h)) tray_restore(h); else SetForegroundWindow(h); }
        else if (wp == TBM_OFF) { G.tbOn = false; taskbar_stop(); settings_save_taskbar(); InvalidateRect(h, 0, FALSE); }
        else if (wp == TBM_MASK) { G.tbMask = (u32)lp & TB_ALL; settings_save_taskbar(); InvalidateRect(h, 0, FALSE); }
        return 0;
    case WM_SIZE:
        G.minimized = wp == SIZE_MINIMIZED;
        if (G.minimized && !G.minTaskbar && !G.trayIcon) {   // minimize to the notification area instead
            G.trayIcon = G.trayTemp || G.alIcon || tray_add(h, WM_TRAY, G.inst, L"OSOVR");   // an alert's icon may be there already
            G.trayTemp = false; G.alIcon = false;
            ShowWindow(h, SW_HIDE);
        }
        if (G.minimized) {   // nothing to draw while minimized: drop the window-sized bitmap and hand back idle memory
            if (G.memDC) { SelectObject(G.memDC, G.oldBmp); DeleteObject(G.memBmp); DeleteDC(G.memDC); G.memDC = 0; G.bw = G.bh = 0; }
            ambient_free();
            SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
        }
        if (G.minimized) ring_live_free();
        if (!G.minimized) { G.W = LOWORD(lp); G.H = HIWORD(lp); InvalidateRect(h, 0, FALSE); }
        vis_update();
        return 0;
    case 0x001C /* WM_ACTIVATEAPP */: g_pwnNext = 0; g_pwnGap = 0; vis_update(); orb_set_timer(); if (wp) InvalidateRect(h, 0, FALSE); break;   // in front again: the animations pick up at once
    case WM_GETMINMAXINFO: { MINMAXINFO* mm = (MINMAXINFO*)lp; mm->ptMinTrackSize.x = S(820); mm->ptMinTrackSize.y = S(640); return 0; }
    case WM_DPICHANGED: {
        set_dpi(HIWORD(wp)); RECT* r = (RECT*)lp;
        SetWindowPos(h, 0, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0; }
    case WM_SETTINGCHANGE: if (m == WM_SETTINGCHANGE) { set_dpi(G.dpi); U.bgWinW = -1; InvalidateRect(h, 0, FALSE); } break;   // Windows text size or high contrast changed
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_TIMER:
        if (wp == 5) { orb_tick(); return 0; }   // the orb alone, 60 a second
        if (wp == 6) {   // the score ring alone, 20 a second, only while the window is in front
            if (G.hidden || !G.animOn || GetForegroundWindow() != h) { KillTimer(h, 6); G.ringTimer = 0; return 0; }
            ring_tick(); return 0; }
        if (wp == 4) {   // an easing is still moving (nothing to show while the window can't be seen)
            if (G.hidden) { KillTimer(h, 4); G.fxTimer = 0; } else InvalidateRect(h, 0, FALSE); }
        else if (wp == 3) {   // ambient drift: nothing happens while minimized, behind another window, or with Windows' animations off
            static int spiTick; int st = spiTick++;
            if ((st & 7) == 0) { BOOL an = TRUE; SystemParametersInfoW(0x1042 /* SPI_GETCLIENTAREAANIMATION */, 0, &an, 0); G.animOn = an != 0; }   // the Windows setting is read once a second, not 8 times
            if ((st & 3) == 0) vis_update();   // twice a second: can the window be seen at all?
            if (g_visKick && !G.hidden) { g_visKick = false; sample(0, true); InvalidateRect(h, 0, FALSE); }
            orb_set_timer();
            // the glow drift repaints the window only when it has moved to different pixels (a few times a second at most; a quarter of that after 20 s without a touch or on battery)
            { static int dr; bool slow = G.onBattery || (G.lastAct && GetTickCount64() - G.lastAct > 20000); if (G.animOn && !G.hidden && (!slow || (++dr & 3) == 0) && GetForegroundWindow() == h && ambient_moved((double)(GetTickCount64() - G.animT0) / 1000.0)) InvalidateRect(h, 0, FALSE); }
        }
        else if (wp == 2) half_tick(); else tick();
        if (G.rmPairUntil && GetTickCount64() >= G.rmPairUntil) { G.rmPairUntil = 0; G.rmDiscover = false; G.rmTrust = false; remote_set_discover(false, false); settings_save_remote(); }   // 15 minutes are up
        {   // a phone showed a valid QR code and waits for you to allow it
            static bool asking; PendInfo pi;
            if (!asking && remote_pending(pi)) {
                asking = true;
                wchar_t nm[24], fp[20], mt[6], msg[420]; int k = 0; for (; pi.name[k] && k < 23; k++) nm[k] = (wchar_t)(unsigned char)pi.name[k]; nm[k] = 0;
                const char* cf = remote_cert_fp(); for (k = 0; cf[k] && k < 16; k++) fp[k] = (wchar_t)cf[k]; fp[k] = 0;
                for (k = 0; k < 4; k++) mt[k] = (wchar_t)pi.match[k]; mt[4] = 0;
                WB w(msg, 420);
                w.s(L"A phone wants to connect to this PC.\n\nName: ").s(nm).s(L"\nAddress: ").u(pi.ip[0]).s(L".").u(pi.ip[1]).s(L".").u(pi.ip[2]).s(L".").u(pi.ip[3])
                 .s(L"\nMatch number: ").s(mt).s(L"\nThis PC's certificate starts: ").s(fp)
                 .s(L"\n\nAllow it only if you just scanned the code yourself and the phone shows the same match number. Anyone who could see the QR code could try to connect.\n\nAllow this phone?");
                int ans = MessageBoxW(0, msg, L"OSOVR: new phone", MB_YESNO | MB_ICONWARNING | 0x40000 /* MB_TOPMOST */ | 0x10000 /* MB_SETFOREGROUND */ | 0x100 /* default: No */);
                remote_pending_answer(ans == 6 /* IDYES */);
                asking = false;
            }
        }
        {   static unsigned devSaved; unsigned dv = remote_devices_version(); if (dv != devSaved) { devSaved = dv; settings_save_devices(); } }   // a phone was paired, or the list changed
        return 0;
    case WM_CLOSE:
        if (G.closeMin && !G.quitting) { ShowWindow(h, SW_MINIMIZE); return 0; }   // the close button minimizes (Settings)
        DestroyWindow(h); return 0;
    case WM_MOUSEMOVE: {
        G.lastAct = GetTickCount64();
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
        if (G.dragId == H_SLIDER) { set_slider_from_x(G.dragArg, x); InvalidateRect(h, 0, FALSE); return 0; }
        if (G.dragId == H_SCROLL) { scroll_to_thumb(y); clamp_scroll(); InvalidateRect(h, 0, FALSE); return 0; }
        if (G.dragId == H_OV_ITEM) { ov_drag_item(x); InvalidateRect(h, 0, FALSE); return 0; }
        if (G.dragId == H_PAD_ITEM) { pad_drag(x, y); InvalidateRect(h, 0, FALSE); return 0; }
        if (G.dragId == H_OV_DRAG) { ov_drag_place(x, y); InvalidateRect(h, 0, FALSE); return 0; }
        if (G.dragId == H_FAN_PT) { drag_point(G.dragArg, x, y); InvalidateRect(h, 0, FALSE); return 0; }
        if (G.dragId == H_MSI_PT) { msi_drag(G.dragArg, y); InvalidateRect(h, 0, FALSE); return 0; }
        int arg = 0; bool en = false, hand = false; int id = hit_at(x, y, &arg, &en, &hand);
        if (!en) id = 0;
        if (id != U.hoverId || arg != U.hoverArg) { U.hoverId = id; U.hoverArg = arg; InvalidateRect(h, 0, FALSE); }
        bool inPlot = G.tab == T_TEMPS && x >= G.tempPlot.left && x <= G.tempPlot.right && y >= G.tempPlot.top && y <= G.tempPlot.bottom;
        bool wasIn = G.mouseX >= 0 && G.tab == T_TEMPS && G.mouseX >= G.tempPlot.left && G.mouseX <= G.tempPlot.right && G.mouseY >= G.tempPlot.top && G.mouseY <= G.tempPlot.bottom;
        G.mouseX = x; G.mouseY = y;
        { ULONGLONG now = GetTickCount64(); if (inPlot || wasIn || now - G.lastMoveInv >= 33) { G.lastMoveInv = now; InvalidateRect(h, 0, FALSE); } }   // about 30 repaints a second while the mouse moves; easing carries on by its own timer
        TRACKMOUSEEVENT t = {sizeof(TRACKMOUSEEVENT), TME_LEAVE, h, 0}; TrackMouseEvent(&t);
        return 0; }
    case WM_MOUSELEAVE: G.mouseX = G.mouseY = -1; U.hoverId = 0; InvalidateRect(h, 0, FALSE); return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        G.lastAct = GetTickCount64(); g_kbOn = false;
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp), arg = 0; bool en = false, hand = false;
        int id = hit_at(x, y, &arg, &en, &hand);
        if (id && en) on_click(id, arg, x, y);
        else if (G.qFocus || G.profOpen) { G.qFocus = false; G.profOpen = false; InvalidateRect(h, 0, FALSE); }
        else if (G.tab == T_FANS && G.fanPt >= 0) { G.fanPt = -1; InvalidateRect(h, 0, FALSE); }
        return 0; }
    case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        if (G.dragId == H_PAD_ITEM) pad_changed();   // a moved control is saved once it's let go
        if (G.dragId == H_SLIDER) { G.dragId = 0; if (g_padIniDirty) { g_padIniDirty = false; pad_changed(); } if (g_mapIniDirty) { g_mapIniDirty = false; map_changed(); } G.dragId = H_SLIDER; }
        if (G.dragId) { G.dragId = 0; if (m == WM_LBUTTONUP) ReleaseCapture(); InvalidateRect(h, 0, FALSE); }
        return 0;
    case WM_MOUSEWHEEL: {
        G.lastAct = GetTickCount64();
        int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (U.hoverId == H_SLIDER) { nudge_slider(U.hoverArg, d > 0 ? 1 : -1); InvalidateRect(h, 0, FALSE); return 0; }
        if (!rail_mode() && G.mouseX < nav_w()) { G.sbScroll -= d * S(60) / 120; sb_clamp(); InvalidateRect(h, 0, FALSE); return 0; }
        G.scroll[G.tab] -= d * S(60) / 120; clamp_scroll(); InvalidateRect(h, 0, FALSE);
        return 0; }
    case WM_CHAR:
        if (G.profOpen && wp == VK_ESCAPE) { G.profOpen = false; InvalidateRect(h, 0, FALSE); return 0; }
        if (G.profEdit >= 0 && G.tab == T_PLAY) {   // renaming a controller profile
            int k = G.profEdit;
            if (wp == VK_BACK) { if (G.profBufN) G.profBuf[--G.profBufN] = 0; }
            else if (wp == VK_RETURN) { if (G.profBufN) { wcopy(G.prof[k].name, PADPROF_NAME, G.profBuf); prof_save_ini(k); } G.profEdit = -1; }
            else if (wp == VK_ESCAPE) G.profEdit = -1;
            else if (wp >= 32 && wp != 127 && G.profBufN < PADPROF_NAME - 2) { G.profBuf[G.profBufN++] = (wchar_t)wp; G.profBuf[G.profBufN] = 0; }
            InvalidateRect(h, 0, FALSE); return 0;
        }
        if (G.senFocus && G.tab == T_SENSORS) {   // the sensor filter
            if (wp == VK_BACK) { if (G.senQN) G.senQ[--G.senQN] = 0; }
            else if (wp == VK_RETURN) G.senFocus = false;
            else if (wp == VK_ESCAPE) { if (G.senQN) { G.senQN = 0; G.senQ[0] = 0; } else G.senFocus = false; }
            else if (wp >= 32 && wp != 127 && G.senQN < 44) { G.senQ[G.senQN++] = (wchar_t)wp; G.senQ[G.senQN] = 0; }
            InvalidateRect(h, 0, FALSE); return 0;
        }
        if (G.chatFocus && G.tab == T_PLAY) {   // a chat line to the viewer
            if (wp == VK_BACK) { if (G.chatN) G.chat[--G.chatN] = 0; }
            else if (wp == VK_RETURN) { if (G.chatN) { remote_play_chat(G.chat); G.chatN = 0; G.chat[0] = 0; } }
            else if (wp == VK_ESCAPE) G.chatFocus = false;
            else if (wp >= 32 && wp != 127 && G.chatN < 150) { G.chat[G.chatN++] = (wchar_t)wp; G.chat[G.chatN] = 0; }
            InvalidateRect(h, 0, FALSE); return 0;
        }
        if (G.qFocus) {
            if (wp == VK_BACK) { if (G.qN) G.q[--G.qN] = 0; }
            else if (wp == VK_RETURN) { for (int pg = 0; pg < NT; pg++) if (G.qN && search_hit(pg)) { search_go(pg); break; } }
            else if (wp == VK_ESCAPE) { G.qN = 0; G.q[0] = 0; G.qFocus = false; }
            else if (wp >= 32 && G.qN < 40) { G.q[G.qN++] = (wchar_t)wp; G.q[G.qN] = 0; }
            InvalidateRect(h, 0, FALSE);
        }
        return 0;
    case WM_KEYDOWN: {
        G.lastAct = GetTickCount64();
        if ((G.qFocus || G.chatFocus || G.senFocus || G.profEdit >= 0) && wp != VK_TAB) return 0;   // typing goes to the search box or the email field
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        if (ctrl && wp == 'F') { G.qFocus = true; G.profOpen = false; G.railFly = 0; InvalidateRect(h, 0, FALSE); return 0; }
        if (wp == VK_TAB && !ctrl) { kb_tab(shift ? -1 : 1); InvalidateRect(h, 0, FALSE); return 0; }
        if (g_kbOn && g_kbId == H_SLIDER && (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN)) {   // a focused slider: arrows move it one step
            nudge_slider(g_kbArg, (wp == VK_RIGHT || wp == VK_UP) ? 1 : -1); InvalidateRect(h, 0, FALSE); return 0; }
        if (g_kbOn && g_kbId != H_SLIDER && (wp == 0x20 || wp == VK_RETURN)) {
            for (int i = 0; i < U.hitN; i++) if (U.hit[i].id == g_kbId && U.hit[i].arg == g_kbArg && kb_eligible(U.hit[i])) {
                on_click(g_kbId, g_kbArg, (U.hit[i].r.left + U.hit[i].r.right) / 2, (U.hit[i].r.top + U.hit[i].r.bottom) / 2); break; }
            InvalidateRect(h, 0, FALSE); return 0;
        }
        if (g_kbOn && wp == VK_ESCAPE) { g_kbOn = false; InvalidateRect(h, 0, FALSE); return 0; }
        if (wp == VK_TAB && ctrl) { G.tab = next_page(G.tab, shift ? -1 : 1); G.fanPt = -1; sample(0, true); InvalidateRect(h, 0, FALSE); return 0; }
        if (G.tab == T_FANS && G.fanPt >= 0 && G.fanDraft[G.fanGpu].mode == FAN_CURVE && (wp == VK_LEFT || wp == VK_RIGHT || wp == VK_UP || wp == VK_DOWN)) {
            int step = shift ? 5 : 1; FanCurve& c = G.fanDraft[G.fanGpu].curve; int i = G.fanPt;
            move_point(i, c.t[i] + (wp == VK_RIGHT ? step : wp == VK_LEFT ? -step : 0), c.p[i] + (wp == VK_UP ? step : wp == VK_DOWN ? -step : 0));
            InvalidateRect(h, 0, FALSE); return 0;
        }
        int view = view_h();
        if (wp == VK_NEXT) G.scroll[G.tab] += view * 9 / 10; else if (wp == VK_PRIOR) G.scroll[G.tab] -= view * 9 / 10;
        else if (wp == VK_HOME) G.scroll[G.tab] = 0; else if (wp == VK_END) G.scroll[G.tab] = 1 << 28;
        else if (wp == VK_DOWN) G.scroll[G.tab] += S(40); else if (wp == VK_UP) G.scroll[G.tab] -= S(40);
        else if (wp == VK_ESCAPE && G.fanPt >= 0) G.fanPt = -1;
        else return 0;
        clamp_scroll(); InvalidateRect(h, 0, FALSE);
        return 0; }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p; GetCursorPos(&p); ScreenToClient(h, &p);
            int arg = 0; bool en = false, hand = false; int id = hit_at(p.x, p.y, &arg, &en, &hand);
            SetCursor(LoadCursorW(0, id && en && hand ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_POWERBROADCAST:
        if (wp == PBT_APMRESUMEAUTOMATIC) for (int i = 0; i < G.gpuN; i++) G.fanLastSet[i] = -2;   // re-send fan speeds after sleep
        return TRUE;
    default:
        if (m && m == G.msgTaskbarCreated) {   // Explorer restarted: its icons are gone
            if (G.trayIcon) tray_add(h, WM_TRAY, G.inst, L"OSOVR");
            G.alIcon = false; G.trayTemp = false;   // alerts put theirs back on the next tick
            return 0;
        }
        break;
    case WM_DEVICECHANGE: storage_rescan(); return TRUE;   // a drive may have arrived or left
    case WM_QUERYENDSESSION: return TRUE;
    case WM_ENDSESSION: if (wp) { taskbar_stop(); overlay_stop(); fps_stop(); remote_stop(); playhost_stop(); restore_all(); if (G.sio.state == 1) sio_ini_clear(); fg_clean_exit(); fg_parent_close(); if (G.bootGuardTick) ini_put(L"startup", L"pending", 0); } return 0;   // a normal shutdown isn't a crash
    case WM_DESTROY:
        taskbar_stop(); overlay_stop(); fps_stop(); funnel_shutdown(); remote_stop(); alerts_stop(); playhost_stop(); ini_put_str(L"play", L"changedDisplay", L"");
        if (G.ovDirty) settings_save_overlay();
        if (G.trayIcon || G.trayTemp || G.alIcon) tray_remove(h);
        restore_all(); settings_save_app(); KillTimer(h, 1); sp_pin_restore(); proc_release_all(); nvml_close(); vt_close(); cpu_counters_close();
        if (G.bootGuardTick) ini_put(L"startup", L"pending", 0);   // closed normally: the startup profile didn't crash anything
        lap_stop(); fw_sensors_stop(); storage_stop(); health_stop(); net_stop(); cpu_energy_close(); gpu_engine_close();
        if (G.sio.state == 1) { full_sio_restore_all(G.sio); sio_ini_clear(); }
        if (G.full.state == FS_ON) msi_restore_original();   // an MSI laptop's fan mode and curve go back to what they were
        full_stop();   // also lets a running memory-module read finish cleanly
        fg_clean_exit(); fg_parent_close();   // the fans are back: the guardian has nothing to do
        PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

// ======================================================================= startup
typedef UINT (WINAPI *GetDpiForSystem_t)(void);
typedef HRESULT (WINAPI *DwmSetWindowAttribute_t)(HWND, DWORD, LPCVOID, DWORD);

static bool has_arg(const wchar_t* arg) { const wchar_t* c = GetCommandLineW(); return c && wfind_ci(c, arg) != 0; }

// ---- the fan guardian (fanguard.h). Parent: tell it which fans and clocks are changed, once a second (and after every click).
// Guardian: hand them back. What a clean restore needs, once the parent is gone, is kept in settings.ini:
//   [fg_dirty]      gpuclk (bit per card), pl, amd, pow, lap   -> OSOVR changed it and has not handed it back
//   [clk_gpu]       c<i> m<i> p<i>: the card's offsets and power limit from before OSOVR changed anything this run
//   [fg_cpu_base]   the power plan's processor settings from the start of the run
//   [amd_original]  PBO scalar, Curve Optimizer, stock PPT/TDC and the EDC in force
//   [lap_original]  the laptop's firmware mode from before the first change (the maker's own code)
//   [msi_original], [sio_original], [gpu_fans]: the fan paths from before
static u32 g_fgSeen;
static int g_mk[5];   // what [fg_dirty] holds (0 gpuclk, 1 pl, 2 amd, 3 pow, 4 lap)
static const wchar_t* const MK_KEY[5] = { L"gpuclk", L"pl", L"amd", L"pow", L"lap" };
static void mk_set(int i, int v) { if (g_mk[i] == v) return; g_mk[i] = v; ini_put(L"fg_dirty", MK_KEY[i], v); }
static void kn(wchar_t* b, wchar_t c, int i) { WB w(b, 8); w.c(c).u((u64)i); }
struct GpuBase { int core, mem; u32 pow; bool have; };
static GpuBase g_gb[MAX_GPUS];
static void rs_gpu_card(int i) {   // back to the journaled start-of-run values
    if (!gpu_tune_ok(i)) return;
    GpuInfo& g = G.gpu[i]; wchar_t kc[8], km[8], kp[8]; kn(kc, 'c', i); kn(km, 'm', i); kn(kp, 'p', i);
    int core = ini_int(L"clk_gpu", kc, 0), mem = ini_int(L"clk_gpu", km, 0); u32 pow = (u32)ini_int(L"clk_gpu", kp, 0);
    if (g.canOffsets) nv_set_offsets(g, core, mem);
    if (g.canPower && pow) nv_set_power(g, pow);
    nv_lock_reset(g);
    G.lockApplied[i] = 0; G.aCore[i] = G.dCore[i] = core; G.aMem[i] = G.dMem[i] = mem; if (pow) G.aPow[i] = G.dPow[i] = pow;
}
static void rs_gpu(unsigned mask) {
    for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) if (mask & (1u << i)) rs_gpu_card(i);
    mk_set(0, 0);
}
// At start, with the cards read and before the values are taken as "from before": finish what a run that ended badly left, then journal this run's start.
static void gpu_clocks_begin() {
    unsigned mask = (unsigned)ini_int(L"fg_dirty", L"gpuclk", 0);
    if (mask && G.os.elevated && g_evClocks) rs_gpu(mask);
    ini_put(L"fg_dirty", L"gpuclk", 0); g_mk[0] = 0;
    for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) {
        if (!gpu_ctl(G.gpu[i]) || !gpu_tune_ok(i)) continue;
        GpuLive l; mem_zero(&l, sizeof l); gpu_sample(G.gpu[i], l, GL_ALL);
        GpuBase& b = g_gb[i]; b.core = l.coreOff; b.mem = l.memOff; b.pow = l.powerLimitMW ? l.powerLimitMW : G.gpu[i].powDefMW; b.have = true;
        wchar_t kc[8], km[8], kp[8]; kn(kc, 'c', i); kn(km, 'm', i); kn(kp, 'p', i);
        ini_put(L"clk_gpu", kc, b.core); ini_put(L"clk_gpu", km, b.mem); ini_put(L"clk_gpu", kp, (i64)b.pow);
    }
}
static unsigned gpu_clock_mask() {
    unsigned m = 0;
    for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) {
        if (!g_gb[i].have || !gpu_tune_ok(i)) continue;
        const GpuBase& b = g_gb[i];
        bool d = G.aCore[i] != b.core || G.aMem[i] != b.mem || (G.gpu[i].canPower && G.aPow[i] && G.aPow[i] != b.pow) || G.lockApplied[i] || (G.tune.phase && G.tune.gpu == i);
        if (d) m |= 1u << i;
    }
    return m;
}
// Windows power plan: the processor settings from the start of the run.
static CpuPower g_powBase; static bool g_powBaseOk;
static void pow_base_capture() {
    if (!G.os.elevated) return;
    if (ini_int(L"fg_dirty", L"pow", 0) && g_evClocks) { CpuPower w; cpu_snap_load(L"fg_cpu_base", w); CpuPower cur; mem_zero(&cur, sizeof cur); cpu_power_read(cur); for (int i = 0; i < CP_COUNT; i++) w.have[i] = w.have[i] && cur.have[i]; cpu_power_write(w); }
    ini_put(L"fg_dirty", L"pow", 0); g_mk[3] = 0;
    cpu_power_read(G.cpuPow); g_powBase = G.cpuPow; g_powBaseOk = true; cpu_snap_save(L"fg_cpu_base", g_powBase);
}
static bool pow_differs() {
    if (!g_powBaseOk) return false;
    for (int i = 0; i < CP_COUNT; i++) if (g_powBase.have[i] && G.cpuPow.have[i] && (g_powBase.ac[i] != G.cpuPow.ac[i] || g_powBase.dc[i] != G.cpuPow.dc[i])) return true;
    return false;
}
static void rs_pow() {   // child: a fresh copy
    CpuPower w; cpu_snap_load(L"fg_cpu_base", w); CpuPower cur; mem_zero(&cur, sizeof cur); cpu_power_read(cur);
    for (int i = 0; i < CP_COUNT; i++) w.have[i] = w.have[i] && cur.have[i];
    cpu_power_write(w); ini_put(L"fg_dirty", L"pow", 0);
}
// Intel limits: the first value is in [cpu_limits] (original = before the first change, applied = what OSOVR wrote).
static bool pl_changed() { return full_on() && G.full.haveLimits && G.full.origLimitRaw && G.full.limitRaw != G.full.origLimitRaw; }
static void rs_pl() {   // full mode running; full_begin has matched origLimitRaw to the journal
    if (G.full.state != FS_ON || !G.full.haveLimits || !ini_int(L"fg_dirty", L"pl", 0)) return;
    u64 applied = ini_hex(L"cpu_limits", L"applied");
    if (G.full.origLimitRaw && G.full.limitRaw == applied && G.full.limitRaw != G.full.origLimitRaw) {
        if (full_write_limit_raw(G.full, G.full.origLimitRaw) == 0) { ini_put_hex(L"cpu_limits", L"applied", G.full.limitRaw); pl_draft_from_current(); }
    }
    ini_put(L"fg_dirty", L"pl", 0); g_mk[1] = 0;
}
// AMD: PBO scalar, Curve Optimizer and stock PPT/TDC. The SMU can't be read back for limits, so the journal holds the values to send.
static bool amd_states(bool* s, bool* c, bool* l) {
    *s = G.scalarOrig && G.scalarNow && G.scalarNow != G.scalarOrig;
    *c = G.coKnown && G.coNow != G.coOrig;
    *l = G.stockPpt && G.smuApplied;
    return *s || *c || *l;
}
static void amd_journal(bool s, bool c, bool l) {
    static u64 sig; u64 n = (s ? 1u : 0u) | (c ? 2u : 0u) | (l ? 4u : 0u);
    n = n * 1000003u + (u32)G.scalarOrig; n = n * 1000003u + (u32)G.coOrig; n = n * 1000003u + (u32)G.stockPpt; n = n * 1000003u + (u32)G.stockTdc; n = n * 1000003u + (u32)G.edc;
    if (n == sig && g_mk[2]) return;
    sig = n;
    ini_put(L"amd_original", L"fam", G.cpu.family); ini_put(L"amd_original", L"model", G.cpu.model);
    ini_put(L"amd_original", L"hasS", s ? 1 : 0); ini_put(L"amd_original", L"scalar", G.scalarOrig);
    ini_put(L"amd_original", L"hasC", c ? 1 : 0); ini_put(L"amd_original", L"co", G.coOrig);
    ini_put(L"amd_original", L"hasL", l ? 1 : 0); ini_put(L"amd_original", L"ppt", G.stockPpt); ini_put(L"amd_original", L"tdc", G.stockTdc); ini_put(L"amd_original", L"edc", G.edc);
    mk_set(2, 1);
}
static void rs_amd() {   // full mode running on an AMD processor
    if (!ini_int(L"fg_dirty", L"amd", 0)) return;
    if (!G.cpu.isAmd || G.full.state != FS_ON) return;
    SmuLimitSet set = smu_limit_set(G.cpu.family, G.cpu.model);
    if (!set.ok || (u32)ini_int(L"amd_original", L"fam", 0) != G.cpu.family || (u32)ini_int(L"amd_original", L"model", 0) != G.cpu.model) { mk_set(2, 0); ini_put(L"fg_dirty", L"amd", 0); return; }
    wchar_t why[200]; int bad = 0;
    if (ini_int(L"amd_original", L"hasS", 0) && full_amd_scalar_set(G.full, G.cpu.family, G.cpu.model, ini_int(L"amd_original", L"scalar", 1), why, 200) != 0) bad = 1;
    if (ini_int(L"amd_original", L"hasC", 0) && full_amd_co_set_all(G.full, G.cpu.family, G.cpu.model, ini_int(L"amd_original", L"co", 0), why, 200) != 0) bad = 1;
    if (ini_int(L"amd_original", L"hasL", 0) && full_amd_limits_apply(G.full, G.cpu.family, G.cpu.model, ini_int(L"amd_original", L"ppt", 0), ini_int(L"amd_original", L"tdc", 0), ini_int(L"amd_original", L"edc", 0), why, 200) != 0) bad = 1;
    if (!bad) { ini_put(L"fg_dirty", L"amd", 0); g_mk[2] = 0; }
}
// Laptop firmware mode: the base is the mode in force the last time OSOVR had not touched it.
static int g_lapBase = -1;   // the maker's own code
static unsigned lap_flag() {
    if (!G.lapOn) return 0;
    LapView v; lap_view(v);
    if (v.state != LAPS_OK || v.cur < 0 || v.cur >= v.modeN) return 0;
    int nat = v.mode[v.cur].native;
    if (v.autoEngaged) lap_touch();
    if (!g_lapTouched) { g_lapBase = nat; return 0; }
    if (g_lapBase < 0) return 0;
    if (nat == g_lapBase) {   // back where it was (give a request on its way a few seconds to land before believing it)
        if (!v.autoEngaged && !v.busy && ++g_lapTouchT > 4) g_lapTouched = false;
        return 0;
    }
    g_lapTouchT = 0;
    if (g_mk[4] != 1) { ini_put(L"lap_original", L"native", g_lapBase); ini_put(L"lap_original", L"vendor", G.lapVendor); mk_set(4, 1); }
    return FG_LAP;
}
static bool rs_lap_send() {   // lap_init has run and the state is OK
    LapView v; lap_view(v); int nat = ini_int(L"lap_original", L"native", -9999); if (nat == -9999) return false;
    for (int k = 0; k < v.modeN; k++) if (v.mode[k].native == nat) { if (v.cur == k) return true; return lap_set_mode(k) != 0; }
    return false;
}
static void rs_lap_child() {   // a fresh copy: bring up the laptop worker, send the mode, wait for it to land
    int vendor = ini_int(L"lap_original", L"vendor", -1); if (vendor < 0 || !ini_int(L"fg_dirty", L"lap", 0)) return;
    lap_init(true, vendor, false);
    LapView v; int st = LAPS_STARTING;
    for (int i = 0; i < 100; i++) { lap_view(v); st = v.state; if (st != LAPS_STARTING) break; Sleep(100); }
    if (st != LAPS_OK || !rs_lap_send()) { lap_stop(); return; }
    int nat = ini_int(L"lap_original", L"native", -9999);
    for (int i = 0; i < 80; i++) { Sleep(100); lap_view(v); if (!v.busy && v.cur >= 0 && v.cur < v.modeN && v.mode[v.cur].native == nat) { ini_put(L"fg_dirty", L"lap", 0); break; } }
    lap_stop();
}

static unsigned fg_manual_flags() {
    unsigned f = 0;
    for (int i = 0; i < G.gpuN; i++) if (gpu_fan_ok(i) && G.fanLastSet[i] >= 0) f |= FG_GPU;
    if (G.sio.state == 1) for (int k = 0; k < 8; k++) if (G.sio.origSaved[k]) f |= FG_SIO;
    if (g_msiOwn) f |= FG_MSI;
    f |= lap_flag();
    if (!G.os.elevated) return 0;
    unsigned gm = gpu_clock_mask();
    if (gm) f |= FG_CGPU;
    mk_set(0, (int)gm);
    if (pl_changed()) f |= FG_CPL;
    mk_set(1, pl_changed() ? 1 : 0);
    bool s, c, l;
    if (G.cpu.isAmd && amd_states(&s, &c, &l)) { f |= FG_CAMD; amd_journal(s, c, l); } else if (g_mk[2]) { mk_set(2, 0); }
    if (pow_differs()) { f |= FG_CPOW; mk_set(3, 1); } else mk_set(3, 0);
    if (!g_evFans) f &= ~FG_FANS;
    if (!g_evClocks) f &= ~FG_CLOCKS;
    return f;
}
// Once after start: if the last run ended with fans or clocks changed and nothing handed them back (OSOVR and its guardian both ended), do it now.
static void fans_recover_start() {
    static bool gpuDone, fullDone, lapDone;
    if (!G.os.elevated) { gpuDone = fullDone = lapDone = true; return; }   // without administrator rights nothing could have been set, and nothing can be undone
    if (!gpuDone && G.gpuN) {
        gpuDone = true;
        if (g_evFans && ini_int(L"gpu_fans", L"dirty", 0)) { for (int i = 0; i < G.gpuN; i++) fans_to_card(i); ini_put(L"gpu_fans", L"dirty", 0); g_gpuFanMark = false; }
    }
    if (!fullDone && G.full.state == FS_ON) {
        fullDone = true;
        if (g_evFans) {
            if (ini_int(L"msi_original", L"dirty", 0)) msi_restore_original();
            if (ini_int(L"sio_original", L"dirty", 0)) sio_scan();
        }
        if (g_evClocks) { rs_pl(); rs_amd(); }
        else { ini_put(L"fg_dirty", L"pl", 0); ini_put(L"fg_dirty", L"amd", 0); }
    }
    if (!lapDone) {
        if (!G.lapOn) lapDone = true;
        else { LapView v; lap_view(v); if (v.state != LAPS_STARTING) {
            lapDone = true;
            if (ini_int(L"fg_dirty", L"lap", 0)) { if (g_evFans && v.state == LAPS_OK) { if (rs_lap_send()) ini_put(L"fg_dirty", L"lap", 0); } else if (!g_evFans) ini_put(L"fg_dirty", L"lap", 0); }
        } }
    }
}
static void fanguard_tick() {
    fg_parent_update(G.exePath, fg_manual_flags());
    u32 rs = fg_parent_restored();
    if (rs != g_fgSeen) {   // the guardian saw this program freeze and handed everything back: take the fans again, and show the clocks as they now are
        g_fgSeen = rs;
        for (int i = 0; i < G.gpuN; i++) { G.fanLastSet[i] = -1; G.fanSt[i].applied = -1; }
        for (int k = 0; k < 8; k++) { G.sioLast[k] = -1; G.sioSt[k].applied = -1; if (G.sio.origSaved[k]) sio_ini_store(k); }
        g_msiOwn = false;   // the controller went back to what it held before OSOVR touched it
        if (g_evClocks) {
            for (int i = 0; i < G.gpuN && i < MAX_GPUS; i++) if (g_gb[i].have && gpu_tune_ok(i)) { G.aCore[i] = G.dCore[i] = g_gb[i].core; G.aMem[i] = G.dMem[i] = g_gb[i].mem; if (g_gb[i].pow) G.aPow[i] = G.dPow[i] = g_gb[i].pow; G.lockApplied[i] = 0; }
            if (G.full.state == FS_ON && G.full.origLimitRaw) { G.full.limitRaw = G.full.origLimitRaw; pl_draft_from_current(); }
            if (G.scalarOrig) G.scalarNow = G.scalarOrig;
            if (G.coKnown) G.coNow = G.coOrig;
            G.smuApplied = false;
            if (g_powBaseOk) { cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow; }
        }
        g_lapTouched = false;
        for (int i = 0; i < 5; i++) g_mk[i] = -1;   // the guardian cleared its markers: write them again if something is still changed
    }
}
static void fg_rewrite_markers() { for (int i = 0; i < 5; i++) g_mk[i] = -1; }   // the guardian's markers are written again at the next tick, from what is still changed
static void fg_clean_exit() { for (int i = 0; i < 5; i++) { ini_put(L"fg_dirty", MK_KEY[i], 0); g_mk[i] = 0; } }   // a normal exit keeps the settings, so nothing is left to hand back
static void fg_hand_back(unsigned flags) {   // runs in the guardian: a fresh copy of the program with nothing read yet
    os_collect(G.os);
    if (!G.os.elevated) return;
    ev_load();   // the checkboxes can change while it waits
    if (!g_evFans) flags &= ~FG_FANS;
    if (!g_evClocks) flags &= ~FG_CLOCKS;
    if (!flags) return;
    if (flags & (FG_GPU | FG_CGPU)) {
        G.gpuN = gpu_collect(G.gpu, MAX_GPUS); for (int i = 0; i < MAX_GPUS; i++) G.fanLastSet[i] = -1;
        if (flags & FG_GPU) for (int i = 0; i < G.gpuN; i++) fans_to_card(i);
        if (flags & FG_CGPU) rs_gpu((unsigned)ini_int(L"fg_dirty", L"gpuclk", 0));
    }
    if (flags & FG_CPOW) rs_pow();
    if (flags & FG_LAP) rs_lap_child();
    if (flags & (FG_SIO | FG_MSI | FG_CPL | FG_CAMD)) {
        cpu_collect(G.cpu); G.driverMode = 2; full_begin();
        if (G.full.state == FS_ON) {
            if (flags & FG_SIO) { full_sio_probe(G.full, G.sio); if (G.sio.state == 1) sio_put_back_saved(); }
            if (flags & FG_MSI) msi_restore_original();
            if (flags & FG_CPL) rs_pl();
            if (flags & FG_CAMD) rs_amd();
        }
        full_stop();
    }
}
static int fanguard_main() {
    GetModuleFileNameW(0, G.exePath, MAX_PATH);
    wchar_t dir[MAX_PATH]; dir[0] = 0; SHGetFolderPathW(0, CSIDL_LOCAL_APPDATA, 0, 0, dir);
    { WB w(G.iniPath, MAX_PATH); w.s(dir).s(L"\\osovr\\settings.ini"); }
    ev_load();
    const wchar_t* c = GetCommandLineW(); const wchar_t* at = c ? wfind_ci(c, L"--fanguard ") : 0; if (!at) return 1;
    at += 11; unsigned pid = 0, hint = 0; while (*at >= '0' && *at <= '9') pid = pid * 10 + (unsigned)(*at++ - '0');
    while (*at == ' ') at++; while (*at >= '0' && *at <= '9') hint = hint * 10 + (unsigned)(*at++ - '0');
    { wchar_t o[MAX_PATH]; if (fg_origin(o, MAX_PATH)) full_set_home(o); }   // running from a copy: the PawnIO modules are beside the original
    return pid ? fg_child_main(pid, fg_hand_back, hint) : 1;
}

static int app_main() {
    if (has_arg(L"--fanguard-hop")) return fg_hop_main();   // starts the guardian apart from this program's process tree, then ends
    if (has_arg(L"--fanguard")) return fanguard_main();   // the second copy that watches the first (no window, no crash dialog)
    crash_init(APP_VERSION, restore_all);   // first, so even a crash while reading hardware is reported
    crash_step("startup");
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    G.inst = GetModuleHandleW(0);
    if (has_arg(L"--crash-test")) { crash_step("crash test requested"); *(volatile int*)(usize)8 = 1; }   // checks the crash reporter
    // --startup-test (used by the CrashReport collector): start fully, show the window, then exit with 42.
    // It skips the single-instance check so an already open copy doesn't change the result.
    bool startupTest = has_arg(L"--startup-test");
    if (!startupTest && !has_arg(L"--viatask") && !has_arg(L"--logon") && launch_task_handoff()) return 0;   // the installer's launch task opens it elevated; see sysopts.h
    if (!startupTest) {
        G.mutex = CreateMutexW(0, FALSE, L"Local\\osovr");
        if (GetLastError() == 183) { MessageBoxW(0, L"OSOVR is already running.", APP_NAME, MB_OK); return 0; }
    }
    GetModuleFileNameW(0, G.exePath, MAX_PATH);
    wchar_t dir[MAX_PATH]; dir[0] = 0;
    SHGetFolderPathW(0, CSIDL_LOCAL_APPDATA, 0, 0, dir);
    {   // the app used to be called osovr: carry its settings, history and logs over to the new folder once
        wchar_t oldDir[MAX_PATH]; WB ow(oldDir, MAX_PATH); ow.s(dir).s(L"\\osovr");
        wchar_t newDir[MAX_PATH]; WB nw(newDir, MAX_PATH); nw.s(dir).s(L"\\osovr");
        if (GetFileAttributesW(newDir) == 0xFFFFFFFFUL && GetFileAttributesW(oldDir) != 0xFFFFFFFFUL) MoveFileExW(oldDir, newDir, 0);
    }
    { WB w(G.iniPath, MAX_PATH); w.s(dir).s(L"\\osovr"); CreateDirectoryW(G.iniPath, 0); w.s(L"\\settings.ini"); }

    crash_step("read Windows info"); os_collect(G.os);
    crash_step("read processor"); cpu_collect(G.cpu); sp_init();
    crash_step("read mainboard and memory"); board_collect(G.board);
    G.dell = wfind_ci(G.board.sysMfr, L"Dell") || wfind_ci(G.board.sysMfr, L"Alienware");
    G.thermalAsked = -1; G.bs.curProf = -1; G.bs.lastSetErr = -1;
    th_reset(G.th); G.thStart = GetTickCount64(); GetLocalTime(&G.thStartLocal); G.tempRange = 1; G.mouseX = G.mouseY = -1;
    crash_step("read graphics cards"); G.gpuN = gpu_collect(G.gpu, MAX_GPUS);
    hw_release_scratch();
    mem_sample(G.mem);
    crash_step("read GPU live data");
    gpu_clocks_begin();
    for (int i = 0; i < G.gpuN; i++) {
        G.fanLastSet[i] = -1; G.fanSt[i].applied = -1;
        if (!gpu_ctl(G.gpu[i])) continue;
        gpu_sample(G.gpu[i], G.gl[i], GL_ALL);
        G.aCore[i] = G.dCore[i] = G.gl[i].coreOff; G.aMem[i] = G.dMem[i] = G.gl[i].memOff;
        G.aPow[i] = G.dPow[i] = G.gl[i].powerLimitMW ? G.gl[i].powerLimitMW : G.gpu[i].powDefMW;
    }
    G.fanPt = -1; G.tab = T_CPU;
    crash_step("load settings"); settings_load();
    {   // a laptop: the chassis says notebook (or says nothing and Windows reports a battery); the maker decides what the firmware offers
        SYSTEM_POWER_STATUS ps; mem_zero(&ps, sizeof ps); bool bat = GetSystemPowerStatus(&ps) && ps.BatteryFlag != 128 && ps.BatteryFlag != 255;
        G.lapVendor = lap_vendor(G.board.sysMfr, G.board.boardMfr);
        G.lapOn = lap_chassis_is_laptop(G.board.chassis) || (G.board.chassis == 0 && bat);
        lap_init(G.lapOn, G.lapVendor, G.lapAuto);
    }
    pow_base_capture();
    {   const BoardInfo& b = G.board;
        G.hhDetected = hh_known_handheld(b.sysMfr, b.sysProduct, b.boardMfr, b.boardProduct);
        if (G.hhDetected) wcopy(G.hhName, 64, b.sysProduct[0] ? b.sysProduct : b.boardProduct);
        if (ini_int(L"app", L"handheld", -1) == -1 && G.hhDetected) { G.handheld = true; settings_save_app(); }   // first run on a handheld
    }
    { DWORD n = 64; if (!GetComputerNameW(G.pcName, &n)) wcopy(G.pcName, 64, L"This PC"); }
    G.bootTask = ini_int(L"startup", L"task", 0) != 0;
    G.bootProfile = ini_int(L"startup", L"profile", -1);
    if (G.bootProfile < 0 || G.bootProfile >= SPROF_N || !G.sprof[G.bootProfile].used) G.bootProfile = -1;
    G.bootAuto = autostart_get() || G.bootTask;
    G.atLogon = has_arg(L"--logon");
    if (G.driverMode == 2) full_begin();
    crash_step("read power plan"); cpu_power_read(G.cpuPow); G.cpuDraft = G.cpuPow; cpu_orig_load();
    crash_step("safe-mode guard"); guard_init();
    for (int i = 0; i < G.gpuN; i++) if (G.fanSet[i].mode != FAN_AUTO && !G.os.elevated) {
        WB m(G.fanMsg, 360); m.s(L"Your saved fan curve is paused: the app needs administrator rights to control fans."); G.fanMsgKind = 0;
    }
    crash_step("open performance counters"); cpu_counters_open();
    crash_step("create window");

    HMODULE user = GetModuleHandleW(L"user32.dll");
    auto gds = (GetDpiForSystem_t)GetProcAddress(user, "GetDpiForSystem");
    set_dpi(gds ? (int)gds() : 96);

    WNDCLASSEXW wc; mem_zero(&wc, sizeof wc);
    wc.cbSize = sizeof wc; wc.style = CS_DBLCLKS; wc.lpfnWndProc = wndproc; wc.hInstance = G.inst;
    wc.hCursor = LoadCursorW(0, IDC_ARROW); wc.lpszClassName = L"osovr";
    wc.hIcon = (HICON)LoadImageW(G.inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(11), GetSystemMetrics(12), LR_DEFAULTCOLOR);
    wc.hIconSm = (HICON)LoadImageW(G.inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(49), GetSystemMetrics(50), LR_DEFAULTCOLOR);
    RegisterClassExW(&wc);

    RECT wa = {0, 0, 1920, 1080}; SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int w = imin(S(1180), wa.right - wa.left), hgt = imin(S(800), wa.bottom - wa.top);
    HWND h = CreateWindowExW(0, wc.lpszClassName, APP_TITLE, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                             wa.left + (wa.right - wa.left - w) / 2, wa.top + (wa.bottom - wa.top - hgt) / 2, w, hgt, 0, 0, G.inst, 0);
    if (!h) return 1;
    if (HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", 0, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (auto set = (DwmSetWindowAttribute_t)GetProcAddress(dwm, "DwmSetWindowAttribute")) {
            BOOL on = TRUE;
            if (set(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &on, sizeof on) != 0) set(h, 19, &on, sizeof on);
            // Windows 11: title bar and border in the window-border colour (older Windows ignores these).
            COLORREF caption = C_DESK, border = C_DESK, title = C_INK;
            set(h, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof caption);
            set(h, 34 /* DWMWA_BORDER_COLOR */, &border, sizeof border);
            set(h, 36 /* DWMWA_TEXT_COLOR */, &title, sizeof title);
        }
    }
    if (G.startMin && !startupTest) {   // Settings: start minimized (to the taskbar, or to the notification area)
        if (!G.minTaskbar && (G.trayIcon = tray_add(h, WM_TRAY, G.inst, L"OSOVR")) != false) G.minimized = true;
        else ShowWindow(h, SW_SHOWMINNOACTIVE);
    } else { ShowWindow(h, SW_SHOWNORMAL); UpdateWindow(h); }
    if (startupTest) return 42;
    set_half_timer();
    if (G.tbOn) taskbar_start(h, WM_TBSTRIP, G.tbMask);
    if (G.ov.on) ov_push();
    if (G.rmOn) { remote_start(); remote_set_discover(G.rmDiscover, G.rmTrust); settings_save_remote(); }
    else G.rmOn = false;
    crash_step("running");
    MSG msg;
    while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}

extern "C" unsigned long long __security_cookie;
// Picks this run's stack-cookie value (time, cycle counter, a stack address and the ASLR'd image address mixed through
// SHA-256), then runs the program. No stack protector here: the cookie changes while this function is live.
extern "C" __attribute__((no_stack_protector)) void Entry() {
    unsigned long long seed[5];
    seed[0] = GetCurrentProcessId() * 2654435761ULL; seed[1] = GetTickCount64(); seed[2] = __builtin_ia32_rdtsc();
    seed[3] = (unsigned long long)(void*)&seed; seed[4] = (unsigned long long)(void*)&Entry;
    u8 d[32]; sha256(seed, sizeof seed, d);
    unsigned long long c = 0; for (int i = 0; i < 8; i++) c = (c << 8) | d[i];
    c &= 0x0000FFFFFFFFFFFFULL; if (!c) c = 0x2B992DDFA232ULL;   // top 16 bits clear, as MSVC's runtime does
    __security_cookie = c;
    ExitProcess((UINT)app_main());
}
