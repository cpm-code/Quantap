import Foundation

struct DSPSettings: Equatable, Sendable {
    var isUpsamplingEnabled: Bool
    var upsampleMultiplierMode: DSPMultiplierMode
    var upsampleMultiplier: Int
    var upsampleFilterLength: Int
    var dspPhase: DSPPhase
    var dspPassband: DSPPassband
    var dspAllowImaging: Bool
    var dspSoloDelta: Bool
    var dspDither: DSPDither
    var advanced: DSPAdvancedKnobs
    var limitCeiling: DSPLimitCeiling

    static let `default`: DSPSettings = {
        var seeded = DSPSettings(
            isUpsamplingEnabled: false,
            upsampleMultiplierMode: .auto,
            upsampleMultiplier: 1,
            upsampleFilterLength: DSPSincKernel.TapLength.default,
            dspPhase: .default,
            dspPassband: .default,
            dspAllowImaging: false,
            dspSoloDelta: false,
            dspDither: .default,
            advanced: .default,
            limitCeiling: .default
        ).applying(preset: DSPUserConfig.defaultPreset)
        seeded.isUpsamplingEnabled = false
        return seeded
    }()

    var soloClampMultiplier: Int {
        let live = max(upsampleMultiplier, 1)
        if live >= DSPEnableGate.minLiveMultiplier { return live }
        return max(upsampleMultiplierMode.designMultiplier, live)
    }

    func clamped() -> DSPSettings {
        let conv = DSPCompatible.clampConvolve(advanced.convolve, phase: dspPhase)
        let mode = DSPMultiplierMode.clamped(upsampleMultiplierMode)
        let taps = DSPSincKernel.TapLength.clamped(upsampleFilterLength)
        let L = max(upsampleMultiplier, 1)
        let solo = DSPCompatible.clampSoloDelta(dspSoloDelta, phase: dspPhase, convolve: conv, multiplier: soloClampMultiplier)
        return DSPSettings(
            isUpsamplingEnabled: isUpsamplingEnabled,
            upsampleMultiplierMode: mode,
            upsampleMultiplier: L,
            upsampleFilterLength: taps,
            dspPhase: dspPhase,
            dspPassband: dspPassband,
            dspAllowImaging: dspAllowImaging,
            dspSoloDelta: solo,
            dspDither: dspDither,
            advanced: DSPAdvancedKnobs(
                prototype: advanced.prototype,
                phaseMath: advanced.phaseMath,
                hybridSplit: advanced.hybridSplit,
                convolve: conv
            ),
            limitCeiling: DSPLimitCeiling.clamped(limitCeiling.db)
        )
    }

    func applyingSoloDelta(_ on: Bool) -> DSPSettings {
        var next = self
        next.dspSoloDelta = on
        return next.clamped()
    }

    func enablingSoloDelta() -> DSPSettings {
        let dual = advanced.convolve.showsSoloDelta(phase: dspPhase, multiplier: soloClampMultiplier)
        let base = dual ? self : applyingPhase(.hybridTransient)
        return base.applyingSoloDelta(true)
    }

    func applyingPhase(_ phase: DSPPhase) -> DSPSettings {
        var next = self
        next.dspPhase = phase
        return next.clamped()
    }

    func applyingConvolve(_ convolve: DSPConvolve) -> DSPSettings {
        var next = self
        next.advanced.convolve = convolve
        return next.clamped()
    }

    func applying(preset config: DSPUserConfig) -> DSPSettings {
        var next = self
        next.isUpsamplingEnabled = config.isUpsamplingEnabled
        next.upsampleMultiplierMode = DSPMultiplierMode.clamped(
            config.upsampleMultiplierMode
        )
        next.upsampleFilterLength = DSPSincKernel.TapLength.clamped(config.taps)
        next.dspPhase = config.phase
        next.dspPassband = config.passband
        next.dspAllowImaging = config.allowImaging
        next.advanced = DSPAdvancedKnobs(
            prototype: config.prototype,
            phaseMath: config.phaseMath,
            hybridSplit: config.hybridSplit,
            convolve: DSPCompatible.clampConvolve(config.convolve, phase: config.phase)
        )
        return next.clamped()
    }

    func matchesPreset(_ config: DSPUserConfig) -> Bool {
        let applied = applying(preset: config)
        if config.upsampleMultiplierMode == .times1 {
            return isUpsamplingEnabled == applied.isUpsamplingEnabled
                && upsampleMultiplierMode == .times1
        }
        return isUpsamplingEnabled == applied.isUpsamplingEnabled
            && upsampleMultiplierMode == applied.upsampleMultiplierMode
            && upsampleFilterLength == applied.upsampleFilterLength
            && dspPhase == applied.dspPhase
            && dspPassband == applied.dspPassband
            && dspAllowImaging == applied.dspAllowImaging
            && advanced.prototype == applied.advanced.prototype
            && advanced.phaseMath == applied.advanced.phaseMath
            && advanced.hybridSplit == applied.advanced.hybridSplit
            && advanced.convolve == applied.advanced.convolve
    }
}

extension DSPSettings {
    init(knobs: DSPPersistedKnobs, upsampleMultiplier: Int = 1, limitCeiling: DSPLimitCeiling = .default) {
        self.init(
            isUpsamplingEnabled: knobs.isUpsamplingEnabled,
            upsampleMultiplierMode: knobs.upsampleMultiplierMode,
            upsampleMultiplier: upsampleMultiplier,
            upsampleFilterLength: knobs.upsampleFilterLength,
            dspPhase: knobs.dspPhase,
            dspPassband: knobs.dspPassband,
            dspAllowImaging: knobs.dspAllowImaging,
            dspSoloDelta: knobs.dspSoloDelta,
            dspDither: knobs.dspDither,
            advanced: knobs.advanced,
            limitCeiling: limitCeiling
        )
    }

    static func fromRestore(
        knobs: DSPPersistedKnobs,
        upsampleMultiplier: Int,
        ceilingDb: Double?
    ) -> DSPSettings {
        Self(knobs: knobs, upsampleMultiplier: upsampleMultiplier, limitCeiling: DSPLimitCeiling.clamped(ceilingDb)).clamped()
    }

    var knobs: DSPPersistedKnobs {
        DSPPersistedKnobs(
            isUpsamplingEnabled: isUpsamplingEnabled,
            upsampleMultiplierMode: upsampleMultiplierMode,
            upsampleFilterLength: upsampleFilterLength,
            dspPhase: dspPhase,
            dspPassband: dspPassband,
            dspAllowImaging: dspAllowImaging,
            dspSoloDelta: dspSoloDelta,
            dspDither: dspDither,
            advanced: advanced
        )
    }
}

typealias DSPPersistedKnobs = QuantapDSPPersistedKnobs

extension QuantapDSPPersistedKnobs: Equatable {
    public static func == (lhs: Self, rhs: Self) -> Bool {
        lhs.isUpsamplingEnabled == rhs.isUpsamplingEnabled
            && lhs.upsampleMultiplierMode == rhs.upsampleMultiplierMode
            && lhs.upsampleFilterLength == rhs.upsampleFilterLength
            && lhs.dspPhase == rhs.dspPhase
            && lhs.dspPassband == rhs.dspPassband
            && lhs.dspAllowImaging == rhs.dspAllowImaging
            && lhs.dspSoloDelta == rhs.dspSoloDelta
            && lhs.dspDither == rhs.dspDither
            && lhs.advanced == rhs.advanced
    }

    var isUpsamplingEnabled: Bool {
        get { isUpsamplingEnabledFlag != 0 }
        set { isUpsamplingEnabledFlag = newValue ? 1 : 0 }
    }

    var upsampleMultiplierMode: DSPMultiplierMode {
        get { DSPMultiplierMode.clamped(Int(upsampleMultiplierModeValue)) }
        set { upsampleMultiplierModeValue = Int32(newValue.rawValue) }
    }

    var upsampleFilterLength: Int {
        get { Int(upsampleFilterLengthValue) }
        set { upsampleFilterLengthValue = Int32(newValue) }
    }

    var dspPhase: DSPPhase {
        get { DSPPhase.knownCase(Int(dspPhaseValue)) ?? .hybridTransient }
        set { dspPhaseValue = Int32(newValue.rawValue) }
    }

    var dspPassband: DSPPassband {
        get { DSPPassband.knownCase(Int(dspPassbandValue)) ?? .brickWall }
        set { dspPassbandValue = Int32(newValue.rawValue) }
    }

    var dspAllowImaging: Bool {
        get { dspAllowImagingFlag != 0 }
        set { dspAllowImagingFlag = newValue ? 1 : 0 }
    }

    var dspSoloDelta: Bool {
        get { dspSoloDeltaFlag != 0 }
        set { dspSoloDeltaFlag = newValue ? 1 : 0 }
    }

    var dspDither: DSPDither {
        get { DSPDither.knownCase(Int(dspDitherValue)) ?? .default }
        set { dspDitherValue = Int32(newValue.rawValue) }
    }

    var advanced: DSPAdvancedKnobs {
        get {
            DSPAdvancedKnobs(
                prototype: DSPPrototype.knownCase(Int(prototypeValue)) ?? .kaiser,
                phaseMath: DSPPhaseMath.knownCase(Int(phaseMathValue)) ?? .soxLerp,
                hybridSplit: DSPHybridSplit.knownCase(Int(hybridSplitValue)) ?? .hpss,
                convolve: DSPConvolve.knownCase(Int(convolveValue)) ?? .spectralMix
            )
        }
        set {
            prototypeValue = Int32(newValue.prototype.rawValue)
            phaseMathValue = Int32(newValue.phaseMath.rawValue)
            hybridSplitValue = Int32(newValue.hybridSplit.rawValue)
            convolveValue = Int32(newValue.convolve.rawValue)
        }
    }

    init(
        isUpsamplingEnabled: Bool,
        upsampleMultiplierMode: DSPMultiplierMode,
        upsampleFilterLength: Int,
        dspPhase: DSPPhase,
        dspPassband: DSPPassband,
        dspAllowImaging: Bool,
        dspSoloDelta: Bool,
        dspDither: DSPDither,
        advanced: DSPAdvancedKnobs = .default
    ) {
        self.init()
        self.isUpsamplingEnabled = isUpsamplingEnabled
        self.upsampleMultiplierMode = upsampleMultiplierMode
        self.upsampleFilterLength = upsampleFilterLength
        self.dspPhase = dspPhase
        self.dspPassband = dspPassband
        self.dspAllowImaging = dspAllowImaging
        self.dspSoloDelta = dspSoloDelta
        self.dspDither = dspDither
        self.advanced = advanced
    }

    static func restored(
        isUpsamplingEnabled: Bool?,
        upsampleMultiplierMode: Int?,
        upsampleFilterLength: Int?,
        dspPhaseRaw: String?,
        dspPassbandRaw: String?,
        dspAllowImaging: Bool?,
        dspSoloDelta: Bool?,
        dspPrototypeRaw: String? = nil,
        dspPhaseMathRaw: String? = nil,
        dspHybridSplitRaw: String? = nil,
        dspConvolveRaw: String? = nil
    ) -> DSPPersistedKnobs {
        var out = QuantapDSPPersistedKnobs()
        dspPhaseRaw.withOptionalCString { phase in
            dspPassbandRaw.withOptionalCString { passband in
                dspPrototypeRaw.withOptionalCString { prototype in
                    dspPhaseMathRaw.withOptionalCString { math in
                        dspHybridSplitRaw.withOptionalCString { hybrid in
                            dspConvolveRaw.withOptionalCString { convolve in
                                quantap_dsp_persisted_settings_restore(
                                    isUpsamplingEnabled == nil ? 0 : 1,
                                    (isUpsamplingEnabled ?? false) ? 1 : 0,
                                    upsampleMultiplierMode == nil ? 0 : 1,
                                    Int32(upsampleMultiplierMode ?? 0),
                                    upsampleFilterLength == nil ? 0 : 1,
                                    Int32(upsampleFilterLength ?? 0),
                                    phase,
                                    passband,
                                    dspAllowImaging == nil ? 0 : 1,
                                    (dspAllowImaging ?? false) ? 1 : 0,
                                    dspSoloDelta == nil ? 0 : 1,
                                    (dspSoloDelta ?? false) ? 1 : 0,
                                    prototype,
                                    math,
                                    hybrid,
                                    convolve,
                                    &out
                                )
                            }
                        }
                    }
                }
            }
        }
        return out
    }
}
