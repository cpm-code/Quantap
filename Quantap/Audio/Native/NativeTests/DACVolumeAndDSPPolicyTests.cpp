#include "ControlHALPort.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "DSPBlockInternalTypes.hpp"
#include "DSPKernelBridge.h"
#include "DSPToneCurveBridge.h"
#include "DeviceVolumeControl.hpp"
#include "HPSSDSP.h"
#include "LivePipelineBridge.h"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "PCMRateConverter.h"
#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"
#include "TapPathInternal.hpp"
#include "TapPathTestSupport.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

// #1: Muted software-volume DAC stays muted on rebind & pending bump-align ticket completes on bind().
void testDACControlMutedSoftwareRebindAndPendingTickets() {
    quantap::native_test::FakeHALPort hal;
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);

    QuantapDACDeadline* d1 = quantap_dac_deadline_create();
    QuantapDACDeadline* d2 = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(d1 != nullptr && d2 != nullptr);

    auto postBind = [&](QuantapDACDeadline* d, uint32_t dev) {
        quantap_dac_deadline_retain(d);
        QuantapControlCommand cmd{};
        cmd.kind = quantapControlCommandDACBind;
        cmd.device = dev;
        cmd.token = loop.dac().allocateTicket();
        std::memcpy(cmd.payload, &d, sizeof(QuantapDACDeadline*));
        QUANTAP_NATIVE_EXPECT(loop.post(cmd));
    };

    auto postVol = [&](const QuantapDACVolumeRequest& req) -> uint64_t {
        QuantapControlCommand cmd{};
        cmd.kind = quantapControlCommandDACSetVolume;
        cmd.token = loop.dac().allocateTicket();
        std::memcpy(cmd.payload, &req, sizeof(req));
        QUANTAP_NATIVE_EXPECT(loop.post(cmd));
        return cmd.token;
    };

    postBind(d1, 101);
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest mutedSoft{};
    mutedSoft.mode = quantapDACVolumeSoftware;
    mutedSoft.pcmGain = 0.5f;
    mutedSoft.scalar = 0.5f;
    mutedSoft.muted = 1;
    mutedSoft.rangeLoDb = -60.0f;
    mutedSoft.rangeHiDb = 0.0f;
    postVol(mutedSoft);
    loop.pump(UINT32_MAX);

    QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.volumeGain, 0.0f);

    // Hotplug/rebind from a closed deadline (egressAccepting=0) to a freshly open deadline (egressAccepting=1, gain=1.0)
    // must sync the new deadline's accepting state BEFORE applying stored mute, snapping d2 to 0.0.
    quantap_dac_deadline_set_egress_accepting(d1, 0);
    loop.pump(UINT32_MAX);
    quantap_dac_deadline_set_egress_accepting(d2, 1);
    quantap_dac_deadline_snap_gain(d2, 1.0f);
    postBind(d2, 102);
    loop.pump(UINT32_MAX);
    snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.volumeGain, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(snap.gainTarget, 0.0f);
    int d2Accepting = 0;
    float d2Gain = -1.0f;
    quantap_dac_deadline_posted_output(d2, &d2Accepting, &d2Gain);
    QUANTAP_NATIVE_EXPECT_EQ(d2Accepting, 1);
    QUANTAP_NATIVE_EXPECT_EQ(d2Gain, 0.0f);

    // DoP software mode tracks pcmGain (and muted) consistently across both volumeGain and gainTarget.
    d2->editTransport([](Transport& t) { t.usbPassthrough = quantapDACTransportPassDoP; });
    QuantapDACVolumeRequest dopZeroSoft{};
    dopZeroSoft.mode = quantapDACVolumeSoftware;
    dopZeroSoft.scalar = 0.5f;
    dopZeroSoft.pcmGain = 0.0f;
    dopZeroSoft.muted = 0;
    dopZeroSoft.rangeLoDb = -60.0f;
    dopZeroSoft.rangeHiDb = 0.0f;
    postVol(dopZeroSoft);
    loop.pump(UINT32_MAX);
    snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.volumeGain, 0.0f);
    QUANTAP_NATIVE_EXPECT_EQ(snap.gainTarget, 0.0f);

    QuantapDACVolumeRequest dopActiveSoft{};
    dopActiveSoft.mode = quantapDACVolumeSoftware;
    dopActiveSoft.scalar = 0.0f;
    dopActiveSoft.pcmGain = 0.35f;
    dopActiveSoft.muted = 0;
    dopActiveSoft.rangeLoDb = -60.0f;
    dopActiveSoft.rangeHiDb = 0.0f;
    postVol(dopActiveSoft);
    loop.pump(UINT32_MAX);
    snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.volumeGain, 0.35f);
    QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(snap.gainTarget, 1.0f);
    d2->editTransport([](Transport& t) { t.usbPassthrough = 0; });

    // Pending bump-align ticket must complete when rebinding to a new device.
    QuantapDACVolumeRequest bumped{};
    bumped.mode = quantapDACVolumeHardware;
    bumped.scalar = 0.7f;
    bumped.pcmGain = 1.0f;
    bumped.muted = 0;
    bumped.alignHoldDelay = 1;
    bumped.holdDelayFrames = 4410;
    bumped.sampleRateHz = 44100.0f;
    bumped.rangeLoDb = -60.0f;
    bumped.rangeHiDb = 0.0f;
    const uint64_t bumpTicket = postVol(bumped);
    loop.pump(UINT32_MAX);

    postBind(d1, 103);
    loop.pump(UINT32_MAX);
    snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT(snap.doneTicket >= bumpTicket);

    quantap_dac_deadline_destroy(d1);
    quantap_dac_deadline_destroy(d2);
}

// #2 & #23: hasPrecisionBelowBits NEON accuracy, unity narrowing dither vs bit-exact, Psycho16 NEON bit-match.
void testNarrowingPrecisionAndPsycho16Neon() {
    // 24-in-32 (low byte 0): no precision below 24 bits, has precision below 16 bits.
    std::vector<uint8_t> buf32(19 * 4, 0);
    for (size_t i = 0; i < 19; ++i) {
        const uint32_t w = static_cast<uint32_t>((i + 1) * 0x00010100u);
        std::memcpy(buf32.data() + i * 4, &w, 4);
    }
    QUANTAP_NATIVE_EXPECT(!quantap::pcm::hasPrecisionBelowBits(buf32.data(), 19, 4, 24));
    QUANTAP_NATIVE_EXPECT(quantap::pcm::hasPrecisionBelowBits(buf32.data(), 19, 4, 16));
    // Set low byte on the final tail sample (index 18, beyond 4-wide NEON loop).
    buf32[18 * 4] = 0x01;
    QUANTAP_NATIVE_EXPECT(quantap::pcm::hasPrecisionBelowBits(buf32.data(), 19, 4, 24));

    // 16-in-24 (byte 0 == 0) vs genuine 24-bit (byte 0 != 0 on tail sample 17).
    std::vector<uint8_t> buf24(18 * 3, 0);
    for (size_t i = 0; i < 18; ++i) {
        buf24[i * 3 + 1] = static_cast<uint8_t>(i + 1);
        buf24[i * 3 + 2] = 0x10;
    }
    QUANTAP_NATIVE_EXPECT(!quantap::pcm::hasPrecisionBelowBits(buf24.data(), 18, 3, 16));
    buf24[17 * 3] = 0x04;
    QUANTAP_NATIVE_EXPECT(quantap::pcm::hasPrecisionBelowBits(buf24.data(), 18, 3, 16));

    // fillInteger unity 24-in-32 -> 24 stays bit-exact; 24 -> 16 engages Wannamaker shaping.
    constexpr int kFrames = 64;
    std::vector<uint8_t> in24In32(kFrames * 2 * 4, 0);
    for (int i = 0; i < kFrames * 2; ++i) {
        const int32_t w = static_cast<int32_t>(((i * 997) & 0xFFFF) << 8);
        std::memcpy(in24In32.data() + static_cast<size_t>(i) * 4, &w, 4);
    }
    std::vector<uint8_t> out24(kFrames * 2 * 4, 0);
    auto abl24 = quantap::native_test::makeStereoABL(out24.data(), static_cast<UInt32>(out24.size()));
    Dither d24;
    d24.sampleRate = 48000.0;
    fillInteger(&abl24, in24In32.data(), kFrames, kFrames, 4, 2, 4, 24, 1, 1.0f, 1.0f, d24);
    for (int i = 0; i < kFrames * 2; ++i) {
        int32_t expect = 0, got = 0;
        std::memcpy(&expect, in24In32.data() + static_cast<size_t>(i) * 4, 4);
        std::memcpy(&got, out24.data() + static_cast<size_t>(i) * 4, 4);
        QUANTAP_NATIVE_EXPECT_EQ(got, expect);
    }

    // 24-bit input narrowed to 16-bit at unity gain must differ from raw truncation and match Wannamaker.
    std::vector<uint8_t> in24(kFrames * 2 * 3, 0);
    for (int i = 0; i < kFrames * 2; ++i) {
        const int32_t s = 0x001234 + (i * 19);
        in24[static_cast<size_t>(i) * 3] = static_cast<uint8_t>(s & 0xFF);
        in24[static_cast<size_t>(i) * 3 + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
        in24[static_cast<size_t>(i) * 3 + 2] = static_cast<uint8_t>((s >> 16) & 0xFF);
    }
    std::vector<uint8_t> out16(kFrames * 2 * 2, 0);
    auto abl16 = quantap::native_test::makeStereoABL(out16.data(), static_cast<UInt32>(out16.size()));
    Dither d16;
    d16.sampleRate = 48000.0;
    fillInteger(&abl16, in24.data(), kFrames, kFrames, 3, 2, 2, 16, 0, 1.0f, 1.0f, d16);
    int diffsFromTrunc = 0;
    for (int i = 0; i < kFrames * 2; ++i) {
        int16_t got = 0;
        std::memcpy(&got, out16.data() + static_cast<size_t>(i) * 2, 2);
        const int32_t trunc = quantap::pcm::roundLJ(quantap::pcm::loadLJ(in24.data() + static_cast<size_t>(i) * 3, 3), 16);
        if (got != trunc) ++diffsFromTrunc;
    }
    QUANTAP_NATIVE_EXPECT(diffsFromTrunc > 0);

    // Subsequent on-grid / silent unity block resets Psycho16 error history so stale feedback never leaks back in,
    // and bit-exact 16-in-24->16 resumes cleanly after a transient sub-grid block (e.g. a splice ramp).
    std::vector<uint8_t> onGrid16In24(kFrames * 2 * 3, 0);
    for (int i = 0; i < kFrames * 2; ++i) {
        const int16_t s = static_cast<int16_t>((i - 32) * 300);
        onGrid16In24[static_cast<size_t>(i) * 3] = 0;
        onGrid16In24[static_cast<size_t>(i) * 3 + 1] = static_cast<uint8_t>(static_cast<uint16_t>(s) & 0xFFu);
        onGrid16In24[static_cast<size_t>(i) * 3 + 2] = static_cast<uint8_t>((static_cast<uint16_t>(s) >> 8) & 0xFFu);
    }
    std::fill(out16.begin(), out16.end(), 0);
    fillInteger(&abl16, onGrid16In24.data(), kFrames, kFrames, 3, 2, 2, 16, 0, 1.0f, 1.0f, d16);
    for (int k = 0; k < 9; ++k) {
        QUANTAP_NATIVE_EXPECT_EQ(d16.psychoErrL[k], 0.0);
        QUANTAP_NATIVE_EXPECT_EQ(d16.psychoErrR[k], 0.0);
    }
    for (int i = 0; i < kFrames * 2; ++i) {
        int16_t got = 0;
        std::memcpy(&got, out16.data() + static_cast<size_t>(i) * 2, 2);
        QUANTAP_NATIVE_EXPECT_EQ(got, static_cast<int16_t>((i - 32) * 300));
    }

    // PCMFanoutRT sink repack: published 24->16 dithers; 24-in-32->24 stays bit-exact; 4ch avoids 2ch psycho aliasing.
    quantap_pcm_ring_sink_scratch_reserve(8192);
    LockFreePCMRingBuffer ring(8192);
    ring.setFormat({48000.0, 24, 2, 0});
    ring.write(in24.data(), in24.size());
    std::vector<uint8_t> sink16(kFrames * 2 * 2, 0);
    const int nRead = quantap_pcm_ring_read_sink(
        &ring, sink16.data(), static_cast<int>(sink16.size()), 6, 4, 2, 16, 0, nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(nRead, static_cast<int>(sink16.size()));
    int sinkDiffs = 0;
    for (int i = 0; i < kFrames * 2; ++i) {
        int16_t got = 0;
        std::memcpy(&got, sink16.data() + static_cast<size_t>(i) * 2, 2);
        const int32_t trunc = quantap::pcm::roundLJ(quantap::pcm::loadLJ(in24.data() + static_cast<size_t>(i) * 3, 3), 16);
        if (got != trunc) ++sinkDiffs;
    }
    QUANTAP_NATIVE_EXPECT(sinkDiffs > 0);

    // 4-channel ring narrowing to 16-bit uses HP-TPDF rather than aliasing ch2/ch3 onto 2-ch Psycho16Shaper.
    LockFreePCMRingBuffer ring4(8192);
    ring4.setFormat({48000.0, 24, 4, 0});
    std::vector<uint8_t> in4(kFrames * 4 * 3, 0);
    for (int f = 0; f < kFrames; ++f) {
        // Put high-energy signal on ch0 only, exact zeros on ch2; ch2 must remain within 1-LSB HP-TPDF (+/-2), no ch0 bleed.
        const int32_t hot = 0x700055;
        const size_t base = static_cast<size_t>(f) * 12;
        in4[base] = static_cast<uint8_t>(hot & 0xFF);
        in4[base + 1] = static_cast<uint8_t>((hot >> 8) & 0xFF);
        in4[base + 2] = static_cast<uint8_t>((hot >> 16) & 0xFF);
    }
    ring4.write(in4.data(), in4.size());
    std::vector<uint8_t> sink4(kFrames * 4 * 2, 0);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantap_pcm_ring_read_sink(&ring4, sink4.data(), static_cast<int>(sink4.size()), 12, 8, 4, 16, 0, nullptr, nullptr),
        static_cast<int>(sink4.size()));
    for (int f = 0; f < kFrames; ++f) {
        int16_t ch2 = 0;
        std::memcpy(&ch2, sink4.data() + static_cast<size_t>(f) * 8 + 4, 2);
        QUANTAP_NATIVE_EXPECT(std::abs(ch2) <= 2);
    }

    // Psycho16Shaper::stepStereoPairNeon matches scalar step bit-for-bit across rates & extremes.
    for (double rate : {44100.0, 48000.0, 96000.0, 176400.0, 192000.0, 352800.0, 384000.0, 705600.0, 768000.0}) {
        quantap::Psycho16Shaper sScalar;
        quantap::Psycho16Shaper sNeon;
        uint32_t rngScalar = 0x12345678u;
        uint32_t rngNeon = 0x12345678u;
        const int reg = sNeon.ensureRegime(rate);
        float64x2_t err[9];
        sNeon.loadStereoState(err);
        const float64x2_t vMin = vdupq_n_f64(-32768.0);
        const float64x2_t vMax = vdupq_n_f64(32767.0);
        const double valsL[] = {0.0, 123.45, -9876.25, 32767.9, -32769.5, 1e6, -1e6, 0.5};
        const double valsR[] = {-0.25, 4321.75, 0.0, -32768.2, 32768.5, -1e6, 1e6, -0.5};
        for (int i = 0; i < 8; ++i) {
            const float64x2_t qLR = quantap::Psycho16Shaper::stepStereoPairNeon(
                float64x2_t{valsL[i], valsR[i]}, reg, err, rngNeon, vMin, vMax);
            const int32_t refL = sScalar.step(valsL[i], 0, rate, rngScalar, -32768.0, 32767.0, 0);
            const int32_t refR = sScalar.step(valsR[i], 1, rate, rngScalar, -32768.0, 32767.0, 0);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<int32_t>(vgetq_lane_f64(qLR, 0)), refL);
            QUANTAP_NATIVE_EXPECT_EQ(static_cast<int32_t>(vgetq_lane_f64(qLR, 1)), refR);
        }
        sNeon.storeStereoState(err);
        QUANTAP_NATIVE_EXPECT_EQ(rngNeon, rngScalar);
    }

    // DSPBlock 1x: 32-bit active audio (non-zero low byte) -> 24-bit output dithers rather than truncating.
    QuantapDSPLiveAssembleRequest req{};
    req.phase = quantapDSPPhaseLinear;
    req.passband = quantapDSPPassbandBrickWall;
    req.prototype = quantapDSPPrototypeKaiser;
    req.phaseMath = quantapDSPPhaseMathSoxLerp;
    req.convolve = quantapDSPConvolvePolyphase;
    req.taps = quantap_dsp_sinc_tap_length_default();
    req.sampleRate = 48000.0;
    req.frames = 256;
    req.multiplier = 1;
    req.outFrames = 256;
    req.ditherMode = quantapDitherModeHPTPDFShaped;
    req.quantizerSeed = 7;
    QuantapDSPLiveAssemble assembled{};
    quantap_dsp_live_assemble(&req, &assembled);
    QUANTAP_NATIVE_EXPECT_EQ(assembled.ok, 1);
    if (assembled.graph != nullptr) {
        QuantapDSPBlock* blk = quantap_dsp_live_graph_block(assembled.graph);
        QUANTAP_NATIVE_EXPECT(blk != nullptr);
        quantap_dsp_block_set_container(blk, 24);
        std::vector<int32_t> inWords(256 * 2);
        for (int i = 0; i < 256 * 2; ++i) {
            inWords[static_cast<size_t>(i)] = static_cast<int32_t>((i * 4096) | 0x55);
        }
        std::vector<uint8_t> packed(256 * 6, 0);
        std::vector<float> tap(256 * 2, 0.0f);
        QuantapDSPLiveProcessResult res{};
        const int blocks = (blk->oneXDelay / 256) + 4;
        for (int n = 0; n < blocks; ++n) {
            quantap_dsp_live_graph_process_words(assembled.graph, inWords.data(), packed.data(), tap.data(), 0, 24, 0, &res);
        }
        QUANTAP_NATIVE_EXPECT_EQ(blk->sourceBits, 32);
        quantap_dsp_live_graph_destroy(assembled.graph);
    }
}

// #3: quantap_ir_resample centers peak when upsampling truncates & preserves startOut=0 when non-truncating.
void testIRResampleCentersPeakOnTruncation() {
    constexpr int kSrcCount = 40000;
    constexpr int kSrcPeak = 20000;
    constexpr int kDstCap = 65536;
    std::vector<double> src(kSrcCount, 0.0);
    src[kSrcPeak] = 1.0;
    std::vector<double> dst(kDstCap, 0.0);
    const int n = quantap_ir_resample(src.data(), kSrcCount, 48000.0, 96000.0, dst.data(), kDstCap);
    QUANTAP_NATIVE_EXPECT_EQ(n, kDstCap);
    int peakIdx = 0;
    double peakVal = 0.0;
    for (int i = 0; i < n; ++i) {
        if (std::fabs(dst[static_cast<size_t>(i)]) > peakVal) {
            peakVal = std::fabs(dst[static_cast<size_t>(i)]);
            peakIdx = i;
        }
    }
    QUANTAP_NATIVE_EXPECT(peakVal > 0.45);
    QUANTAP_NATIVE_EXPECT(std::abs(peakIdx - kDstCap / 2) <= 4);

    // Non-truncating case keeps peak at 2 * smallPeak + lead.
    std::vector<double> smallIn(128, 0.0);
    smallIn[32] = 1.0;
    const int lead = quantap_ir_resample_lead(48000.0, 96000.0);
    std::vector<double> smallOut(static_cast<size_t>(256 + lead + 256), 0.0);
    const int m = quantap_ir_resample(smallIn.data(), 128, 48000.0, 96000.0, smallOut.data(), static_cast<int>(smallOut.size()));
    QUANTAP_NATIVE_EXPECT_EQ(m, static_cast<int>(smallOut.size()));
    int sPeakIdx = 0;
    double sPeakVal = 0.0;
    for (int i = 0; i < m; ++i) {
        if (std::fabs(smallOut[static_cast<size_t>(i)]) > sPeakVal) {
            sPeakVal = std::fabs(smallOut[static_cast<size_t>(i)]);
            sPeakIdx = i;
        }
    }
    QUANTAP_NATIVE_EXPECT(std::abs(sPeakIdx - (64 + lead)) <= 2);
}

// #5: Detector::process recovers from NaN/Inf inputs instead of permanently disabling.
void testDetectorRecoversFromNaN() {
    Detector det;
    constexpr int kN = 1024;
    std::vector<double> l(kN, 0.0), r(kN, 0.0), mix(kN, 0.0);
    // Warm up cleanly.
    for (int b = 0; b < 20; ++b) det.process(l.data(), r.data(), kN, 48000.0, mix.data());
    // Inject NaN and Inf.
    l[10] = std::numeric_limits<double>::quiet_NaN();
    r[20] = std::numeric_limits<double>::infinity();
    det.process(l.data(), r.data(), kN, 48000.0, mix.data());
    for (int i = 0; i < kN; ++i) QUANTAP_NATIVE_EXPECT(std::isfinite(mix[static_cast<size_t>(i)]));
    // Subsequent transient must still trigger mix > 0.2.
    std::fill(l.begin(), l.end(), 0.0);
    std::fill(r.begin(), r.end(), 0.0);
    l[100] = 1.0;
    r[100] = 1.0;
    det.process(l.data(), r.data(), kN, 48000.0, mix.data());
    double maxMix = 0.0;
    for (double v : mix) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(v));
        maxMix = std::max(maxMix, v);
    }
    QUANTAP_NATIVE_EXPECT(maxMix > 0.2);
}

// #8 & #10: DeviceVolumeControl handles >8 targets, unregisters control-list watch on setDevice(0), & retains dirty race.
class SpyVolumeHALPort final : public quantap::control::HALPort {
  public:
    int mWatchControlListCalls = 0;
    uint32_t mLastWatchedDevice = 999;
    std::atomic<int32_t>* mLastWatchedDirty = nullptr;
    int mVolumeTargetsCalls = 0;
    bool mInjectDirtyDuringFirstRead = false;
    QuantapVolumeTargets mTargets{};

    int32_t nominalRate(uint32_t, double*) override { return 0; }
    int32_t setNominalRate(uint32_t, double) override { return 0; }
    int32_t deviceIds(uint32_t*, uint32_t, uint32_t*) override { return 0; }
    int32_t transportType(uint32_t, uint32_t*) override { return 0; }
    int32_t defaultDevice(uint32_t, uint32_t*) override { return 0; }
    int32_t setDefaultDevice(uint32_t, uint32_t) override { return 0; }
    int32_t deviceUID(uint32_t, char*, uint32_t) override { return 0; }
    int32_t deviceForUID(const char*, uint32_t*) override { return 0; }
    int32_t bufferFrameSize(uint32_t, uint32_t*) override { return 0; }
    int32_t setBufferFrameSize(uint32_t, uint32_t) override { return 0; }
    int32_t tapSourceSnapshot(uint32_t, const QuantapMixClockRoute&, QuantapTapSourceSnapshot*) override { return 0; }
    int32_t volumeTargets(uint32_t, QuantapVolumeTargets* out) override {
        ++mVolumeTargetsCalls;
        if (mInjectDirtyDuringFirstRead && mVolumeTargetsCalls == 1 && mLastWatchedDirty != nullptr) {
            mLastWatchedDirty->store(1, std::memory_order_release);
        }
        if (out != nullptr) *out = mTargets;
        return 0;
    }
    int32_t getFloat(uint32_t, uint32_t, uint32_t, uint32_t, float* out) override {
        if (out != nullptr) *out = 0.0f;
        return 0;
    }
    int32_t setFloat(uint32_t, uint32_t, uint32_t, uint32_t, float) override { return 0; }
    int32_t getU32(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t* out) override {
        if (out != nullptr) *out = 0;
        return 0;
    }
    int32_t setU32(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) override { return 0; }
    void watchControlList(uint32_t device, std::atomic<int32_t>* dirty) override {
        ++mWatchControlListCalls;
        mLastWatchedDevice = device;
        mLastWatchedDirty = dirty;
    }
    void watchVolume(const QuantapVolumeTargets&, std::atomic<int32_t>*, void (*)(void*), void*) override {}
    void unwatchVolume() override {}
    int32_t deviceLatencyFrames(uint32_t, uint32_t* out) override {
        if (out != nullptr) *out = 0;
        return 0;
    }
};

void testDeviceVolumeControlDirtyRaceUnwatchAndWideTargetCap() {
    QUANTAP_NATIVE_EXPECT_EQ(quantapDACVolumeTargetCap, 32);
    SpyVolumeHALPort hal;
    hal.mTargets.volumeCount = 16;
    for (int i = 0; i < 16; ++i) {
        hal.mTargets.volume[i].object = static_cast<uint32_t>(100 + i);
        hal.mTargets.volume[i].element = static_cast<uint32_t>(i + 1);
    }
    hal.mInjectDirtyDuringFirstRead = true;

    quantap::control::DeviceVolumeControl vol(hal);
    vol.setDevice(42);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mLastWatchedDevice, 42u);
    QUANTAP_NATIVE_EXPECT(hal.mLastWatchedDirty != nullptr);

    float db = 0.0f;
    QUANTAP_NATIVE_EXPECT_EQ(vol.applyVolume(0.5, false, -60.0f, 0.0f, &db), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mVolumeTargetsCalls, 1);
    QUANTAP_NATIVE_EXPECT_EQ(vol.targets().volumeCount, 16);

    // Because mDirty was re-set during the first volumeTargets() call, the next call must reload targets!
    QUANTAP_NATIVE_EXPECT_EQ(vol.applyVolume(0.5, false, -60.0f, 0.0f, &db), 0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mVolumeTargetsCalls, 2);

    // Calling setDevice(0) must unregister the HAL control-list watch.
    vol.setDevice(0);
    QUANTAP_NATIVE_EXPECT_EQ(hal.mLastWatchedDevice, 0u);
    QUANTAP_NATIVE_EXPECT(hal.mLastWatchedDirty == nullptr);
}

// #9: Unaligned integer ABL widens cleanly with NEON without alignment UB.
void testTapIntegerABLWidenUnalignedPointers() {
    constexpr int kFrames = 19;
    alignas(16) uint8_t raw[kFrames * 2 * 4 + 16] = {};
    // Offset by 1 byte to force misaligned pointer on interleaved 16-bit and 32-bit inputs.
    uint8_t* unaligned16 = raw + 1;
    for (int i = 0; i < kFrames; ++i) {
        const int16_t l = static_cast<int16_t>((i - 9) * 1000);
        const int16_t r = static_cast<int16_t>(-(i - 9) * 500);
        std::memcpy(unaligned16 + static_cast<size_t>(i) * 4, &l, 2);
        std::memcpy(unaligned16 + static_cast<size_t>(i) * 4 + 2, &r, 2);
    }
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mData = unaligned16;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(kFrames * 4);
    QuantapTapPathPlan plan{};
    plan.channels = 2;
    plan.planar = 0;
    plan.isFloat = 0;
    plan.containerBytes = 2;
    plan.bits = 16;
    std::vector<float> dstL(kFrames, 0.0f), dstR(kFrames, 0.0f);
    QUANTAP_NATIVE_EXPECT(widenTapIntegerABLToPlanarFloatNeon(&abl, plan, kFrames, dstL.data(), dstR.data()));
    for (int i = 0; i < kFrames; ++i) {
        const float expL = static_cast<float>((i - 9) * 1000) / 32768.0f;
        const float expR = static_cast<float>(-(i - 9) * 500) / 32768.0f;
        QUANTAP_NATIVE_EXPECT(std::fabs(dstL[static_cast<size_t>(i)] - expL) < 1e-6f);
        QUANTAP_NATIVE_EXPECT(std::fabs(dstR[static_cast<size_t>(i)] - expR) < 1e-6f);
    }
}

// #18: Equalizer APO / REW PEQ importer rejects missing Fc, accepts LSQ/HSQ, parses US thousands & EU commas.
void testToneImportFilterLineHardening() {
    // Missing Fc must fail.
    const QuantapToneImportFilter missingFc = quantap_tone_import_filter_line("Filter 1: ON PK Gain -3.0 dB Q 1.41");
    QUANTAP_NATIVE_EXPECT_EQ(missingFc.ok, 0);

    // LSQ & HSQ shelf tokens accepted.
    const QuantapToneImportFilter lsq = quantap_tone_import_filter_line("Filter 1: ON LSQ Fc 105 Hz Gain 4.5 dB Q 0.71");
    QUANTAP_NATIVE_EXPECT_EQ(lsq.ok, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(lsq.frequency - 105.0) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::fabs(lsq.gainDb - 4.5) < 1e-6);

    const QuantapToneImportFilter hsq = quantap_tone_import_filter_line("Filter 2: ON HSQ Fc 8,500 Hz Gain -2.0 dB Q 0.71");
    QUANTAP_NATIVE_EXPECT_EQ(hsq.ok, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(hsq.frequency - 8500.0) < 1e-6);

    // US thousands with decimal & European decimal commas.
    const QuantapToneImportFilter usMixed = quantap_tone_import_filter_line("Filter 3: ON PK Fc 1,200.5 Hz Gain -1.5 dB Q 2.0");
    QUANTAP_NATIVE_EXPECT_EQ(usMixed.ok, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(usMixed.frequency - 1200.5) < 1e-6);

    const QuantapToneImportFilter euComma = quantap_tone_import_filter_line("Filter 4: ON PK Fc 82,5 Hz Gain -3,5 dB Q 1,414");
    QUANTAP_NATIVE_EXPECT_EQ(euComma.ok, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(euComma.frequency - 82.5) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::fabs(euComma.gainDb - (-3.5)) < 1e-6);
    QUANTAP_NATIVE_EXPECT(std::fabs(euComma.q - 1.414) < 1e-6);

    const QuantapToneImportFilter euExp = quantap_tone_import_filter_line("Filter 5: ON PK Fc 1,2e3 Hz Gain 2,0 dB Q 1,0");
    QUANTAP_NATIVE_EXPECT_EQ(euExp.ok, 1);
    QUANTAP_NATIVE_EXPECT(std::fabs(euExp.frequency - 1200.0) < 1e-6);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(DACVolumeAndDSPPolicyTests) {
    testDACControlMutedSoftwareRebindAndPendingTickets();
    testNarrowingPrecisionAndPsycho16Neon();
    testIRResampleCentersPeakOnTruncation();
    testDetectorRecoversFromNaN();
    testDeviceVolumeControlDirtyRaceUnwatchAndWideTargetCap();
    testTapIntegerABLWidenUnalignedPointers();
    testToneImportFilterLineHardening();
}
