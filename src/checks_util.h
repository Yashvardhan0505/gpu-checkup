// Small helpers shared by the checks_*.cpp files. Internal to the checks; not
// part of the checks.h interface.
#pragma once

#include <chrono>
#include <string>

#include "checks.h"

namespace gc {

using clk = std::chrono::steady_clock;

inline double secs_since(clk::time_point t0) {
  return std::chrono::duration<double>(clk::now() - t0).count();
}

inline void fact(CheckResult& r, const std::string& label, const std::string& value) {
  r.facts.push_back(Fact{label, value});
}

inline CheckResult make(const char* id, const char* title) {
  CheckResult r;
  r.id = id;
  r.title = title;
  return r;
}

inline void metric(CheckResult& r, const char* key, const char* label, const char* unit, double value, int better,
                   double tolerance, bool relative, int decimals) {
  Metric m;
  m.key = key;
  m.label = label;
  m.unit = unit;
  m.value = value;
  m.better = better;
  m.tolerance = tolerance;
  m.relative = relative;
  m.decimals = decimals;
  r.metrics.push_back(m);
}

inline std::string mmss(double s) {
  int t = (int)(s + 0.5);
  return fmt("%d:%02d", t / 60, t % 60);
}

inline bool is_loaded(const TelemetrySample& x) {
  if (x.util_pct >= 0 && x.util_pct < 50) return false;
  if (x.reasons >= 0 && (x.reasons & reason::GpuIdle)) return false;
  return true;
}

inline std::string driver_model_name(int m) {
  switch (m) {
    case 0: return "WDDM";
    case 1: return "TCC";
    case 2: return "MCDM";
    default: return "unknown";
  }
}

inline std::string link_str(int gen, int width) {
  if (gen <= 0 && width <= 0) return "unknown";
  return fmt("Gen%d x%d", gen, width);
}

}  // namespace gc
