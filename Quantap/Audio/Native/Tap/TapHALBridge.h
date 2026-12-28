#pragma once

#include <CoreAudio/AudioHardware.h>
#include "USBPhysicalFormatBridge.h"
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <sys/types.h>

#include "QuantapCBridge.h"
#include "QuantapTestHooks.h"

QUANTAP_C_BRIDGE_BEGIN

#if defined(__cplusplus) || !defined(__OBJC__)
OSStatus quantap_tap_create_process_tap(void* description, AudioObjectID* out_tap);

OSStatus quantap_tap_translate_pid_to_process(pid_t pid, AudioObjectID* out_process);

OSStatus quantap_tap_create_aggregate(CFDictionaryRef description, AudioObjectID* out_device);

OSStatus quantap_tap_device_start(AudioObjectID device, AudioDeviceIOProcID procID);

OSStatus quantap_tap_create_io_proc(
    AudioObjectID device,
    AudioDeviceIOProc _Nullable proc,
    void* _Nullable clientData,
    AudioDeviceIOProcID _Nullable* _Nonnull outProcID);

/// Must not run after first Start (triggers implicit Stop+Start).
OSStatus quantap_tap_set_buffer_frame_size(AudioObjectID device, UInt32 frames);

OSStatus quantap_tap_get_buffer_frame_size(AudioObjectID device, UInt32* out_frames);

OSStatus quantap_tap_get_buffer_frame_size_range(
    AudioObjectID device,
    Float64* out_min,
    Float64* out_max);

/// Call from tapProbeQueue during mix-set, not the capture HAL worker.
OSStatus quantap_tap_get_device_is_running(AudioObjectID device, UInt32* out_running);

OSStatus quantap_tap_get_process_is_running_output(AudioObjectID process, UInt32* out_running);

OSStatus quantap_tap_get_format(AudioObjectID tap, QuantapPhysicalASBD* out);

OSStatus quantap_tap_set_ioproc_output_enabled(
    AudioObjectID device,
    AudioDeviceIOProcID procID,
    int enabled);

OSStatus quantap_tap_device_stop(AudioObjectID device, AudioDeviceIOProcID procID);
OSStatus quantap_tap_destroy_io_proc(AudioObjectID device, AudioDeviceIOProcID procID);
void quantap_tap_destroy_aggregate(AudioObjectID device);
void quantap_tap_destroy_process_tap(AudioObjectID tap);
#endif

#if QUANTAP_TEST_HOOKS
#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_tap_hal_test_enable(int on);
void quantap_tap_hal_test_set_stop_fails(int on);
void quantap_tap_hal_test_set_destroy_fails(int on);
void quantap_tap_hal_test_set_running_get_fails(int on);
void quantap_tap_hal_test_set_running(int on);
void quantap_tap_hal_test_set_start_fails(int on);
void quantap_tap_hal_test_set_buffer_fails(int on);
#endif
#endif

#if defined(__cplusplus) || !defined(__OBJC__)
int32_t quantap_tap_get_nominal_sample_rate(uint32_t device, double* out_rate);
int32_t quantap_tap_set_nominal_sample_rate(uint32_t device, double rate);
#endif

uint32_t quantap_tap_hal_buffer_frames(double rate);

void quantap_tap_hal_buffer_double_set(int on);
int quantap_tap_hal_buffer_double_enabled(void);

void quantap_tap_hal_workgroup_set(int on);

#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_tap_io_keep_buffer(uint32_t current, uint32_t want);
#endif

uint32_t quantap_tap_io_read_quantum(double liveHz);
int quantap_tap_io_may_consume(int queuedFrames, double liveHz);
int quantap_tap_io_buffer_may_set(int ioStartArmed);
#if defined(__cplusplus) || !defined(__OBJC__)
int quantap_tap_device_start_may(int ioStartArmed);
int quantap_tap_format_write_may_set(int tapMinted, int ioStartArmed);
#endif
int quantap_tap_io_start_gate_may_arm(int ioStartArmed);

enum {
    quantapTapTeardownCallerWorker = 0,
    quantapTapTeardownCallerTerminate = 1
};

/// Worker teardown runs on HAL worker; terminate teardown runs on caller so quit never deadlocks.
int quantap_tap_teardown_admits(int caller, int onHALWorker);

enum {
    quantapTapClockPhaseCreate = 0,
    quantapTapClockPhasePreStart = 1,
    quantapTapClockPhaseStarted = 2,
    quantapTapClockPhaseHold = 3,
    quantapTapClockPhaseMixSet = 4,
    quantapTapClockPhaseStopped = 5
};

enum {
    quantapTapIORunningCacheGet = -1,
    quantapTapIORunningCacheStopped = 0,
    quantapTapIORunningCacheRunning = 1
};

int quantap_bit_exact_diagnostic_may_follow_music_clock(int active);

int quantap_tap_io_running_wait_is_live(int armed, int tapPresent);

/// Failed aggregate leaves tap ID set so Start can retry without a new UUID.
typedef struct QuantapTapInstallCreateResult {
    OSStatus tapStatus;       // cppcheck-suppress uninitMemberVarNoCtor
    AudioObjectID tap;        // cppcheck-suppress uninitMemberVarNoCtor
    OSStatus aggregateStatus; // cppcheck-suppress uninitMemberVarNoCtor
    AudioObjectID aggregate;  // cppcheck-suppress uninitMemberVarNoCtor
} QuantapTapInstallCreateResult;

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_tap_install_create(
    void* _Nullable description,
    CFDictionaryRef _Nullable aggregate,
    QuantapTapInstallCreateResult* _Nullable out);
#endif

void quantap_audio_tap_canonical_planar_float32(
    double sampleRate, uint32_t channels, AudioStreamBasicDescription* _Nullable out);

#if defined(__cplusplus) || !defined(__OBJC__)
void quantap_audio_tap_canonical_integer_pcm(
    double sampleRate,
    uint32_t channels,
    uint32_t bitsPerChannel,
    int32_t packed,
    AudioStreamBasicDescription* _Nullable out);
#endif

QUANTAP_C_BRIDGE_END
