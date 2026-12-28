#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "MixPlaybackBridge.h"
#include "NativeTestAssert.hpp"
#include "RendererCapabilitiesBridge.h"
#include "USBPhysicalFormatBridge.h"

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
    for (double rate : kPCMRates) {
        QuantapRangedPhysicalFormat pool[2];
        pool[0] = makeRanged(24, rate, rate, rate);
        pool[1] = makeRanged(32, 0.0, kPCMRate44100, kPCMRate768000);
        QuantapPhysicalASBD out;
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_choose_physical_format(pool, 2, rate, 32, &out), 1);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 32);
        QUANTAP_NATIVE_EXPECT_NEAR(out.sampleRate, rate);

        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_choose_physical_format(pool, 2, rate, 24, &out), 1);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 24);
        QUANTAP_NATIVE_EXPECT_NEAR(out.sampleRate, rate);
    }
}

void testChooseWire24BeatsExact32() {
    for (double rate : kPCMRates) {
        QuantapRangedPhysicalFormat pool[2];
        pool[0] = makeRanged(32, rate, rate, rate);
        pool[1] = makeRanged(24, 0.0, kPCMRate44100, kPCMRate768000);
        QuantapPhysicalASBD out;
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_choose_physical_format(pool, 2, rate, 24, &out), 1);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 24);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_choose_physical_format(pool, 2, rate, 32, &out), 1);
        QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), 32);
    }
}

void testResolvedNominalAndMatches() {
    for (double rate : kPCMRates) {
        QUANTAP_NATIVE_EXPECT_NEAR(quantap_usb_resolved_nominal_rate(rate, kPCMRates, kPCMRateCount), rate);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_nominal_clock_matches(1, rate, rate), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_nominal_clock_matches(0, rate, rate), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(1, rate, rate), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(1, rate, rate + 0.4), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(0, 0.0, rate), 1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_may_set_nominal(1, std::numeric_limits<double>::quiet_NaN(), rate), 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal_after_device_rate_wait(1, rate, rate, 1, rate), 0);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal_after_device_rate_wait(1, rate, rate, 0, 0.0), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_may_set_nominal_after_device_rate_wait(
                1, rate, rate, 1, std::numeric_limits<double>::quiet_NaN()),
            0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_may_set_nominal_in_same_call_as_physical_write(0, 1, rate, rate), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_may_set_nominal_in_same_call_as_physical_write(0, 0, 0.0, rate), 1);
        for (double other : kPCMRates) {
            if (quantap_hal_rate_matches(rate, other) != 0) {
                continue;
            }
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_nominal_clock_matches(1, rate, other), 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_may_set_nominal(1, rate, other), 1);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_usb_may_set_nominal_after_device_rate_wait(1, rate, other, 1, other), 0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_usb_may_set_nominal_after_device_rate_wait(1, rate, other, 0, 0.0), 1);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_usb_may_set_nominal_after_device_rate_wait(1, rate, other, 1, 1000.0), 1);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_usb_may_set_nominal_in_same_call_as_physical_write(1, 1, rate, other), 0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_usb_may_set_nominal_in_same_call_as_physical_write(0, 1, rate, other), 1);
        }
    }
    QUANTAP_NATIVE_EXPECT_NEAR(
        quantap_usb_resolved_nominal_rate(705600.0, kPCMRates, 4), kPCMRate96000);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_defers_nominal_set_after_physical_write(1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_defers_nominal_set_after_physical_write(0), 0);

    const int depths[] = {16, 24, 32};
    for (double rate : kPCMRates) {
        const double other = quantap_hal_rate_matches(rate, kPCMRate44100) != 0 ? kPCMRate48000
                                                                                : kPCMRate44100;
        for (int bits : depths) {
            QuantapPhysicalASBD left = makeASBD(bits, rate, 0);
            QuantapPhysicalASBD same = makeASBD(bits, rate, 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&left, &same), 1);
            same.sampleRate = other;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&left, &same), 0);
            for (int otherBits : depths) {
                if (otherBits == bits) {
                    continue;
                }
                QuantapPhysicalASBD wider = makeASBD(otherBits, rate, 0);
                QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&left, &wider), 0);
            }
            QuantapPhysicalASBD flt = makeASBD(32, rate, 1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&left, &flt), 0);
        }
    }
    struct FloatRow {
        uint32_t channels;
        uint32_t bytes;
        int sameRate;
        int match;
    };
    const FloatRow floatRows[] = {
        {2, 8, 1, 1},
        {1, 8, 1, 0},
        {2, 4, 1, 0},
        {1, 4, 1, 0},
        {0, 8, 1, 1},
        {2, 0, 1, 1},
        {0, 0, 1, 1},
        {2, 8, 0, 0},
    };
    for (double rate : kPCMRates) {
        const QuantapPhysicalASBD want = makeASBD(32, rate, 1);
        const double other = quantap_hal_rate_matches(rate, kPCMRate44100) != 0 ? kPCMRate48000
                                                                                : kPCMRate44100;
        for (const FloatRow& row : floatRows) {
            QuantapPhysicalASBD got = want;
            got.channelsPerFrame = row.channels;
            got.bytesPerFrame = row.bytes;
            got.sampleRate = row.sameRate != 0 ? rate : other;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&want, &got), row.match);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&got, &want), row.match);
        }
    }

    for (double rate : kPCMRates) {
        for (int bits : depths) {
            QuantapPhysicalASBD integer = makeASBD(bits, rate, 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_bit_depth(&integer), bits);
        }
        QuantapPhysicalASBD flt = makeASBD(32, rate, 1);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_integer_pcm_bit_depth(&flt), 0);
    }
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

    for (double from : kPCMRates) {
        QuantapPhysicalASBD dump = makeASBD(32, from, 1);
        QuantapPhysicalASBD same;
        quantap_usb_rate_only_physical_format(&dump, from, &same);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&dump, &same), 1);
        for (double to : kPCMRates) {
            if (quantap_hal_rate_matches(from, to) != 0) {
                continue;
            }
            QuantapPhysicalASBD next;
            quantap_usb_rate_only_physical_format(&dump, to, &next);
            QUANTAP_NATIVE_EXPECT_NEAR(next.sampleRate, to);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(next.formatFlags), static_cast<int>(dump.formatFlags));
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(next.bitsPerChannel), 32);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_clock_matches(&dump, &next), 0);
        }
    }
}

void testPhysicalIntegerBitDepthsUsesCovers() {
    for (double rate : kPCMRates) {
        QuantapRangedPhysicalFormat pool[4];
        pool[0] = makeRanged(24, rate, rate, rate);
        pool[1] = makeRanged(32, 0.0, kPCMRate44100, kPCMRate192000);
        pool[2] = makeRanged(16, kPCMRate44100, kPCMRate44100, kPCMRate44100);
        pool[3].format = makeASBD(32, rate, 1); // mixable float — ignored
        pool[3].rateMin = rate;
        pool[3].rateMax = rate;

        QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_covers_rate(&pool[0], rate), 1);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_covers_rate(&pool[1], rate),
            rate <= kPCMRate192000 + 0.5 ? 1 : 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_covers_rate(&pool[2], rate),
            quantap_hal_rate_matches(rate, kPCMRate44100) != 0 ? 1 : 0);

        int out[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        const int n = quantap_usb_physical_integer_bit_depths(pool, 4, rate, out, 8);
        if (quantap_hal_rate_matches(rate, kPCMRate44100) != 0) {
            QUANTAP_NATIVE_EXPECT_EQ(n, 3);
            QUANTAP_NATIVE_EXPECT_EQ(out[0], 16);
            QUANTAP_NATIVE_EXPECT_EQ(out[1], 24);
            QUANTAP_NATIVE_EXPECT_EQ(out[2], 32);
        } else if (rate <= kPCMRate192000 + 0.5) {
            QUANTAP_NATIVE_EXPECT_EQ(n, 2);
            QUANTAP_NATIVE_EXPECT_EQ(out[0], 24);
            QUANTAP_NATIVE_EXPECT_EQ(out[1], 32);
        } else {
            QUANTAP_NATIVE_EXPECT_EQ(n, 1);
            QUANTAP_NATIVE_EXPECT_EQ(out[0], 24);
        }

        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_physical_integer_bit_depths(nullptr, 0, rate, out, 8), 0);
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_physical_integer_bit_depths(pool, 4, rate, nullptr, 8), 0);
    }

    for (double uncovered : kPCMRates) {
        QuantapRangedPhysicalFormat pool[4];
        pool[0] = makeRanged(24, kPCMRate96000, kPCMRate96000, kPCMRate96000);
        pool[1] = makeRanged(32, 0.0, kPCMRate44100, kPCMRate192000);
        pool[2] = makeRanged(16, kPCMRate44100, kPCMRate44100, kPCMRate44100);
        pool[3].format = makeASBD(32, kPCMRate48000, 1);
        pool[3].rateMin = kPCMRate48000;
        pool[3].rateMax = kPCMRate48000;
        if (quantap_usb_covers_rate(&pool[0], uncovered) != 0 ||
            quantap_usb_covers_rate(&pool[1], uncovered) != 0 ||
            quantap_usb_covers_rate(&pool[2], uncovered) != 0) {
            continue;
        }
        int fallback[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_physical_integer_bit_depths(pool, 4, uncovered, fallback, 8), 3);
        QUANTAP_NATIVE_EXPECT_EQ(fallback[0], 16);
        QUANTAP_NATIVE_EXPECT_EQ(fallback[1], 24);
        QUANTAP_NATIVE_EXPECT_EQ(fallback[2], 32);
    }
}

} // namespace

void testHALTxRejectsBadArgs() {
    for (double rate : kPCMRates) {
        QUANTAP_NATIVE_EXPECT_EQ(
            quantap_usb_set_nominal_sample_rate(0, rate),
            static_cast<int32_t>(kAudioHardwareBadObjectError));
    }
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
    const int depths[] = {16, 24, 32};
    for (double rate : kPCMRates) {
        for (int bits : depths) {
            const QuantapPhysicalASBD want = makeASBD(bits, rate, 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &want), 1);
            QuantapPhysicalASBD got = want;
            got.bytesPerFrame = bits >= 32 ? 4 : 8;
            got.formatFlags |= quantapAudioFormatFlagIsAlignedHigh;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &got), 0);
            QuantapPhysicalFacts facts{};
            quantap_usb_physical_facts(&got, &facts);
            QUANTAP_NATIVE_EXPECT_EQ(facts.alignedHigh, 1);
            got = want;
            got.formatFlags ^= quantapAudioFormatFlagIsAlignedHigh;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &got), 0);
            const QuantapPhysicalASBD flt = makeASBD(32, rate, 1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_physical_read_back_matches(&want, &flt), 0);
            quantap_usb_physical_facts(&flt, &facts);
            QUANTAP_NATIVE_EXPECT_EQ(facts.hop, quantapHopWidthFloat32);
            QUANTAP_NATIVE_EXPECT_EQ(facts.isFloat, 1);
        }
        QuantapPhysicalASBD packed24 = makeASBD(24, rate, 0);
        packed24.bytesPerFrame = 8;
        packed24.formatFlags |= quantapAudioFormatFlagIsAlignedHigh;
        QuantapPhysicalFacts facts{};
        quantap_usb_physical_facts(&packed24, &facts);
        QUANTAP_NATIVE_EXPECT_EQ(facts.hop, quantap_hop_usb_word(24, 4));
        QUANTAP_NATIVE_EXPECT_EQ(facts.containerBytes, 4);
    }
    QuantapPhysicalFacts facts{};
    const QuantapPhysicalASBD empty{};
    quantap_usb_physical_facts(&empty, &facts);
    QUANTAP_NATIVE_EXPECT_EQ(facts.hop, 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.bits, 0);
}

void testChoosePrefersSignedLittleEndianStereo() {
    QuantapPhysicalASBD out{};
    const int wantBits[] = {16, 24, 32};
    for (double rate : kPCMRates) {
        for (int bits : wantBits) {
            QuantapRangedPhysicalFormat pool[4];
            pool[0] = makeRanged(bits, rate, rate, rate);
            pool[0].format.formatFlags |= kAudioFormatFlagIsBigEndian;
            pool[1] = makeRanged(bits, rate, rate, rate);
            pool[1].format.formatFlags &= ~static_cast<uint32_t>(kAudioFormatFlagIsSignedInteger);
            pool[2] = makeRanged(bits, rate, rate, rate);
            pool[2].format.channelsPerFrame = 1;
            pool[3] = makeRanged(bits, rate, rate, rate);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_usb_choose_physical_format(pool, 4, rate, bits, &out), 1);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.channelsPerFrame), 2);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.formatFlags & kAudioFormatFlagIsBigEndian), 0);
            QUANTAP_NATIVE_EXPECT((out.formatFlags & kAudioFormatFlagIsSignedInteger) != 0);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(out.bitsPerChannel), bits);
        }
    }

    const uint32_t nonPCM[] = {0x61632D33u, 0x696C6263u, 0x6D730061u, 0x61616320u};
    for (uint32_t formatID : nonPCM) {
        for (double rate : kPCMRates) {
            for (int bits : wantBits) {
                QuantapRangedPhysicalFormat only = makeRanged(bits, rate, rate, rate);
                only.format.formatID = formatID;
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_usb_choose_physical_format(&only, 1, rate, bits, &out), 0);
                QuantapRangedPhysicalFormat mixed[2];
                mixed[0] = only;
                mixed[1] = makeRanged(bits, rate, rate, rate);
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_usb_choose_physical_format(mixed, 2, rate, bits, &out), 1);
                QUANTAP_NATIVE_EXPECT_EQ(out.formatID, static_cast<uint32_t>(quantapAudioFormatLinearPCM));
            }
        }
    }
    QuantapRangedPhysicalFormat emptyPool[4]{};
    for (double rate : kPCMRates) {
        for (int bits : wantBits) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_choose_physical_format(emptyPool, 0, rate, bits, &out), 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_choose_physical_format(nullptr, 1, rate, bits, &out), 0);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_usb_choose_physical_format(emptyPool, 4, rate, bits, nullptr), 0);
        }
    }
}

/// Cases the removed Swift skip-cache wrapper tests pinned, now on the C++ decide directly.

int runUSBPhysicalFormatClockPolicyTests();

QUANTAP_NATIVE_TEST(USBPhysicalFormatBridgePolicyTests) {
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
