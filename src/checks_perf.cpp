// Speed and correctness checks: PCIe, memory bandwidth, FP32 throughput, exact results.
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

}  // namespace gc
