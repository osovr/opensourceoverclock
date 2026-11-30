// Minimal Win32 declarations for a freestanding x64 build (no Windows SDK, no CRT).
// Every struct here mirrors the documented x64 layout; sizes are checked with static_assert.
#pragma once

typedef unsigned char      BYTE;
typedef unsigned short     WORD;
typedef unsigned int       DWORD, UINT, ULONG;
typedef int                BOOL, LONG, INT;
typedef long long          LONGLONG, LONG_PTR, INT_PTR, LPARAM, LRESULT;
typedef unsigned long long ULONGLONG, ULONG_PTR, UINT_PTR, DWORD_PTR, SIZE_T, WPARAM, KAFFINITY;
typedef wchar_t            WCHAR;
typedef WCHAR*             LPWSTR;
typedef const WCHAR*       LPCWSTR;
typedef char*              LPSTR;
typedef const char*        LPCSTR;
typedef void*              LPVOID;
typedef const void*        LPCVOID;
typedef int                HRESULT;
typedef DWORD              COLORREF;
typedef void*              HANDLE;
typedef HANDLE HRSRC, HGLOBAL;
typedef HANDLE HWND, HDC, HINSTANCE, HMODULE, HICON, HCURSOR, HBRUSH, HPEN, HFONT, HBITMAP,
               HGDIOBJ, HMENU, HKEY, HRGN, SC_HANDLE, HHEAP;

#define WINAPI
#define CALLBACK
#define TRUE  1
#define FALSE 0
#define NULLPTR ((void*)0)
#define MAX_PATH 260
#define INVALID_HANDLE_VALUE ((HANDLE)(LONG_PTR)-1)

#define RGB(r,g,b) ((COLORREF)(((BYTE)(r)) | ((WORD)((BYTE)(g)) << 8) | (((DWORD)(BYTE)(b)) << 16)))
#define GetRValue(c) ((BYTE)(c))
#define GetGValue(c) ((BYTE)((c) >> 8))
#define GetBValue(c) ((BYTE)((c) >> 16))
#define LOWORD(l) ((WORD)(((DWORD_PTR)(l)) & 0xffff))
#define HIWORD(l) ((WORD)((((DWORD_PTR)(l)) >> 16) & 0xffff))
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#define GET_WHEEL_DELTA_WPARAM(wp) ((short)HIWORD(wp))
#define MAKEINTRESOURCEW(i) ((LPWSTR)((ULONG_PTR)((WORD)(i))))

typedef LRESULT (CALLBACK *WNDPROC)(HWND, UINT, WPARAM, LPARAM);
typedef void    (CALLBACK *TIMERPROC)(HWND, UINT, UINT_PTR, DWORD);
typedef void*   FARPROC;

struct POINT  { LONG x, y; };
struct RECT   { LONG left, top, right, bottom; };
struct SIZE   { LONG cx, cy; };
struct GUID   { DWORD Data1; WORD Data2, Data3; BYTE Data4[8]; };
struct LUID   { DWORD LowPart; LONG HighPart; };
struct SRWLOCK { void* Ptr; };
struct SYSTEM_POWER_STATUS { BYTE ACLineStatus, BatteryFlag, BatteryLifePercent, SystemStatusFlag; DWORD BatteryLifeTime, BatteryFullLifeTime; };

struct MSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; DWORD lPrivate; };

struct WNDCLASSEXW {
    UINT cbSize, style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra;
    HINSTANCE hInstance; HICON hIcon; HCURSOR hCursor; HBRUSH hbrBackground;
    LPCWSTR lpszMenuName, lpszClassName; HICON hIconSm;
};

struct PAINTSTRUCT { HDC hdc; BOOL fErase; RECT rcPaint; BOOL fRestore, fIncUpdate; BYTE rgbReserved[32]; };

struct LOGFONTW {
    LONG lfHeight, lfWidth, lfEscapement, lfOrientation, lfWeight;
    BYTE lfItalic, lfUnderline, lfStrikeOut, lfCharSet, lfOutPrecision, lfClipPrecision, lfQuality, lfPitchAndFamily;
    WCHAR lfFaceName[32];
};

struct TRIVERTEX { LONG x, y; WORD Red, Green, Blue, Alpha; };
struct GRADIENT_TRIANGLE { ULONG Vertex1, Vertex2, Vertex3; };
struct BLENDFUNCTION { BYTE BlendOp, BlendFlags, SourceConstantAlpha, AlphaFormat; };

struct BITMAPINFOHEADER {
    DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage; LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant;
};
struct RGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; };
struct BITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; };

struct MINMAXINFO { POINT ptReserved, ptMaxSize, ptMaxPosition, ptMinTrackSize, ptMaxTrackSize; };
struct TRACKMOUSEEVENT { DWORD cbSize, dwFlags; HWND hwndTrack; DWORD dwHoverTime; };
struct SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; };

struct MEMORYSTATUSEX {
    DWORD dwLength, dwMemoryLoad;
    ULONGLONG ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
};

struct RTL_OSVERSIONINFOW {
    ULONG dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
    WCHAR szCSDVersion[128];
};

struct GROUP_AFFINITY { KAFFINITY Mask; WORD Group; WORD Reserved[3]; };
struct PROCESSOR_RELATIONSHIP {
    BYTE Flags, EfficiencyClass; BYTE Reserved[20]; WORD GroupCount; GROUP_AFFINITY GroupMask[1];
};
struct CACHE_RELATIONSHIP {
    BYTE Level, Associativity; WORD LineSize; DWORD CacheSize; DWORD Type;
    BYTE Reserved[18]; WORD GroupCount; GROUP_AFFINITY GroupMask[1];
};
struct SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX {
    DWORD Relationship; DWORD Size;
    union { PROCESSOR_RELATIONSHIP Processor; CACHE_RELATIONSHIP Cache; BYTE raw[64]; };
};
enum { RelationProcessorCore = 0, RelationNumaNode = 1, RelationCache = 2, RelationProcessorPackage = 3, RelationAll = 0xffff };
enum { CacheUnified = 0, CacheInstruction = 1, CacheData = 2, CacheTrace = 3 };

struct TOKEN_ELEVATION { DWORD TokenIsElevated; };

struct EXCEPTION_POINTERS;
typedef LONG (WINAPI *LPTOP_LEVEL_EXCEPTION_FILTER)(EXCEPTION_POINTERS*);

struct FILETIME_ { DWORD lo, hi; };
struct WIN32_FIND_DATAW {
    DWORD dwFileAttributes; FILETIME_ ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1; WCHAR cFileName[260]; WCHAR cAlternateFileName[14];
};
static_assert(sizeof(WIN32_FIND_DATAW) == 592, "WIN32_FIND_DATAW");
#define FILE_ATTRIBUTE_DIRECTORY 0x10
// ShellExecuteExW parameters (x64 layout: 112 bytes)
struct SHELLEXECUTEINFOW {
    DWORD cbSize; ULONG fMask; HWND hwnd; LPCWSTR lpVerb, lpFile, lpParameters, lpDirectory; int nShow;
    HINSTANCE hInstApp; void* lpIDList; LPCWSTR lpClass; HKEY hkeyClass; DWORD dwHotKey; HANDLE hIcon; HANDLE hProcess;
};
static_assert(sizeof(SHELLEXECUTEINFOW) == 112, "SHELLEXECUTEINFOW");
static_assert(sizeof(GROUP_AFFINITY) == 16, "GROUP_AFFINITY");
static_assert(sizeof(MSG) == 48, "MSG");
static_assert(sizeof(WNDCLASSEXW) == 80, "WNDCLASSEXW");
static_assert(sizeof(PAINTSTRUCT) == 72, "PAINTSTRUCT");
static_assert(sizeof(LOGFONTW) == 92, "LOGFONTW");
static_assert(sizeof(TRIVERTEX) == 16, "TRIVERTEX");
static_assert(sizeof(BLENDFUNCTION) == 4, "BLENDFUNCTION");
static_assert(sizeof(BITMAPINFOHEADER) == 40, "BITMAPINFOHEADER");
static_assert(sizeof(MINMAXINFO) == 40, "MINMAXINFO");
static_assert(sizeof(TRACKMOUSEEVENT) == 24, "TRACKMOUSEEVENT");
static_assert(sizeof(MEMORYSTATUSEX) == 64, "MEMORYSTATUSEX");
static_assert(sizeof(RTL_OSVERSIONINFOW) == 276, "RTL_OSVERSIONINFOW");
static_assert(sizeof(GUID) == 16, "GUID");
static_assert(__builtin_offsetof(PROCESSOR_RELATIONSHIP, GroupMask) == 24, "PROCESSOR_RELATIONSHIP");
static_assert(__builtin_offsetof(CACHE_RELATIONSHIP, GroupMask) == 32, "CACHE_RELATIONSHIP");
static_assert(__builtin_offsetof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX, Processor) == 8, "SLPI_EX");

// ---- constants ----
#define WM_CREATE 0x0001
#define WM_DESTROY 0x0002
#define WM_SIZE 0x0005
#define WM_SETFOCUS 0x0007
#define WM_PAINT 0x000F
#define WM_CLOSE 0x0010
#define WM_QUERYENDSESSION 0x0011
#define WM_ERASEBKGND 0x0014
#define WM_ENDSESSION 0x0016
#define WM_SETCURSOR 0x0020
#define WM_GETMINMAXINFO 0x0024
#define WM_KEYDOWN 0x0100
#define WM_TIMER 0x0113
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_MOUSEWHEEL 0x020A
#define WM_CAPTURECHANGED 0x0215
#define WM_POWERBROADCAST 0x0218
#define WM_DEVICECHANGE 0x0219
#define WM_MOUSELEAVE 0x02A3
#define WM_DPICHANGED 0x02E0

#define WS_OVERLAPPEDWINDOW 0x00CF0000
#define WS_CLIPCHILDREN 0x02000000
#define CW_USEDEFAULT ((int)0x80000000)
#define CS_DBLCLKS 0x0008
#define SW_SHOWNORMAL 1
#define SW_SHOW 5
#define SW_HIDE 0
#define SW_RESTORE 9
#define SWP_NOZORDER 0x0004
#define SWP_NOACTIVATE 0x0010
#define SWP_NOSIZE 0x0001
#define SWP_NOMOVE 0x0002
#define SWP_SHOWWINDOW 0x0040
#define SW_SHOWNOACTIVATE 4
#define SW_SHOWMINNOACTIVE 7
#define SW_MINIMIZE 6
#define HWND_TOP ((HWND)0)
#define WS_CHILD 0x40000000
#define WS_POPUP 0x80000000
#define WS_CLIPSIBLINGS 0x04000000
#define WS_EX_TOOLWINDOW 0x00000080
#define WS_EX_NOPARENTNOTIFY 0x00000004
#define WS_EX_LAYERED 0x00080000
#define WS_EX_TOPMOST 0x00000008
#define LWA_COLORKEY 0x1
#define GA_PARENT 1
#define HWND_TOPMOST ((HWND)(LONG_PTR)-1)
#define WS_EX_NOACTIVATE 0x08000000
#define WM_NULL 0x0000
#define WM_SETTINGCHANGE 0x001A
#define WM_MOUSEACTIVATE 0x0021
#define WM_RBUTTONUP 0x0205
#define WM_APP 0x8000
#define MA_NOACTIVATE 3
#define MF_STRING 0x0000
#define MF_GRAYED 0x0001
#define MF_CHECKED 0x0008
#define MF_SEPARATOR 0x0800
#define TPM_RIGHTBUTTON 0x0002
#define TPM_BOTTOMALIGN 0x0020
#define TPM_NONOTIFY 0x0080
#define TPM_RETURNCMD 0x0100
#define RGN_OR 2
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0x00010000
#define HTCLIENT 1
#define TME_LEAVE 0x00000002
#define PBT_APMRESUMEAUTOMATIC 0x0012
#define SPI_GETWORKAREA 0x0030
#define SIZE_MINIMIZED 1

#define IDC_ARROW MAKEINTRESOURCEW(32512)
#define IDC_HAND  MAKEINTRESOURCEW(32649)
#define IDC_SIZEALL MAKEINTRESOURCEW(32646)
#define IMAGE_ICON 1
#define LR_DEFAULTCOLOR 0
#define LR_SHARED 0x8000

#define VK_TAB 0x09
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_ESCAPE 0x1B
#define VK_RETURN 0x0D
#define VK_BACK 0x08
#define WM_CHAR 0x0102
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_F5 0x74

#define DT_LEFT 0x0
#define DT_TOP 0x0
#define DT_CENTER 0x1
#define DT_RIGHT 0x2
#define DT_VCENTER 0x4
#define DT_WORDBREAK 0x10
#define DT_SINGLELINE 0x20
#define DT_NOCLIP 0x100
#define DT_CALCRECT 0x400
#define DT_NOPREFIX 0x800
#define DT_END_ELLIPSIS 0x8000

#define TRANSPARENT 1
#define PS_SOLID 0
#define PS_DASH 1
#define PS_DOT 2
#define NULL_BRUSH 5
#define NULL_PEN 8
#define DC_BRUSH 18
#define DC_PEN 19
#define SRCCOPY 0x00CC0020
#define DIB_RGB_COLORS 0
#define BI_RGB 0
#define AC_SRC_OVER 0
#define GRADIENT_FILL_TRIANGLE 2
#define FW_NORMAL 400
#define FW_BOLD 700
#define NONANTIALIASED_QUALITY 3
#define ANTIALIASED_QUALITY 4
#define SYSTEM_FONT 13
#define FW_SEMIBOLD 600
#define DEFAULT_CHARSET 1
#define CLEARTYPE_QUALITY 5

#define HKEY_LOCAL_MACHINE ((HKEY)(ULONG_PTR)0x80000002u)
#define KEY_READ 0x20019
#define KEY_QUERY_VALUE 0x0001
#define KEY_SET_VALUE 0x0002
#define HKEY_CURRENT_USER ((HKEY)(ULONG_PTR)0x80000001u)
#define KEY_WOW64_64KEY 0x0100
#define REG_SZ 1
#define REG_EXPAND_SZ 2
#define REG_BINARY 3
#define REG_DWORD 4
#define REG_MULTI_SZ 7
#define REG_QWORD 11
#define ERROR_SUCCESS 0

#define HEAP_ZERO_MEMORY 0x00000008
#define GENERIC_WRITE 0x40000000
#define CREATE_ALWAYS 2
#define FILE_ATTRIBUTE_NORMAL 0x80
#define CP_UTF8 65001
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#define LOAD_LIBRARY_SEARCH_DEFAULT_DIRS 0x00001000
#define TOKEN_QUERY 0x0008
#define TokenElevation 20
#define SC_MANAGER_CONNECT 0x0001
#define SERVICE_QUERY_STATUS 0x0004
#define MB_OK 0
#define MB_ICONWARNING 0x30
#define CSIDL_PERSONAL 0x0005
#define CSIDL_LOCAL_APPDATA 0x001C
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_EXECUTE_HANDLER 1
#define MB_YESNO 0x4
#define MB_ICONERROR 0x10
#define MB_SETFOREGROUND 0x10000
#define IDYES 6
#define GENERIC_READ 0x80000000
#define OPEN_EXISTING 3
#define FILE_SHARE_READ 0x1
#define FILE_SHARE_WRITE 0x2
#define INFINITE 0xFFFFFFFF
#define CSIDL_PROGRAM_FILES 0x0026
#define SEE_MASK_NOCLOSEPROCESS 0x40
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
#define STILL_ACTIVE 259
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#define SEM_FAILCRITICALERRORS 0x0001
#define DRIVE_REMOVABLE 2
#define DRIVE_FIXED 3
#define FILE_READ_ATTRIBUTES 0x0080

extern "C" {
// kernel32
__declspec(dllimport) BOOL    WINAPI ReadFile(HANDLE, LPVOID, DWORD, DWORD*, LPVOID);
__declspec(dllimport) HANDLE  WINAPI FindFirstFileW(LPCWSTR, WIN32_FIND_DATAW*);
__declspec(dllimport) BOOL    WINAPI FindNextFileW(HANDLE, WIN32_FIND_DATAW*);
__declspec(dllimport) BOOL    WINAPI FindClose(HANDLE);
__declspec(dllimport) BOOL    WINAPI GetFileSizeEx(HANDLE, LONGLONG*);
__declspec(dllimport) HANDLE  WINAPI GetCurrentThread(void);
__declspec(dllimport) HANDLE  WINAPI CreateThread(void*, SIZE_T, DWORD (WINAPI*)(void*), void*, DWORD, DWORD*);
__declspec(dllimport) BOOL    WINAPI SetThreadPriority(HANDLE, int);
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
__declspec(dllimport) BOOL    WINAPI SetThreadGroupAffinity(HANDLE, const GROUP_AFFINITY*, GROUP_AFFINITY*);
__declspec(dllimport) HANDLE  WINAPI OpenProcess(DWORD, BOOL, DWORD);
__declspec(dllimport) BOOL    WINAPI SetProcessAffinityMask(HANDLE, KAFFINITY);
__declspec(dllimport) BOOL    WINAPI GetProcessAffinityMask(HANDLE, KAFFINITY*, KAFFINITY*);
__declspec(dllimport) BOOL    WINAPI QueryFullProcessImageNameW(HANDLE, DWORD, LPWSTR, DWORD*);
__declspec(dllimport) BOOL    WINAPI GetProcessTimes(HANDLE, FILETIME_*, FILETIME_*, FILETIME_*, FILETIME_*);
__declspec(dllimport) BOOL    WINAPI K32GetProcessMemoryInfo(HANDLE, void*, DWORD);
__declspec(dllimport) DWORD   WINAPI GetActiveProcessorCount(WORD);
#define PROCESS_TERMINATE 0x0001
#define PROCESS_SUSPEND_RESUME 0x0800
#define PROCESS_SET_INFORMATION 0x0200
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define TH32CS_SNAPPROCESS 0x00000002
struct PROCESSENTRY32W { DWORD dwSize, cntUsage, th32ProcessID; ULONG_PTR th32DefaultHeapID; DWORD th32ModuleID, cntThreads, th32ParentProcessID; LONG pcPriClassBase; DWORD dwFlags; WCHAR szExeFile[260]; };
__declspec(dllimport) HANDLE  WINAPI CreateToolhelp32Snapshot(DWORD, DWORD);
__declspec(dllimport) BOOL    WINAPI Process32FirstW(HANDLE, PROCESSENTRY32W*);
__declspec(dllimport) BOOL    WINAPI Process32NextW(HANDLE, PROCESSENTRY32W*);
__declspec(dllimport) DWORD   WINAPI WaitForSingleObject(HANDLE, DWORD);
__declspec(dllimport) DWORD   WINAPI WaitForMultipleObjects(DWORD, const HANDLE*, BOOL, DWORD);
__declspec(dllimport) BOOL    WINAPI GetExitCodeThread(HANDLE, DWORD*);
__declspec(dllimport) BOOL    WINAPI GetOverlappedResult(HANDLE, LPVOID, DWORD*, BOOL);
__declspec(dllimport) BOOL    WINAPI QueryPerformanceCounter(long long*);
__declspec(dllimport) BOOL    WINAPI QueryPerformanceFrequency(long long*);
__declspec(dllimport) BOOL    WINAPI ReleaseMutex(HANDLE);
__declspec(dllimport) BOOL    WINAPI GetExitCodeProcess(HANDLE, DWORD*);
__declspec(dllimport) HMODULE WINAPI GetModuleHandleW(LPCWSTR);
__declspec(dllimport) DWORD   WINAPI GetModuleFileNameW(HMODULE, LPWSTR, DWORD);
__declspec(dllimport) HMODULE WINAPI LoadLibraryExW(LPCWSTR, HANDLE, DWORD);
__declspec(dllimport) FARPROC WINAPI GetProcAddress(HMODULE, LPCSTR);
__declspec(dllimport) BOOL    WINAPI FreeLibrary(HMODULE);
__declspec(dllimport) void    WINAPI ExitProcess(UINT);
__declspec(dllimport) HANDLE  WINAPI GetProcessHeap(void);
__declspec(dllimport) LPVOID  WINAPI HeapAlloc(HANDLE, DWORD, SIZE_T);
__declspec(dllimport) LPVOID  WINAPI HeapReAlloc(HANDLE, DWORD, LPVOID, SIZE_T);
__declspec(dllimport) BOOL    WINAPI HeapFree(HANDLE, DWORD, LPVOID);
__declspec(dllimport) UINT    WINAPI GetSystemFirmwareTable(DWORD, DWORD, LPVOID, DWORD);
__declspec(dllimport) BOOL    WINAPI GetLogicalProcessorInformationEx(DWORD, SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*, DWORD*);
__declspec(dllimport) BOOL    WINAPI GlobalMemoryStatusEx(MEMORYSTATUSEX*);
__declspec(dllimport) ULONGLONG WINAPI GetTickCount64(void);
__declspec(dllimport) BOOL    WINAPI GetSystemTimes(FILETIME_*, FILETIME_*, FILETIME_*);
__declspec(dllimport) HRSRC   WINAPI FindResourceW(HMODULE, LPCWSTR, LPCWSTR);
__declspec(dllimport) HGLOBAL WINAPI LoadResource(HMODULE, HRSRC);
__declspec(dllimport) LPVOID  WINAPI LockResource(HGLOBAL);
__declspec(dllimport) DWORD   WINAPI SizeofResource(HMODULE, HRSRC);
__declspec(dllimport) BOOL    WINAPI SetProcessWorkingSetSize(HANDLE, SIZE_T, SIZE_T);
__declspec(dllimport) void    WINAPI Sleep(DWORD);
__declspec(dllimport) BOOL    WINAPI GetComputerNameW(LPWSTR, DWORD*);
__declspec(dllimport) void    WINAPI GetLocalTime(SYSTEMTIME*);
__declspec(dllimport) int     WINAPI MultiByteToWideChar(UINT, DWORD, LPCSTR, int, LPWSTR, int);
__declspec(dllimport) int     WINAPI WideCharToMultiByte(UINT, DWORD, LPCWSTR, int, LPSTR, int, LPCSTR, BOOL*);
__declspec(dllimport) HANDLE  WINAPI CreateFileW(LPCWSTR, DWORD, DWORD, LPVOID, DWORD, DWORD, HANDLE);
__declspec(dllimport) BOOL    WINAPI WriteFile(HANDLE, LPCVOID, DWORD, DWORD*, LPVOID);
__declspec(dllimport) BOOL    WINAPI CloseHandle(HANDLE);
__declspec(dllimport) BOOL    WINAPI CreateDirectoryW(LPCWSTR, LPVOID);
__declspec(dllimport) DWORD   WINAPI GetPrivateProfileStringW(LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, DWORD, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI WritePrivateProfileStringW(LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR);
__declspec(dllimport) DWORD   WINAPI GetPrivateProfileSectionW(LPCWSTR, LPWSTR, DWORD, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI WritePrivateProfileSectionW(LPCWSTR, LPCWSTR, LPCWSTR);
__declspec(dllimport) UINT    WINAPI GetPrivateProfileIntW(LPCWSTR, LPCWSTR, INT, LPCWSTR);
__declspec(dllimport) HANDLE  WINAPI GetCurrentProcess(void);
__declspec(dllimport) LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER);
__declspec(dllimport) BOOL    WINAPI SetDefaultDllDirectories(DWORD);
__declspec(dllimport) DWORD   WINAPI GetLastError(void);
__declspec(dllimport) LPWSTR  WINAPI GetCommandLineW(void);
__declspec(dllimport) HANDLE  WINAPI CreateMutexW(LPVOID, BOOL, LPCWSTR);
__declspec(dllimport) HANDLE  WINAPI OpenMutexW(DWORD, BOOL, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI DeviceIoControl(HANDLE, DWORD, LPVOID, DWORD, LPVOID, DWORD, DWORD*, LPVOID);
__declspec(dllimport) HANDLE  WINAPI CreateEventW(LPVOID, BOOL, BOOL, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI SetEvent(HANDLE);
__declspec(dllimport) void    WINAPI InitializeSRWLock(SRWLOCK*);
__declspec(dllimport) BOOL    WINAPI GetSystemPowerStatus(SYSTEM_POWER_STATUS*);
__declspec(dllimport) DWORD   WINAPI GetTempPathW(DWORD, LPWSTR);
__declspec(dllimport) DWORD   WINAPI GetEnvironmentVariableW(LPCWSTR, LPWSTR, DWORD);
__declspec(dllimport) BOOL    WINAPI DeleteFileW(LPCWSTR);
__declspec(dllimport) BOOL    WINAPI MoveFileExW(LPCWSTR, LPCWSTR, DWORD);
__declspec(dllimport) UINT    WINAPI GetSystemDirectoryW(LPWSTR, UINT);
__declspec(dllimport) void    WINAPI AcquireSRWLockExclusive(SRWLOCK*);
__declspec(dllimport) void    WINAPI ReleaseSRWLockExclusive(SRWLOCK*);
__declspec(dllimport) HANDLE  WINAPI LocalFree(HANDLE);
__declspec(dllimport) DWORD   WINAPI GetLogicalDrives(void);
__declspec(dllimport) UINT    WINAPI GetDriveTypeW(LPCWSTR);
__declspec(dllimport) BOOL    WINAPI GetVolumeInformationW(LPCWSTR, LPWSTR, DWORD, DWORD*, DWORD*, DWORD*, LPWSTR, DWORD);
__declspec(dllimport) BOOL    WINAPI GetDiskFreeSpaceExW(LPCWSTR, ULONGLONG*, ULONGLONG*, ULONGLONG*);
__declspec(dllimport) BOOL    WINAPI SetThreadErrorMode(DWORD, DWORD*);
__declspec(dllimport) BOOL    WINAPI GetDevicePowerState(HANDLE, BOOL*);
__declspec(dllimport) UINT    WINAPI GetSystemWindowsDirectoryW(LPWSTR, UINT);
__declspec(dllimport) BOOL    WINAPI K32GetPerformanceInfo(void*, DWORD);
__declspec(dllimport) void    WINAPI GetSystemTimeAsFileTime(void*);
__declspec(dllimport) DWORD   WINAPI GetCurrentProcessId(void);
__declspec(dllimport) BOOL    WINAPI CreatePipe(HANDLE*, HANDLE*, void*, DWORD);
__declspec(dllimport) BOOL    WINAPI SetHandleInformation(HANDLE, DWORD, DWORD);
__declspec(dllimport) BOOL    WINAPI PeekNamedPipe(HANDLE, LPVOID, DWORD, DWORD*, DWORD*, DWORD*);
__declspec(dllimport) BOOL    WINAPI CreateProcessW(LPCWSTR, LPWSTR, void*, void*, BOOL, DWORD, LPVOID, LPCWSTR, void*, void*);
__declspec(dllimport) BOOL    WINAPI TerminateProcess(HANDLE, UINT);
__declspec(dllimport) DWORD   WINAPI ResumeThread(HANDLE);
__declspec(dllimport) HANDLE  WINAPI CreateJobObjectW(void*, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI SetInformationJobObject(HANDLE, int, void*, DWORD);
__declspec(dllimport) BOOL    WINAPI AssignProcessToJobObject(HANDLE, HANDLE);
__declspec(dllimport) DWORD   WINAPI GetFileAttributesW(LPCWSTR);
__declspec(dllimport) BOOL    WINAPI FileTimeToLocalFileTime(const void*, void*);
__declspec(dllimport) BOOL    WINAPI FileTimeToSystemTime(const void*, SYSTEMTIME*);
__declspec(dllimport) HGLOBAL WINAPI GlobalAlloc(UINT, SIZE_T);
__declspec(dllimport) void*   WINAPI GlobalLock(HGLOBAL);
__declspec(dllimport) BOOL    WINAPI GlobalUnlock(HGLOBAL);
__declspec(dllimport) HGLOBAL WINAPI GlobalFree(HGLOBAL);

// user32
__declspec(dllimport) WORD    WINAPI RegisterClassExW(const WNDCLASSEXW*);
__declspec(dllimport) HWND    WINAPI CreateWindowExW(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
__declspec(dllimport) LRESULT WINAPI DefWindowProcW(HWND, UINT, WPARAM, LPARAM);
__declspec(dllimport) BOOL    WINAPI ShowWindow(HWND, int);
__declspec(dllimport) BOOL    WINAPI SetForegroundWindow(HWND);
__declspec(dllimport) BOOL    WINAPI UpdateWindow(HWND);
__declspec(dllimport) BOOL    WINAPI DestroyWindow(HWND);
__declspec(dllimport) BOOL    WINAPI GetMessageW(MSG*, HWND, UINT, UINT);
__declspec(dllimport) BOOL    WINAPI PeekMessageW(MSG*, HWND, UINT, UINT, UINT);
#ifndef PM_REMOVE
#define PM_REMOVE 0x0001
#endif
__declspec(dllimport) BOOL    WINAPI TranslateMessage(const MSG*);
__declspec(dllimport) LRESULT WINAPI DispatchMessageW(const MSG*);
__declspec(dllimport) void    WINAPI PostQuitMessage(int);
__declspec(dllimport) UINT_PTR WINAPI SetTimer(HWND, UINT_PTR, UINT, TIMERPROC);
__declspec(dllimport) BOOL    WINAPI KillTimer(HWND, UINT_PTR);
__declspec(dllimport) BOOL    WINAPI InvalidateRect(HWND, const RECT*, BOOL);
__declspec(dllimport) HDC     WINAPI BeginPaint(HWND, PAINTSTRUCT*);
__declspec(dllimport) BOOL    WINAPI EndPaint(HWND, const PAINTSTRUCT*);
__declspec(dllimport) BOOL    WINAPI GetClientRect(HWND, RECT*);
__declspec(dllimport) int     WINAPI FillRect(HDC, const RECT*, HBRUSH);
__declspec(dllimport) int     WINAPI DrawTextW(HDC, LPCWSTR, int, RECT*, UINT);
__declspec(dllimport) HCURSOR WINAPI LoadCursorW(HINSTANCE, LPCWSTR);
__declspec(dllimport) HANDLE  WINAPI LoadImageW(HINSTANCE, LPCWSTR, UINT, int, int, UINT);
__declspec(dllimport) HCURSOR WINAPI SetCursor(HCURSOR);
__declspec(dllimport) HWND    WINAPI SetCapture(HWND);
__declspec(dllimport) BOOL    WINAPI ReleaseCapture(void);
__declspec(dllimport) HWND    WINAPI GetCapture(void);
__declspec(dllimport) BOOL    WINAPI TrackMouseEvent(TRACKMOUSEEVENT*);
__declspec(dllimport) short   WINAPI GetKeyState(int);
__declspec(dllimport) int     WINAPI MessageBoxW(HWND, LPCWSTR, LPCWSTR, UINT);
__declspec(dllimport) BOOL    WINAPI SetWindowPos(HWND, HWND, int, int, int, int, UINT);
__declspec(dllimport) BOOL    WINAPI SetWindowTextW(HWND, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI IsIconic(HWND);
__declspec(dllimport) BOOL    WINAPI SystemParametersInfoW(UINT, UINT, LPVOID, UINT);
struct HIGHCONTRASTW { UINT cbSize; DWORD dwFlags; LPWSTR lpszDefaultScheme; };
#ifndef SPI_GETHIGHCONTRAST
#define SPI_GETHIGHCONTRAST 0x0042
#endif
#ifndef HCF_HIGHCONTRASTON
#define HCF_HIGHCONTRASTON 0x00000001
#endif
#ifndef WM_SETTINGCHANGE
#define WM_SETTINGCHANGE 0x001A
#endif
__declspec(dllimport) BOOL    WINAPI GetCursorPos(POINT*);
__declspec(dllimport) void    WINAPI keybd_event(BYTE, BYTE, DWORD, ULONG_PTR);
__declspec(dllimport) HWND    WINAPI FindWindowW(LPCWSTR, LPCWSTR);
__declspec(dllimport) HWND    WINAPI FindWindowExW(HWND, HWND, LPCWSTR, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI GetWindowRect(HWND, RECT*);
__declspec(dllimport) BOOL    WINAPI MoveWindow(HWND, int, int, int, int, BOOL);
__declspec(dllimport) HWND    WINAPI SetParent(HWND, HWND);
__declspec(dllimport) HWND    WINAPI GetAncestor(HWND, UINT);
__declspec(dllimport) HWND    WINAPI GetWindow(HWND, UINT);
// A timer Windows may fire up to tolMs late so it can share the wake-up with other programs' timers (fewer CPU wake-ups,
// lower idle power). Falls back to SetTimer where SetCoalescableTimer is missing.
void set_timer_lazy(HWND h, UINT_PTR id, UINT ms, ULONG tolMs);
__declspec(dllimport) BOOL    WINAPI SetLayeredWindowAttributes(HWND, COLORREF, BYTE, DWORD);
__declspec(dllimport) int     WINAPI GetSystemMetrics(int);
__declspec(dllimport) BOOL    WINAPI EnumDisplayDevicesW(LPCWSTR, DWORD, void*, DWORD);   // DISPLAY_DEVICEW, 840 bytes
__declspec(dllimport) BOOL    WINAPI EnumDisplaySettingsW(LPCWSTR, DWORD, void*);          // DEVMODEW, 220 bytes
__declspec(dllimport) LONG    WINAPI ChangeDisplaySettingsExW(LPCWSTR, void*, HWND, DWORD, void*);   // DEVMODEW
__declspec(dllimport) BOOL    WINAPI SetWindowDisplayAffinity(HWND, DWORD);
__declspec(dllimport) BOOL    WINAPI IsWindow(HWND);
__declspec(dllimport) BOOL    WINAPI PostMessageW(HWND, UINT, WPARAM, LPARAM);
__declspec(dllimport) UINT    WINAPI RegisterWindowMessageW(LPCWSTR);
__declspec(dllimport) HMENU   WINAPI CreatePopupMenu(void);
__declspec(dllimport) BOOL    WINAPI AppendMenuW(HMENU, UINT, UINT_PTR, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI TrackPopupMenu(HMENU, UINT, int, int, int, HWND, const RECT*);
__declspec(dllimport) BOOL    WINAPI DestroyMenu(HMENU);
__declspec(dllimport) int     WINAPI SetWindowRgn(HWND, HRGN, BOOL);
__declspec(dllimport) HDC     WINAPI GetDC(HWND);
__declspec(dllimport) int     WINAPI ReleaseDC(HWND, HDC);
__declspec(dllimport) BOOL    WINAPI ScreenToClient(HWND, POINT*);
__declspec(dllimport) int     __cdecl wsprintfW(LPWSTR, LPCWSTR, ...);

__declspec(dllimport) BOOL    WINAPI OpenClipboard(HWND);
__declspec(dllimport) BOOL    WINAPI CloseClipboard(void);
__declspec(dllimport) BOOL    WINAPI EmptyClipboard(void);
__declspec(dllimport) HANDLE  WINAPI SetClipboardData(UINT, HANDLE);
__declspec(dllimport) HANDLE  WINAPI GetClipboardData(UINT);
#define CF_UNICODETEXT 13
#define GMEM_MOVEABLE 0x0002
__declspec(dllimport) BOOL    WINAPI UpdateLayeredWindow(HWND, HDC, POINT*, SIZE*, HDC, POINT*, COLORREF, BLENDFUNCTION*, DWORD);
__declspec(dllimport) BOOL    WINAPI RegisterHotKey(HWND, int, UINT, UINT);
__declspec(dllimport) BOOL    WINAPI UnregisterHotKey(HWND, int);
__declspec(dllimport) HANDLE  WINAPI MonitorFromWindow(HWND, DWORD);
__declspec(dllimport) BOOL    WINAPI GetMonitorInfoW(HANDLE, void*);
typedef BOOL (WINAPI *MONITORENUMPROC)(HANDLE, HDC, RECT*, LPARAM);
struct CURSORINFO { DWORD cbSize, flags; HANDLE hCursor; POINT ptScreenPos; };
struct ICONINFO { BOOL fIcon; DWORD xHotspot, yHotspot; HBITMAP hbmMask, hbmColor; };
__declspec(dllimport) BOOL    WINAPI EnumDisplayMonitors(HDC, const RECT*, MONITORENUMPROC, LPARAM);
__declspec(dllimport) BOOL    WINAPI GetCursorInfo(CURSORINFO*);
__declspec(dllimport) BOOL    WINAPI GetIconInfo(HANDLE, ICONINFO*);
__declspec(dllimport) BOOL    WINAPI DrawIconEx(HDC, int, int, HANDLE, int, int, UINT, HBRUSH, UINT);
__declspec(dllimport) HWND    WINAPI GetForegroundWindow(void);
__declspec(dllimport) DWORD   WINAPI GetWindowThreadProcessId(HWND, DWORD*);
typedef BOOL (CALLBACK *WNDENUMPROC)(HWND, LPARAM);
__declspec(dllimport) BOOL    WINAPI EnumWindows(WNDENUMPROC, LPARAM);
__declspec(dllimport) BOOL    WINAPI IsWindowVisible(HWND);
__declspec(dllimport) int     WINAPI GetWindowTextLengthW(HWND);
__declspec(dllimport) int     WINAPI GetClassNameW(HWND, LPWSTR, int);
__declspec(dllimport) BOOL    WINAPI ChangeWindowMessageFilterEx(HWND, UINT, DWORD, void*);
#define WM_HOTKEY 0x0312
#define MOD_CONTROL 0x0002
#define MOD_SHIFT 0x0004
#define MOD_NOREPEAT 0x4000
#define ULW_ALPHA 0x00000002
#define AC_SRC_ALPHA 0x01
#define MONITOR_DEFAULTTOPRIMARY 1
#define RGN_AND 1
#define COLORONCOLOR 3
#define WS_EX_TRANSPARENT 0x00000020
// gdi32
__declspec(dllimport) HFONT   WINAPI CreateFontIndirectW(const LOGFONTW*);
__declspec(dllimport) HRGN    WINAPI CreateRoundRectRgn(int, int, int, int, int, int);
__declspec(dllimport) HANDLE  WINAPI AddFontMemResourceEx(LPVOID, DWORD, LPVOID, DWORD*);
__declspec(dllimport) BOOL    WINAPI RemoveFontMemResourceEx(HANDLE);
__declspec(dllimport) int     WINAPI CombineRgn(HRGN, HRGN, HRGN, int);
__declspec(dllimport) HGDIOBJ WINAPI SelectObject(HDC, HGDIOBJ);
__declspec(dllimport) BOOL    WINAPI DeleteObject(HGDIOBJ);
__declspec(dllimport) HGDIOBJ WINAPI GetStockObject(int);
__declspec(dllimport) HPEN    WINAPI CreatePen(int, int, COLORREF);
__declspec(dllimport) HBRUSH  WINAPI CreateSolidBrush(COLORREF);
__declspec(dllimport) COLORREF WINAPI SetDCBrushColor(HDC, COLORREF);
__declspec(dllimport) COLORREF WINAPI SetDCPenColor(HDC, COLORREF);
__declspec(dllimport) COLORREF WINAPI SetTextColor(HDC, COLORREF);
__declspec(dllimport) int     WINAPI SetBkMode(HDC, int);
__declspec(dllimport) HDC     WINAPI CreateCompatibleDC(HDC);
__declspec(dllimport) HBITMAP WINAPI CreateCompatibleBitmap(HDC, int, int);
__declspec(dllimport) BOOL    WINAPI GdiFlush(void);
__declspec(dllimport) int     WINAPI SetTextCharacterExtra(HDC, int);
__declspec(dllimport) BOOL    WINAPI TextOutW(HDC, int, int, LPCWSTR, int);
__declspec(dllimport) HBITMAP WINAPI CreateDIBSection(HDC, const BITMAPINFO*, UINT, void**, HANDLE, DWORD);
__declspec(dllimport) BOOL    WINAPI DeleteDC(HDC);
__declspec(dllimport) BOOL    WINAPI BitBlt(HDC, int, int, int, int, HDC, int, int, DWORD);
__declspec(dllimport) BOOL    WINAPI RoundRect(HDC, int, int, int, int, int, int);
__declspec(dllimport) BOOL    WINAPI Rectangle(HDC, int, int, int, int);
__declspec(dllimport) BOOL    WINAPI Ellipse(HDC, int, int, int, int);
__declspec(dllimport) BOOL    WINAPI MoveToEx(HDC, int, int, POINT*);
__declspec(dllimport) BOOL    WINAPI LineTo(HDC, int, int);
__declspec(dllimport) BOOL    WINAPI Polyline(HDC, const POINT*, int);
__declspec(dllimport) BOOL    WINAPI Polygon(HDC, const POINT*, int);
__declspec(dllimport) BOOL    WINAPI GetTextExtentPoint32W(HDC, LPCWSTR, int, SIZE*);
__declspec(dllimport) int     WINAPI IntersectClipRect(HDC, int, int, int, int);
__declspec(dllimport) int     WINAPI ExtSelectClipRgn(HDC, HRGN, int);
__declspec(dllimport) BOOL    WINAPI StretchBlt(HDC, int, int, int, int, HDC, int, int, int, int, DWORD);
__declspec(dllimport) int     WINAPI SetStretchBltMode(HDC, int);
__declspec(dllimport) BOOL    WINAPI SetBrushOrgEx(HDC, int, int, POINT*);
__declspec(dllimport) int     WINAPI SaveDC(HDC);
__declspec(dllimport) BOOL    WINAPI RestoreDC(HDC, int);

// msimg32
__declspec(dllimport) BOOL    WINAPI GradientFill(HDC, TRIVERTEX*, ULONG, LPVOID, ULONG, ULONG);
__declspec(dllimport) BOOL    WINAPI AlphaBlend(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);

// advapi32
__declspec(dllimport) LONG    WINAPI RegOpenKeyExW(HKEY, LPCWSTR, DWORD, DWORD, HKEY*);
__declspec(dllimport) LONG    WINAPI RegCreateKeyExW(HKEY, LPCWSTR, DWORD, LPWSTR, DWORD, DWORD, void*, HKEY*, DWORD*);
__declspec(dllimport) LONG    WINAPI RegQueryValueExW(HKEY, LPCWSTR, DWORD*, DWORD*, BYTE*, DWORD*);
__declspec(dllimport) LONG    WINAPI RegEnumKeyExW(HKEY, DWORD, LPWSTR, DWORD*, DWORD*, LPWSTR, DWORD*, void*);
__declspec(dllimport) LONG    WINAPI RegCloseKey(HKEY);
__declspec(dllimport) LONG    WINAPI RegSetValueExW(HKEY, LPCWSTR, DWORD, DWORD, const BYTE*, DWORD);
__declspec(dllimport) LONG    WINAPI RegDeleteValueW(HKEY, LPCWSTR);
__declspec(dllimport) BOOL    WINAPI OpenProcessToken(HANDLE, DWORD, HANDLE*);
__declspec(dllimport) BOOL    WINAPI GetTokenInformation(HANDLE, int, LPVOID, DWORD, DWORD*);
__declspec(dllimport) SC_HANDLE WINAPI OpenSCManagerW(LPCWSTR, LPCWSTR, DWORD);
__declspec(dllimport) SC_HANDLE WINAPI OpenServiceW(SC_HANDLE, LPCWSTR, DWORD);
__declspec(dllimport) BOOL    WINAPI CloseServiceHandle(SC_HANDLE);

// shell32
__declspec(dllimport) HINSTANCE WINAPI ShellExecuteW(HWND, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, INT);
__declspec(dllimport) BOOL      WINAPI ShellExecuteExW(SHELLEXECUTEINFOW*);
__declspec(dllimport) BOOL      WINAPI Shell_NotifyIconW(DWORD, void*);
__declspec(dllimport) HRESULT   WINAPI SHGetFolderPathW(HWND, int, HANDLE, DWORD, LPWSTR);
}
