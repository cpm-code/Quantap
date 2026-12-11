import Foundation
import Synchronization

struct VUMeterLane: Sendable {
    var l: Float
    var r: Float
    var holdL: Float
    var holdR: Float

    static let silent = VUMeterLane(l: 0, r: 0, holdL: 0, holdR: 0)

    init(l: Float, r: Float, holdL: Float, holdR: Float) {
        self.l = l
        self.r = r
        self.holdL = holdL
        self.holdR = holdR
    }

    init(_ lane: QuantapVUMeterLane) {
        self.init(l: lane.l, r: lane.r, holdL: lane.holdL, holdR: lane.holdR)
    }

    var policy: QuantapVUMeterLane {
        QuantapVUMeterLane(l: l, r: r, holdL: holdL, holdR: holdR)
    }
}

struct DelayFrameSnap: Sendable, Equatable {
    var dspOn: Bool
    var tapFrames: Int
    var compareFrames: Int
    var multiplier: Int

    static let idle = DelayFrameSnap(dspOn: false, tapFrames: 0, compareFrames: 0, multiplier: 0)

    init(dspOn: Bool, tapFrames: Int, compareFrames: Int, multiplier: Int) {
        self.dspOn = dspOn
        self.tapFrames = tapFrames
        self.compareFrames = compareFrames
        self.multiplier = multiplier
    }

    init(_ snap: QuantapDelayFrameSnap) {
        self.init(
            dspOn: snap.dspOn != 0,
            tapFrames: Int(snap.tapFrames),
            compareFrames: Int(snap.compareFrames),
            multiplier: Int(snap.multiplier)
        )
    }

    var policy: QuantapDelayFrameSnap {
        QuantapDelayFrameSnap(
            dspOn: dspOn ? 1 : 0,
            tapFrames: Int32(tapFrames),
            compareFrames: Int32(compareFrames),
            multiplier: Int32(multiplier)
        )
    }
}

extension VUMeterFrame {
    init(_ frame: QuantapVUMeterFrame) {
        self.init(
            tap: VUMeterLane(frame.tap),
            dsp: VUMeterLane(frame.dsp),
            httpTx: VUMeterLane(frame.httpTx),
            httpRx: VUMeterLane(frame.httpRx),
            dac: VUMeterLane(frame.dac),
            fill: frame.fill,
            seconds: frame.seconds,
            holding: frame.holding != 0
        )
    }

    var policy: QuantapVUMeterFrame {
        QuantapVUMeterFrame(
            tap: tap.policy,
            dsp: dsp.policy,
            httpTx: httpTx.policy,
            httpRx: httpRx.policy,
            dac: dac.policy,
            fill: fill,
            seconds: seconds,
            holding: holding ? 1 : 0
        )
    }
}

final nonisolated class VUMeterStore: Sendable {
    private let cppBox: UncheckedSendableBox<OpaquePointer>
    var cpp: OpaquePointer {
        cppBox.value
    }

    private let dacDeadlineLock = Mutex(UncheckedSendableBox<OpaquePointer?>(nil))

    init() {
        cppBox = UncheckedSendableBox(quantap_vu_meter_store_create())
    }

    deinit {
        bindDACDeadline(nil)
        quantap_vu_meter_store_destroy(cpp)
    }

    var boundDACDeadline: OpaquePointer? {
        dacDeadlineLock.withLock { $0 }.value
    }

    func bindDACDeadline(_ deadline: OpaquePointer?) {
        Self.retainDeadline(deadline)
        let next = UncheckedSendableBox(deadline)
        let previous = dacDeadlineLock.withLock { current in
            let old = current
            current = next
            return old
        }
        Self.releaseDeadline(previous.value)
    }

    func syncSourceToSinkDeadline() {
        let next = UncheckedSendableBox<OpaquePointer?>(quantap_source_to_sink_copy_deadline())
        let previous = dacDeadlineLock.withLock { current -> UncheckedSendableBox<OpaquePointer?> in
            if current.value == next.value {
                return next
            }
            let old = current
            current = next
            return old
        }
        Self.releaseDeadline(previous.value)
    }

    func withRetainedDACDeadline<R>(_ body: (OpaquePointer?) -> R) -> R {
        let retained = dacDeadlineLock.withLock { current -> UncheckedSendableBox<OpaquePointer?> in
            Self.retainDeadline(current.value)
            return current
        }
        defer { Self.releaseDeadline(retained.value) }
        return body(retained.value)
    }

    private static func retainDeadline(_ deadline: OpaquePointer?) {
        quantap_dac_deadline_retain(deadline)
    }

    private static func releaseDeadline(_ deadline: OpaquePointer?) {
        quantap_dac_deadline_release(deadline)
    }

    func publish(_ frame: VUMeterFrame) {
        var policy = frame.policy
        quantap_vu_meter_store_publish(cpp, &policy)
    }

    func publishDelayFrames(_ snap: DelayFrameSnap) {
        var policy = snap.policy
        quantap_vu_meter_store_publish_delay(cpp, &policy)
    }

    func snapshot() -> VUMeterFrame {
        var out = Self.frameSilent()
        storeSnapshot(&out)
        return VUMeterFrame(out)
    }

    /// Display clock only: per-lane peak of every publish since the previous take.
    func takeDisplayFrame() -> VUMeterFrame {
        var out = Self.frameSilent()
        storeTakeDisplay(&out)
        return VUMeterFrame(out)
    }

    private func storeTakeDisplay(_ out: inout QuantapVUMeterFrame) {
        quantap_vu_meter_store_take_display(cpp, &out)
    }

    private static func frameSilent() -> QuantapVUMeterFrame {
        quantap_vu_meter_frame_silent()
    }

    private func storeSnapshot(_ out: inout QuantapVUMeterFrame) {
        quantap_vu_meter_store_snapshot(cpp, &out)
    }

    func delayFramesSnapshot() -> DelayFrameSnap {
        var out = quantap_vu_meter_delay_idle()
        storeSnapshotDelay(&out)
        return DelayFrameSnap(out)
    }

    private func storeSnapshotDelay(_ out: inout QuantapDelayFrameSnap) {
        quantap_vu_meter_store_snapshot_delay(cpp, &out)
    }

    func reset() {
        quantap_vu_meter_store_reset(cpp)
        clearDAC()
    }

    /// Intentional no-op; `dacDeadline` stays bound across store resets until unbind.
    func clearDAC() {}

    var dacIsLive: Bool {
        withRetainedDACDeadline { deadline in
            guard let deadline else { return false }
            return Self.deadlineHALLive(deadline)
        }
    }

    func peekDAC() -> (l: Float, r: Float) {
        withRetainedDACDeadline { deadline in
            guard let deadline else { return (0, 0) }
            return Self.deadlinePeekPeaks(deadline)
        }
    }

    func takeDAC() -> (l: Float, r: Float) {
        withRetainedDACDeadline { deadline in
            guard let deadline else { return (0, 0) }
            return Self.deadlineTakePeaks(deadline)
        }
    }

    func takeLiveDAC() -> (l: Float, r: Float)? {
        withRetainedDACDeadline { deadline in
            guard let deadline, Self.deadlineHALLive(deadline) else { return nil }
            return Self.deadlineTakePeaks(deadline)
        }
    }

    private static func deadlineHALLive(_ deadline: OpaquePointer) -> Bool {
        quantap_dac_deadline_hal_live(deadline) != 0
    }

    private static func deadlinePeekPeaks(_ deadline: OpaquePointer) -> (l: Float, r: Float) {
        var l: Float = 0
        var r: Float = 0
        quantap_dac_deadline_peek_peaks(deadline, &l, &r)
        return (l, r)
    }

    private static func deadlineTakePeaks(_ deadline: OpaquePointer) -> (l: Float, r: Float) {
        var l: Float = 0
        var r: Float = 0
        quantap_dac_deadline_take_peaks(deadline, &l, &r)
        return (l, r)
    }
}

struct MeterDisplayWindow: Equatable, Sendable {
    var floor: Double
    var ceiling: Double
    var marks: [Double]
}
