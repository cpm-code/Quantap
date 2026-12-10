import AudioToolbox
import CoreAudio
import Foundation

enum HALDeviceVolume {
    private static let chromePlan: (
        percentMin: Int,
        percentMax: Int,
        safetyPercent: Int,
        unknownDACFirstSwitchPercent: Int,
        defaultDecibelResolution: Float,
        softwareDecibelLo: Float,
        softwareDecibelHi: Float,
        releasePCMToleranceDb: Float,
        chipMuteThreshold: Double
    ) = {
        var percentMin: Int32 = 0
        var percentMax: Int32 = 0
        var safetyPercent: Int32 = 0
        var unknownDACFirstSwitchPercent: Int32 = 0
        var defaultDecibelResolution: Float = 0
        var softwareDecibelLo: Float = 0
        var softwareDecibelHi: Float = 0
        var releasePCMToleranceDb: Float = 0
        var chipMuteThreshold: Double = 0
        quantap_volume_chrome_defaults(
            &percentMin,
            &percentMax,
            &safetyPercent,
            &unknownDACFirstSwitchPercent,
            &defaultDecibelResolution,
            &softwareDecibelLo,
            &softwareDecibelHi,
            &releasePCMToleranceDb,
            &chipMuteThreshold
        )
        return (
            Int(percentMin),
            Int(percentMax),
            Int(safetyPercent),
            Int(unknownDACFirstSwitchPercent),
            defaultDecibelResolution,
            softwareDecibelLo,
            softwareDecibelHi,
            releasePCMToleranceDb,
            chipMuteThreshold
        )
    }()

    static var percentMin: Int {
        chromePlan.percentMin
    }

    static var percentMax: Int {
        chromePlan.percentMax
    }

    static var safetyPercent: Int {
        chromePlan.safetyPercent
    }

    static var safetyScalar: Double {
        Double(safetyPercent) / Double(percentMax)
    }

    static var defaultPercent: Int {
        Int(quantap_volume_default_percent())
    }

    static var defaultScalar: Double {
        Double(scalar(percent: defaultPercent))
    }

    static var unknownDACFirstSwitchPercent: Int {
        chromePlan.unknownDACFirstSwitchPercent
    }

    static var defaultDecibelResolution: Float {
        chromePlan.defaultDecibelResolution
    }

    static var defaultSoftwareDecibelRange: ClosedRange<Float> {
        chromePlan.softwareDecibelLo...chromePlan.softwareDecibelHi
    }

    /// Chip floor through full scale (0 dB); fallback is −60…0 dB.
    static func sliderDecibelRange(device: ClosedRange<Float>?) -> ClosedRange<Float> {
        guard let device else { return defaultSoftwareDecibelRange }
        let lo = min(device.lowerBound, device.upperBound)
        let fullScale: Float = 0
        guard lo.isFinite, lo < fullScale else { return defaultSoftwareDecibelRange }
        return lo...fullScale
    }

    /// 0.1 dB USB step (coarsens only if a write reads back a larger move).
    static func usbNudgeDecibels(range: ClosedRange<Float>?) -> Float {
        _ = range
        return defaultDecibelResolution
    }

    static var releasePCMToleranceDb: Float {
        chromePlan.releasePCMToleranceDb
    }

    static var chipMuteThreshold: Double {
        chromePlan.chipMuteThreshold
    }

    static func clampPercent(_ value: Int) -> Int {
        clampPercent(value, allowAboveSafety: true)
    }

    static func clampSafetyPercent(_ value: Int) -> Int {
        Int(quantap_volume_clamp_safety_percent(Int32(clamping: value)))
    }

    static func safetyScalar(percent: Int) -> Double {
        Double(clampSafetyPercent(percent)) / Double(percentMax)
    }

    static func clampPercent(
        _ value: Int,
        allowAboveSafety: Bool,
        safetyPercent: Int = HALDeviceVolume.safetyPercent
    ) -> Int {
        Int(quantap_volume_clamp_percent_at(Int32(clamping: value), allowAboveSafety ? 1 : 0, Int32(clamping: safetyPercent)))
    }

    static func clampScalar(
        _ value: Double,
        allowAboveSafety: Bool,
        safetyPercent: Int = HALDeviceVolume.safetyPercent
    ) -> Double {
        quantap_volume_clamp_scalar_at(value, allowAboveSafety ? 1 : 0, Int32(clamping: safetyPercent))
    }

    static func percent(fromScalar value: Double) -> Int {
        Int(quantap_volume_percent_from_scalar(value))
    }

    static func scalar(percent: Int) -> Float {
        quantap_volume_scalar_from_percent(Int32(clamping: percent))
    }

    static func scalar(decibels: Float, range: ClosedRange<Float>) -> Double {
        quantap_volume_scalar_from_decibels(decibels, range.lowerBound, range.upperBound)
    }

    static func nudgedScalar(
        _ scalar: Double,
        steps: Int,
        range: ClosedRange<Float>?,
        resolution: Float = Self.defaultDecibelResolution
    ) -> Double {
        quantap_volume_nudged_scalar(
            scalar,
            Int32(clamping: steps),
            range != nil ? 1 : 0,
            range?.lowerBound ?? 0,
            range?.upperBound ?? 0,
            resolution
        )
    }

    static func snapDecibels(_ value: Float, range: ClosedRange<Float>, resolution: Float) -> Float {
        quantap_volume_snap_decibels(value, range.lowerBound, range.upperBound, resolution)
    }

    static func linearGain(
        scalar: Double,
        muted: Bool = false,
        range: ClosedRange<Float>?,
        stages: Int = 1
    ) -> Float {
        let r = range ?? Self.defaultSoftwareDecibelRange
        return quantap_volume_linear_gain(scalar, muted ? 1 : 0, r.lowerBound, r.upperBound, Int32(clamping: stages))
    }

    static func linearGain(decibels: Float, muted: Bool = false, stages: Int = 1) -> Float {
        quantap_volume_linear_gain_db(decibels, muted ? 1 : 0, Int32(clamping: stages))
    }

    static func serialAttenuatorStages(elements: [UInt32]) -> Int {
        elements.withUnsafeBufferPointer { _ in
            Int(quantap_volume_serial_attenuator_stages())
        }
    }

    static func analogDecibels(scalar: Double, range: ClosedRange<Float>, stages: Int = 1) -> Float {
        quantap_volume_analog_decibels(scalar, range.lowerBound, range.upperBound, Int32(clamping: stages))
    }

    static func scalarPreservingAnalog(analogDecibels: Float, newRange: ClosedRange<Float>, newStages: Int) -> Double {
        quantap_volume_scalar_preserving_analog(analogDecibels, newRange.lowerBound, newRange.upperBound, Int32(clamping: newStages))
    }

    static func scalarPreservingAnalog(
        from scalar: Double,
        oldRange: ClosedRange<Float>,
        oldStages: Int,
        newRange: ClosedRange<Float>,
        newStages: Int
    ) -> Double {
        scalarPreservingAnalog(
            analogDecibels: analogDecibels(scalar: scalar, range: oldRange, stages: oldStages),
            newRange: newRange,
            newStages: newStages
        )
    }

    static func isSafeToReleasePCM(
        loudestDecibels: Float?,
        targetDecibels: Float,
        tolerance: Float = Self.releasePCMToleranceDb
    ) -> Bool {
        quantap_dac_volume_is_safe_to_release_pcm(loudestDecibels != nil ? 1 : 0, loudestDecibels ?? 0, targetDecibels, tolerance) != 0
    }

    static func decibels(
        scalar: Double,
        range: ClosedRange<Float>,
        resolution: Float = Self.defaultDecibelResolution
    ) -> Float {
        quantap_volume_decibels(scalar, range.lowerBound, range.upperBound, resolution)
    }

    static func decibels(
        percent: Int,
        range: ClosedRange<Float>,
        resolution: Float = Self.defaultDecibelResolution
    ) -> Float {
        decibels(scalar: Double(scalar(percent: percent)), range: range, resolution: resolution)
    }

    static func clampBalance(_ percent: Int) -> Int {
        Int(quantap_dac_balance_clamp(Int32(percent)))
    }

    static func panScalar(balance: Int) -> Float {
        quantap_dac_balance_pan_scalar(Int32(balance))
    }

    static func chipMuted(scalar: Double, muted: Bool, threshold: Double = Self.chipMuteThreshold) -> Bool {
        quantap_dac_volume_chip_muted(scalar, muted ? 1 : 0, threshold) != 0
    }

    static func writePlan(chipMuted: Bool, wasMuted: Bool) -> Int32 {
        quantap_dac_volume_write_plan(chipMuted ? 1 : 0, wasMuted ? 1 : 0)
    }

    static func bitPerfectPCMGain(analogMuted: Bool, analogSafe: Bool, hold: Float) -> Float {
        quantap_dac_volume_bit_perfect_pcm_gain()
    }

    /// Above the mute detent USB stays unity so the chip carries level; detent and software use `hold`.
    static func restorePCMGain(hardware: Bool, silent: Bool, hold: Float) -> Float {
        if silent { return 0 }
        if hardware { return bitPerfectPCMGain(analogMuted: false, analogSafe: false, hold: hold) }
        return hold.isFinite ? hold : 0
    }

    static func muteNeedsWrite(current: UInt32?, wantMuted: Bool) -> Bool {
        quantap_dac_volume_mute_needs_write(current != nil ? 1 : 0, current ?? 0, wantMuted ? 1 : 0) != 0
    }
}
