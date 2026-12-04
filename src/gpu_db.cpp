#include "gpu_db.h"

#include <cctype>
#include <sstream>

namespace gc {

// SM counts are CUDA cores / cores per SM (128 for Pascal 6.1, Ampere, Ada and
// Blackwell; 64 for Turing). Bandwidth is the reference card's data-sheet
// figure; partner cards are often a little faster, never much slower.
// Pascal laptops often report the desktop name with no "Laptop" in it, so the
// desktop Pascal entries also list the laptop chip's configuration.
const std::vector<GpuModel>& gpu_models() {
  static const std::vector<GpuModel> m = {
      // ---- Pascal (desktop)
      {"gt 1030", "GeForce GT 1030", false, 6, 1, {{3, 64, 2, 48.0}, {3, 64, 2, 16.8}}},  // GDDR5, DDR4
      {"gtx 1050", "GeForce GTX 1050", false, 6, 1, {{5, 128, 2, 112.0}, {6, 96, 3, 84.0}, {5, 128, 4, 112.0}}},
      {"gtx 1050 ti", "GeForce GTX 1050 Ti", false, 6, 1, {{6, 128, 4, 112.0}}},
      {"gtx 1060", "GeForce GTX 1060", false, 6, 1,
       {{9, 192, 3, 192.0}, {10, 192, 6, 192.0}, {10, 160, 5, 160.0}}},
      {"gtx 1070", "GeForce GTX 1070", false, 6, 1, {{15, 256, 8, 256.0}, {16, 256, 8, 256.0}}},
      {"gtx 1070 ti", "GeForce GTX 1070 Ti", false, 6, 1, {{19, 256, 8, 256.0}}},
      {"gtx 1080", "GeForce GTX 1080", false, 6, 1, {{20, 256, 8, 320.0}}},
      {"gtx 1080 ti", "GeForce GTX 1080 Ti", false, 6, 1, {{28, 352, 11, 484.0}}},
      // ---- Turing (desktop)
      {"gtx 1630", "GeForce GTX 1630", false, 7, 5, {{8, 64, 4, 96.0}}},
      {"gtx 1650", "GeForce GTX 1650", false, 7, 5, {{14, 128, 4, 128.0}, {14, 128, 4, 192.0}}},  // GDDR5, GDDR6
      {"gtx 1650 super", "GeForce GTX 1650 SUPER", false, 7, 5, {{20, 128, 4, 192.0}}},
      {"gtx 1660", "GeForce GTX 1660", false, 7, 5, {{22, 192, 6, 192.0}}},
      {"gtx 1660 super", "GeForce GTX 1660 SUPER", false, 7, 5, {{22, 192, 6, 336.0}}},
      {"gtx 1660 ti", "GeForce GTX 1660 Ti", false, 7, 5, {{24, 192, 6, 288.0}}},
      {"rtx 2060", "GeForce RTX 2060", false, 7, 5, {{30, 192, 6, 336.0}, {34, 192, 12, 336.0}}},
      {"rtx 2060 super", "GeForce RTX 2060 SUPER", false, 7, 5, {{34, 256, 8, 448.0}}},
      {"rtx 2070", "GeForce RTX 2070", false, 7, 5, {{36, 256, 8, 448.0}}},
      {"rtx 2070 super", "GeForce RTX 2070 SUPER", false, 7, 5, {{40, 256, 8, 448.0}}},
      {"rtx 2080", "GeForce RTX 2080", false, 7, 5, {{46, 256, 8, 448.0}}},
      {"rtx 2080 super", "GeForce RTX 2080 SUPER", false, 7, 5, {{48, 256, 8, 496.0}}},
      {"rtx 2080 ti", "GeForce RTX 2080 Ti", false, 7, 5, {{68, 352, 11, 616.0}}},
      // ---- Ampere (desktop)
      {"rtx 3050", "GeForce RTX 3050", false, 8, 6,
       {{20, 128, 8, 224.0}, {18, 128, 8, 224.0}, {18, 96, 6, 168.0}}},  // 8 GB, 8 GB OEM, 6 GB
      {"rtx 3060", "GeForce RTX 3060", false, 8, 6, {{28, 192, 12, 360.0}, {28, 128, 8, 240.0}}},
      {"rtx 3060 ti", "GeForce RTX 3060 Ti", false, 8, 6, {{38, 256, 8, 448.0}}},  // GDDR6X version: 608
      {"rtx 3070", "GeForce RTX 3070", false, 8, 6, {{46, 256, 8, 448.0}}},
      {"rtx 3070 ti", "GeForce RTX 3070 Ti", false, 8, 6, {{48, 256, 8, 608.0}}},
      {"rtx 3080", "GeForce RTX 3080", false, 8, 6, {{68, 320, 10, 760.0}, {70, 384, 12, 912.0}}},
      {"rtx 3080 ti", "GeForce RTX 3080 Ti", false, 8, 6, {{80, 384, 12, 912.0}}},
      {"rtx 3090", "GeForce RTX 3090", false, 8, 6, {{82, 384, 24, 936.0}}},
      {"rtx 3090 ti", "GeForce RTX 3090 Ti", false, 8, 6, {{84, 384, 24, 1008.0}}},
      // ---- Ada Lovelace (desktop)
      {"rtx 4060", "GeForce RTX 4060", false, 8, 9, {{24, 128, 8, 272.0}}},
      {"rtx 4060 ti", "GeForce RTX 4060 Ti", false, 8, 9, {{34, 128, 8, 288.0}, {34, 128, 16, 288.0}}},
      {"rtx 4070", "GeForce RTX 4070", false, 8, 9, {{46, 192, 12, 480.0}}},  // GDDR6X 504, GDDR6 480
      {"rtx 4070 super", "GeForce RTX 4070 SUPER", false, 8, 9, {{56, 192, 12, 504.0}}},
      {"rtx 4070 ti", "GeForce RTX 4070 Ti", false, 8, 9, {{60, 192, 12, 504.0}}},
      {"rtx 4070 ti super", "GeForce RTX 4070 Ti SUPER", false, 8, 9, {{66, 256, 16, 672.0}}},
      {"rtx 4080", "GeForce RTX 4080", false, 8, 9, {{76, 256, 16, 717.0}}},
      {"rtx 4080 super", "GeForce RTX 4080 SUPER", false, 8, 9, {{80, 256, 16, 736.0}}},
      {"rtx 4090", "GeForce RTX 4090", false, 8, 9, {{128, 384, 24, 1008.0}}},
      // ---- Blackwell (desktop)
      {"rtx 5050", "GeForce RTX 5050", false, 12, 0, {{20, 128, 8, 320.0}}},
      {"rtx 5060", "GeForce RTX 5060", false, 12, 0, {{30, 128, 8, 448.0}}},
      {"rtx 5060 ti", "GeForce RTX 5060 Ti", false, 12, 0, {{36, 128, 8, 448.0}, {36, 128, 16, 448.0}}},
      {"rtx 5070", "GeForce RTX 5070", false, 12, 0, {{48, 192, 12, 672.0}}},
      {"rtx 5070 ti", "GeForce RTX 5070 Ti", false, 12, 0, {{70, 256, 16, 896.0}}},
      {"rtx 5080", "GeForce RTX 5080", false, 12, 0, {{84, 256, 16, 960.0}}},
      {"rtx 5090", "GeForce RTX 5090", false, 12, 0, {{170, 512, 32, 1792.0}}},

      // ---- Laptops. Laptop makers pick memory clocks, so no reference bandwidth.
      {"gtx 1650", "GeForce GTX 1650 Laptop GPU", true, 7, 5, {{16, 128, 4, 0}, {14, 128, 4, 0}}},
      {"gtx 1650 ti", "GeForce GTX 1650 Ti Laptop GPU", true, 7, 5, {{16, 128, 4, 0}}},
      {"gtx 1660 ti", "GeForce GTX 1660 Ti Laptop GPU", true, 7, 5, {{24, 192, 6, 0}}},
      {"rtx 2050", "GeForce RTX 2050 Laptop GPU", true, 8, 6, {{16, 64, 4, 0}}},  // an Ampere chip
      {"rtx 2060", "GeForce RTX 2060 Laptop GPU", true, 7, 5, {{30, 192, 6, 0}}},
      {"rtx 2070", "GeForce RTX 2070 Laptop GPU", true, 7, 5, {{36, 256, 8, 0}}},
      {"rtx 2070 super", "GeForce RTX 2070 SUPER Laptop GPU", true, 7, 5, {{40, 256, 8, 0}}},
      {"rtx 2080", "GeForce RTX 2080 Laptop GPU", true, 7, 5, {{46, 256, 8, 0}}},
      {"rtx 2080 super", "GeForce RTX 2080 SUPER Laptop GPU", true, 7, 5, {{48, 256, 8, 0}}},
      {"rtx 3050", "GeForce RTX 3050 Laptop GPU", true, 8, 6, {{16, 128, 4, 0}, {16, 96, 6, 0}, {20, 96, 6, 0}}},
      {"rtx 3050 ti", "GeForce RTX 3050 Ti Laptop GPU", true, 8, 6, {{20, 128, 4, 0}}},
      {"rtx 3060", "GeForce RTX 3060 Laptop GPU", true, 8, 6, {{30, 192, 6, 0}}},
      {"rtx 3070", "GeForce RTX 3070 Laptop GPU", true, 8, 6, {{40, 256, 8, 0}}},
      {"rtx 3070 ti", "GeForce RTX 3070 Ti Laptop GPU", true, 8, 6, {{46, 256, 8, 0}}},
      {"rtx 3080", "GeForce RTX 3080 Laptop GPU", true, 8, 6, {{48, 256, 8, 0}, {48, 256, 16, 0}}},
      {"rtx 3080 ti", "GeForce RTX 3080 Ti Laptop GPU", true, 8, 6, {{58, 256, 16, 0}}},
      {"rtx 4050", "GeForce RTX 4050 Laptop GPU", true, 8, 9, {{20, 96, 6, 0}}},
      {"rtx 4060", "GeForce RTX 4060 Laptop GPU", true, 8, 9, {{24, 128, 8, 0}}},
      {"rtx 4070", "GeForce RTX 4070 Laptop GPU", true, 8, 9, {{36, 128, 8, 0}}},
      {"rtx 4080", "GeForce RTX 4080 Laptop GPU", true, 8, 9, {{58, 192, 12, 0}}},
      {"rtx 4090", "GeForce RTX 4090 Laptop GPU", true, 8, 9, {{76, 256, 16, 0}}},
      {"rtx 5050", "GeForce RTX 5050 Laptop GPU", true, 12, 0, {{20, 128, 8, 0}}},
      {"rtx 5060", "GeForce RTX 5060 Laptop GPU", true, 12, 0, {{26, 128, 8, 0}}},
      {"rtx 5070", "GeForce RTX 5070 Laptop GPU", true, 12, 0, {{36, 128, 8, 0}}},
      {"rtx 5070 ti", "GeForce RTX 5070 Ti Laptop GPU", true, 12, 0, {{46, 192, 12, 0}}},
      {"rtx 5080", "GeForce RTX 5080 Laptop GPU", true, 12, 0, {{60, 256, 16, 0}}},
      {"rtx 5090", "GeForce RTX 5090 Laptop GPU", true, 12, 0, {{82, 256, 24, 0}}},
  };
  return m;
}

std::string normalize_gpu_name(const std::string& name) {
  std::string s;
  for (char c : name) s += (char)std::tolower((unsigned char)c);
  std::istringstream in(s);
  std::string tok, out;
  static const char* const drop[] = {"nvidia", "geforce", "gpu", "laptop", "mobile", "max-q", "with", "design",
                                     "notebook", "simulated", nullptr};
  while (in >> tok) {
    bool skip = false;
    for (int i = 0; drop[i]; ++i)
      if (tok == drop[i]) skip = true;
    // memory-size tags: "12gb", "6gb"
    if (tok.size() > 2 && tok.compare(tok.size() - 2, 2, "gb") == 0) {
      bool digits = true;
      for (size_t i = 0; i + 2 < tok.size(); ++i)
        if (!std::isdigit((unsigned char)tok[i])) digits = false;
      if (digits) skip = true;
    }
    if (skip) continue;
    if (!out.empty()) out += ' ';
    out += tok;
  }
  return out;
}

const GpuModel* find_gpu_model(const std::string& name, bool laptop) {
  std::string key = normalize_gpu_name(name);
  if (key.empty()) return nullptr;
  const GpuModel* other = nullptr;
  for (const auto& m : gpu_models()) {
    if (key != m.key) continue;
    if (m.laptop == laptop) return &m;
    if (!other) other = &m;
  }
  // A laptop chip named without "Laptop" (or the reverse): use the only entry there is.
  return other;
}

bool vram_matches_nominal(uint64_t total_bytes, int vram_gb) {
  double gib = (double)total_bytes / (double)(1ull << 30);
  return gib >= vram_gb * 0.92 && gib <= vram_gb * 1.01;
}

}  // namespace gc
