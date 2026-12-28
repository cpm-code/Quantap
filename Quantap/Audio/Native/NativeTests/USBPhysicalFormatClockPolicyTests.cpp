#include "NativeTestAssert.hpp"
#include "USBPhysicalFormatBridge.h"
#include "AudioDeadlinePolicy.h"

#include <CoreAudio/AudioHardware.h>
#include <cmath>
#include <cstring>

namespace {

struct SkipWant {
    uint32_t device;
    double rate;
    int bits;
    int matchPipe;
    int hasWant;
    int wantBits;
};

int skipHit(const SkipWant& e, double target, int depth, const SkipWant& w, int hasNominal, double nominal, int hasBits, int bits) {
    return quantap_output_clock_skip_matches_cheap(
        1, e.device, e.rate, e.bits, e.matchPipe, e.hasWant, e.wantBits, target, depth,
        w.device, w.rate, w.bits, w.matchPipe, w.hasWant, w.wantBits, hasNominal, nominal, hasBits, bits);
}

void testOutputClockSkipCache() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_matches_cheap(
            1,
            10, kPCMRate48000, 24, 1, 0, 0,
            kPCMRate48000, 24,
            10, kPCMRate48000, 24, 1, 0, 0,
            1, kPCMRate48000,
            1, 24),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_matches_cheap(
            0,
            10, kPCMRate48000, 24, 1, 0, 0,
            kPCMRate48000, 24,
            10, kPCMRate48000, 24, 1, 0, 0,
            1, kPCMRate48000,
            1, 24),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_matches_cheap(
            1,
            10, kPCMRate48000, 24, 1, 0, 0,
            kPCMRate48000, 24,
            11, kPCMRate48000, 24, 1, 0, 0,
            1, kPCMRate48000,
            1, 24),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_matches_cheap(
            1,
            10, kPCMRate48000, 24, 1, 0, 0,
            kPCMRate48000, 24,
            10, kPCMRate48000, 24, 1, 0, 0,
            1, kPCMRate44100,
            1, 24),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_matches_cheap(
            1,
            10, kPCMRate48000, 24, 1, 0, 0,
            kPCMRate48000, 24,
            10, kPCMRate48000, 24, 1, 0, 0,
            1, kPCMRate48000,
            0, 0),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_matches_cheap(
            1,
            10, kPCMRate48000, 24, 1, 1, 32,
            kPCMRate48000, 32,
            10, kPCMRate48000, 24, 1, 1, 32,
            1, kPCMRate48000,
            1, 32),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_matches_cheap(
            1,
            10, kPCMRate48000, 24, 1, 1, 32,
            kPCMRate48000, 32,
            10, kPCMRate48000, 24, 1, 0, 0,
            1, kPCMRate48000,
            1, 32),
        0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_keep_after_device_change(0, 10, 10), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_keep_after_device_change(1, 10, 10), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_output_clock_skip_keep_after_device_change(1, 10, 20), 1);
}

void testOutputClockSkipCacheWantAndStaleGets() {
    const SkipWant want{3, kPCMRate44100, 24, 0, 0, 0};
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(want, kPCMRate44100, 24, want, 1, kPCMRate44100, 1, 24), 1);
    SkipWant hop = want;
    hop.rate = 96000.0;
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(want, kPCMRate44100, 24, hop, 1, kPCMRate44100, 1, 24), 0);
    SkipWant depth = want;
    depth.hasWant = 1;
    depth.wantBits = 32;
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(want, kPCMRate44100, 24, depth, 1, kPCMRate44100, 1, 24), 0);
    SkipWant pipe = want;
    pipe.matchPipe = 1;
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(want, kPCMRate44100, 24, pipe, 1, kPCMRate44100, 1, 24), 0);
    SkipWant bits = want;
    bits.bits = 16;
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(want, kPCMRate44100, 24, bits, 1, kPCMRate44100, 1, 24), 0);
    SkipWant device = want;
    device.device = 9;
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(want, kPCMRate44100, 24, device, 1, kPCMRate44100, 1, 24), 0);

    const SkipWant w48{5, kPCMRate48000, 24, 0, 1, 24};
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(w48, kPCMRate48000, 24, w48, 1, kPCMRate44100, 1, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(w48, kPCMRate48000, 24, w48, 0, 0.0, 1, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(w48, kPCMRate48000, 24, w48, 1, kPCMRate48000, 0, 0), 0);

    // DSP x L pipe rate resolves to the chip rate: the cheap path compares the resolved target.
    const SkipWant dsp{7, 176400.0, 24, 0, 1, 32};
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(dsp, 96000.0, 32, dsp, 1, 96000.0, 1, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(dsp, 96000.0, 32, dsp, 1, 96000.0, 1, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(skipHit(dsp, 96000.0, 32, dsp, 1, 96000.0, 1, 16), 0);
}

void testUSBPCMRates() {
    double out[16];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_pcm_rates(nullptr, 16), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_pcm_rates(out, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_pcm_rates(out, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], kPCMRate44100);
    const int32_t n = quantap_usb_pcm_rates(out, 16);
    QUANTAP_NATIVE_EXPECT_EQ(n, quantap_pcm_rate_count());
    for (int32_t i = 0; i < n; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out[i], quantap_pcm_rate_at(i));
    }
}

void testUSBRatesInRange() {
    double out[10];
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_rates_in_range(kPCMRate48000, kPCMRate48000, out, 10), 1);
    QUANTAP_NATIVE_EXPECT(out[0] == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_rates_in_range(0.0, 0.0, out, 10), 0);
    const int mid = quantap_usb_rates_in_range(44000.0, 100000.0, out, 10);
    QUANTAP_NATIVE_EXPECT_EQ(mid, 4); // 44.1 48 88.2 96
    QUANTAP_NATIVE_EXPECT(out[0] == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(out[3] == 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_rates_in_range(44000.0, 100000.0, nullptr, 0), 0);
}

} // namespace

int runUSBPhysicalFormatClockPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testOutputClockSkipCache();
    testOutputClockSkipCacheWantAndStaleGets();
    testUSBPCMRates();
    testUSBRatesInRange();
    return quantap::native_test::failureCount() - start;
}
