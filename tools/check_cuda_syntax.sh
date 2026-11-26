#!/usr/bin/env bash
# Type-checks src/backend_cuda.cu with clang's CUDA mode, without the CUDA
# Toolkit, using the stand-in headers in tools/mock_cuda. It catches syntax
# errors, type errors and host/device call mistakes in both compilation passes
# (device pass for sm_75 and sm_86, plus the host pass). It is a development aid:
# real builds use nvcc and the real headers.
set -euo pipefail
cd "$(dirname "$0")/.."
for arch in sm_75 sm_86; do
  clang++ -x cuda -std=c++17 --cuda-gpu-arch="$arch" -nocudainc -nocudalib -fsyntax-only \
    -Wall -Wextra -Wno-unused-parameter -Wno-unknown-cuda-version \
    -I tools/mock_cuda -include cuda_runtime.h -I src -DGPUCHECK_HAVE_CUDA=1 \
    src/backend_cuda.cu
  echo "clang CUDA check ($arch + host): ok"
done
