#include "MeterSyntheticBridge.h"

#include "AudioDeadlineShared.h"
#include "MixPlaybackBridge.h"
#include "QuantapPCMWord.hpp"

#include <Accelerate/Accelerate.h>
#include <AudioToolbox/AudioToolbox.h>
#include <arm_neon.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

constexpr struct MeterPolicyRow {
    double cadenceHz;
    int probeCap;
} kMeterPolicy = {120.0, 32};

float peakScale(int gridBits) {
    if (gridBits <= 16) return quantap::pcm::kInt16FullScaleF;
    if (gridBits >= 32) return quantap::pcm::kInt32FullScaleF;
    return quantap::pcm::kInt24FullScaleF;
}

int32_t readClient(
    const uint8_t* src,
    int index,
    int containerBytes,
    int bits,
    int alignedHigh) {
    const uint8_t* p = src + static_cast<size_t>(index) * static_cast<size_t>(containerBytes);
    return quantap::pcm::loadNativeGrid(p, containerBytes, bits, alignedHigh);
}

void accumulateSparsePeaks(
    float* peakL,
    float* peakR,
    int probes,
    int n,
    int ch,
    float scale,
    int planar,
    const uint8_t* left,
    const uint8_t* rightOrNull,
    int containerBytes,
    int bits,
    int alignedHigh) {
    auto sample = [&](int index) {
        return static_cast<float>(readClient(left, index, containerBytes, bits, alignedHigh)) / scale;
    };
    for (int probe = 0; probe < probes; ++probe) {
        const int i = std::min(n - 1, (probe * n) / probes);
        *peakL = std::max(*peakL, std::fabs(sample(planar ? i : i * ch)));
        if (planar && rightOrNull != nullptr) {
            const float r = std::fabs(
                static_cast<float>(readClient(rightOrNull, i, containerBytes, bits, alignedHigh)) / scale);
            *peakR = std::max(*peakR, r);
        } else if (ch > 1) {
            const float r = std::fabs(sample(i * ch + 1));
            *peakR = std::max(*peakR, r);
        } else {
            *peakR = *peakL;
        }
    }
}

bool layoutFromASBD(const AudioStreamBasicDescription& asbd, QuantapDACIntegerLayout* out) {
    if (out == nullptr) return false;
    if (asbd.mFormatID != 0 && asbd.mFormatID != kAudioFormatLinearPCM) return false;
    if ((asbd.mFormatFlags & kAudioFormatFlagIsFloat) != 0) return false;
    const int ch = static_cast<int>(asbd.mChannelsPerFrame);
    if (ch < 1) return false;
    const bool planar = (asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    const int container = planar ? static_cast<int>(asbd.mBytesPerFrame)
                                 : static_cast<int>(asbd.mBytesPerFrame) / ch;
    if (container < 2 || container > 4) return false;
    const int bitsPerChannel = static_cast<int>(asbd.mBitsPerChannel);
    if (bitsPerChannel < 16) return false;
    const int depth = bitsPerChannel >= 32 ? 32 : (bitsPerChannel >= 24 ? 24 : 16);
    const bool alignedHigh = (asbd.mFormatFlags & kAudioFormatFlagIsAlignedHigh) != 0 || (depth >= 24 && container == 4);
    const int payload = depth >= 32 ? 24 : depth;
    *out = QuantapDACIntegerLayout{
        planar ? 1 : 0,
        container,
        depth,
        payload,
        alignedHigh ? 1 : 0,
        ch,
    };
    return true;
}

} // namespace

int quantap_dac_integer_layout(
    const AudioStreamBasicDescription* asbd,
    QuantapDACIntegerLayout* out) {
    if (asbd == nullptr || out == nullptr) return 0;
    return layoutFromASBD(*asbd, out) ? 1 : 0;
}

int32_t quantap_dac_integer_sign_extend_24(int32_t v) {
    return signExtend24(v);
}

int32_t quantap_dac_integer_read_client(
    const uint8_t* src,
    int index,
    int containerBytes,
    int bits,
    int alignedHigh) {
    if (src == nullptr) return 0;
    return readClient(src, index, containerBytes, bits, alignedHigh);
}

int quantap_spectrum_pump_may_start_fft(int busy) { return busy ? 0 : 1; }
int quantap_spectrum_pump_shares_tap_vu(int laneIsTapVU) { return laneIsTapVU ? 1 : 0; }
double quantap_spectrum_pump_cadence_hz(void) { return kMeterPolicy.cadenceHz; }
int quantap_spectrum_enable_runs_fft(int enableOn) { return enableOn ? 1 : 0; }

static int spectrumHopAdvance(uint64_t last, uint64_t seq, int hopFrames, uint64_t* out) {
    if (seq == 0 || seq == last) return 0;
    if (last == 0 || seq < last) {
        if (out) *out = seq;
        return 1;
    }
    const uint64_t hop = static_cast<uint64_t>(std::max(hopFrames, 1));
    if ((seq - last) < hop) return 0;
    // Take every whole hop available so the cursor keeps up with the ring head
    // instead of falling one tick of audio behind per 120 Hz tick.
    if (out) *out = last + ((seq - last) / hop) * hop;
    return 1;
}

int quantap_spectrum_hop_should(uint64_t last, uint64_t seq, int hopFrames) {
    return spectrumHopAdvance(last, seq, hopFrames, nullptr);
}

int quantap_spectrum_hop_cursor(uint64_t last, uint64_t seq, int hopFrames, uint64_t* out) {
    return spectrumHopAdvance(last, seq, hopFrames, out);
}

int quantap_spectrum_meter_span_frames(uint64_t last, uint64_t seq, int copied) {
    if (copied <= 0) return 0;
    if (last == 0 || seq <= last) return copied;
    const uint64_t fresh = seq - last;
    return fresh >= static_cast<uint64_t>(copied) ? copied : static_cast<int>(fresh);
}

int quantap_spectrum_solo_may_append(
    int dspOn,
    int firFrames,
    int zohFrames,
    double firRate,
    double zohRate,
    uint64_t lastDSPSeq,
    uint64_t lastSoloSeq,
    int needFFT) {
    if (!dspOn) return 0;
    if (firFrames <= 0 || zohFrames <= 0) return 0;
    if (quantap_hal_rate_matches(firRate, zohRate) == 0) return 0;
    if (lastDSPSeq == 0 || lastDSPSeq == lastSoloSeq) return 0;
    if (needFFT <= 0) return 0;
    const int n = std::min(firFrames, zohFrames);
    return n >= needFFT ? 1 : 0;
}

int quantap_spectrum_solo_should_clear(int dspOn, uint64_t lastSoloSeq) {
    return (!dspOn && lastSoloSeq != 0) ? 1 : 0;
}

QuantapMeterPeaks quantap_meter_peaks(
    const uint8_t* leftOrInterleaved,
    const uint8_t* rightOrNull,
    int frames,
    int planar,
    int channels,
    int containerBytes,
    int bits,
    int alignedHigh) {
    QuantapMeterPeaks out{0.0f, 0.0f};
    const int n = std::max(frames, 0);
    if (n <= 0 || leftOrInterleaved == nullptr || containerBytes < 2) {
        return out;
    }
    const auto grid = quantap::pcm::gridFor(containerBytes, bits, alignedHigh != 0);
    const float scale = peakScale(grid.bits);
    const int probes = std::min(kMeterPolicy.probeCap, n);
    const int ch = std::max(channels, 1);
    float peakL = 0.0f;
    float peakR = 0.0f;
    accumulateSparsePeaks(
        &peakL,
        &peakR,
        probes,
        n,
        ch,
        scale,
        planar,
        leftOrInterleaved,
        rightOrNull,
        containerBytes,
        bits,
        alignedHigh);
    out.l = peakL;
    out.r = peakR;
    return out;
}

QuantapMeterPeaks quantap_meter_float_peaks(
    const float* leftOrInterleaved,
    const float* rightOrNull,
    int frames,
    int planar,
    int channels) {
    QuantapMeterPeaks out{0.0f, 0.0f};
    const int n = std::max(frames, 0);
    if (n <= 0 || leftOrInterleaved == nullptr) {
        return out;
    }
    const int ch = std::max(channels, 1);
    const vDSP_Length len = static_cast<vDSP_Length>(n);
    if (planar) {
        vDSP_maxmgv(leftOrInterleaved, 1, &out.l, len);
        if (ch > 1 && rightOrNull != nullptr) {
            vDSP_maxmgv(rightOrNull, 1, &out.r, len);
        } else {
            out.r = out.l;
        }
        return out;
    }
    if (ch == 2) {
        float32x4_t maxL = vdupq_n_f32(0.0f);
        float32x4_t maxR = vdupq_n_f32(0.0f);
        int i = 0;
        for (; i + 4 <= n; i += 4) {
            const float32x4x2_t s = vld2q_f32(leftOrInterleaved + static_cast<size_t>(i) * 2);
            maxL = vmaxq_f32(maxL, vabsq_f32(s.val[0]));
            maxR = vmaxq_f32(maxR, vabsq_f32(s.val[1]));
        }
        out.l = vmaxvq_f32(maxL);
        out.r = vmaxvq_f32(maxR);
        for (; i < n; ++i) {
            const float al = std::fabs(leftOrInterleaved[i * 2]);
            const float ar = std::fabs(leftOrInterleaved[i * 2 + 1]);
            if (al > out.l) out.l = al;
            if (ar > out.r) out.r = ar;
        }
        return out;
    }
    const vDSP_Stride stride = static_cast<vDSP_Stride>(ch);
    vDSP_maxmgv(leftOrInterleaved, stride, &out.l, len);
    if (ch > 1) {
        vDSP_maxmgv(leftOrInterleaved + 1, stride, &out.r, len);
    }
    return out;
}

void quantap_meter_copy_float(
    const float* src, int srcStride, float* dst, int dstStride, int count) {
    if (src == nullptr || dst == nullptr || count <= 0 || srcStride <= 0 || dstStride <= 0) {
        return;
    }
    if (srcStride == 1 && dstStride == 1) {
        std::memmove(dst, src, static_cast<size_t>(count) * sizeof(float));
        return;
    }
    if (srcStride == 2 && dstStride == 1) {
        int i = 0;
        for (; i + 4 <= count; i += 4) {
            vst1q_f32(dst + i, vld2q_f32(src + static_cast<size_t>(i) * 2).val[0]);
        }
        for (; i < count; ++i) dst[i] = src[i * 2];
        return;
    }
    if (srcStride == 1 && dstStride == 2) {
        int i = 0;
        for (; i + 4 <= count; i += 4) {
            const float32x4_t v = vld1q_f32(src + i);
            const float32x4x2_t prev = vld2q_f32(dst + static_cast<size_t>(i) * 2);
            const float32x4x2_t pair = {v, prev.val[1]};
            vst2q_f32(dst + static_cast<size_t>(i) * 2, pair);
        }
        for (; i < count; ++i) dst[i * 2] = src[i];
        return;
    }
    for (int i = 0; i < count; ++i) {
        dst[static_cast<size_t>(i) * static_cast<size_t>(dstStride)] =
            src[static_cast<size_t>(i) * static_cast<size_t>(srcStride)];
    }
}

void quantap_spectrum_solo_subtract_interleaved(
    const float* hold, const float* fir, float* dest, int sampleCount) {
    if (hold == nullptr || fir == nullptr || dest == nullptr || sampleCount <= 0) {
        return;
    }
    vDSP_vsub(fir, 1, hold, 1, dest, 1, static_cast<vDSP_Length>(sampleCount));
}

float quantap_dsp_meter_magnitude(float x) {
    if (!std::isfinite(x) || x <= 0.0f) return 0.0f;
    return x;
}

QuantapMeterPeaks quantap_dsp_meter_lane(int dspOn, float inputL, float inputR) {
    QuantapMeterPeaks out{0.0f, 0.0f};
    if (!dspOn) return out;
    out.l = quantap_dsp_meter_magnitude(inputL);
    out.r = quantap_dsp_meter_magnitude(inputR);
    return out;
}
