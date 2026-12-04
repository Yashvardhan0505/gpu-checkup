// A table of GeForce models and the hardware each one really has, so the
// checkup can tell when a card's name does not match its chip (a rebadged or
// VBIOS-flashed "fake" card) and judge results against the model's reference
// numbers. Everything here comes from CUDA (no NVML needed) except the memory
// clock used for the bandwidth comparison.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gc {

struct GpuVariant {
  int sms;          // streaming multiprocessors
  int bus_bits;     // memory bus width
  int vram_gb;      // nominal memory size as sold
  double ref_gbps;  // reference memory bandwidth, 0 = not listed
};

struct GpuModel {
  const char* key;      // normalized name, e.g. "rtx 3060 ti"
  const char* display;  // "GeForce RTX 3060 Ti"
  bool laptop;
  int cc_major, cc_minor;
  std::vector<GpuVariant> variants;  // every configuration the model shipped in
};

// "NVIDIA GeForce RTX 3060 Laptop GPU" -> "rtx 3060". Drops the vendor and
// brand, form-factor words and memory-size tags such as "12GB".
std::string normalize_gpu_name(const std::string& name);

// The model whose key equals the normalized name, preferring the given form
// factor. nullptr when the model is not in the table.
const GpuModel* find_gpu_model(const std::string& name, bool laptop);

const std::vector<GpuModel>& gpu_models();

// True when a card reporting total_bytes was sold as a vram_gb card. CUDA
// reports slightly less than the nominal size (firmware reserves some).
bool vram_matches_nominal(uint64_t total_bytes, int vram_gb);

}  // namespace gc
