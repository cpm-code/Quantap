#pragma once

void resetCadenceTight(QuantapGridHunt* hunt);
void creditCleanGoodSamples(QuantapGridHunt* hunt, int frames);
int snappedIoprocFrames(int rawFrames);
void applyHuntStep(
    QuantapGridHunt* hunt,
    QuantapGridHuntDecision* d,
    double candidate,
    uint64_t seenSeq);
int alreadyLockedAtCandidate(const QuantapGridHunt* hunt, double candidateHz);
int noteLockedSourceOff(QuantapGridHunt* hunt, const QuantapGridHuntSensors& sensors, int lockedHere, int sawIoproc, int snappedFrames, int depthFrames);
int heldCleanWindowAtCandidate(QuantapGridHunt* hunt, const QuantapGridHuntSensors& sensors, int* bitsOut);

void logDecision(
    QuantapGridHunt* h,
    const QuantapGridHuntDecision& d,
    uint64_t nowNs);
void publishLast(
    QuantapGridHunt* h,
    const QuantapGridHuntDecision& d,
    uint64_t nowNs);
void publishApply(
    QuantapGridHunt* h,
    const QuantapGridHuntDecision& d,
    uint64_t nowNs);
QuantapGridHuntDecision blankDecision(const QuantapGridHunt* h);
void quantap_grid_ioproc_clear(QuantapGridHunt* hunt);
void quantap_grid_ioproc_log_set(QuantapGridHunt* hunt);
void quantap_grid_ioproc_note(
    QuantapGridHunt* hunt, const QuantapGridHuntSensors& sensors, int cadenceJustOpened);
/// Returns 1 to play, 2 to step, or 0 to wait.
/// Off→Step uses huntWait after silence, or noGapWait when energy never dropped.
int quantap_grid_ioproc_decide(
    QuantapGridHunt* hunt,
    int bits,
    int packAtCandidate,
    int thisOff,
    float tapPeak);
int quantap_grid_ioproc_locked_off(
    QuantapGridHunt* hunt, const QuantapGridHuntSensors& sensors,
    int lockedHere, int sawIoproc, int snappedFrames, int depthFrames);

QuantapGridHuntDecision huntVoteAfterCadence(
    QuantapGridHunt* hunt,
    const QuantapGridHuntSensors& sensors,
    QuantapGridHuntDecision d,
    double candidate,
    int sawIoproc,
    int frames,
    int bitsNow,
    int cadenceJustOpened);

int pinFrames();
void pushNote(const char* text);
int unitsOf(int frames);
void addFrames(int* slot, int frames);
void logIoproc(QuantapGridHunt* hunt, int off, int cleanNeed, int offAllow, const char* phase);
int roundedHz(double hz);

/// Resets post-cadence off count and log latches while preserving since-set frames.
inline void quantap_grid_ioproc_on_cadence_reset(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    hunt->ioPastCadence = 0;
    hunt->ioPostOffFrames = 0;
    hunt->ioLoggedCadence = 0;
    hunt->ioLoggedWait = 0;
    hunt->ioEarlyReady = 0;
    hunt->ioLogCleanUnits = -1;
    hunt->ioLogOffUnits = -1;
    hunt->ioLogVerdict = 0;
}
