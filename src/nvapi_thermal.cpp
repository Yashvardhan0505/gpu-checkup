#include "nvapi_thermal.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#ifndef LOAD_LIBRARY_SEARCH_SYSTEM32
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x00000800
#endif
#endif

namespace gc {

ThermalLayout thermal_layout_for(int cc_major, int cc_minor) {
  ThermalLayout l;
  const int cc = cc_major * 10 + cc_minor;
  if (cc_major == 10 || cc_major == 12) {  // Blackwell
    l.mem_index = 2;
    l.note = "NVIDIA hides the hot-spot sensor on RTX 50 (Blackwell) GPUs, so the driver does not report it. "
             "HWiNFO and HWMonitor read it by lower-level means that gpu-checkup does not use.";
  } else if (cc == 89) {  // Ada (RTX 40)
    l.hotspot_index = 1;
    l.mem_index = 7;
  } else if (cc == 75 || cc_major == 8) {  // Turing (RTX 20, GTX 16), Ampere (RTX 30)
    l.hotspot_index = 1;
    l.mem_index = 9;
  } else {
    l.note = "The driver does not report a hot-spot temperature for this GPU generation.";
  }
  return l;
}

bool plausible_hotspot(double hot_c, int edge_c) {
  if (!(hot_c >= 15.0 && hot_c <= 125.0)) return false;
  // The hot spot is the hottest point on the die, so it reads at or above the
  // edge sensor; a value far below or far above means the layout is wrong.
  if (edge_c >= 0 && (hot_c < edge_c - 3.0 || hot_c > edge_c + 50.0)) return false;
  return true;
}

bool plausible_mem_junction(double mem_c) { return mem_c >= 15.0 && mem_c <= 125.0; }

#ifdef _WIN32

namespace {

// NVAPI is reached through nvapi_QueryInterface with fixed function ids, the same
// way NVIDIA's own static nvapi.lib does it. These ids and the sensor structure
// match LibreHardwareMonitor's NvApi.cs.
constexpr unsigned kNvInitialize = 0x0150E828u;
constexpr unsigned kNvEnumPhysicalGPUs = 0xE5AC921Fu;
constexpr unsigned kNvGetBusId = 0x1BE0B8E5u;
constexpr unsigned kNvThermalGetSensors = 0x65FE3AADu;
constexpr int kMaxGpus = 64;

struct NvThermalSensors {
  unsigned version;
  unsigned mask;
  int reserved[8];
  int temps[32];  // 1/256 C
};
static_assert(sizeof(NvThermalSensors) == 168, "NVAPI thermal sensor struct layout");

typedef void* (*QueryInterfaceFn)(unsigned);
typedef int (*InitializeFn)();
typedef int (*EnumPhysicalGPUsFn)(void** handles, unsigned* count);
typedef int (*GetBusIdFn)(void* gpu, unsigned* bus);
typedef int (*ThermalGetSensorsFn)(void* gpu, NvThermalSensors* s);

using AnyFn = void (*)();

int bus_number(const std::string& pci_bus_id) {  // "0000:01:00.0" -> 1
  size_t a = pci_bus_id.find(':');
  if (a == std::string::npos) return -1;
  size_t b = pci_bus_id.find(':', a + 1);
  if (b == std::string::npos) return -1;
  std::string hex = pci_bus_id.substr(a + 1, b - a - 1);
  if (hex.empty()) return -1;
  char* end = nullptr;
  long v = std::strtol(hex.c_str(), &end, 16);
  return (end && *end == '\0') ? (int)v : -1;
}

}  // namespace

struct NvapiThermal::Impl {
  HMODULE lib = nullptr;
  void* gpu = nullptr;
  ThermalGetSensorsFn get = nullptr;
  unsigned version = 0;
  unsigned mask = 0;
  int count = 0;  // sensors filled in (bits in mask)

  ~Impl() {
    if (lib) FreeLibrary(lib);
  }

  template <typename F>
  F fn(QueryInterfaceFn q, unsigned id) {
    return reinterpret_cast<F>(reinterpret_cast<AnyFn>(q(id)));
  }

  bool call(unsigned m, NvThermalSensors& s) {
    std::memset(&s, 0, sizeof(s));
    s.version = version;
    s.mask = m;
    return get(gpu, &s) == 0;
  }

  // Returns "" on success, or why the sensors cannot be read.
  std::string open(const DeviceInfo& d) {
    lib = LoadLibraryExA(sizeof(void*) == 8 ? "nvapi64.dll" : "nvapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return "NVAPI (part of the NVIDIA driver) was not found.";
    QueryInterfaceFn q = reinterpret_cast<QueryInterfaceFn>(
        reinterpret_cast<AnyFn>(GetProcAddress(lib, "nvapi_QueryInterface")));
    if (!q) return "NVAPI has no query interface.";
    InitializeFn init = fn<InitializeFn>(q, kNvInitialize);
    EnumPhysicalGPUsFn enum_gpus = fn<EnumPhysicalGPUsFn>(q, kNvEnumPhysicalGPUs);
    GetBusIdFn bus_id = fn<GetBusIdFn>(q, kNvGetBusId);
    get = fn<ThermalGetSensorsFn>(q, kNvThermalGetSensors);
    if (!init || !enum_gpus || !get) return "This driver's NVAPI does not offer the sensor call.";
    if (init() != 0) return "NVAPI failed to start.";
    void* handles[kMaxGpus] = {nullptr};
    unsigned n = 0;
    if (enum_gpus(handles, &n) != 0 || n == 0) return "NVAPI found no GPU.";
    if (n > (unsigned)kMaxGpus) n = kMaxGpus;
    const int want = bus_number(d.pci_bus_id);
    for (unsigned i = 0; i < n && !gpu; ++i) {
      unsigned b = 0;
      if (bus_id && want >= 0 && bus_id(handles[i], &b) == 0 && (int)b == want) gpu = handles[i];
    }
    if (!gpu && n == 1) gpu = handles[0];
    if (!gpu) return "Could not match the GPU in NVAPI.";

    // Structure version 2 is current; fall back to 1 on older drivers.
    NvThermalSensors s;
    for (unsigned ver : {2u, 1u}) {
      version = (unsigned)sizeof(NvThermalSensors) | (ver << 16);
      if (call(1u, s)) break;
      version = 0;
    }
    if (!version) return "The driver does not report extra temperature sensors for this GPU.";
    // Find how many sensors there are: ask for one more bit at a time until the
    // driver refuses, then ask for every bit below that.
    count = 0;
    for (int bit = 0; bit < 32; ++bit) {
      if (!call(1u << bit, s)) break;
      count = bit + 1;
    }
    mask = count >= 32 ? 0xFFFFFFFFu : ((1u << count) - 1u);
    return "";
  }

  bool read(NvThermalSensors& s) { return gpu && get && mask && call(mask, s); }
};

NvapiThermal::NvapiThermal() : impl_(new Impl()) {}
NvapiThermal::~NvapiThermal() = default;

void NvapiThermal::open(DeviceInfo& d, int edge_c) {
  std::lock_guard<std::mutex> lk(mu_);
  ThermalLayout l = thermal_layout_for(d.cc_major, d.cc_minor);
  std::string why = impl_->open(d);
  if (!why.empty()) {
    d.thermal_note = l.note.empty() ? why : l.note;
    return;
  }
  NvThermalSensors s;
  if (!impl_->read(s)) {
    d.thermal_note = l.note.empty() ? "The driver did not return any sensor values." : l.note;
    return;
  }
  std::string raw = fmt("mask 0x%x:", impl_->mask);
  for (int i = 0; i < impl_->count; ++i) raw += fmt(" %.1f", s.temps[i] / 256.0);
  d.thermal_raw = raw;
  // A sensor reads 0 when it is missing (memory junction on GDDR6) or not awake
  // yet; keep reading those, as every sample is range-checked. A non-zero value
  // that fails the range check means the layout is wrong for this GPU: skip it.
  auto value = [&](int idx) { return (idx >= 0 && idx < impl_->count) ? s.temps[idx] / 256.0 : -1.0; };
  double hot = value(l.hotspot_index), mem = value(l.mem_index);
  if (l.hotspot_index >= 0 && (hot == 0.0 || plausible_hotspot(hot, edge_c))) hot_idx_ = l.hotspot_index;
  if (l.mem_index >= 0 && (mem == 0.0 || plausible_mem_junction(mem))) mem_idx_ = l.mem_index;
  d.hotspot_sensor = hot_idx_ >= 0;
  d.mem_junction_sensor = mem_idx_ >= 0 && plausible_mem_junction(mem);
  if (!d.hotspot_sensor)
    d.thermal_note = !l.note.empty() ? l.note
                                      : "The driver's sensor values did not look like a hot-spot temperature, so "
                                        "they are not used.";
}

void NvapiThermal::read(int edge_c, int& hotspot_c, int& mem_junction_c) {
  std::lock_guard<std::mutex> lk(mu_);
  NvThermalSensors s;
  if (!ready() || !impl_->read(s)) return;
  if (hot_idx_ >= 0) {
    double v = s.temps[hot_idx_] / 256.0;
    if (plausible_hotspot(v, edge_c)) hotspot_c = (int)std::lround(v);
  }
  if (mem_idx_ >= 0) {
    double v = s.temps[mem_idx_] / 256.0;
    if (plausible_mem_junction(v)) mem_junction_c = (int)std::lround(v);
  }
}

#else  // not Windows

struct NvapiThermal::Impl {};

NvapiThermal::NvapiThermal() : impl_(new Impl()) {}
NvapiThermal::~NvapiThermal() = default;

void NvapiThermal::open(DeviceInfo& d, int) {
  d.thermal_note = "The hot-spot and memory temperatures come from NVIDIA's Windows driver interface (NVAPI), so "
                   "they are only read on Windows.";
}

void NvapiThermal::read(int, int&, int&) {}

#endif

}  // namespace gc
