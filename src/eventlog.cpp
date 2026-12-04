#include "eventlog.h"

#include <algorithm>
#include <cstdlib>
#include <map>

#include "common.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winevt.h>
#ifdef _MSC_VER
#pragma comment(lib, "wevtapi.lib")
#endif
#endif

namespace gc {

std::string xml_unescape(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] != '&') {
      out += s[i];
      continue;
    }
    size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 10) {
      out += s[i];
      continue;
    }
    std::string ent = s.substr(i + 1, semi - i - 1);
    if (ent == "amp") out += '&';
    else if (ent == "lt") out += '<';
    else if (ent == "gt") out += '>';
    else if (ent == "quot") out += '"';
    else if (ent == "apos") out += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      long code = (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X'))
                      ? std::strtol(ent.c_str() + 2, nullptr, 16)
                      : std::strtol(ent.c_str() + 1, nullptr, 10);
      if (code > 0 && code < 128) out += (char)code;
      else out += ' ';
    } else {
      out += s.substr(i, semi - i + 1);
    }
    i = semi;
  }
  return out;
}

namespace {

// Value of attr="..." or attr='...' after position `from`; empty if missing.
std::string attr_after(const std::string& xml, size_t from, const char* attr) {
  size_t a = xml.find(attr, from);
  if (a == std::string::npos) return std::string();
  size_t q = a + std::char_traits<char>::length(attr);
  while (q < xml.size() && (xml[q] == ' ' || xml[q] == '=')) ++q;
  if (q >= xml.size() || (xml[q] != '\'' && xml[q] != '"')) return std::string();
  char quote = xml[q];
  size_t end = xml.find(quote, q + 1);
  if (end == std::string::npos) return std::string();
  return xml.substr(q + 1, end - q - 1);
}

std::string format_system_time(const std::string& iso) {
  // "2026-11-20T15:44:01.1234567Z" -> "2026-11-20 15:44:01 UTC"
  if (iso.size() < 19) return iso;
  std::string out = iso.substr(0, 10) + " " + iso.substr(11, 8) + " UTC";
  return out;
}

}  // namespace

bool parse_event_xml(const std::string& xml, DriverEvent& out) {
  size_t prov = xml.find("<Provider");
  if (prov == std::string::npos) return false;
  out.provider = attr_after(xml, prov, "Name");
  size_t eid = xml.find("<EventID");
  if (eid == std::string::npos) return false;
  size_t gt = xml.find('>', eid);
  if (gt == std::string::npos) return false;
  out.event_id = std::atoi(xml.c_str() + gt + 1);
  size_t tc = xml.find("<TimeCreated");
  if (tc != std::string::npos) out.time_utc = format_system_time(attr_after(xml, tc, "SystemTime"));

  std::vector<std::string> parts;
  size_t pos = xml.find("<EventData");
  size_t stop = pos == std::string::npos ? std::string::npos : xml.find("</EventData>", pos);
  while (pos != std::string::npos) {
    size_t d = xml.find("<Data", pos);
    if (d == std::string::npos || (stop != std::string::npos && d > stop)) break;
    size_t tag_end = xml.find('>', d);
    if (tag_end == std::string::npos) break;
    if (xml[tag_end - 1] == '/') {  // <Data/> or <Data Name='x'/>
      pos = tag_end + 1;
      continue;
    }
    size_t close = xml.find("</Data>", tag_end);
    if (close == std::string::npos) break;
    std::string text = xml_unescape(xml.substr(tag_end + 1, close - tag_end - 1));
    if (!text.empty()) parts.push_back(text);
    pos = close + 7;
  }
  if (out.provider == "Display" && out.event_id == 4101) {
    std::string drv = parts.empty() ? "nvlddmkm" : parts[0];
    out.message = "Display driver " + drv + " stopped responding and recovered (TDR)";
  } else {
    out.message = join(parts, " | ");
  }
  if (out.message.size() > 240) out.message = out.message.substr(0, 237) + "...";
  return !out.provider.empty() && out.event_id > 0;
}

void tally_events(const std::vector<DriverEvent>& events, EventLogScan& scan) {
  std::map<int, int> by_id;
  for (const auto& e : events) {
    if (e.provider == "Display" && e.event_id == 4101) {
      scan.tdr_count++;
    } else if (lower(e.provider) == "nvlddmkm") {
      scan.nvlddmkm_count++;
      by_id[e.event_id]++;
    }
  }
  scan.nvlddmkm_by_id.assign(by_id.begin(), by_id.end());
  std::sort(scan.nvlddmkm_by_id.begin(), scan.nvlddmkm_by_id.end(),
            [](const std::pair<int, int>& a, const std::pair<int, int>& b) {
              return a.second != b.second ? a.second > b.second : a.first < b.first;
            });
  std::vector<DriverEvent> sorted = events;
  // time_utc is ISO-like, so string order is time order.
  std::stable_sort(sorted.begin(), sorted.end(),
                   [](const DriverEvent& a, const DriverEvent& b) { return a.time_utc > b.time_utc; });
  if (sorted.size() > 8) sorted.resize(8);
  scan.recent = sorted;
}

#ifdef _WIN32

namespace {

std::string to_utf8(const wchar_t* w) {
  if (!w) return std::string();
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  if (n <= 1) return std::string();
  std::string out((size_t)n, '\0');
  WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
  out.resize((size_t)n - 1);
  return out;
}

bool run_query(const std::wstring& xpath, std::vector<DriverEvent>& out, std::string& err) {
  EVT_HANDLE q = EvtQuery(nullptr, L"System", xpath.c_str(),
                          EvtQueryChannelPath | EvtQueryReverseDirection);
  if (!q) {
    err = fmt("could not query the System event log (Windows error %lu)", (unsigned long)GetLastError());
    return false;
  }
  std::vector<wchar_t> buf(8192);
  EVT_HANDLE events[32];
  DWORD returned = 0;
  const size_t kMax = 5000;
  while (out.size() < kMax && EvtNext(q, 32, events, 2000, 0, &returned)) {
    for (DWORD i = 0; i < returned; ++i) {
      DWORD used = 0, props = 0;
      BOOL ok = EvtRender(nullptr, events[i], EvtRenderEventXml, (DWORD)(buf.size() * sizeof(wchar_t)),
                          buf.data(), &used, &props);
      if (!ok && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        buf.resize(used / sizeof(wchar_t) + 16);
        ok = EvtRender(nullptr, events[i], EvtRenderEventXml, (DWORD)(buf.size() * sizeof(wchar_t)),
                       buf.data(), &used, &props);
      }
      if (ok) {
        DriverEvent e;
        if (parse_event_xml(to_utf8(buf.data()), e)) out.push_back(e);
      }
      EvtClose(events[i]);
    }
  }
  EvtClose(q);
  return true;
}

}  // namespace

EventLogScan scan_driver_events(long long window_ms, long long skip_newest_ms) {
  EventLogScan scan;
  scan.supported = true;
  scan.window_hours = (double)window_ms / 3600000.0;
  if (window_ms < 1000) window_ms = 1000;
  if (skip_newest_ms < 0) skip_newest_ms = 0;
  // timediff() is the event's age in milliseconds.
  std::wstring age = L"timediff(@SystemTime) <= " + std::to_wstring(window_ms + skip_newest_ms);
  if (skip_newest_ms > 0) age += L" and timediff(@SystemTime) > " + std::to_wstring(skip_newest_ms);
  std::wstring q_nv = L"*[System[Provider[@Name='nvlddmkm'] and TimeCreated[" + age + L"]]]";
  std::wstring q_tdr = L"*[System[Provider[@Name='Display'] and (EventID=4101) and TimeCreated[" + age + L"]]]";
  std::vector<DriverEvent> events;
  std::string err;
  bool ok1 = run_query(q_nv, events, err);
  bool ok2 = run_query(q_tdr, events, err);
  scan.ok = ok1 || ok2;
  if (!scan.ok) scan.error = err;
  tally_events(events, scan);
  return scan;
}

#else

EventLogScan scan_driver_events(long long window_ms, long long) {
  EventLogScan scan;
  scan.supported = false;
  scan.window_hours = (double)window_ms / 3600000.0;
  scan.error = "the driver event log check is Windows only";
  return scan;
}

#endif

}  // namespace gc
