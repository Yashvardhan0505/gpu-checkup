// Hot-spot and memory-junction temperatures.
//
// NVML only reports one GPU temperature: the "edge" sensor. The hottest point on
// the die (the hot spot) and the memory chips' junction temperature are only
// exposed on Windows, through an undocumented NVAPI call
// (NvAPI_GPU_ThermalGetSensors). HWiNFO, GPU-Z and LibreHardwareMonitor use the
// same call. The sensor layout differs by GPU generation and is not documented,
// so every value is range-checked before it is used, and the raw values are kept
// in the JSON report so new layouts can be worked out.
//
// NVIDIA hides the hot spot on RTX 50 (Blackwell) GPUs; only the memory junction
// is read there.
#pragma once

#include <memory>
#include <mutex>
#include <string>

#include "common.h"

namespace gc {

// Where each sensor sits in the NVAPI temperature array for a GPU generation.
struct ThermalLayout {
  int hotspot_index = -1;  // -1: not available
  int mem_index = -1;
  std::string note;        // why the hot spot is not available, if it is not
};
ThermalLayout thermal_layout_for(int cc_major, int cc_minor);

// Range checks. edge_c < 0 means the edge temperature is unknown.
bool plausible_hotspot(double hot_c, int edge_c);
bool plausible_mem_junction(double mem_c);

class NvapiThermal {
 public:
  NvapiThermal();
  ~NvapiThermal();
  NvapiThermal(const NvapiThermal&) = delete;
  NvapiThermal& operator=(const NvapiThermal&) = delete;

  // Finds the GPU (by PCI bus) and works out which sensors it reports. Fills
  // d.hotspot_sensor, d.mem_junction_sensor, d.thermal_note and d.thermal_raw.
  void open(DeviceInfo& d, int edge_c);
  bool ready() const { return hot_idx_ >= 0 || mem_idx_ >= 0; }
  // Reads both sensors; leaves -1 where a value is missing or implausible.
  void read(int edge_c, int& hotspot_c, int& mem_junction_c);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::mutex mu_;
  int hot_idx_ = -1, mem_idx_ = -1;
};

}  // namespace gc
