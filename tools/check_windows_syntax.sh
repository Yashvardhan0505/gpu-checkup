#!/usr/bin/env bash
# Type-checks the Windows-only code paths (console, Ctrl+C, NVML loading via
# LoadLibrary, NVAPI sensors, event-log scan) with clang on Linux, against the stand-in
# headers in tools/mock_win. Standard headers are included first, then _WIN32
# is defined, so only our own #ifdef _WIN32 branches switch over.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for f in platform eventlog telemetry_nvml nvapi_thermal; do
  cat > "$tmp/$f.cpp" <<CPP
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#define _WIN32 1
#include "$PWD/src/$f.cpp"
CPP
  clang++ -std=c++17 -fsyntax-only -Wall -Wextra -Wno-unused-parameter -I tools/mock_win -I src "$tmp/$f.cpp"
  echo "clang Windows-path check ($f.cpp): ok"
done
