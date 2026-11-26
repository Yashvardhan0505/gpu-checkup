// Per-element test logic shared by the CUDA kernels and the CPU simulator.
//
// The CUDA kernels in backend_cuda.cu are thin grid-stride wrappers around these
// functions, and the simulator runs the exact same functions on host memory. The
// unit tests exercise them on the CPU, so the pattern, verification and
// expected-value logic is tested even on machines without an NVIDIA GPU.
#pragma once

#include <math.h>
#include <stdint.h>

#if defined(__CUDACC__)
#define GC_HD __host__ __device__
#else
#define GC_HD
#endif

#if defined(__CUDA_ARCH__)
#define GC_UNROLL _Pragma("unroll")
#else
#define GC_UNROLL
#endif

namespace gc {

// ---------------------------------------------------------------- VRAM ----

constexpr int kVramErrLogCap = 64;

enum PatternKind : int {
  PatConst = 0,         // every word = a
  PatAddress = 1,       // word = its own index (catches address-line faults / aliasing)
  PatWalkingOnes = 2,   // a single 1 bit that moves with the address
  PatWalkingZeros = 3,  // a single 0 bit that moves with the address
  PatCheckerboard = 4,  // a / ~a on alternating words
  PatRandom = 5         // hash(index, seed)
};

struct PatternParams {
  int kind;
  uint32_t a;     // constant / rotation offset / checkerboard base
  uint32_t seed;  // used by PatAddress and PatRandom
};

struct VramErrorEntry {
  unsigned long long word_index;  // 32-bit word index across the whole tested region
  unsigned int expected;
  unsigned int actual;
};

struct VramErrorState {
  unsigned long long count;
  unsigned int bit_counts[32];
  unsigned int logged;  // may exceed kVramErrLogCap; only the first kVramErrLogCap are stored
  unsigned int pad;
  VramErrorEntry log[kVramErrLogCap];
};

GC_HD inline uint32_t rotl32(uint32_t x, uint32_t r) {
  r &= 31u;
  return r ? ((x << r) | (x >> (32u - r))) : x;
}

// SplitMix64 finaliser folded to 32 bits.
GC_HD inline uint32_t mix32(uint64_t x, uint32_t seed) {
  x ^= (uint64_t)seed * 0x9E3779B97F4A7C15ull;
  x ^= x >> 30;
  x *= 0xBF58476D1CE4E5B9ull;
  x ^= x >> 27;
  x *= 0x94D049BB133111EBull;
  x ^= x >> 31;
  return (uint32_t)(x ^ (x >> 32));
}

GC_HD inline uint32_t pattern_value(const PatternParams& p, uint64_t g) {
  switch (p.kind) {
    case PatConst: return p.a;
    case PatAddress: return (uint32_t)g ^ rotl32((uint32_t)(g >> 32), 16) ^ p.seed;
    case PatWalkingOnes: return rotl32(1u, (uint32_t)(g + p.a));
    case PatWalkingZeros: return ~rotl32(1u, (uint32_t)(g + p.a));
    case PatCheckerboard: return (g & 1u) ? ~p.a : p.a;
    default: return mix32(g, p.seed);
  }
}

GC_HD inline unsigned long long gc_add_u64(unsigned long long* p, unsigned long long v) {
#if defined(__CUDA_ARCH__)
  return atomicAdd(p, v);
#else
  unsigned long long old = *p;  // the simulator is single-threaded
  *p = old + v;
  return old;
#endif
}

GC_HD inline unsigned int gc_add_u32(unsigned int* p, unsigned int v) {
#if defined(__CUDA_ARCH__)
  return atomicAdd(p, v);
#else
  unsigned int old = *p;
  *p = old + v;
  return old;
#endif
}

// Error path only: cost does not matter here.
GC_HD inline void record_vram_error(VramErrorState* st, unsigned long long g, uint32_t expected,
                                    uint32_t actual) {
  gc_add_u64(&st->count, 1ull);
  uint32_t diff = expected ^ actual;
  for (int b = 0; b < 32; ++b)
    if ((diff >> b) & 1u) gc_add_u32(&st->bit_counts[b], 1u);
  unsigned int slot = gc_add_u32(&st->logged, 1u);
  if (slot < (unsigned int)kVramErrLogCap) {
    st->log[slot].word_index = g;
    st->log[slot].expected = expected;
    st->log[slot].actual = actual;
  }
}

GC_HD inline void vram_fill_word(uint32_t* p, uint64_t i, uint64_t base, const PatternParams& pp,
                                 bool invert) {
  uint32_t v = pattern_value(pp, base + i);
  p[i] = invert ? ~v : v;
}

// Read one word, compare with the pattern, optionally write the complement
// (that is the "moving inversions" step: verify P, write ~P, later verify ~P).
GC_HD inline void vram_verify_word(uint32_t* p, uint64_t i, uint64_t base, const PatternParams& pp,
                                   bool invert, bool write_complement, VramErrorState* st) {
  uint64_t g = base + i;
  uint32_t expected = pattern_value(pp, g);
  if (invert) expected = ~expected;
  uint32_t actual = p[i];
  if (actual != expected) record_vram_error(st, g, expected, actual);
  if (write_complement) p[i] = ~expected;
}

// ------------------------------------------------------ FMA exactness ----
// Every thread accumulates products of small integers held in floats. All
// partial sums stay far below 2^24, so IEEE FP32 gives the exact integer and
// any mismatch is a hardware fault, not rounding. The inputs depend on the
// thread's index inside its block but not on the block, so every block (and so
// every SM) must produce bit-identical output.

constexpr int kFmaChains = 4;
constexpr int kFmaThreads = 256;
constexpr int kFmaIters = 2048;  // |sum| <= 8*7*2048 = 114688, far below 2^24

GC_HD inline int fma_in_a(uint32_t seed, uint32_t t, uint32_t i, uint32_t c) {
  return (int)((t * 7u + i * 13u + c * 29u + seed) % 17u) - 8;  // [-8, 8]
}
GC_HD inline int fma_in_b(uint32_t seed, uint32_t t, uint32_t i, uint32_t c) {
  return (int)((t * 11u + i * 5u + c * 3u + (seed >> 8)) % 15u) - 7;  // [-7, 7]
}

GC_HD inline void fma_exact_thread(uint32_t seed, uint32_t t, int iters, float* acc) {
  GC_UNROLL
  for (int c = 0; c < kFmaChains; ++c) acc[c] = 0.0f;
  for (int i = 0; i < iters; ++i) {
    GC_UNROLL
    for (int c = 0; c < kFmaChains; ++c) {
      float a = (float)fma_in_a(seed, t, (uint32_t)i, (uint32_t)c);
      float b = (float)fma_in_b(seed, t, (uint32_t)i, (uint32_t)c);
      acc[c] = fmaf(a, b, acc[c]);
    }
  }
}

// Host reference in exact integer arithmetic.
inline long long fma_expected_value(uint32_t seed, uint32_t t, int iters, int c) {
  long long s = 0;
  for (int i = 0; i < iters; ++i)
    s += (long long)fma_in_a(seed, t, (uint32_t)i, (uint32_t)c) *
         (long long)fma_in_b(seed, t, (uint32_t)i, (uint32_t)c);
  return s;
}

// -------------------------------------------------- tensor-core exactness ----
// A (16 x K, row-major) times B (K x 16, column-major), FP16 inputs in [-2, 2],
// FP32 accumulate. |C| <= reps * 4 * K, which is exact in FP32 (and well inside
// the precision of the tensor cores' internal accumulation).

constexpr int kTcK = 256;
constexpr int kTcReps = 8;
constexpr int kTcWarpsPerBlock = 4;

GC_HD inline int tc_a_value(uint32_t seed, uint32_t m, uint32_t k) {
  return (int)(mix32((uint64_t)m * kTcK + k, seed) % 5u) - 2;
}
GC_HD inline int tc_b_value(uint32_t seed, uint32_t k, uint32_t n) {
  return (int)(mix32((uint64_t)n * kTcK + k, seed ^ 0xA5A5F00Du) % 5u) - 2;
}

inline long long tc_expected_value(uint32_t seed, int m, int n) {
  long long s = 0;
  for (int k = 0; k < kTcK; ++k)
    s += (long long)tc_a_value(seed, (uint32_t)m, (uint32_t)k) *
         (long long)tc_b_value(seed, (uint32_t)k, (uint32_t)n);
  return s * kTcReps;
}

// --------------------------------------------------- FP32 throughput ----
// Eight independent FMA chains per thread; a = 0.999, b = 0.001 keeps values
// bounded (they converge to 1.0) so no NaNs/denormals slow anything down.
constexpr int kFlopsChains = 8;
constexpr int kFlopsInner = 16;
constexpr int kFlopsThreads = 256;

GC_HD inline double flops_per_thread(int iters) {
  return 2.0 * (double)kFlopsChains * (double)kFlopsInner * (double)iters;
}

}  // namespace gc
