// Stand-in for <windows.h>: only the declarations gpu-checkup uses, with the
// Windows SDK signatures. Used by tools/check_windows_syntax.sh to type-check
// the Windows code paths with clang on Linux. Not used by real builds.
#pragma once
#include <string.h>
#include <time.h>
typedef unsigned long DWORD;
typedef int BOOL;
typedef long LONG;
typedef unsigned int UINT;
typedef void* HANDLE;
typedef void* PVOID;
typedef struct HINSTANCE__* HMODULE;
typedef HMODULE HINSTANCE;
typedef struct HWND__* HWND;
typedef wchar_t WCHAR;
typedef const char* LPCSTR;
typedef char* LPSTR;
typedef const wchar_t* LPCWSTR;
typedef DWORD* LPDWORD;
typedef DWORD* PDWORD;
typedef long long INT_PTR;
typedef INT_PTR (*FARPROC)();
typedef int errno_t;
#define WINAPI
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define CP_UTF8 65001
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define INVALID_HANDLE_VALUE ((HANDLE)(long long)-1)
#define CTRL_C_EVENT 0
#define CTRL_BREAK_EVENT 1
#define ERROR_INSUFFICIENT_BUFFER 122L
#define SW_SHOWNORMAL 1
#define LOAD_WITH_ALTERED_SEARCH_PATH 0x00000008
#define ZeroMemory(p, n) memset((p), 0, (n))
typedef struct _OSVERSIONINFOW {
  DWORD dwOSVersionInfoSize, dwMajorVersion, dwMinorVersion, dwBuildNumber, dwPlatformId;
  WCHAR szCSDVersion[128];
} OSVERSIONINFOW;
typedef BOOL(WINAPI* PHANDLER_ROUTINE)(DWORD CtrlType);
typedef unsigned char BYTE;
typedef struct _SYSTEM_POWER_STATUS {
  BYTE ACLineStatus;
  BYTE BatteryFlag;
  BYTE BatteryLifePercent;
  BYTE SystemStatusFlag;
  DWORD BatteryLifeTime;
  DWORD BatteryFullLifeTime;
} SYSTEM_POWER_STATUS, *LPSYSTEM_POWER_STATUS;
extern "C" {
HMODULE GetModuleHandleW(LPCWSTR lpModuleName);
FARPROC GetProcAddress(HMODULE hModule, LPCSTR lpProcName);
HMODULE LoadLibraryExA(LPCSTR lpLibFileName, HANDLE hFile, DWORD dwFlags);
BOOL FreeLibrary(HMODULE hLibModule);
DWORD GetEnvironmentVariableA(LPCSTR lpName, LPSTR lpBuffer, DWORD nSize);
BOOL SetConsoleOutputCP(UINT wCodePageID);
HANDLE GetStdHandle(DWORD nStdHandle);
BOOL GetConsoleMode(HANDLE hConsoleHandle, LPDWORD lpMode);
BOOL SetConsoleMode(HANDLE hConsoleHandle, DWORD dwMode);
BOOL SetConsoleCtrlHandler(PHANDLER_ROUTINE HandlerRoutine, BOOL Add);
DWORD GetConsoleProcessList(LPDWORD lpdwProcessList, DWORD dwProcessCount);
int WideCharToMultiByte(UINT CodePage, DWORD dwFlags, LPCWSTR lpWideCharStr, int cchWideChar, LPSTR lpMultiByteStr,
                        int cbMultiByte, LPCSTR lpDefaultChar, BOOL* lpUsedDefaultChar);
DWORD GetLastError(void);
BOOL GetSystemPowerStatus(LPSYSTEM_POWER_STATUS lpSystemPowerStatus);
errno_t localtime_s(struct tm* tmDest, const time_t* sourceTime);
}
