#pragma once

#include "SpectrumPumpPublishDoor.h"

#include "AudioDeadlineShared.h"
#include "MixPlaybackDoor.h"
#include "SpectrumFFTInternalMeter.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace quantapSharedBuffer {

struct SpectrumLaneBuf {
    std::vector<float> db;
    std::vector<float> dbSecondary;
    double sampleRate = 0;
    int fftSize = 0;

    void clear() noexcept {
        db.clear();
        dbSecondary.clear();
        sampleRate = 0;
        fftSize = 0;
    }

    void assignFrom(const QuantapSpectrumLaneIn& in) noexcept {
        sampleRate = in.sampleRate;
        fftSize = in.fftSize;
        const int cap = quantapSpectrumMaxBins;
        if (in.db != nullptr && in.dbCount > 0) {
            db.assign(in.db, in.db + std::min(in.dbCount, cap));
        } else {
            db.clear();
        }
        if (in.dbSecondary != nullptr && in.dbSecondaryCount > 0) {
            dbSecondary.assign(in.dbSecondary, in.dbSecondary + std::min(in.dbSecondaryCount, cap));
        } else {
            dbSecondary.clear();
        }
    }
};

inline void fillLaneIn(const SpectrumLaneBuf& lane, QuantapSpectrumLaneIn* out) noexcept {
    out->db = !lane.db.empty() ? lane.db.data() : nullptr;
    out->dbCount = static_cast<int>(lane.db.size());
    out->dbSecondary = !lane.dbSecondary.empty() ? lane.dbSecondary.data() : nullptr;
    out->dbSecondaryCount = static_cast<int>(lane.dbSecondary.size());
    out->sampleRate = lane.sampleRate;
    out->fftSize = lane.fftSize;
}

} // namespace quantapSharedBuffer

using SpectrumPumpLaneScratch = quantapSharedBuffer::SpectrumLaneBuf;

struct SpectrumPumpGatherState;

struct SpectrumPumpTrioState {
    QuantapSpectrumTrio trio{};
    double sampleRate = kPCMMinRate;
    int hasFFT = 0;
    int paintGridBits = 0;
};

struct SpectrumPumpExecuteState;

struct QuantapSpectrumPumpContext {
    QuantapSpectrumPumpContext();
    ~QuantapSpectrumPumpContext() noexcept;
    QuantapSpectrumPumpContext(const QuantapSpectrumPumpContext&) = delete;
    QuantapSpectrumPumpContext& operator=(const QuantapSpectrumPumpContext&) = delete;

    SpectrumPumpLaneScratch lanes[quantapSpectrumLaneCount];
    // Reused across 120 Hz publishes so bin snapshots do not heap-allocate
    // and free every tick. clearLane / snapshotLaneIf drop stale contents.
    SpectrumPumpLaneScratch shapedRaw;
    SpectrumPumpLaneScratch shapedPipeLive;
    SpectrumPumpLaneScratch dspForDelta;
    SpectrumPumpLaneScratch compare;
    std::vector<float> rawComb;
    std::unique_ptr<SpectrumPumpGatherState> gather;
    std::unique_ptr<SpectrumPumpExecuteState> execute;
    SpectrumPumpTrioState trios[9];
    uint64_t hopSeq = 0;
};

/// `contentSeconds`: audio clock at the end of the TAP FFT window
/// (`tapSeq / tapRate`), the frame's presentation stamp. 0 stamps by arrival.
void spectrumPumpPublishProduction(
    QuantapSpectrumPumpContext* ctx,
    QuantapSpectrumStore* store,
    QuantapSpectrumPumpPublishIn* inOut,
    double contentSeconds = 0.0);

namespace SpectrumPumpPublish {

void clearLane(SpectrumPumpLaneScratch* lane);
void snapshotLane(const QuantapSpectrumPumpAnalyserIn* in, int otherChannel, SpectrumPumpLaneScratch* out);
inline void snapshotLaneIf(
    int live,
    const QuantapSpectrumPumpAnalyserIn* in,
    int otherChannel,
    SpectrumPumpLaneScratch* out) {
    if (live != 0) {
        snapshotLane(in, otherChannel, out);
    } else {
        clearLane(out);
    }
}
void snapshotRawDb(const QuantapSpectrumPumpAnalyserIn* in, std::vector<float>* out);
int combDetectTapLinear(const QuantapSpectrumPumpAnalyserIn* in, double sampleRate, int fftSize);
void hzAlignLane(
    const SpectrumPumpLaneScratch* src,
    const SpectrumPumpLaneScratch* ref,
    SpectrumPumpLaneScratch* out);
int ratesMatch(double a, double b);
int resolveDeltaKind(int dspLive, int deltaA, int deltaB);
void genericDeltaLane(
    int deltaA,
    int deltaB,
    int dspLive,
    const SpectrumPumpLaneScratch* tap,
    const SpectrumPumpLaneScratch* dsp,
    const SpectrumPumpLaneScratch* compare,
    const SpectrumPumpLaneScratch* hold,
    const SpectrumPumpLaneScratch* shaped,
    SpectrumPumpLaneScratch* out);
double laneNyquist(const SpectrumPumpLaneScratch* lane);

} // namespace SpectrumPumpPublish
