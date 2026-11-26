#include "backend.h"

namespace gc {

void merge_vram_errors(VramErrorState& accum, const VramErrorState& pass) {
  accum.count += pass.count;
  for (int b = 0; b < 32; ++b) accum.bit_counts[b] += pass.bit_counts[b];
  unsigned int stored = pass.logged < (unsigned)kVramErrLogCap ? pass.logged : (unsigned)kVramErrLogCap;
  for (unsigned int i = 0; i < stored; ++i) {
    if (accum.logged < (unsigned)kVramErrLogCap) accum.log[accum.logged] = pass.log[i];
    accum.logged++;
  }
  // Entries the device could not store still count toward `logged`.
  if (pass.logged > stored) accum.logged += pass.logged - stored;
}

}  // namespace gc
