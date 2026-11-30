// The phone's screen view (phase 1): one JPEG of a monitor per request. screen_win.cpp grabs the monitor with GDI,
// scales it down, draws the mouse pointer on it and encodes it with jpegenc.h. Only ever reached through
// GET /api/screen, which needs the access key and the PIN, the "Screen view" switch in OSOVR, and never answers
// through the public link.
#pragma once
#include "util.h"

enum { SCR_MON_MAX = 8, SCR_CAP = 3 * 1024 * 1024 };
struct ScreenMon { int x, y, w, h; bool primary; };
struct ScreenFrame { int w, h, srcW, srcH, mon, monN; u32 hash; int cw, ch; };   // w x h is the coded size; cw x ch (live view only) the part of it that is the picture, the rest being black padding up to a multiple of 16
int screen_monitors(ScreenMon* out, int cap);   // the connected monitors, the primary one first
// Grabs monitor `mon` (0 = the primary) scaled to at most maxW wide (never enlarged), as a JPEG of the given quality (1..100).
// Returns the byte count; 0 when the picture is the same as the one whose hash is prevHash (nothing is written); -1 when it can't be grabbed
// (the PC is locked, or showing the sign-in or an administrator prompt, which no program can capture) or the picture didn't fit.
int screen_grab(int mon, int maxW, int quality, u32 prevHash, u8* out, int cap, ScreenFrame& f);
// The live (video) view: the same grab, but as raw BGRA for the H.264 encoder. A monitor no wider than maxW (at most 1920) is taken pixel for pixel
// (sharp text), a wider one is area-averaged down; either way the coded size is padded up to multiples of 16 (f.cw x f.ch is the picture).
// Called from one thread only (the live view's own). Returns 1 with *bgra set (valid until the next grab), 0 when the picture is the same as prevHash, -1 when it can't be grabbed.
int screen_grab_bgra(int mon, int maxW, u32 prevHash, const u8** bgra, ScreenFrame& f);
// The phone's remote control: injects the events (inputparse.h) as mouse and keyboard input, the pointer positions being relative to monitor `mon`.
// Returns how many events went in. Windows refuses to feed a program running as administrator when OSOVR isn't one, and the sign-in screen.
struct InEv;
int screen_input(int mon, const InEv* ev, int n);
void screen_release();                          // frees the still picture's working buffer (nobody is watching)
void screen_live_release();                     // frees the live view's capture surface and buffer (from the live view's own thread)
