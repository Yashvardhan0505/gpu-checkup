#include "platform.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <iostream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#ifdef _MSC_VER
#pragma comment(lib, "shell32.lib")
#endif
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif
#else
#include <sys/utsname.h>
#include <unistd.h>
#endif

#include "common.h"

namespace gc {

namespace {
std::atomic<bool> g_interrupted{false};

#ifdef _WIN32
BOOL WINAPI ctrl_handler(DWORD type) {
  if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
    if (g_interrupted.exchange(true)) return FALSE;  // second Ctrl+C: default handling (exit)
    return TRUE;
  }
  return FALSE;
}
#else
void sig_handler(int) {
  if (g_interrupted.exchange(true)) std::_Exit(130);
}
#endif

bool local_tm(std::tm& out) {
  std::time_t t = std::time(nullptr);
#ifdef _WIN32
  return localtime_s(&out, &t) == 0;
#else
  return localtime_r(&t, &out) != nullptr;
#endif
}
}  // namespace

bool platform_init_console() {
#ifdef _WIN32
  SetConsoleOutputCP(CP_UTF8);
  HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD mode = 0;
  if (h == INVALID_HANDLE_VALUE || !GetConsoleMode(h, &mode)) return false;
  return SetConsoleMode(h, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
#else
  return isatty(1) != 0;
#endif
}

bool stdout_is_terminal() {
#ifdef _WIN32
  DWORD mode = 0;
  HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
  return h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode) != 0;
#else
  return isatty(1) != 0;
#endif
}

PowerSource power_source() {
#ifdef _WIN32
  SYSTEM_POWER_STATUS s;
  if (!GetSystemPowerStatus(&s)) return PowerSource::Unknown;
  if (s.BatteryFlag == 128) return PowerSource::Desktop;  // "no system battery"
  if (s.ACLineStatus == 1) return PowerSource::AC;
  if (s.ACLineStatus == 0) return PowerSource::Battery;
  return PowerSource::Unknown;
#else
  return PowerSource::Unknown;
#endif
}

void platform_install_interrupt_handler() {
#ifdef _WIN32
  SetConsoleCtrlHandler(ctrl_handler, TRUE);
#else
  std::signal(SIGINT, sig_handler);
#endif
}

bool interrupted() { return g_interrupted.load(); }

std::string platform_os_description() {
#ifdef _WIN32
  // GetVersionEx lies to unmanifested apps; RtlGetVersion does not.
  typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW*);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  if (ntdll) {
    RtlGetVersionFn fn = (RtlGetVersionFn)(void*)GetProcAddress(ntdll, "RtlGetVersion");
    OSVERSIONINFOW vi;
    ZeroMemory(&vi, sizeof(vi));
    vi.dwOSVersionInfoSize = sizeof(vi);
    if (fn && fn(&vi) == 0) {
      const char* name = (vi.dwMajorVersion == 10 && vi.dwBuildNumber >= 22000) ? "Windows 11" : "Windows";
      if (vi.dwMajorVersion == 10 && vi.dwBuildNumber < 22000) name = "Windows 10";
      return fmt("%s (build %lu)", name, (unsigned long)vi.dwBuildNumber);
    }
  }
  return "Windows";
#else
  struct utsname u;
  if (uname(&u) == 0) return std::string(u.sysname) + " " + u.release;
  return "unknown OS";
#endif
}

std::string local_time_human() {
  std::tm tm{};
  if (!local_tm(tm)) return "unknown time";
  char buf[64];
  std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
  return buf;
}

std::string local_time_compact() {
  std::tm tm{};
  if (!local_tm(tm)) return "time";
  char buf[64];
  std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
  return buf;
}

bool launched_from_explorer() {
#ifdef _WIN32
  DWORD procs[4];
  DWORD n = GetConsoleProcessList(procs, 4);
  return n == 1;  // only us: Windows created this console for a double-click
#else
  return false;
#endif
}

void open_in_default_app(const std::string& path) {
#ifdef _WIN32
  ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
  (void)path;
#endif
}

void wait_for_enter() {
  std::printf("\nPress Enter to close this window...");
  std::fflush(stdout);
  std::string line;
  std::getline(std::cin, line);
}

std::string absolute_path(const std::string& p) {
  // path::string() can throw on Windows when a folder name has characters the
  // ANSI code page cannot represent; fall back to the relative path then.
  try {
    std::error_code ec;
    auto a = std::filesystem::absolute(std::filesystem::path(p), ec);
    if (ec) return p;
    return a.lexically_normal().string();
  } catch (...) {
    return p;
  }
}

bool ensure_directory(const std::string& p, std::string& err) {
  std::error_code ec;
  std::filesystem::path path(p);
  if (std::filesystem::is_directory(path, ec)) return true;
  if (!std::filesystem::create_directories(path, ec) || ec) {
    if (std::filesystem::is_directory(path)) return true;
    err = "could not create folder '" + p + "': " + ec.message();
    return false;
  }
  return true;
}

}  // namespace gc
