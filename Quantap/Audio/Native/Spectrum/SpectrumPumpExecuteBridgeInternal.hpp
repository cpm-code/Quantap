#pragma once

#include "SpectrumPumpExecuteBridge.h"
#include "SpectrumPumpPublishBridgeInternal.hpp"

#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>
#include "AudioDeadlineShared.h"

namespace SpectrumPumpExecute {

constexpr int kTrioTap = 0;
constexpr int kTrioDSP = 1;
constexpr int kTrioDSPB = 2;
constexpr int kTrioHold = 3;
constexpr int kTrioTone = 4;
constexpr int kTrioSolo = 5;
constexpr int kTrioShaped = 6;
constexpr int kTrioShapedPipe = 7;
constexpr int kTrioDSPPipe = 8;
constexpr int kTrioDSPBPipe = 9;
constexpr int kTrioCount = 10;

constexpr int kGatherJobTrioSlot[] = {
    kTrioTap,
    kTrioDSP,
    kTrioShaped,
    kTrioDSPB,
    kTrioHold,
    kTrioTone,
    kTrioSolo,
};

struct RecordingFloorAverage {
    static constexpr size_t kInitialCapacity = 2048;
    static constexpr double kDefaultWindowSeconds =
        static_cast<double>(54 * 4096) / kPCMMinRate;
    double windowSeconds = 0;
    struct Sample {
        double t = 0;
        double v = 0;
    };
    std::vector<Sample> ring;
    size_t head = 0;
    size_t count = 0;

    void reset() noexcept {
        head = 0;
        count = 0;
    }

    double push(
        const std::optional<double>& level,
        double now,
        double windowOverride) noexcept {
        if (std::isfinite(windowOverride) && windowOverride > 0) {
            windowSeconds = windowOverride;
        }
        if (ring.empty()) {
            ring.resize(kInitialCapacity);
        }
        const double window =
            std::isfinite(windowSeconds) && windowSeconds > 0 ? windowSeconds : kDefaultWindowSeconds;
        const double cutoff = now - window;
        while (count > 0 && ring[head].t < cutoff) {
            head = (head + 1) % ring.size();
            --count;
        }
        if (std::isfinite(now) && level.has_value() && std::isfinite(*level) && now >= cutoff) {
            if (count == ring.size()) {
                std::vector<Sample> grown(ring.size() * 2);
                for (size_t i = 0; i < count; ++i) {
                    grown[i] = ring[(head + i) % ring.size()];
                }
                ring.swap(grown);
                head = 0;
            }
            ring[(head + count) % ring.size()] = Sample{now, *level};
            ++count;
        }
        if (count == 0) {
            head = 0;
            return -INFINITY;
        }
        double trough = INFINITY;
        const size_t cap = ring.size();
        for (size_t i = 0; i < count; ++i) {
            const double v = ring[(head + i) % cap].v;
            if (v < trough) {
                trough = v;
            }
        }
        return trough;
    }
};

struct AnalyserMode {
    int fftSize = 32768;
    int window = 0;
    int hold = 0;
    int channel = 0;
    int otherChannel = 0;
    int underlayOther = 0;
    int average = 0;
    int averageInfinite = 0;
    double averageAlpha = 0;
    double smooth = 0;
    double slopeDbPerOctave = 0;
    double floorDb = -120.0;
    int secondary = 0;
    double peakHoldSeconds = 1.7;
    double rmsTauSeconds = 0.3;
    int usesLUFS = 0;
    int meteringIsLUFSSL = 0;
    double rmsBiasDb = 0;
    double lufsOffsetDb = -0.691;
};

struct PublishChrome {
    int holdMode = 0;
    int deltaA = 0;
    int deltaB = 0;
    int underlayOther = 0;
    int secondaryNone = 0;
};

SpectrumPumpExecuteState* executeAt(QuantapSpectrumPumpContext* ctx) noexcept;
SpectrumPumpTrioState* trioAt(QuantapSpectrumPumpContext* ctx, int slot) noexcept;
SpectrumPumpGatherState* gatherAt(QuantapSpectrumPumpContext* ctx) noexcept;

void initContext(QuantapSpectrumPumpContext* ctx) noexcept;
void destroyTrios(QuantapSpectrumPumpContext* ctx) noexcept;
void resetExecuteState(QuantapSpectrumPumpContext* ctx) noexcept;

void applyAnalyserMode(
    SpectrumPumpTrioState* state,
    const AnalyserMode* mode,
    int prevFFTSize,
    int prevWindow,
    int prevAverageKind) noexcept;

int pushHop(
    SpectrumPumpTrioState* state,
    const AnalyserMode* mode,
    const float* interleaved,
    int frames,
    double sampleRate,
    double now,
    int work,
    int meterFrames,
    int gridBits,
    int fftSizeOverride) noexcept;

int pushPassbandFromPipeHop(
    SpectrumPumpTrioState* band,
    SpectrumPumpTrioState* pipe,
    const AnalyserMode* mode,
    double passRate,
    int passFFT,
    double now,
    int gridBits) noexcept;

int executeGatherHop(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumGatherHop* hop,
    double now) noexcept;

int runPendingHops(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpUtilityTickOut* tickOut,
    double now) noexcept;

void fillPumpAnalyserIn(
    const SpectrumPumpTrioState* state,
    const AnalyserMode* mode,
    int secondaryNone,
    QuantapSpectrumPumpAnalyserIn* out) noexcept;

QuantapSpectrumMeters snapshotMeters(QuantapSpectrumPumpContext* ctx) noexcept;

void buildPublishIn(
    QuantapSpectrumPumpContext* ctx,
    const QuantapSpectrumPumpExecuteIn* execIn,
    const QuantapSpectrumPumpUtilityTickOut* tickOut,
    const PublishChrome* chrome,
    const AnalyserMode* tapMode,
    int didFFT,
    QuantapSpectrumPumpPublishIn* out) noexcept;

} // namespace SpectrumPumpExecute

struct SpectrumPumpExecuteState {
    SpectrumPumpExecute::RecordingFloorAverage recordingFloor{};
    SpectrumPumpExecute::AnalyserMode tapMode{};
    SpectrumPumpExecute::AnalyserMode overlayMode{};
    SpectrumPumpExecute::PublishChrome chrome{};
    int tapModeValid = 0;
};
