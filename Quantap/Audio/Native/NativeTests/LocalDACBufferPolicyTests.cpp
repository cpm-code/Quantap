#include "AudioDeadlinePolicy.h"
#include "AudioDeadlineShared.h"
#include "LocalDACProgram.h"
#include "MixPlaybackBridge.h"
#include "LocalDACProgramTest.h"
#include "NativeTestAssert.hpp"
#include "TapHALBridge.h"

namespace {

void resetScript() {
    quantap_local_dac_program_test_reset();
    quantap_local_dac_program_test_enable(1);
    quantap_local_dac_program_test_set_rates(kPCMRates, kPCMRateCount);
    quantap_local_dac_program_test_set_physical_accepts_set(1);
}

int setRate(double rate) {
    return quantap_local_dac_program_set_output_sample_rate(5, rate, 24, 0, 0, 0, 0);
}

uint32_t bufferFrames() {
    uint32_t frames = 0;
    quantap_local_dac_program_test_copy_buffer_frames(&frames);
    return frames;
}

void testBufferSetFailDoesNotRememberClock() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            resetScript();
            quantap_local_dac_program_test_set_nominal(1, held);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 1);
            QUANTAP_NATIVE_EXPECT_EQ(bufferFrames(), quantap_tap_hal_buffer_frames(held));
            quantap_local_dac_program_test_set_buffer_set_fails(1);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 0);

            resetScript();
            quantap_local_dac_program_test_set_nominal(1, held);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            quantap_local_dac_program_test_set_buffer_set_fails(1);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 0);
            QUANTAP_NATIVE_EXPECT_EQ(bufferFrames(), 0u);

            QuantapOutputClockSkipView skip{};
            quantap_local_dac_program_test_copy_skip(&skip);
            QUANTAP_NATIVE_EXPECT_EQ(skip.hasEntry, 0);

            quantap_local_dac_program_test_set_buffer_set_fails(0);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 1);
            QUANTAP_NATIVE_EXPECT_EQ(bufferFrames(), quantap_tap_hal_buffer_frames(want));
        }
    }
    quantap_local_dac_program_test_reset();
}

void testStreamCopyFailDoesNotRememberClock() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            resetScript();
            quantap_local_dac_program_test_set_nominal(1, held);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 1);
            quantap_local_dac_program_test_set_stream_copy_fails(1);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 0);
            QuantapOutputClockSkipView skip{};
            quantap_local_dac_program_test_copy_skip(&skip);
            QUANTAP_NATIVE_EXPECT_EQ(skip.hasEntry, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(skip.rate, held);
            quantap_local_dac_program_test_set_stream_copy_fails(0);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 1);
        }
    }
    quantap_local_dac_program_test_reset();
}

void testStreamFormatMissDoesNotRememberClock() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            resetScript();
            quantap_local_dac_program_test_set_stream_count(2);
            quantap_local_dac_program_test_set_nominal(1, held);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 1);
            quantap_local_dac_program_test_set_stream_format_miss(2);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 0);
            QuantapOutputClockSkipView skip{};
            quantap_local_dac_program_test_copy_skip(&skip);
            QUANTAP_NATIVE_EXPECT_EQ(skip.hasEntry, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(skip.rate, held);
            quantap_local_dac_program_test_set_stream_format_miss(0);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 1);
        }
    }
    quantap_local_dac_program_test_reset();
}

void testSecondStreamPhysicalFailDoesNotRememberClock() {
    for (double held : kPCMRates) {
        for (double want : kPCMRates) {
            if (quantap_hal_rate_matches(held, want) != 0) {
                continue;
            }
            resetScript();
            quantap_local_dac_program_test_set_stream_count(2);
            quantap_local_dac_program_test_set_nominal(1, held);
            quantap_local_dac_program_test_set_physical(1, held, 24);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 1);
            quantap_local_dac_program_test_set_physical_set_fail_stream(2);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 0);
            QuantapOutputClockSkipView skip{};
            quantap_local_dac_program_test_copy_skip(&skip);
            QUANTAP_NATIVE_EXPECT_EQ(skip.hasEntry, 1);
            QUANTAP_NATIVE_EXPECT_NEAR(skip.rate, held);
            quantap_local_dac_program_test_set_physical_set_fail_stream(0);
            QUANTAP_NATIVE_EXPECT_EQ(setRate(want), 1);
        }
    }
    quantap_local_dac_program_test_reset();
}

} // namespace

void testAlreadyAtRateNominalGetFailDoesNotRememberClock() {
    for (double held : kPCMRates) {
        resetScript();
        quantap_local_dac_program_test_set_nominal(1, held);
        quantap_local_dac_program_test_set_physical(1, held, 24);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 1);
        quantap_local_dac_program_test_set_nominal_get_fail_after(1);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 0);
        QuantapOutputClockSkipView skip{};
        quantap_local_dac_program_test_copy_skip(&skip);
        QUANTAP_NATIVE_EXPECT_EQ(skip.hasEntry, 1);
        QUANTAP_NATIVE_EXPECT_NEAR(skip.rate, held);
        QUANTAP_NATIVE_EXPECT_EQ(setRate(held), 1);
    }
    quantap_local_dac_program_test_reset();
}

QUANTAP_NATIVE_TEST_VOID(LocalDACBufferPolicyTests) {
    testBufferSetFailDoesNotRememberClock();
    testStreamCopyFailDoesNotRememberClock();
    testSecondStreamPhysicalFailDoesNotRememberClock();
    testStreamFormatMissDoesNotRememberClock();
    testAlreadyAtRateNominalGetFailDoesNotRememberClock();
}
