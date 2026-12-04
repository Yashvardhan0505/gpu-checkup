// gpu-checkup: shared types and small utilities.
// Everything in this header is plain C++17 so it can be included from .cu files,
// the simulated backend and the unit tests alike.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#define GPU_CHECKUP_VERSION "0.2.2"

namespace gc {

enum class Status { Pass, Warn, Fail, Info, Skip, Error };

const char* status_label(Status s);  // "PASS", "WARN", ...
int status_severity(Status s);       // Fail 4, Error 3, Warn 2, Pass 1, Info/Skip 0

struct Fact {
  std::string label;
  std::string value;
};

// A number a check measured, kept for comparing runs (--compare) and for scripts.
struct Metric {
  std::string key;    // stable id within its check, e.g. "copy_gbps"
  std::string label;  // "Memory bandwidth"
  std::string unit;   // "GB/s", "C", "%", "" (a count)
  double value = 0;
  int better = 0;          // +1 higher is better, -1 lower is better, 0 neither
  double tolerance = 0.05; // smaller changes count as "about the same"
  bool relative = true;    // tolerance is a fraction of the old value, else in `unit`
  int decimals = 0;        // for display
};

struct CheckResult {
  std::string id;
  std::string title;
  Status status = Status::Skip;
  std::string summary;             // one line, shown in console and report
  std::vector<std::string> notes;  // explanations / advice
  std::vector<Fact> facts;         // measured values
  double seconds = 0;
  // Optional headline number for the report's summary tiles.
  std::string tile_label, tile_value, tile_sub;
  std::vector<Metric> metrics;
};

// One telemetry snapshot. -1 means "not reported by this GPU / driver".
struct TelemetrySample {
  double t = 0;  // seconds since the sampler started
  int temp_c = -1;
  int sm_mhz = -1;
  int mem_mhz = -1;
  double power_w = -1;
  int fan_pct = -1;
  long long reasons = -1;  // NVML clock event (throttle) reason bitmask
  int util_pct = -1;
  int pcie_gen = -1;
  int pcie_width = -1;
  int hotspot_c = -1;       // hottest point on the die (Windows, NVAPI; not on RTX 50)
  int mem_junction_c = -1;  // memory chip junction (GDDR6X / GDDR7, Windows, NVAPI)
};

// NVML clock event reason bits (same values as nvml.h).
namespace reason {
constexpr long long GpuIdle = 0x1;
constexpr long long AppClocks = 0x2;
constexpr long long SwPowerCap = 0x4;
constexpr long long HwSlowdown = 0x8;
constexpr long long SyncBoost = 0x10;
constexpr long long SwThermal = 0x20;
constexpr long long HwThermal = 0x40;
constexpr long long HwPowerBrake = 0x80;
constexpr long long DisplayClocks = 0x100;
constexpr long long BoardLimit = 0x200;   // R615+: board (operating) limit policy
constexpr long long Reliability = 0x400;  // R615+: reliability policy, the normal boost ceiling
}  // namespace reason

struct DeviceInfo {
  // From CUDA (or the simulator)
  int index = 0;
  std::string name;
  int cc_major = 0, cc_minor = 0;
  int sm_count = 0;
  uint64_t total_mem = 0;
  uint64_t free_mem = 0;
  int bus_width_bits = 0;
  int l2_bytes = 0;
  std::string pci_bus_id;  // "0000:01:00.0"
  std::string uuid;        // "GPU-xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
  int cuda_driver_version = 0;
  int cuda_runtime_version = 0;
  bool tcc = false;
  bool laptop = false;  // "Laptop GPU" / "Max-Q" / "Mobile" in the name

  // From NVML (-1 / empty = unknown)
  bool nvml = false;
  std::string driver_version;
  std::string vbios;
  int max_sm_mhz = -1;
  int max_mem_mhz = -1;
  int pcie_max_gen = -1;      // best link this GPU + this slot can do
  int pcie_max_width = -1;
  int pcie_gpu_max_gen = -1;  // best link the GPU itself supports
  double power_limit_w = -1;
  double power_default_w = -1;
  double power_min_w = -1;
  double power_max_w = -1;
  int temp_slowdown_c = -1;
  int temp_shutdown_c = -1;
  int temp_gpu_max_c = -1;
  int driver_model = -1;    // 0 WDDM, 1 TCC, 2 MCDM (Windows only)
  int display_active = -1;  // 1 = drives a display
  int num_fans = -1;
  // Extra temperature sensors (see nvapi_thermal.h).
  bool hotspot_sensor = false;
  bool mem_junction_sensor = false;
  std::string thermal_note;  // why a sensor is not available
  std::string thermal_raw;   // raw sensor values, for reports from GPUs we have not seen
};

struct ErrorCounters {
  bool ecc_supported = false;
  bool ecc_enabled = false;
  long long ecc_corr_volatile = -1;
  long long ecc_uncorr_volatile = -1;
  long long ecc_corr_aggregate = -1;
  long long ecc_uncorr_aggregate = -1;
  bool retired_supported = false;
  int retired_sbe = -1;
  int retired_dbe = -1;
  int retired_pending = -1;
  bool remap_supported = false;
  int remap_corr = -1;
  int remap_unc = -1;
  int remap_pending = -1;
  int remap_failure = -1;
  long long pcie_replay = -1;
};

// --compare: how this run differs from a previous report.
struct MetricDelta {
  std::string check_id, key, label, unit;
  double before = 0, after = 0;
  int decimals = 0;
  bool relative = true;  // show the change in percent
  int verdict = 0;       // +1 better, -1 worse, 0 about the same (or neither better nor worse)
  bool changed = false;  // beyond the measurement's normal run-to-run variation
};

struct StatusChange {
  std::string id, title;
  Status before = Status::Skip, after = Status::Skip;
};

struct Comparison {
  bool present = false;
  std::string file;  // file name only, not the folder
  std::string before_started_at, before_version, before_mode, before_gpu, before_verdict;
  std::vector<MetricDelta> deltas;
  std::vector<StatusChange> status_changes;
  std::vector<std::string> notes;  // e.g. "the previous run was on a different GPU"
  int worse = 0, better = 0, same = 0;
};

struct Report {
  std::string tool_version = GPU_CHECKUP_VERSION;
  std::string started_at;     // local time, human readable
  std::string started_stamp;  // the same time for file names: 20261127-001245
  std::string host_os;
  std::string mode;     // quick / full / custom
  std::string backend;  // CUDA / Simulated
  bool simulated = false;
  bool fault_injection = false;
  bool interrupted = false;
  DeviceInfo dev;
  std::string telemetry_status;
  std::vector<CheckResult> checks;
  std::vector<TelemetrySample> soak;  // heat-test time series
  Status verdict = Status::Pass;
  std::string verdict_text;
  double duration_s = 0;
  std::vector<std::string> tool_notes;  // e.g. "NVML not found"
  Comparison comparison;
};

// Where the PC is drawing power from (Windows only; Unknown elsewhere).
enum class PowerSource { Unknown, AC, Battery, Desktop };
const char* power_source_label(PowerSource p);

// ---- small utilities ------------------------------------------------------
std::string fmt(const char* f, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
std::string fmt_bytes(uint64_t bytes);  // "11.8 GB" (GiB-based, labelled GB like Windows does)
std::string fmt_gbps(double v);         // "912 GB/s" / "24.1 GB/s"
std::string fmt_pct(double frac);       // 0.873 -> "87%"
std::string fmt_cc(int major, int minor);  // "sm_86 (8.6)"
std::string cuda_version_string(int v);    // 12080 -> "12.8"
std::string join(const std::vector<std::string>& v, const std::string& sep);
std::string lower(std::string s);
std::string sanitize_filename(const std::string& s);
bool contains(const std::vector<std::string>& v, const std::string& x);

}  // namespace gc
