#include "telemetry.h"

namespace gc {

void Sampler::start(int period_ms) {
  stop();
  if (!tel_.available()) return;
  period_ms_ = period_ms < 50 ? 50 : period_ms;
  {
    std::lock_guard<std::mutex> lk(mu_);
    samples_.clear();
  }
  t0_ = std::chrono::steady_clock::now();
  run_ = true;
  th_ = std::thread([this] { loop(); });
}

std::vector<TelemetrySample> Sampler::stop() {
  if (run_.exchange(false)) cv_.notify_all();
  if (th_.joinable()) th_.join();
  std::lock_guard<std::mutex> lk(mu_);
  return samples_;
}

bool Sampler::latest(TelemetrySample& out) const {
  std::lock_guard<std::mutex> lk(mu_);
  if (samples_.empty()) return false;
  out = samples_.back();
  return true;
}

void Sampler::loop() {
  while (run_) {
    TelemetrySample s = tel_.sample();
    s.t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
    std::unique_lock<std::mutex> lk(mu_);
    samples_.push_back(s);
    cv_.wait_for(lk, std::chrono::milliseconds(period_ms_), [this] { return !run_.load(); });
  }
}

}  // namespace gc
