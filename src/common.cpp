#include "common.h"

#include <cctype>
#include <cstdarg>
#include <cstdio>

namespace gc {

const char* status_label(Status s) {
  switch (s) {
    case Status::Pass: return "PASS";
    case Status::Warn: return "WARN";
    case Status::Fail: return "FAIL";
    case Status::Info: return "INFO";
    case Status::Skip: return "SKIP";
    case Status::Error: return "ERROR";
  }
  return "?";
}

const char* power_source_label(PowerSource p) {
  switch (p) {
    case PowerSource::AC: return "plugged in (AC)";
    case PowerSource::Battery: return "on battery";
    case PowerSource::Desktop: return "mains (no battery)";
    default: return "unknown";
  }
}

int status_severity(Status s) {
  switch (s) {
    case Status::Fail: return 4;
    case Status::Error: return 3;
    case Status::Warn: return 2;
    case Status::Pass: return 1;
    default: return 0;
  }
}

std::string fmt(const char* f, ...) {
  char stack_buf[512];
  va_list ap;
  va_start(ap, f);
  va_list ap2;
  va_copy(ap2, ap);
  int n = std::vsnprintf(stack_buf, sizeof(stack_buf), f, ap);
  va_end(ap);
  if (n < 0) {
    va_end(ap2);
    return std::string();
  }
  if (n < (int)sizeof(stack_buf)) {
    va_end(ap2);
    return std::string(stack_buf, (size_t)n);
  }
  std::string out((size_t)n + 1, '\0');
  std::vsnprintf(&out[0], out.size(), f, ap2);
  va_end(ap2);
  out.resize((size_t)n);
  return out;
}

std::string fmt_bytes(uint64_t bytes) {
  const double gib = 1024.0 * 1024.0 * 1024.0;
  const double mib = 1024.0 * 1024.0;
  if (bytes >= (uint64_t)gib) return fmt("%.1f GB", (double)bytes / gib);
  if (bytes >= (uint64_t)mib) return fmt("%.0f MB", (double)bytes / mib);
  return fmt("%llu B", (unsigned long long)bytes);
}

std::string fmt_gbps(double v) {
  if (v >= 100.0) return fmt("%.0f GB/s", v);
  return fmt("%.1f GB/s", v);
}

std::string fmt_pct(double frac) { return fmt("%.0f%%", frac * 100.0); }

std::string fmt_cc(int major, int minor) {
  return fmt("sm_%d%d (%d.%d)", major, minor, major, minor);
}

std::string cuda_version_string(int v) {
  if (v <= 0) return "unknown";
  return fmt("%d.%d", v / 1000, (v % 1000) / 10);
}

std::string join(const std::vector<std::string>& v, const std::string& sep) {
  std::string out;
  for (size_t i = 0; i < v.size(); ++i) {
    if (i) out += sep;
    out += v[i];
  }
  return out;
}

std::string lower(std::string s) {
  for (auto& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

std::string sanitize_filename(const std::string& s) {
  std::string out;
  bool last_dash = false;
  for (char c : s) {
    unsigned char u = (unsigned char)c;
    if (std::isalnum(u)) {
      out += c;
      last_dash = false;
    } else if (!last_dash && !out.empty()) {
      out += '-';
      last_dash = true;
    }
  }
  while (!out.empty() && out.back() == '-') out.pop_back();
  if (out.empty()) out = "gpu";
  return out;
}

bool contains(const std::vector<std::string>& v, const std::string& x) {
  for (const auto& e : v)
    if (e == x) return true;
  return false;
}

}  // namespace gc
