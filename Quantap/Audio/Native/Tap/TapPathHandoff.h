#pragma once

#include "QuantapAtomic.h"
#include <AudioToolbox/AudioUnit.h>
#include <CoreAudio/AudioHardware.h>
#include "TapPath.h"

#include "QuantapCBridge.h"

QUANTAP_C_BRIDGE_BEGIN

typedef struct QuantapTapHandoff QuantapTapHandoff;

enum { quantapTapMaxIOFrames = 8192,
       quantapTapMaxChannels = 8 };

QuantapTapHandoff* _Nullable quantap_tap_handoff_create(QuantapTapIngestFn fn, void* _Nullable ctx);
void quantap_tap_handoff_drain(QuantapTapHandoff* _Nullable handoff);
/// Retire IOProc entry and wait for in-flight callbacks before `AudioDeviceDestroyIOProcID`.
void quantap_tap_handoff_retire(QuantapTapHandoff* _Nullable handoff);
void quantap_tap_handoff_finish_destroy(QuantapTapHandoff* _Nullable handoff);
void quantap_tap_handoff_teardown(QuantapTapHandoff* _Nullable handoff);
void quantap_tap_handoff_destroy(QuantapTapHandoff* _Nullable handoff);
int quantap_tap_handoff_io_inflight(const QuantapTapHandoff* _Nullable handoff);
int quantap_tap_handoff_is_retired(const QuantapTapHandoff* _Nullable handoff);
int quantap_tap_handoff_pending(const QuantapTapHandoff* _Nullable handoff);
uint64_t quantap_tap_handoff_dropped(const QuantapTapHandoff* _Nullable handoff);
int quantap_tap_handoff_retire_epoch(const QuantapTapHandoff* _Nullable handoff);
int quantap_tap_handoff_probe_holds(const QuantapTapHandoff* _Nullable handoff);
/// Pack thread only: take a second hold on the packing slot so its PCM stays pinned after pack.
int quantap_tap_handoff_borrow_packing(QuantapTapHandoff* _Nullable handoff);
void quantap_tap_handoff_release_borrow(QuantapTapHandoff* _Nullable handoff, int slotIndex);

OSStatus quantapTapIOProc(
    UInt32 inDevice,
    const AudioTimeStamp* _Nullable inNow,
    const AudioBufferList* _Nullable inInputData,
    const AudioTimeStamp* _Nullable inInputTime,
    AudioBufferList* _Nullable outOutputData,
    const AudioTimeStamp* _Nullable inOutputTime,
    void* _Nullable inClientData) QUANTAP_RT;

AudioDeviceIOProc quantapTapIOCallback(void);

QUANTAP_C_BRIDGE_END
