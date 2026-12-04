// JSON and self-contained HTML reports.
#include "report.h"

#include <cmath>
#include <vector>

#include "checks.h"
#include "compare.h"
#include "report_assets.h"

namespace gc {

// ------------------------------------------------------------------ escaping

std::string json_escape(const std::string& s) {
  std::string o;
  o.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      // < > & are escaped so the JSON can sit inside an HTML <script> block safely.
      case '<': o += "\\u003c"; break;
      case '>': o += "\\u003e"; break;
      case '&': o += "\\u0026"; break;
      default:
        if (c < 0x20) o += fmt("\\u%04x", (unsigned)c);
        else o += (char)c;
    }
  }
  return o;
}

std::string html_escape(const std::string& s) {
  std::string o;
  o.reserve(s.size() + 8);
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&#39;"; break;
      default: o += c;
    }
  }
  return o;
}

std::string describe_reasons(long long r) {
  if (r < 0) return "";
  std::vector<std::string> v;
  if (r & reason::GpuIdle) v.push_back("idle");
  if (r & reason::SwPowerCap) v.push_back("power cap");
  if (r & (reason::SwThermal | reason::HwThermal)) v.push_back("thermal");
  if (r & reason::HwSlowdown) v.push_back("HW slowdown");
  if (r & reason::HwPowerBrake) v.push_back("power brake");
  if (r & reason::AppClocks) v.push_back("app clocks");
  if (r & reason::SyncBoost) v.push_back("sync boost");
  if (r & reason::DisplayClocks) v.push_back("display clocks");
  if (r & reason::BoardLimit) v.push_back("board limit");
  if (r & reason::Reliability) v.push_back("reliability limit");
  // Newer drivers add reasons this build does not know by name; show them raw.
  long long other = r & ~0x7FFLL;
  if (other) v.push_back(fmt("other (0x%llx)", (unsigned long long)other));
  return v.empty() ? "none" : join(v, ", ");
}

// --------------------------------------------------------------------- JSON

namespace {

class JsonWriter {
 public:
  std::string s;
  void begin_object() {
    prefix();
    s += '{';
    count_.push_back(0);
  }
  void end_object() {
    count_.pop_back();
    s += '}';
  }
  void begin_array() {
    prefix();
    s += '[';
    count_.push_back(0);
  }
  void end_array() {
    count_.pop_back();
    s += ']';
  }
  void key(const char* k) {
    if (count_.back()++ > 0) s += ',';
    s += '"';
    s += json_escape(k);
    s += "\":";
    after_key_ = true;
  }
  void str(const std::string& v) {
    prefix();
    s += '"';
    s += json_escape(v);
    s += '"';
  }
  void num(double v) {
    prefix();
    if (!std::isfinite(v)) s += "null";
    else s += fmt("%.6g", v);
  }
  void integer(long long v) {
    prefix();
    s += fmt("%lld", v);
  }
  void opt_int(long long v) {  // -1 means "not reported"
    if (v < 0) null_value();
    else integer(v);
  }
  void opt_num(double v) {
    if (v < 0) null_value();
    else num(v);
  }
  void boolean(bool b) {
    prefix();
    s += b ? "true" : "false";
  }
  void null_value() {
    prefix();
    s += "null";
  }
  // convenience
  void kv(const char* k, const std::string& v) {
    key(k);
    str(v);
  }
  void kv_int(const char* k, long long v) {
    key(k);
    opt_int(v);
  }
  void kv_num(const char* k, double v) {
    key(k);
    opt_num(v);
  }
  void kv_bool(const char* k, bool v) {
    key(k);
    boolean(v);
  }

 private:
  void prefix() {
    if (after_key_) {
      after_key_ = false;
      return;
    }
    if (!count_.empty() && count_.back()++ > 0) s += ',';
  }
  std::vector<int> count_;
  bool after_key_ = false;
};

void write_samples(JsonWriter& j, const std::vector<TelemetrySample>& samples) {
  j.begin_array();
  for (const auto& x : samples) {
    j.begin_object();
    j.kv_num("t", x.t);
    j.kv_int("temp_c", x.temp_c);
    j.kv_int("sm_mhz", x.sm_mhz);
    j.kv_int("mem_mhz", x.mem_mhz);
    j.kv_num("power_w", x.power_w);
    j.kv_int("fan_pct", x.fan_pct);
    j.kv_int("reasons", x.reasons);
    j.kv_int("util_pct", x.util_pct);
    j.kv_int("pcie_gen", x.pcie_gen);
    j.kv_int("pcie_width", x.pcie_width);
    j.kv_int("hotspot_c", x.hotspot_c);
    j.kv_int("mem_junction_c", x.mem_junction_c);
    j.end_object();
  }
  j.end_array();
}

}  // namespace

std::string render_json(const Report& r) {
  JsonWriter j;
  j.begin_object();
  j.kv("tool", "gpu-checkup");
  j.kv("version", r.tool_version);
  j.kv("started_at", r.started_at);
  j.kv_num("duration_s", r.duration_s);
  j.kv("host_os", r.host_os);
  j.kv("mode", r.mode);
  j.kv("backend", r.backend);
  j.kv_bool("simulated", r.simulated);
  j.kv_bool("fault_injection", r.fault_injection);
  j.kv_bool("interrupted", r.interrupted);
  j.kv("verdict", status_label(r.verdict));
  j.kv("verdict_text", r.verdict_text);
  j.kv("telemetry", r.telemetry_status);

  const DeviceInfo& d = r.dev;
  j.key("device");
  j.begin_object();
  j.kv_int("index", d.index);
  j.kv("name", d.name);
  j.kv("compute_capability", fmt("%d.%d", d.cc_major, d.cc_minor));
  j.kv_int("sm_count", d.sm_count);
  j.kv_int("total_mem_bytes", (long long)d.total_mem);
  j.kv_int("free_mem_bytes_at_start", (long long)d.free_mem);
  j.kv_int("bus_width_bits", d.bus_width_bits > 0 ? d.bus_width_bits : -1);
  j.kv_int("l2_bytes", d.l2_bytes > 0 ? d.l2_bytes : -1);
  j.kv("pci_bus_id", d.pci_bus_id);
  j.kv("uuid", d.uuid);
  j.kv("cuda_driver_version", cuda_version_string(d.cuda_driver_version));
  j.kv("cuda_runtime_version", cuda_version_string(d.cuda_runtime_version));
  j.kv("driver_version", d.driver_version);
  j.kv("vbios", d.vbios);
  j.kv_int("max_sm_mhz", d.max_sm_mhz);
  j.kv_int("max_mem_mhz", d.max_mem_mhz);
  j.kv_int("pcie_max_gen", d.pcie_max_gen);
  j.kv_int("pcie_max_width", d.pcie_max_width);
  j.kv_int("pcie_gpu_max_gen", d.pcie_gpu_max_gen);
  j.kv_num("power_limit_w", d.power_limit_w);
  j.kv_num("power_default_w", d.power_default_w);
  j.kv_num("power_min_w", d.power_min_w);
  j.kv_num("power_max_w", d.power_max_w);
  j.kv_int("temp_slowdown_c", d.temp_slowdown_c);
  j.kv_int("temp_shutdown_c", d.temp_shutdown_c);
  j.kv_int("temp_gpu_max_c", d.temp_gpu_max_c);
  j.kv("driver_model", d.driver_model == 0 ? "WDDM" : d.driver_model == 1 ? "TCC" : d.driver_model == 2 ? "MCDM" : "");
  j.kv_int("display_active", d.display_active);
  j.kv_bool("hotspot_sensor", d.hotspot_sensor);
  j.kv_bool("mem_junction_sensor", d.mem_junction_sensor);
  if (!d.thermal_note.empty()) j.kv("thermal_note", d.thermal_note);
  if (!d.thermal_raw.empty()) j.kv("thermal_sensors_raw", d.thermal_raw);
  j.end_object();

  j.key("checks");
  j.begin_array();
  for (const auto& c : r.checks) {
    j.begin_object();
    j.kv("id", c.id);
    j.kv("title", c.title);
    j.kv("status", status_label(c.status));
    j.kv("summary", c.summary);
    j.kv_num("seconds", c.seconds);
    j.key("facts");
    j.begin_array();
    for (const auto& f : c.facts) {
      j.begin_object();
      j.kv("label", f.label);
      j.kv("value", f.value);
      j.end_object();
    }
    j.end_array();
    j.key("notes");
    j.begin_array();
    for (const auto& n : c.notes) j.str(n);
    j.end_array();
    j.key("metrics");
    j.begin_object();
    for (const auto& m : c.metrics) {
      j.key(m.key.c_str());
      j.num(m.value);
    }
    j.end_object();
    j.end_object();
  }
  j.end_array();

  if (r.comparison.present) {
    const Comparison& cmp = r.comparison;
    j.key("comparison");
    j.begin_object();
    j.kv("file", cmp.file);
    j.kv("before_started_at", cmp.before_started_at);
    j.kv("before_version", cmp.before_version);
    j.kv("before_mode", cmp.before_mode);
    j.kv("before_gpu", cmp.before_gpu);
    j.kv("before_verdict", cmp.before_verdict);
    j.key("worse");
    j.integer(cmp.worse);
    j.key("better");
    j.integer(cmp.better);
    j.key("same");
    j.integer(cmp.same);
    j.key("metrics");
    j.begin_array();
    for (const auto& md : cmp.deltas) {
      j.begin_object();
      j.kv("check", md.check_id);
      j.kv("key", md.key);
      j.kv("label", md.label);
      j.kv("unit", md.unit);
      j.key("before");
      j.num(md.before);
      j.key("after");
      j.num(md.after);
      j.kv("change", md.verdict > 0 ? "better" : md.verdict < 0 ? "worse" : md.changed ? "changed" : "same");
      j.end_object();
    }
    j.end_array();
    j.key("status_changes");
    j.begin_array();
    for (const auto& s : cmp.status_changes) {
      j.begin_object();
      j.kv("check", s.id);
      j.kv("title", s.title);
      j.kv("before", status_label(s.before));
      j.kv("after", status_label(s.after));
      j.end_object();
    }
    j.end_array();
    j.key("notes");
    j.begin_array();
    for (const auto& n : cmp.notes) j.str(n);
    j.end_array();
    j.end_object();
  }

  j.key("heat_test_samples");
  write_samples(j, r.soak);

  j.key("tool_notes");
  j.begin_array();
  for (const auto& n : r.tool_notes) j.str(n);
  j.end_array();
  j.end_object();
  return j.s + "\n";
}

// --------------------------------------------------------------------- HTML

namespace {

const char* status_class(Status s) {
  switch (s) {
    case Status::Pass: return "pass";
    case Status::Warn: return "warn";
    case Status::Fail: return "fail";
    case Status::Error: return "error";
    case Status::Info: return "info";
    default: return "skip";
  }
}

const char* status_glyph(Status s) {
  switch (s) {
    case Status::Pass: return "&#10003;";  // check mark
    case Status::Warn: return "!";
    case Status::Fail: return "&#10005;";  // multiplication x
    case Status::Error: return "?";
    case Status::Info: return "i";
    default: return "&ndash;";
  }
}

std::string pill(Status s) {
  return fmt("<span class=\"pill %s\"><span class=\"glyph\" aria-hidden=\"true\">%s</span>%s</span>", status_class(s),
             status_glyph(s), status_label(s));
}

std::string fmt_duration(double s) {
  int t = (int)(s + 0.5);
  if (t >= 60) return fmt("%dm %02ds", t / 60, t % 60);
  return fmt("%ds", t);
}

std::string soak_json(const Report& r) {
  JsonWriter j;
  j.begin_object();
  j.key("t");
  j.begin_array();
  for (const auto& x : r.soak) j.num(std::round(x.t * 10.0) / 10.0);
  j.end_array();
  auto series = [&](const char* name, auto get) {
    j.key(name);
    j.begin_array();
    for (const auto& x : r.soak) {
      double v = get(x);
      if (v < 0) j.null_value();
      else j.num(v);
    }
    j.end_array();
  };
  series("temp", [](const TelemetrySample& x) { return (double)x.temp_c; });
  series("sm", [](const TelemetrySample& x) { return (double)x.sm_mhz; });
  series("power", [](const TelemetrySample& x) { return x.power_w < 0 ? -1.0 : std::round(x.power_w * 10.0) / 10.0; });
  series("fan", [](const TelemetrySample& x) { return (double)x.fan_pct; });
  bool any_hot = false, any_mem = false;
  for (const auto& x : r.soak) {
    any_hot = any_hot || x.hotspot_c >= 0;
    any_mem = any_mem || x.mem_junction_c >= 0;
  }
  if (any_hot) series("hotspot", [](const TelemetrySample& x) { return (double)x.hotspot_c; });
  if (any_mem) series("memj", [](const TelemetrySample& x) { return (double)x.mem_junction_c; });
  j.key("reasons");
  j.begin_array();
  for (const auto& x : r.soak) j.str(describe_reasons(x.reasons));
  j.end_array();
  j.key("limits");
  j.begin_object();
  j.kv_int("slowdown_c", r.dev.temp_slowdown_c);
  j.kv_num("power_limit_w", r.dev.power_limit_w);
  j.kv_int("max_sm_mhz", r.dev.max_sm_mhz);
  j.end_object();
  j.end_object();
  return j.s;
}

void facts_table(std::string& h, const std::vector<Fact>& facts) {
  if (facts.empty()) return;
  h += "<table class=\"facts\"><tbody>";
  for (const auto& f : facts)
    h += "<tr><th scope=\"row\">" + html_escape(f.label) + "</th><td>" + html_escape(f.value) + "</td></tr>";
  h += "</tbody></table>";
}

}  // namespace

std::string render_html(const Report& r) {
  const DeviceInfo& d = r.dev;
  int n_pass = 0, n_warn = 0, n_fail = 0, n_err = 0, n_skip = 0, n_info = 0;
  for (const auto& c : r.checks) {
    if (c.id == "inventory") continue;
    switch (c.status) {
      case Status::Pass: ++n_pass; break;
      case Status::Warn: ++n_warn; break;
      case Status::Fail: ++n_fail; break;
      case Status::Error: ++n_err; break;
      case Status::Info: ++n_info; break;
      default: ++n_skip; break;
    }
  }

  std::string h;
  h.reserve(64 * 1024);
  h += "<!doctype html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n";
  h += "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n";
  h += "<title>" + html_escape("GPU checkup: " + d.name + " (" + r.started_at + ")") + "</title>\n<style>\n";
  h += kReportCss1;
  h += kReportCss2;
  h += "</style>\n</head>\n<body>\n<main class=\"viz-root page\">\n";

  // ---- header
  h += "<header class=\"top\"><p class=\"eyebrow\">gpu-checkup " + html_escape(r.tool_version) + " report</p>";
  h += "<h1>" + html_escape(d.name) + "</h1>";
  h += "<p class=\"sub\">" +
       html_escape(r.started_at + " \xC2\xB7 " + r.host_os + " \xC2\xB7 " + r.mode + " checkup \xC2\xB7 " +
                   fmt_duration(r.duration_s)) +
       "</p></header>\n";
  if (r.simulated)
    h += "<div class=\"banner\"><strong>Simulated GPU.</strong> This report was produced by <code>--simulate</code>. "
         "The tests ran on the CPU and every number is synthetic. It shows what a report looks like, not the state "
         "of any real card.</div>\n";
  if (r.fault_injection)
    h += "<div class=\"banner\"><strong>Fault-injection run.</strong> Bit flips were planted in VRAM on purpose to "
         "prove the detector works. The verdict below is not a health result.</div>\n";

  // ---- verdict
  h += std::string("<section class=\"verdict ") + status_class(r.verdict) + "\" aria-label=\"Verdict\">";
  h += std::string("<div class=\"verdict-icon\" aria-hidden=\"true\">") + status_glyph(r.verdict) + "</div>";
  h += "<div><p class=\"verdict-word\">" + html_escape(verdict_word(r.verdict)) + "</p>";
  h += "<p class=\"verdict-text\">" + html_escape(r.verdict_text) + "</p>";
  h += fmt("<p class=\"counts\">%d passed \xC2\xB7 %d warning%s \xC2\xB7 %d failed", n_pass, n_warn, n_warn == 1 ? "" : "s",
           n_fail);
  if (n_err) h += fmt(" \xC2\xB7 %d incomplete", n_err);
  if (n_info) h += fmt(" \xC2\xB7 %d for information", n_info);
  if (n_skip) h += fmt(" \xC2\xB7 %d skipped", n_skip);
  h += "</p></div></section>\n";

  // ---- tiles
  std::string tiles;
  const char* order[] = {"soak", "vram", "bandwidth", "fp32", "pcie"};
  for (const char* id : order) {
    for (const auto& c : r.checks) {
      if (c.id != id || c.tile_value.empty()) continue;
      // "322 GB/s" -> big number, smaller unit
      size_t sp = c.tile_value.find(' ');
      std::string num = sp == std::string::npos ? c.tile_value : c.tile_value.substr(0, sp);
      std::string unit = sp == std::string::npos ? std::string() : c.tile_value.substr(sp + 1);
      tiles += "<div class=\"tile\"><p class=\"tile-label\">" + html_escape(c.tile_label) + "</p><p class=\"tile-value\">" +
               html_escape(num);
      if (!unit.empty()) tiles += "<span class=\"tile-unit\">" + html_escape(unit) + "</span>";
      tiles += "</p><p class=\"tile-sub\">" + html_escape(c.tile_sub) + "</p></div>";
    }
  }
  if (!tiles.empty()) h += "<section class=\"tiles\" aria-label=\"Key numbers\">" + tiles + "</section>\n";

  // ---- checks
  h += "<section class=\"card\"><h2>Checks</h2><ul class=\"checks\">";
  for (const auto& c : r.checks) {
    if (c.id == "inventory") continue;
    bool open = c.status == Status::Fail || c.status == Status::Warn || c.status == Status::Error;
    bool has_detail = !c.facts.empty() || !c.notes.empty();
    h += "<li class=\"check\">";
    if (has_detail) h += std::string("<details") + (open ? " open" : "") + "><summary>";
    else h += "<div class=\"row\">";
    h += pill(c.status) + "<span class=\"check-title\">" + html_escape(c.title) + "</span><span class=\"check-summary\">" +
         html_escape(c.summary) + "</span>";
    if (has_detail) {
      h += "</summary><div class=\"detail\">";
      if (!c.notes.empty()) {
        h += "<ul class=\"notes\">";
        for (const auto& n : c.notes) h += "<li>" + html_escape(n) + "</li>";
        h += "</ul>";
      }
      facts_table(h, c.facts);
      if (c.seconds > 0.05) h += fmt("<p class=\"took\">Took %.1f s</p>", c.seconds);
      h += "</div></details>";
    } else {
      h += "</div>";
    }
    h += "</li>";
  }
  h += "</ul></section>\n";

  // ---- comparison with an earlier run (--compare)
  if (r.comparison.present) {
    const Comparison& cmp = r.comparison;
    h += "<section class=\"card\" id=\"compare\"><h2>Compared with an earlier run</h2>";
    std::vector<std::string> about;
    if (!cmp.before_started_at.empty()) about.push_back(cmp.before_started_at);
    if (!cmp.before_mode.empty()) about.push_back(cmp.before_mode + " checkup");
    if (!cmp.before_version.empty()) about.push_back("gpu-checkup " + cmp.before_version);
    if (!cmp.before_verdict.empty()) about.push_back("verdict " + cmp.before_verdict);
    h += "<p class=\"hint\">" + html_escape((cmp.file.empty() ? std::string("Previous report") : cmp.file) +
                                         (about.empty() ? std::string() : ": " + join(about, " \xC2\xB7 "))) + "</p>";
    h += fmt("<p class=\"cmp-counts\"><span class=\"cmp worse\">%d worse</span> \xC2\xB7 "
             "<span class=\"cmp better\">%d better</span> \xC2\xB7 %d about the same</p>",
             cmp.worse, cmp.better, cmp.same);
    if (!cmp.notes.empty()) {
      h += "<ul class=\"notes\">";
      for (const auto& n : cmp.notes) h += "<li>" + html_escape(n) + "</li>";
      h += "</ul>";
    }
    if (!cmp.status_changes.empty()) {
      h += "<ul class=\"cmp-status\">";
      for (const auto& s : cmp.status_changes)
        h += "<li><span class=\"check-title\">" + html_escape(s.title) + "</span> " + pill(s.before) +
             " <span aria-label=\"changed to\">&rarr;</span> " + pill(s.after) + "</li>";
      h += "</ul>";
    }
    if (!cmp.deltas.empty()) {
      h += "<div class=\"scroll\"><table class=\"data cmp-table\"><thead><tr><th>Measurement</th><th>Before</th>"
           "<th>Now</th><th>Change</th><th></th></tr></thead><tbody>";
      for (const auto& md : cmp.deltas) {
        const char* cls = md.verdict > 0 ? "better" : md.verdict < 0 ? "worse" : "same";
        const char* word = md.verdict > 0 ? "better" : md.verdict < 0 ? "worse" : md.changed ? "changed" : "about the same";
        h += std::string("<tr class=\"") + cls + "\"><th scope=\"row\">" + html_escape(md.label) + "</th><td>" +
             html_escape(format_metric_value(md.before, md.unit, md.decimals)) + "</td><td>" +
             html_escape(format_metric_value(md.after, md.unit, md.decimals)) + "</td><td>" +
             html_escape(format_metric_change(md)) + "</td><td><span class=\"cmp " + cls + "\">" + word +
             "</span></td></tr>";
      }
      h += "</tbody></table></div>";
    }
    h += "</section>\n";
  }

  // ---- heat-test charts
  if (!r.soak.empty()) {
    h += "<section class=\"card\" id=\"heat\"><h2>Heat test</h2>";
    h += "<p class=\"hint\">Hover or use the arrow keys on a chart to read values. All three charts share the time axis.</p>";
    h += "<div class=\"chart\" id=\"chart-temp\" tabindex=\"0\" role=\"img\" aria-label=\"GPU temperature during the heat test\"></div>";
    h += "<div class=\"chart\" id=\"chart-sm\" tabindex=\"0\" role=\"img\" aria-label=\"SM clock during the heat test\"></div>";
    h += "<div class=\"chart\" id=\"chart-power\" tabindex=\"0\" role=\"img\" aria-label=\"Board power during the heat test\"></div>";
    h += "<noscript><p class=\"hint\">Charts need JavaScript; the table below has every value.</p></noscript>";
    h += fmt("<details class=\"table-view\"><summary>Data table (%d samples)</summary><div class=\"scroll\"><table class=\"data\">",
             (int)r.soak.size());
    bool any_hot = false, any_mem = false;
    for (const auto& x : r.soak) {
      any_hot = any_hot || x.hotspot_c >= 0;
      any_mem = any_mem || x.mem_junction_c >= 0;
    }
    h += std::string("<thead><tr><th>Time</th><th>Temp</th>") + (any_hot ? "<th>Hot spot</th>" : "") +
         (any_mem ? "<th>Memory temp</th>" : "") +
         "<th>SM clock</th><th>Memory clock</th><th>Power</th><th>Fan</th><th>Clock limits</th></tr></thead><tbody>";
    for (const auto& x : r.soak) {
      auto cell = [](long long v, const char* unit) {
        return v < 0 ? std::string("&ndash;") : fmt("%lld%s", v, unit);
      };
      long long tenths = std::llround(x.t * 10.0);
      h += "<tr><td>" + fmt("%lld:%02lld.%lld", tenths / 600, (tenths % 600) / 10, tenths % 10) + "</td><td>" +
           cell(x.temp_c, " &deg;C") + "</td><td>" +
           (any_hot ? cell(x.hotspot_c, " &deg;C") + "</td><td>" : std::string()) +
           (any_mem ? cell(x.mem_junction_c, " &deg;C") + "</td><td>" : std::string()) +
           cell(x.sm_mhz, " MHz") + "</td><td>" + cell(x.mem_mhz, " MHz") + "</td><td>" +
           (x.power_w < 0 ? std::string("&ndash;") : fmt("%.0f W", x.power_w)) + "</td><td>" + cell(x.fan_pct, "%") +
           "</td><td>" + html_escape(describe_reasons(x.reasons)) + "</td></tr>";
    }
    h += "</tbody></table></div></details></section>\n";
    h += "<script type=\"application/json\" id=\"soak-data\">" + soak_json(r) + "</script>\n";
  }

  // ---- GPU details
  for (const auto& c : r.checks) {
    if (c.id != "inventory") continue;
    h += "<section class=\"card\"><h2>GPU details</h2>";
    facts_table(h, c.facts);
    if (!c.notes.empty()) {
      h += "<ul class=\"notes\">";
      for (const auto& n : c.notes) h += "<li>" + html_escape(n) + "</li>";
      h += "</ul>";
    }
    h += "</section>\n";
  }
  if (!r.tool_notes.empty()) {
    h += "<section class=\"card\"><h2>Notes</h2><ul class=\"notes\">";
    for (const auto& n : r.tool_notes) h += "<li>" + html_escape(n) + "</li>";
    h += "</ul></section>\n";
  }

  h += "<footer><p>A checkup finds faults that show up during these tests on this run. Passing it is good evidence, "
       "not a guarantee. Rerun with <code>--full</code> before you rely on a used card.</p>";
  h += "<p>Generated by gpu-checkup " + html_escape(r.tool_version) + " (" + html_escape(r.backend) + " backend, " +
       html_escape(r.telemetry_status) + ").</p></footer>\n";
  h += "</main>\n<div class=\"tooltip\" id=\"tip\" role=\"status\" aria-live=\"polite\" hidden></div>\n";
  if (!r.soak.empty()) {
    h += "<script>\n";
    h += kReportJs1;
    h += kReportJs2;
    h += "</script>\n";
  }
  h += "</body>\n</html>\n";
  return h;
}

}  // namespace gc
