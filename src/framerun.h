// Per-game frame-time history file (Windows side). See frame.h.
#pragma once
#include "frame.h"
enum { FRAME_KEEP = 300 };
int frame_file_load(FrameRec* out, int max);   // oldest first; only the newest `max` kept
bool frame_file_append(const FrameRec& r);
void frame_file_clear();
void frame_proc_name(unsigned pid, char* out, int cap);   // the program's file name, made safe for the history line
