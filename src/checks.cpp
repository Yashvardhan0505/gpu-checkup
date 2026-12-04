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

#include "gpu_db.h"
#include "platform.h"
#include "sim_state.h"

namespace gc {

using clk = std::chrono::steady_clock;

namespace {

double secs_since(clk::time_point t0) {
  return std::chrono::duration<double>(clk::now() - t0).count();
}

void fact(CheckResult& r, const std::string& label, const std::string& value) {
  r.facts.push_back(Fact{label, value});
}

CheckResult make(const char* id, const char* title) {
  CheckResult r;
  r.id = id;
  r.title = title;
  return r;
}

void metric(CheckResult& r, const char* key, const char* label, const char* unit, double value, int better,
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

std::string mmss(double s) {
  int t = (int)(s + 0.5);
  return fmt("%d:%02d", t / 60, t % 60);
}

bool is_loaded(const TelemetrySample& x) {
  if (x.util_pct >= 0 && x.util_pct < 50) return false;
  if (x.reasons >= 0 && (x.reasons & reason::GpuIdle)) return false;
  return true;
}

std::string driver_model_name(int m) {
  switch (m) {
    case 0: return "WDDM";
    case 1: return "TCC";
    case 2: return "MCDM";
    default: return "unknown";
  }
}

std::string link_str(int gen, int width) {
  if (gen <= 0 && width <= 0) return "unknown";
  return fmt("Gen%d x%d", gen, width);
}

}  // namespace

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

// --------------------------------------------------------------------- VRAM

std::vector<VramStep> build_vram_plan(bool full, bool hot, uint32_t seed) {
  std::vector<VramStep> plan;
  auto add = [&](const char* family, const std::string& name, int kind, uint32_t a, uint32_t s, bool mi) {
    VramStep st;
    st.family = family;
    st.name = name;
    st.p.kind = kind;
    st.p.a = a;
    st.p.seed = s;
    st.moving_inversion = mi;
    plan.push_back(st);
  };
  if (hot) {
    add("Random data", "Random data #1", PatRandom, 0, seed + 101, true);
    add("Checkerboard", "Checkerboard", PatCheckerboard, 0x55555555u, 0, true);
    add("Solid 0s / 1s", "Solid 0s / 1s", PatConst, 0u, 0, true);
    add("Random data", "Random data #2", PatRandom, 0, seed + 202, true);
    return plan;
  }
  const int passes = full ? 3 : 1;
  for (int pass = 0; pass < passes; ++pass) {
    uint32_t ps = seed + (uint32_t)pass * 7919u;
    add("Address in address", "Address in address", PatAddress, 0, ps, false);
    int step = full ? 1 : 8;
    for (int off = 0; off < 32; off += step)
      add("Walking ones", fmt("Walking ones +%d", off), PatWalkingOnes, (uint32_t)off, 0, false);
    for (int off = 0; off < 32; off += step)
      add("Walking zeros", fmt("Walking zeros +%d", off), PatWalkingZeros, (uint32_t)off, 0, false);
    add("Checkerboard", "Checkerboard", PatCheckerboard, 0x55555555u, 0, true);
    add("Solid 0s / 1s", "Solid 0s / 1s", PatConst, 0u, 0, true);
    int randoms = full ? 4 : 2;
    for (int k = 0; k < randoms; ++k)
      add("Random data", fmt("Random data #%d", k + 1), PatRandom, 0, ps + 1000u + (uint32_t)k, true);
  }
  return plan;
}

VramRunResult run_vram_plan(Backend& be, const std::vector<VramStep>& plan, int inject, uint32_t seed,
                            Console* con, const char* label) {
  VramRunResult out;
  auto t0 = clk::now();
  VramErrorState total;
  std::memset(&total, 0, sizeof(total));
  std::vector<std::string> order;
  std::map<std::string, VramFamilyResult> fams;
  for (size_t i = 0; i < plan.size(); ++i) {
    if (interrupted()) {
      out.interrupted = true;
      break;
    }
    const VramStep& st = plan[i];
    if (con) con->progress(fmt("%s: pattern %d/%d (%s)", label, (int)(i + 1), (int)plan.size(), st.name.c_str()));
    VramErrorState acc;
    std::memset(&acc, 0, sizeof(acc));
    be.vram_fill(st.p, false);
    out.passes++;
    if (i == 0 && inject > 0) out.injected = be.vram_inject_errors(inject, seed ^ 0xC0FFEEu);
    unsigned long long errs = be.vram_verify(st.p, false, st.moving_inversion, acc);
    out.passes++;
    if (st.moving_inversion) {
      errs += be.vram_verify(st.p, true, false, acc);
      out.passes++;
    }
    VramFamilyResult& f = fams[st.family];
    if (f.family.empty()) {
      f.family = st.family;
      order.push_back(st.family);
    }
    f.steps++;
    f.errors += errs;
    unsigned int stored = std::min(acc.logged, (unsigned int)kVramErrLogCap);
    for (unsigned int k = 0; k < stored && out.first_errors.size() < 16; ++k)
      out.first_errors.push_back(std::make_pair(st.name, acc.log[k]));
    merge_vram_errors(total, acc);
    out.steps++;
  }
  if (con) con->end_progress();
  out.total_errors = total.count;
  for (int b = 0; b < 32; ++b) out.bit_counts[b] = total.bit_counts[b];
  for (const auto& name : order) out.families.push_back(fams[name]);
  out.seconds = secs_since(t0);
  return out;
}

// --------------------------------------------------------------- heat test

SoakStats summarize_soak(const std::vector<TelemetrySample>& s) {
  SoakStats st;
  st.samples = (int)s.size();
  std::vector<const TelemetrySample*> loaded;
  for (const auto& x : s) {
    if (x.temp_c >= 0) {
      if (st.temp_start < 0) st.temp_start = x.temp_c;
      st.temp_max = std::max(st.temp_max, x.temp_c);
      st.temp_end = x.temp_c;
    }
    if (x.fan_pct >= 0) st.fan_max = std::max(st.fan_max, x.fan_pct);
    if (x.hotspot_c >= 0) st.hotspot_max = std::max(st.hotspot_max, x.hotspot_c);
    if (x.mem_junction_c >= 0) st.mem_junction_max = std::max(st.mem_junction_max, x.mem_junction_c);
    if (is_loaded(x)) loaded.push_back(&x);
  }
  st.loaded_samples = (int)loaded.size();
  if (loaded.empty()) return st;
  {
    // Hot-spot gap: the median over the second half of the load, once the cooler
    // has warmed up. The median keeps one odd reading from deciding it.
    std::vector<int> gaps;
    double t_mid = (loaded.front()->t + loaded.back()->t) / 2.0;
    for (const TelemetrySample* x : loaded)
      if (x->t >= t_mid && x->hotspot_c >= 0 && x->temp_c >= 0) gaps.push_back(std::max(0, x->hotspot_c - x->temp_c));  // sensors can disagree by a degree
    if (!gaps.empty()) {
      std::sort(gaps.begin(), gaps.end());
      size_t n = gaps.size();
      st.hotspot_gap = n % 2 ? gaps[n / 2] : (gaps[n / 2 - 1] + gaps[n / 2]) / 2.0;
    }
  }

  double t_first = loaded.front()->t, t_last = loaded.back()->t;
  double third = (t_last - t_first) / 3.0;
  double sum1 = 0, sum3 = 0, psum = 0;
  int n1 = 0, n3 = 0, np = 0, cap = 0, therm = 0, hw = 0, rel = 0;
  for (const TelemetrySample* x : loaded) {
    if (x->sm_mhz > 0) {
      if (x->t <= t_first + third) {
        sum1 += x->sm_mhz;
        ++n1;
      }
      if (x->t >= t_last - third) {
        sum3 += x->sm_mhz;
        ++n3;
      }
    }
    if (x->power_w >= 0) {
      psum += x->power_w;
      ++np;
      st.power_max = std::max(st.power_max, x->power_w);
    }
    if (x->reasons >= 0) {
      st.reason_samples++;
      if (x->reasons & reason::SwPowerCap) ++cap;
      if (x->reasons & (reason::SwThermal | reason::HwThermal)) ++therm;
      if (x->reasons & (reason::HwSlowdown | reason::HwPowerBrake)) ++hw;
      if (x->reasons & reason::Reliability) ++rel;
    }
  }
  if (n1) st.sm_first = sum1 / n1;
  if (n3) st.sm_last = sum3 / n3;
  if (np) st.power_avg = psum / np;
  if (st.reason_samples) {
    st.frac_power_cap = (double)cap / st.reason_samples;
    st.frac_thermal = (double)therm / st.reason_samples;
    st.frac_hw_slowdown = (double)hw / st.reason_samples;
    st.frac_reliability = (double)rel / st.reason_samples;
  }
  // Power-saving phases: busy but far below this run's normal clock, with no power or
  // temperature limit reported. Time-weighted by the gap to the next sample.
  {
    std::vector<int> clocks;
    for (const TelemetrySample* x : loaded)
      if (x->sm_mhz > 0) clocks.push_back(x->sm_mhz);
    if (clocks.size() >= 6) {
      std::vector<int> sorted = clocks;
      std::sort(sorted.begin(), sorted.end());
      double p90 = sorted[(sorted.size() * 9) / 10 >= sorted.size() ? sorted.size() - 1 : (sorted.size() * 9) / 10];
      double threshold = 0.7 * p90;
      const long long limits = reason::SwPowerCap | reason::SwThermal | reason::HwThermal | reason::HwSlowdown |
                               reason::HwPowerBrake;
      double sc = 0, sp = 0, fc = 0, fp = 0, st_w = 0, ft_w = 0;
      int sp_n = 0, fp_n = 0;
      for (size_t i = 0; i < loaded.size(); ++i) {
        const TelemetrySample* x = loaded[i];
        if (x->sm_mhz <= 0) continue;
        double dt = i + 1 < loaded.size() ? loaded[i + 1]->t - x->t : 0.5;
        if (dt < 0 || dt > 5) dt = 0.5;
        bool limited = x->reasons >= 0 && (x->reasons & limits);
        if (x->sm_mhz < threshold && !limited) {
          st.slow_seconds += dt;
          sc += x->sm_mhz * dt;
          st_w += dt;
          if (x->power_w >= 0) {
            sp += x->power_w;
            ++sp_n;
          }
        } else if (x->sm_mhz >= threshold) {
          fc += x->sm_mhz * dt;
          ft_w += dt;
          if (x->power_w >= 0) {
            fp += x->power_w;
            ++fp_n;
          }
        }
      }
      if (st_w > 0) st.slow_clock = sc / st_w;
      if (sp_n) st.slow_power = sp / sp_n;
      if (ft_w > 0) st.fast_clock = fc / ft_w;
      if (fp_n) st.fast_power = fp / fp_n;
    }
  }
  // Is the temperature still climbing? Compare the last 15% of samples with the 15% before.
  std::vector<int> temps;
  for (const TelemetrySample* x : loaded)
    if (x->temp_c >= 0) temps.push_back(x->temp_c);
  if (temps.size() >= 12) {
    size_t w = std::max<size_t>(3, temps.size() * 15 / 100);
    double a = 0, b = 0;
    for (size_t i = temps.size() - w; i < temps.size(); ++i) a += temps[i];
    for (size_t i = temps.size() - 2 * w; i < temps.size() - w; ++i) b += temps[i];
    st.temp_rise_c = (a - b) / (double)w;
    st.temp_rising = st.temp_rise_c >= 1.0;
  }
  return st;
}

// --------------------------------------------------------------- evaluation

CheckResult eval_inventory(const DeviceInfo& d, const std::string& telemetry_status) {
  CheckResult r = make("inventory", "GPU details");
  r.status = Status::Info;
  r.summary = d.name + ", " + fmt_bytes(d.total_mem);
  if (!d.driver_version.empty()) r.summary += ", driver " + d.driver_version;
  fact(r, "GPU", d.name);
  fact(r, "Architecture", fmt_cc(d.cc_major, d.cc_minor));
  fact(r, "SMs", fmt("%d (%d FP32 lanes each)", d.sm_count, fp32_lanes_per_sm(d.cc_major, d.cc_minor)));
  fact(r, "VRAM", fmt_bytes(d.total_mem) + " total, " + fmt_bytes(d.free_mem) + " free at start");
  if (d.bus_width_bits > 0) fact(r, "Memory bus", fmt("%d-bit", d.bus_width_bits));
  if (d.l2_bytes > 0) fact(r, "L2 cache", fmt_bytes((uint64_t)d.l2_bytes));
  if (d.max_sm_mhz > 0) fact(r, "Max SM clock", fmt("%d MHz", d.max_sm_mhz));
  if (d.max_mem_mhz > 0) fact(r, "Max memory clock", fmt("%d MHz", d.max_mem_mhz));
  double bw = theoretical_mem_gbps(d);
  if (bw > 0) fact(r, "Spec memory bandwidth", fmt_gbps(bw));
  if (!d.driver_version.empty()) fact(r, "Driver", d.driver_version);
  fact(r, "CUDA driver / runtime",
       cuda_version_string(d.cuda_driver_version) + " / " + cuda_version_string(d.cuda_runtime_version));
  if (!d.vbios.empty()) fact(r, "VBIOS", d.vbios);
  if (!d.pci_bus_id.empty()) fact(r, "PCI bus", d.pci_bus_id);
  if (d.pcie_max_gen > 0)
    fact(r, d.laptop ? "PCIe (max the driver reports)" : "PCIe (this slot)", link_str(d.pcie_max_gen, d.pcie_max_width) +
                                    (d.pcie_gpu_max_gen > 0 ? fmt(", GPU supports Gen%d", d.pcie_gpu_max_gen) : ""));
  if (d.driver_model >= 0) fact(r, "Driver model", driver_model_name(d.driver_model));
  if (d.display_active >= 0) fact(r, "Drives a display", d.display_active == 1 ? "yes" : "no");
  if (d.power_limit_w > 0) {
    std::string p = fmt("%.0f W", d.power_limit_w);
    if (d.power_default_w > 0) p += fmt(" (default %.0f W", d.power_default_w);
    if (d.power_default_w > 0 && d.power_max_w > 0) p += fmt(", range %.0f-%.0f W)", d.power_min_w, d.power_max_w);
    else if (d.power_default_w > 0) p += ")";
    fact(r, "Power limit", p);
  }
  if (d.temp_slowdown_c > 0)
    fact(r, "Slowdown / shutdown temp",
         fmt("%d C / %s", d.temp_slowdown_c, d.temp_shutdown_c > 0 ? fmt("%d C", d.temp_shutdown_c).c_str() : "n/a"));
  if (d.num_fans > 0) fact(r, "Fans", fmt("%d", d.num_fans));
  else if (d.num_fans == 0)
    fact(r, "Fans", d.laptop ? "run by the laptop (not reported to the GPU driver)" : "none reported");
  if (d.laptop) fact(r, "Form factor", "laptop GPU");
  fact(r, "Telemetry", telemetry_status);
  if (d.nvml) {
    fact(r, "Hot-spot sensor", d.hotspot_sensor ? "read through NVAPI" : "not reported");
    if (d.mem_junction_sensor) fact(r, "Memory temperature sensor", "read through NVAPI");
    if (!d.hotspot_sensor && !d.thermal_note.empty()) r.notes.push_back(d.thermal_note);
  }
  if (!d.nvml)
    r.notes.push_back("NVML was not available, so clocks, temperatures, power and error counters could not be read.");
  if (d.driver_model == 0 && d.display_active == 1)
    r.notes.push_back("This GPU drives a display, so Windows keeps part of its VRAM and the VRAM test cannot cover all of it.");
  return r;
}

CheckResult eval_identity(const DeviceInfo& d) {
  CheckResult r = make("identity", "Card identity");
  std::string hw = fmt("%d SMs", d.sm_count);
  if (d.bus_width_bits > 0) hw += fmt(", %d-bit", d.bus_width_bits);
  hw += ", " + fmt_bytes(d.total_mem);
  fact(r, "Name the card reports", d.name);
  fact(r, "Hardware found", fmt_cc(d.cc_major, d.cc_minor) + ", " + hw);
  const GpuModel* m = find_gpu_model(d.name, d.laptop);
  if (!m) {
    r.status = Status::Info;
    r.summary = "Model not in this tool's list; hardware: " + hw;
    r.notes.push_back("The list covers GeForce GTX 10 to RTX 50 series cards and laptop GPUs. Compare the hardware "
                      "above with the maker's specification page for this exact model.");
    return r;
  }
  auto vstr = [](const GpuVariant& v) { return fmt("%d SMs, %d-bit, %d GB", v.sms, v.bus_bits, v.vram_gb); };
  std::vector<std::string> configs;
  for (const auto& v : m->variants) {
    std::string c = vstr(v);
    if (!contains(configs, c)) configs.push_back(c);
  }
  fact(r, "Model", m->display);
  fact(r, configs.size() > 1 ? "Genuine configurations" : "Genuine configuration",
       fmt_cc(m->cc_major, m->cc_minor) + ", " + join(configs, "; "));
  const char* fake_vram_note =
      "Fake cards often also claim more memory than they have. The VRAM test's address-in-address pattern "
      "catches that: the missing memory shows up as address errors.";

  if (d.cc_major != m->cc_major || d.cc_minor != m->cc_minor) {
    r.status = Status::Fail;
    r.summary = fmt("Reports itself as a %s, but its chip is %s; a genuine one is %s", m->display,
                    fmt_cc(d.cc_major, d.cc_minor).c_str(), fmt_cc(m->cc_major, m->cc_minor).c_str());
    r.notes.push_back("The name comes from the card's firmware (VBIOS), which can be edited. The architecture comes "
                      "from the chip itself and cannot be faked. A chip from a different generation than its name "
                      "means this is not the card it claims to be: usually an older, cheaper GPU with modified "
                      "firmware. Do not buy it, or return it.");
    r.notes.push_back(fake_vram_note);
    return r;
  }

  const GpuVariant* match = nullptr;
  double ref = 0;  // lowest reference bandwidth among the matching configurations
  for (const auto& v : m->variants) {
    bool ok = v.sms == d.sm_count && (d.bus_width_bits <= 0 || v.bus_bits == d.bus_width_bits) &&
              vram_matches_nominal(d.total_mem, v.vram_gb);
    if (!ok) continue;
    if (!match) match = &v;
    if (v.ref_gbps > 0 && (ref <= 0 || v.ref_gbps < ref)) ref = v.ref_gbps;
  }

  if (match) {
    r.status = Status::Pass;
    r.summary = std::string("Hardware matches a genuine ") + m->display + " (" + vstr(*match) + ")";
    double spec = theoretical_mem_gbps(d);
    if (!d.laptop && ref > 0) {
      fact(r, "Reference memory bandwidth", fmt_gbps(ref));
      if (spec > 0) fact(r, "This card's rated memory bandwidth", fmt_gbps(spec) + " (" + fmt_pct(spec / ref) + ")");
      if (spec > 0 && spec < 0.85 * ref) {
        r.status = Status::Warn;
        r.summary = fmt("Matches a %s, but its memory is rated %s, below the %s of a reference card", m->display,
                        fmt_gbps(spec).c_str(), fmt_gbps(ref).c_str());
        r.notes.push_back("The memory is clocked well below the reference card. That points to a slower memory type "
                          "than the model normally uses, or to modified or downclocked firmware (VBIOS). The memory "
                          "bandwidth test shows what it actually delivers.");
      }
    }
    return r;
  }

  // No configuration matches: describe the differences from the closest one.
  const GpuVariant* c = &m->variants[0];
  int min_sms = c->sms;
  for (const auto& v : m->variants) {
    min_sms = std::min(min_sms, v.sms);
    int dv = std::abs(v.sms - d.sm_count), dc = std::abs(c->sms - d.sm_count);
    if (dv < dc || (dv == dc && v.bus_bits == d.bus_width_bits && c->bus_bits != d.bus_width_bits)) c = &v;
  }
  std::vector<std::string> diffs;
  if (d.sm_count != c->sms) diffs.push_back(fmt("%d SMs instead of %d", d.sm_count, c->sms));
  if (d.bus_width_bits > 0 && d.bus_width_bits != c->bus_bits)
    diffs.push_back(fmt("a %d-bit memory bus instead of %d-bit", d.bus_width_bits, c->bus_bits));
  if (!vram_matches_nominal(d.total_mem, c->vram_gb))
    diffs.push_back(fmt("%s of memory instead of %d GB", fmt_bytes(d.total_mem).c_str(), c->vram_gb));
  r.summary = std::string("Hardware does not match a ") + m->display + ": " + join(diffs, ", ");
  if (d.sm_count < 0.8 * min_sms) {
    r.status = Status::Fail;
    r.notes.push_back(fmt("This chip has far fewer SMs than any %s NVIDIA made (%d or more). The name comes from the "
                          "card's firmware (VBIOS), which can be edited, so this is most likely a cheaper GPU sold "
                          "as a %s.",
                          m->display, min_sms, m->display));
  } else {
    r.status = Status::Warn;
    r.notes.push_back(std::string("No ") + m->display + " configuration this tool knows matches this hardware. It "
                      "may be a regional or OEM version missing from the list, or a card whose firmware was changed "
                      "to show a different name. Compare it with the maker's specification page for this exact "
                      "model.");
  }
  r.notes.push_back(fake_vram_note);
  return r;
}

CheckResult eval_power_limit(const DeviceInfo& d) {
  CheckResult r = make("power_limit", "Power limit");
  if (d.power_limit_w <= 0 || d.power_default_w <= 0) {
    r.status = Status::Skip;
    r.summary = "Not reported by this GPU (common on laptops)";
    return r;
  }
  fact(r, "Current limit", fmt("%.0f W", d.power_limit_w));
  fact(r, "Default limit", fmt("%.0f W", d.power_default_w));
  // Neither better nor worse, but a change explains other changes (see compare.cpp).
  metric(r, "power_limit_w", "GPU power limit", "W", d.power_limit_w, 0, 0.05, true, 0);
  double ratio = d.power_limit_w / d.power_default_w;
  if (ratio < 0.95 && d.laptop) {
    r.status = Status::Info;
    r.summary = fmt("Lowered to %.0f W (driver default %.0f W)", d.power_limit_w, d.power_default_w);
    r.notes.push_back("Laptops lower the GPU's power limit on battery and in quiet or battery-saver modes. Plug in "
                      "and pick the laptop's performance mode for full-speed results.");
  } else if (ratio < 0.95) {
    r.status = Status::Warn;
    r.summary = fmt("Lowered to %.0f W (default %.0f W)", d.power_limit_w, d.power_default_w);
    r.notes.push_back("Ex-mining cards and tuning tools such as MSI Afterburner often lower the power limit. "
                      "Under heavy load the card will run slower than a stock card.");
    r.notes.push_back("Reset it in your tuning tool, or run 'nvidia-smi -pl <watts>' from an administrator prompt.");
  } else if (ratio > 1.05 && d.laptop) {
    r.status = Status::Info;
    r.summary = fmt("Laptop power range up to %.0f W (driver default %.0f W)", d.power_limit_w, d.power_default_w);
    r.notes.push_back("Laptop makers set the GPU's power range, and Dynamic Boost can move power between the CPU "
                      "and GPU. A limit above the driver's default is normal on a laptop, not an overclock.");
  } else if (ratio > 1.05) {
    r.status = Status::Info;
    r.summary = fmt("Raised to %.0f W (default %.0f W)", d.power_limit_w, d.power_default_w);
    r.notes.push_back("A raised limit (overclocking) adds heat; check the heat-test results below.");
  } else {
    r.status = Status::Pass;
    r.summary = fmt("At default (%.0f W)", d.power_default_w);
  }
  return r;
}

CheckResult eval_mem_errors(const ErrorCounters& c, bool have_telemetry) {
  CheckResult r = make("mem_errors", "Memory error counters");
  if (!have_telemetry) {
    r.status = Status::Skip;
    r.summary = "Needs NVML";
    return r;
  }
  if (!c.ecc_supported && !c.retired_supported && !c.remap_supported) {
    r.status = Status::Skip;
    r.summary = "Not reported by this GPU (normal for GeForce cards)";
    r.notes.push_back("The VRAM pattern test below is the memory check that applies to this card.");
    return r;
  }
  bool fail = false, warn = false;
  std::vector<std::string> bad;
  if (c.ecc_supported) {
    fact(r, "ECC", c.ecc_enabled ? "enabled" : "supported, disabled");
    if (!c.ecc_enabled) r.notes.push_back("ECC is supported but turned off, so ECC counters are not collected.");
    if (c.ecc_uncorr_aggregate >= 0)
      fact(r, "Uncorrectable ECC (lifetime / since boot)",
           fmt("%lld / %lld", c.ecc_uncorr_aggregate, c.ecc_uncorr_volatile < 0 ? 0LL : c.ecc_uncorr_volatile));
    if (c.ecc_corr_aggregate >= 0)
      fact(r, "Corrected ECC (lifetime / since boot)",
           fmt("%lld / %lld", c.ecc_corr_aggregate, c.ecc_corr_volatile < 0 ? 0LL : c.ecc_corr_volatile));
    if (c.ecc_uncorr_aggregate > 0 || c.ecc_uncorr_volatile > 0) {
      fail = true;
      bad.push_back("uncorrectable ECC errors");
    }
    if (c.ecc_corr_aggregate >= 100) {
      warn = true;
      bad.push_back(fmt("%lld corrected ECC errors", c.ecc_corr_aggregate));
    } else if (c.ecc_corr_aggregate > 0) {
      r.notes.push_back(fmt("%lld corrected ECC errors over the card's life; a small number is normal.",
                            c.ecc_corr_aggregate));
    }
  }
  if (c.retired_supported) {
    fact(r, "Retired pages (single-bit / double-bit)", fmt("%d / %d", c.retired_sbe, c.retired_dbe));
    if (c.retired_dbe > 0) {
      fail = true;
      bad.push_back("pages retired after double-bit errors");
    }
    if (c.retired_sbe > 0) {
      warn = true;
      bad.push_back("pages retired after repeated single-bit errors");
    }
    if (c.retired_pending == 1) {
      fail = true;
      bad.push_back("a page retirement waiting for a reboot");
    }
  }
  if (c.remap_supported) {
    fact(r, "Remapped rows (correctable / uncorrectable)", fmt("%d / %d", c.remap_corr, c.remap_unc));
    if (c.remap_unc > 0 || c.remap_failure == 1) {
      fail = true;
      bad.push_back(c.remap_failure == 1 ? "a row-remapping failure" : "rows remapped after uncorrectable errors");
    }
    if (c.remap_corr > 0) {
      warn = true;
      bad.push_back("rows remapped after correctable errors");
    }
    if (c.remap_pending == 1) {
      fail = true;
      bad.push_back("a row remap waiting for a GPU reset");
    }
  }
  if (fail) {
    r.status = Status::Fail;
    r.summary = "Found " + join(bad, ", ");
    r.notes.push_back("These counters are kept by the GPU itself. Uncorrectable memory errors mean the card's "
                      "memory is failing; if they keep growing the card needs repair or replacement.");
  } else if (warn) {
    r.status = Status::Warn;
    r.summary = "Found " + join(bad, ", ");
    r.notes.push_back("The GPU has been working around weak memory cells. Watch whether these numbers grow.");
  } else {
    r.status = Status::Pass;
    r.summary = "No uncorrectable errors, retired pages or remapped rows";
  }
  return r;
}

CheckResult eval_event_history(const EventLogScan& s) {
  CheckResult r = make("event_history", "Driver error history");
  if (!s.supported) {
    r.status = Status::Skip;
    r.summary = "Windows only";
    return r;
  }
  if (!s.ok) {
    r.status = Status::Skip;
    r.summary = "Could not read the Windows System log";
    if (!s.error.empty()) r.notes.push_back(s.error);
    return r;
  }
  int days = (int)std::lround(s.window_hours / 24.0);
  fact(r, "Window", fmt("last %d days", days));
  fact(r, "NVIDIA driver errors (nvlddmkm)", fmt("%d", s.nvlddmkm_count));
  fact(r, "Display driver resets (TDR, event 4101)", fmt("%d", s.tdr_count));
  for (const auto& p : s.nvlddmkm_by_id) fact(r, fmt("nvlddmkm event %d", p.first), fmt("%d", p.second));
  if (s.nvlddmkm_count + s.tdr_count == 0) {
    r.status = Status::Pass;
    r.summary = fmt("No NVIDIA driver errors or display resets in the last %d days", days);
    return r;
  }
  r.status = Status::Warn;
  r.summary = fmt("%d driver error%s and %d display reset%s in the last %d days", s.nvlddmkm_count,
                  s.nvlddmkm_count == 1 ? "" : "s", s.tdr_count, s.tdr_count == 1 ? "" : "s", days);
  for (size_t i = 0; i < s.recent.size() && i < 3; ++i)
    r.notes.push_back(s.recent[i].time_utc + ": " + s.recent[i].message);
  r.notes.push_back("These come from the Windows System log for the whole PC, so unstable overclocks, game "
                    "crashes or driver bugs can cause them too, and on a PC with several NVIDIA GPUs they "
                    "cannot be tied to one card. Errors logged while this checkup runs are judged separately.");
  return r;
}

// Slow transfers on a laptop with a healthy link are nearly always the laptop's GPU
// mode or power profile, which also lower the GPU's power limit.
static std::string laptop_slow_transfer_note(const DeviceInfo& d) {
  std::string n = "On laptops this is nearly always the GPU mode or the power profile, not a fault: in Hybrid "
                  "(Optimus, MSHybrid) mode or a quiet, balanced or battery profile, transfers can run at a third "
                  "of their full speed. ";
  if (d.display_active == 0)
    n += "This GPU was not driving the screen during the checkup, so the laptop was in Hybrid mode. ";
  n += "Switch the GPU mode to dGPU / Ultimate / discrete only (the MUX switch, in the maker's app or the BIOS) and "
       "pick the Performance profile, then run the checkup again.";
  return n;
}

CheckResult eval_pcie(const PcieResult& r0, const DeviceInfo& d, const LinkObservation& link) {
  CheckResult r = make("pcie", "PCIe link & transfer speed");
  double best = std::max(r0.h2d_gbps, r0.d2h_gbps);
  // Judge the transfer speed against the link that was actually negotiated; a
  // link that trained below its best is reported separately below.
  int gen = link.samples > 0 ? link.max_gen : d.pcie_max_gen;
  int width = link.samples > 0 ? link.max_width : d.pcie_max_width;
  double theo = (gen > 0 && width > 0) ? pcie_lane_gbps(gen) * width : 0.0;
  fact(r, "Host to GPU", fmt_gbps(r0.h2d_gbps));
  fact(r, "GPU to host", fmt_gbps(r0.d2h_gbps));
  fact(r, "Transfer size", fmt("%s x %d", fmt_bytes(r0.bytes).c_str(), r0.reps) +
                               (r0.trials > 1 ? fmt(", best of %d runs", r0.trials) : std::string()) +
                               (r0.warmup_s > 0 ? fmt(" after %.1f s of warm-up", r0.warmup_s) : std::string()));
  auto runs_text = [](const std::vector<double>& v) {
    std::vector<std::string> parts;
    for (double x : v) parts.push_back(fmt("%.1f", x));
    return join(parts, ", ") + " GB/s";
  };
  if (r0.h2d_runs.size() > 1) fact(r, "Runs, host to GPU", runs_text(r0.h2d_runs));
  if (r0.d2h_runs.size() > 1) fact(r, "Runs, GPU to host", runs_text(r0.d2h_runs));
  if (link.samples > 0) fact(r, "Link under load", link_str(link.max_gen, link.max_width));
  if (d.pcie_max_gen > 0)
    fact(r, d.laptop ? "Max the driver reports (chip)" : "Best link for this GPU + slot",
         link_str(d.pcie_max_gen, d.pcie_max_width));
  if (theo > 0) {
    fact(r, "Theoretical at " + link_str(gen, width), fmt_gbps(theo));
    fact(r, "Efficiency", fmt_pct(best / theo));
  }
  r.summary = fmt("Host->GPU %s, GPU->host %s", fmt_gbps(r0.h2d_gbps).c_str(), fmt_gbps(r0.d2h_gbps).c_str());
  if (link.samples > 0) r.summary += " at " + link_str(link.max_gen, link.max_width);
  r.tile_label = "PCIe transfer";
  r.tile_value = fmt_gbps(best);
  r.tile_sub = link.samples > 0 ? link_str(link.max_gen, link.max_width) + " under load" : "best direction";
  // PCIe speed varies more from run to run than the other measurements, and on
  // laptops so much that one run against another says little: a real RTX 5050
  // Laptop gave 17.4, 18.8, 21.0 and 27.1 GB/s in the same mode within an hour, as
  // the CPU and GPU share one power budget. There a change is shown, but not called
  // better or worse; the check's own status judges whether transfers are too slow.
  const double pcie_tol = d.laptop ? 0.30 : 0.10;
  const int pcie_better = d.laptop ? 0 : +1;
  metric(r, "h2d_gbps", "PCIe host to GPU", "GB/s", r0.h2d_gbps, pcie_better, pcie_tol, true, 1);
  metric(r, "d2h_gbps", "PCIe GPU to host", "GB/s", r0.d2h_gbps, pcie_better, pcie_tol, true, 1);

  bool degraded_gen = link.samples > 0 && d.pcie_max_gen > 0 && link.max_gen < d.pcie_max_gen;
  bool narrow = link.samples > 0 && d.pcie_max_width > 0 && link.max_width < d.pcie_max_width;
  // NVML reports the chip's lane count, not how the board is wired. Many cards and
  // nearly all laptops wire 8 lanes to a 16-lane chip, so x8 alone is not a fault.
  bool very_narrow = narrow && link.max_width < 8;
  bool lanes_by_design = false;
  double eff = theo > 0 ? best / theo : -1.0;
  const double warn_eff = d.laptop ? 0.35 : 0.5;  // laptop platforms vary more
  r.status = Status::Pass;
  if (degraded_gen || very_narrow) {
    r.status = Status::Warn;
    if (d.laptop && very_narrow) {
      r.notes.push_back(fmt("The link runs at x%d. Most laptops wire the GPU with 8 lanes and some thin models with "
                            "4; if this laptop's spec lists more lanes, ask the maker.", link.max_width));
    } else if (d.laptop) {
      r.notes.push_back(fmt("Under load the link ran at Gen%d, but this GPU can do Gen%d (x%d lanes is normal for a "
                            "laptop). On laptops this is usually power saving: running on battery or a quiet or "
                            "battery-saver mode. If it stays at Gen%d when plugged in and in the performance mode, "
                            "check the maker's BIOS updates.",
                            link.max_gen, d.pcie_max_gen, link.max_width, link.max_gen));
    } else {
      r.notes.push_back(fmt("Under load the link ran at %s, but this GPU and slot can do %s. Common causes: a riser "
                            "cable, a card that is not fully seated, dirty contacts, or the PCIe setting in the BIOS.",
                            link_str(link.max_gen, link.max_width).c_str(),
                            link_str(d.pcie_max_gen, d.pcie_max_width).c_str()));
    }
  } else if (narrow) {
    if (d.laptop) {
      lanes_by_design = true;
      r.notes.push_back(fmt("The link runs at x%d while the driver reports up to x%d. Laptops wire the GPU with 8 "
                            "lanes (and many laptop GPUs only have 8), so x%d is by design.",
                            link.max_width, d.pcie_max_width, link.max_width));
    } else {
      r.notes.push_back(fmt("The link runs at x%d while the chip supports x%d. Many cards (RTX 4060 / 5060 class "
                            "and below) are built with 8 lanes, so this is normal for them. If your card's spec says "
                            "x16, reseat it and check the slot or riser.", link.max_width, d.pcie_max_width));
    }
  }
  // A wide spread between runs means the platform was still changing speed (power
  // states, background work), so the best run is a better guide than any one run.
  double lo = 0, hi = 0;
  for (const auto* runs : {&r0.h2d_runs, &r0.d2h_runs})
    if (runs->size() > 1) {
      auto mm = std::minmax_element(runs->begin(), runs->end());
      if (hi == 0 || *mm.first / *mm.second < lo / hi) {
        lo = *mm.first;
        hi = *mm.second;
      }
    }
  if (hi > 0 && lo < 0.8 * hi)
    r.notes.push_back(fmt("The speed varied between runs, from %.1f to %.1f GB/s, so the platform was still changing "
                          "speed during the test. On laptops that is usually power saving (CPU, memory or the link "
                          "waking up) or background work; the best run is the one reported.",
                          lo, hi));
  if (eff >= 0 && eff < 0.25) {
    r.status = Status::Fail;
    r.notes.push_back("Transfers ran at under a quarter of the link's theoretical speed.");
  } else if (eff >= 0 && eff < warn_eff && r.status == Status::Pass) {
    r.status = Status::Warn;
    r.notes.push_back(d.laptop ? "Transfers ran well below the link's theoretical speed."
                               : "Transfers ran well below the link's theoretical speed. Other devices sharing the "
                                 "link or a slow platform (Thunderbolt enclosures) can explain this.");
  }
  if (d.laptop && eff >= 0 && eff < warn_eff)
    r.notes.push_back(laptop_slow_transfer_note(d));
  // "x8 is normal" next to a warning reads as a contradiction, so it only goes on a pass.
  if (lanes_by_design && r.status == Status::Pass) r.summary += " (x8 is normal for a laptop)";
  if (d.pcie_gpu_max_gen > 0 && d.pcie_max_gen > 0 && d.pcie_gpu_max_gen > d.pcie_max_gen)
    r.notes.push_back(fmt("The GPU supports Gen%d but this %s tops out at Gen%d. That is a platform "
                          "limit, not a fault.", d.pcie_gpu_max_gen, d.laptop ? "laptop" : "slot or platform",
                          d.pcie_max_gen));
  if (link.samples == 0 && d.nvml)
    r.notes.push_back("The driver did not report the current link, so only the transfer speed was judged.");
  return r;
}

CheckResult eval_mem_bandwidth(const BandwidthResult& b, const DeviceInfo& d, double avg_mem_mhz) {
  CheckResult r = make("bandwidth", "Memory bandwidth");
  double theo = theoretical_mem_gbps(d);
  fact(r, "Measured (copy kernel)", fmt_gbps(b.copy_gbps));
  if (theo > 0) fact(r, "Spec", fmt_gbps(theo) + fmt(" (%d-bit at %d MHz)", d.bus_width_bits, d.max_mem_mhz));
  if (avg_mem_mhz > 0) fact(r, "Memory clock during test", fmt("%.0f MHz", avg_mem_mhz));
  fact(r, "Buffer", fmt("2 x %s, %d copies", fmt_bytes(b.bytes).c_str(), b.reps));
  r.tile_label = "Memory bandwidth";
  r.tile_value = fmt_gbps(b.copy_gbps);
  r.tile_sub = theo > 0 ? fmt_pct(b.copy_gbps / theo) + " of spec" : "copy kernel";
  metric(r, "copy_gbps", "Memory bandwidth", "GB/s", b.copy_gbps, +1, 0.05, true, 0);
  if (theo <= 0) {
    r.status = Status::Info;
    r.summary = fmt_gbps(b.copy_gbps) + " (spec unknown without NVML)";
    return r;
  }
  double eff = b.copy_gbps / theo;
  fact(r, "Efficiency", fmt_pct(eff));
  r.summary = fmt("%s of %s spec (%s)", fmt_gbps(b.copy_gbps).c_str(), fmt_gbps(theo).c_str(), fmt_pct(eff).c_str());
  if (eff >= 0.60) {
    r.status = Status::Pass;
  } else if (eff >= 0.40) {
    r.status = Status::Warn;
  } else {
    r.status = Status::Fail;
  }
  if (eff < 0.60)
    r.notes.push_back("Bandwidth is well below this card's spec. Make sure no other program is using the GPU and "
                      "that no tuning tool has locked the memory clock low, then rerun. On a used card, "
                      "consistently low bandwidth can point to memory or VBIOS problems.");
  if (avg_mem_mhz > 0 && d.max_mem_mhz > 0 && avg_mem_mhz < 0.9 * d.max_mem_mhz)
    r.notes.push_back(fmt("The memory clock averaged %.0f MHz during the test (max %d MHz). GeForce cards often drop "
                          "one memory clock step for CUDA work (the P2 state), which costs a few percent.",
                          avg_mem_mhz, d.max_mem_mhz));
  return r;
}

CheckResult eval_fp32(const FlopsResult& f, const DeviceInfo& d, double avg_sm_mhz) {
  CheckResult r = make("fp32", "FP32 compute throughput");
  int lanes = fp32_lanes_per_sm(d.cc_major, d.cc_minor);
  fact(r, "Measured", fmt("%.2f TFLOPS", f.tflops));
  fact(r, "Kernel", fmt("%d launches of %.1f ms", f.launches, f.ms_per_launch));
  r.tile_label = "FP32 compute";
  r.tile_value = fmt("%.1f TFLOPS", f.tflops);
  r.tile_sub = "FMA kernel";
  metric(r, "tflops", "FP32 throughput", "TFLOPS", f.tflops, +1, 0.05, true, 2);
  if (avg_sm_mhz > 0) metric(r, "sm_mhz", "SM clock (FP32 test)", "MHz", avg_sm_mhz, 0, 0.05, true, 0);
  if (avg_sm_mhz <= 0) {
    r.status = Status::Info;
    r.summary = fmt("%.2f TFLOPS (clock unknown without NVML)", f.tflops);
    return r;
  }
  double theo = d.sm_count * lanes * 2.0 * avg_sm_mhz * 1e6 / 1e12;
  double eff = theo > 0 ? f.tflops / theo : 0;
  bool clocks_moved = eff > 1.03;  // the clock samples did not match the clock the kernel ran at
  if (clocks_moved) {
    r.notes.push_back("The SM clock changed during the measurement, so the per-clock figure is approximate. "
                      "Throughput is in line with this GPU's peak.");
    eff = 1.0;
  }
  fact(r, "SM clock during test", fmt("%.0f MHz", avg_sm_mhz) +
                                      (d.max_sm_mhz > 0 ? fmt(" (max %d MHz)", d.max_sm_mhz) : std::string()));
  fact(r, "Peak at that clock", fmt("%.2f TFLOPS (%d SMs x %d lanes x 2)", theo, d.sm_count, lanes));
  fact(r, "Per-clock efficiency", clocks_moved ? std::string("about 100% (clock varied)") : fmt_pct(eff));
  r.summary = clocks_moved ? fmt("%.2f TFLOPS, about peak for its clock (~%.0f MHz)", f.tflops, avg_sm_mhz)
                           : fmt("%.2f TFLOPS, %s of peak at %.0f MHz", f.tflops, fmt_pct(eff).c_str(), avg_sm_mhz);
  r.tile_sub = clocks_moved ? std::string("about peak per clock") : fmt_pct(eff) + " of peak per clock";
  if (eff >= 0.70) {
    r.status = Status::Pass;
  } else if (eff >= 0.25) {
    r.status = Status::Warn;
  } else {
    r.status = Status::Fail;
  }
  if (eff < 0.70)
    r.notes.push_back("Throughput per clock is lower than this architecture delivers. Another program may be using "
                      "the GPU (games, video encoding, crypto miners: check Task Manager > Performance > GPU), or "
                      "part of the chip is not working as it should.");
  return r;
}

CheckResult eval_exact(const ExactResult& x, const DeviceInfo& d, const char* id, const char* title,
                       const char* what) {
  CheckResult r = make(id, title);
  if (!x.ran) {
    r.status = Status::Skip;
    r.summary = x.not_run_reason.empty() ? "Not supported on this GPU" : x.not_run_reason;
    return r;
  }
  fact(r, "Work units", fmt("%d", x.units));
  fact(r, "SMs covered", d.sm_count > 0 ? fmt("%d of %d", x.sms_seen, d.sm_count) : fmt("%d", x.sms_seen));
  fact(r, "Values checked", fmt("%lld", x.values_checked));
  metric(r, "mismatches", std::string(id) == "tensor" ? "Tensor-core wrong results" : "FP32 wrong results", "",
         (double)x.mismatches, -1, 0.5, false, 0);
  if (x.mismatches > 0) {
    std::vector<std::string> sms;
    for (size_t i = 0; i < x.bad_smids.size() && i < 8; ++i) sms.push_back(fmt("%u", x.bad_smids[i]));
    r.status = Status::Fail;
    r.summary = fmt("%lld wrong result%s on SM %s", x.mismatches, x.mismatches == 1 ? "" : "s", join(sms, ", ").c_str());
    fact(r, "Wrong results", fmt("%lld in %d unit%s", x.mismatches, x.bad_units, x.bad_units == 1 ? "" : "s"));
    if (!x.first_mismatch.empty()) r.notes.push_back("First mismatch: " + x.first_mismatch);
    r.notes.push_back(std::string("These are exact integer calculations on the ") + what +
                      ", so any difference is a hardware fault (silent data corruption), not rounding. If it "
                      "happens again, do not trust this GPU for compute work.");
  } else {
    r.status = Status::Pass;
    r.summary = fmt("All %lld results exact across %d SMs", x.values_checked, x.sms_seen);
  }
  if (d.sm_count > 0 && x.sms_seen < d.sm_count)
    r.notes.push_back(fmt("The GPU's scheduler placed work on %d of %d SMs.", x.sms_seen, d.sm_count));
  return r;
}

CheckResult eval_vram(const VramRunResult& v, const DeviceInfo& d, bool hot, unsigned long long cold_errors) {
  CheckResult r = make(hot ? "vram_hot" : "vram", hot ? "VRAM integrity (hot)" : "VRAM integrity");
  double cover = d.total_mem ? (double)v.bytes_tested / (double)d.total_mem : 0.0;
  fact(r, "Tested", fmt_bytes(v.bytes_tested) + fmt(" (%.0f%% of %s)", cover * 100.0, fmt_bytes(d.total_mem).c_str()));
  fact(r, "Patterns", fmt("%d", v.steps));
  fact(r, "Memory sweeps", fmt("%d (%s moved)", v.passes, fmt_bytes(v.bytes_tested * (uint64_t)v.passes).c_str()));
  fact(r, "Time", fmt("%.1f s", v.seconds));
  for (const auto& f : v.families)
    fact(r, f.family, f.errors ? fmt("%llu errors", f.errors) : std::string("ok"));
  metric(r, "errors", hot ? "VRAM errors (hot)" : "VRAM errors", "", (double)v.total_errors, -1, 0.5, false, 0);
  if (!hot && !v.simulated)
    metric(r, "tested_gb", "VRAM tested", "GB", (double)v.bytes_tested / (double)(1ull << 30), +1, 0.05, true, 1);
  if (!hot) {
    r.tile_label = "VRAM tested";
    r.tile_value = fmt_bytes(v.bytes_tested);
    r.tile_sub = v.total_errors ? fmt("%llu errors", v.total_errors) : std::string("no errors");
  }
  if (v.total_errors > 0) {
    r.status = Status::Fail;
    r.summary = fmt("%llu error%s in %s", v.total_errors, v.total_errors == 1 ? "" : "s", fmt_bytes(v.bytes_tested).c_str());
    if (v.injected > 0)
      r.summary += fmt(" (%d planted by --inject-vram-errors)", v.injected);
    std::vector<std::pair<unsigned, int>> bits;
    unsigned long long bit_total = 0;
    for (int b = 0; b < 32; ++b)
      if (v.bit_counts[b]) {
        bits.push_back(std::make_pair(v.bit_counts[b], b));
        bit_total += v.bit_counts[b];
      }
    std::sort(bits.rbegin(), bits.rend());
    std::vector<std::string> bs;
    for (size_t i = 0; i < bits.size() && i < 6; ++i) bs.push_back(fmt("bit %d (%u)", bits[i].second, bits[i].first));
    fact(r, "Failing bits", join(bs, ", ") + (bits.size() > 6 ? ", ..." : ""));
    for (size_t i = 0; i < v.first_errors.size() && i < 5; ++i) {
      const auto& e = v.first_errors[i].second;
      unsigned long long off = e.word_index * 4ull;
      double gb = (double)off / (1024.0 * 1024.0 * 1024.0);
      std::string where = gb >= 1.0 ? fmt("%.2f GB", gb) : fmt("%.1f MB", (double)off / (1024.0 * 1024.0));
      r.notes.push_back(fmt("At offset 0x%llx (%s into the tested region): expected 0x%08x, read 0x%08x [%s]", off,
                            where.c_str(), e.expected, e.actual, v.first_errors[i].first.c_str()));
    }
    if (!bits.empty() && bit_total > 10 && bits[0].first * 10ull >= bit_total * 9ull)
      r.notes.push_back(fmt("Almost all errors are on bit %d of the 32-bit word, which points to a single data line "
                            "or memory chip.", bits[0].second));
    if (hot && cold_errors == 0)
      r.notes.push_back("Errors appeared only after the heat test. Marginal VRAM or worn memory cooling "
                        "(dried thermal pads) is the usual cause.");
    if (v.injected > 0)
      r.notes.push_back(fmt("Fault injection: %d bit flips were planted on purpose and %llu errors were detected. "
                            "This run shows the detector works; it says nothing about the card's health.",
                            v.injected, v.total_errors));
    else
      r.notes.push_back("Real VRAM errors cause crashes, artifacts and wrong results. Rerun once; if errors repeat, "
                        "the card needs repair (memory chips or pads) or replacement.");
  } else if (v.interrupted) {
    r.status = Status::Warn;
    r.summary = fmt("Stopped early: no errors in %d patterns before Ctrl+C", v.steps);
  } else {
    r.status = Status::Pass;
    r.summary = fmt("No errors in %s (%d patterns)", fmt_bytes(v.bytes_tested).c_str(), v.steps);
  }
  if (!hot && !v.simulated && d.total_mem > 0) {
    // Account for the untested memory, so a partial test does not look like a missing chip.
    if (v.free_before > 0 && v.free_before <= d.total_mem && v.free_before >= v.bytes_tested) {
      fact(r, "Already in use", fmt_bytes(d.total_mem - v.free_before) + " (Windows, other programs and this tool)");
      fact(r, "Kept free", fmt_bytes(v.free_before - v.bytes_tested) +
                               (v.vram_pct > 0 ? fmt(" safety margin (--vram-pct %d)", v.vram_pct) : std::string()));
    }
    if (cover > 0 && cover < 0.90 && v.injected == 0)
      r.notes.push_back(fmt("%.0f%% of the VRAM was tested. Only memory that nothing else is using can be tested, "
                            "and part of it is kept free so Windows and other programs do not run short. GPUs "
                            "spread memory across all their chips, so every chip was covered. To cover more, close "
                            "other GPU programs and add --vram-pct 95.", cover * 100.0));
  }
  return r;
}

// Hot spot minus GPU temperature: 10-20 C is normal; over 25 C means the cooler is
// not in good contact with part of the die.
constexpr int kHotspotGapWarnC = 25;
constexpr int kHotspotWarnC = 100;
constexpr int kMemJunctionWarnC = 100;

CheckResult eval_soak(const SoakStats& st, const SoakRun& run, const DeviceInfo& d, bool have_telemetry) {
  CheckResult r = make("soak", "Heat test");
  fact(r, "Duration", mmss(run.ran_s) + (run.ran_s + 0.5 < run.requested_s ? " of " + mmss(run.requested_s) : ""));
  if (run.heavy_load)
    fact(r, "Load", fmt("heavy: tensor cores, FP32 and memory at once (%d launches of %.0f ms)", run.steps,
                        run.avg_step_ms));
  else
    fact(r, "Load", fmt("%d FP32 FMA launches (%.0f ms each) plus memory sweeps", run.steps, run.avg_step_ms));
  // Not shown in --compare; it tells it whether two heat tests used the same load.
  metric(r, "heavy_load", "Heat test load", "", run.heavy_load ? 1.0 : 0.0, 0, 0.0, false, 0);
  if (run.max_temp_limit > 0) fact(r, "Safety stop at", fmt("%d C", run.max_temp_limit));
  if (st.temp_max >= 0) fact(r, "Temperature", fmt("%d C at start, %d C max, %d C at end", st.temp_start, st.temp_max, st.temp_end));
  if (st.hotspot_max >= 0) {
    std::string h = fmt("%d C max", st.hotspot_max);
    if (st.hotspot_gap >= 0) h += fmt(", %.0f C above the GPU temperature under load", st.hotspot_gap);
    fact(r, "Hot spot", h);
  } else if (have_telemetry && st.temp_max >= 0) {
    fact(r, "Hot spot", d.hotspot_sensor ? "no valid readings" : "not reported (see GPU details)");
  }
  if (st.mem_junction_max >= 0) fact(r, "Memory junction", fmt("%d C max", st.mem_junction_max));
  if (st.sm_first > 0 && st.sm_last > 0) fact(r, "SM clock", fmt("%.0f MHz first third, %.0f MHz last third", st.sm_first, st.sm_last));
  if (st.slow_seconds >= 1.0) fact(r, "Time in a power-saving state", mmss(st.slow_seconds));
  if (st.power_avg >= 0) {
    std::string p = fmt("%.0f W average, %.0f W peak", st.power_avg, st.power_max);
    if (d.power_limit_w > 0) p += fmt(" (limit %.0f W)", d.power_limit_w);
    fact(r, "Power", p);
  }
  if (st.fan_max >= 0) fact(r, "Fan (max)", fmt("%d%%", st.fan_max));
  if (st.reason_samples > 0) {
    fact(r, "Time at power limit", fmt_pct(st.frac_power_cap));
    fact(r, "Time thermally throttled", fmt_pct(st.frac_thermal));
    fact(r, "Time in hardware slowdown", fmt_pct(st.frac_hw_slowdown));
    if (st.frac_reliability > 0)
      fact(r, "Time at the reliability limit", fmt_pct(st.frac_reliability) + " (the usual boost ceiling, not heat or power)");
  }
  fact(r, "Hot correctness checks", run.hot_checks ? fmt("%d runs, %lld wrong of %lld", run.hot_checks, run.hot_mismatches, run.hot_values) : "none");
  if (st.temp_max >= 0) {
    r.tile_label = "Peak temperature";
    r.tile_value = fmt("%d \xC2\xB0""C", st.temp_max);
    r.tile_sub = "heat test, " + mmss(run.ran_s);
    if (st.hotspot_max >= 0) r.tile_sub += fmt(", hot spot %d \xC2\xB0""C", st.hotspot_max);
  }
  metric(r, "ran_s", "Heat test length", "s", run.ran_s, 0, 0.2, true, 0);
  // Where the test started matters for the peak: a GPU that is already warm peaks higher.
  if (st.temp_start >= 0)
    metric(r, "temp_start_c", "Heat test starting temperature", "C", st.temp_start, 0, 5, false, 0);
  if (st.temp_max >= 0) metric(r, "temp_max_c", "Heat test peak temperature", "C", st.temp_max, -1, 3, false, 0);
  if (st.hotspot_max >= 0) metric(r, "hotspot_max_c", "Heat test peak hot spot", "C", st.hotspot_max, -1, 3, false, 0);
  if (st.hotspot_gap >= 0)
    metric(r, "hotspot_gap_c", "Hot spot above GPU temperature", "C", st.hotspot_gap, -1, 3, false, 0);
  if (st.mem_junction_max >= 0)
    metric(r, "mem_junction_max_c", "Heat test peak memory temperature", "C", st.mem_junction_max, -1, 3, false, 0);
  if (st.sm_last > 0) metric(r, "sm_mhz_end", "Heat test SM clock (last third)", "MHz", st.sm_last, +1, 0.05, true, 0);
  if (st.power_avg >= 0) metric(r, "power_avg_w", "Heat test average power", "W", st.power_avg, 0, 0.10, true, 0);
  if (st.fan_max >= 0) metric(r, "fan_max_pct", "Heat test peak fan speed", "%", st.fan_max, -1, 10, false, 0);
  if (st.reason_samples > 0)
    metric(r, "thermal_pct", "Heat test time thermally throttled", "%", st.frac_thermal * 100.0, -1, 5, false, 0);
  metric(r, "hot_mismatches", "Wrong results while hot", "", (double)run.hot_mismatches, -1, 0.5, false, 0);

  std::vector<std::string> warns;
  if (run.hot_mismatches > 0) {
    r.status = Status::Fail;
    std::vector<std::string> sms;
    for (size_t i = 0; i < run.hot_bad_smids.size() && i < 8; ++i) sms.push_back(fmt("%u", run.hot_bad_smids[i]));
    r.summary = fmt("%lld wrong results while hot (SM %s)", run.hot_mismatches, join(sms, ", ").c_str());
    if (!run.hot_first_mismatch.empty()) r.notes.push_back("First mismatch: " + run.hot_first_mismatch);
    if (run.cold_compute_failed)
      r.notes.push_back("The same exact calculations also failed before the heat test, so the fault does not depend "
                        "on temperature. Do not trust this GPU for compute work.");
    else
      r.notes.push_back("Exact calculations went wrong only under heat. That is a sign of an unstable or failing chip "
                        "(or an unstable overclock): do not trust this GPU for compute work.");
    return r;
  }
  if (!have_telemetry) {
    r.status = run.interrupted ? Status::Warn : Status::Info;
    r.summary = fmt("Ran %s of load; no temperature data without NVML", mmss(run.ran_s).c_str());
    return r;
  }
  if (run.aborted_hotspot)
    warns.push_back(fmt("Stopped early: the hot spot reached %d C (safety limit %d C).", st.hotspot_max, kHotspotStopC));
  else if (run.aborted_temp)
    warns.push_back(fmt("Stopped early at %d C (safety limit %d C).", st.temp_max, run.max_temp_limit));
  if (st.frac_thermal > 0.02)
    warns.push_back(fmt("The GPU throttled for heat %s of the time.", fmt_pct(st.frac_thermal).c_str()));
  if (st.frac_hw_slowdown > 0.02)
    warns.push_back(fmt("Hardware slowdown was active %s of the time. The GPU's own protection kicked in, which "
                        "points to overheating or a power-delivery problem (PSU, cables).",
                        fmt_pct(st.frac_hw_slowdown).c_str()));
  if (d.temp_slowdown_c > 0 && st.temp_max >= d.temp_slowdown_c - 3)
    warns.push_back(fmt("Peak %d C is within 3 C of the slowdown point (%d C).", st.temp_max, d.temp_slowdown_c));
  if (st.sm_first > 0 && st.sm_last > 0 && st.sm_last < 0.85 * st.sm_first)
    warns.push_back(fmt("Clocks fell %.0f%% from the start to the end of the test.",
                        (1.0 - st.sm_last / st.sm_first) * 100.0));
  if (st.hotspot_gap > kHotspotGapWarnC) {
    warns.push_back(fmt("The hot spot ran %.0f C above the GPU temperature (up to %d C is normal).", st.hotspot_gap,
                        kHotspotGapWarnC));
    // The explanation goes straight after the warning, whether that ends up the summary or a note.
    warns.push_back("A big gap between the hot spot and the GPU temperature means the cooler is not drawing heat "
                    "evenly from the chip. Dried or pumped-out thermal paste, or a cooler that sits unevenly, are "
                    "the usual causes; a repaste usually fixes it.");
  }
  if (st.hotspot_max >= kHotspotWarnC && !run.aborted_hotspot)
    warns.push_back(fmt("The hot spot reached %d C. NVIDIA GPUs start slowing themselves down a little above "
                        "100 C.", st.hotspot_max));
  if (st.mem_junction_max >= kMemJunctionWarnC)
    warns.push_back(fmt("The memory reached %d C. GDDR6X and GDDR7 memory slows itself down at about 105-110 C; "
                        "worn or missing thermal pads on the memory chips are the usual cause.", st.mem_junction_max));
  if (!warns.empty() && st.fan_max >= 95)
    warns.push_back("The fans were at full speed, so the cooler is not keeping up: dust, dried thermal paste or "
                    "pads, or poor case airflow are the usual causes.");
  if (run.interrupted) warns.push_back("Stopped early with Ctrl+C.");
  const bool saving = st.slow_seconds >= 5.0 && run.ran_s > 0 && st.slow_seconds >= 0.1 * run.ran_s;
  std::string saving_note;
  if (saving) {
    saving_note = fmt("For %s of the test the GPU was busy but held back at about %.0f MHz", mmss(st.slow_seconds).c_str(),
                      st.slow_clock);
    if (st.slow_power >= 0) saving_note += fmt(" and %.0f W", st.slow_power);
    saving_note += ", with no temperature or power limit reported";
    if (st.fast_clock > 0) {
      saving_note += fmt(". The rest of the time it ran at about %.0f MHz", st.fast_clock);
      if (st.fast_power >= 0) saving_note += fmt(" and %.0f W", st.fast_power);
    }
    saving_note += run.on_battery
                       ? ". The laptop was on battery, which holds the GPU back. Plug in and rerun for full results."
                       : ". That is a power-saving state. On laptops it usually means battery power or a quiet / "
                         "balanced mode in the laptop's control app; plug in and choose its performance mode.";
    if (st.slow_seconds >= 0.5 * run.ran_s) warns.insert(warns.begin(), "The GPU stayed in a power-saving state for most of the test, so the heat results understate it.");
  }

  if (!warns.empty()) {
    r.status = Status::Warn;
    r.summary = warns.front();
    for (size_t i = 1; i < warns.size(); ++i) r.notes.push_back(warns[i]);
  } else {
    r.status = Status::Pass;
    std::string peak = st.hotspot_max >= 0 ? fmt("Peak %d C (hot spot %d C)", st.temp_max, st.hotspot_max)
                                           : fmt("Peak %d C", st.temp_max);
    r.summary = st.temp_max >= 0
                    ? fmt("%s, clocks held at %.0f MHz, no thermal throttling", peak.c_str(),
                          st.sm_last > 0 ? st.sm_last : st.sm_first)
                    : std::string("Completed without problems");
    if (saving) r.summary += fmt("; %s in a power-saving state (see details)", mmss(st.slow_seconds).c_str());
  }
  if (saving) r.notes.insert(r.notes.begin(), saving_note);
  if (st.frac_power_cap > 0.05)
    r.notes.push_back(fmt("The card sat at its power limit %s of the time. That is normal under full load.",
                          fmt_pct(st.frac_power_cap).c_str()));
  if (st.temp_rising && !run.aborted_temp)
    r.notes.push_back(fmt("The temperature was still climbing at the end (+%.1f C in the last stretch). Run --full "
                          "for a 10-minute test that reaches a steady temperature.", st.temp_rise_c));
  // Under the heavy load a GPU well below its power limit, with no heat or power
  // limit, is held back by its top boost clock: it has no use for more power.
  if (run.heavy_load && d.power_limit_w > 0 && st.power_avg > 0 && st.power_avg < 0.75 * d.power_limit_w &&
      st.frac_power_cap < 0.05 && st.frac_thermal < 0.05 && st.frac_reliability > 0.5)
    r.notes.push_back(fmt("The GPU drew %.0f W of its %.0f W limit because it was already at its top boost clock "
                          "(the reliability limit), so it had no use for more power. Games that also load the CPU "
                          "heat a laptop's shared cooler more.",
                          st.power_avg, d.power_limit_w));
  if (run.heavy_load)
    r.notes.push_back("This test loads the tensor cores, FP32 units and memory at the same time, like a demanding "
                      "game. Power-virus tests (FurMark, OCCT) can still run hotter.");
  else
    r.notes.push_back("This test used the light load (--heat-load light): FP32 arithmetic plus memory sweeps, well "
                      "below most GPUs' power limit. The default heavy load runs closer to game temperatures.");
  return r;
}

CheckResult eval_power_source(PowerSource start, PowerSource end, bool battery_seen, bool laptop) {
  CheckResult r = make("power_source", "Power source");
  fact(r, "At start", power_source_label(start));
  fact(r, "At end", power_source_label(end));
  if (battery_seen || start == PowerSource::Battery || end == PowerSource::Battery) {
    r.status = Status::Warn;
    r.summary = (start == PowerSource::Battery && end == PowerSource::Battery) ? "Ran on battery"
                                                                               : "Ran on battery for part of the checkup";
    r.notes.push_back("On battery, laptops hold the GPU to a much lower power limit, so the speed and heat results "
                      "understate this GPU. Plug in the charger and rerun.");
  } else if (start == PowerSource::AC || end == PowerSource::AC) {
    r.status = Status::Pass;
    r.summary = "Plugged in for the whole checkup";
  } else {
    r.status = Status::Skip;
    r.summary = laptop ? "Could not read the power source" : "Desktop power";
  }
  return r;
}

CheckResult eval_run_errors(const ErrorCounters& b, const ErrorCounters& a, bool have_counters,
                            const EventLogScan& during, bool have_events) {
  CheckResult r = make("run_errors", "Errors during the checkup");
  if (!have_counters && !have_events) {
    r.status = Status::Skip;
    r.summary = "Needs NVML or the Windows event log";
    return r;
  }
  bool fail = false, warn = false;
  std::vector<std::string> found;
  if (have_events) {
    fact(r, "New driver errors (nvlddmkm)", fmt("%d", during.nvlddmkm_count));
    fact(r, "New display resets (TDR)", fmt("%d", during.tdr_count));
    if (during.nvlddmkm_count + during.tdr_count > 0) {
      fail = true;
      found.push_back(fmt("%d driver error%s / reset%s logged by Windows", during.nvlddmkm_count + during.tdr_count,
                          during.nvlddmkm_count + during.tdr_count == 1 ? "" : "s",
                          during.nvlddmkm_count + during.tdr_count == 1 ? "" : "s"));
      for (size_t i = 0; i < during.recent.size() && i < 3; ++i)
        r.notes.push_back(during.recent[i].time_utc + ": " + during.recent[i].message);
    }
  }
  if (have_counters) {
    if (b.ecc_uncorr_volatile >= 0 && a.ecc_uncorr_volatile > b.ecc_uncorr_volatile) {
      fail = true;
      found.push_back(fmt("%lld new uncorrectable ECC errors", a.ecc_uncorr_volatile - b.ecc_uncorr_volatile));
    }
    if (b.ecc_corr_volatile >= 0 && a.ecc_corr_volatile > b.ecc_corr_volatile) {
      warn = true;
      found.push_back(fmt("%lld new corrected ECC errors", a.ecc_corr_volatile - b.ecc_corr_volatile));
    }
    if ((a.retired_pending == 1 && b.retired_pending != 1) || (a.remap_pending == 1 && b.remap_pending != 1)) {
      fail = true;
      found.push_back("a new page retirement / row remap");
    }
    if (b.pcie_replay >= 0 && a.pcie_replay >= 0) {
      long long delta = a.pcie_replay - b.pcie_replay;
      fact(r, "PCIe replays during the run", fmt("%lld", delta));
      if (delta >= 10) {
        warn = true;
        found.push_back(fmt("%lld PCIe link retransmissions", delta));
        r.notes.push_back("PCIe replays mean the link had to resend data. Many of them point to a signal problem: "
                          "a riser cable, dirty contacts or a damaged slot.");
      } else if (delta > 0) {
        r.notes.push_back(fmt("%lld PCIe replays during the run (a handful is harmless).", delta));
      }
    }
  }
  if (fail) {
    r.status = Status::Fail;
    r.summary = "Found " + join(found, ", ");
    r.notes.push_back("Errors that show up while the GPU is under test are the strongest sign of unstable hardware. "
                      "Remove any overclock and rerun; if they repeat, the card is not reliable.");
  } else if (warn) {
    r.status = Status::Warn;
    r.summary = "Found " + join(found, ", ");
  } else {
    r.status = Status::Pass;
    r.summary = "No new driver errors or error counters during the checkup";
  }
  return r;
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

// ------------------------------------------------------------------ runner

Report run_checkup(Backend& be, Telemetry& tel, const Options& opt, Console& con) {
  Report rep;
  auto t_start = clk::now();
  rep.started_at = local_time_human();
  rep.started_stamp = local_time_compact();
  rep.host_os = platform_os_description();
  rep.mode = opt.mode;
  bool custom = opt.soak_set || !opt.skip.empty() || opt.vram_pct != 90;
  if (custom) rep.mode += " (custom)";
  rep.backend = be.name();
  rep.simulated = be.simulated();
  rep.fault_injection = opt.inject_vram_errors > 0;
  const bool full = opt.mode == "full";

  std::string err;
  DeviceInfo d;
  if (!be.open(opt.device, d, err)) throw std::runtime_error(err);
  d.laptop = is_laptop_gpu(d.name);
  bool have_tel = tel.available() && tel.bind(d);
  if (have_tel) tel.fill_static(d);
  rep.telemetry_status = tel.status_text();
  if (!have_tel)
    rep.tool_notes.push_back("Telemetry unavailable (" + tel.status_text() +
                             "). Temperature, clock, power and error-counter checks are limited.");
  rep.dev = d;
  const int max_temp = opt.max_temp_c > 0 ? opt.max_temp_c : default_max_temp(d);
  const uint32_t seed =
      opt.seed_set ? opt.seed : (uint32_t)(std::chrono::system_clock::now().time_since_epoch().count() & 0xFFFFFFFF);

  auto skip = [&](const char* key) { return contains(opt.skip, key); };
  auto read_power = [&]() { return be.simulated() ? sim_power_source() : power_source(); };
  const PowerSource power_start = read_power();
  bool battery_seen = power_start == PowerSource::Battery;
  if (battery_seen)
    rep.tool_notes.push_back("Started on battery power. Laptop GPUs run far below full speed on battery; plug in "
                             "for representative results.");

  con.print(con.bold("gpu-checkup " GPU_CHECKUP_VERSION) + "  " + rep.mode + " checkup" +
            (rep.simulated ? "  [SIMULATED GPU]" : "") + (rep.fault_injection ? "  [FAULT INJECTION]" : ""));
  con.print(fmt("GPU %d: %s | %s | %d SMs | %s%s", d.index, d.name.c_str(), fmt_cc(d.cc_major, d.cc_minor).c_str(),
                d.sm_count, fmt_bytes(d.total_mem).c_str(),
                d.driver_version.empty() ? "" : (" | driver " + d.driver_version).c_str()));
  for (const auto& n : rep.tool_notes) con.print(con.dim("Note: " + n));
  con.print("");

  auto emit = [&](const CheckResult& r) {
    rep.checks.push_back(r);
    print_check_line(con, r);
  };

  auto run_test = [&](const char* id, const char* title, const std::function<CheckResult()>& fn) {
    if (interrupted()) {
      CheckResult r = make(id, title);
      r.status = Status::Skip;
      r.summary = "Skipped: stopped with Ctrl+C";
      emit(r);
      return;
    }
    if (!be.healthy()) {
      CheckResult r = make(id, title);
      r.status = Status::Skip;
      r.summary = "Skipped after an earlier GPU error";
      emit(r);
      return;
    }
    auto t0 = clk::now();
    CheckResult r;
    try {
      r = fn();
    } catch (const std::exception& e) {
      con.end_progress();
      r = make(id, title);
      r.status = Status::Error;
      r.summary = std::string("Could not finish: ") + e.what();
      r.notes.push_back("A GPU error during a test can mean unstable hardware or a driver reset, but it can also be "
                        "a bug in this tool. Rerun once; if it repeats, keep this report when asking for help.");
    }
    r.seconds = secs_since(t0);
    emit(r);
  };

  // ---- configuration
  emit(eval_inventory(d, rep.telemetry_status));
  emit(eval_identity(d));
  emit(eval_power_limit(d));
  ErrorCounters before;
  if (have_tel) before = tel.counters();
  emit(eval_mem_errors(before, have_tel));

  // ---- transfers and throughput
  if (!skip("pcie"))
    run_test("pcie", "PCIe link & transfer speed", [&]() {
      Sampler s(tel);
      if (have_tel) s.start(50);
      size_t bytes = d.free_mem >= (2ull << 30) ? (256ull << 20) : (64ull << 20);
      PcieResult r = be.pcie_bandwidth(bytes, 12);
      return eval_pcie(r, d, observe_link(s.stop()));
    });

  if (!skip("bandwidth"))
    run_test("bandwidth", "Memory bandwidth", [&]() {
      Sampler s(tel);
      if (have_tel) s.start(20);
      uint64_t free_now = be.free_memory();
      uint64_t bytes = std::max<uint64_t>(256ull << 20, 4ull * (uint64_t)d.l2_bytes);
      bytes = std::min<uint64_t>(bytes, 1ull << 30);
      if (free_now > 0) bytes = std::min<uint64_t>(bytes, free_now / 4);
      bytes &= ~((uint64_t)(1u << 20) - 1);
      if (bytes < (16ull << 20)) throw std::runtime_error("not enough free VRAM for the bandwidth test");
      BandwidthResult r = be.mem_bandwidth((size_t)bytes, 20);
      return eval_mem_bandwidth(r, d, median_loaded(s.stop(), &TelemetrySample::mem_mhz));
    });

  if (!skip("fp32"))
    run_test("fp32", "FP32 compute throughput", [&]() {
      // Calibrate, then warm up so boost clocks settle before anything is timed;
      // the clock is sampled only while the timed launches run.
      int iters = be.fp32_calibrate(25.0);
      be.fp32_run(iters, 24);
      Sampler s(tel);
      if (have_tel) s.start(50);
      FlopsResult r = be.fp32_run(iters, 40);
      return eval_fp32(r, d, median_loaded(s.stop(), &TelemetrySample::sm_mhz));
    });

  // ---- correctness (cold)
  if (!skip("tensor"))
    run_test("tensor", "Tensor-core correctness", [&]() {
      return eval_exact(be.tensor_exactness(seed), d, "tensor", "Tensor-core correctness", "tensor cores");
    });
  if (!skip("compute"))
    run_test("compute", "FP32 correctness (every SM)", [&]() {
      return eval_exact(be.fma_exactness(seed ^ 0x5BD1E995u), d, "compute", "FP32 correctness (every SM)",
                        "FP32 units");
    });

  // ---- heat test preparation (before the VRAM test takes most of the memory)
  bool do_soak = !skip("soak") && opt.soak_seconds > 0;
  bool stress_ready = false, stress_heavy = false;
  if (do_soak && be.healthy() && !interrupted()) {
    try {
      stress_heavy = be.stress_prepare(30.0, !opt.heat_light);
      stress_ready = true;
    } catch (const std::exception& e) {
      CheckResult r = make("soak", "Heat test");
      r.status = Status::Error;
      r.summary = std::string("Could not start: ") + e.what();
      emit(r);
    }
  }

  // ---- VRAM (cold)
  bool vram_ready = false;
  uint64_t vram_bytes = 0;
  unsigned long long cold_errors = 0;
  if (!skip("vram"))
    run_test("vram", "VRAM integrity", [&]() {
      uint64_t free_now = be.free_memory();
      uint64_t target = free_now / 100 * (uint64_t)opt.vram_pct;
      uint64_t got = be.vram_allocate(target);
      if (got == 0) throw std::runtime_error("could not allocate VRAM for the test");
      vram_ready = true;
      vram_bytes = got;
      VramRunResult v = run_vram_plan(be, build_vram_plan(full, false, seed), opt.inject_vram_errors, seed, &con,
                                      "VRAM test");
      v.bytes_tested = got;
      v.free_before = free_now;
      v.vram_pct = opt.vram_pct;
      v.simulated = rep.simulated;
      cold_errors = v.total_errors;
      if (rep.simulated)
        rep.tool_notes.push_back("The simulator tests " + fmt_bytes(got) + " of host memory in place of VRAM.");
      return eval_vram(v, d, false, 0);
    });

  // ---- heat test
  bool soak_ran = false;
  if (do_soak && stress_ready)
    run_test("soak", "Heat test", [&]() {
      SoakRun run;
      run.on_battery = battery_seen;
      run.requested_s = opt.soak_seconds;
      run.heavy_load = stress_heavy;
      run.max_temp_limit = have_tel ? max_temp : -1;
      for (const auto& c : rep.checks)
        if ((c.id == "compute" || c.id == "tensor") && c.status == Status::Fail) run.cold_compute_failed = true;
      Sampler s(tel);
      if (have_tel) s.start(500);
      auto t0 = clk::now();
      auto next_check = t0 + std::chrono::seconds(10);
      auto next_print = t0;
      double total_ms = 0;
      std::set<unsigned> bad;
      auto hot_check = [&](uint32_t k) {
        ExactResult f = be.fma_exactness(seed + 0x1000u + k);
        run.hot_checks++;
        run.hot_values += f.values_checked;
        if (f.mismatches) {
          if (run.hot_first_mismatch.empty()) run.hot_first_mismatch = f.first_mismatch;
          run.hot_mismatches += f.mismatches;
          bad.insert(f.bad_smids.begin(), f.bad_smids.end());
        }
        ExactResult t = be.tensor_exactness(seed + 0x2000u + k);
        if (t.ran) {
          run.hot_values += t.values_checked;
          if (t.mismatches) {
            if (run.hot_first_mismatch.empty()) run.hot_first_mismatch = "tensor cores: " + t.first_mismatch;
            run.hot_mismatches += t.mismatches;
            bad.insert(t.bad_smids.begin(), t.bad_smids.end());
          }
        }
      };
      while (true) {
        double el = secs_since(t0);
        if (el >= opt.soak_seconds) break;
        if (interrupted()) {
          run.interrupted = true;
          break;
        }
        total_ms += be.stress_step();
        run.steps++;
        TelemetrySample last;
        bool have_last = s.latest(last);
        if (have_last && have_tel && last.temp_c >= max_temp) {
          run.aborted_temp = true;
          break;
        }
        if (have_last && have_tel && last.hotspot_c >= kHotspotStopC) {
          run.aborted_temp = run.aborted_hotspot = true;
          break;
        }
        auto now = clk::now();
        if (now >= next_check) {
          hot_check((uint32_t)run.hot_checks);
          next_check = now + std::chrono::seconds(10);
        }
        if (now >= next_print) {
          if (read_power() == PowerSource::Battery) battery_seen = run.on_battery = true;
          std::string line = fmt("Heat test %s / %s", mmss(el).c_str(), mmss(opt.soak_seconds).c_str());
          if (have_last) {
            if (last.temp_c >= 0) line += fmt(" | %d C", last.temp_c);
            if (last.hotspot_c >= 0) line += fmt(" (hot spot %d C)", last.hotspot_c);
            if (last.mem_junction_c >= 0) line += fmt(" | memory %d C", last.mem_junction_c);
            if (last.sm_mhz >= 0) line += fmt(" | %d MHz", last.sm_mhz);
            if (last.power_w >= 0) line += fmt(" | %.0f W", last.power_w);
            if (last.fan_pct >= 0) line += fmt(" | fan %d%%", last.fan_pct);
          }
          con.progress(line);
          next_print = now + std::chrono::seconds(1);
        }
      }
      if (!run.interrupted && be.healthy()) hot_check((uint32_t)run.hot_checks);  // once more, at peak heat
      run.ran_s = secs_since(t0);
      run.avg_step_ms = run.steps ? total_ms / run.steps : 0.0;
      run.hot_bad_smids.assign(bad.begin(), bad.end());
      con.end_progress();
      rep.soak = s.stop();
      soak_ran = run.ran_s >= 15.0;
      return eval_soak(summarize_soak(rep.soak), run, d, have_tel);
    });

  // ---- VRAM (hot), straight after the heat test
  if (vram_ready && soak_ran)
    run_test("vram_hot", "VRAM integrity (hot)", [&]() {
      VramRunResult v = run_vram_plan(be, build_vram_plan(full, true, seed ^ 0x9E3779B9u), 0, seed, &con,
                                      "Hot VRAM test");
      v.bytes_tested = vram_bytes;
      v.simulated = rep.simulated;
      return eval_vram(v, d, true, cold_errors);
    });

  try {
    be.vram_release();
  } catch (...) {
  }
  try {
    be.stress_release();
  } catch (...) {
  }

  // ---- power source (laptops): battery power makes speed and heat results meaningless
  {
    PowerSource power_end = read_power();
    if (power_end == PowerSource::Battery) battery_seen = true;
    bool relevant = battery_seen || power_start == PowerSource::AC || power_end == PowerSource::AC;
    if (relevant) emit(eval_power_source(power_start, power_end, battery_seen, d.laptop));
  }

  // ---- driver error history. Scanned after the GPU tests, so querying 30 days of the
  // event log cannot get in the way of the speed measurements. The window ends where
  // the "during the checkup" scan below starts, so no event is counted twice.
  // Both scans split at 5 s before the checkup started, worked out when each one runs.
  auto since_start_ms = [&]() { return (long long)(secs_since(t_start) * 1000.0) + 5000; };
  if (!skip("events")) {
    if (rep.simulated) {
      CheckResult r = make("event_history", "Driver error history");
      r.status = Status::Skip;
      r.summary = "Not scanned in simulation mode";
      emit(r);
    } else {
      emit(eval_event_history(scan_driver_events(30LL * 24 * 3600 * 1000, since_start_ms())));
    }
  }

  // ---- errors that appeared while we ran
  {
    ErrorCounters after;
    if (have_tel) after = tel.counters();
    EventLogScan during;
    bool have_events = false;
    if (!rep.simulated && !skip("events")) {
      during = scan_driver_events(since_start_ms());
      have_events = during.supported && during.ok;
    }
    emit(eval_run_errors(before, after, have_tel, during, have_events));
  }

  rep.interrupted = interrupted();
  rep.verdict = combine_verdict(rep.checks, rep.verdict_text, rep.simulated, rep.fault_injection, rep.interrupted);
  rep.duration_s = secs_since(t_start);
  return rep;
}

}  // namespace gc
