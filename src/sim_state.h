// Shared state between the simulated backend and the simulated telemetry, so
// the fake temperatures and clocks react to the fake load.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>

#include "common.h"

namespace gc {

struct SimFaults {
  bool compute = false;  // corrupt one FMA result on one "SM"
  bool tensor = false;   // corrupt one tensor-core result
  bool thermal = false;  // run hot and throttle during the heat test
  bool pcie = false;     // train the link at Gen3 x8
  bool power = false;    // power limit lowered below default
  bool battery = false;  // the "laptop" runs on battery
  bool laptop = false;   // present the simulated GPU as a laptop GPU
  bool powersave = false;  // first ~20 s of the heat test stuck in a power-saving state
  bool fake = false;       // the card claims to be a model it is not (rebadged / flashed VBIOS)
  bool hotspot = false;    // the cooler sits badly on the die: hot spot far above the GPU temperature
};

// How this simulated run differs from the last one. A real card never measures
// exactly the same twice: room temperature, boost clocks and memory and PCIe
// speeds all move a little. Drawn once per run from the run's seed.
struct SimVariation {
  double ambient_c = 0;  // idle temperature offset (room temperature)
  double cooler_c = 0;   // load temperature offset (room temperature, fan curve, dust)
  double mem_bw = 1;     // memory bandwidth factor
  double h2d = 1, d2h = 1;  // PCIe transfer factors
  double clock_mhz = 0;  // boost clock offset
  double fp32_eff = 0.95;  // FP32 per-clock efficiency
};

struct SimState {
  std::atomic<int> load{0};  // 0 idle, 1 heavy compute, 2 memory / PCIe traffic
  std::mutex mu;
  bool started = false;
  std::chrono::steady_clock::time_point last;
  double temp = 37.0;
  uint32_t rng = 0x2545F491u;  // telemetry noise; reseeded by sim_set_seed
  SimVariation var;
  SimFaults faults;
  bool stress_started = false;
  bool light_load = false;  // --heat-load light: the 0.2.0 FMA load, well below the power limit
  std::chrono::steady_clock::time_point stress_start;
};

SimState& sim_state();
// Seeds this run's variation and noise. Called once at start-up: with --seed for a
// repeatable run, otherwise from the clock, so two runs differ like real ones do.
void sim_set_seed(uint32_t seed);
// Uniform noise in [-1, 1] from a xorshift state.
double sim_noise(uint32_t& state);
PowerSource sim_power_source();
// Parses "compute,thermal,pcie,power,tensor,..."; returns false on an unknown name.
bool sim_set_faults(const std::string& list, std::string& err);

class SimLoad {  // RAII: mark the simulated GPU as busy for a scope
 public:
  explicit SimLoad(int level) : prev_(sim_state().load.exchange(level)) {}
  ~SimLoad() { sim_state().load.store(prev_); }
  SimLoad(const SimLoad&) = delete;
  SimLoad& operator=(const SimLoad&) = delete;

 private:
  int prev_;
};

}  // namespace gc
