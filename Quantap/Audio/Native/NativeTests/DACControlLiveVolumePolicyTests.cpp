#include "TapPathTestSupport.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACAUHALBridge.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "SourceToSink.h"
#include "NativeTestAssert.hpp"

#include <cstring>

namespace DACControlLiveVolumePolicyTestsSupport {
using quantap::native_test::FakeHALPort;

struct FakeDACControl {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop{quantap::control::ControlLoop::Mode::kManual, hal, clock};

    void bind(QuantapDACDeadline* deadline, uint32_t device) {
        if (deadline != nullptr) {
            quantap_dac_deadline_retain(deadline);
        }
        QuantapControlCommand cmd{};
        cmd.kind = quantapControlCommandDACBind;
        cmd.device = device;
        cmd.token = loop.dac().allocateTicket();
        std::memcpy(cmd.payload, &deadline, sizeof(QuantapDACDeadline*));
        const bool ok = loop.post(cmd);
        if (!ok && deadline != nullptr) {
            quantap_dac_deadline_release(deadline);
        }
        QUANTAP_NATIVE_EXPECT(ok);
    }

    void setVolume(const QuantapDACVolumeRequest& req) {
        QuantapControlCommand cmd{};
        cmd.kind = quantapControlCommandDACSetVolume;
        cmd.token = loop.dac().allocateTicket();
        static_assert(sizeof(req) <= sizeof(cmd.payload), "volume request fits the command");
        std::memcpy(cmd.payload, &req, sizeof(req));
        QUANTAP_NATIVE_EXPECT(loop.post(cmd));
    }

    void enterSilent(double fadeSeconds) {
        QuantapControlCommand cmd{};
        cmd.kind = quantapControlCommandDACEnterSilent;
        cmd.token = loop.dac().allocateTicket();
        struct Payload {
            double seconds;
            int frames;
        } payload{fadeSeconds, 0};
        static_assert(sizeof(payload) <= sizeof(cmd.payload), "silent payload fits");
        std::memcpy(cmd.payload, &payload, sizeof(payload));
        QUANTAP_NATIVE_EXPECT(loop.post(cmd));
    }

    void resume(float softwareGain) {
        QuantapControlCommand cmd{};
        cmd.kind = quantapControlCommandDACResume;
        cmd.token = loop.dac().allocateTicket();
        std::memcpy(cmd.payload, &softwareGain, sizeof(softwareGain));
        QUANTAP_NATIVE_EXPECT(loop.post(cmd));
    }

    void pump() { loop.pump(UINT32_MAX); }

    void advance(uint64_t ns) { clock.advance(ns); }

    QuantapDACControlSnapshot snapshot() const { return loop.dac().readSnapshot(); }
};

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
#include "TapHALBridge.h"
#include <AudioToolbox/AudioToolbox.h>
#include <vector>

namespace {
using namespace DACControlLiveVolumePolicyTestsSupport;

void testMuteFlagDoesNotMuteWhenEgressAccepting() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(0, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_volume_request_mutes_output(0, 0), 0);
}

void testMuteFlagBehaviorTable() {
    struct Case {
        bool isHardware;
        bool enterSilent;
        float reqGain;
        int wantEgress;
        float wantGainMin;
        float wantGainMax;
        float wantTargetMin;
        float wantTargetMax;
        bool checkAnalog;
        float wantAnalogMin;
        float wantAnalogMax;
        int wantAnalogOwned;
    };
    const Case cases[] = {
        {true, false, 0.5f, 1, 0.99f, 1.01f, 0.99f, 1.01f, true, 0.49f, 0.51f, 1},
        {false, false, 0.75f, 1, 0.74f, 0.76f, 0.74f, 0.76f, false, 0.f, 0.f, -1},
        {true, true, 0.5f, 0, 0.99f, 1.01f, -0.01f, 0.01f, true, 0.49f, 0.51f, -1},
        {false, true, 0.6f, 0, 0.59f, 0.61f, -0.01f, 0.01f, false, 0.f, 0.f, -1},
    };
    for (const auto& c : cases) {
        FakeDACControl control;
        control.bind(nullptr, c.isHardware ? 50 : 0);
        control.pump();
        if (c.enterSilent) {
            control.enterSilent(0.0);
            control.pump();
        }
        const auto req = c.isHardware ? hardwareReq(c.reqGain, 1) : softwareReq(c.reqGain, 1);
        control.setVolume(req);
        control.pump();
        const QuantapDACControlSnapshot snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(snap.egressAccepting, c.wantEgress);
        QUANTAP_NATIVE_EXPECT(snap.volumeGainValid != 0);
        QUANTAP_NATIVE_EXPECT(snap.volumeGain > c.wantGainMin && snap.volumeGain < c.wantGainMax);
        QUANTAP_NATIVE_EXPECT(snap.gainTarget > c.wantTargetMin && snap.gainTarget < c.wantTargetMax);
        if (c.checkAnalog) {
            QUANTAP_NATIVE_EXPECT(snap.analogScalar > c.wantAnalogMin && snap.analogScalar < c.wantAnalogMax);
        }
        if (c.wantAnalogOwned >= 0) {
            QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, c.wantAnalogOwned);
        }
    }
}

void testSoftwareVolumeFromAttenuatedChipWaitsForFade() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();
        const auto hw = hardwareReq(0.1f, 0);
        control.setVolume(hw);
        control.pump();
        const auto sw = softwareReq(0.1f, 0);
        control.setVolume(sw);
        control.pump();
        const QuantapDACControlSnapshot snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 0);
        QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 1);
        QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
        QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.09f);
        QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.11f);
    }
    quantap_dac_deadline_destroy(deadline);
}

/// Volume posts currently bind before every set.
void testRebindSameDeviceKeepsSoftwareHandoff() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();
        const auto hw = hardwareReq(0.1f, 0);
        control.setVolume(hw);
        control.pump();
        auto sw = softwareReq(0.1f, 0);
        sw.rangeLoDb = -60.f;
        sw.rangeHiDb = 0.f;
        sw.stages = 1;
        control.setVolume(sw);
        control.pump();
        const QuantapDACControlSnapshot before = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(before.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
        QUANTAP_NATIVE_EXPECT_EQ(before.analogParkedAtUnity, 1);
        control.bind(deadline, 50);
        control.pump();
        const QuantapDACControlSnapshot after = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(after.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
        QUANTAP_NATIVE_EXPECT_EQ(after.analogParkedAtUnity, 1);
    }
    quantap_dac_deadline_destroy(deadline);
}

} // namespace

int runDACControlLiveVolumePolicyTestsMore();

QUANTAP_NATIVE_TEST(DACControlLiveVolumePolicyTests) {
    const int start = quantap::native_test::failureCount();
    testMuteFlagDoesNotMuteWhenEgressAccepting();
    testMuteFlagBehaviorTable();
    testSoftwareVolumeFromAttenuatedChipWaitsForFade();
    testRebindSameDeviceKeepsSoftwareHandoff();
    if (runDACControlLiveVolumePolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - start;
}

namespace more_section {

namespace {
using namespace DACControlLiveVolumePolicyTestsSupport;

void pumpSoftwareHandoff(FakeDACControl& control) {
    for (int i = 0; i < 32; ++i) {
        control.pump();
        const QuantapDACControlSnapshot snap = control.snapshot();
        if (snap.handoffPhase == static_cast<int32_t>(quantapDACHandoffPhaseIdle) &&
            snap.analogParkedAtUnity != 0) {
            return;
        }
        control.advance(100ull * 1000ull * 1000ull);
    }
}

void testSoftwareVolumeAfterParkSkipsHandoff() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();
        const auto hw = hardwareReq(0.1f, 0);
        control.setVolume(hw);
        control.pump();
        auto sw = softwareReq(0.1f, 0);
        sw.rangeLoDb = -60.f;
        sw.rangeHiDb = 0.f;
        sw.stages = 1;
        control.setVolume(sw);
        pumpSoftwareHandoff(control);
        const QuantapDACControlSnapshot parked = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(parked.analogParkedAtUnity, 1);
        QUANTAP_NATIVE_EXPECT_EQ(parked.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
        control.bind(deadline, 50);
        auto sw2 = softwareReq(0.25f, 0);
        sw2.rangeLoDb = -60.f;
        sw2.rangeHiDb = 0.f;
        sw2.stages = 1;
        control.setVolume(sw2);
        control.pump();
        const QuantapDACControlSnapshot snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 1);
        QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
        QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.24f);
        QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.26f);
    }
    quantap_dac_deadline_destroy(deadline);
}

void testHardwareVolumeChangesStayDirect() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();
        const auto a = hardwareReq(0.5f, 0);
        control.setVolume(a);
        control.pump();
        const auto b = hardwareReq(0.3f, 0);
        control.setVolume(b);
        control.pump();
        const QuantapDACControlSnapshot snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 1);
        QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 0);
        QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, static_cast<int32_t>(quantapDACHandoffPhaseIdle));
        QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.29f);
        QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.31f);
    }
    quantap_dac_deadline_destroy(deadline);
}

void testBindNewDeviceAppliesLastHardwareVolume() {
    FakeDACControl control;
    control.bind(nullptr, 50);
    control.pump();
    control.setVolume(hardwareReq(0.4f, 0));
    control.pump();
    control.bind(nullptr, 51);
    control.pump();
    const QuantapDACControlSnapshot snap = control.snapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 0);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);
}

void testBindNewDeviceAppliesLastSoftwareVolume() {
    FakeDACControl control;
    control.bind(nullptr, 50);
    control.pump();
    auto req = softwareReq(0.4f, 0);
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    control.setVolume(req);
    control.pump();
    control.bind(nullptr, 51);
    control.pump();
    const QuantapDACControlSnapshot snap = control.snapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.volumeGain < 0.41f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget > 0.39f);
    QUANTAP_NATIVE_EXPECT(snap.gainTarget < 0.41f);
}

void testPEQBumpVolumeWriteWaitsForFIRHold(int software) {
    static QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    quantap_grid_hunt_disarm(hunt);
    quantap_grid_hunt_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_open_egress(hunt);

    const int savedBuffer = quantap_tap_hal_buffer_double_enabled();
    quantap_tap_hal_buffer_double_set(software ? 1 : 0);
    {
        FakeDACControl control;
        control.bind(nullptr, 50);
        control.pump();
        auto first = software ? softwareReq(0.40f, 0) : hardwareReq(0.40f, 0);
        control.setVolume(first);
        control.pump();
        QuantapDACControlSnapshot snap = control.snapshot();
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
        control.setVolume(bumped);
        control.pump();
        snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.39f);
        QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);
        QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar > 0.59f);
        QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar < 0.61f);

        // The FIR hold alone has elapsed; the selected IO buffer is still in front.
        control.advance(firOnlyNs);
        control.pump();
        snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.39f);
        QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);

        control.advance(delayNs - firOnlyNs);
        control.pump();
        snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.59f);
        QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.61f);
        QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar > 0.59f);
        QUANTAP_NATIVE_EXPECT(snap.analogQueuedScalar < 0.61f);
    }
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
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr);
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();
        const auto hw = hardwareReq(0.1f, 0);
        control.setVolume(hw);
        control.pump();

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
        control.setVolume(sw);
        control.pump();
        const QuantapDACControlSnapshot before = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(before.analogParkedAtUnity, 0);
        QUANTAP_NATIVE_EXPECT(before.volumeGain > 0.09f);
        QUANTAP_NATIVE_EXPECT(before.volumeGain < 0.11f);

        QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words.data(), words.size()), kBytes);
        QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
        control.pump();
        const QuantapDACControlSnapshot after = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(after.analogParkedAtUnity, 1);
        float fadeTo = -1.f;
        quantap_dac_deadline_gain_snapshot(deadline, nullptr, &fadeTo, nullptr, nullptr, nullptr);
        QUANTAP_NATIVE_EXPECT(fadeTo > 0.09f);
        QUANTAP_NATIVE_EXPECT(fadeTo < 0.11f);
    }
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testUSBVolumeSwitchDoesNotEmitUnityPCMBeforeChip() {
    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(65536);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr);
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate48000, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();

        auto sw = softwareReq(0.1f, 0);
        sw.rangeLoDb = -60.f;
        sw.rangeHiDb = 0.f;
        sw.stages = 1;
        control.setVolume(sw);
        pumpSoftwareHandoff(control);
        const QuantapDACControlSnapshot parked = control.snapshot();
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
        control.setVolume(usb);
        control.pump();
        int accepting = 0;
        float posted = -1.f;
        quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
        QUANTAP_NATIVE_EXPECT(posted > 0.09f);
        QUANTAP_NATIVE_EXPECT(posted < 0.11f);
        const QuantapDACControlSnapshot usbSnap = control.snapshot();
        QUANTAP_NATIVE_EXPECT(usbSnap.volumeGain > 0.99f);
        QUANTAP_NATIVE_EXPECT(usbSnap.gainTarget > 0.09f);
        QUANTAP_NATIVE_EXPECT(usbSnap.gainTarget < 0.11f);

        control.resume(0.1f);
        control.pump();
        posted = -1.f;
        quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
        QUANTAP_NATIVE_EXPECT(posted > 0.09f);
        QUANTAP_NATIVE_EXPECT(posted < 0.11f);

        QUANTAP_NATIVE_EXPECT_EQ((int)quantap_pcm_ring_storage_write(ring, words.data(), words.size()), kBytes);
        QUANTAP_NATIVE_EXPECT_EQ((int)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl), 0);
        posted = -1.f;
        quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
        QUANTAP_NATIVE_EXPECT(posted < 0.11f);
    }
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testSliderZeroSnapsBothModesToSilence() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();

        auto usb = hardwareReq(0.0f, 0);
        usb.pcmGain = 1.0f;
        control.setVolume(usb);
        control.pump();
        const QuantapDACControlSnapshot usbSnap = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(usbSnap.analogOwned, 1);
        QUANTAP_NATIVE_EXPECT(usbSnap.volumeGain < 0.0001f);
        QUANTAP_NATIVE_EXPECT(usbSnap.gainTarget < 0.0001f);

        auto sw = softwareReq(1.0f, 0);
        sw.scalar = 0.0f;
        sw.pcmGain = 1.0f;
        control.setVolume(sw);
        control.pump();
        const QuantapDACControlSnapshot swSnap = control.snapshot();
        QUANTAP_NATIVE_EXPECT_EQ(swSnap.analogOwned, 0);
        QUANTAP_NATIVE_EXPECT(swSnap.volumeGain < 0.0001f);
        QUANTAP_NATIVE_EXPECT(swSnap.gainTarget < 0.0001f);
    }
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
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr);

    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate44100, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();

        const auto hw = hardwareReq(0.40f, 0);
        control.setVolume(hw);
        control.pump();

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
        control.setVolume(bumped);
        control.pump();

        QuantapDACControlSnapshot snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);

        // After FIR + IO alone, the play-ring queue is still ahead of the PEQ change.
        control.advance(firNs);
        control.pump();
        snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.41f);

        // Once the play-ring queue also drains, the bumped volume lands.
        control.advance(ringNs);
        control.pump();
        snap = control.snapshot();
        QUANTAP_NATIVE_EXPECT(snap.analogScalar > 0.59f);
        QUANTAP_NATIVE_EXPECT(snap.analogScalar < 0.61f);
    }
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
    quantap_tap_hal_buffer_double_set(savedBuffer);
}

void testSoftwareAlignHoldSkipsFIRDelay() {
    const int savedBuffer = quantap_tap_hal_buffer_double_enabled();
    quantap_tap_hal_buffer_double_set(0);
    QuantapSourceToSinkDSPChrome chrome{};
    chrome.dspOn = 1;
    chrome.dspLive = 1;
    chrome.multiplier = 16;
    chrome.blockFrames = 512;
    chrome.tapRate = kPCMRate44100;
    chrome.pipeRate = kPCMRate44100 * 16.0;
    chrome.peakIndex = 500000;
    chrome.limiterTapFrames = 3200;
    quantap_source_to_sink_test_set_chrome(&chrome, nullptr);

    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(262144);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(ring != nullptr && deadline != nullptr);
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), kPCMRate44100, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_set_egress_accepting(deadline, 1);
    quantap_dac_deadline_set_egress_lead(deadline, 0, 0);
    {
        FakeDACControl control;
        control.bind(deadline, 50);
        control.pump();

        QuantapDACVolumeRequest holdReq{};
        holdReq.mode = quantapDACVolumeSoftware;
        holdReq.pcmGain = 0.025f;
        holdReq.scalar = 0.4f;
        holdReq.rangeLoDb = -60.f;
        holdReq.rangeHiDb = 0.f;
        holdReq.stages = 1;
        control.setVolume(holdReq);
        control.pump();
        QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(control.snapshot().gainTarget), static_cast<double>(0.025f));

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
        const int io = quantap_dac_volume_bump_selected_io_frames(kPCMRate44100);
        const uint64_t expectedHoldNs = quantap_dac_volume_bump_align_delay_ns(1, chrome.blockFrames, io, kPCMRate44100);
        const uint64_t ringNs = quantap_dac_volume_bump_ring_delay_ns(st.availFrames, st.sampleRate);
        const int firHoldFrames = quantap_dac_volume_bump_hold_delay_frames(
            chrome.peakIndex, chrome.multiplier, chrome.limiterTapFrames);
        const uint64_t firHoldNs = quantap_dac_volume_bump_align_delay_ns(1, firHoldFrames, io, kPCMRate44100);
        QUANTAP_NATIVE_EXPECT(firHoldNs > expectedHoldNs + 200000000ull);

        QuantapDACVolumeRequest alignRaise = holdReq;
        alignRaise.pcmGain = 1.0f;
        alignRaise.alignHoldDelay = 1;
        alignRaise.holdDelayFrames = 0;
        alignRaise.sampleRateHz = 0.f;
        control.setVolume(alignRaise);
        control.pump();

        // Still held while block + IO + egress ring drain.
        QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(control.snapshot().gainTarget), static_cast<double>(0.025f));
        control.advance(expectedHoldNs + ringNs - 1000000ull);
        control.pump();
        QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(control.snapshot().gainTarget), static_cast<double>(0.025f));

        // Software outGain is post-FIR, so raising completes right after block + IO + ringNs (not firHoldNs).
        control.advance(2000000ull);
        control.pump();
        QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(control.snapshot().gainTarget), 1.0);
    }
    quantap_dac_deadline_destroy(deadline);
    quantap_pcm_ring_storage_destroy(ring);
    quantap_source_to_sink_test_set_chrome(nullptr, nullptr);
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
    testSoftwareAlignHoldSkipsFIRDelay();
    testSoftwareVolumeSwitchDoesNotBurstAtUnity();
    testUSBVolumeSwitchDoesNotEmitUnityPCMBeforeChip();
    testSliderZeroSnapsBothModesToSilence();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runDACControlLiveVolumePolicyTestsMore() { return more_section::runDACControlLiveVolumePolicyTestsMore(); }
