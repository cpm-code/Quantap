#pragma once

Slot* find(const QuantapControl* control);
Slot* live();
void unbindSlot(QuantapControl* control);
void nudgeSlotForMusicVolumeForce(Slot* slot);
void nudgeSlotMain(Slot* slot);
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
int postStop(Slot* slot, int pendingKick = 0);
/// Retries the step post, then runs the step inline if the queue stays full.
int postStepEntryOrRunInline(Slot* slot, QuantapControl* control);
void noteSystemPower(Slot* slot, int asleep);
void monitorStep(Slot* slot);
void stopStep(Slot* slot);
int32_t stepEntry(void* raw);
QuantapPCMRing* halEnsureRing(QuantapPCMRing* existing);
void halPublish(Slot* slot);
void halWipeHTTPFeed();
void halOutputFadeOut(Slot* slot, bool waitBriefly);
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
void cleanupPartialTapInstall(Slot* slot, bool destroyEgressRing);
int createAndBindTap(Slot* slot, AudioObjectID process, const char* tapUUID, const char* aggregateUUID, const char* mixDumpUID, int hasLoopback);
int halArm(Slot* slot);
void halPrepare(Slot* slot);
int halPark(Slot* slot);
int halAdoptTapNominal(Slot* slot);
void halEnsureMixPark(Slot* slot, const char* reason);
int halMixDumpIsLoopback(const Slot* slot);
int halDeviceIsLoopback(
    AudioObjectID device,
    char* outUID,
    size_t uidCap,
    bool assumeOnQueryFail,
    bool* outIdentified = nullptr);
int halCurrentEgressBpf(const Slot* slot, int packedEgress);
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
void halPauseHoldThawFIR(Slot* slot);
void halMuteKeptFillForSeek(Slot* slot);
bool halPauseHoldMayReopen(const Slot* slot, const QuantapGridHuntDecision& last, int gated, double audioLockedHz);
bool halPauseHoldDefersDAC(const Slot* slot);
int halPauseHoldReopen(Slot* slot);
void halHuntStepTo(Slot* slot, double hz, int32_t triedMask);
void halMusicPlayKickApply(Slot* slot, double confirmedTrackHz);
/// Control-loop only.
void halMusicPlayKick(Slot* slot);
QuantapMixClockRoute halMixRoute(const Slot* slot);
int halMix(Slot* slot, int mixPath = quantapMixPathStartIngest);
int halSetOutputClock(Slot* slot, double rate);
int32_t queueOnControlLoop(Slot* slot, QuantapControlRunFn fn);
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
void halPromoteNextTrackPreGain();
void halPromoteNextTrackPreGainAt(uint64_t boundaryByte);
void halClearNextTrackPreGain();
void halResetTrackPreGain();
void halApplyLiveRunCommands(Slot* slot);
float halVolumeGain(const Slot* slot);
/// Snap deadline to last software-equivalent gain so reopen cannot play unity PCM before chip is confirmed.
struct DownstreamConfigRequest {
    double sampleRate = 0;
    int32_t sourceBits = 24;
    int32_t channels = 2;
    uint32_t outputDevice = 0;
    int32_t endpointBits = 24;
    int32_t dspOn = 0;
    int32_t multiplier = 1;
    bool restoreGain = true;
    bool publishDirectLock = true;
    bool dopPassthrough = false;
    const char* why = "downstream";
};
bool halConfigureDownstream(Slot* slot, const DownstreamConfigRequest& req);
bool halResolveRestorePlaybackGain(Slot* slot, float* outGain, bool* outMuted);
void halRestorePlaybackGain(Slot* slot, const char* why);
void halOutputRestoreGain(Slot* slot, const char* why);
bool halDoPShouldMute(Slot* slot);
void applyStagedDSPSettings(Slot* slot);
void movePreClaimDSPIntoSlot(Slot* slot);
void stageDSPState(Slot* slot, const QuantapLivePipelineKernelSnap* kernel, const QuantapSourceToSinkLiveRun& live);
void stageDSPLoudness(Slot* slot, uint64_t code);
void stageDSPCrossfeed(Slot* slot, int32_t code);
void stageDSPBinaural(Slot* slot, int32_t code);
void stageDSPLimitCeiling(Slot* slot, double db);
void resetPreClaimDSPStaging();
Slot* withLiveSlotForDSPStaging(const std::function<void(Slot*)>& fn);
/// Capture-parity Mix Hz (monitor may have stamped Mix×L).
void halPublishDSPMixRate(Slot* slot);
int halDSPNeedsConfigure(const Slot* slot);
int halLocalDACWaitingForDevice(const Slot* slot);
void halListen(Slot* slot, int retryPass = 0);
void halStopIngest(Slot* slot);
int halStopTapIO(Slot* slot);
bool halTeardownMusicTapUpstream(Slot* slot);
void halStopSyntheticFeed(Slot* slot);
void halStopFileFeeder();
void halPublishFileDSPRun(QuantapDSPRun* run);
void halUnpublishFileDSPRun(QuantapDSPRun* run);
int isFilePlaybackActive();
void halStopFileOnDeviceChange(Slot* slot);
void halStopFileForPowerSleep(Slot* slot);
inline std::atomic<int> gQuitCloseStarted{0};
inline bool halQuitCloseStarted() { return gQuitCloseStarted.load(std::memory_order_acquire) != 0; }
void halResetDownstreamBoundary(Slot* slot);
bool runOnSlotControlLoop(Slot* slot, const std::function<void()>& fn);
UpstreamSource halPreferredUpstreamSource();
UpstreamSource slotUpstreamSource(const Slot* slot);
void halSetUpstreamSource(Slot* slot, UpstreamSource next);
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
    return slotPlayingForReader(&slot) != 0 ? 1 : 0;
}

/// Returns the ring in field, creating and publishing one under gTapPathMu if it is empty.
inline QuantapPCMRing* ensureHALRing(Slot* slot, QuantapPCMRing* HAL::* field) {
    if (slot == nullptr) {
        return nullptr;
    }
    if (QuantapPCMRing* existing = copyHALPointer(slot, field)) {
        return existing;
    }
    QuantapPCMRing* created = quantap_pcm_ring_storage_create(kRingBytes);
    if (created == nullptr) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(gTapPathMu);
    if (slot->hal.*field == nullptr) {
        slot->hal.*field = created;
        return created;
    }
    QuantapPCMRing* existing = slot->hal.*field;
    quantap_pcm_ring_storage_destroy(created);
    return existing;
}
