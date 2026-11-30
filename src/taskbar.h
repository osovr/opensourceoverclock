// Taskbar stats: live tiles inside the Windows taskbar, left of the notification area (taskbar_win.cpp).
// The strip runs on its own small thread with its own window, so the main window can be busy, minimized or
// hidden in the notification area without the taskbar noticing. The main thread reads the values on its
// usual timer (only the sections that are showing) and hands them over with taskbar_feed.
#pragma once
#include "tbparse.h"

// Messages the strip posts to the main window (msg given to taskbar_start); wParam is one of these.
enum { TBM_OPEN = 1, TBM_OFF = 2, TBM_MASK = 3 };   // TBM_MASK: lParam is the new section mask

void taskbar_start(HWND mainWnd, UINT msg, u32 sections);   // shows the strip (starts its thread)
void taskbar_stop();                                       // removes it, and gives Windows 10's task list its room back
bool taskbar_running();
void taskbar_set_sections(u32 sections);
void taskbar_feed(const TbFeed& f);
void taskbar_set_style(const TbStyle& s);   // opacity and colours; redraws at once when running

// What the strip is doing, for Settings and the report.
enum { TBS_OFF, TBS_WAITING, TBS_NO_TASKBAR, TBS_INSIDE, TBS_OVER, TBS_HIDDEN_SIDE, TBS_HIDDEN_FULLSCREEN, TBS_FAILED };
struct TbStatus { int state, err; bool win11; u32 shown; int x, y, w, h; };   // x, y: in the taskbar (inside) or on the screen (over)
void taskbar_status(TbStatus& out);

// Cheap readings for the strip, called on the main thread. Each returns false until it has two samples.
bool tb_cpu_load(float& pct);                // all processors, from GetSystemTimes
bool tb_disk_active(float& pct);             // the busiest physical disk's active time
bool tb_net_rates(double& down, double& up); // every hardware network adapter together, bytes per second
