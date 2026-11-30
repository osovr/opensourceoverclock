// What the phone dashboard's third page needs from Windows: the programs using the most processor and memory
// (with Suspend and Kill) and the volume sliders. All of it is called from the remote server's thread.
// proc_win.cpp, audio_win.cpp.
#pragma once
#include "dashparse.h"

bool proc_top(ProcList& out, bool quick = false);   // quick: never waits (on the first look it takes the first pass and says no; the next call has a share)
//                          // top programs by processor and by memory; processor share is since the last call
enum { PACT_OK, PACT_GONE, PACT_PROTECTED, PACT_REFUSED };
int  proc_act(int act, u32 pid, u64 ct);               // PA_KILL / PA_SUSPEND / PA_RESUME; ct guards against a reused process number
void proc_release_all();                               // resume everything this program suspended (at exit)
bool audio_state(AudioState& a);                       // master volume, the program in front's, Discord's
bool audio_set(int target, int pct);                   // AV_MASTER / AV_GAME / AV_DISCORD, 0..100
