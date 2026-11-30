// What game streaming does to this PC while a viewer plays (playhost_win.cpp), all on the UI thread:
//   - Resolution matching: the streamed monitor switches to the mode closest to the viewer's screen shape, and back after.
//   - A blank screen: a black window over the streamed monitor that the capture leaves out, so the phone still sees the game.
//   - Wake-on-LAN readiness: whether Windows lets the network adapter wake this PC, and turning that on.
#pragma once
#include "util.h"

enum { PHM_OFF, PHM_WAITING, PHM_ON, PHM_NOFIT, PHM_FAILED };          // resolution matching
enum { PHB_OFF, PHB_ON, PHB_UNSUPPORTED };                             // the blank screen
struct PlayHostStatus {
    int match; int fromW, fromH, toW, toH, hz; long err;               // PHM_*; the mode before and the one in force; ChangeDisplaySettingsEx's answer
    int blank;                                                         // PHB_*
    wchar_t dev[32];                                                   // the display whose mode was changed (empty: none), for putting it back after a crash
};
// Once a second. active: someone is streaming monitor mon; aw x ah: their screen (0: they didn't ask to match).
void playhost_tick(bool active, int mon, int aw, int ah, bool match, bool blank);
void playhost_status(PlayHostStatus& s);
void playhost_stop();                                                  // puts everything back (OSOVR closing)
void playhost_restore(const wchar_t* dev);                             // the display's saved mode again (after a crash left it changed)

enum { PHW_UNKNOWN, PHW_CHECKING, PHW_ARMED, PHW_NOT_ARMED, PHW_FAILED };
void playhost_wake_check(const wchar_t* adapter);                      // asks Windows in the background (powercfg)
void playhost_wake_arm(const wchar_t* adapter);                        // "allow this device to wake the computer" (needs administrator)
int playhost_wake_state(wchar_t* msg, int cap);                        // PHW_*; what powercfg said when it failed
