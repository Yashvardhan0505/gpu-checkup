// Heat test: summarizing the telemetry and judging the result.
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

}  // namespace gc
