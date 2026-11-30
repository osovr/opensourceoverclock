// The live screen view's own pipeline: one background thread captures the monitor and encodes it with OSOVR's own H.264 encoder (avcenc.h,
// its slices spread over a few worker threads) as fast as 60 frames a second while somebody is watching, and keeps the newest 64 encoded frames.
// A request from the phone just collects whatever it hasn't got yet, in one go. livepipe_win.cpp.
#pragma once
#include "util.h"
#include "screen.h"

struct LpInfo {
    int w, h, cw, ch, mon, monN, srcW, srcH; u64 first, last; int count; bool resync; int err;   // err: 0 none, 501 no memory for the encoder, 503 can't capture
    int fps, capMs10, encMs10, threads, qp; bool running; int codec, av1Level;                                       // how the PC is doing: frames made in the last second, times in tenths of a ms
};
// Every request calls this: what to produce (monitor, widest picture, kilobits a second) and that somebody is still watching; starts the thread if it
// isn't running. key = the viewer needs a key frame (it just started, or missed something).
// codec: 0 H.264, 1 OSOVR's own AV1 (av1enc.h, 120 frames a second); the viewer asks for what its browser can decode.
void lp_ask(int mon, int w, int kbps, bool key, int codec);
// Copies the frames with sequence number > `after` into out as repeated { u32 length (little endian), u8 key (0 or 1), the Annex B bytes }.
// When `after` isn't continuous with what is kept (a new viewer, or one that fell far behind) it starts at the newest key frame instead and sets info.resync.
// Returns the byte count (0: nothing new; info still says what the stream looks like, and info.err why there is none).
int lp_fetch(u64 after, u8* out, int cap, LpInfo& info);
