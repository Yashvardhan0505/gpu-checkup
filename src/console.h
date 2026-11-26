#pragma once

#include <cstdio>
#include <string>

#include "common.h"

namespace gc {

class Console {
 public:
  bool color = false;
  bool verbose = false;
  bool interactive = true;  // false when stdout is redirected: no live progress lines

  void print(const std::string& s) {
    end_progress();
    std::printf("%s\n", s.c_str());
    std::fflush(stdout);
  }

  // Rewrites the current line (for live progress).
  void progress(const std::string& s) {
    if (!interactive) return;
    std::string line = "  " + s;
    size_t pad = last_len_ > line.size() ? last_len_ - line.size() : 0;
    std::printf("\r%s%s", line.c_str(), std::string(pad, ' ').c_str());
    std::fflush(stdout);
    last_len_ = line.size();
    in_progress_ = true;
  }

  void end_progress() {
    if (!in_progress_) return;
    std::printf("\r%s\r", std::string(last_len_, ' ').c_str());
    std::fflush(stdout);
    in_progress_ = false;
    last_len_ = 0;
  }

  std::string paint(Status s, const std::string& text) const {
    if (!color) return text;
    const char* code = "";
    switch (s) {
      case Status::Pass: code = "\x1b[32m"; break;
      case Status::Warn: code = "\x1b[33m"; break;
      case Status::Fail: code = "\x1b[31;1m"; break;
      case Status::Error: code = "\x1b[35m"; break;
      default: code = "\x1b[90m"; break;
    }
    return std::string(code) + text + "\x1b[0m";
  }

  std::string bold(const std::string& text) const {
    return color ? "\x1b[1m" + text + "\x1b[0m" : text;
  }
  std::string dim(const std::string& text) const {
    return color ? "\x1b[90m" + text + "\x1b[0m" : text;
  }

 private:
  size_t last_len_ = 0;
  bool in_progress_ = false;
};

}  // namespace gc
