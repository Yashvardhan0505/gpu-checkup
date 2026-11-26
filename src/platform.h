// OS-specific bits: console setup, Ctrl+C, time strings, opening files.
#pragma once

#include <string>

#include "common.h"

namespace gc {

bool platform_init_console();  // returns true when ANSI colours can be used
bool stdout_is_terminal();
PowerSource power_source();  // AC / battery on laptops, Desktop when there is no battery
void platform_install_interrupt_handler();
bool interrupted();
std::string platform_os_description();
std::string local_time_human();    // "2026-11-27 00:12:45"
std::string local_time_compact();  // "20261127-001245"
bool launched_from_explorer();     // Windows: started by double-click (own console window)
void open_in_default_app(const std::string& path);
void wait_for_enter();
std::string absolute_path(const std::string& p);
bool ensure_directory(const std::string& p, std::string& err);

}  // namespace gc
