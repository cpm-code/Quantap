import AppKit
import CoreAudio
import Foundation
import Network
import Observation
import os

extension SessionDSPModel {
    var dspSectionBody: DSPSectionBody {
        session.dsp.sectionBody(block: session.dspEnableBlock(), diagnosticHold: session.diagnostics.bitExactDiagnosticActive)
    }

    var dspEndpointName: String {
        // Published ceiling owner, including "DAC ∩ remote" when both are armed.
        if session.output.pipeCeiling.generation > 0, session.output.pipeCeiling.owners != .unknown {
            return session.output.pipeCeiling.ownerLabel
        }
        if session.usesRemoteHTTP {
            return session.lan.selectedRenderer?.name ?? "Remote renderer"
        }
        if session.usesLocalRenderer {
            return "Local renderer / \(session.devices.monitorOutputName)"
        }
        return session.devices.monitorOutputName
    }

    var dspEndpointCaption: String {
        let caps = session.analyser.endpointCaps()
        let name = dspEndpointName
        if session.usesRemoteHTTP, caps.isUnknown {
            return "\(name) has not listed PCM rates yet (GetProtocolInfo). DSP is not locked to the Local DAC."
        }
        if !session.isDSPAllowed {
            return "\(name) · \(caps.detailLabel). DSP needs 24-bit at the source rate."
        }
        if caps.rates.isEmpty || caps.pcmRateOpen {
            return "\(name) · \(caps.detailLabel). Set max PCM rate; Auto stays 1× until then."
        }
        return ""
    }

    var dacCapsSummary: String {
        session.devices.dacCapsSummary
    }

    var dacCapsHelp: String {
        session.devices.dacCapsHelp
    }

    var remoteCapsSummary: String {
        guard session.usesRemoteHTTP else { return "—" }
        let advertised = session.lan.advertisedRemoteCaps.isUnknown
            ? "GetProtocolInfo — rates not advertised"
            : session.lan.advertisedRemoteCaps.detailLabel
        if let ceiling = session.lan.ceilingForSelectedRemoteRenderer() {
            return "\(ceiling.capabilities.detailLabel) · advertised \(advertised)"
        }
        return "set max PCM · advertised \(advertised)"
    }

    var remoteRendererPCMRateMenuSelection: RemoteRendererPCMRateMenuSelection {
        guard session.lan.selectedRenderer?.isRemoteRenderer == true else { return .choose }
        if let rate = session.lan.remoteRendererMaxRateChoice {
            return .hertz(Int(rate.rounded()))
        }
        return .choose
    }

    var remoteRendererPCMDepthMenuSelection: RemoteRendererPCMDepthMenuSelection {
        guard session.lan.selectedRenderer?.isRemoteRenderer == true else { return .choose }
        if let depth = session.lan.remoteRendererMaxDepthChoice {
            return .bits(depth)
        }
        return .choose
    }

    /// Profile DSP intent (may be on while live DSP is still waiting for a ceiling).
    var remoteRendererDSPMenuSelection: DSPRemoteRendererMenuSelection {
        guard let profile = session.lan.selectedRemoteRendererProfile() else {
            return session.dsp.isUpsamplingEnabled ? .mode(session.dsp.upsampleMultiplierMode) : .off
        }
        if !profile.dspEnabled { return .off }
        return .mode(profile.dspMultiplierMode)
    }

    var dspToggleHelp: String {
        if session.dspEnableBlock() != nil {
            let caps = session.analyser.endpointCaps()
            if !caps.accepts24 {
                return "Needs 24-bit at the source rate. \(dspEndpointName) is 16-bit only."
            }
            let maxHz = caps.rates.max() ?? 0
            let cap = maxHz >= StreamFormat.minRate
                ? StreamFormat.rateLabel(for: maxHz)
                : caps.summary
            return "Needs 24-bit at the source rate on \(dspEndpointName). Max \(cap) cannot take that."
        }
        return "Integer-L upsample to 24- or 32-bit. Off leaves packed bits."
    }

    /// DAC HAL caps for the local monitor card only.
    var dacPipeCaps: RendererCapabilities {
        session.devices.dacCaps.isUnknown ? session.output.rendererCaps : session.devices.dacCaps
    }

    var matchedDSPUserConfig: DSPUserConfig? {
        let settings = session.dspSettings
        let configs = session.dsp.dspUserConfigs
        if let key = matchedConfigKey, key.settings == settings, key.configs == configs {
            return matchedConfigCached
        }
        let found = configs.first { settings.matchesPreset($0) }
            ?? DSPUserConfig.factory.first { settings.matchesPreset($0) }
        matchedConfigKey = (settings, configs)
        matchedConfigCached = found
        return found
    }

    var dspComboSnapshot: DSPComboSnapshot {
        DSPComboSnapshot(
            enabled: session.dsp.isUpsamplingEnabled,
            multiplierMode: session.dsp.upsampleMultiplierMode,
            multiplier: DSPComboSnapshot.effectiveMultiplier(
                enabled: session.dsp.isUpsamplingEnabled,
                mode: session.dsp.upsampleMultiplierMode,
                applied: session.dsp.upsampleMultiplier,
                allowed: session.allowedMultipliers
            ),
            taps: session.dsp.upsampleFilterLength,
            phase: session.dsp.dspPhase,
            passband: session.dsp.dspPassband,
            allowImaging: session.dsp.dspAllowImaging,
            prototype: session.dsp.dspPrototype,
            phaseMath: session.dsp.dspPhaseMath,
            hybridSplit: session.dsp.dspHybridSplit,
            convolve: session.dsp.dspConvolve,
            soloDelta: session.dsp.dspSoloDelta,
            outputRateLabel: session.dspOutputFormat.rateLabel,
            outputBits: session.liveDSPOutputBits,
            limitCeilingDb: session.dsp.dspLimitCeiling.db,
            delaySeconds: session.telemetry.dspDelaySeconds,
            delayRemainingSeconds: 0,
            toneOn: session.dsp.isUpsamplingEnabled && session.dsp.dspTone.on,
            toneShaping: session.dsp.isUpsamplingEnabled && session.dspAB.isHearingToneShaping,
            toneABBypass: session.dsp.isUpsamplingEnabled && (
                session.dspAB.dspToneABBypass
                    || (session.dspAB.abEffectiveListenIsB && session.dspAB.dspABPEQSlot == .bypass)
            ),
            toneTrimDb: session.dsp.dspTone.trimDb,
            crossfeedCode: session.dsp.dspCrossfeed
        )
    }

    func dspHearingStory(_ snap: DSPComboSnapshot) -> QuantapDSPHearingStoryPaint {
        var facts = snap.hearingFacts()
        if snap.enabled, session.dspAB.abEffectiveListenIsB {
            switch session.dspAB.dspABEffectiveOutput {
            case Int32(quantapDSPABOutputHold):
                facts.mode = Int32(quantapDSPHearingStoryHold)
            case Int32(quantapDSPABOutputDual):
                facts.mode = Int32(quantapDSPHearingStoryCompare)
                facts.abPEQOff = (session.dspAB.abEffectiveListenIsB && session.dspAB.dspABPEQSlot == .bypass) ? 1 : 0
                facts.abFilling = (session.dspAB.dspABCompareDesigning || !session.dspAB.dspABCompareReady) ? 1 : 0
                quantapBridgedCopyFixedCString(&facts.abName, session.dspAB.dspABCompareName)
            default:
                break
            }
        }
        var paint = QuantapDSPHearingStoryPaint()
        quantap_dsp_hearing_story_paint(&facts, &paint)
        return paint
    }

    var toneNyquist: Double {
        let rate = session.resolvedTapHz
        return rate / 2
    }

    var toneSampleRate: Double {
        session.resolvedTapHz
    }

    var matchedDSPToneUserConfig: DSPToneUserConfig? {
        let curve = session.dsp.dspTone
        let configs = session.dsp.dspToneUserConfigs
        if let key = matchedToneConfigKey, key.curve == curve, key.configs == configs {
            return matchedToneConfigCached
        }
        let found = configs.first { $0.curve == curve }
            ?? DSPToneUserConfig.factory.first { $0.curve == curve }
        matchedToneConfigKey = (curve, configs)
        matchedToneConfigCached = found
        return found
    }

    var tonePeakCaption: String {
        guard session.dsp.isUpsamplingEnabled, session.dspAB.isHearingToneShaping else { return "" }
        let peak = max(session.telemetry.dspTonePeak, 0)
        if peak >= 0.99 { return "Peak after curve: clipping" }
        if peak < 0.001 { return "Peak after curve: silence" }
        let db = LevelMeterScale.db(from: peak)
        return String(format: "Peak after curve: %.1f dBFS", db)
    }

    enum ToneImportOutcome: Equatable {
        case applied(caption: String, note: Bool)
        case failed(String)
    }

    func unitVolumeHearingCurve() -> DSPToneCurve? {
        if let solo = session.dsp.toneSoloBandIndex {
            return session.dsp.dspTone.soloing(band: solo)
        }
        return session.dsp.dspTone
    }

    /// Average level of the heard curve versus a flat bypass. Negative means quieter.
    func cachedUnitVolumeLevelDb() -> Double {
        let rate = toneSampleRate
        if session.volume.unitVolumeLevelToken == session.volume.unitVolumeCurveToken, LocalDACClock.rateMatches(session.volume.unitVolumeLevelRate, rate) {
            return session.volume.unitVolumeLevelDb
        }
        let level: Double = if let curve = unitVolumeHearingCurve(), rate >= StreamFormat.minRate {
            DSPParametricEQ.meanLevelDb(
                curve,
                sampleRate: rate,
                minHz: DSPToneBand.minHz,
                maxHz: max(DSPToneBand.minHz + 1, ToneHearing.maxHz(rate))
            )
        } else {
            0
        }
        session.volume.unitVolumeLevelDb = level
        session.volume.unitVolumeLevelRate = rate
        session.volume.unitVolumeLevelToken = session.volume.unitVolumeCurveToken
        return level
    }
}

extension QuantapDSPHearingStoryPaint {
    var headline: String {
        quantapBridgedFixedCString(headlineBuf)
    }

    var timing: String {
        quantapBridgedFixedCString(timingBuf)
    }

    var ring: String {
        quantapBridgedFixedCString(ringBuf)
    }

    var extra: String {
        quantapBridgedFixedCString(extraBuf)
    }

    var fillCaption: String {
        quantapBridgedFixedCString(fillCaptionBuf)
    }

    var pipelineFilter: String {
        quantapBridgedFixedCString(pipelineFilterBuf)
    }

    var chips: [String] {
        QuantapCString.decodeRows(chipsBuf, count: Int(chipCount), stride: 40)
    }
}

struct RendererCapabilities: Equatable, Hashable, Sendable {
    var rates: [Double]
    var bitDepths: [Int] {
        didSet { bitDepths32 = bitDepths.map { pipeInt($0) } }
    }

    var channels: Int
    var modes: [StreamFormat] {
        didSet {
            modeRates = modes.map(\.sampleRate)
            modeDepths32 = modes.map { pipeInt($0.bitDepth) }
        }
    }

    var pcmRateOpen: Bool
    var userCeiling: Bool
    var noSharedModes: Bool

    private(set) var bitDepths32: [Int32]
    private(set) var modeRates: [Double]
    private(set) var modeDepths32: [Int32]

    init(
        rates: [Double],
        bitDepths: [Int],
        channels: Int,
        modes: [StreamFormat] = [],
        pcmRateOpen: Bool = false,
        userCeiling: Bool = false,
        noSharedModes: Bool = false
    ) {
        self.rates = rates
        self.bitDepths = bitDepths
        self.channels = channels
        self.modes = modes
        self.pcmRateOpen = pcmRateOpen
        self.userCeiling = userCeiling
        self.noSharedModes = noSharedModes
        bitDepths32 = bitDepths.map { pipeInt($0) }
        modeRates = modes.map(\.sampleRate)
        modeDepths32 = modes.map { pipeInt($0.bitDepth) }
    }

    static func == (lhs: RendererCapabilities, rhs: RendererCapabilities) -> Bool {
        lhs.rates == rhs.rates
            && lhs.bitDepths == rhs.bitDepths
            && lhs.channels == rhs.channels
            && lhs.modes == rhs.modes
            && lhs.pcmRateOpen == rhs.pcmRateOpen
            && lhs.userCeiling == rhs.userCeiling
            && lhs.noSharedModes == rhs.noSharedModes
    }

    static let unknown = RendererCapabilities(rates: [], bitDepths: [], channels: 2)
    static let none = RendererCapabilities(rates: [], bitDepths: [], channels: 2, noSharedModes: true)

    var isUnknown: Bool {
        !noSharedModes && rates.isEmpty && bitDepths.isEmpty && modes.isEmpty
    }

    static func reusesCachedRemoteCaps(sameRenderer: Bool, cachedUnknown: Bool, pcmRateOpen: Bool) -> Bool {
        sameRenderer && (!cachedUnknown || pcmRateOpen)
    }
}

extension RendererCapabilities {
    func resolvedMultiplier(mode: DSPMultiplierMode, nativeRate: Double, allowed: [Int]) -> Int {
        resolveMultiplier(typed: 1, factorOrZero: Int32(mode.factor ?? 0), rawMode: 0, nativeRate: nativeRate, allowed: allowed)
    }

    func resolvedMultiplier(mode: Int, nativeRate: Double, allowed: [Int]) -> Int {
        if let typed = DSPMultiplierMode.knownCase(mode) {
            return resolvedMultiplier(mode: typed, nativeRate: nativeRate, allowed: allowed)
        }
        return resolveMultiplier(typed: 0, factorOrZero: 0, rawMode: pipeInt(mode), nativeRate: nativeRate, allowed: allowed)
    }

    func resolveMultiplier(
        typed: Int32,
        factorOrZero: Int32,
        rawMode: Int32,
        nativeRate: Double,
        allowed: [Int]
    ) -> Int {
        let native = StreamFormat.sanitizedRate(nativeRate)
        let allowed32 = allowed.map { pipeInt($0) }
        return allowed32.withUnsafeBufferPointer { allowedBuf in
            formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
                Int(quantap_resolved_multiplier(
                    typed, factorOrZero, rawMode,
                    self.isUnknown ? 1 : 0, self.rates.isEmpty ? 1 : 0,
                    self.pcmRateOpen ? 1 : 0, self.noSharedModes ? 1 : 0,
                    native, allowedBuf.baseAddress, Int32(allowedBuf.count),
                    Int32(DSPEnableGate.minLiveMultiplier),
                    ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount
                ))
            }
        }
    }

    func formatArrays<R>(
        _ body: (
            UnsafePointer<Double>?, Int32,
            UnsafePointer<Double>?, UnsafePointer<Int32>?, Int32,
            UnsafePointer<Int32>?, Int32
        ) -> R
    ) -> R {
        rates.withUnsafeBufferPointer { rateBuf in
            modeRates.withUnsafeBufferPointer { modeRateBuf in
                modeDepths32.withUnsafeBufferPointer { modeDepthBuf in
                    bitDepths32.withUnsafeBufferPointer { depthBuf in
                        body(
                            rateBuf.baseAddress, Int32(rateBuf.count),
                            modeRateBuf.baseAddress, modeDepthBuf.baseAddress, Int32(modeRateBuf.count),
                            depthBuf.baseAddress, Int32(depthBuf.count)
                        )
                    }
                }
            }
        }
    }

    func dspPointless(nativeRate: Double, allowed: [Int]) -> Bool {
        let native = StreamFormat.sanitizedRate(nativeRate)
        let allowed32 = allowed.map { pipeInt($0) }
        return allowed32.withUnsafeBufferPointer { allowedBuf in
            formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
                quantap_dsp_pointless(
                    self.isUnknown ? 1 : 0, self.rates.isEmpty ? 1 : 0,
                    self.pcmRateOpen ? 1 : 0, self.noSharedModes ? 1 : 0,
                    native, allowedBuf.baseAddress, Int32(allowedBuf.count),
                    ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount
                ) != 0
            }
        }
    }

    var sinkProtocolInfo: String {
        formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            QuantapCString.fill(4_096) { buf, n in
                _ = quantap_renderer_sink_protocol_info(
                    Int32(channels), modeRates, modeDepths, modeCount,
                    ratesPtr, rateCount, depths, depthCount, buf, n
                )
            }
        }
    }

    static func fromBridged(
        rateCap: Int,
        depthCap: Int,
        modeCap: Int,
        userCeiling: Bool = false,
        noSharedModes: Bool = false,
        _ fill: (
            UnsafeMutablePointer<Double>?, Int32, inout Int32,
            UnsafeMutablePointer<Int32>?, Int32, inout Int32,
            UnsafeMutablePointer<QuantapStreamMode>?, Int32, inout Int32,
            inout Int32, inout Int32
        ) -> Bool
    ) -> RendererCapabilities? {
        var rates = [Double](repeating: 0, count: rateCap)
        var depths = [Int32](repeating: 0, count: depthCap)
        var modes = [QuantapStreamMode](repeating: QuantapStreamMode(), count: modeCap)
        var rateCount: Int32 = 0
        var depthCount: Int32 = 0
        var modeCount: Int32 = 0
        var channels: Int32 = 2
        var pcmOpen: Int32 = 0
        let ok = rates.withUnsafeMutableBufferPointer { rateBuf in
            depths.withUnsafeMutableBufferPointer { depthBuf in
                modes.withUnsafeMutableBufferPointer { modeBuf in
                    fill(
                        rateBuf.baseAddress, Int32(rateBuf.count), &rateCount,
                        depthBuf.baseAddress, Int32(depthBuf.count), &depthCount,
                        modeBuf.baseAddress, Int32(modeBuf.count), &modeCount,
                        &channels, &pcmOpen
                    )
                }
            }
        }
        guard ok else { return nil }
        return RendererCapabilities(
            rates: Array(rates.prefix(Int(rateCount))),
            bitDepths: depths.prefix(Int(depthCount)).map(Int.init),
            channels: Int(channels != 0 ? channels : 2),
            modes: modes.prefix(Int(modeCount)).map {
                StreamFormat.live(
                    sampleRate: $0.sampleRate,
                    bitDepth: Int($0.bitDepth),
                    channels: Int($0.channels)
                )
            },
            pcmRateOpen: pcmOpen != 0,
            userCeiling: userCeiling,
            noSharedModes: noSharedModes
        )
    }

    static func parse(sinkProtocolInfo raw: String) -> RendererCapabilities {
        fromBridged(rateCap: 64, depthCap: 16, modeCap: 256) {
            rPtr, rCap, rCount, dPtr, dCap, dCount, mPtr, mCap, mCount, channels, pcmOpen in
            raw.withCString { cstr in
                quantap_renderer_parse_sink_protocol_info(
                    cstr, rPtr, rCap, &rCount,
                    dPtr, dCap, &dCount,
                    mPtr, mCap, &mCount,
                    &channels, &pcmOpen
                ) != 0
            }
        } ?? .unknown
    }

    private struct CapsLabels: Sendable {
        var summary: String
        var hopCapsLabel: String
        var capsHover: String
        var hopDepthToken: String
        var hopRateToken: String?
        var detailLabel: String
    }

    private static let capsLabelsCache = OSAllocatedUnfairLock<[RendererCapabilities: CapsLabels]>(initialState: [:])

    func capsLabelPaint() -> QuantapRendererCapsLabelPaint {
        formatArrays { ratesPtr, rateCount, _, modeDepths, modeCount, depths, depthCount in
            var facts = QuantapRendererCapsLabelFacts()
            facts.isUnknown = isUnknown ? 1 : 0
            facts.noSharedModes = noSharedModes ? 1 : 0
            facts.userCeiling = userCeiling ? 1 : 0
            facts.pcmRateOpen = pcmRateOpen ? 1 : 0
            facts.rates = ratesPtr
            facts.rateCount = rateCount
            facts.bitDepths = depths
            facts.depthCount = depthCount
            facts.modeDepths = modeDepths
            facts.modeCount = modeCount
            var paint = QuantapRendererCapsLabelPaint()
            quantap_renderer_caps_label_paint(&facts, &paint)
            return paint
        }
    }

    private func resolvedLabels() -> CapsLabels {
        if let cached = Self.capsLabelsCache.withLock({ $0[self] }) {
            return cached
        }
        let paint = capsLabelPaint()
        let decoded = CapsLabels(
            summary: quantapBridgedFixedCString(paint.summary),
            hopCapsLabel: quantapBridgedFixedCString(paint.hopCapsLabel),
            capsHover: quantapBridgedFixedCString(paint.capsHover),
            hopDepthToken: quantapBridgedFixedCString(paint.hopDepthToken),
            hopRateToken: paint.hasHopRateToken != 0 ? quantapBridgedFixedCString(paint.hopRateToken) : nil,
            detailLabel: quantapBridgedFixedCString(paint.detailLabel)
        )
        Self.capsLabelsCache.withLock { cache in
            if cache.count >= 16 {
                cache.removeAll(keepingCapacity: true)
            }
            cache[self] = decoded
        }
        return decoded
    }

    var summary: String {
        resolvedLabels().summary
    }

    var hopCapsLabel: String {
        resolvedLabels().hopCapsLabel
    }

    var capsHover: String {
        resolvedLabels().capsHover
    }

    var hopDepthToken: String {
        resolvedLabels().hopDepthToken
    }

    var hopRateToken: String? {
        resolvedLabels().hopRateToken
    }

    var detailLabel: String {
        resolvedLabels().detailLabel
    }

    var accepts24: Bool {
        bitDepths.contains(where: { $0 >= 24 }) || modes.contains(where: { $0.bitDepth >= 24 })
    }

    func legalMultipliers(nativeRate: Double, allowed: [Int]) -> [Int] {
        let native = StreamFormat.sanitizedRate(nativeRate)
        let allowed32 = allowed.map { pipeInt($0) }
        var out = [Int32](repeating: 0, count: max(allowed.count, 1))
        let count: Int32 = allowed32.withUnsafeBufferPointer { allowedBuf in
            formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
                out.withUnsafeMutableBufferPointer { outBuf in
                    quantap_legal_multipliers(isUnknown ? 1 : 0, rates.isEmpty ? 1 : 0, pcmRateOpen ? 1 : 0, noSharedModes ? 1 : 0, native, allowedBuf.baseAddress, Int32(allowedBuf.count), ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount, outBuf.baseAddress, Int32(outBuf.count))
                }
            }
        }
        return (0..<Int(count)).map { Int(out[$0]) }
    }
}
