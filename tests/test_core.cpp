// Unit tests for everything that does not need a GPU: the shared kernel logic
// (run on the CPU), VRAM fault detection through the simulator, the PASS/WARN/
// FAIL thresholds, event-log parsing, escaping and option parsing.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "backend.h"
#include "checks.h"
#include "compare.h"
#include "gpu_db.h"
#include "json.h"
#include "eventlog.h"
#include "kernels_common.h"
#include "nvapi_thermal.h"
#include "options.h"
#include "report.h"
#include "sim_state.h"

using namespace gc;

static int g_fail = 0, g_pass = 0;
#define EXPECT(cond)                                                    \
  do {                                                                  \
    if (cond) {                                                         \
      ++g_pass;                                                         \
    } else {                                                            \
      ++g_fail;                                                         \
      std::printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
    }                                                                   \
  } while (0)
#define EXPECT_EQ(a, b) EXPECT((a) == (b))

static int popcount32(uint32_t x) {
  int n = 0;
  while (x) {
    x &= x - 1;
    ++n;
  }
  return n;
}

static void test_patterns() {
  PatternParams w1{PatWalkingOnes, 0, 0}, w0{PatWalkingZeros, 5, 0}, cb{PatCheckerboard, 0x55555555u, 0};
  for (uint64_t g = 0; g < 200; ++g) {
    EXPECT_EQ(popcount32(pattern_value(w1, g)), 1);
    EXPECT_EQ(popcount32(pattern_value(w0, g)), 31);
    EXPECT_EQ(pattern_value(cb, g), (g & 1) ? 0xAAAAAAAAu : 0x55555555u);
  }
  // Walking ones covers every bit position across 32 consecutive words.
  uint32_t all = 0;
  for (uint64_t g = 0; g < 32; ++g) all |= pattern_value(w1, g);
  EXPECT_EQ(all, 0xFFFFFFFFu);
  // Address pattern: unique per word below 2^32 words, and differs across the 16 GB boundary.
  PatternParams ad{PatAddress, 0, 0x1234u};
  EXPECT(pattern_value(ad, 7) != pattern_value(ad, 8));
  EXPECT(pattern_value(ad, 5) != pattern_value(ad, 5 + (1ull << 32)));
  // Random data: seed matters, bits are balanced.
  PatternParams r1{PatRandom, 0, 1}, r2{PatRandom, 0, 2};
  int same = 0;
  long long ones = 0;
  for (uint64_t g = 0; g < 4096; ++g) {
    same += pattern_value(r1, g) == pattern_value(r2, g);
    ones += popcount32(pattern_value(r1, g));
  }
  EXPECT(same < 5);
  double frac = (double)ones / (4096.0 * 32.0);
  EXPECT(frac > 0.48 && frac < 0.52);
}

static void test_verify_word_logic() {
  std::vector<uint32_t> mem(1024);
  VramErrorState st;
  std::memset(&st, 0, sizeof(st));
  PatternParams ad{PatAddress, 0, 99};
  for (uint64_t i = 0; i < mem.size(); ++i) vram_fill_word(mem.data(), i, 1000, ad, false);
  mem[17] ^= 1u << 9;   // a flipped bit
  mem[300] = mem[299];  // an aliased address
  for (uint64_t i = 0; i < mem.size(); ++i) vram_verify_word(mem.data(), i, 1000, ad, false, false, &st);
  EXPECT_EQ(st.count, 2ull);
  EXPECT_EQ(st.logged, 2u);
  EXPECT_EQ(st.log[0].word_index, 1017ull);
  EXPECT_EQ(st.bit_counts[9], 1u);
  // Moving inversion on clean memory: verify P + write ~P, then verify ~P.
  std::memset(&st, 0, sizeof(st));
  PatternParams rnd{PatRandom, 0, 7};
  for (uint64_t i = 0; i < mem.size(); ++i) vram_fill_word(mem.data(), i, 0, rnd, false);
  for (uint64_t i = 0; i < mem.size(); ++i) vram_verify_word(mem.data(), i, 0, rnd, false, true, &st);
  for (uint64_t i = 0; i < mem.size(); ++i) vram_verify_word(mem.data(), i, 0, rnd, true, false, &st);
  EXPECT_EQ(st.count, 0ull);
  // The log caps at kVramErrLogCap while the count keeps going.
  std::memset(&st, 0, sizeof(st));
  for (int i = 0; i < 100; ++i) record_vram_error(&st, (unsigned long long)i, 0u, 3u);
  EXPECT_EQ(st.count, 100ull);
  EXPECT_EQ(st.logged, 100u);
  EXPECT_EQ(st.bit_counts[0], 100u);
  EXPECT_EQ(st.bit_counts[1], 100u);
  VramErrorState acc;
  std::memset(&acc, 0, sizeof(acc));
  merge_vram_errors(acc, st);
  EXPECT_EQ(acc.count, 100ull);
  EXPECT_EQ(acc.logged, 100u);
  EXPECT_EQ(acc.log[63].word_index, 63ull);
}

static void test_fma_exactness_math() {
  uint32_t seeds[] = {0u, 1u, 0xDEADBEEFu, 0xFFFFFFFFu};
  for (uint32_t seed : seeds) {
    float acc[kFmaChains];
    for (uint32_t t = 0; t < (uint32_t)kFmaThreads; t += 17) {
      fma_exact_thread(seed, t, kFmaIters, acc);
      for (int c = 0; c < kFmaChains; ++c) {
        long long e = fma_expected_value(seed, t, kFmaIters, c);
        EXPECT((double)acc[c] == (double)e);
        EXPECT(std::llabs(e) < (1ll << 24));
      }
    }
  }
  for (int i = 0; i < 1000; ++i) {
    int a = fma_in_a(123u, (uint32_t)i, (uint32_t)i * 3u, 1);
    int b = fma_in_b(123u, (uint32_t)i, (uint32_t)i * 3u, 1);
    EXPECT(a >= -8 && a <= 8);
    EXPECT(b >= -7 && b <= 7);
  }
}

static void test_tensor_math() {
  uint32_t seed = 77;
  for (int m = 0; m < 16; m += 5)
    for (int n = 0; n < 16; n += 3) {
      float acc = 0.0f;
      for (int r = 0; r < kTcReps; ++r)
        for (int k = 0; k < kTcK; ++k)
          acc += (float)tc_a_value(seed, (uint32_t)m, (uint32_t)k) * (float)tc_b_value(seed, (uint32_t)k, (uint32_t)n);
      long long e = tc_expected_value(seed, m, n);
      EXPECT((double)acc == (double)e);
      EXPECT(std::llabs(e) <= 4ll * kTcK * kTcReps);
    }
  for (int i = 0; i < 2000; ++i) {
    int v = tc_a_value(9u, (uint32_t)(i % 16), (uint32_t)i);
    EXPECT(v >= -2 && v <= 2);
  }
}

static void test_sim_vram_fault_injection() {
  auto be = make_sim_backend();
  DeviceInfo d;
  std::string err;
  EXPECT(be->open(0, d, err));
  uint64_t got = be->vram_allocate(8ull << 20);
  EXPECT_EQ(got, 8ull << 20);
  auto plan = build_vram_plan(false, false, 1234);
  EXPECT_EQ((int)plan.size(), 13);
  VramRunResult clean = run_vram_plan(*be, plan, 0, 1234, nullptr, "t");
  EXPECT_EQ(clean.total_errors, 0ull);
  EXPECT_EQ(clean.steps, 13);
  EXPECT_EQ(clean.passes, 1 * 2 + 8 * 2 + 4 * 3);
  VramRunResult inj = run_vram_plan(*be, plan, 37, 1234, nullptr, "t");
  EXPECT_EQ(inj.injected, 37);
  EXPECT_EQ(inj.total_errors, 37ull);
  unsigned long long bits = 0;
  for (int b = 0; b < 32; ++b) bits += inj.bit_counts[b];
  EXPECT_EQ(bits, 37ull);
  EXPECT_EQ(inj.first_errors.size(), (size_t)16);
  for (const auto& e : inj.first_errors) EXPECT_EQ(popcount32(e.second.expected ^ e.second.actual), 1);
  EXPECT_EQ(inj.families[0].family, std::string("Address in address"));
  EXPECT_EQ(inj.families[0].errors, 37ull);
  inj.bytes_tested = got;
  CheckResult r = eval_vram(inj, d, false, 0);
  EXPECT(r.status == Status::Fail);
  EXPECT(r.summary.find("planted") != std::string::npos);
  be->vram_release();

  // Coverage accounting with the real RTX 5050 Laptop numbers: 7.9 GB visible, 6.65 GB free when the
  // test allocated (after the heat-test buffers), 90% of that tested.
  DeviceInfo lap;
  lap.total_mem = 8518369280ull;
  VramRunResult cov;
  cov.free_before = 7413432320ull - (256ull << 20);
  cov.bytes_tested = cov.free_before / 100 * 90;
  cov.vram_pct = 90;
  cov.steps = 13;
  CheckResult c = eval_vram(cov, lap, false, 0);
  EXPECT(c.status == Status::Pass);
  std::string in_use, kept;
  for (const auto& f : c.facts) {
    if (f.label == "Already in use") in_use = f.value;
    if (f.label == "Kept free") kept = f.value;
  }
  EXPECT_EQ(in_use, std::string("1.3 GB (Windows, other programs and this tool)"));
  EXPECT_EQ(kept, std::string("681 MB safety margin (--vram-pct 90)"));
  EXPECT(!c.notes.empty() && c.notes[0].find("75% of the VRAM was tested") == 0);
  EXPECT(eval_vram(cov, lap, true, 0).notes.empty());  // the hot rerun does not repeat it
  VramRunResult cov_inj = cov;                          // nor does a fault-injection run
  cov_inj.injected = 3;
  cov_inj.total_errors = 3;
  for (const auto& n : eval_vram(cov_inj, lap, false, 0).notes) EXPECT(n.find("was tested") == std::string::npos);
  VramRunResult unknown_free = cov;  // simulator or older callers: no breakdown, no crash
  unknown_free.free_before = 0;
  for (const auto& f : eval_vram(unknown_free, lap, false, 0).facts) EXPECT(f.label != "Already in use");
  auto full = build_vram_plan(true, false, 1);
  EXPECT_EQ((int)full.size(), 3 * (1 + 32 + 32 + 1 + 1 + 4));
  EXPECT_EQ((int)build_vram_plan(false, true, 1).size(), 4);
}

static void test_sim_compute_faults() {
  auto be = make_sim_backend();
  DeviceInfo d;
  std::string err;
  be->open(0, d, err);
  ExactResult ok = be->fma_exactness(42);
  EXPECT(ok.ran);
  EXPECT_EQ(ok.mismatches, 0ll);
  EXPECT_EQ(ok.sms_seen, 28);
  EXPECT(sim_set_faults("compute,tensor", err));
  ExactResult bad = be->fma_exactness(42);
  EXPECT_EQ(bad.mismatches, 1ll);
  EXPECT_EQ(bad.bad_smids.size(), (size_t)1);
  EXPECT_EQ(bad.bad_smids[0], 17u);
  ExactResult tbad = be->tensor_exactness(42);
  EXPECT_EQ(tbad.mismatches, 1ll);
  CheckResult r = eval_exact(bad, d, "compute", "x", "FP32 units");
  EXPECT(r.status == Status::Fail);
  EXPECT(!sim_set_faults("bogus", err));
  EXPECT(sim_set_faults("", err));  // reset
  EXPECT_EQ(be->fma_exactness(42).mismatches, 0ll);
}

static DeviceInfo sample_device() {
  DeviceInfo d;
  d.name = "Test GPU";
  d.cc_major = 8;
  d.cc_minor = 6;
  d.sm_count = 82;
  d.total_mem = 24ull << 30;
  d.bus_width_bits = 384;
  d.max_mem_mhz = 9751;
  d.max_sm_mhz = 2100;
  d.pcie_max_gen = 4;
  d.pcie_max_width = 16;
  d.power_limit_w = 350;
  d.power_default_w = 350;
  d.temp_slowdown_c = 93;
  d.nvml = true;
  return d;
}

static void test_thresholds() {
  DeviceInfo d = sample_device();
  EXPECT(std::fabs(theoretical_mem_gbps(d) - 936.0) < 1.0);  // RTX 3090 spec
  DeviceInfo a100;
  a100.max_mem_mhz = 1215;
  a100.bus_width_bits = 5120;
  EXPECT(std::fabs(theoretical_mem_gbps(a100) - 1555.2) < 1.0);
  EXPECT(std::fabs(pcie_lane_gbps(4) * 16 - 31.5) < 0.1);
  EXPECT_EQ(fp32_lanes_per_sm(8, 6), 128);
  EXPECT_EQ(fp32_lanes_per_sm(8, 0), 64);
  EXPECT_EQ(fp32_lanes_per_sm(7, 5), 64);
  EXPECT_EQ(fp32_lanes_per_sm(12, 0), 128);
  EXPECT_EQ(default_max_temp(d), 91);
  DeviceInfo hot = d;
  hot.temp_slowdown_c = 100;
  EXPECT_EQ(default_max_temp(hot), 92);

  // power limit
  EXPECT(eval_power_limit(d).status == Status::Pass);
  DeviceInfo low = d;
  low.power_limit_w = 250;
  EXPECT(eval_power_limit(low).status == Status::Warn);
  DeviceInfo high = d;
  high.power_limit_w = 400;
  EXPECT(eval_power_limit(high).status == Status::Info);
  DeviceInfo none = d;
  none.power_default_w = -1;
  EXPECT(eval_power_limit(none).status == Status::Skip);
  DeviceInfo lap_pw = d;  // RTX 5050 Laptop: 100 W limit, 35 W driver default
  lap_pw.laptop = true;
  lap_pw.power_limit_w = 100;
  lap_pw.power_default_w = 35;
  CheckResult lp = eval_power_limit(lap_pw);
  EXPECT(lp.status == Status::Info);
  EXPECT(lp.summary.find("Laptop power range") == 0);
  EXPECT(lp.notes[0].find("overclock") != std::string::npos && lp.notes[0].find("not an overclock") != std::string::npos);
  EXPECT(lp.summary.find("driver default 35 W") != std::string::npos);
  DeviceInfo lap_low = lap_pw;  // on battery or in a quiet mode: informational on a laptop
  lap_low.power_limit_w = 20;
  CheckResult ll = eval_power_limit(lap_low);
  EXPECT(ll.status == Status::Info);
  EXPECT(ll.notes[0].find("battery") != std::string::npos);
  EXPECT(ll.notes[0].find("mining") == std::string::npos);

  // PCIe
  PcieResult p;
  p.h2d_gbps = 25.0;
  p.d2h_gbps = 26.0;
  p.bytes = 256 << 20;
  p.reps = 12;
  LinkObservation full_link;
  full_link.samples = 5;
  full_link.max_gen = 4;
  full_link.max_width = 16;
  EXPECT(eval_pcie(p, d, full_link).status == Status::Pass);
  LinkObservation gen3 = full_link;
  gen3.max_gen = 3;
  EXPECT(eval_pcie(p, d, gen3).status == Status::Warn);
  LinkObservation x8 = full_link;
  x8.max_width = 8;
  CheckResult desk_x8 = eval_pcie(p, d, x8);
  EXPECT(desk_x8.status == Status::Pass);  // many desktop cards are x8 by design: note, not warning
  EXPECT(!desk_x8.notes.empty());
  LinkObservation x4 = full_link;
  x4.max_width = 4;
  EXPECT(eval_pcie(p, d, x4).status == Status::Warn);
  // The real RTX 5050 Laptop run: Gen5 x8 on a chip that reports x16, 16.4 / 14.0 GB/s.
  DeviceInfo lap = d;
  lap.laptop = true;
  lap.pcie_max_gen = 5;
  LinkObservation g5x8;
  g5x8.samples = 10;
  g5x8.max_gen = 5;
  g5x8.max_width = 8;
  PcieResult lap_r = p;
  lap_r.h2d_gbps = 16.4;
  lap_r.d2h_gbps = 14.0;
  lap_r.trials = 3;
  CheckResult lap_c = eval_pcie(lap_r, lap, g5x8);
  bool best_of = false;
  for (const auto& f : lap_c.facts) best_of |= f.label == "Transfer size" && f.value == "256 MB x 12, best of 3 runs";
  EXPECT(best_of);
  EXPECT(lap_c.status == Status::Pass);
  // Every run is listed; a wide spread gets a note, a tight one does not.
  PcieResult spread = lap_r;
  spread.trials = 5;
  spread.warmup_s = 1.04;
  spread.h2d_runs = {9.5, 12.0, 13.1, 13.3, 16.4};
  spread.d2h_runs = {13.6, 13.9, 14.0, 13.8, 13.9};
  CheckResult sc = eval_pcie(spread, lap, g5x8);
  std::string runs, size;
  for (const auto& f : sc.facts) {
    if (f.label == "Runs, host to GPU") runs = f.value;
    if (f.label == "Transfer size") size = f.value;
  }
  EXPECT_EQ(runs, std::string("9.5, 12.0, 13.1, 13.3, 16.4 GB/s"));
  EXPECT_EQ(size, std::string("256 MB x 12, best of 5 runs after 1.0 s of warm-up"));
  bool varied = false;
  for (const auto& n : sc.notes) varied |= n.find("from 9.5 to 16.4 GB/s") != std::string::npos;
  EXPECT(varied);
  PcieResult tight = spread;
  tight.h2d_runs = {16.0, 16.2, 16.4, 16.3, 16.1};
  bool tight_note = false;
  for (const auto& n : eval_pcie(tight, lap, g5x8).notes) tight_note |= n.find("varied between runs") != std::string::npos;
  EXPECT(!tight_note);
  EXPECT(lap_c.summary.find("(x8 is normal for a laptop)") != std::string::npos);
  // The real Hybrid-mode run: Gen5 x8 but 9.5 GB/s. A warning, without "normal" in
  // its summary, that names the GPU mode; "not driving the screen" only when known.
  PcieResult hybrid = lap_r;
  hybrid.h2d_gbps = 9.5;
  hybrid.d2h_gbps = 8.4;
  lap.pcie_max_width = 16;
  CheckResult hc = eval_pcie(hybrid, lap, g5x8);
  EXPECT(hc.status == Status::Warn);
  EXPECT(hc.summary.find("normal") == std::string::npos);
  auto note_has = [](const CheckResult& c, const char* text) {
    for (const auto& n : c.notes)
      if (n.find(text) != std::string::npos) return true;
    return false;
  };
  EXPECT(note_has(hc, "Hybrid"));
  EXPECT(note_has(hc, "x8 is by design"));
  EXPECT(!note_has(hc, "chip supports"));
  EXPECT(!note_has(hc, "Thunderbolt"));
  EXPECT(!note_has(hc, "not driving the screen"));
  DeviceInfo lap_hybrid = lap;
  lap_hybrid.display_active = 0;
  EXPECT(note_has(eval_pcie(hybrid, lap_hybrid, g5x8), "not driving the screen"));
  PcieResult dgpu = hybrid;  // the same laptop in dGPU mode
  dgpu.h2d_gbps = 25.3;
  dgpu.d2h_gbps = 24.7;
  CheckResult dc = eval_pcie(dgpu, lap, g5x8);
  EXPECT(dc.status == Status::Pass);
  EXPECT(dc.summary.find("(x8 is normal for a laptop)") != std::string::npos);
  EXPECT(!note_has(dc, "Hybrid"));
  // Laptop PCIe varies a lot between runs, so its compare tolerance is wider.
  for (const auto& m : dc.metrics)
    if (m.key == "h2d_gbps") EXPECT(m.tolerance == 0.30 && m.better == 0);  // laptops: changed, not worse
  for (const auto& m : eval_pcie(p, d, full_link).metrics)
    if (m.key == "h2d_gbps") EXPECT(m.better == 1);
  for (const auto& m : eval_pcie(p, d, full_link).metrics)
    if (m.key == "h2d_gbps") EXPECT(m.tolerance == 0.10);
  DeviceInfo desk_slow = d;  // desktops keep the platform wording, no GPU-mode advice
  CheckResult dsc = eval_pcie(hybrid, desk_slow, full_link);
  EXPECT(!note_has(dsc, "Hybrid"));
  bool slot_label = false, chip_label = false;  // a laptop has no slot: the x16 is the chip's maximum
  for (const auto& f : lap_c.facts) {
    if (f.label.find("slot") != std::string::npos) slot_label = true;
    if (f.label == "Max the driver reports (chip)" && f.value == "Gen5 x16") chip_label = true;
  }
  EXPECT(!slot_label);
  EXPECT(chip_label);
  for (const auto& f : eval_pcie(p, d, full_link).facts)
    if (f.label == "Best link for this GPU + slot") chip_label = false;  // desktops keep the slot wording
  EXPECT(!chip_label);
  DeviceInfo gen5_on_gen4 = d;  // a Gen5 GPU in a Gen4 platform: a platform limit, worded per form factor
  gen5_on_gen4.pcie_gpu_max_gen = 5;
  bool slot_note = false, laptop_note = false;
  for (const auto& n : eval_pcie(p, gen5_on_gen4, full_link).notes)
    if (n.find("this slot or platform tops out at Gen4") != std::string::npos) slot_note = true;
  gen5_on_gen4.laptop = true;
  for (const auto& n : eval_pcie(p, gen5_on_gen4, full_link).notes)
    if (n.find("this laptop tops out at Gen4") != std::string::npos) laptop_note = true;
  EXPECT(slot_note);
  EXPECT(laptop_note);
  PcieResult lap_slow = lap_r;
  lap_slow.h2d_gbps = lap_slow.d2h_gbps = 10.0;  // 32% of Gen5 x8
  EXPECT(eval_pcie(lap_slow, lap, g5x8).status == Status::Warn);
  LinkObservation g3x8_lap = g5x8;  // laptop link stuck at Gen3: laptop advice, no riser talk
  g3x8_lap.max_gen = 3;
  CheckResult lap_g3 = eval_pcie(lap_r, lap, g3x8_lap);
  EXPECT(lap_g3.status == Status::Warn);
  EXPECT(lap_g3.notes[0].find("battery") != std::string::npos);
  EXPECT(lap_g3.notes[0].find("riser") == std::string::npos);
  LinkObservation x4_lap = g5x8;
  x4_lap.max_width = 4;
  CheckResult lap_x4 = eval_pcie(lap_r, lap, x4_lap);
  EXPECT(lap_x4.status == Status::Warn);
  EXPECT(lap_x4.notes[0].find("riser") == std::string::npos);
  EXPECT(is_laptop_gpu("NVIDIA GeForce RTX 5050 Laptop GPU"));
  EXPECT(is_laptop_gpu("NVIDIA GeForce RTX 2070 with Max-Q Design"));
  EXPECT(!is_laptop_gpu("NVIDIA GeForce RTX 4090"));
  PcieResult slow = p;
  slow.h2d_gbps = slow.d2h_gbps = 5.0;
  EXPECT(eval_pcie(slow, d, full_link).status == Status::Fail);
  // Gen3 x8 moving 6.6 GB/s is healthy for that link: the degraded link is the warning.
  PcieResult g3x8 = p;
  g3x8.h2d_gbps = 6.4;
  g3x8.d2h_gbps = 6.6;
  LinkObservation deg = full_link;
  deg.max_gen = 3;
  deg.max_width = 8;
  EXPECT(eval_pcie(g3x8, d, deg).status == Status::Warn);
  LinkObservation unknown;
  EXPECT(eval_pcie(p, d, unknown).status == Status::Pass);

  // memory bandwidth
  BandwidthResult b;
  b.bytes = 1 << 30;
  b.reps = 20;
  b.copy_gbps = 850;
  EXPECT(eval_mem_bandwidth(b, d, 9501).status == Status::Pass);
  b.copy_gbps = 450;
  EXPECT(eval_mem_bandwidth(b, d, 9501).status == Status::Warn);
  b.copy_gbps = 300;
  EXPECT(eval_mem_bandwidth(b, d, 9501).status == Status::Fail);
  DeviceInfo nospec = d;
  nospec.max_mem_mhz = -1;
  EXPECT(eval_mem_bandwidth(b, nospec, -1).status == Status::Info);

  // FP32: peak at 1800 MHz = 82 * 128 * 2 * 1.8e9 = 37.8 TFLOPS
  FlopsResult f;
  f.launches = 40;
  f.ms_per_launch = 25;
  f.tflops = 34.0;
  EXPECT(eval_fp32(f, d, 1800).status == Status::Pass);
  f.tflops = 20.0;
  EXPECT(eval_fp32(f, d, 1800).status == Status::Warn);
  f.tflops = 5.0;
  EXPECT(eval_fp32(f, d, 1800).status == Status::Fail);
  EXPECT(eval_fp32(f, d, -1).status == Status::Info);
  DeviceInfo g5050 = d;
  g5050.sm_count = 20;
  g5050.cc_major = 12;
  g5050.cc_minor = 0;
  FlopsResult real = f;
  real.tflops = 13.83;
  CheckResult over = eval_fp32(real, g5050, 2233);
  EXPECT(over.status == Status::Pass);
  EXPECT(over.summary.find("121%") == std::string::npos);
  EXPECT(!over.notes.empty());
  EXPECT(eval_fp32(real, g5050, 2775).status == Status::Pass);  // 97% at the real boost clock
  std::vector<TelemetrySample> clk(5);
  int mhz[5] = {1365, 2775, 2775, 2737, 2775};
  for (int i = 0; i < 5; ++i) {
    clk[(size_t)i].sm_mhz = mhz[i];
    clk[(size_t)i].util_pct = 100;
  }
  EXPECT(median_loaded(clk, &TelemetrySample::sm_mhz) == 2775.0);
}

static void test_mem_error_counters() {
  ErrorCounters geforce;
  EXPECT(eval_mem_errors(geforce, true).status == Status::Skip);
  EXPECT(eval_mem_errors(geforce, false).status == Status::Skip);
  ErrorCounters ecc;
  ecc.ecc_supported = ecc.ecc_enabled = true;
  ecc.ecc_corr_aggregate = 3;
  ecc.ecc_uncorr_aggregate = 0;
  ecc.ecc_corr_volatile = 0;
  ecc.ecc_uncorr_volatile = 0;
  EXPECT(eval_mem_errors(ecc, true).status == Status::Pass);
  ErrorCounters dbe = ecc;
  dbe.ecc_uncorr_aggregate = 2;
  EXPECT(eval_mem_errors(dbe, true).status == Status::Fail);
  ErrorCounters ret = ecc;
  ret.retired_supported = true;
  ret.retired_sbe = 1;
  ret.retired_dbe = 0;
  ret.retired_pending = 0;
  EXPECT(eval_mem_errors(ret, true).status == Status::Warn);
  ErrorCounters remap = ecc;
  remap.remap_supported = true;
  remap.remap_corr = 0;
  remap.remap_unc = 0;
  remap.remap_pending = 1;
  remap.remap_failure = 0;
  EXPECT(eval_mem_errors(remap, true).status == Status::Fail);

  ErrorCounters before, after;
  before.pcie_replay = 100;
  after.pcie_replay = 100;
  EventLogScan none;
  none.supported = none.ok = true;
  EXPECT(eval_run_errors(before, after, true, none, true).status == Status::Pass);
  after.pcie_replay = 130;
  EXPECT(eval_run_errors(before, after, true, none, true).status == Status::Warn);
  EventLogScan tdr = none;
  tdr.tdr_count = 1;
  EXPECT(eval_run_errors(before, before, true, tdr, true).status == Status::Fail);
  EXPECT(eval_run_errors(before, after, false, none, false).status == Status::Skip);
}

static std::vector<TelemetrySample> synth_soak(bool throttle, bool rising) {
  std::vector<TelemetrySample> v;
  for (int i = 0; i < 120; ++i) {
    TelemetrySample s;
    s.t = i * 0.5;
    s.util_pct = 100;
    s.temp_c = rising ? 40 + i / 3 : (i < 40 ? 40 + i : 79);
    s.sm_mhz = throttle && i > 60 ? 1400 : 1900;
    s.power_w = 300;
    s.fan_pct = throttle ? 100 : 60;
    s.reasons = reason::SwPowerCap;
    if (throttle && i > 60) s.reasons |= reason::SwThermal;
    v.push_back(s);
  }
  return v;
}

static void test_soak() {
  DeviceInfo d = sample_device();
  SoakRun run;
  run.requested_s = 60;
  run.ran_s = 60;
  run.steps = 2000;
  run.avg_step_ms = 30;
  run.max_temp_limit = 91;
  run.hot_checks = 6;
  run.hot_values = 1000;
  SoakStats calm = summarize_soak(synth_soak(false, false));
  EXPECT_EQ(calm.loaded_samples, 120);
  EXPECT_EQ(calm.temp_max, 79);
  EXPECT(calm.frac_power_cap > 0.99);
  EXPECT(calm.frac_thermal < 0.01);
  EXPECT(!calm.temp_rising);
  EXPECT(eval_soak(calm, run, d, true).status == Status::Pass);

  SoakStats hot = summarize_soak(synth_soak(true, false));
  EXPECT(hot.frac_thermal > 0.45);
  EXPECT(hot.sm_last < 0.85 * hot.sm_first);
  CheckResult hr = eval_soak(hot, run, d, true);
  EXPECT(hr.status == Status::Warn);
  bool fan_note = false;
  for (const auto& n : hr.notes) fan_note |= n.find("full speed") != std::string::npos;
  EXPECT(fan_note);

  SoakStats rising = summarize_soak(synth_soak(false, true));
  EXPECT(rising.temp_rising);

  SoakRun bad = run;
  bad.hot_mismatches = 3;
  bad.hot_bad_smids = {5};
  EXPECT(eval_soak(calm, bad, d, true).status == Status::Fail);
  SoakRun aborted = run;
  aborted.aborted_temp = true;
  EXPECT(eval_soak(calm, aborted, d, true).status == Status::Warn);
  EXPECT(eval_soak(SoakStats(), run, d, false).status == Status::Info);

  std::vector<TelemetrySample> real;
  for (int i = 0; i < 120; ++i) {
    TelemetrySample s;
    s.t = i * 0.5;
    s.util_pct = 100;
    bool slow = i >= 7 && i < 38;
    s.sm_mhz = i < 7 ? 1492 : (slow ? 1365 : 2775);
    s.power_w = slow ? 16 : 55;
    s.temp_c = slow ? 58 : 71;
    s.reasons = 0x400;  // reliability limit: what the RTX 5050 Laptop reported throughout
    real.push_back(s);
  }
  SoakStats rs = summarize_soak(real);
  EXPECT(rs.frac_reliability > 0.99);
  EXPECT(calm.frac_reliability == 0.0);
  bool rel_fact = false;
  for (const auto& f : eval_soak(rs, run, d, true).facts)
    if (f.label == "Time at the reliability limit") rel_fact = f.value.find("100%") == 0;
  EXPECT(rel_fact);
  for (const auto& f : eval_soak(calm, run, d, true).facts) EXPECT(f.label != "Time at the reliability limit");
  EXPECT(rs.slow_seconds > 15 && rs.slow_seconds < 21);
  EXPECT(std::fabs(rs.fast_clock - 2775) < 1);
  CheckResult rsc = eval_soak(rs, run, d, true);
  EXPECT(rsc.status == Status::Pass);  // a third of the run: explained in a note, not a warning
  EXPECT(!rsc.notes.empty() && rsc.notes[0].find("power-saving") != std::string::npos);
  SoakRun batt = run;
  batt.on_battery = true;
  EXPECT(eval_soak(rs, batt, d, true).notes[0].find("battery") != std::string::npos);
  std::vector<TelemetrySample> mostly_slow = real;
  for (size_t i = 0; i < 100; ++i) mostly_slow[i].sm_mhz = 1365, mostly_slow[i].power_w = 16;
  EXPECT(eval_soak(summarize_soak(mostly_slow), run, d, true).status == Status::Warn);
  EXPECT(summarize_soak(synth_soak(true, false)).slow_seconds < 0.01);  // thermal throttling is not "power saving"

  // idle samples are ignored
  std::vector<TelemetrySample> mixed = synth_soak(false, false);
  mixed[0].util_pct = 0;
  mixed[0].reasons = reason::GpuIdle;
  EXPECT_EQ(summarize_soak(mixed).loaded_samples, 119);
}

static void test_power_source() {
  EXPECT(eval_power_source(PowerSource::AC, PowerSource::AC, false, true).status == Status::Pass);
  EXPECT(eval_power_source(PowerSource::Battery, PowerSource::Battery, true, true).status == Status::Warn);
  CheckResult mid = eval_power_source(PowerSource::AC, PowerSource::AC, true, true);
  EXPECT(mid.status == Status::Warn);
  EXPECT(mid.summary.find("part of") != std::string::npos);
  EXPECT(eval_power_source(PowerSource::Desktop, PowerSource::Desktop, false, false).status == Status::Skip);
}

static void test_verdict() {
  std::vector<CheckResult> c(3);
  c[0].status = Status::Pass;
  c[1].status = Status::Skip;
  c[2].status = Status::Info;
  std::string text;
  EXPECT(combine_verdict(c, text, false, false, false) == Status::Pass);
  c[1].status = Status::Warn;
  EXPECT(combine_verdict(c, text, false, false, false) == Status::Warn);
  c[2].status = Status::Error;
  EXPECT(combine_verdict(c, text, false, false, false) == Status::Error);
  c[0].status = Status::Fail;
  EXPECT(combine_verdict(c, text, true, true, false) == Status::Fail);
  EXPECT(text.find("simulated") != std::string::npos);
  EXPECT_EQ(verdict_word(Status::Warn), std::string("Needs a look"));
  EXPECT(text.find("fault-injection") != std::string::npos);
}

static void test_event_xml() {
  const char* nv =
      "<Event xmlns='http://schemas.microsoft.com/win/2004/08/events/event'><System><Provider Name='nvlddmkm'/>"
      "<EventID Qualifiers='49322'>13</EventID><Level>2</Level><TimeCreated SystemTime='2026-11-20T15:44:01.1234567Z'/>"
      "<Channel>System</Channel></System><EventData><Data>\\Device\\Video3</Data>"
      "<Data>Graphics SM Warp Exception on (GPC 1, TPC 0, SM 0): Misaligned Address &amp; more</Data>"
      "<Data/><Binary>00000000</Binary></EventData></Event>";
  DriverEvent e;
  EXPECT(parse_event_xml(nv, e));
  EXPECT_EQ(e.provider, std::string("nvlddmkm"));
  EXPECT_EQ(e.event_id, 13);
  EXPECT_EQ(e.time_utc, std::string("2026-11-20 15:44:01 UTC"));
  EXPECT(e.message.find("Misaligned Address & more") != std::string::npos);
  EXPECT(e.message.find("\\Device\\Video3 | ") == 0);

  const char* tdr =
      "<Event><System><Provider Name=\"Display\"/><EventID>4101</EventID>"
      "<TimeCreated SystemTime=\"2026-11-21T08:00:00.000Z\"/></System><EventData><Data>nvlddmkm</Data><Data></Data>"
      "</EventData></Event>";
  DriverEvent t;
  EXPECT(parse_event_xml(tdr, t));
  EXPECT_EQ(t.event_id, 4101);
  EXPECT(t.message.find("TDR") != std::string::npos);
  EXPECT(!parse_event_xml("<Event><System></System></Event>", t));

  EventLogScan scan;
  std::vector<DriverEvent> evs = {e, e, t};
  evs[1].event_id = 153;
  evs[1].time_utc = "2026-11-22 10:00:00 UTC";
  tally_events(evs, scan);
  EXPECT_EQ(scan.nvlddmkm_count, 2);
  EXPECT_EQ(scan.tdr_count, 1);
  EXPECT_EQ(scan.recent.front().time_utc, std::string("2026-11-22 10:00:00 UTC"));
  EXPECT_EQ(scan.nvlddmkm_by_id.size(), (size_t)2);
  scan.supported = scan.ok = true;
  scan.window_hours = 720;
  EXPECT(eval_event_history(scan).status == Status::Warn);
  EXPECT_EQ(xml_unescape("a&lt;b&gt;c&quot;&#65;&#x42;&unknown;"), std::string("a<b>c\"AB&unknown;"));
}

static void test_escaping_and_reports() {
  EXPECT_EQ(json_escape("a\"b\\c\n<\x01"), std::string("a\\\"b\\\\c\\n\\u003c\\u0001"));
  EXPECT_EQ(html_escape("<a href='x'>&\"</a>"), std::string("&lt;a href=&#39;x&#39;&gt;&amp;&quot;&lt;/a&gt;"));
  EXPECT_EQ(describe_reasons(-1), std::string(""));
  EXPECT_EQ(describe_reasons(0), std::string("none"));
  EXPECT_EQ(describe_reasons(reason::SwPowerCap | reason::HwThermal), std::string("power cap, thermal"));
  // R615+ reasons by name (0x400 is what the RTX 5050 Laptop reports at full boost); unknown bits stay raw.
  EXPECT_EQ(describe_reasons(0x400), std::string("reliability limit"));
  EXPECT_EQ(describe_reasons(0x404), std::string("power cap, reliability limit"));
  EXPECT_EQ(describe_reasons(0x200), std::string("board limit"));
  EXPECT_EQ(describe_reasons(0x1400), std::string("reliability limit, other (0x1000)"));

  Report rep;
  rep.dev = sample_device();
  rep.dev.name = "<script>alert(1)</script> GPU";
  rep.started_at = "2026-11-27 00:00:00";
  CheckResult c;
  c.id = "x";
  c.title = "T & <b>";
  c.status = Status::Warn;
  c.summary = "\"quoted\"";
  c.notes.push_back("</script><script>alert(2)</script>");
  rep.checks.push_back(c);
  TelemetrySample s;
  s.t = 1;
  s.temp_c = 50;
  rep.soak.push_back(s);
  TelemetrySample s2 = s;  // samples 0.5 s apart must not share a time label
  s2.t = 1.5;
  rep.soak.push_back(s2);
  CheckResult info;  // an INFO check is counted as information, not as skipped
  info.id = "power_limit";
  info.status = Status::Info;
  rep.checks.push_back(info);
  std::string html = render_html(rep);
  EXPECT(html.find("<script>alert") == std::string::npos);
  EXPECT(html.find("&lt;script&gt;alert(1)") != std::string::npos);
  EXPECT(html.find("<td>0:01.0</td>") != std::string::npos);
  EXPECT(html.find("<td>0:01.5</td>") != std::string::npos);
  EXPECT(html.find("1 for information") != std::string::npos);
  EXPECT(html.find("skipped") == std::string::npos);
  std::string json = render_json(rep);
  EXPECT(json.find("</script>") == std::string::npos);
  EXPECT(json.find("\"sm_mhz\":null") != std::string::npos);
}

static void test_options() {
  auto parse = [](std::vector<const char*> args, Options& o, std::string& err) {
    std::vector<char*> argv;
    argv.push_back((char*)"gpu-checkup");
    for (auto a : args) argv.push_back((char*)a);
    return parse_options((int)argv.size(), argv.data(), o, err);
  };
  Options o;
  std::string err;
  EXPECT(parse({}, o, err));
  EXPECT_EQ(o.soak_seconds, 60);
  EXPECT(!o.heat_light);  // the heavy load is the default
  Options hl;
  EXPECT(parse({"--heat-load", "LIGHT"}, hl, err) && hl.heat_light);
  EXPECT(parse({"--heat-load", "heavy"}, hl, err) && !hl.heat_light);
  Options bad_load;
  EXPECT(!parse({"--heat-load", "max"}, bad_load, err));
  EXPECT(err.find("heavy or light") != std::string::npos);
  EXPECT(!parse({"--heat-load"}, bad_load, err));
  Options f;
  EXPECT(parse({"--full", "--device", "1", "--skip", "pcie,soak", "--seed", "7"}, f, err));
  EXPECT_EQ(f.soak_seconds, 600);
  EXPECT_EQ(f.device, 1);
  EXPECT_EQ(f.skip.size(), (size_t)2);
  EXPECT(f.seed_set && f.seed == 7u);
  Options s;
  EXPECT(parse({"--full", "--soak", "30"}, s, err));
  EXPECT_EQ(s.soak_seconds, 30);
  Options bad;
  EXPECT(!parse({"--skip", "nope"}, bad, err));
  Options bad2;
  EXPECT(!parse({"--vram-pct", "99"}, bad2, err));
  Options bad3;
  EXPECT(!parse({"--sim-faults", "thermal"}, bad3, err));
  Options bad4;
  EXPECT(!parse({"--device"}, bad4, err));
  Options bad5;
  EXPECT(!parse({"--frobnicate"}, bad5, err));
  Options cmp;
  EXPECT(parse({"--compare", "old.json"}, cmp, err));
  EXPECT_EQ(cmp.compare_path, std::string("old.json"));
  Options bad6;
  EXPECT(!parse({"--compare"}, bad6, err));
}

static void test_gpu_identity() {
  EXPECT_EQ(normalize_gpu_name("NVIDIA GeForce RTX 3060 Laptop GPU"), std::string("rtx 3060"));
  EXPECT_EQ(normalize_gpu_name("NVIDIA GeForce RTX 2080 with Max-Q Design"), std::string("rtx 2080"));
  EXPECT_EQ(normalize_gpu_name("NVIDIA GeForce GTX 1060 6GB"), std::string("gtx 1060"));
  EXPECT_EQ(normalize_gpu_name("NVIDIA GeForce RTX 4070 Ti SUPER"), std::string("rtx 4070 ti super"));
  EXPECT(find_gpu_model("NVIDIA GeForce RTX 3050 A Laptop GPU", true) == nullptr);  // an Ada chip, not a 3050
  EXPECT(find_gpu_model("NVIDIA RTX A4000", false) == nullptr);
  const GpuModel* lap = find_gpu_model("NVIDIA GeForce RTX 3060 Laptop GPU", true);
  EXPECT(lap && lap->laptop && lap->variants[0].sms == 30);
  const GpuModel* desk = find_gpu_model("NVIDIA GeForce RTX 3060", false);
  EXPECT(desk && !desk->laptop && desk->variants[0].sms == 28);
  // Every entry is self-consistent.
  for (const auto& m : gpu_models()) {
    EXPECT(!m.variants.empty());
    EXPECT_EQ(normalize_gpu_name(m.key), std::string(m.key));
    for (const auto& v : m.variants) EXPECT(v.sms > 0 && v.bus_bits >= 64 && v.vram_gb >= 2);
  }
  // Every genuine configuration in the table passes as itself; keys are unique per form factor.
  for (size_t i = 0; i < gpu_models().size(); ++i) {
    const GpuModel& m = gpu_models()[i];
    for (size_t j = 0; j < i; ++j)
      EXPECT(!(std::string(gpu_models()[j].key) == m.key && gpu_models()[j].laptop == m.laptop));
    for (const auto& v : m.variants) {
      DeviceInfo g;
      g.name = std::string("NVIDIA ") + m.display;
      g.laptop = is_laptop_gpu(g.name);
      g.cc_major = m.cc_major;
      g.cc_minor = m.cc_minor;
      g.sm_count = v.sms;
      g.bus_width_bits = v.bus_bits;
      g.total_mem = (uint64_t)((v.vram_gb - 0.05) * (double)(1ull << 30));  // CUDA reports a bit less
      if (v.ref_gbps > 0) g.max_mem_mhz = (int)(v.ref_gbps * 1e3 / (v.bus_bits / 8.0) / 2.0 + 1);
      CheckResult r = eval_identity(g);
      if (r.status != Status::Pass) std::printf("  identity: %s %d SMs -> %s\n", m.display, v.sms, r.summary.c_str());
      EXPECT(r.status == Status::Pass);
      EXPECT_EQ(g.laptop, m.laptop);
    }
  }
  EXPECT(vram_matches_nominal(8518369280ull, 8));   // the real RTX 5050 Laptop GPU
  EXPECT(!vram_matches_nominal(8518369280ull, 12));
  EXPECT(!vram_matches_nominal(4ull << 30, 8));

  // The real RTX 5050 Laptop GPU from docs/real/ is genuine.
  DeviceInfo r5050;
  r5050.name = "NVIDIA GeForce RTX 5050 Laptop GPU";
  r5050.laptop = true;
  r5050.cc_major = 12;
  r5050.sm_count = 20;
  r5050.bus_width_bits = 128;
  r5050.total_mem = 8518369280ull;
  r5050.max_mem_mhz = 6000;  // laptops are never judged on memory clock
  EXPECT(eval_identity(r5050).status == Status::Pass);

  DeviceInfo d = sample_device();  // RTX 3090 hardware
  d.name = "NVIDIA GeForce RTX 3090";
  CheckResult ok = eval_identity(d);
  EXPECT(ok.status == Status::Pass);
  EXPECT(ok.summary.find("genuine GeForce RTX 3090") != std::string::npos);
  DeviceInfo slow = d;
  slow.max_mem_mhz = 6000;  // 576 GB/s rated vs 936 reference
  EXPECT(eval_identity(slow).status == Status::Warn);
  DeviceInfo gen = d;
  gen.cc_major = 7;
  gen.cc_minor = 5;
  CheckResult g = eval_identity(gen);
  EXPECT(g.status == Status::Fail);
  EXPECT(g.summary.find("sm_75") != std::string::npos);
  DeviceInfo fewer = d;
  fewer.sm_count = 40;
  EXPECT(eval_identity(fewer).status == Status::Fail);
  DeviceInfo near = d;
  near.sm_count = 80;
  CheckResult n = eval_identity(near);
  EXPECT(n.status == Status::Warn);
  EXPECT(n.summary.find("80 SMs instead of 82") != std::string::npos);
  DeviceInfo mem = d;
  mem.total_mem = 12ull << 30;
  EXPECT(eval_identity(mem).status == Status::Warn);
  DeviceInfo unknown = d;
  unknown.name = "Test GPU";
  EXPECT(eval_identity(unknown).status == Status::Info);
  // Variants: the 12 GB RTX 2060 has 34 SMs, the 6 GB one 30.
  DeviceInfo r2060;
  r2060.name = "NVIDIA GeForce RTX 2060 12GB";
  r2060.cc_major = 7;
  r2060.cc_minor = 5;
  r2060.sm_count = 34;
  r2060.bus_width_bits = 192;
  r2060.total_mem = 12ull << 30;
  EXPECT(eval_identity(r2060).status == Status::Pass);
  r2060.total_mem = 6ull << 30;
  EXPECT(eval_identity(r2060).status == Status::Warn);
}

static void test_json_reader() {
  JsonValue v;
  std::string err;
  EXPECT(json_parse("\xEF\xBB\xBF {\"a\": [1, -2.5e1, true, null, \"x\\u00e9\\ud83d\\ude00\\n\"], \"b\": {}}", v, err));
  EXPECT(v.is_object());
  const JsonValue* a = v.get("a");
  EXPECT(a && a->is_array() && a->arr.size() == 5);
  if (a && a->arr.size() == 5) {
    EXPECT(a->arr[1].n == -25.0);
    EXPECT(a->arr[2].b);
    EXPECT_EQ(a->arr[4].s, std::string("x\xC3\xA9\xF0\x9F\x98\x80\n"));
  }
  EXPECT(v.get("b") && v.get("b")->is_object());
  EXPECT(v.get("zz") == nullptr);
  EXPECT_EQ(v.get_num("zz", 7.0), 7.0);
  EXPECT(!json_parse("{\"a\":1} x", v, err));
  EXPECT(!json_parse("{\"a\":}", v, err));
  EXPECT(!json_parse("[1,]", v, err));
  EXPECT(!json_parse("\"open", v, err));
  EXPECT(!json_parse("01x", v, err));
  EXPECT(!json_parse(std::string(100, '[') + std::string(100, ']'), v, err));  // too deep
  EXPECT(json_parse(std::string(30, '[') + std::string(30, ']'), v, err));
  // Round trip through the report writer's escaping.
  EXPECT(json_parse("\"" + json_escape("a\"b\\<\x01>") + "\"", v, err));
  EXPECT_EQ(v.s, std::string("a\"b\\<\x01>"));
}

static Report sample_report() {
  Report rep;
  rep.dev = sample_device();
  rep.dev.name = "NVIDIA GeForce RTX 3090";
  rep.dev.uuid = "GPU-1";
  rep.mode = "quick";
  rep.started_at = "2026-12-01 10:00:00";
  BandwidthResult b;
  b.copy_gbps = 800;
  rep.checks.push_back(eval_mem_bandwidth(b, rep.dev, 9751));
  SoakStats st;
  st.temp_start = 40;
  st.temp_max = 70;
  st.temp_end = 70;
  st.reason_samples = 10;
  st.loaded_samples = 10;
  st.power_avg = 300;
  st.power_max = 320;
  st.sm_first = st.sm_last = 1900;
  st.fan_max = 60;
  SoakRun run;
  run.requested_s = 60;
  run.ran_s = 60;
  rep.checks.push_back(eval_soak(st, run, rep.dev, true));
  return rep;
}

static bool has_metric(const CheckResult& r, const char* key) {
  for (const auto& m : r.metrics)
    if (m.key == key) return true;
  return false;
}

static std::string fact_value(const CheckResult& r, const char* label) {
  for (const auto& f : r.facts)
    if (f.label == label) return f.value;
  return "";
}

static void test_hotspot() {
  // Sensor layout by generation.
  ThermalLayout bw = thermal_layout_for(12, 0);
  EXPECT_EQ(bw.hotspot_index, -1);
  EXPECT_EQ(bw.mem_index, 2);
  EXPECT(bw.note.find("RTX 50") != std::string::npos);
  EXPECT_EQ(thermal_layout_for(8, 9).hotspot_index, 1);
  EXPECT_EQ(thermal_layout_for(8, 9).mem_index, 7);
  EXPECT_EQ(thermal_layout_for(8, 6).mem_index, 9);
  EXPECT_EQ(thermal_layout_for(7, 5).hotspot_index, 1);
  EXPECT_EQ(thermal_layout_for(6, 1).hotspot_index, -1);
  EXPECT(!thermal_layout_for(6, 1).note.empty());
  EXPECT(thermal_layout_for(8, 6).note.empty());

  // Range checks: a hot spot sits at or above the edge sensor.
  EXPECT(plausible_hotspot(90, 75));
  EXPECT(plausible_hotspot(73, 75));   // sensors can disagree by a degree or two
  EXPECT(!plausible_hotspot(60, 75));  // well below the edge: wrong sensor
  EXPECT(!plausible_hotspot(130, -1));
  EXPECT(!plausible_hotspot(0, 40));    // what a missing sensor reads
  EXPECT(!plausible_hotspot(100, 40));  // 60 C above the edge: wrong sensor
  EXPECT(plausible_hotspot(80, -1));
  EXPECT(!plausible_mem_junction(0));
  EXPECT(plausible_mem_junction(88));

  DeviceInfo d = sample_device();
  d.hotspot_sensor = true;
  SoakRun run;
  run.requested_s = 60;
  run.ran_s = 60;
  run.max_temp_limit = 91;
  auto with_gap = [](int gap) {
    std::vector<TelemetrySample> v = synth_soak(false, false);
    for (auto& s : v) s.hotspot_c = s.temp_c + gap;
    return v;
  };

  // Healthy: 14 C above the edge.
  SoakStats ok = summarize_soak(with_gap(14));
  EXPECT_EQ(ok.hotspot_max, 93);
  EXPECT(std::fabs(ok.hotspot_gap - 14) < 0.01);
  EXPECT_EQ(ok.mem_junction_max, -1);
  CheckResult okr = eval_soak(ok, run, d, true);
  EXPECT(okr.status == Status::Pass);
  EXPECT(okr.summary.find("hot spot 93 C") != std::string::npos);
  EXPECT(fact_value(okr, "Hot spot").find("14 C above") != std::string::npos);
  EXPECT(has_metric(okr, "hotspot_max_c") && has_metric(okr, "hotspot_gap_c"));
  EXPECT(!has_metric(okr, "mem_junction_max_c"));
  EXPECT(okr.tile_sub.find("hot spot") != std::string::npos);

  // One wild reading does not decide the gap (median of the second half).
  std::vector<TelemetrySample> spiky = with_gap(14);
  spiky[100].hotspot_c = spiky[100].temp_c + 45;
  EXPECT(std::fabs(summarize_soak(spiky).hotspot_gap - 14) < 0.01);
  // The warm-up does not count: a big gap only in the first half is ignored.
  std::vector<TelemetrySample> warmup = with_gap(14);
  for (int i = 0; i < 50; ++i) warmup[i].hotspot_c = warmup[i].temp_c + 30;
  EXPECT(std::fabs(summarize_soak(warmup).hotspot_gap - 14) < 0.01);

  // A hot spot a degree or two below the edge sensor (they can disagree) is a gap of 0, not "no data".
  SoakStats below = summarize_soak(with_gap(-2));
  EXPECT(below.hotspot_gap == 0);
  CheckResult br = eval_soak(below, run, d, true);
  EXPECT(has_metric(br, "hotspot_gap_c"));
  EXPECT(fact_value(br, "Hot spot").find("0 C above") != std::string::npos);

  // Poor cooler contact: 32 C above the edge.
  CheckResult bad = eval_soak(summarize_soak(with_gap(32)), run, d, true);
  EXPECT(bad.status == Status::Warn);
  EXPECT(bad.summary.find("32 C above") != std::string::npos);
  EXPECT(bad.notes.size() > 0 && bad.notes[0].find("repaste") != std::string::npos);
  {
    CheckResult at = eval_soak(summarize_soak(with_gap(25)), run, d, true);  // the limit is "over 25"
    bool repaste = at.summary.find("repaste") != std::string::npos;
    for (const auto& n : at.notes) repaste = repaste || n.find("repaste") != std::string::npos;
    EXPECT(!repaste);
  }

  // Hot spot over 100 C, even with a normal gap.
  CheckResult hot = eval_soak(summarize_soak(with_gap(22)), run, d, true);
  EXPECT(hot.status == Status::Warn);
  EXPECT(hot.summary.find("hot spot reached 101 C") != std::string::npos);

  // Memory junction.
  std::vector<TelemetrySample> mem = with_gap(14);
  for (auto& s : mem) s.mem_junction_c = s.temp_c + 15;
  SoakStats ms = summarize_soak(mem);
  EXPECT_EQ(ms.mem_junction_max, 94);
  CheckResult mr = eval_soak(ms, run, d, true);
  EXPECT(mr.status == Status::Pass);
  EXPECT_EQ(fact_value(mr, "Memory junction"), std::string("94 C max"));
  EXPECT(has_metric(mr, "mem_junction_max_c"));
  for (auto& s : mem) s.mem_junction_c = s.temp_c + 25;
  CheckResult mh = eval_soak(summarize_soak(mem), run, d, true);
  EXPECT(mh.status == Status::Warn);
  EXPECT(mh.summary.find("memory reached 104 C") != std::string::npos);

  // Behind another warning, the explanation still follows the gap warning.
  {
    SoakRun early = run;
    early.aborted_temp = early.aborted_hotspot = true;
    CheckResult er = eval_soak(summarize_soak(with_gap(32)), early, d, true);
    EXPECT(er.summary.find("Stopped early") == 0);
    EXPECT(er.notes.size() >= 2 && er.notes[0].find("32 C above") != std::string::npos &&
           er.notes[1].find("repaste") != std::string::npos);
  }

  // Safety stop on the hot spot.
  SoakRun stopped = run;
  stopped.aborted_temp = stopped.aborted_hotspot = true;
  SoakStats st110 = summarize_soak(with_gap(14));
  st110.hotspot_max = kHotspotStopC;
  CheckResult sr = eval_soak(st110, stopped, d, true);
  EXPECT(sr.status == Status::Warn);
  EXPECT(sr.summary.find("hot spot reached 110 C (safety limit 110 C)") != std::string::npos);

  // No sensor: say so, and do not change the verdict.
  DeviceInfo none = sample_device();
  none.hotspot_sensor = false;
  none.thermal_note = "NVIDIA hides the hot-spot sensor on RTX 50 (Blackwell) GPUs.";
  CheckResult nr = eval_soak(summarize_soak(synth_soak(false, false)), run, none, true);
  EXPECT(nr.status == Status::Pass);
  EXPECT(fact_value(nr, "Hot spot").find("not reported") != std::string::npos);
  EXPECT(!has_metric(nr, "hotspot_max_c"));
  none.nvml = true;
  CheckResult inv = eval_inventory(none, "NVML 12");
  EXPECT_EQ(fact_value(inv, "Hot-spot sensor"), std::string("not reported"));
  bool noted = false;
  for (const auto& n : inv.notes) noted = noted || n.find("RTX 50") != std::string::npos;
  EXPECT(noted);
  d.nvml = true;
  EXPECT_EQ(fact_value(eval_inventory(d, "NVML 12"), "Hot-spot sensor"), std::string("read through NVAPI"));

  // Reports carry the samples and the series, and --compare sees a worse gap.
  Report a = sample_report();
  a.soak = with_gap(14);
  std::string json = render_json(a);
  EXPECT(json.find("\"hotspot_c\":") != std::string::npos);
  std::string html = render_html(a);
  EXPECT(html.find("\"hotspot\":[") != std::string::npos);
  EXPECT(html.find("<th>Hot spot</th>") != std::string::npos);
  EXPECT(html.find("\"memj\":[") == std::string::npos);  // no memory sensor: no series
  for (auto& c : a.checks)
    if (c.id == "soak") c = eval_soak(summarize_soak(with_gap(14)), run, d, true);
  Report b = a;
  for (auto& c : b.checks)
    if (c.id == "soak") c = eval_soak(summarize_soak(with_gap(32)), run, d, true);
  PreviousRun prev;
  std::string err;
  EXPECT(parse_previous_run(render_json(a), prev, err));
  Comparison cmp = compare_runs(prev, b);
  bool gap_worse = false;
  for (const auto& m : cmp.deltas)
    if (m.key == "hotspot_gap_c") gap_worse = m.changed && m.verdict < 0;
  EXPECT(gap_worse);
}

// The real 27 Nov report against a run like 4 Dec's: the heat test started 14 C warmer.
static void test_heat_load() {
  // The report says which load ran, and records it for --compare.
  auto soak_run = [](bool heavy, int t_start, int t_max, double power) {
    Report r;
    r.dev.name = "NVIDIA GeForce RTX 5050 Laptop GPU";
    r.dev.laptop = true;
    r.dev.power_limit_w = 100;
    r.dev.power_default_w = 35;
    r.mode = "quick";
    SoakStats st;
    st.temp_start = t_start;
    st.temp_max = t_max;
    st.temp_end = t_max;
    st.reason_samples = st.loaded_samples = 10;
    st.power_avg = power;
    st.power_max = power + 5;
    st.sm_first = st.sm_last = 2775;
    st.frac_reliability = 1.0;
    SoakRun run;
    run.requested_s = 60;
    run.ran_s = 60;
    run.steps = 2000;
    run.avg_step_ms = 30;
    run.heavy_load = heavy;
    r.checks.push_back(eval_soak(st, run, r.dev, true));
    return r;
  };
  auto fact_of = [](const CheckResult& c, const char* label) {
    for (const auto& f : c.facts)
      if (f.label == label) return f.value;
    return std::string();
  };
  auto has_note = [](const std::vector<std::string>& notes, const char* text) {
    for (const auto& n : notes)
      if (n.find(text) != std::string::npos) return true;
    return false;
  };
  Report heavy = soak_run(true, 58, 84, 92);
  const CheckResult& hc = heavy.checks[0];
  EXPECT(fact_of(hc, "Load").find("heavy: tensor cores, FP32 and memory at once (2000 launches of 30 ms)") == 0);
  EXPECT(has_note(hc.notes, "like a demanding game"));
  EXPECT(!has_note(hc.notes, "had no use for more power"));  // 92 of 100 W
  Report light = soak_run(false, 58, 70, 55);
  EXPECT(fact_of(light.checks[0], "Load").find("FP32 FMA launches") != std::string::npos);
  EXPECT(has_note(light.checks[0].notes, "--heat-load light"));
  // Heavy load, but the GPU stays at its top boost clock far below the limit: say why.
  Report capped = soak_run(true, 58, 72, 60);
  EXPECT(has_note(capped.checks[0].notes, "drew 60 W of its 100 W limit"));
  bool metric_heavy = false, metric_light = false;
  for (const auto& m : hc.metrics) metric_heavy |= m.key == "heavy_load" && m.value == 1.0;
  for (const auto& m : light.checks[0].metrics) metric_light |= m.key == "heavy_load" && m.value == 0.0;
  EXPECT(metric_heavy && metric_light);

  // --compare against the real 27 Nov report (0.1.4: light load, 63 -> 71 C).
  PreviousRun old;
  std::string err;
  EXPECT(load_previous_run(GPUCHECK_SOURCE_DIR "/docs/real/rtx5050-laptop_quick-checkup.json", old, err));
  auto verdict = [](const Comparison& c, const char* key) {
    for (const auto& d : c.deltas)
      if (d.key == key) return d.changed ? (d.verdict < 0 ? "worse" : d.verdict > 0 ? "better" : "changed") : "same";
    return "missing";
  };
  Comparison vs_old = compare_runs(old, heavy);
  EXPECT_EQ(std::string(verdict(vs_old, "temp_max_c")), std::string("changed"));  // 71 -> 84 C, not "worse"
  EXPECT(vs_old.worse == 0);
  EXPECT(has_note(vs_old.notes, "--heat-load light"));
  for (const auto& d : vs_old.deltas) EXPECT(d.key != "heavy_load");  // not a row of its own
  Comparison light_vs_old = compare_runs(old, soak_run(false, 63, 80, 55));
  EXPECT_EQ(std::string(verdict(light_vs_old, "temp_max_c")), std::string("worse"));  // same load: judged
  EXPECT(!has_note(light_vs_old.notes, "heavy load"));
  // Two heavy runs, through the JSON report: judged as usual.
  PreviousRun prev_heavy;
  EXPECT(parse_previous_run(render_json(heavy), prev_heavy, err));
  Comparison hh = compare_runs(prev_heavy, soak_run(true, 58, 92, 95));
  EXPECT_EQ(std::string(verdict(hh, "temp_max_c")), std::string("worse"));
  EXPECT(!has_note(hh.notes, "not comparable"));
  Comparison back_to_light = compare_runs(prev_heavy, light);
  EXPECT(has_note(back_to_light.notes, "used the light load"));
  EXPECT(back_to_light.better == 0);  // 84 -> 70 C is the load, not a better cooler
}

static void test_compare_hostile_report() {
  // Text from the earlier report reaches the console: no control characters
  // (terminal escape sequences), no UTF-8 C1 controls, at most 200 bytes, and a
  // UTF-8 character is never cut in two.
  std::string name = "\x1b]0;PWNED\x07\x1b[2J\x1b[31mRTX\xc2\x9b" "31m \xe2\x82\xac";  // ESC, BEL, CSI, euro sign
  std::string long_name(199, 'a');
  long_name += "\xe2\x82\xac";  // euro sign across the 200-byte cap
  auto report = [](const std::string& gpu) {
    return "{\"tool\":\"gpu-checkup\",\"version\":\"0.2.1\\u001b[2J\",\"device\":{\"name\":\"" + json_escape(gpu) +
           "\"},\"checks\":[{\"id\":\"pcie\",\"title\":\"T\\u0007\",\"status\":\"PASS\",\"metrics\":{}}]}";
  };
  PreviousRun p;
  std::string err;
  EXPECT(parse_previous_run(report(name), p, err));
  EXPECT_EQ(p.gpu_name, std::string("]0;PWNED[2J[31mRTX31m \xe2\x82\xac"));
  EXPECT_EQ(p.version, std::string("0.2.1[2J"));
  EXPECT_EQ(p.checks.size(), (size_t)1);
  if (!p.checks.empty()) EXPECT_EQ(p.checks[0].title, std::string("T"));
  PreviousRun q;
  EXPECT(parse_previous_run(report(long_name), q, err));
  EXPECT_EQ(q.gpu_name, std::string(199, 'a'));
  for (char ch : p.gpu_name + p.version) EXPECT((unsigned char)ch >= 0x20 && ch != 0x7F);
}

static void test_compare_heat_lengths() {
  // A 6 s heat test against a 60 s one: the lower peak is "changed", not "better".
  PreviousRun old;
  std::string err;
  EXPECT(load_previous_run(GPUCHECK_SOURCE_DIR "/docs/real/rtx5050-laptop_quick-checkup.json", old, err));
  Report r;
  r.dev.name = "NVIDIA GeForce RTX 5050 Laptop GPU";
  r.dev.laptop = true;
  r.mode = "quick";
  SoakStats st;
  st.temp_start = 63;
  st.temp_max = 64;
  st.temp_end = 64;
  st.reason_samples = st.loaded_samples = 10;
  st.power_avg = 55;
  st.power_max = 60;
  st.sm_first = st.sm_last = 2817;
  SoakRun run;
  run.requested_s = 6;
  run.ran_s = 6;
  r.checks.push_back(eval_soak(st, run, r.dev, true));
  Comparison c = compare_runs(old, r);
  bool peak_changed = false, note = false;
  for (const auto& d : c.deltas) peak_changed |= d.key == "temp_max_c" && d.changed && d.verdict == 0;
  for (const auto& n : c.notes) note |= n.find("different lengths") != std::string::npos;
  EXPECT(peak_changed && note);
  EXPECT(c.better == 0);
}

static void test_compare_laptop_pcie() {
  // Today's real run against the 27 Nov report: 26.2 -> 17.4 GB/s on a laptop
  // whose PCIe speed ranged from 17.4 to 27.1 in the same mode.
  PreviousRun old;
  std::string err;
  EXPECT(load_previous_run(GPUCHECK_SOURCE_DIR "/docs/real/rtx5050-laptop_quick-checkup.json", old, err));
  Report r;
  r.dev.name = "NVIDIA GeForce RTX 5050 Laptop GPU";
  r.dev.laptop = true;
  r.dev.pcie_max_gen = 5;
  r.dev.pcie_max_width = 16;
  r.mode = "quick";
  PcieResult pr;
  pr.h2d_gbps = 17.4;
  pr.d2h_gbps = 14.5;
  pr.bytes = 256u << 20;
  pr.reps = 12;
  LinkObservation link;
  link.samples = 10;
  link.max_gen = 5;
  link.max_width = 8;
  r.checks.push_back(eval_pcie(pr, r.dev, link));
  EXPECT(r.checks[0].status == Status::Pass);
  Comparison c = compare_runs(old, r);
  EXPECT(c.worse == 0);
  bool changed = false, note = false;
  for (const auto& d : c.deltas) changed |= d.key == "h2d_gbps" && d.changed && d.verdict == 0;
  for (const auto& n : c.notes) note |= n.find("swings widely") != std::string::npos;
  EXPECT(changed && note);
  r.dev.laptop = false;  // a desktop keeps "worse"
  r.checks[0] = eval_pcie(pr, r.dev, link);
  Comparison dc = compare_runs(old, r);
  EXPECT(dc.worse == 2);
}

static void test_compare_power_limit() {
  PreviousRun old;
  std::string err;
  EXPECT(load_previous_run(GPUCHECK_SOURCE_DIR "/docs/real/rtx5050-laptop_quick-checkup.json", old, err));
  auto run_with = [&](double limit, bool laptop) {
    Report r;
    r.dev.name = "NVIDIA GeForce RTX 5050 Laptop GPU";
    r.dev.laptop = laptop;
    r.dev.power_limit_w = limit;
    r.dev.power_default_w = 35;
    r.mode = "quick";
    r.checks.push_back(eval_power_limit(r.dev));
    return compare_runs(old, r);
  };
  auto note_with = [](const Comparison& c, const char* text) {
    for (const auto& n : c.notes)
      if (n.find(text) != std::string::npos) return true;
    return false;
  };
  Comparison hybrid = run_with(55, true);  // the real Hybrid-mode run: 100 W -> 55 W
  const MetricDelta* pl = nullptr;
  for (const auto& md : hybrid.deltas)
    if (md.key == "power_limit_w") pl = &md;
  EXPECT(pl != nullptr);
  if (pl) {
    EXPECT(pl->before == 100 && pl->after == 55);
    EXPECT(pl->changed && pl->verdict == 0);  // neither better nor worse
  }
  EXPECT(hybrid.worse == 0);
  EXPECT(note_with(hybrid, "was 100 W in the earlier run and 55 W now"));
  EXPECT(note_with(hybrid, "Hybrid"));
  EXPECT(!note_with(run_with(100, true), "power limit"));
  EXPECT(!note_with(run_with(115, true), "power limit"));  // raised: nothing to explain
  EXPECT(note_with(run_with(55, false), "Afterburner"));
}

static void test_compare_warm_start() {
  PreviousRun old;
  std::string err;
  EXPECT(load_previous_run(GPUCHECK_SOURCE_DIR "/docs/real/rtx5050-laptop_quick-checkup.json", old, err));
  double start = -1;
  for (const auto& c : old.checks)
    for (const auto& m : c.metrics)
      if (c.id == "soak" && m.first == "temp_start_c") start = m.second;
  EXPECT(start == 63);  // read back from "63 C at start, 71 C max, 71 C at end"

  auto run_with = [&](int t_start, int t_max) {
    Report r;
    r.dev.name = "NVIDIA GeForce RTX 5050 Laptop GPU";
    r.mode = "quick";
    SoakStats st;
    st.temp_start = t_start;
    st.temp_max = t_max;
    st.temp_end = t_max;
    st.reason_samples = st.loaded_samples = 10;
    st.power_avg = 58;
    st.power_max = 68;
    st.sm_first = st.sm_last = 2766;
    SoakRun run;
    run.requested_s = 60;
    run.ran_s = 60;
    r.checks.push_back(eval_soak(st, run, r.dev, true));
    return compare_runs(old, r);
  };
  auto verdict = [](const Comparison& c, const char* key) {
    for (const auto& d : c.deltas)
      if (d.key == key) return d.changed ? (d.verdict < 0 ? "worse" : d.verdict > 0 ? "better" : "changed") : "same";
    return "missing";
  };
  auto noted = [](const Comparison& c) {
    for (const auto& n : c.notes)
      if (n.find("started at 77 C and the earlier one at 63 C") != std::string::npos) return true;
    return false;
  };
  Comparison warm = run_with(77, 80);  // 4 Dec: started hot, rose 3 C
  EXPECT_EQ(std::string(verdict(warm, "temp_max_c")), std::string("changed"));
  EXPECT_EQ(std::string(verdict(warm, "temp_start_c")), std::string("changed"));
  EXPECT(noted(warm));
  EXPECT_EQ(warm.worse, 0);
  Comparison same_start = run_with(64, 80);  // same start, 9 C hotter peak: a real change
  EXPECT_EQ(std::string(verdict(same_start, "temp_max_c")), std::string("worse"));
  EXPECT_EQ(same_start.worse, 1);
  Comparison hotter = run_with(70, 90);  // started 7 C warmer but peaked 19 C higher: still worse
  EXPECT_EQ(std::string(verdict(hotter, "temp_max_c")), std::string("worse"));
}

static void test_compare() {
  // A 0.1.4 report from real hardware: the numbers come back from its facts.
  PreviousRun old;
  std::string err;
  EXPECT(load_previous_run(GPUCHECK_SOURCE_DIR "/docs/real/rtx5050-laptop_quick-checkup.json", old, err));
  EXPECT_EQ(old.version, std::string("0.1.4"));
  EXPECT_EQ(old.file, std::string("rtx5050-laptop_quick-checkup.json"));
  auto value = [&](const char* id, const char* key) {
    for (const auto& c : old.checks)
      if (c.id == id)
        for (const auto& m : c.metrics)
          if (m.first == key) return m.second;
    return -999.0;
  };
  EXPECT(std::fabs(value("bandwidth", "copy_gbps") - 307) < 0.01);
  EXPECT(std::fabs(value("fp32", "tflops") - 14.04) < 0.001);
  EXPECT(std::fabs(value("pcie", "h2d_gbps") - 26.2) < 0.001);
  EXPECT(std::fabs(value("soak", "temp_max_c") - 71) < 0.01);
  EXPECT(std::fabs(value("soak", "sm_mhz_end") - 2817) < 0.01);
  EXPECT(std::fabs(value("soak", "hot_mismatches")) < 0.01);
  EXPECT(std::fabs(value("vram", "tested_gb") - 6.0) < 0.01);
  EXPECT(std::fabs(value("vram", "errors")) < 0.01);
  EXPECT(load_previous_run("/nonexistent/x.json", old, err) == false);
  PreviousRun bad;
  EXPECT(!parse_previous_run("{\"tool\":\"other\"}", bad, err));
  EXPECT(!parse_previous_run("not json", bad, err));

  // A 0.2.0 report compared with itself: nothing changed.
  Report a = sample_report();
  PreviousRun prev;
  EXPECT(parse_previous_run(render_json(a), prev, err));
  Comparison same = compare_runs(prev, a);
  EXPECT(same.present && !same.deltas.empty());
  EXPECT_EQ(same.worse, 0);
  EXPECT_EQ(same.better, 0);
  EXPECT(same.status_changes.empty());
  EXPECT(same.notes.empty());

  // Hotter and slower: worse. Small changes stay "about the same".
  Report b = sample_report();
  for (auto& c : b.checks)
    for (auto& m : c.metrics) {
      if (m.key == "temp_max_c") m.value = 80;      // +10 C
      if (m.key == "copy_gbps") m.value = 700;      // -12.5%
      if (m.key == "power_avg_w") m.value = 200;    // neither better nor worse
      if (m.key == "fan_max_pct") m.value = 65;     // +5 points, within tolerance
    }
  b.checks[0].status = Status::Warn;
  b.mode = "full";
  b.dev.uuid = "GPU-2";
  Comparison c = compare_runs(prev, b);
  EXPECT_EQ(c.worse, 2);
  EXPECT_EQ(c.better, 0);
  EXPECT_EQ(c.status_changes.size(), (size_t)1);
  EXPECT_EQ(c.notes.size(), (size_t)2);  // different card, different mode
  for (const auto& d : c.deltas) {
    if (d.key == "temp_max_c") {
      EXPECT(d.verdict < 0);
      EXPECT_EQ(format_metric_change(d), std::string("+10 C"));
    }
    if (d.key == "copy_gbps") EXPECT_EQ(format_metric_change(d), std::string("-12%"));
    if (d.key == "power_avg_w") EXPECT(d.changed && d.verdict == 0);
    if (d.key == "fan_max_pct") EXPECT(!d.changed);
  }
  b.comparison = c;
  std::string html = render_html(b);
  EXPECT(html.find("Compared with an earlier run") != std::string::npos);
  EXPECT(html.find("+10 C") != std::string::npos);
  std::string json = render_json(b);
  EXPECT(json.find("\"comparison\":") != std::string::npos);
  EXPECT(json.find("\"change\":\"worse\"") != std::string::npos);
  JsonValue jv;
  EXPECT(json_parse(json, jv, err));  // the writer's output is valid JSON
  EXPECT(format_metric_value(14.04, "TFLOPS", 2) == "14.04 TFLOPS");
  EXPECT(std::fabs(value("soak", "ran_s") - 60) < 0.01);  // legacy "Duration 1:00"

  // Planted VRAM errors (--inject-vram-errors) are not compared as a health change.
  Report inj = sample_report();
  inj.fault_injection = true;
  VramRunResult vr;
  vr.bytes_tested = 1ull << 30;
  vr.total_errors = 25;
  inj.checks.push_back(eval_vram(vr, inj.dev, false, 0));
  PreviousRun pinj;
  EXPECT(parse_previous_run(render_json(inj), pinj, err));
  Report clean = sample_report();
  vr.total_errors = 0;
  clean.checks.push_back(eval_vram(vr, clean.dev, false, 0));
  Comparison ci = compare_runs(pinj, clean);
  EXPECT(ci.status_changes.empty());
  EXPECT_EQ(ci.better, 0);
  for (const auto& d : ci.deltas) EXPECT(d.key != "errors");
  EXPECT(!ci.notes.empty());

  // A different mode only matters when there are heat-test numbers to compare.
  Report nosoak = sample_report();
  nosoak.mode = "quick (custom)";
  nosoak.checks.pop_back();  // the heat test was skipped
  Comparison cn = compare_runs(prev, nosoak);
  for (const auto& n : cn.notes) EXPECT(n.find("Heat-test numbers") == std::string::npos);

  // Heat tests of different lengths get a note.
  Report shorter = sample_report();
  for (auto& ch : shorter.checks)
    for (auto& m : ch.metrics)
      if (m.key == "ran_s") m.value = 10;
  Comparison cl = compare_runs(prev, shorter);
  bool noted = false;
  for (const auto& n : cl.notes) noted |= n.find("different lengths") != std::string::npos;
  EXPECT(noted);
  EXPECT(format_metric_value(12, "%", 0) == "12%");
}

int main() {
  struct {
    const char* name;
    void (*fn)();
  } tests[] = {
      {"patterns", test_patterns},
      {"verify word logic", test_verify_word_logic},
      {"FMA exactness math", test_fma_exactness_math},
      {"tensor exactness math", test_tensor_math},
      {"simulated VRAM + fault injection", test_sim_vram_fault_injection},
      {"simulated compute faults", test_sim_compute_faults},
      {"thresholds", test_thresholds},
      {"memory error counters", test_mem_error_counters},
      {"heat test", test_soak},
      {"power source", test_power_source},
      {"verdict", test_verdict},
      {"event log XML", test_event_xml},
      {"escaping and reports", test_escaping_and_reports},
      {"options", test_options},
      {"card identity", test_gpu_identity},
      {"JSON reader", test_json_reader},
      {"compare runs", test_compare},
      {"hot spot", test_hotspot},
      {"compare: warm start", test_compare_warm_start},
      {"compare: power limit", test_compare_power_limit},
      {"heat-test load", test_heat_load},
      {"compare: laptop PCIe", test_compare_laptop_pcie},
      {"compare: hostile report", test_compare_hostile_report},
      {"compare: heat-test lengths", test_compare_heat_lengths},
  };
  for (const auto& t : tests) {
    int before = g_fail;
    t.fn();
    std::printf("%s %s\n", g_fail == before ? "ok  " : "FAIL", t.name);
  }
  std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
