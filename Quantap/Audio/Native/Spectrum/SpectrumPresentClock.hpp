#pragma once

#include <cstdint>

/// Analyser presentation timing: maps audio-clock stamps onto `mach_absolute_time` and interpolates bracketing frames.
namespace quantapSpectrumPresent {

/// Nominal step rate for ballistic parameters (`ballisticBlend` scales to real `dt`).
inline constexpr double kNominalHopHz = 120.0;
inline constexpr double kMinLatencySeconds = 1.0 / 120.0;
inline constexpr double kMaxLatencySeconds = 0.1;
inline constexpr double kLatencyMarginSeconds = 0.002;
/// Peak-hold and decay time constants for adaptive latency after a late frame.
inline constexpr double kLatencyHoldSeconds = 2.0;
inline constexpr double kLatencyReleaseSeconds = 2.0;
/// Presentation clock slew time constant and max rate change (±25%).
inline constexpr double kSlewSeconds = 0.1;
inline constexpr double kMaxSlew = 0.25;
inline constexpr double kResyncSeconds = 0.25;
/// Gap threshold beyond which presentation jumps to the newer frame instead of interpolating.
inline constexpr double kMaxBridgeSeconds = 0.1;
inline constexpr double kReanchorSeconds = 0.5;
/// Max upward offset drift (500 ppm; covers clock drift without tracking publish jitter). Earlier arrivals apply immediately.
inline constexpr double kOffsetRisePerSecond = 0.0005;
inline constexpr double kMinStampStepSeconds = 1e-4;

/// `1 - (1 - perStep)^(dt * nominalHz)`, clamped to [0, 1]; non-positive/non-finite `dt` returns `perStep`.
double ballisticBlend(double perStep, double dtSeconds, double nominalHz);

double binHz(int bin, double sampleRate, int fftSize);

/// Content (audio sample clock) → host stamp for producer frames.
struct FrameClock {
    double offset = 0;
    double lastContent = 0;
    double lastStamp = 0;
    double lateness = 0;
    bool anchored = false;

    /// Strictly rising host stamp for `contentSeconds`; non-positive content stamps by arrival minus typical lateness.
    double stamp(double contentSeconds, double hostSeconds);
    void reset();
};

struct Sampler {
    double present = 0;
    double lastTarget = 0;
    double newestStamp = 0;
    double lastArrival = 0;
    double waitPeak = kMinLatencySeconds;
    double waitPeakAt = 0;
    bool running = false;
    bool hasFrame = false;

    /// Record frame (`stamp` from `FrameClock`); decaying peak of `arrivalHost - prevStamp` sets latency.
    void noteFrame(double stamp, double arrivalHost);
    double latency() const;
    /// Monotonic presentation time ≤ `newestStamp`, slewed toward `targetHost - latency()`.
    double tick(double targetHost);
    void reset();
};

/// Two frames around a presentation time: `weight` 0 is `older`, 1 is `newer`.
struct Bracket {
    int older = -1;
    int newer = -1;
    float weight = 1.0f;
};

/// `stamps` rising; clamps to ends and jumps across gaps > `kMaxBridgeSeconds`.
Bracket bracketAt(const double* stamps, int count, double present);

/// Linear blend in dB; non-finite end (−∞ floor) selects the nearer frame.
void lerpBins(const float* older, const float* newer, int count, float weight, float* out);

} // namespace quantapSpectrumPresent
