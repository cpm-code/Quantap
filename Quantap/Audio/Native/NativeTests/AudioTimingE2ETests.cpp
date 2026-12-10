#include "AudioTimingAcc.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "QuantapNow.h"

#include <cmath>
#include <cstring>
#include <vector>

namespace {

struct E2EFixture {
    E2EFixture() {
        quantap_now_test_enable(1);
        quantap_now_test_set(0);
        quantap_timing_reset_composer();
    }
    ~E2EFixture() {
        quantap_timing_reset_composer();
        quantap_now_test_enable(0);
    }
};

constexpr uint64_t kTap0 = 5000000000ull;

uint64_t framesNs(int64_t frames, double hz) { return static_cast<uint64_t>(std::llround((double)frames * 1e9 / hz)); }

// Simulates TAP -> DSP -> DAC chain; returns the frame DSP saw the stamp at.
int64_t runChain(double tapHz, double dacHz, int lead, uint64_t pathNs) {
    const int block = 512;
    const int bpfOut = 8;
    const double ratio = dacHz / tapHz;
    const int outFrames = (int)std::llround((double)block * ratio);
    LockFreePCMRingBuffer ingress((size_t)block * 8u * 4u);
    LockFreePCMRingBuffer egress((size_t)outFrames * (size_t)bpfOut * 4u);
    std::vector<uint8_t> zeros((size_t)outFrames * (size_t)bpfOut, 0);
    std::vector<uint8_t> dst((size_t)outFrames * (size_t)bpfOut, 0);
    if (lead > 0) ingress.write(zeros.data(), (size_t)lead * 8u);
    const uint64_t w0 = ingress.totalWritten();
    ingress.write(zeros.data(), (size_t)(block - lead) * 8u);
    quantap_timing_e2e_offer(&ingress, w0, kTap0 + framesNs(lead, tapHz));
    const size_t got = ingress.read(dst.data(), (size_t)block * 8u);
    uint64_t origin = 0;
    const int64_t frame = quantap_timing_e2e_take(&ingress, got, 8, &origin);
    const uint64_t e0 = egress.totalWritten();
    const int wrote = (int)egress.write(zeros.data(), (size_t)outFrames * (size_t)bpfOut);
    quantap_timing_e2e_forward(&egress, e0, wrote, frame, ratio, bpfOut, origin);
    for (int c = 0; c * 256 < outFrames; ++c) {
        const size_t n = egress.read(dst.data(), (size_t)256 * (size_t)bpfOut);
        quantap_timing_e2e_dac_read(&egress, n, bpfOut, dacHz, kTap0 + pathNs + framesNs((int64_t)c * 256, dacHz));
    }
    return frame;
}

QuantapTimingTable closeAndCopy(uint64_t at) {
    quantap_timing_e2e_note(at, 1);
    quantap_now_test_set(at);
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    return t;
}

void testMathKnownPoints() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(1000000000ull, 1020000000ull, 480, kPCMRate48000), 30000000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(1000000000ull, 1020000000ull, 960, 96000.0), 30000000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(1000000000ull, 1020000000ull, 7680, 768000.0), 30000000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(0, 1020000000ull, 0, kPCMRate48000), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(1000000000ull, 0, 0, kPCMRate48000), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(1000000000ull, 900000000ull, 0, kPCMRate48000), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(1000000000ull, 1020000000ull, 0, 0.0), -1);
}

void testChainAt(double tapHz, double dacHz, int lead) {
    E2EFixture f;
    const uint64_t path = 42000000ull;
    const int64_t frame = runChain(tapHz, dacHz, lead, path);
    QUANTAP_NATIVE_EXPECT_EQ(frame, (int64_t)lead);
    const QuantapTimingTable t = closeAndCopy(quantap_timing_window_ns());
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 1);
    // Frame 0 leaves 42 ms after capture; only 1 DAC frame of rounding remains.
    const double oneDACFrameMs = 1000.0 / dacHz;
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMs, 42.0, oneDACFrameMs + 1e-6);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMinMs, t.e2eMs, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMaxMs, t.e2eMs, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eSessMaxMs, t.e2eMs, 1e-9);
}

void testWindowAndSessionMax() {
    E2EFixture f;
    const uint64_t win = quantap_timing_window_ns();
    quantap_timing_e2e_note(0, 10000000);
    quantap_timing_e2e_note(1000, 30000000);
    quantap_timing_e2e_note(2000, 20000000);
    quantap_timing_e2e_note(win, 5000000);
    quantap_now_test_set(win);
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMs, 20.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMinMs, 10.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMaxMs, 30.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eSessMaxMs, 30.0, 1e-9);
    quantap_timing_e2e_note(win + 1000, 8000000);
    t = closeAndCopy(2 * win);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMs, 8.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMinMs, 5.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMaxMs, 8.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eSessMaxMs, 30.0, 1e-9);
    bool line = false;
    for (int i = 0; i < t.lineCount; ++i) {
        if (std::strstr(t.lines[i], "End-to-end 8.0 ms (5.0-8.0)") != nullptr) line = true;
    }
    QUANTAP_NATIVE_EXPECT(line);
    char log[416];
    quantap_timing_format_log(&t, log, (int)sizeof(log));
    QUANTAP_NATIVE_EXPECT(std::strstr(log, "|e2e=8.0(5.0-8.0)/30.0") != nullptr);
}

void testAbsentWhenUnmeasuredOrStale() {
    E2EFixture f;
    QuantapTimingTable t{};
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 0);
    for (int i = 0; i < t.lineCount; ++i) QUANTAP_NATIVE_EXPECT(std::strstr(t.lines[i], "End-to-end") == nullptr);
    char log[416];
    quantap_timing_format_log(&t, log, (int)sizeof(log));
    QUANTAP_NATIVE_EXPECT(std::strstr(log, "e2e=") == nullptr);
    quantap_timing_e2e_note(0, 10000000);
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 0);
    const uint64_t win = quantap_timing_window_ns();
    t = closeAndCopy(win);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 1);
    quantap_now_test_set(win + 5000000000ull);
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 0);
    LockFreePCMRingBuffer ring(4096);
    uint8_t bytes[64] = {};
    ring.write(bytes, sizeof(bytes));
    ring.offerOrigin(0, kTap0);
    const size_t got = ring.read(bytes, sizeof(bytes));
    quantap_timing_e2e_dac_read(&ring, got, 8, kPCMRate48000, 0);
    uint64_t pos = 0;
    uint64_t ns = 0;
    QUANTAP_NATIVE_EXPECT(!ring.takeOrigin(0, 1000, &pos, &ns));
}

void testResetOnUnbind() {
    E2EFixture f;
    QuantapTimingAcc acc;
    acc.reset();
    quantap_timing_bind(kTThDAC, &acc);
    const uint64_t win = quantap_timing_window_ns();
    quantap_timing_e2e_note(0, 30000000);
    QuantapTimingTable t = closeAndCopy(win);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 1);
    quantap_timing_unbind(kTThDAC, &acc);
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 0);
    quantap_timing_e2e_note(win, 10000000);
    t = closeAndCopy(2 * win);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eSessMaxMs, 10.0, 1e-9);
    QuantapTimingAcc other;
    quantap_timing_unbind(kTThDAC, &other);
    quantap_timing_copy_table(&t);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 1);
}

void testFixedRowsAdded() {
    E2EFixture f;
    quantap_timing_set_device_latency(480, 0, kPCMRate48000);
    quantap_timing_e2e_note(0, 20000000);
    const QuantapTimingTable t = closeAndCopy(quantap_timing_window_ns());
    QUANTAP_NATIVE_EXPECT_EQ(t.rows[kTStDevice].present, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMs, 30.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eSessMaxMs, 30.0, 1e-9);
}

// Output timestamp already includes safety offset; e2e adds only device + stream.
void testSafetyOffsetNotCountedTwice() {
    E2EFixture f;
    quantap_timing_set_device_latency(480, 144, kPCMRate48000);
    quantap_timing_e2e_note(0, 20000000);
    const QuantapTimingTable t = closeAndCopy(quantap_timing_window_ns());
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.rows[kTStDevice].latMs, 10.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eMs, 27.0, 1e-9);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(t.e2eSessMaxMs, 27.0, 1e-9);
    quantap_timing_set_device_latency(-1, 144, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(quantap_timing_device_safety_ms(kPCMRate48000), 0.0, 1e-12);
}

void testImplausibleHidden() {
    E2EFixture f;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_timing_e2e_ns(1000000000ull, 3500000000ull, 0, kPCMRate48000), -1);
    quantap_timing_e2e_note(0, 20000000);
    QuantapTimingTable t = closeAndCopy(quantap_timing_window_ns());
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 1);
    quantap_timing_set_device_latency(kPCMRate48000 * 3, 0, kPCMRate48000);
    quantap_timing_e2e_note(quantap_timing_window_ns() + 1, 20000000);
    t = closeAndCopy(2 * quantap_timing_window_ns() + 1);
    QUANTAP_NATIVE_EXPECT_EQ(t.e2ePresent, 0);
}

void testLineSurvivesFullTable() {
    QuantapTimingTable t{};
    for (int s = 0; s < kTStCount; ++s) {
        t.rows[s].stage = s;
        t.rows[s].thread = quantap_timing_stage_thread(s);
        t.rows[s].present = 1;
    }
    for (int th = 0; th < kTThCount; ++th) t.threadPresent[th] = 1;
    t.tapHz = kPCMRate44100;
    t.dacHz = 88200.0;
    t.blockFrames = 512;
    t.dacFrames = 512;
    t.e2ePresent = 1;
    t.e2eMs = 42.0;
    t.e2eMinMs = 41.0;
    t.e2eMaxMs = 43.0;
    t.e2eSessMaxMs = 44.0;
    quantap_timing_format_table(&t);
    QUANTAP_NATIVE_EXPECT(t.lineCount >= 2);
    QUANTAP_NATIVE_EXPECT(std::strstr(t.lines[1], "End-to-end 42.0 ms (41.0-43.0)") != nullptr);
    QUANTAP_NATIVE_EXPECT(std::strstr(t.lines[1], "sess max 44.0 ms") != nullptr);
    t.warn = kTWnStale;
    quantap_timing_format_table(&t);
    for (int i = 0; i < t.lineCount; ++i) QUANTAP_NATIVE_EXPECT(std::strstr(t.lines[i], "End-to-end") == nullptr);
}

void testStampLifecycle() {
    LockFreePCMRingBuffer ring(4096);
    uint8_t bytes[256] = {};
    uint64_t pos = 0;
    uint64_t ns = 0;
    ring.write(bytes, sizeof(bytes));
    ring.offerOrigin(128, 7);
    QUANTAP_NATIVE_EXPECT(!ring.takeOrigin(0, 64, &pos, &ns));
    QUANTAP_NATIVE_EXPECT(ring.takeOrigin(64, 192, &pos, &ns));
    QUANTAP_NATIVE_EXPECT_EQ(pos, (uint64_t)128);
    QUANTAP_NATIVE_EXPECT_EQ(ns, (uint64_t)7);
    ring.offerOrigin(16, 1);
    ring.offerOrigin(32, 2);
    QUANTAP_NATIVE_EXPECT(ring.takeOrigin(0, 256, &pos, &ns));
    QUANTAP_NATIVE_EXPECT_EQ(pos, (uint64_t)16);
    ring.offerOrigin(16, 3);
    QUANTAP_NATIVE_EXPECT(!ring.takeOrigin(64, 128, &pos, &ns));
    ring.offerOrigin(200, 4);
    QUANTAP_NATIVE_EXPECT(ring.takeOrigin(128, 256, &pos, &ns));
    QUANTAP_NATIVE_EXPECT_EQ(ns, (uint64_t)4);
    ring.offerOrigin(250, 5);
    ring.wipe();
    QUANTAP_NATIVE_EXPECT(!ring.takeOrigin(0, 4096, &pos, &ns));
    ring.write(bytes, sizeof(bytes));
    ring.offerOrigin(ring.totalWritten() - 8, 6);
    (void)ring.discardNewest(64);
    QUANTAP_NATIVE_EXPECT(!ring.takeOrigin(0, 4096, &pos, &ns));
    ring.write(bytes, sizeof(bytes));
    const uint64_t before = ring.totalConsumed();
    (void)ring.read(bytes, 64);
    QUANTAP_NATIVE_EXPECT_EQ(ring.lastReadAt(), before);
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(AudioTimingE2ETests) {
    testMathKnownPoints();
    testChainAt(kPCMRate48000, kPCMRate48000, 100);
    testChainAt(kPCMRate44100, kPCMRate96000, 100);
    testChainAt(kPCMRate48000, kPCMRate768000, 100);
    testChainAt(768000.0, 768000.0, 300);
    testWindowAndSessionMax();
    testAbsentWhenUnmeasuredOrStale();
    testResetOnUnbind();
    testFixedRowsAdded();
    testSafetyOffsetNotCountedTwice();
    testImplausibleHidden();
    testLineSurvivesFullTable();
    testStampLifecycle();
}
