// Laptop firmware controls (Dell, ASUS, Lenovo; MSI and HP are only recognised), with no maker app installed.
// Every WMI call runs on one background thread, so slow firmware never stalls the window. See laptopparse.h
// for what each maker offers and what isn't reachable.
#pragma once
#include "laptopparse.h"

enum { LAPS_STARTING, LAPS_OK, LAPS_ABSENT, LAPS_DENIED, LAPS_UNSUPPORTED };   // UNSUPPORTED: the maker is known but OSOVR has no way in
struct LapView {
    bool laptop; int vendor; int state;
    LapMode mode[LAP_MODES]; int modeN; int cur;   // the modes on offer, and the index of the one in force (-1 unknown)
    bool chargeOk;                                 // a charge limit can be read and set
    int charge;                                    // 100 no limit, 1..99 limit in percent, 0 the firmware's own limit (Lenovo), -1 unknown
    bool chargeFixed;                              // the firmware picks the level, so the switch only turns it on or off
    bool busy; int lastErr;                        // a change is on its way; the last change worked (0), failed (1), none yet (-1)
    bool autoOn, autoEngaged;                      // Auto mode on game launch: switched on, and a game is in front right now
};

// UI thread, once after settings load. laptop: the chassis says notebook. autoOn: the saved Auto switch.
void lap_init(bool laptop, int vendor, bool autoOn);
void lap_view(LapView& v);
int  lap_set_mode(int idx);          // index into LapView.mode; returns a request ID, 0 if not queued
int  lap_set_charge(int percent);    // 100 removes the limit; anything below turns it on
void lap_set_auto(bool on);
void lap_watch(bool on);   // whether anything shows the firmware's mode right now (the worker reads it more often then)
bool lap_is_laptop();                // as given to lap_init
// Tabs that show the mode want the Dell reader running at its normal pace.
void lap_stop();                     // exit: a game mode left on is put back to the quiet one
