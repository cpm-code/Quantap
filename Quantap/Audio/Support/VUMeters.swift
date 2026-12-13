import Dispatch
import Foundation
import os
import Synchronization

private final class MeterCallbackBox<Owner: AnyObject & Sendable>: Sendable {
    private struct WeakOwner: Sendable {
        weak var value: Owner?
    }

    private let owner = Mutex(WeakOwner())

    func bind(_ owner: Owner) {
        self.owner.withLock { $0.value = owner }
    }

    func clear() {
        owner.withLock { $0.value = nil }
    }

    func invoke(_ body: (Owner) -> Void) {
        guard let strong = owner.withLock({ $0 }).value else { return }
        body(strong)
    }
}

/// Borrowed by the utility-pump tick so a queued gather never keeps `VUMeterPump` alive past owner deinit.
private final class VUMeterGatherLane: Sendable {
    let store: VUMeterStore
    let captureRing: PCMRingBuffer
    let playRing: PCMRingBuffer
    private struct Gate: Sendable {
        var httpRing: PCMRingBuffer
        var dacFallbackRing: PCMRingBuffer?
        var metersRunning = false
    }

    private let gate: Mutex<Gate>
    private let queue: DispatchQueue
    private nonisolated(unsafe) let utilityPump: OpaquePointer

    init(
        captureRing: PCMRingBuffer,
        playRing: PCMRingBuffer,
        store: VUMeterStore,
        utilityPump: OpaquePointer,
        queue: DispatchQueue
    ) {
        self.captureRing = captureRing
        self.playRing = playRing
        self.store = store
        self.utilityPump = utilityPump
        self.queue = queue
        gate = Mutex(Gate(httpRing: captureRing, dacFallbackRing: playRing))
    }

    func setSinkRings(http: PCMRingBuffer, dac: PCMRingBuffer?) {
        gate.withLock { g in
            g.httpRing = http
            g.dacFallbackRing = dac
        }
    }

    var isRunning: Bool {
        gate.withLock { $0.metersRunning }
    }

    /// Re-read by queued starts so teardown wins.
    func arm() -> Bool {
        gate.withLock { g in
            if g.metersRunning { return false }
            g.metersRunning = true
            return true
        }
    }

    func disarm() -> Bool {
        gate.withLock { g in
            let was = g.metersRunning
            g.metersRunning = false
            return was
        }
    }

    func markStopped() {
        gate.withLock { $0.metersRunning = false }
    }

    func startTapIfStillRunning() {
        let running = gate.withLock { $0.metersRunning }
        guard running else { return }
        quantap_analyser_utility_pump_start_tap_vu(utilityPump, queue)
    }

    func stopTap() {
        AnalyserUtilityPump.stopTapVU(utilityPump)
    }

    func vuGatherTick() {
        var (tickIn, httpSource, dacSource) = fillVUMeterGatherTickIn()
        withExtendedLifetime((httpSource, dacSource)) {
            store.withRetainedDACDeadline { deadline in
                tickIn.dacDeadline = deadline
                quantap_vu_meter_gather_tick(&tickIn)
            }
        }
    }

    func fillVUMeterGatherTickIn() -> (
        tickIn: QuantapVUMeterGatherTickIn,
        httpSource: PCMRingBuffer,
        dacSource: PCMRingBuffer?
    ) {
        let (httpSource, dacSource) = gate.withLock { ($0.httpRing, $0.dacFallbackRing) }
        var openTapL: Float = 0
        var openTapR: Float = 0
        var openDSPL: Float = 0
        var openDSPR: Float = 0
        var openDSPOn: Int32 = 0
        let openLive = quantap_source_to_sink_take_vu_peaks(&openTapL, &openTapR, &openDSPL, &openDSPR, &openDSPOn) != 0
        let rawTap = openLive ? (peakL: openTapL, peakR: openTapR) : (peakL: Float(0), peakR: Float(0))
        let dspOn = openLive && openDSPOn != 0
        var fill = 0.0
        var seconds = 0.0
        var holding = false
        if let stats = captureRing.tryStats() {
            fill = stats.fill
            seconds = stats.seconds
            holding = stats.holding
        }
        var inVal = QuantapVUMeterGatherTickIn()
        inVal.store = store.cpp
        inVal.captureRingMeter = captureRing.ringMeter
        inVal.playRingMeter = playRing.ringMeter
        inVal.httpRingMeter = httpSource.ringMeter
        inVal.dacFallbackMeter = dacSource?.ringMeter
        inVal.rawTapL = rawTap.peakL
        inVal.rawTapR = rawTap.peakR
        inVal.dspPeakL = dspOn ? openDSPL : 0
        inVal.dspPeakR = dspOn ? openDSPR : 0
        inVal.dspOn = dspOn ? 1 : 0
        inVal.fill = fill
        inVal.seconds = seconds
        inVal.holding = holding ? 1 : 0
        inVal.delayDSPOn = dspOn ? 1 : 0
        var dspChrome = QuantapSourceToSinkDSPChrome()
        if SourceToSinkDeadlineDoor.copyDSPChrome(&dspChrome) {
            inVal.delayTapFrames = Int32(clamping: dspChrome.tapFrames)
            inVal.delayCompareFrames = Int32(clamping: dspChrome.compareFrames)
            inVal.delayMultiplier = dspChrome.multiplier
            if dspChrome.dspOn != 0 {
                inVal.delayDSPOn = 1
            }
        } else {
            inVal.delayTapFrames = 0
            inVal.delayCompareFrames = 0
            inVal.delayMultiplier = 0
        }
        return (inVal, httpSource, dacSource)
    }
}

final nonisolated class VUMeterPump: Sendable {
    let store: VUMeterStore

    let captureRing: PCMRingBuffer
    let playRing: PCMRingBuffer

    private let lane: VUMeterGatherLane
    private let queue: DispatchQueue

    private nonisolated(unsafe) let utilityPump: OpaquePointer
    private let spectrum: SpectrumPump
    private let vuBox: MeterCallbackBox<VUMeterGatherLane>
    private let spectrumBox: MeterCallbackBox<SpectrumPump>
    private let vuToken: UInt
    private let spectrumToken: UInt
    init(captureRing: PCMRingBuffer, playRing: PCMRingBuffer, store: VUMeterStore, spectrumStore: SpectrumStore = SpectrumStore()) {
        self.captureRing = captureRing
        self.playRing = playRing
        self.store = store
        let queue = DispatchQueue.quantapSerial(
            label: SpectrumPumpLane.tapVU.queueLabel,
            qos: .utility
        )
        self.queue = queue
        utilityPump = AnalyserUtilityPump.create()
        lane = VUMeterGatherLane(
            captureRing: captureRing,
            playRing: playRing,
            store: store,
            utilityPump: utilityPump,
            queue: queue
        )
        spectrum = SpectrumPump(
            store: spectrumStore,
            utilityPump: utilityPump
        )
        let vuBox = MeterCallbackBox<VUMeterGatherLane>()
        let spectrumBox = MeterCallbackBox<SpectrumPump>()
        vuToken = CBridgeTokenRegistry.register(vuBox)
        spectrumToken = CBridgeTokenRegistry.register(spectrumBox)
        self.vuBox = vuBox
        self.spectrumBox = spectrumBox
        vuBox.bind(lane)
        spectrumBox.bind(spectrum)
        bindUtilityTicks()
    }

    deinit {
        // Clear the tick's lane borrow before draining so a queued gather cannot run mid-teardown.
        lane.markStopped()
        vuBox.clear()
        spectrumBox.clear()
        AnalyserUtilityPump.stopTapVU(utilityPump)
        AnalyserUtilityPump.stopSpectrum(utilityPump)
        finishQueue()
        spectrum.finishSpectrumQueue()
        CBridgeTokenRegistry.unregister(vuToken)
        CBridgeTokenRegistry.unregister(spectrumToken)
        AnalyserUtilityPump.destroy(utilityPump)
    }

    private func finishQueue() {
        queue.drainReentrant()
    }

    private func bindUtilityTicks() {
        let vuCtx = CBridgeTokenRegistry.rawContext(vuToken)
        AnalyserUtilityPump.setTapVUTick(utilityPump, fn: Self.tapVUTickTrampoline, context: vuCtx)
        let spectrumCtx = CBridgeTokenRegistry.rawContext(spectrumToken)
        AnalyserUtilityPump.setSpectrumTick(utilityPump, fn: Self.spectrumTickTrampoline, context: spectrumCtx)
    }

    private static let tapVUTickTrampoline: AnalyserUtilityPump.TickFn = { ctx in
        CBridgeTokenRegistry.lookup(ctx, as: MeterCallbackBox<VUMeterGatherLane>.self)?
            .invoke { $0.vuGatherTick() }
    }

    private static let spectrumTickTrampoline: AnalyserUtilityPump.TickFn = { ctx in
        CBridgeTokenRegistry.lookup(ctx, as: MeterCallbackBox<SpectrumPump>.self)?
            .invoke { $0.tickSpectrum() }
    }

    func setSinkRings(http: PCMRingBuffer, dac: PCMRingBuffer?) {
        lane.setSinkRings(http: http, dac: dac)
    }

    var isRunning: Bool {
        lane.isRunning
    }

    func start() {
        guard lane.arm() else { return }
        let lane = lane
        queue.async {
            lane.startTapIfStillRunning()
        }
        spectrum.notePumpWanted(true)
    }

    @discardableResult
    func stop() -> Bool {
        guard lane.disarm() else { return false }
        let lane = lane
        queue.async {
            lane.stopTap()
        }
        spectrum.notePumpWanted(false)
        return true
    }

    func setSpectrumEnable(_ enable: SpectrumEnable) {
        spectrum.setSpectrumEnable(enable)
    }

    func setSpectrumPanelShown(_ shown: Bool) {
        spectrum.notePanelShown(shown)
    }

    func reset() {
        let store = store
        let spectrum = spectrum
        queue.async {
            store.reset()
            spectrum.resetSpectrumState()
        }
    }

    func setSpectrumMode(_ mode: SpectrumMode) {
        spectrum.setSpectrumMode(mode)
    }

    func resetSpectrumStatistics() {
        spectrum.resetSpectrumStatistics()
    }

    var spectrumHealth: SpectrumHealthMonitor {
        spectrum.health
    }
}

enum HALMainSignpost {
    private static let signposter = OSSignposter(subsystem: "com.quantap.app", category: "hal-main")

    static func measure<T>(_ name: StaticString, _ body: () throws -> T) rethrows -> T {
        let state = signposter.beginInterval(name, id: signposter.makeSignpostID())
        defer { signposter.endInterval(name, state) }
        return try body()
    }
}

enum QuantapRTLogDrain {
    typealias HealthFn = QuantapRTLogDrainHealthFn
    typealias DSPFn = QuantapRTLogDrainDSPFn
    typealias ProbeFn = QuantapRTLogDrainProbeFn

    static func create() -> OpaquePointer {
        quantap_rt_log_drain_door_create()
    }

    static func destroy(_ door: OpaquePointer?) {
        quantap_rt_log_drain_door_destroy(door)
    }

    static func setHealth(_ door: OpaquePointer?, fn: @escaping HealthFn, context: UnsafeMutableRawPointer?) {
        quantap_rt_log_drain_door_set_health(door, fn, context)
    }

    static func setDSP(_ door: OpaquePointer?, fn: @escaping DSPFn, context: UnsafeMutableRawPointer?) {
        quantap_rt_log_drain_door_set_dsp(door, fn, context)
    }

    static func setProbe(_ door: OpaquePointer?, fn: @escaping ProbeFn, context: UnsafeMutableRawPointer?) {
        quantap_rt_log_drain_door_set_probe(door, fn, context)
    }

    static func drainOnce(_ door: OpaquePointer?) {
        quantap_rt_log_drain_door_once(door)
    }

    static func start(_ door: OpaquePointer?, queue: DispatchQueue) {
        quantap_rt_log_drain_door_start(door, queue)
    }

    static func stop(_ door: OpaquePointer?) {
        quantap_rt_log_drain_door_stop(door)
    }

    static var queueLabel: String {
        QuantapCString.decode(quantap_rt_log_drain_queue_label())
    }
}

enum AnalyserUtilityPump {
    typealias TickFn = @convention(c) (UnsafeMutableRawPointer?) -> Void

    static func create() -> OpaquePointer {
        quantap_analyser_utility_pump_create()
    }

    static func destroy(_ pump: OpaquePointer?) {
        quantap_analyser_utility_pump_destroy(pump)
    }

    static func setTapVUTick(_ pump: OpaquePointer?, fn: @escaping TickFn, context: UnsafeMutableRawPointer?) {
        quantap_analyser_utility_pump_set_tap_vu_tick(pump, fn, context)
    }

    static func setSpectrumTick(_ pump: OpaquePointer?, fn: @escaping TickFn, context: UnsafeMutableRawPointer?) {
        quantap_analyser_utility_pump_set_spectrum_tick(pump, fn, context)
    }

    static func stopTapVU(_ pump: OpaquePointer?) {
        quantap_analyser_utility_pump_stop_tap_vu(pump)
    }

    static func startSpectrum(_ pump: OpaquePointer?, queue: DispatchQueue) {
        quantap_analyser_utility_pump_start_spectrum(pump, queue)
    }

    static func stopSpectrum(_ pump: OpaquePointer?) {
        quantap_analyser_utility_pump_stop_spectrum(pump)
    }

    static var vuQueueLabel: String {
        QuantapCString.decode(quantap_analyser_utility_pump_vu_queue_label())
    }

    static var spectrumQueueLabel: String {
        QuantapCString.decode(quantap_analyser_utility_pump_spectrum_queue_label())
    }
}
