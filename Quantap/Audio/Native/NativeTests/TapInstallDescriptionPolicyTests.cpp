#include "PolicyTables.h"
#include "TapInstallDescription.h"
#include "NativeTestAssert.hpp"
#include <initializer_list>
#include <tuple>

namespace sub_PolicyTablesTapInstallPolicyTests {
namespace {

void testShouldParkConfirmBeltParksHogNotJump() {
    for (int skipped : {0, 1}) {
        for (int lost : {0, 1}) {
            for (double hz : {0.0, 7999.0, 8000.0, kPCMRate44100, kPCMRate48000, kPCMRate96000}) {
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_tap_grid_should_park_confirm(skipped, lost, hz),
                    (skipped != 0 && lost == 0 && hz >= kPCMRate44100) ? 1 : 0);
            }
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_grid_should_park_confirm(1, 0, kPCMRate48000), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_grid_should_park_confirm(0, 0, kPCMRate48000), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_grid_should_park_confirm(1, 1, 96000.0), 0);
}

} // namespace

int runPolicyTablesTapInstallPolicyTests() {
    const int start = quantap::native_test::failureCount();
    testShouldParkConfirmBeltParksHogNotJump();
    return quantap::native_test::failureCount() - start;
}
} // namespace sub_PolicyTablesTapInstallPolicyTests

namespace {

void testBindKind() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_bind_kind(0, 0), quantapTapInstallBindNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_bind_kind(0, 1), quantapTapInstallBindNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_bind_kind(1, 0), quantapTapInstallBindNone);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_bind_kind(1, 1), quantapTapInstallBindDeviceStream);
}

void testMuteBehavior() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_mute_behavior(1), quantapTapInstallMuteMuted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_mute_behavior(0), quantapTapInstallMuteUnmuted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_mute_behavior(1), quantapTapInstallMuteMuted);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_mute_behavior(0), quantapTapInstallMuteUnmuted);
}

void testDescriptionFactsStream0() {
    QuantapTapInstallDescriptionInput in{};
    in.process = 42;
    in.tapUUIDUtf8 = "00000000-0000-0000-0000-000000000001";
    in.hasLoopbackUID = 1;
    in.permitBindStream0 = 1;
    in.mixDumpDeviceUID = "loopback-uid";
    in.muteMixdownWhenNoStream0 = 1;
    QuantapTapInstallDescriptionFacts facts{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_description_facts(&in, &facts), 1);
    QUANTAP_NATIVE_EXPECT_EQ(facts.stream0, 1);
    QUANTAP_NATIVE_EXPECT_EQ(facts.isMixdown, 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.muteBehavior, quantapTapInstallMuteMuted);
}

void testDescriptionFactsNoStream0WhenPermitDenied() {
    QuantapTapInstallDescriptionInput in{};
    in.tapUUIDUtf8 = "00000000-0000-0000-0000-000000000002";
    in.hasLoopbackUID = 1;
    in.permitBindStream0 = 0;
    in.mixDumpDeviceUID = "loopback-uid";
    in.muteMixdownWhenNoStream0 = 1;
    QuantapTapInstallDescriptionFacts facts{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_description_facts(&in, &facts), 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.stream0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.isMixdown, 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.muteBehavior, quantapTapInstallMuteMuted);
}

void testDescriptionFactsEmptyUIDDoesNotBind() {
    QuantapTapInstallDescriptionInput in{};
    in.tapUUIDUtf8 = "00000000-0000-0000-0000-000000000003";
    in.hasLoopbackUID = 1;
    in.permitBindStream0 = 1;
    in.mixDumpDeviceUID = "";
    in.muteMixdownWhenNoStream0 = 0;
    QuantapTapInstallDescriptionFacts facts{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_install_description_facts(&in, &facts), 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.stream0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.isMixdown, 0);
    QUANTAP_NATIVE_EXPECT_EQ(facts.muteBehavior, quantapTapInstallMuteUnmuted);
}

void testAllowOnceBindMatchesIdleInstallBeforeMint() {
    QuantapTapLifeSnap snap{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_allow_once_permits(
            quantapAllowOpBindTapToLoopbackStream,
            quantapAllowMomentIdleInstall,
            snap),
        1);
    snap.tapInstalled = 1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_allow_once_permits(
            quantapAllowOpBindTapToLoopbackStream,
            quantapAllowMomentIdleInstall,
            snap),
        0);
}

} // namespace

static int runTapInstallDescriptionPolicyTestsBase() {
    const int before = quantap::native_test::failureCount();
    testBindKind();
    testMuteBehavior();
    testDescriptionFactsStream0();
    testDescriptionFactsNoStream0WhenPermitDenied();
    testDescriptionFactsEmptyUIDDoesNotBind();
    testAllowOnceBindMatchesIdleInstallBeforeMint();
    return quantap::native_test::failureCount() - before;
}

QUANTAP_NATIVE_BELT(TapInstallDescriptionPolicyTests) {
    if (runTapInstallDescriptionPolicyTestsBase() != 0) return 1;
    if (sub_PolicyTablesTapInstallPolicyTests::runPolicyTablesTapInstallPolicyTests() != 0) return 1;
    return 0;
}
