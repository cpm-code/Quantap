#include "DACAUHALBridgeTest.h"
#include <memory>

#if QUANTAP_TEST_HOOKS

#include <cstring>
#include <new>

namespace {

constexpr uint32_t kMagic = 0x51544155u; // QTAU

struct FakeAU {
    uint32_t magic;
    AudioStreamBasicDescription format;
    AudioDeviceID device;
    UInt32 maxFrames;
    int initialized;
    int started;
    int startCount;
    AURenderCallback callback;
    void* refCon;
};

int gEnabled = 0;
int gStopFails = 0;
int gUninitFails = 0;
int gDisposeFails = 0;
int gStartFails = 0;

FakeAU* asFake(AudioUnit unit) {
    if (unit == nullptr) return nullptr;
    auto* fake = reinterpret_cast<FakeAU*>(unit);
    return fake->magic == kMagic ? fake : nullptr;
}

OSStatus okOrIllegal(AudioUnit unit, FakeAU** out) {
    FakeAU* fake = asFake(unit);
    if (fake == nullptr) return static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    if (out != nullptr) *out = fake;
    return noErr;
}

} // namespace

extern "C" {

void quantap_dac_auhal_test_enable(int on) {
    gEnabled = on ? 1 : 0;
    if (gEnabled == 0) {
        gStopFails = 0;
        gUninitFails = 0;
        gDisposeFails = 0;
        gStartFails = 0;
    }
}

void quantap_dac_auhal_test_set_stop_fails(int on) { gStopFails = on ? 1 : 0; }

void quantap_dac_auhal_test_set_uninitialize_fails(int on) { gUninitFails = on ? 1 : 0; }

void quantap_dac_auhal_test_set_dispose_fails(int on) { gDisposeFails = on ? 1 : 0; }

void quantap_dac_auhal_test_set_start_fails(int on) { gStartFails = on ? 1 : 0; }

int quantap_dac_auhal_test_stop(AudioUnit unit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr && gStopFails != 0) {
        err = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    } else if (err == noErr) {
        fake->started = 0;
    }
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_uninitialize(AudioUnit unit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr && gUninitFails != 0) {
        err = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    } else if (err == noErr) {
        fake->initialized = 0;
        fake->started = 0;
    }
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_initialize(AudioUnit unit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    const OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr) fake->initialized = 1;
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_start(AudioUnit unit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr && gStartFails != 0) {
        err = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    } else if (err == noErr) {
        fake->started = 1;
        fake->startCount += 1;
    }
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_stop_uninitialize(AudioUnit unit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr && gStopFails != 0) {
        err = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    } else if (err == noErr && gUninitFails != 0) {
        fake->started = 0;
        err = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    } else if (err == noErr) {
        fake->started = 0;
        fake->initialized = 0;
    }
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_set_stream_format_input(
    AudioUnit unit, AudioStreamBasicDescription* asbd, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr && asbd == nullptr) {
        err = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    } else if (err == noErr) {
        fake->format = *asbd;
    }
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_get_stream_format_input(
    AudioUnit unit, AudioStreamBasicDescription* out_asbd, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr && out_asbd == nullptr) {
        err = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
    } else if (err == noErr) {
        *out_asbd = fake->format;
    }
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_find_hal_output(AudioComponent* out, OSStatus* status) {
    if (gEnabled == 0) return 0;
    if (out == nullptr) {
        if (status != nullptr) *status = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        return 1;
    }
    *out = reinterpret_cast<AudioComponent>(static_cast<uintptr_t>(1));
    if (status != nullptr) *status = noErr;
    return 1;
}

int quantap_dac_auhal_test_instance_new(AudioComponentInstance* outUnit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    if (outUnit == nullptr) {
        if (status != nullptr) *status = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        return 1;
    }
    auto fakeOwned = std::unique_ptr<FakeAU>(new (std::nothrow) FakeAU{});
    FakeAU* fake = fakeOwned.get();
    if (fake == nullptr) {
        if (status != nullptr) *status = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        return 1;
    }
    fake->magic = kMagic;
    *outUnit = reinterpret_cast<AudioComponentInstance>(fakeOwned.release());
    if (status != nullptr) *status = noErr;
    return 1;
}

int quantap_dac_auhal_test_enable_output_io(AudioUnit unit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    if (status != nullptr) *status = okOrIllegal(unit, &fake);
    return 1;
}

int quantap_dac_auhal_test_set_current_device(
    AudioUnit unit, AudioDeviceID device, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    const OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr) fake->device = device;
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_set_max_frames_per_slice(
    AudioUnit unit, UInt32 maxFrames, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    const OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr) fake->maxFrames = maxFrames;
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_register_render_callback(
    AudioUnit unit, AURenderCallback callback, void* refCon, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = nullptr;
    const OSStatus err = okOrIllegal(unit, &fake);
    if (err == noErr) {
        fake->callback = callback;
        fake->refCon = refCon;
    }
    if (status != nullptr) *status = err;
    return 1;
}

int quantap_dac_auhal_test_dispose(AudioUnit unit, OSStatus* status) {
    if (gEnabled == 0) return 0;
    FakeAU* fake = asFake(unit);
    if (fake == nullptr) {
        if (status != nullptr) *status = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        return 1;
    }
    if (gDisposeFails != 0) {
        if (status != nullptr) *status = static_cast<OSStatus>(kAudioHardwareIllegalOperationError);
        return 1;
    }
    auto owned = std::unique_ptr<FakeAU>(fake);
    if (status != nullptr) *status = noErr;
    return 1;
}

int quantap_dac_auhal_test_render(AudioUnit unit, UInt32 frames, AudioBufferList* abl) {
    FakeAU* fake = asFake(unit);
    if (gEnabled == 0 || fake == nullptr || fake->initialized == 0 || fake->started == 0 ||
        fake->callback == nullptr || abl == nullptr) {
        return -1;
    }
    AudioUnitRenderActionFlags flags = 0;
    AudioTimeStamp stamp{};
    return static_cast<int>(fake->callback(fake->refCon, &flags, &stamp, 0, frames, abl));
}

int quantap_dac_auhal_test_start_count(AudioUnit unit) {
    FakeAU* fake = asFake(unit);
    return gEnabled != 0 && fake != nullptr ? fake->startCount : -1;
}

UInt32 quantap_dac_auhal_test_max_frames(AudioUnit unit) {
    FakeAU* fake = asFake(unit);
    return gEnabled != 0 && fake != nullptr ? fake->maxFrames : 0;
}

} // extern "C"

#endif
