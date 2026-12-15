#include "RTAllocGuard.hpp"

#include <atomic>
#include <cstdlib>
#include <new>
#include <pthread.h>

// libmalloc's logger hook (the one malloc stack logging uses). Not in a
// public header; the symbol is exported by libsystem_malloc.
typedef void(QuantapMallocLogger)(
    uint32_t type, uintptr_t arg1, uintptr_t arg2, uintptr_t arg3, uintptr_t result, uint32_t skip);
extern "C" QuantapMallocLogger* malloc_logger;

namespace {

constexpr uint32_t kLogAllocate = 2;
constexpr uint32_t kLogDeallocate = 4;

// pthread_t compare, not thread_local: a TLV's first touch can allocate.
std::atomic<bool> gArmed{false};
std::atomic<pthread_t> gArmedThread{};
std::atomic<uint64_t> gNews{0};
std::atomic<uint64_t> gDeletes{0};
std::atomic<uint64_t> gMallocs{0};
std::atomic<uint64_t> gFrees{0};

bool onArmedThread() {
    return gArmed.load(std::memory_order_acquire) &&
           pthread_equal(gArmedThread.load(std::memory_order_relaxed), pthread_self()) != 0;
}

void logger(uint32_t type, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t) {
    if (!onArmedThread()) return;
    if ((type & kLogAllocate) != 0) gMallocs.fetch_add(1, std::memory_order_relaxed);
    if ((type & kLogDeallocate) != 0) gFrees.fetch_add(1, std::memory_order_relaxed);
}

#if !(defined(QUANTAP_NATIVE_ASAN_BUILD) && QUANTAP_NATIVE_ASAN_BUILD)
void* countedNew(size_t size) {
    if (onArmedThread()) gNews.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(size == 0 ? 1 : size);
    if (p == nullptr) throw std::bad_alloc();
    return p;
}

void countedDelete(void* p) {
    if (p == nullptr) return;
    if (onArmedThread()) gDeletes.fetch_add(1, std::memory_order_relaxed);
    std::free(p);
}
#endif

} // namespace

#if !(defined(QUANTAP_NATIVE_ASAN_BUILD) && QUANTAP_NATIVE_ASAN_BUILD)
void* operator new(size_t size) { return countedNew(size); }
void* operator new[](size_t size) { return countedNew(size); }
void* operator new(size_t size, const std::nothrow_t&) noexcept {
    if (onArmedThread()) gNews.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(size == 0 ? 1 : size);
}
void* operator new[](size_t size, const std::nothrow_t&) noexcept {
    if (onArmedThread()) gNews.fetch_add(1, std::memory_order_relaxed);
    return std::malloc(size == 0 ? 1 : size);
}
void operator delete(void* p) noexcept { countedDelete(p); }
void operator delete[](void* p) noexcept { countedDelete(p); }
void operator delete(void* p, size_t) noexcept { countedDelete(p); }
void operator delete[](void* p, size_t) noexcept { countedDelete(p); }
#endif

namespace quantap::native_test {

void rtAllocArm() {
    if (malloc_logger == nullptr) malloc_logger = logger;
    gNews.store(0, std::memory_order_relaxed);
    gDeletes.store(0, std::memory_order_relaxed);
    gMallocs.store(0, std::memory_order_relaxed);
    gFrees.store(0, std::memory_order_relaxed);
    gArmedThread.store(pthread_self(), std::memory_order_relaxed);
    gArmed.store(true, std::memory_order_release);
}

RTAllocCounts rtAllocDisarm() {
    gArmed.store(false, std::memory_order_release);
    RTAllocCounts c;
    c.news = gNews.load(std::memory_order_relaxed);
    c.deletes = gDeletes.load(std::memory_order_relaxed);
    c.mallocs = gMallocs.load(std::memory_order_relaxed);
    c.frees = gFrees.load(std::memory_order_relaxed);
    if (malloc_logger == logger) malloc_logger = nullptr;
    return c;
}

bool rtAllocMallocHookLive() {
    static int live = -1;
    if (live < 0) {
        rtAllocArm();
        void* volatile p = std::malloc(48);
        std::free(p);
        live = rtAllocDisarm().mallocs > 0 ? 1 : 0;
    }
    return live == 1;
}

} // namespace quantap::native_test
