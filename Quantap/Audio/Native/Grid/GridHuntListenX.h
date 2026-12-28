#pragma once

#ifdef __clang__
#pragma clang assume_nonnull begin
#endif

/// Last-emitted hunt probe fingerprint (hunting wait throttles to 1.5s; locked idle logs on change; transitions always log).
typedef struct QuantapGridHuntLogFingerprint {
    int valid;
    int action;
    int state;
    int why;
    int musicIO;
    int mayPlay;
    int shouldReject;
    int silent;
    int lost;
    int modified24;
    int absorb;
    int confirm16;
    int confirm24;
    int seenCadenceGap;
    /// Rounded Hz so float jitter does not re-log.
    int candidateHz;
    int packHz;
    int tapHz;
} QuantapGridHuntLogFingerprint;

/// Bridging PCH forward declaration.
typedef struct QuantapGridHuntDecision QuantapGridHuntDecision;

void quantap_grid_hunt_log_fingerprint(
    QuantapGridHuntLogFingerprint* out,
    const QuantapGridHuntDecision* decision);

/// 1 to emit tick on entry/transition/change or hunting-wait throttle; locked idle never heartbeats.
int quantap_grid_hunt_should_log_decision(
    const QuantapGridHuntLogFingerprint* _Nullable previous,
    const QuantapGridHuntDecision* current,
    uint64_t nowNs,
    uint64_t lastLogNs);

/// 2% cadence band for match, alive, and pack.
double quantap_grid_hunt_cadence_tight_tol(void);
/// Good cadence windows required before IOProc vote (1).
int quantap_grid_hunt_cadence_tight_windows(void);
#if defined(__cplusplus) || !defined(__OBJC__)
/// 1 when measured is within 2% of want (lost -> 0).
int quantap_grid_hunt_cadence_tight_allows(
    double measuredHz,
    double wantHz,
    int lost);
#endif
/// 1 when measuredHz is outside lockedHz's 2% band (lost/unread/non-finite -> 0).
int quantap_grid_hunt_measured_outside_lock_band(
    double measuredHz,
    int lost,
    double lockedHz);

typedef struct QuantapGridHuntCadenceTightAdvance {
    int tightWindows;
    int ready;
    uint64_t seenSeq;
} QuantapGridHuntCadenceTightAdvance;

#if defined(__cplusplus) || !defined(__OBJC__)
QuantapGridHuntCadenceTightAdvance quantap_grid_hunt_advance_cadence_tight(
    int previousTightWindows,
    uint64_t lastSeenSeq,
    uint64_t cadenceSeq,
    double measuredHz,
    int lost,
    double candidateHz);

int quantap_grid_hunt_sliding_dwell_expired(
    uint64_t offStartNs,
    uint64_t nowNs,
    double candidateHz);
#endif

typedef struct QuantapGridHuntSensors {
    double measuredHz;
    int lost;
    int silent;
    /// Consecutive clean 16|24 depth windows (Play needs quantapGridHuntPlayWindows).
    int confirm16;
    int confirm24;
    int modified24;
    /// 1 when window carried no information (silence/sparse); neither counts toward Play nor burns Step prove.
    int windowSparse;
    /// Sample-accurate TapSlidingGrid state; preferred over closed-window modified sticky.
    int slidingOn;
    int slidingOff;
    int slidingBuilding;
    int slidingGoodRun;
    /// IOProc vote on off-unit-dyadic samples (read after mix/cadence match); budget 0 = slidingOff without changing pre-roll.
    int ioprocBudget;
    int ioprocBadCount;
    /// Off samples with rounded low byte 00 (post-lock messy hold); ULP stays in depth.
    int ioprocOffSame16;
    /// Off samples with non-00 low byte (dwell, then leave if no clean 16-bit window returns).
    int ioprocOffMaterial;
    /// IOProc frame count added to pre-roll allowance.
    int ioprocFrames;
    /// First off-unit-dyadic frame in this IOProc (-1 if none); SRC cut drops from here.
    int ioprocFirstOff;
    /// Presented TAP IOProcs since arm (gap = clean IOProc between Off listens; 0 = unknown).
    uint64_t ioprocSeq;
    /// TapSlidingGrid pad counters (probe only, unused by hunt lock).
    int depthPadZeros;
    int depthConsidered;
    int depthMaterialStrays;
    /// Folded depth from 16384-sample window (16, 24, or 0).
    int depthFoldedBits;
    /// Last closed window messy bin fraction (probe/meter only).
    float messyRate;
    /// Last closed window mean residual (meter/probe only).
    float meanBest;
    /// Music IsRunningOutput (0 = off/unread, pauses hard-m strikes).
    int musicIO;
    /// 1 during scrub-prove or keep fence; shields locked shape-Off (hard residual/catalog rate-change still Step).
    int prove;
    /// 1 on hard residual (clip/non-finite); punches through prove shield.
    int hardResidual;
    int absorb;
    double packHz;
    /// Cached TAP native Hz (0 = unread); hunt waits for candidate match before Cadence.
    double tapHz;
    /// 1 when DSP is on (informational; packHz is Mix-side ingress).
    int dspOn;
    /// Packed pipe grid depth (16/24; 0 = unknown, skips check).
    int packBits;
    /// Hunt candidate depth (0 = use armed candidateBits).
    int candidateBits;
    uint64_t cadenceSeq;
    uint64_t nowNs;
    /// 1 during same-rate soft keep (join silence with live musicIO does not sticky-close egress).
    int softFeed;
    /// Packed-pipe channel count (0 = unknown).
    int packChannels;
    /// Latest TAP peak; Off->Step requires energy above meter silence.
    float tapPeak;
} QuantapGridHuntSensors;

typedef struct QuantapGridHuntDecision {
    int action;
    int state;
    double candidateHz;
    double nextHz;
    int bits;
    int aliveWindows;
    int stepWindowBudget;
    int mayPlay;
    int shouldReject;
    int confirm16;
    int confirm24;
    int modified24;
    int musicIO;
    int absorb;
    int silent;
    int lost;
    double cadenceHz;
    double packHz;
    double tapHz;
    int why;
    /// 1 after cadence-lost since arm (probe only).
    int seenCadenceGap;
    /// 1 when noWindow slidingOff dwell step was suppressed for lock confirm.
    int stepSuppressed;
    /// Ms from candidate park/Set arm to this decision (-1 = unknown).
    int parkToMs;
    /// Cadence seq stamped at candidate Set/arm.
    uint64_t armCadenceSeq;
    /// 1 = host must apply (park/lock/step/held/rehunt); 0 = wait (avoids MainActor hop).
    int apply;
    /// Newest samples to drop on step leaving lock, from first off-unit-dyadic frame.
    int cutFrames;
    float tapPeak;
    float meanBest;
    float messyRate;
    int hardResidual;
    int ioprocBadCount;
    int ioprocFrames;
} QuantapGridHuntDecision;

#ifdef __clang__
#pragma clang assume_nonnull end
#endif
