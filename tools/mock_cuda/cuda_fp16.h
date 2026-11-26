// Syntax-check stand-in for cuda_fp16.h (see cuda_runtime.h in this folder).
#pragma once
#include "cuda_runtime.h"
struct __half {
  unsigned short x;
};
typedef __half half;
