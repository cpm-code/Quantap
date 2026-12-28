#include <cstdint>
#include <cstring>
#include <vector>

#include "ControlClock.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "MixPlaybackBridge.h"
#include "NativeTestAssert.hpp"
#include "PCMRingBridge.h"

namespace {
using quantap::native_test::FakeHALPort;

void testHandoffAdvancesPollDueAndAbortsOnPersistentHALError() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, -20.f);
    hal.mSetFloatStatus = -50;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 90;
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeSoftware;
    req.pcmGain = 0.25f;
    req.scalar = 0.25f;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    QuantapControlCommand handoff{};
    handoff.kind = quantapControlCommandDACHandoff;
    handoff.token = 2;
    std::memcpy(handoff.payload, &req, sizeof(req));
    QUANTAP_NATIVE_EXPECT(loop.post(handoff));
    loop.pump(UINT32_MAX);

    const uint64_t firstDue = loop.dac().nextDueNs();
    QUANTAP_NATIVE_EXPECT(firstDue > clock.nowNs());
    QUANTAP_NATIVE_EXPECT(firstDue != UINT64_MAX);

    // 5 retry backoffs abort the handoff instead of spinning forever.
    for (int i = 0; i < 6; ++i) {
        const uint64_t due = loop.dac().nextDueNs();
        if (due == UINT64_MAX) break;
        clock.advance(due - clock.nowNs());
        loop.pump(UINT32_MAX);
    }
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().nextDueNs(), UINT64_MAX);
    QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT(snap.doneTicket >= 2);
}

void testSilentSoftwareHandoffParksUnityImmediately() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 1;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    if (!loop.post(bind)) quantap_dac_deadline_release(deadline);
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 0.25f;
    hw.pcmGain = 1.0f;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 2;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);

    QuantapControlCommand silentCmd{};
    silentCmd.kind = quantapControlCommandDACEnterSilent;
    silentCmd.token = 3;
    QUANTAP_NATIVE_EXPECT(loop.post(silentCmd));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest sw{};
    sw.mode = quantapDACVolumeSoftware;
    sw.pcmGain = 0.5f;
    sw.stages = 1;
    QuantapControlCommand swCmd{};
    swCmd.kind = quantapControlCommandDACHandoff;
    swCmd.token = 4;
    std::memcpy(swCmd.payload, &sw, sizeof(sw));
    QUANTAP_NATIVE_EXPECT(loop.post(swCmd));
    loop.pump(UINT32_MAX);

    const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT(snap.handoffPhase != quantapDACHandoffPhaseRunning);
    QUANTAP_NATIVE_EXPECT(snap.doneTicket >= 4u);
}

void testMutedHardwareToSoftwareWhilePlayingDefersUnity() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 1;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    if (!loop.post(bind)) quantap_dac_deadline_release(deadline);
    loop.pump(UINT32_MAX);

    auto renderOnce = [&]() {
        float buf[2] = {};
        AudioBufferList abl{};
        abl.mNumberBuffers = 1;
        abl.mBuffers[0].mNumberChannels = 2;
        abl.mBuffers[0].mDataByteSize = sizeof(buf);
        abl.mBuffers[0].mData = buf;
        AudioUnitRenderActionFlags flags = 0;
        AudioTimeStamp ts{};
        (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, 1, &abl);
    };
    renderOnce();

    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float resumeGain = 1.0f;
    std::memcpy(resume.payload, &resumeGain, sizeof(resumeGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 0.25f;
    hw.pcmGain = 1.0f;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 3;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);
    renderOnce();

    QuantapDACVolumeRequest swMute{};
    swMute.mode = quantapDACVolumeSoftware;
    swMute.muted = 1;
    swMute.pcmGain = 1.0f;
    swMute.stages = 1;
    QuantapControlCommand volCmd{};
    volCmd.kind = quantapControlCommandDACSetVolume;
    volCmd.token = 4;
    std::memcpy(volCmd.payload, &swMute, sizeof(swMute));
    QUANTAP_NATIVE_EXPECT(loop.post(volCmd));
    loop.pump(UINT32_MAX);

    const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, quantapDACHandoffPhaseRunning);

    renderOnce();
    for (int step = 0; step < 4; ++step) {
        const uint64_t due = loop.dac().nextDueNs();
        if (due == UINT64_MAX) break;
        if (due > clock.nowNs()) {
            clock.advance(due - clock.nowNs());
        }
        loop.pump(UINT32_MAX);
    }
    const QuantapDACControlSnapshot doneSnap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT(doneSnap.handoffPhase != quantapDACHandoffPhaseRunning);
    QUANTAP_NATIVE_EXPECT(doneSnap.doneTicket >= 4u);
    quantap_dac_deadline_release(deadline);
}

void testSoftwareToUSBHandoffAfterEnterSilentStaysSilentThenFadesToUnity() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, 0.f);
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(4096);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), 48000.0, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 1;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    if (!loop.post(bind)) quantap_dac_deadline_release(deadline);
    loop.pump(UINT32_MAX);

    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float holdGain = 0.004f;
    std::memcpy(resume.payload, &holdGain, sizeof(holdGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    loop.pump(UINT32_MAX);

    QuantapControlCommand silentCmd{};
    silentCmd.kind = quantapControlCommandDACEnterSilent;
    silentCmd.token = 3;
    QUANTAP_NATIVE_EXPECT(loop.post(silentCmd));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 0.20f;
    hw.pcmGain = holdGain;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 4;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    QuantapControlCommand resumeUSB{};
    resumeUSB.kind = quantapControlCommandDACResume;
    resumeUSB.token = 5;
    std::memcpy(resumeUSB.payload, &holdGain, sizeof(holdGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resumeUSB));
    loop.pump(UINT32_MAX);

    int accepting = 0;
    float posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT(posted > 0.003f);
    QUANTAP_NATIVE_EXPECT(posted < 0.005f);

    const uint64_t due = loop.dac().nextDueNs();
    QUANTAP_NATIVE_EXPECT(due != UINT64_MAX);
    if (due > clock.nowNs()) {
        clock.advance(due - clock.nowNs());
    }
    loop.pump(UINT32_MAX);

    const uint8_t silence[64] = {};
    (void)quantap_pcm_ring_storage_write(ring, silence, sizeof(silence));
    uint8_t buf[64] = {};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = sizeof(buf);
    abl.mBuffers[0].mData = buf;
    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp ts{};
    (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, 1, &abl);

    float fadeTo = 0.f;
    int fadeFramesLeft = 0;
    quantap_dac_deadline_gain_snapshot(deadline, nullptr, &fadeTo, nullptr, nullptr, &fadeFramesLeft);
    QUANTAP_NATIVE_EXPECT(fadeTo > 0.99f);
    QUANTAP_NATIVE_EXPECT(fadeFramesLeft > 0);
    quantap_dac_deadline_release(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testQuietHoldPCMReleaseFadesToUnity() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, 0.f);
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapPCMRing* ring = quantap_pcm_ring_storage_create(4096);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(
        deadline, quantap_pcm_ring_storage_raw(ring), 48000.0, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 1;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    if (!loop.post(bind)) quantap_dac_deadline_release(deadline);
    loop.pump(UINT32_MAX);

    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float holdGain = 0.1f;
    std::memcpy(resume.payload, &holdGain, sizeof(holdGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 0.25f;
    hw.pcmGain = holdGain;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 3;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);

    int accepting = 0;
    float posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT(posted > 0.09f);
    QUANTAP_NATIVE_EXPECT(posted < 0.11f);

    const uint64_t due = loop.dac().nextDueNs();
    QUANTAP_NATIVE_EXPECT(due != UINT64_MAX);
    if (due > clock.nowNs()) {
        clock.advance(due - clock.nowNs());
    }
    loop.pump(UINT32_MAX);

    const uint8_t silence[64] = {};
    (void)quantap_pcm_ring_storage_write(ring, silence, sizeof(silence));
    uint8_t buf[64] = {};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = sizeof(buf);
    abl.mBuffers[0].mData = buf;
    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp ts{};
    (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, 1, &abl);

    float fadeTo = 0.f;
    int fadeFramesLeft = 0;
    quantap_dac_deadline_gain_snapshot(deadline, nullptr, &fadeTo, nullptr, nullptr, &fadeFramesLeft);
    QUANTAP_NATIVE_EXPECT(fadeTo > 0.99f);
    QUANTAP_NATIVE_EXPECT(fadeFramesLeft > 0);
    quantap_dac_deadline_release(deadline);
    quantap_pcm_ring_storage_destroy(ring);
}

void testUSBToSoftwareAfterEnterSilentDefersUnityUntilRendered() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, 0.f);
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(deadline, nullptr, 48000.0, 2, 8, 0, 4, 32, 1, 1, 1, 0);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 1;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    if (!loop.post(bind)) quantap_dac_deadline_release(deadline);
    loop.pump(UINT32_MAX);

    auto renderFrames = [&](UInt32 frames) {
        std::vector<float> buf(static_cast<size_t>(frames) * 2u, 0.f);
        AudioBufferList abl{};
        abl.mNumberBuffers = 1;
        abl.mBuffers[0].mNumberChannels = 2;
        abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(buf.size() * sizeof(float));
        abl.mBuffers[0].mData = buf.data();
        AudioUnitRenderActionFlags flags = 0;
        AudioTimeStamp ts{};
        (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, frames, &abl);
    };
    renderFrames(1);

    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float unityGain = 1.0f;
    std::memcpy(resume.payload, &unityGain, sizeof(unityGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 0.20f;
    hw.pcmGain = 1.0f;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 3;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);
    renderFrames(1);

    QuantapControlCommand silentCmd{};
    silentCmd.kind = quantapControlCommandDACEnterSilent;
    silentCmd.token = 4;
    QUANTAP_NATIVE_EXPECT(loop.post(silentCmd));

    QuantapDACVolumeRequest sw{};
    sw.mode = quantapDACVolumeSoftware;
    sw.pcmGain = 0.002f;
    sw.stages = 1;
    QuantapControlCommand swCmd{};
    swCmd.kind = quantapControlCommandDACHandoff;
    swCmd.token = 5;
    std::memcpy(swCmd.payload, &sw, sizeof(sw));
    QUANTAP_NATIVE_EXPECT(loop.post(swCmd));

    QuantapControlCommand resumeSW{};
    resumeSW.kind = quantapControlCommandDACResume;
    resumeSW.token = 6;
    std::memcpy(resumeSW.payload, &sw.pcmGain, sizeof(sw.pcmGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resumeSW));
    loop.pump(UINT32_MAX);

    const QuantapDACControlSnapshot beforeRender = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(beforeRender.analogParkedAtUnity, 0);
    QUANTAP_NATIVE_EXPECT_EQ(beforeRender.handoffPhase, quantapDACHandoffPhaseRunning);

    renderFrames(1024);
    for (int step = 0; step < 4; ++step) {
        const uint64_t due = loop.dac().nextDueNs();
        if (due == UINT64_MAX) break;
        if (due > clock.nowNs()) {
            clock.advance(due - clock.nowNs());
        }
        loop.pump(UINT32_MAX);
    }
    const QuantapDACControlSnapshot afterRender = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(afterRender.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT(afterRender.handoffPhase != quantapDACHandoffPhaseRunning);
    quantap_dac_deadline_release(deadline);
}

void testRenderSequenceWrapsAcrossUInt32Max() {
    FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    quantap_dac_deadline_set_transport(deadline, nullptr, kPCMRate48000, 2, 8, 1, 4, 32, 0, 1, 1, 0);

    deadline->postedSeq.store(UINT32_MAX, std::memory_order_relaxed);
    deadline->renderedSeq.store(UINT32_MAX, std::memory_order_relaxed);
    quantap_dac_deadline_snap_gain(deadline, 0.5f);
    uint32_t posted = 0;
    uint32_t rendered = 0;
    quantap_dac_deadline_rendered_seq(deadline, &posted, &rendered);
    QUANTAP_NATIVE_EXPECT_EQ(posted, 1u);

    auto renderFrames = [&](UInt32 frames) {
        std::vector<float> buf(static_cast<size_t>(frames) * 2u, 0.f);
        AudioBufferList abl{};
        abl.mNumberBuffers = 1;
        abl.mBuffers[0].mNumberChannels = 2;
        abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(buf.size() * sizeof(float));
        abl.mBuffers[0].mData = buf.data();
        AudioUnitRenderActionFlags flags = 0;
        AudioTimeStamp ts{};
        (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, frames, &abl);
    };

    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 1;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    loop.pump(UINT32_MAX);
    renderFrames(1);

    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float unityGain = 1.0f;
    std::memcpy(resume.payload, &unityGain, sizeof(unityGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.scalar = 0.20f;
    hw.pcmGain = 1.0f;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 3;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);
    renderFrames(1);

    deadline->postedSeq.store(UINT32_MAX, std::memory_order_relaxed);
    deadline->renderedSeq.store(UINT32_MAX, std::memory_order_relaxed);

    QuantapControlCommand silentCmd{};
    silentCmd.kind = quantapControlCommandDACEnterSilent;
    silentCmd.token = 4;
    QUANTAP_NATIVE_EXPECT(loop.post(silentCmd));

    QuantapDACVolumeRequest sw{};
    sw.mode = quantapDACVolumeSoftware;
    sw.pcmGain = 0.002f;
    sw.stages = 1;
    QuantapControlCommand swCmd{};
    swCmd.kind = quantapControlCommandDACHandoff;
    swCmd.token = 5;
    std::memcpy(swCmd.payload, &sw, sizeof(sw));
    QUANTAP_NATIVE_EXPECT(loop.post(swCmd));

    QuantapControlCommand resumeSW{};
    resumeSW.kind = quantapControlCommandDACResume;
    resumeSW.token = 6;
    std::memcpy(resumeSW.payload, &sw.pcmGain, sizeof(sw.pcmGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resumeSW));
    loop.pump(UINT32_MAX);

    quantap_dac_deadline_rendered_seq(deadline, &posted, &rendered);
    QUANTAP_NATIVE_EXPECT_EQ(posted, 3u);
    QUANTAP_NATIVE_EXPECT_EQ(rendered, UINT32_MAX);

    const QuantapDACControlSnapshot beforeRender = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(beforeRender.analogParkedAtUnity, 0);
    QUANTAP_NATIVE_EXPECT_EQ(beforeRender.handoffPhase, quantapDACHandoffPhaseRunning);

    renderFrames(1024);
    for (int step = 0; step < 4; ++step) {
        const uint64_t due = loop.dac().nextDueNs();
        if (due == UINT64_MAX) break;
        if (due > clock.nowNs()) {
            clock.advance(due - clock.nowNs());
        }
        loop.pump(UINT32_MAX);
    }
    const QuantapDACControlSnapshot afterRender = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(afterRender.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT(afterRender.handoffPhase != quantapDACHandoffPhaseRunning);
    quantap_dac_deadline_release(deadline);
}

void renderDoPOnce(QuantapDACDeadline* deadline, UInt32 frames = 4) {
    std::vector<uint8_t> buf(static_cast<size_t>(frames) * 6u, 0u);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(buf.size());
    abl.mBuffers[0].mData = buf.data();
    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp ts{};
    (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, frames, &abl);
}

QuantapDACVolumeRequest makeVolReq(int32_t mode, float pcmGain, float scalar) {
    QuantapDACVolumeRequest req{};
    req.mode = mode;
    req.pcmGain = pcmGain;
    req.scalar = scalar;
    req.rangeLoDb = -60.f;
    req.rangeHiDb = 0.f;
    req.stages = 1;
    return req;
}

void testDoPHandoffHardwareToSoftwareParksChipUnityAndUpdatesWatch() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, -18.f);
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(deadline, nullptr, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 90;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float resumeGain = 1.0f;
    std::memcpy(resume.payload, &resumeGain, sizeof(resumeGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    const QuantapDACVolumeRequest hw = makeVolReq(quantapDACVolumeHardware, 0.4f, 0.5f);
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 3;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);
    QUANTAP_NATIVE_EXPECT(hal.mVolumeWatchDirty != nullptr);

    const QuantapDACVolumeRequest sw = makeVolReq(quantapDACVolumeSoftware, 0.35f, 0.5f);
    QuantapControlCommand cmd{};
    cmd.kind = quantapControlCommandDACHandoff;
    cmd.token = 4;
    std::memcpy(cmd.payload, &sw, sizeof(sw));
    QUANTAP_NATIVE_EXPECT(loop.post(cmd));
    loop.pump(UINT32_MAX);

    float chipDb = -99.f;
    QUANTAP_NATIVE_EXPECT_EQ(hal.getFloat(90, 4, 2, 0, &chipDb), 0);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(chipDb, 0.0f);
    QUANTAP_NATIVE_EXPECT(hal.mVolumeWatchDirty == nullptr);
    const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, quantapDACHandoffPhaseIdle);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 1.0f);
    renderDoPOnce(deadline);
    float renderedGain = -1.f;
    quantap_dac_deadline_gain_snapshot(deadline, &renderedGain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(renderedGain, 1.0f);
    quantap_dac_deadline_release(deadline);
}

void testDoPHandoffSoftwareToHardwareAppliesChipVolumeAndBinarySnap() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, 0.f);
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(deadline, nullptr, 176400.0, 2, 6, 0, 3, 24, 0, 1, 1, quantapDACTransportPassDoP);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 90;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float resumeGain = 1.0f;
    std::memcpy(resume.payload, &resumeGain, sizeof(resumeGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    const QuantapDACVolumeRequest hw = makeVolReq(quantapDACVolumeHardware, 0.4f, 0.5f);
    QuantapControlCommand cmd{};
    cmd.kind = quantapControlCommandDACHandoff;
    cmd.token = 3;
    std::memcpy(cmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(cmd));
    loop.pump(UINT32_MAX);

    float chipDb = 99.f;
    QUANTAP_NATIVE_EXPECT_EQ(hal.getFloat(90, 4, 2, 0, &chipDb), 0);
    QUANTAP_NATIVE_EXPECT(chipDb < -1.0f);
    const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogOwned, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.analogParkedAtUnity, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.chipDbValid, 1);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.chipDb, chipDb);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 1.0f);
    renderDoPOnce(deadline);
    float renderedGain = -1.f;
    quantap_dac_deadline_gain_snapshot(deadline, &renderedGain, nullptr, nullptr, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(renderedGain, 1.0f);
    quantap_dac_deadline_release(deadline);
}

void testMidHandoffDoPActivationAbortsSteppingInServiceHandoff() {
    FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0] = QuantapVolumeTarget{90, 2, 0, 3, 4};
    hal.setFloat(90, 4, 2, 0, -12.f);
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    quantap_dac_deadline_set_transport(deadline, nullptr, 48000.0, 2, 8, 1, 4, 32, 0, 1, 1, 0);
    QuantapControlCommand bind{};
    bind.kind = quantapControlCommandDACBind;
    bind.token = 1;
    bind.device = 90;
    quantap_dac_deadline_retain(deadline);
    std::memcpy(bind.payload, &deadline, sizeof(QuantapDACDeadline*));
    QUANTAP_NATIVE_EXPECT(loop.post(bind));
    loop.pump(UINT32_MAX);

    auto renderPCMOnce = [&]() {
        float buf[2] = {};
        AudioBufferList abl{};
        abl.mNumberBuffers = 1;
        abl.mBuffers[0].mNumberChannels = 2;
        abl.mBuffers[0].mDataByteSize = sizeof(buf);
        abl.mBuffers[0].mData = buf;
        AudioUnitRenderActionFlags flags = 0;
        AudioTimeStamp ts{};
        (void)quantapLocalDACRenderCallback()(deadline, &flags, &ts, 0, 1, &abl);
    };
    renderPCMOnce();
    QuantapControlCommand resume{};
    resume.kind = quantapControlCommandDACResume;
    resume.token = 2;
    const float resumeGain = 1.0f;
    std::memcpy(resume.payload, &resumeGain, sizeof(resumeGain));
    QUANTAP_NATIVE_EXPECT(loop.post(resume));
    const QuantapDACVolumeRequest hw = makeVolReq(quantapDACVolumeHardware, 1.0f, 0.25f);
    QuantapControlCommand hwCmd{};
    hwCmd.kind = quantapControlCommandDACHandoff;
    hwCmd.token = 3;
    std::memcpy(hwCmd.payload, &hw, sizeof(hw));
    QUANTAP_NATIVE_EXPECT(loop.post(hwCmd));
    loop.pump(UINT32_MAX);
    renderPCMOnce();

    // Start PCM hardware->software handoff so it parks in kAwaitingUnityAck.
    const QuantapDACVolumeRequest sw = makeVolReq(quantapDACVolumeSoftware, 0.3f, 0.f);
    QuantapControlCommand swCmd{};
    swCmd.kind = quantapControlCommandDACHandoff;
    swCmd.token = 4;
    std::memcpy(swCmd.payload, &sw, sizeof(sw));
    QUANTAP_NATIVE_EXPECT(loop.post(swCmd));
    loop.pump(UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().readSnapshot().handoffPhase, quantapDACHandoffPhaseRunning);

    quantap::dac::setUSBPassthrough(deadline, quantapDACTransportPassDoP);
    renderDoPOnce(deadline);
    const uint64_t due = loop.dac().nextDueNs();
    if (due != UINT64_MAX && due > clock.nowNs()) clock.advance(due - clock.nowNs());
    loop.pump(UINT32_MAX);

    const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.handoffPhase, quantapDACHandoffPhaseIdle);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 1.0f);
    QUANTAP_NATIVE_EXPECT(snap.doneTicket >= 4u);
    quantap_dac_deadline_release(deadline);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DACControlHandoffPolicyTests) {
    testHandoffAdvancesPollDueAndAbortsOnPersistentHALError();
    testSilentSoftwareHandoffParksUnityImmediately();
    testMutedHardwareToSoftwareWhilePlayingDefersUnity();
    testSoftwareToUSBHandoffAfterEnterSilentStaysSilentThenFadesToUnity();
    testQuietHoldPCMReleaseFadesToUnity();
    testUSBToSoftwareAfterEnterSilentDefersUnityUntilRendered();
    testRenderSequenceWrapsAcrossUInt32Max();
    testDoPHandoffHardwareToSoftwareParksChipUnityAndUpdatesWatch();
    testDoPHandoffSoftwareToHardwareAppliesChipVolumeAndBinarySnap();
    testMidHandoffDoPActivationAbortsSteppingInServiceHandoff();
}
