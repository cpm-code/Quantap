#pragma once

#include "LocalDACProgram.h"

#include "AudioDeadlinePolicy.h"
#include "DACAUHALDoor.h"
#include "EgressRateDoor.h"
#include "MixPlaybackDoor.h"

#include <AudioToolbox/AudioToolbox.h>
#include <stdio.h>

namespace quantap {
namespace dacprog {

QuantapOutputClockSkipView readSkip();
void rememberSkip(const QuantapOutputClockSkipView& entry);
void logMix(int level, const char* line);

int hogOutput(uint32_t device);
void unhogOutput(uint32_t device);
int readFirstPhysical(uint32_t device, QuantapPhysicalASBD* out);
int copyOutputStreams(uint32_t device, uint32_t* out, int cap);
int copyNominalRates(uint32_t device, double* out, int cap);
int copyDeviceFormats(uint32_t device, QuantapRangedPhysicalFormat* out, int cap);
int copyStreamFormats(uint32_t stream, QuantapRangedPhysicalFormat* out, int cap);
int loopbackDriver(uint32_t device);
int32_t setNominalRate(uint32_t device, double rate);
int readNominal(uint32_t device, double* out);
/// ~10 ms (or ~20 ms when double-period is on) at the device's rate, not the TAP rate.
void setOutputBuffer(uint32_t device, double rate);
int32_t setStreamPhysical(uint32_t stream, const QuantapPhysicalASBD* format);
int32_t getStreamPhysical(uint32_t stream, QuantapPhysicalASBD* out);

inline AudioStreamBasicDescription asbdFromPod(const QuantapPhysicalASBD& pod) {
    AudioStreamBasicDescription asbd{};
    asbd.mSampleRate = pod.sampleRate;
    asbd.mFormatID = pod.formatID;
    asbd.mFormatFlags = pod.formatFlags;
    asbd.mBytesPerPacket = pod.bytesPerPacket;
    asbd.mFramesPerPacket = pod.framesPerPacket;
    asbd.mBytesPerFrame = pod.bytesPerFrame;
    asbd.mChannelsPerFrame = pod.channelsPerFrame;
    asbd.mBitsPerChannel = pod.bitsPerChannel;
    asbd.mReserved = pod.reserved;
    return asbd;
}

inline QuantapPhysicalASBD podFromASBD(const AudioStreamBasicDescription& asbd) {
    QuantapPhysicalASBD pod{};
    pod.sampleRate = asbd.mSampleRate;
    pod.formatID = asbd.mFormatID;
    pod.formatFlags = asbd.mFormatFlags;
    pod.bytesPerPacket = asbd.mBytesPerPacket;
    pod.framesPerPacket = asbd.mFramesPerPacket;
    pod.bytesPerFrame = asbd.mBytesPerFrame;
    pod.channelsPerFrame = asbd.mChannelsPerFrame;
    pod.bitsPerChannel = asbd.mBitsPerChannel;
    pod.reserved = asbd.mReserved;
    return pod;
}

int clockAlready(uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits);
int setOutputSampleRate(
    uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits, int mixDump);

} // namespace dacprog
} // namespace quantap
