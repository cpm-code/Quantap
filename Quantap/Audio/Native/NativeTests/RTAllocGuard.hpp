#pragma once

// Test-only RT allocation detector (counts new/delete and malloc logger calls).

#include <cstdint>

namespace quantap::native_test {

struct RTAllocCounts {
    uint64_t news = 0;
    uint64_t deletes = 0;
    uint64_t mallocs = 0;
    uint64_t frees = 0;
    uint64_t total() const { return news + deletes + mallocs + frees; }
};

void rtAllocArm();
RTAllocCounts rtAllocDisarm();
/// True when malloc logger hook is active in this process (new/delete always work).
bool rtAllocMallocHookLive();

} // namespace quantap::native_test
