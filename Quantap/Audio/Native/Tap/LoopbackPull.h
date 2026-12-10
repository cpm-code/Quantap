#pragma once

#include "QuantapAtomic.h"
#include <AudioToolbox/AudioUnit.h>
#include "TapPathHandoff.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapLoopbackPull QuantapLoopbackPull;

QuantapLoopbackPull* _Nullable quantap_loopback_pull_create(void);
void quantap_loopback_pull_destroy(QuantapLoopbackPull* _Nullable pull);
void quantap_loopback_pull_bind(
    QuantapLoopbackPull* _Nullable pull,
    AudioUnit _Nullable unit,
    AudioBufferList* _Nullable abl,
    int bufferCount,
    int channels,
    int interleaved,
    int bytesPerFrame,
    int totalBytes,
    QuantapTapHandoff* _Nullable handoff);
/// Copies the rendered ABL into the TAP handoff without packing on the HAL thread.
void quantap_loopback_pull_publish(QuantapLoopbackPull* _Nullable pull);
/// Renders input bus into the bound ABL and publishes to the TAP handoff (`inRefCon` is `QuantapLoopbackPull*`).
OSStatus quantapLoopbackAURender(
    void* _Nullable inRefCon,
    AudioUnitRenderActionFlags* _Nullable ioActionFlags,
    const AudioTimeStamp* _Nullable inTimeStamp,
    UInt32 inBusNumber,
    UInt32 inNumberFrames,
    AudioBufferList* _Nullable ioData) QUANTAP_RT;

AURenderCallback quantapLoopbackRenderCallback(void);

QUANTAP_C_BRIDGE_END
