#include "AudioDeadlineShared.h"
#include "AudioTimingAcc.hpp"
#include "Control.h"
#include "ControlHALPort.hpp"
#include "ControlLoop.hpp"
#include "ControlTestHelpers.hpp"
#include "DACControl.h"
#include "DACDeadline.h"
#include "DACDeadlineInternal.hpp"
#include "DACDeadlineInternalFillRamp.hpp"
#include "DACDeadlineInternalFillUnityWiden.hpp"
#include "DSPBlockInternal.hpp"
#include "DSPBlockInternalTypes.hpp"
#include "DSPCrossfeed.hpp"
#include "DSPQuantizer.h"
#include "DeviceVolumeControl.hpp"
#include "File/AudioDecoder.hpp"
#include "File/AudioDecoderPCM.hpp"
#include "File/DSDDecimator.hpp"
#include "HPSSDSP.hpp"
#include "LocalDACProgramInternal.hpp"
#include "LockFreePCMRingBuffer.hpp"
#include "NativeTestAssert.hpp"
#include "PCMFanoutRT.h"
#include "PCMRateConverter.h"
#include "QuantapDither.hpp"
#include "QuantapDitherPack.hpp"
#include "QuantapPCMWord.hpp"
#include "QuantapStereoInt24.hpp"
#include "QuantapThreadPolicy.hpp"
#include "QuantapWake.hpp"
#include "RTHandoff.hpp"
#include "TapPath.h"
#include "TapPathInternal.hpp"

#include <AudioToolbox/AudioToolbox.h>
#include <algorithm>
#include <arm_neon.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

void testSignpostOptInAndSingleStageTiming() {
    if (std::getenv("QUANTAP_AUDIO_SIGNPOSTS") == nullptr) {
        QUANTAP_NATIVE_EXPECT(!quantap_audio_signposts_enabled());
    }

    QuantapTimingAcc acc{};
    const uint64_t t0 = 1'000'000'000ULL;
    const uint64_t period = 10'000'000ULL;
    quantap_timing_note_single_stage(&acc, t0, period, 480, kTStDACRender, 120'000ULL, 1024, 1);
    quantap_timing_note_single_stage(&acc, t0 + 10'000'000ULL, period, 480, kTStDACRender, 240'000ULL, 2048, 1);
    quantap_timing_note_single_stage(&acc, t0 + 2'100'000'000ULL, period, 480, kTStDACRender, 180'000ULL, 1536, 1);

    QUANTAP_NATIVE_EXPECT_EQ(acc.pLive.load(std::memory_order_acquire), 1);
    QUANTAP_NATIVE_EXPECT_EQ(acc.pCalls.load(std::memory_order_relaxed), 2u);
    QUANTAP_NATIVE_EXPECT_EQ(acc.pMaxNs[kTStDACRender].load(std::memory_order_relaxed), 240'000ULL);
    QUANTAP_NATIVE_EXPECT_EQ(acc.pSumNs[kTStDACRender].load(std::memory_order_relaxed), 360'000ULL);
    QUANTAP_NATIVE_EXPECT_EQ(acc.pQMin.load(std::memory_order_relaxed), 1024);
    QUANTAP_NATIVE_EXPECT_EQ(acc.pQMax.load(std::memory_order_relaxed), 2048);
    QUANTAP_NATIVE_EXPECT_EQ(acc.calls, 1u);
    QUANTAP_NATIVE_EXPECT_EQ(acc.sumNs[kTStDACRender], 180'000ULL);

    acc.pLoudnessPresent.store(1, std::memory_order_relaxed);
    acc.pPEQLatMs.store(4.25, std::memory_order_relaxed);
    acc.reset();
    QUANTAP_NATIVE_EXPECT_EQ(acc.pLoudnessPresent.load(std::memory_order_relaxed), 0);
    QUANTAP_NATIVE_EXPECT_EQ(acc.pPEQLatMs.load(std::memory_order_relaxed), 0.0);
    QUANTAP_NATIVE_EXPECT_EQ(acc.pLive.load(std::memory_order_relaxed), 0);
}

void testFTZScopeExactFPCRSaveAndRestore() {
    const uint64_t original = quantap_read_fpcr();
    const uint64_t base = original & ~kQuantapFPCRFTZDAZMask;
    const std::array<uint64_t, 4> cases = {
        base,
        base | (1ull << 24),
        base | (1ull << 25),
        base | kQuantapFPCRFTZDAZMask,
    };
    for (uint64_t start : cases) {
        quantap_write_fpcr(start);
        QUANTAP_NATIVE_EXPECT_EQ(quantap_read_fpcr() & kQuantapFPCRFTZDAZMask, start & kQuantapFPCRFTZDAZMask);
        {
            QuantapFTZScope scope;
            QUANTAP_NATIVE_EXPECT_EQ(quantap_ftz_daz_enabled(), 1);
            QUANTAP_NATIVE_EXPECT_EQ(scope.modified, (start & kQuantapFPCRFTZDAZMask) != kQuantapFPCRFTZDAZMask);
        }
        QUANTAP_NATIVE_EXPECT_EQ(quantap_read_fpcr(), start);
    }
    quantap_write_fpcr(original);
}

void testRingFinishReadVsDropAndDekkerWake() {
    LockFreePCMRingBuffer ring(65536);
    std::array<uint8_t, 256> payload{};
    payload.fill(0x5A);

    // Concurrent claimRead/finishRead vs drop must never strand mConsumed behind mClaim.
    std::atomic<bool> stop{false};
    std::thread reader([&] {
        for (int iter = 0; iter < 4000; ++iter) {
            LockFreePCMRingBuffer::ReadSpans spans{};
            if (ring.claimRead(128, spans) > 0) {
                ring.finishRead(spans);
            }
        }
        stop.store(true, std::memory_order_release);
    });
    while (!stop.load(std::memory_order_acquire)) {
        (void)ring.write(payload.data(), payload.size());
        (void)ring.drop(64);
    }
    reader.join();
    ring.wipe();
    QUANTAP_NATIVE_EXPECT_EQ(ring.availableBytes(), size_t{0});
    QUANTAP_NATIVE_EXPECT_EQ(ring.freeSpace(), ring.capacity());

    // Dekker asleep coalescing only signals wake when consumer marked itself asleep.
    QuantapWake wake;
    QUANTAP_NATIVE_EXPECT(wake.open());
    std::atomic<int> asleep{0};
    ring.setConsumerWake(&wake, &asleep);
    QUANTAP_NATIVE_EXPECT_EQ(ring.write(payload.data(), 64), size_t{64});
    QUANTAP_NATIVE_EXPECT(!wake.waitFor(2'000'000LL));
    asleep.store(1, std::memory_order_seq_cst);
    QUANTAP_NATIVE_EXPECT_EQ(ring.write(payload.data(), 64), size_t{64});
    QUANTAP_NATIVE_EXPECT_EQ(asleep.load(std::memory_order_acquire), 0);
    QUANTAP_NATIVE_EXPECT(wake.waitFor(50'000'000LL));
    ring.setConsumerWake(nullptr);
    wake.close();
}

void testDACDeadlinePeakLatchConcurrencyOversizeAndUnbind() {
    QuantapDACDeadline* dl = quantap_dac_deadline_create();
    QUANTAP_NATIVE_EXPECT(dl != nullptr);

    // Packed peakLatchL/R CAS-max must never drop a high peak under concurrent polling.
    std::atomic<bool> done{false};
    float observedMaxL = 0.0f;
    float observedMaxR = 0.0f;
    std::thread poller([&] {
        while (!done.load(std::memory_order_acquire)) {
            float l = 0.0f;
            float r = 0.0f;
            quantap_dac_deadline_take_peaks(dl, &l, &r);
            observedMaxL = std::max(observedMaxL, l);
            observedMaxR = std::max(observedMaxR, r);
        }
        float l = 0.0f;
        float r = 0.0f;
        quantap_dac_deadline_take_peaks(dl, &l, &r);
        observedMaxL = std::max(observedMaxL, l);
        observedMaxR = std::max(observedMaxR, r);
    });
    for (int i = 0; i < 4000; ++i) {
        const float spike = (i == 2000) ? 0.95f : 0.10f;
        dl->notePeaks(spike, spike * 0.5f);
    }
    done.store(true, std::memory_order_release);
    poller.join();
    QUANTAP_NATIVE_EXPECT(observedMaxL >= 0.94f);
    QUANTAP_NATIVE_EXPECT(observedMaxR >= 0.47f);

    // Buffer frame clamp respects hardware range and safely ignores invalid bounds.
    QUANTAP_NATIVE_EXPECT_EQ(quantap::dacprog::clampBufferFramesToRange(128, 256.0, 4096.0), 256u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::dacprog::clampBufferFramesToRange(8192, 256.0, 4096.0), 4096u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::dacprog::clampBufferFramesToRange(512, 256.0, 4096.0), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::dacprog::clampBufferFramesToRange(512, 4096.0, 256.0), 512u);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::dacprog::clampBufferFramesToRange(512, 0.0, 0.0), 512u);

    // 8ch x 32-bit x 8192-frame slice must fit kScratchBytes without quantapDACStatusOversize.
    constexpr int kFrames = 8192;
    constexpr int kCh = 8;
    constexpr int kBpf = kCh * 4;
    LockFreePCMRingBuffer ring(static_cast<size_t>(kFrames) * kBpf * 2);
    std::vector<uint8_t> pcm(static_cast<size_t>(kFrames) * kBpf, 0);
    QUANTAP_NATIVE_EXPECT_EQ(ring.write(pcm.data(), pcm.size()), pcm.size());
    quantap_dac_deadline_set_transport(dl, &ring, 48000.0, kCh, kBpf, 1, 4, 32, 1, 1, 1, 0);
    quantap_dac_deadline_snap_gain(dl, 1.0f);
    std::vector<float> outBuf(static_cast<size_t>(kFrames) * kCh, 0.0f);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = kCh;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(outBuf.size() * sizeof(float));
    abl.mBuffers[0].mData = outBuf.data();
    QUANTAP_NATIVE_EXPECT_EQ(dl->render(&abl, kFrames), noErr);
    QuantapDACStatus st{};
    quantap_dac_deadline_status(dl, &st);
    QUANTAP_NATIVE_EXPECT(st.reason != quantapDACStatusOversize);

    // unbindTiming(dl, false) detaches global binding without mutating RT-owned timingDAC fields.
    dl->timingDAC.calls = 7;
    quantap_timing_bind(kTThDAC, &dl->timingDAC);
    quantap::dac::unbindTiming(dl, false);
    QUANTAP_NATIVE_EXPECT(quantap_timing_bound(kTThDAC) == nullptr);
    QUANTAP_NATIVE_EXPECT_EQ(dl->timingDAC.calls, 7u);
    quantap::dac::unbindTiming(dl, true);
    QUANTAP_NATIVE_EXPECT_EQ(dl->timingDAC.calls, 0u);

    quantap_dac_deadline_release(dl);
}

void testDACControlHardwareMuteTicketAndDeviceVolumeAnyMuted() {
    quantap::native_test::FakeHALPort hal;
    hal.mVolumeTargets.volumeCount = 1;
    hal.mVolumeTargets.volume[0].object = 101;
    hal.mVolumeTargets.volume[0].dbSel = kAudioDevicePropertyVolumeDecibels;
    hal.mVolumeTargets.volume[0].scope = kAudioDevicePropertyScopeOutput;
    hal.mVolumeTargets.volume[0].element = 0;
    hal.mVolumeTargets.muteCount = 1;
    hal.mVolumeTargets.mute[0].object = 202;
    hal.mVolumeTargets.mute[0].selector = kAudioDevicePropertyMute;
    hal.mVolumeTargets.mute[0].scope = kAudioDevicePropertyScopeOutput;
    hal.mVolumeTargets.mute[0].element = 0;
    hal.setFloat(101, kAudioDevicePropertyVolumeDecibels, kAudioDevicePropertyScopeOutput, 0, -18.0f);
    hal.setU32(202, kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput, 0, 0u);
    // Device-level fallback mute is set to 1; anyMuted() must NOT fall back when muteCount > 0.
    hal.setU32(101, kAudioDevicePropertyMute, kAudioDevicePropertyScopeOutput, 0, 1u);

    quantap::control::DeviceVolumeControl vol(hal);
    vol.setDevice(101);
    vol.refreshTargets();
    hal.mSetU32Status = -999; // Any unmute write would fail with -999 if anyMuted() fell back to mDev.
    float outDb = 0.0f;
    QUANTAP_NATIVE_EXPECT_EQ(vol.applyVolume(0.5, false, -60.0f, 0.0f, &outDb), 0);
    hal.mSetU32Status = 0;

    // Early mute return in holdOrReleaseHardwarePCM must complete caller's ticket and clear mPCMReleaseDueNs.
    quantap::control::VirtualClock clock;
    quantap::control::ControlLoop loop(quantap::control::ControlLoop::Mode::kManual, hal, clock);
    QuantapDACDeadline* dl = quantap_dac_deadline_create();
    quantap_dac_deadline_set_egress_accepting(dl, 0);
    quantap_dac_deadline_retain(dl);
    QuantapControlCommand bindCmd{};
    bindCmd.kind = quantapControlCommandDACBind;
    bindCmd.device = 101;
    bindCmd.token = loop.dac().allocateTicket();
    const auto rawDl = reinterpret_cast<uintptr_t>(dl);
    std::memcpy(bindCmd.payload, &rawDl, sizeof(rawDl));
    QUANTAP_NATIVE_EXPECT(loop.post(bindCmd));
    loop.pump(UINT32_MAX);

    QuantapDACVolumeRequest hwReq{};
    hwReq.mode = quantapDACVolumeHardware;
    hwReq.pcmGain = 1.0f;
    hwReq.scalar = 0.5f;
    hwReq.muted = 0;
    hwReq.rangeLoDb = -60.0f;
    hwReq.rangeHiDb = 0.0f;
    QuantapControlCommand volCmd{};
    volCmd.kind = quantapControlCommandDACSetVolume;
    volCmd.token = loop.dac().allocateTicket();
    std::memcpy(volCmd.payload, &hwReq, sizeof(hwReq));
    QUANTAP_NATIVE_EXPECT(loop.post(volCmd));
    loop.pump(UINT32_MAX);

    const QuantapDACControlSnapshot snap = loop.dac().readSnapshot();
    QUANTAP_NATIVE_EXPECT_EQ(snap.doneTicket, volCmd.token);
    QUANTAP_NATIVE_EXPECT_EQ(loop.dac().nextDueNs(), UINT64_MAX);
    quantap_dac_deadline_release(dl);
}

void testControlLoopCoalescedWakeStress() {
    QuantapControl* ctrl = quantap_control_create(quantapControlModeThreaded, quantapControlClockSteady);
    QUANTAP_NATIVE_EXPECT(ctrl != nullptr);

    std::atomic<int> ranCount{0};
    auto fn = [](void* raw) -> int32_t {
        static_cast<std::atomic<int>*>(raw)->fetch_add(1, std::memory_order_relaxed);
        return 0;
    };
    constexpr int kThreads = 4;
    constexpr int kPerThread = 150;
    std::vector<std::thread> workers;
    workers.reserve(kThreads);
    for (int t = 0; t < kThreads; ++t) {
        workers.emplace_back([&] {
            for (int i = 0; i < kPerThread; ++i) {
                while (quantap_control_post_run_detached(ctrl, fn, &ranCount) == 0) {
                    std::this_thread::yield();
                }
            }
        });
    }
    for (auto& w : workers) w.join();

    const uint64_t deadline = quantap_wake_now_ns() + 2'000'000'000ULL;
    while (ranCount.load(std::memory_order_acquire) < kThreads * kPerThread && quantap_wake_now_ns() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    QUANTAP_NATIVE_EXPECT_EQ(ranCount.load(std::memory_order_acquire), kThreads * kPerThread);
    quantap_control_destroy(ctrl);
}

void testAudioDecoderPCMGuardAndPaddedStride() {
    char tmpl[] = "/tmp/quantap_pcm_audit_XXXXXX";
    const int fd = mkstemp(tmpl);
    QUANTAP_NATIVE_EXPECT(fd >= 0);
    std::FILE* f = fdopen(fd, "wb+");
    QUANTAP_NATIVE_EXPECT(f != nullptr);

    // 4 stereo frames of 24-bit LE with 8-byte blockAlign (6 sample bytes + 2 padding bytes).
    const std::array<int32_t, 8> expected24 = {
        0x123456, -0x234567, 0x7FFFFF, -0x800000, 0x000001, -0x000001, 0x000000, 0x345678};
    std::vector<uint8_t> padded(4 * 8, 0xEE);
    for (size_t fr = 0; fr < 4; ++fr) {
        uint8_t* p = padded.data() + fr * 8;
        quantap::pcm::storeBytes(p, expected24[fr * 2], 3);
        quantap::pcm::storeBytes(p + 3, expected24[fr * 2 + 1], 3);
    }
    QUANTAP_NATIVE_EXPECT_EQ(std::fwrite(padded.data(), 1, padded.size(), f), padded.size());
    std::fflush(f);

    quantap::file::AudioFileInfo info{};
    info.sampleRate = 48000;
    info.bitsPerSample = 24;
    info.channels = 2;
    info.totalFrames = 4;

    // Malformed blockAlign < ch * bytesPerSample must return 0 safely.
    {
        std::FILE* badF = std::fopen(tmpl, "rb");
        QUANTAP_NATIVE_EXPECT(badF != nullptr);
        quantap::file::PCMFileDecoder badDec(badF, info, {}, 0, 3, 4, true, false, 24);
        std::array<int32_t, 8> out{};
        QUANTAP_NATIVE_EXPECT_EQ(badDec.readFramesS32(out.data(), 4), uint64_t{0});
    }

    // Valid non-tight padded stride decodes identically via unpackPCMToLJ.
    {
        std::FILE* okF = std::fopen(tmpl, "rb");
        QUANTAP_NATIVE_EXPECT(okF != nullptr);
        quantap::file::PCMFileDecoder dec(okF, info, {}, 0, 3, 8, true, false, 24);
        std::array<int32_t, 8> out{};
        QUANTAP_NATIVE_EXPECT_EQ(dec.readFramesS32(out.data(), 4), uint64_t{4});
        for (size_t i = 0; i < 8; ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(out[i], static_cast<int32_t>(static_cast<uint32_t>(expected24[i]) << 8));
        }
    }
    std::fclose(f);
    unlink(tmpl);
}

void testNeonPeakS16Precision24BitAndFloat32Unpack() {
    // 16-bit NEON abs-peak including INT16_MIN (-32768).
    alignas(16) const int16_t s16Vals[8] = {0, -1, 32767, -32768, 1234, -2345, 500, -500};
    uint16x8_t acc = vdupq_n_u16(0);
    acc = quantap::pcm::accumulateAbsPeakS16x8(acc, vld1q_s16(s16Vals));
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::horizontalPeakU16x8(acc), 32768);

    // hasPrecisionBelowBits early-exit across boundary indices.
    for (int bps : {3, 4}) {
        const size_t n = 97;
        std::vector<uint8_t> buf(n * static_cast<size_t>(bps), 0);
        QUANTAP_NATIVE_EXPECT(!quantap::pcm::hasPrecisionBelowBits(buf.data(), n, bps, 16));
        for (size_t idx : {size_t{0}, size_t{15}, size_t{16}, size_t{31}, size_t{32}, n - 1}) {
            std::fill(buf.begin(), buf.end(), 0);
            buf[idx * static_cast<size_t>(bps)] = 0x01;
            QUANTAP_NATIVE_EXPECT(quantap::pcm::hasPrecisionBelowBits(buf.data(), n, bps, 16));
            if (bps == 4) {
                QUANTAP_NATIVE_EXPECT(quantap::pcm::hasPrecisionBelowBits(buf.data(), n, bps, 24));
            }
        }
    }

    // 24-bit single-shift sign-extend load/store round-trip at all extremes.
    const std::array<int32_t, 4> planarIn = {-8388608, -1, 1, 8388607};
    std::array<uint8_t, 12> planarBytes{};
    storePlanarInt24x4(planarBytes.data(), vld1q_s32(planarIn.data()));
    int32_t planarOut[4] = {};
    vst1q_s32(planarOut, loadPlanarInt24x4(planarBytes.data()));
    for (int i = 0; i < 4; ++i) QUANTAP_NATIVE_EXPECT_EQ(planarOut[i], planarIn[i]);

    std::array<uint8_t, 24> stereoBytes{};
    for (int i = 0; i < 4; ++i) {
        quantap::pcm::storeBytes(stereoBytes.data() + i * 6, planarIn[i], 3);
        quantap::pcm::storeBytes(stereoBytes.data() + i * 6 + 3, planarIn[3 - i], 3);
    }
    const QuantapStereoInt24x4 stereo = loadStereoInt24x4(stereoBytes.data());
    int32_t lOut[4] = {}, rOut[4] = {};
    vst1q_s32(lOut, stereo.left);
    vst1q_s32(rOut, stereo.right);
    for (int i = 0; i < 4; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(lOut[i], planarIn[i]);
        QUANTAP_NATIVE_EXPECT_EQ(rOut[i], planarIn[3 - i]);
    }

    // Branchless Float32 NEON unpackPCMToLJ against exact scalar semantics.
    const std::array<float, 10> fIn = {
        std::numeric_limits<float>::quiet_NaN(),
        std::numeric_limits<float>::infinity(),
        -std::numeric_limits<float>::infinity(),
        -2.0f, -1.0f, -0.5f, 0.0f, 0.5f, 1.0f, 2.0f};
    std::array<int32_t, 10> ljOut{};
    quantap::pcm::unpackPCMToLJ(reinterpret_cast<const uint8_t*>(fIn.data()), fIn.size(), 4, true, true, ljOut.data());
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[0], 0);
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[1], 0);
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[2], 0);
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[3], std::numeric_limits<int32_t>::min());
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[4], std::numeric_limits<int32_t>::min());
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[5], -1073741824);
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[6], 0);
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[7], 1073741824);
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[8], std::numeric_limits<int32_t>::max());
    QUANTAP_NATIVE_EXPECT_EQ(ljOut[9], std::numeric_limits<int32_t>::max());
}

void testWidenPipe16FillFloatBalanceAndRestoreExact() {
    // widenPipe16 direct NEON stores (16 -> 24 and 16 -> 32, interleaved & planar).
    constexpr int kN = 17;
    std::array<int16_t, kN * 2> src16{};
    for (int i = 0; i < kN; ++i) {
        src16[i * 2] = (i == 3) ? std::numeric_limits<int16_t>::min() : static_cast<int16_t>(i * 1000 - 8000);
        src16[i * 2 + 1] = static_cast<int16_t>(16000 - i * 1500);
    }
    Dither dither{};
    std::vector<int32_t> out32(kN * 2, 0);
    AudioBufferList abl{};
    abl.mNumberBuffers = 1;
    abl.mBuffers[0].mNumberChannels = 2;
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(out32.size() * sizeof(int32_t));
    abl.mBuffers[0].mData = out32.data();
    const Peaks p16 = fillInteger(
        &abl, reinterpret_cast<const uint8_t*>(src16.data()), kN, kN, 2, 2, 4, 32, 1, 1.0f, 1.0f, dither);
    QUANTAP_NATIVE_EXPECT(p16.l >= 0.9999f);
    for (int i = 0; i < kN * 2; ++i) {
        QUANTAP_NATIVE_EXPECT_EQ(out32[i], static_cast<int32_t>(static_cast<uint32_t>(src16[i]) << 16));
    }

    // fillFloat static & ramping non-unity balance matches scalar reference.
    std::vector<float> fInterleaved(kN * 2, 0.0f);
    abl.mBuffers[0].mDataByteSize = static_cast<UInt32>(fInterleaved.size() * sizeof(float));
    abl.mBuffers[0].mData = fInterleaved.data();
    (void)fillFloat(
        &abl, reinterpret_cast<const uint8_t*>(src16.data()), kN, kN, 2, 2, 0.5f, 1.0f, 0.25, 0.75, 1.0, 0.5);
    for (int i = 0; i < kN; ++i) {
        const double t = static_cast<double>(i + 1) / static_cast<double>(kN);
        const double g = (0.5 + 0.5 * t) / 32768.0;
        const double pL = 0.25 + 0.5 * t;
        const double pR = 1.0 - 0.5 * t;
        QUANTAP_NATIVE_EXPECT(std::fabs(fInterleaved[i * 2] - static_cast<float>(src16[i * 2] * g * pL)) < 1e-5f);
        QUANTAP_NATIVE_EXPECT(std::fabs(fInterleaved[i * 2 + 1] - static_cast<float>(src16[i * 2 + 1] * g * pR)) < 1e-5f);
    }

    // Fused packStridedFloat with restoreExact=true preserves +1.0f -> 0x7FFF00 and scrubs NaN.
    const QuantapSRCGrid grid = quantap_src_grid_of(3);
    const std::array<float, 4> fl = {1.0f, -1.0f, 0.5f, std::numeric_limits<float>::quiet_NaN()};
    const std::array<float, 4> fr = {0.25f, -0.5f, 1.0f, 0.0f};
    std::array<uint8_t, 4 * 6> packed{};
    uint32_t st = 0x12345678u;
    double prevL = 0.0, prevR = 0.0;
    quantap::dither_pack::packStridedFloat(
        &st, &prevL, &prevR, fl.data(), 1, fr.data(), 1, 4, grid, 3, false, packed.data(), true);
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(packed.data(), 3), 8388352);         // +1.0f -> 32767<<8
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(packed.data() + 6, 3), -8388608);    // -1.0f
    QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(packed.data() + 12, 3), 4194304);    // 0.5f exact
    QUANTAP_NATIVE_EXPECT(std::abs(quantap::pcm::loadNative(packed.data() + 18, 3)) <= 2); // NaN scrubbed
}

void testDSPQuantizerCrossfeedHPSSDetectorAndDSD() {
    // Psycho16Shaper NaN scrub + quantap_dsp_pack_hold_words INT32_MIN.
    QuantapDSPQuantizerState* q = quantap_dsp_quantizer_create(0xCAFEBABEu);
    QUANTAP_NATIVE_EXPECT(q != nullptr);
    quantap_dsp_quantizer_state_set_format(q, 16, 44100.0);
    quantap_dsp_quantizer_state_set_dither(q, quantapDitherModePsychoacoustic);
    const int16_t nanOut = quantap_dsp_quantizer_state_quantize16(q, std::numeric_limits<double>::quiet_NaN(), 0);
    QUANTAP_NATIVE_EXPECT_EQ(nanOut, int16_t{0});
    quantap_dsp_quantizer_state_destroy(q);

    const std::array<int32_t, 8> holdWords = {
        std::numeric_limits<int32_t>::min(), 0x7FFFFF00, -0x00010000, 0x00020000,
        0x10000000, -0x20000000, 0x00000000, 0x7FFFFFFF};
    std::array<uint8_t, 4 * 2 * 2 * 4> held32{};
    float holdPeakL = 0.0f, holdPeakR = 0.0f;
    quantap_dsp_pack_hold_words(holdWords.data(), 4, 2, 32, held32.data(), &holdPeakL, &holdPeakR);
    QUANTAP_NATIVE_EXPECT(holdPeakL >= 0.9999f);
    int32_t firstHeld[4] = {};
    std::memcpy(firstHeld, held32.data(), sizeof(firstHeld));
    QUANTAP_NATIVE_EXPECT_EQ(firstHeld[0], holdWords[0]);
    QUANTAP_NATIVE_EXPECT_EQ(firstHeld[1], holdWords[1]);
    QUANTAP_NATIVE_EXPECT_EQ(firstHeld[2], holdWords[0]);
    QUANTAP_NATIVE_EXPECT_EQ(firstHeld[3], holdWords[1]);

    // Crossfeed: NaN propagation + -0.0 sign preservation on mono pass-through.
    QuantapCrossfeed xf{};
    quantap_crossfeed_prepare(&xf, 48000.0);
    quantap_crossfeed_request(&xf, quantapCrossfeedNatural);
    std::array<double, 16> xfL{};
    std::array<double, 16> xfR{};
    xfL.fill(-0.0);
    xfR.fill(-0.0);
    quantap_crossfeed_process(&xf, xfL.data(), xfR.data(), 16);
    QUANTAP_NATIVE_EXPECT(std::signbit(xfL[0]));
    xfL[4] = std::numeric_limits<double>::quiet_NaN();
    quantap_crossfeed_process(&xf, xfL.data(), xfR.data(), 16);
    QUANTAP_NATIVE_EXPECT(std::isnan(xfL[4]));

    // HPSS hop sanitize scrubs NaN/Inf/huge values.
    HPSSDSP hpss(256);
    std::vector<double> hIn(256, 0.25);
    hIn[10] = std::numeric_limits<double>::quiet_NaN();
    hIn[20] = std::numeric_limits<double>::infinity();
    hIn[30] = -2.0e6;
    std::vector<double> harm(256, 0.0), perc(256, 0.0), mix(256, 0.0);
    hpss.split(hIn.data(), 256, harm.data(), perc.data(), mix.data());
    for (int i = 0; i < 256; ++i) {
        QUANTAP_NATIVE_EXPECT(std::isfinite(harm[i]) && std::isfinite(perc[i]) && std::isfinite(mix[i]));
    }

    // Detector cached coefficients across rate changes + non-finite fallback.
    Detector det{};
    std::vector<double> dL(64, 0.1), dR(64, 0.1), dMix(64, 0.0);
    det.process(dL.data(), dR.data(), 64, 48000.0, dMix.data());
    QUANTAP_NATIVE_EXPECT_EQ(det.cachedSR, 48000.0);
    dL[5] = std::numeric_limits<double>::quiet_NaN();
    det.process(dL.data(), dR.data(), 64, 96000.0, dMix.data());
    QUANTAP_NATIVE_EXPECT_EQ(det.cachedSR, 96000.0);
    for (double v : dMix) QUANTAP_NATIVE_EXPECT(std::isfinite(v) && v >= 0.0 && v <= 1.0);

    // DSDDecimator Accelerate minimum-phase + NEON 24-bit quantize.
    quantap::file::DSDDecimator dec(2822400u, 32u, 2u, -30000, 6);
    QUANTAP_NATIVE_EXPECT(dec.minimumPhase());
    std::array<uint8_t, 64> dsdL{};
    std::array<uint8_t, 64> dsdR{};
    dsdL.fill(0xAAu);
    dsdR.fill(0x55u);
    std::array<int32_t, 16 * 2> pcmOut{};
    dec.processStereoBlock(dsdL.data(), dsdR.data(), 16, pcmOut.data());
    for (int32_t s : pcmOut) {
        QUANTAP_NATIVE_EXPECT((static_cast<uint32_t>(s) & 0xFFu) == 0u);
    }
}

void testHALMuteRampAlignmentAndWakeConcurrency() {
    // Probe 1: Hardware-volume DAC with no CoreAudio mute property (kAudioHardwareUnknownPropertyError)
    // must keep status == 0 and publish *outDb, while genuine HAL errors still fail.
    {
        struct UnknownMuteHAL final : quantap::control::HALPort {
            QuantapVolumeTargets targets{};
            int32_t muteGetStatus = static_cast<int32_t>(kAudioHardwareUnknownPropertyError);
            float storedDb = -12.0f;
            int32_t nominalRate(uint32_t, double*) override { return 0; }
            int32_t setNominalRate(uint32_t, double) override { return 0; }
            int32_t deviceIds(uint32_t*, uint32_t, uint32_t* outCount) override {
                if (outCount) *outCount = 0;
                return 0;
            }
            int32_t transportType(uint32_t, uint32_t*) override { return 0; }
            int32_t defaultDevice(uint32_t, uint32_t*) override { return -1; }
            int32_t setDefaultDevice(uint32_t, uint32_t) override { return 0; }
            int32_t deviceUID(uint32_t, char*, uint32_t) override { return -1; }
            int32_t deviceForUID(const char*, uint32_t*) override { return -1; }
            int32_t bufferFrameSize(uint32_t, uint32_t*) override { return 0; }
            int32_t setBufferFrameSize(uint32_t, uint32_t) override { return 0; }
            int32_t tapSourceSnapshot(uint32_t, const QuantapMixClockRoute&, QuantapTapSourceSnapshot*) override {
                return 0;
            }
            int32_t volumeTargets(uint32_t, QuantapVolumeTargets* out) override {
                if (out) *out = targets;
                return 0;
            }
            int32_t getFloat(uint32_t, uint32_t, uint32_t, uint32_t, float* out) override {
                if (out) *out = storedDb;
                return 0;
            }
            int32_t setFloat(uint32_t, uint32_t, uint32_t, uint32_t, float value) override {
                storedDb = value;
                return 0;
            }
            int32_t getU32(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t*) override { return muteGetStatus; }
            int32_t setU32(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) override { return 0; }
            void watchControlList(uint32_t, std::atomic<int32_t>*) override {}
            void watchVolume(const QuantapVolumeTargets&, std::atomic<int32_t>*, void (*)(void*), void*) override {}
            void unwatchVolume() override {}
            int32_t deviceLatencyFrames(uint32_t, uint32_t* out) override {
                if (out) *out = 0;
                return 0;
            }
        } hal;
        hal.targets.volumeCount = 1;
        hal.targets.volume[0].object = 77;
        hal.targets.volume[0].scope = kAudioDevicePropertyScopeOutput;
        hal.targets.volume[0].element = 0;
        hal.targets.volume[0].dbSel = kAudioDevicePropertyVolumeDecibels;
        quantap::control::DeviceVolumeControl vol(hal);
        vol.setDevice(1);
        float outDb = 99.0f;
        const int32_t stUnknown = vol.applyVolume(0.5, true, -60.0f, 0.0f, &outDb);
        QUANTAP_NATIVE_EXPECT_EQ(stUnknown, 0);
        QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(outDb, quantap_volume_decibels(0.5, -60.0f, 0.0f, 0.1f));

        // Genuine HAL error on mute get must still fail and leave outDb untouched.
        hal.muteGetStatus = static_cast<int32_t>(kAudioHardwareNotRunningError);
        float untouchedDb = 88.0f;
        const int32_t stErr = vol.applyVolume(0.5, true, -60.0f, 0.0f, &untouchedDb);
        QUANTAP_NATIVE_EXPECT_EQ(stErr, static_cast<int32_t>(kAudioHardwareNotRunningError));
        QUANTAP_NATIVE_EXPECT_NEAR_FLOAT(untouchedDb, 88.0f);
    }

    // Probe 2: Ramp endpoint accuracy when n * (1.0 / n) != 1.0 (e.g. n = 49, 196 = 4 * 49).
    {
        struct StereoABL {
            UInt32 mNumberBuffers;
            AudioBuffer mBuffers[2];
        };
        constexpr int kN = 196;
        std::vector<int32_t> src32(kN * 2, std::numeric_limits<int32_t>::max());
        std::vector<float> outL(kN, 1.0f), outR(kN, 1.0f);
        StereoABL stereoABL{};
        stereoABL.mNumberBuffers = 2;
        stereoABL.mBuffers[0].mNumberChannels = 1;
        stereoABL.mBuffers[0].mDataByteSize = static_cast<UInt32>(outL.size() * sizeof(float));
        stereoABL.mBuffers[0].mData = outL.data();
        stereoABL.mBuffers[1].mNumberChannels = 1;
        stereoABL.mBuffers[1].mDataByteSize = static_cast<UInt32>(outR.size() * sizeof(float));
        stereoABL.mBuffers[1].mData = outR.data();
        auto* abl = reinterpret_cast<AudioBufferList*>(&stereoABL);
        (void)fillFloat(
            abl, reinterpret_cast<const uint8_t*>(src32.data()), kN, kN, 4, 2, 1.0f, 0.0f);
        QUANTAP_NATIVE_EXPECT_EQ(outL[kN - 1], 0.0f);
        QUANTAP_NATIVE_EXPECT_EQ(outR[kN - 1], 0.0f);
        // Trailing frames past ramp end (got = 52 > rampFrames = 49) must also be exact 0.0f.
        std::vector<int32_t> src52(52 * 2, std::numeric_limits<int32_t>::max());
        std::vector<float> outL52(52, 1.0f), outR52(52, 1.0f);
        int32_t pL = 0, pR = 0;
        const fill_float_ramp::PanSpan pan{};
        fill_float_ramp::rampPlanarStereo(
            outL52.data(), outR52.data(), reinterpret_cast<const uint8_t*>(src52.data()),
            52, 49, 4, 1.0, 0.0, 1.0 / 2147483648.0, pan, pL, pR);
        for (int i = 48; i < 52; ++i) {
            QUANTAP_NATIVE_EXPECT_EQ(outL52[i], 0.0f);
            QUANTAP_NATIVE_EXPECT_EQ(outR52[i], 0.0f);
        }
    }

    // Probe 3: Unaligned uint8_t* destinations in NEON 32-bit quantizer, pack_hold_words (copies == 1),
    // and tryUnityWidenPipe16 must not trigger UBSan misaligned stores across 1/2/3/5/9-frame counts.
    {
        QuantapDSPQuantizerState* q = quantap_dsp_quantizer_create(0x13572468u);
        QUANTAP_NATIVE_EXPECT(q != nullptr);
        quantap_dsp_quantizer_state_set_format(q, 32, 48000.0);
        quantap_dsp_quantizer_state_set_dither(q, quantapDitherModeTruncate);
        const std::array<double, 9> inL = {0.0, 0.25, -0.25, 0.5, -0.5, 0.75, -0.75, 1.0, -1.0};
        const std::array<double, 9> inR = {-1.0, 1.0, -0.75, 0.75, -0.5, 0.5, -0.25, 0.25, 0.0};
        std::vector<uint8_t> rawDest(9 * 8 + 16, 0);
        uint8_t* unaligned = rawDest.data() + 1;
        for (int count : {1, 2, 3, 5, 6, 9}) {
            float pL = 0.0f, pR = 0.0f;
            quantap_dsp_quantizer_state_pack_stereo32(q, inL.data(), inR.data(), count, unaligned, &pL, &pR);
            int32_t w0 = 0;
            std::memcpy(&w0, unaligned, 4);
            QUANTAP_NATIVE_EXPECT_EQ(w0, 0);
        }
        quantap_dsp_quantizer_state_destroy(q);

        // quantap_dsp_pack_hold_words copies == 1 fast path (both 32-bit and 24-bit, unaligned dest).
        const std::array<int32_t, 10> holdIn = {
            std::numeric_limits<int32_t>::min(), 0x7FFFFF00, -0x00123400, 0x00456700,
            0x10203000, -0x20304000, 0x00000100, -0x00000100, 0x7FFFFFFF, -0x7FFFFFFF};
        std::vector<uint8_t> holdBuf(5 * 8 + 16, 0);
        float hpL = 0.0f, hpR = 0.0f;
        quantap_dsp_pack_hold_words(holdIn.data(), 5, 1, 32, holdBuf.data() + 1, &hpL, &hpR);
        QUANTAP_NATIVE_EXPECT(hpL >= 0.9999f);
        int32_t got0 = 0, got9 = 0;
        std::memcpy(&got0, holdBuf.data() + 1, 4);
        std::memcpy(&got9, holdBuf.data() + 1 + 9 * 4, 4);
        QUANTAP_NATIVE_EXPECT_EQ(got0, holdIn[0]);
        QUANTAP_NATIVE_EXPECT_EQ(got9, holdIn[9]);

        std::vector<uint8_t> holdBuf24(5 * 6 + 16, 0);
        quantap_dsp_pack_hold_words(holdIn.data(), 5, 1, 24, holdBuf24.data() + 1, &hpL, &hpR);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(holdBuf24.data() + 1, 3), holdIn[0] >> 8);
        QUANTAP_NATIVE_EXPECT_EQ(quantap::pcm::loadNative(holdBuf24.data() + 1 + 27, 3), holdIn[9] >> 8);

        // tryUnityWidenPipe16Planar & Interleaved with unaligned uint8_t* and containerBytes == 4.
        std::array<int16_t, 9 * 2> s16{};
        for (int i = 0; i < 9; ++i) {
            s16[i * 2] = static_cast<int16_t>(i * 1000 - 4000);
            s16[i * 2 + 1] = static_cast<int16_t>(3000 - i * 900);
        }
        std::vector<uint8_t> pLBuf(9 * 4 + 16, 0), pRBuf(9 * 4 + 16, 0), iBuf(9 * 8 + 16, 0);
        int32_t wPeakL = 0, wPeakR = 0;
        QUANTAP_NATIVE_EXPECT(tryUnityWidenPipe16Planar(
            reinterpret_cast<const uint8_t*>(s16.data()), pLBuf.data() + 1, pRBuf.data() + 1, 9, 4, 16, wPeakL, wPeakR));
        QUANTAP_NATIVE_EXPECT(tryUnityWidenPipe16Interleaved(
            reinterpret_cast<const uint8_t*>(s16.data()), iBuf.data() + 1, 9, 4, 16, wPeakL, wPeakR));
        int32_t chkL = 0, chkR = 0;
        std::memcpy(&chkL, iBuf.data() + 1 + 8 * 8, 4);
        std::memcpy(&chkR, iBuf.data() + 1 + 8 * 8 + 4, 4);
        QUANTAP_NATIVE_EXPECT_EQ(chkL, static_cast<int32_t>(static_cast<uint32_t>(s16[16]) << 16));
        QUANTAP_NATIVE_EXPECT_EQ(chkR, static_cast<int32_t>(static_cast<uint32_t>(s16[17]) << 16));
    }

    // Probe 4: clampBufferFramesToRange handles huge/extreme driver bounds without UB.
    {
        const uint32_t huge = quantap::dacprog::clampBufferFramesToRange(512, 1e18, 2e18);
        QUANTAP_NATIVE_EXPECT_EQ(huge, std::numeric_limits<uint32_t>::max());
        const uint32_t hugeHi = quantap::dacprog::clampBufferFramesToRange(512, 64.0, 1e18);
        QUANTAP_NATIVE_EXPECT_EQ(hugeHi, 512u);
    }

    // Probe 5: Dekker wake stress across PCMFanoutRT start/stop/wipe-barrier and TapPath sideWake.
    {
        LockFreePCMRingBuffer src(16384);
        LockFreePCMRingBuffer http(16384);
        QuantapFanout* fan = quantap_fanout_create(&src, &http);
        QUANTAP_NATIVE_EXPECT(fan != nullptr);
        quantap_fanout_set_format(fan, 4, 64, 0.001);
        std::atomic<bool> stopFeed{false};
        std::thread feeder([&] {
            std::array<uint8_t, 256> chunk{};
            chunk.fill(0x2A);
            while (!stopFeed.load(std::memory_order_acquire)) {
                (void)src.writeDropOldest(chunk.data(), chunk.size(), 4, 8192);
                (void)http.drop(http.availableBytes());
            }
        });
        for (int iter = 0; iter < 40; ++iter) {
            quantap_fanout_start(fan);
            quantap_fanout_begin_wipe_barrier(fan);
            src.wipe();
            quantap_fanout_end_wipe_barrier(fan);
            quantap_fanout_stop(fan);
        }
        stopFeed.store(true, std::memory_order_release);
        feeder.join();
        quantap_fanout_destroy(fan);

        QuantapTapPath* path = quantap_tap_path_create();
        QUANTAP_NATIVE_EXPECT(path != nullptr);
        for (int iter = 0; iter < 200; ++iter) {
            postSideHunt(path, iter & 1);
        }
        quantap_tap_path_wait_side(path);
        QUANTAP_NATIVE_EXPECT(path->sideSeen.load(std::memory_order_acquire) >= path->sideSeq.load(std::memory_order_acquire));
        quantap_tap_path_destroy(path);
    }
}

} // namespace

QUANTAP_NATIVE_TEST_VOID(RealtimePathAndNeonPolicyTests) {
    testSignpostOptInAndSingleStageTiming();
    testFTZScopeExactFPCRSaveAndRestore();
    testRingFinishReadVsDropAndDekkerWake();
    testDACDeadlinePeakLatchConcurrencyOversizeAndUnbind();
    testDACControlHardwareMuteTicketAndDeviceVolumeAnyMuted();
    testControlLoopCoalescedWakeStress();
    testAudioDecoderPCMGuardAndPaddedStride();
    testNeonPeakS16Precision24BitAndFloat32Unpack();
    testWidenPipe16FillFloatBalanceAndRestoreExact();
    testDSPQuantizerCrossfeedHPSSDetectorAndDSD();
    testHALMuteRampAlignmentAndWakeConcurrency();
}
