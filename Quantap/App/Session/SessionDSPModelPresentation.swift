import AppKit
import CoreAudio
import Foundation
import Network
import Observation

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
        session.dsp.dspUserConfigs.first { session.configMatches($0) }
            ?? DSPUserConfig.factory.first { session.configMatches($0) }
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
        session.dsp.dspToneUserConfigs.first { $0.curve == session.dsp.dspTone }
            ?? DSPToneUserConfig.factory.first { $0.curve == session.dsp.dspTone }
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
        guard !session.dspAB.abArmed, session.dspAB.abEffectiveListenIsB else {
            if let solo = session.dsp.toneSoloBandIndex {
                return session.dsp.dspTone.soloing(band: solo)
            }
            return session.dsp.dspTone
        }
        switch session.dspAB.dspABPEQSlot {
        case .preset:
            guard let id = session.dspAB.dspABPEQPresetID else { return nil }
            return session.peqConfig(id: id)?.curve
        case .live:
            if let solo = session.dsp.toneSoloBandIndex {
                return session.dsp.dspTone.soloing(band: solo)
            }
            return session.dsp.dspTone
        case .bypass:
            return nil
        }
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

struct RendererCapabilities: Equatable, Sendable {
    var rates: [Double]
    var bitDepths: [Int]
    var channels: Int
    var modes: [StreamFormat] = []
    var pcmRateOpen = false
    var userCeiling = false

    static let unknown = RendererCapabilities(rates: [], bitDepths: [], channels: 2)
    static let none = RendererCapabilities(rates: [], bitDepths: [], channels: 2, noSharedModes: true)

    var noSharedModes = false

    var isUnknown: Bool {
        !noSharedModes && rates.isEmpty && bitDepths.isEmpty && modes.isEmpty
    }

    static func reusesCachedRemoteCaps(sameRenderer: Bool, cachedUnknown: Bool, pcmRateOpen: Bool) -> Bool {
        sameRenderer && (!cachedUnknown || pcmRateOpen)
    }
}

extension RendererCapabilities {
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

    var summary: String {
        quantapBridgedFixedCString(capsLabelPaint().summary)
    }

    var hopCapsLabel: String {
        quantapBridgedFixedCString(capsLabelPaint().hopCapsLabel)
    }

    var capsHover: String {
        quantapBridgedFixedCString(capsLabelPaint().capsHover)
    }

    var hopDepthToken: String {
        quantapBridgedFixedCString(capsLabelPaint().hopDepthToken)
    }

    var hopRateToken: String? {
        let paint = capsLabelPaint()
        return paint.hasHopRateToken != 0 ? quantapBridgedFixedCString(paint.hopRateToken) : nil
    }

    var detailLabel: String {
        quantapBridgedFixedCString(capsLabelPaint().detailLabel)
    }

    var accepts24: Bool {
        capsLabelPaint().accepts24 != 0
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
