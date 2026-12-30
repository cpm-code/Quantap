#include "SourceToSinkInternal.hpp"
#include "DSPBlockXInternal.h"
#include "DSPCrossfeed.h"
#include "DSPLoudness.h"
#include "SourceToSinkAB.hpp"
#include "SourceToSinkSettingsLog.hpp"
#include "SourceToSink.h"
#include "SourceToSinkLiveDSP.h"
#include "DACControl.h"
#include "DACDeadline.h"
#include "AudioDeadlinePolicy.h"
#include "Control.h"
#include "DSPBlock.h"
#include "MixPlaybackBridge.h"
#include "PolicyTables.h"
#include "QuantapFieldTrace.h"
#include "QuantapRTLog.h"
#include "TapPath.h"
#include "PCMRingBridge.h"
#include <cmath>
#include <mutex>
#include <string>
#include <time.h>
#include <vector>
#include "AudioHALProperty.hpp"
#include "ControlLoop.hpp"
#include "DACControl.hpp"
#include "GridHuntListen.h"
#include "MixClockControl.h"
#include "MixHALBridge.h"
#include "TrackRateNotify.h"
#include "SourceToSinkClockTest.h"
#include "MusicPostLockBridge.h"
#include "MusicAutomationBridge.h"
#include <CoreAudio/CoreAudio.h>
#include <cstring>

namespace quantap {
namespace sourcesink {
namespace {

struct StagedTone {
    std::vector<double> sos;
    std::vector<double> ir;
    std::vector<double> irR;
    std::string kind = "bypass";
    double trimGain = 1;
    int bypass = 1;
    double hz = 0;
    uint64_t gen = 0;
    bool staged = false;

    QuantapToneBlob blob() const {
        QuantapToneBlob b{};
        b.sos = sos.empty() ? nullptr : sos.data();
        b.nSections = static_cast<int>(sos.size() / 5);
        b.ir = ir.empty() ? nullptr : ir.data();
        b.nTaps = static_cast<int>(ir.size());
        b.trimGain = trimGain;
        b.bypass = bypass;
        b.kind = kind.c_str();
        b.irR = irR.empty() ? nullptr : irR.data();
        return b;
    }
};

std::mutex gToneStageMu;
StagedTone gStagedTone;
StagedTone gStagedCompareTone;
QuantapToneEQ* gLiveTone = nullptr;
double gLiveToneHz = 0;
QuantapToneEQ* gCompareToneMirror = nullptr;
double gCompareToneMirrorHz = 0;
StagedDSPState gPreClaimDSP;

void assignStagedTone(StagedTone& t, const QuantapToneBlob* blob, double designHz) {
    const auto assignOrClear = [](std::vector<double>& dst, const double* src, int count) {
        if (src != nullptr && count > 0) {
            dst.assign(src, src + count);
        } else {
            dst.clear();
        }
    };
    assignOrClear(t.sos, blob->sos, blob->nSections * 5);
    assignOrClear(t.ir, blob->ir, blob->nTaps);
    assignOrClear(t.irR, blob->irR, blob->nTaps);
    t.kind = blob->kind != nullptr ? blob->kind : "bypass";
    t.trimGain = blob->trimGain;
    t.bypass = blob->bypass;
    t.hz = designHz;
    t.gen += 1;
    t.staged = true;
}

int stagedToneMatchesLive() {
    return gLiveTone != nullptr && gStagedTone.staged &&
                   quantap_hal_rate_matches(gStagedTone.hz, gLiveToneHz) != 0
               ? 1
               : 0;
}

void logToneApply(int match, int live) {
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP,
                            "dsp-peq-apply on=%d kind=%s sections=%d hz=%.0f match=%d gen=%llu live=%d",
                            gStagedTone.bypass == 0 ? 1 : 0,
                            gStagedTone.kind.c_str(),
                            static_cast<int>(gStagedTone.sos.size() / 5),
                            gStagedTone.hz,
                            match,
                            static_cast<unsigned long long>(gStagedTone.gen),
                            live);
}

} // namespace

int halAttachTone(QuantapToneEQ* eq, double hz) {
    std::lock_guard<std::mutex> lock(gToneStageMu);
    gLiveTone = eq;
    gLiveToneHz = eq != nullptr ? hz : 0;
    const int match = stagedToneMatchesLive();
    if (match != 0) {
        const QuantapToneBlob blob = gStagedTone.blob();
        quantap_tone_eq_load(eq, &blob);
    }
    logToneApply(match, 0);
    return match;
}

void halDetachTone(QuantapToneEQ*& eq) {
    if (eq == nullptr) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(gToneStageMu);
        if (gLiveTone == eq) {
            gLiveTone = nullptr;
            gLiveToneHz = 0;
        }
    }
    quantap_tone_eq_destroy(eq);
    eq = nullptr;
}

QuantapToneEQ* halCompareTone(double hz, bool bypass, bool useCustomCompareTone) {
    QuantapToneEQ* eq = quantap_tone_eq_create(hz, 1);
    if (bypass || eq == nullptr) {
        return eq;
    }
    std::lock_guard<std::mutex> lock(gToneStageMu);
    if (useCustomCompareTone) {
        if (gStagedCompareTone.staged && quantap_hal_rate_matches(gStagedCompareTone.hz, hz) != 0) {
            const QuantapToneBlob blob = gStagedCompareTone.blob();
            quantap_tone_eq_load(eq, &blob);
        }
    } else if (gStagedTone.staged && quantap_hal_rate_matches(gStagedTone.hz, hz) != 0) {
        const QuantapToneBlob blob = gStagedTone.blob();
        quantap_tone_eq_load(eq, &blob);
    }
    if (!useCustomCompareTone) {
        gCompareToneMirror = eq;
        gCompareToneMirrorHz = hz;
    } else if (gCompareToneMirror == eq) {
        gCompareToneMirror = nullptr;
        gCompareToneMirrorHz = 0;
    }
    return eq;
}

void halDetachCompareTone(QuantapToneEQ*& eq) {
    if (eq == nullptr) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(gToneStageMu);
        if (gCompareToneMirror == eq) {
            gCompareToneMirror = nullptr;
            gCompareToneMirrorHz = 0;
        }
    }
    quantap_tone_eq_destroy(eq);
    eq = nullptr;
}

float halVolumeGain(const Slot* slot) {
    if (slot->control == nullptr) {
        return 1.f;
    }
    QuantapDACControlSnapshot snap{};
    quantap_control_dac_snapshot(slot->control, &snap);
    return snap.volumeGainValid != 0 ? snap.volumeGain : 1.f;
}

bool halResolveRestorePlaybackGain(Slot* slot, float* outGain, bool* outMuted) {
    if (outMuted != nullptr) *outMuted = false;
    if (outGain != nullptr) *outGain = 0.0f;
    if (slot == nullptr) {
        return false;
    }
    uint64_t loudnessCode = 0;
    {
        std::lock_guard<std::mutex> lock(slot->stagedDSP.mu);
        loudnessCode = slot->dspLive.loudnessCode;
    }
    const uint64_t softVolCode = (loudnessCode >> 32) & 0xFFFFULL;
    QuantapDACVolumeRequest req{};
    const int have = slot->control != nullptr ? quantap_control_dac_copy_last_volume(slot->control, &req) : 0;
    const bool dspSoftVolPath = slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr &&
                                have != 0 && req.mode == quantapDACVolumeSoftware;
    const bool muted = (have != 0 && req.muted != 0) || (dspSoftVolPath && softVolCode == 1);
    // Avoid a transient -2x dB dip when DSP owns 64-bit software volume before MainActor raises DAC gain.
    const bool dspOwnsSoftVol = dspSoftVolPath && softVolCode >= 2;
    // USB volumeGain is bit-perfect 1; avoid full-level burst while chip is at 0 dB.
    const float gain = muted ? 0.0f
                             : (dspOwnsSoftVol
                                    ? 1.0f
                                    : (have != 0 ? quantap_volume_clamp_unit_gain(req.pcmGain) : halVolumeGain(slot)));
    if (outMuted != nullptr) *outMuted = muted;
    if (outGain != nullptr) *outGain = gain;
    return true;
}

void halRestorePlaybackGain(Slot* slot, const char* why) {
    if (slot == nullptr) {
        return;
    }
    if (halMayAcceptEgress(slot) == 0) {
        if (slot->hal.deadline != nullptr) {
            quantap_dac_deadline_set_egress_accepting(
                slot->hal.deadline, 0);
        }
        return;
    }
    auto* deadline = slot->hal.deadline;
    if (slot->hal.dopPassthrough != 0) {
        const float dopGain = halDoPShouldMute(slot) ? 0.0f : 1.0f;
        if (deadline != nullptr) {
            quantap_dac_deadline_snap_gain(deadline, dopGain);
        }
        if (slot->control != nullptr) {
            quantap_control_dac_resume(slot->control, dopGain);
        }
        return;
    }
    float gain = 0.0f;
    bool muted = false;
    (void)halResolveRestorePlaybackGain(slot, &gain, &muted);
    if (muted || !(gain > 0.0f)) {
        if (deadline != nullptr) {
            quantap_dac_deadline_snap_gain(deadline, 0.0f);
        }
        if (slot->control != nullptr) {
            quantap_control_dac_snap_gain(slot->control, 0.0f);
        }
        return;
    }
    if (deadline != nullptr) {
        quantap_dac_deadline_snap_gain(deadline, gain);
    }
    const char* tag = why != nullptr && why[0] != '\0' ? why : "restore";
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play gain value=%.3f why=%s", gain, tag);
    if (slot->control != nullptr) {
        quantap_control_dac_resume(slot->control, gain);
    }
}

void resetPreClaimDSPStaging() {
    std::lock_guard<std::mutex> lock(gPreClaimDSP.mu);
    gPreClaimDSP.kernel = {};
    gPreClaimDSP.liveRun = defaultLiveRun();
    gPreClaimDSP.pending = 0;
}

void movePreClaimDSPIntoSlot(Slot* slot) {
    QuantapLivePipelineKernelSnap kernel{};
    QuantapSourceToSinkLiveRun live = defaultLiveRun();
    int32_t pending = 0;
    {
        std::lock_guard<std::mutex> lock(gPreClaimDSP.mu);
        kernel = gPreClaimDSP.kernel;
        live = gPreClaimDSP.liveRun;
        pending = gPreClaimDSP.pending;
        gPreClaimDSP.kernel = {};
        gPreClaimDSP.liveRun = defaultLiveRun();
        gPreClaimDSP.pending = 0;
    }
    std::lock_guard<std::mutex> lock(slot->stagedDSP.mu);
    slot->stagedDSP.kernel = kernel;
    slot->stagedDSP.liveRun = live;
    slot->stagedDSP.pending = pending;
}

void stageDSPState(Slot* slot, const QuantapLivePipelineKernelSnap* kernel, const QuantapSourceToSinkLiveRun& live) {
    StagedDSPState& target = slot != nullptr ? slot->stagedDSP : gPreClaimDSP;
    std::lock_guard<std::mutex> lock(target.mu);
    if (kernel != nullptr) {
        target.kernel = *kernel;
        target.pending = 1;
    }
    target.liveRun = live;
}

void stageDSPLoudness(Slot* slot, uint64_t code) {
    StagedDSPState& target = slot != nullptr ? slot->stagedDSP : gPreClaimDSP;
    std::lock_guard<std::mutex> lock(target.mu);
    target.liveRun.loudnessCode = code;
    if (slot != nullptr) slot->dspLive.loudnessCode = code;
}

void stageDSPCrossfeed(Slot* slot, int32_t code) {
    StagedDSPState& target = slot != nullptr ? slot->stagedDSP : gPreClaimDSP;
    std::lock_guard<std::mutex> lock(target.mu);
    target.liveRun.crossfeedCode = code;
    if (slot != nullptr) slot->dspLive.crossfeedCode = code;
}

void stageDSPLimitCeiling(Slot* slot, double db) {
    StagedDSPState& target = slot != nullptr ? slot->stagedDSP : gPreClaimDSP;
    std::lock_guard<std::mutex> lock(target.mu);
    target.liveRun.limitCeilingDb = db;
    if (slot != nullptr) slot->dspLive.limitCeilingDb = db;
}

void applyStagedDSPSettings(Slot* slot) {
    if (slot == nullptr) return;
    std::lock_guard<std::mutex> lock(slot->stagedDSP.mu);
    if (slot->stagedDSP.pending != 0) {
        slot->dspKernel = slot->stagedDSP.kernel;
        slot->dspKernelStaged = 1;
        slot->stagedDSP.pending = 0;
    }
    slot->dspLive = slot->stagedDSP.liveRun;
}

void halApplyLiveRunCommands(Slot* slot) {
    auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun);
    if (!run) {
        return;
    }
    QuantapSourceToSinkLiveRun liveCopy{};
    {
        std::lock_guard<std::mutex> lock(slot->stagedDSP.mu);
        liveCopy = slot->dspLive;
    }
    const double ceiling = liveCopy.limitCeilingDb > -0.5 ? liveCopy.limitCeilingDb : -1.0;
    quantap_dsp_run_set_ceiling(run.get(), ceiling);
    quantap_dsp_run_set_solo(run.get(), liveCopy.soloDelta != 0 ? 1 : 0);
    quantap_dsp_run_set_crossfeed(run.get(), liveCopy.crossfeedCode);
    quantap_dsp_run_set_loudness(run.get(), liveCopy.loudnessCode);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP,
                            "play dsp-live limit=%.2f solo=%d xf=%d", ceiling, liveCopy.soloDelta != 0 ? 1 : 0, (int)liveCopy.crossfeedCode);
    halApplyAB(slot);
}

} // namespace sourcesink
} // namespace quantap

void quantap_source_to_sink_stage_tone(const QuantapToneBlob* blob, double designHz) {
    using namespace quantap::sourcesink;
    if (blob == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(gToneStageMu);
    StagedTone& t = gStagedTone;
    assignStagedTone(t, blob, designHz);
    const int match = stagedToneMatchesLive();
    if (match != 0) {
        const QuantapToneBlob live = t.blob();
        quantap_tone_eq_push(gLiveTone, &live, 0);
    }
    if (gCompareToneMirror != nullptr && quantap_hal_rate_matches(t.hz, gCompareToneMirrorHz) != 0) {
        const QuantapToneBlob live = t.blob();
        quantap_tone_eq_push(gCompareToneMirror, &live, 0);
    }
    logToneApply(match, gLiveTone != nullptr ? 1 : 0);
}

void quantap_source_to_sink_stage_compare_tone(const QuantapToneBlob* blob, double designHz) {
    using namespace quantap::sourcesink;
    std::lock_guard<std::mutex> lock(gToneStageMu);
    if (blob == nullptr) {
        gStagedCompareTone.staged = false;
        gStagedCompareTone.gen += 1;
        return;
    }
    assignStagedTone(gStagedCompareTone, blob, designHz);
}

double quantap_source_to_sink_tone_rate(int32_t* stale) {
    using namespace quantap::sourcesink;
    std::lock_guard<std::mutex> lock(gToneStageMu);
    if (stale != nullptr) {
        const bool mainStale = gLiveTone != nullptr && stagedToneMatchesLive() == 0;
        const bool cmpStale =
            gLiveTone != nullptr && gStagedCompareTone.staged &&
            quantap_hal_rate_matches(gStagedCompareTone.hz, gLiveToneHz) == 0;
        *stale = (mainStale || cmpStale) ? 1 : 0;
    }
    return gLiveToneHz;
}

void quantap_source_to_sink_stage_dsp_kernel(
    const QuantapLivePipelineKernelSnap* kernel,
    QuantapSourceToSinkLiveRun live) { // cppcheck-suppress passedByValue
    using namespace quantap::sourcesink;
    (void)withLiveSlotForDSPStaging([kernel, &live](Slot* slot) { stageDSPState(slot, kernel, live); });
    if (kernel != nullptr) {
        logSourceToSinkSettings(
            "stage",
            nullptr,
            0,
            kernel->multiplier,
            0,
            0,
            0,
            0,
            1,
            -1,
            -1,
            kernel,
            live.limitCeilingDb);
    } else {
        logSourceToSinkSettings("stage-off", nullptr, 0, 0, 0, 0, 0, 0, 0, -1, -1, nullptr, live.limitCeilingDb);
    }
}

void quantap_source_to_sink_set_loudness(uint64_t code) {
    using namespace quantap::sourcesink;
    const uint64_t clamped = quantap_loudness_code_clamp(code & 0x7FFFFULL) | (code & 0xFFFF1FF00000ULL);
    Slot* slot = withLiveSlotForDSPStaging([clamped](Slot* s) { stageDSPLoudness(s, clamped); });
    if (auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun)) {
        quantap_dsp_run_set_loudness(run.get(), clamped);
    }
}

void quantap_source_to_sink_set_crossfeed(int32_t code) {
    using namespace quantap::sourcesink;
    const int32_t clamped = quantap_crossfeed_code_clamp(code);
    Slot* slot = withLiveSlotForDSPStaging([clamped](Slot* s) { stageDSPCrossfeed(s, clamped); });
    if (auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun)) {
        quantap_dsp_run_set_crossfeed(run.get(), clamped);
    }
}

void quantap_source_to_sink_set_limit_ceiling(double db) {
    using namespace quantap::sourcesink;
    const double clamped = db > -0.5 ? db : -1.0;
    Slot* slot = withLiveSlotForDSPStaging([clamped](Slot* s) { stageDSPLimitCeiling(s, clamped); });
    if (auto run = retainHALPointer<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot, &HAL::dspRun)) {
        quantap_dsp_run_set_ceiling(run.get(), clamped);
    }
}

int32_t quantap_source_to_sink_busy(const QuantapControl* control) {
    const quantap::sourcesink::Slot* slot = quantap::sourcesink::find(control);
    return slot != nullptr && slot->busy.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

int32_t quantap_source_to_sink_bind_dac_control(QuantapControl* control) {
    quantap::sourcesink::Slot* slot = control != nullptr ? quantap::sourcesink::find(control)
                                                         : quantap::sourcesink::live();
    if (slot == nullptr || slot->control == nullptr) {
        return 0;
    }
    using namespace quantap::sourcesink;
    RetainedRef<QuantapDACDeadline, quantap_dac_deadline_release> deadline;
    uint32_t output = 0;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        if (slot->hal.output == 0 || slot->hal.unit == nullptr) {
            return 0;
        }
        deadline = retainFrom<QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(
            slot->hal.deadline);
        output = slot->hal.output;
    }
    if (!deadline) {
        return 0;
    }
    quantap_control_dac_bind(slot->control, deadline.get(), output);
    return 1;
}

static QuantapDACDeadline* copySlotDeadline(quantap::sourcesink::Slot* slot) {
    using namespace quantap::sourcesink;
    if (slot == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(gTapPathMu);
    if (slot->hal.deadline == nullptr || slot->hal.unit == nullptr) {
        return nullptr;
    }
    auto* deadline = slot->hal.deadline;
    quantap_dac_deadline_retain(deadline);
    return deadline;
}

QuantapDACDeadline* quantap_source_to_sink_copy_deadline_for(const struct QuantapControl* control) {
    return copySlotDeadline(control != nullptr ? quantap::sourcesink::find(control) : nullptr);
}

int32_t quantap_source_to_sink_may_accept_egress(void) {
    using namespace quantap::sourcesink;
    Slot* slot = quantap::sourcesink::live();
    return slot == nullptr ? 1 : slotMayOpenEgress(slot);
}

QuantapDACDeadline* quantap_source_to_sink_copy_deadline(void) {
    return copySlotDeadline(quantap::sourcesink::live());
}

void quantap_source_to_sink_set_dsp_chrome_wanted(int wanted) {
    using namespace quantap::sourcesink;
    Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) return;
    std::lock_guard<std::mutex> lock(gTapPathMu);
    quantap_dsp_run_set_chrome_wanted(slot->hal.dspRun, wanted);
}

int32_t quantap_source_to_sink_read_spectrum(uint32_t* armed, float* dst, int32_t maxFrames, double* rate) {
    using namespace quantap::sourcesink;
    if (rate != nullptr) {
        *rate = 0;
    }
    Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 0;
    }
    QuantapTapPath* path = nullptr;
    uint64_t pathID = 0;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        path = slot->hal.path;
        pathID = slot->hal.pathID;
        if (path == nullptr) {
            return 0;
        }
        quantap_tap_path_retain(path);
        if (slot->spectrumArmedPathID != pathID || slot->spectrumArmedWord != armed) {
            quantap_tap_path_set_spectrum(path, nullptr, nullptr, armed);
            slot->spectrumArmedPathID = pathID;
            slot->spectrumArmedWord = armed;
            slot->spectrumLogged = 0;
        }
    }
    const int frames = quantap_tap_path_read_spectrum(path, dst, maxFrames, rate);
    if (frames > 0) {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        if (slot->hal.pathID == pathID && slot->spectrumLogged == 0) {
            slot->spectrumLogged = 1;
            quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP,
                                    "play spectrum first frames=%d rate=%.0f", frames, rate != nullptr ? *rate : 0.0);
        }
    }
    quantap_tap_path_release(path);
    return frames;
}
