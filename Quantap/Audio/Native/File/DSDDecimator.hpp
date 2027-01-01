#pragma once

#include "DSDDecimatorTable.hpp"
#include "DSDFormatMath.hpp"

#include <algorithm>
#include <arm_neon.h>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

namespace quantap::file {

/// Symmetric half-table Kaiser-15 linear-phase FIR decimator for MSB-first 1-bit DSD.
class DSDDecimator {
  public:
    static constexpr double kKaiserBeta = kDSDDecimatorKaiserBeta;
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
        mTable = getOrBuildDSDDecimatorTable(dsdRate, ratio, lowPassHz, mGainDb);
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
