#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gc {

struct Options {
  int device = 0;
  bool list = false;
  bool help = false;
  bool version = false;
  std::string mode = "quick";  // quick | full
  int soak_seconds = 60;
  bool heat_light = false;  // --heat-load light: the lighter 0.2.0 load
  bool soak_set = false;
  int vram_pct = 90;
  int max_temp_c = -1;  // -1 = derive from the GPU's slowdown temperature
  std::vector<std::string> skip;
  std::string out_dir = ".";
  std::string name;  // report base name (without extension)
  std::string compare_path;  // previous JSON report to compare with
  bool html = true;
  bool json = true;
  int inject_vram_errors = 0;
  bool simulate = false;
  std::string sim_faults;
  uint32_t seed = 0;
  bool seed_set = false;
  bool verbose = false;
  bool open_report = false;
  bool no_pause = false;
  bool no_color = false;
};

// Returns false and sets err on bad input.
bool parse_options(int argc, char** argv, Options& o, std::string& err);
std::string usage_text();

extern const char* const kSkipNames[];  // valid --skip values, null-terminated

}  // namespace gc
