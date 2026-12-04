#include "options.h"

#include <cstdlib>
#include <cstring>

#include "common.h"

namespace gc {

const char* const kSkipNames[] = {"events", "pcie", "bandwidth", "fp32", "tensor", "compute",
                                  "vram",   "soak", nullptr};

namespace {

bool parse_int(const char* s, long lo, long hi, int& out) {
  if (!s || !*s) return false;
  char* end = nullptr;
  long v = std::strtol(s, &end, 10);
  if (*end != '\0' || v < lo || v > hi) return false;
  out = (int)v;
  return true;
}

bool valid_skip(const std::string& s) {
  for (int i = 0; kSkipNames[i]; ++i)
    if (s == kSkipNames[i]) return true;
  return false;
}

}  // namespace

std::string usage_text() {
  return
      "gpu-checkup " GPU_CHECKUP_VERSION " - health checkup for NVIDIA GPUs\n"
      "\n"
      "Usage: gpu-checkup [options]\n"
      "\n"
      "  --quick              Quick checkup (default): 60 s heat test, one VRAM pass\n"
      "  --full               Full checkup: 10 min heat test, three VRAM passes\n"
      "  --device N           CUDA device index to test (default 0)\n"
      "  --list               List NVIDIA GPUs and exit\n"
      "  --soak SECONDS       Heat-test length (0 skips it)\n"
      "  --heat-load KIND     heavy (default): tensor cores, FP32 and memory at once,\n"
      "                       like a demanding game; light: the FP32 load of 0.2.0 and\n"
      "                       older, to compare with their reports\n"
      "  --vram-pct P         Percent of free VRAM to test, 10-98 (default 90)\n"
      "  --max-temp C         Stop the heat test at this temperature\n"
      "                       (default: 2 C below the GPU's slowdown point, max 92)\n"
      "  --skip LIST          Skip tests: events,pcie,bandwidth,fp32,tensor,compute,vram,soak\n"
      "  --out DIR            Folder for the reports (default: current folder)\n"
      "  --name BASE          Report file name without extension\n"
      "  --no-html, --no-json Do not write that report\n"
      "  --compare FILE       Compare with an earlier run's .json report (what got\n"
      "                       better or worse: speeds, temperatures, errors)\n"
      "  --open               Open the HTML report when done\n"
      "  --seed N             Seed for the random test patterns (and, with --simulate,\n"
      "                       for the simulated run-to-run variation)\n"
      "  --inject-vram-errors N\n"
      "                       Flip N bits after writing a VRAM pattern, to prove the\n"
      "                       detector works. The verdict of such a run is not a health result.\n"
      "  --simulate           Use a simulated GPU (no NVIDIA GPU needed; for development)\n"
      "  --sim-faults LIST    With --simulate: compute,tensor,thermal,pcie,power,\n"
      "                       battery,laptop,powersave,fake,hotspot\n"
      "  --no-color           Plain console output\n"
      "  --no-pause           Do not wait for Enter when started by double-click\n"
      "  --verbose            More detail in the console\n"
      "  --version, --help\n"
      "\n"
      "Close games and other GPU programs first. The heat test loads the GPU like a\n"
      "demanding game; it stops early if the temperature limit is reached.\n";
}

bool parse_options(int argc, char** argv, Options& o, std::string& err) {
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto need = [&](const char* what) -> const char* {
      if (i + 1 >= argc) {
        err = a + " needs " + what;
        return nullptr;
      }
      return argv[++i];
    };
    if (a == "-h" || a == "--help" || a == "/?") o.help = true;
    else if (a == "--version") o.version = true;
    else if (a == "--list") o.list = true;
    else if (a == "--quick") o.mode = "quick";
    else if (a == "--full") o.mode = "full";
    else if (a == "--device") {
      const char* v = need("an index");
      if (!v || !parse_int(v, 0, 63, o.device)) {
        if (err.empty()) err = "--device expects a number 0-63";
        return false;
      }
    } else if (a == "--soak") {
      const char* v = need("seconds");
      if (!v || !parse_int(v, 0, 24 * 3600, o.soak_seconds)) {
        if (err.empty()) err = "--soak expects seconds (0-86400)";
        return false;
      }
      o.soak_set = true;
    } else if (a == "--heat-load") {
      const char* v = need("heavy or light");
      if (!v) return false;
      std::string k = lower(v);
      if (k == "heavy") o.heat_light = false;
      else if (k == "light") o.heat_light = true;
      else {
        err = "--heat-load expects heavy or light";
        return false;
      }
    } else if (a == "--vram-pct") {
      const char* v = need("a percentage");
      if (!v || !parse_int(v, 10, 98, o.vram_pct)) {
        if (err.empty()) err = "--vram-pct expects 10-98";
        return false;
      }
    } else if (a == "--max-temp") {
      const char* v = need("degrees C");
      if (!v || !parse_int(v, 50, 105, o.max_temp_c)) {
        if (err.empty()) err = "--max-temp expects 50-105";
        return false;
      }
    } else if (a == "--skip") {
      const char* v = need("a list");
      if (!v) return false;
      std::string list = lower(v);
      size_t start = 0;
      while (start <= list.size()) {
        size_t end = list.find(',', start);
        if (end == std::string::npos) end = list.size();
        std::string item = list.substr(start, end - start);
        if (!item.empty()) {
          if (!valid_skip(item)) {
            err = "unknown --skip item '" + item + "'";
            return false;
          }
          o.skip.push_back(item);
        }
        start = end + 1;
      }
    } else if (a == "--out") {
      const char* v = need("a folder");
      if (!v) return false;
      o.out_dir = v;
    } else if (a == "--name") {
      const char* v = need("a name");
      if (!v) return false;
      o.name = v;
    } else if (a == "--compare") {
      const char* v = need("a .json report");
      if (!v) return false;
      o.compare_path = v;
    } else if (a == "--no-html") o.html = false;
    else if (a == "--no-json") o.json = false;
    else if (a == "--open") o.open_report = true;
    else if (a == "--seed") {
      const char* v = need("a number");
      if (!v) return false;
      char* end = nullptr;
      unsigned long long s = std::strtoull(v, &end, 10);
      if (*end != '\0' || s > 0xFFFFFFFFull) {
        err = "--seed expects a 32-bit number";
        return false;
      }
      o.seed = (uint32_t)s;
      o.seed_set = true;
    } else if (a == "--inject-vram-errors") {
      const char* v = need("a count");
      if (!v || !parse_int(v, 1, 100000, o.inject_vram_errors)) {
        if (err.empty()) err = "--inject-vram-errors expects 1-100000";
        return false;
      }
    } else if (a == "--simulate") o.simulate = true;
    else if (a == "--sim-faults") {
      const char* v = need("a list");
      if (!v) return false;
      o.sim_faults = v;
    } else if (a == "--no-color") o.no_color = true;
    else if (a == "--no-pause") o.no_pause = true;
    else if (a == "--verbose" || a == "-v") o.verbose = true;
    else {
      err = "unknown option '" + a + "' (see --help)";
      return false;
    }
  }
  if (!o.soak_set) o.soak_seconds = (o.mode == "full") ? 600 : 60;
  if (!o.sim_faults.empty() && !o.simulate) {
    err = "--sim-faults only works with --simulate";
    return false;
  }
  return true;
}

}  // namespace gc
