// Game streaming's engine (gamestream_win.cpp): captures a monitor on the graphics card (desktop duplication), scales it and turns it
// into NV12 there too (the video processor), and encodes it with the graphics card's own encoder through Media Foundation (AV1, else
// HEVC, else H.264, whichever the viewer can decode). The PC's sound is captured as it plays (WASAPI loopback). Input from the viewer
// goes in as mouse and keyboard (SendInput), and a gamepad as a virtual Xbox 360 controller when the ViGEmBus driver is installed,
// otherwise as keys and mouse. The session code in remote_win.cpp sends what this makes and passes on what the viewer sends.
#pragma once
#include "util.h"
#include "playproto.h"

struct GsCfg { int mon, w, fps, kbps; u32 codecs; bool audio, cursor; };   // codecs: bit (1 << PC_*) for each the viewer can decode
struct GsInfo {
    bool running, hw, audioOn, vigem; int codec, w, h, fps, kbps, mon, monN, srcW, srcH, encMs10, capMs10, padN;
    wchar_t enc[64];    // the encoder's name, e.g. "NVIDIA AV1 Encoder MFT"
    wchar_t why[200];   // when the graphics card path isn't running: why (the session then falls back to OSOVR's own encoder)
};
void gs_start(const GsCfg& c);   // starts, or changes the settings of, the capture and encoder thread (and the audio thread)
void gs_stop();                  // stops both and lets the virtual controllers go
void gs_key();                   // the next frame is a key frame (a viewer joined, or lost a frame)
void gs_bitrate(int kbps);       // a new target bit rate, applied to the running encoder without restarting it
HANDLE gs_event();               // set when a new video frame, audio packet or pointer change is ready
// The oldest video frame newer than `after`. When `after` is too old (the viewer fell far behind) it jumps to the newest key frame.
// Returns its length (0: nothing new), with its sequence number, whether it is a key frame, and its capture time (microseconds).
int gs_video(u32 after, u8* out, int cap, u32& seq, bool& key, u64& us, int& codec, int& w, int& h);
int gs_audio(u32 after, u8* out, int cap, u32& seq, u64& us, int& rate);   // 16-bit stereo samples, about 10 ms a packet
bool gs_cursor(int& x, int& y, bool& vis, u32& shapeSeq);                  // the pointer in stream pixels; shapeSeq changes with its shape
int gs_shape(u8* rgba, int cap, int& w, int& h, int& hx, int& hy);         // the pointer's picture (w * h * 4 bytes)
void gs_info(GsInfo& i);
void gs_input(const PmIn& e, int mon);   // one input from the viewer (already checked by pm_parse_input)
void gs_release_input();                 // lets go of every key, button and pad the viewer was holding
struct GsProbe { int state; bool has[3]; wchar_t name[3][64]; bool vigem; };   // state 1 looking, 2 done; has/name by PC_* codec
void gs_probe(GsProbe& out);             // the graphics card's hardware encoders and the virtual controller driver (looked for once, in the background)
