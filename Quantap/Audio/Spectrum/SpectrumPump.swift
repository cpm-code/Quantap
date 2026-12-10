import Dispatch
import Foundation

final nonisolated class SpectrumPump: @unchecked Sendable {
    let store: SpectrumStore
    let pumpContext: OpaquePointer

    let spectrumTapFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumDSPFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumDSPBFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumHoldFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumToneFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumShapedFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)

    let spectrumQueue = DispatchQueue.quantapSerial(label: SpectrumPumpLane.fft.queueLabel, qos: .utility)

    let utilityPump: OpaquePointer
    var spectrumMode = SpectrumMode.default
    var spectrumEnable = SpectrumEnable.default
    var spectrumPumpWanted = false
    var spectrumPanelShown = true
    var spectrumLiveApplied = false
    var spectrumOffCleared = false
    let health = SpectrumHealthMonitor()

    init(store: SpectrumStore, utilityPump: OpaquePointer) {
        self.store = store
        self.utilityPump = utilityPump
        pumpContext = quantap_spectrum_pump_context_create()
        spectrumQueue.sync {
            applyPushModesLocked()
        }
    }

    deinit {
        quantap_spectrum_pump_context_destroy(pumpContext)
    }

    func notePumpWanted(_ wanted: Bool) {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            spectrumPumpWanted = wanted
            applySpectrumEnableLocked()
        }
    }

    func notePanelShown(_ shown: Bool) {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            spectrumPanelShown = shown
            applySpectrumEnableLocked()
        }
    }

    func setSpectrumEnable(_ enable: SpectrumEnable) {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            let next = SpectrumEnable.clamped(enable.persistName)
            spectrumEnable = next
            applySpectrumEnableLocked()
        }
    }

    func setSpectrumMode(_ mode: SpectrumMode) {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            spectrumMode = mode.clamped()
            applyPushModesLocked()
        }
    }

    func resetSpectrumStatistics() {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            quantap_spectrum_pump_context_execute_reset(pumpContext)
        }
    }

    func resetSpectrumState() {
        spectrumQueue.async { [weak self] in
            self?.resetSpectrumStateLocked()
        }
    }

    func finishSpectrumQueue() {
        spectrumQueue.drainReentrant()
    }

    func runTick() {
        spectrumQueue.syncReentrant { tickSpectrum() }
    }

    func resetSpectrumStateLocked() {
        quantap_spectrum_pump_context_utility_reset(pumpContext)
        health.reset()
        store.reset()
    }

    func setSpectrumFeedsArmed(_ on: Bool) {
        spectrumTapFeed.setArmed(on)
        spectrumDSPFeed.setArmed(on)
        spectrumDSPBFeed.setArmed(on)
        spectrumHoldFeed.setArmed(on)
        spectrumToneFeed.setArmed(on)
        spectrumShapedFeed.setArmed(on)
    }

    func applySpectrumEnableLocked() {
        let live = spectrumPumpWanted && spectrumEnable.runsFFT && spectrumPanelShown
        if live {
            guard !spectrumLiveApplied else { return }
            spectrumLiveApplied = true
            spectrumOffCleared = false
            setSpectrumFeedsArmed(true)
            quantap_source_to_sink_set_dsp_chrome_wanted(1)
            AnalyserUtilityPump.startSpectrum(utilityPump, queue: spectrumQueue)
            return
        }
        if spectrumLiveApplied {
            quantap_source_to_sink_set_dsp_chrome_wanted(0)
            AnalyserUtilityPump.stopSpectrum(utilityPump)
            spectrumLiveApplied = false
        }
        setSpectrumFeedsArmed(false)
        guard !spectrumEnable.runsFFT, !spectrumOffCleared else { return }
        spectrumOffCleared = true
        resetSpectrumStateLocked()
    }
}

extension SpectrumPump {
    func tickSpectrum() {
        let tickStart = DSPLoopClock.ns()
        var tickIn = QuantapSpectrumPumpSourceToSinkTickIn()
        tickIn.runsFFT = spectrumEnable.runsFFT ? 1 : 0
        tickIn.now = 0
        tickIn.ringTap = spectrumTapFeed.nativeRing
        tickIn.ringHold = spectrumHoldFeed.nativeRing
        tickIn.ringDSP = spectrumDSPFeed.nativeRing
        tickIn.ringDSPB = spectrumDSPBFeed.nativeRing
        tickIn.ringTone = spectrumToneFeed.nativeRing
        tickIn.ringShaped = spectrumShapedFeed.nativeRing
        let hops = Int(quantap_spectrum_pump_context_tick_source_to_sink(pumpContext, store.nativeStore, &tickIn))
        health.recordTick(nanoseconds: DSPLoopClock.ns() - tickStart, hops: hops)
    }

    func applyPushModesLocked() {
        var tap = spectrumMode.pumpPushMode(dspOverlay: false)
        var overlay = spectrumMode.pumpPushMode(dspOverlay: true)
        withUnsafePointer(to: &tap) { tapPtr in
            withUnsafePointer(to: &overlay) { overlayPtr in
                setPumpPushMode(tapPtr, overlayPtr)
            }
        }
        var chrome = spectrumMode.pumpPublishChrome()
        withUnsafePointer(to: &chrome) { setPumpPublishChrome($0) }
    }

    private func setPumpPushMode(
        _ tap: UnsafePointer<QuantapSpectrumPumpPushMode>,
        _ overlay: UnsafePointer<QuantapSpectrumPumpPushMode>
    ) {
        quantap_spectrum_pump_context_set_push_mode(pumpContext, tap, overlay)
    }

    private func setPumpPublishChrome(_ chrome: UnsafePointer<QuantapSpectrumPumpPublishChrome>) {
        quantap_spectrum_pump_context_set_publish_chrome(pumpContext, chrome)
    }
}

extension SpectrumMode {
    func pumpPushMode(dspOverlay: Bool) -> QuantapSpectrumPumpPushMode {
        let mode = self
        var out = QuantapSpectrumPumpPushMode()
        out.window = mode.window.fftKernel
        out.hold = mode.hold ? 1 : 0
        out.channel = mode.channel.fftKernel
        out.otherChannel = mode.channel.complement.fftKernel
        out.underlayOther = !dspOverlay && mode.channel.drawsUnderlay ? 1 : 0
        out.average = mode.averaging == .none ? 0 : 1
        out.averageInfinite = mode.averaging.isInfinite ? 1 : 0
        out.averageAlpha = mode.averaging.alpha
        out.smooth = mode.smoothing.fractionOfOctave
        out.slopeDbPerOctave = mode.slope.dbPerOctave
        out.floorDb = SpectrumMode.floorDb
        if dspOverlay {
            out.secondary = 0
        } else {
            switch mode.secondary {
            case .none: out.secondary = 0
            case .realtimeMax: out.secondary = 1
            case .allTimeMax: out.secondary = 2
            @unknown default: out.secondary = 0
            }
        }
        out.peakHoldSeconds = SpectrumMode.peakHoldSeconds
        out.rmsTauSeconds = mode.metering.rmsTauSeconds
        out.usesLUFS = mode.metering.usesLUFS ? 1 : 0
        out.meteringIsLUFSSL = mode.metering == .lufsSL ? 1 : 0
        out.rmsBiasDb = mode.metering.rmsBiasDb
        out.lufsOffsetDb = SpectrumMode.lufsOffsetDb
        return out
    }

    func pumpPublishChrome() -> QuantapSpectrumPumpPublishChrome {
        var chrome = QuantapSpectrumPumpPublishChrome()
        chrome.holdMode = hold ? 1 : 0
        chrome.deltaA = deltaA.pumpCode
        chrome.deltaB = deltaB.pumpCode
        chrome.underlayOther = channel.drawsUnderlay ? 1 : 0
        chrome.secondaryNone = secondary == .none ? 1 : 0
        return chrome
    }
}

extension SpectrumDeltaEnd {
    var pumpCode: Int32 {
        switch self {
        case .source: Int32(quantapSpectrumDeltaEndSource)
        case .dsp: Int32(quantapSpectrumDeltaEndDSP)
        case .shaped: Int32(quantapSpectrumDeltaEndShaped)
        case .hold: Int32(quantapSpectrumDeltaEndHold)
        case .compare: Int32(quantapSpectrumDeltaEndCompare)
        }
    }
}
