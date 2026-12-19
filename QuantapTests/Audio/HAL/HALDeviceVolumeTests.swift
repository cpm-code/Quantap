import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

struct HALDeviceVolumeTests {
    @Test func percentClampsToWholeIntegers() {
        #expect(HALDeviceVolume.clampPercent(-4) == 0)
        #expect(HALDeviceVolume.clampPercent(0) == 0)
        #expect(HALDeviceVolume.clampPercent(87) == 87)
        #expect(HALDeviceVolume.clampPercent(100) == 100)
        #expect(HALDeviceVolume.clampPercent(140) == 100)
    }

    @Test func volumeModePickerLabels() {
        #expect(DACVolumeMode.allCases == [.software, .hardware])
        #expect(DACVolumeMode.software.pickerLabel == "Software")
        #expect(DACVolumeMode.hardware.pickerLabel == "Hardware")
        #expect(DACVolumeMode.software.id == "software")
        #expect(DACVolumeMode.hardware.id == "hardware")
    }

    @Test func unknownDACFirstSwitchIsTenPercent() {
        #expect(HALDeviceVolume.unknownDACFirstSwitchPercent == 10)
        #expect(HALDeviceVolume.scalar(percent: HALDeviceVolume.unknownDACFirstSwitchPercent) == 0.1)
        #expect(HALDeviceVolume.percent(fromScalar: 0.1) == 10)
    }

    @Test func defaultVolumeIsTwentyFivePercent() {
        #expect(HALDeviceVolume.defaultPercent == 25)
        #expect(abs((HALDeviceVolume.defaultScalar) - 0.25) <= 0.0001)
        #expect(HALDeviceVolume.percent(fromScalar: HALDeviceVolume.defaultScalar) == 25)
        #expect(HALDeviceVolume.defaultScalar < HALDeviceVolume.safetyScalar)
    }

    @Test func safetyPercentStopsAtFortyUntilOverride() {
        #expect(HALDeviceVolume.safetyPercent == 40)
        #expect(abs((HALDeviceVolume.safetyScalar) - 0.4) <= 0.0001)
        #expect(HALDeviceVolume.clampSafetyPercent(40) == 40)
        #expect(HALDeviceVolume.clampSafetyPercent(60) == 60)
        #expect(HALDeviceVolume.clampSafetyPercent(80) == 80)
        #expect(HALDeviceVolume.clampSafetyPercent(50) == 40)
        #expect(HALDeviceVolume.clampPercent(100, allowAboveSafety: false) == 40)
        #expect(HALDeviceVolume.clampPercent(40, allowAboveSafety: false) == 40)
        #expect(HALDeviceVolume.clampPercent(39, allowAboveSafety: false) == 39)
        #expect(HALDeviceVolume.clampPercent(100, allowAboveSafety: true) == 100)
        #expect(HALDeviceVolume.clampPercent(100, allowAboveSafety: false, safetyPercent: 80) == 80)
        #expect(HALDeviceVolume.clampPercent(100, allowAboveSafety: false, safetyPercent: 60) == 60)
        #expect(abs((HALDeviceVolume.clampScalar(1, allowAboveSafety: false)) - 0.4) <= 0.0001)
        #expect(abs((HALDeviceVolume.clampScalar(0.405, allowAboveSafety: false)) - 0.4) <= 0.0001)
        #expect(abs((HALDeviceVolume.clampScalar(1, allowAboveSafety: true)) - 1) <= 0.0001)
        #expect(abs((HALDeviceVolume.clampScalar(.nan, allowAboveSafety: false)) - 0.4) <= 0.0001)
        #expect(abs((HALDeviceVolume.clampScalar(1, allowAboveSafety: false, safetyPercent: 80)) - 0.8) <= 0.0001)
    }

    @Test func unknownDACUSBWarningRemembersAfterFirstUse() {
        #expect(!(UnknownDACUSBWarning.shouldWarn(isUnknown: false, uid: "usb-x", ignoredUIDs: [])))
        #expect(UnknownDACUSBWarning.shouldWarn(isUnknown: true, uid: "usb-x", ignoredUIDs: []))
        #expect(!(UnknownDACUSBWarning.shouldWarn(isUnknown: true, uid: "usb-x", ignoredUIDs: ["usb-x"])))
        #expect(UnknownDACUSBWarning.shouldWarn(isUnknown: true, uid: "", ignoredUIDs: ["usb-x"]))
        #expect(UnknownDACUSBWarning.shouldQuietStart(uid: "usb-x", quietStartUIDs: []))
        #expect(!(UnknownDACUSBWarning.shouldQuietStart(uid: "usb-x", quietStartUIDs: ["usb-x"])))
        #expect(UnknownDACUSBWarning.shouldQuietStart(uid: "", quietStartUIDs: ["usb-x"]))
    }

    @Test func scalarRoundTripIsWholePercent() {
        #expect(HALDeviceVolume.percent(fromScalar: 0) == 0)
        #expect(HALDeviceVolume.percent(fromScalar: 0.874) == 87)
        #expect(HALDeviceVolume.percent(fromScalar: 1) == 100)
        #expect(abs((HALDeviceVolume.scalar(percent: 87)) - Float(0.87)) <= 0.0001)
        #expect(HALDeviceVolume.percent(fromScalar: .nan) == 100)
    }

    @Test func sliderRangeFollowsTheChipAndKeepsSilenceAndFullScale() {
        #expect(HALDeviceVolume.sliderDecibelRange(device: nil) == HALDeviceVolume.defaultSoftwareDecibelRange)
        #expect(HALDeviceVolume.sliderDecibelRange(device: -63.5...0) == -63.5...0)
        #expect(HALDeviceVolume.sliderDecibelRange(device: -127.5...0) == -127.5...0)
        #expect(HALDeviceVolume.sliderDecibelRange(device: -96...6) == -96...0)
        #expect(HALDeviceVolume.sliderDecibelRange(device: 0...6) == HALDeviceVolume.defaultSoftwareDecibelRange)
        let chip: ClosedRange<Float> = -63.5...0
        #expect(abs((HALDeviceVolume.linearGain(scalar: 0, range: chip)) - 0) <= 0.0001)
        #expect(abs((HALDeviceVolume.linearGain(scalar: 1, range: chip)) - 1) <= 0.0001)
        #expect(abs((HALDeviceVolume.usbNudgeDecibels(range: -63.5...0)) - 0.1) <= 0.001)
        #expect(abs((HALDeviceVolume.usbNudgeDecibels(range: -64...0)) - 0.1) <= 0.001)
        #expect(abs((HALDeviceVolume.usbNudgeDecibels(range: nil)) - (HALDeviceVolume.defaultDecibelResolution)) <= 0.001)
        let stepped = HALDeviceVolume.nudgedScalar(0.5, steps: 1, range: chip, resolution: 0.1)
        let before = HALDeviceVolume.decibels(scalar: 0.5, range: chip)
        #expect(abs((HALDeviceVolume.decibels(scalar: stepped, range: chip)) - (before + 0.1)) <= 0.05)
    }

    @Test func softwareGainMatchesHardwareDecibelMap() {
        let range: ClosedRange<Float> = -64...0
        #expect(abs((HALDeviceVolume.linearGain(scalar: 1, range: range)) - 1) <= 0.0001)
        #expect(abs((HALDeviceVolume.linearGain(scalar: 0.5, range: range)) - pow(10 as Float, Float(-32) / 20)) <= 0.0001)
        #expect(abs((HALDeviceVolume.linearGain(scalar: 0, range: range)) - 0) <= 0.0001)
        #expect(abs((HALDeviceVolume.linearGain(scalar: 0.00005, range: range)) - 0) <= 0.0001)
        #expect(HALDeviceVolume.linearGain(scalar: 0.0002, range: range) > 0)
        #expect(HALDeviceVolume.linearGain(scalar: 0.01, range: range) > 0)
        #expect(HALDeviceVolume.linearGain(scalar: 0.5, muted: true, range: range) == 0)
        #expect(abs((HALDeviceVolume.linearGain(decibels: 0)) - 1) <= 0.0001)
        #expect(abs((HALDeviceVolume.linearGain(decibels: -6)) - pow(10 as Float, Float(-6) / 20)) <= 0.0001)
        #expect(HALDeviceVolume.linearGain(decibels: -22, muted: true) == 0)
        #expect(abs((HALDeviceVolume.linearGain(scalar: 0.5, range: nil)) - pow(10 as Float, Float(-30) / 20)) <= 0.0001)
        #expect(abs((HALDeviceVolume.linearGain(scalar: 0.5, range: range, stages: 2)) - pow(10 as Float, Float(-64) / 20)) <= 0.0001)
        #expect(HALDeviceVolume.serialAttenuatorStages(elements: [0, 1, 2]) == 1)
        #expect(HALDeviceVolume.serialAttenuatorStages(elements: [0]) == 1)
        #expect(HALDeviceVolume.serialAttenuatorStages(elements: [1, 2]) == 1)
        #expect(HALDeviceVolume.stackedDecibels(master: -20, channel: -6) == -26)
        #expect(HALDeviceVolume.stackedDecibels(master: -20, channel: nil) == -20)
        #expect(HALDeviceVolume.stackedDecibels(master: nil, channel: -6) == -6)
        #expect(HALDeviceVolume.stackedDecibels(master: nil, channel: nil) == nil)
    }

    @Test func decibelMapIsLinearThenSnapsToHalfDB() {
        let range: ClosedRange<Float> = -64...0
        #expect(HALDeviceVolume.decibels(percent: 100, range: range) == 0)
        #expect(HALDeviceVolume.decibels(percent: 0, range: range) == -64)
        // 87% of 64 dB = 55.68 → −8.32 → nearest 0.1 dB is −8.3
        #expect(abs((HALDeviceVolume.decibels(percent: 87, range: range)) - -8.3) <= 0.001)
        #expect(HALDeviceVolume.decibels(percent: 50, range: range) == -32)
        #expect(HALDeviceVolume.decibels(scalar: 0.5, range: range) == -32)
        #expect(abs((HALDeviceVolume.scalar(decibels: -32, range: range)) - 0.5) <= 0.0001)
    }

    @Test func nudgeUsesPercentOrHalfDB() {
        #expect(abs((HALDeviceVolume.nudgedScalar(0.50, steps: 1, range: nil)) - 0.51) <= 0.0001)
        #expect(HALDeviceVolume.nudgedScalar(0.00, steps: -1, range: nil) == 0)
        #expect(HALDeviceVolume.nudgedScalar(1.00, steps: 1, range: nil) == 1)

        let range: ClosedRange<Float> = -64...0
        let up = HALDeviceVolume.nudgedScalar(0.5, steps: 1, range: range)
        #expect(abs((HALDeviceVolume.decibels(scalar: up, range: range)) - -31.9) <= 0.001)
        let down = HALDeviceVolume.nudgedScalar(0.5, steps: -1, range: range)
        #expect(abs((HALDeviceVolume.decibels(scalar: down, range: range)) - -32.1) <= 0.001)
        #expect(HALDeviceVolume.decibels(scalar: HALDeviceVolume.nudgedScalar(1, steps: 1, range: range), range: range) == 0)
        #expect(HALDeviceVolume.decibels(scalar: HALDeviceVolume.nudgedScalar(0, steps: -1, range: range), range: range) == -64)
        // Chip 0.1 dB from 79.9% on −64…0 crosses 80%. UI clamp is VolumeNudgeCap,
        // not this mapper — USB full-scale / bitPerfectPCMGain stay 1.
        let overshoot = HALDeviceVolume.nudgedScalar(0.799, steps: 1, range: range)
        #expect(overshoot > HALDeviceVolume.safetyScalar)
        #expect(abs((HALDeviceVolume.clampScalar(overshoot, allowAboveSafety: false)) - (HALDeviceVolume.safetyScalar)) <= 0.0001)
        #expect(HALDeviceVolume.bitPerfectPCMGain(analogMuted: false, analogSafe: true, hold: 0.4) == 1)
        #expect(HALDeviceVolume.restorePCMGain(hardware: true, silent: true, hold: 0) == 0)
        #expect(HALDeviceVolume.restorePCMGain(hardware: true, silent: false, hold: 0.001) == 1)
        #expect(HALDeviceVolume.restorePCMGain(hardware: false, silent: true, hold: 0) == 0)
        #expect(HALDeviceVolume.restorePCMGain(hardware: false, silent: false, hold: 0.25) == 0.25)
    }

    @Test func kA3StyleHalfDBSteps() {
        let snapped = HALDeviceVolume.snapDecibels(-8.32, range: -127.5...0, resolution: 0.5)
        #expect(snapped == -8.5)
        #expect(HALDeviceVolume.snapDecibels(0.2, range: -64...0, resolution: 0.5) == 0)
    }

    @Test func zeroSliderIsChipMuteAndUnmuteRewritesVolume() {
        #expect(HALDeviceVolume.chipMuted(scalar: 0, muted: false))
        #expect(HALDeviceVolume.chipMuted(scalar: 0.00005, muted: false))
        #expect(!(HALDeviceVolume.chipMuted(scalar: 0.0002, muted: false)))
        #expect(!(HALDeviceVolume.chipMuted(scalar: 0.004, muted: false)))
        #expect(!(HALDeviceVolume.chipMuted(scalar: 0.01, muted: false)))
        #expect(HALDeviceVolume.chipMuted(scalar: 0.5, muted: true))
        #expect(HALDeviceVolume.writePlan(chipMuted: true, wasMuted: false) == Int32(quantapDACVolumeWritePlanVolumeMute))
        #expect(HALDeviceVolume.writePlan(chipMuted: false, wasMuted: true) == Int32(quantapDACVolumeWritePlanVolumeUnmute))
        #expect(HALDeviceVolume.writePlan(chipMuted: false, wasMuted: false) == Int32(quantapDACVolumeWritePlanVolume))
        #expect(HALDeviceVolume.volumeNeedsWrite(current: nil, want: -6))
        #expect(HALDeviceVolume.volumeNeedsWrite(current: 0, want: -6))
        #expect(!(HALDeviceVolume.volumeNeedsWrite(current: -6, want: -6)))
        #expect(!(HALDeviceVolume.volumeNeedsWrite(current: -6.04, want: -6)))
        #expect(HALDeviceVolume.volumeNeedsWrite(current: -6.1, want: -6))
        #expect(!(HALDeviceVolume.muteNeedsWrite(current: 0, wantMuted: false)))
        #expect(!(HALDeviceVolume.muteNeedsWrite(current: 1, wantMuted: true)))
        #expect(HALDeviceVolume.muteNeedsWrite(current: 0, wantMuted: true))
        #expect(HALDeviceVolume.muteNeedsWrite(current: nil, wantMuted: false))
    }

    @Test func localDACClockDiagLines() {
        #expect(LocalDACClockDiag.physicalLine(rate: 768_000, wrote: true) == "localDAC-clock physical 768000 Hz")
        #expect(LocalDACClockDiag.nominalLine(rate: 768_000, wrote: true) == "localDAC-clock Nominal 768000 Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: 768_000, wrote: true, already: false, isMusicMixDump: false
        ).contains("Set 768000"))
        #expect(LocalDACClockDiag.physicalLine(rate: .infinity, wrote: true) == "localDAC-clock physical non-finite Hz")
        #expect(LocalDACClockDiag.physicalLine(rate: .nan, wrote: false) == "localDAC-clock physical skip non-finite Hz")
        #expect(LocalDACClockDiag.nominalLine(rate: .nan, wrote: true) == "localDAC-clock Nominal non-finite Hz")
        #expect(LocalDACClockDiag.nominalLine(rate: -.infinity, wrote: false) == "localDAC-clock Nominal skip non-finite Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: .nan, wrote: true, already: false, isMusicMixDump: true
        ) == "localDAC-clock skip mix-dump non-finite Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: .infinity, wrote: false, already: true, isMusicMixDump: false
        ) == "localDAC-clock already non-finite Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: -.infinity, wrote: true, already: false, isMusicMixDump: false
        ) == "localDAC-clock Set non-finite Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: .nan, wrote: false, already: false, isMusicMixDump: false
        ) == "localDAC-clock skip non-finite Hz")
        #expect(LocalDACClockDiag.writeLine(
            rate: 1e20, wrote: true, already: false, isMusicMixDump: false
        ) == "localDAC-clock Set non-finite Hz")
    }

    @Test func bitPerfectPCMRecoversFromSilenceWithoutASecondNudge() {
        // Settled USB PCM is always 1. Mute / unsafe hold / NaN do not scale samples.
        for muted in [false, true] {
            for safe in [false, true] {
                #expect(HALDeviceVolume.bitPerfectPCMGain(analogMuted: muted, analogSafe: safe, hold: 0.4) == 1, "muted=\(muted) safe=\(safe)")
            }
        }
        #expect(HALDeviceVolume.bitPerfectPCMGain(analogMuted: false, analogSafe: false, hold: .nan) == 1)
        #expect(HALDeviceVolume.bitPerfectPCMGain(analogMuted: true, analogSafe: true, hold: -0.5) == 1)
        #expect(HALDeviceVolume.bitPerfectPCMGain(analogMuted: false, analogSafe: true, hold: 0) == 1)
    }

    @Test func hardwareVolumeKindDistinguishesUSBChipFromBuiltinSpeakers() {
        let macbookSpeakers = HALVolumeCaps(
            canSetVolume: true,
            canMute: true,
            isUSB: false,
            isBuiltIn: true,
            isWireless: false,
            decibelMin: -96,
            decibelMax: 0,
            currentScalar: 1,
            currentDecibels: 0
        )
        #expect(macbookSpeakers.kind == .builtin)
        #expect(macbookSpeakers.isHardwareVolumeCapable)
        #expect(macbookSpeakers.kind.pickerLabel == "Built-in")

        let ka3 = HALVolumeCaps(
            canSetVolume: true,
            canMute: true,
            isUSB: true,
            isBuiltIn: false,
            isWireless: false,
            decibelMin: -127.5,
            decibelMax: 0,
            currentScalar: 1,
            currentDecibels: 0
        )
        #expect(ka3.kind == .usbDAC)
        #expect(ka3.isHardwareVolumeCapable)
        #expect(ka3.kind.pickerLabel == "USB")

        let jack = HALVolumeCaps(
            canSetVolume: true,
            canMute: true,
            isUSB: false,
            isBuiltIn: false,
            isWireless: false,
            decibelMin: -64,
            decibelMax: 0,
            currentScalar: 1,
            currentDecibels: 0
        )
        #expect(jack.kind == .device)

        let airpods = HALVolumeCaps(
            canSetVolume: true,
            canMute: true,
            isUSB: false,
            isBuiltIn: false,
            isWireless: true,
            decibelMin: -64,
            decibelMax: 0,
            currentScalar: 1,
            currentDecibels: 0
        )
        #expect(airpods.kind == .none)
        #expect(!(airpods.isHardwareVolumeCapable))

        let fixedUSBDongle = HALVolumeCaps(
            canSetVolume: false,
            canMute: false,
            isUSB: true,
            isBuiltIn: false,
            isWireless: false,
            decibelMin: nil,
            decibelMax: nil,
            currentScalar: nil,
            currentDecibels: nil
        )
        #expect(fixedUSBDongle.kind == .none)
        #expect(!(fixedUSBDongle.isHardwareVolumeCapable))
        #expect(!(HALVolumeCaps.none.isHardwareVolumeCapable))
    }

    // decline→integer retry contracts at Mix and Mix×L (policy + Wire).

    @Test @MainActor func sessionVolumeHandoffClampingBumpAndModeTransitions() {
        let session = StreamSession(preview: .idle)
        session.volume.outputVolume = 1.5
        #expect(session.volume.clampedLocalDACHoldGain() <= 1.0)
        #expect(session.volume.clampedHardwareUnitScalar() >= 0.0)
        _ = session.volume.unitVolumeCeilingDb()
        _ = session.volume.unitVolumeDACBumpDecision()
        _ = session.volume.hardwareUnitScalar()
        _ = session.volume.unitVolumeDACBumpCaption
        _ = session.volume.unitVolumePEQLowersDb()
        _ = session.volume.volumePEQCapChrome

        session.volume.setDACPhysicalBits(24)
        session.volume.handoffHardwareToSoftware()
        session.volume.handoffSoftwareToHardware()
        session.volume.remapOutputVolumeIfNeeded()
        session.volume.persistOutputVolumeMode(.software, uid: "test-uid-\(UUID().uuidString)")
        session.volume.applyResolvedVolumeMode(wasLive: false)
        session.volume.applyVolumeHandoff(wasLive: false)
        session.volume.applyPhysicalDepthForVolumeMode()
        session.volume.syncUnitVolumeDACBump()
    }
}
