import AppKit
import AudioToolbox
import AVFoundation
import CoreAudio
import Darwin
import Foundation
import Network
import Observation
import UniformTypeIdentifiers

@MainActor
@Observable
final class SessionAnalyserModel {
    @ObservationIgnored weak var session: StreamSession!

    var spectrumMode = SpectrumMode.default
    var spectrumEnable = SpectrumEnable.default
    var spectrumTall = false
    @ObservationIgnored private var analyserPanelShown = false
    @ObservationIgnored private var toneLiveSpectrumShown = false
}

private struct SpectrumDefaultsField: Sendable {
    let read: @Sendable (UserDefaults, inout SpectrumMode) -> Void
    let writeIfChanged: @Sendable (UserDefaults, SpectrumMode, SpectrumMode) -> Void

    static func string<T: Equatable & Sendable>(
        _ key: String,
        _ keyPath: WritableKeyPath<SpectrumMode, T> & Sendable,
        parse: @escaping @Sendable (String) -> T,
        encode: @escaping @Sendable (T) -> String
    ) -> Self {
        Self(
            read: { defaults, mode in
                if let raw = defaults.string(forKey: key) {
                    mode[keyPath: keyPath] = parse(raw)
                }
            },
            writeIfChanged: { defaults, next, previous in
                let value = next[keyPath: keyPath]
                if value != previous[keyPath: keyPath] {
                    defaults.set(encode(value), forKey: key)
                }
            }
        )
    }

    static func double(
        _ key: String,
        _ keyPath: WritableKeyPath<SpectrumMode, Double> & Sendable
    ) -> Self {
        Self(
            read: { defaults, mode in
                if let value = defaults.object(forKey: key) as? Double {
                    mode[keyPath: keyPath] = value
                }
            },
            writeIfChanged: { defaults, next, previous in
                let value = next[keyPath: keyPath]
                if value != previous[keyPath: keyPath] {
                    defaults.set(value, forKey: key)
                }
            }
        )
    }
}

extension SessionAnalyserModel {
    private static let defaultsFields: [SpectrumDefaultsField] = [
        .string(StreamSession.spectrumWindowKey, \.window, parse: SpectrumWindow.clamped, encode: \.persistName),
        .string(StreamSession.spectrumSlopeKey, \.slope, parse: SpectrumSlope.clamped, encode: \.persistName),
        .string(StreamSession.spectrumSmoothingKey, \.smoothing, parse: SpectrumSmoothing.clamped, encode: \.persistName),
        .string(StreamSession.spectrumAveragingKey, \.averaging, parse: SpectrumAveraging.clamped, encode: \.persistName),
        .string(StreamSession.spectrumChannelKey, \.channel, parse: SpectrumChannel.clamped, encode: \.persistName),
        .string(StreamSession.spectrumSecondaryKey, \.secondary, parse: SpectrumSecondary.clamped, encode: \.persistName),
        .string(StreamSession.spectrumMeteringKey, \.metering, parse: SpectrumMetering.clamped, encode: \.persistName),
        .string(StreamSession.spectrumPlotFloorKey, \.plotFloor, parse: SpectrumPlotFloor.clamped, encode: \.persistName),
        .string(StreamSession.spectrumZoomKey, \.zoom, parse: SpectrumZoom.clamped, encode: \.rawValue),
        .double(StreamSession.spectrumZoomLoKey, \.zoomLoHz),
        .double(StreamSession.spectrumZoomHiKey, \.zoomHiHz),
        .string(StreamSession.spectrumLegendKey, \.legend, parse: { SpectrumLegend.clamped(stored: $0) }, encode: \.stored),
        .string(StreamSession.spectrumDeltaLegendKey, \.deltaLegend, parse: { SpectrumDeltaLegend.clamped(stored: $0) }, encode: \.stored),
    ]

    func restore(defaults: UserDefaults = .standard) {
        var mode = SpectrumMode.default
        for field in Self.defaultsFields {
            field.read(defaults, &mode)
        }
        if let a = defaults.string(forKey: StreamSession.spectrumDeltaAKey),
           let b = defaults.string(forKey: StreamSession.spectrumDeltaBKey) {
            mode.deltaA = SpectrumDeltaEnd.clamped(a)
            mode.deltaB = SpectrumDeltaEnd.clamped(b)
        }
        if let raw = defaults.string(forKey: StreamSession.spectrumEnableKey) {
            spectrumEnable = SpectrumEnable.clamped(raw)
        } else {
            spectrumEnable = .default
        }
        spectrumMode = mode.clamped()
    }

    func applyEnable(_ enable: SpectrumEnable, persist: Bool, defaults: UserDefaults = .standard) -> SpectrumEnable? {
        let next = SpectrumEnable.clamped(enable.persistName)
        guard next != spectrumEnable else { return nil }
        spectrumEnable = next
        if persist {
            defaults.set(next.persistName, forKey: StreamSession.spectrumEnableKey)
        }
        return next
    }

    func applyMode(_ mode: SpectrumMode, persist: Bool, defaults: UserDefaults = .standard) -> SpectrumMode? {
        let previous = spectrumMode
        var next = mode.clamped()
        if next.channel != previous.channel {
            next.hold = false
        }
        guard next != previous else { return nil }
        spectrumMode = next
        if persist {
            for field in Self.defaultsFields {
                field.writeIfChanged(defaults, next, previous)
            }
            if next.deltaA != previous.deltaA { defaults.set(next.deltaA.rawValue, forKey: StreamSession.spectrumDeltaAKey) }
            if next.deltaB != previous.deltaB { defaults.set(next.deltaB.rawValue, forKey: StreamSession.spectrumDeltaBKey) }
        }
        return next
    }
}

extension SessionAnalyserModel {
    func restoreSpectrumMode() {
        restore()
        session.meterPump.setSpectrumMode(session.analyser.spectrumMode)
        session.meterPump.setSpectrumEnable(session.analyser.spectrumEnable)
    }

    func setSpectrumPanelShown(_ shown: Bool) {
        analyserPanelShown = shown
        session.meterPump.setSpectrumPanelShown(analyserPanelShown || toneLiveSpectrumShown)
    }

    func setToneLiveSpectrumShown(_ shown: Bool) {
        toneLiveSpectrumShown = shown
        session.meterPump.setSpectrumPanelShown(analyserPanelShown || toneLiveSpectrumShown)
    }

    func setSpectrumEnable(_ enable: SpectrumEnable) {
        guard let next = session.analyser.applyEnable(enable, persist: !session.isPreview) else { return }
        session.meterPump.setSpectrumEnable(next)
    }

    func setSpectrumMode(_ mode: SpectrumMode) {
        guard let next = session.analyser.applyMode(mode, persist: !session.isPreview) else { return }
        session.meterPump.setSpectrumMode(next)
    }

    func setSpectrumHold(_ on: Bool) {
        var next = session.analyser.spectrumMode
        next.hold = on
        setSpectrumMode(next)
    }

    func resetSpectrumStatistics() {
        session.meterPump.resetSpectrumStatistics()
    }

    func setSpectrumTall(_ on: Bool) {
        session.analyser.spectrumTall = on
    }

    func lockSpectrumRange(lo: Double, hi: Double) {
        var next = session.analyser.spectrumMode
        next.zoom = .custom
        next.zoomLoHz = min(lo, hi)
        next.zoomHiHz = max(lo, hi)
        setSpectrumMode(next)
    }

    func resetSpectrumZoom() {
        var next = session.analyser.spectrumMode
        next.zoom = .full
        setSpectrumMode(next)
    }

    func exportSpectrumCSV() {
        let snap = session.spectrumStore.snapshot()
        let csv = SpectrumExport.csv(snap, mode: session.analyser.spectrumMode)
        let name = SpectrumExport.fileName(stamp: Date(), ext: SpectrumExport.csvExtension)
        let panel = NSSavePanel()
        panel.nameFieldStringValue = name
        panel.allowedContentTypes = [.commaSeparatedText]
        panel.begin { response in
            guard response == .OK, let url = panel.url else { return }
            do {
                try csv.write(to: url, atomically: true, encoding: .utf8)
            } catch {
                QuantapLog.write(.quiet, .app, .error, "Spectrum CSV export failed: \(error.localizedDescription)")
            }
        }
    }

    func setTapPCMTraceEnabled(_ on: Bool) {
        guard session.diagnostics.tapPCMTraceEnabled != on else { return }
        session.diagnostics.tapPCMTraceEnabled = on
        session.applyDigTraceBudget()
        if !on {
            session.telemetry.tapSampleDump = ""
        } else if TapProbeLog.shared.pcmTraceEnabled {
            session.syncCaptureUI()
            let task = Task { @MainActor [weak session] in
                // One more UI sync after the first trace lines land.
                _ = await CancelledWait.sleep(nanoseconds: 80_000_000)
                session?.syncCaptureUI()
            }
            session.teardownBag.storeTask(task, forKey: "tapPCMTraceSync")
        }
        if !session.isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.tapPCMTraceKey)
        }
    }

    func setTapPackTraceEnabled(_ on: Bool) {
        guard session.diagnostics.tapPackTraceEnabled != on else { return }
        session.diagnostics.tapPackTraceEnabled = on
        session.applyDigTraceBudget()
        if !session.isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.tapPackTraceKey)
        }
    }

    func setKeepDigTracesWhileLive(_ on: Bool) {
        guard session.diagnostics.keepDigTracesWhileLive != on else { return }
        session.diagnostics.keepDigTracesWhileLive = on
        session.applyDigTraceBudget()
        if !session.isPreview {
            AppSettingsStore.defaults.set(on, forKey: StreamSession.keepDigTracesWhileLiveKey)
        }
    }

    func setLogAmount(_ amount: QuantapLogAmount) {
        guard session.diagnostics.logAmount != amount else { return }
        session.diagnostics.logAmount = amount
        QuantapLogAmount.apply(amount)
        switch amount {
        case .quiet:
            setTapPackTraceEnabled(false)
        case .debug:
            setTapPackTraceEnabled(true)
        case .general:
            break
        }
        session.applyDigTraceBudget()
        if !session.isPreview {
            AppSettingsStore.defaults.set(amount.rawValue, forKey: StreamSession.logAmountKey)
        }
    }

    func setLogComponents(_ mask: UInt32) {
        guard session.diagnostics.logComponents != mask else { return }
        session.diagnostics.logComponents = mask
        QuantapLogComponent.apply(mask)
        if !session.isPreview {
            AppSettingsStore.defaults.set(Int(mask), forKey: StreamSession.logComponentsKey)
        }
    }

    func setLogComponent(_ component: QuantapLogComponent, enabled: Bool) {
        if enabled {
            setLogComponents(session.diagnostics.logComponents | component.mask)
        } else {
            setLogComponents(session.diagnostics.logComponents & ~component.mask)
        }
    }
}

extension SessionAnalyserModel {
    func dspDelayPaintMultiplier(live: Int? = nil) -> Int {
        let chromeL: Int
        if let live {
            chromeL = live
        } else {
            var chrome = QuantapSourceToSinkDSPChrome()
            chromeL = SourceToSinkDeadlineDoor.copyDSPChrome(&chrome) ? Int(chrome.multiplier) : 0
        }
        return DelayFillPaint.resolvedMultiplier(live: chromeL, fallback: session.resolvedDSPLiveL())
    }

    func publishDSPDelayVisual() {
        var chrome = QuantapSourceToSinkDSPChrome()
        _ = SourceToSinkDeadlineDoor.copyDSPChrome(&chrome)
        publishDSPDelayVisual(
            tapFrames: Int(chrome.tapFrames),
            compareFrames: Int(chrome.compareFrames),
            multiplier: Int(chrome.multiplier)
        )
    }

    func publishDSPDelayVisual(tapFrames: Int, compareFrames: Int, multiplier: Int? = nil) {
        guard session.dsp.isUpsamplingEnabled else {
            clearDSPDelayVisualCache()
            session.setIfChanged(\.telemetry.dspKernelFill, 0)
            session.setIfChanged(\.telemetry.dspPeakFraction, 0)
            session.setIfChanged(\.telemetry.dspDelaySeconds, 0)
            session.setIfChanged(\.telemetry.dspDelayRemainingSeconds, 0)
            clearDSPCompareDelayVisual()
            return
        }
        let L = dspDelayPaintMultiplier(live: multiplier)
        guard let visual = resolveDSPDelayVisual(multiplier: L) else { return }
        let rate = dspDelayPaintRate()
        publishDSPDelayVisualFields(visual: visual, rate: rate, multiplier: L, tapFrames: tapFrames)
        publishDSPCompareDelayVisual(rate: rate, multiplier: L, tapFrames: compareFrames)
    }

    func clearDSPDelayVisualCache() {
        session.dsp.dspDelayVisualKey = nil
        session.dsp.dspDelayVisualCached = nil
        session.dsp.dspCompareDelayVisualKey = nil
        session.dsp.dspCompareDelayVisualCached = nil
    }

    func resolveDSPDelayVisual(multiplier: Int? = nil) -> DSPSincKernel.DelayVisual? {
        guard session.dsp.isUpsamplingEnabled else {
            clearDSPDelayVisualCache()
            return nil
        }
        let key = DSPSincKernel.DelayVisualKey(
            length: session.dsp.upsampleFilterLength,
            multiplier: dspDelayPaintMultiplier(live: multiplier),
            phase: session.dsp.dspPhase,
            passband: session.dsp.dspPassband,
            allowImaging: session.dsp.dspAllowImaging,
            convolve: session.dsp.dspConvolve
        )
        if key == session.dsp.dspDelayVisualKey, let cached = session.dsp.dspDelayVisualCached {
            session.chromeHealthMonitor.recordDSPDelayCache(hit: true)
            return cached
        }
        session.chromeHealthMonitor.recordDSPDelayCache(hit: false)
        let visual = DSPSincKernel.delayVisual(for: key)
        session.dsp.dspDelayVisualKey = key
        session.dsp.dspDelayVisualCached = visual
        return visual
    }

    func resolveDSPCompareDelayVisual(multiplier: Int? = nil) -> DSPCompareDelayVisualSpec? {
        guard session.dspAB.dspABSecondInterpolatorLive, let key = dspCompareDelayVisualCacheKey(multiplier: multiplier) else {
            session.dsp.dspCompareDelayVisualKey = nil
            session.dsp.dspCompareDelayVisualCached = nil
            return nil
        }
        if key == session.dsp.dspCompareDelayVisualKey, let cached = session.dsp.dspCompareDelayVisualCached {
            return cached
        }
        let spec = dspCompareDelayVisualSpec(for: key)
        session.dsp.dspCompareDelayVisualKey = key
        session.dsp.dspCompareDelayVisualCached = spec
        return spec
    }

    func dspCompareDelayVisualCacheKey(multiplier: Int? = nil) -> DSPCompareDelayVisualKey? {
        guard session.dspAB.dspABUsesSecondInterpolator else { return nil }
        let L = dspDelayPaintMultiplier(live: multiplier)
        if session.dspAB.dspABCompareTarget.isHold {
            return nil
        }
        if session.dspAB.dspABCompareTarget.isPEQCompare {
            return DSPCompareDelayVisualKey(
                target: session.dspAB.dspABCompareTarget,
                visual: DSPSincKernel.DelayVisualKey(
                    length: session.dsp.upsampleFilterLength,
                    multiplier: L,
                    phase: session.dsp.dspPhase,
                    passband: session.dsp.dspPassband,
                    allowImaging: session.dsp.dspAllowImaging,
                    convolve: session.dsp.dspConvolve
                )
            )
        }
        guard let id = session.dspAB.dspABCompareTarget.dspID, let config = session.dspConfig(id: id) else { return nil }
        let taps = DSPSincKernel.TapLength.clamped(config.taps)
        let conv = DSPCompatible.clampConvolve(config.convolve, phase: config.phase)
        return DSPCompareDelayVisualKey(
            target: session.dspAB.dspABCompareTarget,
            visual: DSPSincKernel.DelayVisualKey(
                length: taps,
                multiplier: L,
                phase: config.phase,
                passband: config.passband,
                allowImaging: config.allowImaging,
                convolve: conv
            )
        )
    }

    func dspCompareDelayVisualSpec(for key: DSPCompareDelayVisualKey) -> DSPCompareDelayVisualSpec {
        DSPCompareDelayVisualSpec(visual: DSPSincKernel.delayVisual(for: key.visual), taps: key.visual.length)
    }

    func dspDelayPaintRate() -> Double {
        session.devices.tapSampleRate >= StreamFormat.minRate
            ? session.devices.tapSampleRate
            : (session.inputFormat?.sampleRate ?? StreamFormat.cdRate)
    }

    func publishDSPDelayVisualFields(
        visual: DSPSincKernel.DelayVisual,
        rate: Double,
        multiplier: Int,
        tapFrames: Int
    ) {
        let L = max(multiplier, 1)
        session.setIfChanged(\.telemetry.dspPeakFraction, SessionChromeCadence.rounded(visual.peakFraction, places: 3))
        publishDSPDelayVisualFillFields(visual: visual, rate: rate, multiplier: L, tapFrames: tapFrames)
    }

    func publishDSPDelayVisualFillFields(
        visual: DSPSincKernel.DelayVisual,
        rate: Double,
        multiplier: Int,
        tapFrames: Int
    ) {
        let L = max(multiplier, 1)
        session.setIfChanged(\.telemetry.dspKernelFill, SessionChromeCadence.rounded(visual.fillFraction(
            tapFrames: tapFrames,
            multiplier: L
        ), places: 2))
        session.setIfChanged(\.telemetry.dspDelaySeconds, SessionChromeCadence.rounded(
            visual.delaySeconds(inputRate: rate, multiplier: L), places: 3
        ))
        session.setIfChanged(\.telemetry.dspDelayRemainingSeconds, SessionChromeCadence.rounded(visual.remainingSeconds(
            tapFrames: tapFrames,
            multiplier: L,
            inputRate: rate
        ), places: 2))
    }

    func clearDSPCompareDelayVisual() {
        session.setIfChanged(\.telemetry.dspCompareKernelFill, 0)
        session.setIfChanged(\.telemetry.dspComparePeakFraction, 0)
        session.setIfChanged(\.telemetry.dspCompareDelaySeconds, 0)
        session.setIfChanged(\.telemetry.dspCompareRemainingSeconds, 0)
        session.setIfChanged(\.telemetry.dspCompareTapCount, 0)
    }

    func publishDSPCompareDelayVisual(rate: Double, multiplier: Int, tapFrames: Int) {
        guard let spec = resolveDSPCompareDelayVisual(multiplier: multiplier) else {
            clearDSPCompareDelayVisual()
            return
        }
        publishDSPCompareDelayVisualFields(spec: spec, rate: rate, multiplier: multiplier, tapFrames: tapFrames)
    }

    func publishDSPCompareDelayVisualFields(
        spec: DSPCompareDelayVisualSpec,
        rate: Double,
        multiplier: Int,
        tapFrames: Int
    ) {
        let L = max(multiplier, 1)
        let visual = spec.visual
        session.setIfChanged(\.telemetry.dspComparePeakFraction, SessionChromeCadence.rounded(visual.peakFraction, places: 3))
        session.setIfChanged(\.telemetry.dspCompareKernelFill, SessionChromeCadence.rounded(visual.fillFraction(
            tapFrames: tapFrames,
            multiplier: L
        ), places: 2))
        session.setIfChanged(\.telemetry.dspCompareDelaySeconds, SessionChromeCadence.rounded(
            visual.delaySeconds(inputRate: rate, multiplier: L), places: 3
        ))
        session.setIfChanged(\.telemetry.dspCompareRemainingSeconds, SessionChromeCadence.rounded(visual.remainingSeconds(
            tapFrames: tapFrames,
            multiplier: L,
            inputRate: rate
        ), places: 2))
        session.setIfChanged(\.telemetry.dspCompareTapCount, spec.taps)
    }

    func sampleHopRates() {
        let now = Date()
        let tx = session.http.bytesSent
        let rx = session.localRenderer.bytesReceived
        if tx == session.hopTxBytes, rx == session.hopRxBytes, session.telemetry.httpTxRate == 0, session.telemetry.httpRxRate == 0 {
            session.hopSampleAt = now
            return
        }
        let dt = now.timeIntervalSince(session.hopSampleAt)
        guard dt >= 0.2 else { return }
        let instTx = Double(max(0, tx - session.hopTxBytes)) / dt
        let instRx = Double(max(0, rx - session.hopRxBytes)) / dt
        let alpha = min(1, dt / 1.0)
        session.setIfChanged(\.telemetry.httpTxRate, Self.publishedByteRate(session.telemetry.httpTxRate * (1 - alpha) + instTx * alpha))
        session.setIfChanged(\.telemetry.httpRxRate, Self.publishedByteRate(session.telemetry.httpRxRate * (1 - alpha) + instRx * alpha))
        session.hopTxBytes = tx
        session.hopRxBytes = rx
        session.hopSampleAt = now
    }
}

extension SessionAnalyserModel {
    func formatsAligned(_ native: StreamFormat, _ pipe: StreamFormat) -> Bool {
        PackedPipe.nativeMatchesPipe(native, pipe, always24: session.dsp.always24BitPipe)
    }

    enum LockedMusicSeed {
        case none
        case awaitingBits(Double, channels: Int)
        case ready(StreamFormat)
    }

    func lockedMusicSeed() -> SessionAnalyserModel.LockedMusicSeed {
        var hz = 0.0
        var bits = Int32(0)
        var channels = Int32(0)
        quantap_audio_locked_seed(&hz, &bits, &channels)
        guard hz >= StreamFormat.minRate else { return .none }
        guard bits == 16 || bits == 24 else {
            return .awaitingBits(hz, channels: channels > 0 ? Int(channels) : 2)
        }
        return .ready(StreamFormat(
            sampleRate: hz,
            bitDepth: Int(bits),
            channels: channels > 0 ? Int(channels) : 2
        ))
    }

    func fileSeedFormatForDSPHop() -> StreamFormat? {
        guard let hz = TrackRateRace.musicFileSeedHz(track: session.music.track), hz >= StreamFormat.minRate, let bits = session.music.track?.probedBitDepth, bits == 16 || bits == 24 else {
            return nil
        }
        return StreamFormat(sampleRate: hz, bitDepth: bits, channels: 2)
    }

    func musicFormatForDSPHop() -> StreamFormat? {
        switch lockedMusicSeed() {
        case .none:
            fileSeedFormatForDSPHop()
        case .awaitingBits:
            nil as StreamFormat?
        case .ready(let format):
            format
        }
    }

    func tapClockFormat(mixRate: Double? = nil) -> StreamFormat {
        switch lockedMusicSeed() {
        case .awaitingBits(let hz, channels: let channels):
            let rate = (mixRate != nil && mixRate! >= StreamFormat.minRate) ? mixRate! : hz
            return StreamFormat(sampleRate: rate, bitDepth: 0, channels: channels)
        case .ready(let locked):
            if let mixRate, mixRate >= StreamFormat.minRate {
                return StreamFormat(sampleRate: mixRate, bitDepth: locked.bitDepth, channels: locked.channels)
            }
            return locked
        case .none:
            break
        }
        let file = fileSeedFormatForDSPHop()
        let depth = file?.bitDepth ?? 0
        let channels = file?.channels ?? 2
        if let mixRate, mixRate >= StreamFormat.minRate {
            return StreamFormat(sampleRate: mixRate, bitDepth: depth, channels: channels)
        }
        if let file {
            return file
        }
        let hz = GridSession.followMusicClockHz(
            state: session.gridHuntState,
            lockedHz: session.gridLockedHz,
            candidateHz: session.gridHuntCandidateHz,
            mixHz: session.devices.loopbackSampleRate
        )
        return StreamFormat(sampleRate: hz, bitDepth: depth, channels: channels)
    }

    func invalidateMusicLogForNewTrack() {
        session.music.musicRateOrigin = MusicCardLogPaint.invalidateOrigin(session.music.musicRateOrigin)
    }

    @MainActor
    func applyMusicPlaybackChange(playing: Bool) {
        guard session.isMusicSource else { return }
        let wasPaused = session.music.tapMusicPaused
        session.noteMusicPaused(!playing)
        session.music.musicPlaying = playing
        if playing, wasPaused {
            restoreMusicCardHuntOriginIfLocked()
        }
    }

    func restoreMusicCardHuntOriginIfLocked() {
        guard session.gridLockedHz >= StreamFormat.minRate else { return }
        if session.music.musicRateOrigin == .remembered {
            session.music.musicRateOrigin = .hunt
        }
    }

    func huntPackFormatFlags() -> QuantapHuntPackFormatFactsLive {
        var facts = QuantapHuntPackFormatFactsLive()
        facts.isUpsampling = session.dsp.isUpsamplingEnabled ? 1 : 0
        facts.upsampleMultiplier = Int32(session.dsp.upsampleMultiplier)
        facts.upsampleTyped = 1
        facts.upsampleFactorOrZero = Int32(session.dsp.upsampleMultiplierMode.factor ?? 0)
        facts.upsampleRawMode = 0
        facts.liveDSPOutputBits = Int32(session.liveDSPOutputBits)
        facts.always24 = session.dsp.always24BitPipe ? 1 : 0
        facts.tapNativeBits = Int32(session.tapNativeBits)
        facts.isLocalDACMode = session.isLocalDACMode ? 1 : 0
        facts.isStreaming = session.enginePlaying ? 1 : 0
        facts.usesRemoteHTTP = session.usesRemoteHTTP ? 1 : 0
        facts.liveFormat.sampleRate = session.format.sampleRate
        facts.liveFormat.bitDepth = Int32(session.format.bitDepth)
        facts.liveFormat.channels = Int32(session.format.channels)
        facts.liveFormat.isFloat = session.format.isFloat ? 1 : 0
        return facts
    }

    func huntPackCapsArgs(
        _ caps: RendererCapabilities,
        ratesPtr: UnsafePointer<Double>?,
        rateCount: Int32,
        modeRates: UnsafePointer<Double>?,
        modeDepths: UnsafePointer<Int32>?,
        modeCount: Int32,
        depths: UnsafePointer<Int32>?,
        depthCount: Int32
    ) -> QuantapHuntPackCapsArgs {
        var args = QuantapHuntPackCapsArgs()
        args.isUnknown = caps.isUnknown ? 1 : 0
        args.pcmRateOpen = caps.pcmRateOpen ? 1 : 0
        args.noSharedModes = caps.noSharedModes ? 1 : 0
        args.channels = Int32(caps.channels)
        args.rates = ratesPtr
        args.rateCount = rateCount
        args.depths = depths
        args.depthCount = depthCount
        args.modeRates = modeRates
        args.modeDepths = modeDepths
        args.modeCount = modeCount
        return args
    }

    func huntPackFormat(_ format: StreamFormat) -> QuantapHuntPackFormat {
        QuantapHuntPackFormat(
            sampleRate: format.sampleRate,
            bitDepth: Int32(format.bitDepth),
            channels: Int32(format.channels),
            isFloat: format.isFloat ? 1 : 0
        )
    }

    func streamFormat(from packed: QuantapHuntPackFormat) -> StreamFormat {
        StreamFormat(
            sampleRate: packed.sampleRate,
            bitDepth: Int(packed.bitDepth),
            channels: Int(packed.channels),
            isFloat: packed.isFloat != 0
        )
    }

    func withHuntPackBoundCaps<R>(
        _ body: (
            inout QuantapHuntPackFormatFactsLive,
            inout QuantapHuntPackCapsArgs,
            inout QuantapHuntPackCapsArgs,
            inout QuantapHuntPackCapsArgs
        ) -> R
    ) -> R {
        var flags = huntPackFormatFlags()
        let endpoint = endpointCaps()
        let dac = session.dsp.dacPipeCaps
        let remote = session.lan.remoteCaps
        return endpoint.formatArrays { eRates, eRateN, eModeRates, eModeDepths, eModeN, eDepths, eDepthN in
            dac.formatArrays { dRates, dRateN, dModeRates, dModeDepths, dModeN, dDepths, dDepthN in
                remote.formatArrays { rRates, rRateN, rModeRates, rModeDepths, rModeN, rDepths, rDepthN in
                    var endpointArgs = self.huntPackCapsArgs(endpoint, ratesPtr: eRates, rateCount: eRateN, modeRates: eModeRates, modeDepths: eModeDepths, modeCount: eModeN, depths: eDepths, depthCount: eDepthN)
                    var dacArgs = self.huntPackCapsArgs(dac, ratesPtr: dRates, rateCount: dRateN, modeRates: dModeRates, modeDepths: dModeDepths, modeCount: dModeN, depths: dDepths, depthCount: dDepthN)
                    var remoteArgs = self.huntPackCapsArgs(remote, ratesPtr: rRates, rateCount: rRateN, modeRates: rModeRates, modeDepths: rModeDepths, modeCount: rModeN, depths: rDepths, depthCount: rDepthN)
                    return body(&flags, &endpointArgs, &dacArgs, &remoteArgs)
                }
            }
        }
    }

    func nativeFormat(for music: StreamFormat) -> StreamFormat {
        var src = huntPackFormat(music)
        var out = QuantapHuntPackFormat()
        withHuntPackBoundCaps { flags, endpoint, dac, remote in
            quantap_hunt_pack_native_format_bind(&flags, &endpoint, &dac, &remote, &src, &out)
        }
        return streamFormat(from: out)
    }

    /// Pass `holdLiveContainer: false` to bypass the same-rate container hold when promoting a live 16-bit ring to 24-bit.
    func pipeFormat(for music: StreamFormat, holdLiveContainer: Bool = true) -> StreamFormat {
        var src = huntPackFormat(music)
        var out = QuantapHuntPackFormat()
        withHuntPackBoundCaps { flags, endpoint, dac, remote in
            quantap_hunt_pack_pipe_format_bind(&flags, &endpoint, &dac, &remote, &src, holdLiveContainer ? 1 : 0, &out)
        }
        return streamFormat(from: out)
    }

    func remoteHTTPIdleFacts(for music: StreamFormat) -> RemoteHTTPIdleFacts {
        var src = huntPackFormat(music)
        var out = QuantapHuntPackRemoteHTTPIdleFacts()
        withHuntPackBoundCaps { flags, endpoint, dac, remote in
            quantap_hunt_pack_remote_http_idle_bind(&flags, &endpoint, &dac, &remote, &src, &out)
        }
        return RemoteHTTPIdleFacts(
            usesRemoteHTTP: out.usesRemoteHTTP != 0,
            remoteCapsUnknown: out.remoteCapsUnknown != 0,
            acceptsPacked: out.acceptsPacked != 0,
            packedLabel: streamFormat(from: out.packed).shortLabel
        )
    }

    func httpIdleCause(for music: StreamFormat) -> RemoteHTTPIdleCause {
        RemoteHTTPIdleGate.cause(remoteHTTPIdleFacts(for: music))
    }

    func endpointCaps() -> RendererCapabilities {
        session.output.rendererCaps
    }

    func outputPipeMatches(_ target: StreamFormat) -> Bool {
        session.format.matches(target)
            && session.http.format.matches(target)
            && (session.lan.dlnaFormat?.matches(target) ?? true)
    }

    func confirmAdoptOpensEgress() -> Bool {
        PipeModeEgress.mayRequestConfirmAdoptEgress(
            pipeReady: session.pipeMode.isReady,
            holdsUntilLock: GridSession.holdsPipeReadyUSB(
                phase: session.gridHuntState,
                streaming: session.enginePlaying
            )
        )
    }
}
