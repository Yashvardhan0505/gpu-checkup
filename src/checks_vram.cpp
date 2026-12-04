// VRAM test: the pattern plan, running it, and judging the result.
#include "checks.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>

#include "checks_util.h"
#include "gpu_db.h"
#include "platform.h"
#include "sim_state.h"

namespace gc {

// --------------------------------------------------------------------- VRAM

std::vector<VramStep> build_vram_plan(bool full, bool hot, uint32_t seed) {
  std::vector<VramStep> plan;
  auto add = [&](const char* family, const std::string& name, int kind, uint32_t a, uint32_t s, bool mi) {
    VramStep st;
    st.family = family;
    st.name = name;
    st.p.kind = kind;
    st.p.a = a;
    st.p.seed = s;
    st.moving_inversion = mi;
    plan.push_back(st);
  };
  if (hot) {
    add("Random data", "Random data #1", PatRandom, 0, seed + 101, true);
    add("Checkerboard", "Checkerboard", PatCheckerboard, 0x55555555u, 0, true);
    add("Solid 0s / 1s", "Solid 0s / 1s", PatConst, 0u, 0, true);
    add("Random data", "Random data #2", PatRandom, 0, seed + 202, true);
    return plan;
  }
  const int passes = full ? 3 : 1;
  for (int pass = 0; pass < passes; ++pass) {
    uint32_t ps = seed + (uint32_t)pass * 7919u;
    add("Address in address", "Address in address", PatAddress, 0, ps, false);
    int step = full ? 1 : 8;
    for (int off = 0; off < 32; off += step)
      add("Walking ones", fmt("Walking ones +%d", off), PatWalkingOnes, (uint32_t)off, 0, false);
    for (int off = 0; off < 32; off += step)
      add("Walking zeros", fmt("Walking zeros +%d", off), PatWalkingZeros, (uint32_t)off, 0, false);
    add("Checkerboard", "Checkerboard", PatCheckerboard, 0x55555555u, 0, true);
    add("Solid 0s / 1s", "Solid 0s / 1s", PatConst, 0u, 0, true);
    int randoms = full ? 4 : 2;
    for (int k = 0; k < randoms; ++k)
      add("Random data", fmt("Random data #%d", k + 1), PatRandom, 0, ps + 1000u + (uint32_t)k, true);
  }
  return plan;
}

VramRunResult run_vram_plan(Backend& be, const std::vector<VramStep>& plan, int inject, uint32_t seed,
                            Console* con, const char* label) {
  VramRunResult out;
  auto t0 = clk::now();
  VramErrorState total;
  std::memset(&total, 0, sizeof(total));
  std::vector<std::string> order;
  std::map<std::string, VramFamilyResult> fams;
  for (size_t i = 0; i < plan.size(); ++i) {
    if (interrupted()) {
      out.interrupted = true;
      break;
    }
    const VramStep& st = plan[i];
    if (con) con->progress(fmt("%s: pattern %d/%d (%s)", label, (int)(i + 1), (int)plan.size(), st.name.c_str()));
    VramErrorState acc;
    std::memset(&acc, 0, sizeof(acc));
    be.vram_fill(st.p, false);
    out.passes++;
    if (i == 0 && inject > 0) out.injected = be.vram_inject_errors(inject, seed ^ 0xC0FFEEu);
    unsigned long long errs = be.vram_verify(st.p, false, st.moving_inversion, acc);
    out.passes++;
    if (st.moving_inversion) {
      errs += be.vram_verify(st.p, true, false, acc);
      out.passes++;
    }
    VramFamilyResult& f = fams[st.family];
    if (f.family.empty()) {
      f.family = st.family;
      order.push_back(st.family);
    }
    f.steps++;
    f.errors += errs;
    unsigned int stored = std::min(acc.logged, (unsigned int)kVramErrLogCap);
    for (unsigned int k = 0; k < stored && out.first_errors.size() < 16; ++k)
      out.first_errors.push_back(std::make_pair(st.name, acc.log[k]));
    merge_vram_errors(total, acc);
    out.steps++;
  }
  if (con) con->end_progress();
  out.total_errors = total.count;
  for (int b = 0; b < 32; ++b) out.bit_counts[b] = total.bit_counts[b];
  for (const auto& name : order) out.families.push_back(fams[name]);
  out.seconds = secs_since(t0);
  return out;
}

CheckResult eval_vram(const VramRunResult& v, const DeviceInfo& d, bool hot, unsigned long long cold_errors) {
  CheckResult r = make(hot ? "vram_hot" : "vram", hot ? "VRAM integrity (hot)" : "VRAM integrity");
  double cover = d.total_mem ? (double)v.bytes_tested / (double)d.total_mem : 0.0;
  fact(r, "Tested", fmt_bytes(v.bytes_tested) + fmt(" (%.0f%% of %s)", cover * 100.0, fmt_bytes(d.total_mem).c_str()));
  fact(r, "Patterns", fmt("%d", v.steps));
  fact(r, "Memory sweeps", fmt("%d (%s moved)", v.passes, fmt_bytes(v.bytes_tested * (uint64_t)v.passes).c_str()));
  fact(r, "Time", fmt("%.1f s", v.seconds));
  for (const auto& f : v.families)
    fact(r, f.family, f.errors ? fmt("%llu errors", f.errors) : std::string("ok"));
  metric(r, "errors", hot ? "VRAM errors (hot)" : "VRAM errors", "", (double)v.total_errors, -1, 0.5, false, 0);
  if (!hot && !v.simulated)
    metric(r, "tested_gb", "VRAM tested", "GB", (double)v.bytes_tested / (double)(1ull << 30), +1, 0.05, true, 1);
  if (!hot) {
    r.tile_label = "VRAM tested";
    r.tile_value = fmt_bytes(v.bytes_tested);
    r.tile_sub = v.total_errors ? fmt("%llu errors", v.total_errors) : std::string("no errors");
  }
  if (v.total_errors > 0) {
    r.status = Status::Fail;
    r.summary = fmt("%llu error%s in %s", v.total_errors, v.total_errors == 1 ? "" : "s", fmt_bytes(v.bytes_tested).c_str());
    if (v.injected > 0)
      r.summary += fmt(" (%d planted by --inject-vram-errors)", v.injected);
    std::vector<std::pair<unsigned, int>> bits;
    unsigned long long bit_total = 0;
    for (int b = 0; b < 32; ++b)
      if (v.bit_counts[b]) {
        bits.push_back(std::make_pair(v.bit_counts[b], b));
        bit_total += v.bit_counts[b];
      }
    std::sort(bits.rbegin(), bits.rend());
    std::vector<std::string> bs;
    for (size_t i = 0; i < bits.size() && i < 6; ++i) bs.push_back(fmt("bit %d (%u)", bits[i].second, bits[i].first));
    fact(r, "Failing bits", join(bs, ", ") + (bits.size() > 6 ? ", ..." : ""));
    for (size_t i = 0; i < v.first_errors.size() && i < 5; ++i) {
      const auto& e = v.first_errors[i].second;
      unsigned long long off = e.word_index * 4ull;
      double gb = (double)off / (1024.0 * 1024.0 * 1024.0);
      std::string where = gb >= 1.0 ? fmt("%.2f GB", gb) : fmt("%.1f MB", (double)off / (1024.0 * 1024.0));
      r.notes.push_back(fmt("At offset 0x%llx (%s into the tested region): expected 0x%08x, read 0x%08x [%s]", off,
                            where.c_str(), e.expected, e.actual, v.first_errors[i].first.c_str()));
    }
    if (!bits.empty() && bit_total > 10 && bits[0].first * 10ull >= bit_total * 9ull)
      r.notes.push_back(fmt("Almost all errors are on bit %d of the 32-bit word, which points to a single data line "
                            "or memory chip.", bits[0].second));
    if (hot && cold_errors == 0)
      r.notes.push_back("Errors appeared only after the heat test. Marginal VRAM or worn memory cooling "
                        "(dried thermal pads) is the usual cause.");
    if (v.injected > 0)
      r.notes.push_back(fmt("Fault injection: %d bit flips were planted on purpose and %llu errors were detected. "
                            "This run shows the detector works; it says nothing about the card's health.",
                            v.injected, v.total_errors));
    else
      r.notes.push_back("Real VRAM errors cause crashes, artifacts and wrong results. Rerun once; if errors repeat, "
                        "the card needs repair (memory chips or pads) or replacement.");
  } else if (v.interrupted) {
    r.status = Status::Warn;
    r.summary = fmt("Stopped early: no errors in %d patterns before Ctrl+C", v.steps);
  } else {
    r.status = Status::Pass;
    r.summary = fmt("No errors in %s (%d patterns)", fmt_bytes(v.bytes_tested).c_str(), v.steps);
  }
  if (!hot && !v.simulated && d.total_mem > 0) {
    // Account for the untested memory, so a partial test does not look like a missing chip.
    if (v.free_before > 0 && v.free_before <= d.total_mem && v.free_before >= v.bytes_tested) {
      fact(r, "Already in use", fmt_bytes(d.total_mem - v.free_before) + " (Windows, other programs and this tool)");
      fact(r, "Kept free", fmt_bytes(v.free_before - v.bytes_tested) +
                               (v.vram_pct > 0 ? fmt(" safety margin (--vram-pct %d)", v.vram_pct) : std::string()));
    }
    if (cover > 0 && cover < 0.90 && v.injected == 0)
      r.notes.push_back(fmt("%.0f%% of the VRAM was tested. Only memory that nothing else is using can be tested, "
                            "and part of it is kept free so Windows and other programs do not run short. GPUs "
                            "spread memory across all their chips, so every chip was covered. To cover more, close "
                            "other GPU programs and add --vram-pct 95.", cover * 100.0));
  }
  return r;
}

}  // namespace gc
