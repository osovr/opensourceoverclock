// Frames per second of the program in front, from Windows' graphics events (ETW), the way PresentMon reads
// them: nothing is added to the game. Needs administrator rights (or the Performance Log Users group), like
// any real-time event trace. fps_win.cpp: one background thread; the counting is in fpsparse.h.
#pragma once
#include "util.h"

enum { FPSS_OFF, FPSS_STARTING, FPSS_ON, FPSS_NEED_ADMIN, FPSS_FAILED };
void fps_start();                         // any thread; starts listening if it isn't
void fps_stop();
int fps_state(unsigned* err);             // FPSS_*; err: the Windows error when it failed
unsigned fps_events();                    // present events seen since it started (any program) — a diagnostic
bool fps_get(unsigned pid, float& fps);   // the program's frames per second over the last second
void fps_remote(bool on);                 // the phone dashboard wants frame times: keeps listening even when the overlay stops
// Frame times of the program in front (or the one presenting most recently): the last frames' lengths in ms
// (oldest first, up to max), the count of frames so far (seq), and the rate. False when nothing is presenting.
bool fps_frametimes(float* ms, int max, int* n, unsigned long long* seq, float* fps);
// The same, and which program (its process number) the frames belong to, so a play session can be told apart from the next.
bool fps_frametimes_pid(float* ms, int max, int* n, unsigned long long* seq, float* fps, unsigned* pid);
