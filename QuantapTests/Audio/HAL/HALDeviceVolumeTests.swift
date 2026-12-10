import AudioToolbox
import CoreAudio
@testable import Quantap
import XCTest

final class HALDeviceVolumeTests: XCTestCase {
    func testPercentClampsToWholeIntegers() {
        XCTAssertEqual(HALDeviceVolume.clampPercent(-4), 0)
        XCTAssertEqual(HALDeviceVolume.clampPercent(0), 0)
        XCTAssertEqual(HALDeviceVolume.clampPercent(87), 87)
        XCTAssertEqual(HALDeviceVolume.clampPercent(100), 100)
        XCTAssertEqual(HALDeviceVolume.clampPercent(140), 100)
    }

    func testVolumeModePickerLabels() {
        XCTAssertEqual(DACVolumeMode.allCases, [.software, .hardware])
        XCTAssertEqual(DACVolumeMode.software.pickerLabel, "Software")
        XCTAssertEqual(DACVolumeMode.hardware.pickerLabel, "Hardware")
        XCTAssertEqual(DACVolumeMode.software.id, "software")
        XCTAssertEqual(DACVolumeMode.hardware.id, "hardware")
    }

    func testUnknownDACFirstSwitchIsTenPercent() {
        XCTAssertEqual(HALDeviceVolume.unknownDACFirstSwitchPercent, 10)
        XCTAssertEqual(HALDeviceVolume.scalar(percent: HALDeviceVolume.unknownDACFirstSwitchPercent), 0.1)
        XCTAssertEqual(HALDeviceVolume.percent(fromScalar: 0.1), 10)
    }

    func testDefaultVolumeIsTwentyFivePercent() {
        XCTAssertEqual(HALDeviceVolume.defaultPercent, 25)
        XCTAssertEqual(HALDeviceVolume.defaultScalar, 0.25, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.percent(fromScalar: HALDeviceVolume.defaultScalar), 25)
        XCTAssertLessThan(HALDeviceVolume.defaultScalar, HALDeviceVolume.safetyScalar)
    }

    func testSafetyPercentStopsAtFortyUntilOverride() {
        XCTAssertEqual(HALDeviceVolume.safetyPercent, 40)
        XCTAssertEqual(HALDeviceVolume.safetyScalar, 0.4, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.clampSafetyPercent(40), 40)
        XCTAssertEqual(HALDeviceVolume.clampSafetyPercent(60), 60)
        XCTAssertEqual(HALDeviceVolume.clampSafetyPercent(80), 80)
        XCTAssertEqual(HALDeviceVolume.clampSafetyPercent(50), 40)
        XCTAssertEqual(HALDeviceVolume.clampPercent(100, allowAboveSafety: false), 40)
        XCTAssertEqual(HALDeviceVolume.clampPercent(40, allowAboveSafety: false), 40)
        XCTAssertEqual(HALDeviceVolume.clampPercent(39, allowAboveSafety: false), 39)
        XCTAssertEqual(HALDeviceVolume.clampPercent(100, allowAboveSafety: true), 100)
        XCTAssertEqual(HALDeviceVolume.clampPercent(100, allowAboveSafety: false, safetyPercent: 80), 80)
        XCTAssertEqual(HALDeviceVolume.clampPercent(100, allowAboveSafety: false, safetyPercent: 60), 60)
        XCTAssertEqual(HALDeviceVolume.clampScalar(1, allowAboveSafety: false), 0.4, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.clampScalar(0.405, allowAboveSafety: false), 0.4, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.clampScalar(1, allowAboveSafety: true), 1, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.clampScalar(.nan, allowAboveSafety: false), 0.4, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.clampScalar(1, allowAboveSafety: false, safetyPercent: 80), 0.8, accuracy: 0.0001)
    }

    func testUnknownDACUSBWarningRemembersAfterFirstUse() {
        XCTAssertFalse(UnknownDACUSBWarning.shouldWarn(isUnknown: false, uid: "usb-x", ignoredUIDs: []))
        XCTAssertTrue(UnknownDACUSBWarning.shouldWarn(isUnknown: true, uid: "usb-x", ignoredUIDs: []))
        XCTAssertFalse(UnknownDACUSBWarning.shouldWarn(isUnknown: true, uid: "usb-x", ignoredUIDs: ["usb-x"]))
        XCTAssertTrue(UnknownDACUSBWarning.shouldWarn(isUnknown: true, uid: "", ignoredUIDs: ["usb-x"]))
        XCTAssertTrue(UnknownDACUSBWarning.shouldQuietStart(uid: "usb-x", quietStartUIDs: []))
        XCTAssertFalse(UnknownDACUSBWarning.shouldQuietStart(uid: "usb-x", quietStartUIDs: ["usb-x"]))
        XCTAssertTrue(UnknownDACUSBWarning.shouldQuietStart(uid: "", quietStartUIDs: ["usb-x"]))
    }

    func testScalarRoundTripIsWholePercent() {
        XCTAssertEqual(HALDeviceVolume.percent(fromScalar: 0), 0)
        XCTAssertEqual(HALDeviceVolume.percent(fromScalar: 0.874), 87)
        XCTAssertEqual(HALDeviceVolume.percent(fromScalar: 1), 100)
        XCTAssertEqual(HALDeviceVolume.scalar(percent: 87), Float(0.87), accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.percent(fromScalar: .nan), 100)
    }

    func testSliderRangeFollowsTheChipAndKeepsSilenceAndFullScale() {
        XCTAssertEqual(HALDeviceVolume.sliderDecibelRange(device: nil), HALDeviceVolume.defaultSoftwareDecibelRange)
        XCTAssertEqual(HALDeviceVolume.sliderDecibelRange(device: -63.5...0), -63.5...0)
        XCTAssertEqual(HALDeviceVolume.sliderDecibelRange(device: -127.5...0), -127.5...0)
        XCTAssertEqual(HALDeviceVolume.sliderDecibelRange(device: -96...6), -96...0)
        XCTAssertEqual(HALDeviceVolume.sliderDecibelRange(device: 0...6), HALDeviceVolume.defaultSoftwareDecibelRange)
        let chip: ClosedRange<Float> = -63.5...0
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 0, range: chip), 0, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 1, range: chip), 1, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.usbNudgeDecibels(range: -63.5...0), 0.1, accuracy: 0.001)
        XCTAssertEqual(HALDeviceVolume.usbNudgeDecibels(range: -64...0), 0.1, accuracy: 0.001)
        XCTAssertEqual(HALDeviceVolume.usbNudgeDecibels(range: nil), HALDeviceVolume.defaultDecibelResolution, accuracy: 0.001)
        let stepped = HALDeviceVolume.nudgedScalar(0.5, steps: 1, range: chip, resolution: 0.1)
        let before = HALDeviceVolume.decibels(scalar: 0.5, range: chip)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: stepped, range: chip), before + 0.1, accuracy: 0.05)
    }

    func testSoftwareGainMatchesHardwareDecibelMap() {
        let range: ClosedRange<Float> = -64...0
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 1, range: range), 1, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 0.5, range: range), pow(10 as Float, Float(-32) / 20), accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 0, range: range), 0, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 0.004, range: range), 0, accuracy: 0.0001)
        XCTAssertGreaterThan(HALDeviceVolume.linearGain(scalar: 0.01, range: range), 0)
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 0.5, muted: true, range: range), 0)
        XCTAssertEqual(HALDeviceVolume.linearGain(decibels: 0), 1, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.linearGain(decibels: -6), pow(10 as Float, Float(-6) / 20), accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.linearGain(decibels: -22, muted: true), 0)
        XCTAssertEqual(HALDeviceVolume.linearGain(scalar: 0.5, range: nil), pow(10 as Float, Float(-30) / 20), accuracy: 0.0001)
        XCTAssertEqual(
            HALDeviceVolume.linearGain(scalar: 0.5, range: range, stages: 2),
            pow(10 as Float, Float(-64) / 20),
            accuracy: 0.0001
        )
        XCTAssertEqual(HALDeviceVolume.serialAttenuatorStages(elements: [0, 1, 2]), 1)
        XCTAssertEqual(HALDeviceVolume.serialAttenuatorStages(elements: [0]), 1)
        XCTAssertEqual(HALDeviceVolume.serialAttenuatorStages(elements: [1, 2]), 1)
    }

    func testDecibelMapIsLinearThenSnapsToHalfDB() {
        let range: ClosedRange<Float> = -64...0
        XCTAssertEqual(HALDeviceVolume.decibels(percent: 100, range: range), 0)
        XCTAssertEqual(HALDeviceVolume.decibels(percent: 0, range: range), -64)
        // 87% of 64 dB = 55.68 → −8.32 → nearest 0.1 dB is −8.3
        XCTAssertEqual(HALDeviceVolume.decibels(percent: 87, range: range), -8.3, accuracy: 0.001)
        XCTAssertEqual(HALDeviceVolume.decibels(percent: 50, range: range), -32)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: 0.5, range: range), -32)
        XCTAssertEqual(HALDeviceVolume.scalar(decibels: -32, range: range), 0.5, accuracy: 0.0001)
    }

    func testNudgeUsesPercentOrHalfDB() {
        XCTAssertEqual(HALDeviceVolume.nudgedScalar(0.50, steps: 1, range: nil), 0.51, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.nudgedScalar(0.00, steps: -1, range: nil), 0)
        XCTAssertEqual(HALDeviceVolume.nudgedScalar(1.00, steps: 1, range: nil), 1)

        let range: ClosedRange<Float> = -64...0
        let up = HALDeviceVolume.nudgedScalar(0.5, steps: 1, range: range)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: up, range: range), -31.9, accuracy: 0.001)
        let down = HALDeviceVolume.nudgedScalar(0.5, steps: -1, range: range)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: down, range: range), -32.1, accuracy: 0.001)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: HALDeviceVolume.nudgedScalar(1, steps: 1, range: range), range: range), 0)
        XCTAssertEqual(HALDeviceVolume.decibels(scalar: HALDeviceVolume.nudgedScalar(0, steps: -1, range: range), range: range), -64)
        // Chip 0.1 dB from 79.9% on −64…0 crosses 80%. UI clamp is VolumeNudgeCap,
        // not this mapper — USB full-scale / bitPerfectPCMGain stay 1.
        let overshoot = HALDeviceVolume.nudgedScalar(0.799, steps: 1, range: range)
        XCTAssertGreaterThan(overshoot, HALDeviceVolume.safetyScalar)
        XCTAssertEqual(HALDeviceVolume.clampScalar(overshoot, allowAboveSafety: false), HALDeviceVolume.safetyScalar, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.bitPerfectPCMGain(analogMuted: false, analogSafe: true, hold: 0.4), 1)
        XCTAssertEqual(HALDeviceVolume.restorePCMGain(hardware: true, silent: true, hold: 0), 0)
        XCTAssertEqual(HALDeviceVolume.restorePCMGain(hardware: true, silent: false, hold: 0.001), 1)
        XCTAssertEqual(HALDeviceVolume.restorePCMGain(hardware: false, silent: true, hold: 0), 0)
        XCTAssertEqual(HALDeviceVolume.restorePCMGain(hardware: false, silent: false, hold: 0.25), 0.25)
    }

    func testKA3StyleHalfDBSteps() {
        let snapped = HALDeviceVolume.snapDecibels(-8.32, range: -127.5...0, resolution: 0.5)
        XCTAssertEqual(snapped, -8.5)
        XCTAssertEqual(HALDeviceVolume.snapDecibels(0.2, range: -64...0, resolution: 0.5), 0)
    }

    func testZeroSliderIsChipMuteAndUnmuteRewritesVolume() {
        XCTAssertTrue(HALDeviceVolume.chipMuted(scalar: 0, muted: false))
        XCTAssertTrue(HALDeviceVolume.chipMuted(scalar: 0.004, muted: false))
        XCTAssertFalse(HALDeviceVolume.chipMuted(scalar: 0.01, muted: false))
        XCTAssertTrue(HALDeviceVolume.chipMuted(scalar: 0.5, muted: true))
        XCTAssertEqual(HALDeviceVolume.writePlan(chipMuted: true, wasMuted: false), Int32(quantapDACVolumeWritePlanVolumeMute))
        XCTAssertEqual(HALDeviceVolume.writePlan(chipMuted: false, wasMuted: true), Int32(quantapDACVolumeWritePlanVolumeUnmute))
        XCTAssertEqual(HALDeviceVolume.writePlan(chipMuted: false, wasMuted: false), Int32(quantapDACVolumeWritePlanVolume))
        XCTAssertTrue(HALDeviceVolume.volumeNeedsWrite(current: nil, want: -6))
        XCTAssertTrue(HALDeviceVolume.volumeNeedsWrite(current: 0, want: -6))
        XCTAssertFalse(HALDeviceVolume.volumeNeedsWrite(current: -6, want: -6))
        XCTAssertFalse(HALDeviceVolume.volumeNeedsWrite(current: -6.04, want: -6))
        XCTAssertTrue(HALDeviceVolume.volumeNeedsWrite(current: -6.1, want: -6))
        XCTAssertFalse(HALDeviceVolume.muteNeedsWrite(current: 0, wantMuted: false))
        XCTAssertFalse(HALDeviceVolume.muteNeedsWrite(current: 1, wantMuted: true))
        XCTAssertTrue(HALDeviceVolume.muteNeedsWrite(current: 0, wantMuted: true))
        XCTAssertTrue(HALDeviceVolume.muteNeedsWrite(current: nil, wantMuted: false))
    }

    func testLocalDACClockDiagLines() {
        XCTAssertEqual(LocalDACClockDiag.physicalLine(rate: 768_000, wrote: true), "localDAC-clock physical 768000 Hz")
        XCTAssertEqual(LocalDACClockDiag.nominalLine(rate: 768_000, wrote: true), "localDAC-clock Nominal 768000 Hz")
        XCTAssertTrue(
            LocalDACClockDiag.writeLine(
                rate: 768_000, wrote: true, already: false, isMusicMixDump: false
            ).contains("Set 768000")
        )
        XCTAssertEqual(LocalDACClockDiag.physicalLine(rate: .infinity, wrote: true), "localDAC-clock physical non-finite Hz")
        XCTAssertEqual(LocalDACClockDiag.physicalLine(rate: .nan, wrote: false), "localDAC-clock physical skip non-finite Hz")
        XCTAssertEqual(LocalDACClockDiag.nominalLine(rate: .nan, wrote: true), "localDAC-clock Nominal non-finite Hz")
        XCTAssertEqual(LocalDACClockDiag.nominalLine(rate: -.infinity, wrote: false), "localDAC-clock Nominal skip non-finite Hz")
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: .nan, wrote: true, already: false, isMusicMixDump: true
            ),
            "localDAC-clock skip mix-dump non-finite Hz"
        )
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: .infinity, wrote: false, already: true, isMusicMixDump: false
            ),
            "localDAC-clock already non-finite Hz"
        )
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: -.infinity, wrote: true, already: false, isMusicMixDump: false
            ),
            "localDAC-clock Set non-finite Hz"
        )
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: .nan, wrote: false, already: false, isMusicMixDump: false
            ),
            "localDAC-clock skip non-finite Hz"
        )
        XCTAssertEqual(
            LocalDACClockDiag.writeLine(
                rate: 1e20, wrote: true, already: false, isMusicMixDump: false
            ),
            "localDAC-clock Set non-finite Hz"
        )
    }

    func testBitPerfectPCMRecoversFromSilenceWithoutASecondNudge() {
        // Settled USB PCM is always 1. Mute / unsafe hold / NaN do not scale samples.
        for muted in [false, true] {
            for safe in [false, true] {
                XCTAssertEqual(
                    HALDeviceVolume.bitPerfectPCMGain(analogMuted: muted, analogSafe: safe, hold: 0.4),
                    1,
                    "muted=\(muted) safe=\(safe)"
                )
            }
        }
        XCTAssertEqual(HALDeviceVolume.bitPerfectPCMGain(analogMuted: false, analogSafe: false, hold: .nan), 1)
        XCTAssertEqual(HALDeviceVolume.bitPerfectPCMGain(analogMuted: true, analogSafe: true, hold: -0.5), 1)
        XCTAssertEqual(HALDeviceVolume.bitPerfectPCMGain(analogMuted: false, analogSafe: true, hold: 0), 1)
    }

    func testHardwareVolumeKindDistinguishesUSBChipFromBuiltinSpeakers() {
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
        XCTAssertEqual(macbookSpeakers.kind, .builtin)
        XCTAssertTrue(macbookSpeakers.isHardwareVolumeCapable)
        XCTAssertEqual(macbookSpeakers.kind.pickerLabel, "Built-in")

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
        XCTAssertEqual(ka3.kind, .usbDAC)
        XCTAssertTrue(ka3.isHardwareVolumeCapable)
        XCTAssertEqual(ka3.kind.pickerLabel, "USB")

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
        XCTAssertEqual(jack.kind, .device)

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
        XCTAssertEqual(airpods.kind, .none)
        XCTAssertFalse(airpods.isHardwareVolumeCapable)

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
        XCTAssertEqual(fixedUSBDongle.kind, .none)
        XCTAssertFalse(fixedUSBDongle.isHardwareVolumeCapable)
        XCTAssertFalse(HALVolumeCaps.none.isHardwareVolumeCapable)
    }

    // decline→integer retry contracts at Mix and Mix×L (policy + Wire).
}
