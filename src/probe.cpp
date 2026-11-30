// Start-up test program. Does nothing except exit with code 42, which proves Windows managed to start it.
// Built in several copies that differ from each other in exactly one exe header value, so the crash info
// collector can tell which value a PC's Windows rejects. With PROBE_ALL_IMPORTS it also imports one
// function from every system DLL the app uses.
#include "win.h"

extern "C" void Entry() {
#ifdef PROBE_ALL_IMPORTS
    void* volatile keep[6];
    keep[0] = (void*)&GetTickCount64;
    keep[1] = (void*)&MessageBoxW;
    keep[2] = (void*)&BitBlt;
    keep[3] = (void*)&AlphaBlend;
    keep[4] = (void*)&RegCloseKey;
    keep[5] = (void*)&ShellExecuteW;
    ExitProcess(keep[0] && keep[5] ? 42 : 43);
#else
    ExitProcess(42);
#endif
}
