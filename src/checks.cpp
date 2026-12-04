// The test runner: runs each test in order and builds the report. The checks
// themselves are judged in checks_*.cpp.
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
