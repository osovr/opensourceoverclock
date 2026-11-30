<#
  OSOVR - crash and start-up diagnostics (collector version 2)

  Run it by double-clicking "Collect crash info.cmd" in this folder. It:
    - records your Windows version and processor type,
    - checks opensourceoverclock.exe (size, fingerprint, structure) and the system files it needs,
    - runs the small start-up test programs in the tests folder, each of which differs from the others in
      one exe header value, to find out which value this PC's Windows rejects,
    - starts the app once while watching what Windows loads; with administrator rights it also switches on
      Windows' loader trace for that one run and switches it off again right after,
    - copies Windows' error log entries about the app and any crash reports the app wrote,
  and saves everything as one zip in this folder for you to upload. Nothing is sent anywhere.
  Your user name, PC name and personal folder paths are replaced with placeholders.
#>
param([switch]$Elevated)

$ErrorActionPreference = 'Continue'
$CollectorVersion = 2
$ExpectedSha256 = '__EXE_SHA256__'
$here = Split-Path -Parent $PSCommandPath
$appDir = Split-Path -Parent $here
$exe = Join-Path $appDir 'opensourceoverclock.exe'
$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$reportPath = Join-Path $here ('report-' + $stamp + '.txt')
$tracePath = Join-Path $here ('loader-trace-' + $stamp + '.txt')
$zipPath = Join-Path $here ('upload-me-' + $stamp + '.zip')

function Test-Admin {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = New-Object Security.Principal.WindowsPrincipal($id)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}
$isAdmin = Test-Admin

if (-not $isAdmin -and -not $Elevated) {
    Write-Host 'Windows will ask for administrator rights. They are only used to switch on the loader trace for one test run.'
    try {
        $argLine = '-NoProfile -ExecutionPolicy Bypass -File "' + $PSCommandPath + '" -Elevated'
        Start-Process -FilePath 'powershell.exe' -ArgumentList $argLine -Verb RunAs -Wait -ErrorAction Stop | Out-Null
        exit
    } catch {
        Write-Host 'No administrator rights given, so the report is collected without the loader trace.'
    }
}

# ------------------------------------------------------------------ output helpers
$scrubPairs = New-Object System.Collections.Generic.List[object]
# Folder paths are replaced anywhere; user and PC names only as whole words (a user named "Admin" must not
# turn "Administrator" into "<user>istrator").
if ($env:USERPROFILE) { $scrubPairs.Add(@([regex]::Escape($env:USERPROFILE), '%USERPROFILE%')) }
if ($env:COMPUTERNAME -and $env:COMPUTERNAME.Length -ge 3) { $scrubPairs.Add(@('\b' + [regex]::Escape($env:COMPUTERNAME) + '\b', '<pc>')) }
if ($env:USERNAME -and $env:USERNAME.Length -ge 3) { $scrubPairs.Add(@('\b' + [regex]::Escape($env:USERNAME) + '\b', '<user>')) }
function Scrub([string]$s) {
    if ($null -eq $s) { return '' }
    foreach ($pair in $scrubPairs) {
        $s = [regex]::Replace($s, [string]$pair[0], [string]$pair[1], [Text.RegularExpressions.RegexOptions]::IgnoreCase)
    }
    return $s
}
$lines = New-Object System.Collections.Generic.List[string]
function Out-Line([string]$s = '') { $lines.Add((Scrub $s)) }
function Out-Section([string]$title) { Out-Line ''; Out-Line ('== ' + $title + ' ==') }
function Out-Block([string]$text, [string]$indent = '    ') {
    if (-not $text) { return }
    foreach ($l in ($text -split "`r?`n")) { if ($l.Trim()) { Out-Line ($indent + $l.TrimEnd()) } }
}

# ------------------------------------------------------------------ helper compiled from C# (debug loop, file headers)
$csharp = @'
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

public class SitTraceResult {
    public List<string> Summary = new List<string>();
    public List<string> Trace = new List<string>();
}

public static class SitDiag {
    static uint U32(byte[] d, int o) { return BitConverter.ToUInt32(d, o); }
    static ushort U16(byte[] d, int o) { return BitConverter.ToUInt16(d, o); }

    static byte[] ReadHead(string path, int max) {
        using (FileStream f = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) {
            int n = (int)Math.Min((long)max, f.Length);
            byte[] b = new byte[n];
            int got = 0;
            while (got < n) { int r = f.Read(b, got, n - got); if (r <= 0) break; got += r; }
            if (got < n) Array.Resize(ref b, got);
            return b;
        }
    }

    public static string MachineName(string path) {
        try {
            byte[] d = ReadHead(path, 4096);
            if (d.Length < 64 || d[0] != 0x4D || d[1] != 0x5A) return "not a program file";
            int pe = (int)U32(d, 0x3C);
            if (pe < 0 || pe + 6 > d.Length) return "unreadable header";
            ushort m = U16(d, pe + 4);
            switch (m) {
                case 0x8664: return "x64";
                case 0x014C: return "32-bit x86";
                case 0xAA64: return "ARM64";
                case 0xA641: return "ARM64EC";
                case 0x01C4: return "32-bit ARM";
                default: return "machine 0x" + m.ToString("X4");
            }
        } catch (Exception e) { return "unreadable: " + e.Message; }
    }

    static long ImageSize(string path) {
        try {
            byte[] d = ReadHead(path, 4096);
            int pe = (int)U32(d, 0x3C);
            return U32(d, pe + 24 + 56);
        } catch { return 0x100000; }
    }

    static int Off(List<uint[]> secs, uint rva) {
        foreach (uint[] s in secs) {
            uint size = Math.Max(s[1], s[3]);
            if (rva >= s[0] && rva < s[0] + size) return (int)(s[2] + (rva - s[0]));
        }
        return -1;
    }

    static string CString(byte[] d, int o) {
        int e = o;
        while (e < d.Length && d[e] != 0) e++;
        return Encoding.ASCII.GetString(d, o, e - o);
    }

    public static List<string> PeSummary(string path) {
        List<string> o = new List<string>();
        try {
            byte[] d = File.ReadAllBytes(path);
            int pe = (int)U32(d, 0x3C);
            ushort machine = U16(d, pe + 4), nsec = U16(d, pe + 6), optSize = U16(d, pe + 20);
            int opt = pe + 24;
            o.Add(string.Format("Machine 0x{0:X4}, PE magic 0x{1:X3}, build stamp {2:X8}, {3} sections", machine, U16(d, opt), U32(d, pe + 8), nsec));
            o.Add(string.Format("Subsystem {0} version {1}.{2}, OS version {3}.{4}, DLL characteristics 0x{5:X4}, image size 0x{6:X}",
                U16(d, opt + 68), U16(d, opt + 48), U16(d, opt + 50), U16(d, opt + 40), U16(d, opt + 42), U16(d, opt + 70), U32(d, opt + 56)));
            List<uint[]> secs = new List<uint[]>();
            int st = opt + optSize;
            for (int i = 0; i < nsec; i++) {
                int s = st + 40 * i;
                string name = Encoding.ASCII.GetString(d, s, 8).TrimEnd('\0');
                uint vs = U32(d, s + 8), va = U32(d, s + 12), rs = U32(d, s + 16), ra = U32(d, s + 20), ch = U32(d, s + 36);
                secs.Add(new uint[] { va, vs, ra, rs });
                o.Add(string.Format("  section {0,-8} rva 0x{1:X6} size 0x{2:X6} file 0x{3:X6}+0x{4:X6} flags 0x{5:X8}", name, va, vs, ra, rs, ch));
            }
            uint impRva = U32(d, opt + 112 + 8), impSize = U32(d, opt + 112 + 12);
            o.Add(string.Format("Import table at 0x{0:X} (size 0x{1:X}), 4-byte aligned: {2}", impRva, impSize, impRva % 4 == 0 ? "yes" : "NO"));
            int p = Off(secs, impRva);
            while (p >= 0 && p + 20 <= d.Length) {
                uint ilt = U32(d, p), nameRva = U32(d, p + 12), iat = U32(d, p + 16);
                if (ilt == 0 && nameRva == 0 && iat == 0) break;
                int no = Off(secs, nameRva);
                string dll = no >= 0 ? CString(d, no) : "?";
                int count = 0;
                int t = Off(secs, ilt != 0 ? ilt : iat);
                while (t >= 0 && t + 8 <= d.Length && BitConverter.ToUInt64(d, t) != 0 && count < 4000) { count++; t += 8; }
                o.Add(string.Format("  imports {0} functions from {1}", count, dll));
                p += 20;
            }
            o.Add(string.Format("Exception table size 0x{0:X}, relocation table size 0x{1:X}", U32(d, opt + 112 + 3 * 8 + 4), U32(d, opt + 112 + 5 * 8 + 4)));
        } catch (Exception e) { o.Add("Couldn't read the file's structure: " + e.Message); }
        return o;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct STARTUPINFO {
        public int cb; public string lpReserved; public string lpDesktop; public string lpTitle;
        public int dwX, dwY, dwXSize, dwYSize, dwXCountChars, dwYCountChars, dwFillAttribute, dwFlags;
        public short wShowWindow, cbReserved2; public IntPtr lpReserved2, hStdInput, hStdOutput, hStdError;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct PROCESS_INFORMATION { public IntPtr hProcess, hThread; public int dwProcessId, dwThreadId; }

    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern bool CreateProcessW(string app, StringBuilder cmd, IntPtr pa, IntPtr ta, bool inherit, uint flags, IntPtr env, string cwd, ref STARTUPINFO si, out PROCESS_INFORMATION pi);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool WaitForDebugEvent(IntPtr ev, uint ms);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool ContinueDebugEvent(int pid, int tid, uint status);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool DebugActiveProcessStop(int pid);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool DebugSetProcessKillOnExit(bool kill);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool ReadProcessMemory(IntPtr h, IntPtr addr, byte[] buf, IntPtr size, out IntPtr read);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool CloseHandle(IntPtr h);
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)] static extern uint GetFinalPathNameByHandleW(IntPtr h, StringBuilder buf, uint len, uint flags);
    [DllImport("kernel32.dll")] static extern uint SetErrorMode(uint mode);
    [DllImport("kernel32.dll", SetLastError = true)] static extern bool TerminateProcess(IntPtr h, uint code);

    static string Where(List<KeyValuePair<long, string>> mods, Dictionary<long, long> sizes, long a) {
        foreach (KeyValuePair<long, string> m in mods) {
            long size;
            if (!sizes.TryGetValue(m.Key, out size)) size = 0x100000;
            if (a >= m.Key && a < m.Key + size) return string.Format("{0}+0x{1:X}", Path.GetFileName(m.Value), a - m.Key);
        }
        return "0x" + a.ToString("X");
    }

    static bool HasWindow(int pid) {
        try { Process p = Process.GetProcessById(pid); p.Refresh(); return p.MainWindowHandle != IntPtr.Zero; }
        catch { return false; }
    }

    public static string ExitMeaning(uint code) {
        switch (code) {
            case 0: return "normal exit";
            case 42: return "started correctly";
            case 0xDEAD: return "did not finish in time and was stopped";
            case 0xC000007B: return "STATUS_INVALID_IMAGE_FORMAT: Windows rejected the program or a file it needs";
            case 0xC0000135: return "STATUS_DLL_NOT_FOUND: a file the program needs is missing";
            case 0xC0000139: return "STATUS_ENTRYPOINT_NOT_FOUND: a system file lacks a function the program needs";
            case 0xC0000142: return "STATUS_DLL_INIT_FAILED: a system file failed to start";
            case 0xC0000005: return "access violation (crash)";
            case 0xC0000409: return "fail fast / stack buffer overrun";
            case 0xC0000428: return "STATUS_INVALID_IMAGE_HASH: blocked by code integrity";
            default: return "see the code";
        }
    }

    // waitForWindow: the app is expected to open its window and keep running (it is then left running).
    // Otherwise the program is expected to exit by itself (test programs, or the app with --startup-test);
    // if it hasn't after timeoutMs it is stopped.
    public static SitTraceResult RunTraced(string exe, string args, int timeoutMs, bool waitForWindow) {
        SitTraceResult r = new SitTraceResult();
        STARTUPINFO si = new STARTUPINFO();
        si.cb = Marshal.SizeOf(typeof(STARTUPINFO));
        PROCESS_INFORMATION pi;
        StringBuilder cmd = new StringBuilder("\"" + exe + "\"" + (string.IsNullOrEmpty(args) ? "" : " " + args));
        uint oldMode = SetErrorMode(0x0001 | 0x8000);   // children inherit: no hard-error boxes
        bool ok = CreateProcessW(exe, cmd, IntPtr.Zero, IntPtr.Zero, false, 0x00000002, IntPtr.Zero, Path.GetDirectoryName(exe), ref si, out pi);
        int err = Marshal.GetLastWin32Error();
        SetErrorMode(oldMode);
        if (!ok) {
            r.Summary.Add(string.Format("Result: Windows refused to create the process: error {0} ({1})", err, new System.ComponentModel.Win32Exception(err).Message));
            return r;
        }
        IntPtr ev = Marshal.AllocHGlobal(1024);
        List<KeyValuePair<long, string>> mods = new List<KeyValuePair<long, string>>();
        Dictionary<long, long> sizes = new Dictionary<long, long>();
        List<string> events = new List<string>();
        StringBuilder partial = new StringBuilder();
        Stopwatch sw = Stopwatch.StartNew();
        bool exited = false, detached = false, sawBreak = false, killed = false;
        long windowAt = -1, lastCheck = 0;
        uint exitCode = 0;
        int traceChars = 0;
        string result = null;
        try {
            while (true) {
                if (!WaitForDebugEvent(ev, 250)) {
                    long t = sw.ElapsedMilliseconds;
                    if (!waitForWindow) {
                        if (t > timeoutMs && !killed) { TerminateProcess(pi.hProcess, 0xDEAD); killed = true; }
                        continue;
                    }
                    if (t - lastCheck >= 1000) {
                        lastCheck = t;
                        if (windowAt < 0 && HasWindow(pi.dwProcessId)) {
                            windowAt = t;
                            events.Add(string.Format("+{0} ms  the app's window appeared", t));
                        }
                    }
                    bool doneOk = windowAt >= 0 && t - windowAt > 3000;
                    if (doneOk || t > timeoutMs) {
                        DebugSetProcessKillOnExit(false);
                        detached = DebugActiveProcessStop(pi.dwProcessId);
                        result = doneOk ? "Result: the app started and opened its window. It has been left running."
                                        : "Result: after " + (timeoutMs / 1000) + " s the app was still running but had no window (an error box may have been waiting).";
                        break;
                    }
                    continue;
                }
                int code = Marshal.ReadInt32(ev, 0), pid = Marshal.ReadInt32(ev, 4), tid = Marshal.ReadInt32(ev, 8);
                uint cont = 0x00010002;   // DBG_CONTINUE
                long now = sw.ElapsedMilliseconds;
                if (code == 1) {   // exception
                    uint ec = (uint)Marshal.ReadInt32(ev, 16);
                    long ea = Marshal.ReadInt64(ev, 32);
                    int first = Marshal.ReadInt32(ev, 168);
                    bool isBreak = ec == 0x80000003 || ec == 0x4000001F;
                    if (isBreak && !sawBreak) {
                        sawBreak = true;
                        events.Add(string.Format("+{0} ms  start-up breakpoint at {1}", now, Where(mods, sizes, ea)));
                    } else {
                        events.Add(string.Format("+{0} ms  exception 0x{1:X8} at {2} ({3} chance)", now, ec, Where(mods, sizes, ea), first != 0 ? "first" : "second"));
                        if (!isBreak) cont = 0x80010001;   // DBG_EXCEPTION_NOT_HANDLED: let the app handle it
                    }
                } else if (code == 3) {   // process created
                    IntPtr hFile = Marshal.ReadIntPtr(ev, 16);
                    long b = Marshal.ReadInt64(ev, 40);
                    mods.Add(new KeyValuePair<long, string>(b, exe));
                    sizes[b] = ImageSize(exe);
                    if (hFile != IntPtr.Zero) CloseHandle(hFile);
                    events.Add(string.Format("+{0} ms  process created, app mapped at 0x{1:X}", now, b));
                } else if (code == 6) {   // DLL loaded
                    IntPtr hFile = Marshal.ReadIntPtr(ev, 16);
                    long b = Marshal.ReadInt64(ev, 24);
                    string path = "?";
                    if (hFile != IntPtr.Zero) {
                        StringBuilder sb = new StringBuilder(1024);
                        uint n = GetFinalPathNameByHandleW(hFile, sb, 1024, 0);
                        if (n > 0 && n < 1024) { path = sb.ToString(); if (path.StartsWith("\\\\?\\")) path = path.Substring(4); }
                        CloseHandle(hFile);
                    }
                    mods.Add(new KeyValuePair<long, string>(b, path));
                    if (path != "?") sizes[b] = ImageSize(path);
                    events.Add(string.Format("+{0} ms  loaded {1} ({2})", now, path, path != "?" ? MachineName(path) : "?"));
                } else if (code == 8) {   // debug output (loader trace)
                    IntPtr p = Marshal.ReadIntPtr(ev, 16);
                    int uni = Marshal.ReadInt16(ev, 24);
                    int len = Marshal.ReadInt16(ev, 26) & 0xFFFF;
                    int bytes = uni != 0 ? len * 2 : len;
                    if (bytes > 0 && traceChars < 4000000) {
                        byte[] buf = new byte[bytes];
                        IntPtr got;
                        if (ReadProcessMemory(pi.hProcess, p, buf, new IntPtr(bytes), out got)) {
                            int g = got.ToInt32();
                            string s = uni != 0 ? Encoding.Unicode.GetString(buf, 0, g) : Encoding.Default.GetString(buf, 0, g);
                            traceChars += s.Length;
                            partial.Append(s.Replace("\0", ""));
                            string all = partial.ToString();
                            int nl;
                            while ((nl = all.IndexOf('\n')) >= 0) { r.Trace.Add(all.Substring(0, nl).TrimEnd('\r')); all = all.Substring(nl + 1); }
                            partial.Length = 0;
                            partial.Append(all);
                        }
                    }
                } else if (code == 5) {   // process exited
                    exitCode = (uint)Marshal.ReadInt32(ev, 16);
                    exited = true;
                    events.Add(string.Format("+{0} ms  process exited with 0x{1:X8}", now, exitCode));
                }
                ContinueDebugEvent(pid, tid, cont);
                if (exited) break;
            }
        } finally {
            Marshal.FreeHGlobal(ev);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
        if (partial.Length > 0) r.Trace.Add(partial.ToString());
        if (exited) result = string.Format("Result: exited with code 0x{0:X8} ({1}).", exitCode, ExitMeaning(exitCode));
        r.Summary.Add(result);
        if (!detached && !exited) r.Summary.Add("Note: couldn't detach cleanly; the app may have closed.");
        r.Summary.Add("");
        r.Summary.Add("What happened, in order:");
        foreach (string e in events) r.Summary.Add("  " + e);
        return r;
    }
}
'@

$diagOk = $false
$diagError = ''
try {
    Add-Type -TypeDefinition $csharp -Language CSharp -IgnoreWarnings -ErrorAction Stop
    $diagOk = $true
} catch {
    $diagError = $_.Exception.Message
}

# ------------------------------------------------------------------ report
Out-Line ('OSOVR crash info, collector v' + $CollectorVersion + ', ' + (Get-Date -Format 'yyyy-MM-dd HH:mm:ss zzz'))
Out-Line ('Administrator: ' + $isAdmin + ', PowerShell ' + $PSVersionTable.PSVersion + ', helper compiled: ' + $diagOk)
if (-not $diagOk) { Out-Line ('Helper error: ' + $diagError) }

Out-Section 'Windows'
try {
    $cv = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion' -ErrorAction Stop
    Out-Line ($cv.ProductName + ' ' + $cv.DisplayVersion + ' (' + $cv.EditionID + '), build ' + $cv.CurrentBuild + '.' + $cv.UBR)
} catch { Out-Line ('Version lookup failed: ' + $_.Exception.Message) }
Out-Line ('64-bit Windows: ' + [Environment]::Is64BitOperatingSystem + ', 64-bit PowerShell: ' + [Environment]::Is64BitProcess)
Out-Line ('PROCESSOR_ARCHITECTURE=' + $env:PROCESSOR_ARCHITECTURE + ' PROCESSOR_ARCHITEW6432=' + $env:PROCESSOR_ARCHITEW6432)
try {
    $cpu = Get-CimInstance Win32_Processor -ErrorAction Stop | Select-Object -First 1
    Out-Line ('Processor: ' + ([string]$cpu.Name).Trim() + ' (architecture code ' + $cpu.Architecture + '; 9 = x64, 12 = ARM64)')
} catch { }

Out-Section 'Security features'
$ciPolicy = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy' -ErrorAction SilentlyContinue
if ($ciPolicy -and $null -ne $ciPolicy.VerifiedAndReputablePolicyState) {
    Out-Line ('Smart App Control: ' + $ciPolicy.VerifiedAndReputablePolicyState + ' (0 off, 1 on, 2 evaluation)')
} else { Out-Line 'Smart App Control: not reported' }
try {
    $dg = Get-CimInstance -Namespace 'root\Microsoft\Windows\DeviceGuard' -ClassName Win32_DeviceGuard -ErrorAction Stop
    Out-Line ('Device Guard services running: ' + (($dg.SecurityServicesRunning) -join ','))
} catch { }
try {
    $mp = Get-MpComputerStatus -ErrorAction Stop
    Out-Line ('Defender: ' + $mp.AMRunningMode + ', real-time protection ' + $mp.RealTimeProtectionEnabled)
    $threats = Get-MpThreatDetection -ErrorAction SilentlyContinue | Where-Object { ($_.Resources -join ' ') -match 'OSOVR|SystemInfoTuning' }
    foreach ($t in $threats) { Out-Line ('Defender detection: threat id ' + $t.ThreatID + ' on ' + ($t.Resources -join '; ')) }
} catch { Out-Line 'Defender status: not available' }

Out-Section 'opensourceoverclock.exe'
Out-Line ('Looked for: ' + $exe)
if (Test-Path -LiteralPath $exe) {
    $fi = Get-Item -LiteralPath $exe
    Out-Line ('Size: ' + $fi.Length + ' bytes, modified ' + $fi.LastWriteTime.ToString('yyyy-MM-dd HH:mm:ss') + ', attributes ' + $fi.Attributes)
    $hash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash
    Out-Line ('SHA-256: ' + $hash)
    if ($hash -eq $ExpectedSha256) { Out-Line 'Same file as released: yes' } else { Out-Line ('Same file as released: NO (expected ' + $ExpectedSha256 + ')') }
    try {
        $zone = Get-Content -LiteralPath $exe -Stream Zone.Identifier -ErrorAction Stop
        Out-Line ('Downloaded-file mark: ' + (($zone | Where-Object { $_ -match 'ZoneId' }) -join ' '))
    } catch { Out-Line 'Downloaded-file mark: none' }
    if ($diagOk) { foreach ($l in [SitDiag]::PeSummary($exe)) { Out-Line ('  ' + $l) } }
} else {
    Out-Line 'NOT FOUND. Keep the CrashReport folder next to opensourceoverclock.exe.'
    Get-ChildItem -LiteralPath $appDir -ErrorAction SilentlyContinue | ForEach-Object { Out-Line ('  in the app folder: ' + $_.Name) }
}

Out-Section 'System files the app needs'
$known = @{}
$kd = Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager\KnownDLLs' -ErrorAction SilentlyContinue
if ($kd) { foreach ($pr in $kd.PSObject.Properties) { if ($pr.Value -is [string]) { $known[$pr.Value.ToLower()] = $true } } }
$sys32 = [Environment]::SystemDirectory
foreach ($dll in @('kernel32.dll', 'user32.dll', 'gdi32.dll', 'advapi32.dll', 'shell32.dll', 'msimg32.dll')) {
    $info = $dll + ': '
    if ($known.ContainsKey($dll)) { $info += 'known system file; ' }
    $sysPath = Join-Path $sys32 $dll
    if (Test-Path -LiteralPath $sysPath) {
        $info += 'System32 version ' + (Get-Item -LiteralPath $sysPath).VersionInfo.FileVersion
        if ($diagOk) { $info += ' (' + [SitDiag]::MachineName($sysPath) + ')' }
    } else { $info += 'MISSING from System32' }
    $inApp = Join-Path $appDir $dll
    if (Test-Path -LiteralPath $inApp) {
        $info += '; ALSO IN THE APP FOLDER'
        if ($diagOk) { $info += ' (' + [SitDiag]::MachineName($inApp) + ')' }
    }
    Out-Line $info
}
$appDlls = @(Get-ChildItem -LiteralPath $appDir -Filter '*.dll' -ErrorAction SilentlyContinue)
foreach ($f in $appDlls) {
    $m = ''
    if ($diagOk) { $m = ' (' + [SitDiag]::MachineName($f.FullName) + ')' }
    Out-Line ('DLL in the app folder: ' + $f.Name + $m)
}
if ($appDlls.Count -eq 0) { Out-Line 'DLLs in the app folder: none' }
$winKey = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Windows' -ErrorAction SilentlyContinue
if ($winKey) { Out-Line ('AppInit_DLLs: "' + $winKey.AppInit_DLLs + '", LoadAppInit_DLLs=' + $winKey.LoadAppInit_DLLs) }
$ifeoKey = 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Image File Execution Options\opensourceoverclock.exe'
if (Test-Path -LiteralPath $ifeoKey) {
    $ik = Get-Item -LiteralPath $ifeoKey
    foreach ($n in $ik.GetValueNames()) { Out-Line ('Image File Execution Options for the app: ' + $n + '=' + $ik.GetValue($n)) }
} else { Out-Line 'Image File Execution Options for the app: none' }

Out-Section 'Exploit protection (settings other than default)'
foreach ($scope in @('system', 'app')) {
    try {
        if ($scope -eq 'system') { $pm = Get-ProcessMitigation -System -ErrorAction Stop } else { $pm = Get-ProcessMitigation -Name 'opensourceoverclock.exe' -ErrorAction Stop }
        $text = ($pm | Out-String -Width 200)
        $header = ''
        $set = New-Object System.Collections.Generic.List[string]
        foreach ($l in ($text -split "`r?`n")) {
            if (-not $l.Trim()) { continue }
            if ($l -match '^\S.*:\s*$') { $header = $l.Trim().TrimEnd(':'); continue }
            if ($l -match '^\s*(ProcessName|Source|Id)\s*:') { continue }
            if ($l -match ':\s*(NOTSET|OFF|False|0|\{\})?\s*$') { continue }
            $set.Add($header + ' / ' + $l.Trim())
        }
        Out-Line ($scope + ': ' + $set.Count + ' settings changed from default')
        foreach ($l in $set) { Out-Line ('    ' + $l) }
    } catch { Out-Line ($scope + ': not available') }
}

# ------------------------------------------------------------------ start-up test programs
Out-Section 'Start-up test programs'
$testDir = Join-Path $here 'tests'
$tests = @(Get-ChildItem -LiteralPath $testDir -Filter '*.exe' -ErrorAction SilentlyContinue | Sort-Object Name)
if (-not $diagOk) { Out-Line 'Skipped: the helper did not compile.' }
elseif ($tests.Count -eq 0) { Out-Line 'No test programs found in the tests folder.' }
else {
    Out-Line 'Each one differs from the 0.1.1 header (Windows version 10.0, 1 MB stack committed) in one value.'
    Out-Line 'p = tiny test program, a = full app started with --startup-test. 0x0000002A means it started.'
    Write-Host ('Running ' + $tests.Count + ' start-up test programs...')
    foreach ($t in $tests) {
        try {
            $r = [SitDiag]::RunTraced($t.FullName, '--startup-test', 30000, $false)
            $first = ''
            if ($r.Summary.Count -gt 0) { $first = $r.Summary[0] -replace '^Result: ', '' }
            Out-Line (('  ' + $t.Name).PadRight(34) + $first)
        } catch { Out-Line (('  ' + $t.Name).PadRight(34) + 'could not run: ' + $_.Exception.Message) }
    }
}

# ------------------------------------------------------------------ test start
Out-Section 'Test start of the app'
$ifeoMade = $false
$ifeoHadKey = $false
$ifeoOldFlag = $null
if ($isAdmin -and (Test-Path -LiteralPath $exe)) {
    try {
        $ifeoHadKey = Test-Path -LiteralPath $ifeoKey
        if (-not $ifeoHadKey) { New-Item -Path $ifeoKey -Force -ErrorAction Stop | Out-Null }
        else { $ifeoOldFlag = (Get-ItemProperty -LiteralPath $ifeoKey -ErrorAction SilentlyContinue).GlobalFlag }
        New-ItemProperty -LiteralPath $ifeoKey -Name 'GlobalFlag' -PropertyType DWord -Value 2 -Force -ErrorAction Stop | Out-Null
        $ifeoMade = $true
        Out-Line 'Loader trace: on for this run'
    } catch { Out-Line ('Loader trace could not be switched on: ' + $_.Exception.Message) }
} else { Out-Line 'Loader trace: off (needs administrator rights)' }

try {
    if (-not (Test-Path -LiteralPath $exe)) {
        Out-Line 'Skipped: opensourceoverclock.exe not found.'
    } elseif ($diagOk) {
        Write-Host 'Starting the app once. If an error box appears, click OK. If the app opens, you can leave it open.'
        $run = [SitDiag]::RunTraced($exe, '', 90000, $true)
        foreach ($l in $run.Summary) { Out-Line $l }
        Out-Line ''
        if ($run.Trace.Count -le 400) {
            Out-Line 'Loader trace (complete):'
            foreach ($l in $run.Trace) { Out-Line ('  ' + $l) }
        } else {
            Out-Line 'Loader trace lines mentioning errors or warnings:'
            $count = 0
            foreach ($l in $run.Trace) {
                if ($l -match 'ERROR|WARNING|fail|0xc0') { Out-Line ('  ' + $l); $count++; if ($count -ge 250) { break } }
            }
            if ($count -eq 0) { Out-Line '  none' }
        }
        Out-Line ('Loader trace: ' + $run.Trace.Count + ' lines in total (saved separately).')
        if ($run.Trace.Count -gt 0) {
            $traceOut = New-Object System.Collections.Generic.List[string]
            foreach ($l in $run.Trace) { $traceOut.Add((Scrub $l)) }
            [IO.File]::WriteAllLines($tracePath, $traceOut)
        }
    } else {
        Write-Host 'Starting the app once. If an error box appears, click OK.'
        $proc = Start-Process -FilePath $exe -WorkingDirectory $appDir -PassThru
        if ($proc.WaitForExit(30000)) { Out-Line ('Result: the app exited with code 0x' + $proc.ExitCode.ToString('X8')) }
        else { Out-Line 'Result: the app is still running after 30 s, so it started.' }
    }
} catch {
    Out-Line ('Test start failed: ' + $_.Exception.Message)
} finally {
    if ($ifeoMade) {
        try {
            if (-not $ifeoHadKey) { Remove-Item -LiteralPath $ifeoKey -Recurse -Force -ErrorAction Stop }
            elseif ($null -ne $ifeoOldFlag) { Set-ItemProperty -LiteralPath $ifeoKey -Name 'GlobalFlag' -Value $ifeoOldFlag -ErrorAction Stop }
            else { Remove-ItemProperty -LiteralPath $ifeoKey -Name 'GlobalFlag' -Force -ErrorAction Stop }
            Out-Line 'Loader trace: switched off again'
        } catch { Out-Line ('WARNING: the loader trace could not be switched off: ' + $_.Exception.Message) }
    }
}

# ------------------------------------------------------------------ Windows' own records
Out-Section 'Windows error log entries about the app (last 14 days)'
$since = (Get-Date).AddDays(-14)
$found = 0
$queries = @(
    @{ LogName = 'Application'; ProviderName = 'Application Error'; StartTime = $since },
    @{ LogName = 'Application'; ProviderName = 'Windows Error Reporting'; StartTime = $since },
    @{ LogName = 'Application'; ProviderName = 'SideBySide'; StartTime = $since },
    @{ LogName = 'Application'; ProviderName = 'Application Hang'; StartTime = $since },
    @{ LogName = 'System'; ProviderName = 'Application Popup'; StartTime = $since },
    @{ LogName = 'Microsoft-Windows-CodeIntegrity/Operational'; StartTime = $since },
    @{ LogName = 'Microsoft-Windows-AppLocker/EXE and DLL'; StartTime = $since }
)
foreach ($q in $queries) {
    try {
        $evs = @(Get-WinEvent -FilterHashtable $q -MaxEvents 500 -ErrorAction Stop | Where-Object { $_.Message -match 'OSOVR|SystemInfoTuning' } | Select-Object -First 10)
        foreach ($e in $evs) {
            $found++
            Out-Line ('[' + $e.TimeCreated.ToString('yyyy-MM-dd HH:mm:ss') + '] ' + $e.ProviderName + ' event ' + $e.Id + ' (' + $e.LogName + ')')
            Out-Block $e.Message
        }
    } catch { }
}
if ($found -eq 0) { Out-Line 'None found.' }

Out-Section 'Windows Error Reporting files'
$werRoots = @(
    (Join-Path $env:ProgramData 'Microsoft\Windows\WER\ReportArchive'),
    (Join-Path $env:ProgramData 'Microsoft\Windows\WER\ReportQueue'),
    (Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\WER\ReportArchive'),
    (Join-Path $env:LOCALAPPDATA 'Microsoft\Windows\WER\ReportQueue')
)
$wers = @()
foreach ($root in $werRoots) {
    $wers += @(Get-ChildItem -LiteralPath $root -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -match 'OSOVR|SystemInfoTuning' })
}
$wers = @($wers | Sort-Object LastWriteTime -Descending | Select-Object -First 3)
if ($wers.Count -eq 0) { Out-Line 'None found.' }
foreach ($w in $wers) {
    Out-Line ('-- ' + $w.Name)
    $wf = Join-Path $w.FullName 'Report.wer'
    if (Test-Path -LiteralPath $wf) { Get-Content -LiteralPath $wf -ErrorAction SilentlyContinue | Select-Object -First 150 | ForEach-Object { Out-Line ('    ' + $_) } }
}

Out-Section 'App settings and crash reports'
$ini = Join-Path $env:LOCALAPPDATA 'OSOVR\settings.ini'
if (Test-Path -LiteralPath $ini) { Out-Line 'settings.ini:'; Get-Content -LiteralPath $ini | ForEach-Object { Out-Line ('    ' + $_) } }
else { Out-Line 'settings.ini: not created yet' }
$crashes = @(Get-ChildItem -LiteralPath $here -Filter 'crash-*.txt' -ErrorAction SilentlyContinue)
$crashes += @(Get-ChildItem -LiteralPath (Join-Path $env:LOCALAPPDATA 'OSOVR\CrashReport') -Filter 'crash-*.txt' -ErrorAction SilentlyContinue)
$crashes = @($crashes | Sort-Object LastWriteTime -Descending | Select-Object -First 5)
Out-Line ('Crash reports written by the app (newest 5 are included): ' + $crashes.Count)
foreach ($c in $crashes) { Out-Line ('    ' + $c.Name) }

# ------------------------------------------------------------------ save
[IO.File]::WriteAllLines($reportPath, $lines)
$toZip = @($reportPath)
if (Test-Path -LiteralPath $tracePath) { $toZip += $tracePath }
foreach ($c in $crashes) { $toZip += $c.FullName }
$result = $reportPath
try {
    Compress-Archive -LiteralPath $toZip -DestinationPath $zipPath -Force -ErrorAction Stop
    $result = $zipPath
} catch { }
Write-Host ''
Write-Host ('Done. Please upload this file to Claude: ' + $result)
Start-Process -FilePath 'explorer.exe' -ArgumentList ('/select,"' + $result + '"')
Read-Host 'Press Enter to close this window' | Out-Null
