#include "AudioDeadlinePolicy.h"
#include "DACAUHALBridge.h"
#include "Control.h"
#include "LockFreePCMRingBuffer.hpp"
#include "PCMRingBridge.h"
#include "PlayPathFacts.h"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "SourceToSinkChrome.hpp"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkPostLockSeek.hpp"
#include "TapPath.h"
#include "TapPathInternal.hpp"
#include "DACDeadlineInternal.hpp"
#include "SessionExecutionPlayPath.h"
#include "GridHuntListen.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "StartIngestExecutionBridge.h"
#include "MixHALBridge.h"
#include "SourceToSinkInternalHAL.hpp"

namespace {

void testVirtualSettingsDoesNotArmHAL() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapControlSessionPayload settings{};
    settings.op = quantapControlSessionSettings;
    settings.dspOn = 1;
    settings.endpointRate = 96000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &settings), 1);
    quantap_control_pump(control, 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_busy(control), 0);
    QuantapControlSnapshot snap{};
    quantap_control_read_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionStreaming, 0);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionDSPOn, 1);
    quantap_control_destroy(control);
}

void testVirtualStartSettlesWithoutHAL() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapControlSessionPayload start{};
    start.op = quantapControlSessionStart;
    start.dspOn = 1;
    start.endpointRate = kPCMRate48000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &start), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_busy(control), 1);
    for (int i = 0; i < 8 && quantap_source_to_sink_busy(control) != 0; ++i) {
        quantap_control_pump(control, 8);
    }
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_busy(control), 0);
    QuantapControlSnapshot snap{};
    quantap_control_read_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionStreaming, 1);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionDSPOn, 1);

    QuantapControlSessionPayload stop{};
    stop.op = quantapControlSessionStop;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &stop), 1);
    quantap_control_pump(control, 8);
    quantap_control_read_snapshot(control, &snap);
    QUANTAP_NATIVE_EXPECT_EQ(snap.sessionStreaming, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_busy(control), 0);
    quantap_control_destroy(control);
}

void testSourceChromeEmptyWithoutSlot() {
    QuantapSourceToSinkSourceChrome chrome{};
    chrome.rate = 1234;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_copy_source_chrome(&chrome), 0);
    QUANTAP_NATIVE_EXPECT_EQ(chrome.rate, 1234);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_copy_source_chrome(nullptr), 0);
}

void testMusicPlayingNudgeEmptyWithoutSlot() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_note_music_playing(), 0);
}

void testHuntEgressOpensBeforeDACUnmuteContract() {
    QuantapGridHunt* hunt = quantap_grid_hunt_create();
    QUANTAP_NATIVE_EXPECT(hunt != nullptr);
    quantap_grid_hunt_apply_set_proven_rate(hunt, kPCMRate44100);
    quantap_grid_hunt_apply_open_egress(hunt);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_audio_hunt_egress_gated(), 0);
    quantap_grid_hunt_destroy(hunt);
}

void testDSPEgressDeadlineAlignedHigh() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_egress_deadline_aligned_high(8, 24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_egress_deadline_aligned_high(6, 24), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_egress_deadline_aligned_high(8, 32), 0);
}

void testSourcesinkRendererCeilingForMixL() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_renderer_ceiling_bits(16, 16), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_renderer_ceiling_bits(24, 2), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_renderer_ceiling_bits(16, 1), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_dsp_publish_rate_hz(kPCMRate44100), kPCMRate44100);
    QUANTAP_NATIVE_EXPECT(quantap_sourcesink_dsp_publish_rate_hz(kPCMRate44100) != kPCMRate705600);
}

void testDSPEgressRingBpfMatchesPackedDepth() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_egress_ring_bytes_per_frame(16, 32, 24), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_egress_ring_bytes_per_frame(24, 32, 24), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_egress_ring_bytes_per_frame(16, 16, 16), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_endpoint_container_bytes(16), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_endpoint_container_bytes(24), 3);
}

void testSourcesinkParkLeadAfterMixLTeardown() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_dac_egress_lead_frames(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_dac_egress_lead_frames(0), quantap_play_path_dac_egress_lead_frames(0));
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_prepare_transport(0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_listen_may_prepare_transport(1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_may_reset_preroll(0, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_may_reset_preroll(0, 100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_may_reset_preroll(1, 0), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_may_reset_preroll(1, 100), 0);
}

void testOpenClientUsesTheRateAfterDSPConfigure() {
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_open_client_hz(96000.0, 768000.0), 768000.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_open_client_hz(96000.0, 96000.0), 96000.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_open_client_hz(96000.0, 0.0), 96000.0);
    QUANTAP_NATIVE_EXPECT_NEAR(quantap_sourcesink_open_client_hz(0.0, 0.0), quantap_pcm_min_rate());
}

void testSourcesinkParkPlayRingBpf() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_play_ring_bytes_per_frame(16, 16), 4);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_play_ring_bytes_per_frame(24, 24), 8);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_ring_container_bytes(16, 16), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_egress_multiplier(0, 16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_egress_multiplier(1, 16), 16);
}

void testMaySetMixForControlUnboundSteady() {
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_may_set_mix_for_control(control), 0);
    quantap_control_destroy(control);
}

void testCopySourceChromeUsesPublishedPlayPathControl() {
    quantap_play_path_clear();
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
    QuantapControlSessionPayload start{};
    start.op = quantapControlSessionStart;
    start.endpointRate = kPCMRate44100;
    quantap_control_post_session(control, &start);
    quantap_control_pump(control, 8);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.control = control;
    quantap_play_path_publish(&bindings);
    QuantapSourceToSinkSourceChrome chrome{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_copy_source_chrome(&chrome), 1);
    QUANTAP_NATIVE_EXPECT(chrome.cadenceExpectedHz == kPCMRate44100);
    if (chrome.ioCallbacks == 0 || chrome.ioArmed == 0) {
        QUANTAP_NATIVE_EXPECT_EQ(chrome.noData, 1);
        QUANTAP_NATIVE_EXPECT_EQ(chrome.zeroData, 0);
        QUANTAP_NATIVE_EXPECT(chrome.cadenceMeasuredHz == 0.0);
    } else {
        QUANTAP_NATIVE_EXPECT_EQ(chrome.noData != 0 && chrome.zeroData != 0, false);
    }
    quantap_play_path_clear();
    QuantapControlSessionPayload stop{};
    stop.op = quantapControlSessionStop;
    quantap_control_post_session(control, &stop);
    quantap_control_pump(control, 8);
    quantap_control_destroy(control);
}

void testLaunchHijackUsesPublishedPlayPathControl() {
    quantap_play_path_clear();
    QuantapControl* virtualControl = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapControlSessionPayload virtualStart{};
    virtualStart.op = quantapControlSessionStart;
    virtualStart.endpointRate = kPCMRate44100;
    quantap_control_post_session(virtualControl, &virtualStart);
    quantap_control_pump(virtualControl, 8);
    QuantapControl* steadyControl = quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
    QuantapControlSessionPayload steadyStart{};
    steadyStart.op = quantapControlSessionStart;
    steadyStart.endpointRate = kPCMRate48000;
    steadyStart.outputDevice = 1;
    quantap_control_post_session(steadyControl, &steadyStart);
    quantap_control_pump(steadyControl, 8);
    // `live()` is the first claimed slot (virtual, no Local DAC), so the host may route launch.
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_swift_routes_launch_hijack(), 1);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.control = steadyControl;
    quantap_play_path_publish(&bindings);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_swift_routes_launch_hijack(), 0);
    quantap_play_path_clear();
    QuantapControlSessionPayload stop{};
    stop.op = quantapControlSessionStop;
    quantap_control_post_session(steadyControl, &stop);
    quantap_control_pump(steadyControl, 8);
    quantap_control_destroy(steadyControl);
    quantap_control_destroy(virtualControl);
}

} // namespace

int runSourceToSinkPipelinePolicyTests();
int runSourceToSinkLiveRunPolicyTests();

int runSourceToSinkPolicyTestsMore();

QUANTAP_NATIVE_TEST(SourceToSinkPolicyTests) {
    const int before = quantap::native_test::failureCount();
    testVirtualSettingsDoesNotArmHAL();
    testVirtualStartSettlesWithoutHAL();
    testMaySetMixForControlUnboundSteady();
    testCopySourceChromeUsesPublishedPlayPathControl();
    testLaunchHijackUsesPublishedPlayPathControl();
    testSourceChromeEmptyWithoutSlot();
    testMusicPlayingNudgeEmptyWithoutSlot();
    testHuntEgressOpensBeforeDACUnmuteContract();
    testDSPEgressDeadlineAlignedHigh();
    testSourcesinkRendererCeilingForMixL();
    testDSPEgressRingBpfMatchesPackedDepth();
    testSourcesinkParkLeadAfterMixLTeardown();
    testOpenClientUsesTheRateAfterDSPConfigure();
    testSourcesinkParkPlayRingBpf();
    const int belt = runSourceToSinkPipelinePolicyTests() + runSourceToSinkLiveRunPolicyTests();
    const int after = quantap::native_test::failureCount();
    if (runSourceToSinkPolicyTestsMore() != 0) return 1;
    return (after - before) + belt;
}

namespace more_section {

namespace {

void testTakeVUPeaksUsesPublishedPlayPathControl() {
    quantap_play_path_clear();
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
    QuantapControlSessionPayload start{};
    start.op = quantapControlSessionStart;
    start.endpointRate = kPCMRate48000;
    quantap_control_post_session(control, &start);
    quantap_control_pump(control, 8);
    QuantapSessionExecutionPlayBindings bindings{};
    bindings.control = control;
    quantap_play_path_publish(&bindings);
    float tapL = 0.f;
    float tapR = 0.f;
    float dspL = 0.f;
    float dspR = 0.f;
    int32_t dspOn = -1;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_source_to_sink_take_vu_peaks(&tapL, &tapR, &dspL, &dspR, &dspOn), 1);
    QUANTAP_NATIVE_EXPECT_EQ(dspOn, 0);
    quantap_play_path_clear();
    QuantapControlSessionPayload stop{};
    stop.op = quantapControlSessionStop;
    quantap_control_post_session(control, &stop);
    quantap_control_pump(control, 8);
    quantap_control_destroy(control);
}

void testHuntMayConfigureDSPOnStart() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_hunt_may_configure_dsp(1, 1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_hunt_may_configure_dsp(1, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_hunt_may_configure_dsp(0, 1), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_hunt_may_configure_dsp(0, 0), 0);
}

void testDSPIngressCeilingCoversTheStartGate() {
    // 96 kHz hop-2: a 64 KB TAP cap sits under the DSP lead gate and never starts.
    const int lead = quantap_dsp_run_ingress_preroll_frames(96000.0);
    const int block = 4096;
    const int bpf = 8;
    const int gate = (lead + block) * bpf;
    const int ceiling = quantap_sourcesink_dsp_ingress_ceiling_bytes(lead, block, bpf);
    QUANTAP_NATIVE_EXPECT(lead > 0);
    QUANTAP_NATIVE_EXPECT(ceiling >= gate);
    QUANTAP_NATIVE_EXPECT(
        ceiling >= quantap_ring_consumer_floor_frames(lead, block) * bpf);
    QUANTAP_NATIVE_EXPECT(ceiling >= 65536);
}

void testDACKeepsOneOutputBlockUnread() {
    const int source = quantapDSPSourceBlockFrames;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_play_block_lead_frames(0, 1), source);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_play_block_lead_frames(source, 1), source);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_play_block_lead_frames(source, 16), source * 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_play_block_lead_frames(-1, 16), source * 16);
    QUANTAP_NATIVE_EXPECT_EQ(dacReadLeadFrames(0, 768000.0, 4096), source);
    QUANTAP_NATIVE_EXPECT_EQ(dacReadLeadFrames(source * 16, 705600.0, 512), source * 16);
    QUANTAP_NATIVE_EXPECT(dacReadLeadFrames(-1, kPCMRate44100, 512) >= playDelayLeadFrames(kPCMRate44100, 512));
    const int bpf = 8;
    for (int block : {512, source}) {
        const int lead = quantap_dac_play_block_lead_frames(block, 16);
        const int one = lead * bpf;
        const int playable = one * quantapDACEgressPlayableBlocks;
        const int listen = quantap_sourcesink_listen_min_egress_bytes(16, bpf);
        const int ceiling = quantap_sourcesink_dsp_egress_ring_ceiling_bytes(16, bpf, block, kPCMRate48000);
        QUANTAP_NATIVE_EXPECT_EQ(lead, block * 16);
        QUANTAP_NATIVE_EXPECT_EQ(ceiling, listen + playable + one);
        QUANTAP_NATIVE_EXPECT(ceiling < quantap::sourcesink::kRingBytes);
    }
    struct HighRateRow {
        double rate;
        int mult;
        int rateScale;
    };
    for (const auto& row : {HighRateRow{kPCMRate96000, 8, 2}, HighRateRow{kPCMRate192000, 4, 4}}) {
        const int lead = quantap_dac_play_block_lead_frames(source, row.mult);
        const int one = lead * bpf;
        const int playable = one * quantapDACEgressPlayableBlocks * row.rateScale;
        const int listen = quantap_sourcesink_listen_min_egress_bytes(row.mult, bpf);
        const int ceiling = quantap_sourcesink_dsp_egress_ring_ceiling_bytes(row.mult, bpf, source, row.rate);
        QUANTAP_NATIVE_EXPECT_EQ(ceiling, listen + playable + one);
        QUANTAP_NATIVE_EXPECT(ceiling < quantap::sourcesink::kRingBytes);
    }
}

void testSourceChromeCadenceAndDataStates() {
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    quantap::sourcesink::Slot slot{};
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    quantap::sourcesink::storeHALPointer(&slot, &quantap::sourcesink::HAL::path, path);
    slot.hal.tap = 1;
    slot.hal.ioArmed = 0;
    QuantapSourceToSinkSourceChrome out{};
    quantap::sourcesink::fillSourceDisplay(&slot, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.noData, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.zeroData, 0);
    slot.hal.ioArmed = 1;
    out = {};
    quantap::sourcesink::fillSourceDisplay(&slot, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.noData, 1);
    TapIOHealthStages stages{};
    postSideHealth(path, 64, kPCMRate48000, stages, 1);
    noteZeroRun(path, 0.f, 0.f, 64);
    slot.hal.cadenceWord = static_cast<uint64_t>(48000ULL * 1000ULL) & quantap::sourcesink::kCadenceMilliMask;
    out = {};
    quantap::sourcesink::fillSourceDisplay(&slot, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.noData, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.zeroData, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.cadenceLost, 0);
    QUANTAP_NATIVE_EXPECT(out.cadenceMeasuredHz == kPCMRate48000);
    QUANTAP_NATIVE_EXPECT(out.cadenceExpectedHz == kPCMRate44100);
    postSideHealth(path, 64, kPCMRate48000, stages, 1);
    noteZeroRun(path, 0.25f, 0.f, 64);
    out = {};
    quantap::sourcesink::fillSourceDisplay(&slot, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.noData, 0);
    QUANTAP_NATIVE_EXPECT_EQ(out.zeroData, 0);
    slot.chromeLastCallbackNs = 1;
    out = {};
    quantap::sourcesink::fillSourceDisplay(&slot, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.cadenceLost, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.noData, 1);
    QUANTAP_NATIVE_EXPECT(out.cadenceMeasuredHz == 0.0);
    postSideHealth(path, 64, kPCMRate48000, stages, 1);
    slot.hal.cadenceWord |= quantap::sourcesink::kCadenceLostBit;
    out = {};
    quantap::sourcesink::fillSourceDisplay(&slot, &out);
    QUANTAP_NATIVE_EXPECT_EQ(out.cadenceLost, 1);
    QUANTAP_NATIVE_EXPECT_EQ(out.noData, 1);
    QUANTAP_NATIVE_EXPECT(out.cadenceMeasuredHz == 0.0);
    quantap_tap_path_destroy(path);
}

} // namespace

void testPauseHoldReopensAtSameLockOnly() {
    using quantap::sourcesink::Job;
    quantap::sourcesink::Slot slot{};
    int deadlineTag = 0;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::slotLoopState(&slot).job = Job::kArmed;
    slot.hal.unitRunning = 1;
    slot.hal.deadline = reinterpret_cast<QuantapDACDeadline*>(&deadlineTag);
    slot.facts.lockedHz = kPCMRate44100;
    QuantapGridHuntDecision last{};
    last.action = quantapGridHuntActionWait;
    last.mayPlay = 1;
    last.candidateHz = kPCMRate44100;
    const auto reopens = [&](int gated, double audioLocked) {
        return quantap::sourcesink::halPauseHoldMayReopen(&slot, last, gated, audioLocked);
    };
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), true);
    QUANTAP_NATIVE_EXPECT_EQ(reopens(0, kPCMRate44100), false);
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, 0.0), false);
    last.mayPlay = 0;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), false);
    last.mayPlay = 1;
    last.candidateHz = kPCMRate48000;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), false);
    last.candidateHz = kPCMRate44100;
    quantap::sourcesink::slotLoopState(&slot).job = Job::kStart;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), false);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kMonitor;
    quantap::sourcesink::slotLoopState(&slot).playing = 0;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), false);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), true);
    slot.hal.unitRunning = 0;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), true);
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 0;
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 3;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), true);
    quantap::sourcesink::musicState(&slot).listenEgressPolls = 0;
    QUANTAP_NATIVE_EXPECT_EQ(reopens(1, kPCMRate44100), false);
    slot.hal.unitRunning = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halPauseHoldDefersDAC(&slot), false);
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseHuntFoundRate;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halPauseHoldDefersDAC(&slot), true);
    quantap::sourcesink::musicState(&slot).playFromZeroCause = quantapPlayFromZeroCauseNone;
    quantap::sourcesink::musicState(&slot).postLockSpliceStep = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halPauseHoldDefersDAC(&slot), true);
    quantap::sourcesink::musicState(&slot).postLockSpliceStep = 0;
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halPauseHoldDefersDAC(&slot), true);
    quantap::sourcesink::musicState(&slot).liveRateHandoff = 0;
    int fakeUnit = 0;
    quantap::sourcesink::Slot spliceSlot{};
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::sourcesink::halPostLockSpliceNeedsBringUp(&spliceSlot, kPCMRate705600), false);
    spliceSlot.hal.unit = reinterpret_cast<AudioUnit>(&fakeUnit);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::sourcesink::halPostLockSpliceNeedsBringUp(&spliceSlot, kPCMRate705600), true);
    spliceSlot.hal.unitRunning = 1;
    spliceSlot.hal.clientHz = kPCMRate768000;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::sourcesink::halPostLockSpliceNeedsBringUp(&spliceSlot, kPCMRate705600), true);
    spliceSlot.hal.clientHz = kPCMRate705600;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::sourcesink::halPostLockSpliceNeedsBringUp(&spliceSlot, kPCMRate705600), false);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap::sourcesink::halPostLockSpliceNeedsBringUp(&spliceSlot, 0.0), false);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_endpoint_bits(16, 24), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_endpoint_bits(16, 32), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_endpoint_bits(16, 0), 16);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_endpoint_bits(24, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_endpoint_bits(0, 0), 24);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_endpoint_bits_ready(16), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_endpoint_bits_ready(24), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_endpoint_bits_ready(0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_endpoint_bits_ready(32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_endpoint_bits_ready(8), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_open_ring_holds(1, 94208, 98304, 4096), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_open_ring_holds(1, 100, 98304, 4096), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_listen_open_ring_holds(0, 98304, 98304, 4096), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_physical_rate_lags(0, 10, 1, kPCMRate48000, kPCMRate44100), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_physical_rate_lags(10, 10, 1, kPCMRate48000, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_physical_rate_lags(0, 10, 1, kPCMRate44100, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_physical_rate_lags(0, 10, 0, 0.0, kPCMRate44100), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_go_live_cadence(0, 0, 1, 0, 4), quantapMixCadenceWaitComplete);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_go_live_cadence(0, 0, 0, 0, 4), quantapMixCadenceWaitKeepWaiting);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_sourcesink_go_live_cadence(0, 0, 0, 4, 4), quantapMixCadenceWaitComplete);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_park_endpoint_bits(32, 0), 24);
}

void testDACChromePlayingClearsOnStopWhileUnitRemains() {
    quantap::sourcesink::Slot slot{};
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.hal.unit = reinterpret_cast<AudioUnit>(1);
    slot.hal.output = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dacChromeUnitAttached(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dacChromeSessionPlaying(slot), 1);
    quantap::sourcesink::slotLoopState(&slot).playing = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dacChromeUnitAttached(slot), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dacChromeSessionPlaying(slot), 0);
}

void testRefreshDoesNotBindMixToTheDAC() {
    static constexpr uint32_t kSpeakers[] = {9001u, 9002u, 9003u};
    for (uint32_t speaker : kSpeakers) {
        for (double held : kPCMRates) {
            quantap_mix_hal_test_enable(1);
            QUANTAP_NATIVE_EXPECT_EQ(quantap_mix_hal_test_set(speaker, held), noErr);
            quantap_mix_hal_test_set_name(speaker, "MacBook Speakers");
            quantap::sourcesink::Slot slot{};
            slot.settings.outputDevice = speaker;
            slot.hal.output = speaker;
            slot.hal.mixDevice = 41;
            slot.hal.mixHz = held;
            quantap::sourcesink::halRefresh(&slot);
            QUANTAP_NATIVE_EXPECT_EQ(slot.hal.mixDevice, 0u);
            QUANTAP_NATIVE_EXPECT_NEAR(slot.hal.mixHz, 0.0);
            quantap_mix_hal_test_enable(0);
        }
    }
}

void testHandleScopedQueriesReturnZeroWhenNullOrUnclaimed() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(nullptr), 0);
    QUANTAP_NATIVE_EXPECT(quantap_source_to_sink_copy_deadline_for(nullptr) == nullptr);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_sourcesink_is_playing_for(control), 0);
    QUANTAP_NATIVE_EXPECT(quantap_source_to_sink_copy_deadline_for(control) == nullptr);
    quantap_control_destroy(control);
}

void testUpstreamSourceSwitchResetsBoundary() {
    using namespace quantap::sourcesink;
    Slot slot{};
    slot.hal.egressRing = quantap_pcm_ring_storage_create(4096);
    auto* raw = static_cast<LockFreePCMRingBuffer*>(quantap_pcm_ring_storage_raw(slot.hal.egressRing));
    QUANTAP_NATIVE_EXPECT_EQ(raw->admitGeneration(48), 0);
    slot.facts.lockedHz = 96000.0;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    slot.vuPeakL = 0.75f;
    slot.vuPeakR = 0.50f;
    slot.vuEmptyL = 3;
    slot.vuEmptyR = 2;
    quantap::sourcesink::setPendingKick(&slot, 1);
    quantap::sourcesink::slotLoopState(&slot).pendingMonitor = 1;
    slot.busy.store(1, std::memory_order_release);

    halSetUpstreamSource(&slot, UpstreamSource::kFile);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(slotUpstreamSource(&slot)), static_cast<int>(UpstreamSource::kFile));
    QUANTAP_NATIVE_EXPECT_EQ(raw->admittedGeneration(), (uint32_t)0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).playing, 0);
    QUANTAP_NATIVE_EXPECT_NEAR(static_cast<double>(slot.vuPeakL), 0.0);
    QUANTAP_NATIVE_EXPECT_NEAR(static_cast<double>(slot.vuPeakR), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.vuEmptyL, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.vuEmptyR, 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotPendingKick(&slot), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).pendingMonitor, 0);
    QUANTAP_NATIVE_EXPECT_EQ(slot.busy.load(std::memory_order_acquire), 0);

    QUANTAP_NATIVE_EXPECT_EQ(raw->admitGeneration(7), 0);
    slot.facts.lockedHz = 44100.0;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    halSetUpstreamSource(&slot, UpstreamSource::kMusicTap);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(slotUpstreamSource(&slot)), static_cast<int>(UpstreamSource::kMusicTap));
    QUANTAP_NATIVE_EXPECT_EQ(raw->admittedGeneration(), (uint32_t)0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).playing, 0);

    halSetUpstreamSource(&slot, UpstreamSource::kFile);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(slotUpstreamSource(&slot)), static_cast<int>(UpstreamSource::kFile));
    QUANTAP_NATIVE_EXPECT_EQ(raw->admittedGeneration(), (uint32_t)0);

    // Transition kFile -> kSyntheticTest resets boundary and preserves preferred source kFile.
    QUANTAP_NATIVE_EXPECT_EQ(raw->admitGeneration(19), 0);
    slot.facts.lockedHz = 192000.0;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    halSetUpstreamSource(&slot, UpstreamSource::kSyntheticTest);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(slotUpstreamSource(&slot)), static_cast<int>(UpstreamSource::kSyntheticTest));
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halPreferredUpstreamSource()), static_cast<int>(UpstreamSource::kFile));
    QUANTAP_NATIVE_EXPECT_EQ(raw->admittedGeneration(), (uint32_t)0);
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).playing, 0);

    // Transition kMusicTap -> kSyntheticTest -> kMusicTap preserves live downstream boundary for bit-exact injection.
    halSetUpstreamSource(&slot, UpstreamSource::kMusicTap);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halPreferredUpstreamSource()), static_cast<int>(UpstreamSource::kMusicTap));
    slot.facts.lockedHz = 96000.0;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    halSetUpstreamSource(&slot, UpstreamSource::kSyntheticTest);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(slotUpstreamSource(&slot)), static_cast<int>(UpstreamSource::kSyntheticTest));
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(halPreferredUpstreamSource()), static_cast<int>(UpstreamSource::kMusicTap));
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).playing, 1);

    halSetUpstreamSource(&slot, UpstreamSource::kMusicTap);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(slotUpstreamSource(&slot)), static_cast<int>(UpstreamSource::kMusicTap));
    QUANTAP_NATIVE_EXPECT_NEAR(slot.facts.lockedHz, 96000.0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).playing, 1);

    quantap_pcm_ring_storage_destroy(slot.hal.egressRing);
    slot.hal.egressRing = nullptr;
}

void testFileUpstreamBlocksMusicTapControl() {
    using namespace quantap::sourcesink;
    Slot slot{};
    halSetUpstreamSource(&slot, UpstreamSource::kFile);
    quantap::sourcesink::slotLoopState(&slot).job = Job::kMonitor;
    quantap::sourcesink::slotLoopState(&slot).pendingMonitor = 1;
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    monitorStep(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int>(quantap::sourcesink::slotLoopState(&slot).job), static_cast<int>(Job::kIdle));
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).pendingMonitor, 0);

    noteDeviceChangeStop(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(slot.resumeAfterDeviceChange.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::slotLoopState(&slot).playing, 0);
    QUANTAP_NATIVE_EXPECT_EQ(copyPublishedState(&slot).slotPlaying, 0);

    halSetUpstreamSource(&slot, UpstreamSource::kMusicTap);
}

void testFileUpstreamPreservesSettingsOnStaleControlSession() {
    using namespace quantap::sourcesink;
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QUANTAP_NATIVE_EXPECT(control != nullptr);
    Slot* slot = claim(control);
    QUANTAP_NATIVE_EXPECT(slot != nullptr);
    halSetUpstreamSource(slot, UpstreamSource::kFile);
    slot->settings.outputDevice = 42;
    slot->settings.endpointBits = 24;
    slot->settings.dspOn = 1;
    slot->settings.multiplier = 8;

    QuantapControlSessionPayload stale{};
    stale.op = quantapControlSessionSettings;
    stale.outputDevice = 99;
    stale.endpointBits = 16;
    stale.dspOn = 0;
    stale.multiplier = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_control_post_session(control, &stale), 1);
    (void)quantap_control_pump(control, 8);

    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.outputDevice, (uint32_t)42);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.endpointBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.dspOn, 1);
    QUANTAP_NATIVE_EXPECT_EQ(slot->settings.multiplier, 8);

    halSetUpstreamSource(slot, UpstreamSource::kMusicTap);
    quantap_control_destroy(control);
}

int runSourceToSinkPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testTakeVUPeaksUsesPublishedPlayPathControl();
    testHuntMayConfigureDSPOnStart();
    testDSPIngressCeilingCoversTheStartGate();
    testDACKeepsOneOutputBlockUnread();
    testSourceChromeCadenceAndDataStates();
    testPauseHoldReopensAtSameLockOnly();
    testDACChromePlayingClearsOnStopWhileUnitRemains();
    testHandleScopedQueriesReturnZeroWhenNullOrUnclaimed();
    testRefreshDoesNotBindMixToTheDAC();
    testUpstreamSourceSwitchResetsBoundary();
    testFileUpstreamBlocksMusicTapControl();
    testFileUpstreamPreservesSettingsOnStaleControlSession();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runSourceToSinkPolicyTestsMore() { return more_section::runSourceToSinkPolicyTestsMore(); }
