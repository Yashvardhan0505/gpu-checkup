// CUDA backend: the GPU side of every test.
//
// Every kernel is kept short (milliseconds), because on Windows a GPU that
// drives a display is reset by the TDR watchdog if one launch runs ~2 s.
#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <mma.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "backend.h"

namespace gc {
namespace {

// ------------------------------------------------------------------ kernels

__device__ __forceinline__ unsigned int gc_smid() {
  unsigned int r;
  asm volatile("mov.u32 %0, %%smid;" : "=r"(r));
  return r;
}

__global__ void k_fill(uint32_t* p, uint64_t n, uint64_t base, PatternParams pp, bool invert) {
  uint64_t stride = (uint64_t)gridDim.x * blockDim.x;
  for (uint64_t i = (uint64_t)blockIdx.x * blockDim.x + threadIdx.x; i < n; i += stride)
    vram_fill_word(p, i, base, pp, invert);
}

__global__ void k_verify(uint32_t* p, uint64_t n, uint64_t base, PatternParams pp, bool invert,
                         bool write_complement, VramErrorState* st) {
  uint64_t stride = (uint64_t)gridDim.x * blockDim.x;
  for (uint64_t i = (uint64_t)blockIdx.x * blockDim.x + threadIdx.x; i < n; i += stride)
    vram_verify_word(p, i, base, pp, invert, write_complement, st);
}

__global__ void k_flip_bit(uint32_t* p, uint32_t mask) {
  if (blockIdx.x == 0 && threadIdx.x == 0) *p ^= mask;
}

__global__ void k_fma_exact(float* out, unsigned int* smids, uint32_t seed, int iters) {
  float acc[kFmaChains];
  fma_exact_thread(seed, threadIdx.x, iters, acc);
  size_t base = ((size_t)blockIdx.x * blockDim.x + threadIdx.x) * kFmaChains;
  GC_UNROLL
  for (int c = 0; c < kFmaChains; ++c) out[base + c] = acc[c];
  if (threadIdx.x == 0) smids[blockIdx.x] = gc_smid();
}

// One warp computes C(16x16) = reps * A(16xK, row-major) * B(Kx16, col-major).
// Every warp computes the same product, so a wrong value pins a specific SM.
__global__ void k_wmma_exact(const __half* A, const __half* B, float* out, unsigned int* smids) {
#if defined(__CUDA_ARCH__) && (__CUDA_ARCH__ >= 700)
  using namespace nvcuda;
  int warp = (int)(blockIdx.x * (blockDim.x / 32) + threadIdx.x / 32);
  wmma::fragment<wmma::matrix_a, 16, 16, 16, __half, wmma::row_major> a;
  wmma::fragment<wmma::matrix_b, 16, 16, 16, __half, wmma::col_major> b;
  wmma::fragment<wmma::accumulator, 16, 16, 16, float> c;
  wmma::fill_fragment(c, 0.0f);
  for (int rep = 0; rep < kTcReps; ++rep) {
    for (int k = 0; k < kTcK; k += 16) {
      wmma::load_matrix_sync(a, A + k, kTcK);
      wmma::load_matrix_sync(b, B + k, kTcK);
      wmma::mma_sync(c, a, b, c);
    }
  }
  wmma::store_matrix_sync(out + (size_t)warp * 256, c, 16, wmma::mem_row_major);
  if ((threadIdx.x & 31) == 0) smids[warp] = gc_smid();
#endif
}

// FP32 throughput and heat load: 8 independent FMA chains per thread.
__global__ void k_flops(float* out, int iters, float a, float b) {
  float x0 = threadIdx.x * 1e-4f;
  float x1 = x0 + 0.1f, x2 = x0 + 0.2f, x3 = x0 + 0.3f;
  float x4 = x0 + 0.4f, x5 = x0 + 0.5f, x6 = x0 + 0.6f, x7 = x0 + 0.7f;
  for (int i = 0; i < iters; ++i) {
    GC_UNROLL
    for (int j = 0; j < kFlopsInner; ++j) {
      x0 = fmaf(x0, a, b);
      x1 = fmaf(x1, a, b);
      x2 = fmaf(x2, a, b);
      x3 = fmaf(x3, a, b);
      x4 = fmaf(x4, a, b);
      x5 = fmaf(x5, a, b);
      x6 = fmaf(x6, a, b);
      x7 = fmaf(x7, a, b);
    }
  }
  out[(size_t)blockIdx.x * blockDim.x + threadIdx.x] = x0 + x1 + x2 + x3 + x4 + x5 + x6 + x7;
}

// ---- heavy heat-test load
//
// Games keep the shader units, tensor cores and memory busy at the same time;
// the FP32 kernel alone leaves most of a GPU's power budget unused (a real RTX
// 5050 Laptop drew 56 W of its 100 W). In this kernel every block splits its
// warps between the three, so they all run at once on every SM: 4 warps on the
// tensor cores, 3 on FP32 FMA chains, 1 streaming memory. Every warp runs until
// the same deadline, read from the GPU's global nanosecond timer, so the launch
// lasts `run_ns` whatever the clocks do (short, for the Windows TDR watchdog) and
// no unit sits idle waiting for another.
constexpr int kBurnThreads = 256;  // 8 warps
constexpr int kBurnTensorWarps = 4;
constexpr int kBurnMemWarps = 1;   // the last warp(s) of each block
static_assert(kBurnTensorWarps + kBurnMemWarps < kBurnThreads / 32, "the FP32 warps need at least one warp");

__device__ __forceinline__ unsigned long long gc_globaltimer() {
  unsigned long long t;
  asm volatile("mov.u64 %0, %%globaltimer;" : "=l"(t));
  return t;
}

__global__ void __launch_bounds__(kBurnThreads) k_burn(const __half* tc_a, const __half* tc_b, float* out,
                                                        const float4* __restrict__ mem_a, float4* __restrict__ mem_b,
                                                        size_t mem_n, unsigned long long run_ns, int use_tc) {
  const unsigned long long end = gc_globaltimer() + run_ns;
  // A second stop, by SM clock cycles (5 per nanosecond, more than any GPU clocks),
  // so a stuck timer cannot keep the kernel running into the TDR watchdog: at 1 GHz
  // a 30 ms launch would end after 150 ms at most.
  const long long c0 = clock64(), max_cycles = (long long)run_ns * 5;
  auto keep_going = [&]() { return gc_globaltimer() < end && clock64() - c0 < max_cycles; };
  const int warp = threadIdx.x / 32, lane = threadIdx.x & 31;
  float sink = 0.0f;
  if (warp >= kBurnThreads / 32 - kBurnMemWarps) {
    // Memory: each block streams its own slice of the buffer, 4 loads in flight per lane.
    size_t slice = mem_n / gridDim.x;
    const float4* src = mem_a + slice * blockIdx.x;
    float4* dst = mem_b + slice * blockIdx.x;
    const size_t step = 32 * 4;
    while (slice >= step && keep_going()) {
      for (size_t i = lane; i + 96 < slice; i += step) {
        float4 v0 = src[i], v1 = src[i + 32], v2 = src[i + 64], v3 = src[i + 96];
        dst[i] = v0;
        dst[i + 32] = v1;
        dst[i + 64] = v2;
        dst[i + 96] = v3;
      }
    }
    if (slice < step)  // no buffer: keep the warp busy on arithmetic instead
      use_tc = 0;
    else
      return;
  }
#if defined(__CUDA_ARCH__) && (__CUDA_ARCH__ >= 700)
  if (use_tc && warp < kBurnTensorWarps) {
    using namespace nvcuda;
    wmma::fragment<wmma::matrix_a, 16, 16, 16, __half, wmma::row_major> a;
    wmma::fragment<wmma::matrix_b, 16, 16, 16, __half, wmma::col_major> b;
    wmma::fragment<wmma::accumulator, 16, 16, 16, float> c0, c1;
    wmma::load_matrix_sync(a, tc_a, 16);
    wmma::load_matrix_sync(b, tc_b, 16);
    wmma::fill_fragment(c0, 0.0f);
    wmma::fill_fragment(c1, 0.0f);
    while (keep_going()) {
      for (int j = 0; j < 64; ++j) {  // two independent chains keep the tensor pipe full
        wmma::mma_sync(c0, a, b, c0);
        wmma::mma_sync(c1, a, b, c1);
      }
    }
    sink = c0.x[0] + c1.x[0];
    out[(size_t)blockIdx.x * blockDim.x + threadIdx.x] = sink;
    return;
  }
#endif
  (void)tc_a;
  (void)tc_b;
  (void)use_tc;
  // FP32: the same eight FMA chains as k_flops.
  float x0 = threadIdx.x * 1e-4f;
  float x1 = x0 + 0.1f, x2 = x0 + 0.2f, x3 = x0 + 0.3f;
  float x4 = x0 + 0.4f, x5 = x0 + 0.5f, x6 = x0 + 0.6f, x7 = x0 + 0.7f;
  const float fa = 0.999f, fb = 0.001f;
  while (keep_going()) {
    for (int i = 0; i < 64; ++i) {
      GC_UNROLL
      for (int j = 0; j < kFlopsInner; ++j) {
        x0 = fmaf(x0, fa, fb);
        x1 = fmaf(x1, fa, fb);
        x2 = fmaf(x2, fa, fb);
        x3 = fmaf(x3, fa, fb);
        x4 = fmaf(x4, fa, fb);
        x5 = fmaf(x5, fa, fb);
        x6 = fmaf(x6, fa, fb);
        x7 = fmaf(x7, fa, fb);
      }
    }
  }
  sink = x0 + x1 + x2 + x3 + x4 + x5 + x6 + x7;
  out[(size_t)blockIdx.x * blockDim.x + threadIdx.x] = sink;
}

__global__ void k_copy(const float4* __restrict__ src, float4* __restrict__ dst, size_t n) {
  size_t stride = (size_t)gridDim.x * blockDim.x;
  for (size_t i = (size_t)blockIdx.x * blockDim.x + threadIdx.x; i < n; i += stride) dst[i] = src[i];
}

// --------------------------------------------------------------- utilities

uint16_t fp16_small_int(int v) {  // exact FP16 bit patterns for -2..2
  switch (v) {
    case -2: return 0xC000;
    case -1: return 0xBC00;
    case 1: return 0x3C00;
    case 2: return 0x4000;
    default: return 0x0000;
  }
}

std::string format_uuid(const cudaUUID_t& u) {
  const unsigned char* b = reinterpret_cast<const unsigned char*>(u.bytes);
  return fmt("GPU-%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3],
             b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

struct DevMem {
  void* p = nullptr;
  DevMem() = default;
  DevMem(const DevMem&) = delete;
  DevMem& operator=(const DevMem&) = delete;
  ~DevMem() {
    if (p) cudaFree(p);
  }
};

struct HostMem {
  void* p = nullptr;
  HostMem() = default;
  HostMem(const HostMem&) = delete;
  HostMem& operator=(const HostMem&) = delete;
  ~HostMem() {
    if (p) cudaFreeHost(p);
  }
};

struct EventPair {
  cudaEvent_t a = nullptr, b = nullptr;
  EventPair() {
    cudaEventCreate(&a);
    cudaEventCreate(&b);
  }
  EventPair(const EventPair&) = delete;
  EventPair& operator=(const EventPair&) = delete;
  ~EventPair() {
    if (a) cudaEventDestroy(a);
    if (b) cudaEventDestroy(b);
  }
};

struct Chunk {
  uint32_t* ptr;
  uint64_t words;
};

// ----------------------------------------------------------------- backend

class CudaBackend : public Backend {
 public:
  ~CudaBackend() override {
    vram_release();
    stress_release();
    fp32_release();
    if (d_err_) cudaFree(d_err_);
  }

  std::string name() const override { return "CUDA"; }
  bool simulated() const override { return false; }

  int device_count(std::string& err) override {
    int n = 0;
    cudaError_t e = cudaGetDeviceCount(&n);
    if (e != cudaSuccess) {
      err = cudaGetErrorString(e);
      if (e == cudaErrorInsufficientDriver)
        err += ": the NVIDIA driver is older than the CUDA version this tool was built with; update the driver";
      return 0;
    }
    return n;
  }

  std::string device_name(int index) override {
    cudaDeviceProp p;
    if (cudaGetDeviceProperties(&p, index) == cudaSuccess) return p.name;
    return "unknown";
  }

  bool open(int index, DeviceInfo& d, std::string& err) override {
    cudaError_t e = cudaSetDevice(index);
    if (e != cudaSuccess) {
      err = std::string("could not select GPU: ") + cudaGetErrorString(e);
      return false;
    }
    cudaDeviceProp p;
    e = cudaGetDeviceProperties(&p, index);
    if (e != cudaSuccess) {
      err = std::string("could not read GPU properties: ") + cudaGetErrorString(e);
      return false;
    }
    // Creating the context here surfaces "device busy" / out-of-memory early.
    e = cudaFree(nullptr);
    if (e != cudaSuccess) {
      err = std::string("could not start CUDA on this GPU: ") + cudaGetErrorString(e);
      return false;
    }
    d.index = index;
    d.name = p.name;
    d.total_mem = p.totalGlobalMem;
    d.uuid = format_uuid(p.uuid);
    d.cc_major = attr(cudaDevAttrComputeCapabilityMajor, index);
    d.cc_minor = attr(cudaDevAttrComputeCapabilityMinor, index);
    d.sm_count = attr(cudaDevAttrMultiProcessorCount, index);
    d.l2_bytes = attr(cudaDevAttrL2CacheSize, index);
    d.bus_width_bits = attr(cudaDevAttrGlobalMemoryBusWidth, index);
    d.tcc = attr(cudaDevAttrTccDriver, index) != 0;
    char bus[64] = {0};
    if (cudaDeviceGetPCIBusId(bus, (int)sizeof(bus), index) == cudaSuccess) d.pci_bus_id = bus;
    cudaDriverGetVersion(&d.cuda_driver_version);
    cudaRuntimeGetVersion(&d.cuda_runtime_version);
    d.free_mem = free_memory();

    sms_ = d.sm_count > 0 ? d.sm_count : 1;
    cc_major_ = d.cc_major;
    max_threads_per_sm_ = attr(cudaDevAttrMaxThreadsPerMultiProcessor, index);
    if (max_threads_per_sm_ <= 0) max_threads_per_sm_ = 1024;
    e = cudaMalloc(&d_err_, sizeof(VramErrorState));
    if (e != cudaSuccess) {
      err = std::string("could not allocate a small GPU buffer: ") + cudaGetErrorString(e);
      return false;
    }
    return true;
  }

  bool healthy() const override { return healthy_; }

  uint64_t free_memory() override {
    size_t fr = 0, tot = 0;
    if (cudaMemGetInfo(&fr, &tot) != cudaSuccess) return 0;
    return fr;
  }

  // ------------------------------------------------------------ transfers

  PcieResult pcie_bandwidth(size_t bytes, int reps) override {
    HostMem h;
    DevMem dbuf;
    check(cudaMallocHost(&h.p, bytes), "cudaMallocHost");
    check(cudaMalloc(&dbuf.p, bytes), "cudaMalloc");
    std::memset(h.p, 0x5A, bytes);
    EventPair ev;
    PcieResult r;
    r.bytes = bytes;
    r.reps = reps;
    r.trials = 5;
    // Warm up for a full second, both directions. Laptops in particular take a while to
    // bring the link, CPU and memory out of their power-saving states: one copy each way
    // was not enough, and the first run of a session measured lowest.
    auto w0 = std::chrono::steady_clock::now();
    int warm = 0;
    do {
      check(cudaMemcpy(dbuf.p, h.p, bytes, cudaMemcpyHostToDevice), "cudaMemcpy H2D");
      check(cudaMemcpy(h.p, dbuf.p, bytes, cudaMemcpyDeviceToHost), "cudaMemcpy D2H");
      r.warmup_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count();
    } while (++warm < 2 || r.warmup_s < 1.0);
    // Best of five runs per direction: a laptop or desktop can stall one run for a moment
    // (CPU power states, background work), which would make a healthy link look slow.
    // Every run is kept so the report can show how much they varied.
    auto timed = [&](cudaMemcpyKind kind, void* dst, const void* src, std::vector<double>& runs) {
      for (int t = 0; t < r.trials; ++t) {
        check(cudaEventRecord(ev.a, 0), "cudaEventRecord");
        for (int i = 0; i < reps; ++i) check(cudaMemcpyAsync(dst, src, bytes, kind, 0), "cudaMemcpyAsync");
        runs.push_back(gbps((double)bytes * reps, elapsed(ev)));
      }
      return *std::max_element(runs.begin(), runs.end());
    };
    r.h2d_gbps = timed(cudaMemcpyHostToDevice, dbuf.p, h.p, r.h2d_runs);
    r.d2h_gbps = timed(cudaMemcpyDeviceToHost, h.p, dbuf.p, r.d2h_runs);
    return r;
  }

  BandwidthResult mem_bandwidth(size_t bytes, int reps) override {
    DevMem a, b;
    check(cudaMalloc(&a.p, bytes), "cudaMalloc");
    check(cudaMalloc(&b.p, bytes), "cudaMalloc");
    check(cudaMemset(a.p, 1, bytes), "cudaMemset");
    check(cudaMemset(b.p, 0, bytes), "cudaMemset");
    size_t n = bytes / sizeof(float4);
    int blocks = grid_for(n);
    float4* fa = (float4*)a.p;
    float4* fb = (float4*)b.p;
    k_copy<<<blocks, 256>>>(fa, fb, n);  // warm-up
    check(cudaGetLastError(), "copy kernel launch");
    check(cudaDeviceSynchronize(), "copy kernel");
    EventPair ev;
    auto timed = [&](int count) {
      check(cudaEventRecord(ev.a, 0), "cudaEventRecord");
      for (int i = 0; i < count; ++i) {
        if (i & 1) k_copy<<<blocks, 256>>>(fb, fa, n);
        else k_copy<<<blocks, 256>>>(fa, fb, n);
      }
      check(cudaGetLastError(), "copy kernel launch");
      return elapsed(ev);
    };
    // A short first batch sizes the measured one to ~0.4 s, long enough for the clocks to
    // settle and for telemetry to see the memory clock under load. Each copy stays short.
    float ms = timed(reps);
    if (ms > 0.0f && ms < 400.0f) {
      reps = std::min(4000, std::max(reps, (int)(reps * 400.0f / ms)));
      ms = timed(reps);
    }
    BandwidthResult r;
    r.bytes = bytes;
    r.reps = reps;
    r.copy_gbps = gbps(2.0 * (double)bytes * reps, ms);
    return r;
  }

  // ---------------------------------------------------------- throughput

  int fp32_calibrate(double target_ms) override {
    fp32_release();
    fp32_blocks_ = flops_blocks();
    check(cudaMalloc(&fp32_out_, (size_t)fp32_blocks_ * kFlopsThreads * sizeof(float)), "cudaMalloc");
    return calibrate_flops((float*)fp32_out_, fp32_blocks_, target_ms);
  }

  FlopsResult fp32_run(int iters, int launches) override {
    if (!fp32_out_) fp32_calibrate(25.0);
    EventPair ev;
    check(cudaEventRecord(ev.a, 0), "cudaEventRecord");
    for (int i = 0; i < launches; ++i)
      k_flops<<<fp32_blocks_, kFlopsThreads>>>((float*)fp32_out_, iters, 0.999f, 0.001f);
    check(cudaGetLastError(), "FMA kernel launch");
    float ms = elapsed(ev);
    FlopsResult r;
    r.launches = launches;
    r.seconds = ms / 1000.0;
    r.ms_per_launch = launches ? ms / launches : 0.0;
    double flops = (double)fp32_blocks_ * kFlopsThreads * flops_per_thread(iters) * launches;
    r.tflops = ms > 0 ? flops / (ms / 1000.0) / 1e12 : 0.0;
    return r;
  }

  // ---------------------------------------------------------- correctness

  ExactResult fma_exactness(uint32_t seed) override {
    ExactResult r;
    r.ran = true;
    const int blocks = sms_ * 4, threads = kFmaThreads;
    const size_t nvals = (size_t)blocks * threads * kFmaChains;
    DevMem out, sm;
    check(cudaMalloc(&out.p, nvals * sizeof(float)), "cudaMalloc");
    check(cudaMalloc(&sm.p, (size_t)blocks * sizeof(unsigned int)), "cudaMalloc");
    k_fma_exact<<<blocks, threads>>>((float*)out.p, (unsigned int*)sm.p, seed, kFmaIters);
    check(cudaGetLastError(), "FMA check launch");
    check(cudaDeviceSynchronize(), "FMA check");
    std::vector<float> h(nvals);
    std::vector<unsigned int> smids((size_t)blocks);
    check(cudaMemcpy(h.data(), out.p, nvals * sizeof(float), cudaMemcpyDeviceToHost), "cudaMemcpy");
    check(cudaMemcpy(smids.data(), sm.p, smids.size() * sizeof(unsigned int), cudaMemcpyDeviceToHost), "cudaMemcpy");

    std::vector<long long> expected((size_t)threads * kFmaChains);
    for (int t = 0; t < threads; ++t)
      for (int c = 0; c < kFmaChains; ++c)
        expected[(size_t)t * kFmaChains + c] = fma_expected_value(seed, (uint32_t)t, kFmaIters, c);

    std::set<unsigned> seen, bad;
    for (int blk = 0; blk < blocks; ++blk) {
      seen.insert(smids[(size_t)blk]);
      bool blk_bad = false;
      for (int t = 0; t < threads; ++t)
        for (int c = 0; c < kFmaChains; ++c) {
          float got = h[((size_t)blk * threads + t) * kFmaChains + c];
          long long want = expected[(size_t)t * kFmaChains + c];
          r.values_checked++;
          if ((double)got != (double)want) {
            if (r.mismatches == 0)
              r.first_mismatch = fmt("block %d (SM %u), thread %d, chain %d: expected %lld, got %.1f", blk,
                                     smids[(size_t)blk], t, c, want, (double)got);
            r.mismatches++;
            blk_bad = true;
          }
        }
      if (blk_bad) {
        r.bad_units++;
        bad.insert(smids[(size_t)blk]);
      }
    }
    r.units = blocks;
    r.sms_seen = (int)seen.size();
    r.bad_smids.assign(bad.begin(), bad.end());
    return r;
  }

  ExactResult tensor_exactness(uint32_t seed) override {
    ExactResult r;
    if (cc_major_ < 7) {
      r.ran = false;
      r.not_run_reason = "Needs tensor cores (compute capability 7.0 or newer)";
      return r;
    }
    r.ran = true;
    std::vector<uint16_t> ha((size_t)16 * kTcK), hb((size_t)16 * kTcK);
    for (int m = 0; m < 16; ++m)
      for (int k = 0; k < kTcK; ++k) ha[(size_t)m * kTcK + k] = fp16_small_int(tc_a_value(seed, (uint32_t)m, (uint32_t)k));
    for (int n = 0; n < 16; ++n)
      for (int k = 0; k < kTcK; ++k) hb[(size_t)n * kTcK + k] = fp16_small_int(tc_b_value(seed, (uint32_t)k, (uint32_t)n));
    const int blocks = sms_ * 4;
    const int warps = blocks * kTcWarpsPerBlock;
    DevMem da, db, out, sm;
    check(cudaMalloc(&da.p, ha.size() * sizeof(uint16_t)), "cudaMalloc");
    check(cudaMalloc(&db.p, hb.size() * sizeof(uint16_t)), "cudaMalloc");
    check(cudaMalloc(&out.p, (size_t)warps * 256 * sizeof(float)), "cudaMalloc");
    check(cudaMalloc(&sm.p, (size_t)warps * sizeof(unsigned int)), "cudaMalloc");
    check(cudaMemcpy(da.p, ha.data(), ha.size() * sizeof(uint16_t), cudaMemcpyHostToDevice), "cudaMemcpy");
    check(cudaMemcpy(db.p, hb.data(), hb.size() * sizeof(uint16_t), cudaMemcpyHostToDevice), "cudaMemcpy");
    k_wmma_exact<<<blocks, 32 * kTcWarpsPerBlock>>>((const __half*)da.p, (const __half*)db.p, (float*)out.p,
                                                    (unsigned int*)sm.p);
    check(cudaGetLastError(), "tensor-core check launch");
    check(cudaDeviceSynchronize(), "tensor-core check");
    std::vector<float> h((size_t)warps * 256);
    std::vector<unsigned int> smids((size_t)warps);
    check(cudaMemcpy(h.data(), out.p, h.size() * sizeof(float), cudaMemcpyDeviceToHost), "cudaMemcpy");
    check(cudaMemcpy(smids.data(), sm.p, smids.size() * sizeof(unsigned int), cudaMemcpyDeviceToHost), "cudaMemcpy");

    std::vector<long long> expected(256);
    for (int m = 0; m < 16; ++m)
      for (int n = 0; n < 16; ++n) expected[(size_t)m * 16 + n] = tc_expected_value(seed, m, n);
    std::set<unsigned> seen, bad;
    for (int w = 0; w < warps; ++w) {
      seen.insert(smids[(size_t)w]);
      bool wbad = false;
      for (int i = 0; i < 256; ++i) {
        float got = h[(size_t)w * 256 + i];
        r.values_checked++;
        if ((double)got != (double)expected[(size_t)i]) {
          if (r.mismatches == 0)
            r.first_mismatch = fmt("warp %d (SM %u), element (%d,%d): expected %lld, got %.1f", w,
                                   smids[(size_t)w], i / 16, i % 16, expected[(size_t)i], (double)got);
          r.mismatches++;
          wbad = true;
        }
      }
      if (wbad) {
        r.bad_units++;
        bad.insert(smids[(size_t)w]);
      }
    }
    r.units = warps;
    r.sms_seen = (int)seen.size();
    r.bad_smids.assign(bad.begin(), bad.end());
    return r;
  }

  // ----------------------------------------------------------------- VRAM

  uint64_t vram_allocate(uint64_t target) override {
    vram_release();
    const uint64_t mb = 1ull << 20;
    const uint64_t chunk = target >= (4ull << 30) ? 256 * mb : 64 * mb;
    uint64_t got = 0;
    while (got + 16 * mb <= target) {
      uint64_t sz = std::min(chunk, target - got);
      sz &= ~(2 * mb - 1);
      if (sz < 16 * mb) break;
      void* p = nullptr;
      cudaError_t e = cudaMalloc(&p, sz);
      if (e == cudaErrorMemoryAllocation) {
        cudaGetLastError();  // not sticky: clear it and test what we have
        break;
      }
      check(e, "cudaMalloc (VRAM test)");
      chunks_.push_back(Chunk{(uint32_t*)p, sz / 4});
      got += sz;
    }
    return got;
  }

  void vram_fill(const PatternParams& p, bool invert) override {
    uint64_t base = 0;
    for (const Chunk& c : chunks_) {
      k_fill<<<grid_for(c.words), 256>>>(c.ptr, c.words, base, p, invert);
      check(cudaGetLastError(), "VRAM fill launch");
      base += c.words;
    }
    check(cudaDeviceSynchronize(), "VRAM fill");
  }

  unsigned long long vram_verify(const PatternParams& p, bool invert, bool write_complement,
                                 VramErrorState& accum) override {
    check(cudaMemset(d_err_, 0, sizeof(VramErrorState)), "cudaMemset");
    uint64_t base = 0;
    for (const Chunk& c : chunks_) {
      k_verify<<<grid_for(c.words), 256>>>(c.ptr, c.words, base, p, invert, write_complement, d_err_);
      check(cudaGetLastError(), "VRAM verify launch");
      base += c.words;
    }
    check(cudaDeviceSynchronize(), "VRAM verify");
    VramErrorState h;
    check(cudaMemcpy(&h, d_err_, sizeof(h), cudaMemcpyDeviceToHost), "cudaMemcpy");
    merge_vram_errors(accum, h);
    return h.count;
  }

  int vram_inject_errors(int count, uint32_t seed) override {
    uint64_t total = 0;
    for (const Chunk& c : chunks_) total += c.words;
    if (total == 0 || count <= 0) return 0;
    std::set<uint64_t> picked;
    uint64_t x = seed ? seed : 1;
    int guard = 0;
    while ((int)picked.size() < count && guard++ < count * 100) {
      x = x * 6364136223846793005ull + 1442695040888963407ull;
      picked.insert((x >> 11) % total);
    }
    for (uint64_t g : picked) {
      uint64_t off = g;
      for (const Chunk& c : chunks_) {
        if (off < c.words) {
          k_flip_bit<<<1, 1>>>(c.ptr + off, 1u << (mix32(g, seed) & 31u));
          break;
        }
        off -= c.words;
      }
    }
    check(cudaGetLastError(), "fault injection launch");
    check(cudaDeviceSynchronize(), "fault injection");
    return (int)picked.size();
  }

  void vram_release() override {
    for (const Chunk& c : chunks_) cudaFree(c.ptr);
    chunks_.clear();
  }

  // --------------------------------------------------------------- stress

  bool stress_prepare(double target_ms, bool heavy) override {
    stress_release();
    stress_heavy_ = heavy;
    stress_ms_ = target_ms;
    stress_blocks_ = flops_blocks();
    if (heavy) {
      int per_sm = 0;
      check(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&per_sm, k_burn, kBurnThreads, 0), "occupancy");
      if (per_sm < 1) per_sm = 1;
      stress_blocks_ = sms_ * per_sm;  // one wave: every block runs from the start
    }
    const int threads = heavy ? kBurnThreads : kFlopsThreads;
    check(cudaMalloc(&stress_out_, (size_t)stress_blocks_ * threads * sizeof(float)), "cudaMalloc");
    // Memory sweep buffers: keep them modest so the VRAM test still gets most of the memory.
    uint64_t fr = free_memory();
    size_t bytes = (size_t)std::min<uint64_t>(128ull << 20, fr / 16);
    bytes &= ~(size_t)((1u << 20) - 1);
    if (bytes >= (8u << 20)) {
      check(cudaMalloc(&stress_a_, bytes), "cudaMalloc");
      check(cudaMalloc(&stress_b_, bytes), "cudaMalloc");
      check(cudaMemset(stress_a_, 3, bytes), "cudaMemset");
      stress_n_ = bytes / sizeof(float4);
    }
    if (heavy) {
      // Tensor-core operands: small non-zero integers of both signs (zeros switch
      // fewer transistors and draw less power). Each launch starts its sums from
      // zero, and they stay far below FP32's range within one launch.
      stress_tc_ = cc_major_ >= 7;
      if (stress_tc_) {
        std::vector<uint16_t> h(2 * 256);
        for (int i = 0; i < 512; ++i) h[i] = fp16_small_int((int)((i * 7 + 3) % 5) - 2);
        check(cudaMalloc(&stress_tc_buf_, h.size() * sizeof(uint16_t)), "cudaMalloc");
        check(cudaMemcpy(stress_tc_buf_, h.data(), h.size() * sizeof(uint16_t), cudaMemcpyHostToDevice),
              "cudaMemcpy");
      }
      stress_step();  // module load, and a first check that the kernel runs here
      check(cudaDeviceSynchronize(), "heat-test kernel");
      return true;
    }
    // ~85% of the step is the FMA kernel, the rest is the memory sweep.
    stress_iters_ = calibrate_flops((float*)stress_out_, stress_blocks_, target_ms * 0.85);
    return false;
  }

  double stress_step() override {
    EventPair ev;
    check(cudaEventRecord(ev.a, 0), "cudaEventRecord");
    if (stress_heavy_) {
      const __half* tc = (const __half*)stress_tc_buf_;
      k_burn<<<stress_blocks_, kBurnThreads>>>(tc, tc ? tc + 256 : nullptr, (float*)stress_out_,
                                               (const float4*)stress_a_, (float4*)stress_b_, stress_n_,
                                               (unsigned long long)(stress_ms_ * 1e6), stress_tc_ ? 1 : 0);
      check(cudaGetLastError(), "heat-test launch");
      return elapsed(ev);
    }
    k_flops<<<stress_blocks_, kFlopsThreads>>>((float*)stress_out_, stress_iters_, 0.999f, 0.001f);
    if (stress_n_) {
      k_copy<<<grid_for(stress_n_), 256>>>((const float4*)stress_a_, (float4*)stress_b_, stress_n_);
      k_copy<<<grid_for(stress_n_), 256>>>((const float4*)stress_b_, (float4*)stress_a_, stress_n_);
    }
    check(cudaGetLastError(), "heat-test launch");
    return elapsed(ev);
  }

  void stress_release() override {
    if (stress_out_) cudaFree(stress_out_);
    if (stress_a_) cudaFree(stress_a_);
    if (stress_b_) cudaFree(stress_b_);
    if (stress_tc_buf_) cudaFree(stress_tc_buf_);
    stress_out_ = stress_a_ = stress_b_ = stress_tc_buf_ = nullptr;
    stress_n_ = 0;
  }

 private:
  void fp32_release() {
    if (fp32_out_) cudaFree(fp32_out_);
    fp32_out_ = nullptr;
  }

  int attr(cudaDeviceAttr a, int dev) {
    int v = 0;
    if (cudaDeviceGetAttribute(&v, a, dev) != cudaSuccess) {
      cudaGetLastError();
      return 0;
    }
    return v;
  }

  // Throws with a readable message; marks the backend unusable if the CUDA
  // context did not survive the error.
  void check(cudaError_t e, const char* what) {
    if (e == cudaSuccess) return;
    std::string msg = std::string(what) + ": " + cudaGetErrorString(e);
    if (e == cudaErrorLaunchTimeout)
      msg += " (Windows reset the GPU: a kernel ran too long or the driver crashed)";
    if (e != cudaErrorMemoryAllocation && e != cudaErrorInvalidValue) {
      cudaGetLastError();
      if (cudaDeviceSynchronize() != cudaSuccess) healthy_ = false;
    }
    throw std::runtime_error(msg);
  }

  float elapsed(EventPair& ev) {
    check(cudaEventRecord(ev.b, 0), "cudaEventRecord");
    check(cudaEventSynchronize(ev.b), "GPU work");
    float ms = 0.0f;
    check(cudaEventElapsedTime(&ms, ev.a, ev.b), "cudaEventElapsedTime");
    return ms;
  }

  static double gbps(double bytes, float ms) { return ms > 0 ? bytes / (ms / 1000.0) / 1e9 : 0.0; }

  int grid_for(uint64_t n) const {
    uint64_t need = (n + 255) / 256;
    uint64_t cap = (uint64_t)sms_ * 8;
    return (int)std::max<uint64_t>(1, std::min(need, cap));
  }

  int flops_blocks() const {
    int per_sm = max_threads_per_sm_ / kFlopsThreads;
    if (per_sm < 1) per_sm = 1;
    return sms_ * per_sm;  // exactly one full wave
  }

  // Finds an iteration count whose launch takes about target_ms.
  int calibrate_flops(float* out, int blocks, double target_ms) {
    int iters = 256;
    EventPair ev;
    k_flops<<<blocks, kFlopsThreads>>>(out, iters, 0.999f, 0.001f);  // warm-up / module load
    check(cudaGetLastError(), "FMA kernel launch");
    check(cudaDeviceSynchronize(), "FMA kernel");
    float ms = 0.0f;
    for (int round = 0; round < 8; ++round) {
      check(cudaEventRecord(ev.a, 0), "cudaEventRecord");
      k_flops<<<blocks, kFlopsThreads>>>(out, iters, 0.999f, 0.001f);
      check(cudaGetLastError(), "FMA kernel launch");
      ms = elapsed(ev);
      if (ms >= 2.0f || iters >= (1 << 22)) break;
      iters *= 8;
    }
    if (ms <= 0.0f) return iters;
    double scaled = iters * (target_ms / ms);
    if (scaled < 16) scaled = 16;
    if (scaled > (double)(1 << 24)) scaled = (double)(1 << 24);
    return (int)scaled;
  }

  int sms_ = 1;
  int cc_major_ = 0;
  int max_threads_per_sm_ = 1024;
  bool healthy_ = true;
  VramErrorState* d_err_ = nullptr;
  std::vector<Chunk> chunks_;
  void* stress_out_ = nullptr;
  void* stress_a_ = nullptr;
  void* stress_b_ = nullptr;
  size_t stress_n_ = 0;
  int stress_blocks_ = 1;
  int stress_iters_ = 1024;
  bool stress_heavy_ = false;
  bool stress_tc_ = false;
  double stress_ms_ = 30.0;
  void* stress_tc_buf_ = nullptr;
  void* fp32_out_ = nullptr;
  int fp32_blocks_ = 1;
};

}  // namespace

std::unique_ptr<Backend> make_cuda_backend() { return std::unique_ptr<Backend>(new CudaBackend()); }

}  // namespace gc
