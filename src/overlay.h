// The game overlay: counters (frames per second, temperatures, usage, network) in a corner of the screen,
// over games in windowed, borderless and full-screen modes. Like NVIDIA FrameView's current overlay it's a
// window of its own, see-through and click-through, never part of the game: nothing is loaded into the
// game. On graphics cards and drivers with multi-plane overlays (MPO), Windows shows the game and the
// overlay as separate layers, so the game keeps its fastest way of showing frames. Games in exclusive full
// screen (older Direct3D 9, or with fullscreen optimizations turned off) don't let any window show over
// them. overlay_win.cpp: the window and its thread; ovparse.h: layout and drawing; fps.h: frame rate.
#pragma once
#include "ovparse.h"

enum { OVST_OFF, OVST_SHOWN, OVST_HOTKEY_HIDDEN, OVST_WAITING_FULLSCREEN, OVST_FAILED };
struct OverlayStatus {
    int state;
    bool exclusive;            // the program in front is in exclusive full screen (Windows won't show the overlay)
    bool hotkeyOk;             // Ctrl+Shift+O was free to register
    int x, y, w, h;            // where it is, in screen pixels
    unsigned fgPid;            // the program in front
    bool fpsOk; float fps;     // its frame rate, when known
};

// UI thread.
void overlay_apply(const OvSettings& s);   // starts, changes or stops the overlay
void overlay_feed(const OvFeed& f);        // each update: temperatures, usage, network (frames per second are read by the overlay itself)
void overlay_status(OverlayStatus& s);
void overlay_stop();
// The overlay drawn for the Overlay tab's preview, with the same code and fonts.
bool overlay_preview(const OvSettings& s, const OvFeed& f, float scale, OvImage& im, OvLayout& L);
// Draws a premultiplied picture onto a DC (the tab's preview).
void overlay_blit(void* dc, const OvImage& im, int x, int y);
// The same, shrunk to w x h (the position editor's miniature screen).
void overlay_blit_scaled(void* dc, const OvImage& im, int x, int y, int w, int h);
// OSOVR's own fonts (Jersey 25, Press Start 2P), loaded for this process only.
void overlay_fonts_load();
