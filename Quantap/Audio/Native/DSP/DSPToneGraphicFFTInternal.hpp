#pragma once

#include "DSPToneEQ.h"

#include <Accelerate/Accelerate.h>
#include <algorithm>
#include <cstring>
#include <vector>

struct ChannelFFT {
    FFTSetupD setup = nullptr;
    std::vector<double> padded;
    std::vector<double> specRe;
    std::vector<double> specIm;
    std::vector<double> fdlRe;
    std::vector<double> fdlIm;
    std::vector<double> partInput;
    int fdlHead = 0;
    int partFill = 0;
};

struct QuantapDSPToneGraphicFFT {
    int taps = 0;
    int block = 0;
    int log2n = 0;
    int n = 0;
    int half = 0;
    bool partitioned = false;
    int numParts = 1;
    ChannelFFT channel[2];
    std::vector<double> kernelRe;
    std::vector<double> kernelIm;
    std::vector<double> tailL;
    std::vector<double> tailR;
    double gain = 1.0;

    QuantapDSPToneGraphicFFT() = default;
    QuantapDSPToneGraphicFFT(const QuantapDSPToneGraphicFFT&) = delete;
    QuantapDSPToneGraphicFFT& operator=(const QuantapDSPToneGraphicFFT&) = delete;

    ~QuantapDSPToneGraphicFFT() {
        for (ChannelFFT& lane : channel) {
            if (lane.setup != nullptr) vDSP_destroy_fftsetupD(lane.setup);
        }
    }

    ChannelFFT& laneFor(int which) {
        if (which != 0 && channel[1].setup != nullptr) return channel[1];
        return channel[0];
    }

    /// Kernel spectrum with 1 / (4N) folded in (see `quantap_dsp_tone_graphic_fft_load`).
    void loadKernel(const double* ir) {
        gain = ir[0];
        if (taps == 1) return;
        ChannelFFT& lane = channel[0];
        const double scale = 1.0 / (4.0 * static_cast<double>(n));
        if (partitioned) {
            for (int p = 0; p < numParts; ++p) {
                const int start = p * block;
                const int copyN = std::max(0, std::min(block, taps - start));
                std::fill(lane.padded.begin(), lane.padded.end(), 0.0);
                if (copyN > 0) {
                    std::memcpy(lane.padded.data(), ir + start, static_cast<size_t>(copyN) * sizeof(double));
                }
                const size_t kOff = static_cast<size_t>(p) * static_cast<size_t>(half);
                DSPDoubleSplitComplex k{kernelRe.data() + kOff, kernelIm.data() + kOff};
                vDSP_ctozD(
                    reinterpret_cast<const DSPDoubleComplex*>(lane.padded.data()),
                    2,
                    &k,
                    1,
                    static_cast<vDSP_Length>(half));
                vDSP_fft_zripD(lane.setup, &k, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);
                vDSP_vsmulD(k.realp, 1, &scale, k.realp, 1, static_cast<vDSP_Length>(half));
                vDSP_vsmulD(k.imagp, 1, &scale, k.imagp, 1, static_cast<vDSP_Length>(half));
            }
            return;
        }
        std::fill(lane.padded.begin(), lane.padded.end(), 0.0);
        std::memcpy(lane.padded.data(), ir, static_cast<size_t>(taps) * sizeof(double));
        DSPDoubleSplitComplex k{kernelRe.data(), kernelIm.data()};
        vDSP_ctozD(
            reinterpret_cast<const DSPDoubleComplex*>(lane.padded.data()),
            2,
            &k,
            1,
            static_cast<vDSP_Length>(half));
        vDSP_fft_zripD(lane.setup, &k, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);
        vDSP_vsmulD(kernelRe.data(), 1, &scale, kernelRe.data(), 1, static_cast<vDSP_Length>(half));
        vDSP_vsmulD(kernelIm.data(), 1, &scale, kernelIm.data(), 1, static_cast<vDSP_Length>(half));
    }

    void reset() {
        std::fill(tailL.begin(), tailL.end(), 0.0);
        std::fill(tailR.begin(), tailR.end(), 0.0);
        if (partitioned) {
            for (ChannelFFT& lane : channel) {
                std::fill(lane.fdlRe.begin(), lane.fdlRe.end(), 0.0);
                std::fill(lane.fdlIm.begin(), lane.fdlIm.end(), 0.0);
                std::fill(lane.partInput.begin(), lane.partInput.end(), 0.0);
                lane.fdlHead = 0;
                lane.partFill = 0;
            }
        }
    }

    void accumulateParts(
        ChannelFFT& lane,
        const DSPDoubleSplitComplex& s0,
        int baseHead,
        DSPDoubleSplitComplex& acc) const {
        constexpr int kTile = 2048;
        DSPDoubleSplitComplex k0{
            const_cast<double*>(kernelRe.data()),
            const_cast<double*>(kernelIm.data())};
        double dc = s0.realp[0] * k0.realp[0];
        double nyq = s0.imagp[0] * k0.imagp[0];
        for (int b = 0; b < half; b += kTile) {
            const vDSP_Length vLen = static_cast<vDSP_Length>(std::min(kTile, half - b));
            DSPDoubleSplitComplex s0Tile{s0.realp + b, s0.imagp + b};
            DSPDoubleSplitComplex k0Tile{k0.realp + b, k0.imagp + b};
            DSPDoubleSplitComplex accTile{acc.realp + b, acc.imagp + b};
            vDSP_zvmulD(&s0Tile, 1, &k0Tile, 1, &accTile, 1, vLen, 1);
            for (int p = 1; p < numParts; ++p) {
                int src = baseHead - (p - 1);
                while (src < 0) src += numParts;
                const size_t fOff = static_cast<size_t>(src) * static_cast<size_t>(half) + static_cast<size_t>(b);
                const size_t kOff = static_cast<size_t>(p) * static_cast<size_t>(half) + static_cast<size_t>(b);
                DSPDoubleSplitComplex fdl{lane.fdlRe.data() + fOff, lane.fdlIm.data() + fOff};
                DSPDoubleSplitComplex kp{
                    const_cast<double*>(kernelRe.data()) + kOff,
                    const_cast<double*>(kernelIm.data()) + kOff};
                if (b == 0) {
                    dc += fdl.realp[0] * kp.realp[0];
                    nyq += fdl.imagp[0] * kp.imagp[0];
                }
                vDSP_zvmaD(&fdl, 1, &kp, 1, &accTile, 1, &accTile, 1, vLen);
            }
        }
        acc.realp[0] = dc;
        acc.imagp[0] = nyq;
    }

    /// One chunk of `count ≤ block` frames of one channel, in place.
    void chunk(int which, double* x, int count) {
        ChannelFFT& lane = laneFor(which);
        double* tail = which == 0 ? tailL.data() : tailR.data();
        const size_t bytes = sizeof(double);
        if (partitioned) {
            DSPDoubleSplitComplex s{lane.specRe.data(), lane.specIm.data()};
            if (lane.partFill == 0 && count == block && (block & 1) == 0) {
                const int halfBlock = block / 2;
                const int nextHead = (lane.fdlHead + 1) % numParts;
                const size_t fOff = static_cast<size_t>(nextHead) * static_cast<size_t>(half);
                DSPDoubleSplitComplex fdlSlot{lane.fdlRe.data() + fOff, lane.fdlIm.data() + fOff};
                vDSP_ctozD(
                    reinterpret_cast<const DSPDoubleComplex*>(x),
                    2,
                    &fdlSlot,
                    1,
                    static_cast<vDSP_Length>(halfBlock));
                std::memset(fdlSlot.realp + halfBlock, 0, static_cast<size_t>(half - halfBlock) * bytes);
                std::memset(fdlSlot.imagp + halfBlock, 0, static_cast<size_t>(half - halfBlock) * bytes);
                vDSP_fft_zripD(lane.setup, &fdlSlot, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);
                accumulateParts(lane, fdlSlot, lane.fdlHead, s);
                lane.fdlHead = nextHead;
                vDSP_fft_zripD(lane.setup, &s, 1, static_cast<vDSP_Length>(log2n), FFT_INVERSE);
                int k = 0;
                for (; k + 1 < halfBlock; k += 2) {
                    const int j = k * 2;
                    const float64x2x2_t prev = vld2q_f64(tail + j);
                    const float64x2x2_t out = {{vaddq_f64(vld1q_f64(s.realp + k), prev.val[0]),
                                                vaddq_f64(vld1q_f64(s.imagp + k), prev.val[1])}};
                    vst2q_f64(x + j, out);
                    const float64x2x2_t nextTail = {{vld1q_f64(s.realp + halfBlock + k),
                                                     vld1q_f64(s.imagp + halfBlock + k)}};
                    vst2q_f64(tail + j, nextTail);
                }
                for (; k < halfBlock; ++k) {
                    const int j = k * 2;
                    x[j] = s.realp[k] + tail[j];
                    x[j + 1] = s.imagp[k] + tail[j + 1];
                    tail[j] = s.realp[halfBlock + k];
                    tail[j + 1] = s.imagp[halfBlock + k];
                }
                return;
            }
            int done = 0;
            while (done < count) {
                const int take = std::min(count - done, block - lane.partFill);
                std::memcpy(
                    lane.partInput.data() + lane.partFill,
                    x + done,
                    static_cast<size_t>(take) * bytes);
                vDSP_vclrD(
                    lane.partInput.data() + lane.partFill + take,
                    1,
                    static_cast<vDSP_Length>(n - (lane.partFill + take)));
                const int nextHead = (lane.fdlHead + 1) % numParts;
                const size_t fOff = static_cast<size_t>(nextHead) * static_cast<size_t>(half);
                DSPDoubleSplitComplex fdlSlot{lane.fdlRe.data() + fOff, lane.fdlIm.data() + fOff};
                vDSP_ctozD(
                    reinterpret_cast<const DSPDoubleComplex*>(lane.partInput.data()),
                    2,
                    &fdlSlot,
                    1,
                    static_cast<vDSP_Length>(half));
                vDSP_fft_zripD(lane.setup, &fdlSlot, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);
                accumulateParts(lane, fdlSlot, lane.fdlHead, s);
                vDSP_fft_zripD(lane.setup, &s, 1, static_cast<vDSP_Length>(log2n), FFT_INVERSE);
                const int startIdx = lane.partFill;
                const int endIdx = startIdx + take;
                int idx = startIdx;
                int dstIdx = done;
                if ((idx & 1) != 0 && idx < endIdx) {
                    x[dstIdx++] = s.imagp[idx >> 1] + tail[idx];
                    ++idx;
                }
                // Keep fused NEON unpack+add instead of vDSP_ztocD + vDSP_vaddD (avoids intermediate buffer pass).
                for (; idx + 4 <= endIdx; idx += 4, dstIdx += 4) {
                    const int k = idx >> 1;
                    const float64x2x2_t prev = vld2q_f64(tail + idx);
                    const float64x2x2_t out = {{vaddq_f64(vld1q_f64(s.realp + k), prev.val[0]),
                                                vaddq_f64(vld1q_f64(s.imagp + k), prev.val[1])}};
                    vst2q_f64(x + dstIdx, out);
                }
                for (; idx < endIdx; ++idx, ++dstIdx) {
                    const double val = (idx & 1) == 0 ? s.realp[idx >> 1] : s.imagp[idx >> 1];
                    x[dstIdx] = val + tail[idx];
                }
                lane.partFill += take;
                if (lane.partFill == block) {
                    lane.fdlHead = nextHead;
                    const int halfBlock = block / 2;
                    int k = 0;
                    for (; k + 1 < halfBlock; k += 2) {
                        const float64x2x2_t nextTail = {{vld1q_f64(s.realp + halfBlock + k),
                                                         vld1q_f64(s.imagp + halfBlock + k)}};
                        vst2q_f64(tail + static_cast<size_t>(k) * 2, nextTail);
                    }
                    for (; k < halfBlock; ++k) {
                        tail[k * 2] = s.realp[halfBlock + k];
                        tail[k * 2 + 1] = s.imagp[halfBlock + k];
                    }
                    if ((block & 1) != 0) {
                        tail[block - 1] = s.realp[halfBlock + (block >> 1)];
                    }
                    lane.partFill = 0;
                }
                done += take;
            }
            return;
        }
        const int histN = taps - 1;
        std::memcpy(lane.padded.data(), x, static_cast<size_t>(count) * bytes);
        vDSP_vclrD(lane.padded.data() + count, 1, static_cast<vDSP_Length>(n - count));
        DSPDoubleSplitComplex s{lane.specRe.data(), lane.specIm.data()};
        vDSP_ctozD(
            reinterpret_cast<const DSPDoubleComplex*>(lane.padded.data()),
            2,
            &s,
            1,
            static_cast<vDSP_Length>(half));
        vDSP_fft_zripD(lane.setup, &s, 1, static_cast<vDSP_Length>(log2n), FFT_FORWARD);
        // Bin 0 holds DC and Nyquist as two reals; zvmul would treat them as one pair.
        const double dc = s.realp[0] * kernelRe[0];
        const double nyq = s.imagp[0] * kernelIm[0];
        DSPDoubleSplitComplex k{kernelRe.data(), kernelIm.data()};
        vDSP_zvmulD(&s, 1, &k, 1, &s, 1, static_cast<vDSP_Length>(half), 1);
        s.realp[0] = dc;
        s.imagp[0] = nyq;
        vDSP_fft_zripD(lane.setup, &s, 1, static_cast<vDSP_Length>(log2n), FFT_INVERSE);
        // Fused split-complex unpack + overlap-add directly into x and tail (no lane.padded round-trip).
        auto unpackAdd = [&](int srcOffset, double* dst, int len) {
            int j = 0;
            int idx = srcOffset;
            if ((idx & 1) != 0 && j < len) {
                dst[j] += s.imagp[idx >> 1];
                ++j;
                ++idx;
            }
            for (; j + 4 <= len; j += 4, idx += 4) {
                const int kp = idx >> 1;
                const float64x2x2_t prev = vld2q_f64(dst + j);
                const float64x2x2_t out = {{vaddq_f64(prev.val[0], vld1q_f64(s.realp + kp)),
                                            vaddq_f64(prev.val[1], vld1q_f64(s.imagp + kp))}};
                vst2q_f64(dst + j, out);
            }
            for (; j < len; ++j, ++idx) {
                dst[j] += (idx & 1) == 0 ? s.realp[idx >> 1] : s.imagp[idx >> 1];
            }
        };
        auto unpackStore = [&](int srcOffset, double* dst, int len) {
            int j = 0;
            int idx = srcOffset;
            if ((idx & 1) != 0 && j < len) {
                dst[j] = s.imagp[idx >> 1];
                ++j;
                ++idx;
            }
            for (; j + 4 <= len; j += 4, idx += 4) {
                const int kp = idx >> 1;
                const float64x2x2_t out = {{vld1q_f64(s.realp + kp), vld1q_f64(s.imagp + kp)}};
                vst2q_f64(dst + j, out);
            }
            for (; j < len; ++j, ++idx) {
                dst[j] = (idx & 1) == 0 ? s.realp[idx >> 1] : s.imagp[idx >> 1];
            }
        };
        if (count >= histN) {
            for (int j = 0; j < histN; ++j) {
                x[j] = tail[j];
            }
            unpackAdd(0, x, histN);
            unpackStore(histN, x + histN, count - histN);
            unpackStore(count, tail, histN);
        } else {
            for (int j = 0; j < count; ++j) {
                x[j] = tail[j];
            }
            unpackAdd(0, x, count);
            const int keep = histN - count;
            std::memmove(tail, tail + count, static_cast<size_t>(keep) * bytes);
            unpackAdd(count, tail, keep);
            unpackStore(histN, tail + keep, count);
        }
    }

    void runMono(double* samples, int frames);
    void processOnCaller(double* left, double* right, int frames);
    void process(double* left, double* right, int frames);
};

bool graphicSerial();
bool rangesOverlap(const double* a, const double* b, int n);
bool graphicPost(QuantapDSPToneGraphicFFT* self, int kind, double* samples, int count);
void graphicWait();
void ensureFan();
