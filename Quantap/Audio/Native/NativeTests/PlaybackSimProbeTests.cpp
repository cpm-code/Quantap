#include "DACAUHALBridgeTest.h"
#include "NativeTestAssert.hpp"
#include "PlaybackSimMusic.hpp"
#include "PlaybackSimProbe.hpp"
#include "PlaybackSimWorld.hpp"

#include <vector>

namespace {

using namespace quantap::playback_sim;

constexpr double k96 = 96000.0;
constexpr double k768 = 768000.0;
constexpr int kBlock = 512;

struct Feeder {
    Probe& probe;
    double dacHz;
    uint64_t tNs = 0;
    uint64_t n = 0;

    void tone(int frames, double sourceHz, double gainFrom = 1.0, double gainTo = 1.0) {
        std::vector<double> l(kBlock), r(kBlock);
        for (int done = 0; done < frames; done += kBlock) {
            const int len = std::min(kBlock, frames - done);
            for (int i = 0; i < len; ++i) {
                const double g = gainFrom + (gainTo - gainFrom) * (done + i) / std::max(frames, 1);
                l[i] = g * sourceSample(n, sourceHz, sourceHz);
                r[i] = -l[i];
                n += 1;
            }
            push(l, r, len);
        }
    }
    void silence(int frames) {
        std::vector<double> z(kBlock, 0.0);
        for (int done = 0; done < frames; done += kBlock) push(z, z, std::min(kBlock, frames - done));
    }
    void push(const std::vector<double>& l, const std::vector<double>& r, int len) {
        probe.onRender(tNs, dacHz, l.data(), r.data(), len);
        tNs += static_cast<uint64_t>(len * 1e9 / dacHz);
    }
};

void testCleanToneAtEitherRatePasses() {
    for (double hz : {k96, k768}) {
        Probe p;
        Feeder f{p, hz};
        f.tone(static_cast<int>(hz / 2), hz);
        QUANTAP_NATIVE_EXPECT(!p.offPitch().hit);
        QUANTAP_NATIVE_EXPECT(!p.silence().hit);
        QUANTAP_NATIVE_EXPECT(p.goodHalfPeriods() > 990);
        QUANTAP_NATIVE_EXPECT_EQ(p.offHalfPeriods(), 0);
    }
}

void testEightTimesStaleAudioFlagged() {
    Probe p;
    Feeder f{p, k768};
    f.tone(kBlock * 40, k768);
    f.tone(kBlock * 8, k96);
    QUANTAP_NATIVE_EXPECT(p.offPitch().hit);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(p.offPitch().ratio, 8.0, 0.02);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(p.offPitch().impliedHz, k96, 200.0);
}

void testEighthStaleAudioFlagged() {
    Probe p;
    Feeder f{p, k96};
    f.tone(kBlock * 20, k96);
    f.tone(kBlock * 60, k768);
    QUANTAP_NATIVE_EXPECT(p.offPitch().hit);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(p.offPitch().ratio, 0.125, 0.001);
    QUANTAP_NATIVE_EXPECT_NEAR_EPS(p.offPitch().impliedHz, k768, 2000.0);
}

void testSpliceAndFadeAreNotStale() {
    Probe p;
    Feeder f{p, k768};
    f.tone(kBlock * 20, k768, 0.0, 1.0);
    f.tone(kBlock * 20, k768);
    f.n += 193;
    f.tone(kBlock * 20, k768);
    f.tone(kBlock * 20, k768, 1.0, 0.0);
    QUANTAP_NATIVE_EXPECT(!p.offPitch().hit);
    QUANTAP_NATIVE_EXPECT(p.offHalfPeriods() <= 2);
}

void testSilenceGapNeedsOneDACPeriod() {
    Probe p;
    p.setSilenceLimit(kBlock);
    Feeder f{p, k768};
    f.tone(kBlock * 40, k768);
    f.silence(kBlock - 32); // zero crossings add quiet frames
    f.tone(kBlock * 40, k768);
    QUANTAP_NATIVE_EXPECT(!p.silence().hit);
    f.silence(kBlock * 3);
    f.tone(kBlock * 4, k768);
    QUANTAP_NATIVE_EXPECT(p.silence().hit);
}

void testSilenceBeforeFirstAudioAndWhileActionPendingIsAllowed() {
    Probe p;
    p.setSilenceLimit(kBlock);
    Feeder f{p, k96};
    f.silence(kBlock * 20);
    f.tone(kBlock * 20, k96);
    p.noteAction(f.tNs, "switch");
    f.silence(kBlock * 20);
    f.tone(kBlock * 20, k96);
    QUANTAP_NATIVE_EXPECT(!p.silence().hit);
}

void testTimeToFirstAudioMeasured() {
    Probe p;
    Feeder f{p, k96};
    f.silence(9600);
    p.noteAction(f.tNs, "act");
    f.silence(14400);
    f.tone(9600, k96);
    QUANTAP_NATIVE_EXPECT_EQ(p.actionCount(), static_cast<size_t>(1));
    const double ttfa = p.ttfaSeconds(0);
    // The first judged half-period ends one period after the first edge.
    QUANTAP_NATIVE_EXPECT(ttfa >= 0.150);
    QUANTAP_NATIVE_EXPECT(ttfa <= 0.150 + 1.5 / kToneHz);
    QUANTAP_NATIVE_EXPECT(p.ttfaSeconds(1) < 0);
}

void testDigestMatchesFNVAndSeesOneBit() {
    std::vector<uint8_t> bytes(4096);
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>((i * 131U) ^ (i >> 3));
    Digest d;
    d.add(bytes.data(), 1000);
    d.add(bytes.data() + 1000, bytes.size() - 1000);
    QUANTAP_NATIVE_EXPECT_EQ(static_cast<int64_t>(d.hash), quantap_fnv1a64(bytes.data(), static_cast<int>(bytes.size())));
    auto runProbe = [](int flip) {
        Probe p;
        Feeder f{p, k96};
        f.tone(kBlock * 10, k96);
        p.log(f.tNs, flip != 0 ? "dac hz=96001" : "dac hz=96000");
        return p.digest();
    };
    QUANTAP_NATIVE_EXPECT_EQ(runProbe(0), runProbe(0));
    QUANTAP_NATIVE_EXPECT(runProbe(0) != runProbe(1));
}

void testDecodeClientWords() {
    AudioStreamBasicDescription f{};
    f.mChannelsPerFrame = 2;
    float left[2] = {0.25f, -0.5f};
    float right[2] = {0.75f, -1.0f};
    struct {
        AudioBufferList list;
        AudioBuffer second;
    } abl{};
    abl.list.mNumberBuffers = 2;
    abl.list.mBuffers[0] = {1, sizeof(left), left};
    abl.second = {1, sizeof(right), right};
    f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsNonInterleaved;
    f.mBytesPerFrame = 4;
    QUANTAP_NATIVE_EXPECT_DBL(decodeSample(f, &abl.list, 1, 0), -0.5);
    QUANTAP_NATIVE_EXPECT_DBL(decodeSample(f, &abl.list, 0, 1), 0.75);
    int32_t words[4] = {static_cast<int32_t>(0x00400000U << 8), static_cast<int32_t>(0xE0000000U), 0, 0};
    abl.list.mNumberBuffers = 1;
    abl.list.mBuffers[0] = {2, sizeof(words), words};
    f.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsAlignedHigh;
    f.mBytesPerFrame = 8;
    f.mBitsPerChannel = 24;
    QUANTAP_NATIVE_EXPECT_DBL(decodeSample(f, &abl.list, 0, 0), 0.5);
    QUANTAP_NATIVE_EXPECT_DBL(decodeSample(f, &abl.list, 0, 1), -0.25);
    uint8_t packed[6] = {0x00, 0x00, 0xC0, 0x00, 0x00, 0x20};
    abl.list.mBuffers[0] = {2, sizeof(packed), packed};
    f.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    f.mBytesPerFrame = 6;
    QUANTAP_NATIVE_EXPECT_DBL(decodeSample(f, &abl.list, 0, 0), -0.5);
    QUANTAP_NATIVE_EXPECT_DBL(decodeSample(f, &abl.list, 0, 1), 0.25);
}

struct RenderSeen {
    void* refCon = nullptr;
    UInt32 frames = 0;
    int calls = 0;
};

OSStatus recordRender(void* refCon, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 frames, AudioBufferList*) {
    auto* seen = static_cast<RenderSeen*>(refCon);
    seen->refCon = refCon;
    seen->frames = frames;
    seen->calls += 1;
    return noErr;
}

/// Float holds the 0.37 LSB offset only below 0.25 FS (0.25 LSB step above).
void testMessyResidualWhenMixDiffersFromFile() {
    const double mix = kPCMRate44100;
    const double file = 96000.0;
    int good = 0;
    int heard = 0;
    int small = 0;
    int bad = 0;
    for (uint64_t n = 0; n < kPCMIntRate44100; ++n) {
        const float onGrid = sourceSample(n, mix, mix);
        if (std::fabs(onGrid) > 1.f / 32768.f) {
            heard += 1;
            good += quantap_grid_sample_rate_kind_float(onGrid) == quantapGridSampleGood ? 1 : 0;
        }
        const float messy = sourceSample(n, mix, file);
        if (std::fabs(messy) > 1.f / 32768.f && std::fabs(messy) < 0.25f) {
            small += 1;
            bad += quantap_grid_sample_rate_kind_float(messy) == quantapGridSampleBad ? 1 : 0;
        }
    }
    QUANTAP_NATIVE_EXPECT_EQ(good, heard);
    QUANTAP_NATIVE_EXPECT(small > kPCMRate44100 / 4);
    QUANTAP_NATIVE_EXPECT_EQ(bad, small);
}

void testFakeAURendersOnlyWhileStarted() {
    quantap_dac_auhal_test_enable(1);
    AudioComponentInstance unit = nullptr;
    OSStatus st = noErr;
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_instance_new(&unit, &st), 1);
    QUANTAP_NATIVE_EXPECT(unit != nullptr);
    RenderSeen seen;
    AudioBufferList abl{};
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_render(unit, 64, &abl), -1);
    (void)quantap_dac_auhal_test_register_render_callback(unit, recordRender, &seen, &st);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_render(unit, 64, &abl), -1);
    (void)quantap_dac_auhal_test_initialize(unit, &st);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_render(unit, 64, &abl), -1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_start_count(unit), 0);
    (void)quantap_dac_auhal_test_start(unit, &st);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_start_count(unit), 1);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_render(unit, 64, &abl), 0);
    QUANTAP_NATIVE_EXPECT_EQ(seen.calls, 1);
    QUANTAP_NATIVE_EXPECT_EQ(seen.frames, 64U);
    QUANTAP_NATIVE_EXPECT(seen.refCon == &seen);
    (void)quantap_dac_auhal_test_stop(unit, &st);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_render(unit, 64, &abl), -1);
    (void)quantap_dac_auhal_test_start(unit, &st);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_start_count(unit), 2);
    QUANTAP_NATIVE_EXPECT_EQ(quantap_dac_auhal_test_start_count(nullptr), -1);
    (void)quantap_dac_auhal_test_dispose(unit, &st);
    quantap_dac_auhal_test_enable(0);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(PlaybackSimProbeTests) {
    testCleanToneAtEitherRatePasses();
    testEightTimesStaleAudioFlagged();
    testEighthStaleAudioFlagged();
    testSpliceAndFadeAreNotStale();
    testSilenceGapNeedsOneDACPeriod();
    testSilenceBeforeFirstAudioAndWhileActionPendingIsAllowed();
    testTimeToFirstAudioMeasured();
    testDigestMatchesFNVAndSeesOneBit();
    testMessyResidualWhenMixDiffersFromFile();
    testDecodeClientWords();
    testFakeAURendersOnlyWhileStarted();
}
