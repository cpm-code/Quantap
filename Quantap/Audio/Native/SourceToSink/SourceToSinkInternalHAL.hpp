#pragma once

Slot* find(const QuantapControl* control);
Slot* live();
void unbindSlot(QuantapControl* control);
void testClearSlots();
Slot* findLoop(const quantap::control::ControlLoop* loop);
Slot* claim(QuantapControl* control);
int armTimer(Slot* slot, uint64_t ns);
int armListenEgressWait(Slot* slot);
int slotMayOpenEgress(Slot* slot);
int halMayAcceptEgress(Slot* slot);
void halBeginLiveRateHandoff(Slot* slot);
void halStepLiveRateHandoff(Slot* slot);
void halCancelLiveRateHandoff(Slot* slot);
void tellMusicGoToZero(Slot* slot);
void halRestartTrackFromZeroAfterHunt(Slot* slot);
void halResetPostLockRestartState(Slot* slot, bool keepCause);
void finish(Slot* slot);
void startStep(Slot* slot);
/// User Start may open; an in-progress Stop (cancel) keeps the sleep stop.
void clearSleepStopForStart(Slot* slot);
void clearDeviceChangeResumeForStart(Slot* slot);
void markDeviceChangeResumeIfPlaying(Slot* slot);
void clearDeviceChangeResumeOnStop(Slot* slot);
void noteDeviceChangeStop(Slot* slot);
int postStop(Slot* slot);
/// Rolls back busy/playing/job if queue is full so Start/Stop isn't stranded without a runner.
int postStepEntryOrRollBack(Slot* slot, QuantapControl* control);
void noteSystemPower(Slot* slot, int asleep);
void monitorStep(Slot* slot);
void stopStep(Slot* slot);
int32_t stepEntry(void* raw);
QuantapPCMRing* halEnsureRing(QuantapPCMRing* existing);
void halPublish(Slot* slot);
void halWipeHTTPFeed();
int32_t halEgressNewGeneration(Slot* slot, const char* why);
void halCloseFeed(Slot* slot, const char* why, bool dspIngestOff);
void halReopenEgress(Slot* slot);
void halReadCadence(Slot* slot);
void halRefresh(Slot* slot);
void halBindHunt(Slot* slot);
// armListenTriedMask: 0 = wipe denylist; <0 = keep current tried_mask.
void halArmHunt(Slot* slot, int32_t armListenTriedMask = 0);
void halDrainHunt(Slot* slot);
void halDrainHuntPlay(Slot* slot, QuantapGridHunt* hunt, const QuantapGridHuntDecision& decision);
int halHuntRunApplyWake(Slot* slot);
double halHuntResweepHz(const QuantapGridHuntDecision& decision);
void halHuntWaitAudioKick(Slot* slot);
void halPublishSourceFacts(Slot* slot);
void halPromoteSameRateDepthIfNeeded(Slot* slot);
void halQueueSameRateDepthPromote(Slot* slot);
int32_t musicPID();
int pidStillMusic(int32_t pid);
int halInstall(Slot* slot);
int halArm(Slot* slot);
void halPrepare(Slot* slot);
int halPark(Slot* slot);
int halAdoptTapNominal(Slot* slot);
void halEnsureMixPark(Slot* slot, const char* reason);
int halMixDumpIsLoopback(const Slot* slot);
int halDefaultOnMixDump(const Slot* slot);
void halLogSourceToSinkRoute(Slot* slot, const char* why);
int halLaunchRoute(Slot* slot);
int halProbeMusicIsRunningOutput(const Slot* slot);
void halLogMixStreamProbe(Slot* slot);
/// Bounce System Default Local DAC → mix dump so Music rebinds stream 0.
void halKickMusicOutputGraph(Slot* slot, int32_t force = 0);
void halMaybeSilentSourceNudge(Slot* slot, float tapPeak);
void halQueuePauseHoldReopen(Slot* slot);
void halPauseHoldFreezeFIR(Slot* slot);
void halMuteKeptFillForSeek(Slot* slot);
bool halPauseHoldMayReopen(const Slot* slot, const QuantapGridHuntDecision& last, int gated, double audioLockedHz);
bool halPauseHoldDefersDAC(const Slot* slot);
int halPauseHoldReopen(Slot* slot);
void halHuntStepTo(Slot* slot, double hz, int32_t triedMask);
void halMusicPlayKickApply(Slot* slot, double confirmedTrackHz);
/// Control-loop only.
void halMusicPlayKick(Slot* slot);
/// Control-loop only (idempotent).
void halAllowMixParkRun(Slot* slot);
QuantapMixClockRoute halMixRoute(const Slot* slot);
int halMix(Slot* slot, int mixPath = quantapMixPathStartIngest);
int halSetOutputClock(Slot* slot, double rate);
int32_t queueOnControlLoop(Slot* slot, QuantapControlRunFn fn);
int32_t allowMixParkEntry(void* raw);
int32_t musicPlayKickEntry(void* raw);
Yield halStartRenderer(Slot* slot);
int halOpenDAC(Slot* slot);
/// 1: unit stopped or was not running. 0: stop still failed after one retry.
int halStopRunningAU(Slot* slot);
int halUninitAU(AudioUnit unit);
int halDisposeAU(AudioUnit unit);
void halNoteAUClient(Slot* slot, const AudioStreamBasicDescription& client);
void halNotePhysical(Slot* slot, const QuantapPhysicalASBD& physical);
int halBringUpAU(Slot* slot, AudioUnit unit, double egress, int start);
int halFailOpenDAC(Slot* slot);
inline const char* integerClientBlock(double egress, uint32_t dacMaxHz, int atRate, int gotFloat) {
    if (dacMaxHz >= quantap_pcm_min_rate() && egress > static_cast<double>(dacMaxHz) + 0.5) {
        return "rate-over-max";
    }
    if (atRate == 0) {
        return "rate-timeout";
    }
    return gotFloat != 0 ? "int-refused" : nullptr;
}
int halFailIntegerClient(Slot* slot, double rate, double physicalHz, const char* why);
int halConfigureDSP(Slot* slot);
/// Detach unpublishes, destroys, and nulls `eq`; call after the run joins.
int halAttachTone(QuantapToneEQ* eq, double hz);
void halDetachTone(QuantapToneEQ*& eq);
void halApplyLiveRunCommands(Slot* slot);
float halVolumeGain(const Slot* slot);
/// Snap deadline to last software-equivalent gain so reopen cannot play unity PCM before chip is confirmed.
void halRestorePlaybackGain(Slot* slot, const char* why);
void applyStagedDSPSettings(Slot* slot);
/// Capture-parity Mix Hz (monitor may have stamped Mix×L).
void halPublishDSPMixRate(Slot* slot);
int halDSPNeedsConfigure(const Slot* slot);
void halListen(Slot* slot, int retryPass = 0);
void halStopIngest(Slot* slot);
int halStopTapIO(Slot* slot);
void halRelease(Slot* slot);
void halStealDefault(Slot* slot);
void halRestoreDefault(Slot* slot);
void halTeardownDSP(Slot* slot, bool keepIngress = false);
int halRetargetAU(Slot* slot);
/// 1: physical rate still lags. 0: matched or unmeasured. -1: ten polls spent.
int integerClientRateStillLags(Slot* slot, double egress);
double halEgressRate(const Slot* slot);

inline int32_t dacChromeUnitAttached(const Slot& slot) {
    return (slot.hal.unit != nullptr && slot.hal.output != 0) ? 1 : 0;
}

inline int32_t dacChromeSessionPlaying(const Slot& slot) {
    return slot.playing != 0 ? 1 : 0;
}
