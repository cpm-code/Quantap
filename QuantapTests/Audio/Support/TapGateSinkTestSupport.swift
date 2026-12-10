import AudioToolbox
import Darwin
@testable import Quantap
import XCTest

final class TapGateSink: @unchecked Sendable {
    var gated: Set<UInt8> = []
    var borrowOn: UInt8?
    var handoff: OpaquePointer?
    var borrowedSlot: Int32 = -1
    var intactAfterRelease = false
    private let lock = NSLock()
    private var recorded: [UInt8] = []
    private var entered: semaphore_t = 0
    private var resume: semaphore_t = 0

    init() {
        semaphore_create(mach_task_self_, &entered, SYNC_POLICY_FIFO, 0)
        semaphore_create(mach_task_self_, &resume, SYNC_POLICY_FIFO, 0)
    }

    deinit {
        semaphore_destroy(mach_task_self_, entered)
        semaphore_destroy(mach_task_self_, resume)
    }

    var seen: [UInt8] {
        lock.lock()
        defer { lock.unlock() }
        return recorded
    }

    func record(_ byte: UInt8) {
        lock.lock()
        recorded.append(byte)
        lock.unlock()
    }

    func signalEntered() {
        semaphore_signal(entered)
    }

    func resumeOne() {
        semaphore_signal(resume)
    }

    func waitEntered() -> Bool {
        semaphore_timedwait(entered, mach_timespec_t(tv_sec: 2, tv_nsec: 0)) == KERN_SUCCESS
    }

    func waitResume() -> Bool {
        semaphore_timedwait(resume, mach_timespec_t(tv_sec: 2, tv_nsec: 0)) == KERN_SUCCESS
    }

    func waitSeen(_ count: Int) -> Bool {
        for _ in 0..<2_000 {
            if seen.count >= count { return true }
            usleep(1_000)
        }
        return seen.count >= count
    }
}

/// Process-wide hunt egress is sticky-closed until `open_egress` (needs proven
/// rate). Unit tests of fanout copy / DAC preroll / live TAP-gap fade must open
/// it for the duration; destroy sticky-closes again.
@discardableResult
func quantapTestOpenHuntEgress(_ hz: Double = StreamFormat.cdRate) -> OpaquePointer? {
    guard let hunt = quantap_grid_hunt_create() else { return nil }
    quantap_grid_hunt_set_proven_rate(hunt, hz)
    quantap_grid_hunt_open_egress(hunt)
    return hunt
}

extension AudioDeadlineTests {
    func testStreamFormatCapDepthAndCapRateForwardMatchesC() {
        XCTAssertEqual(StreamFormat.capDepth(24, to: [16, 32]), 16, "Swift forward matches C")
        XCTAssertEqual(
            StreamFormat.capRate(StreamFormat.cdRate, to: [7_999]),
            StreamFormat.cdRate,
            accuracy: 0.5,
            "Swift capRate forward matches C when list is empty after filter"
        )
    }

    // TAP egress hold (pause class + seek scrub): native-cpp-tests (TapPathEgressHoldPolicyTests).
    // Stream cap depth/rate belts: native-cpp-tests (AudioDeadlineStreamCapPolicyTests).
}

final class TapCopySink: @unchecked Sendable {
    var bytes = [UInt8]()
    var channels: UInt32 = 0
    private var sem: semaphore_t = 0

    init() {
        var created: semaphore_t = 0
        let kr = semaphore_create(mach_task_self_, &created, SYNC_POLICY_FIFO, 0)
        if kr == KERN_SUCCESS {
            sem = created
        }
    }

    deinit {
        if sem != 0 {
            semaphore_destroy(mach_task_self_, sem)
        }
    }

    func signal() {
        if sem != 0 {
            semaphore_signal(sem)
        }
    }

    func wait(seconds: UInt32) -> Bool {
        guard sem != 0 else { return false }
        let ts = mach_timespec_t(tv_sec: seconds, tv_nsec: 0)
        return semaphore_timedwait(sem, ts) == KERN_SUCCESS
    }
}

extension QuantapTapPathPlan {
    static func standard(
        binding: (ring: UnsafeMutableRawPointer?, bytesPerFrame: Int, ceiling: Int, sampleRate: Double)? = nil,
        rate: Double = 0,
        cadenceWord: UnsafeMutablePointer<UInt64>? = nil,
        ingressBinding: (ring: UnsafeMutableRawPointer?, bytesPerFrame: Int, ceiling: Int, sampleRate: Double)? = nil,
        ingestOn: Int32 = 1,
        musicClock: Int32 = 0,
        dspOn: Int32 = 0,
        isFloat: Int32 = 1,
        planar: Int32 = 0,
        containerBytes: Int32 = 4,
        channels: Int32 = 2,
        bits: Int32 = 32,
        alignedHigh: Int32 = 0,
        outBytesPerSample: Int32 = 3,
        outChannels: Int32 = 2,
        processHop: Int32 = 0,
        outRate: Double? = nil,
        mixRate: Double? = nil,
        dspRate: Double = 0,
        tapRate: Double? = nil,
        ioStartArmed: Int32 = 1,
        probeEager: Int32 = 0,
        sourceOutBits: Int32 = 0,
        muteMusicSpectrum: Int32 = 0
    ) -> QuantapTapPathPlan {
        var plan = QuantapTapPathPlan()
        if let binding {
            plan.egressRing = binding.ring
            plan.packedBytesPerFrame = Int32(binding.bytesPerFrame)
            plan.packedCeiling = Int32(binding.ceiling)
        }
        if let ingressBinding {
            plan.ingressRing = ingressBinding.ring
            plan.dspBytesPerFrame = Int32(ingressBinding.bytesPerFrame)
            plan.dspCeiling = Int32(ingressBinding.ceiling)
        }
        plan.ingestOn = ingestOn
        plan.musicClock = musicClock
        plan.dspOn = dspOn
        plan.isFloat = isFloat
        plan.planar = planar
        plan.containerBytes = containerBytes
        plan.channels = channels
        plan.bits = bits
        plan.alignedHigh = alignedHigh
        plan.outBytesPerSample = outBytesPerSample
        plan.outChannels = outChannels
        plan.processHop = processHop
        plan.outRate = outRate ?? (binding != nil ? rate : 0)
        plan.mixRate = mixRate ?? rate
        plan.dspRate = dspRate
        plan.tapRate = tapRate ?? rate
        plan.ioStartArmed = ioStartArmed
        plan.probeEager = probeEager
        plan.sourceOutBits = sourceOutBits
        plan.muteMusicSpectrum = muteMusicSpectrum
        plan.cadenceWord = cadenceWord
        return plan
    }
}

final class TapPathTestHarness {
    let frames: Int
    let rate: Double
    let ring: PCMRingBuffer
    let path: OpaquePointer
    let hunt: OpaquePointer
    let cadenceWord: UnsafeMutablePointer<UInt64>
    var cadenceSeq: UInt64 = 0
    private let periodNs: UInt64
    private var nextNs: UInt64 = 0

    init(frames: Int = 2_048, rate: Double = 192_000.0, bitDepth: Int = 24) throws {
        self.frames = frames
        self.rate = rate
        let format = StreamFormat(sampleRate: rate, bitDepth: bitDepth, channels: 2)
        ring = PCMRingBuffer(format: format)
        ring.setLiveSeconds(2)
        path = try XCTUnwrap(quantap_tap_path_create())
        hunt = try XCTUnwrap(quantap_grid_hunt_create())
        cadenceWord = UnsafeMutablePointer<UInt64>.allocate(capacity: 1)
        cadenceWord.initialize(to: 0)
        periodNs = UInt64((Double(frames) / rate) * 1_000_000_000.0)
        var plan = QuantapTapPathPlan.standard(
            binding: ring.tapPackBinding(),
            rate: rate,
            cadenceWord: cadenceWord
        )
        quantap_tap_path_set_plan(path, &plan)
    }

    deinit {
        quantap_tap_path_destroy(path)
        quantap_grid_hunt_destroy(hunt)
        cadenceWord.deinitialize(count: 1)
        cadenceWord.deallocate()
    }

    func push(_ fill: (Int) -> Float) {
        if nextNs != 0 {
            while clock_gettime_nsec_np(CLOCK_UPTIME_RAW) < nextNs {}
        }
        let stamped = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
        var samples = [Float](repeating: 0, count: frames * 2)
        for i in 0..<frames {
            let s = fill(i)
            samples[i * 2] = s
            samples[i * 2 + 1] = s
        }
        AudioTestHelpers.tapPathOnFloatBuffer(path, &samples)
        nextNs = stamped + periodNs
    }

    func pending() -> QuantapGridHuntDecision {
        quantap_grid_hunt_take_apply(hunt)
    }

    @discardableResult
    func waitUntilTheVoteIsOpen(_ label: String, good: Float) -> Int {
        var callbacks = 0
        while quantap_grid_hunt_cadence_ready(hunt) == 0 {
            push { _ in good }
            callbacks += 1
            let decision = pending()
            XCTAssertEqual(decision.apply, 0, "\(label) settle callback \(callbacks) must not apply")
            XCTAssertLessThan(callbacks, 40, "\(label) cadence did not settle")
        }
        return callbacks
    }
}
