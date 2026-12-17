#include "NativeTestAssert.hpp"
#include "RendererCapabilitiesDoor.h"
#include "USBPhysicalFormatDoor.h"

#include <CoreAudio/AudioHardware.h>
#include <cmath>
#include <cstring>
#include <limits>

namespace {

QuantapPhysicalASBD makeASBD(int bits, double rate, int isFloat) {
    QuantapPhysicalASBD asbd;
    std::memset(&asbd, 0, sizeof(asbd));
    asbd.sampleRate = rate;
    asbd.formatID = quantapAudioFormatLinearPCM;
    asbd.formatFlags = isFloat ? quantapAudioFormatFlagIsFloat : (1u << 2) | (1u << 3);
    asbd.bitsPerChannel = static_cast<uint32_t>(bits);
    asbd.channelsPerFrame = 2;
    asbd.bytesPerFrame = bits >= 32 ? 8 : (bits >= 24 ? 6 : 4);
    asbd.bytesPerPacket = asbd.bytesPerFrame;
    asbd.framesPerPacket = 1;
    return asbd;
}

QuantapRangedPhysicalFormat makeRanged(int bits, double rate, double lo, double hi) {
    QuantapRangedPhysicalFormat desc;
    desc.format = makeASBD(bits, rate, 0);
    desc.rateMin = lo;
    desc.rateMax = hi;
    return desc;
}

void testWidthsAndScore() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_width(16), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_width(24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_width(32), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_width(33), 32);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_format_score(32, 0, 32), 40);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_format_score(24, 0, 24), 40);
    QUANTAP_NATIVE_EXPECT(
        quantap_usb_physical_format_score(32, 0, 32) > quantap_usb_physical_format_score(24, 0, 32));
    QUANTAP_NATIVE_EXPECT(
        quantap_usb_physical_format_score(24, 0, 24) > quantap_usb_physical_format_score(32, 0, 24));
    QUANTAP_NATIVE_EXPECT(
        quantap_usb_physical_format_score(32, 0, 24) > quantap_usb_physical_format_score(32, 1, 24));
    QUANTAP_NATIVE_EXPECT(
        quantap_usb_physical_format_score(24, 0, 16) > quantap_usb_physical_format_score(32, 1, 16));
}

void testChooseWire32BeatsLive24() {
    QuantapRangedPhysicalFormat pool[2];
    pool[0] = makeRanged(24, 96000.0, 96000.0, 96000.0);
    pool[1] = makeRanged(32, 0.0, kPCMRate44100, kPCMRate192000);
    QuantapPhysicalASBD out;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_choose_physical_format(pool, 2, 96000.0, 32, &out), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 32);
    QUANTAP_NATIVE_EXPECT_NEAR(out.sampleRate, 96000.0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_choose_physical_format(pool, 2, 96000.0, 24, &out), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 24);
    QUANTAP_NATIVE_EXPECT_NEAR(out.sampleRate, 96000.0);
}

void testChooseWire24BeatsExact32() {
    QuantapRangedPhysicalFormat pool[2];
    pool[0] = makeRanged(32, kPCMRate44100, kPCMRate44100, kPCMRate44100);
    pool[1] = makeRanged(24, 0.0, kPCMRate44100, kPCMRate192000);
    QuantapPhysicalASBD out;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_choose_physical_format(pool, 2, kPCMRate44100, 24, &out), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_choose_physical_format(pool, 2, kPCMRate44100, 32, &out), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 32);
}

void testResolvedNominalAndMatches() {
    const double usb[] = {kPCMRate44100, kPCMRate48000, kPCMRate96000, kPCMRate192000, kPCMRate384000};
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_usb_resolved_nominal_rate(kPCMRate44100, usb, 5), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_usb_resolved_nominal_rate(705600.0, usb, 5), 384000.0);
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_usb_resolved_nominal_rate(96000.0, usb, 5), 96000.0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_nominal_clock_matches(1, 96000.0, 96000.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_nominal_clock_matches(1, kPCMRate96000, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_nominal_clock_matches(0, 96000.0, 96000.0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal_after_device_rate_wait(
            1, kPCMRate48000, kPCMRate96000, 1, kPCMRate96000),
        0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal_after_device_rate_wait(1, kPCMRate48000, kPCMRate96000, 0, 0.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal_after_device_rate_wait(1, 96000.0, 96000.0, 1, 96000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal_after_device_rate_wait(1, 96000.0, 96000.0, 0, 0.0), 0);
    // A below-floor physical rate is not a settled clock, so the nominal gate still applies.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal_after_device_rate_wait(
            1, kPCMRate48000, kPCMRate96000, 1, 1000.0),
        1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal_after_device_rate_wait(
            1, 96000.0, 96000.0, 1, std::numeric_limits<double>::quiet_NaN()),
        0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_defers_nominal_set_after_physical_write(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_defers_nominal_set_after_physical_write(0), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(1, 96000.0, 96000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(1, 96000.0, 96000.4), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(1, kPCMRate48000, kPCMRate96000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(0, 0.0, 96000.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal(1, std::numeric_limits<double>::quiet_NaN(), 96000.0), 1);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal_in_same_call_as_physical_write(1, 1, kPCMRate48000, kPCMRate96000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal_in_same_call_as_physical_write(0, 1, kPCMRate48000, kPCMRate96000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal_in_same_call_as_physical_write(0, 1, 96000.0, 96000.0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_may_set_nominal_in_same_call_as_physical_write(0, 0, 0.0, 96000.0), 1);

    QuantapPhysicalASBD a = makeASBD(24, 96000.0, 0);
    QuantapPhysicalASBD b = makeASBD(24, 96000.0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&a, &b), 1);
    b.sampleRate = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&a, &b), 0);
    b = makeASBD(32, 96000.0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&a, &b), 0);
    QuantapPhysicalASBD f32 = makeASBD(32, 96000.0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&a, &f32), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_bit_depth(&a), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_bit_depth(&f32), 0);
}

void testPhysicalBitDepthAndDeviceWidth() {
    const int adv24_32[] = {24, 32};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(16, 24, 0, nullptr, 0, 0, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(16, 24, 1, nullptr, 0, 0, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(24, 24, 1, nullptr, 0, 0, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(24, 16, 1, nullptr, 0, 0, 0), 16);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(24, 32, 0, nullptr, 0, 0, 0), 32);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(16, 32, 0, nullptr, 0, 0, 0), 32);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(24, 32, 1, nullptr, 0, 0, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(16, 32, 1, nullptr, 0, 0, 0), 32);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(24, 32, 1, adv24_32, 2, 0, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(16, 32, 1, adv24_32, 2, 0, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_bit_depth(24, 32, 0, adv24_32, 2, 0, 0), 32);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_device_width(16, adv24_32, 2), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_device_width(24, adv24_32, 2), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_device_width(32, adv24_32, 2), 32);

    QuantapPhysicalASBD dump = makeASBD(32, kPCMRate44100, 1);
    QuantapPhysicalASBD next;
    quantap_usb_rate_only_physical_format(&dump, kPCMRate48000, &next);
    QUANTAP_NATIVE_EXPECT_NEAR(next.sampleRate, kPCMRate48000);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(next.formatFlags), static_cast<int>(dump.formatFlags));
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(next.bitsPerChannel), 32);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&dump, &next), 0);
    QuantapPhysicalASBD same;
    quantap_usb_rate_only_physical_format(&dump, kPCMRate44100, &same);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&dump, &same), 1);
}

void testPhysicalIntegerBitDepthsUsesCovers() {
    QuantapRangedPhysicalFormat pool[4];
    pool[0] = makeRanged(24, 96000.0, 96000.0, 96000.0);
    pool[1] = makeRanged(32, 0.0, kPCMRate44100, kPCMRate192000);
    pool[2] = makeRanged(16, kPCMRate44100, kPCMRate44100, kPCMRate44100);
    pool[3].format = makeASBD(32, kPCMRate48000, 1); // mixable float — ignored
    pool[3].rateMin = kPCMRate48000;
    pool[3].rateMax = kPCMRate48000;

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_covers_rate(&pool[0], 96000.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_covers_rate(&pool[1], 96000.0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_covers_rate(&pool[2], 96000.0), 0);

    int out[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_integer_bit_depths(pool, 4, 96000.0, out, 8), 2);
    QUANTAP_NATIVE_EXPECT_EQ(out[0], 24);
    QUANTAP_NATIVE_EXPECT_EQ(out[1], 32);

    // No at-rate integer → fallback any-rate (16/24/32; float dropped).
    int fallback[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_integer_bit_depths(pool, 4, 352800.0, fallback, 8), 3);
    QUANTAP_NATIVE_EXPECT_EQ(fallback[0], 16);
    QUANTAP_NATIVE_EXPECT_EQ(fallback[1], 24);
    QUANTAP_NATIVE_EXPECT_EQ(fallback[2], 32);

    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_integer_bit_depths(nullptr, 0, 96000.0, out, 8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_physical_integer_bit_depths(pool, 4, 96000.0, nullptr, 8), 0);
}

} // namespace

void testHALTxRejectsBadArgs() {
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_set_nominal_sample_rate(0, kPCMRate44100),
        static_cast<int32_t>(kAudioHardwareBadObjectError));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_get_stream_physical_format(0, nullptr),
        static_cast<int32_t>(kAudioHardwareIllegalOperationError));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_get_stream_virtual_format(0, nullptr),
        static_cast<int32_t>(kAudioHardwareIllegalOperationError));
    QuantapPhysicalASBD asbd{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_get_stream_virtual_format(0, &asbd),
        static_cast<int32_t>(kAudioHardwareBadObjectError));
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_set_stream_physical_format(0, nullptr),
        static_cast<int32_t>(kAudioHardwareIllegalOperationError));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_hog_get(0, nullptr), static_cast<int32_t>(kAudioHardwareIllegalOperationError));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_hog_set(0, -1), static_cast<int32_t>(kAudioHardwareBadObjectError));
}

/// A read-back that kept another alignment, width or float format does not match the Set.
void testReadBackMatchesAndFacts() {
    const QuantapPhysicalASBD want = makeASBD(24, kPCMRate96000, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &want), 1);
    QuantapPhysicalASBD got = want;
    got.bytesPerFrame = 8;
    got.formatFlags |= quantapAudioFormatFlagIsAlignedHigh;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &got), 0);
    QuantapPhysicalFacts facts{};
    quantap_usb_physical_facts(&got, &facts);
    QUANTAP_NATIVE_EXPECT_EQ(facts.hop, quantap_hop_usb_word(24, 4));
    QUANTAP_NATIVE_EXPECT_EQ(facts.containerBytes, 4);
    QUANTAP_NATIVE_EXPECT_EQ(facts.alignedHigh, 1);
    got = want;
    got.formatFlags ^= quantapAudioFormatFlagIsAlignedHigh;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &got), 0);
    const QuantapPhysicalASBD flt = makeASBD(32, kPCMRate96000, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &flt), 0);
    quantap_usb_physical_facts(&flt, &facts);
    QUANTAP_NATIVE_EXPECT_EQ(facts.hop, quantapHopWidthFloat32);
    QUANTAP_NATIVE_EXPECT_EQ(facts.isFloat, 1);
    const QuantapPhysicalASBD empty{};
    quantap_usb_physical_facts(&empty, &facts);
    QUANTAP_NATIVE_EXPECT_EQ(facts.hop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.bits, 0);
}

void testChoosePrefersSignedLittleEndianStereo() {
    QuantapRangedPhysicalFormat pool[4];
    pool[0] = makeRanged(24, kPCMRate48000, kPCMRate48000, kPCMRate48000);
    pool[0].format.formatFlags |= kAudioFormatFlagIsBigEndian;
    pool[1] = makeRanged(24, kPCMRate48000, kPCMRate48000, kPCMRate48000);
    pool[1].format.formatFlags &= ~static_cast<uint32_t>(kAudioFormatFlagIsSignedInteger);
    pool[2] = makeRanged(24, kPCMRate48000, kPCMRate48000, kPCMRate48000);
    pool[2].format.channelsPerFrame = 1;
    pool[3] = makeRanged(24, kPCMRate48000, kPCMRate48000, kPCMRate48000);

    QuantapPhysicalASBD out{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_usb_choose_physical_format(pool, 4, kPCMRate48000, 24, &out), 1);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.channelsPerFrame), 2);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.formatFlags & kAudioFormatFlagIsBigEndian), 0);
    QUANTAP_NATIVE_EXPECT((out.formatFlags & kAudioFormatFlagIsSignedInteger) != 0);
}

/// Cases the removed Swift skip-cache wrapper tests pinned, now on the C++ decide directly.

int runUSBPhysicalFormatClockPolicyTests();

QUANTAP_NATIVE_BELT(USBPhysicalFormatDoorPolicyTests) {
    const int before = quantap::native_test::failureCount();
    testWidthsAndScore();
    testChooseWire32BeatsLive24();
    testChooseWire24BeatsExact32();
    testResolvedNominalAndMatches();
    testPhysicalBitDepthAndDeviceWidth();
    testPhysicalIntegerBitDepthsUsesCovers();
    testReadBackMatchesAndFacts();
    testChoosePrefersSignedLittleEndianStereo();
    if (runUSBPhysicalFormatClockPolicyTests() != 0) return 1;
    return quantap::native_test::failureCount() - before;
}
