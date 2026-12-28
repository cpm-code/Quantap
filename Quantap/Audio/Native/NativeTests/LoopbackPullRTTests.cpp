#include "LoopbackPull.h"
#include "NativeTestAssert.hpp"
#include "TapPathHandoff.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudioTypes.h>
#include <cstdint>

namespace {

void testLoopbackAURenderGuardsAndPublish() {
    QuantapLoopbackPull* pull = quantap_loopback_pull_create();
    QUANTAP_NATIVE_EXPECT(pull != nullptr);
    if (pull == nullptr) return;

    QuantapTapHandoff* handoff = quantap_tap_handoff_create(nullptr, nullptr);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);

    float pcm[16] = {};
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = sizeof(pcm);
    abl.mBuffers[0].mData = pcm;

    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp ts{};

    // Unbound and null refcon paths exercise QuantapFTZScope under RTSan.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantapLoopbackAURender(nullptr, &flags, &ts, 0, 8, nullptr), kAudio_ParamError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantapLoopbackAURender(pull, &flags, &ts, 0, 8, nullptr), kAudio_ParamError);

    quantap_loopback_pull_bind(pull, nullptr, &abl, 1, 2, 1, 8, static_cast<int>(sizeof(pcm)), handoff);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantapLoopbackAURender(pull, &flags, &ts, 0, 8, nullptr), kAudio_ParamError);

    // Non-null sentinel unit is never dereferenced when inNumberFrames overflows cap.
    auto fakeUnit = reinterpret_cast<AudioUnit>(static_cast<uintptr_t>(0x1000));
    quantap_loopback_pull_bind(pull, fakeUnit, &abl, 1, 2, 1, 8, static_cast<int>(sizeof(pcm)), handoff);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantapLoopbackAURender(pull, &flags, &ts, 0, UINT32_MAX, nullptr), kAudio_ParamError);
    // 0x20000001u * 8 wraps to +8 <= cap in 32-bit multiply; must still be rejected.
    QUANTAP_NATIVE_EXPECT_EQ(
        quantapLoopbackAURender(pull, &flags, &ts, 0, 0x20000001u, nullptr), kAudio_ParamError);
    QUANTAP_NATIVE_EXPECT_EQ(
        quantapLoopbackAURender(pull, &flags, &ts, 0, 9, nullptr), kAudio_ParamError);

    quantap_loopback_pull_publish(pull);
    quantap_loopback_pull_bind(pull, nullptr, nullptr, 0, 0, 0, 0, 0, nullptr);
    quantap_loopback_pull_destroy(pull);
    quantap_tap_handoff_retire(handoff);
    quantap_tap_handoff_finish_destroy(handoff);
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(LoopbackPullRTTests) {
    testLoopbackAURenderGuardsAndPublish();
}
