#include "LoopbackPull.h"
#include "QuantapThreadPolicy.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>

extern "C" {

struct QuantapLoopbackPull {
    AudioUnit unit = nullptr;
    AudioBufferList* abl = nullptr;
    int bufferCount = 0;
    int channels = 1;
    int interleaved = 1;
    int bytesPerFrame = 8;
    int totalBytes = 0;
    QuantapTapHandoff* handoff = nullptr;
};

QuantapLoopbackPull* quantap_loopback_pull_create(void) {
    return std::make_unique<QuantapLoopbackPull>().release();
}

void quantap_loopback_pull_destroy(QuantapLoopbackPull* pull) {
    if (pull == nullptr) return;
    auto owned = std::unique_ptr<QuantapLoopbackPull>(pull);
}

void quantap_loopback_pull_bind(
    QuantapLoopbackPull* pull,
    AudioUnit unit,
    AudioBufferList* abl,
    int bufferCount,
    int channels,
    int interleaved,
    int bytesPerFrame,
    int totalBytes,
    QuantapTapHandoff* handoff) {
    if (pull == nullptr) return;
    pull->unit = unit;
    pull->abl = abl;
    pull->bufferCount = bufferCount;
    pull->channels = std::max(channels, 1);
    pull->interleaved = interleaved ? 1 : 0;
    pull->bytesPerFrame = std::max(bytesPerFrame, 1);
    pull->totalBytes = std::max(totalBytes, 0);
    pull->handoff = handoff;
}

static void quantap_loopback_pull_publish_at(
    QuantapLoopbackPull* pull, const AudioTimeStamp* inTimeStamp) QUANTAP_RT {
    if (pull == nullptr || pull->abl == nullptr || pull->handoff == nullptr) return;
    quantapTapIOProc(0, nullptr, pull->abl, inTimeStamp, nullptr, nullptr, pull->handoff);
}

void quantap_loopback_pull_publish(QuantapLoopbackPull* pull) {
    quantap_loopback_pull_publish_at(pull, nullptr);
}

OSStatus quantapLoopbackAURender(
    void* inRefCon,
    AudioUnitRenderActionFlags* ioActionFlags,
    const AudioTimeStamp* inTimeStamp,
    UInt32 inBusNumber,
    UInt32 inNumberFrames,
    AudioBufferList*) QUANTAP_RT {
    QuantapFTZScope ftz;
    auto* pull = static_cast<QuantapLoopbackPull*>(inRefCon);
    if (pull == nullptr || pull->unit == nullptr || pull->abl == nullptr) return kAudio_ParamError;
    int buffers = pull->interleaved ? 1 : pull->channels;
    int cap = pull->bufferCount > 0 ? pull->totalBytes / pull->bufferCount : 0;
    const uint64_t bytes64 = static_cast<uint64_t>(inNumberFrames) * static_cast<uint64_t>(pull->bytesPerFrame);
    if (buffers > pull->bufferCount || bytes64 > static_cast<uint64_t>(std::max(cap, 0))) return kAudio_ParamError;
    const UInt32 bytes = static_cast<UInt32>(bytes64);
    for (int i = 0; i < buffers; i++) {
        pull->abl->mBuffers[i].mNumberChannels = pull->interleaved ? (UInt32)pull->channels : 1;
        pull->abl->mBuffers[i].mDataByteSize = bytes;
    }
    OSStatus err = AudioUnitRender(
        pull->unit, ioActionFlags, inTimeStamp, inBusNumber, inNumberFrames, pull->abl);
    if (err != noErr) return err;
    quantap_loopback_pull_publish_at(pull, inTimeStamp);
    return noErr;
}

} // extern "C"
