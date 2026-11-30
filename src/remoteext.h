#pragma once
// What the dashboard's media, event log and file drop pages need from Windows. Each lives in its own *_win.cpp;
// remote_win.cpp only routes requests to them.
#include "win.h"
#include "mediaparse.h"

// ---- media (media_win.cpp): now playing and transport controls, through Windows' media session API, which is
// reached by a short Windows PowerShell script (no raw WinRT calls). A background thread keeps a cached copy; the
// server never waits on PowerShell.
void media_want();                                              // the dashboard is looking: keep the cache fresh for a few seconds
void media_art_error(char* out, int cap);   // why the last cover picture couldn't be made (JSON-safe), empty if it could
void media_last_error(char* out, int cap);   // why the last ask of Windows failed (JSON-safe text), empty if it didn't
bool media_state(char* out, int cap, u64& ageMs, char* artKey, int keyCap);   // the cached state object (JSON), false if none yet
bool media_art(char* out, int cap, const char* key);            // the cached cover art object, if it is for that track
bool media_command(int kind, long long ms);                     // queue a command (ms: the position for MD_SEEK)
void media_stop();
// ---- event log (events_win.cpp)
bool events_json(OB& b);                                        // recent critical and error entries, failed sign-ins; false if the log can't be read

// ---- file drop (drop_win.cpp): one folder, "OSOVR drop" in the user's profile folder
enum { DROP_NAME_CAP = 100 };
static const u64 DROP_MAX_BYTES = 100ull * 1024 * 1024 * 1024;   // 100 GB; uploads and downloads stream, nothing is held in memory
bool drop_list(OB& b);                                          // the folder's files as JSON
bool drop_name(const char* utf8, wchar_t* out, int cap);        // a safe file name, or false
bool drop_path(const wchar_t* name, wchar_t* out, int cap, bool part);   // folder + name (name + ".part" while arriving), folder created
HANDLE drop_open_read(const wchar_t* name, u64& size);          // 0 if there is no such file
bool drop_delete(const wchar_t* name);
void drop_mark(const wchar_t* fullPath);                        // mark a received file as from the network (Zone.Identifier), so SmartScreen still warns about programs
