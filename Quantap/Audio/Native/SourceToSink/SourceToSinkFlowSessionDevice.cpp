#include "SourceToSinkInternal.hpp"
#include "FilePlaybackBridge.h"
#include "Control.h"
#include "ControlLoop.hpp"
#include "DACAUHALBridge.h"
#include "DACDeadline.h"
#include "HALPropertyBridge.h"
#include "MixHALBridge.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "QuantapPCMWord.hpp"
#include "QuantapRTLog.h"
#include "SessionExecutionPlayPath.h"
#include "StartIngestExecutionBridge.h"
#include <CoreAudio/CoreAudio.h>
#include "PolicyTablesSourceToSink.h"
#include "AudioDeadlinePolicy.h"
#include "DACAUHALBridgeVolume.h"
#include "DACControl.h"
#include "EgressRateBridge.h"
#include "GridHuntListen.h"
#include "GridSessionBridge.h"
#include "HTTPIdleRearm.h"
#include "LocalDACProgramInternal.hpp"
#include "MusicPostLockBridge.h"
#include "ReclockState.h"
#include "SessionOrchestrationState.h"
#include "SourceToSink.h"
#include "UPnPControlBridge.h"
#include "DSPQuantizer.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <sched.h>
#include "AudioDeadlineShared.h"

namespace {

bool runInlineOnSlot(const quantap::sourcesink::Slot* slot) {
    return slot == nullptr || slot->control == nullptr || !quantap::sourcesink::isOffLoop(slot);
}

int deviceChangeStopEntry(void* ctx) {
    auto* slot = static_cast<quantap::sourcesink::Slot*>(ctx);
    if (slot != nullptr) {
        quantap::sourcesink::noteDeviceChangeStop(slot);
    }
    return 0;
}

int postDetachedOrInline(quantap::sourcesink::Slot* slot, int (*fn)(void*)) {
    if (slot == nullptr || fn == nullptr) {
        return 0;
    }
    if (runInlineOnSlot(slot)) {
        return fn(slot);
    }
    const bool manualLoop =
        slot->loop->mode() == quantap::control::ControlLoop::Mode::kManual;
    const int maxAttempts = manualLoop ? 8 : 64;
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        if (quantap_control_post_run_detached(slot->control, fn, slot) != 0) {
            return 1;
        }
        if (!manualLoop) {
            sched_yield();
        }
    }
    // Never mutate ControlLoop-owned Slot state concurrently with a live threaded loop.
    if (manualLoop) {
        return fn(slot);
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                            "control-queue full; dropped detached stop to avoid cross-thread Slot race");
    return 0;
}

} // namespace

extern "C" void quantap_sourcesink_note_device_change_stop(void) {
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (slot == nullptr) return;
    (void)postDetachedOrInline(slot, deviceChangeStopEntry);
}

extern "C" int quantap_sourcesink_device_change_should_resume(uint32_t device, int outputIsUnsafe) {
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (slot == nullptr) {
        return 0;
    }
    const int pending = slot->resumeAfterDeviceChange.load(std::memory_order_acquire);
    const int sleepBlocks = slot->power.blocksEgress();
    return quantap_sourcesink_device_change_may_resume(pending, device, outputIsUnsafe, sleepBlocks);
}

namespace quantap {
namespace sourcesink {

int halLocalDACWaitingForDevice(const Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    const uint32_t mixDevice = slot->hal.mixDevice != 0 ? slot->hal.mixDevice : slot->settings.loopbackDevice;
    return quantap_sourcesink_local_dac_waiting_for_device(
        quantap_http_idle_rearm_uses_local_dac_now(),
        slot->settings.outputDevice,
        mixDevice);
}

namespace device {

namespace {

UInt32 copySystemDeviceIDs(AudioObjectID* out, UInt32 cap) {
    uint32_t count = 0;
    if (quantap_mix_hal_copy_device_ids(out, cap, &count) != noErr) {
        return 0;
    }
    return count < cap ? count : cap;
}

} // namespace

int outputIDListed(uint32_t id) {
    if (id == 0) return 0;
    AudioObjectID ids[64];
    const UInt32 count = copySystemDeviceIDs(ids, 64);
    for (UInt32 i = 0; i < count; ++i) {
        if (ids[i] == id) return 1;
    }
    return 0;
}

uint32_t firstSafeOutput() {
    AudioObjectID ids[64];
    const UInt32 count = copySystemDeviceIDs(ids, 64);
    for (UInt32 i = 0; i < count; ++i) {
        char name[256];
        int32_t inCh = 0;
        int32_t outCh = 0;
        if (quantap_hal_audio_device_probe(
                ids[i], name, sizeof(name), nullptr, 0, &inCh, &outCh, nullptr, 0, nullptr) == 0 ||
            outCh <= 0) {
            continue;
        }
        uint32_t transport = 0;
        if (quantap_mix_hal_get_transport_type(ids[i], &transport) != noErr) {
            continue;
        }
        if (quantap_hal_monitor_output_is_unsafe(name, transport) != 0) continue;
        return ids[i];
    }
    return 0;
}

void recoverMissingOutput(Slot* slot) {
    SlotJobState& ls = slotLoopState(slot);
    if (quantap_http_idle_rearm_remote_renderer_now() != 0) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC,
                                "play unplug keep remote renderer playing=%d",
                                ls.playing != 0 ? 1 : 0);
        return;
    }
    const uint32_t id = firstSafeOutput();
    if (id == 0 || quantap_hal_monitor_may_adopt_replacement(id, 0) == 0) return;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play replug device=%u playing=%d", (unsigned)id, ls.playing != 0 ? 1 : 0);
    slot->settings.outputDevice = id;
    slot->hal.output = id;
    updatePublishedState(slot, [id](PublishedSlotState& s) { s.outputDevice = id; });
    slot->unplugRecoveryDevice.store(id, std::memory_order_release);
    if (ls.playing != 0) {
        slot->restartAfterUnplug.store(1, std::memory_order_release);
        noteDeviceChangeStop(slot);
    }
}

} // namespace device
} // namespace sourcesink
} // namespace quantap

extern "C" int quantap_sourcesink_should_silence_missing_output(
    int playing, uint32_t bound, int boundListed) {
    return (playing != 0 && bound != 0 && boundListed == 0) ? 1 : 0;
}

static void silenceDeadline(quantap::sourcesink::Slot* slot) {
    quantap::sourcesink::RetainedRef<QuantapDACDeadline, quantap_dac_deadline_release> deadline;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        deadline = quantap::sourcesink::retainFrom<QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(
            slot->hal.deadline);
    }
    if (deadline) {
        quantap_dac_deadline_set_egress_accepting(deadline.get(), 0);
        quantap_dac_deadline_snap_gain(deadline.get(), 0.f);
    }
}

static int silenceMissingOutputEntry(void* ctx) {
    auto* slot = static_cast<quantap::sourcesink::Slot*>(ctx);
    if (slot == nullptr) return 0;
    const int playing = quantap::sourcesink::slotLoopState(slot).playing != 0 ? 1 : 0;
    const uint32_t bound = slot->hal.output;
    if (quantap_sourcesink_should_silence_missing_output(
            playing, bound, quantap::sourcesink::device::outputIDListed(bound)) == 0) {
        return 0;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "play unplug device=%u", (unsigned)bound);
    silenceDeadline(slot);
    // Proceed with teardown and recovery even when AudioOutputUnitStop fails on a vanished USB DAC.
    (void)quantap::sourcesink::halStopRunningAU(slot);
    quantap::sourcesink::halTeardownDACOutput(slot, false);
    quantap::sourcesink::device::recoverMissingOutput(slot);
    return 0;
}

extern "C" void quantap_sourcesink_silence_bound_output_if_missing(void) {
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (slot == nullptr) return;
    const quantap::sourcesink::PublishedSlotState pub = quantap::sourcesink::copyPublishedState(slot);
    const int pubPlaying = pub.slotPlaying != 0 ? 1 : 0;
    const uint32_t pubBound = pub.outputDevice;
    if (quantap_sourcesink_should_silence_missing_output(
            pubPlaying, pubBound, quantap::sourcesink::device::outputIDListed(pubBound)) != 0) {
        silenceDeadline(slot);
    }
    (void)postDetachedOrInline(slot, silenceMissingOutputEntry);
}

extern "C" uint32_t quantap_sourcesink_unplug_recovery_device(void) {
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (slot == nullptr) return 0;
    return slot->unplugRecoveryDevice.exchange(0, std::memory_order_acq_rel);
}

static int slotKickAllowed(const quantap::sourcesink::Slot* slot) {
    if (slot->plan.blockedWaitSheet != 0 && slot->hal.unitRunning == 0) {
        return 0;
    }
    const auto& ls = quantap::sourcesink::slotLoopState(slot);
    const int op = ls.opIndex >= 0 && ls.opIndex < slot->plan.count
                       ? slot->plan.ops[ls.opIndex]
                       : 0;
    const int heldOffDAC = ls.job == quantap::sourcesink::Job::kStart && slot->hal.unitRunning == 0 &&
                           ls.opSub != quantap::sourcesink::OpSub::kEntry &&
                           (op == kStartIngestOpStartRenderer || op == kStartIngestOpWaitTapDSP);
    // A lock pause sets opSub. The later rate-settle pause is still Opening.
    const int rateSettle = slot->rateWaits > 0 && op == kStartIngestOpStartRenderer &&
                           quantap_sourcesink_may_program_dac(slot->facts.lockedHz) != 0;
    return (heldOffDAC && rateSettle == 0) ? 0 : 1;
}

static int slotIsPlayingLive(quantap::sourcesink::Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    if (slotKickAllowed(slot) == 0) {
        return 0;
    }
    const auto& ls = quantap::sourcesink::slotLoopState(slot);
    if (ls.playing != 0 || quantap::sourcesink::slotPendingKick(slot) != 0 || ls.job == quantap::sourcesink::Job::kStart) {
        return 1;
    }
    return 0;
}

void quantap::sourcesink::publishSourceChromeSnapshot(quantap::sourcesink::Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    const SlotJobState& ls = slotLoopState(slot);
    const MusicTapSourceState* music = musicStateIf(slot);
    SourceChromeSnapshot snap{};
    snap.facts = slot->facts;
    snap.sourceDepthHeld24 = ls.sourceDepthHeld24;
    snap.tapInstalled = slot->hal.tap != 0 ? 1 : 0;
    snap.facts.tapInstalled = snap.tapInstalled;
    snap.facts.processTapInstalled = snap.tapInstalled;
    snap.parkHz = ls.parkHz;
    snap.ioArmed = slot->hal.ioArmed;
    snap.huntSweeps = music != nullptr ? music->huntSweeps : 0;
    snap.dspOn = slot->settings.dspOn != 0 ? 1 : 0;
    snap.multiplier = appliedMultiplier(slot);
    snap.egressHz = halEgressRate(slot);
    snap.liveRateHandoff = music != nullptr ? music->liveRateHandoff : 0;
    snap.outputDevice = slot->settings.outputDevice;
    snap.endpointBits = slot->settings.endpointBits;
    snap.dspOutputCeilingBits = slot->settings.dspOutputCeilingBits;
    snap.dspEmitBits = slot->hal.dspEmitBits;
    snap.dspRingBpf = slot->hal.dspRingBpf;
    snap.auClientContainerBytes = slot->hal.auClientContainerBytes;
    snap.auClientBits = slot->hal.auClientBits;
    snap.auClientAlignedHigh = slot->hal.auClientAlignedHigh;
    snap.auClientIsFloat = slot->hal.auClientIsFloat;
    std::lock_guard<std::mutex> lock(slot->chromeMu);
    slot->chromeSnap = snap;
    slot->chromeSnapValid = true;
}

quantap::sourcesink::SourceChromeSnapshot quantap::sourcesink::copySourceChromeSnapshot(quantap::sourcesink::Slot* slot) {
    SourceChromeSnapshot snap{};
    if (slot == nullptr) {
        return snap;
    }
    std::lock_guard<std::mutex> lock(slot->chromeMu);
    return slot->chromeSnap;
}

void quantap::sourcesink::publishPlayingSnapshots(quantap::sourcesink::Slot* slot) {
    if (slot == nullptr) {
        return;
    }
    const int32_t slotPlaying = slotLoopState(slot).playing;
    const int32_t execPlaying = slotIsPlayingLive(slot);
    const int32_t kickAllowed = slotKickAllowed(slot);
    const int32_t occupied = slot->occupied ? 1 : 0;
    const int32_t upstream = slot->upstreamSource.load(std::memory_order_acquire);
    updatePublishedState(slot, [=](PublishedSlotState& s) {
        s.occupied = occupied;
        s.slotPlaying = slotPlaying;
        s.executionPlaying = execPlaying;
        s.kickAllowed = kickAllowed;
        s.upstreamSource = upstream;
    });
    publishSourceChromeSnapshot(slot);
}

static int slotIsPlaying(quantap::sourcesink::Slot* slot) {
    if (slot == nullptr) {
        return 0;
    }
    if (quantap::sourcesink::isOffLoop(slot)) {
        const quantap::sourcesink::PublishedSlotState pub = quantap::sourcesink::copyPublishedState(slot);
        if (pub.pendingKick != 0 && pub.kickAllowed != 0) {
            return 1;
        }
        return pub.executionPlaying;
    }
    return slotIsPlayingLive(slot);
}

extern "C" int quantap_sourcesink_is_playing_for(const struct QuantapControl* control) {
    return slotIsPlaying(control != nullptr ? quantap::sourcesink::find(control) : nullptr);
}

extern "C" int quantap_sourcesink_is_playing(void) {
    return slotIsPlaying(quantap::sourcesink::live());
}

extern "C" int quantap_sourcesink_execution_is_playing(int hostSnapshot) {
    if (quantap::sourcesink::live() != nullptr) {
        return quantap_sourcesink_is_playing();
    }
    return hostSnapshot != 0 ? 1 : 0;
}

namespace {

void enterSilent(quantap::sourcesink::Slot* slot) {
    if (slot != nullptr && slot->control != nullptr) {
        quantap_control_dac_enter_silent(slot->control, 0);
    }
}

QuantapControl* playControl(const QuantapSessionExecutionPlayBindings& path, quantap::sourcesink::Slot* slot) {
    if (slot != nullptr && slot->control != nullptr) {
        return slot->control;
    }
    return static_cast<QuantapControl*>(path.control);
}

} // namespace

extern "C" {

int quantap_sourcesink_copy_hunt_lock(int32_t* phase, double* lockedHz, int32_t* streaming) {
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (slot == nullptr) {
        return 0;
    }
    const quantap::sourcesink::PublishedSlotState pub = quantap::sourcesink::copyPublishedState(slot);
    if (pub.occupied == 0) {
        return 0;
    }
    if (phase != nullptr) {
        *phase = pub.gridPhase;
    }
    if (lockedHz != nullptr) {
        double hz = quantap_audio_locked_hz();
        if (!(hz >= quantap_pcm_min_rate())) {
            hz = pub.lockedHz;
        }
        *lockedHz = hz;
    }
    if (streaming != nullptr) {
        *streaming = pub.slotPlaying;
    }
    return 1;
}

int quantap_local_dac_open_nominal_while_hunt_holds(
    uint32_t device, int bits, int channels, int onlyWhileHeld, double* outHz) {
    if (onlyWhileHeld != 0 && quantap_grid_session_may_program_pipe_ready_usb_now() != 0) {
        return 0;
    }
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (device == 0) {
        enterSilent(slot);
        if (outHz != nullptr) {
            *outHz = 0;
        }
        return 1;
    }
    double nominal = 0;
    if (quantap::dacprog::readNominal(device, &nominal) == 0 || !(nominal >= quantap_pcm_min_rate())) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt, "localDAC hunt hold: device=%u has no nominal — skip Set", device);
        if (outHz != nullptr) {
            *outHz = 0;
        }
        return 1;
    }
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) != 0 && path.dmrRenderer != nullptr) {
        const int depth = bits > 0 ? bits : 24;
        const int count = channels > 0 ? channels : 2;
        quantap_dmr_renderer_set_frame(
            static_cast<QuantapDMRRenderer*>(path.dmrRenderer), (depth / 8) * count, 0);
    }
    const int exclusive = quantap::dacprog::hogOutput(device);
    if (exclusive < 0) {
        return 0;
    }
    if (slot != nullptr && (slot->hal.output == 0 || slot->hal.output == device)) {
        slot->hal.exclusive = exclusive;
    }
    enterSilent(slot);
    if (outHz != nullptr) {
        *outHz = nominal;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "localDAC hunt hold: open nominal=%.0f device=%u zeros (no Set)", nominal, device);
    return 1;
}

void quantap_packed_pipe_abort_restore(void* ctx) {
    int32_t phase = 0;
    int32_t streaming = 0;
    const int haveSlot = quantap_sourcesink_copy_hunt_lock(&phase, nullptr, &streaming);
    QuantapSessionExecutionPlayBindings path{};
    const int havePath = quantap_play_path_copy(&path);
    if (haveSlot == 0) {
        if (havePath == 0) {
            return;
        }
        phase = path.sessionHuntPhase;
        streaming = path.isStreaming;
    }
    if (streaming == 0) {
        return;
    }
    int reclockPhase = quantap_session_orch_reclock_phase();
    if (havePath != 0 && path.reclockBox != nullptr) {
        QuantapReclockState state{};
        quantap_reclock_box_export(static_cast<QuantapReclockBox*>(path.reclockBox), &state);
        reclockPhase = state.phase;
    }
    if (reclockPhase != quantapReclockReady) {
        return;
    }
    const bool isMusicTap = quantap_source_to_sink_upstream_source() == quantapUpstreamSourceMusicTap;
    if (isMusicTap && quantap_grid_session_may_egress_proven_gate(phase) == 0) {
        return;
    }
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    QuantapControl* control = playControl(path, slot);
    QuantapDACVolumeRequest req{};
    const int haveReq = control != nullptr ? quantap_control_dac_copy_last_volume(control, &req) : 0;
    if (control == nullptr) {
        return;
    }
    if (haveReq != 0 && quantap_control_dac_set_volume(control, &req) == 0) {
        return;
    }
    if (isMusicTap && quantap_grid_session_may_program_pipe_ready_usb(phase, streaming) == 0) {
        quantap_control_dac_snap_gain(control, 0);
        quantap_play_path_hold_downstream();
        return;
    }
    if (quantap_control_dac_resume(control, haveReq != 0 ? req.pcmGain : 1.f) == 0) {
        return;
    }
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(control, &snap);
    // Hardware-volume PCM release is owned by resumeGain/servicePCMRelease; never override with 1.0f.
    if (snap.analogOwned == 0) {
        const float gain = snap.volumeGainValid != 0 ? snap.volumeGain : snap.gainTarget;
        const int held = quantap_session_orch_hold_cause() != quantapMusicPostLockHoldNone ? 1 : 0;
        if (quantap_control_dac_fade_frames(control, gain, quantap_mix_hunt_fade_in_for_hold(held)) == 0) {
            return;
        }
    }
    quantap_session_orch_set_hold_cause(quantapMusicPostLockHoldNone);
    quantap_http_idle_rearm_after_abort(ctx);
}

uint64_t quantap_control_dac_volume_mode_switch(
    QuantapControl* control, const QuantapDACVolumeRequest* req, void* ctx) {
    if (control == nullptr || req == nullptr) {
        return 0;
    }
    if (quantap_control_dac_enter_silent(control, 0) == 0) {
        return 0;
    }
    QuantapSourceToSinkDACChrome chrome{};
    quantap_source_to_sink_copy_dac_chrome(&chrome);
    const int action = quantap_dac_volume_switch_restamp_action(
        req->mode == quantapDACVolumeHardware ? 1 : 0,
        quantap_dac_auhal_volume_mode_may_restamp_physical(chrome.live),
        chrome.exclusive,
        chrome.outputDevice,
        quantap_grid_session_may_program_pipe_ready_usb_now());
    if (action == 2) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDAC, "%s", "volumeWire hunt hold — no USB program");
    } else if (action == 1 && ctx != nullptr) {
        double hz = 0;
        int32_t ignored = 0;
        if (quantap_sourcesink_copy_hunt_lock(&ignored, &hz, nullptr) == 0) {
            QuantapSessionExecutionPlayBindings path{};
            if (quantap_play_path_copy(&path) != 0) {
                hz = path.lockedHz;
            }
        }
        if (!(hz >= quantap_pcm_min_rate())) {
            hz = chrome.clientHz;
        }
        if (hz >= quantap_pcm_min_rate()) {
            const int bits = chrome.auClientBits > 0 ? chrome.auClientBits : 24;
            quantap_egress_run(ctx, quantapEgressReasonVolumeWire, hz, bits, 2, 0);
        }
    }
    const uint64_t token = quantap_control_dac_handoff(control, req);
    if (token == 0) {
        return 0;
    }
    const float resumeGain =
        (req->mode == quantapDACVolumeSoftware &&
         (req->muted != 0 || quantap_volume_slider_is_silent(req->scalar, req->muted) != 0))
            ? 0.f
            : req->pcmGain;
    if (quantap_control_dac_resume(control, resumeGain) == 0) {
        return 0;
    }
    return token;
}

} // extern "C"

extern "C" {

int quantap_source_to_sink_dsp_deadline_packed_egress(
    int dspOn,
    int dspRunLive,
    int egressRingLive) {
    return dspOn != 0 && dspRunLive != 0 && egressRingLive != 0 ? 1 : 0;
}

int quantap_source_to_sink_au_want_integer_client(int usbAnalogOwned) {
    return quantap_dac_auhal_want_integer_client(usbAnalogOwned, 0);
}

int quantap_source_to_sink_deadline_client_container_bytes(
    int auClientContainer,
    int endpointContainer) {
    return auClientContainer > 0 ? auClientContainer : std::max(endpointContainer, 1);
}

int quantap_source_to_sink_deadline_client_bits(int auClientBits, int endpointBits) {
    return auClientBits > 0 ? auClientBits : std::max(endpointBits, 16);
}

int quantap_source_to_sink_deadline_grid_bits(int clientBits, int emitBits) {
    if (clientBits > 0) {
        return clientBits;
    }
    if (emitBits >= 16 && emitBits < 32) {
        return emitBits;
    }
    return std::max(emitBits, 16);
}

int quantap_source_to_sink_deadline_client_aligned_high(
    int auAlignedHigh,
    int containerBytes,
    int depthBits) {
    if (auAlignedHigh != 0) {
        return 1;
    }
    if (depthBits >= 24 && containerBytes == 4) {
        return 1;
    }
    return 0;
}

int quantap_source_to_sink_deadline_grid_aligned_high(int ringBytesPerFrame, int emitBits) {
    return quantap_dsp_egress_deadline_aligned_high(ringBytesPerFrame, emitBits);
}

int quantap_source_to_sink_listen_may_retarget_au(void) {
    return 0;
}

int quantap_source_to_sink_listen_may_prepare_transport(int listenEgressPolls) {
    return listenEgressPolls <= 0 ? 1 : 0;
}

int quantap_sourcesink_listen_may_reset_preroll(int alreadyAccepting, int ringBytes) {
    return (alreadyAccepting != 0 && ringBytes > 0) ? 0 : 1;
}

int quantap_sourcesink_hunt_may_configure_dsp(int startJob, int needsConfigure) {
    if (startJob != 0) {
        return 0;
    }
    return needsConfigure != 0 ? 1 : 0;
}

int quantap_sourcesink_park_dac_egress_lead_frames(int afterMixLTeardown) {
    if (afterMixLTeardown != 0) {
        return 0;
    }
    return quantap_play_path_dac_egress_lead_frames(0);
}

int quantap_sourcesink_music_play_kick_may_mix_park_at(
    int playing,
    double lockedHz,
    double parkHz,
    double confirmedTrackHz) {
    if (playing == 0) {
        return 1;
    }
    if (!(lockedHz >= quantap_pcm_min_rate()) || !(parkHz >= quantap_pcm_min_rate())) {
        return 1;
    }
    // Unconfirmed keeps lock (gapless notifies often lack seed); leave only on confirmed mismatch.
    if (confirmedTrackHz >= quantap_pcm_min_rate() &&
        quantap_hal_rate_matches(confirmedTrackHz, lockedHz) == 0) {
        return 1;
    }
    return quantap_hal_rate_matches(lockedHz, parkHz) != 0 ? 0 : 1;
}

int quantap_sourcesink_music_play_kick_may_mix_park(
    int playing,
    double lockedHz,
    double parkHz) {
    return quantap_sourcesink_music_play_kick_may_mix_park_at(playing, lockedHz, parkHz, parkHz);
}

int quantap_source_to_sink_may_configure_dsp_feeder(int playing, double lockedHz) {
    if (playing != 0) {
        return 1;
    }
    return lockedHz >= quantap_pcm_min_rate() ? 1 : 0;
}

int quantap_sourcesink_local_dac_waiting_for_device(
    int usesLocalDAC,
    uint32_t outputDevice,
    uint32_t mixDevice) {
    if (usesLocalDAC == 0) {
        return 0;
    }
    if (outputDevice == 0) {
        return 1;
    }
    return (mixDevice != 0 && outputDevice == mixDevice) ? 1 : 0;
}

int quantap_sourcesink_may_program_dac(double lockedHz) {
    return lockedHz >= quantap_pcm_min_rate() ? 1 : 0;
}

double quantap_sourcesink_locked_egress_hz(double lockedHz, int dspOn, int multiplier) {
    if (!(lockedHz >= quantap_pcm_min_rate())) {
        return 0;
    }
    if (dspOn != 0 && multiplier > 1) {
        return lockedHz * (double)multiplier;
    }
    return lockedHz;
}

int quantap_sourcesink_dsp_feed_keeps_au(int rebuildKeepsAU, int startJob, int unitRunning, int alreadyAtEgress) {
    if (rebuildKeepsAU != 0) {
        return 1;
    }
    return (startJob != 0 && unitRunning != 0 && alreadyAtEgress != 0) ? 1 : 0;
}

int quantap_sourcesink_dsp_feed_restart_kind(int hadRun, int keepsAU, int playing, int startJob) {
    if (keepsAU != 0) {
        return quantapDSPFeedKeepAU;
    }
    if (quantap_sourcesink_live_rate_handoff_defer(playing, 1, startJob) != 0) {
        return quantapDSPFeedLiveHandoff;
    }
    return hadRun != 0 ? quantapDSPFeedRestartAU : quantapDSPFeedFresh;
}

int quantap_sourcesink_dsp_feed_ingest_on(int playing, int startJob) {
    return playing != 0 && startJob != 0 ? 0 : 1;
}

int quantap_sourcesink_dsp_egress_ring_ceiling_bytes(
    int multiplier,
    int bytesPerFrame,
    int dspBlockFrames,
    double sourceRate) {
    const int listen = quantap_sourcesink_listen_min_egress_bytes(multiplier, bytesPerFrame);
    const int legacy = 65536;
    const int mult = multiplier > 1 ? multiplier : 1;
    const int bpf = bytesPerFrame > 0 ? bytesPerFrame : 8;
    const int block = dspBlockFrames > 0 ? dspBlockFrames : 0;
    int rateScale = 1;
    if (std::isfinite(sourceRate) && sourceRate > kPCMRate48000) {
        rateScale = std::min(16, std::max(1, (int)std::ceil(sourceRate / kPCMRate48000)));
    }
    const long long one = block > 0 ? (long long)quantap_dac_play_block_lead_frames(block, mult) * bpf : 0;
    const long long playableBlocks = (long long)quantapDACEgressPlayableBlocks * (long long)rateScale;
    const long long out = (long long)listen + playableBlocks * one + one;
    const long long capped = out > quantap::pcm::kInt32Max ? quantap::pcm::kInt32Max : out;
    return capped > legacy ? (int)capped : legacy;
}

int quantap_sourcesink_dsp_ingress_ceiling_bytes(
    int leadFrames,
    int blockFrames,
    int bytesPerFrame) {
    const int bpf = bytesPerFrame > 0 ? bytesPerFrame : 8;
    const long long floor =
        (long long)quantap_ring_consumer_floor_frames(leadFrames, blockFrames) * (long long)bpf;
    const long long legacy = 65536;
    const long long out = floor > legacy ? floor : legacy;
    return out > quantap::pcm::kInt32Max ? quantap::pcm::kInt32Max : (int)out;
}

} // extern "C"
