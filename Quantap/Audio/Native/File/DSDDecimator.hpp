#pragma once

#include "QuantapDither.hpp"
#include "QuantapPCMWord.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

#include <Accelerate/Accelerate.h>
#include <arm_neon.h>

namespace quantap::file {

inline constexpr uint8_t kDSDSilenceByte = 0x69u;
inline constexpr uint8_t kDSDSilenceByteRev = 0x96u;

inline double besselI0(double x) {
    const double t = 0.25 * x * x;
    double sum = 1.0;
    double term = 1.0;
    for (int k = 1; k < 200; ++k) {
        const double kd = static_cast<double>(k);
        term *= t / (kd * kd);
        sum += term;
        if (term <= sum * 1e-16) {
            break;
        }
    }
    return sum;
}

inline uint8_t reverseDSDBits(uint8_t b) {
    static const std::array<uint8_t, 256> kTable = [] {
        std::array<uint8_t, 256> t{};
        for (size_t i = 0; i < 256; ++i) {
            uint8_t v = static_cast<uint8_t>(i);
            uint8_t r = 0;
            for (int bit = 0; bit < 8; ++bit) {
                r = static_cast<uint8_t>((r << 1u) | (v & 1u));
                v = static_cast<uint8_t>(v >> 1u);
            }
            t[i] = r;
        }
        return t;
    }();
    return kTable[b];
}

inline void reverseDSDBitsBlock(uint8_t* dst, const uint8_t* src, size_t count) {
    size_t i = 0;
    for (; i + 16u <= count; i += 16u) {
        vst1q_u8(dst + i, vrbitq_u8(vld1q_u8(src + i)));
    }
    for (; i < count; ++i) {
        dst[i] = reverseDSDBits(src[i]);
    }
}

inline uint32_t dsdDecimationRatio(uint32_t dsdRate) {
    switch (dsdRate) {
    case 2822400u:
    case 3072000u:
    case 5644800u:
    case 6144000u:
        return 16u;
    case 11289600u:
    case 12288000u:
        return 32u;
    case 22579200u:
    case 24576000u:
        return 64u;
    default:
        return 0u;
    }
}

inline uint32_t dsdDoPCarrierRate(uint32_t dsdRate) {
    switch (dsdRate) {
    case 2822400u:
        return 176400u;
    case 3072000u:
        return 192000u;
    case 5644800u:
        return 352800u;
    case 6144000u:
        return 384000u;
    case 11289600u:
        return 705600u;
    case 12288000u:
        return 768000u;
    default:
        return 0u;
    }
}

inline const char* dsdCodecName(uint32_t dsdRate) {
    switch (dsdRate) {
    case 2822400u:
    case 3072000u:
        return "DSD64";
    case 5644800u:
    case 6144000u:
        return "DSD128";
    case 11289600u:
    case 12288000u:
        return "DSD256";
    case 22579200u:
    case 24576000u:
        return "DSD512";
    default:
        return "";
    }
}

/// Packs two MSB-first DSD bytes into a DoP 1.1 left-justified 24-bit word inside int32_t.
inline int32_t packDoP11Sample(uint8_t firstByte, uint8_t secondByte, bool markerToggle) {
    const uint32_t marker = markerToggle ? 0xFAu : 0x05u;
    const uint32_t word = (marker << 24u) |
                          (static_cast<uint32_t>(firstByte) << 16u) |
                          (static_cast<uint32_t>(secondByte) << 8u);
    return static_cast<int32_t>(word);
}

inline int32_t floatToLeftJustifiedS24(double sample) {
    const double clamped = std::clamp(sample, -1.0, 1.0);
    const int64_t q = std::llround(clamped * quantap::pcm::kInt24MaxD);
    const int32_t s24 = static_cast<int32_t>(
        std::clamp<int64_t>(q, static_cast<int64_t>(quantap::pcm::kInt24Min), static_cast<int64_t>(quantap::pcm::kInt24Max)));
    return static_cast<int32_t>(static_cast<uint32_t>(s24) << 8u);
}

inline int32_t quantizeToLeftJustifiedS24(double sample, quantap::HPTPDF& dither, int channel) {
    constexpr double kInvS24Max = 1.0 / quantap::pcm::kInt24MaxD;
    const double d = dither.next(channel) * kInvS24Max;
    const double clamped = std::clamp(sample + d, -1.0, 1.0);
    const int64_t q = std::llround(clamped * quantap::pcm::kInt24MaxD);
    const int32_t s24 = static_cast<int32_t>(
        std::clamp<int64_t>(q, static_cast<int64_t>(quantap::pcm::kInt24Min), static_cast<int64_t>(quantap::pcm::kInt24Max)));
    return static_cast<int32_t>(static_cast<uint32_t>(s24) << 8u);
}

inline int32_t quantizeToS32(double sample) {
    const double clamped = std::clamp(sample, -1.0, 1.0);
    const int64_t q = std::llround(clamped * quantap::pcm::kInt32MaxD);
    return static_cast<int32_t>(
        std::clamp<int64_t>(q, static_cast<int64_t>(quantap::pcm::kInt32Min), static_cast<int64_t>(quantap::pcm::kInt32Max)));
}

inline int32_t decodeDSDLowPassHz(int32_t encodedLowPassHz, bool& outMinimumPhase) {
    if (encodedLowPassHz == -1) {
        outMinimumPhase = true;
        return 0;
    }
    if (encodedLowPassHz < -1) {
        outMinimumPhase = true;
        return -encodedLowPassHz;
    }
    outMinimumPhase = false;
    return encodedLowPassHz;
}

inline double resolveDSDCutoffHz(double pcmRate, int32_t lowPassHz) {
    bool unusedMinPhase = false;
    const int32_t effectiveLP = decodeDSDLowPassHz(lowPassHz, unusedMinPhase);
    if (effectiveLP <= 0) {
        return pcmRate > 250000.0 ? 45000.0 : 32000.0;
    }
    const double upper = std::max(20000.0, pcmRate * 0.42);
    return std::clamp(static_cast<double>(effectiveLP), 20000.0, upper);
}

inline double resolveDSDLinearGain(int32_t gainDb) {
    const int32_t clamped = std::clamp<int32_t>(gainDb, 0, 6);
    if (clamped == 0) {
        return 1.0;
    }
    return std::pow(10.0, static_cast<double>(clamped) / 20.0);
}

struct DSDDecimatorTable {
    double cutoffHz = 0.0;
    bool minimumPhase = false;
    std::vector<double> halfTable;
    std::vector<double> fullTable;
};

struct DSDDecimatorTableKey {
    uint32_t dsdRate = 0;
    uint32_t ratio = 0;
    int32_t lowPassHz = 0;
    int32_t gainDb = 0;
    bool operator==(const DSDDecimatorTableKey& o) const {
        return dsdRate == o.dsdRate && ratio == o.ratio && lowPassHz == o.lowPassHz && gainDb == o.gainDb;
    }
};

/// Symmetric half-table Kaiser-15 linear-phase FIR decimator for MSB-first 1-bit DSD.
class DSDDecimator {
  public:
    static constexpr double kKaiserBeta = 15.0;
    static constexpr uint64_t kBlockChunkFrames = 256u;

    DSDDecimator(uint32_t dsdRate, uint32_t ratio, uint32_t channels, int32_t lowPassHz = 0, int32_t gainDb = 0)
        : mRatio(ratio),
          mBytesPerStep(ratio / 8u),
          mByteTaps(ratio * 8u),
          mHalfTaps(ratio * 4u),
          mChannels(channels),
          mGainDb(std::clamp<int32_t>(gainDb, 0, 6)),
          mHistFwd(static_cast<size_t>(channels) * (ratio * 8u), kDSDSilenceByte),
          mHistRev(static_cast<size_t>(channels) * (ratio * 8u), kDSDSilenceByteRev) {
        assert(mHalfTaps > 0u && (mHalfTaps & 3u) == 0u);
        resetDitherStates();
        mTable = getOrBuildTable(dsdRate, ratio, lowPassHz, mGainDb);
        mCutoffHz = mTable ? mTable->cutoffHz : 0.0;
        mMinimumPhase = mTable ? mTable->minimumPhase : false;
    }

    uint32_t ratio() const { return mRatio; }
    uint32_t bytesPerStep() const { return mBytesPerStep; }
    uint32_t byteTaps() const { return mByteTaps; }
    uint32_t halfTaps() const { return mHalfTaps; }
    double cutoffHz() const { return mCutoffHz; }
    int32_t gainDb() const { return mGainDb; }
    bool minimumPhase() const { return mMinimumPhase; }
    bool fullPrecision32() const { return mFullPrecision32; }
    void setFullPrecision32(bool enable) { mFullPrecision32 = enable; }

    void reset() {
        std::fill(mHistFwd.begin(), mHistFwd.end(), kDSDSilenceByte);
        std::fill(mHistRev.begin(), mHistRev.end(), kDSDSilenceByteRev);
        resetDitherStates();
    }

    double stepChannel(uint32_t ch, const uint8_t* msbFirstBytes, uint32_t byteCount) {
        if (ch >= mChannels || mHalfTaps == 0u) {
            return 0.0;
        }
        uint8_t* fwd = mHistFwd.data() + static_cast<size_t>(ch) * mByteTaps;
        uint8_t* rev = mHistRev.data() + static_cast<size_t>(ch) * mByteTaps;
        if (byteCount >= mByteTaps) {
            const uint8_t* tail = msbFirstBytes + (byteCount - mByteTaps);
            std::memcpy(fwd, tail, mByteTaps);
            if (!mMinimumPhase) {
                reverseDSDBitsBlock(rev, tail, mByteTaps);
            }
        } else if (byteCount > 0u) {
            const uint32_t keep = mByteTaps - byteCount;
            std::memmove(fwd, fwd + byteCount, keep);
            std::memcpy(fwd + keep, msbFirstBytes, byteCount);
            if (!mMinimumPhase) {
                std::memmove(rev, rev + byteCount, keep);
                reverseDSDBitsBlock(rev + keep, msbFirstBytes, byteCount);
            }
        }
        return mMinimumPhase ? convolveWindowFull(fwd) : convolveWindow(fwd, rev);
    }

    void processMonoBlock(const uint8_t* ch0MsbFirst, uint64_t outFrames, int32_t* outMono) {
        if (mChannels < 1u || mHalfTaps == 0u || ch0MsbFirst == nullptr || outMono == nullptr || outFrames == 0u) {
            return;
        }
        uint64_t done = 0u;
        while (done < outFrames) {
            const uint64_t chunk = std::min<uint64_t>(outFrames - done, kBlockChunkFrames);
            const size_t chunkBytes = static_cast<size_t>(chunk) * mBytesPerStep;
            const size_t needed = static_cast<size_t>(mByteTaps) + chunkBytes;
            if (mWorkFwd0.size() < needed) {
                mWorkFwd0.resize(needed);
                mWorkRev0.resize(needed);
            }
            uint8_t* histFwd = mHistFwd.data();
            uint8_t* histRev = mHistRev.data();
            const uint8_t* src0 = ch0MsbFirst + static_cast<size_t>(done) * mBytesPerStep;
            std::memcpy(mWorkFwd0.data(), histFwd, mByteTaps);
            std::memcpy(mWorkFwd0.data() + mByteTaps, src0, chunkBytes);
            if (!mMinimumPhase) {
                std::memcpy(mWorkRev0.data(), histRev, mByteTaps);
                reverseDSDBitsBlock(mWorkRev0.data() + mByteTaps, src0, chunkBytes);
            }

            for (uint64_t f = 0u; f < chunk; ++f) {
                const size_t base = static_cast<size_t>(f + 1u) * mBytesPerStep;
                const double s = mMinimumPhase
                                     ? convolveWindowFull(mWorkFwd0.data() + base)
                                     : convolveWindow(mWorkFwd0.data() + base, mWorkRev0.data() + base);
                outMono[done + f] = mFullPrecision32 ? quantizeToS32(s) : quantizeToLeftJustifiedS24(s, mDither, 0);
            }

            std::memcpy(histFwd, mWorkFwd0.data() + chunkBytes, mByteTaps);
            if (!mMinimumPhase) {
                std::memcpy(histRev, mWorkRev0.data() + chunkBytes, mByteTaps);
            }
            done += chunk;
        }
    }

    void processStereoBlock(
        const uint8_t* ch0MsbFirst,
        const uint8_t* ch1MsbFirst,
        uint64_t outFrames,
        int32_t* outInterleaved) {
        if (mChannels < 2u || mHalfTaps == 0u || ch0MsbFirst == nullptr || ch1MsbFirst == nullptr ||
            outInterleaved == nullptr || outFrames == 0u) {
            return;
        }
        uint64_t done = 0u;
        while (done < outFrames) {
            const uint64_t chunk = std::min<uint64_t>(outFrames - done, kBlockChunkFrames);
            const size_t chunkBytes = static_cast<size_t>(chunk) * mBytesPerStep;
            const size_t needed = static_cast<size_t>(mByteTaps) + chunkBytes;
            if (mWorkFwd0.size() < needed || mWorkFwd1.size() < needed) {
                mWorkFwd0.resize(needed);
                mWorkRev0.resize(needed);
                mWorkFwd1.resize(needed);
                mWorkRev1.resize(needed);
            }
            uint8_t* histFwd0 = mHistFwd.data();
            uint8_t* histRev0 = mHistRev.data();
            uint8_t* histFwd1 = mHistFwd.data() + mByteTaps;
            uint8_t* histRev1 = mHistRev.data() + mByteTaps;
            const uint8_t* src0 = ch0MsbFirst + static_cast<size_t>(done) * mBytesPerStep;
            const uint8_t* src1 = ch1MsbFirst + static_cast<size_t>(done) * mBytesPerStep;

            std::memcpy(mWorkFwd0.data(), histFwd0, mByteTaps);
            std::memcpy(mWorkFwd0.data() + mByteTaps, src0, chunkBytes);
            std::memcpy(mWorkFwd1.data(), histFwd1, mByteTaps);
            std::memcpy(mWorkFwd1.data() + mByteTaps, src1, chunkBytes);
            if (!mMinimumPhase) {
                std::memcpy(mWorkRev0.data(), histRev0, mByteTaps);
                reverseDSDBitsBlock(mWorkRev0.data() + mByteTaps, src0, chunkBytes);
                std::memcpy(mWorkRev1.data(), histRev1, mByteTaps);
                reverseDSDBitsBlock(mWorkRev1.data() + mByteTaps, src1, chunkBytes);
            }

            const double* tbl = mMinimumPhase ? mTable->fullTable.data() : mTable->halfTable.data();
            const uint32_t half = mHalfTaps;
            const uint32_t total = mByteTaps;
            const uint32_t last = mByteTaps - 1u;
            constexpr uint64_t kFrameTile = 32u;
            constexpr uint32_t kTapTile = 32u;

            for (uint64_t fBase = 0u; fBase < chunk; fBase += kFrameTile) {
                const uint64_t fCount = std::min<uint64_t>(kFrameTile, chunk - fBase);
                float64x2_t acc0[kFrameTile];
                float64x2_t acc1[kFrameTile];
                float64x2_t acc2[kFrameTile];
                float64x2_t acc3[kFrameTile];
                const float64x2_t zero = vdupq_n_f64(0.0);
                for (uint64_t fi = 0u; fi < fCount; ++fi) {
                    acc0[fi] = zero;
                    acc1[fi] = zero;
                    acc2[fi] = zero;
                    acc3[fi] = zero;
                }
                // L1D-tile byte taps while keeping 4-way accumulators for bit-exact reduction order.
                if (mMinimumPhase) {
                    for (uint32_t tapBase = 0u; tapBase < total; tapBase += kTapTile) {
                        const uint32_t tapEnd = std::min<uint32_t>(tapBase + kTapTile, total);
                        for (uint64_t fi = 0u; fi < fCount; ++fi) {
                            const size_t base = static_cast<size_t>(fBase + fi + 1u) * mBytesPerStep;
                            const uint8_t* f0 = mWorkFwd0.data() + base;
                            const uint8_t* f1 = mWorkFwd1.data() + base;
                            float64x2_t a0 = acc0[fi];
                            float64x2_t a1 = acc1[fi];
                            float64x2_t a2 = acc2[fi];
                            float64x2_t a3 = acc3[fi];
                            for (uint32_t tap = tapBase; tap < tapEnd; tap += 4u) {
                                const double* row0 = tbl + static_cast<size_t>(tap) * 256u;
                                const double* row1 = row0 + 256u;
                                const double* row2 = row1 + 256u;
                                const double* row3 = row2 + 256u;
                                a0 = vaddq_f64(a0, float64x2_t{row0[f0[tap]], row0[f1[tap]]});
                                a1 = vaddq_f64(a1, float64x2_t{row1[f0[tap + 1u]], row1[f1[tap + 1u]]});
                                a2 = vaddq_f64(a2, float64x2_t{row2[f0[tap + 2u]], row2[f1[tap + 2u]]});
                                a3 = vaddq_f64(a3, float64x2_t{row3[f0[tap + 3u]], row3[f1[tap + 3u]]});
                            }
                            acc0[fi] = a0;
                            acc1[fi] = a1;
                            acc2[fi] = a2;
                            acc3[fi] = a3;
                        }
                    }
                } else {
                    for (uint32_t tapBase = 0u; tapBase < half; tapBase += kTapTile) {
                        const uint32_t tapEnd = std::min<uint32_t>(tapBase + kTapTile, half);
                        for (uint64_t fi = 0u; fi < fCount; ++fi) {
                            const size_t base = static_cast<size_t>(fBase + fi + 1u) * mBytesPerStep;
                            const uint8_t* f0 = mWorkFwd0.data() + base;
                            const uint8_t* r0 = mWorkRev0.data() + base;
                            const uint8_t* f1 = mWorkFwd1.data() + base;
                            const uint8_t* r1 = mWorkRev1.data() + base;
                            float64x2_t a0 = acc0[fi];
                            float64x2_t a1 = acc1[fi];
                            float64x2_t a2 = acc2[fi];
                            float64x2_t a3 = acc3[fi];
                            for (uint32_t tap = tapBase; tap < tapEnd; tap += 4u) {
                                const uint32_t m0 = last - tap;
                                const double* row0 = tbl + static_cast<size_t>(tap) * 256u;
                                const double* row1 = row0 + 256u;
                                const double* row2 = row1 + 256u;
                                const double* row3 = row2 + 256u;

                                const float64x2_t v0f = {row0[f0[tap]], row0[f1[tap]]};
                                const float64x2_t v0r = {row0[r0[m0]], row0[r1[m0]]};
                                a0 = vaddq_f64(a0, vaddq_f64(v0f, v0r));

                                const uint32_t m1 = m0 - 1u;
                                const float64x2_t v1f = {row1[f0[tap + 1u]], row1[f1[tap + 1u]]};
                                const float64x2_t v1r = {row1[r0[m1]], row1[r1[m1]]};
                                a1 = vaddq_f64(a1, vaddq_f64(v1f, v1r));

                                const uint32_t m2 = m0 - 2u;
                                const float64x2_t v2f = {row2[f0[tap + 2u]], row2[f1[tap + 2u]]};
                                const float64x2_t v2r = {row2[r0[m2]], row2[r1[m2]]};
                                a2 = vaddq_f64(a2, vaddq_f64(v2f, v2r));

                                const uint32_t m3 = m0 - 3u;
                                const float64x2_t v3f = {row3[f0[tap + 3u]], row3[f1[tap + 3u]]};
                                const float64x2_t v3r = {row3[r0[m3]], row3[r1[m3]]};
                                a3 = vaddq_f64(a3, vaddq_f64(v3f, v3r));
                            }
                            acc0[fi] = a0;
                            acc1[fi] = a1;
                            acc2[fi] = a2;
                            acc3[fi] = a3;
                        }
                    }
                }
                if (mFullPrecision32) {
                    const float64x2_t vScale = vdupq_n_f64(quantap::pcm::kInt32MaxD);
                    const float64x2_t vMin = vdupq_n_f64(-quantap::pcm::kInt32MaxD);
                    const float64x2_t vMax = vdupq_n_f64(quantap::pcm::kInt32MaxD);
                    for (uint64_t fi = 0u; fi < fCount; ++fi) {
                        const float64x2_t sum = vaddq_f64(vaddq_f64(acc0[fi], acc1[fi]), vaddq_f64(acc2[fi], acc3[fi]));
                        const float64x2_t q = vminq_f64(vMax, vmaxq_f64(vMin, vrndaq_f64(vmulq_f64(sum, vScale))));
                        vst1_s32(outInterleaved + static_cast<size_t>(done + fBase + fi) * 2u, vmovn_s64(vcvtq_s64_f64(q)));
                    }
                } else {
                    const float64x2_t vInvS24Max = vdupq_n_f64(1.0 / quantap::pcm::kInt24MaxD);
                    const float64x2_t vS24Max = vdupq_n_f64(quantap::pcm::kInt24MaxD);
                    const float64x2_t vS24Min = vdupq_n_f64(quantap::pcm::kInt24MinD);
                    const float64x2_t vNeg1 = vdupq_n_f64(-1.0);
                    const float64x2_t vPos1 = vdupq_n_f64(1.0);
                    for (uint64_t fi = 0u; fi < fCount; ++fi) {
                        const float64x2_t sum = vaddq_f64(vaddq_f64(acc0[fi], acc1[fi]), vaddq_f64(acc2[fi], acc3[fi]));
                        const float64x2_t d{mDither.next(0), mDither.next(1)};
                        const float64x2_t clamped = vminq_f64(vPos1, vmaxq_f64(vNeg1, vaddq_f64(sum, vmulq_f64(d, vInvS24Max))));
                        const float64x2_t q = vminq_f64(vS24Max, vmaxq_f64(vS24Min, vrndaq_f64(vmulq_f64(clamped, vS24Max))));
                        const int32x2_t s24 = vmovn_s64(vcvtq_s64_f64(q));
                        const int32x2_t lj = vreinterpret_s32_u32(vshl_n_u32(vreinterpret_u32_s32(s24), 8));
                        vst1_s32(outInterleaved + static_cast<size_t>(done + fBase + fi) * 2u, lj);
                    }
                }
            }

            std::memcpy(histFwd0, mWorkFwd0.data() + chunkBytes, mByteTaps);
            std::memcpy(histFwd1, mWorkFwd1.data() + chunkBytes, mByteTaps);
            if (!mMinimumPhase) {
                std::memcpy(histRev0, mWorkRev0.data() + chunkBytes, mByteTaps);
                std::memcpy(histRev1, mWorkRev1.data() + chunkBytes, mByteTaps);
            }
            done += chunk;
        }
    }

  private:
    void resetDitherStates() {
        mDither = quantap::HPTPDF{0xA341316Cu};
    }

    // Matches the NEON stereo lane reduction order bit-for-bit.
    double convolveWindow(const uint8_t* fwd, const uint8_t* rev) const {
        const double* tbl = mTable->halfTable.data();
        const uint32_t half = mHalfTaps;
        const uint32_t last = mByteTaps - 1u;
        double acc0 = 0.0;
        double acc1 = 0.0;
        double acc2 = 0.0;
        double acc3 = 0.0;
        for (uint32_t tap = 0u; tap < half; tap += 4u) {
            const uint32_t m0 = last - tap;
            const double* row0 = tbl + static_cast<size_t>(tap) * 256u;
            const double* row1 = row0 + 256u;
            const double* row2 = row1 + 256u;
            const double* row3 = row2 + 256u;
            acc0 += row0[fwd[tap]] + row0[rev[m0]];
            acc1 += row1[fwd[tap + 1u]] + row1[rev[m0 - 1u]];
            acc2 += row2[fwd[tap + 2u]] + row2[rev[m0 - 2u]];
            acc3 += row3[fwd[tap + 3u]] + row3[rev[m0 - 3u]];
        }
        return (acc0 + acc1) + (acc2 + acc3);
    }

    double convolveWindowFull(const uint8_t* fwd) const {
        const double* tbl = mTable->fullTable.data();
        const uint32_t total = mByteTaps;
        double acc0 = 0.0;
        double acc1 = 0.0;
        double acc2 = 0.0;
        double acc3 = 0.0;
        for (uint32_t tap = 0u; tap < total; tap += 4u) {
            const double* row0 = tbl + static_cast<size_t>(tap) * 256u;
            const double* row1 = row0 + 256u;
            const double* row2 = row1 + 256u;
            const double* row3 = row2 + 256u;
            acc0 += row0[fwd[tap]];
            acc1 += row1[fwd[tap + 1u]];
            acc2 += row2[fwd[tap + 2u]];
            acc3 += row3[fwd[tap + 3u]];
        }
        return (acc0 + acc1) + (acc2 + acc3);
    }

    static bool transformToMinimumPhase(std::vector<double>& coeffs) {
        const size_t count = coeffs.size();
        if (count < 4u) {
            return false;
        }
        size_t n = 1u;
        int log2n = 0;
        const size_t target = std::min<size_t>(65536u, count * 8u);
        while (n < target) {
            n <<= 1u;
            ++log2n;
        }
        FFTSetupD setup = vDSP_create_fftsetupD(static_cast<vDSP_Length>(log2n), kFFTRadix2);
        if (setup == nullptr) {
            return false;
        }
        std::vector<double> re(n, 0.0);
        std::vector<double> im(n, 0.0);
        std::copy(coeffs.begin(), coeffs.end(), re.begin());

        DSPDoubleSplitComplex split{re.data(), im.data()};
        const auto len = static_cast<vDSP_Length>(n);
        const auto l2 = static_cast<vDSP_Length>(log2n);
        const double invN = 1.0 / static_cast<double>(n);

        vDSP_fft_zipD(setup, &split, 1, l2, FFT_FORWARD);
        vDSP_zvabsD(&split, 1, re.data(), 1, len);
        double maxMag = 1e-20;
        vDSP_maxvD(re.data(), 1, &maxMag, len);
        maxMag = std::max(maxMag, 1e-20);
        double floorMag = maxMag * 1e-12;
        std::vector<double> work(n, 0.0);
        vDSP_vthrD(re.data(), 1, &floorMag, work.data(), 1, len);
        const int nCount = static_cast<int>(n);
        vvlog(re.data(), work.data(), &nCount);
        vDSP_vclrD(im.data(), 1, len);

        vDSP_fft_zipD(setup, &split, 1, l2, FFT_INVERSE);
        vDSP_vsmulD(re.data(), 1, &invN, re.data(), 1, len);
        vDSP_vsmulD(im.data(), 1, &invN, im.data(), 1, len);

        const size_t nyquist = n / 2u;
        for (size_t i = 1u; i < nyquist; ++i) {
            re[i] *= 2.0;
            im[i] = 0.0;
        }
        im[0] = 0.0;
        im[nyquist] = 0.0;
        for (size_t i = nyquist + 1u; i < n; ++i) {
            re[i] = 0.0;
            im[i] = 0.0;
        }

        vDSP_fft_zipD(setup, &split, 1, l2, FFT_FORWARD);
        std::vector<double> sinPh(n, 0.0);
        std::vector<double> cosPh(n, 0.0);
        vvexp(work.data(), re.data(), &nCount);
        vvsincos(sinPh.data(), cosPh.data(), im.data(), &nCount);
        vDSP_vmulD(work.data(), 1, cosPh.data(), 1, re.data(), 1, len);
        vDSP_vmulD(work.data(), 1, sinPh.data(), 1, im.data(), 1, len);

        vDSP_fft_zipD(setup, &split, 1, l2, FFT_INVERSE);
        vDSP_vsmulD(re.data(), 1, &invN, re.data(), 1, len);
        vDSP_destroy_fftsetupD(setup);

        std::copy_n(re.data(), count, coeffs.begin());
        return true;
    }

    static std::shared_ptr<const DSDDecimatorTable> buildTableShared(
        uint32_t dsdRate,
        uint32_t ratio,
        int32_t lowPassHz,
        int32_t gainDb) {
        auto out = std::make_shared<DSDDecimatorTable>();
        const uint32_t byteTaps = ratio * 8u;
        const uint32_t halfTaps = ratio * 4u;
        const size_t totalBitTaps = static_cast<size_t>(byteTaps) * 8u;
        if (totalBitTaps == 0u || dsdRate == 0u || ratio == 0u) {
            return out;
        }
        bool wantMinPhase = false;
        const int32_t effectiveLP = decodeDSDLowPassHz(lowPassHz, wantMinPhase);
        const double pcmRate = static_cast<double>(dsdRate) / static_cast<double>(ratio);
        out->cutoffHz = resolveDSDCutoffHz(pcmRate, effectiveLP);
        const double fc = out->cutoffHz / static_cast<double>(dsdRate);
        const double center = static_cast<double>(totalBitTaps - 1u) * 0.5;
        const double invI0Beta = 1.0 / besselI0(kKaiserBeta);
        constexpr double kPi = 3.14159265358979323846;

        std::vector<double> coeffs(totalBitTaps, 0.0);
        for (size_t n = 0; n < totalBitTaps / 2u; ++n) {
            const double x = static_cast<double>(n) - center;
            const double sinc = (std::abs(x) < 1e-12) ? (2.0 * fc) : (std::sin(2.0 * kPi * fc * x) / (kPi * x));
            const double u = (2.0 * static_cast<double>(n) / static_cast<double>(totalBitTaps - 1u)) - 1.0;
            const double arg = std::max(0.0, 1.0 - u * u);
            const double w = besselI0(kKaiserBeta * std::sqrt(arg)) * invI0Beta;
            const double c = sinc * w;
            coeffs[n] = c;
            coeffs[totalBitTaps - 1u - n] = c;
        }
        if (wantMinPhase && transformToMinimumPhase(coeffs)) {
            out->minimumPhase = true;
            // Reverse impulse response so newest DSD bytes (index byteTaps - 1) hit the minimum-phase peak.
            std::reverse(coeffs.begin(), coeffs.end());
        } else {
            out->minimumPhase = false;
        }
        double gainSum = 0.0;
        for (double c : coeffs) {
            gainSum += c;
        }
        // Fold DSD gain into the byte LUT so the NEON convolution loop stays zero-overhead.
        const double linearGain = resolveDSDLinearGain(gainDb);
        const double scale = gainSum != 0.0 ? (linearGain / gainSum) : 0.0;
        for (double& c : coeffs) {
            c *= scale;
        }

        if (out->minimumPhase) {
            out->fullTable.resize(static_cast<size_t>(byteTaps) * 256u, 0.0);
            for (uint32_t tap = 0u; tap < byteTaps; ++tap) {
                const size_t baseBit = static_cast<size_t>(tap) * 8u;
                double* row = out->fullTable.data() + static_cast<size_t>(tap) * 256u;
                for (uint32_t byteVal = 0u; byteVal < 256u; ++byteVal) {
                    double sum = 0.0;
                    for (uint32_t bit = 0u; bit < 8u; ++bit) {
                        const bool one = ((byteVal >> (7u - bit)) & 1u) != 0u;
                        sum += coeffs[baseBit + bit] * (one ? 1.0 : -1.0);
                    }
                    row[byteVal] = sum;
                }
            }
            return out;
        }

        // Only the first half is stored; mirrored taps reuse the reversed-byte index.
        out->halfTable.resize(static_cast<size_t>(halfTaps) * 256u, 0.0);
        for (uint32_t tap = 0u; tap < halfTaps; ++tap) {
            const size_t baseBit = static_cast<size_t>(tap) * 8u;
            double* row = out->halfTable.data() + static_cast<size_t>(tap) * 256u;
            for (uint32_t byteVal = 0u; byteVal < 256u; ++byteVal) {
                double sum = 0.0;
                for (uint32_t bit = 0u; bit < 8u; ++bit) {
                    const bool one = ((byteVal >> (7u - bit)) & 1u) != 0u;
                    sum += coeffs[baseBit + bit] * (one ? 1.0 : -1.0);
                }
                row[byteVal] = sum;
            }
        }
        return out;
    }

    static std::shared_ptr<const DSDDecimatorTable> getOrBuildTable(
        uint32_t dsdRate,
        uint32_t ratio,
        int32_t lowPassHz,
        int32_t gainDb) {
        struct CacheEntry {
            DSDDecimatorTableKey key;
            std::shared_ptr<const DSDDecimatorTable> table;
        };
        struct Cache {
            std::mutex mu;
            std::vector<CacheEntry> entries;
        };
        static Cache& cache = *new Cache();
        const DSDDecimatorTableKey key{dsdRate, ratio, lowPassHz, gainDb};
        {
            std::lock_guard<std::mutex> lock(cache.mu);
            for (auto it = cache.entries.begin(); it != cache.entries.end(); ++it) {
                if (it->key == key) {
                    auto hit = it->table;
                    if (it != cache.entries.begin()) {
                        CacheEntry moved = std::move(*it);
                        cache.entries.erase(it);
                        cache.entries.insert(cache.entries.begin(), std::move(moved));
                    }
                    return hit;
                }
            }
        }
        auto built = buildTableShared(dsdRate, ratio, lowPassHz, gainDb);
        {
            std::lock_guard<std::mutex> lock(cache.mu);
            for (const auto& e : cache.entries) {
                if (e.key == key) {
                    return e.table;
                }
            }
            constexpr size_t kMaxCacheEntries = 8u;
            cache.entries.insert(cache.entries.begin(), CacheEntry{key, built});
            if (cache.entries.size() > kMaxCacheEntries) {
                cache.entries.resize(kMaxCacheEntries);
            }
        }
        return built;
    }

    uint32_t mRatio = 0;
    uint32_t mBytesPerStep = 0;
    uint32_t mByteTaps = 0;
    uint32_t mHalfTaps = 0;
    uint32_t mChannels = 0;
    double mCutoffHz = 0.0;
    int32_t mGainDb = 0;
    bool mMinimumPhase = false;
    bool mFullPrecision32 = false;
    std::vector<uint8_t> mHistFwd;
    std::vector<uint8_t> mHistRev;
    std::vector<uint8_t> mWorkFwd0;
    std::vector<uint8_t> mWorkRev0;
    std::vector<uint8_t> mWorkFwd1;
    std::vector<uint8_t> mWorkRev1;
    quantap::HPTPDF mDither{0xA341316Cu};
    std::shared_ptr<const DSDDecimatorTable> mTable;
};

} // namespace quantap::file
