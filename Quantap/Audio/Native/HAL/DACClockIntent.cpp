#include "DACClockIntent.h"
#include "AudioDeadlinePolicy.h"
#include "MixPlaybackBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "LocalDACProgramTest.h"
#include "QuantapRTLog.h"
#include "DACDeadline.h"
#include "EgressRateBridge.h"
#include "DACDeadlineInternal.hpp"
#include "UnfairLock.hpp"

#include <mutex>
#include <unordered_map>

namespace {

struct ClockIntent {
    double finalHz = 0;
    int allow = 1;
    double mixHz = 0;
    double gateMix = 0;
    int gateAllow = 1;
    uint64_t epoch = 0;
    int sessionOn = 1;
};

std::unordered_map<void*, ClockIntent> gClockSlots;
std::mutex gClockMu;

ClockIntent* clockLocked(void* ctx) {
    if (ctx == nullptr) return nullptr;
    auto it = gClockSlots.find(ctx);
    if (it != gClockSlots.end()) {
        return &it->second;
    }
    return &gClockSlots.emplace(ctx, ClockIntent{}).first->second;
}

} // namespace

double quantap_dac_clock_intent_mix(void* ctx, double hz, int write) {
    std::lock_guard<std::mutex> lock(gClockMu);
    ClockIntent* intent = clockLocked(ctx);
    if (intent != nullptr && write != 0) intent->mixHz = hz;
    return intent != nullptr ? intent->mixHz : 0;
}

uint64_t quantap_dac_clock_intent_arm_off(void* ctx, double mixHz, int* cleared) {
    std::lock_guard<std::mutex> lock(gClockMu);
    ClockIntent* intent = clockLocked(ctx);
    if (intent == nullptr) {
        if (cleared != nullptr) *cleared = 0;
        return 0;
    }
    intent->epoch += 1;
    double nextMix = 0;
    int nextAllow = 0;
    quantap_local_dac_oversample_arm_off_plan(mixHz, &nextMix, &nextAllow);
    intent->gateMix = nextMix;
    intent->gateAllow = nextAllow;
    intent->allow = nextAllow;
    intent->mixHz = nextMix;
    intent->sessionOn = 0;
    const int clear = intent->finalHz >= quantap_pcm_min_rate() ? 1 : 0;
    if (clear != 0) intent->finalHz = 0;
    if (cleared != nullptr) *cleared = clear;
    return intent->epoch;
}

void quantap_dac_clock_intent_arm_on(void* ctx) {
    std::lock_guard<std::mutex> lock(gClockMu);
    ClockIntent* intent = clockLocked(ctx);
    if (intent == nullptr) return;
    intent->epoch += 1;
    double nextMix = 0;
    int nextAllow = 1;
    quantap_local_dac_oversample_arm_on_plan(&nextMix, &nextAllow);
    intent->gateMix = nextMix;
    intent->gateAllow = nextAllow;
    intent->allow = 1;
    intent->mixHz = 0;
    intent->sessionOn = 1;
}

int quantap_dac_clock_intent_note(void* ctx, double hz, double* outHz) {
    std::lock_guard<std::mutex> lock(gClockMu);
    ClockIntent* intent = clockLocked(ctx);
    const double minRate = quantap_pcm_min_rate();
    const double next = hz >= minRate ? quantap_sanitized_rate(hz, minRate) : 0;
    if (outHz != nullptr) *outHz = next;
    if (intent == nullptr) return 0;
    if (quantap_hal_rate_matches(intent->finalHz, next) != 0) return 0;
    intent->finalHz = next;
    return 1;
}

void quantap_dac_clock_intent_forget(void* ctx) {
    if (ctx == nullptr) return;
    std::lock_guard<std::mutex> lock(gClockMu);
    gClockSlots.erase(ctx);
}

extern "C" void quantap_local_dac_endpoint_record_apply_patch(
    QuantapLocalDACEndpointRecord* row,
    const QuantapLocalDACEndpointRecord* patch) {
    if (row == nullptr || patch == nullptr) return;
    if (patch->hasWireBits != 0) {
        row->hasWireBits = 1;
        row->wireBitsValue = patch->wireBitsValue;
    }
    if (patch->hasDSPEnabled != 0) {
        row->hasDSPEnabled = 1;
        row->dspEnabledFlag = patch->dspEnabledFlag != 0 ? 1 : 0;
    }
    if (patch->hasDSPMultiplierMode != 0) {
        row->hasDSPMultiplierMode = 1;
        row->dspMultiplierModeValue = patch->dspMultiplierModeValue;
    }
    if (patch->hasDSPOutputBits != 0) {
        row->hasDSPOutputBits = 1;
        row->dspOutputBitsValue = patch->dspOutputBitsValue;
    }
    if (patch->hasVolumeScalar != 0) {
        row->hasVolumeScalar = 1;
        row->volumeScalarValue = patch->volumeScalarValue;
    }
    if (patch->hasCrossfeedCode != 0) {
        row->hasCrossfeedCode = 1;
        row->crossfeedCodeValue = patch->crossfeedCodeValue;
    }
}

namespace quantap {
namespace dacprog {

namespace {

quantap::support::UnfairLock gSkipMu;
QuantapOutputClockSkipView gSkip{};

} // namespace

QuantapOutputClockSkipView readSkip() {
    const quantap::support::UnfairLockGuard lock(gSkipMu);
    return gSkip;
}

void rememberSkip(const QuantapOutputClockSkipView& entry) {
    const quantap::support::UnfairLockGuard lock(gSkipMu);
    gSkip = entry;
}

void logMix(int level, const char* line) {
    const int amount = level >= 2 ? quantapLogAmountDebug : quantapLogAmountGeneral;
    quantap_rt_log_push_note(amount, quantapLogComponentMixClock, line);
}

} // namespace dacprog
} // namespace quantap

#if QUANTAP_TEST_HOOKS

void quantap_local_dac_program_test_reset_skip(void) {
    quantap::dacprog::rememberSkip(QuantapOutputClockSkipView{});
}

void quantap_local_dac_program_test_copy_skip(QuantapOutputClockSkipView* out) {
    if (out != nullptr) *out = quantap::dacprog::readSkip();
}

#endif

extern "C" {

static void ioPhaseStore(QuantapDACDeadline* deadline, int phase, double targetHz) {
    if (!deadline) return;
    quantap::support::UnfairLockGuard guard(deadline->ioPhaseMu);
    deadline->ioPhasePub.write(QuantapDACDeadline::IOPhaseSnap{phase, targetHz});
}

void quantap_dac_deadline_io_phase_read(
    const QuantapDACDeadline* deadline, int* outPhase, double* outTargetHz) {
    if (!deadline) {
        if (outPhase) *outPhase = quantapDACIOPhaseReady;
        if (outTargetHz) *outTargetHz = 0.0;
        return;
    }
    const QuantapDACDeadline::IOPhaseSnap snap = deadline->ioPhasePub.read();
    if (outPhase) *outPhase = snap.phase;
    if (outTargetHz) *outTargetHz = snap.targetHz;
}

void quantap_dac_deadline_io_phase_apply_mute_stop(QuantapDACDeadline* deadline) {
    if (!deadline) return;
    quantap::support::UnfairLockGuard guard(deadline->ioPhaseMu);
    QuantapDACDeadline::IOPhaseSnap next = deadline->ioPhasePub.writerView();
    next.phase = quantap_dacio_after_mute_stop();
    deadline->ioPhasePub.write(next);
}

void quantap_dac_deadline_io_phase_apply_clock_program_began(
    QuantapDACDeadline* deadline, double wantHz) {
    if (!deadline) return;
    int phase = quantapDACIOPhaseReady;
    double target = 0.0;
    quantap_dacio_after_clock_program_began(wantHz, &phase, &target);
    ioPhaseStore(deadline, phase, target);
}

void quantap_dac_deadline_io_phase_apply_physical_settle(
    QuantapDACDeadline* deadline,
    double wantHz,
    double physicalHz,
    int hasPhysical) {
    if (!deadline) return;
    int phase = quantapDACIOPhaseReady;
    double target = 0.0;
    quantap_dacio_after_physical_settle(wantHz, physicalHz, hasPhysical, &phase, &target);
    ioPhaseStore(deadline, phase, target);
}

void quantap_dac_deadline_io_phase_apply_downstream_lost(QuantapDACDeadline* deadline) {
    if (!deadline) return;
    int phase = quantapDACIOPhaseReady;
    double target = 0.0;
    quantap_dacio_after_downstream_lost(&phase, &target);
    ioPhaseStore(deadline, phase, target);
}

} // extern "C"
