// Remote monitoring: a small web server on this PC, so a phone (or a script, or Prometheus) on the
// same network can see its readings. Off until it's turned on in Settings. Every request needs the access
// key, which reaches the phone inside the QR code. It answers only on networks Windows calls Private (or a
// domain network), plus Tailscale, and only to local addresses. It is read only, with one exception: when "Fan control from the dashboard" is switched on in Settings, POST /api/fan sets
// the graphics card's fans (never through the public Tailscale Funnel link).
//   /             the phone dashboard (res/dash.html)
//   /api/live     this PC's readings as JSON (?k=KEY, or "Authorization: Bearer KEY"); &h=1 adds history
//   /metrics      the same in the Prometheus text format
//   POST /api/act?do=profile&v=1|power&v=0..2|overlay&v=0..1|compact|lock|sleep|restart&c=1|shutdown&c=1|abort   one-tap actions (same key; off unless allowed in OSOVR)
//   GET /api/ft (frame times), /api/procs (top programs), /api/audio (volumes); POST /api/proc?do=kill|suspend|resume&pid=&ct=, /api/vol?t=master|game|discord&v=0..100,
//   /api/pin (check); fans, power actions and program actions also need &p=PIN (the 4 digits shown on this PC)
//   GET /api/screen?mon=0&w=1280&q=70&p=PIN[&h=HASH]   one JPEG of a monitor (off unless "Screen view" is on in OSOVR; never through the public link)
//   POST /api/fan?gpu=0&mode=auto|fixed|curve&pct=60   fan control (same key; off unless allowed in OSOVR)
// remote_win.cpp: one background thread does all of it.
#pragma once
#include "live.h"
#include "dashparse.h"
#include "peerproto.h"

enum { RS_OFF, RS_STARTING, RS_ON, RS_PAUSED, RS_FAILED };
enum { RP_BASE = 8770, RP_TRIES = 10 };   // port 8770, or the next free one up to 8779

struct RemoteStatus {
    int state, port;
    bool ipOk; u8 ip[4]; wchar_t adapter[64];   // the address phones use: an adapter on a private network
    bool tsOk; u8 tsIp[4];                        // a Tailscale address, for away from home
    int privateN;                                 // adapters on a private network
    wchar_t why[320];                             // RS_PAUSED, RS_FAILED: why
    u32 served, refused;                          // requests answered; refused (wrong key, address not allowed)
    u64 lastTick; u8 lastPeer[4];                 // the last answered request on the network: when (GetTickCount64), from where
    u32 linkServed; u64 linkTick;                 // requests through the public link (Tailscale Funnel), the last one
    u64 screenTick, inputTick; u8 screenPeer[4];             // the last screen-view picture sent (GetTickCount64, 0 never) and to whom
};

// UI thread.
void remote_start();                         // starts the thread
void remote_stop();
bool remote_running();
void remote_feed(const LiveSnap& s);         // each update; also kept for the history
void remote_status(RemoteStatus& s);
struct FanCmd { int gpu, mode, pct; int hasCurve, ct[5], cp[5]; };       // mode: 0 auto, 1 fixed, 2 curve
bool remote_take_fan(FanCmd& c);
struct ActCmd { int kind, v; };              // LA_* (live.h)
bool remote_take_act(ActCmd& c);             // UI thread: the next one-tap action from the dashboard, if any (they queue, in order)             // UI thread: a fan request from the dashboard, if one is waiting (latest wins)
bool remote_fps_wanted();                    // the dashboard asked for frame times in the last 20 seconds (the UI thread starts and stops the trace)
void remote_pin(char* out);                  // the 8-digit PIN (9 chars with the end) that guards actions; shown next to the QR code
void remote_new_pin();                       // a new PIN (also clears a lockout)
// LAN discovery: off by default. On, this PC sends and listens for a small broadcast so other OSOVR PCs here
// show up by name; "trust" additionally puts this PC's own access key in that broadcast, so a phone already
// paired with a trusting PC can read this one too, without scanning its code. Peers are only ever read over
// a direct request the phone itself makes to that peer's own server (same key check as anywhere else); this
// PC never relays another PC's data.
void remote_set_discover(bool on, bool trust);
struct RemotePeer { u8 ip[4]; int port; wchar_t name[32]; char key[48]; bool haveKey; bool pair; u64 ageMs; };
// Paired phones and PCs. Each has its own id and key, so one can be removed without touching the rest. The app keeps the
// list in settings.ini (sealed) and saves whenever remote_devices_version() changes.
struct DevRec { char id[9]; char key[30]; char name[24]; u64 created; };    // created: milliseconds since 1970
struct DevInfo { char id[9]; char name[24]; u64 created; u64 seenAgoMs; bool seen; };
void remote_devices_load(const DevRec* r, int n);        // at startup, before remote_start
int remote_devices_dump(DevRec* out, int cap);           // for saving
int remote_devices(DevInfo* out, int cap);               // for showing
bool remote_revoke(const char* id);                      // that device can't log in any more
void remote_revoke_all();
unsigned remote_devices_version();                       // changes whenever the list or the metrics token changes
bool remote_enroll_code(char* out, int* secsLeft);       // the one-use code in the QR code: made fresh when there is none, or it was used or expired
// A phone that showed a valid QR code waits here until someone at the PC approves it. One at a time; it expires after two minutes.
struct PendInfo { bool have; char name[24]; u8 ip[4]; char match[5]; int secsLeft; };
bool remote_pending(PendInfo& out);                      // UI thread: is a phone waiting for approval (and not yet asked about)
void remote_pending_answer(bool approve);                // Allow or Deny
void remote_enroll_reset();                              // throws the current code away
void remote_metrics_token(char* out);                    // read-only token for Prometheus (/metrics only); made on first use
void remote_set_metrics_token(const char* t);
const char* remote_cert_fp();                // this PC's certificate fingerprint, to compare on the phone
int remote_audit(AuditEv* out, int cap);      // newest first: who did what recently
int remote_peers(RemotePeer* out, int cap);   // UI thread: a snapshot of who's been seen recently
// Random bytes from Windows' generator (for the access key and the ntfy topic).
bool sys_random(void* out, int n);

// ---- game streaming (the Play page's session; remote_win.cpp, the engine is gamestream.h)
#include "gamestream.h"
struct PlayChat { bool mine; wchar_t text[160]; u64 tick; };   // mine: typed on this PC
struct PlayStatus { bool active, hw, ctl; u8 peer[4]; char dev[24]; u64 since; int kbps, sentKbps, rtt, mon; u32 chatSeq; GsInfo gs; int aw, ah, lossPm; };   // aw x ah: the viewer's screen when it asked to match its shape (0: it didn't); lossPm: bytes sent again, per mille
void remote_play_status(PlayStatus& s);
int remote_play_take_profile();                          // a controller profile the viewer asked for (0-4), once; -1 none
void remote_play_stop();                                  // ends the session (the viewer sees why)
void remote_play_chat(const wchar_t* text);               // a chat line from this PC to the viewer
int remote_play_chat_lines(PlayChat* out, int cap);       // the recent chat, oldest first
