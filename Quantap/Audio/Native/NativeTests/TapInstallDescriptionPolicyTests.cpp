#include "PolicyTables.h"
#include "SourceToSinkInternal.hpp"
#include "TapInstallDescription.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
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

void testPartialTapInstallCleanupResetsAllOwnedResources() {
    quantap::sourcesink::Slot slot{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::sourcesink::createAndBindTap(
            &slot, 42, "00000000-0000-0000-0000-000000000001", "", "", 0),
        1);
    QUANTAP_NATIVE_EXPECT(slot.hal.description == nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.aggregateDict == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.tap, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.aggregate, 0u);

    QuantapTapInstallDescriptionInput descIn{};
    descIn.process = 42;
    descIn.tapUUIDUtf8 = "00000000-0000-0000-0000-000000000004";
    descIn.displayName = "Quantap Test";
    descIn.hasLoopbackUID = 1;
    descIn.permitBindStream0 = 1;
    descIn.mixDumpDeviceUID = "loopback-uid";
    descIn.muteMixdownWhenNoStream0 = 1;
    slot.hal.process = 42;
    slot.hal.description = quantap_tap_install_create_description(&descIn);
    slot.hal.aggregateDict = (void*)quantap_tap_install_create_aggregate_dict(
        "00000000-0000-0000-0000-000000000004", "00000000-0000-0000-0000-000000000005");
    slot.hal.path = quantap_tap_path_create();
    slot.hal.pathID = 1u;
    slot.spectrumArmedPathID = slot.hal.pathID;
    slot.hal.egressRing = quantap::sourcesink::halEnsureRing(nullptr);
    slot.hal.handoff = quantap_tap_handoff_create(quantapTapPathConsume, slot.hal.path);
    QUANTAP_NATIVE_EXPECT(slot.hal.description != nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.aggregateDict != nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.path != nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.egressRing != nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.handoff != nullptr);

    quantap::sourcesink::cleanupPartialTapInstall(&slot, true);
    QUANTAP_NATIVE_EXPECT(slot.hal.description == nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.aggregateDict == nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.path == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(slot.spectrumArmedPathID, 0u);
    QUANTAP_NATIVE_EXPECT(slot.hal.egressRing == nullptr);
    QUANTAP_NATIVE_EXPECT(slot.hal.handoff == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.tap, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.aggregate, 0u);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.process, 0u);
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
    testPartialTapInstallCleanupResetsAllOwnedResources();
    return quantap::native_test::failureCount() - before;
}

QUANTAP_NATIVE_TEST(TapInstallDescriptionPolicyTests) {
    if (runTapInstallDescriptionPolicyTestsBase() != 0) return 1;
    if (sub_PolicyTablesTapInstallPolicyTests::runPolicyTablesTapInstallPolicyTests() != 0) return 1;
    return 0;
}
