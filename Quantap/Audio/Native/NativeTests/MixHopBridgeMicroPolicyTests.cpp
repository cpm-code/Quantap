#include "GridHuntOrderPresetBridge.h"
#include "NativeTestAssert.hpp"
#include "TapGridBins.h"
#include <cmath>
#include <cstring>

namespace sub_GridHuntOrderPresetBridgePolicyTests {
namespace {

void testPresetTitlesHelpAndRates() {
    char buf[96];
    quantap_grid_hunt_order_preset_title(
        quantapGridHuntOrderProduction, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Production") != nullptr);
    quantap_grid_hunt_order_preset_help(
        quantapGridHuntOrderCustom, buf, int32_t(sizeof(buf)));
    QUANTAP_NATIVE_EXPECT(std::strstr(buf, "Reorder the six hunt rates") != nullptr);

    double rates[6];
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_order_preset_rates(quantapGridHuntOrderProduction, rates, 6), 6);
    QUANTAP_NATIVE_EXPECT(rates[0] == kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(rates[5] == 192000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_order_preset_rates(quantapGridHuntOrderHiResFirst, rates, 6), 6);
    QUANTAP_NATIVE_EXPECT(rates[1] == 88200.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_order_preset_rates(quantapGridHuntOrderHiResLadder, rates, 6), 6);
    QUANTAP_NATIVE_EXPECT(rates[0] == 88200.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_order_preset_rates(quantapGridHuntOrderDescending, rates, 6), 6);
    QUANTAP_NATIVE_EXPECT(rates[0] == 192000.0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_grid_hunt_order_preset_rates(quantapGridHuntOrderCustom, rates, 6), 0);
}

} // namespace

int runGridHuntOrderPresetBridgePolicyTests() {
    const int start = quantap::native_test::failureCount();
    testPresetTitlesHelpAndRates();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_GridHuntOrderPresetBridgePolicyTests

namespace {

void testSnappedHzAndKey() {
    // Software copy CaptureTCCMixHopLedgerCountsSetsAndFirstVisitsSinceStartTests.
    double out = -1;
    int32_t key = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(NAN, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(INFINITY, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(7999.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(8000.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(22050.0, &out), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(32000.0, &out), 0);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(kPCMRate44100, &out), 1);
    QUANTAP_NATIVE_EXPECT_DBL9(out, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(44100.6, &out), 1);
    QUANTAP_NATIVE_EXPECT_DBL9(out, kPCMRate44100);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(768000.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_DBL9(out, 768000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(1000000.0, &out), 1);
    QUANTAP_NATIVE_EXPECT_DBL9(out, 1000000.0); // not 44.1 fallback

    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_rate_key(0.0, &key), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_rate_key(96000.4, &key), 1);
    QUANTAP_NATIVE_EXPECT_EQ(key, 96000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_snapped_hz(kPCMRate44100, nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hop_rate_key(kPCMRate44100, nullptr), 0);
}

void testSetLagDeltaMs() {
    // Software copy CaptureTCCMixSetLagDeltaMsTests.
    int32_t ms = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(0, 5000000ULL, &ms), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(20, 19, &ms), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(1000, 1000, &ms), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ms, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(1000, 1000 + 499999, &ms), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ms, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(1000, 1000 + 500000, &ms), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ms, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(1000, 1000 + 1499999, &ms), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ms, 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(1000, 1000 + 1500000, &ms), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ms, 2);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_mix_set_lag_delta_ms(1, 1 + 3600000000000ULL, &ms), 1);
    QUANTAP_NATIVE_EXPECT_EQ(ms, 3600000);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_set_lag_delta_ms(1000, 1000, nullptr), 0);
}

} // namespace

static int runMixHopBridgeMicroPolicyTestsBase() {
    const int start = quantap::native_test::failureCount();
    testSnappedHzAndKey();
    testSetLagDeltaMs();
    return quantap::native_test::failureCount() - start;
}

QUANTAP_NATIVE_TEST(MixHopBridgeMicroPolicyTests) {
    if (runMixHopBridgeMicroPolicyTestsBase() != 0) return 1;
    if (sub_GridHuntOrderPresetBridgePolicyTests::runGridHuntOrderPresetBridgePolicyTests() != 0) return 1;
    return 0;
}
