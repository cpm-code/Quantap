#include "SilenceKindBridge.h"

#include "DACDeadline.h"
#include "FixedText.hpp"
#include "MusicPostLockBridge.h"
#include "TapPath.h"
#include "TrackRateNotify.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr uint64_t kMsNs = 1'000'000ULL;
constexpr uint64_t kSettleCapNs = 2000 * kMsNs;
constexpr uint64_t kGraceNs = 1000 * kMsNs;
constexpr uint64_t kRedAfterNs = 10'000 * kMsNs;
constexpr double kZeroSeconds = 2.0;
constexpr float kQuietGain = 0.0005f;

struct KindSpec {
    uint64_t enterNs;
    uint64_t exitNs;
    int32_t card;
    const char* label;
    const char* help;
};

constexpr KindSpec kKinds[] = {
    {0, 0, quantapSilenceCardNone, "", ""},
    {0, 300 * kMsNs, quantapSilenceCardDAC, "muted", "Output muted on purpose — fading for a switch or hold."},
    {300 * kMsNs, 0, quantapSilenceCardSource, "paused", "Source paused — play Music"},
    {250 * kMsNs, 300 * kMsNs, quantapSilenceCardDAC, "switching", "Changing rate or DSP — sound resumes in a moment."},
    {1000 * kMsNs,
     300 * kMsNs,
     quantapSilenceCardSource,
     "no input",
     "Music is playing but no Source audio has arrived for over a second. Quantap can't hear Music. Try pausing and "
     "playing Music, or Stop/Start."},
    {1000 * kMsNs, 300 * kMsNs, quantapSilenceCardNone, "", ""},
    {0,
     0,
     quantapSilenceCardSource,
     "silent",
     "Music is playing digital silence (all-zero samples). Nothing is wrong in Quantap."},
};

constexpr int32_t kKindCount = int32_t(sizeof(kKinds) / sizeof(kKinds[0]));
bool validKind(int32_t kind) { return kind >= 0 && kind < kKindCount; }
bool quiet(float g) { return !std::isfinite(g) || g < kQuietGain; }

bool holdSwitches(int32_t cause) {
    return cause == quantapMusicPostLockHoldMixHuntWait || cause == quantapMusicPostLockHoldStartHog ||
           cause == quantapMusicPostLockHoldKeepProve;
}

bool dacStarvedReason(int32_t reason) {
    return reason == quantapDACStatusPreroll || reason == quantapDACStatusHuntGated ||
           reason == quantapDACStatusEgressClosed || reason == quantapDACStatusNotLive ||
           reason == quantapDACStatusNoRing || reason == quantapDACStatusOversize;
}
bool dacNotYetPlaying(const QuantapSilenceFacts& f) {
    return f.haveDAC == 0 || f.egressAccepting == 0 || dacStarvedReason(f.dacReason);
}

uint64_t delayFor(int32_t from, int32_t to) {
    const uint64_t exit = validKind(from) ? kKinds[from].exitNs : 0;
    const uint64_t enter = validKind(to) ? kKinds[to].enterNs : 0;
    if (to == quantapSilenceKindNone) return exit;
    if (from == quantapSilenceKindNone) return enter;
    return std::max(exit, enter);
}

int32_t toneFor(int32_t kind, uint64_t shownForNs) {
    if (kind != quantapSilenceKindNoInput && kind != quantapSilenceKindLost) return quantapSilenceToneSecondary;
    return shownForNs >= kRedAfterNs ? quantapSilenceToneRed : quantapSilenceToneOrange;
}

void storeKeys(QuantapSilenceBridgeState& s, const QuantapSilenceFacts& f) {
    s.keyParkHz = f.parkHz;
    s.keyEgressHz = f.egressHz;
    s.keyDSPOn = f.dspOn;
    s.keyHandoff = f.liveRateHandoff;
    s.keyHoldCause = f.holdCause;
}

bool keysChanged(const QuantapSilenceBridgeState& s, const QuantapSilenceFacts& f) {
    return s.keyParkHz != f.parkHz || s.keyEgressHz != f.egressHz || s.keyDSPOn != f.dspOn ||
           s.keyHandoff != f.liveRateHandoff || s.keyHoldCause != f.holdCause;
}

void storeCounters(QuantapSilenceBridgeState& s, const QuantapSilenceFacts& f) {
    s.pathID = f.pathID;
    s.handoffID = f.handoffID;
    s.dspID = f.dspID;
    s.tapCallbacks = f.tapCallbacks;
    s.tapDrops = f.tapDrops;
    s.dspTapFrames = f.dspTapFrames;
    s.dspEgressBytes = f.dspEgressBytes;
}

bool countersRestarted(const QuantapSilenceBridgeState& s, const QuantapSilenceFacts& f) {
    return f.pathID != s.pathID || f.handoffID != s.handoffID || f.dspID != s.dspID ||
           f.tapCallbacks < s.tapCallbacks || f.tapDrops < s.tapDrops || f.dspTapFrames < s.dspTapFrames ||
           f.dspEgressBytes < s.dspEgressBytes;
}

struct Raw {
    uint32_t bits = 0;
    int32_t lostSub = quantapSilenceSubNone;
    int32_t skip = 0;
    bool switchingHeld = false;
};

// Exact zeros are skipped by egress hold on purpose, never lost audio.
void classifyLost(const QuantapSilenceFacts& f, const QuantapSilenceBridgeState& s, Raw& r) {
    const uint64_t dCb = f.tapCallbacks - s.tapCallbacks;
    const uint64_t dDrop = f.tapDrops - s.tapDrops;
    if (f.zeroRunFrames != 0) return;
    if ((dCb > 0 && f.writeSkip != 0) || dDrop > 0) {
        r.lostSub = quantapSilenceSubSource;
        r.skip = dCb > 0 ? f.writeSkip : 0;
        return;
    }
    if (dCb == 0) return;
    const uint64_t dTap = f.dspTapFrames - s.dspTapFrames;
    const uint64_t dOut = f.dspEgressBytes - s.dspEgressBytes;
    if (f.processHop == 2 && (f.dspID == 0 || dTap == 0 || dOut == 0)) {
        r.lostSub = (dTap == 0 && f.ingressBytes == 0) ? quantapSilenceSubDSPNoInput : quantapSilenceSubDSPIdle;
        return;
    }
    if (f.haveDAC != 0 &&
        (dacStarvedReason(f.dacReason) ||
         (f.dacReason == quantapDACStatusShort && quantap_dac_underrun_streak_counts(f.underrunStreak) != 0))) {
        r.lostSub = quantapSilenceSubDAC;
    }
}

Raw classifyState(const QuantapSilenceFacts& f, const QuantapSilenceBridgeState& s, uint64_t nowNs) {
    Raw r;
    r.bits |= quantapSilenceBitPlaying;
    if (f.haveDAC != 0 && f.egressAccepting != 0 && f.dacReason == quantapDACStatusPlayed && quiet(f.gain) &&
        quiet(f.fadeTo) && !quiet(f.volumeGain)) {
        r.bits |= quantapSilenceBitMuted;
    }
    if (f.musicRunningOutput == 0) r.bits |= quantapSilenceBitPaused;
    // A hold cause or hunt phase left over while the DAC plays audibly is stale, not a switch.
    const bool huntOrHold = holdSwitches(f.holdCause) || f.gridPhase == quantapTrackRatePhaseHunting ||
                            f.gridPhase == quantapTrackRatePhaseHandingOff;
    r.switchingHeld = f.liveRateHandoff != 0 || (huntOrHold && (dacNotYetPlaying(f) || quiet(f.gain) || quiet(f.fadeTo)));
    const bool settling = nowNs - s.lastTransitionNs < kSettleCapNs && dacNotYetPlaying(f);
    if (r.switchingHeld || settling) r.bits |= quantapSilenceBitSwitching;
    return r;
}

void classifyFlow(const QuantapSilenceFacts& f, const QuantapSilenceBridgeState& s, bool deltasValid, bool graced, Raw& r) {
    if (f.musicRunningOutput == 0) return;
    if (deltasValid && !graced) {
        if (f.ioArmed != 0 && f.tapCallbacks == s.tapCallbacks && f.tapDrops == s.tapDrops) {
            r.bits |= quantapSilenceBitNoInput;
        }
        classifyLost(f, s, r);
        if (r.lostSub != quantapSilenceSubNone) r.bits |= quantapSilenceBitLost;
    }
    // After settle window, closed egress is a DAC reason even without DAC status or TAP delta.
    if ((r.bits & quantapSilenceBitSwitching) == 0 && dacNotYetPlaying(f)) {
        r.bits |= quantapSilenceBitLost;
        if (r.lostSub == quantapSilenceSubNone) r.lostSub = quantapSilenceSubDAC;
    }
    if (f.tapHz > 0 && static_cast<double>(f.zeroRunFrames) >= kZeroSeconds * f.tapHz) {
        r.bits |= quantapSilenceBitZeros;
    }
}

QuantapSilenceVerdict shown(const QuantapSilenceBridgeState& s, uint64_t nowNs) {
    QuantapSilenceVerdict v{};
    v.kind = s.kind;
    v.sub = s.sub;
    v.skip = s.skip;
    v.card = quantap_silence_card(s.kind, s.sub);
    v.tone = toneFor(s.kind, nowNs - s.shownSinceNs);
    return v;
}

constexpr const char* kSkipNames[] = {"Source buffers dropped", "ingest off", "held", "pre-roll closed", "cadence",
                                      "pack failed", "rate mismatch", "no data", "bad frame count", "old format"};
static_assert(sizeof(kSkipNames) / sizeof(kSkipNames[0]) == quantapTapWriteSkipStaleGen + 1);
const char* skipName(int32_t skip) {
    return skip > 0 && skip <= quantapTapWriteSkipStaleGen ? kSkipNames[skip] : kSkipNames[0];
}

int32_t writeText(char* buf, int32_t cap, const char* text) {
    if (buf == nullptr || cap <= 0) return 0;
    copyCStr(buf, std::size_t(cap), text);
    return int32_t(std::strlen(buf));
}

} // namespace

extern "C" {

uint64_t quantap_silence_enter_ns(int32_t kind) { return validKind(kind) ? kKinds[kind].enterNs : 0; }
uint64_t quantap_silence_exit_ns(int32_t kind) { return validKind(kind) ? kKinds[kind].exitNs : 0; }
uint64_t quantap_silence_settle_cap_ns(void) { return kSettleCapNs; }
uint64_t quantap_silence_grace_ns(void) { return kGraceNs; }
uint64_t quantap_silence_red_after_ns(void) { return kRedAfterNs; }
double quantap_silence_zero_seconds(void) { return kZeroSeconds; }

int32_t quantap_silence_first_match(uint32_t bits) {
    if ((bits & quantapSilenceBitPlaying) == 0) return quantapSilenceKindNone;
    // A switch fades on purpose: Muted only when nothing is switching.
    if ((bits & quantapSilenceBitMuted) != 0 && (bits & quantapSilenceBitSwitching) == 0) {
        return quantapSilenceKindMuted;
    }
    if ((bits & quantapSilenceBitPaused) != 0) return quantapSilenceKindPaused;
    if ((bits & quantapSilenceBitSwitching) != 0) return quantapSilenceKindSwitching;
    if ((bits & quantapSilenceBitNoInput) != 0) return quantapSilenceKindNoInput;
    if ((bits & quantapSilenceBitLost) != 0) return quantapSilenceKindLost;
    if ((bits & quantapSilenceBitZeros) != 0) return quantapSilenceKindZeros;
    return quantapSilenceKindNone;
}

int32_t quantap_silence_card(int32_t kind, int32_t sub) {
    if (kind == quantapSilenceKindLost) {
        if (sub == quantapSilenceSubSource) return quantapSilenceCardSource;
        if (sub == quantapSilenceSubDSPNoInput || sub == quantapSilenceSubDSPIdle) return quantapSilenceCardDSP;
        if (sub == quantapSilenceSubDAC) return quantapSilenceCardDAC;
        return quantapSilenceCardNone;
    }
    return validKind(kind) ? kKinds[kind].card : quantapSilenceCardNone;
}

QuantapSilenceVerdict quantap_silence_decide(
    const QuantapSilenceFacts* facts,
    QuantapSilenceBridgeState* state,
    uint64_t nowNs) {
    if (state == nullptr) return QuantapSilenceVerdict{};
    QuantapSilenceBridgeState& s = *state;
    if (facts == nullptr || facts->playing == 0) {
        s = QuantapSilenceBridgeState{};
        return QuantapSilenceVerdict{};
    }
    const QuantapSilenceFacts& f = *facts;
    if (s.seeded == 0) {
        s = QuantapSilenceBridgeState{};
        s.seeded = 1;
        s.lastNs = nowNs;
        s.lastTransitionNs = nowNs;
        s.shownSinceNs = nowNs;
        storeKeys(s, f);
        storeCounters(s, f);
        return shown(s, nowNs);
    }
    if (nowNs <= s.lastNs) return shown(s, s.lastNs);
    if (keysChanged(s, f)) {
        s.lastTransitionNs = nowNs;
        storeKeys(s, f);
    }
    Raw r = classifyState(f, s, nowNs);
    const bool switching = (r.bits & quantapSilenceBitSwitching) != 0;
    // Grace after a switch that ended on its own; expired settle cap already waited.
    if (s.prevSwitching != 0 && !switching &&
        (s.prevSwitchingHeld != 0 || nowNs - s.lastTransitionNs < kSettleCapNs)) {
        s.graceUntilNs = nowNs + kGraceNs;
    }
    s.prevSwitching = switching ? 1 : 0;
    s.prevSwitchingHeld = r.switchingHeld ? 1 : 0;
    classifyFlow(f, s, !countersRestarted(s, f), nowNs < s.graceUntilNs, r);
    storeCounters(s, f);
    s.lastNs = nowNs;

    const int32_t kind = quantap_silence_first_match(r.bits);
    const int32_t sub = kind == quantapSilenceKindLost ? r.lostSub : quantapSilenceSubNone;
    const int32_t skip = kind == quantapSilenceKindLost && sub == quantapSilenceSubSource ? r.skip : 0;
    if (kind == s.kind && sub == s.sub) {
        s.candKind = kind;
        s.candSub = sub;
        s.skip = skip;
        return shown(s, nowNs);
    }
    if (kind != s.candKind || sub != s.candSub) {
        s.candKind = kind;
        s.candSub = sub;
        s.candSinceNs = nowNs;
    }
    if (nowNs - s.candSinceNs >= delayFor(s.kind, kind)) {
        if (kind != s.kind) s.shownSinceNs = nowNs;
        s.kind = kind;
        s.sub = sub;
        s.skip = skip;
    }
    return shown(s, nowNs);
}

int32_t quantap_silence_pack(QuantapSilenceVerdict v) {
    return (v.kind & 0xF) | ((v.sub & 0xF) << 4) | ((v.skip & 0xF) << 8) | ((v.tone & 0xF) << 12) |
           ((v.card & 0xF) << 16);
}

QuantapSilenceVerdict quantap_silence_unpack(int32_t code) {
    QuantapSilenceVerdict v{};
    v.kind = code & 0xF;
    v.sub = (code >> 4) & 0xF;
    v.skip = (code >> 8) & 0xF;
    v.tone = (code >> 12) & 0xF;
    v.card = (code >> 16) & 0xF;
    return v;
}

int32_t quantap_silence_label(int32_t kind, int32_t sub, char* buf, int32_t cap) {
    if (kind == quantapSilenceKindLost) {
        if (sub == quantapSilenceSubSource) return writeText(buf, cap, "dropped");
        if (sub == quantapSilenceSubDSPNoInput || sub == quantapSilenceSubDSPIdle) return writeText(buf, cap, "stalled");
        if (sub == quantapSilenceSubDAC) return writeText(buf, cap, "starved");
        return writeText(buf, cap, "");
    }
    return writeText(buf, cap, validKind(kind) ? kKinds[kind].label : "");
}

int32_t quantap_silence_help(int32_t kind, int32_t sub, int32_t skip, char* buf, int32_t cap) {
    if (kind == quantapSilenceKindLost) {
        if (sub == quantapSilenceSubSource) {
            char line[192];
            (void)formatInto(
                line, "Source audio arrives but isn't reaching the next stage (reason: {}).", skipName(skip));
            return writeText(buf, cap, line);
        }
        if (sub == quantapSilenceSubDSPNoInput) return writeText(buf, cap, "Source audio isn't reaching DSP.");
        if (sub == quantapSilenceSubDSPIdle) return writeText(buf, cap, "DSP has input but isn't producing output.");
        if (sub == quantapSilenceSubDAC) {
            return writeText(buf, cap, "DAC is running but its buffer is empty — audio is lost before the DAC.");
        }
        return writeText(buf, cap, "");
    }
    return writeText(buf, cap, validKind(kind) ? kKinds[kind].help : "");
}

int32_t quantap_silence_presentation(
    int32_t code,
    int32_t card,
    char* label,
    int32_t labelCap,
    char* help,
    int32_t helpCap) {
    const QuantapSilenceVerdict v = quantap_silence_unpack(code);
    (void)writeText(label, labelCap, "");
    (void)writeText(help, helpCap, "");
    if (v.kind == quantapSilenceKindNone || v.kind == quantapSilenceKindPaused || card == quantapSilenceCardNone ||
        quantap_silence_card(v.kind, v.sub) != card) {
        return -1;
    }
    (void)quantap_silence_label(v.kind, v.sub, label, labelCap);
    (void)quantap_silence_help(v.kind, v.sub, v.skip, help, helpCap);
    return v.tone;
}

} // extern "C"
