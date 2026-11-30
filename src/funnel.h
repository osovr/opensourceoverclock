// Share outside your network: a public https link to the phone dashboard through Tailscale Funnel, so
// someone who isn't on your network can open it with nothing installed. OSOVR runs Tailscale's own
// command line (from C:\Program Files\Tailscale) hidden: "tailscale funnel --bg <port>" to turn it on,
// "tailscale funnel --https=443 off" to turn it off, and the status commands to see where things stand.
// It never replaces something else this PC already shares at that address. The key is still needed:
// Funnel only carries the requests to OSOVR's server, which checks them as usual.
// funnel_win.cpp: one background thread; the parsing is in funnelparse.h.
#pragma once
#include "util.h"

enum { FN_OFF, FN_STARTING, FN_NO_TAILSCALE, FN_SIGNED_OUT, FN_APPROVE, FN_ON, FN_TAKEN, FN_FAILED };
struct FunnelStatus {
    int state;
    wchar_t url[160];          // FN_ON: https://<name>.<tailnet>.ts.net/
    wchar_t approve[200];      // FN_APPROVE: Tailscale's page to allow Funnel (and https) for your account
    u32 approveSeq;            // bumps with each new approval link (the UI opens it once)
    wchar_t why[220];          // FN_SIGNED_OUT, FN_TAKEN, FN_FAILED: in plain words
    bool fresh;                // turned on just now (a brand-new address can take minutes to work)
    u64 onTick;                // when it came on (GetTickCount64)
};

// UI thread.
void funnel_set(bool on, int port);   // what's wanted: on for the server's port, or off; the worker gets there
void funnel_retry();                  // try again now (after signing in, approving, or a failure)
void funnel_status(FunnelStatus& s);
void funnel_shutdown();               // closing: turns off what OSOVR turned on (a few seconds at most)
