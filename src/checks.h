// The checkup: runs the tests through a Backend, samples Telemetry, and turns
// raw measurements into PASS / WARN / FAIL results. The eval_* functions are
// pure so the thresholds can be unit-tested without a GPU.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "backend.h"
#include "common.h"
#include "console.h"
#include "eventlog.h"
#include "options.h"
#include "telemetry.h"

namespace gc {

// ---- helpers -------------------------------------------------------------
int fp32_lanes_per_sm(int major, int minor);
double pcie_lane_gbps(int gen);  // per lane, per direction, after encoding
double theoretical_mem_gbps(const DeviceInfo& d);
int default_max_temp(const DeviceInfo& d);

struct LinkObservation {
  int samples = 0;
  int max_gen = -1, max_width = -1;
  int min_gen = -1, min_width = -1;
};
LinkObservation observe_link(const std::vector<TelemetrySample>& s);
double avg_loaded(const std::vector<TelemetrySample>& s, int TelemetrySample::*field);
double median_loaded(const std::vector<TelemetrySample>& s, int TelemetrySample::*field);
bool is_laptop_gpu(const std::string& name);

// ---- VRAM ----------------------------------------------------------------
struct VramStep {
  std::string family;
  std::string name;
  PatternParams p;
  bool moving_inversion;
};
std::vector<VramStep> build_vram_plan(bool full, bool hot, uint32_t seed);

struct VramFamilyResult {
  std::string family;
  int steps = 0;
  unsigned long long errors = 0;
};

struct VramRunResult {
  uint64_t bytes_tested = 0;
  int steps = 0;
  int passes = 0;  // full sweeps over the tested memory (fills + verifies)
  std::vector<VramFamilyResult> families;
  unsigned long long total_errors = 0;
  unsigned int bit_counts[32] = {0};
  std::vector<std::pair<std::string, VramErrorEntry>> first_errors;  // (pattern, entry)
  int injected = 0;
  bool interrupted = false;
  bool simulated = false;  // the simulator tests host memory, so coverage is not meaningful
  double seconds = 0;
  uint64_t free_before = 0;  // free VRAM just before the test allocated (0 = unknown)
  int vram_pct = 0;          // share of that free VRAM the test asked for
};
VramRunResult run_vram_plan(Backend& be, const std::vector<VramStep>& plan, int inject, uint32_t seed,
                            Console* con, const char* label);

// ---- heat test -----------------------------------------------------------
struct SoakStats {
  int samples = 0;
  int loaded_samples = 0;
  int temp_start = -1, temp_max = -1, temp_end = -1;
  double sm_first = -1, sm_last = -1;
  double power_avg = -1, power_max = -1;
  int fan_max = -1;
  int reason_samples = 0;
  double frac_power_cap = 0, frac_thermal = 0, frac_hw_slowdown = 0, frac_reliability = 0;
  bool temp_rising = false;
  double temp_rise_c = 0;
  // Time the GPU was busy but held well below its normal clock with no power or
  // temperature limit reported (laptop battery / quiet modes, power saving).
  double slow_seconds = 0;
  double slow_clock = -1, slow_power = -1;
  double fast_clock = -1, fast_power = -1;
  // Extra sensors (-1 = not reported).
  int hotspot_max = -1;
  double hotspot_gap = -1;  // typical hot spot minus GPU temperature under load (median, second half)
  int mem_junction_max = -1;
};
// The heat test stops if the hot spot reaches this, whatever --max-temp says.
constexpr int kHotspotStopC = 110;
SoakStats summarize_soak(const std::vector<TelemetrySample>& s);

struct SoakRun {
  int requested_s = 0;
  double ran_s = 0;
  int steps = 0;
  double avg_step_ms = 0;
  bool aborted_temp = false;
  bool aborted_hotspot = false;  // stopped because the hot spot reached kHotspotStopC
  bool interrupted = false;
  int max_temp_limit = -1;
  int hot_checks = 0;
  long long hot_values = 0;
  long long hot_mismatches = 0;
  std::string hot_first_mismatch;
  std::vector<unsigned> hot_bad_smids;
  bool cold_compute_failed = false;  // the cold correctness checks already failed
  bool on_battery = false;           // the laptop ran on battery during the test
  bool heavy_load = false;           // tensor cores + FP32 + memory at once (else the 0.2.0 FMA load)
};

// ---- evaluation (pure) ---------------------------------------------------
CheckResult eval_inventory(const DeviceInfo& d, const std::string& telemetry_status);
// Does the hardware (architecture, SMs, bus, VRAM) match the model the card's name claims?
CheckResult eval_identity(const DeviceInfo& d);
CheckResult eval_power_limit(const DeviceInfo& d);
CheckResult eval_mem_errors(const ErrorCounters& c, bool have_telemetry);
CheckResult eval_event_history(const EventLogScan& s);
CheckResult eval_pcie(const PcieResult& r, const DeviceInfo& d, const LinkObservation& link);
CheckResult eval_mem_bandwidth(const BandwidthResult& r, const DeviceInfo& d, double avg_mem_mhz);
CheckResult eval_fp32(const FlopsResult& r, const DeviceInfo& d, double avg_sm_mhz);
CheckResult eval_exact(const ExactResult& r, const DeviceInfo& d, const char* id, const char* title,
                       const char* what);
CheckResult eval_vram(const VramRunResult& v, const DeviceInfo& d, bool hot,
                      unsigned long long cold_errors);
CheckResult eval_soak(const SoakStats& st, const SoakRun& run, const DeviceInfo& d, bool have_telemetry);
CheckResult eval_power_source(PowerSource start, PowerSource end, bool battery_seen, bool laptop);
CheckResult eval_run_errors(const ErrorCounters& before, const ErrorCounters& after, bool have_counters,
                            const EventLogScan& during, bool have_events);

std::string verdict_word(Status s);  // "Healthy", "Needs a look", ...
Status combine_verdict(const std::vector<CheckResult>& checks, std::string& text, bool simulated,
                       bool fault_injection, bool interrupted);

void print_check_line(Console& con, const CheckResult& r);

// Runs the whole checkup. Throws std::runtime_error if the GPU cannot be opened.
Report run_checkup(Backend& be, Telemetry& tel, const Options& opt, Console& con);

}  // namespace gc
