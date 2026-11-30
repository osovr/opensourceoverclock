// Now playing and transport controls for the dashboard, through Windows' media session API
// (Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager). That API is WinRT, which OSOVR has no
// runtime for, so a short Windows PowerShell 5.1 script (the one built into Windows) makes the calls by class name and
// prints one line of JSON. Nothing here guesses at interface layouts. A background thread runs the script, because
// PowerShell takes a few hundred milliseconds to start and the web server must never wait on it; the server only reads
// the cached copy. The thread works only while a dashboard has asked in the last few seconds.
#include "win.h"
#include "remoteext.h"

struct SecAttr_ { DWORD n; void* sd; BOOL inherit; };
struct StartInfo_ {   // STARTUPINFOW, 104 bytes on x64
    DWORD cb; LPWSTR reserved, desktop, title; DWORD x, y, w, h, xChars, yChars, fill, flags; WORD show, reserved2; BYTE* reserved3;
    HANDLE in, out, err;
};
struct ProcInfo_ { HANDLE process, thread; DWORD pid, tid; };
static_assert(sizeof(StartInfo_) == 104, "STARTUPINFOW");

// The script. $mode/$a/$v are set by a header line written from validated values (never from request text).
static const char SCRIPT[] =
"$ProgressPreference='SilentlyContinue';$ErrorActionPreference='Stop';[Console]::OutputEncoding=[Text.Encoding]::UTF8;"
"try{"
"Add-Type -AssemblyName System.Runtime.WindowsRuntime;"
"$null=[Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager,Windows.Media.Control,ContentType=WindowsRuntime];"
"$at=[System.WindowsRuntimeSystemExtensions].GetMethods()|?{$_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'}|select -First 1;"
"function Aw($op,$t,$ms=6000){$k=$at.MakeGenericMethod($t).Invoke($null,@($op));if(-not $k.Wait($ms)){throw 'timeout'};$k.Result};"
"$M=[Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager];"
"$mgr=Aw ($M::RequestAsync()) $M;"
"$P=[Windows.Media.Control.GlobalSystemMediaTransportControlsSessionMediaProperties];"
"$s=$mgr.GetCurrentSession();$all=@($mgr.GetSessions());"
"if($null -eq $s -and $all.Count -eq 0){'{\"none\":true}';exit};"
"$bs=-1;$best=$s;"
"$dbg='';foreach($c in (@($s)+$all)){if($null -eq $c){continue};try{$q=Aw ($c.TryGetMediaPropertiesAsync()) $P 1500;$dbg+=([string]$c.SourceAppUserModelId)+'/'+[int]$c.GetPlaybackInfo().PlaybackStatus+'/'+([string]$q.Title).Length+' ';$sc=0;if(-not [string]::IsNullOrEmpty($q.Title)){$sc+=2};if([int]$c.GetPlaybackInfo().PlaybackStatus -eq 4){$sc+=4};if($sc -gt $bs){$bs=$sc;$best=$c};if($bs -ge 6){break}}catch{$dbg+='err '}};"
"$s=$best;if($null -eq $s){'{\"none\":true}';exit};"
"if($mode -eq 'cmd'){"
" if($a -eq 'toggle'){$r=Aw ($s.TryTogglePlayPauseAsync()) ([bool])}"
" elseif($a -eq 'play'){$r=Aw ($s.TryPlayAsync()) ([bool])}"
" elseif($a -eq 'pause'){$r=Aw ($s.TryPauseAsync()) ([bool])}"
" elseif($a -eq 'next'){$r=Aw ($s.TrySkipNextAsync()) ([bool])}"
" elseif($a -eq 'prev'){$r=Aw ($s.TrySkipPreviousAsync()) ([bool])}"
" elseif($a -eq 'stop'){$r=Aw ($s.TryStopAsync()) ([bool])}"
" elseif($a -eq 'seek'){$r=Aw ($s.TryChangePlaybackPositionAsync([int64]($v*10000))) ([bool])};"
" '{\"none\":false,\"done\":'+$r.ToString().ToLower()+'}';exit};"
"$p=Aw ($s.TryGetMediaPropertiesAsync()) $P;"
"if($mode -eq 'art'){"
" $th=$p.Thumbnail;if($null -eq $th){$ap=[string]$s.SourceAppUserModelId;if($ap -notmatch 'chrome|edge|firefox|opera|brave'){'{\"art\":null,\"why\":\"no cover art from '+$ap+'\"}';exit};"
" $w=Get-Process -ErrorAction SilentlyContinue|?{$_.MainWindowHandle -ne 0 -and $_.ProcessName -match 'chrome|msedge|firefox|opera|brave'}|select -First 1;if($null -eq $w){'{\"art\":null,\"why\":\"no browser window found\"}';exit};"
" Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition 'using System;using System.Drawing;using System.Drawing.Imaging;using System.IO;using System.Runtime.InteropServices;public class NfW{struct R{public int L,T,Rt,B;}[DllImport(\"user32.dll\")]static extern bool GetWindowRect(IntPtr h,out R r);[DllImport(\"user32.dll\")]static extern bool PrintWindow(IntPtr h,IntPtr dc,uint f);public static string Cap(IntPtr h){R r;if(!GetWindowRect(h,out r))return null;int w=r.Rt-r.L,hh=r.B-r.T;if(w<50||hh<50||w>8000||hh>8000)return null;using(Bitmap b=new Bitmap(w,hh)){using(Graphics g=Graphics.FromImage(b)){IntPtr dc=g.GetHdc();bool ok=PrintWindow(h,dc,2);g.ReleaseHdc(dc);if(!ok)return null;}using(Bitmap o=new Bitmap(160,160)){using(Graphics g=Graphics.FromImage(o)){g.Clear(Color.Black);g.InterpolationMode=System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;float k=Math.Min(160f/w,160f/hh);float dw=w*k,dh=hh*k;g.DrawImage(b,(160-dw)/2,(160-dh)/2,dw,dh);}using(MemoryStream m=new MemoryStream()){o.Save(m,ImageFormat.Jpeg);return Convert.ToBase64String(m.ToArray());}}}}}';"
" $j=[NfW]::Cap($w.MainWindowHandle);if($null -eq $j){'{\"art\":null,\"why\":\"window picture failed (minimized?)\"}';exit};"
" ('{\"art\":\"data:image/jpeg;base64,'+$j+'\"}');exit};"
" $R=[Windows.Storage.Streams.IRandomAccessStreamWithContentType,Windows.Storage.Streams,ContentType=WindowsRuntime];"
" $st=Aw ($th.OpenReadAsync()) $R;"
" $ms=New-Object IO.MemoryStream;$rm=[System.IO.WindowsRuntimeStreamExtensions].GetMethods()|?{$_.Name -eq 'AsStreamForRead' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IInputStream'}|select -First 1;$rm.Invoke($null,@($st)).CopyTo($ms);"
" if($ms.Length -gt 6000000){'{\"art\":null}';exit};"
" Add-Type -AssemblyName System.Drawing;"
" $img=[Drawing.Image]::FromStream($ms);$bmp=New-Object Drawing.Bitmap 160,160;$g=[Drawing.Graphics]::FromImage($bmp);"
" $g.InterpolationMode='HighQualityBicubic';$g.DrawImage($img,0,0,160,160);"
" $o=New-Object IO.MemoryStream;$bmp.Save($o,[Drawing.Imaging.ImageFormat]::Jpeg);"
" ('{\"art\":\"data:image/jpeg;base64,'+[Convert]::ToBase64String($o.ToArray())+'\"}');exit};"
"$i=$s.GetPlaybackInfo();$t=$s.GetTimelineProperties();"
"$ap=[string]$s.SourceAppUserModelId;$ti=[string]$p.Title;if($ti -eq '' -and $ap -match 'chrome|edge|firefox|opera|brave'){try{$w=Get-Process -ErrorAction SilentlyContinue|?{$_.MainWindowTitle -and $_.ProcessName -match 'chrome|msedge|firefox|opera|brave'}|select -First 1;if($w){$ti=($w.MainWindowTitle -replace ' - (Google Chrome|Microsoft.*Edge|Mozilla Firefox|Opera|Brave)$','')}}catch{}};"
"$o=[ordered]@{none=$false;title=$ti;artist=[string]$p.Artist;album=[string]$p.AlbumTitle;app=[string]$s.SourceAppUserModelId;"
"status=[int]$i.PlaybackStatus;pos=[int64]$t.Position.TotalMilliseconds;len=[int64](($t.EndTime-$t.StartTime).TotalMilliseconds);"
"seekable=[bool]$i.Controls.IsPlaybackPositionEnabled;hasArt=(($null -ne $p.Thumbnail) -or ($ap -match 'chrome|edge|firefox|opera|brave' -and $null -ne (Get-Process -ErrorAction SilentlyContinue|?{$_.MainWindowHandle -ne 0 -and $_.ProcessName -match 'chrome|msedge|firefox|opera|brave'}|select -First 1)));dbg=$dbg.Trim()};"
"$o|ConvertTo-Json -Compress"
"}catch{'{\"error\":true,\"why\":\"'+($_.Exception.Message -replace '[^A-Za-z0-9 .:_-]',' ')+'\"}'}";

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
// -EncodedCommand wants base64 of the script as UTF-16LE; the script is plain ASCII.
static int b64_utf16(const char* s, wchar_t* out, int cap) {
    int n = 0; while (s[n]) n++;
    int bytes = n * 2, o = 0;
    for (int i = 0; i < bytes; i += 3) {
        u32 b0, b1 = 0, b2 = 0; int have = bytes - i < 3 ? bytes - i : 3;
        auto byteAt = [&](int k) -> u32 { return (k & 1) ? 0 : (u8)s[k >> 1]; };
        b0 = byteAt(i); if (have > 1) b1 = byteAt(i + 1); if (have > 2) b2 = byteAt(i + 2);
        if (o + 4 >= cap) return -1;
        out[o++] = B64[b0 >> 2]; out[o++] = B64[((b0 & 3) << 4) | (b1 >> 4)];
        out[o++] = have > 1 ? B64[((b1 & 15) << 2) | (b2 >> 6)] : L'='; out[o++] = have > 2 ? B64[b2 & 63] : L'=';
    }
    out[o] = 0; return o;
}

static char g_psErr[160];
static void ps_fail(const char* why, const char* raw) {   // JSON-safe: letters, digits and a few marks only
    int k = 0; for (const char* p = why; *p && k < 60; p++) g_psErr[k++] = *p;
    if (raw) { g_psErr[k++] = ':'; g_psErr[k++] = ' '; for (const char* p = raw; *p && k < 158; p++) { char c = *p; g_psErr[k++] = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? c : ' '; } }
    g_psErr[k] = 0;
}
// Runs the script; returns the bytes it printed (trimmed), or -1.
static int ps_run(const char* header, char* out, int cap, DWORD timeoutMs) {
    out[0] = 0; g_psErr[0] = 0;
    static char script[8192]; int n = 0;
    for (const char* p = header; *p && n < 400; p++) script[n++] = *p;
    for (const char* p = SCRIPT; *p && n < (int)sizeof script - 1; p++) script[n++] = *p;
    script[n] = 0;
    static wchar_t enc[20000];
    if (b64_utf16(script, enc, 20000) < 0) { ps_fail("script too long", 0); return -1; }
    wchar_t exe[260]; UINT sl = GetSystemDirectoryW(exe, 200);
    if (!sl || sl > 200) { ps_fail("no system folder", 0); return -1; }
    wcopy(exe + sl, 260 - (int)sl, L"\\WindowsPowerShell\\v1.0\\powershell.exe");
    static wchar_t cmd[20600]; { WB w(cmd, 20600); w.c('"').s(exe).s(L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand ").s(enc); }
    SecAttr_ sa = { sizeof(SecAttr_), 0, TRUE };
    HANDLE rd = 0, wr = 0;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { ps_fail("no pipe", 0); return -1; }
    SetHandleInformation(rd, 1, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | 0x2, &sa, OPEN_EXISTING, 0, 0);
    HANDLE nulw = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | 0x2, &sa, OPEN_EXISTING, 0, 0);   // PowerShell's error stream goes here: on a pipe it adds an XML wrapper ("#< CLIXML") in front of the answer
    StartInfo_ si; mem_zero(&si, sizeof si);
    si.cb = sizeof si; si.flags = 0x100 | 0x1; si.show = SW_HIDE;
    si.in = nul == INVALID_HANDLE_VALUE ? 0 : nul; si.out = wr; si.err = nulw == INVALID_HANDLE_VALUE ? wr : nulw;
    ProcInfo_ pi; mem_zero(&pi, sizeof pi);
    BOOL ok = CreateProcessW(exe, cmd, 0, 0, TRUE, 0x08000000 /* CREATE_NO_WINDOW */, 0, 0, &si, &pi);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (nulw != INVALID_HANDLE_VALUE) CloseHandle(nulw);
    if (!ok) { ps_fail("PowerShell did not start", 0); CloseHandle(rd); return -1; }
    CloseHandle(pi.thread);
    int got = 0; u64 t0 = GetTickCount64(); bool exited = false, timedOut = false;
    for (;;) {
        DWORD avail = 0;
        if (PeekNamedPipe(rd, 0, 0, 0, &avail, 0) && avail) {
            DWORD room = (DWORD)(cap - 1 - got), r = 0;
            if (!room) { char junk[256]; ReadFile(rd, junk, avail < 256 ? avail : 256, &r, 0); continue; }
            if (ReadFile(rd, out + got, avail < room ? avail : room, &r, 0) && r) { got += (int)r; out[got] = 0; }
            continue;
        }
        if (exited) break;
        if (WaitForSingleObject(pi.process, 100) == WAIT_OBJECT_0) { exited = true; continue; }
        if (GetTickCount64() - t0 > timeoutMs) { timedOut = true; break; }
    }
    if (timedOut) TerminateProcess(pi.process, 1);
    CloseHandle(pi.process); CloseHandle(rd);
    if (timedOut) { ps_fail("PowerShell took too long", out); return -1; }
    while (got > 0 && (out[got - 1] == '\r' || out[got - 1] == '\n' || out[got - 1] == ' ')) out[--got] = 0;
    {   // whatever else was printed (an XML wrapper, a warning) is dropped: the answer is the first line that starts with a brace
        int st = -1; for (int i = 0; i < got; i++) if (out[i] == '{' && (i == 0 || out[i - 1] == '\n')) { st = i; break; }
        if (st > 0) { int e = st; while (e < got && out[e] != '\r' && out[e] != '\n') e++; int m = 0; for (int i = st; i < e; i++) out[m++] = out[i]; out[m] = 0; got = m; }
    }
    // one JSON object on one line, no control characters: what the dashboard is handed is exactly that
    if (got < 2 || out[0] != '{' || out[got - 1] != '}') { ps_fail("unexpected output", out); return -1; }
    for (int i = 0; i < got; i++) if ((u8)out[i] < 0x20) { ps_fail("unexpected characters", out); return -1; }
    return got;
}

// ---------------------------------------------------------------- the cache and its thread
enum { STATE_CAP = 2048, ART_CAP = 60000 };
static struct {
    SRWLOCK lock;
    char state[STATE_CAP]; bool haveState; u64 stateAt;
    char art[ART_CAP]; char artKey[20]; bool haveArt;
    u64 wantUntil; char err[160]; char artErr[160];
    bool cmdPending; int cmdKind; long long cmdMs;
    HANDLE thread, wake; volatile LONG stop;
} M;

static u64 fnv(const char* s, int n) { u64 h = 1469598103934665603ULL; for (int i = 0; i < n; i++) { h ^= (u8)s[i]; h *= 1099511628211ULL; } return h; }
static void hex16(u64 v, char* out) { for (int i = 15; i >= 0; i--) { out[i] = "0123456789abcdef"[v & 15]; v >>= 4; } out[16] = 0; }
// the track's identity: what the state says from "title" up to "status" (title, artist, album, app)
static bool track_key(const char* st, char* key) {
    const char* a = 0; const char* b = 0;
    for (const char* p = st; *p; p++) {
        if (!a && p[0] == '"' && p[1] == 't' && p[2] == 'i' && p[3] == 't' && p[4] == 'l' && p[5] == 'e' && p[6] == '"') a = p;
        if (a && p[0] == '"' && p[1] == 's' && p[2] == 't' && p[3] == 'a' && p[4] == 't' && p[5] == 'u' && p[6] == 's' && p[7] == '"') { b = p; break; }
    }
    if (!a || !b || b <= a) return false;
    hex16(fnv(a, (int)(b - a)), key); return true;
}
static bool has_art(const char* st) {
    for (const char* p = st; *p; p++) if (!mem_cmp_ne(p, "\"hasArt\":true", 13)) return true;
    return false;
}
static bool is_playing(const char* st) {
    for (const char* p = st; *p; p++) if (!mem_cmp_ne(p, "\"status\":4", 10)) return true;
    return false;
}
static void refresh_state() {
    static char buf[STATE_CAP];
    int n = ps_run("$mode='state';$a='';$v=0;", buf, STATE_CAP, 15000);
    AcquireSRWLockExclusive(&M.lock);
    mem_copy(M.err, g_psErr, 160);
    if (n > 0) { mem_copy(M.state, buf, (usize)n + 1); M.haveState = true; M.stateAt = GetTickCount64(); }
    ReleaseSRWLockExclusive(&M.lock);
    if (n <= 0) return;
    char key[20]; bool kv = track_key(buf, key);
    bool need;
    AcquireSRWLockExclusive(&M.lock);
    need = kv && has_art(buf) && !(M.haveArt && !mem_cmp_ne(M.artKey, key, 17));
    if (!kv || !has_art(buf)) { M.haveArt = false; }
    ReleaseSRWLockExclusive(&M.lock);
    if (!need) return;
    static char art[ART_CAP];
    int m = ps_run("$mode='art';$a='';$v=0;", art, ART_CAP, 12000);
    AcquireSRWLockExclusive(&M.lock);
    if (m > 0 && !mem_cmp_ne(art, "{\"art\":\"", 8)) { mem_copy(M.art, art, (usize)m + 1); mem_copy(M.artKey, key, 17); M.haveArt = true; }
    else { mem_copy(M.artKey, key, 17); M.haveArt = false; M.art[0] = 0;
        int k = 0; const char* r = m > 0 ? art : (g_psErr[0] ? g_psErr : "no answer");
        for (const char* q = r; *q && k < 158; q++) { char c = *q; M.artErr[k++] = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? c : ' '; } M.artErr[k] = 0; }   // remember the miss so it isn't retried every poll
    ReleaseSRWLockExclusive(&M.lock);
}
static DWORD WINAPI media_thread(void*) {
    u64 lastTry = 0;
    while (!M.stop) {
        WaitForSingleObject(M.wake, 1000);
        if (M.stop) break;
        bool cmd; int kind; long long ms; u64 want;
        AcquireSRWLockExclusive(&M.lock);
        cmd = M.cmdPending; kind = M.cmdKind; ms = M.cmdMs; M.cmdPending = false; want = M.wantUntil;
        ReleaseSRWLockExclusive(&M.lock);
        u64 now = GetTickCount64();
        if (cmd) {
            static const char* names[MD_KINDS] = { "toggle", "play", "pause", "next", "prev", "stop", "seek" };
            char h[96]; OB o(h, 96); o.s("$mode='cmd';$a='").s(names[kind]).s("';$v=").u((u64)(ms < 0 ? 0 : ms)).s(";");
            static char sink[512]; ps_run(h, sink, 512, 9000);
            Sleep(400);   // the player takes a moment to report the new state (a browser especially)
            refresh_state(); lastTry = GetTickCount64();
        } else if (now < want) {
            // Each refresh starts PowerShell, so no more often than it's worth: the dashboard moves the position itself
            // between answers. Playing: every 3 s (a track change shows within that). Paused or nothing playing: every 6 s.
            bool playing; AcquireSRWLockExclusive(&M.lock); playing = M.haveState && is_playing(M.state); ReleaseSRWLockExclusive(&M.lock);
            if (now - lastTry > (playing ? 3000u : 6000u) || !lastTry) { refresh_state(); lastTry = GetTickCount64(); }
        }
    }
    return 0;
}
static void media_ensure() {
    if (M.thread) return;
    M.wake = CreateEventW(0, FALSE, FALSE, 0);
    if (!M.wake) return;
    DWORD id = 0; M.thread = CreateThread(0, 0, media_thread, 0, 0, &id);
    if (M.thread) SetThreadPriority(M.thread, THREAD_PRIORITY_BELOW_NORMAL);
}
void media_want() {
    media_ensure();
    AcquireSRWLockExclusive(&M.lock); M.wantUntil = GetTickCount64() + 8000; ReleaseSRWLockExclusive(&M.lock);
    if (M.wake) SetEvent(M.wake);
}
bool media_state(char* out, int cap, u64& ageMs, char* artKey, int keyCap) {
    bool ok = false; artKey[0] = 0;
    AcquireSRWLockExclusive(&M.lock);
    if (M.haveState) {
        int n = 0; while (M.state[n]) n++;
        if (n + 1 <= cap) { mem_copy(out, M.state, (usize)n + 1); ok = true; ageMs = GetTickCount64() - M.stateAt; }
        if (M.haveArt && keyCap >= 17) mem_copy(artKey, M.artKey, 17);
    }
    ReleaseSRWLockExclusive(&M.lock);
    return ok;
}
void media_art_error(char* out, int cap) {
    AcquireSRWLockExclusive(&M.lock);
    int n = 0; while (M.artErr[n] && n < cap - 1 && n < 159) { out[n] = M.artErr[n]; n++; } out[n] = 0;
    ReleaseSRWLockExclusive(&M.lock);
}
void media_last_error(char* out, int cap) {
    AcquireSRWLockExclusive(&M.lock);
    int n = 0; while (M.err[n] && n < cap - 1 && n < 159) { out[n] = M.err[n]; n++; } out[n] = 0;
    ReleaseSRWLockExclusive(&M.lock);
}
bool media_art(char* out, int cap, const char* key) {
    bool ok = false;
    AcquireSRWLockExclusive(&M.lock);
    if (M.haveArt && !mem_cmp_ne(M.artKey, key, 17)) {
        int n = 0; while (M.art[n]) n++;
        if (n + 1 <= cap) { mem_copy(out, M.art, (usize)n + 1); ok = true; }
    }
    ReleaseSRWLockExclusive(&M.lock);
    return ok;
}
bool media_command(int kind, long long ms) {
    if (kind < 0 || kind >= MD_KINDS) return false;
    media_ensure();
    if (!M.thread) return false;
    bool queued;
    AcquireSRWLockExclusive(&M.lock);
    queued = !M.cmdPending;
    if (queued) { M.cmdPending = true; M.cmdKind = kind; M.cmdMs = ms; M.wantUntil = GetTickCount64() + 8000; }
    ReleaseSRWLockExclusive(&M.lock);
    if (queued && M.wake) SetEvent(M.wake);
    return queued;
}
void media_stop() {
    if (!M.thread) return;
    M.stop = 1; SetEvent(M.wake);
    WaitForSingleObject(M.thread, 3000);   // a script still running is abandoned; it ends on its own timeout
    CloseHandle(M.thread); M.thread = 0; CloseHandle(M.wake); M.wake = 0; M.stop = 0;
    AcquireSRWLockExclusive(&M.lock); M.haveState = false; M.haveArt = false; M.cmdPending = false; ReleaseSRWLockExclusive(&M.lock);
}
