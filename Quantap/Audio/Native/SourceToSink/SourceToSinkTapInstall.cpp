#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "MusicPostLockBridge.h"
#include "SourceToSinkChrome.hpp"
#include "SourceToSinkClockTest.h"
#include <atomic>
#include "SourceToSinkSettingsLog.hpp"
#include "AudioDeadlinePolicy.h"
#include "AudioHALProperty.hpp"
#include "DACAUHALBridge.h"
#include "LocalDACProgramInternal.hpp"
#include "DACDeadline.h"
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
#include "GridHuntListen.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "AudioTimingAcc.hpp"
#include "PCMRingBridge.h"
#include "QuantapRTLog.h"
#include <CoreFoundation/CoreFoundation.h>
#include "FixedText.hpp"
#include "TapInstallDescription.h"
#include <cmath>
#include <time.h>
#include <cstdio>
#include <cstring>
#include <libproc.h>

namespace quantap {
namespace sourcesink {

int halArm(Slot* slot) {
    if (slot->hal.ioArmed != 0 || slot->hal.aggregate == 0 || slot->hal.handoff == nullptr) {
        return slot->hal.ioArmed != 0 ? 0 : 1;
    }
    if (quantap_tap_device_start_may(slot->hal.ioArmed) == 0 ||
        quantap_tap_io_start_gate_may_arm(slot->hal.ioArmed) == 0) {
        return 0;
    }
    const double rate = slotLoopState(slot).parkHz >= quantap_pcm_min_rate() ? slotLoopState(slot).parkHz : quantap_pcm_min_rate();
    double held = 0;
    const int haveHeld = quantap_tap_get_nominal_sample_rate(slot->hal.aggregate, &held) == 0 &&
                         held >= quantap_pcm_min_rate();
    if (quantap_tap_set_nominal_sample_rate(slot->hal.aggregate, rate) != 0) {
        return 1;
    }
    const uint32_t frames = quantap_tap_hal_buffer_frames(rate);
    if (quantap_tap_io_buffer_may_set(slot->hal.ioArmed) != 0 &&
        quantap_tap_set_buffer_frame_size(slot->hal.aggregate, frames) != noErr) {
        if (haveHeld != 0) {
            (void)quantap_tap_set_nominal_sample_rate(slot->hal.aggregate, held);
        }
        return 1;
    }
    if (slot->hal.proc == nullptr) {
        AudioDeviceIOProcID proc = nullptr;
        const OSStatus made = quantap_tap_create_io_proc(
            slot->hal.aggregate, quantapTapIOCallback(), slot->hal.handoff, &proc);
        if (made != noErr || proc == nullptr) {
            return 1;
        }
        slot->hal.proc = proc;
    }
    halPublish(slot);
    auto* path = slot->hal.path;
    quantap_tap_path_bind_timing_io(path);
    quantap_timing_health_listen(slot->hal.aggregate, 1);
    OSStatus started = quantap_tap_device_start(slot->hal.aggregate, slot->hal.proc);
    if (started != noErr) {
        started = quantap_tap_device_start(slot->hal.aggregate, slot->hal.proc);
    }
    if (started != noErr) {
        quantap_timing_health_detach(slot->hal.aggregate);
        quantap_tap_path_unbind_timing_io(path);
        return 1;
    }
    slot->hal.ioArmed = 1;
    halPublish(slot);
    return 0;
}

void halPrepareDSPEgress(
    Slot* slot,
    double park,
    double* outRate,
    int* outClientIsFloat,
    int* outContainerBytes,
    int* outBits,
    int* outBytesPerFrame,
    int* outAlignedHigh) {
    const double rate = halEgressRate(slot);
    const int endpointBits = quantap_sourcesink_park_endpoint_bits(
        slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
    const DSPWidths widths = dspWidths(slot);
    slot->preparedMusicBits.store(widths.musicBits, std::memory_order_release);
    const int bytesPerFrame = widths.ringBpf;
    const int endpointCont = quantap_dac_endpoint_container_bytes(endpointBits);
    const int containerBytes = quantap_source_to_sink_deadline_client_container_bytes(
        slot->hal.auClientContainerBytes, endpointCont);
    const int liveEmit = quantap_dsp_live_emit_bits(0, widths.emitBits);
    const int bits = quantap_source_to_sink_deadline_grid_bits(slot->hal.auClientBits, liveEmit);
    const int alignedHigh = slot->hal.auClientContainerBytes > 0
                                ? quantap_source_to_sink_deadline_client_aligned_high(
                                      slot->hal.auClientAlignedHigh, containerBytes, bits)
                                : quantap_source_to_sink_deadline_grid_aligned_high(bytesPerFrame, widths.emitBits);
    auto* run = slot->hal.dspRun;
    const int mult = appliedMultiplier(slot);
    const int blockFrames = wantedDSPKernelSnap(slot).blockFrames;
    const int egressCeiling =
        quantap_sourcesink_dsp_egress_ring_ceiling_bytes(mult, bytesPerFrame, blockFrames, park);
    quantap_dsp_run_set_transport(run, bytesPerFrame, egressCeiling);
    quantap_dsp_run_set_bits(run, liveEmit);
    // Kept opening fill is already in the FIR; scrub floor would stall its group delay.
    const int dspLead = slotKeepsOpeningFill(slot) != 0 ? 0 : quantap_dsp_run_ingress_preroll_frames(park);
    quantap_dsp_run_set_egress_lead(run, dspLead);
    const int dacLead = quantap_dac_play_block_lead_frames(blockFrames, mult);
    const long long leadBytes = dacLead > 0 ? (long long)dacLead * bytesPerFrame : 0;
    const int playable = leadBytes > 0 && (long long)egressCeiling > leadBytes
                             ? (int)((long long)egressCeiling - leadBytes)
                             : 0;
    quantap_dac_deadline_set_egress_lead(
        slot->hal.deadline, dacLead, playable);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP,
                            "play prepare dsp rate=%.0f bpf=%d float=0 cont=%d client=%d grid=%d ah=%d music=%d "
                            "dspLead=%d dacLead=%d emit=%d rMax=%d",
                            rate, bytesPerFrame, endpointCont, containerBytes, bits, alignedHigh,
                            widths.musicBits, dspLead, dacLead, liveEmit, widths.rendererMax);
    *outRate = rate;
    *outClientIsFloat = 0;
    *outContainerBytes = containerBytes;
    *outBits = bits;
    *outBytesPerFrame = bytesPerFrame;
    *outAlignedHigh = alignedHigh;
}

void halPrepareParkEgress(
    Slot* slot,
    double rate,
    int* outClientIsFloat,
    int* outContainerBytes,
    int* outBits,
    int* outBytesPerFrame,
    int* outAlignedHigh) {
    const int musicBits = slot->facts.confirmBits >= 16 ? slot->facts.confirmBits : 24;
    slot->preparedMusicBits.store(musicBits, std::memory_order_release);
    const int endpointBits = quantap_sourcesink_park_endpoint_bits(
        slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
    const int rendererMax = quantap_sourcesink_dsp_renderer_ceiling_bits(endpointBits, 1);
    const int dspOut = quantap_dsp_output_following(rendererMax);
    const int emitBits = quantap_packed_content_depth(musicBits, 0, 0, rendererMax, dspOut);
    const int bytesPerFrame = quantap_sourcesink_park_play_ring_bytes_per_frame(musicBits, endpointBits);
    int clientIsFloat = 1;
    int bits = emitBits;
    int containerBytes = quantap_sourcesink_park_ring_container_bytes(musicBits, endpointBits);
    int alignedHigh = quantap_source_to_sink_deadline_grid_aligned_high(bytesPerFrame, emitBits);
    if (slot->hal.auClientContainerBytes > 0) {
        clientIsFloat = slot->hal.auClientIsFloat;
        containerBytes = quantap_source_to_sink_deadline_client_container_bytes(
            slot->hal.auClientContainerBytes, containerBytes);
        bits = quantap_source_to_sink_deadline_grid_bits(slot->hal.auClientBits, bits);
        alignedHigh = quantap_source_to_sink_deadline_client_aligned_high(
            slot->hal.auClientAlignedHigh, containerBytes, bits);
    }
    quantap_dac_deadline_set_egress_lead(
        slot->hal.deadline,
        quantap_sourcesink_park_dac_egress_lead_frames(slot->hal.dspMixLTeardown),
        0);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play prepare park rate=%.0f bpf=%d float=%d bits=%d music=%d emit=%d",
                            rate, bytesPerFrame, clientIsFloat, bits, musicBits, emitBits);
    *outClientIsFloat = clientIsFloat;
    *outContainerBytes = containerBytes;
    *outBits = bits;
    *outBytesPerFrame = bytesPerFrame;
    *outAlignedHigh = alignedHigh;
}

void halPrepare(Slot* slot) {
    halPublish(slot);
    if (slot->hal.deadline == nullptr || quantap_sourcesink_endpoint_bits_ready(slot->settings.endpointBits) == 0) {
        return;
    }
    const int dsp = slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr ? 1 : 0;
    const double park = slotLoopState(slot).parkHz >= quantap_pcm_min_rate() ? slotLoopState(slot).parkHz : quantap_pcm_min_rate();
    int clientIsFloat = 1;
    int containerBytes = 4;
    int bits = 32;
    int bytesPerFrame = 8;
    int alignedHigh = 0;
    double rate = park;
    auto* playRing = slot->hal.egressRing;
    const int dspEgress = quantap_source_to_sink_dsp_deadline_packed_egress(
        dsp, slot->hal.dspRun != nullptr ? 1 : 0, slot->hal.egressRing != nullptr ? 1 : 0);
    if (dspEgress != 0) {
        halPrepareDSPEgress(slot, park, &rate, &clientIsFloat, &containerBytes, &bits, &bytesPerFrame, &alignedHigh);
    } else {
        halPrepareParkEgress(slot, rate, &clientIsFloat, &containerBytes, &bits, &bytesPerFrame, &alignedHigh);
    }
    quantap_dac_deadline_set_transport(
        slot->hal.deadline,
        quantap_pcm_ring_storage_raw(playRing),
        rate,
        2,
        bytesPerFrame,
        clientIsFloat,
        containerBytes,
        bits,
        alignedHigh,
        1,
        0,
        slot->hal.dopPassthrough ? quantapDACTransportPassDoP : quantapDACTransportPassNone);
}

int halPark(Slot* slot) {
    if (MusicTapSourceState* music = musicStateIf(slot)) {
        music->huntSweeps = 0;
    }
    const double parkHz = slotLoopState(slot).parkHz;
    if (slot->hal.ioArmed != 0 || slot->hal.aggregate == 0) {
        return 1;
    }
    if (parkHz >= quantap_pcm_min_rate() &&
        quantap_tap_set_nominal_sample_rate(slot->hal.aggregate, parkHz) != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMixClock,
                                "play tap-park fail hz=%.0f", parkHz);
        return 0;
    }
    return 1;
}

int halDeviceIsLoopback(
    AudioObjectID device,
    char* outUID,
    size_t uidCap,
    bool assumeOnQueryFail,
    bool* outIdentified) {
    if (outUID != nullptr && uidCap > 0) {
        outUID[0] = '\0';
    }
    if (outIdentified != nullptr) {
        *outIdentified = false;
    }
    if (device == 0) {
        return 0;
    }
    char name[128] = {};
    char uid[256] = {};
    const int haveName =
        quantap_mix_hal_copy_device_name(device, name, sizeof(name)) == noErr ? 1 : 0;
    const int haveUID =
        quantap::hal::copyCFString(device, kAudioDevicePropertyDeviceUID, uid, sizeof(uid)) == noErr
            ? 1
            : 0;
    if (haveName == 0 && haveUID == 0) {
        return assumeOnQueryFail ? 1 : 0;
    }
    if (outIdentified != nullptr) {
        *outIdentified = true;
    }
    const int isLoopback = quantap_hal_name_is_loopback_driver(name, uid);
    if (isLoopback != 0 && haveUID != 0 && uid[0] != '\0' && outUID != nullptr && uidCap > 0) {
        const size_t n = std::min(std::strlen(uid), uidCap - 1);
        std::memcpy(outUID, uid, n);
        outUID[n] = '\0';
    }
    return isLoopback;
}

int halMixDumpIsLoopback(const Slot* slot) {
    if (slot == nullptr || slot->hal.mixDevice == 0) return 0;
    return halDeviceIsLoopback(slot->hal.mixDevice, nullptr, 0, false);
}

int halDefaultOnMixDump(const Slot* slot) {
    if (slot == nullptr || slot->hal.mixDevice == 0) return 0;
    uint32_t current = 0;
    quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current);
    return current == slot->hal.mixDevice ? 1 : 0;
}

void halLogSourceToSinkRoute(Slot* slot, const char* why) {
    if (slot == nullptr) return;
    uint32_t current = 0;
    quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &current);
    const char* label = why != nullptr && why[0] != '\0' ? why : "route";
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "play route default=%u mix=%u tap=%u armed=%d why=%s",
                            (unsigned)current, (unsigned)slot->hal.mixDevice, (unsigned)slot->hal.tap, (int)slot->hal.ioArmed, label);
}

} // namespace sourcesink
} // namespace quantap

namespace quantap {
namespace sourcesink {

void halLogMixStreamProbe(Slot* slot) {
    if (slot == nullptr || slot->hal.mixDevice == 0) {
        return;
    }
    uint32_t defaultOut = 0;
    quantap_mix_hal_get_default_device(kAudioHardwarePropertyDefaultOutputDevice, &defaultOut);
    uint32_t streams[8];
    uint32_t streamCount = 0;
    (void)quantap_mix_hal_copy_stream_ids(
        slot->hal.mixDevice, kAudioDevicePropertyScopeOutput, streams, 8, &streamCount);
    double physHz = 0;
    int physBits = 0;
    if (streamCount > 0) {
        QuantapPhysicalASBD asbd{};
        if (quantap_mix_hal_get_stream_format(
                streams[0], kAudioDevicePropertyScopeOutput, &asbd) == noErr) {
            physHz = asbd.sampleRate;
            physBits = static_cast<int>(asbd.bitsPerChannel);
        }
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentSource,
                            "play tap-src default=%u mix=%u musicIO=%d stream0=%u phys=%.0f/%d",
                            (unsigned)defaultOut,
                            (unsigned)slot->hal.mixDevice,
                            halProbeMusicIsRunningOutput(slot),
                            streamCount > 0 ? (unsigned)streams[0] : 0u,
                            physHz,
                            physBits);
}

int halProbeMusicIsRunningOutput(const Slot* slot) {
#if QUANTAP_TEST_HOOKS
    const int forced = quantap::sourcesink::testMusicRunning();
    if (forced >= 0) {
        return forced;
    }
#endif
    if (slot == nullptr || slot->hal.process == 0) {
        return 0;
    }
    uint32_t running = 0;
    if (quantap_tap_get_process_is_running_output(slot->hal.process, &running) != noErr) {
        return 0;
    }
    return running != 0 ? 1 : 0;
}

static int pathIsMusic(const char* path) {
    return path != nullptr && std::strstr(path, "/Music.app/Contents/MacOS/Music") != nullptr ? 1 : 0;
}

int pidStillMusic(int32_t pid) {
    if (pid <= 0) {
        return 0;
    }
    char path[PROC_PIDPATHINFO_MAXSIZE];
    if (proc_pidpath(pid, path, sizeof(path)) <= 0) {
#if QUANTAP_TEST_HOOKS
        return testIsNativeRunner() != 0 ? 1 : 0;
#else
        return 0;
#endif
    }
    return pathIsMusic(path);
}

int32_t musicPID() {
    const int bytes = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
    if (bytes <= 0) {
        return 0;
    }
    const int count = bytes / static_cast<int>(sizeof(pid_t)) + 8;
    pid_t pids[4096];
    const int n = count > 4096 ? 4096 : count;
    const int wrote = proc_listpids(PROC_ALL_PIDS, 0, pids, n * static_cast<int>(sizeof(pid_t)));
    const int have = wrote / static_cast<int>(sizeof(pid_t));
    for (int i = 0; i < have; ++i) {
        if (pids[i] <= 0) {
            continue;
        }
        char path[PROC_PIDPATHINFO_MAXSIZE];
        if (proc_pidpath(pids[i], path, sizeof(path)) <= 0) {
            continue;
        }
        if (pathIsMusic(path) != 0) {
            return pids[i];
        }
    }
    return 0;
}

QuantapPCMRing* halEnsureRing(QuantapPCMRing* existing) {
    if (existing != nullptr) {
        return existing;
    }
    return quantap_pcm_ring_storage_create(kRingBytes);
}

static int resolveTapLoopbackUID(AudioObjectID mixDevice, char (&mixDumpUID)[256]) {
    mixDumpUID[0] = '\0';
    if (halDeviceIsLoopback(mixDevice, mixDumpUID, sizeof(mixDumpUID), false) != 0 &&
        mixDumpUID[0] != '\0') {
        return 1;
    }
    mixDumpUID[0] = '\0';
    return 0;
}

void cleanupPartialTapInstall(Slot* slot, bool destroyEgressRing) {
    if (slot == nullptr) {
        return;
    }
    quantap_timing_bind_handoff(nullptr);
    QuantapTapHandoff* handoff = nullptr;
    QuantapTapPath* path = nullptr;
    QuantapPCMRing* ring = nullptr;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        handoff = slot->hal.handoff;
        slot->hal.handoff = nullptr;
        slot->hal.handoffID = 0;
        const uint64_t pathID = slot->hal.pathID;
        path = slot->hal.path;
        slot->hal.path = nullptr;
        slot->hal.pathID = 0;
        if (path != nullptr || (pathID != 0 && slot->spectrumArmedPathID == pathID)) {
            slot->spectrumArmedPathID = 0;
            slot->spectrumArmedWord = nullptr;
        }
        if (destroyEgressRing) {
            ring = slot->hal.egressRing;
            slot->hal.egressRing = nullptr;
        }
    }
    if (handoff != nullptr) {
        quantap_tap_handoff_retire(handoff);
        quantap_tap_handoff_finish_destroy(handoff);
    }
    if (path != nullptr) {
        quantap_tap_path_destroy(path);
    }
    if (ring != nullptr) {
        quantap_pcm_ring_storage_destroy(ring);
    }
    if (slot->hal.aggregate != 0) {
        quantap_tap_destroy_aggregate(slot->hal.aggregate);
        slot->hal.aggregate = 0;
    }
    if (slot->hal.tap != 0) {
        quantap_tap_destroy_process_tap(slot->hal.tap);
        slot->hal.tap = 0;
    }
    if (slot->hal.aggregateDict != nullptr) {
        CFRelease(slot->hal.aggregateDict);
        slot->hal.aggregateDict = nullptr;
    }
    if (slot->hal.description != nullptr) {
        quantap_tap_install_release_description(slot->hal.description);
        slot->hal.description = nullptr;
    }
    slot->hal.process = 0;
}

int createAndBindTap(Slot* slot, AudioObjectID process, const char* tapUUID, const char* aggregateUUID, const char* mixDumpUID, int hasLoopback) {
    QuantapTapLifeSnap snap{};
    const int permitBind = quantap_allow_once_permits(
        quantapAllowOpBindTapToLoopbackStream,
        quantapAllowMomentIdleInstall,
        snap);
    QuantapTapInstallDescriptionInput descIn{};
    descIn.process = process;
    descIn.mixDumpDeviceUID = mixDumpUID;
    descIn.tapUUIDUtf8 = tapUUID;
    descIn.displayName = "Quantap Music";
    descIn.hasLoopbackUID = hasLoopback;
    descIn.permitBindStream0 = permitBind;
    descIn.muteMixdownWhenNoStream0 = 1;
    QuantapTapInstallDescriptionFacts facts{};
    quantap_tap_install_description_facts(&descIn, &facts);
    void* description = quantap_tap_install_create_description(&descIn);
    if (description == nullptr) return 1;
    CFDictionaryRef aggregate = quantap_tap_install_create_aggregate_dict(tapUUID, aggregateUUID);
    if (aggregate == nullptr) {
        quantap_tap_install_release_description(description);
        return 1;
    }
    QuantapTapInstallCreateResult created{};
    quantap_tap_install_create(description, aggregate, &created);
    slot->hal.description = description;
    slot->hal.aggregateDict = (void*)aggregate;
    if (created.tapStatus == noErr && created.tap != kAudioObjectUnknown) {
        slot->hal.tap = created.tap;
    }
    if (created.aggregateStatus == noErr && created.aggregate != kAudioObjectUnknown) {
        slot->hal.aggregate = created.aggregate;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentSource,
                            "create-tap status=%d tapID=%u mixBind=%d mute=%d mixDev=%u mixUid=%s musicIO=%d",
                            (int)created.tapStatus, (unsigned)created.tap, facts.stream0, facts.muteBehavior,
                            (unsigned)slot->hal.mixDevice, mixDumpUID, halProbeMusicIsRunningOutput(slot));
    if (slot->hal.tap == 0 || slot->hal.aggregate == 0) {
        cleanupPartialTapInstall(slot, false);
        return 1;
    }
    QuantapPhysicalASBD tapFmt{};
    if (quantap_tap_get_format(slot->hal.tap, &tapFmt) == noErr) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentSource,
                                "tap-format %.0f Hz float=%d bits=%u mixdown=%d",
                                tapFmt.sampleRate, (tapFmt.formatFlags & kAudioFormatFlagIsFloat) != 0 ? 1 : 0,
                                (unsigned)tapFmt.bitsPerChannel, facts.isMixdown);
    }
    return 0;
}

int halInstall(Slot* slot) {
    if (slot->hal.tap != 0 && slot->hal.aggregate != 0) {
        return 0;
    }
#if QUANTAP_TEST_HOOKS
    if (testIsNativeRunner() != 0) {
        return 1;
    }
#endif
    if (slot->hal.pid <= 0) {
        slot->hal.pid = musicPID();
    }
    if (slot->hal.pid <= 0) {
        return 1;
    }
    AudioObjectID process = kAudioObjectUnknown;
    if (quantap_tap_translate_pid_to_process(slot->hal.pid, &process) != noErr || process == kAudioObjectUnknown) {
        return 1;
    }
    slot->hal.process = process;
    char tapUUID[64];
    char aggregateUUID[64];
    quantap_tap_install_store_tap_uuid(tapUUID, sizeof(tapUUID), 0);
    quantap_tap_install_store_aggregate_uid(aggregateUUID, sizeof(aggregateUUID), 0);
    char mixDumpUID[256];
    const int hasLoopback = resolveTapLoopbackUID(slot->hal.mixDevice, mixDumpUID);
    if (createAndBindTap(slot, process, tapUUID, aggregateUUID, mixDumpUID, hasLoopback) != 0) {
        return 1;
    }
    const bool hadEgressRing = slot->hal.egressRing != nullptr;
    {
        auto* path = quantap_tap_path_create();
        if (path == nullptr) {
            cleanupPartialTapInstall(slot, false);
            return 1;
        }
        std::lock_guard<std::mutex> lock(gTapPathMu);
        slot->hal.path = path;
        slot->hal.pathID = path != nullptr ? nextHALObjectID() : 0;
        if (slot->spectrumArmedWord != nullptr) {
            quantap_tap_path_set_spectrum(path, nullptr, nullptr, slot->spectrumArmedWord);
            slot->spectrumArmedPathID = slot->hal.pathID;
            slot->spectrumLogged = 0;
        }
    }
    QuantapPCMRing* egressRing = ensureHALRing(slot, &HAL::egressRing);
    if (egressRing == nullptr) {
        cleanupPartialTapInstall(slot, false);
        return 1;
    }
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(quantapTapPathConsume, slot->hal.path);
    storeHALPointer(slot, &HAL::handoff, handoff);
    if (slot->hal.aggregate == 0 || handoff == nullptr) {
        cleanupPartialTapInstall(slot, !hadEgressRing);
        return 1;
    }
    quantap_timing_bind_handoff(slot->hal.handoff);
    SlotJobState& ls = slotLoopState(slot);
    if (ls.parkHz < quantap_pcm_min_rate()) {
        ls.parkHz = quantap_grid_hunt_order_first_hz();
    }
    halBindHunt(slot);
    halPublish(slot);
    halArmHunt(slot);
    return 0;
}

} // namespace sourcesink
} // namespace quantap
