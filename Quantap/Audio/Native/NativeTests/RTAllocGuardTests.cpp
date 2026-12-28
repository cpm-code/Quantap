// RT allocation guard: armed thread must not allocate or free during RT callbacks.
#include "RTAllocGuard.hpp"
#include "DSPBlockXInternal.h"

#include "DACDeadline.h"
#include "DSPBlock.h"
#include "DSPBlockInternal.hpp"
#include "NativeTestAssert.hpp"
#include "PCMRingBridge.h"
#include "TapPath.h"
#include "TapPathHandoff.h"
#include "TapPathTestSupport.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

#if !(defined(QUANTAP_NATIVE_ASAN_BUILD) && QUANTAP_NATIVE_ASAN_BUILD)
using quantap::native_test::rtAllocArm;
using quantap::native_test::RTAllocCounts;
using quantap::native_test::rtAllocDisarm;
using quantap::native_test::rtAllocMallocHookLive;

namespace {

constexpr int kCallbacks = 1000;
constexpr int kFrames = 512;

void ignoreIngest(void*, const AudioBufferList*) {}

void expectNoAlloc(const char* what, const RTAllocCounts& c) {
    if (c.total() == 0) return;
    std::fprintf(
        stderr, "FAIL RTAllocGuard %s: new=%llu delete=%llu malloc=%llu free=%llu\n", what,
        (unsigned long long)c.news, (unsigned long long)c.deletes, (unsigned long long)c.mallocs,
        (unsigned long long)c.frees);
    quantap::native_test::failureCount()++;
}

void testGuardSeesAnArmedAllocation() {
    rtAllocArm();
    int* volatile p = new int(7);
    delete p;
    const RTAllocCounts c = rtAllocDisarm();
    QUANTAP_NATIVE_EXPECT(c.news == 1);
    QUANTAP_NATIVE_EXPECT(c.deletes == 1);
    if (!rtAllocMallocHookLive()) {
        std::fprintf(stderr, "note: RTAllocGuard malloc hook inactive; counting operator new/delete only\n");
    }
}

void testDACRenderDoesNotAllocate() {
    QuantapDACDeadline* deadline = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(deadline != nullptr);
    if (deadline == nullptr) return;
    std::vector<float> samples((size_t)kFrames * 2, 0.f);
    auto abl = quantap::native_test::makeStereoABL(samples.data(), (UInt32)(samples.size() * sizeof(float)));
    std::atomic<bool> stop{false};
    std::thread control([&] {
        int i = 0;
        while (!stop.load(std::memory_order_acquire)) {
            quantap_dac_deadline_snap_gain(deadline, (i & 1) ? 0.5f : 1.f);
            quantap_dac_deadline_fade(deadline, (i & 1) ? 0.f : 1.f, 256);
            quantap_dac_deadline_set_live(deadline, i & 1);
            ++i;
            std::this_thread::yield();
        }
    });
    (void)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl);
    rtAllocArm();
    for (int i = 0; i < kCallbacks; ++i) {
        (void)quantapLocalDACAURender(deadline, nullptr, nullptr, 0, kFrames, &abl);
    }
    const RTAllocCounts c = rtAllocDisarm();
    stop.store(true, std::memory_order_release);
    control.join();
    expectNoAlloc("DAC render", c);
    quantap_dac_deadline_destroy(deadline);
}

void testTapIOProcDoesNotAllocate() {
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(ignoreIngest, nullptr);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    if (handoff == nullptr) return;
    std::vector<float> samples((size_t)kFrames * 2, 0.25f);
    auto abl = quantap::native_test::makeStereoABL(samples.data(), (UInt32)(samples.size() * sizeof(float)));
    rtAllocArm();
    for (int i = 0; i < kCallbacks; ++i) {
        (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    }
    const RTAllocCounts c = rtAllocDisarm();
    expectNoAlloc("TAP IOProc", c);
    quantap_tap_handoff_teardown(handoff);
}

/// The pack callback (VU, zero run, egress write) on zero and tone buffers.
void testTapPackDoesNotAllocate() {
    QuantapPCMRing* egress = quantap_pcm_ring_storage_create(8 * 1024 * 1024);
    QuantapTapPath* path = quantap_tap_path_create();
    QUANTAP_NATIVE_EXPECT(egress != nullptr);
    QUANTAP_NATIVE_EXPECT(path != nullptr);
    if (egress == nullptr || path == nullptr) {
        quantap_tap_path_destroy(path);
        quantap_pcm_ring_storage_destroy(egress);
        return;
    }
    auto plan = quantap::native_test::makeDefaultTapPathPlan(
        nullptr, quantap_pcm_ring_storage_raw(egress), 1, 1, 4, 2, 32, kPCMRate48000);
    plan.outBytesPerSample = 3;
    plan.outChannels = 2;
    plan.packedBytesPerFrame = 6;
    plan.packedCeiling = kFrames * 6 * 32;
    plan.dspBytesPerFrame = 8;
    plan.dspCeiling = kFrames * 8 * 32;
    plan.ioStartArmed = 1;
    quantap_tap_path_set_plan(path, &plan);
    std::vector<float> tone((size_t)kFrames * 2, 0.25f);
    std::vector<float> zeros((size_t)kFrames * 2, 0.f);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = (UInt32)(tone.size() * sizeof(float));
    auto feed = [&](int i) {
        abl.mBuffers[0].mData = (i % 3) == 2 ? tone.data() : zeros.data();
        quantap_tap_path_on_buffer(path, &abl, 0);
    };
    feed(0);
    rtAllocArm();
    for (int i = 1; i <= kCallbacks; ++i) feed(i);
    const RTAllocCounts c = rtAllocDisarm();
    expectNoAlloc("TAP pack", c);
    QuantapTapPathIOHealth io{};
    (void)quantap_tap_path_copy_io_health(path, &io);
    // Tone at 998, zeros at 999 and 1000: a two-buffer run.
    QUANTAP_NATIVE_EXPECT_EQ(io.zeroRunFrames, static_cast<uint32_t>(2 * kFrames));
    quantap_tap_path_destroy(path);
    quantap_pcm_ring_storage_destroy(egress);
}

void testTapIOProcDropsOnlyBuffersLargerThanASlot() {
    QuantapTapHandoff* handoff = quantap_tap_handoff_create(ignoreIngest, nullptr);
    QUANTAP_NATIVE_EXPECT(handoff != nullptr);
    if (handoff == nullptr) return;
    // A max-size buffer (max frames × max channels × 4 bytes) fits a slot.
    std::vector<float> samples((size_t)quantapTapMaxIOFrames * quantapTapMaxChannels + 1, 0.f);
    auto abl = quantap::native_test::makeStereoABL(samples.data(), (UInt32)((size_t)quantapTapMaxIOFrames * quantapTapMaxChannels * sizeof(float)), quantapTapMaxChannels);
    const uint64_t before = quantap_tap_handoff_dropped(handoff);
    (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    QUANTAP_NATIVE_EXPECT(quantap_tap_handoff_dropped(handoff) == before);
    abl.mBuffers[0].mDataByteSize += (UInt32)sizeof(float);
    (void)quantapTapIOProc(0, nullptr, &abl, nullptr, nullptr, nullptr, handoff);
    QUANTAP_NATIVE_EXPECT(quantap_tap_handoff_dropped(handoff) == before + 1);
    quantap_tap_handoff_teardown(handoff);
}

void testOwnedToneEQProcessDoesNotAllocateDuringEdits() {
    for (int useFFT = 0; useFFT <= 1; ++useFFT) {
        QuantapToneEQ* eq = quantap_tone_eq_create(kPCMRate48000, useFFT);
        QUANTAP_NATIVE_EXPECT(eq != nullptr);
        if (eq == nullptr) return;
        toneEQAttach(eq);
        // One stable section: b0, b1, b2, a1, a2.
        std::vector<double> sos = {0.5, 0.1, 0.0, -0.2, 0.0};
        std::vector<double> ir(512, 0.0);
        ir[0] = 0.5;
        ir[7] = 0.25;
        std::atomic<bool> stop{false};
        std::thread control([&] {
            int i = 0;
            while (!stop.load(std::memory_order_acquire)) {
                QuantapToneBlob blob{};
                blob.trimGain = 1.0;
                if (i % 3 == 0) {
                    blob.sos = sos.data();
                    blob.nSections = 1;
                } else if (i % 3 == 1) {
                    blob.ir = ir.data();
                    blob.nTaps = (int)ir.size();
                } else {
                    blob.bypass = 1;
                }
                quantap_tone_eq_set_pending(eq, &blob);
                if (i % 5 == 0) quantap_tone_eq_reset(eq);
                QuantapToneStatus status{};
                quantap_tone_eq_status(eq, &status);
                ++i;
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
        });
        std::vector<double> left((size_t)kFrames, 0.1);
        std::vector<double> right((size_t)kFrames, -0.1);
        rtAllocArm();
        for (int i = 0; i < kCallbacks; ++i) {
            // In place: refill so the check sees one pass, not 1000 cascaded.
            std::fill(left.begin(), left.end(), 0.1);
            std::fill(right.begin(), right.end(), -0.1);
            quantap_tone_eq_process(eq, left.data(), right.data(), kFrames);
        }
        const RTAllocCounts c = rtAllocDisarm();
        stop.store(true, std::memory_order_release);
        control.join();
        expectNoAlloc(useFFT ? "tone EQ process (FFT)" : "tone EQ process", c);
        for (int i = 0; i < kFrames; ++i) {
            QUANTAP_NATIVE_EXPECT(std::isfinite(left[(size_t)i]) && std::isfinite(right[(size_t)i]));
        }
        toneEQDetach(eq);
        quantap_tone_eq_destroy(eq);
    }
}

void testDSPRunChromeAndRingDrainCountersDoNotAllocate() {
    QuantapDSPBlock cmp;
    cmp.blockFrames = 64;
    cmp.multiplier = 4;
    cmp.outFrames = 256;
    cmp.sampleRate = kPCMRate48000;
    cmp.outL.assign(256, 0.5);
    cmp.outR.assign(256, -0.25);
    QuantapDSPRun* run = quantap_dsp_run_create();
    std::vector<double> l(256), r(256);
    QuantapDSPChrome chrome{};
    QUANTAP_NATIVE_EXPECT(run->compareChromeOn.load() == 0);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 0);
    run->block = &cmp;
    quantap_dsp_run_set_compare_chrome(run, 1);
    QUANTAP_NATIVE_EXPECT(run->compareChromeOn.load() == 1);
    rtAllocArm();
    dspRunPublishCompareChromeRT(run, &cmp);
    expectNoAlloc("compare chrome publish", rtAllocDisarm());
    QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 1);
    QUANTAP_NATIVE_EXPECT(chrome.outFrames == 256);
    QUANTAP_NATIVE_EXPECT(chrome.pipeRate == 192000.0);
    QUANTAP_NATIVE_EXPECT(l[0] == 0.5);
    QUANTAP_NATIVE_EXPECT(r[255] == -0.25);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 0);
    rtAllocArm();
    for (int i = 0; i < 3; ++i) {
        run->tapFrames.store(1000u * static_cast<uint64_t>(i + 1));
        dspRunPublishCompareChromeRT(run, &cmp);
    }
    expectNoAlloc("compare chrome queue", rtAllocDisarm());
    for (int i = 0; i < 3; ++i) {
        QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 1);
        QUANTAP_NATIVE_EXPECT_EQ(chrome.tapFrames, 1000u * static_cast<uint64_t>(i + 1) + 64u);
    }
    QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 0);
    dspRunPublishCompareChromeRT(run, &cmp);
    const int shortCaps[] = {0, 1, 255};
    for (int cap : shortCaps) {
        QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), cap) == 0);
    }
    QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 1);
    QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 0);
    for (int i = 0; i < QuantapDSPRun::kChromeSlots + 1; ++i) dspRunPublishCompareChromeRT(run, &cmp);
    int taken = 0;
    while (quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), 256) == 1) taken += 1;
    QUANTAP_NATIVE_EXPECT_EQ(taken, QuantapDSPRun::kChromeSlots);
    quantap_dsp_run_set_compare_chrome(run, 0);
    QUANTAP_NATIVE_EXPECT(run->compareChromeOn.load() == 0);
    const int sizes[] = {128, 256, 512};
    for (int frames : sizes) {
        cmp.outFrames = frames;
        cmp.outL.assign((size_t)frames, 0.25);
        cmp.outR.assign((size_t)frames, -0.5);
        quantap_dsp_run_set_compare_chrome(run, 1);
        QUANTAP_NATIVE_EXPECT_EQ((int)run->compareSlots[0].outL.size(), frames);
        dspRunPublishCompareChromeRT(run, &cmp);
        l.assign((size_t)frames, 0.0);
        r.assign((size_t)frames, 0.0);
        QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), frames) == 1);
        QUANTAP_NATIVE_EXPECT(chrome.outFrames == frames);
        QUANTAP_NATIVE_EXPECT(l[0] == 0.25);
        QUANTAP_NATIVE_EXPECT(r[(size_t)frames - 1] == -0.5);
        dspRunPublishCompareChromeRT(run, &cmp);
        const int shortCaps[] = {0, 1, frames - 1};
        for (int cap : shortCaps) {
            QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), cap) == 0);
        }
        QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, nullptr, r.data(), frames) == 0);
        QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), nullptr, frames) == 0);
        QUANTAP_NATIVE_EXPECT(quantap_dsp_run_take_compare_chrome(run, &chrome, l.data(), r.data(), frames) == 1);
        quantap_dsp_run_set_compare_chrome(run, 0);
    }
    run->block = nullptr;
    // Reset requests coalesce; ingest-off wipe counts only when dropping queued input.
    LockFreePCMRingBuffer ring(4096);
    quantap_dsp_run_request_reset(run);
    quantap_dsp_run_request_reset(run);
    rtAllocArm();
    dspRunIngestOffWipeRT(run, &ring);
    expectNoAlloc("ingest-off wipe empty", rtAllocDisarm());
    const int32_t words[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    QUANTAP_NATIVE_EXPECT_EQ(ring.write(words, sizeof(words)), sizeof(words));
    rtAllocArm();
    dspRunIngestOffWipeRT(run, &ring);
    expectNoAlloc("ingest-off wipe", rtAllocDisarm());
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), size_t{0});
    QuantapDSPRunPipelineDiag diag{};
    quantap_dsp_run_pipeline_diag(run, &diag);
    QUANTAP_NATIVE_EXPECT_EQ(diag.resetRequests, uint64_t{2});
    QUANTAP_NATIVE_EXPECT_EQ(diag.ingestOffWipes, uint64_t{1});
    quantap_dsp_run_destroy(run);
}

} // namespace
#endif

QUANTAP_NATIVE_TEST(RTAllocGuardTests) {
#if defined(QUANTAP_NATIVE_ASAN_BUILD) && QUANTAP_NATIVE_ASAN_BUILD
    return 0;
#else
    const int before = quantap::native_test::failureCount();
    testGuardSeesAnArmedAllocation();
    testDACRenderDoesNotAllocate();
    testTapIOProcDoesNotAllocate();
    testTapPackDoesNotAllocate();
    testTapIOProcDropsOnlyBuffersLargerThanASlot();
    testOwnedToneEQProcessDoesNotAllocateDuringEdits();
    testDSPRunChromeAndRingDrainCountersDoNotAllocate();
    return quantap::native_test::failureCount() - before;
#endif
}
