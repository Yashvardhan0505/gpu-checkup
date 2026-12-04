// NVML telemetry, loaded at run time.
//
// We declare the handful of NVML entry points we need ourselves instead of
// including nvml.h, and resolve them with GetProcAddress/dlsym. That keeps the
// executable free of a link-time dependency on nvml.lib, lets it run on drivers
// that lack newer functions, and means the build does not care which nvml.h
// version the CUDA Toolkit ships. All signatures below match the public NVML API.
#include <chrono>
#include <cstring>
#include <string>

#include "nvapi_thermal.h"
#include "telemetry.h"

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
#else
#include <dlfcn.h>
#endif

namespace gc {
namespace {

typedef int nvmlReturn_t;
typedef struct nvmlDevice_st* nvmlDevice_t;
struct nvmlUtilization_t {
  unsigned int gpu;
  unsigned int memory;
};

constexpr nvmlReturn_t NVML_SUCCESS = 0;
constexpr int NVML_TEMPERATURE_GPU = 0;
constexpr int NVML_TEMPERATURE_THRESHOLD_SHUTDOWN = 0;
constexpr int NVML_TEMPERATURE_THRESHOLD_SLOWDOWN = 1;
constexpr int NVML_TEMPERATURE_THRESHOLD_GPU_MAX = 3;
constexpr int NVML_CLOCK_SM = 1;
constexpr int NVML_CLOCK_MEM = 2;
constexpr int NVML_MEMORY_ERROR_TYPE_CORRECTED = 0;
constexpr int NVML_MEMORY_ERROR_TYPE_UNCORRECTED = 1;
constexpr int NVML_VOLATILE_ECC = 0;
constexpr int NVML_AGGREGATE_ECC = 1;
constexpr int NVML_RETIRE_MULTIPLE_SBE = 0;
constexpr int NVML_RETIRE_DBE = 1;

struct NvmlApi {
  nvmlReturn_t (*Init)() = nullptr;
  nvmlReturn_t (*Shutdown)() = nullptr;
  const char* (*ErrorString)(nvmlReturn_t) = nullptr;
  nvmlReturn_t (*SystemGetDriverVersion)(char*, unsigned int) = nullptr;
  nvmlReturn_t (*SystemGetNVMLVersion)(char*, unsigned int) = nullptr;
  nvmlReturn_t (*DeviceGetCount)(unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetHandleByIndex)(unsigned int, nvmlDevice_t*) = nullptr;
  nvmlReturn_t (*DeviceGetHandleByPciBusId)(const char*, nvmlDevice_t*) = nullptr;
  nvmlReturn_t (*DeviceGetHandleByUUID)(const char*, nvmlDevice_t*) = nullptr;
  nvmlReturn_t (*DeviceGetName)(nvmlDevice_t, char*, unsigned int) = nullptr;
  nvmlReturn_t (*DeviceGetVbiosVersion)(nvmlDevice_t, char*, unsigned int) = nullptr;
  nvmlReturn_t (*DeviceGetTemperature)(nvmlDevice_t, int, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetTemperatureThreshold)(nvmlDevice_t, int, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetFanSpeed)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetNumFans)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetPowerUsage)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetPowerManagementLimit)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetPowerManagementDefaultLimit)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetPowerManagementLimitConstraints)(nvmlDevice_t, unsigned int*,
                                                           unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetEnforcedPowerLimit)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetClockInfo)(nvmlDevice_t, int, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetMaxClockInfo)(nvmlDevice_t, int, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetClockReasons)(nvmlDevice_t, unsigned long long*) = nullptr;
  nvmlReturn_t (*DeviceGetCurrPcieLinkGeneration)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetCurrPcieLinkWidth)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetMaxPcieLinkGeneration)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetMaxPcieLinkWidth)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetGpuMaxPcieLinkGeneration)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetPcieReplayCounter)(nvmlDevice_t, unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetUtilizationRates)(nvmlDevice_t, nvmlUtilization_t*) = nullptr;
  nvmlReturn_t (*DeviceGetDriverModel)(nvmlDevice_t, int*, int*) = nullptr;
  nvmlReturn_t (*DeviceGetDisplayActive)(nvmlDevice_t, int*) = nullptr;
  nvmlReturn_t (*DeviceGetEccMode)(nvmlDevice_t, int*, int*) = nullptr;
  nvmlReturn_t (*DeviceGetTotalEccErrors)(nvmlDevice_t, int, int, unsigned long long*) = nullptr;
  nvmlReturn_t (*DeviceGetRetiredPages)(nvmlDevice_t, int, unsigned int*,
                                        unsigned long long*) = nullptr;
  nvmlReturn_t (*DeviceGetRetiredPagesPendingStatus)(nvmlDevice_t, int*) = nullptr;
  nvmlReturn_t (*DeviceGetRemappedRows)(nvmlDevice_t, unsigned int*, unsigned int*, unsigned int*,
                                        unsigned int*) = nullptr;
  nvmlReturn_t (*DeviceGetMemoryBusWidth)(nvmlDevice_t, unsigned int*) = nullptr;
};

class NvmlTelemetry : public Telemetry {
 public:
  NvmlTelemetry() { load(); }
  ~NvmlTelemetry() override {
    if (initialized_ && api_.Shutdown) api_.Shutdown();
#ifdef _WIN32
    if (lib_) FreeLibrary((HMODULE)lib_);
#else
    if (lib_) dlclose(lib_);
#endif
  }

  bool available() const override { return initialized_; }
  std::string status_text() const override { return status_; }

  bool bind(const DeviceInfo& info) override {
    if (!initialized_) return false;
    nvmlDevice_t d = nullptr;
    if (api_.DeviceGetHandleByPciBusId && !info.pci_bus_id.empty()) {
      if (api_.DeviceGetHandleByPciBusId(info.pci_bus_id.c_str(), &d) == NVML_SUCCESS) {
        dev_ = d;
        return true;
      }
      // NVML also accepts an 8-digit PCI domain.
      std::string id8 = "0000" + info.pci_bus_id;
      if (info.pci_bus_id.size() == 12 &&
          api_.DeviceGetHandleByPciBusId(id8.c_str(), &d) == NVML_SUCCESS) {
        dev_ = d;
        return true;
      }
    }
    if (api_.DeviceGetHandleByUUID && !info.uuid.empty()) {
      if (api_.DeviceGetHandleByUUID(info.uuid.c_str(), &d) == NVML_SUCCESS) {
        dev_ = d;
        return true;
      }
    }
    unsigned int n = 0;
    if (api_.DeviceGetCount && api_.DeviceGetCount(&n) == NVML_SUCCESS && n == 1 &&
        api_.DeviceGetHandleByIndex && api_.DeviceGetHandleByIndex(0, &d) == NVML_SUCCESS) {
      dev_ = d;
      return true;
    }
    status_ += " (could not match the CUDA device)";
    return false;
  }

  void fill_static(DeviceInfo& info) override {
    if (!dev_) return;
    info.nvml = true;
    char buf[256];
    if (api_.SystemGetDriverVersion &&
        api_.SystemGetDriverVersion(buf, sizeof(buf)) == NVML_SUCCESS)
      info.driver_version = buf;
    if (api_.DeviceGetVbiosVersion && api_.DeviceGetVbiosVersion(dev_, buf, sizeof(buf)) == NVML_SUCCESS)
      info.vbios = buf;
    unsigned int v = 0, v2 = 0;
    if (api_.DeviceGetMaxClockInfo) {
      if (api_.DeviceGetMaxClockInfo(dev_, NVML_CLOCK_SM, &v) == NVML_SUCCESS) info.max_sm_mhz = (int)v;
      if (api_.DeviceGetMaxClockInfo(dev_, NVML_CLOCK_MEM, &v) == NVML_SUCCESS) info.max_mem_mhz = (int)v;
    }
    if (get(api_.DeviceGetMaxPcieLinkGeneration, v)) info.pcie_max_gen = (int)v;
    if (get(api_.DeviceGetMaxPcieLinkWidth, v)) info.pcie_max_width = (int)v;
    if (get(api_.DeviceGetGpuMaxPcieLinkGeneration, v)) info.pcie_gpu_max_gen = (int)v;
    if (get(api_.DeviceGetPowerManagementLimit, v)) info.power_limit_w = v / 1000.0;
    else if (get(api_.DeviceGetEnforcedPowerLimit, v)) info.power_limit_w = v / 1000.0;
    if (get(api_.DeviceGetPowerManagementDefaultLimit, v)) info.power_default_w = v / 1000.0;
    if (api_.DeviceGetPowerManagementLimitConstraints &&
        api_.DeviceGetPowerManagementLimitConstraints(dev_, &v, &v2) == NVML_SUCCESS) {
      info.power_min_w = v / 1000.0;
      info.power_max_w = v2 / 1000.0;
    }
    if (api_.DeviceGetTemperatureThreshold) {
      if (api_.DeviceGetTemperatureThreshold(dev_, NVML_TEMPERATURE_THRESHOLD_SLOWDOWN, &v) == NVML_SUCCESS)
        info.temp_slowdown_c = (int)v;
      if (api_.DeviceGetTemperatureThreshold(dev_, NVML_TEMPERATURE_THRESHOLD_SHUTDOWN, &v) == NVML_SUCCESS)
        info.temp_shutdown_c = (int)v;
      if (api_.DeviceGetTemperatureThreshold(dev_, NVML_TEMPERATURE_THRESHOLD_GPU_MAX, &v) == NVML_SUCCESS)
        info.temp_gpu_max_c = (int)v;
    }
    int cur = -1, pend = -1;
    if (api_.DeviceGetDriverModel && api_.DeviceGetDriverModel(dev_, &cur, &pend) == NVML_SUCCESS)
      info.driver_model = cur;
    int act = -1;
    if (api_.DeviceGetDisplayActive && api_.DeviceGetDisplayActive(dev_, &act) == NVML_SUCCESS)
      info.display_active = act;
    if (get(api_.DeviceGetNumFans, v)) info.num_fans = (int)v;
    if (info.bus_width_bits <= 0 && get(api_.DeviceGetMemoryBusWidth, v)) info.bus_width_bits = (int)v;
    int edge = -1;
    if (api_.DeviceGetTemperature && api_.DeviceGetTemperature(dev_, NVML_TEMPERATURE_GPU, &v) == NVML_SUCCESS)
      edge = (int)v;
    thermal_.open(info, edge);
  }

  TelemetrySample sample() override {
    TelemetrySample s;
    if (!dev_) return s;
    unsigned int v = 0;
    if (api_.DeviceGetTemperature &&
        api_.DeviceGetTemperature(dev_, NVML_TEMPERATURE_GPU, &v) == NVML_SUCCESS)
      s.temp_c = (int)v;
    if (api_.DeviceGetClockInfo) {
      if (api_.DeviceGetClockInfo(dev_, NVML_CLOCK_SM, &v) == NVML_SUCCESS) s.sm_mhz = (int)v;
      if (api_.DeviceGetClockInfo(dev_, NVML_CLOCK_MEM, &v) == NVML_SUCCESS) s.mem_mhz = (int)v;
    }
    if (get(api_.DeviceGetPowerUsage, v)) s.power_w = v / 1000.0;
    if (get(api_.DeviceGetFanSpeed, v)) s.fan_pct = (int)v;
    unsigned long long r = 0;
    if (api_.DeviceGetClockReasons && api_.DeviceGetClockReasons(dev_, &r) == NVML_SUCCESS)
      s.reasons = (long long)r;
    nvmlUtilization_t u{0, 0};
    if (api_.DeviceGetUtilizationRates && api_.DeviceGetUtilizationRates(dev_, &u) == NVML_SUCCESS)
      s.util_pct = (int)u.gpu;
    if (get(api_.DeviceGetCurrPcieLinkGeneration, v)) s.pcie_gen = (int)v;
    if (get(api_.DeviceGetCurrPcieLinkWidth, v)) s.pcie_width = (int)v;
    // NVAPI's sensor call is slower than NVML's; the short tests sample every 20-50 ms
    // for clocks and link state, so the extra sensors are read at most every 400 ms.
    if (thermal_.ready()) {
      auto now = std::chrono::steady_clock::now();
      if (!thermal_read_ || now - thermal_at_ >= std::chrono::milliseconds(400)) {
        last_hot_ = last_mem_ = -1;
        thermal_.read(s.temp_c, last_hot_, last_mem_);
        thermal_at_ = now;
        thermal_read_ = true;
      }
      s.hotspot_c = last_hot_;
      s.mem_junction_c = last_mem_;
    }
    return s;
  }

  ErrorCounters counters() override {
    ErrorCounters c;
    if (!dev_) return c;
    int cur = 0, pend = 0;
    if (api_.DeviceGetEccMode && api_.DeviceGetEccMode(dev_, &cur, &pend) == NVML_SUCCESS) {
      c.ecc_supported = true;
      c.ecc_enabled = (cur == 1);
      if (c.ecc_enabled && api_.DeviceGetTotalEccErrors) {
        unsigned long long n = 0;
        if (api_.DeviceGetTotalEccErrors(dev_, NVML_MEMORY_ERROR_TYPE_CORRECTED, NVML_VOLATILE_ECC, &n) == NVML_SUCCESS)
          c.ecc_corr_volatile = (long long)n;
        if (api_.DeviceGetTotalEccErrors(dev_, NVML_MEMORY_ERROR_TYPE_UNCORRECTED, NVML_VOLATILE_ECC, &n) == NVML_SUCCESS)
          c.ecc_uncorr_volatile = (long long)n;
        if (api_.DeviceGetTotalEccErrors(dev_, NVML_MEMORY_ERROR_TYPE_CORRECTED, NVML_AGGREGATE_ECC, &n) == NVML_SUCCESS)
          c.ecc_corr_aggregate = (long long)n;
        if (api_.DeviceGetTotalEccErrors(dev_, NVML_MEMORY_ERROR_TYPE_UNCORRECTED, NVML_AGGREGATE_ECC, &n) == NVML_SUCCESS)
          c.ecc_uncorr_aggregate = (long long)n;
      }
    }
    if (api_.DeviceGetRetiredPages) {
      unsigned int count = 0;
      // pageCount = 0 with a null buffer asks only for the count.
      nvmlReturn_t r1 = api_.DeviceGetRetiredPages(dev_, NVML_RETIRE_MULTIPLE_SBE, &count, nullptr);
      if (r1 == NVML_SUCCESS || r1 == 7 /* NVML_ERROR_INSUFFICIENT_SIZE */) {
        c.retired_supported = true;
        c.retired_sbe = (int)count;
        count = 0;
        nvmlReturn_t r2 = api_.DeviceGetRetiredPages(dev_, NVML_RETIRE_DBE, &count, nullptr);
        if (r2 == NVML_SUCCESS || r2 == 7) c.retired_dbe = (int)count;
      }
    }
    int pending = 0;
    if (api_.DeviceGetRetiredPagesPendingStatus &&
        api_.DeviceGetRetiredPagesPendingStatus(dev_, &pending) == NVML_SUCCESS)
      c.retired_pending = pending;
    unsigned int corr = 0, unc = 0, isp = 0, fail = 0;
    if (api_.DeviceGetRemappedRows &&
        api_.DeviceGetRemappedRows(dev_, &corr, &unc, &isp, &fail) == NVML_SUCCESS) {
      c.remap_supported = true;
      c.remap_corr = (int)corr;
      c.remap_unc = (int)unc;
      c.remap_pending = (int)isp;
      c.remap_failure = (int)fail;
    }
    unsigned int replay = 0;
    if (get(api_.DeviceGetPcieReplayCounter, replay)) c.pcie_replay = replay;
    return c;
  }

 private:
  bool get(nvmlReturn_t (*fn)(nvmlDevice_t, unsigned int*), unsigned int& out) {
    return fn && dev_ && fn(dev_, &out) == NVML_SUCCESS;
  }

  // Function-pointer to function-pointer casts are portable; void* to function
  // pointer is not guaranteed on every compiler.
  using AnyFn = void (*)();

  AnyFn sym(const char* name) {
#ifdef _WIN32
    return lib_ ? reinterpret_cast<AnyFn>(GetProcAddress((HMODULE)lib_, name)) : nullptr;
#else
    return lib_ ? reinterpret_cast<AnyFn>(dlsym(lib_, name)) : nullptr;
#endif
  }

  template <typename F>
  void resolve(F& fn, const char* name, const char* fallback = nullptr) {
    AnyFn p = sym(name);
    if (!p && fallback) p = sym(fallback);
    fn = reinterpret_cast<F>(p);
  }

  void load() {
#ifdef _WIN32
    // Only look in System32 (where current drivers install nvml.dll) and the
    // NVSMI folder used by older drivers. Never search the current directory.
    lib_ = (void*)LoadLibraryExA("nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib_) {
      char pf[MAX_PATH] = {0};
      DWORD n = GetEnvironmentVariableA("ProgramW6432", pf, MAX_PATH);
      if (n == 0 || n >= MAX_PATH) n = GetEnvironmentVariableA("ProgramFiles", pf, MAX_PATH);
      if (n > 0 && n < MAX_PATH) {
        std::string path = std::string(pf) + "\\NVIDIA Corporation\\NVSMI\\nvml.dll";
        lib_ = (void*)LoadLibraryExA(path.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
      }
    }
    if (!lib_) {
      status_ = "NVML not found (nvml.dll is installed with the NVIDIA driver)";
      return;
    }
#else
    lib_ = dlopen("libnvidia-ml.so.1", RTLD_NOW);
    if (!lib_) lib_ = dlopen("libnvidia-ml.so", RTLD_NOW);
    if (!lib_) {
      status_ = "NVML not found (libnvidia-ml.so.1 is installed with the NVIDIA driver)";
      return;
    }
#endif
    resolve(api_.Init, "nvmlInit_v2", "nvmlInit");
    resolve(api_.Shutdown, "nvmlShutdown");
    resolve(api_.ErrorString, "nvmlErrorString");
    resolve(api_.SystemGetDriverVersion, "nvmlSystemGetDriverVersion");
    resolve(api_.SystemGetNVMLVersion, "nvmlSystemGetNVMLVersion");
    resolve(api_.DeviceGetCount, "nvmlDeviceGetCount_v2", "nvmlDeviceGetCount");
    resolve(api_.DeviceGetHandleByIndex, "nvmlDeviceGetHandleByIndex_v2", "nvmlDeviceGetHandleByIndex");
    resolve(api_.DeviceGetHandleByPciBusId, "nvmlDeviceGetHandleByPciBusId_v2",
            "nvmlDeviceGetHandleByPciBusId");
    resolve(api_.DeviceGetHandleByUUID, "nvmlDeviceGetHandleByUUID");
    resolve(api_.DeviceGetName, "nvmlDeviceGetName");
    resolve(api_.DeviceGetVbiosVersion, "nvmlDeviceGetVbiosVersion");
    resolve(api_.DeviceGetTemperature, "nvmlDeviceGetTemperature");
    resolve(api_.DeviceGetTemperatureThreshold, "nvmlDeviceGetTemperatureThreshold");
    resolve(api_.DeviceGetFanSpeed, "nvmlDeviceGetFanSpeed");
    resolve(api_.DeviceGetNumFans, "nvmlDeviceGetNumFans");
    resolve(api_.DeviceGetPowerUsage, "nvmlDeviceGetPowerUsage");
    resolve(api_.DeviceGetPowerManagementLimit, "nvmlDeviceGetPowerManagementLimit");
    resolve(api_.DeviceGetPowerManagementDefaultLimit, "nvmlDeviceGetPowerManagementDefaultLimit");
    resolve(api_.DeviceGetPowerManagementLimitConstraints,
            "nvmlDeviceGetPowerManagementLimitConstraints");
    resolve(api_.DeviceGetEnforcedPowerLimit, "nvmlDeviceGetEnforcedPowerLimit");
    resolve(api_.DeviceGetClockInfo, "nvmlDeviceGetClockInfo");
    resolve(api_.DeviceGetMaxClockInfo, "nvmlDeviceGetMaxClockInfo");
    // Renamed in newer drivers; same signature and bit values.
    resolve(api_.DeviceGetClockReasons, "nvmlDeviceGetCurrentClocksEventReasons",
            "nvmlDeviceGetCurrentClocksThrottleReasons");
    resolve(api_.DeviceGetCurrPcieLinkGeneration, "nvmlDeviceGetCurrPcieLinkGeneration");
    resolve(api_.DeviceGetCurrPcieLinkWidth, "nvmlDeviceGetCurrPcieLinkWidth");
    resolve(api_.DeviceGetMaxPcieLinkGeneration, "nvmlDeviceGetMaxPcieLinkGeneration");
    resolve(api_.DeviceGetMaxPcieLinkWidth, "nvmlDeviceGetMaxPcieLinkWidth");
    resolve(api_.DeviceGetGpuMaxPcieLinkGeneration, "nvmlDeviceGetGpuMaxPcieLinkGeneration");
    resolve(api_.DeviceGetPcieReplayCounter, "nvmlDeviceGetPcieReplayCounter");
    resolve(api_.DeviceGetUtilizationRates, "nvmlDeviceGetUtilizationRates");
    resolve(api_.DeviceGetDriverModel, "nvmlDeviceGetDriverModel");
    resolve(api_.DeviceGetDisplayActive, "nvmlDeviceGetDisplayActive");
    resolve(api_.DeviceGetEccMode, "nvmlDeviceGetEccMode");
    resolve(api_.DeviceGetTotalEccErrors, "nvmlDeviceGetTotalEccErrors");
    resolve(api_.DeviceGetRetiredPages, "nvmlDeviceGetRetiredPages");
    resolve(api_.DeviceGetRetiredPagesPendingStatus, "nvmlDeviceGetRetiredPagesPendingStatus");
    resolve(api_.DeviceGetRemappedRows, "nvmlDeviceGetRemappedRows");
    resolve(api_.DeviceGetMemoryBusWidth, "nvmlDeviceGetMemoryBusWidth");

    if (!api_.Init) {
      status_ = "NVML library is missing nvmlInit";
      return;
    }
    nvmlReturn_t rc = api_.Init();
    if (rc != NVML_SUCCESS) {
      status_ = std::string("NVML failed to initialise: ") +
                (api_.ErrorString ? api_.ErrorString(rc) : "error");
      return;
    }
    initialized_ = true;
    char ver[96] = {0};
    if (api_.SystemGetNVMLVersion && api_.SystemGetNVMLVersion(ver, sizeof(ver)) == NVML_SUCCESS)
      status_ = std::string("NVML ") + ver;
    else
      status_ = "NVML";
  }

  void* lib_ = nullptr;
  bool initialized_ = false;
  std::string status_;
  NvmlApi api_;
  nvmlDevice_t dev_ = nullptr;
  NvapiThermal thermal_;
  bool thermal_read_ = false;
  std::chrono::steady_clock::time_point thermal_at_;
  int last_hot_ = -1, last_mem_ = -1;
};

}  // namespace

std::unique_ptr<Telemetry> make_nvml_telemetry() { return std::unique_ptr<Telemetry>(new NvmlTelemetry()); }

}  // namespace gc
