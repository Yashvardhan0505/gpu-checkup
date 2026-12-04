// Shared measurements helpers, the verdict and the console line for each check.
#include "checks.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>

#include "checks_util.h"
#include "gpu_db.h"
#include "platform.h"
#include "sim_state.h"

namespace gc {

// ------------------------------------------------------------------ helpers

int fp32_lanes_per_sm(int major, int minor) {
  if (major == 6 && minor == 0) return 64;  // P100
  if (major == 7) return 64;                // Volta, Turing
  if (major == 8 && minor == 0) return 64;  // A100
  return 128;  // Maxwell, Pascal 6.1+, GA10x, Ada, Hopper, Blackwell
}

double pcie_lane_gbps(int gen) {
  switch (gen) {
    case 1: return 0.25;
    case 2: return 0.5;
    case 3: return 0.985;
    case 4: return 1.969;
    case 5: return 3.938;
    case 6: return 7.563;
    default: return 0.0;
  }
}

double theoretical_mem_gbps(const DeviceInfo& d) {
  if (d.max_mem_mhz <= 0 || d.bus_width_bits <= 0) return 0.0;
  // NVML reports the memory clock such that 2 transfers per clock match the
  // data-sheet bandwidth for GDDR6/6X/7 and HBM alike.
  return 2.0 * d.max_mem_mhz * 1e6 * (d.bus_width_bits / 8.0) / 1e9;
}

int default_max_temp(const DeviceInfo& d) {
  if (d.temp_slowdown_c > 0) return std::min(d.temp_slowdown_c - 2, 92);
  return 90;
}

LinkObservation observe_link(const std::vector<TelemetrySample>& s) {
  LinkObservation o;
  for (const auto& x : s) {
    if (x.pcie_gen <= 0 || x.pcie_width <= 0) continue;
    o.samples++;
    o.max_gen = std::max(o.max_gen, x.pcie_gen);
    o.max_width = std::max(o.max_width, x.pcie_width);
    o.min_gen = o.min_gen < 0 ? x.pcie_gen : std::min(o.min_gen, x.pcie_gen);
    o.min_width = o.min_width < 0 ? x.pcie_width : std::min(o.min_width, x.pcie_width);
  }
  return o;
}

bool is_laptop_gpu(const std::string& name) {
  std::string n = lower(name);
  return n.find("laptop") != std::string::npos || n.find("max-q") != std::string::npos ||
         n.find("mobile") != std::string::npos;
}

double median_loaded(const std::vector<TelemetrySample>& s, int TelemetrySample::*field) {
  std::vector<int> v;
  for (const auto& x : s)
    if (is_loaded(x) && x.*field > 0) v.push_back(x.*field);
  if (v.empty()) return -1.0;
  std::sort(v.begin(), v.end());
  size_t n = v.size();
  return n % 2 ? (double)v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

double avg_loaded(const std::vector<TelemetrySample>& s, int TelemetrySample::*field) {
  double sum = 0;
  int n = 0;
  for (const auto& x : s) {
    if (!is_loaded(x) || x.*field <= 0) continue;
    sum += x.*field;
    ++n;
  }
  return n ? sum / n : -1.0;
}

std::string verdict_word(Status s) {
  switch (s) {
    case Status::Pass: return "Healthy";
    case Status::Warn: return "Needs a look";
    case Status::Fail: return "Problems found";
    case Status::Error: return "Incomplete";
    default: return "Not tested";
  }
}

Status combine_verdict(const std::vector<CheckResult>& checks, std::string& text, bool simulated,
                       bool fault_injection, bool was_interrupted) {
  int fails = 0, errors = 0, warns = 0, passes = 0;
  for (const auto& c : checks) {
    switch (c.status) {
      case Status::Fail: ++fails; break;
      case Status::Error: ++errors; break;
      case Status::Warn: ++warns; break;
      case Status::Pass: ++passes; break;
      default: break;
    }
  }
  Status v;
  if (fails) {
    v = Status::Fail;
    text = fmt("%d check%s failed", fails, fails == 1 ? "" : "s");
    if (warns) text += fmt(", %d warning%s", warns, warns == 1 ? "" : "s");
  } else if (errors) {
    v = Status::Error;
    text = fmt("%d test%s could not finish", errors, errors == 1 ? "" : "s");
  } else if (warns) {
    v = Status::Warn;
    text = fmt("Usable, with %d warning%s to review", warns, warns == 1 ? "" : "s");
  } else if (passes) {
    v = Status::Pass;
    text = "Every check passed";
  } else {
    v = Status::Info;
    text = "Nothing was tested";
  }
  if (was_interrupted) text += " (stopped early with Ctrl+C)";
  if (fault_injection) text += " (fault-injection run, not a health verdict)";
  if (simulated) text += " (simulated GPU)";
  return v;
}

void print_check_line(Console& con, const CheckResult& r) {
  std::string label = fmt("%-5s", status_label(r.status));
  std::string title = r.title;
  if (title.size() < 28) title += std::string(28 - title.size(), ' ');
  con.print("  " + con.paint(r.status, label) + "  " + title + "  " + r.summary);
  bool show_notes = con.verbose || r.status == Status::Fail || r.status == Status::Warn || r.status == Status::Error;
  if (show_notes)
    for (const auto& n : r.notes) con.print("         " + con.dim("- " + n));
}

}  // namespace gc
