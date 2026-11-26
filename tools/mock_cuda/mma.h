// Syntax-check stand-in for mma.h: the nvcuda::wmma calls used by
// backend_cuda.cu, with the shapes of the real API.
#pragma once
#include "cuda_fp16.h"

namespace nvcuda {
namespace wmma {
struct row_major {};
struct col_major {};
struct matrix_a {};
struct matrix_b {};
struct accumulator {};
enum layout_t { mem_row_major, mem_col_major };

template <typename Use, int m, int n, int k, typename T, typename Layout = void>
class fragment {
 public:
  T x[8];
};

template <typename Use, int m, int n, int k, typename T, typename Layout>
__device__ void fill_fragment(fragment<Use, m, n, k, T, Layout>& a, const T& v);

template <typename Use, int m, int n, int k, typename T, typename Layout>
__device__ void load_matrix_sync(fragment<Use, m, n, k, T, Layout>& a, const T* mptr, unsigned ldm);

template <int m, int n, int k, typename T>
__device__ void store_matrix_sync(T* mptr, const fragment<accumulator, m, n, k, T, void>& a, unsigned ldm,
                                  layout_t layout);

template <int m, int n, int k, typename Ta, typename LA, typename Tb, typename LB, typename Tc>
__device__ void mma_sync(fragment<accumulator, m, n, k, Tc, void>& d, const fragment<matrix_a, m, n, k, Ta, LA>& a,
                         const fragment<matrix_b, m, n, k, Tb, LB>& b, const fragment<accumulator, m, n, k, Tc, void>& c);
}  // namespace wmma
}  // namespace nvcuda
