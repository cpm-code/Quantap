#pragma once

#include "TapPath.h"
#include <AudioToolbox/AudioToolbox.h>

namespace quantap::native_test {

inline QuantapTapPathPlan makeDefaultTapPathPlan(
    void* ingressRing = nullptr,
    void* egressRing = nullptr,
    int ingestOn = 1,
    int isFloat = 1,
    int containerBytes = 4,
    int channels = 2,
    int bits = 32,
    double rate = 48000.0,
    int alignedHigh = 1,
    int planar = 0) {
    QuantapTapPathPlan plan{};
    plan.ingressRing = ingressRing;
    plan.egressRing = egressRing;
    plan.ingestOn = ingestOn;
    plan.isFloat = isFloat;
    plan.containerBytes = containerBytes;
    plan.channels = channels;
    plan.bits = bits;
    plan.mixRate = rate;
    plan.tapRate = rate;
    plan.outRate = rate;
    plan.alignedHigh = alignedHigh;
    plan.planar = planar;
    return plan;
}

inline QuantapTapPathPlan makeIntegerTapPlan(
    int channels, int containerBytes, int bits = 0, int alignedHigh = 0, int planar = 0) {
    QuantapTapPathPlan plan{};
    plan.channels = channels;
    plan.containerBytes = containerBytes;
    plan.bits = bits;
    plan.alignedHigh = alignedHigh;
    plan.planar = planar;
    return plan;
}

inline AudioBufferList makeStereoABL(void* data, UInt32 byteSize, UInt32 channels = 2) {
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0] = {channels, byteSize, data};
    return abl;
}

} // namespace quantap::native_test
