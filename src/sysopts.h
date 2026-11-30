// Settings that touch Windows itself: starting with Windows, and the notification-area icon used when the
// window is minimized to the notification area instead of the taskbar.
#pragma once

// True when OSOVR is in the current user's Run list (HKEY_CURRENT_USER, so no administrator rights).
bool autostart_get();
// Adds or removes the Run entry that starts exePath at sign-in. Returns false if Windows refused.
bool autostart_set(const wchar_t* exePath, bool on);
// The elevated sign-in task that starts OSOVR with --logon (Windows Task Scheduler, task "OSOVR").
// Used for a startup profile, because applying CPU and GPU settings needs administrator rights, which the
// Run entry doesn't give. Creating or removing it needs OSOVR to run as administrator. Returns 0 when it
// worked, otherwise schtasks' exit code (or -1 when it couldn't run).
int logon_task_set(const wchar_t* exePath, bool on);
// The installer makes a task "OSOVR Launch" that starts OSOVR with administrator rights and no prompt, and sets
// HKLM\SOFTWARE\OSOVR\LaunchTask. When that is set, this copy isn't elevated, no other copy is running and the user
// hasn't chosen driver-free mode, this runs the task and returns true (the caller then exits). So a shortcut or a
// pinned icon can point at opensourceoverclock.exe itself and keep its own icon. False: carry on starting normally.
bool launch_task_handoff();
// Secrets kept in settings.ini (the access key, the Discord webhook, the alert topic) are sealed with Windows' own
// per-user protection (DPAPI), so the file alone, copied elsewhere or read by another account, shows nothing usable.
bool secret_seal(const wchar_t* plain, wchar_t* out, int cap);     // "dpapi:" + hex; false if it can't be sealed
// Opens a sealed value. A value that isn't sealed (an older settings file) is returned as it is, and legacy is set.
bool secret_open(const wchar_t* stored, wchar_t* out, int cap, bool* legacy);
// Puts an icon by the clock. Clicking it (or double-clicking) sends `msg` to the window.
bool tray_add(void* hwnd, unsigned msg, void* instance, const wchar_t* tip);
void tray_remove(void* hwnd);
// A Windows notification from the notification-area icon (a toast on Windows 10 and 11). Adds the icon first
// when haveIcon is false, or when it went missing (Explorer restarted). level: 0 info, 1 warning, 2 error.
// Returns -1 if Windows didn't take it, 0 if it went to the icon that was there, 1 if the icon was added for it.
int tray_notify(void* hwnd, unsigned msg, void* instance, bool haveIcon, const wchar_t* title, const wchar_t* text, int level);
