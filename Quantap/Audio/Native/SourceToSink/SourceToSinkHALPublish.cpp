#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "SourceToSink.h"
#include "MeterSyntheticBridge.h"

#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
#include "DACAUHALBridge.h"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPKernelBridge.h"
#include "DSPQuantizer.h"
#include "LivePipelineBridge.h"
#include "MixClockPlan.hpp"
#include "MixHALBridge.h"
#include "MixPlaybackBridge.h"
#include "PCMRingBridge.h"
#include "SessionExecutionPlayPath.h"
#include "SessionOrchestrationState.h"
#include "PolicyTables.h"
#include "GridHuntListen.h"
#include "TapHALBridge.h"
#include "TapDepthBridge.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "QuantapRTLog.h"

#include <CoreFoundation/CoreFoundation.h>
#include <cmath>
#include <time.h>
#include <cstdio>
#include <cstring>
#include <libproc.h>

namespace quantap {
namespace sourcesink {

int32_t halEgressNewGeneration(Slot* slot, const char* why) {
    int32_t wiped = 0;
    RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        path = retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(slot->hal.path);
        run = retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot->hal.dspRun);
    }
    const uint32_t gen = quantap_tap_path_new_generation(path.get(), why, &wiped);
    if (gen != 0 && run) {
        quantap_dsp_run_set_egress_gen(run.get(), gen);
    }
    // Restart from preroll so DAC refills its lead instead of treating wipe as a TAP starve.
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        if (slot->hal.deadline != nullptr) {
            quantap_dac_deadline_reset_preroll(slot->hal.deadline);
        }
        if (slot->hal.egressRing != nullptr) {
            quantap_pcm_ring_storage_wipe(slot->hal.egressRing);
        }
        if (slot->hal.ingressRing != nullptr) {
            quantap_pcm_ring_storage_wipe(slot->hal.ingressRing);
        }
    }
    halWipeHTTPFeed();
    return wiped;
}

void halCloseFeed(Slot* slot, const char* why, bool dspIngestOff) {
    if (slot->hal.deadline != nullptr) {
        quantap_dac_deadline_set_egress_accepting(slot->hal.deadline, 0);
    }
    if (slotKeepsOpeningFill(slot) != 0) {
        return;
    }
    if (auto* run = slot->hal.dspRun) {
        if (dspIngestOff) {
            quantap_dsp_run_set_ingest(run, 0);
        }
        quantap_dsp_run_request_reset(run);
    }
    (void)halEgressNewGeneration(slot, why); // also resets DAC preroll
}

void halMuteKeptFillForSeek(Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    QuantapSessionExecutionPlayBindings bindings{};
    if (quantap_play_path_copy(&bindings) == 0) {
        return;
    }
    if (bindings.packRing != nullptr) {
        quantap_pcm_ring_storage_wipe(bindings.packRing);
    }
    if (bindings.httpRing != nullptr) {
        quantap_pcm_ring_storage_wipe(bindings.httpRing);
    }
    if (bindings.rendererRing != nullptr) {
        quantap_pcm_ring_storage_wipe(static_cast<QuantapPCMRing*>(bindings.rendererRing));
    }
}

void halReopenEgress(Slot* slot) {
    auto* deadline = slot->hal.deadline;
    if (deadline != nullptr) {
        quantap_dac_deadline_reset_preroll(deadline);
    }
    if (slotLoopState(slot).playing == 0 || slotLoopState(slot).job == Job::kStart) {
        return;
    }
    if (slot->hal.dspRun != nullptr) {
        quantap_dsp_run_set_ingest(slot->hal.dspRun, 1);
    }
    if (halMayAcceptEgress(slot) == 0) {
        if (deadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(deadline, 0);
        }
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play reopen-hold asleep=%d stopped=%d physical=%.0f egress=%.0f",
                                slot->power.asleep(),
                                slot->power.stopped(),
                                slot->hal.physicalHz,
                                halEgressRate(slot));
        return;
    }
    if (deadline != nullptr) {
        // Gap fade cleared its restore target on preroll reset; restore user's volume.
        halRestorePlaybackGain(slot, "reopen");
        quantap_dac_deadline_set_egress_accepting(deadline, 1);
        quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    }
}

void halPublish(Slot* slot) {
    auto* path = slot->hal.path;
    if (path == nullptr) {
        return;
    }
    const int dsp = slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr ? 1 : 0;
    const int endpointBits = quantap_sourcesink_park_endpoint_bits(
        slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
    const int musicBits =
        slot->facts.confirmBits >= 16 ? slot->facts.confirmBits : 24;
    slot->preparedMusicBits.store(musicBits, std::memory_order_release);
    int outBytes = 4;
    if (dsp != 0 && endpointBits < 32) {
        outBytes = endpointBits / 8;
    } else if (dsp == 0) {
        const int packedBpf =
            quantap_sourcesink_park_play_ring_bytes_per_frame(musicBits, endpointBits);
        outBytes = std::max(packedBpf / 2, 2);
    }
    // Mixdown defaults: Float32 NonInterleaved when Get fails.
    int planar = 1;
    int isFloat = 1;
    int tapBits = 32;
    int channels = 2;
    int bytesPerFrame = 4;
    int alignedHigh = 0;
    const bool synthetic = slot->hal.syntheticFeed != nullptr;
    const SlotJobState& ls = slotLoopState(slot);
    const double synthHz =
        synthetic && slot->hal.syntheticSampleRate >= quantap_pcm_min_rate()
            ? slot->hal.syntheticSampleRate
            : ls.parkHz;
    double tapHz = synthetic ? synthHz : ls.parkHz;
    QuantapPhysicalASBD tapFmt{};
    if (!synthetic && slot->hal.tap != 0) {
        if (quantap_tap_get_format(slot->hal.tap, &tapFmt) != noErr) {
            return;
        }
        planar = (tapFmt.formatFlags & kAudioFormatFlagIsNonInterleaved) != 0 ? 1 : 0;
        isFloat = (tapFmt.formatFlags & kAudioFormatFlagIsFloat) != 0 ? 1 : 0;
        alignedHigh = (tapFmt.formatFlags & kAudioFormatFlagIsAlignedHigh) != 0 ? 1 : 0;
        if (tapFmt.bitsPerChannel > 0) {
            tapBits = static_cast<int>(tapFmt.bitsPerChannel);
        }
        if (tapFmt.channelsPerFrame > 0) {
            channels = static_cast<int>(tapFmt.channelsPerFrame);
        }
        if (tapFmt.bytesPerFrame > 0) {
            bytesPerFrame = static_cast<int>(tapFmt.bytesPerFrame);
        }
    }
    const double baseHz = synthetic ? synthHz : ls.parkHz;
    QuantapTapPathPlan plan{};
    plan.egressRing = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
    plan.ingressRing = quantap_pcm_ring_storage_raw(slot->hal.ingressRing != nullptr ? slot->hal.ingressRing : slot->hal.egressRing);
    plan.mixRate = baseHz;
    plan.tapRate = tapHz >= quantap_pcm_min_rate() ? tapHz : baseHz;
    plan.outRate = dsp != 0 ? baseHz * appliedMultiplier(slot) : baseHz;
    // Hunt pack and DSP ingress stay at Mix rate, never Mix×L.
    plan.dspRate = baseHz;
    // Enable ingest once locked even before Start sets playing=1 so monitoring VU/DSP run.
    plan.ingestOn = synthetic || ls.playing != 0 ||
                            slot->facts.lockedHz >= quantap_pcm_min_rate()
                        ? 1
                        : 0;
    plan.musicClock = synthetic ? 0 : slot->settings.followsMusic;
    plan.dspOn = dsp;
    plan.processHop = dsp != 0 ? 2 : 0;
    plan.ioStartArmed = slot->hal.ioArmed;
    plan.channels = channels;
    plan.planar = planar;
    plan.isFloat = isFloat;
    plan.bits = tapBits;
    plan.containerBytes = quantap_tap_container_bytes(planar, isFloat, tapBits, bytesPerFrame, channels);
    plan.alignedHigh = alignedHigh;
    plan.outBytesPerSample = outBytes > 0 ? outBytes : 4;
    plan.outChannels = 2;
    plan.packedBytesPerFrame = plan.outBytesPerSample * 2;
    plan.packedCeiling = 65536;
    plan.dspBytesPerFrame = 8;
    plan.dspCeiling = quantap_sourcesink_dsp_ingress_ceiling_bytes(
        quantap_dsp_run_ingress_preroll_frames(baseHz),
        wantedDSPKernelSnap(slot).blockFrames,
        8);
    plan.cadenceWord = synthetic ? nullptr : &slot->hal.cadenceWord;
    quantap_tap_path_set_plan(path, &plan);
    if (dsp != 0) {
        quantap_dsp_run_set_egress_gen(slot->hal.dspRun, quantap_tap_path_generation(path));
    }
    quantap_tap_path_set_hunt_tap_native_hz(path, plan.tapRate);
    if (slot->loop != nullptr) {
        slot->loop->mixClock().bindTap(path);
    }
    quantap_tap_path_set_hunt_music_io(path, halProbeMusicIsRunningOutput(slot));
    publishSourceChromeSnapshot(slot);
    quantap_source_to_sink_arm_http_feed();
}

void halReadCadence(Slot* slot) {
    const uint64_t word = __atomic_load_n(&slot->hal.cadenceWord, __ATOMIC_ACQUIRE);
    double measured = 0.0;
    int lost = 0;
    decodeCadenceWord(word, &measured, &lost);
    const double want = slotLoopState(slot).parkHz;
    const int matches = quantap_tap_cadence_window_matches_wanted(measured, want, lost);
    slot->facts.measuredHz = measured;
    slot->facts.cadenceLost = lost;
    slot->facts.cadenceMatches = matches;
    slot->facts.huntWant = want;
}

void halRefresh(Slot* slot) {
    if (pidStillMusic(slot->hal.pid) == 0) {
        slot->hal.pid = musicPID();
    }
    uint32_t output = 0;
    const int haveDefault =
        quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &output) == noErr
            ? 1
            : 0;
    if (slot->settings.outputDevice != 0) {
        slot->hal.output = slot->settings.outputDevice;
    } else if (slot->hal.didStealDefault != 0 && slot->hal.savedDefaultOutput != 0) {
        slot->hal.output = slot->hal.savedDefaultOutput;
    } else if (haveDefault != 0 && output != 0) {
        slot->hal.output = output;
    }
    uint32_t ids[64];
    uint32_t count = 0;
    if (quantap_mix_hal_copy_device_ids(ids, 64, &count) == 0) {
        if (count > 64) {
            count = 64;
        }
    } else {
        count = 0;
    }
    int foundLoopback = 0;
    int identified = 0;
    for (uint32_t i = 0; i < count; ++i) {
        bool devIdentified = false;
        const int isLoopback = halDeviceIsLoopback(ids[i], nullptr, 0, false, &devIdentified);
        if (!devIdentified) {
            continue;
        }
        identified = 1;
        if (isLoopback != 0) {
            slot->hal.mixDevice = ids[i];
            foundLoopback = 1;
            break;
        }
    }
    if (foundLoopback == 0 && identified != 0) {
        slot->hal.mixDevice = 0;
        slot->hal.mixHz = 0;
    }
    double hz = 0;
    if (slot->hal.mixDevice != 0 && quantap_mix_hal_get_nominal_sample_rate(slot->hal.mixDevice, &hz) == 0) {
        slot->hal.mixHz = hz;
    }
    uint32_t running = 0;
    int haveRunning = 0;
    if (slot->hal.aggregate != 0 &&
        quantap_tap_get_device_is_running(slot->hal.aggregate, &running) == noErr) {
        haveRunning = 1;
    }
    const double keepLocked = slot->facts.lockedHz;
    const double keepCandidate = slot->facts.candidateHz;
    const int32_t keepPhase = slot->facts.gridPhase;
    const int32_t keepArmed = slot->facts.huntArmed;
    const int32_t keepBits = slot->facts.sourceBits;
    const int32_t keepAlive = slot->facts.aliveWindows;
    const int32_t keepIORunning = slot->facts.ioRunning;
    Facts& facts = slot->facts;
    facts = {};
    facts.tapInstalled = slot->hal.tap != 0 ? 1 : 0;
    facts.processTapInstalled = facts.tapInstalled;
    facts.ioRunning = haveRunning != 0 ? (running != 0 ? 1 : 0) : keepIORunning;
    facts.ioStartArmed = slot->hal.ioArmed;
    facts.tccMinted = slot->hal.ioArmed;
    facts.micGranted = 1;
    facts.musicPIDLive = slot->hal.pid > 0 ? 1 : 0;
    facts.mixHz = slot->hal.mixHz;
    facts.followsMusic = slot->settings.followsMusic;
    facts.candidateHz = keepCandidate >= quantap_pcm_min_rate() ? keepCandidate : slot->settings.endpointRate;
    facts.lockedHz = keepLocked;
    facts.gridPhase = keepPhase;
    facts.huntArmed = keepArmed;
    facts.sourceBits = keepBits;
    facts.aliveWindows = keepAlive;
    facts.dacRendering = slot->hal.unit != nullptr ? 1 : 0;
    facts.reclockReady = slot->hal.deadline != nullptr ? 1 : 0;
    facts.streaming = slotLoopState(slot).playing != 0 ? 1 : 0;
    halReadCadence(slot);
    halPublishSourceFacts(slot);
    publishSourceChromeSnapshot(slot);
}

} // namespace sourcesink
} // namespace quantap

int32_t quantap_source_to_sink_live_handoff_idle(void) {
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return 0;
    if (quantap::sourcesink::isOffLoop(slot)) {
        return quantap::sourcesink::copySourceChromeSnapshot(slot).liveRateHandoff == 0 ? 1 : 0;
    }
    const auto* music = quantap::sourcesink::musicStateIf(slot);
    return (music == nullptr || (music->liveRateHandoff == 0 && music->listenEgressPolls == 0)) ? 1 : 0;
}

int32_t quantap_source_to_sink_copy_dac_chrome(QuantapSourceToSinkDACChrome* out) {
    if (out == nullptr) {
        return 0;
    }
    *out = {};
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 0;
    }
    out->exclusive = slot->hal.exclusive;
    out->live = dacChromeUnitAttached(*slot);
    out->playing = dacChromeSessionPlaying(*slot);
    out->auClientIsFloat = slot->hal.auClientIsFloat;
    out->auClientBits = slot->hal.auClientBits;
    out->auClientContainerBytes = slot->hal.auClientContainerBytes;
    out->auClientAlignedHigh = slot->hal.auClientAlignedHigh;
    out->integerDeclined = slot->hal.integerDeclined;
    out->integerDeclineStatus = slot->hal.integerDeclineStatus;
    out->integerDeclineRateHz = slot->hal.integerDeclineRateHz;
    out->physicalHz = slot->hal.physicalHz;
    quantap_usb_physical_facts(&slot->hal.physical, &out->physicalFacts);
    out->clientHz = slot->hal.clientHz;
    out->outputDevice = slot->hal.output;
    if (slot->hal.integerDeclined != 0) {
        out->clientKind = quantapDACHALClientFloat32Declined;
    } else if (slot->hal.unit != nullptr) {
        out->clientKind = slot->hal.auClientIsFloat != 0 ? quantapDACHALClientFloat32
                                                         : quantapDACHALClientInteger;
    } else {
        out->clientKind = quantapDACHALClientIdle;
    }
    quantap::sourcesink::RetainedRef<QuantapDACDeadline, quantap_dac_deadline_release> deadline;
    int32_t musicIO = 0;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        deadline = quantap::sourcesink::retainFrom<
            QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(slot->hal.deadline);
        if (quantap::sourcesink::slotUpstreamSource(slot) == quantap::sourcesink::UpstreamSource::kMusicTap) {
            musicIO = quantap_grid_hunt_last_decision(
                          slot->hal.hunt)
                          .musicIO;
        }
    }
    float fadeTo = 0;
    int egressAccepting = 0;
    int silent = 1;
    int fadeFrames = 0;
    QuantapDACStatus status{};
    int haveStatus = 0;
    if (deadline) {
        quantap_dac_deadline_gain_snapshot(
            deadline.get(), nullptr, &fadeTo, &egressAccepting, &silent, &fadeFrames);
        haveStatus = quantap_dac_deadline_status(deadline.get(), &status);
    }
    out->halBusy = quantap_dac_render_busy(
        haveStatus != 0 ? status.reason : -1,
        haveStatus != 0 ? status.preRollMet : 1,
        fadeFrames);
    out->egressAccepting = egressAccepting;
    out->digitallySilent =
        quantap_dac_digitally_silent_with_fade(silent, egressAccepting, fadeFrames, fadeTo);
    out->musicIO = musicIO;
    return 1;
}
