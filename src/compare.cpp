#include "compare.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "json.h"

namespace gc {

Status status_from_label(const std::string& l) {
  if (l == "PASS") return Status::Pass;
  if (l == "WARN") return Status::Warn;
  if (l == "FAIL") return Status::Fail;
  if (l == "ERROR") return Status::Error;
  if (l == "INFO") return Status::Info;
  return Status::Skip;
}

namespace {

// Every number in a string, in order: "63 C at start, 71 C max" -> {63, 71}.
std::vector<double> numbers_in(const std::string& s) {
  std::vector<double> v;
  size_t i = 0;
  while (i < s.size()) {
    if (s[i] >= '0' && s[i] <= '9') {
      size_t j = i;
      while (j < s.size() && ((s[j] >= '0' && s[j] <= '9') || (s[j] == '.' && j + 1 < s.size() && s[j + 1] >= '0' &&
                                                                s[j + 1] <= '9')))
        ++j;
      v.push_back(std::strtod(s.substr(i, j - i).c_str(), nullptr));
      i = j;
    } else {
      ++i;
    }
  }
  return v;
}

// Reports before 0.2.0 have no "metrics": read the same numbers from the facts.
void legacy_metrics(const JsonValue& c, PreviousCheck& out) {
  auto fact = [&](const char* label) -> std::string {
    const JsonValue* facts = c.get("facts");
    if (!facts || !facts->is_array()) return "";
    for (const auto& f : facts->arr)
      if (f.get_str("label") == label) return f.get_str("value");
    return "";
  };
  auto add_nth = [&](const char* key, const char* label, size_t n) {
    std::vector<double> v = numbers_in(fact(label));
    if (v.size() > n) out.metrics.emplace_back(key, v[n]);
  };
  const std::string& id = out.id;
  if (id == "pcie") {
    add_nth("h2d_gbps", "Host to GPU", 0);
    add_nth("d2h_gbps", "GPU to host", 0);
  } else if (id == "power_limit") {
    add_nth("power_limit_w", "Current limit", 0);
  } else if (id == "bandwidth") {
    add_nth("copy_gbps", "Measured (copy kernel)", 0);
  } else if (id == "fp32") {
    add_nth("tflops", "Measured", 0);
    add_nth("sm_mhz", "SM clock during test", 0);
  } else if (id == "tensor" || id == "compute") {
    if (out.status == Status::Pass) out.metrics.emplace_back("mismatches", 0.0);
    else add_nth("mismatches", "Wrong results", 0);
  } else if (id == "vram" || id == "vram_hot") {
    if (out.status == Status::Pass) out.metrics.emplace_back("errors", 0.0);
    else if (out.status == Status::Fail) {
      std::vector<double> v = numbers_in(c.get_str("summary"));
      if (!v.empty()) out.metrics.emplace_back("errors", v[0]);
    }
    std::string tested = fact("Tested");
    std::vector<double> v = numbers_in(tested);
    if (id == "vram" && !v.empty()) {
      size_t unit = tested.find_first_of("GMK");
      double gb = v[0];
      if (unit != std::string::npos && tested[unit] == 'M') gb /= 1024.0;
      if (unit != std::string::npos && tested[unit] == 'K') gb /= 1024.0 * 1024.0;
      out.metrics.emplace_back("tested_gb", gb);
    }
  } else if (id == "soak") {
    std::vector<double> t = numbers_in(fact("Duration"));  // "1:00" or "0:45 of 1:00"
    if (t.size() >= 2) out.metrics.emplace_back("ran_s", t[0] * 60 + t[1]);
    add_nth("temp_start_c", "Temperature", 0);  // "63 C at start, 71 C max, 71 C at end"
    add_nth("temp_max_c", "Temperature", 1);
    add_nth("sm_mhz_end", "SM clock", 1);
    add_nth("power_avg_w", "Power", 0);
    add_nth("fan_max_pct", "Fan (max)", 0);
    add_nth("thermal_pct", "Time thermally throttled", 0);
    add_nth("hot_mismatches", "Hot correctness checks", 1);
  }
}

const PreviousCheck* find_check(const PreviousRun& p, const std::string& id) {
  for (const auto& c : p.checks)
    if (c.id == id) return &c;
  return nullptr;
}

bool find_metric(const PreviousCheck& c, const std::string& key, double& v) {
  for (const auto& m : c.metrics)
    if (m.first == key) {
      v = m.second;
      return true;
    }
  return false;
}

bool judged(Status s) { return s == Status::Pass || s == Status::Warn || s == Status::Fail || s == Status::Error; }

std::string trim_number(double v, int decimals) {
  if (decimals <= 0) return fmt("%.0f", v);
  return fmt("%.*f", decimals, v);
}

// Text from the earlier report is shown in the console and the HTML report. The
// HTML side is escaped; for the console, drop control characters (a crafted
// report could otherwise send terminal escape sequences: change the window
// title, clear the screen, fake output), including the UTF-8 C1 controls, and
// cap the length.
std::string printable(const std::string& s) {
  const size_t kMax = 200;
  std::string o;
  o.reserve(std::min(s.size(), kMax));
  for (size_t i = 0; i < s.size() && o.size() < kMax; ++i) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x20 || c == 0x7F) continue;
    if (c == 0xC2 && i + 1 < s.size() && (unsigned char)s[i + 1] >= 0x80 && (unsigned char)s[i + 1] <= 0x9F) {
      ++i;  // U+0080..U+009F
      continue;
    }
    o += (char)c;
  }
  // If the cap cut a UTF-8 character in two, drop its first part.
  size_t lead = o.size();
  while (lead > 0 && ((unsigned char)o[lead - 1] & 0xC0) == 0x80) --lead;
  if (lead > 0) {
    unsigned char c = (unsigned char)o[lead - 1];
    size_t need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    if (o.size() - (lead - 1) < need) o.resize(lead - 1);
  }
  return o;
}

}  // namespace

bool parse_previous_run(const std::string& text, PreviousRun& out, std::string& err) {
  JsonValue root;
  if (!json_parse(text, root, err)) {
    err = "not valid JSON (" + err + ")";
    return false;
  }
  if (!root.is_object() || root.get_str("tool") != "gpu-checkup") {
    err = "not a gpu-checkup JSON report";
    return false;
  }
  out.version = printable(root.get_str("version"));
  out.started_at = printable(root.get_str("started_at"));
  out.mode = printable(root.get_str("mode"));
  out.verdict = printable(root.get_str("verdict"));
  out.simulated = root.get_bool("simulated", false);
  out.fault_injection = root.get_bool("fault_injection", false);
  out.interrupted = root.get_bool("interrupted", false);
  if (const JsonValue* d = root.get("device")) {
    out.gpu_name = printable(d->get_str("name"));
    out.uuid = printable(d->get_str("uuid"));
  }
  const JsonValue* checks = root.get("checks");
  if (!checks || !checks->is_array()) {
    err = "the report has no checks";
    return false;
  }
  for (const auto& c : checks->arr) {
    if (!c.is_object()) continue;
    PreviousCheck pc;
    pc.id = printable(c.get_str("id"));
    pc.title = printable(c.get_str("title"));
    pc.status = status_from_label(c.get_str("status"));
    const JsonValue* m = c.get("metrics");
    if (m && m->is_object())
      for (const auto& kv : m->obj)
        if (kv.second.is_number()) pc.metrics.emplace_back(kv.first, kv.second.n);
    // Fill anything the report's metrics lack (all of them before 0.2.0) from its facts.
    PreviousCheck from_facts = pc;
    from_facts.metrics.clear();
    legacy_metrics(c, from_facts);
    for (const auto& kv : from_facts.metrics) {
      double unused;
      if (!find_metric(pc, kv.first, unused)) pc.metrics.push_back(kv);
    }
    if (!pc.id.empty()) out.checks.push_back(pc);
  }
  return true;
}

bool load_previous_run(const std::string& path, PreviousRun& out, std::string& err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    err = "could not open " + path;
    return false;
  }
  std::ostringstream ss;
  ss << f.rdbuf();
  std::string text = ss.str();
  if (text.size() > (64u << 20)) {
    err = path + " is too large to be a gpu-checkup report";
    return false;
  }
  if (!parse_previous_run(text, out, err)) {
    err = path + ": " + err;
    return false;
  }
  out.file = printable(std::filesystem::path(path).filename().string());
  return true;
}

Comparison compare_runs(const PreviousRun& p, const Report& now) {
  Comparison c;
  c.present = true;
  c.file = p.file;
  c.before_started_at = p.started_at;
  c.before_version = p.version;
  c.before_mode = p.mode;
  c.before_gpu = p.gpu_name;
  c.before_verdict = p.verdict;

  // Errors planted on purpose (--inject-vram-errors) are not a health result to compare with.
  auto planted = [](const PreviousRun& run, bool now_injected, const std::string& id) {
    return (run.fault_injection || now_injected) && id == "vram";
  };
  for (const auto& chk : now.checks) {
    const PreviousCheck* pc = find_check(p, chk.id);
    if (!pc) continue;
    bool skip_errors = planted(p, now.fault_injection, chk.id);
    if (!skip_errors && judged(chk.status) && judged(pc->status) && chk.status != pc->status) {
      StatusChange sc;
      sc.id = chk.id;
      sc.title = chk.title;
      sc.before = pc->status;
      sc.after = chk.status;
      c.status_changes.push_back(sc);
    }
    for (const auto& m : chk.metrics) {
      double before;
      if (skip_errors && m.key == "errors") continue;
      if (m.key == "heavy_load") continue;  // which load ran, handled below
      if (!find_metric(*pc, m.key, before)) continue;
      MetricDelta d;
      d.check_id = chk.id;
      d.key = m.key;
      d.label = m.label;
      d.unit = m.unit;
      d.before = before;
      d.after = m.value;
      d.decimals = m.decimals;
      d.relative = m.relative;
      double diff = d.after - d.before;
      double scale = std::max(std::fabs(d.before), std::fabs(d.after));
      double allowed = m.relative ? m.tolerance * scale : m.tolerance;
      d.changed = std::fabs(diff) > allowed && !(m.relative && scale == 0);
      d.verdict = d.changed ? (diff > 0 ? m.better : -m.better) : 0;
      if (d.verdict > 0) ++c.better;
      else if (d.verdict < 0) ++c.worse;
      else ++c.same;
      c.deltas.push_back(d);
    }
  }

  if (!p.gpu_name.empty() && p.gpu_name != now.dev.name)
    c.notes.push_back("The previous report is from a different GPU (" + p.gpu_name +
                      "), so differences are expected.");
  else if (!p.uuid.empty() && !now.dev.uuid.empty() && p.uuid != "redacted" && p.uuid != now.dev.uuid)
    c.notes.push_back("Same model, but a different card: the GPU's unique ID differs.");
  bool heat_compared = false;
  for (const auto& d : c.deltas) heat_compared |= d.check_id == "soak";
  if (!p.mode.empty() && p.mode != now.mode && heat_compared)
    c.notes.push_back("The previous run was a " + p.mode + " checkup and this one a " + now.mode +
                      " checkup. Heat-test numbers depend on how long the test runs.");
  if (p.simulated != now.simulated)
    c.notes.push_back(p.simulated ? "The previous report came from the simulator."
                                  : "This run is simulated, but the previous report is from a real GPU.");
  if (p.interrupted || now.interrupted)
    c.notes.push_back(std::string(p.interrupted && now.interrupted ? "Both runs were"
                                  : p.interrupted                  ? "The previous run was"
                                                                   : "This run was") +
                      " stopped early with Ctrl+C, so some tests did not finish and their results can differ.");
  if (p.fault_injection || now.fault_injection)
    c.notes.push_back(std::string(p.fault_injection ? "The previous run" : "This run") +
                      " planted VRAM errors on purpose (fault injection), so the VRAM error counts are not "
                      "compared.");
  for (const auto& d : c.deltas)
    if (d.key == "ran_s" && d.changed)
      c.notes.push_back(fmt("The heat tests ran for different lengths (%.0f s, then %.0f s). A longer test runs "
                            "hotter, so temperatures and fan speeds are not directly comparable.",
                            d.before, d.after));
  bool lengths_differ = false;
  for (const auto& d : c.deltas) lengths_differ |= d.key == "ran_s" && d.changed;
  bool laptop_pcie_changed = false;
  for (const auto& d : c.deltas) laptop_pcie_changed |= d.check_id == "pcie" && d.changed && now.dev.laptop;
  if (laptop_pcie_changed)
    c.notes.push_back("On a laptop the PCIe transfer speed swings widely from run to run (it depends on what the CPU "
                      "and memory are doing), so a change is shown but not counted as better or worse. The PCIe "
                      "check itself warns when transfers are too slow for the link.");
  // The heavy heat-test load (0.2.1) draws far more power than the light one, so
  // the heat-test numbers of two runs with different loads are not comparable.
  // Reports from 0.2.0 and older ran the light load.
  {
    const PreviousCheck* ps = find_check(p, "soak");
    const CheckResult* ns = nullptr;
    for (const auto& chk : now.checks)
      if (chk.id == "soak") ns = &chk;
    if (ps && ns && judged(ps->status) && judged(ns->status)) {
      double before_heavy = 0, now_heavy = 0;
      find_metric(*ps, "heavy_load", before_heavy);
      for (const auto& m : ns->metrics)
        if (m.key == "heavy_load") now_heavy = m.value;
      const bool loads_differ = (before_heavy > 0.5) != (now_heavy > 0.5);
      // Different loads or very different lengths: the heat numbers are shown as
      // changed, not better or worse, and a note says why.
      if (loads_differ || lengths_differ) {
        static const char* const load_keys[] = {"temp_max_c",  "sm_mhz_end",         "power_avg_w",
                                                "fan_max_pct", "thermal_pct",        "mem_junction_max_c",
                                                "hotspot_max_c", "hotspot_gap_c"};
        for (auto& d : c.deltas) {
          if (d.check_id != "soak" || d.verdict == 0) continue;
          for (const char* k : load_keys)
            if (d.key == k) {
              (d.verdict < 0 ? c.worse : c.better)--;
              c.same++;
              d.verdict = 0;  // shown as "changed", explained by the note
            }
        }
      }
      if (loads_differ) {
        c.notes.push_back(now_heavy > 0.5
                              ? "This heat test used the heavy load (tensor cores, FP32 and memory at once) and the "
                                "earlier one the light FP32 load of gpu-checkup 0.2.0 and older, so heat-test "
                                "temperatures, power, clocks and fan speeds are not comparable. To compare with that "
                                "report, run again with --heat-load light."
                              : "This heat test used the light load (--heat-load light) and the earlier one the heavy "
                                "load, so heat-test temperatures, power, clocks and fan speeds are not comparable.");
      }
    }
  }
  // A heat test that starts warmer peaks warmer. When the start moved at least as far
  // as the peak, in the same direction, the peak says nothing about the cooler.
  const MetricDelta* start = nullptr;
  for (const auto& d : c.deltas)
    if (d.key == "temp_start_c") start = &d;
  if (start && start->changed) {
    double moved = start->after - start->before;
    for (auto& d : c.deltas) {
      if (d.key != "temp_max_c" || !d.changed) continue;
      double peak = d.after - d.before;
      if (peak * moved > 0 && std::fabs(peak) <= std::fabs(moved) + 1.0 && d.verdict != 0) {
        (d.verdict < 0 ? c.worse : c.better)--;
        c.same++;
        d.verdict = 0;  // shown as "changed", explained by the note
      }
    }
    c.notes.push_back(fmt("This heat test started at %.0f C and the earlier one at %.0f C, so the GPU was already "
                          "%s before the load began (room temperature, other programs, or on a laptop the power "
                          "mode, since the CPU and GPU share one cooler). Peak temperatures are not directly "
                          "comparable; compare runs that start from the same temperature, for example after the "
                          "laptop has idled for a few minutes.",
                          start->after, start->before, moved > 0 ? "warmer" : "cooler"));
  }
  // A laptop in a lower power mode (Hybrid GPU mode, quiet profile) is slower across
  // the board, so say so before anyone reads the drops as a failing GPU.
  for (const auto& d : c.deltas)
    if (d.key == "power_limit_w" && d.changed && d.after < d.before)
      c.notes.push_back(fmt("The GPU's power limit was %.0f W in the earlier run and %.0f W now. %s Results that "
                            "dropped may come from that rather than from the GPU; run again in the same mode as "
                            "before to compare.",
                            d.before, d.after,
                            now.dev.laptop ? "The laptop is in a lower power mode (Hybrid / Optimus GPU mode, or a "
                                             "quiet, balanced or battery profile), which also slows transfers and "
                                             "heavy work."
                                           : "Someone lowered it (a tuning tool such as MSI Afterburner, or "
                                             "nvidia-smi), so the card runs slower under heavy load."));
  if (c.deltas.empty())
    c.notes.push_back("The previous report has no measurements in common with this run.");
  return c;
}

std::string format_metric_value(double v, const std::string& unit, int decimals) {
  std::string n = trim_number(v, decimals);
  if (unit.empty()) return n;
  if (unit == "%") return n + "%";
  return n + " " + unit;
}

std::string format_metric_change(const MetricDelta& d) {
  double diff = d.after - d.before;
  if (d.relative && d.before != 0) {
    double pct = diff / std::fabs(d.before) * 100.0;
    if (std::fabs(pct) < 0.5) return "0%";
    return fmt("%+.0f%%", pct);
  }
  if (std::fabs(diff) < 0.5 * std::pow(10.0, -d.decimals))
    return d.unit.empty() ? "0" : d.unit == "%" ? "0 points" : "0 " + d.unit;
  std::string n = fmt("%+.*f", d.decimals, diff);
  if (d.unit.empty()) return n;
  if (d.unit == "%") return n + " points";
  return n + " " + d.unit;
}

void print_comparison(Console& con, const Comparison& c) {
  if (!c.present) return;
  con.print("");
  std::string head = "Compared with " + (c.file.empty() ? std::string("the previous run") : c.file);
  std::vector<std::string> about;
  if (!c.before_started_at.empty()) about.push_back(c.before_started_at);
  if (!c.before_mode.empty()) about.push_back(c.before_mode);
  if (!c.before_version.empty()) about.push_back("gpu-checkup " + c.before_version);
  if (!about.empty()) head += " (" + join(about, ", ") + ")";
  con.print(con.bold(head + ":"));
  for (const auto& n : c.notes) con.print(con.dim("Note: " + n));
  // Unchanged measurements only with --verbose; the HTML report lists them all.
  int hidden = 0;
  size_t width = 0;
  for (const auto& d : c.deltas)
    if (d.changed || con.verbose) width = std::max(width, d.label.size());
  for (const auto& d : c.deltas) {
    if (!d.changed && !con.verbose) {
      ++hidden;
      continue;
    }
    std::string label = d.label;
    if (label.size() < width) label += std::string(width - label.size(), ' ');
    std::string from = format_metric_value(d.before, d.unit, d.decimals);
    std::string to = format_metric_value(d.after, d.unit, d.decimals);
    std::string line = fmt("  %s %14s -> %-14s %-11s", label.c_str(), from.c_str(), to.c_str(),
                           format_metric_change(d).c_str());
    if (d.verdict < 0) line += con.paint(Status::Fail, "worse");
    else if (d.verdict > 0) line += con.paint(Status::Pass, "better");
    else line += con.dim(d.changed ? "changed" : "same");
    con.print(line);
  }
  for (const auto& s : c.status_changes)
    con.print("  " + s.title + ": " + con.paint(s.before, status_label(s.before)) + " -> " +
              con.paint(s.after, status_label(s.after)));
  if (hidden && hidden == (int)c.deltas.size()) con.print("  No measurement changed beyond normal run-to-run variation.");
  con.print(fmt("Since then: %d worse, %d better, %d about the same%s.", c.worse, c.better, c.same,
                hidden && hidden < (int)c.deltas.size() ? " (--verbose lists them)" : ""));
}

}  // namespace gc
