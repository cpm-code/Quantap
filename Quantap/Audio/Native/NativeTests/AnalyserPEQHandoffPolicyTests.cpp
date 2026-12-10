#include "DSPBlockInternal.hpp"
#include "DSPBlockX.h"
#include "DSPNativeBlockHelpers.hpp"
#include "DSPToneEQ.h"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <thread>
#include <vector>

namespace {

constexpr int kBlock = 512;
constexpr int kTaps = 31;
constexpr int kHoldDelayBlocks = 2;
constexpr int kHoldDelay = kHoldDelayBlocks * kBlock;
constexpr int kSettleBlocks = 24;
constexpr int kMeasureBlocks = 16;
constexpr double kRate = kPCMRate44100;
constexpr double kToneHz = 1000.0;
constexpr double kGainDb = 6.0;
constexpr double kAmp = 0.25;
constexpr auto kBlockWait = std::chrono::milliseconds(250);

/// DSP-thread chrome for the Analyser's Source / Hold (pre-PEQ `dry`) and
/// PEQ / Tone (delayed post-PEQ `hold`, only while `toneOn`).
struct PEQHandoffRig {
    dsp_native_test::TestDSPPipeline pipe;
    QuantapToneEQ* tone = nullptr;
    LockFreePCMRingBuffer ingress{(size_t)kBlock * 8u * 256u};
    LockFreePCMRingBuffer egress{(size_t)kBlock * 8u * 256u};
    QuantapDSPRun* run = nullptr;
    uint64_t sample = 0;
    QuantapToneSOSCoeff sos{};
    std::vector<double> sosCoef = std::vector<double>(5, 0.0);
    std::vector<int32_t> words = std::vector<int32_t>(static_cast<size_t>(kBlock) * 2, 0);
    std::vector<double> outL = std::vector<double>(static_cast<size_t>(kBlock), 0.0);
    std::vector<double> outR = std::vector<double>(static_cast<size_t>(kBlock), 0.0);
    std::vector<float> tonePCM = std::vector<float>(static_cast<size_t>(kBlock) * 2, 0.f);
    std::vector<float> holdPCM = std::vector<float>(static_cast<size_t>(kBlock) * 2, 0.f);
    std::vector<float> dryPCM = std::vector<float>(static_cast<size_t>(kBlock) * 2, 0.f);
    std::vector<uint8_t> packed = std::vector<uint8_t>(static_cast<size_t>(kBlock) * 8, 0);

    explicit PEQHandoffRig(bool peqOn) {
        tone = quantap_tone_eq_create(kRate, 0);
        QUANTAP_NATIVE_EXPECT(tone != nullptr);
        if (tone != nullptr) {
            const QuantapToneBlob blob = makeBlob(peqOn);
            quantap_tone_eq_load(tone, &blob);
        }
        QUANTAP_NATIVE_EXPECT(pipe.arm(kBlock, kTaps, 1, kRate, false));
        if (pipe.block != nullptr) {
            pipe.block->tone = tone;
            if (tone != nullptr) tone->blockHint = kBlock;
        }
        run = quantap_dsp_run_create();
        QUANTAP_NATIVE_EXPECT(run != nullptr);
        if (run == nullptr || pipe.block == nullptr) return;
        quantap_dsp_run_set_hold_delay(run, kHoldDelay);
        quantap_dsp_run_set_chrome_wanted(run, 1);
        quantap_dsp_run_set_egress_lead(run, 0);
        quantap_dsp_run_start(run, pipe.block, &ingress, &egress);
    }

    ~PEQHandoffRig() {
        if (run != nullptr) quantap_dsp_run_destroy(run);
        if (pipe.block != nullptr) pipe.block->tone = nullptr;
        quantap_tone_eq_destroy(tone);
    }

    PEQHandoffRig(const PEQHandoffRig&) = delete;
    PEQHandoffRig& operator=(const PEQHandoffRig&) = delete;

    QuantapToneBlob makeBlob(bool peqOn) {
        QuantapToneBlob blob{};
        blob.trimGain = 1.0;
        if (peqOn) {
            QUANTAP_NATIVE_EXPECT_EQ(quantap_tone_sos_make(0, 0, 1, kToneHz, kGainDb, 1.0, kRate, &sos), 1);
            sosCoef = {sos.b0, sos.b1, sos.b2, sos.a1, sos.a2};
            blob.sos = sosCoef.data();
            blob.nSections = 1;
            blob.bypass = 0;
            blob.kind = "peq";
        } else {
            blob.bypass = 1;
            blob.kind = "bypass";
        }
        return blob;
    }

    void publishPEQ(bool peqOn) {
        const QuantapToneBlob blob = makeBlob(peqOn);
        quantap_dsp_run_publish_rate(run, kRate, nullptr, 0, &blob);
    }

    void writeBlock() {
        for (int i = 0; i < kBlock; ++i) {
            const double x = kAmp * std::sin(2 * M_PI * kToneHz * static_cast<double>(sample + static_cast<uint64_t>(i)) / kRate);
            const long long w = std::llround(x * 2147483648.0);
            const int32_t q = static_cast<int32_t>(std::clamp(w, static_cast<long long>(INT32_MIN), static_cast<long long>(INT32_MAX)));
            words[static_cast<size_t>(i) * 2] = q;
            words[static_cast<size_t>(i) * 2 + 1] = q;
        }
        sample += kBlock;
        const size_t want = static_cast<size_t>(kBlock) * 8u;
        QUANTAP_NATIVE_EXPECT_EQ(ingress.write(words.data(), want), want);
        quantap_dsp_run_kick_ingress(&ingress);
    }

    int take(QuantapDSPChrome* chrome) {
        return quantap_dsp_run_take_chrome(
            run, chrome, outL.data(), outR.data(), kBlock, tonePCM.data(),
            kBlock * 2, holdPCM.data(), kBlock * 2, dryPCM.data(), kBlock * 2,
            packed.data(), static_cast<int>(packed.size()));
    }

    /// Feed `blocks` and drain every chrome snapshot, invoking `fn` on each.
    template <typename Fn>
    int pump(int blocks, Fn&& fn) {
        int got = 0;
        for (int b = 0; b < blocks; ++b) {
            writeBlock();
            const auto deadline = std::chrono::steady_clock::now() + kBlockWait;
            bool saw = false;
            while (std::chrono::steady_clock::now() < deadline) {
                QuantapDSPChrome chrome{};
                if (take(&chrome) == 0) {
                    if (saw) break;
                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                    continue;
                }
                saw = true;
                got += 1;
                fn(chrome);
            }
        }
        return got;
    }
};

double toneAmplitude(const float* pcm, int frames, double hz) {
    double re = 0;
    double im = 0;
    for (int i = 0; i < frames; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (frames - 1));
        const double ph = 2 * M_PI * hz * i / kRate;
        re += w * pcm[static_cast<size_t>(i) * 2] * std::cos(ph);
        im -= w * pcm[static_cast<size_t>(i) * 2] * std::sin(ph);
    }
    return std::sqrt(re * re + im * im);
}

double measuredGainDb(const std::vector<float>& post, const std::vector<float>& pre) {
    const int frames = static_cast<int>(pre.size() / 2);
    const double den = toneAmplitude(pre.data(), frames, kToneHz);
    const double num = toneAmplitude(post.data(), frames, kToneHz);
    QUANTAP_NATIVE_EXPECT(den > 1e-9 && num > 1e-9);
    if (den <= 1e-9 || num <= 1e-9) return 0;
    return 20 * std::log10(num / den);
}

void appendStereo(std::vector<float>& dst, const float* src, int frames) {
    if (src == nullptr || frames <= 0) return;
    dst.insert(dst.end(), src, src + static_cast<size_t>(frames) * 2);
}

void testSourceFeedIsPrePEQAndToneFeedIsPostWhenPEQShapes() {
    PEQHandoffRig rig(true);
    if (rig.run == nullptr) return;
    const double want = 20 * std::log10(quantap_tone_sos_coeff_magnitude(&rig.sos, kToneHz, kRate));
    QUANTAP_NATIVE_EXPECT(std::fabs(want - kGainDb) < 0.01);
    std::vector<float> dry;
    std::vector<float> hold;
    int toneOn = 0;
    int toneOff = 0;
    int mixed = 0;
    int framesOk = 0;
    int got = rig.pump(kHoldDelayBlocks + kSettleBlocks + kMeasureBlocks, [&](const QuantapDSPChrome& c) {
        if (c.toneOn != 0)
            toneOn += 1;
        else
            toneOff += 1;
        if (c.dryFrames == kBlock && c.holdFrames == kBlock) framesOk += 1;
        if (c.toneOn == 0) mixed += 1;
        if (toneOn + toneOff <= kHoldDelayBlocks + kSettleBlocks) return;
        appendStereo(dry, c.dry, c.dryFrames);
        appendStereo(hold, c.hold, c.holdFrames);
    });
    QUANTAP_NATIVE_EXPECT(got > kMeasureBlocks);
    QUANTAP_NATIVE_EXPECT(toneOn > kMeasureBlocks);
    QUANTAP_NATIVE_EXPECT_EQ(toneOff, 0);
    QUANTAP_NATIVE_EXPECT_EQ(mixed, 0);
    QUANTAP_NATIVE_EXPECT_EQ(framesOk, got);
    QUANTAP_NATIVE_EXPECT(static_cast<int>(dry.size()) >= kMeasureBlocks * kBlock * 2);
    if (dry.size() < 2 || hold.size() != dry.size()) return;
    const double post = measuredGainDb(hold, dry);
    QUANTAP_NATIVE_EXPECT(std::fabs(post - want) < 0.25);
}

void testBypassLeavesBothFeedsUnshapedAndToneOff() {
    PEQHandoffRig rig(false);
    if (rig.run == nullptr) return;
    std::vector<float> dry;
    std::vector<float> hold;
    int toneOn = 0;
    int snaps = 0;
    int got = rig.pump(kHoldDelayBlocks + kSettleBlocks + kMeasureBlocks, [&](const QuantapDSPChrome& c) {
        if (c.toneOn != 0) toneOn += 1;
        snaps += 1;
        if (snaps <= kHoldDelayBlocks + kSettleBlocks) return;
        appendStereo(dry, c.dry, c.dryFrames);
        appendStereo(hold, c.hold, c.holdFrames);
    });
    QUANTAP_NATIVE_EXPECT(got > kMeasureBlocks);
    QUANTAP_NATIVE_EXPECT_EQ(toneOn, 0);
    if (dry.size() < 2 || hold.size() != dry.size()) return;
    QUANTAP_NATIVE_EXPECT(std::fabs(measuredGainDb(hold, dry)) < 0.1);
}

void testMidStreamSwitchDoesNotMixOrLeaveStaleTone() {
    PEQHandoffRig rig(false);
    if (rig.run == nullptr) return;
    const int primed = rig.pump(kHoldDelayBlocks + 4, [](const QuantapDSPChrome&) {});
    QUANTAP_NATIVE_EXPECT(primed > 0);
    rig.publishPEQ(true);
    const double want = 20 * std::log10(quantap_tone_sos_coeff_magnitude(&rig.sos, kToneHz, kRate));
    int sawOn = 0;
    int offAfterOn = 0;
    std::vector<float> dryOn;
    std::vector<float> holdOn;
    int afterOn = 0;
    const int turnedOn = rig.pump(kHoldDelayBlocks + kSettleBlocks + kMeasureBlocks, [&](const QuantapDSPChrome& c) {
        if (c.toneOn != 0) sawOn += 1;
        if (sawOn == 0) return;
        if (c.toneOn == 0) offAfterOn += 1;
        afterOn += 1;
        if (afterOn <= kHoldDelayBlocks + kSettleBlocks) return;
        appendStereo(dryOn, c.dry, c.dryFrames);
        appendStereo(holdOn, c.hold, c.holdFrames);
    });
    QUANTAP_NATIVE_EXPECT(turnedOn > kMeasureBlocks);
    QUANTAP_NATIVE_EXPECT(sawOn > kMeasureBlocks);
    QUANTAP_NATIVE_EXPECT_EQ(offAfterOn, 0);
    QUANTAP_NATIVE_EXPECT(dryOn.size() > 2 && holdOn.size() == dryOn.size());
    if (dryOn.size() > 2 && holdOn.size() == dryOn.size()) {
        QUANTAP_NATIVE_EXPECT(std::fabs(measuredGainDb(holdOn, dryOn) - want) < 0.25);
    }
    rig.publishPEQ(false);
    int sawOff = 0;
    int staleOn = 0;
    std::vector<float> dryOff;
    std::vector<float> holdOff;
    int afterOff = 0;
    const int turnedOff = rig.pump(kHoldDelayBlocks + kSettleBlocks + kMeasureBlocks, [&](const QuantapDSPChrome& c) {
        if (c.toneOn == 0) sawOff += 1;
        if (sawOff == 0) return;
        if (c.toneOn != 0) staleOn += 1;
        afterOff += 1;
        if (afterOff <= kHoldDelayBlocks + kSettleBlocks) return;
        appendStereo(dryOff, c.dry, c.dryFrames);
        appendStereo(holdOff, c.hold, c.holdFrames);
    });
    QUANTAP_NATIVE_EXPECT(turnedOff > kMeasureBlocks);
    QUANTAP_NATIVE_EXPECT(sawOff > kMeasureBlocks);
    QUANTAP_NATIVE_EXPECT_EQ(staleOn, 0);
    QUANTAP_NATIVE_EXPECT(dryOff.size() > 2 && holdOff.size() == dryOff.size());
    if (dryOff.size() > 2 && holdOff.size() == dryOff.size()) {
        QUANTAP_NATIVE_EXPECT(std::fabs(measuredGainDb(holdOff, dryOff)) < 0.1);
    }
}

} // namespace

QUANTAP_NATIVE_BELT_VOID(AnalyserPEQHandoffPolicyTests) {
    testSourceFeedIsPrePEQAndToneFeedIsPostWhenPEQShapes();
    testBypassLeavesBothFeedsUnshapedAndToneOff();
    testMidStreamSwitchDoesNotMixOrLeaveStaleTone();
}
