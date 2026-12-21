#include "SourceToSinkInternal.hpp"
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
#include "MixPlaybackDoor.h"
#include "PolicyTables.h"
#include "QuantapFieldTrace.h"
#include "QuantapRTLog.h"
#include "TapPath.h"
#include "PCMRingDoor.h"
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
#include "MixHALDoor.h"
#include "TrackRateNotify.h"
#include "SourceToSinkClockTest.h"
#include "MusicPostLockDoor.h"
#include "MusicAutomationDoor.h"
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

StagedTone gStagedTone;
StagedTone gStagedCompareTone;
QuantapToneEQ* gLiveTone = nullptr;
double gLiveToneHz = 0;
QuantapToneEQ* gCompareToneMirror = nullptr;
double gCompareToneMirrorHz = 0;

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
    std::lock_guard<std::mutex> lock(gDSPStageMu);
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
        std::lock_guard<std::mutex> lock(gDSPStageMu);
        if (gLiveTone == eq) {
            gLiveTone = nullptr;
            gLiveToneHz = 0;
        }
    }
    quantap_tone_eq_destroy(eq);
    eq = nullptr;
}

QuantapToneEQ* halCompareTone(double hz, bool bypass, bool useCustomCompareTone) {
    QuantapToneEQ* eq = quantap_tone_eq_create(hz, 0);
    if (bypass || eq == nullptr) {
        return eq;
    }
    std::lock_guard<std::mutex> lock(gDSPStageMu);
    if (useCustomCompareTone && gStagedCompareTone.staged &&
        quantap_hal_rate_matches(gStagedCompareTone.hz, hz) != 0) {
        const QuantapToneBlob blob = gStagedCompareTone.blob();
        quantap_tone_eq_load(eq, &blob);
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
        std::lock_guard<std::mutex> lock(gDSPStageMu);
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
    QuantapDACVolumeRequest req{};
    const int have = slot->control != nullptr ? quantap_control_dac_copy_last_volume(slot->control, &req) : 0;
    // USB volumeGain is bit-perfect 1; avoid full-level burst while chip is at 0 dB.
    const float gain = have != 0 ? quantap_volume_clamp_unit_gain(req.pcmGain) : halVolumeGain(slot);
    if (deadline != nullptr) {
        quantap_dac_deadline_snap_gain(deadline, gain);
    }
    const char* tag = why != nullptr && why[0] != '\0' ? why : "restore";
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic, "play gain value=%.3f why=%s", gain, tag);
    if (slot->control != nullptr) {
        quantap_control_dac_resume(slot->control, gain);
    }
}

void halApplyLiveRunCommands(Slot* slot) {
    auto* run = slot->hal.dspRun;
    if (run == nullptr) {
        return;
    }
    const double ceiling = liveCeilingDb(slot);
    quantap_dsp_run_set_ceiling(run, ceiling);
    quantap_dsp_run_set_solo(run, slot->dspLive.soloDelta != 0 ? 1 : 0);
    quantap_dsp_run_set_crossfeed(run, slot->dspLive.crossfeedCode);
    quantap_dsp_run_set_loudness(run, slot->dspLive.loudnessCode);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentDSP,
                            "play dsp-live limit=%.2f solo=%d xf=%d", ceiling, slot->dspLive.soloDelta != 0 ? 1 : 0, (int)slot->dspLive.crossfeedCode);
    halApplyAB(slot);
}

} // namespace sourcesink
} // namespace quantap

void quantap_source_to_sink_stage_tone(const QuantapToneBlob* blob, double designHz) {
    using namespace quantap::sourcesink;
    if (blob == nullptr) {
        return;
    }
    std::lock_guard<std::mutex> lock(gDSPStageMu);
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
    std::lock_guard<std::mutex> lock(gDSPStageMu);
    if (blob == nullptr) {
        gStagedCompareTone.staged = false;
        gStagedCompareTone.gen += 1;
        return;
    }
    assignStagedTone(gStagedCompareTone, blob, designHz);
}

double quantap_source_to_sink_tone_rate(int32_t* stale) {
    using namespace quantap::sourcesink;
    std::lock_guard<std::mutex> lock(gDSPStageMu);
    if (stale != nullptr) {
        *stale = gLiveTone != nullptr && stagedToneMatchesLive() == 0 ? 1 : 0;
    }
    return gLiveToneHz;
}

void quantap_source_to_sink_stage_dsp_kernel(
    const QuantapLivePipelineKernelSnap* kernel,
    QuantapSourceToSinkLiveRun live) { // cppcheck-suppress passedByValue
    using namespace quantap::sourcesink;
    std::lock_guard<std::mutex> lock(gDSPStageMu);
    if (kernel != nullptr) {
        gStagedDSPKernel = *kernel;
        gStagedDSPPending = 1;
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
    gStagedLiveRun = live;
}

void quantap_source_to_sink_set_loudness(uint64_t code) {
    using namespace quantap::sourcesink;
    const uint64_t clamped = quantap_loudness_code_clamp(code);
    {
        std::lock_guard<std::mutex> lock(gDSPStageMu);
        gStagedLiveRun.loudnessCode = clamped;
    }
    if (Slot* slot = live()) {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        slot->dspLive.loudnessCode = clamped;
        if (auto* run = slot->hal.dspRun) {
            quantap_dsp_run_set_loudness(run, clamped);
        }
    }
}

void quantap_source_to_sink_set_crossfeed(int32_t code) {
    using namespace quantap::sourcesink;
    const int32_t clamped = quantap_crossfeed_code_clamp(code);
    {
        std::lock_guard<std::mutex> lock(gDSPStageMu);
        gStagedLiveRun.crossfeedCode = clamped;
    }
    if (Slot* slot = live()) {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        slot->dspLive.crossfeedCode = clamped;
        if (auto* run = slot->hal.dspRun) {
            quantap_dsp_run_set_crossfeed(run, clamped);
        }
    }
}

void quantap_source_to_sink_set_limit_ceiling(double db) {
    using namespace quantap::sourcesink;
    const double clamped = db > -0.5 ? db : -1.0;
    {
        std::lock_guard<std::mutex> lock(gDSPStageMu);
        gStagedLiveRun.limitCeilingDb = clamped;
    }
    if (Slot* slot = live()) {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        slot->dspLive.limitCeilingDb = clamped;
        if (auto* run = slot->hal.dspRun) {
            quantap_dsp_run_set_ceiling(run, clamped);
        }
    }
}

int32_t quantap_source_to_sink_busy(const QuantapControl* control) {
    const quantap::sourcesink::Slot* slot = quantap::sourcesink::find(control);
    return slot != nullptr && slot->busy.load(std::memory_order_acquire) != 0 ? 1 : 0;
}

int32_t quantap_source_to_sink_bind_dac_control(QuantapControl* control) {
    quantap::sourcesink::Slot* slot = control != nullptr ? quantap::sourcesink::find(control)
                                                         : quantap::sourcesink::live();
    if (slot == nullptr || slot->control == nullptr || slot->hal.deadline == nullptr ||
        slot->hal.output == 0 || slot->hal.unit == nullptr) {
        return 0;
    }
    quantap_control_dac_bind(slot->control, slot->hal.deadline, slot->hal.output);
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
    Slot* slot = live();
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
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        path = slot->hal.path;
        if (path == nullptr) {
            return 0;
        }
        quantap_tap_path_retain(path);
        slot->spectrumArmedWord = armed;
        if (slot->spectrumArmedPath != path) {
            quantap_tap_path_set_spectrum(path, nullptr, nullptr, armed);
            slot->spectrumArmedPath = path;
            slot->spectrumLogged = 0;
        }
    }
    const int frames = quantap_tap_path_read_spectrum(path, dst, maxFrames, rate);
    if (frames > 0) {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        if (slot->hal.path == path && slot->spectrumLogged == 0) {
            slot->spectrumLogged = 1;
            quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP,
                                    "play spectrum first frames=%d rate=%.0f", frames, rate != nullptr ? *rate : 0.0);
        }
    }
    quantap_tap_path_release(path);
    return frames;
}
