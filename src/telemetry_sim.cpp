// Simulated telemetry: a first-order thermal model driven by the simulated load.
#include <algorithm>
#include <cmath>

#include "sim_state.h"
#include "telemetry.h"

namespace gc {
namespace {

double noise(SimState& st) { return sim_noise(st.rng); }  // in [-1, 1]; seeded per run

class SimTelemetry : public Telemetry {
 public:
  bool available() const override { return true; }
  std::string status_text() const override { return "simulated telemetry"; }
  bool bind(const DeviceInfo&) override { return true; }

  void fill_static(DeviceInfo& d) override {
    const SimFaults& f = sim_state().faults;
    d.nvml = true;
    d.driver_version = "581.80 (simulated)";
    d.vbios = "94.06.2F.00.9A";
    d.max_sm_mhz = 2100;
    d.max_mem_mhz = 7501;
    d.pcie_max_gen = 4;
    d.pcie_max_width = 16;
    d.pcie_gpu_max_gen = 4;
    d.power_default_w = f.laptop ? 60.0 : 170.0;  // laptops: driver default below the OEM limit
    d.power_limit_w = f.power ? 125.0 : (f.laptop ? 115.0 : 170.0);
    d.power_min_w = f.laptop ? 5.0 : 100.0;
    d.power_max_w = f.laptop ? 115.0 : 212.0;
    d.temp_slowdown_c = 95;
    d.temp_shutdown_c = 98;
    d.temp_gpu_max_c = 93;
    d.driver_model = 0;
    d.display_active = 1;
    d.num_fans = f.laptop ? 0 : 2;
    d.hotspot_sensor = true;  // an RTX 3060 reports its hot spot; its GDDR6 has no junction sensor
  }

  TelemetrySample sample() override {
    SimState& st = sim_state();
    std::lock_guard<std::mutex> lk(st.mu);
    auto now = std::chrono::steady_clock::now();
    if (!st.started) {
      st.started = true;
      st.last = now;
    }
    double dt = std::chrono::duration<double>(now - st.last).count();
    st.last = now;
    const SimFaults& f = st.faults;
    int load = st.load.load();

    bool saving = f.powersave && st.stress_started &&
                  std::chrono::duration<double>(now - st.stress_start).count() < 20.0;
    const SimVariation& v = st.var;
    // The light heat-test load draws about 55% of the power limit, so it runs cooler.
    const double light_drop = st.light_load ? 9.0 : 0.0;
    double target = load == 1 ? (saving ? 50.0 : (f.thermal ? 93.0 - light_drop : 73.5 + v.cooler_c - light_drop))
                              : (load == 2 ? 52.0 + v.ambient_c : 37.0 + v.ambient_c);
    double tau = load ? 34.0 : 22.0;
    st.temp += (target - st.temp) * (1.0 - std::exp(-dt / tau));

    TelemetrySample s;
    s.temp_c = (int)std::lround(st.temp + 0.4 * noise(st));
    s.fan_pct = (int)std::lround(std::min(100.0, 30.0 + std::max(0.0, st.temp - 45.0) * 1.5));
    s.pcie_width = (f.pcie || f.laptop) ? 8 : 16;  // laptops wire 8 lanes to a 16-lane chip
    if (load == 1 && saving) {  // busy, but held in a power-saving state with no limit reported
      s.sm_mhz = 1000;
      s.mem_mhz = 9001;
      s.power_w = 16.0 + 0.2 * noise(st);
      s.reasons = 0;
      s.util_pct = 100;
      s.pcie_gen = 3;
    } else if (load == 1) {
      double limit = f.power ? 125.0 : (f.laptop ? 115.0 : 170.0);
      double heat_drop = std::max(0.0, st.temp - 60.0) * 2.5;
      double throttle = (f.thermal && st.temp > 84.0) ? (st.temp - 84.0) * 45.0 : 0.0;
      s.sm_mhz = (int)std::lround(1905.0 + v.clock_mhz - heat_drop - throttle + 12.0 * noise(st));
      s.mem_mhz = 7301;
      s.power_w = st.light_load ? 0.55 * limit + 1.5 * noise(st) : limit - 3.5 + 3.0 * noise(st);
      if (throttle > 0) s.power_w *= std::max(0.5, s.sm_mhz / (1905.0 + v.clock_mhz));  // lower clocks, less power
      s.reasons = 0;
      if (s.power_w > limit - 3.0) s.reasons |= reason::SwPowerCap;
      if (throttle > 0) s.reasons |= reason::SwThermal;
      if (f.thermal && st.temp > 90.0) s.reasons |= reason::HwThermal;
      s.util_pct = 100;
      s.pcie_gen = f.pcie ? 3 : 4;
    } else if (load == 2) {
      s.sm_mhz = (int)std::lround(1650.0 + 20.0 * noise(st));
      s.mem_mhz = 7301;
      s.power_w = 96.0 + 4.0 * noise(st);
      s.reasons = 0;
      s.util_pct = 92;
      s.pcie_gen = f.pcie ? 3 : 4;
    } else {
      s.sm_mhz = 210;
      s.mem_mhz = 405;
      s.power_w = 15.5 + noise(st);
      s.reasons = reason::GpuIdle;
      s.util_pct = 0;
      s.pcie_gen = 1;  // links downshift at idle
    }
    // The hot spot sits above the edge sensor by an amount that grows with power.
    // A cooler that does not press evenly on the die (dried paste, a bad mount)
    // roughly doubles that gap.
    if (s.power_w >= 0) {
      double gap = f.hotspot ? 6.0 + 0.17 * s.power_w : 3.0 + 0.075 * s.power_w;
      s.hotspot_c = (int)std::lround(st.temp + gap + 0.5 * noise(st));
    }
    return s;
  }

  ErrorCounters counters() override {
    ErrorCounters c;  // GeForce-like: no ECC reporting
    c.pcie_replay = 0;
    return c;
  }
};

}  // namespace

std::unique_ptr<Telemetry> make_sim_telemetry() { return std::unique_ptr<Telemetry>(new SimTelemetry()); }

}  // namespace gc
