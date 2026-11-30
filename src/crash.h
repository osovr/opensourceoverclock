// Crash reports. On an unhandled exception the app writes a plain-text report (exception, registers, call
// stack, loaded modules, recent steps) to the CrashReport folder next to the exe, or to
// %LOCALAPPDATA%\osovr\CrashReport when that folder can't be written, runs the cleanup callback
// (fans back to the card, untested GPU settings undone) and tells the user where the report is.
#pragma once

typedef void (*CrashCleanup)();
void crash_init(const wchar_t* appVersion, CrashCleanup cleanup);
// Remembers one of the last few things the app did, for the report. `what` must be a string literal.
void crash_step(const char* what, long long arg = 0);
