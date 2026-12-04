// Simulated GPU backend (--simulate).
//
// Runs the same per-element test logic as the CUDA kernels (kernels_common.h)
// on host memory, so VRAM pattern checks, fault injection and the exactness
// tests are exercised for real. Performance figures and telemetry are
// synthetic and every report produced this way is labelled SIMULATED.
#include <chrono>
#include <cmath>
#include <cstring>
#include <set>
#include <stdexcept>
#include <thread>
#include <vector>

#include "backend.h"
#include "sim_state.h"

namespace gc {

double sim_noise(uint32_t& x) {
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  return ((double)(x % 20001u) / 10000.0) - 1.0;
}

void sim_set_seed(uint32_t seed) {
  SimState& st = sim_state();
  std::lock_guard<std::mutex> lk(st.mu);
  uint32_t x = seed * 2654435761u + 0x9E3779B9u;
  if (x == 0) x = 0x2545F491u;
  for (int i = 0; i < 8; ++i) sim_noise(x);  // let nearby seeds diverge
  SimVariation& v = st.var;
  v.ambient_c = 3.0 * sim_noise(x);
  v.cooler_c = 2.0 * sim_noise(x);
  v.mem_bw = 1.0 + 0.008 * sim_noise(x);
  v.h2d = 1.0 + 0.025 * sim_noise(x);
  v.d2h = 1.0 + 0.025 * sim_noise(x);
  v.clock_mhz = 15.0 * sim_noise(x);
  v.fp32_eff = 0.95 + 0.004 * sim_noise(x);
  st.temp = 37.0 + v.ambient_c;
  st.rng = x;
}

SimState& sim_state() {
  static SimState s;
  return s;
}

PowerSource sim_power_source() {
  const SimFaults& f = sim_state().faults;
  if (f.battery) return PowerSource::Battery;
  return f.laptop ? PowerSource::AC : PowerSource::Desktop;
}

bool sim_set_faults(const std::string& list, std::string& err) {
  SimFaults f;
  size_t start = 0;
  while (start <= list.size()) {
    size_t end = list.find(',', start);
    if (end == std::string::npos) end = list.size();
    std::string item = lower(list.substr(start, end - start));
    if (item == "compute") f.compute = true;
    else if (item == "tensor") f.tensor = true;
    else if (item == "thermal") f.thermal = true;
    else if (item == "pcie") f.pcie = true;
    else if (item == "power") f.power = true;
    else if (item == "battery") f.battery = true;
    else if (item == "laptop") f.laptop = true;
    else if (item == "powersave") f.powersave = true;
    else if (item == "fake") f.fake = true;
    else if (item == "hotspot") f.hotspot = true;
    else if (!item.empty()) {
      err = "unknown simulated fault '" + item +
            "' (use compute,tensor,thermal,pcie,power,battery,laptop,powersave,fake)";
      return false;
    }
    start = end + 1;
  }
  sim_state().faults = f;
  return true;
}

namespace {

constexpr uint64_t kSimVramCap = 128ull << 20;  // host memory used for the simulated VRAM test
constexpr uint64_t kSimChunk = 32ull << 20;

void sleep_ms(double ms) {
  if (ms > 0) std::this_thread::sleep_for(std::chrono::microseconds((long long)(ms * 1000.0)));
}

class SimBackend : public Backend {
 public:
  std::string name() const override { return "Simulated"; }
  bool simulated() const override { return true; }
  int device_count(std::string&) override { return 1; }
  std::string device_name(int) override {
    // The names match the model table (the word "Simulated" is ignored there), so the
    // identity check passes unless the "fake" fault makes the card claim to be a bigger one.
    const SimFaults& f = sim_state().faults;
    if (f.fake) return f.laptop ? "Simulated GeForce RTX 3080 Ti Laptop GPU" : "Simulated GeForce RTX 3080 Ti";
    return f.laptop ? "Simulated Laptop GPU" : "Simulated GeForce RTX 3060";
  }

  bool open(int index, DeviceInfo& d, std::string& err) override {
    if (index != 0) {
      err = "the simulator has a single device (index 0)";
      return false;
    }
    d.index = 0;
    d.name = device_name(0);
    d.cc_major = 8;
    d.cc_minor = 6;
    d.sm_count = 28;
    d.total_mem = 12ull << 30;
    d.free_mem = free_memory();
    d.bus_width_bits = 192;
    d.l2_bytes = 3 << 20;
    d.pci_bus_id = "0000:01:00.0";
    d.uuid = "GPU-00000000-0000-0000-0000-000000000000";
    d.cuda_driver_version = 13000;
    d.cuda_runtime_version = 13000;
    return true;
  }

  bool healthy() const override { return true; }
  uint64_t free_memory() override { return (uint64_t)(11.2 * (double)(1ull << 30)); }

  PcieResult pcie_bandwidth(size_t bytes, int reps) override {
    SimLoad load(2);
    sleep_ms(400);
    PcieResult r;
    bool slow = sim_state().faults.pcie;
    const SimVariation& v = sim_state().var;
    r.h2d_gbps = (slow ? 6.4 : 24.6) * v.h2d;
    r.d2h_gbps = (slow ? 6.6 : 25.9) * v.d2h;
    r.bytes = bytes;
    r.reps = reps;
    r.trials = 5;
    r.warmup_s = 1.0;
    // The best run is the headline; the others land a few percent below it.
    for (int t = 0; t < r.trials; ++t) {
      r.h2d_runs.push_back(r.h2d_gbps * (t == 2 ? 1.0 : 0.95 + 0.01 * t));
      r.d2h_runs.push_back(r.d2h_gbps * (t == 3 ? 1.0 : 0.95 + 0.01 * t));
    }
    return r;
  }

  BandwidthResult mem_bandwidth(size_t bytes, int reps) override {
    SimLoad load(2);
    sleep_ms(400);
    BandwidthResult r;
    r.copy_gbps = 321.5 * sim_state().var.mem_bw;
    r.bytes = bytes;
    r.reps = reps;
    return r;
  }

  int fp32_calibrate(double target_ms) override {
    fp32_ms_ = target_ms;
    return 1000;
  }

  FlopsResult fp32_run(int iters, int launches) override {
    SimLoad load(1);
    double ms = fp32_ms_ * launches;
    sleep_ms(ms);
    FlopsResult r;
    r.launches = launches;
    r.ms_per_launch = fp32_ms_;
    r.seconds = ms / 1000.0;
    (void)iters;
    // ~95% of peak for 28 SMs * 128 lanes * 2 FLOP at the simulated boost clock
    const SimVariation& v = sim_state().var;
    r.tflops = 28.0 * 128.0 * 2.0 * (1905.0 + v.clock_mhz) * 1e6 * v.fp32_eff / 1e12;
    return r;
  }

  ExactResult fma_exactness(uint32_t seed) override {
    SimLoad load(1);
    ExactResult r;
    r.ran = true;
    const int blocks = 28;  // one block per simulated SM
    std::vector<long long> expected((size_t)kFmaThreads * kFmaChains);
    for (int t = 0; t < kFmaThreads; ++t)
      for (int c = 0; c < kFmaChains; ++c)
        expected[(size_t)t * kFmaChains + c] = fma_expected_value(seed, (uint32_t)t, kFmaIters, c);
    std::set<unsigned> seen, bad_sms;
    float acc[kFmaChains];
    for (int b = 0; b < blocks; ++b) {
      unsigned smid = (unsigned)b;
      seen.insert(smid);
      bool block_bad = false;
      for (int t = 0; t < kFmaThreads; ++t) {
        fma_exact_thread(seed, (uint32_t)t, kFmaIters, acc);
        if (sim_state().faults.compute && b == 17 && t == 42) acc[1] += 2.0f;  // simulated fault
        for (int c = 0; c < kFmaChains; ++c) {
          r.values_checked++;
          long long e = expected[(size_t)t * kFmaChains + c];
          if ((double)acc[c] != (double)e) {
            if (r.mismatches == 0)
              r.first_mismatch = fmt("block %d (SM %u), thread %d, chain %d: expected %lld, got %.1f",
                                     b, smid, t, c, e, (double)acc[c]);
            r.mismatches++;
            block_bad = true;
          }
        }
      }
      if (block_bad) {
        r.bad_units++;
        bad_sms.insert(smid);
      }
    }
    r.units = blocks;
    r.sms_seen = (int)seen.size();
    r.bad_smids.assign(bad_sms.begin(), bad_sms.end());
    return r;
  }

  ExactResult tensor_exactness(uint32_t seed) override {
    SimLoad load(1);
    ExactResult r;
    r.ran = true;
    const int warps = 28;
    std::vector<float> c(16 * 16);
    std::vector<long long> expected(16 * 16);
    for (int m = 0; m < 16; ++m)
      for (int n = 0; n < 16; ++n) expected[(size_t)m * 16 + n] = tc_expected_value(seed, m, n);
    std::set<unsigned> seen, bad_sms;
    for (int w = 0; w < warps; ++w) {
      // Emulate the WMMA computation in FP32 (exact for these small integers).
      for (int m = 0; m < 16; ++m)
        for (int n = 0; n < 16; ++n) {
          float acc = 0.0f;
          for (int rep = 0; rep < kTcReps; ++rep)
            for (int k = 0; k < kTcK; ++k)
              acc += (float)tc_a_value(seed, (uint32_t)m, (uint32_t)k) *
                     (float)tc_b_value(seed, (uint32_t)k, (uint32_t)n);
          c[(size_t)m * 16 + n] = acc;
        }
      if (sim_state().faults.tensor && w == 9) c[37] += 1.0f;
      unsigned smid = (unsigned)w;
      seen.insert(smid);
      bool bad = false;
      for (int i = 0; i < 256; ++i) {
        r.values_checked++;
        if ((double)c[(size_t)i] != (double)expected[(size_t)i]) {
          if (r.mismatches == 0)
            r.first_mismatch = fmt("warp %d (SM %u), element (%d,%d): expected %lld, got %.1f", w,
                                   smid, i / 16, i % 16, expected[(size_t)i], (double)c[(size_t)i]);
          r.mismatches++;
          bad = true;
        }
      }
      if (bad) {
        r.bad_units++;
        bad_sms.insert(smid);
      }
    }
    r.units = warps;
    r.sms_seen = (int)seen.size();
    r.bad_smids.assign(bad_sms.begin(), bad_sms.end());
    return r;
  }

  uint64_t vram_allocate(uint64_t target) override {
    vram_release();
    uint64_t want = target < kSimVramCap ? target : kSimVramCap;
    uint64_t got = 0;
    while (got + 4096 <= want) {
      uint64_t sz = want - got < kSimChunk ? want - got : kSimChunk;
      sz &= ~(uint64_t)4095;
      if (sz == 0) break;
      chunks_.emplace_back((size_t)(sz / 4));
      got += sz;
    }
    return got;
  }

  void vram_fill(const PatternParams& p, bool invert) override {
    SimLoad load(2);
    uint64_t base = 0;
    for (auto& ch : chunks_) {
      uint32_t* ptr = ch.data();
      uint64_t n = ch.size();
      for (uint64_t i = 0; i < n; ++i) vram_fill_word(ptr, i, base, p, invert);
      base += n;
    }
  }

  unsigned long long vram_verify(const PatternParams& p, bool invert, bool write_complement,
                                 VramErrorState& accum) override {
    SimLoad load(2);
    VramErrorState st;
    std::memset(&st, 0, sizeof(st));
    uint64_t base = 0;
    for (auto& ch : chunks_) {
      uint32_t* ptr = ch.data();
      uint64_t n = ch.size();
      for (uint64_t i = 0; i < n; ++i) vram_verify_word(ptr, i, base, p, invert, write_complement, &st);
      base += n;
    }
    merge_vram_errors(accum, st);
    return st.count;
  }

  int vram_inject_errors(int count, uint32_t seed) override {
    uint64_t total = 0;
    for (auto& ch : chunks_) total += ch.size();
    if (total == 0 || count <= 0) return 0;
    std::set<uint64_t> picked;
    uint64_t x = seed ? seed : 1;
    int guard = 0;
    while ((int)picked.size() < count && (uint64_t)picked.size() < total && guard++ < count * 100) {
      x = x * 6364136223846793005ull + 1442695040888963407ull;
      picked.insert((x >> 11) % total);
    }
    for (uint64_t g : picked) {
      uint64_t off = g;
      for (auto& ch : chunks_) {
        if (off < ch.size()) {
          ch[(size_t)off] ^= 1u << (unsigned)(mix32(g, seed) & 31u);
          break;
        }
        off -= ch.size();
      }
    }
    return (int)picked.size();
  }

  void vram_release() override { chunks_.clear(); }

  bool stress_prepare(double target_ms, bool heavy) override {
    step_ms_ = target_ms;
    std::lock_guard<std::mutex> lk(sim_state().mu);
    sim_state().light_load = !heavy;
    return heavy;
  }
  double stress_step() override {
    SimState& st = sim_state();
    if (!st.stress_started) {
      std::lock_guard<std::mutex> lk(st.mu);
      st.stress_started = true;
      st.stress_start = std::chrono::steady_clock::now();
    }
    SimLoad load(1);
    sleep_ms(step_ms_);
    return step_ms_;
  }
  void stress_release() override {}

 private:
  std::vector<std::vector<uint32_t>> chunks_;
  double step_ms_ = 30.0;
  double fp32_ms_ = 25.0;
};

}  // namespace

std::unique_ptr<Backend> make_sim_backend() { return std::unique_ptr<Backend>(new SimBackend()); }

#ifndef GPUCHECK_HAVE_CUDA
std::unique_ptr<Backend> make_cuda_backend() { return nullptr; }
#endif

}  // namespace gc
