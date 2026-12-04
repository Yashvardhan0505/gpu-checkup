// Windows System event log scan for NVIDIA driver errors (provider "nvlddmkm")
// and display-driver resets (TDR, provider "Display", event 4101).
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace gc {

struct DriverEvent {
  std::string time_utc;  // "2026-11-20 15:44:01 UTC"
  int event_id = 0;
  std::string provider;
  std::string message;
};

struct EventLogScan {
  bool supported = false;  // false on non-Windows builds
  bool ok = false;
  std::string error;
  double window_hours = 0;
  int nvlddmkm_count = 0;
  int tdr_count = 0;
  std::vector<std::pair<int, int>> nvlddmkm_by_id;  // (event id, count), most frequent first
  std::vector<DriverEvent> recent;                   // newest first, at most 8
};

// Events from the window_ms before (now - skip_newest_ms). skip_newest_ms leaves out
// the newest events, e.g. the ones the "during the checkup" scan already covers.
EventLogScan scan_driver_events(long long window_ms, long long skip_newest_ms = 0);

// Portable helpers (unit-tested on every platform).
bool parse_event_xml(const std::string& xml, DriverEvent& out);
std::string xml_unescape(const std::string& s);
void tally_events(const std::vector<DriverEvent>& events, EventLogScan& scan);

}  // namespace gc
