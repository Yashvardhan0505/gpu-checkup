// The GPU test backend interface. backend_cuda.cu implements it on a real
// NVIDIA GPU; backend_sim.cpp implements it on the CPU so the tool can be
// developed and tested without a GPU (--simulate).
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "common.h"
#include "kernels_common.h"

namespace gc {

struct PcieResult {
  double h2d_gbps = 0;  // best of `trials` runs
  double d2h_gbps = 0;
  size_t bytes = 0;
  int reps = 0;    // transfers per run
  int trials = 1;  // timed runs per direction
  std::vector<double> h2d_runs, d2h_runs;  // every timed run, in order
  double warmup_s = 0;                     // untimed transfers before the timed runs
};

struct BandwidthResult {
  double copy_gbps = 0;  // (read + write bytes) / time
  size_t bytes = 0;      // size of each buffer
  int reps = 0;
};

struct FlopsResult {
  double tflops = 0;
  double seconds = 0;
  int launches = 0;
  double ms_per_launch = 0;
};

struct ExactResult {
  bool ran = false;
  std::string not_run_reason;
  int units = 0;     // blocks (FMA test) or warps (tensor test)
  int sms_seen = 0;  // distinct SM ids that ran at least one unit
  long long values_checked = 0;
  long long mismatches = 0;
  int bad_units = 0;
  std::vector<unsigned> bad_smids;
  std::string first_mismatch;
};

class Backend {
 public:
  virtual ~Backend() = default;

  virtual std::string name() const = 0;
  virtual bool simulated() const = 0;

  virtual int device_count(std::string& err) = 0;
  virtual std::string device_name(int index) = 0;
  virtual bool open(int index, DeviceInfo& info, std::string& err) = 0;

  // false after a sticky GPU error (the CUDA context is unusable)
  virtual bool healthy() const = 0;
  virtual uint64_t free_memory() = 0;

  // Tests. Errors are reported by throwing std::runtime_error.
  virtual PcieResult pcie_bandwidth(size_t bytes, int reps) = 0;
  virtual BandwidthResult mem_bandwidth(size_t bytes, int reps) = 0;
  // Returns an iteration count whose launch takes about target_ms_per_launch.
  virtual int fp32_calibrate(double target_ms_per_launch) = 0;
  virtual FlopsResult fp32_run(int iters, int launches) = 0;
  virtual ExactResult fma_exactness(uint32_t seed) = 0;
  virtual ExactResult tensor_exactness(uint32_t seed) = 0;

  // VRAM test region. Words are 32-bit and indexed across all chunks.
  virtual uint64_t vram_allocate(uint64_t target_bytes) = 0;  // returns bytes allocated
  virtual void vram_fill(const PatternParams& p, bool invert) = 0;
  // Adds this pass's errors into `accum`; returns the number found in this pass.
  virtual unsigned long long vram_verify(const PatternParams& p, bool invert, bool write_complement,
                                         VramErrorState& accum) = 0;
  // Flips one bit in `count` distinct random words (fault injection).
  virtual int vram_inject_errors(int count, uint32_t seed) = 0;
  virtual void vram_release() = 0;

  // Heat test. stress_step() runs one load step (about target_ms) and blocks.
  // The heavy load keeps the tensor cores, FP32 units and memory busy at once; the
  // light one (0.2.0 and older) is an FMA launch plus a memory sweep. Returns
  // whether the heavy load is in use.
  virtual bool stress_prepare(double target_ms, bool heavy) = 0;
  virtual double stress_step() = 0;  // returns milliseconds
  virtual void stress_release() = 0;
};

std::unique_ptr<Backend> make_cuda_backend();  // nullptr when built without CUDA
std::unique_ptr<Backend> make_sim_backend();

// Merges one pass's device-side error state into a running total.
void merge_vram_errors(VramErrorState& accum, const VramErrorState& pass);

}  // namespace gc
