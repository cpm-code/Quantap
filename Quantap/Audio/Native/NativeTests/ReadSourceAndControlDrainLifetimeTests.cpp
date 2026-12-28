#include "Control.h"
#include "NativeTestAssert.hpp"
#include "SSDPWireBridge.h"
#include "SerialQueueDispatch.hpp"
#include "USBChainBridge.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <dispatch/dispatch.h>
#include <fcntl.h>
#include <memory>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace {

struct TrackedCommandCtx {
    std::atomic<int>* runCount = nullptr;
    std::atomic<int>* releaseCount = nullptr;
    uint64_t canary = 0xC0FFEE1234567890ULL;

    ~TrackedCommandCtx() { canary = 0; }
};

int runTrackedCommand(void* raw) {
    auto* ctx = static_cast<TrackedCommandCtx*>(raw);
    QUANTAP_NATIVE_EXPECT_EQ(ctx->canary, 0xC0FFEE1234567890ULL);
    ctx->runCount->fetch_add(1, std::memory_order_relaxed);
    return 1;
}

void releaseTrackedCommand(void* raw) {
    auto ctx = std::unique_ptr<TrackedCommandCtx>(static_cast<TrackedCommandCtx*>(raw));
    QUANTAP_NATIVE_EXPECT_EQ(ctx->canary, 0xC0FFEE1234567890ULL);
    ctx->releaseCount->fetch_add(1, std::memory_order_relaxed);
}

void testControlLoopManualDestroyDrainsUnpoppedWaitAndRunOwned() {
    std::atomic<int> runCount{0};
    std::atomic<int> releaseCount{0};

    {
        QuantapControl* ctrl =
            quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        QUANTAP_NATIVE_EXPECT(ctrl != nullptr);
        auto runCtx = std::make_unique<TrackedCommandCtx>(TrackedCommandCtx{&runCount, &releaseCount});
        auto waitCtx = std::make_unique<TrackedCommandCtx>(TrackedCommandCtx{&runCount, &releaseCount});
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_control_post_run_detached_owned(
                ctrl, &runTrackedCommand, &releaseTrackedCommand, runCtx.release()),
            1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_control_post_wait(
                ctrl, &runTrackedCommand, &releaseTrackedCommand, waitCtx.release(),
                /*period_ns=*/10'000'000ULL, /*timeout_ns=*/1'000'000'000ULL, /*token=*/77),
            1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_control_pump(ctrl, UINT32_MAX), 2U);
        QUANTAP_NATIVE_EXPECT_EQ(runCount.load(), 2);
        QUANTAP_NATIVE_EXPECT_EQ(releaseCount.load(), 2);
        quantap_control_destroy(ctrl);
    }

    runCount.store(0);
    releaseCount.store(0);
    {
        QuantapControl* ctrl =
            quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
        QUANTAP_NATIVE_EXPECT(ctrl != nullptr);
        for (uint64_t i = 1; i <= 4; ++i) {
            auto runCtx = std::make_unique<TrackedCommandCtx>(TrackedCommandCtx{&runCount, &releaseCount});
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_control_post_run_detached_owned(
                    ctrl, &runTrackedCommand, &releaseTrackedCommand, runCtx.release()),
                1);
            auto waitCtx = std::make_unique<TrackedCommandCtx>(TrackedCommandCtx{&runCount, &releaseCount});
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_control_post_wait(
                    ctrl, &runTrackedCommand, &releaseTrackedCommand, waitCtx.release(),
                    /*period_ns=*/0, /*timeout_ns=*/1'000'000'000ULL, /*token=*/i),
                1);
        }
        quantap_control_destroy(ctrl);
    }
    QUANTAP_NATIVE_EXPECT_EQ(runCount.load(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(releaseCount.load(), 8);
}

void closeFdHelper(int fd) {
    if (fd >= 0) {
        (void)::close(fd);
    }
}

struct ReadProbeCtx {
    int fd = -1;
    std::atomic<int> totalBytes{0};
    dispatch_semaphore_t doneSem = nullptr;

    static void onReadable(void* raw) {
        auto* self = static_cast<ReadProbeCtx*>(raw);
        uint8_t buf[64]{};
        for (;;) {
            const ssize_t n = ::recv(self->fd, buf, sizeof(buf), 0);
            if (n <= 0) break;
            const int total =
                self->totalBytes.fetch_add(static_cast<int>(n), std::memory_order_acq_rel) +
                static_cast<int>(n);
            if (total >= 32) {
                dispatch_semaphore_signal(self->doneSem);
            }
        }
    }
};

void testSerialReadSourceSocketpairDeliveryAndCancelClosesFd() {
    int pair[2] = {-1, -1};
    QUANTAP_NATIVE_EXPECT_EQ(::socketpair(AF_UNIX, SOCK_STREAM, 0, pair), 0);
    const int flags = ::fcntl(pair[1], F_GETFL, 0);
    QUANTAP_NATIVE_EXPECT(::fcntl(pair[1], F_SETFL, flags | O_NONBLOCK) == 0);

    dispatch_queue_t queue = dispatch_queue_create("com.quantap.test.readsource", DISPATCH_QUEUE_SERIAL);
    quantap::support::tagSerialQueue(queue);

    ReadProbeCtx ctx{};
    ctx.fd = pair[1];
    ctx.doneSem = dispatch_semaphore_create(0);

    quantap::support::SerialReadSource source;
    QUANTAP_NATIVE_EXPECT(!source.start(queue, -1, &ReadProbeCtx::onReadable, &ctx, &closeFdHelper));
    QUANTAP_NATIVE_EXPECT(
        source.start(queue, pair[1], &ReadProbeCtx::onReadable, &ctx, &closeFdHelper));
    QUANTAP_NATIVE_EXPECT(source.isActive());

    uint8_t payload[32]{};
    std::memset(payload, 0x5A, sizeof(payload));
    QUANTAP_NATIVE_EXPECT_EQ(::send(pair[0], payload, sizeof(payload), 0), 32);

    const long waitRc = dispatch_semaphore_wait(
        ctx.doneSem, dispatch_time(DISPATCH_TIME_NOW, 2LL * NSEC_PER_SEC));
    QUANTAP_NATIVE_EXPECT_EQ(waitRc, 0L);
    QUANTAP_NATIVE_EXPECT_EQ(ctx.totalBytes.load(std::memory_order_acquire), 32);

    source.stop();
    source.stop();
    quantap::support::drainSerialQueue(queue);

    errno = 0;
    QUANTAP_NATIVE_EXPECT_EQ(::fcntl(pair[1], F_GETFD), -1);
    QUANTAP_NATIVE_EXPECT_EQ(errno, EBADF);

    int fallbackPair[2] = {-1, -1};
    QUANTAP_NATIVE_EXPECT_EQ(::socketpair(AF_UNIX, SOCK_DGRAM, 0, fallbackPair), 0);
    QUANTAP_NATIVE_EXPECT(
        !source.start(nullptr, fallbackPair[1], &ReadProbeCtx::onReadable, &ctx, &closeFdHelper));
    errno = 0;
    QUANTAP_NATIVE_EXPECT_EQ(::fcntl(fallbackPair[1], F_GETFD), -1);
    QUANTAP_NATIVE_EXPECT_EQ(errno, EBADF);
    ::close(fallbackPair[0]);

    ::close(pair[0]);
    quantap::support::detail::releaseDispatchObject(ctx.doneSem);
    quantap::support::detail::releaseDispatchObject(queue);
}

struct AfterProbeCtx {
    std::atomic<int>* runCount = nullptr;
    std::atomic<int>* dtorCount = nullptr;
    dispatch_semaphore_t sem = nullptr;

    AfterProbeCtx(
        std::atomic<int>* runCountIn, std::atomic<int>* dtorCountIn, dispatch_semaphore_t semIn)
        : runCount(runCountIn), dtorCount(dtorCountIn), sem(semIn) {}

    ~AfterProbeCtx() { dtorCount->fetch_add(1, std::memory_order_relaxed); }

    static void run(AfterProbeCtx* self) {
        self->runCount->fetch_add(1, std::memory_order_relaxed);
        dispatch_semaphore_signal(self->sem);
    }
};

void testDispatchAfterOwnedAndReadSourceChurn() {
    dispatch_queue_t queue = dispatch_queue_create("com.quantap.test.afterowned", DISPATCH_QUEUE_SERIAL);
    quantap::support::tagSerialQueue(queue);
    std::atomic<int> runCount{0};
    std::atomic<int> dtorCount{0};
    dispatch_semaphore_t sem = dispatch_semaphore_create(0);

    quantap::support::dispatchAfterOwned<AfterProbeCtx, &AfterProbeCtx::run>(
        dispatch_time(DISPATCH_TIME_NOW, 1'000'000),
        queue,
        std::make_unique<AfterProbeCtx>(&runCount, &dtorCount, sem));

    quantap::support::dispatchAfterOwned<AfterProbeCtx, &AfterProbeCtx::run>(
        dispatch_time(DISPATCH_TIME_NOW, 1'000'000),
        nullptr,
        std::make_unique<AfterProbeCtx>(&runCount, &dtorCount, sem));
    QUANTAP_NATIVE_EXPECT_EQ(dtorCount.load(std::memory_order_relaxed), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        dispatch_semaphore_wait(sem, dispatch_time(DISPATCH_TIME_NOW, 2LL * NSEC_PER_SEC)), 0L);
    quantap::support::drainSerialQueue(queue);
    QUANTAP_NATIVE_EXPECT_EQ(runCount.load(std::memory_order_relaxed), 1);
    QUANTAP_NATIVE_EXPECT_EQ(dtorCount.load(std::memory_order_relaxed), 2);

    for (int i = 0; i < 16; ++i) {
        int pair[2] = {-1, -1};
        QUANTAP_NATIVE_EXPECT_EQ(::socketpair(AF_UNIX, SOCK_DGRAM, 0, pair), 0);
        ReadProbeCtx probe{};
        probe.fd = pair[1];
        probe.doneSem = sem;
        quantap::support::SerialReadSource src;
        QUANTAP_NATIVE_EXPECT(
            src.start(queue, pair[1], &ReadProbeCtx::onReadable, &probe, &closeFdHelper));
        src.stop();
        ::close(pair[0]);
    }
    quantap::support::drainSerialQueue(queue);

    quantap::support::detail::releaseDispatchObject(sem);
    quantap::support::detail::releaseDispatchObject(queue);
}

void noopUSBWatchCallback(void* raw) {
    auto* count = static_cast<std::atomic<int>*>(raw);
    count->fetch_add(1, std::memory_order_relaxed);
}

void testSSDPAndUSBChainWatchChurnLifetime() {
    for (int i = 0; i < 6; ++i) {
        QuantapSSDPAdvertiser* adv = quantap_ssdp_advertiser_create();
        QUANTAP_NATIVE_EXPECT(adv != nullptr);
        quantap_ssdp_advertiser_stop(adv);
        quantap_ssdp_advertiser_destroy(adv);

        QuantapSSDPBrowser* browser = quantap_ssdp_browser_create();
        QUANTAP_NATIVE_EXPECT(browser != nullptr);
        quantap_ssdp_browser_destroy(browser);
    }

    std::atomic<int> fires{0};
    (void)quantap_usb_chain_watch_start(&noopUSBWatchCallback, &fires);
    quantap_usb_chain_watch_test_fire();
    quantap_usb_chain_watch_stop();
    quantap_usb_chain_watch_test_fire();
    QUANTAP_NATIVE_EXPECT_EQ(fires.load(std::memory_order_relaxed), 1);
}

} // namespace

QUANTAP_NATIVE_TEST(ReadSourceAndControlDrainLifetimeTests) {
    testControlLoopManualDestroyDrainsUnpoppedWaitAndRunOwned();
    testSerialReadSourceSocketpairDeliveryAndCancelClosesFd();
    testDispatchAfterOwnedAndReadSourceChurn();
    testSSDPAndUSBChainWatchChurnLifetime();
    return 0;
}
