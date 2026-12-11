import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

extension HALDeviceVolumeTests {
    @Test func uSBScorerPrefersInt24OverFloat32ButMixDumpKeepsLayout() {
        let int24 = HALDeviceVolume.physicalFormatScore(bits: 24, isFloat: false, wantBits: 24)
        let float32 = HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: true, wantBits: 24)
        #expect(int24 > float32)
        let wideFor16 = HALDeviceVolume.physicalFormatScore(bits: 24, isFloat: false, wantBits: 16)
        let floatFor16 = HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: true, wantBits: 16)
        #expect(wideFor16 > floatFor16)

        var dump = AudioStreamBasicDescription()
        dump.mSampleRate = StreamFormat.cdRate
        dump.mFormatID = kAudioFormatLinearPCM
        dump.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked
        dump.mBitsPerChannel = 32
        dump.mChannelsPerFrame = 2
        dump.mBytesPerFrame = 8
        dump.mBytesPerPacket = 8
        dump.mFramesPerPacket = 1
        let next = HALDeviceVolume.rateOnlyPhysicalFormat(current: dump, rate: StreamFormat.dvdRate)
        #expect(abs((next.mSampleRate) - (StreamFormat.dvdRate)) <= 0.5)
        #expect(next.mFormatFlags == dump.mFormatFlags)
        #expect(next.mBitsPerChannel == 32)
        #expect(next.mBytesPerFrame == 8)
        #expect(!(HALDeviceVolume.physicalClockMatches(dump, next)))
        let same = HALDeviceVolume.rateOnlyPhysicalFormat(current: dump, rate: StreamFormat.cdRate)
        #expect(HALDeviceVolume.physicalClockMatches(dump, same))
    }

    @Test func volumeModeResolvedTable() {
        let stored: [String?] = [nil, "", "garbage", "SOFTWARE", "software", "hardware"]
        for raw in stored {
            for capable in [false, true] {
                for unknown in [false, true] {
                    for used in [false, true] {
                        let got = DACVolumeMode.resolved(
                            storedRaw: raw,
                            hardwareAvailable: capable,
                            unknown: unknown,
                            alreadyUsedUSB: used
                        )
                        let expectHardware = capable
                            && raw == DACVolumeMode.hardware.rawValue
                            && (!unknown || used)
                        #expect(got == (expectHardware ? .hardware : .software), "stored=\(raw ?? "nil") capable=\(capable) unknown=\(unknown) used=\(used)")
                    }
                }
            }
        }
        #expect(DACVolumeMode.resolved(storedRaw: "hardware", hardwareAvailable: true) == .hardware, "measured two-arg restore")
    }

    @Test func volumeModeStorePerUIDAndLegacyGlobal() {
        #expect(DACVolumeModeStore.strings(from: nil) == [:])
        #expect(DACVolumeModeStore.strings(from: [:]) == [:])
        #expect(DACVolumeModeStore.strings(from: ["a": 1, "b": "hardware", "c": "", "d": "software"]) == ["b": "hardware", "d": "software"])
        #expect(DACVolumeModeStore.raw(byUID: ["x": "hardware"], uid: "", legacyGlobal: "hardware") == nil)
        #expect(DACVolumeModeStore.raw(byUID: [:], uid: "dac", legacyGlobal: nil) == nil)
        #expect(DACVolumeModeStore.raw(byUID: [:], uid: "dac", legacyGlobal: "") == nil)
        #expect(DACVolumeModeStore.raw(byUID: [:], uid: "dac", legacyGlobal: "hardware") == "hardware")
        #expect(DACVolumeModeStore.raw(byUID: ["dac": "software"], uid: "dac", legacyGlobal: "hardware") == "software")
        #expect(DACVolumeModeStore.raw(byUID: ["other": "hardware"], uid: "dac", legacyGlobal: "software") == nil, "populated map must not leak leftover global onto another UID")
        #expect(DACVolumeModeStore.raw(byUID: ["other": "hardware"], uid: "dac", legacyGlobal: "hardware") == nil)
        #expect(DACVolumeModeStore.needsRow(byUID: [:], uid: "dac"))
        #expect(!(DACVolumeModeStore.needsRow(byUID: [:], uid: "")))
        #expect(!(DACVolumeModeStore.needsRow(byUID: ["dac": "hardware"], uid: "dac")))
        #expect(DACVolumeModeStore.needsRow(byUID: ["other": "hardware"], uid: "dac"))
        #expect(DACVolumeModeStore.setting([:], uid: "", mode: .hardware) == [:])
        #expect(DACVolumeModeStore.setting([:], uid: "dac", mode: .hardware) == ["dac": "hardware"])
        #expect(DACVolumeModeStore.setting(["dac": "hardware"], uid: "dac", mode: .software) == ["dac": "software"])
        #expect(DACVolumeModeStore.forget(["dac": "hardware", "ka3": "software"], uid: "dac") == ["ka3": "software"])
        #expect(DACVolumeModeStore.forget(["dac": "hardware"], uid: "") == ["dac": "hardware"])
        #expect(DACVolumeModeStore.clearAll(["dac": "hardware"]) == [:])
        let two = DACVolumeModeStore.setting(["dac": "software"], uid: "ka3", mode: .hardware)
        #expect(two["dac"] == "software")
        #expect(two["ka3"] == "hardware")
        #expect(DACVolumeModeStore.raw(byUID: two, uid: "ka3", legacyGlobal: "software") == "hardware")
        #expect(DACVolumeModeStore.raw(byUID: two, uid: "dac", legacyGlobal: "hardware") == "software")
        #expect(DACVolumeModeStore.picker(restored: .software, sessionWantsHardware: true) == .hardware)
        #expect(DACVolumeModeStore.picker(restored: .hardware, sessionWantsHardware: false) == .hardware)
        #expect(DACVolumeModeStore.picker(restored: .software, sessionWantsHardware: false) == .software)
        #expect(DACVolumeModeStore.picker(restored: .hardware, sessionWantsHardware: true) == .hardware)
        let ids: [AudioObjectID] = [0, 5, 7]
        let uids = ["", "ka3", "speakers"]
        for previousID in ids {
            for previousUID in uids {
                for id in ids {
                    for uid in uids {
                        let got = DACVolumeModeStore.shouldDropSessionPick(
                            previousID: previousID,
                            previousUID: previousUID,
                            id: id,
                            uid: uid
                        )
                        #expect(got == (previousID != id || previousUID != uid), "prev=\(previousID)/\(previousUID) next=\(id)/\(uid)")
                    }
                }
            }
        }
        #expect(DACVolumeModeStore.shouldDropSessionPick(
            previousID: 0,
            previousUID: "",
            id: 7,
            uid: "speakers"
        ), "unplug (ID 0) must drop KA3 USB so speakers do not inherit it")
    }

    @Test func volumeModeIsLiveOnlyWhenPickerAndChipAgree() {
        #expect(DACVolumeMode.isLive(mode: .hardware, hardwareAvailable: true))
        #expect(!(DACVolumeMode.isLive(mode: .hardware, hardwareAvailable: false)))
        #expect(!(DACVolumeMode.isLive(mode: .software, hardwareAvailable: true)))
        #expect(!(DACVolumeMode.isLive(mode: .software, hardwareAvailable: false)))
    }

    @Test func volumeHandoffFromLiveEdges() {
        #expect(DACVolumeHandoff.from(wasLive: false, nowLive: true) == .softwareToHardware)
        #expect(DACVolumeHandoff.from(wasLive: true, nowLive: false) == .hardwareToSoftware)
        #expect(DACVolumeHandoff.from(wasLive: false, nowLive: false) == .none)
        #expect(DACVolumeHandoff.from(wasLive: true, nowLive: true) == .none)
        // Stored Hardware restores when the chip exists. Missing chip stays software.
        let storedMissing = DACVolumeMode.resolved(storedRaw: "hardware", hardwareAvailable: false)
        #expect(storedMissing == .software)
        #expect(!(DACVolumeMode.isLive(mode: storedMissing, hardwareAvailable: false)))
        #expect(DACVolumeHandoff.from(
            wasLive: false,
            nowLive: DACVolumeMode.isLive(mode: storedMissing, hardwareAvailable: false)
        ) == .none)
        let restored = DACVolumeMode.resolved(storedRaw: "hardware", hardwareAvailable: true)
        #expect(restored == .hardware)
        #expect(DACVolumeHandoff.from(
            wasLive: DACVolumeMode.isLive(mode: storedMissing, hardwareAvailable: false),
            nowLive: DACVolumeMode.isLive(mode: restored, hardwareAvailable: true)
        ) == .softwareToHardware)
        #expect(DACVolumeMode.resolved(
            storedRaw: "hardware",
            hardwareAvailable: true,
            unknown: true,
            alreadyUsedUSB: false
        ) == .software, "unknown DAC first USB pick stays software")
        #expect(DACVolumeMode.resolved(
            storedRaw: "hardware",
            hardwareAvailable: true,
            unknown: true,
            alreadyUsedUSB: true
        ) == .hardware, "unknown DAC restores USB after the first enable")
    }

    @Test func dACAUHALPressureGatesSkipNoOpRestarts() {
        #expect(!(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: false,
            retryAfterDecline: false
        )))
        #expect(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: true,
            retryAfterDecline: false
        ))
        #expect(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: false,
            retryAfterDecline: true
        ))
        #expect(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: true,
            retryAfterDecline: true
        ))
        #expect(DACAUHALPolicy.defersClientRestartForPipeRebuild(true))
        #expect(!(DACAUHALPolicy.defersClientRestartForPipeRebuild(false)))
        #expect(DACAUHALPolicy.skipsClockWriteWhenAlreadySet(true))
        #expect(!(DACAUHALPolicy.skipsClockWriteWhenAlreadySet(false)))
        #expect(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: false))
        #expect(!(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: true)))
        #expect(DACAUHALPolicy.stopsWithoutUninitializeOnPlayRateChange(isLive: true, hasUnit: true, clockWrite: true))
        #expect(!(DACAUHALPolicy.stopsWithoutUninitializeOnPlayRateChange(isLive: false, hasUnit: true, clockWrite: true)))
        #expect(DACAUHALPolicy.runsInitializeBeforeStartAfterStreamFormat(softReadyStop: true))
        #expect(DACAUHALPolicy.runsInitializeBeforeStartAfterStreamFormat(softReadyStop: false))
        #expect(DACAUHALPolicy.reopensEgressAfterAdoptStart(staySilent: false))
        #expect(!(DACAUHALPolicy.reopensEgressAfterAdoptStart(staySilent: true)))
        #expect(DACAUHALPolicy.initializeSucceeded(noErr))
        #expect(DACAUHALPolicy.initializeSucceeded(kAudioUnitErr_Initialized))
        #expect(!(DACAUHALPolicy.initializeSucceeded(kAudioUnitErr_InvalidProperty)))
        // Rate-found / post-lock USB restamp: staySilent keeps egressAccepting=0 through Start;
        // Post-switch unmute owns the single Feature Unit + fade, so it does not click.
        #expect(DACAUHALPolicy.acceptsPCMAfterPlay(staySilent: false))
        #expect(!(DACAUHALPolicy.acceptsPCMAfterPlay(staySilent: true)))
        #expect(DACAUHALPolicy.restoresWantedGainAfterStart(staySilent: false))
        #expect(!(DACAUHALPolicy.restoresWantedGainAfterStart(staySilent: true)))
        #expect(DACAUHALPolicy.claimDACWritesClock(hasUnit: false))
        #expect(!(DACAUHALPolicy.claimDACWritesClock(hasUnit: true)))
        #expect(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: true
        ))
        #expect(!(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: false, ringMatches: true, clientRateMatched: true
        )))
        #expect(!(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: true, ringMatches: false, clientRateMatched: true
        )))
        // DSP-off @44.1: Mix USB + Mix ring with a stale Mix×L client must not skip.
        #expect(!(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: false
        )))
        #expect(DACAUHALPolicy.skipsPlayWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: true
        ))
        #expect(!(DACAUHALPolicy.skipsPlayWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: false
        )))
        #expect(DACAUHALPolicy.claimDACStopsUnit(rateChanged: true, writesClock: false))
        #expect(DACAUHALPolicy.claimDACStopsUnit(rateChanged: false, writesClock: true))
        #expect(!(DACAUHALPolicy.claimDACStopsUnit(rateChanged: false, writesClock: false)))
        // Nil haveWidth must never force restamp (shell rebuild after 44.1↔96).
        #expect(!(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: nil, wantWidth: 32, clockAlreadySet: false
        )))
        #expect(!(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: nil, wantWidth: 32, clockAlreadySet: true
        )))
        #expect(!(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 32, wantWidth: 32, clockAlreadySet: true
        )))
        #expect(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 32, wantWidth: 32, clockAlreadySet: false
        ))
        #expect(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 24, wantWidth: 32, clockAlreadySet: true
        ))
        #expect(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 24, wantWidth: 32, clockAlreadySet: false
        ))
    }
}
