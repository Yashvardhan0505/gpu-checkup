// Checks about the card and the PC: details, identity, power limit, error counters,
// driver history, power source and errors during the run.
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

}  // namespace gc
