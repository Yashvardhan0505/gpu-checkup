#!/usr/bin/env bash
# Runs the Windows NVAPI hot-spot reader against a fake driver (see
# tools/nvapi_fake_driver.cpp), with the address and undefined-behaviour
# sanitizers, on Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
CXX=${CXX:-g++}
flags="-std=c++17 -g -Wall -Wextra -Wno-unused-parameter -fsanitize=address,undefined -fno-sanitize-recover=undefined"
# The reader is built on its own with _WIN32 set, as on Windows (GCC 13 crashes
# if this file is #included into another one instead).
$CXX $flags -D_WIN32 -I tools/mock_win -I src -c src/nvapi_thermal.cpp -o "$tmp/reader.o"
$CXX $flags -I tools/mock_win -I src tools/nvapi_fake_driver.cpp src/common.cpp "$tmp/reader.o" -o "$tmp/nvapi_fake" -lpthread
"$tmp/nvapi_fake"
