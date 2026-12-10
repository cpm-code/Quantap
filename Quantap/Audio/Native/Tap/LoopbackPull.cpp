#include "QuantapAtomic.h"
#include "AudioDeadline.h"
#include "AudioDeadlineShared.h"
#include "PCMRateConverter.h"
#include "LockFreePCMRingBuffer.hpp"
#include "SpectrumFFT.h"
#include "GridHuntListen.h"
#include "PolicyTables.h"
#include "TapSlidingGrid.h"
#include "TapGridBins.h"
#include "QuantapRTLog.h"
#include "QuantapWake.hpp"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <memory>
#include <cstdio>
#include <utility>
#include <vector>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <arm_neon.h>

#include "LoopbackPull.h"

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
    void* pcm = nullptr;
    void* ablRaw = nullptr;
};

QuantapLoopbackPull* quantap_loopback_pull_create(void) {
    return std::make_unique<QuantapLoopbackPull>().release();
}

void quantap_loopback_pull_free_abl(QuantapLoopbackPull* pull) {
    if (pull == nullptr) return;
    pull->abl = nullptr;
    if (pull->ablRaw != nullptr) {
        std::free(pull->ablRaw);
        pull->ablRaw = nullptr;
    }
    if (pull->pcm != nullptr) {
        std::free(pull->pcm);
        pull->pcm = nullptr;
    }
    pull->totalBytes = 0;
    pull->bufferCount = 0;
}

void quantap_loopback_pull_destroy(QuantapLoopbackPull* pull) {
    if (pull == nullptr) return;
    quantap_loopback_pull_free_abl(pull);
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

void quantap_loopback_pull_publish(QuantapLoopbackPull* pull) {
    if (pull == nullptr || pull->abl == nullptr || pull->handoff == nullptr) return;
    quantapTapIOProc(0, nullptr, pull->abl, nullptr, nullptr, nullptr, pull->handoff);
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
    int bytes = (int)inNumberFrames * pull->bytesPerFrame;
    if (buffers > pull->bufferCount || bytes > cap || bytes < 0) return kAudio_ParamError;
    for (int i = 0; i < buffers; i++) {
        pull->abl->mBuffers[i].mNumberChannels = pull->interleaved ? (UInt32)pull->channels : 1;
        pull->abl->mBuffers[i].mDataByteSize = (UInt32)bytes;
    }
    OSStatus err = AudioUnitRender(
        pull->unit, ioActionFlags, inTimeStamp, inBusNumber, inNumberFrames, pull->abl);
    if (err != noErr) return err;
    quantap_loopback_pull_publish(pull);
    return noErr;
}

AURenderCallback quantapLoopbackRenderCallback(void) {
    return quantapLoopbackAURender;
}

} // extern "C"
