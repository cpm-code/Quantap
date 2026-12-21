#include "SourceToSinkChrome.hpp"
#include "SourceToSinkInternal.hpp"
#include "AudioTimingAcc.hpp"
#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPBlockX.h"
#include "GridHuntListen.h"
#include "AudioDeadlinePolicy.h"
#include "PCMFanoutRT.h"
#include "PCMRingDoor.h"
#include "QuantapRTLog.h"
#include "SessionOrchestrationState.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include <stdint.h>
#include <time.h>
#include "SourceToSinkHTTPFeed.hpp"
#include "SourceToSink.h"
#include "HTTPWireDoor.h"
#include "MixPlaybackDoor.h"
#include "LockFreePCMRingBuffer.hpp"
#include "QuiescedGlobal.hpp"
#include "SessionExecutionPlayPath.h"
#include "UnfairLock.hpp"
#include <atomic>
#include <mutex>

namespace quantap {
namespace sourcesink {

QuantapSilenceVerdict fillSilence(
    Slot* slot,
    uint64_t nowNs,
    const QuantapTapPathIOHealth* preReadIO) {
    if (slot == nullptr) {
        return QuantapSilenceVerdict{};
    }
    QuantapSilenceFacts f{};
    f.playing = slot->playing;
    f.musicRunningOutput = slot->facts.musicRunningOutput;
    f.ioArmed = slot->hal.ioArmed;
    f.liveRateHandoff = slot->liveRateHandoff;
    f.holdCause = quantap_session_orch_hold_cause();
    f.gridPhase = slot->facts.gridPhase;
    f.parkHz = slot->parkHz;
    f.dspOn = slot->settings.dspOn != 0 ? 1 : 0;
    f.egressHz = halEgressRate(slot);
    f.tapHz = slot->parkHz;
    f.volumeGain = halVolumeGain(slot);
    auto* path = slot->hal.path;
    QuantapTapPathIOHealth localIO{};
    const QuantapTapPathIOHealth* ioPtr = preReadIO;
    if (ioPtr == nullptr && quantap_tap_path_copy_io_health(path, &localIO) != 0) {
        ioPtr = &localIO;
    }
    if (ioPtr != nullptr) {
        f.pathID = reinterpret_cast<uintptr_t>(path);
        f.tapCallbacks = ioPtr->callbacks;
        f.writeSkip = ioPtr->writeSkip;
        f.processHop = ioPtr->processHop;
        f.zeroRunFrames = ioPtr->zeroRunFrames;
    }
    RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run;
    RetainedRef<QuantapDACDeadline, quantap_dac_deadline_release> deadline;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        const auto* handoff = slot->hal.handoff;
        f.handoffID = reinterpret_cast<uintptr_t>(handoff);
        f.tapDrops = quantap_tap_handoff_dropped(handoff);
        run = retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(slot->hal.dspRun);
        if (slot->hal.ingressRing != nullptr) {
            f.ingressBytes = quantap_pcm_ring_storage_available(slot->hal.ingressRing);
        }
        deadline = retainFrom<QuantapDACDeadline, quantap_dac_deadline_retain, quantap_dac_deadline_release>(
            slot->hal.deadline);
    }
    if (run) {
        QuantapDSPRunPipelineDiag diag{};
        quantap_dsp_run_pipeline_diag(run.get(), &diag);
        f.dspID = reinterpret_cast<uintptr_t>(run.get());
        f.dspTapFrames = diag.tapFrames;
        f.dspEgressBytes = diag.egressBytes;
    }
    if (deadline) {
        QuantapDACStatus st{};
        f.haveDAC = quantap_dac_deadline_status(deadline.get(), &st);
        f.dacReason = st.reason;
        f.egressAccepting = st.egressAccepting;
        f.underrunStreak = st.underrunStreak;
        quantap_dac_deadline_gain_snapshot(deadline.get(), &f.gain, &f.fadeTo, nullptr, nullptr, nullptr);
    }
    const int32_t before = slot->silence.kind;
    const QuantapSilenceVerdict v = quantap_silence_decide(&f, &slot->silence, nowNs);
    if (v.kind != before) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentMusic,
                                QUANTAP_SOURCESINK_PLAY_SILENCE_FMT,
                                quantap_silence_kind_label(v.kind),
                                quantap_silence_sub_label(v.sub),
                                (int)f.writeSkip,
                                (int)f.processHop,
                                (int)f.liveRateHandoff,
                                (int)f.holdCause,
                                (int)f.gridPhase,
                                (int)f.egressAccepting,
                                (int)f.dacReason,
                                f.gain);
    }
    return v;
}

void fillSourceDisplay(Slot* slot, QuantapSourceToSinkSourceChrome* out) {
    if (slot == nullptr || out == nullptr) {
        return;
    }
    constexpr uint64_t kCallbackStallNs = 750'000'000ULL;
    const uint64_t nowNs = quantap_now_ns();
    RetainedRef<QuantapTapPath, quantap_tap_path_release> path;
    bool haveHunt = false;
    QuantapGridHuntDecision decision{};
    int32_t cadenceReady = 0;
    uint64_t tapDrops = 0;
    {
        std::lock_guard<std::mutex> lock(gTapPathMu);
        path = retainFrom<QuantapTapPath, quantap_tap_path_retain, quantap_tap_path_release>(slot->hal.path);
        tapDrops = quantap_tap_handoff_dropped(slot->hal.handoff);
        if (auto* hunt = slot->hal.hunt) {
            haveHunt = true;
            decision = quantap_grid_hunt_last_decision(hunt);
            cadenceReady = quantap_grid_hunt_cadence_ready(hunt);
        }
    }
    QuantapTapPathIOHealth io{};
    const bool haveIO = quantap_tap_path_copy_io_health(path.get(), &io) != 0;
    const QuantapSilenceVerdict sv = fillSilence(slot, nowNs, haveIO ? &io : nullptr);
    out->silence = quantap_silence_pack(sv);
    if (haveHunt) {
        out->silent = decision.silent != 0 ? 1 : 0;
        out->musicIO = decision.musicIO != 0 ? 1 : 0;
        out->modified24 = decision.modified24 != 0 ? 1 : 0;
        out->huntWhy = decision.why;
        out->cadenceReady = cadenceReady;
    }
    if (haveIO) {
        out->ioCycleUsage = io.usage;
        out->ioCyclePeak = io.peak;
        out->ioBufferFrames = io.bufferFrames;
        out->ioCallbacks = io.callbacks;
        out->ingestOn = io.ingestOn;
        out->probeUs = io.totalUs;
        out->gridUs = io.gridUs;
        out->huntUs = io.huntUs;
        out->packUs = io.packUs;
        out->convertUs = io.convertUs;
        out->stereoPackUs = io.stereoPackUs;
        out->writeUs = io.writeUs;
    }
    out->tapDrops = tapDrops;
    const uint64_t word = __atomic_load_n(&slot->hal.cadenceWord, __ATOMIC_ACQUIRE);
    double measured = 0.0;
    int32_t wordLost = 0;
    decodeCadenceWord(word, &measured, &wordLost);
    const double expected = slot->parkHz >= quantap_pcm_min_rate() ? slot->parkHz : out->rate;
    out->cadenceExpectedHz = expected;
    if (!haveIO || slot->hal.tap == 0 || slot->hal.ioArmed == 0 || io.callbacks == 0) {
        slot->chromePathID = haveIO ? reinterpret_cast<uintptr_t>(path.get()) : 0;
        slot->chromeLastCallbacks = haveIO ? io.callbacks : 0;
        slot->chromeLastCallbackNs = 0;
        out->cadenceLost = wordLost;
        out->cadenceMeasuredHz = 0;
        out->noData = 1;
        out->zeroData = 0;
        return;
    }
    const uintptr_t pathID = reinterpret_cast<uintptr_t>(path.get());
    if (pathID != slot->chromePathID || io.callbacks < slot->chromeLastCallbacks) {
        slot->chromePathID = pathID;
        slot->chromeLastCallbacks = io.callbacks;
        slot->chromeLastCallbackNs = nowNs;
    } else if (io.callbacks > slot->chromeLastCallbacks) {
        slot->chromeLastCallbacks = io.callbacks;
        slot->chromeLastCallbackNs = nowNs;
    }
    const bool stalled = slot->chromeLastCallbackNs > 0 && nowNs > slot->chromeLastCallbackNs &&
                         (nowNs - slot->chromeLastCallbackNs) > kCallbackStallNs;
    const int32_t effLost = (wordLost != 0 || stalled) ? 1 : 0;
    out->cadenceLost = effLost;
    out->cadenceMeasuredHz = effLost != 0 ? 0.0 : measured;
    out->noData = (effLost != 0 || sv.kind == quantapSilenceKindNoInput) ? 1 : 0;
    const uint32_t minZero = io.bufferFrames > 0 ? static_cast<uint32_t>(io.bufferFrames) : 1u;
    out->zeroData = (out->noData == 0 && (out->silent != 0 || io.zeroRunFrames >= minZero)) ? 1 : 0;
}

} // namespace sourcesink
} // namespace quantap

extern "C" int32_t quantap_source_to_sink_copy_dsp_chrome(QuantapSourceToSinkDSPChrome* out) {
    if (out == nullptr) {
        return 0;
    }
    if (quantap::sourcesink::copyTestDSPChrome(out)) {
        return 1;
    }
    *out = {};
    quantap::sourcesink::Slot* slot = sourceToSinkSlotForMixSet();
    if (slot == nullptr) {
        return 0;
    }
    out->dspOn = slot->settings.dspOn != 0 ? 1 : 0;
    out->multiplier = quantap::sourcesink::appliedMultiplier(slot);
    quantap::sourcesink::RetainedRef<QuantapDSPRun, quantap_dsp_run_release> run;
    int32_t peakIndex = 0;
    int32_t limiterTapFrames = 0;
    bool haveInRing = false;
    size_t inAvail = 0;
    size_t inCapBytes = 0;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        auto* rawRun = slot->hal.dspRun;
        if (rawRun == nullptr) {
            if (quantap::sourcesink::Slot* live = quantap::sourcesink::live()) {
                if (live != slot) rawRun = live->hal.dspRun;
            }
        }
        run = quantap::sourcesink::retainFrom<QuantapDSPRun, quantap_dsp_run_retain, quantap_dsp_run_release>(rawRun);
        if (run) {
            const auto* liveGraph = slot->hal.dspGraph;
            peakIndex = quantap_dsp_live_graph_peak_index(liveGraph);
            limiterTapFrames = quantap_dsp_live_graph_look_ahead_tap_frames(liveGraph);
            if (const auto* inRing = slot->hal.ingressRing) {
                haveInRing = true;
                inAvail = quantap_pcm_ring_storage_available(inRing);
                const int ceilBytes = quantap_pcm_ring_storage_producer_ceiling(inRing);
                inCapBytes =
                    ceilBytes > 0 ? static_cast<size_t>(ceilBytes) : quantap_pcm_ring_storage_capacity(inRing);
            }
        }
    }
    out->dspLive = run ? 1 : 0;
    if (!run) {
        return 1;
    }
    out->running = 1;
    QuantapDSPChrome display{};
    quantap_dsp_run_copy_display(run.get(), &display);
    out->tapFrames = display.tapFrames;
    out->compareFrames = display.compareFrames;
    out->tonePeak = display.tonePeak;
    out->deltaPeak = display.deltaPeak;
    out->limitGain = display.limitGain;
    out->laneHold = display.laneHold != 0 ? 1 : 0;
    out->laneCompare = display.laneCompare != 0 ? 1 : 0;
    out->compareReady = display.compareReady != 0 ? 1 : 0;
    out->tapRate = display.tapRate;
    out->pipeRate = display.pipeRate;
    out->blockFrames = display.outFrames;
    out->widenNs = display.widenNs;
    out->peqNs = display.peqNs;
    out->xfeedNs = display.xfeedNs;
    out->renderNs = display.renderNs;
    out->limitNs = display.limitNs;
    out->packNs = display.packNs;
    out->totalNs = display.totalNs;
    QuantapDSPRunPipelineDiag diag{};
    quantap_dsp_run_pipeline_diag(run.get(), &diag);
    out->blocks = diag.blocks;
    out->ingressStarve = diag.ingressStarve;
    out->egressMiss = diag.egressMiss;
    out->resetDiscard = diag.resetDiscard;
    out->ingestOn = diag.ingestOn != 0 ? 1 : 0;
    out->peakIndex = peakIndex;
    out->limiterTapFrames = limiterTapFrames;
    QuantapTimingPublished pub{};
    if (quantap_timing_try_read_bound(kTThDSP, &pub) && pub.live != 0) {
        out->overBudgetBlocks = pub.overBudget;
    }
    if (haveInRing && out->tapRate > 0) {
        const double bytesPerSecond = out->tapRate * 8.0;
        out->inputSeconds = static_cast<double>(inAvail) / bytesPerSecond;
        out->inputCapSeconds = static_cast<double>(inCapBytes) / bytesPerSecond;
    }
    static std::atomic<uint64_t> s_lastTap{0};
    static std::atomic<uint64_t> s_lastLogNs{0};
    const uint64_t lastTap = s_lastTap.load(std::memory_order_relaxed);
    if (out->tapFrames > 0 && (lastTap == 0 || out->tapFrames >= lastTap + 220500)) {
        const uint64_t now = quantap_now_ns();
        const uint64_t lastLogNs = s_lastLogNs.load(std::memory_order_relaxed);
        if (lastLogNs == 0 || now - lastLogNs > 2'000'000'000ULL) {
            s_lastLogNs.store(now, std::memory_order_relaxed);
            s_lastTap.store(out->tapFrames, std::memory_order_relaxed);
            quantap_rt_log_notef_at(quantapLogAmountDebug, quantapLogComponentDSP,
                                    "play dsp-chrome tapFrames=%llu compareFrames=%llu tone=%.3f "
                                    "hold=%d compare=%d ready=%d live=%d blocks=%llu",
                                    (unsigned long long)out->tapFrames,
                                    (unsigned long long)out->compareFrames,
                                    (double)out->tonePeak,
                                    out->laneHold,
                                    out->laneCompare,
                                    out->compareReady,
                                    out->dspLive,
                                    (unsigned long long)out->blocks);
        }
    }
    return 1;
}

extern "C" void quantap_source_to_sink_arm_http_feed_from_path(
    const QuantapSessionExecutionPlayBindings* path);

namespace {

quantap::support::QuiescedGlobal<LockFreePCMRingBuffer> gFeed;
std::atomic<LockFreePCMRingBuffer*> gSource{nullptr};
std::atomic<LockFreePCMRingBuffer*> gRendererRing{nullptr};
std::atomic<int> gArmedLog{0};
quantap::support::UnfairLock gNotedMu;
int gNotedBpf = 0;

LockFreePCMRingBuffer* asRing(void* p) {
    return static_cast<LockFreePCMRingBuffer*>(p);
}

int egressFormat(const quantap::sourcesink::Slot* slot, double* rate, int* bits, int* channels, int* bpf) {
    if (slot == nullptr || rate == nullptr || bits == nullptr || channels == nullptr || bpf == nullptr) {
        return 0;
    }
    const int dsp = slot->settings.dspOn != 0 && slot->hal.dspRun != nullptr ? 1 : 0;
    if (dsp != 0) {
        *rate = quantap::sourcesink::halEgressRate(slot);
        const auto widths = quantap::sourcesink::dspWidths(slot);
        *bits = widths.emitBits > 0 ? widths.emitBits : slot->hal.dspEmitBits;
        *channels = 2;
        *bpf = widths.ringBpf > 0 ? widths.ringBpf : slot->hal.dspRingBpf;
    } else {
        *rate = slot->parkHz;
        const int musicBits = slot->facts.confirmBits >= 16 ? slot->facts.confirmBits : 24;
        const int endpointBits = quantap_sourcesink_park_endpoint_bits(
            slot->settings.endpointBits, slot->settings.dspOutputCeilingBits);
        *bits = quantap_packed_content_depth(
            musicBits, 0, 0, quantap_sourcesink_dsp_renderer_ceiling_bits(endpointBits, 1),
            quantap_dsp_output_following(quantap_sourcesink_dsp_renderer_ceiling_bits(endpointBits, 1)));
        *channels = 2;
        *bpf = quantap_sourcesink_park_play_ring_bytes_per_frame(musicBits, endpointBits);
    }
    if (!(*rate >= quantap_pcm_min_rate()) || *bpf < 2 || *bits < 16) {
        return 0;
    }
    return 1;
}

int noteIfChanged(double rate, int bits, int channels, int bpf, int* bpfChanged) {
    double loadedRate = 0;
    int loadedBits = 0;
    int loadedCh = 0;
    int loadedBpf = 0;
    const int have = quantap_http_packed_pipe_load(&loadedRate, &loadedBits, &loadedCh, &loadedBpf);
    int prevBpf = 0;
    {
        quantap::support::UnfairLockGuard lock(gNotedMu);
        prevBpf = have != 0 ? loadedBpf : gNotedBpf;
        if (have != 0 && quantap_hal_rate_matches(loadedRate, rate) != 0 && loadedBits == bits &&
            loadedCh == channels && loadedBpf == bpf) {
            gNotedBpf = bpf;
            if (bpfChanged != nullptr) *bpfChanged = 0;
            return 0;
        }
        gNotedBpf = bpf;
    }
    if (bpfChanged != nullptr) *bpfChanged = (prevBpf != 0 && prevBpf != bpf) ? 1 : 0;
    return 1;
}

} // namespace

extern "C" void quantap_source_to_sink_http_feed_from_ring(
    void* ring, const void* data, int length, int bpf, int ceiling) {
    if (ring == nullptr || data == nullptr || length <= 0) {
        return;
    }
    LockFreePCMRingBuffer* source = gSource.load(std::memory_order_acquire);
    if (source == nullptr || ring != source) {
        return;
    }
    gFeed.withBorrowed([&](LockFreePCMRingBuffer* feed) {
        if (feed != source) {
            (void)feed->writeDropOldest(data, static_cast<size_t>(length), bpf, ceiling);
        }
    });
}

extern "C" void quantap_source_to_sink_http_feed_discard_newest(void* ring, int length) {
    if (ring == nullptr || length <= 0) {
        return;
    }
    LockFreePCMRingBuffer* source = gSource.load(std::memory_order_acquire);
    if (source == nullptr || ring != source) {
        return;
    }
    gFeed.withBorrowed([&](LockFreePCMRingBuffer* feed) {
        if (feed != source) {
            (void)feed->discardNewest(static_cast<size_t>(length));
        }
    });
}

namespace quantap::sourcesink {

void halWipeHTTPFeed() {
    gFeed.withBorrowed([](LockFreePCMRingBuffer* feed) {
        feed->wipe();
    });
}

} // namespace quantap::sourcesink

namespace {

void armHTTPFeedFromPath(const QuantapSessionExecutionPlayBindings* path) {
    if (path == nullptr || path->packRing == nullptr) {
        return;
    }
    gFeed.replaceAndWait(asRing(path->packRing));
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    void* egress = nullptr;
    if (slot != nullptr) {
        egress = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
    }
    gSource.store(asRing(egress), std::memory_order_release);
    if (egress == nullptr || egress == path->packRing) {
        return;
    }
    double rate = 0;
    int bits = 0;
    int channels = 0;
    int bpf = 0;
    if (egressFormat(slot, &rate, &bits, &channels, &bpf) == 0) {
        return;
    }
    int bpfChanged = 0;
    const int noted = noteIfChanged(rate, bits, channels, bpf, &bpfChanged);
    if (noted != 0) {
        if (bpfChanged != 0 && path->httpRing != nullptr) {
            quantap_pcm_ring_storage_wipe(path->httpRing);
        }
        if (path->fanout != nullptr) {
            quantap_fanout_set_format(
                path->fanout,
                bpf,
                channels,
                bits,
                0,
                quantap_fanout_max_chunk_frames(),
                quantap_fanout_empty_poll_seconds(rate));
        }
        // Source→Sink may pack 24-bit in a 4-byte container (8 bpf); publish after wiping/reformatting so HTTP pump never reads stale bytes at the new stride.
        quantap_http_packed_pipe_note(rate, bits, channels, bpf);
    }
    if (noted != 0 || gArmedLog.load(std::memory_order_relaxed) == 0) {
        gArmedLog.store(1, std::memory_order_relaxed);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHTTP,
                                "play http-feed arm rate=%.0f bpf=%d bits=%d ch=%d", rate, bpf, bits, channels);
    }
}

} // namespace

extern "C" void quantap_source_to_sink_arm_http_feed_from_path(const QuantapSessionExecutionPlayBindings* path) {
    armHTTPFeedFromPath(path);
}

extern "C" void quantap_source_to_sink_arm_http_feed(void) {
    QuantapSessionExecutionPlayBindings path{};
    if (quantap_play_path_copy(&path) == 0) {
        return;
    }
    armHTTPFeedFromPath(&path);
}

extern "C" void quantap_source_to_sink_disarm_http_feed(void) {
    gFeed.clearAndWait();
    gSource.store(nullptr, std::memory_order_release);
    gArmedLog.store(0, std::memory_order_relaxed);
    quantap::support::UnfairLockGuard lock(gNotedMu);
    gNotedBpf = 0;
}

extern "C" int32_t quantap_source_to_sink_play_renderer_ring(
    void* ring,
    double rate,
    int32_t bits,
    int32_t channels,
    int32_t bpf,
    int32_t accepting) {
    if (ring == nullptr || !(rate >= quantap_pcm_min_rate()) || bpf < 2) {
        return 0;
    }
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    if (slot == nullptr) {
        return 0;
    }
    QuantapDACDeadline* deadline = nullptr;
    {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        deadline = slot->hal.deadline;
        if (deadline != nullptr) {
            quantap_dac_deadline_retain(deadline);
        }
    }
    if (deadline == nullptr) {
        return 0;
    }
    const int ch = channels > 0 ? channels : 2;
    const int emitBits = bits >= 16 ? bits : 24;
    const int clientIsFloat = slot->hal.auClientIsFloat;
    int containerBytes = slot->hal.auClientContainerBytes > 0 ? slot->hal.auClientContainerBytes : 4;
    int clientBits = slot->hal.auClientBits > 0 ? slot->hal.auClientBits : emitBits;
    int alignedHigh = slot->hal.auClientAlignedHigh;
    if (containerBytes <= 0) {
        containerBytes = bpf / ch;
    }
    quantap_dac_deadline_set_transport(
        deadline,
        ring,
        rate,
        ch,
        bpf,
        clientIsFloat,
        containerBytes,
        clientBits,
        alignedHigh,
        1,
        accepting != 0 ? 1 : 0,
        0);
    if (accepting != 0 && quantap::sourcesink::halMayAcceptEgress(slot) != 0) {
        quantap_dac_deadline_set_egress_accepting(deadline, 1);
    } else if (accepting != 0) {
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
    }
    quantap_dac_deadline_release(deadline);
    gRendererRing.store(asRing(ring), std::memory_order_release);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHTTP,
                            "play http-feed renderer-ring rate=%.0f bpf=%d bits=%d ch=%d accept=%d",
                            rate,
                            bpf,
                            emitBits,
                            ch,
                            accepting != 0 ? 1 : 0);
    return 1;
}

extern "C" int32_t quantap_source_to_sink_release_renderer_ring(void) {
    if (gRendererRing.load(std::memory_order_acquire) == nullptr) {
        return 0;
    }
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    QuantapDACDeadline* deadline = nullptr;
    if (slot != nullptr) {
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        deadline = slot->hal.deadline;
        if (deadline != nullptr) {
            quantap_dac_deadline_retain(deadline);
        }
    }
    if (slot == nullptr || deadline == nullptr) {
        gRendererRing.store(nullptr, std::memory_order_release);
        return 0;
    }
    void* egress = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
    double rate = 0;
    int bits = 0;
    int channels = 0;
    int bpf = 0;
    if (egressFormat(slot, &rate, &bits, &channels, &bpf) == 0) {
        rate = slot->parkHz >= quantap_pcm_min_rate() ? slot->parkHz : quantap_pcm_min_rate();
        bits = slot->hal.dspEmitBits > 0 ? slot->hal.dspEmitBits : 24;
        channels = 2;
        bpf = slot->hal.dspRingBpf > 0 ? slot->hal.dspRingBpf : 8;
    }
    const int clientIsFloat = slot->hal.auClientIsFloat;
    const int containerBytes =
        slot->hal.auClientContainerBytes > 0 ? slot->hal.auClientContainerBytes : (bpf / 2);
    const int clientBits = slot->hal.auClientBits > 0 ? slot->hal.auClientBits : bits;
    quantap_dac_deadline_set_transport(
        deadline,
        egress,
        rate,
        channels,
        bpf,
        clientIsFloat,
        containerBytes,
        clientBits,
        slot->hal.auClientAlignedHigh,
        1,
        0,
        0);
    quantap_dac_deadline_set_egress_accepting(deadline, 0);
    quantap_dac_deadline_release(deadline);
    gRendererRing.store(nullptr, std::memory_order_release);
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHTTP, "play http-feed renderer-release rate=%.0f bpf=%d bits=%d", rate, bpf, bits);
    return 1;
}
