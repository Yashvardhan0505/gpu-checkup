// Telemetry: temperatures, clocks, power, throttle reasons and error counters.
// The real implementation loads NVML (nvml.dll / libnvidia-ml.so) at run time,
// so the tool still runs (with fewer checks) when NVML is missing.
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "common.h"

namespace gc {

class Telemetry {
 public:
  virtual ~Telemetry() = default;
  virtual bool available() const = 0;
  virtual std::string status_text() const = 0;  // "NVML 12.581.29" or why it is unavailable
  // Pick the NVML device that matches the CUDA device (PCI bus id, then UUID).
  virtual bool bind(const DeviceInfo& cuda_info) = 0;
  virtual void fill_static(DeviceInfo& info) = 0;
  virtual TelemetrySample sample() = 0;
  virtual ErrorCounters counters() = 0;
};

std::unique_ptr<Telemetry> make_nvml_telemetry();
std::unique_ptr<Telemetry> make_sim_telemetry();

// Samples a Telemetry source on a background thread.
class Sampler {
 public:
  explicit Sampler(Telemetry& t) : tel_(t) {}
  ~Sampler() { stop(); }
  Sampler(const Sampler&) = delete;
  Sampler& operator=(const Sampler&) = delete;

  void start(int period_ms);
  std::vector<TelemetrySample> stop();
  bool latest(TelemetrySample& out) const;

 private:
  void loop();
  Telemetry& tel_;
  std::thread th_;
  std::atomic<bool> run_{false};
  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::vector<TelemetrySample> samples_;
  int period_ms_ = 500;
  std::chrono::steady_clock::time_point t0_;
};

}  // namespace gc
