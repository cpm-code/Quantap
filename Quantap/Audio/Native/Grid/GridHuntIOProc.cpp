#include "GridHuntAllowanceDoor.h"
#include "GridHuntInternal.hpp"
#include "MusicRateSeedDoor.h"

#include <cmath>

enum { kDialCount = 4,
       kFamilyCount = 3,
       kDialMax = 64 };

// [44.1/48, 88.2/96, 176.4/192] x [huntWait, clean, scrub, noGapWait].
static const int kDefault[kFamilyCount][kDialCount] = {
    {2, 2, 2, 4},
    {4, 2, 4, 8},
    {8, 4, 8, 16}};

static std::atomic<int> gDial[kFamilyCount][kDialCount];

int pinFrames() { return quantapTapIOProcFrames; }
static int familyIndex(double hz) {
    const int bit = quantap_grid_hunt_rate_mask_bit(hz);
    if (bit < 0 || bit >= quantapGridHuntRateCount) return -1;
    return bit / 2;
}

static int minFor(int fam, int dial) {
    if (fam < 0 || fam >= kFamilyCount || dial < 0 || dial >= kDialCount) {
        return kDefault[0][0];
    }
    return kDefault[fam][dial];
}
static int clampDial(int fam, int dial, int count) {
    const int lo = minFor(fam, dial);
    if (count < lo) return lo;
    if (count > kDialMax) return kDialMax;
    return count;
}
static int defaultCount(double hz, int dial) {
    if (dial < 0 || dial >= kDialCount) return kDefault[0][0];
    const int fam = familyIndex(hz);
    if (fam >= 0) return kDefault[fam][dial];
    // File rates above the hunt ladder keep the 192 kHz family's duration.
    const double fileHz = quantap_file_play_rate_hz(hz);
    if (fileHz > kPCMRate192000) {
        const int base = kDefault[kFamilyCount - 1][dial];
        const int scaled = static_cast<int>(std::llround(static_cast<double>(base) * fileHz / kPCMRate192000));
        if (scaled < base) return base;
        if (scaled > kDialMax) return kDialMax;
        return scaled;
    }
    return kDefault[0][dial];
}

void pushNote(const char* text) {
    if (text == nullptr || text[0] == '\0') return;
    if (!quantap_rt_log_allows(quantapLogAmountGeneral)) return;
    QuantapRTLogRecord record = quantap_rt_log_record_zero();
    record.amount = (uint8_t)quantapLogAmountGeneral;
    record.kind = (uint8_t)quantapRTLogKindNote;
    record.component = (uint32_t)quantapLogComponentHunt;
    quantap_rt_log_record_set_text(&record, text);
    (void)quantap_rt_log_push(&record);
}
int unitsOf(int frames) {
    const int pin = pinFrames();
    if (frames <= 0 || pin <= 0) return 0;
    return frames / pin;
}
void addFrames(int* slot, int frames) {
    if (slot == nullptr || frames <= 0) return;
    if (*slot > INT_MAX - frames)
        *slot = INT_MAX;
    else
        *slot += frames;
}
int quantap_grid_ioproc_count(double hz, int dial) {
    if (dial < 0 || dial >= kDialCount) return defaultCount(hz, quantapIOProcDialHuntWait);
    const int fam = familyIndex(hz);
    if (fam < 0) return defaultCount(hz, dial);
    const int stored = gDial[fam][dial].load(std::memory_order_relaxed);
    const int lo = minFor(fam, dial);
    return stored < lo ? defaultCount(hz, dial) : stored;
}

void quantap_grid_ioproc_set(double hz, int dial, int count) {
    const int fam = familyIndex(hz);
    if (fam < 0 || dial < 0 || dial >= kDialCount) return;
    int c = clampDial(fam, dial, count);
    // Keep clean <= scrub so early Release stays reachable before the scrub wall.
    if (dial == quantapIOProcDialClean) {
        const int scrub = quantap_grid_ioproc_count(hz, quantapIOProcDialScrub);
        if (c > scrub) c = scrub;
    }
    gDial[fam][dial].store(c, std::memory_order_relaxed);
    if (dial == quantapIOProcDialScrub) {
        const int cleanLo = minFor(fam, quantapIOProcDialClean);
        const int cleanStored = gDial[fam][quantapIOProcDialClean].load(
            std::memory_order_relaxed);
        const int cleanEff = cleanStored < cleanLo
                                 ? defaultCount(hz, quantapIOProcDialClean)
                                 : cleanStored;
        if (cleanEff > c) {
            const int pulled = c < cleanLo ? cleanLo : c;
            gDial[fam][quantapIOProcDialClean].store(
                pulled, std::memory_order_relaxed);
        }
    }
}

void quantap_grid_ioproc_reset_dials(void) {
    for (int f = 0; f < kFamilyCount; ++f) {
        for (int d = 0; d < kDialCount; ++d) gDial[f][d].store(0, std::memory_order_relaxed);
    }
}

int quantap_grid_ioproc_min(void) {
    int m = kDefault[0][0];
    for (int f = 0; f < kFamilyCount; ++f) {
        for (int d = 0; d < kDialCount; ++d) {
            if (kDefault[f][d] < m) m = kDefault[f][d];
        }
    }
    return m;
}
int quantap_grid_ioproc_max(void) { return kDialMax; }

int quantap_grid_ioproc_scrub_frames(double hz) {
    return quantap_grid_hunt_allowance_scrub_frames(hz);
}

int quantap_grid_ioproc_dial(int op, double hz, int dial, int value) {
    switch (op) {
    case quantapIOProcOpCount:
        return quantap_grid_ioproc_count(hz, dial);
    case quantapIOProcOpSet:
        quantap_grid_ioproc_set(hz, dial, value);
        return quantap_grid_ioproc_count(hz, dial);
    case quantapIOProcOpReset:
        quantap_grid_ioproc_reset_dials();
        return 0;
    case quantapIOProcOpMin: {
        if (dial >= 0 && dial < kDialCount) {
            const int fam = familyIndex(hz);
            if (fam >= 0) return minFor(fam, dial);
        }
        return quantap_grid_ioproc_min();
    }
    case quantapIOProcOpMax:
        return kDialMax;
    case quantapIOProcOpDefault:
        return defaultCount(hz, dial);
    case quantapIOProcOpPin:
        return pinFrames();
    case quantapIOProcOpScrubFrames:
        return quantap_grid_ioproc_scrub_frames(hz);
    case quantapIOProcOpMsCenti: {
        const double rate = hz > 1.0 ? hz : kPCMMinRate;
        const int n = value > 0 ? value : quantap_grid_ioproc_count(hz, dial);
        const double ms = (double)n * (double)pinFrames() / rate * 1000.0;
        if (!std::isfinite(ms) || ms <= 0.0) return 0;
        const long long centi = (long long)std::llround(ms * 100.0);
        if (centi > INT_MAX) return INT_MAX;
        return (int)centi;
    }
    default:
        return 0;
    }
}

int quantap_grid_hunt_src_clear_out_windows(double hz) {
    return quantap_grid_ioproc_count(hz, quantapIOProcDialHuntWait);
}

void quantap_grid_hunt_reset_src_clear_out_windows(void) {
    quantap_grid_ioproc_reset_dials();
}
void quantap_grid_ioproc_clear(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    hunt->ioDiscardLeft = pinFrames();
    hunt->ioSinceFrames = 0;
    hunt->ioCleanFrames = 0;
    hunt->ioLookOffFrames = 0;
    hunt->ioPostOffFrames = 0;
    hunt->ioEnergyRun = 0;
    hunt->ioOffNeedLong = 1;
    hunt->ioPastCadence = 0;
    hunt->ioEarlyReady = 0;
    hunt->ioLoggedCadence = 0;
    hunt->ioLoggedWait = 0;
    hunt->ioHold00 = 0;
    hunt->ioLogCleanUnits = -1;
    hunt->ioLogOffUnits = -1;
    hunt->ioLogVerdict = 0;
    hunt->ioLogScrubUnits = -1;
}

void quantap_grid_ioproc_log_set(QuantapGridHunt* hunt) {
    if (hunt == nullptr) return;
    quantap_grid_ioproc_clear(hunt);
    const double hz = hunt->candidateHz;
    quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                            "grid-hunt set hz=%d discard=1 ioproc (%d smp) huntWait=%d cleanNeed=%d scrub=%d",
                            quantap_round_hz(hz), pinFrames(),
                            quantap_grid_ioproc_count(hz, quantapIOProcDialHuntWait),
                            quantap_grid_ioproc_count(hz, quantapIOProcDialClean),
                            quantap_grid_ioproc_count(hz, quantapIOProcDialScrub));
}
static int callbackOff(const QuantapGridHuntSensors& s) {
    if (s.ioprocBudget > 0) return s.ioprocBadCount > 0 ? 1 : 0;
    return s.slidingOff ? 1 : 0;
}

void logIoproc(QuantapGridHunt* hunt, int off, int cleanNeed, int offAllow, const char* phase) {
    const int cleanU = unitsOf(hunt->ioCleanFrames);
    const int offU = unitsOf(hunt->ioPostOffFrames);
    const int verdict = off ? 2 : 1;
    const int sameOther = verdict == hunt->ioLogVerdict && offU == hunt->ioLogOffUnits;
    if (sameOther && cleanU == hunt->ioLogCleanUnits) {
        return;
    }
    enum { kCleanLogEvery = 200 };
    if (sameOther) {
        const int prev = hunt->ioLogCleanUnits;
        if (prev >= 0 && cleanU - prev < kCleanLogEvery) {
            return;
        }
    }
    hunt->ioLogVerdict = verdict;
    hunt->ioLogCleanUnits = cleanU;
    hunt->ioLogOffUnits = offU;
    quantap_rt_log_notef_at(
        quantapLogAmountDebug,
        quantapLogComponentHunt,
        "grid-hunt ioproc hz=%d phase=%s verdict=%s clean=%d/%d off=%d/%d",
        quantap_round_hz(hunt->candidateHz), phase, off ? "off" : "clean",
        cleanU, cleanNeed, offU, offAllow);
}

void quantap_grid_ioproc_note(
    QuantapGridHunt* hunt, const QuantapGridHuntSensors& sensors, int cadenceJustOpened) {
    if (hunt == nullptr) return;
    // Setup Wait counts only off-grid IOProcs with energy; until silence is seen, walk uses noGapWait.
    const int noEnergy =
        sensors.silent || !quantap_grid_hunt_tap_has_energy(sensors.tapPeak);
    if (noEnergy) {
        hunt->ioPostOffFrames = 0;
        hunt->ioEnergyRun = 0;
        hunt->ioOffNeedLong = 0;
    }
    const int skip = !sensors.musicIO || sensors.lost || sensors.windowSparse || noEnergy;
    const int frames = (!skip && sensors.ioprocFrames > 0) ? sensors.ioprocFrames : 0;
    const int off = frames > 0 ? callbackOff(sensors) : 0;
    if (frames > 0) addFrames(&hunt->ioSinceFrames, frames);
    const int look = frames > 0 && (!hunt->cadenceReady || (cadenceJustOpened && !hunt->ioPastCadence));
    if (look) {
        int drop = frames < hunt->ioDiscardLeft ? frames : hunt->ioDiscardLeft;
        if (drop < 0) drop = 0;
        hunt->ioDiscardLeft -= drop;
        const int kept = frames - drop;
        // Hunt accumulates clean and off frames independently without resetting clean on off.
        if (off)
            addFrames(&hunt->ioLookOffFrames, kept);
        else
            addFrames(&hunt->ioCleanFrames, kept);
    } else if (off) {
        if (hunt->ioEnergyRun && hunt->ioPostOffFrames == 0) {
            hunt->ioOffNeedLong = 1;
        }
        addFrames(&hunt->ioPostOffFrames, frames);
    } else {
        addFrames(&hunt->ioCleanFrames, frames);
    }
    if (frames > 0 && !noEnergy) hunt->ioEnergyRun = 1;
    if (hunt->cadenceReady && !hunt->ioLoggedCadence) {
        const double cand = hunt->candidateHz;
        const double measured = sensors.measuredHz;
        const double err = (cand > 1.0 && std::isfinite(measured))
                               ? (measured - cand) / cand * 100.0
                               : 0.0;
        const int sinceU = unitsOf(hunt->ioSinceFrames);
        const double ms = cand > 1.0 ? (double)hunt->ioSinceFrames / cand * 1000.0 : 0.0;
        const int cleanNeed = quantap_grid_ioproc_count(cand, quantapIOProcDialClean);
        const int huntWait = quantap_grid_ioproc_count(cand, quantapIOProcDialHuntWait);
        const int examined = unitsOf(hunt->ioCleanFrames + hunt->ioLookOffFrames);
        const int cleanU = unitsOf(hunt->ioCleanFrames);
        const int lookOff = unitsOf(hunt->ioLookOffFrames);
        quantap_rt_log_notef_at(
            quantapLogAmountDebug,
            quantapLogComponentHunt,
            "grid-hunt cadence hz=%d measured=%d err=%+.2f%% sinceSet=%d ioproc (%d smp %.2f ms) huntWait=%d cleanNeed=%d scrub=%d",
            quantap_round_hz(cand), quantap_round_hz(measured), err, sinceU,
            hunt->ioSinceFrames, ms, huntWait, cleanNeed,
            quantap_grid_ioproc_count(cand, quantapIOProcDialScrub));
        quantap_rt_log_notef_at(
            quantapLogAmountDebug,
            quantapLogComponentHunt,
            "grid-hunt look-back hz=%d examined=%d ioproc clean=%d off=%d need=%d",
            quantap_round_hz(cand), examined, cleanU, lookOff, cleanNeed);
        hunt->ioEarlyReady = cleanU >= cleanNeed ? 1 : 0;
        hunt->ioLoggedCadence = 1;
        if (!hunt->ioEarlyReady && !hunt->ioLoggedWait) {
            quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                    "grid-hunt wait hz=%d off=%d/%d",
                                    quantap_round_hz(cand), unitsOf(hunt->ioPostOffFrames), huntWait);
            hunt->ioLoggedWait = 1;
        }
    }
    if (hunt->cadenceReady) hunt->ioPastCadence = 1;
    if (hunt->cadenceReady && frames > 0) {
        logIoproc(
            hunt, off,
            quantap_grid_ioproc_count(hunt->candidateHz, quantapIOProcDialClean),
            quantap_grid_ioproc_count(hunt->candidateHz, quantapIOProcDialHuntWait),
            "hunt");
    }
}

int quantap_grid_ioproc_decide(
    QuantapGridHunt* hunt,
    int bits,
    int packAtCandidate,
    int thisOff,
    float tapPeak) {
    if (hunt == nullptr || !hunt->cadenceReady) return 0;
    const double hz = hunt->candidateHz;
    const int cleanNeed = quantap_grid_ioproc_count(hz, quantapIOProcDialClean);
    const int huntWait = quantap_grid_ioproc_count(hz, quantapIOProcDialHuntWait);
    const int noGapWait = quantap_grid_ioproc_count(hz, quantapIOProcDialNoGapWait);
    const int need = hunt->ioOffNeedLong ? noGapWait : huntWait;
    const int cleanU = unitsOf(hunt->ioCleanFrames);
    const int offU = unitsOf(hunt->ioPostOffFrames);
    const int haveBits = bits == 16 || bits == 24;
    if (!thisOff && haveBits && packAtCandidate && cleanU >= cleanNeed) {
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt lock hz=%d bits=%d early=%d clean=%d/%d",
                                quantap_round_hz(hz), bits, hunt->ioEarlyReady ? 1 : 0, cleanU, cleanNeed);
        return 1;
    }
    // After silence: huntWait; continuous energy (incl. no-gap track change): noGapWait.
    if (thisOff && offU >= need && quantap_grid_hunt_tap_has_energy(tapPeak)) {
        const double next = quantap_grid_hunt_next_candidate(hz, hunt->triedMask);
        quantap_rt_log_notef_at(quantapLogAmountGeneral, quantapLogComponentHunt,
                                "grid-hunt off-grid hz=%d why=gridOff allowance=%d/%d next=%d",
                                quantap_round_hz(hz), offU, need, quantap_round_hz(next));
        return 2;
    }
    return 0;
}

void quantap_grid_hunt_add_callback_frames(
    QuantapGridHunt* hunt, int frames, uint64_t* previousUnits, uint64_t* nowUnits) {
    const int pin = pinFrames();
    uint64_t prevFrames = 0;
    uint64_t nowFrames = 0;
    if (hunt != nullptr && frames > 0) {
        prevFrames = hunt->callbackFrames.fetch_add((uint64_t)frames, std::memory_order_acq_rel);
        nowFrames = prevFrames + (uint64_t)frames;
    } else if (hunt != nullptr) {
        prevFrames = hunt->callbackFrames.load(std::memory_order_acquire);
        nowFrames = prevFrames;
    }
    const uint64_t prevU = pin > 0 ? prevFrames / (uint64_t)pin : 0;
    const uint64_t nowU = pin > 0 ? nowFrames / (uint64_t)pin : 0;
    if (previousUnits != nullptr) *previousUnits = prevU;
    if (nowUnits != nullptr) *nowUnits = nowU;
}
