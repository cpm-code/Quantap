#pragma once

#include <AudioToolbox/AudioUnit.h>
#include <CoreAudio/AudioHardware.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

int quantap_dac_auhal_defers_client_restart_for_pipe_rebuild(int rebuildsPipe);

int quantap_dac_auhal_want_integer_client(int usbOwned, int declined);

enum {
    quantapDACSilentEnterFadeOut = 1,
    quantapDACSilentEnterHold = 2,
    quantapDACSilentEnterResumeAccepting = 4
};

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dac_silent_switch_enter_plan(int alreadySilent, float gain);
#endif
enum {
    quantapDACSilentResumeNone = 0,
    quantapDACSilentResumeBitPerfect = 1,
    quantapDACSilentResumeFade = 2,
    quantapDACSilentResumeSnap = 3
};

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_dac_silent_switch_resume_gain_plan(int analogOwned, float gain);
#endif

int quantap_dac_auhal_initialize_succeeded(OSStatus status);

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#include "DACAUHALBridgeVolume.h"
#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
OSStatus quantap_dac_auhal_stop(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_uninitialize(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_initialize(AudioUnit _Nullable unit);
#endif

/// Initialize; on integer-layout failure, uninitialize, install `fallback`, and retry.
typedef struct QuantapDACInitFallback {
    AudioStreamBasicDescription client; // cppcheck-suppress uninitMemberVarNoCtor
    int triedInteger;                   // cppcheck-suppress uninitMemberVarNoCtor
    OSStatus status;                    // cppcheck-suppress uninitMemberVarNoCtor
    int formatRejected;                 // cppcheck-suppress uninitMemberVarNoCtor
} QuantapDACInitFallback;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_auhal_initialize_with_float_fallback(
    AudioUnit _Nullable unit,
    AudioStreamBasicDescription client,
    int triedInteger,
    int integerLayout,
    int alreadyInitializedOK,
    const AudioStreamBasicDescription* _Nullable fallback,
    QuantapDACInitFallback* _Nullable out);

OSStatus quantap_dac_auhal_start(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_stop_uninitialize(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_set_stream_format_input(
    AudioUnit _Nullable unit, AudioStreamBasicDescription* _Nonnull asbd);
#endif

/// Integer AUHAL Input candidates: physical ASBD at `rate`, then its planar/interleaved twin (0 if non-integer).
int quantap_dac_integer_client_candidates(
    const AudioStreamBasicDescription* _Nullable physical,
    double rate,
    AudioStreamBasicDescription* _Nullable out,
    int cap);

/// Tries integer candidates when `wantInteger` and physical rate matches `clock`; otherwise non-interleaved float.
typedef struct QuantapDACInputClientResult {
    AudioStreamBasicDescription client;
    // cppcheck-suppress uninitMemberVarNoCtor
    int triedInteger;
    // cppcheck-suppress uninitMemberVarNoCtor
    OSStatus status;
} QuantapDACInputClientResult;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_dac_auhal_apply_input_client(
    AudioUnit _Nullable unit,
    double clock,
    int wantInteger,
    const AudioStreamBasicDescription* _Nullable physical,
    QuantapDACInputClientResult* _Nonnull out);
OSStatus quantap_dac_auhal_get_stream_format_input(
    AudioUnit _Nullable unit, AudioStreamBasicDescription* _Nonnull out_asbd);
#endif
OSStatus quantap_dac_auhal_find_hal_output(
    AudioComponent _Nullable* _Nonnull out);
#if defined(__cplusplus) || !defined(__OBJC__)
OSStatus quantap_dac_auhal_instance_new(
    AudioComponent _Nonnull component,
    AudioComponentInstance _Nullable* _Nonnull outUnit);
/// Output EnableIO only. Never Input — that is a Microphone mint.
OSStatus quantap_dac_auhal_enable_output_io(AudioUnit _Nullable unit);
OSStatus quantap_dac_auhal_set_current_device(
    AudioUnit _Nullable unit, AudioDeviceID device);
/// MaximumFramesPerSlice on Global scope element 0 before AudioUnitInitialize.
OSStatus quantap_dac_auhal_set_max_frames_per_slice(
    AudioUnit _Nullable unit, UInt32 maxFrames);
OSStatus quantap_dac_auhal_register_render_callback(
    AudioUnit _Nullable unit,
    AURenderCallback _Nullable callback,
    void* _Nullable refCon);
OSStatus quantap_dac_auhal_dispose(AudioUnit _Nullable unit);
#endif
#ifdef __clang__
#pragma clang assume_nonnull end
#endif
#ifdef __cplusplus
}
#endif
