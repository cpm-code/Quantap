#include "Control.h"
#include "DSPBlockXInternal.h"
#include "DACControl.h"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "NativeTestAssert.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternal.hpp"
#include "SourceToSinkAB.hpp"
#include "GridHuntListen.h"

#include <cstring>
#include <vector>

namespace SourceToSinkLiveRunPolicyTestsSupport {
using quantap::sourcesink::Slot;

inline void setDSPSlot(Slot& slot, int32_t pick, int32_t ceiling) {
    slot.settings.dspOn = 1;
    slot.settings.multiplier = 2;
    slot.settings.endpointBits = 16;
    slot.settings.dspOutputBits = pick;
    slot.settings.dspOutputCeilingBits = ceiling;
    slot.facts.confirmBits = 24;
}

} // namespace SourceToSinkLiveRunPolicyTestsSupport

#include "DACDeadline.h"
#include "TapPath.h"

namespace {
using namespace SourceToSinkLiveRunPolicyTestsSupport;

using quantap::sourcesink::Slot;

double runCeilingDb(const QuantapDSPRun* run) {
    const uint64_t bits = run->ceilingBits.load(std::memory_order_acquire);
    double db = 0;
    std::memcpy(&db, &bits, sizeof(db));
    return db;
}

void stageLive(Slot& slot, double ceilingDb, int32_t solo) {
    QuantapSourceToSinkLiveRun live{};
    live.limitCeilingDb = ceilingDb;
    live.soloDelta = solo;
    quantap::sourcesink::stageDSPState(&slot, nullptr, live);
}

void testUnstagedCeilingIsMinusOne() {
    const Slot slot{};
    QUANTAP_NATIVE_EXPECT_DBL(quantap::sourcesink::liveCeilingDb(&slot), -1.0);
}

void testLiveRunTakesStagedCeilingAndSolo() {
    Slot slot{};
    stageLive(slot, -0.3, 1);
    quantap::sourcesink::applyStagedDSPSettings(&slot);
    QUANTAP_NATIVE_EXPECT_DBL(quantap::sourcesink::liveCeilingDb(&slot), -0.3);
    quantap::sourcesink::halApplyLiveRunCommands(&slot);
    QuantapDSPRun* run = quantap_dsp_run_create();
    slot.hal.dspRun = run;
    quantap::sourcesink::halApplyLiveRunCommands(&slot);
    QUANTAP_NATIVE_EXPECT_DBL(runCeilingDb(run), -0.3);
    QUANTAP_NATIVE_EXPECT_EQ(run->solo.load(std::memory_order_acquire), 1);
    const uint64_t epoch = run->ceilingEpoch.load(std::memory_order_acquire);
    stageLive(slot, -0.05, 0);
    quantap::sourcesink::applyStagedDSPSettings(&slot);
    quantap::sourcesink::halApplyLiveRunCommands(&slot);
    QUANTAP_NATIVE_EXPECT_DBL(runCeilingDb(run), -0.05);
    QUANTAP_NATIVE_EXPECT_EQ(run->solo.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT(run->ceilingEpoch.load(std::memory_order_acquire) > epoch);
    slot.hal.dspRun = nullptr;
    quantap_dsp_run_destroy(run);
    stageLive(slot, -1.0, 0);
}

quantap::sourcesink::DSPWidths widthsFor(int32_t pick, int32_t ceiling) {
    Slot slot{};
    setDSPSlot(slot, pick, ceiling);
    return quantap::sourcesink::dspWidths(&slot);
}

void testOutputPickClampedToCeiling() {
    QUANTAP_NATIVE_EXPECT_EQ(widthsFor(0, 32).emitBits, 32);
    QUANTAP_NATIVE_EXPECT_EQ(widthsFor(24, 32).emitBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(widthsFor(32, 32).emitBits, 32);
    QUANTAP_NATIVE_EXPECT_EQ(widthsFor(32, 24).emitBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(widthsFor(0, 24).emitBits, 24);
    QUANTAP_NATIVE_EXPECT_EQ(widthsFor(0, 0).rendererMax, 24);
    QUANTAP_NATIVE_EXPECT_EQ(widthsFor(32, 0).emitBits, 24);
}

void testOutputPickChangeNeedsRebuild() {
    Slot slot{};
    setDSPSlot(slot, 24, 32);
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    slot.hal.dspRun = reinterpret_cast<QuantapDSPRun*>(&slot);
    slot.hal.dspMultiplier = 2;
    slot.hal.dspParkHz = kPCMRate44100;
    const quantap::sourcesink::DSPWidths built = quantap::sourcesink::dspWidths(&slot);
    slot.hal.dspEmitBits = built.emitBits;
    slot.hal.dspRingBpf = built.ringBpf;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halDSPNeedsConfigure(&slot), 0);
    slot.settings.dspOutputBits = 32;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::halDSPNeedsConfigure(&slot), 1);
    slot.hal.dspRun = nullptr;
}

void testListenGainFollowsSoftwareVolume() {
    Slot slot{};
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(quantap::sourcesink::halVolumeGain(&slot)), 1.0);
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    slot.control = control;
    quantap_control_dac_bind(control, nullptr, 0);
    quantap_control_pump(control, UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(quantap::sourcesink::halVolumeGain(&slot)), 1.0);
    QuantapDACVolumeRequest req{};
    req.mode = quantapDACVolumeSoftware;
    req.pcmGain = 0.25f;
    req.scalar = 0.5f;
    quantap_control_dac_set_volume(control, &req);
    quantap_control_pump(control, UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(quantap::sourcesink::halVolumeGain(&slot)), 0.25);
    quantap_control_dac_snap_gain(control, 0.f);
    quantap_control_pump(control, UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(quantap::sourcesink::halVolumeGain(&slot)), 0.25);
    slot.control = nullptr;
    quantap_control_destroy(control);
}

void testExhaustedHuntResweepsOnlyWithAudio() {
    using quantap::sourcesink::halHuntResweepHz;
    QuantapGridHuntDecision d{};
    d.action = quantapGridHuntActionStep;
    d.nextHz = 0;
    d.candidateHz = 96000;
    d.musicIO = 1;
    QUANTAP_NATIVE_EXPECT_DBL(halHuntResweepHz(d), kPCMRate44100);
    d.candidateHz = kPCMRate44100;
    QUANTAP_NATIVE_EXPECT_DBL(halHuntResweepHz(d), kPCMRate48000);
    d.silent = 1;
    QUANTAP_NATIVE_EXPECT_DBL(halHuntResweepHz(d), 0.0);
    d.silent = 0;
    d.musicIO = 0;
    QUANTAP_NATIVE_EXPECT_DBL(halHuntResweepHz(d), 0.0);
    Slot slot{};
    auto* hunt = quantap_grid_hunt_create();
    slot.hal.hunt = hunt;
    quantap_grid_hunt_arm(hunt, quantapGridHuntStateHunting, kPCMRate44100, kPCMRate44100, 0x3f, 1, 1, 24);
    quantap::sourcesink::halHuntWaitAudioKick(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 1);
    slot.huntWaitAudio.store(1);
    quantap::sourcesink::halHuntWaitAudioKick(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_grid_hunt_is_armed(hunt), 0);
    slot.hal.hunt = nullptr;
    quantap_grid_hunt_destroy(hunt);
}

} // namespace

void testFilterOnlyRebuildKeepsAU() {
    Slot slot{};
    setDSPSlot(slot, 24, 32);
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    const auto widths = quantap::sourcesink::dspWidths(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dspRebuildKeepsAU(&slot, 2, widths), false);
    slot.hal.dspRun = reinterpret_cast<QuantapDSPRun*>(&slot);
    slot.hal.unit = reinterpret_cast<AudioUnit>(&slot);
    slot.hal.unitRunning = 1;
    slot.hal.dspParkHz = kPCMRate44100;
    slot.hal.dspMultiplier = 2;
    slot.hal.dspEmitBits = widths.emitBits;
    slot.hal.dspRingBpf = widths.ringBpf;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dspRebuildKeepsAU(&slot, 2, widths), true);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dspRebuildKeepsAU(&slot, 4, widths), false);
    slot.hal.dspEmitBits = 32;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dspRebuildKeepsAU(&slot, 2, widths), false);
    slot.hal.dspEmitBits = widths.emitBits;
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate48000;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dspRebuildKeepsAU(&slot, 2, widths), false);
    quantap::sourcesink::slotLoopState(&slot).parkHz = kPCMRate44100;
    slot.hal.unitRunning = 0;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::dspRebuildKeepsAU(&slot, 2, widths), false);
}

void testABLaneBOnlyForDualInterpolatorOrPEQOff() {
    QuantapSourceToSinkLiveRun live{};
    live.abOutput = quantapDSPABOutputDual;
    live.abKind = quantapDSPABKindDSP;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abWantsCompare(live), true);
    live.abKind = quantapDSPABKindPEQOff;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abWantsCompare(live), true);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abCompareToneBypass(live), true);
    live.abKind = quantapDSPABKindPEQCurve;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abWantsCompare(live), true);
    live.abKind = quantapDSPABKindNone;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abWantsCompare(live), false);
    live.abOutput = quantapDSPABOutputHold;
    live.abKind = quantapDSPABKindDSP;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abWantsCompare(live), false);
}

int runSourceToSinkLiveRunPolicyTestsMore();

int runSourceToSinkLiveRunPolicyTests() {
    const int before = quantap::native_test::failureCount();
    testUnstagedCeilingIsMinusOne();
    testLiveRunTakesStagedCeilingAndSolo();
    testOutputPickClampedToCeiling();
    testOutputPickChangeNeedsRebuild();
    testListenGainFollowsSoftwareVolume();
    testFilterOnlyRebuildKeepsAU();
    testABLaneBOnlyForDualInterpolatorOrPEQOff();
    testExhaustedHuntResweepsOnlyWithAudio();
    if (runSourceToSinkLiveRunPolicyTestsMore() != 0) return 1;
    return quantap::native_test::failureCount() - before;
}

namespace more_section {

namespace {
using namespace SourceToSinkLiveRunPolicyTestsSupport;
using quantap::sourcesink::Slot;

void testABCompareSnapRunsAtLiveLAndBlock() {
    Slot slot{};
    setDSPSlot(slot, 24, 32);
    slot.dspLive.abKind = quantapDSPABKindDSP;
    slot.dspLive.compare.filterLength = 4096;
    slot.dspLive.compare.multiplier = 16;
    slot.dspLive.compare.blockFrames = 7;
    slot.dspLive.compare.phase = 1;
    const auto live = quantap::sourcesink::wantedDSPKernelSnap(&slot);
    const auto b = quantap::sourcesink::abCompareSnap(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(b.multiplier, live.multiplier);
    QUANTAP_NATIVE_EXPECT_EQ(b.blockFrames, live.blockFrames);
    QUANTAP_NATIVE_EXPECT_EQ(b.phase, 1);
    QUANTAP_NATIVE_EXPECT_EQ(b.filterLength, quantap_dsp_sinc_tap_length_clamp(4096));
    QuantapSourceToSinkLiveRun other = slot.dspLive;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abSameCompare(slot.dspLive, other), true);
    other.compare.filterLength = 8192;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abSameCompare(slot.dspLive, other), false);
    slot.dspLive.abKind = quantapDSPABKindPEQOff;
    QUANTAP_NATIVE_EXPECT_EQ(quantap::sourcesink::abCompareSnap(&slot).filterLength, live.filterLength);
}

void testABAlignPadsTheShorterLaneB() {
    const auto align = quantap::sourcesink::abAlign(4000, 1000, 2, 64, 64);
    QUANTAP_NATIVE_EXPECT_EQ(align.padAOut, 0);
    QUANTAP_NATIVE_EXPECT_EQ(align.padBOut, 3000);
    QUANTAP_NATIVE_EXPECT_EQ(align.needTapFrames, 2064);
    const auto longer = quantap::sourcesink::abAlign(1000, 4000, 2, 0, 0);
    QUANTAP_NATIVE_EXPECT_EQ(longer.padAOut, 3000);
    QUANTAP_NATIVE_EXPECT_EQ(longer.padBOut, 0);
    QUANTAP_NATIVE_EXPECT_EQ(longer.needTapFrames, 2000);
}

void testSpectrumReadWithoutTapPathIsEmpty() {
    float buf[8] = {1, 1, 1, 1, 1, 1, 1, 1};
    double rate = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_source_to_sink_read_spectrum(nullptr, buf, 4, &rate), 0);
    uint32_t armedOff = 0;
    uint32_t armedOn = 1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_spectrum_feed_is_due(nullptr), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_spectrum_feed_is_due(&armedOff), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_tap_spectrum_feed_is_due(&armedOn), 1);
    QUANTAP_NATIVE_EXPECT_DBL(rate, 0.0);
}

void testDSPSpectrumDrainWithoutRunIsEmpty() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_fill_source_to_sink_dsp(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr), 0);
    QuantapSpectrumRing* ring = quantap_spectrum_ring_create(1024, 512);
    int32_t lanes = -1;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_fill_source_to_sink_dsp(ring, ring, nullptr, nullptr, nullptr, &lanes), 0);
    QUANTAP_NATIVE_EXPECT_EQ(lanes, -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_spectrum_ring_published_count(ring), uint64_t{0});
    quantap_spectrum_ring_destroy(ring);
}

void testMidPlayRebuildResumesIngest() {
    Slot slot{};
    QuantapDSPRun* run = quantap_dsp_run_create();
    slot.hal.dspRun = run;
    quantap_dsp_run_set_ingest(run, 0);
    QuantapDSPRunPipelineDiag diag{};
    const auto ingestOn = [&] {
        quantap_dsp_run_pipeline_diag(run, &diag);
        return diag.ingestOn;
    };
    QUANTAP_NATIVE_EXPECT_EQ(ingestOn(), 0);
    quantap::sourcesink::slotLoopState(&slot).playing = 1;
    quantap::sourcesink::slotLoopState(&slot).job = quantap::sourcesink::Job::kStart;
    quantap::sourcesink::halReopenEgress(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(ingestOn(), 0);
    quantap::sourcesink::slotLoopState(&slot).job = quantap::sourcesink::Job::kMonitor;
    quantap::sourcesink::halReopenEgress(&slot);
    QUANTAP_NATIVE_EXPECT_EQ(ingestOn(), 1);
    slot.hal.dspRun = nullptr;
    quantap_dsp_run_destroy(run);
}

void testLiveGraphPeakIndexTracksAutoMultiplierAndConfiguresHoldDelay() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_live_graph_peak_index(nullptr), 0);
    QuantapToneEQ* tone = quantap_tone_eq_create(kPCMRate44100, 0);
    QUANTAP_NATIVE_EXPECT(tone != nullptr);
    if (tone == nullptr) return;
    QuantapLivePipelineKernelSnap snap{};
    snap.phase = quantapDSPPhaseLinear;
    snap.filterLength = 16384;
    snap.multiplier = 16;
    snap.blockFrames = 512;
    QuantapDSPLiveGraph* graph = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_live_open(&snap, tone, kPCMRate44100, 0, 1, -0.1, 1, &graph), 1);
    const int peak = quantap_dsp_live_graph_peak_index(graph);
    QUANTAP_NATIVE_EXPECT_EQ(peak, 8191);

    // halApplyAB sets dspHoldDelay from live graph peakIndex + limiter look-ahead even when holdPeak is 0.
    Slot slot{};
    QuantapDSPRun* run = quantap_dsp_run_create();
    slot.hal.dspRun = run;
    slot.hal.dspGraph = graph;
    slot.hal.dspMultiplier = 16;
    slot.hal.dspHoldDelay = -1;
    slot.dspLive.holdPeak = 0;
    quantap::sourcesink::halApplyAB(&slot);
    const int look = quantap_dsp_live_graph_look_ahead_tap_frames(graph);
    QUANTAP_NATIVE_EXPECT_EQ(slot.hal.dspHoldDelay, peak / 16 + look);

    slot.hal.dspRun = nullptr;
    slot.hal.dspGraph = nullptr;
    quantap_dsp_run_destroy(run);
    quantap_dsp_live_graph_destroy(graph);
    quantap_tone_eq_destroy(tone);

    quantap_control_nudge_main(nullptr);
    QuantapControl* virtualControl =
        quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    quantap_control_nudge_main(virtualControl);
    quantap_control_destroy(virtualControl);
    QuantapControl* steadyNoNotify =
        quantap_control_create(quantapControlModeManual, quantapControlClockSteady);
    quantap_control_nudge_main(steadyNoNotify);
    quantap_control_destroy(steadyNoNotify);
}

void testDSPChromeRingPreservesStrictFIFOOnInterleavedTake() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    if (run == nullptr) return;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_run_take_chrome(nullptr, nullptr, nullptr, nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0, nullptr, 0), 0);
    for (int i = 0; i < QuantapDSPRun::kChromeSlots; ++i) {
        run->slots[i].outL.assign(4, 0.0);
        run->slots[i].outR.assign(4, 0.0);
        run->slots[i].packed.assign(32, 0);
    }
    auto pushStamp = [&](uint64_t stamp) {
        const uint32_t w = run->chromeWrite.load(std::memory_order_relaxed);
        const uint32_t r = run->chromeRead.load(std::memory_order_acquire);
        if (w - r >= (uint32_t)QuantapDSPRun::kChromeSlots) return;
        auto& s = run->slots[w % (uint32_t)QuantapDSPRun::kChromeSlots];
        s.view = {};
        s.view.outFrames = 4;
        s.view.outputBits = 32;
        s.view.tapFrames = stamp;
        run->chromeWrite.store(w + 1, std::memory_order_release);
    };
    double outL[4]{};
    double outR[4]{};
    uint8_t packed[32]{};
    QuantapDSPChrome got{};
    pushStamp(100);
    pushStamp(200);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_run_take_chrome(run, &got, outL, outR, 4, nullptr, 0, nullptr, 0, nullptr, 0, packed, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(got.tapFrames, uint64_t{100});
    pushStamp(300);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_run_take_chrome(run, &got, outL, outR, 4, nullptr, 0, nullptr, 0, nullptr, 0, packed, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(got.tapFrames, uint64_t{200});
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_run_take_chrome(run, &got, outL, outR, 4, nullptr, 0, nullptr, 0, nullptr, 0, packed, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(got.tapFrames, uint64_t{300});
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_run_take_chrome(run, &got, outL, outR, 4, nullptr, 0, nullptr, 0, nullptr, 0, packed, 32), 0);
    pushStamp(400);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_run_take_chrome(run, &got, outL, outR, 1, nullptr, 0, nullptr, 0, nullptr, 0, packed, 32), 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_run_take_chrome(run, &got, outL, outR, 4, nullptr, 0, nullptr, 0, nullptr, 0, packed, 32), 1);
    QUANTAP_NATIVE_EXPECT_EQ(got.tapFrames, uint64_t{400});
    quantap_dsp_run_destroy(run);
}

void testDSPChromeUndersizedTakeKeepsTheSlot() {
    const int frames[] = {1, 4, 16, 64};
    const int bits[] = {16, 24, 32};
    for (int n : frames) {
        for (int outputBits : bits) {
            QuantapDSPRun* run = quantap_dsp_run_create();
            QUANTAP_NATIVE_EXPECT(run != nullptr);
            if (run == nullptr) return;
            const int stereo = n * 2;
            const int packedN = n * (outputBits >= 32 ? 8 : 6);
            for (int i = 0; i < QuantapDSPRun::kChromeSlots; ++i) {
                run->slots[i].outL.assign((size_t)n, 0.0);
                run->slots[i].outR.assign((size_t)n, 0.0);
                run->slots[i].tone.assign((size_t)stereo, 0.0f);
                run->slots[i].hold.assign((size_t)stereo, 0.0f);
                run->slots[i].dry.assign((size_t)stereo, 0.0f);
                run->slots[i].packed.assign((size_t)packedN, 0);
            }
            const uint32_t w = run->chromeWrite.load(std::memory_order_relaxed);
            auto& slot = run->slots[w % (uint32_t)QuantapDSPRun::kChromeSlots];
            slot.view = {};
            slot.view.outFrames = n;
            slot.view.toneFrames = n;
            slot.view.holdFrames = n;
            slot.view.dryFrames = n;
            slot.view.outputBits = outputBits;
            slot.view.tapFrames = 400;
            run->chromeWrite.store(w + 1, std::memory_order_release);
            std::vector<double> outL((size_t)n, 0.0);
            std::vector<double> outR((size_t)n, 0.0);
            std::vector<float> tone((size_t)stereo, 0.0f);
            std::vector<float> hold((size_t)stereo, 0.0f);
            std::vector<float> dry((size_t)stereo, 0.0f);
            std::vector<uint8_t> packed((size_t)packedN, 0);
            QuantapDSPChrome got{};
            struct CapRow {
                double* left;
                int outCap;
                int toneCap;
                int holdCap;
                float* dryPtr;
                int dryCap;
                int packedCap;
            };
            const CapRow rows[] = {
                {nullptr, n, stereo, stereo, dry.data(), stereo, packedN},
                {outL.data(), 0, stereo, stereo, dry.data(), stereo, packedN},
                {outL.data(), n > 1 ? n - 1 : 0, stereo, stereo, dry.data(), stereo, packedN},
                {outL.data(), n, 0, stereo, dry.data(), stereo, packedN},
                {outL.data(), n, stereo > 1 ? stereo - 1 : 0, stereo, dry.data(), stereo, packedN},
                {outL.data(), n, stereo, 0, dry.data(), stereo, packedN},
                {outL.data(), n, stereo, stereo > 1 ? stereo - 1 : 0, dry.data(), stereo, packedN},
                {outL.data(), n, stereo, stereo, dry.data(), 0, packedN},
                {outL.data(), n, stereo, stereo, dry.data(), stereo > 1 ? stereo - 1 : 0, packedN},
                {outL.data(), n, stereo, stereo, dry.data(), stereo, 0},
                {outL.data(), n, stereo, stereo, dry.data(), stereo, packedN > 1 ? packedN - 1 : 0},
            };
            for (const CapRow& row : rows) {
                QUANTAP_NATIVE_EXPECT_EQ(
                    quantap_dsp_run_take_chrome(
                        run, &got, row.left, outR.data(), row.outCap, tone.data(), row.toneCap, hold.data(),
                        row.holdCap, row.dryPtr, row.dryCap, packed.data(), row.packedCap),
                    0);
            }
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_run_take_chrome(
                    run, &got, outL.data(), nullptr, n, tone.data(), stereo, hold.data(), stereo, dry.data(),
                    stereo, packed.data(), packedN),
                0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_run_take_chrome(
                    run, &got, nullptr, outR.data(), n, tone.data(), stereo, hold.data(), stereo, dry.data(),
                    stereo, packed.data(), packedN),
                0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_run_take_chrome(
                    run, &got, outL.data(), outR.data(), n, nullptr, stereo, hold.data(), stereo, dry.data(),
                    stereo, packed.data(), packedN),
                0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_run_take_chrome(
                    run, &got, outL.data(), outR.data(), n, tone.data(), stereo, nullptr, stereo, dry.data(),
                    stereo, packed.data(), packedN),
                0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_run_take_chrome(
                    run, &got, outL.data(), outR.data(), n, tone.data(), stereo, hold.data(), stereo, dry.data(),
                    stereo, nullptr, packedN),
                0);
            QUANTAP_NATIVE_EXPECT_EQ(
                quantap_dsp_run_take_chrome(
                    run, &got, outL.data(), outR.data(), n, tone.data(), stereo, hold.data(), stereo, dry.data(),
                    stereo, packed.data(), packedN),
                1);
            QUANTAP_NATIVE_EXPECT_EQ(got.tapFrames, uint64_t{400});
            quantap_dsp_run_destroy(run);
        }
    }
}

void testEgressStaysSilentUntilHoldDelay() {
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_egress_silent_until_hold(0, 0), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_egress_silent_until_hold(0, -1), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_egress_silent_until_hold(0, 512), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_egress_silent_until_hold(511, 512), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_egress_silent_until_hold(512, 512), 0);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_egress_silent_until_hold(1024, 512), 0);
}

void testRestorePlaybackGainUsesSoftwareEquivalent() {
    Slot slot{};
    QuantapControl* control = quantap_control_create(quantapControlModeManual, quantapControlClockVirtual);
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(control != nullptr && deadline != nullptr);
    slot.control = control;
    slot.hal.deadline = deadline;
    quantap_control_dac_bind(control, deadline, 50);
    quantap_control_pump(control, UINT32_MAX);
    QuantapDACVolumeRequest hw{};
    hw.mode = quantapDACVolumeHardware;
    hw.pcmGain = 0.25f;
    hw.scalar = 0.25f;
    hw.rangeLoDb = -60.f;
    hw.rangeHiDb = 0.f;
    hw.stages = 1;
    (void)quantap_control_dac_set_volume(control, &hw);
    quantap_control_pump(control, UINT32_MAX);
    QUANTAP_NATIVE_EXPECT_DBL(static_cast<double>(quantap::sourcesink::halVolumeGain(&slot)), 1.0);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    quantap::sourcesink::halRestorePlaybackGain(&slot, "test-reopen");
    int accepting = 0;
    float posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT(posted > 0.24f);
    QUANTAP_NATIVE_EXPECT(posted < 0.26f);

    QuantapDACVolumeRequest sw{};
    sw.mode = quantapDACVolumeSoftware;
    sw.pcmGain = 0.2f;
    sw.scalar = 0.2f;
    (void)quantap_control_dac_set_volume(control, &sw);
    quantap_control_pump(control, UINT32_MAX);
    quantap_dac_deadline_snap_gain(deadline, 1.f);
    quantap::sourcesink::halRestorePlaybackGain(&slot, "test-reopen-sw");
    posted = -1.f;
    quantap_dac_deadline_posted_output(deadline, &accepting, &posted);
    QUANTAP_NATIVE_EXPECT(posted > 0.19f);
    QUANTAP_NATIVE_EXPECT(posted < 0.21f);

    slot.control = nullptr;
    slot.hal.deadline = nullptr;
    quantap_control_destroy(control);
    quantap_dac_deadline_destroy(deadline);
}

void testABDualPathsKeepSeparateQuantizerAndOneXTransparency() {
    QuantapLivePipelineKernelSnap snap{};
    snap.phase = quantapDSPPhaseLinear;
    snap.filterLength = 1024;
    snap.multiplier = 1;
    snap.blockFrames = 64;

    QuantapToneEQ* toneA = quantap_tone_eq_create(kPCMRate48000, 64);
    QuantapToneEQ* toneB = quantap_tone_eq_create(kPCMRate48000, 64);
    QuantapToneSOSCoeff sos{};
    quantap_tone_sos_make(0, 0, 1, 1000.0, 6.0, 1.0, kPCMRate48000, &sos);
    const double rawSOS[5] = {sos.b0, sos.b1, sos.b2, sos.a1, sos.a2};
    QuantapToneBlob blobB{};
    blobB.bypass = 0;
    blobB.trimGain = 1.0;
    blobB.nSections = 1;
    blobB.sos = rawSOS;
    quantap_tone_eq_load(toneB, &blobB);

    QuantapDSPLiveGraph* graphA = nullptr;
    QuantapDSPLiveGraph* graphB = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_live_open(&snap, toneA, kPCMRate48000, quantapDitherModeHPTPDFShaped, 1, -1.0, 1, &graphA), 1);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_live_open(&snap, toneB, kPCMRate48000, quantapDitherModeHPTPDFShaped, 1, -1.0, 1, &graphB), 1);
    QuantapDSPBlock* blockA = quantap_dsp_live_graph_block(graphA);
    QuantapDSPBlock* blockB = quantap_dsp_live_graph_block(graphB);
    QUANTAP_NATIVE_EXPECT(blockA != nullptr && blockB != nullptr);
    QUANTAP_NATIVE_EXPECT(blockA != blockB);
    QUANTAP_NATIVE_EXPECT(blockA->quantizer != blockB->quantizer);
    QUANTAP_NATIVE_EXPECT(blockA->limiter != blockB->limiter);
    QUANTAP_NATIVE_EXPECT(blockA->tone != blockB->tone);

    quantap_dsp_block_set_bits(blockA, 24);
    quantap_dsp_block_set_container(blockA, 32);
    quantap_dsp_block_set_bits(blockB, 24);
    quantap_dsp_block_set_container(blockB, 32);

    constexpr int32_t kWord = 0x00200000;
    std::vector<int32_t> words(64 * 2, kWord);
    std::vector<uint8_t> packedA(64 * 8, 0);
    std::vector<uint8_t> packedB(64 * 8, 0);
    float pL = 0.f;
    float pR = 0.f;
    // Simulate deferred packing (nullptr during process_words, then dspBlockPackPlanar downstream).
    for (int block = 0; block < 20; ++block) {
        quantap_dsp_block_process_words(blockA, words.data(), nullptr, nullptr, 0, nullptr, &pL, &pR);
        quantap_dsp_block_process_words(blockB, words.data(), nullptr, nullptr, 0, nullptr, &pL, &pR);
    }
    QUANTAP_NATIVE_EXPECT_EQ(blockA->oneXTransparent, 1);
    QUANTAP_NATIVE_EXPECT_EQ(blockB->oneXTransparent, 0);
    dspBlockPackPlanar(blockA, blockA->outL.data(), blockA->outR.data(), packedA.data(), &pL, &pR);
    dspBlockPackPlanar(blockB, blockB->outL.data(), blockB->outR.data(), packedB.data(), &pL, &pR);
    const auto* outWordsA = reinterpret_cast<const int32_t*>(packedA.data());
    for (int i = 0; i < 64 * 2; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(outWordsA[i], kWord);
    }

    quantap_dsp_live_graph_destroy(graphB);
    quantap_dsp_live_graph_destroy(graphA);
    quantap_tone_eq_destroy(toneB);
    quantap_tone_eq_destroy(toneA);
}

void testABHoldDryAndCompareGainMetering() {
    QuantapDSPRun* run = quantap_dsp_run_create();
    QUANTAP_NATIVE_EXPECT(run != nullptr);
    run->holdDry.store(0, std::memory_order_relaxed);
    quantap_dsp_run_set_hold_dry(run, 1);
    QUANTAP_NATIVE_EXPECT_EQ(run->holdDry.load(std::memory_order_acquire), 1);
    quantap_dsp_run_set_hold_dry(run, 0);
    QUANTAP_NATIVE_EXPECT_EQ(run->holdDry.load(std::memory_order_acquire), 0);

    // Verify dspRunPublishCompareChromeRT scales compare chrome by gainB and uses cmp->outL/outR.
    QuantapLivePipelineKernelSnap snap{};
    snap.phase = quantapDSPPhaseLinear;
    snap.filterLength = 1024;
    snap.multiplier = 1;
    snap.blockFrames = 64;
    QuantapToneEQ* toneB = quantap_tone_eq_create(kPCMRate48000, 64);
    QuantapDSPLiveGraph* graphB = nullptr;
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_dsp_live_open(&snap, toneB, kPCMRate48000, quantapDitherModeTruncate, 1, -1.0, 1, &graphB), 1);
    QuantapDSPBlock* cmp = quantap_dsp_live_graph_block(graphB);
    QUANTAP_NATIVE_EXPECT(cmp != nullptr);
    if (cmp != nullptr) {
        cmp->outFrames = 64;
        std::fill(cmp->outL.begin(), cmp->outL.end(), 0.5);
        std::fill(cmp->outR.begin(), cmp->outR.end(), 0.5);
        for (auto& s : run->compareSlots) {
            s.outL.assign(64, 0.0);
            s.outR.assign(64, 0.0);
        }
        dspRunPublishCompareChromeRT(run, cmp, cmp->outL.data(), cmp->outR.data(), 0.5);
        QuantapDSPChrome chromeB{};
        QUANTAP_NATIVE_EXPECT_EQ(quantap_dsp_run_peek_compare_chrome(run, &chromeB), 1);
        QUANTAP_NATIVE_EXPECT_EQ(chromeB.outFrames, 64);
        QUANTAP_NATIVE_EXPECT(std::abs(chromeB.outL[0] - 0.25) < 1e-9);
        quantap_dsp_run_pop_compare_chrome(run);
    }

    quantap_dsp_live_graph_destroy(graphB);
    quantap_tone_eq_destroy(toneB);
    quantap_dsp_run_destroy(run);
}

} // namespace

int runSourceToSinkLiveRunPolicyTestsMore() {
    const int start = quantap::native_test::failureCount();
    testABCompareSnapRunsAtLiveLAndBlock();
    testABAlignPadsTheShorterLaneB();
    testSpectrumReadWithoutTapPathIsEmpty();
    testDSPSpectrumDrainWithoutRunIsEmpty();
    testMidPlayRebuildResumesIngest();
    testLiveGraphPeakIndexTracksAutoMultiplierAndConfiguresHoldDelay();
    testDSPChromeRingPreservesStrictFIFOOnInterleavedTake();
    testDSPChromeUndersizedTakeKeepsTheSlot();
    testEgressStaysSilentUntilHoldDelay();
    testRestorePlaybackGainUsesSoftwareEquivalent();
    testABDualPathsKeepSeparateQuantizerAndOneXTransparency();
    testABHoldDryAndCompareGainMetering();
    return quantap::native_test::failureCount() - start;
}

} // namespace more_section

int runSourceToSinkLiveRunPolicyTestsMore() { return more_section::runSourceToSinkLiveRunPolicyTestsMore(); }
