#include "SourceToSinkHTTPFeed.hpp"
#include "SourceToSink.h"
#include "SourceToSinkInternal.hpp"
#include "DACDeadline.h"
#include "HTTPWireBridge.h"
#include "LockFreePCMRingBuffer.hpp"
#include "MixPlaybackBridge.h"
#include "PCMFanoutRT.h"
#include "QuantapRTLog.h"
#include "QuiescedGlobal.hpp"
#include "SessionExecutionPlayPath.h"
#include "UnfairLock.hpp"

#include <atomic>
#include <mutex>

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
        *rate = quantap::sourcesink::slotLoopState(slot).parkHz;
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

int egressFormatFromSnap(
    const quantap::sourcesink::SourceChromeSnapshot& snap,
    bool hasDSPRun,
    double* rate,
    int* bits,
    int* channels,
    int* bpf) {
    if (rate == nullptr || bits == nullptr || channels == nullptr || bpf == nullptr) {
        return 0;
    }
    const int dsp = snap.dspOn != 0 && hasDSPRun ? 1 : 0;
    if (dsp != 0) {
        *rate = snap.egressHz;
        *bits = snap.dspEmitBits;
        *channels = 2;
        *bpf = snap.dspRingBpf;
    } else {
        *rate = snap.parkHz;
        const int musicBits = snap.facts.confirmBits >= 16 ? snap.facts.confirmBits : 24;
        const int endpointBits = quantap_sourcesink_park_endpoint_bits(
            snap.endpointBits, snap.dspOutputCeilingBits);
        const int rendererCeiling = quantap_sourcesink_dsp_renderer_ceiling_bits(endpointBits, 1);
        *bits = quantap_packed_content_depth(
            musicBits, 0, 0, rendererCeiling, quantap_dsp_output_following(rendererCeiling));
        *channels = 2;
        *bpf = quantap_sourcesink_park_play_ring_bytes_per_frame(musicBits, endpointBits);
    }
    if (!(*rate >= quantap_pcm_min_rate()) || *bpf < 2 || *bits < 16) {
        return 0;
    }
    return 1;
}

void armHTTPFeedFromPath(const QuantapSessionExecutionPlayBindings* path) {
    if (path == nullptr || path->packRing == nullptr) {
        return;
    }
    gFeed.replaceAndWait(asRing(path->packRing));
    quantap::sourcesink::Slot* slot = quantap::sourcesink::live();
    void* egress = nullptr;
    double rate = 0;
    int bits = 0;
    int channels = 0;
    int bpf = 0;
    int haveFormat = 0;
    if (slot != nullptr) {
        const bool offLoop = quantap::sourcesink::isOffLoop(slot);
        const quantap::sourcesink::SourceChromeSnapshot snap =
            offLoop ? quantap::sourcesink::copySourceChromeSnapshot(slot)
                    : quantap::sourcesink::SourceChromeSnapshot{};
        std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
        egress = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
        if (egress != nullptr && egress != path->packRing) {
            haveFormat = offLoop
                             ? egressFormatFromSnap(snap, slot->hal.dspRun != nullptr, &rate, &bits, &channels, &bpf)
                             : egressFormat(slot, &rate, &bits, &channels, &bpf);
        }
    }
    gSource.store(asRing(egress), std::memory_order_release);
    if (egress == nullptr || egress == path->packRing || haveFormat == 0) {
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
    const int ch = channels > 0 ? channels : 2;
    const int emitBits = bits >= 16 ? bits : 24;
    int32_t ok = 0;
    const bool ran = quantap::sourcesink::runOnSlotControlLoop(slot, [&] {
        QuantapDACDeadline* deadline = nullptr;
        {
            std::lock_guard<std::mutex> lock(quantap::sourcesink::gTapPathMu);
            deadline = slot->hal.deadline;
            if (deadline != nullptr) {
                quantap_dac_deadline_retain(deadline);
            }
        }
        if (deadline == nullptr) {
            return;
        }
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
        ok = 1;
    });
    if (!ran || ok == 0) {
        return 0;
    }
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
    if (slot == nullptr) {
        gRendererRing.store(nullptr, std::memory_order_release);
        return 0;
    }
    int32_t ok = 0;
    double rate = 0;
    int bits = 0;
    int bpf = 0;
    const bool ran = quantap::sourcesink::runOnSlotControlLoop(slot, [&] {
        // The egress ring is read and handed to the deadline under gTapPathMu, so
        // halRelease cannot destroy it between the read and the transport swap.
        std::unique_lock<std::mutex> halLock(quantap::sourcesink::gTapPathMu);
        QuantapDACDeadline* deadline = slot->hal.deadline;
        if (deadline == nullptr) {
            halLock.unlock();
            gRendererRing.store(nullptr, std::memory_order_release);
            return;
        }
        quantap_dac_deadline_retain(deadline);
        void* egress = quantap_pcm_ring_storage_raw(slot->hal.egressRing);
        int channels = 0;
        if (egressFormat(slot, &rate, &bits, &channels, &bpf) == 0) {
            const double parkHz = quantap::sourcesink::slotLoopState(slot).parkHz;
            rate = parkHz >= quantap_pcm_min_rate() ? parkHz : quantap_pcm_min_rate();
            bits = slot->hal.dspEmitBits > 0 ? slot->hal.dspEmitBits : 24;
            channels = 2;
            bpf = slot->hal.dspRingBpf > 0 ? slot->hal.dspRingBpf : 8;
        }
        quantap_dac_deadline_set_transport(
            deadline,
            egress,
            rate,
            channels,
            bpf,
            slot->hal.auClientIsFloat,
            slot->hal.auClientContainerBytes > 0 ? slot->hal.auClientContainerBytes : (bpf / 2),
            slot->hal.auClientBits > 0 ? slot->hal.auClientBits : bits,
            slot->hal.auClientAlignedHigh,
            1,
            0,
            0);
        halLock.unlock();
        quantap_dac_deadline_set_egress_accepting(deadline, 0);
        quantap_dac_deadline_release(deadline);
        gRendererRing.store(nullptr, std::memory_order_release);
        ok = 1;
    });
    if (!ran || ok == 0) {
        return 0;
    }
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHTTP, "play http-feed renderer-release rate=%.0f bpf=%d bits=%d", rate, bpf, bits);
    return 1;
}
