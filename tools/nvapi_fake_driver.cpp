// Runs the Windows NVAPI sensor reader (src/nvapi_thermal.cpp, compiled with
// _WIN32 on Linux) against a fake nvapi64.dll, so its probing, GPU matching and sensor checks are tested
// without Windows or an NVIDIA card. Built and run by tools/check_nvapi_reader.sh.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>
#include "nvapi_thermal.h"
#include "windows.h"  // the stand-in from tools/mock_win: the Win32 calls the reader makes, served below

// ---- the fake driver
namespace fake {
struct Gpu {
  unsigned bus = 1;
  int temps[32] = {0};  // whole degrees
  int frac256[32] = {0};  // extra 1/256 steps
};
bool dll = true;
int init_rc = 0;
unsigned accepted_version = 2;  // structure version the driver understands
int sensors = 10;               // bits 0..sensors-1 are valid
bool has_thermal_fn = true;
std::vector<Gpu> gpus(1);
std::string loaded;
int bad_calls = 0;  // calls with a wrong struct size

struct Sensors {
  unsigned version, mask;
  int reserved[8];
  int temps[32];
};
int Initialize() { return init_rc; }
int Enum(void** h, unsigned* n) {
  for (size_t i = 0; i < gpus.size(); ++i) h[i] = (void*)(0x100 + i);
  *n = (unsigned)gpus.size();
  return 0;
}
int BusId(void* h, unsigned* bus) {
  *bus = gpus[(size_t)h - 0x100].bus;
  return 0;
}
int Thermal(void* h, Sensors* s) {
  if ((s->version & 0xFFFF) != sizeof(Sensors)) ++bad_calls;
  if ((s->version >> 16) != accepted_version || (s->version & 0xFFFF) != sizeof(Sensors)) return -9;
  if (s->mask == 0 || (sensors < 32 && (s->mask >> sensors) != 0)) return -5;
  const Gpu& g = gpus[(size_t)h - 0x100];
  for (int i = 0; i < 32; ++i) s->temps[i] = (s->mask >> i & 1) ? g.temps[i] * 256 + g.frac256[i] : 0;
  return 0;
}
void* Query(unsigned id) {
  switch (id) {
    case 0x0150E828u: return (void*)&Initialize;
    case 0xE5AC921Fu: return (void*)&Enum;
    case 0x1BE0B8E5u: return (void*)&BusId;
    case 0x65FE3AADu: return has_thermal_fn ? (void*)&Thermal : nullptr;
  }
  return nullptr;
}
void reset() {
  dll = true;
  init_rc = 0;
  accepted_version = 2;
  sensors = 10;
  has_thermal_fn = true;
  gpus.assign(1, Gpu());
  bad_calls = 0;
}
}  // namespace fake

HMODULE LoadLibraryExA(LPCSTR name, HANDLE, DWORD) {
  fake::loaded = name;
  return fake::dll ? (HMODULE)0x1 : nullptr;
}
FARPROC GetProcAddress(HMODULE, LPCSTR name) {
  return std::strcmp(name, "nvapi_QueryInterface") == 0 ? reinterpret_cast<FARPROC>(reinterpret_cast<void (*)()>(&fake::Query)) : nullptr;
}
BOOL FreeLibrary(HMODULE) { return 1; }


// ---- the checks
static int failed = 0, passed = 0;
#define CHECK(c)                                                       \
  do {                                                                 \
    if (c) ++passed;                                                   \
    else {                                                             \
      ++failed;                                                        \
      std::printf("  FAILED line %d: %s\n", __LINE__, #c);             \
    }                                                                  \
  } while (0)

static gc::DeviceInfo device(int major, int minor, const char* bus = "0000:01:00.0") {
  gc::DeviceInfo d;
  d.cc_major = major;
  d.cc_minor = minor;
  d.pci_bus_id = bus;
  return d;
}

int main() {
  using gc::NvapiThermal;
  int hot = -1, mem = -1;
  auto reading = [&](NvapiThermal& t, int edge) {
    hot = mem = -1;
    t.read(edge, hot, mem);
  };

  {  // Ampere with GDDR6: hot spot at [1], memory at [9] reads 0.
    fake::reset();
    fake::gpus[0].temps[0] = 60;
    fake::gpus[0].temps[1] = 75;
    gc::DeviceInfo d = device(8, 6);
    NvapiThermal t;
    t.open(d, 60);
    CHECK(fake::loaded == "nvapi64.dll");
    CHECK(d.hotspot_sensor);
    CHECK(!d.mem_junction_sensor);
    CHECK(d.thermal_note.empty());
    CHECK(d.thermal_raw.find("mask 0x3ff: 60.0 75.0") == 0);
    reading(t, 60);
    CHECK(hot == 75 && mem == -1);
    fake::gpus[0].temps[1] = 88;
    fake::gpus[0].frac256[1] = 160;  // 88.625 C rounds to 89
    reading(t, 70);
    CHECK(hot == 89);
    fake::gpus[0].temps[1] = 200;  // garbage is dropped, not reported
    reading(t, 70);
    CHECK(hot == -1);
    fake::gpus[0].temps[1] = 50;  // 20 C below the edge: not a hot spot
    reading(t, 70);
    CHECK(hot == -1);
    CHECK(fake::bad_calls == 0);
  }
  {  // Ada with GDDR6X: memory at [7].
    fake::reset();
    fake::gpus[0].temps[1] = 80;
    fake::gpus[0].temps[7] = 86;
    gc::DeviceInfo d = device(8, 9);
    NvapiThermal t;
    t.open(d, 66);
    CHECK(d.hotspot_sensor && d.mem_junction_sensor);
    reading(t, 66);
    CHECK(hot == 80 && mem == 86);
  }
  {  // Blackwell: no hot spot; memory at [2]; [1] is the core sensor.
    fake::reset();
    fake::gpus[0].temps[1] = 62;
    fake::gpus[0].temps[2] = 70;
    gc::DeviceInfo d = device(12, 0);
    NvapiThermal t;
    t.open(d, 62);
    CHECK(!d.hotspot_sensor);
    CHECK(d.mem_junction_sensor);
    CHECK(d.thermal_note.find("RTX 50") != std::string::npos);
    reading(t, 62);
    CHECK(hot == -1 && mem == 70);
  }
  {  // Blackwell laptop that reports nothing extra: still says why.
    fake::reset();
    gc::DeviceInfo d = device(12, 0);
    NvapiThermal t;
    t.open(d, 50);
    CHECK(!d.hotspot_sensor && !d.mem_junction_sensor);
    CHECK(d.thermal_note.find("RTX 50") != std::string::npos);
    CHECK(!d.thermal_raw.empty());
  }
  {  // A layout that does not fit (hot spot index holds something else): skipped.
    fake::reset();
    fake::gpus[0].temps[1] = 31;
    gc::DeviceInfo d = device(8, 6);
    NvapiThermal t;
    t.open(d, 60);
    CHECK(!d.hotspot_sensor);
    CHECK(d.thermal_note.find("did not look like") != std::string::npos);
    fake::gpus[0].temps[1] = 75;
    reading(t, 60);
    CHECK(hot == -1);  // stays off for the run
  }
  {  // Sensor reads 0 at start (GPU asleep), then wakes up under load.
    fake::reset();
    gc::DeviceInfo d = device(7, 5);
    NvapiThermal t;
    t.open(d, 45);
    CHECK(d.hotspot_sensor);
    reading(t, 45);
    CHECK(hot == -1);
    fake::gpus[0].temps[1] = 77;
    reading(t, 65);
    CHECK(hot == 77);
  }
  {  // An older driver that only knows structure version 1.
    fake::reset();
    fake::accepted_version = 1;
    fake::gpus[0].temps[1] = 70;
    gc::DeviceInfo d = device(8, 6);
    NvapiThermal t;
    t.open(d, 60);
    CHECK(d.hotspot_sensor);
    reading(t, 60);
    CHECK(hot == 70);
  }
  {  // Fewer sensors than the memory index: no memory reading, hot spot fine.
    fake::reset();
    fake::sensors = 3;
    fake::gpus[0].temps[1] = 70;
    fake::gpus[0].temps[9] = 90;
    gc::DeviceInfo d = device(8, 6);
    NvapiThermal t;
    t.open(d, 60);
    CHECK(d.hotspot_sensor && !d.mem_junction_sensor);
    CHECK(d.thermal_raw.find("mask 0x7:") == 0);
    reading(t, 60);
    CHECK(hot == 70 && mem == -1);
  }
  {  // All 32 sensors valid: the mask is every bit, no shift overflow.
    fake::reset();
    fake::sensors = 32;
    fake::gpus[0].temps[1] = 70;
    gc::DeviceInfo d = device(8, 6);
    NvapiThermal t;
    t.open(d, 60);
    CHECK(d.thermal_raw.find("mask 0xffffffff:") == 0);
    reading(t, 60);
    CHECK(hot == 70);
  }
  {  // Two GPUs: the one on the CUDA device's PCI bus is used.
    fake::reset();
    fake::gpus.resize(2);
    fake::gpus[0].bus = 1;
    fake::gpus[0].temps[1] = 70;
    fake::gpus[1].bus = 0x41;
    fake::gpus[1].temps[1] = 91;
    gc::DeviceInfo d = device(8, 6, "0000:41:00.0");
    NvapiThermal t;
    t.open(d, 80);
    reading(t, 80);
    CHECK(hot == 91);
    gc::DeviceInfo d8 = device(8, 6, "00000000:01:00.0");  // 8-digit domain
    NvapiThermal t8;
    t8.open(d8, 60);
    reading(t8, 60);
    CHECK(hot == 70);
    gc::DeviceInfo none = device(8, 6, "0000:05:00.0");  // no GPU on that bus
    NvapiThermal tn;
    tn.open(none, 60);
    CHECK(!none.hotspot_sensor);
    CHECK(none.thermal_note.find("match") != std::string::npos);
    reading(tn, 60);
    CHECK(hot == -1);
  }
  {  // Failures: no DLL, no sensor call, init fails, no sensors at all.
    fake::reset();
    fake::dll = false;
    gc::DeviceInfo a = device(8, 6);
    NvapiThermal ta;
    ta.open(a, 60);
    CHECK(!a.hotspot_sensor && a.thermal_note.find("not found") != std::string::npos);
    reading(ta, 60);
    CHECK(hot == -1 && mem == -1);
    gc::DeviceInfo ab = device(12, 0);  // on RTX 50 the RTX 50 reason wins
    NvapiThermal tab;
    tab.open(ab, 60);
    CHECK(ab.thermal_note.find("RTX 50") != std::string::npos);

    fake::reset();
    fake::has_thermal_fn = false;
    gc::DeviceInfo b = device(8, 6);
    NvapiThermal tb;
    tb.open(b, 60);
    CHECK(!b.hotspot_sensor && !b.thermal_note.empty());

    fake::reset();
    fake::init_rc = -1;
    gc::DeviceInfo c = device(8, 6);
    NvapiThermal tc;
    tc.open(c, 60);
    CHECK(!c.hotspot_sensor && c.thermal_note.find("failed") != std::string::npos);

    fake::reset();
    fake::sensors = 0;
    gc::DeviceInfo e = device(8, 6);
    NvapiThermal te;
    te.open(e, 60);
    CHECK(!e.hotspot_sensor && !e.thermal_note.empty());
    reading(te, 60);
    CHECK(hot == -1);
  }
  {  // Pascal: no layout, nothing is read even if the call works.
    fake::reset();
    fake::gpus[0].temps[1] = 70;
    gc::DeviceInfo d = device(6, 1);
    NvapiThermal t;
    t.open(d, 60);
    CHECK(!d.hotspot_sensor && !d.thermal_note.empty());
    reading(t, 60);
    CHECK(hot == -1);
  }
  std::printf("NVAPI reader against a fake driver: %d checks passed, %d failed\n", passed, failed);
  return failed ? 1 : 0;
}
