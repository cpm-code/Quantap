import Dispatch
import Foundation
import Synchronization

final nonisolated class SpectrumPump: Sendable {
    private struct State: Sendable {
        var spectrumMode = SpectrumMode.default
        var spectrumEnable = SpectrumEnable.default
        var spectrumPumpWanted = false
        var spectrumPanelShown = false
        var spectrumLiveApplied = false
        var spectrumOffCleared = false
    }

    let store: SpectrumStore
    private let pumpContextHandle: SendableOpaquePointer
    private var pumpContext: OpaquePointer {
        pumpContextHandle.pointer
    }

    let spectrumTapFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumDSPFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumDSPBFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumHoldFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumToneFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)
    let spectrumShapedFeed = SpectrumSampleRing(capacityFrames: SpectrumLRebin.feedFrames)

    let spectrumQueue = DispatchQueue.quantapSerial(label: SpectrumPumpLane.fft.queueLabel, qos: .utility)

    private let utilityPumpHandle: SendableOpaquePointer
    private var utilityPump: OpaquePointer {
        utilityPumpHandle.pointer
    }

    private let state = Mutex(State())
    let health = SpectrumHealthMonitor()

    var spectrumMode: SpectrumMode {
        state.withLock { $0.spectrumMode }
    }

    var spectrumEnable: SpectrumEnable {
        state.withLock { $0.spectrumEnable }
    }

    var spectrumLiveApplied: Bool {
        state.withLock { $0.spectrumLiveApplied }
    }

    init(store: SpectrumStore, utilityPump: OpaquePointer) {
        self.store = store
        utilityPumpHandle = SendableOpaquePointer(utilityPump)
        pumpContextHandle = SendableOpaquePointer(quantap_spectrum_pump_context_create())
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
            state.withLock { $0.spectrumPumpWanted = wanted }
            applySpectrumEnableLocked()
        }
    }

    func notePanelShown(_ shown: Bool) {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            state.withLock { $0.spectrumPanelShown = shown }
            applySpectrumEnableLocked()
        }
    }

    func setSpectrumEnable(_ enable: SpectrumEnable) {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            let next = SpectrumEnable.clamped(enable.persistName)
            state.withLock { $0.spectrumEnable = next }
            applySpectrumEnableLocked()
        }
    }

    func setSpectrumMode(_ mode: SpectrumMode) {
        spectrumQueue.async { [weak self] in
            guard let self else { return }
            let next = mode.clamped()
            state.withLock { $0.spectrumMode = next }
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
        enum Action {
            case none
            case start
            case stop(clearOff: Bool)
            case disarm(clearOff: Bool)
        }
        let action = state.withLock { s -> Action in
            let live = s.spectrumPumpWanted && s.spectrumEnable.runsFFT && s.spectrumPanelShown
            if live {
                guard !s.spectrumLiveApplied else { return .none }
                s.spectrumLiveApplied = true
                s.spectrumOffCleared = false
                return .start
            }
            let wasLive = s.spectrumLiveApplied
            if wasLive {
                s.spectrumLiveApplied = false
            }
            let shouldClearOff: Bool
            if !s.spectrumEnable.runsFFT, !s.spectrumOffCleared {
                s.spectrumOffCleared = true
                shouldClearOff = true
            } else {
                shouldClearOff = false
            }
            return wasLive ? .stop(clearOff: shouldClearOff) : .disarm(clearOff: shouldClearOff)
        }
        switch action {
        case .none:
            break
        case .start:
            setSpectrumFeedsArmed(true)
            quantap_source_to_sink_set_dsp_chrome_wanted(1)
            AnalyserUtilityPump.startSpectrum(utilityPump, queue: spectrumQueue)
        case .stop(let clearOff):
            quantap_source_to_sink_set_dsp_chrome_wanted(0)
            AnalyserUtilityPump.stopSpectrum(utilityPump)
            setSpectrumFeedsArmed(false)
            if clearOff {
                resetSpectrumStateLocked()
            }
        case .disarm(let clearOff):
            setSpectrumFeedsArmed(false)
            if clearOff {
                resetSpectrumStateLocked()
            }
        }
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
        let mode = spectrumMode
        var tap = mode.pumpPushMode(dspOverlay: false)
        var overlay = mode.pumpPushMode(dspOverlay: true)
        withUnsafePointer(to: &tap) { tapPtr in
            withUnsafePointer(to: &overlay) { overlayPtr in
                setPumpPushMode(tapPtr, overlayPtr)
            }
        }
        var chrome = mode.pumpPublishChrome()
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
