// --compare: load a previous gpu-checkup JSON report and show what changed.
// Reports from 0.2.0 on carry their numbers in "metrics"; for older reports the
// same numbers are read back from the check facts.
#pragma once

#include <string>
#include <vector>

#include "common.h"
#include "console.h"

namespace gc {

struct PreviousCheck {
  std::string id, title;
  Status status = Status::Skip;
  std::vector<std::pair<std::string, double>> metrics;  // key -> value
};

struct PreviousRun {
  std::string file;  // file name only
  std::string version, started_at, mode, gpu_name, uuid, verdict;
  bool simulated = false;
  bool fault_injection = false;
  bool interrupted = false;
  std::vector<PreviousCheck> checks;
};

bool parse_previous_run(const std::string& json_text, PreviousRun& out, std::string& err);
bool load_previous_run(const std::string& path, PreviousRun& out, std::string& err);

Status status_from_label(const std::string& label);  // "PASS" -> Status::Pass; unknown -> Skip

Comparison compare_runs(const PreviousRun& before, const Report& now);

std::string format_metric_value(double v, const std::string& unit, int decimals);  // "307 GB/s", "71 C"
std::string format_metric_change(const MetricDelta& d);                            // "-2%", "+8 C"
void print_comparison(Console& con, const Comparison& c);

}  // namespace gc
