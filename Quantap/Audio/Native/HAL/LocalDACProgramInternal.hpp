#pragma once

#include "LocalDACProgram.h"

#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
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
int unhogOutput(uint32_t device);
int readFirstPhysical(uint32_t device, QuantapPhysicalASBD* out);
int copyOutputStreams(uint32_t device, uint32_t* out, int cap);
int copyNominalRates(uint32_t device, double* out, int cap);
int copyDeviceFormats(uint32_t device, QuantapRangedPhysicalFormat* out, int cap);
int copyStreamFormats(uint32_t stream, QuantapRangedPhysicalFormat* out, int cap);
int loopbackDriver(uint32_t device);
int loopbackDriverFromProbe(
    int channelGetFailed,
    int32_t inCh,
    int32_t outCh,
    int haveName,
    int haveUID,
    const char* name,
    const char* uid);
int32_t setNominalRate(uint32_t device, double rate);
int readNominal(uint32_t device, double* out);
/// ~10 ms (or ~20 ms when double-period is on) at the device's rate, not the TAP rate.
int setOutputBuffer(uint32_t device, double rate);
int32_t setStreamPhysical(uint32_t stream, const QuantapPhysicalASBD* format);
int32_t getStreamPhysical(uint32_t stream, QuantapPhysicalASBD* out);

using quantap::hal::asbdFromPod;
using quantap::hal::podFromASBD;

int clockAlready(uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits);
int setOutputSampleRate(
    uint32_t device, double rate, int bitDepth, int matchPipe, int hasWant, int wantBits, int mixDump);

} // namespace dacprog
} // namespace quantap
