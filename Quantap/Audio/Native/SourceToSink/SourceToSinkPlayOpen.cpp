#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSinkSettingsLog.hpp"

#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
#include "AudioTimingAcc.hpp"
#include "DACAUHALBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DACControl.h"
#include "DSPBlock.h"
#include "DSPKernelBridge.h"
#include "DSPQuantizer.h"
#include "LivePipelineBridge.h"
#include "MixClockPlan.hpp"
#include "PolicyTables.h"
#include "MixPlaybackBridge.h"
#include "TapHALBridge.h"
#include "MixHALBridge.h"
#include "LocalDACProgram.h"
#include "SourceToSinkClockTest.h"
#include "GridHuntListen.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "PCMRingBridge.h"
#include "QuantapRTLog.h"

#include <CoreFoundation/CoreFoundation.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unistd.h>

namespace quantap {
namespace sourcesink {

namespace {

uint32_t halReadLiveDACMaxHz(uint32_t device) {
    AudioValueRange ranges[32]{};
    uint32_t count = 0;
    if (device == 0 ||
        quantap_mix_hal_copy_available_nominal_rate_ranges(device, ranges, 32, &count) != 0) {
        return 0;
    }
    double best = 0;
    for (uint32_t i = 0; i < count && i < 32; ++i) {
        best = std::max(best, ranges[i].mMaximum);
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play dac live-max out=%u hz=%.0f", (unsigned)device, best);
    return best > 0 ? static_cast<uint32_t>(std::llround(best)) : 0;
}

} // namespace

static int halReuseMatchingDSP(Slot* slot) {
    if (halDSPNeedsConfigure(slot) != 0) {
        return halConfigureDSP(slot);
    }
    if (slot->settings.dspOn == 0 || slot->hal.dspRun == nullptr) {
        return 1;
    }
    const SlotJobState& ls = slotLoopState(slot);
    auto* run = slot->hal.dspRun;
    quantap_dsp_run_set_egress_lead(run, quantap_dsp_run_ingress_preroll_frames(ls.parkHz));
    halApplyLiveRunCommands(slot);
    halPublishDSPMixRate(slot);
    halPublish(slot);
    halPrepare(slot);
    quantap_dsp_run_set_ingest(
        run, quantap_sourcesink_dsp_feed_ingest_on(ls.playing, ls.job == Job::kStart ? 1 : 0));
    quantap_rt_log_notef_at(
        quantapLogAmountGeneral,
        quantapLogComponentDSP,
        "play dsp-reuse park=%.0f L=%d emit=%d bpf=%d",
        ls.parkHz,
        slot->hal.dspMultiplier,
        slot->hal.dspEmitBits,
        slot->hal.dspRingBpf);
    return 1;
}

int halStopRunningAU(Slot* slot) {
    if (slot == nullptr || slot->hal.unit == nullptr || slot->hal.unitRunning == 0) {
        return 1;
    }
    auto* unit = slot->hal.unit;
    OSStatus stopped = quantap_dac_auhal_stop(unit);
    if (stopped != noErr) {
        stopped = quantap_dac_auhal_stop(unit);
    }
    if (stopped != noErr) {
        return 0;
    }
    slot->hal.unitRunning = 0;
    quantap_dac_deadline_unbind_timing(slot->hal.deadline);
    return 1;
}

int halUninitAU(AudioUnit unit) {
    if (unit == nullptr) {
        return 1;
    }
    if (quantap_dac_auhal_uninitialize(unit) == noErr) {
        return 1;
    }
    return quantap_dac_auhal_uninitialize(unit) == noErr ? 1 : 0;
}

int halDisposeAU(AudioUnit unit) {
    if (unit == nullptr) {
        return 1;
    }
    if (quantap_dac_auhal_dispose(unit) == noErr) {
        return 1;
    }
    return quantap_dac_auhal_dispose(unit) == noErr ? 1 : 0;
}

static int halOpenDACKeepExistingUnit(Slot* slot) {
    quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
    halCloseFeed(slot, "open", true);
    if (slot->control != nullptr && slot->hal.deadline != nullptr) {
        quantap_control_dac_bind(slot->control, slot->hal.deadline, slot->hal.output);
    }
    if (slot->hal.exclusive == 0) {
        const int hogged = dacprog::hogOutput(slot->hal.output);
        if (hogged < 0) {
            return halFailOpenDAC(slot);
        }
        slot->hal.exclusive = hogged;
    }
    const double keepEgress = quantap_sourcesink_open_client_hz(
        0,
        quantap_sourcesink_locked_egress_hz(
            slot->facts.lockedHz >= quantap_pcm_min_rate() ? slot->facts.lockedHz : slotLoopState(slot).parkHz,
            slot->settings.dspOn,
            appliedMultiplier(slot)));
    double liveNominal = 0;
    const bool useLiveHAL =
#if QUANTAP_TEST_HOOKS
        testIsNativeRunner() == 0;
#else
        true;
#endif
    const double keepCurrent =
        (useLiveHAL && dacprog::readNominal(slot->hal.output, &liveNominal) != 0 && pcmRateLive(liveNominal))
            ? liveNominal
            : (slot->hal.physicalHz >= quantap_pcm_min_rate() ? slot->hal.physicalHz : slot->hal.clientHz);
    const bool clientRateMismatch =
        !(slot->hal.clientHz >= quantap_pcm_min_rate()) ||
        quantap_hal_rate_matches(slot->hal.clientHz, keepEgress) == 0;
    const bool dopClientInvalid =
        slot->hal.dopPassthrough != 0 &&
        (slot->hal.auClientIsFloat != 0 || slot->hal.auClientBits < 24);
    if (slot->hal.unitUninitialized != 0 ||
        slot->retargetClockWait != 0 ||
        clientRateMismatch ||
        dopClientInvalid ||
        quantap_sourcesink_live_rate_handoff_should_set_nominal(keepCurrent, keepEgress) != 0) {
        auto* keepUnit = slot->hal.unit;
        if (halStopRunningAU(slot) == 0) {
            return halFailOpenDAC(slot);
        }
        if (halUninitAU(keepUnit) == 0) {
            return halFailOpenDAC(slot);
        }
        slot->hal.unitUninitialized = 1;
        int programmed = slot->rateWaits > 0 ? 1 : 0;
        int keepLag = integerClientRateStillLags(slot, keepEgress);
        if (keepLag > 0 && programmed == 0) {
            if (halSetOutputClock(slot, keepEgress) == 0) {
                return halFailOpenDAC(slot);
            }
            programmed = 1;
            keepLag = integerClientRateStillLags(slot, keepEgress);
        }
        if (keepLag < 0) {
            slot->rateWaits = 0;
            slot->retargetClockWait = 0;
            return halFailOpenDAC(slot);
        }
        if (keepLag > 0) {
            return 2;
        }
        if (programmed == 0 && halSetOutputClock(slot, keepEgress) == 0) {
            return halFailOpenDAC(slot);
        }
        if (halBringUpAU(slot, keepUnit, keepEgress, 1) != 0) {
            slot->retargetClockWait = 0;
            return halFailOpenDAC(slot);
        }
        slot->retargetClockWait = 0;
    } else if (slot->hal.unitRunning == 0) {
        auto* keepDeadline = slot->hal.deadline;
        quantap_dac_deadline_bind_timing(keepDeadline, slot->hal.output, halEgressRate(slot));
        if (quantap_dac_auhal_start(slot->hal.unit) != noErr) {
            quantap_dac_deadline_unbind_timing(keepDeadline);
            return halFailOpenDAC(slot);
        }
        slot->hal.unitRunning = 1;
    }
    if (halReuseMatchingDSP(slot) == 0) {
        return halFailOpenDAC(slot);
    }
    quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play dac keep unit=%u out=%u running=%d exclusive=%d",
                            (unsigned)slot->hal.unitDevice, (unsigned)slot->hal.output,
                            (int)slot->hal.unitRunning, (int)slot->hal.exclusive);
    return 0;
}

static int halOpenDACFreshUnit(Slot* slot) {
    const int hogged = dacprog::hogOutput(slot->hal.output);
    if (hogged < 0) {
        return halFailOpenDAC(slot);
    }
    slot->hal.exclusive = hogged;
    if (halDSPNeedsConfigure(slot) != 0 && halConfigureDSP(slot) == 0) {
        return halFailOpenDAC(slot);
    }
    double egress = quantap_sourcesink_open_client_hz(0, halEgressRate(slot));
    if (slot->rateWaits == 0 && halSetOutputClock(slot, egress) == 0) {
        return halFailOpenDAC(slot);
    }
    const int openLag = integerClientRateStillLags(slot, egress);
    if (openLag < 0) {
        slot->rateWaits = 0;
        return halFailOpenDAC(slot);
    }
    if (openLag > 0) {
        return 2;
    }
    AudioComponent component = nullptr;
    if (quantap_dac_auhal_find_hal_output(&component) != noErr || component == nullptr) {
        return halFailOpenDAC(slot);
    }
    AudioUnit unit = nullptr;
    if (quantap_dac_auhal_instance_new(component, &unit) != noErr || unit == nullptr) {
        return halFailOpenDAC(slot);
    }
    slot->hal.unit = unit;
    if (quantap_dac_auhal_enable_output_io(unit) != noErr ||
        quantap_dac_auhal_set_current_device(unit, slot->hal.output) != noErr) {
        return halFailOpenDAC(slot);
    }
    QuantapDACDeadline* createdDeadline = quantap_dac_deadline_create();
    if (createdDeadline == nullptr) {
        return halFailOpenDAC(slot);
    }
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        slot->hal.deadline = createdDeadline;
    }
    halCloseFeed(slot, "open", true);
    if (quantap_dac_auhal_register_render_callback(
            unit, quantapLocalDACRenderCallback(), slot->hal.deadline) != noErr ||
        halBringUpAU(slot, unit, egress, 1) != 0) {
        return halFailOpenDAC(slot);
    }
    slot->hal.unitDevice = slot->hal.output;
    if (slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr) {
        quantap_dsp_run_set_ingest(slot->hal.dspRun, 0);
    }
    quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
    quantap_dac_deadline_reset_preroll(slot->hal.deadline);
    if (slot->control != nullptr && slot->hal.deadline != nullptr) {
        quantap_control_dac_bind(slot->control, slot->hal.deadline, slot->hal.output);
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play dac open out=%u mix=%u rate=%.0f",
                            (unsigned)slot->hal.output, (unsigned)slot->hal.mixDevice, halEgressRate(slot));
    return 0;
}

int halOpenDAC(Slot* slot) {
    if (slot->settings.outputDevice != 0) {
        slot->hal.output = slot->settings.outputDevice;
    }
    updatePublishedState(slot, [id = slot->hal.output](PublishedSlotState& s) { s.outputDevice = id; });
    slot->hal.liveDACMaxHz = halReadLiveDACMaxHz(slot->hal.output);
    if (slot->hal.unit != nullptr) {
        if (slot->hal.output != 0 && slot->hal.unitDevice != 0 && slot->hal.unitDevice != slot->hal.output) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                    "play dac retarget from=%u to=%u",
                                    (unsigned)slot->hal.unitDevice, (unsigned)slot->hal.output);
            (void)halFailOpenDAC(slot);
            if (slot->hal.unit != nullptr) {
                return 1;
            }
        } else {
            return halOpenDACKeepExistingUnit(slot);
        }
    }
    if (slot->hal.output == 0 || slot->hal.egressRing == nullptr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play dac open fail out=%u ring=%d",
                                (unsigned)slot->hal.output, slot->hal.egressRing != nullptr ? 1 : 0);
        return 1;
    }
    if (slot->hal.mixDevice != 0 && slot->hal.output == slot->hal.mixDevice) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play dac open refuse mix-dump out=%u (need picker Local DAC)",
                                (unsigned)slot->hal.output);
        return 1;
    }
    return halOpenDACFreshUnit(slot);
}

int initializeAUWithOptionalFloatFallback(
    Slot* slot,
    AudioUnit unit,
    double egress,
    int packedEgress,
    const QuantapDACInputClientResult& applied,
    int isFloat) {
    if (packedEgress == 0 && applied.triedInteger != 0 && isFloat == 0) {
        AudioStreamBasicDescription fallback{};
        fallback.mSampleRate = egress;
        fallback.mFormatID = kAudioFormatLinearPCM;
        fallback.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved;
        fallback.mFramesPerPacket = 1;
        fallback.mChannelsPerFrame = 2;
        fallback.mBitsPerChannel = 32;
        fallback.mBytesPerFrame = 4;
        fallback.mBytesPerPacket = 4;
        QuantapDACInitFallback initOut{};
        quantap_dac_auhal_initialize_with_float_fallback(
            unit, applied.client, applied.triedInteger, 1, 0, &fallback, &initOut);
        if (initOut.status != noErr) {
            return 1;
        }
        if ((initOut.client.mFormatFlags & kAudioFormatFlagIsFloat) != 0) {
            halNoteAUClient(slot, initOut.client);
            slot->hal.integerDeclined = 1;
            halPrepare(slot);
        }
        return 0;
    }
    return quantap_dac_auhal_initialize(unit) == noErr ? 0 : 1;
}

int halBringUpAU(Slot* slot, AudioUnit unit, double egress, int start) {
    const int dsp = slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr ? 1 : 0;
    const int packedEgress = quantap_source_to_sink_dsp_deadline_packed_egress(
        dsp, slot->hal.dspRun != nullptr ? 1 : 0, slot->hal.egressRing != nullptr ? 1 : 0);
    const int requireInteger = (packedEgress != 0 || slot->hal.dopPassthrough != 0) ? 1 : 0;
    const int wantInteger = quantap_source_to_sink_au_want_integer_client(0);
    QuantapPhysicalASBD physical{};
    int hasPhysical = 0;
    int atRate = 0;
    if (wantInteger != 0 && slot->hal.output != 0) {
        const uint32_t dacMax =
            effectiveDACMaxHz(slot->settings.dacMaxRateHz, slot->hal.liveDACMaxHz);
        const char* blocked = integerClientBlock(egress, dacMax, 1, 0);
        if (blocked == nullptr) {
            // Single read so Stop/device-change aren't blocked behind a settle loop.
            hasPhysical = quantap::dacprog::readFirstPhysical(slot->hal.output, &physical);
            atRate = hasPhysical != 0 && quantap_hal_rate_matches(physical.sampleRate, egress) != 0;
            if (hasPhysical != 0) {
                halNotePhysical(slot, physical);
            }
            blocked = integerClientBlock(egress, dacMax, atRate, 0);
        }
        // Mix×L packed egress and DoP passthrough cannot fall back to float.
        if (blocked != nullptr && requireInteger != 0) {
            return halFailIntegerClient(
                slot, egress, hasPhysical != 0 ? physical.sampleRate : 0, blocked);
        }
        if (hasPhysical != 0 && atRate == 0) {
            return halFailIntegerClient(slot, egress, physical.sampleRate, "physical-lag");
        }
        if (atRate == 0) {
            hasPhysical = 0;
        }
    }
    const AudioStreamBasicDescription physicalASBD =
        hasPhysical != 0 ? quantap::dacprog::asbdFromPod(physical) : AudioStreamBasicDescription{};
    QuantapDACInputClientResult applied{};
    quantap_dac_auhal_apply_input_client(
        unit, egress, wantInteger, hasPhysical != 0 ? &physicalASBD : nullptr, &applied);
    if (applied.status != noErr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play au-client-fail status=%d", (int)applied.status);
        return 1;
    }
    const int isFloat = (applied.client.mFormatFlags & kAudioFormatFlagIsFloat) != 0 ? 1 : 0;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play au-client rate=%.0f wantInt=%d gotFloat=%d bpf=%u bits=%u triedInt=%d",
                            applied.client.mSampleRate, wantInteger, isFloat,
                            (unsigned)applied.client.mBytesPerFrame, (unsigned)applied.client.mBitsPerChannel,
                            applied.triedInteger);
    // Mix×L packed egress and DoP passthrough are integer only; never play int words as float.
    const char* why = wantInteger != 0 ? integerClientBlock(egress, 0, 1, isFloat) : nullptr;
    if (why != nullptr && requireInteger != 0) {
        return halFailIntegerClient(slot, egress, physical.sampleRate, why);
    }
    if (slot->hal.dopPassthrough != 0 && applied.client.mBitsPerChannel < 24) {
        return halFailIntegerClient(slot, egress, physical.sampleRate, "dop-bits-under-24");
    }
    halNoteAUClient(slot, applied.client);
    if (why != nullptr) {
        slot->hal.integerDeclined = 1;
        slot->hal.integerDeclineStatus = 1;
        if (physical.sampleRate >= quantap_pcm_min_rate()) {
            slot->hal.integerDeclineRateHz = physical.sampleRate;
        }
    }
    halPrepare(slot);
    static_assert(
        kScratchBytes >= static_cast<int>(quantapTapMaxIOFrames) * kMaxBytesPerFrame,
        "DAC deadline scratch must fit MaximumFramesPerSlice at max channel width");
    if (quantap_dac_auhal_set_max_frames_per_slice(
            unit, static_cast<UInt32>(quantapTapMaxIOFrames)) != noErr) {
        return 1;
    }
    if (initializeAUWithOptionalFloatFallback(slot, unit, egress, requireInteger, applied, isFloat) != 0) {
        return 1;
    }
    slot->hal.unitUninitialized = 0;
    if (start != 0) {
        auto* deadline = slot->hal.deadline;
        quantap_dac_deadline_bind_timing(deadline, slot->hal.output, egress);
        if (quantap_dac_auhal_start(unit) != noErr) {
            quantap_dac_deadline_unbind_timing(deadline);
            return 1;
        }
        slot->hal.unitRunning = 1;
    }
    slot->hal.unitUninitialized = 0;
    return 0;
}

int halFailIntegerClient(Slot* slot, double rate, double physicalHz, const char* why) {
    if (slot != nullptr) {
        slot->hal.integerDeclined = 1;
        slot->hal.integerDeclineStatus = 1;
        slot->hal.integerDeclineRateHz = physicalHz;
        if (physicalHz >= quantap_pcm_min_rate()) {
            slot->hal.physicalHz = physicalHz;
        }
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play au-client-fail rate=%.0f physical=%.0f max=%u why=%s",
                            rate,
                            physicalHz,
                            (unsigned)(slot != nullptr ? slot->settings.dacMaxRateHz : 0),
                            why);
    return 1;
}

void halTeardownDACOutput(Slot* slot, bool detachTimingHealth) {
    const uint32_t prevUnitDevice = slot->hal.unitDevice;
    bool auStoppedOrDisposed = true;
    if (slot->hal.unit != nullptr) {
        auto* unit = slot->hal.unit;
        bool stopped = true;
        if (slot->hal.unitRunning != 0 && halStopRunningAU(slot) == 0) {
            stopped = false;
            // AUHAL may still run render callbacks; detach global pointer without mutating RT timing fields.
            quantap::dac::unbindTiming(slot->hal.deadline, false);
        }
        const int uninited = halUninitAU(unit);
        const int disposed = halDisposeAU(unit);
        auStoppedOrDisposed = stopped || (uninited != 0 && disposed != 0);
        if (!stopped && auStoppedOrDisposed && slot->hal.deadline != nullptr) {
            slot->hal.deadline->timingDAC.reset();
        }
        {
            std::lock_guard<std::mutex> lock(gTapPathMu);
            slot->hal.unit = nullptr;
        }
    }
    slot->hal.unitRunning = 0;
    slot->hal.unitDevice = 0;
    slot->hal.dopPassthrough = 0;
    quantap::dac::setUSBPassthrough(slot->hal.deadline, 0);
    slot->preparedMusicBits.store(0, std::memory_order_release);
    int unhogged = 1;
    if (prevUnitDevice != 0 && dacprog::unhogOutput(prevUnitDevice) == 0) {
        unhogged = 0;
    }
    if (slot->hal.output != 0 && slot->hal.output != prevUnitDevice &&
        dacprog::unhogOutput(slot->hal.output) == 0) {
        unhogged = 0;
    }
    slot->hal.exclusive = unhogged != 0 ? 0 : 1;
    if (detachTimingHealth) {
        quantap_timing_health_detach_all();
    }
    quantap_control_dac_bind(slot->control, nullptr, 0);
    QuantapDACDeadline* dead = nullptr;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        dead = slot->hal.deadline;
        slot->hal.deadline = nullptr;
    }
    if (dead != nullptr) {
        quantap::dac::unbindTiming(dead, auStoppedOrDisposed);
        quantap_dac_deadline_release(dead);
    }
}

int halFailOpenDAC(Slot* slot) {
    halTeardownDACOutput(slot, false);
    slot->hal.integerDeclined = 0;
    slot->hal.integerDeclineStatus = 0;
    slot->hal.integerDeclineRateHz = 0;
    return 1;
}

} // namespace sourcesink
} // namespace quantap
