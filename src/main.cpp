// gpu-checkup: a health checkup for NVIDIA GPUs.
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

#include "backend.h"
#include "checks.h"
#include "compare.h"
#include "console.h"
#include "options.h"
#include "platform.h"
#include "report.h"
#include "sim_state.h"
#include "telemetry.h"

using namespace gc;

namespace {

bool write_file(const std::string& path, const std::string& data, std::string& err) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) {
    err = "could not write " + path;
    return false;
  }
  f.write(data.data(), (std::streamsize)data.size());
  if (!f) {
    err = "could not write " + path;
    return false;
  }
  return true;
}

int finish(int code, bool pause) {
  if (pause) wait_for_enter();
  return code;
}

}  // namespace

int main(int argc, char** argv) {
  const bool color = platform_init_console();
  platform_install_interrupt_handler();
  const bool explorer = launched_from_explorer();

  Options opt;
  std::string err;
  if (!parse_options(argc, argv, opt, err)) {
    std::fprintf(stderr, "gpu-checkup: %s\n", err.c_str());
    return finish(2, explorer);
  }
  const bool pause = explorer && !opt.no_pause;
  if (opt.help) {
    std::printf("%s", usage_text().c_str());
    return finish(0, pause);
  }
  if (opt.version) {
    std::printf("gpu-checkup %s\n", GPU_CHECKUP_VERSION);
    return 0;
  }

  // Load the report to compare with now, so a bad path fails before a minute of testing.
  PreviousRun previous;
  if (!opt.compare_path.empty() && !load_previous_run(opt.compare_path, previous, err)) {
    std::fprintf(stderr, "gpu-checkup: --compare: %s\n", err.c_str());
    return finish(2, pause);
  }

  Console con;
  con.color = color && !opt.no_color;
  con.verbose = opt.verbose;
  con.interactive = stdout_is_terminal();

  std::unique_ptr<Backend> be;
  std::unique_ptr<Telemetry> tel;
  if (opt.simulate) {
    if (!opt.sim_faults.empty() && !sim_set_faults(opt.sim_faults, err)) {
      std::fprintf(stderr, "gpu-checkup: %s\n", err.c_str());
      return finish(2, pause);
    }
    sim_set_seed(opt.seed_set ? opt.seed
                              : (uint32_t)std::chrono::system_clock::now().time_since_epoch().count());
    be = make_sim_backend();
    tel = make_sim_telemetry();
  } else {
    be = make_cuda_backend();
    if (!be) {
      std::fprintf(stderr,
                   "gpu-checkup: this build has no CUDA backend. Build it with the CUDA Toolkit (see README), "
                   "or try --simulate.\n");
      return finish(2, pause);
    }
    tel = make_nvml_telemetry();
  }

  int count = be->device_count(err);
  if (count <= 0) {
    std::fprintf(stderr, "gpu-checkup: no NVIDIA GPU found (%s).\n", err.empty() ? "none reported" : err.c_str());
    std::fprintf(stderr, "Check that an NVIDIA GPU is installed and its driver is up to date.\n");
    return finish(3, pause);
  }
  if (opt.list) {
    for (int i = 0; i < count; ++i) std::printf("%d: %s\n", i, be->device_name(i).c_str());
    return finish(0, pause);
  }
  if (opt.device >= count) {
    std::fprintf(stderr, "gpu-checkup: GPU %d not found; this PC has %d NVIDIA GPU%s (see --list).\n", opt.device,
                 count, count == 1 ? "" : "s");
    return finish(2, pause);
  }

  Report rep;
  try {
    rep = run_checkup(*be, *tel, opt, con);
  } catch (const std::exception& e) {
    con.end_progress();
    std::fprintf(stderr, "gpu-checkup: %s\n", e.what());
    return finish(3, pause);
  }

  con.print("");
  con.print(con.paint(rep.verdict, std::string("Verdict: ") + status_label(rep.verdict)) + "  " +
            con.bold(verdict_word(rep.verdict)) + ". " + rep.verdict_text + ".");
  con.print(fmt("Finished in %.0f s.", rep.duration_s));
  if (!opt.compare_path.empty()) {
    rep.comparison = compare_runs(previous, rep);
    print_comparison(con, rep.comparison);
  }

  std::string base = opt.name.empty()
                         ? "gpu-checkup_" + sanitize_filename(rep.dev.name) + "_" +
                               (rep.started_stamp.empty() ? local_time_compact() : rep.started_stamp)
                         : opt.name;
  std::string html_path;
  if (opt.html || opt.json) try {
    if (!ensure_directory(opt.out_dir, err)) {
      std::fprintf(stderr, "gpu-checkup: %s\n", err.c_str());
    } else {
      std::filesystem::path dir(opt.out_dir);
      if (opt.html) {
        std::string p = (dir / (base + ".html")).string();
        if (write_file(p, render_html(rep), err)) {
          html_path = absolute_path(p);
          con.print("Report: " + html_path);
        } else {
          std::fprintf(stderr, "gpu-checkup: %s\n", err.c_str());
        }
      }
      if (opt.json) {
        std::string p = (dir / (base + ".json")).string();
        if (write_file(p, render_json(rep), err)) con.print("Data:   " + absolute_path(p));
        else std::fprintf(stderr, "gpu-checkup: %s\n", err.c_str());
      }
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "gpu-checkup: could not write the reports: %s\n", e.what());
  }
  if (!html_path.empty() && (opt.open_report || explorer)) open_in_default_app(html_path);

  int code = 0;
  if (rep.verdict == Status::Fail) code = 1;
  else if (rep.verdict == Status::Error) code = 3;
  return finish(code, pause);
}
