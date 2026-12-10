#include "TapPathTestSupport.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACAUHALDoor.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "NativeTestAssert.hpp"

#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACAUHALDoor.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "NativeTestAssert.hpp"

namespace DACControlLiveVolumePolicyTestsSupport {
using quantap::native_test::FakeHALPort;

inline QuantapDACVolumeRequest hardwareReq(float scalar, int mutes) {
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeHardware;
    req.pcmGain = 1.0f;
    req.scalar = scalar;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    req.mutesDigitalGain = mutes;
    return req;
}

inline QuantapDACVolumeRequest softwareReq(float gain, int mutes) {
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeSoftware;
    req.pcmGain = gain;
    req.scalar = gain;
    req.mutesDigitalGain = mutes;
    return req;
}

} // namespace DACControlLiveVolumePolicyTestsSupport

#include "GridHuntListen.h"
#include "LockFreePCMRingBuffer.h"
#include "PolicyTables.h"
#include "TapHALDoor.h"
#include <AudioToolbox/AudioToolbox.h>
#include <vector>

namespace {
using namespace DACControlLiveVolumePolicyTestsSupport;
using quantap::native_test::FakeHALPort;

void testMuteFlagDoesNotMuteWhenEgressAccepting() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(0, 0), 0);
}

void testLiveHardwareMuteFlagKeepsBitPerfectGain() {
    FakeHALPort hal;
    (void)hal;
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 50);
    quantap_control_pump(control, UINT32_MAX);
    const auto req = hardwareReq(0.5f, 1);
    (void)quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT(snap.volumeGainValid != 0);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.99f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget > 0.99f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.49f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.51f);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 1);
    quantap_control_destroy(control);
}

void testLiveSoftwareMuteFlagKeepsRequestedGain() {
    FakeHALPort hal;
    (void)hal;
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 0);
    quantap_control_pump(control, UINT32_MAX);
    const auto req = softwareReq(0.75f, 1);
    (void)quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.egressAccepting, 1);
    QUANTAP_NATIVE_EXPECT(snap.volumeGainValid != 0);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.74f);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.76f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget > 0.74f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget < 0.76f);
    quantap_control_destroy(control);
}

void testGatedHardwareMuteFlagSnapsCurrentKeepsIntended() {
    FakeHALPort hal;
    (void)hal;
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 50);
    quantap_control_pump(control, UINT32_MAX);
    (void)quantap_control_dac_enter_silent(control, 0.0);
    quantap_control_pump(control, UINT32_MAX);
    const auto req = hardwareReq(0.5f, 1);
    (void)quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.egressAccepting, 0);
    QUANTAP_NATIVE_EXPECT(snap.volumeGainValid != 0);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.99f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget < 0.01f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.49f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.51f);
    quantap_control_destroy(control);
}

void testGatedSoftwareMuteFlagSnapsCurrentKeepsIntended() {
    FakeHALPort hal;
    (void)hal;
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 0);
    quantap_control_pump(control, UINT32_MAX);
    (void)quantap_control_dac_enter_silent(control, 0.0);
    quantap_control_pump(control, UINT32_MAX);
    const auto req = softwareReq(0.6f, 1);
    (void)quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.egressAccepting, 0);
    QUANTAP_NATIVE_EXPECT(snap.volumeGainValid != 0);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.59f);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.61f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget < 0.01f);
    quantap_control_destroy(control);
}

void testSoftwareVolumeFromAttenuatedChipWaitsForFade() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);
    const auto hw = hardwareReq(0.1f, 0);
    (void)quantap_control_dac_set_volume(control, &hw);
    quantap_control_pump(control, UINT32_MAX);
    const auto sw = softwareReq(0.1f, 0);
    (void)quantap_control_dac_set_volume(control, &sw);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.09f);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.11f);
    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
}

/// Volume posts currently bind before every set.
void testRebindSameDeviceKeepsSoftwareHandoff() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);
    const auto hw = hardwareReq(0.1f, 0);
    (void)quantap_control_dac_set_volume(control, &hw);
    quantap_control_pump(control, UINT32_MAX);
    auto sw = softwareReq(0.1f, 0);
    sw.rangeLoDb = -60.f;
    sw.rangeHiDb = 0.f;
    sw.stages = 1;
    (void)quantap_control_dac_set_volume(control, &sw);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot before{};
    quantap_control_dac_snapshot(control, &before);
    QUANTAP_NATIVE_EXPECT_EQ(before.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
    QUANTAP_NATIVE_EXPECT_EQ(before.analogParkedAtUnity, 1);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot after{};
    quantap_control_dac_snapshot(control, &after);
    QUANTAP_NATIVE_EXPECT_EQ(after.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
    QUANTAP_NATIVE_EXPECT_EQ(after.analogParkedAtUnity, 1);
    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
}

} // namespace

int runDACControlLiveVolumePolicyTestsMore();

QUANTAP_NATIVE_BELT(DACControlLiveVolumePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testMuteFlagDoesNotMuteWhenEgressAccepting();
    testLiveHardwareMuteFlagKeepsBitPerfectGain();
    testLiveSoftwareMuteFlagKeepsRequestedGain();
    testGatedHardwareMuteFlagSnapsCurrentKeepsIntended();
    testGatedSoftwareMuteFlagSnapsCurrentKeepsIntended();
    testSoftwareVolumeFromAttenuatedChipWaitsForFade();
    testRebindSameDeviceKeepsSoftwareHandoff();
    if (runDACControlLiveVolumePolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace DACControlLiveVolumePolicyTestsSupport;
using quantap::native_test::FakeHALPort;

void pumpSoftwareHandoff(QuantapControl* control) {
    for (int i = 0; i < 32; ++i) {
        quantap_control_pump(control, UINT32_MAX);
        QuantapDACControlSnapshot snap{};
        quantap_control_dac_snapshot(control, &snap);
        if (snap.handoffPhase == static_cast<int32_t>(quantapDACHandoffPhaseIdle) &&
            snap.analogParkedAtUnity != 0) {
            return;
        }
        (void)quantap_control_advance(control, 100ull * 1000ull * 1000ull);
    }
}

void testSoftwareVolumeAfterParkSkipsHandoff() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);
    const auto hw = hardwareReq(0.1f, 0);
    (void)quantap_control_dac_set_volume(control, &hw);
    quantap_control_pump(control, UINT32_MAX);
    auto sw = softwareReq(0.1f, 0);
    sw.rangeLoDb = -60.f;
    sw.rangeHiDb = 0.f;
    sw.stages = 1;
    (void)quantap_control_dac_set_volume(control, &sw);
    pumpSoftwareHandoff(control);
    QuantapDACControlSnapshot parked{};
    quantap_control_dac_snapshot(control, &parked);
    QUANTAP_NATIVE_EXPECT_EQ(parked.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT_EQ(parked.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
    quantap_control_dac_bind(control, deadline, 50);
    auto sw2 = softwareReq(0.25f, 0);
    sw2.rangeLoDb = -60.f;
    sw2.rangeHiDb = 0.f;
    sw2.stages = 1;
    (void)quantap_control_dac_set_volume(control, &sw2);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.24f);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.26f);
    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
}

void testHardwareVolumeChangesStayDirect() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);
    const auto a = hardwareReq(0.5f, 0);
    (void)quantap_control_dac_set_volume(control, &a);
    quantap_control_pump(control, UINT32_MAX);
    const auto b = hardwareReq(0.3f, 0);
    (void)quantap_control_dac_set_volume(control, &b);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.29f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.31f);
    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
}

void testBindNewDeviceAppliesLastHardwareVolume() {
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 50);
    quantap_control_pump(control, UINT32_MAX);
    const auto req = hardwareReq(0.4f, 0);
    (void)quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_bind(control, nullptr, 51);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 0);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);
    quantap_control_destroy(control);
}

void testBindNewDeviceAppliesLastSoftwareVolume() {
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 50);
    quantap_control_pump(control, UINT32_MAX);
    auto req = softwareReq(0.4f, 0);
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    (void)quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_bind(control, nullptr, 51);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.41f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget < 0.41f);
    quantap_control_destroy(control);
}

void testPEQBumpVolumeWriteWaitsForFIRHold(int software) {
    static QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_open_egress(hunt);

    const int savedBuffer = quantap_tap_hal_buffer_double_enabled();
    quantap_tap_hal_buffer_double_set(software ? 1 : 0);
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    quantap_control_dac_bind(control, nullptr, 50);
    quantap_control_pump(control, UINT32_MAX);
    auto first = software ? softwareReq(0.40f, 0) : hardwareReq(0.40f, 0);
    (void)quantap_control_dac_set_volume(control, &first);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);

    auto bumped = software ? softwareReq(0.60f, 0) : hardwareReq(0.60f, 0);
    bumped.alignHoldDelay = 1;
    bumped.holdDelayFrames = 4410;
    bumped.sampleRateHz = 44100.f;
    const int io = quantap_dac_volume_bump_selected_io_frames(44100.0);
    const uint64_t delayNs =
        quantap_dac_volume_bump_align_delay_ns(1, 4410, io, 44100.0);
    const uint64_t firOnlyNs =
        quantap_dac_volume_bump_align_delay_ns(1, 4410, 0, 44100.0);
    QUANTAP_NATIVE_EXPECT(io == (software ? 1024 : 512));
    QUANTAP_NATIVE_EXPECT(delayNs > firOnlyNs);
    (void)quantap_control_dac_set_volume(control, &bumped);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);
    QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar > 0.59f);
    QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar < 0.61f);

    // The FIR hold alone has elapsed; the selected IO buffer is still in front.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(control, firOnlyNs), 1);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);

    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(control, delayNs - firOnlyNs), 1);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.59f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.61f);
    QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar > 0.59f);
    QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar < 0.61f);
    quantap_control_destroy(control);
    quantap_tap_hal_buffer_double_set(savedBuffer);
}

void testSoftwareVolumeSwitchDoesNotBurstAtUnity() {
    static QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_open_egress(hunt);

    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(65536);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr && control != nullptr);
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);
    const auto hw = hardwareReq(0.1f, 0);
    (void)quantap_control_dac_set_volume(control, &hw);
    quantap_control_pump(control, UINT32_MAX);

    constexpr int kFrames = 64;
    constexpr int kBytes = kFrames * 8;
    const std::vector<uint8_t> words((size_t)kBytes, 0x10);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words.data(), words.size()), kBytes);
    uint8_t device[kBytes];
    auto abl = quantap::native_test::makeStereoABL(device, (UInt32)sizeof(device));
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_hal_live(deadline), 1);

    auto sw = softwareReq(0.1f, 0);
    sw.rangeLoDb = -60.f;
    sw.rangeHiDb = 0.f;
    sw.stages = 1;
    (void)quantap_control_dac_set_volume(control, &sw);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot before{};
    quantap_control_dac_snapshot(control, &before);
    QUANTAP_NATIVE_EXPECT_EQ(before.analogParkedAtUnity, 0);
    QUANTAP_NATIVE_EXPECT(before.volumeGain > 0.09f);
    QUANTAP_NATIVE_EXPECT(before.volumeGain < 0.11f);

    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words.data(), words.size()), kBytes);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot after{};
    quantap_control_dac_snapshot(control, &after);
    QUANTAP_NATIVE_EXPECT_EQ(after.analogParkedAtUnity, 1);
    float fadeTo = -1.f;
    quantap_dac_deadline_gain_snapshot(deadline, nullptr, &fadeTo, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(fadeTo > 0.09f);
    QUANTAP_NATIVE_EXPECT(fadeTo < 0.11f);

    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testUSBVolumeSwitchDoesNotEmitUnityPCMBeforeChip() {
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(65536);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr && control != nullptr);
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);

    auto sw = softwareReq(0.1f, 0);
    sw.rangeLoDb = -60.f;
    sw.rangeHiDb = 0.f;
    sw.stages = 1;
    (void)quantap_control_dac_set_volume(control, &sw);
    pumpSoftwareHandoff(control);
    QuantapDACControlSnapshot parked{};
    quantap_control_dac_snapshot(control, &parked);
    QUANTAP_NATIVE_EXPECT_EQ(parked.analogParkedAtUnity, 1);

    constexpr int kFrames = 64;
    constexpr int kBytes = kFrames * 8;
    const std::vector<uint8_t> words((size_t)kBytes, 0x10);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words.data(), words.size()), kBytes);
    uint8_t device[kBytes];
    auto abl = quantap::native_test::makeStereoABL(device, (UInt32)sizeof(device));
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);

    auto usb = hardwareReq(0.1f, 0);
    usb.pcmGain = 0.1f;
    (void)quantap_control_dac_set_volume(control, &usb);
    quantap_control_pump(control, UINT32_MAX);
    int accepting = 0;
    float posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT(posted > 0.09f);
    QUANTAP_NATIVE_EXPECT(posted < 0.11f);
    QuantapDACControlSnapshot usbSnap{};
    quantap_control_dac_snapshot(control, &usbSnap);
    QUANTAP_NATIVE_EXPECT(usbSnap.volumeGain > 0.99f);
    QUANTAP_NATIVE_EXPECT(usbSnap.gainTarget > 0.09f);
    QUANTAP_NATIVE_EXPECT(usbSnap.gainTarget < 0.11f);

    (void)quantap_control_dac_resume(control, 0.1f);
    quantap_control_pump(control, UINT32_MAX);
    posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT(posted > 0.09f);
    QUANTAP_NATIVE_EXPECT(posted < 0.11f);

    QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words.data(), words.size()), kBytes);
    QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
    posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT(posted < 0.11f);

    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testSliderZeroSnapsBothModesToSilence() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(deadline != nullptr && control != nullptr);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);

    auto usb = hardwareReq(0.0f, 0);
    usb.pcmGain = 1.0f;
    (void)quantap_control_dac_set_volume(control, &usb);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot usbSnap{};
    quantap_control_dac_snapshot(control, &usbSnap);
    QUANTAP_NATIVE_EXPECT_EQ(usbSnap.analogOwned, 1);
    QUANTAP_NATIVE_EXPECT(usbSnap.volumeGain < 0.0001f);
    QUANTAP_NATIVE_EXPECT(usbSnap.gainTarget < 0.0001f);

    auto sw = softwareReq(1.0f, 0);
    sw.scalar = 0.0f;
    sw.pcmGain = 1.0f;
    (void)quantap_control_dac_set_volume(control, &sw);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACControlSnapshot swSnap{};
    quantap_control_dac_snapshot(control, &swSnap);
    QUANTAP_NATIVE_EXPECT_EQ(swSnap.analogOwned, 0);
    QUANTAP_NATIVE_EXPECT(swSnap.volumeGain < 0.0001f);
    QUANTAP_NATIVE_EXPECT(swSnap.gainTarget < 0.0001f);

    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
}

void testPEQBumpRingDelayAndLiveDeadlineAlign() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_ring_delay_ns(0, 44100.0), uint64_t{0});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_ring_delay_ns(-10, 44100.0), uint64_t{0});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_ring_delay_ns(4410, 0.0), uint64_t{0});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_ring_delay_ns(4410, 44100.0), uint64_t{100'000'000});
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_bump_ring_delay_ns(70560, 705600.0), uint64_t{100'000'000});

    static QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_open_egress(hunt);

    const int savedBuffer = quantap_tap_hal_buffer_double_enabled();
    quantap_tap_hal_buffer_double_set(0);
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(262144);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControl* control =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr && control != nullptr);

    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate44100, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);

    const auto hw = hardwareReq(0.40f, 0);
    (void)quantap_control_dac_set_volume(control, &hw);
    quantap_control_pump(control, UINT32_MAX);

    // Prime halLive=1 and leave 4410 frames (100 ms at 44.1 kHz) queued in the play ring.
    constexpr int kRenderFrames = 64;
    constexpr int kQueuedFrames = 4410;
    const std::vector<uint8_t> words((size_t)(kRenderFrames + kQueuedFrames) * 8, 0x10);
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantap_pcm_ring_storage_write(ring, words.data(), words.size()),
        (kRenderFrames + kQueuedFrames) * 8);
    uint8_t device[kRenderFrames * 8];
    auto abl = quantap::native_test::makeStereoABL(device, (UInt32)sizeof(device));
    QUANTAP_NATIVE_EXPECT_EQ(
        (int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kRenderFrames, &abl), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_hal_live(deadline), 1);

    QuantapDACStatus st{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_deadline_status(deadline, &st), 1);
    QUANTAP_NATIVE_EXPECT_EQ(st.availFrames, kQueuedFrames);

    auto bumped = hardwareReq(0.60f, 0);
    bumped.alignHoldDelay = 1;
    bumped.holdDelayFrames = 4410;
    bumped.sampleRateHz = 44100.f;
    const int io = quantap_dac_volume_bump_selected_io_frames(44100.0);
    const uint64_t firNs = quantap_dac_volume_bump_align_delay_ns(1, 4410, io, 44100.0);
    const uint64_t ringNs = quantap_dac_volume_bump_ring_delay_ns(st.availFrames, st.sampleRate);
    (void)quantap_control_dac_set_volume(control, &bumped);
    quantap_control_pump(control, UINT32_MAX);

    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);

    // After FIR + IO alone, the play-ring queue is still ahead of the PEQ change.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(control, firNs), 1);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);

    // Once the play-ring queue also drains, the bumped volume lands.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_advance(control, ringNs), 1);
    quantap_control_pump(control, UINT32_MAX);
    quantap_control_dac_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.59f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.61f);

    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
    quantap_tap_hal_buffer_double_set(savedBuffer);
}

} // namespace

int runDACControlLiveVolumePolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testSoftwareVolumeAfterParkSkipsHandoff();
    testHardwareVolumeChangesStayDirect();
    testBindNewDeviceAppliesLastHardwareVolume();
    testBindNewDeviceAppliesLastSoftwareVolume();
    testPEQBumpVolumeWriteWaitsForFIRHold(0);
    testPEQBumpVolumeWriteWaitsForFIRHold(1);
    testPEQBumpRingDelayAndLiveDeadlineAlign();
    testSoftwareVolumeSwitchDoesNotBurstAtUnity();
    testUSBVolumeSwitchDoesNotEmitUnityPCMBeforeChip();
    testSliderZeroSnapsBothModesToSilence();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runDACControlLiveVolumePolicyTestsMore() { return more_section::runDACControlLiveVolumePolicyTestsMore(); }
