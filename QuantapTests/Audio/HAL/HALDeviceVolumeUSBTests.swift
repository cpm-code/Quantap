import AudioToolbox
import CoreAudio
@testable import Quantap
import XCTest

extension HALDeviceVolumeTests {
    func testUSBScorerPrefersInt24OverFloat32ButMixDumpKeepsLayout() {
        let int24 = HALDeviceVolume.physicalFormatScore(bits: 24, isFloat: false, wantBits: 24)
        let float32 = HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: true, wantBits: 24)
        XCTAssertGreaterThan(int24, float32)
        let wideFor16 = HALDeviceVolume.physicalFormatScore(bits: 24, isFloat: false, wantBits: 16)
        let floatFor16 = HALDeviceVolume.physicalFormatScore(bits: 32, isFloat: true, wantBits: 16)
        XCTAssertGreaterThan(wideFor16, floatFor16)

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
        XCTAssertEqual(next.mSampleRate, StreamFormat.dvdRate, accuracy: 0.5)
        XCTAssertEqual(next.mFormatFlags, dump.mFormatFlags)
        XCTAssertEqual(next.mBitsPerChannel, 32)
        XCTAssertEqual(next.mBytesPerFrame, 8)
        XCTAssertFalse(HALDeviceVolume.physicalClockMatches(dump, next))
        let same = HALDeviceVolume.rateOnlyPhysicalFormat(current: dump, rate: StreamFormat.cdRate)
        XCTAssertTrue(HALDeviceVolume.physicalClockMatches(dump, same))
    }

    func testVolumeModeResolvedTable() {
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
                        XCTAssertEqual(
                            got,
                            expectHardware ? .hardware : .software,
                            "stored=\(raw ?? "nil") capable=\(capable) unknown=\(unknown) used=\(used)"
                        )
                    }
                }
            }
        }
        XCTAssertEqual(DACVolumeMode.resolved(storedRaw: "hardware", hardwareAvailable: true), .hardware, "measured two-arg restore")
    }

    func testVolumeModeStorePerUIDAndLegacyGlobal() {
        XCTAssertEqual(DACVolumeModeStore.strings(from: nil), [:])
        XCTAssertEqual(DACVolumeModeStore.strings(from: [:]), [:])
        XCTAssertEqual(
            DACVolumeModeStore.strings(from: ["a": 1, "b": "hardware", "c": "", "d": "software"]),
            ["b": "hardware", "d": "software"]
        )
        XCTAssertNil(DACVolumeModeStore.raw(byUID: ["x": "hardware"], uid: "", legacyGlobal: "hardware"))
        XCTAssertNil(DACVolumeModeStore.raw(byUID: [:], uid: "dac", legacyGlobal: nil))
        XCTAssertNil(DACVolumeModeStore.raw(byUID: [:], uid: "dac", legacyGlobal: ""))
        XCTAssertEqual(DACVolumeModeStore.raw(byUID: [:], uid: "dac", legacyGlobal: "hardware"), "hardware")
        XCTAssertEqual(DACVolumeModeStore.raw(byUID: ["dac": "software"], uid: "dac", legacyGlobal: "hardware"), "software")
        XCTAssertNil(
            DACVolumeModeStore.raw(byUID: ["other": "hardware"], uid: "dac", legacyGlobal: "software"),
            "populated map must not leak leftover global onto another UID"
        )
        XCTAssertNil(DACVolumeModeStore.raw(byUID: ["other": "hardware"], uid: "dac", legacyGlobal: "hardware"))
        XCTAssertTrue(DACVolumeModeStore.needsRow(byUID: [:], uid: "dac"))
        XCTAssertFalse(DACVolumeModeStore.needsRow(byUID: [:], uid: ""))
        XCTAssertFalse(DACVolumeModeStore.needsRow(byUID: ["dac": "hardware"], uid: "dac"))
        XCTAssertTrue(DACVolumeModeStore.needsRow(byUID: ["other": "hardware"], uid: "dac"))
        XCTAssertEqual(DACVolumeModeStore.setting([:], uid: "", mode: .hardware), [:])
        XCTAssertEqual(DACVolumeModeStore.setting([:], uid: "dac", mode: .hardware), ["dac": "hardware"])
        XCTAssertEqual(DACVolumeModeStore.setting(["dac": "hardware"], uid: "dac", mode: .software), ["dac": "software"])
        XCTAssertEqual(DACVolumeModeStore.forget(["dac": "hardware", "ka3": "software"], uid: "dac"), ["ka3": "software"])
        XCTAssertEqual(DACVolumeModeStore.forget(["dac": "hardware"], uid: ""), ["dac": "hardware"])
        XCTAssertEqual(DACVolumeModeStore.clearAll(["dac": "hardware"]), [:])
        let two = DACVolumeModeStore.setting(["dac": "software"], uid: "ka3", mode: .hardware)
        XCTAssertEqual(two["dac"], "software")
        XCTAssertEqual(two["ka3"], "hardware")
        XCTAssertEqual(DACVolumeModeStore.raw(byUID: two, uid: "ka3", legacyGlobal: "software"), "hardware")
        XCTAssertEqual(DACVolumeModeStore.raw(byUID: two, uid: "dac", legacyGlobal: "hardware"), "software")
        XCTAssertEqual(DACVolumeModeStore.picker(restored: .software, sessionWantsHardware: true), .hardware)
        XCTAssertEqual(DACVolumeModeStore.picker(restored: .hardware, sessionWantsHardware: false), .hardware)
        XCTAssertEqual(DACVolumeModeStore.picker(restored: .software, sessionWantsHardware: false), .software)
        XCTAssertEqual(DACVolumeModeStore.picker(restored: .hardware, sessionWantsHardware: true), .hardware)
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
                        XCTAssertEqual(
                            got,
                            previousID != id || previousUID != uid,
                            "prev=\(previousID)/\(previousUID) next=\(id)/\(uid)"
                        )
                    }
                }
            }
        }
        XCTAssertTrue(
            DACVolumeModeStore.shouldDropSessionPick(
                previousID: 0,
                previousUID: "",
                id: 7,
                uid: "speakers"
            ),
            "unplug (ID 0) must drop KA3 USB so speakers do not inherit it"
        )
    }

    func testVolumeModeIsLiveOnlyWhenPickerAndChipAgree() {
        XCTAssertTrue(DACVolumeMode.isLive(mode: .hardware, hardwareAvailable: true))
        XCTAssertFalse(DACVolumeMode.isLive(mode: .hardware, hardwareAvailable: false))
        XCTAssertFalse(DACVolumeMode.isLive(mode: .software, hardwareAvailable: true))
        XCTAssertFalse(DACVolumeMode.isLive(mode: .software, hardwareAvailable: false))
    }

    func testVolumeHandoffFromLiveEdges() {
        XCTAssertEqual(DACVolumeHandoff.from(wasLive: false, nowLive: true), .softwareToHardware)
        XCTAssertEqual(DACVolumeHandoff.from(wasLive: true, nowLive: false), .hardwareToSoftware)
        XCTAssertEqual(DACVolumeHandoff.from(wasLive: false, nowLive: false), .none)
        XCTAssertEqual(DACVolumeHandoff.from(wasLive: true, nowLive: true), .none)
        // Stored Hardware restores when the chip exists. Missing chip stays software.
        let storedMissing = DACVolumeMode.resolved(storedRaw: "hardware", hardwareAvailable: false)
        XCTAssertEqual(storedMissing, .software)
        XCTAssertFalse(DACVolumeMode.isLive(mode: storedMissing, hardwareAvailable: false))
        XCTAssertEqual(
            DACVolumeHandoff.from(
                wasLive: false,
                nowLive: DACVolumeMode.isLive(mode: storedMissing, hardwareAvailable: false)
            ),
            .none
        )
        let restored = DACVolumeMode.resolved(storedRaw: "hardware", hardwareAvailable: true)
        XCTAssertEqual(restored, .hardware)
        XCTAssertEqual(
            DACVolumeHandoff.from(
                wasLive: DACVolumeMode.isLive(mode: storedMissing, hardwareAvailable: false),
                nowLive: DACVolumeMode.isLive(mode: restored, hardwareAvailable: true)
            ),
            .softwareToHardware
        )
        XCTAssertEqual(
            DACVolumeMode.resolved(
                storedRaw: "hardware",
                hardwareAvailable: true,
                unknown: true,
                alreadyUsedUSB: false
            ),
            .software,
            "unknown DAC first USB pick stays software"
        )
        XCTAssertEqual(
            DACVolumeMode.resolved(
                storedRaw: "hardware",
                hardwareAvailable: true,
                unknown: true,
                alreadyUsedUSB: true
            ),
            .hardware,
            "unknown DAC restores USB after the first enable"
        )
    }

    func testDACAUHALPressureGatesSkipNoOpRestarts() {
        XCTAssertFalse(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: false,
            retryAfterDecline: false
        ))
        XCTAssertTrue(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: true,
            retryAfterDecline: false
        ))
        XCTAssertTrue(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: false,
            retryAfterDecline: true
        ))
        XCTAssertTrue(DACAUHALPolicy.volumeLatchRestartsClient(
            pipeChanged: true,
            retryAfterDecline: true
        ))
        XCTAssertTrue(DACAUHALPolicy.defersClientRestartForPipeRebuild(true))
        XCTAssertFalse(DACAUHALPolicy.defersClientRestartForPipeRebuild(false))
        XCTAssertTrue(DACAUHALPolicy.skipsClockWriteWhenAlreadySet(true))
        XCTAssertFalse(DACAUHALPolicy.skipsClockWriteWhenAlreadySet(false))
        XCTAssertTrue(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: false))
        XCTAssertFalse(DACAUHALPolicy.writesClockAfterUnitStopped(alreadyMatched: true))
        XCTAssertTrue(DACAUHALPolicy.stopsWithoutUninitializeOnPlayRateChange(isLive: true, hasUnit: true, clockWrite: true))
        XCTAssertFalse(DACAUHALPolicy.stopsWithoutUninitializeOnPlayRateChange(isLive: false, hasUnit: true, clockWrite: true))
        XCTAssertTrue(DACAUHALPolicy.runsInitializeBeforeStartAfterStreamFormat(softReadyStop: true))
        XCTAssertTrue(DACAUHALPolicy.runsInitializeBeforeStartAfterStreamFormat(softReadyStop: false))
        XCTAssertTrue(DACAUHALPolicy.reopensEgressAfterAdoptStart(staySilent: false))
        XCTAssertFalse(DACAUHALPolicy.reopensEgressAfterAdoptStart(staySilent: true))
        XCTAssertTrue(DACAUHALPolicy.initializeSucceeded(noErr))
        XCTAssertTrue(DACAUHALPolicy.initializeSucceeded(kAudioUnitErr_Initialized))
        XCTAssertFalse(DACAUHALPolicy.initializeSucceeded(kAudioUnitErr_InvalidProperty))
        // Rate-found / post-lock USB restamp: staySilent keeps egressAccepting=0 through Start;
        // Post-switch unmute owns the single Feature Unit + fade, so it does not click.
        XCTAssertTrue(DACAUHALPolicy.acceptsPCMAfterPlay(staySilent: false))
        XCTAssertFalse(DACAUHALPolicy.acceptsPCMAfterPlay(staySilent: true))
        XCTAssertTrue(DACAUHALPolicy.restoresWantedGainAfterStart(staySilent: false))
        XCTAssertFalse(DACAUHALPolicy.restoresWantedGainAfterStart(staySilent: true))
        XCTAssertTrue(DACAUHALPolicy.claimDACWritesClock(hasUnit: false))
        XCTAssertFalse(DACAUHALPolicy.claimDACWritesClock(hasUnit: true))
        XCTAssertTrue(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: true
        ))
        XCTAssertFalse(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: false, ringMatches: true, clientRateMatched: true
        ))
        XCTAssertFalse(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: true, ringMatches: false, clientRateMatched: true
        ))
        // DSP-off @44.1: Mix USB + Mix ring with a stale Mix×L client must not skip.
        XCTAssertFalse(DACAUHALPolicy.skipsAdoptStopWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: false
        ))
        XCTAssertTrue(DACAUHALPolicy.skipsPlayWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: true
        ))
        XCTAssertFalse(DACAUHALPolicy.skipsPlayWhenAlreadyRendering(
            clockMatched: true, ringMatches: true, clientRateMatched: false
        ))
        XCTAssertTrue(DACAUHALPolicy.claimDACStopsUnit(rateChanged: true, writesClock: false))
        XCTAssertTrue(DACAUHALPolicy.claimDACStopsUnit(rateChanged: false, writesClock: true))
        XCTAssertFalse(DACAUHALPolicy.claimDACStopsUnit(rateChanged: false, writesClock: false))
        // Nil haveWidth must never force restamp (shell rebuild after 44.1↔96).
        XCTAssertFalse(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: nil, wantWidth: 32, clockAlreadySet: false
        ))
        XCTAssertFalse(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: nil, wantWidth: 32, clockAlreadySet: true
        ))
        XCTAssertFalse(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 32, wantWidth: 32, clockAlreadySet: true
        ))
        XCTAssertTrue(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 32, wantWidth: 32, clockAlreadySet: false
        ))
        XCTAssertTrue(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 24, wantWidth: 32, clockAlreadySet: true
        ))
        XCTAssertTrue(DACAUHALPolicy.physicalNeedsRestamp(
            haveWidth: 24, wantWidth: 32, clockAlreadySet: false
        ))
    }
}
