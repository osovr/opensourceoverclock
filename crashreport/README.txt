CrashReport folder
==================

If OSOVR won't start or closes unexpectedly:

1. Double-click "Collect crash info.cmd" in this folder.
   - Windows may ask "Do you want to run this file?" because it came from the internet: click Run.
   - Windows then asks for administrator rights for "Windows PowerShell". Click Yes. They're used only to
     switch on Windows' loader trace for one test start of the app; it's switched off again right after.
     You can click No, and the report is collected with less detail.
2. It runs the small test programs in the tests folder (they only start and quit; each differs from the
   others in one setting), then starts the app once. If an error box appears, click OK. If the app opens,
   you can leave it open.
3. When it says Done, the folder opens with a file named upload-me-<date>.zip selected.
   Upload that zip in the chat.

What it collects: Windows version and edition, processor type, security features (Smart App Control,
Memory integrity, Defender), the app file's size, fingerprint and structure, the system files the app uses,
what Windows loaded during the test start, Windows' error log entries that mention the app, and the app's
own crash reports and settings. Your user name, PC name and personal folder paths are replaced with
placeholders. Nothing is sent anywhere; you decide whether to upload the zip.

Crash reports from the app itself: if the app crashes after it has started, it writes crash-<date>.txt into
this folder (or into %LOCALAPPDATA%\osovr\CrashReport if this folder can't be written) and tells
you where it is. The collector includes the newest five.

Keep this folder next to opensourceoverclock.exe.
