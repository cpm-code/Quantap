#pragma once

#include "QuantapTestHooks.h"

#if QUANTAP_TEST_HOOKS

#include <AudioToolbox/AudioUnit.h>
#include <CoreAudio/AudioHardware.h>
#include <stdint.h>

#include "QuantapCBridge.h"

QUANTAP_EXTERN_C_BEGIN

void quantap_dac_auhal_test_enable(int on);
void quantap_dac_auhal_test_set_stop_fails(int on);
void quantap_dac_auhal_test_set_uninitialize_fails(int on);
void quantap_dac_auhal_test_set_dispose_fails(int on);
void quantap_dac_auhal_test_set_start_fails(int on);

int quantap_dac_auhal_test_stop(AudioUnit unit, OSStatus* status);
int quantap_dac_auhal_test_uninitialize(AudioUnit unit, OSStatus* status);
int quantap_dac_auhal_test_initialize(AudioUnit unit, OSStatus* status);
int quantap_dac_auhal_test_start(AudioUnit unit, OSStatus* status);
int quantap_dac_auhal_test_stop_uninitialize(AudioUnit unit, OSStatus* status);
int quantap_dac_auhal_test_set_stream_format_input(
    AudioUnit unit, AudioStreamBasicDescription* asbd, OSStatus* status);
int quantap_dac_auhal_test_get_stream_format_input(
    AudioUnit unit, AudioStreamBasicDescription* out_asbd, OSStatus* status);
int quantap_dac_auhal_test_find_hal_output(AudioComponent* out, OSStatus* status);
int quantap_dac_auhal_test_instance_new(AudioComponentInstance* outUnit, OSStatus* status);
int quantap_dac_auhal_test_enable_output_io(AudioUnit unit, OSStatus* status);
int quantap_dac_auhal_test_set_current_device(
    AudioUnit unit, AudioDeviceID device, OSStatus* status);
int quantap_dac_auhal_test_set_max_frames_per_slice(
    AudioUnit unit, UInt32 maxFrames, OSStatus* status);
int quantap_dac_auhal_test_register_render_callback(
    AudioUnit unit, AURenderCallback callback, void* refCon, OSStatus* status);
int quantap_dac_auhal_test_dispose(AudioUnit unit, OSStatus* status);

/// Calls the registered render callback once with its refCon. Returns the
/// callback status, or -1 unless the fake unit is initialised and started.
int quantap_dac_auhal_test_render(AudioUnit unit, UInt32 frames, AudioBufferList* abl);
/// Successful starts on this fake unit; -1 when it is not a fake unit.
int quantap_dac_auhal_test_start_count(AudioUnit unit);
/// Last MaximumFramesPerSlice set on this fake unit; 0 when unset or not a fake unit.
UInt32 quantap_dac_auhal_test_max_frames(AudioUnit unit);

QUANTAP_EXTERN_C_END

#endif
