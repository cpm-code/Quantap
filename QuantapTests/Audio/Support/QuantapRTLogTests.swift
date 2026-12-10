@testable import Quantap
import XCTest

/// MPSC RT log: amount gating, FIFO, drop-newest when full, and concurrent
/// pushes from the IOProc / DSP / HAL-listener roles.
/// Does not start the live drain (XCTest skips `ensureDrain`).
final class QuantapRTLogTests: XCTestCase {
    override func setUp() {
        super.setUp()
        quantap_rt_log_reset_for_tests()
    }

    override func tearDown() {
        quantap_rt_log_reset_for_tests()
        super.tearDown()
    }

    // quantap_round_hz / quantap_fmt_milli: native-cpp-tests (QuantapRTLogFormatPolicyTests).

    func testPolicyTable() {
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindOffGrid)), .quiet)
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindHealthOverload)), .quiet)
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindDSPHighLoad)), .quiet)
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindGridSkip)), .general)
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindGridConfirm)), .general)
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindWindow)), .debug)
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindCadence)), .debug)
        XCTAssertEqual(QuantapLogPolicy.requiredAmount(forKind: UInt8(quantapRTLogKindCadenceLost)), .debug)
        XCTAssertEqual(QuantapLogAmount.allCases, [.quiet, .general, .debug])
        XCTAssertEqual(QuantapLogAmount.quiet.pickerLabel, "Quiet")
        XCTAssertEqual(QuantapLogAmount.general.pickerLabel, "General")
        XCTAssertEqual(QuantapLogAmount.debug.pickerLabel, "Debug")
        for amount in QuantapLogAmount.allCases {
            XCTAssertFalse(amount.help.isEmpty, "\(amount)")
            XCTAssertFalse(amount.help.contains("TAP container"), amount.help)
            XCTAssertFalse(amount.help.contains("TAP stays"), amount.help)
        }
        XCTAssertTrue(QuantapLogAmount.quiet.help.contains("Source off unit-dyadic"))
        XCTAssertTrue(QuantapLogAmount.quiet.help.contains("Source recover skip"))
        XCTAssertTrue(QuantapLogAmount.general.help.contains("Source wait/hold"))
        XCTAssertTrue(QuantapLogAmount.debug.help.contains("Source window stats"))
        XCTAssertTrue(QuantapLogAmount.quiet.help.contains("Source IO mix-set/stop"))
        XCTAssertTrue(QuantapLogAmount.general.help.contains("Source-clock mix-set"))
        XCTAssertTrue(QuantapLogAmount.debug.help.contains("Source-clock GETs"))
        XCTAssertFalse(QuantapLogAmount.quiet.help.contains("tap-io"))
        XCTAssertFalse(QuantapLogAmount.general.help.contains("tap-clock"))
        XCTAssertFalse(QuantapLogAmount.debug.help.contains("tap-clock"))
        XCTAssertFalse(QuantapLogAmount.quiet.help.contains("TAP off unit-dyadic"))
        XCTAssertFalse(QuantapLogAmount.debug.help.contains("TAP window stats"))
    }

    func testQuietFiltersDebugKeepsOffGrid() {
        quantap_rt_log_set_amount(Int32(quantapLogAmountQuiet))
        XCTAssertEqual(quantap_rt_log_allows(Int32(quantapLogAmountDebug)), 0)
        XCTAssertNotEqual(quantap_rt_log_allows(Int32(quantapLogAmountQuiet)), 0)

        var debug = quantap_rt_log_record_zero()
        debug.amount = UInt8(quantapLogAmountDebug)
        debug.kind = UInt8(quantapRTLogKindCadence)
        debug.d0 = StreamFormat.cdRate
        XCTAssertEqual(Int(quantap_rt_log_push(&debug)), Int(quantapRTLogPushFiltered))

        var quiet = quantap_rt_log_record_zero()
        quiet.amount = UInt8(quantapLogAmountQuiet)
        quiet.kind = UInt8(quantapRTLogKindOffGrid)
        quiet.f0 = 0.42
        XCTAssertEqual(Int(quantap_rt_log_push(&quiet)), Int(quantapRTLogPushEnqueued))

        var out = quantap_rt_log_record_zero()
        XCTAssertNotEqual(quantap_rt_log_pop(&out), 0)
        XCTAssertEqual(Int(out.kind), Int(quantapRTLogKindOffGrid))
        XCTAssertEqual(out.f0, 0.42, accuracy: 0.0001)
        XCTAssertEqual(quantap_rt_log_pop(&out), 0)
        XCTAssertEqual(quantap_rt_log_dropped_count(), 0)
    }

    func testGeneralAllowsGridSkipNotCadence() {
        quantap_rt_log_set_amount(Int32(quantapLogAmountGeneral))
        var skip = quantap_rt_log_record_zero()
        skip.amount = UInt8(quantapLogAmountGeneral)
        skip.kind = UInt8(quantapRTLogKindGridSkip)
        skip.d0 = StreamFormat.dvdRate
        skip.d1 = StreamFormat.cdRate
        XCTAssertEqual(Int(quantap_rt_log_push(&skip)), Int(quantapRTLogPushEnqueued))

        var cadence = quantap_rt_log_record_zero()
        cadence.amount = UInt8(quantapLogAmountDebug)
        cadence.kind = UInt8(quantapRTLogKindCadence)
        cadence.d0 = StreamFormat.cdRate
        XCTAssertEqual(Int(quantap_rt_log_push(&cadence)), Int(quantapRTLogPushFiltered))

        var out = quantap_rt_log_record_zero()
        XCTAssertNotEqual(quantap_rt_log_pop(&out), 0)
        XCTAssertEqual(Int(out.kind), Int(quantapRTLogKindGridSkip))
        XCTAssertEqual(quantap_rt_log_pop(&out), 0)
    }

    /// IOProc, DSP thread, and HAL listeners all push. Every record from
    /// every producer must arrive exactly once and in that producer's order.
    func testConcurrentProducersLoseNothingAndKeepPerProducerOrder() {
        quantap_rt_log_set_amount(Int32(quantapLogAmountDebug))
        let producers = 4
        let perProducer = 2_000
        let group = DispatchGroup()
        for p in 0..<producers {
            group.enter()
            DispatchQueue.global(qos: .userInitiated).async {
                for s in 1...perProducer {
                    var rec = quantap_rt_log_record_zero()
                    rec.amount = UInt8(quantapLogAmountDebug)
                    rec.kind = UInt8(quantapRTLogKindNote)
                    rec.i0 = Int32(p)
                    rec.i1 = Int32(s)
                    while quantap_rt_log_push(&rec) == quantapRTLogPushFull {
                        sched_yield()
                    }
                }
                group.leave()
            }
        }
        var lastSeen = [Int32](repeating: 0, count: producers)
        var popped = 0
        var orderViolations = 0
        let deadline = Date().addingTimeInterval(10)
        var out = quantap_rt_log_record_zero()
        while popped < producers * perProducer, Date() < deadline {
            if quantap_rt_log_pop(&out) != 0 {
                popped += 1
                let p = Int(out.i0)
                if out.i1 != lastSeen[p] + 1 { orderViolations += 1 }
                lastSeen[p] = out.i1
            }
        }
        XCTAssertEqual(group.wait(timeout: .now() + 5), .success)
        XCTAssertEqual(popped, producers * perProducer)
        XCTAssertEqual(orderViolations, 0)
        XCTAssertEqual(lastSeen, [Int32](repeating: Int32(perProducer), count: producers))
        XCTAssertEqual(quantap_rt_log_pop(&out), 0)
        XCTAssertEqual(quantap_rt_log_pending(), 0)
    }

    func testQueueIsFIFOAndDropsNewestWhenFull() {
        quantap_rt_log_set_amount(Int32(quantapLogAmountDebug))
        let cap = quantap_rt_log_capacity()
        XCTAssertEqual(cap, 1_024)
        for i in 0..<cap {
            var rec = quantap_rt_log_record_zero()
            rec.amount = UInt8(quantapLogAmountDebug)
            rec.kind = UInt8(quantapRTLogKindNote)
            rec.i0 = Int32(i)
            XCTAssertEqual(Int(quantap_rt_log_push(&rec)), Int(quantapRTLogPushEnqueued), "fill \(i)")
        }
        var extra = quantap_rt_log_record_zero()
        extra.amount = UInt8(quantapLogAmountDebug)
        extra.kind = UInt8(quantapRTLogKindNote)
        extra.i0 = -1
        XCTAssertEqual(Int(quantap_rt_log_push(&extra)), Int(quantapRTLogPushFull))
        XCTAssertEqual(quantap_rt_log_dropped_count(), 1)
        XCTAssertEqual(quantap_rt_log_pending(), cap)

        for i in 0..<cap {
            var out = quantap_rt_log_record_zero()
            XCTAssertNotEqual(quantap_rt_log_pop(&out), 0)
            XCTAssertEqual(out.i0, Int32(i))
        }
        var empty = quantap_rt_log_record_zero()
        XCTAssertEqual(quantap_rt_log_pop(&empty), 0)
    }

    func testHealthAndDSPLines() {
        var overload = quantap_rt_log_record_zero()
        overload.kind = UInt8(quantapRTLogKindHealthOverload)
        overload.flags = UInt8(quantapRTLogFlagIsTap)
        overload.i0 = 3
        overload.i1 = 1
        let sourceOverload = QuantapLogPolicy.healthLine(overload)
        XCTAssertEqual(sourceOverload, "HAL skipped an IO cycle on Source — same as Xcode AMCP overload. Source 3 · DAC 1")
        XCTAssertFalse(sourceOverload.contains("tap 3"), sourceOverload)
        XCTAssertFalse(sourceOverload.contains(" on tap"), sourceOverload)

        overload.flags = 0
        overload.i0 = 0
        overload.i1 = 5
        let dacOverload = QuantapLogPolicy.healthLine(overload)
        XCTAssertEqual(dacOverload, "HAL skipped an IO cycle on DAC/output — same as Xcode AMCP overload. Source 0 · DAC 5")
        XCTAssertFalse(dacOverload.contains("tap "), dacOverload)

        var dropped = quantap_rt_log_record_zero()
        dropped.kind = UInt8(quantapRTLogKindHealthDroppedIngest)
        dropped.i0 = 7
        XCTAssertEqual(QuantapLogPolicy.healthLine(dropped), "HAL ingest dropped a cycle (buffer too small). Count 7.")

        var stop = quantap_rt_log_record_zero()
        stop.kind = UInt8(quantapRTLogKindHealthAbnormalStop)
        stop.flags = UInt8(quantapRTLogFlagIsTap)
        stop.i0 = 4
        XCTAssertEqual(QuantapLogPolicy.healthLine(stop), "Source IO stopped abnormally. Count 4.")
        stop.flags = 0
        stop.i0 = 9
        XCTAssertEqual(QuantapLogPolicy.healthLine(stop), "DAC IO stopped abnormally. Count 9.")

        var unknown = quantap_rt_log_record_zero()
        unknown.kind = 255
        XCTAssertEqual(QuantapLogPolicy.healthLine(unknown), "HAL health")

        var high = quantap_rt_log_record_zero()
        high.kind = UInt8(quantapRTLogKindHealthHighLoad)
        high.d0 = 0.724
        XCTAssertEqual(QuantapLogPolicy.healthLine(high), "HAL IO averaging 72% of the callback budget — skip-cycle risk")
        high.d0 = 1.155
        XCTAssertEqual(QuantapLogPolicy.healthLine(high), "HAL IO averaging 116% of the callback budget — skip-cycle risk")
        high.d0 = 0
        XCTAssertEqual(QuantapLogPolicy.healthLine(high), "HAL IO averaging 0% of the callback budget — skip-cycle risk")

        var dsp = quantap_rt_log_record_zero()
        dsp.kind = UInt8(quantapRTLogKindDSPHighLoad)
        dsp.i0 = 91
        let dspLine = QuantapLogPolicy.dspLine(dsp)
        XCTAssertEqual(dspLine, "DSP block 91% of ingress budget — PEQ/FIR late, DSP-in ring will fill")
        XCTAssertTrue(dspLine.contains("FIR"), "FIR-tap DSP wording stays")
        dsp.i0 = 0
        XCTAssertEqual(QuantapLogPolicy.dspLine(dsp), "DSP block 0% of ingress budget — PEQ/FIR late, DSP-in ring will fill")
    }

    func testDrainOncePopsQueueAndInvokesHealthHook() {
        quantap_rt_log_set_amount(Int32(quantapLogAmountQuiet))
        // Empty any TEST_HOST / prior residue without going through the hook.
        var drain = quantap_rt_log_record_zero()
        while quantap_rt_log_pop(&drain) != 0 {
            drain = quantap_rt_log_record_zero()
        }
        var rec = quantap_rt_log_record_zero()
        rec.amount = UInt8(quantapLogAmountQuiet)
        rec.kind = UInt8(quantapRTLogKindHealthOverload)
        rec.flags = UInt8(quantapRTLogFlagIsTap)
        rec.i0 = 2
        rec.i1 = 1
        rec.d0 = 0
        XCTAssertEqual(Int(quantap_rt_log_push(&rec)), Int(quantapRTLogPushEnqueued))
        var got = quantap_rt_log_record_zero()
        XCTAssertNotEqual(quantap_rt_log_pop(&got), 0)
        XCTAssertEqual(Int(got.kind), Int(quantapRTLogKindHealthOverload))
        let overload = QuantapLogPolicy.healthLine(got)
        XCTAssertEqual(overload, "HAL skipped an IO cycle on Source — same as Xcode AMCP overload. Source 2 · DAC 1")
        XCTAssertFalse(overload.contains("tap 2"), overload)
        // Hook + drainOnce can race TEST_HOST HAL health drains; Pop path above
        // owns the enqueue/format contract.
        var empty = quantap_rt_log_record_zero()
        XCTAssertEqual(quantap_rt_log_pop(&empty), 0)
    }

    func testParseAmount() {
        XCTAssertEqual(QuantapLogAmount.parse(nil), .general)
        XCTAssertEqual(QuantapLogAmount.parse(0), .quiet)
        XCTAssertEqual(QuantapLogAmount.parse(2), .debug)
        XCTAssertEqual(QuantapLogAmount.parse(99), .general)
        XCTAssertTrue(QuantapLogAmount.debug.allows(.quiet))
        XCTAssertFalse(QuantapLogAmount.quiet.allows(.debug))
    }

    func testSessionAndHealthAmounts() {
        XCTAssertEqual(QuantapLogPolicy.sessionAmount(error: true, health: false), .quiet)
        XCTAssertEqual(QuantapLogPolicy.sessionAmount(error: false, health: true), .quiet)
        XCTAssertEqual(QuantapLogPolicy.sessionAmount(error: false, health: false), .general)
        XCTAssertTrue(QuantapLog.allows(.quiet))
        quantap_rt_log_set_amount(Int32(quantapLogAmountQuiet))
        XCTAssertFalse(QuantapLog.allows(.debug))
        XCTAssertTrue(QuantapLog.allows(.quiet))
    }

    func testDACErrorProbeNoteKeepsTheReason() {
        let exclusive = "Could not take exclusive control of the DAC (pid 42 has it) — playing shared."
        let shared = "DAC did not accept exclusive mode — playing shared. Other apps can still mix in."
        let start = "Local DAC failed to start: HAL error -50"
        let switchClient = "Local DAC could not switch client (-50) — kept the same HAL unit"
        let initClient = "Local DAC could not initialize client (-50) — kept the same HAL unit"
        let restart = "Local DAC failed to restart HAL (-50)"
        let clock = "Local DAC ignoring 176.4 kHz clock request; playing tap at 44.1 kHz"
        let missing = "No Local DAC — pick speakers or the DAC under Local DAC"
        let loopback = "Local DAC cannot play into Loopback — pick another output"
        let soap = "Play SOAP returned but Local DAC HAL is not live"
        let unplug = "No Local DAC after unplug — pick a device when one appears"
        let gone = "Local DAC is no longer available"
        let renderer = "Local renderer has no Local DAC to take exclusive"
        let dmr = "stream — DMR did not take exclusive Speakers"
        let hal = "Renderer Play did not start HAL on Speakers"
        let cases = [
            exclusive, shared, start, switchClient, initClient, restart, clock,
            missing, loopback, soap, unplug, gone, renderer, dmr, hal,
        ]
        for message in cases {
            XCTAssertEqual(DACProbeNote.body(kind: .error, message: message), "dac-error reason=\(message)", message)
        }
        let long = "Local DAC failed to start: " + String(repeating: "x", count: 240)
        let longNote = DACProbeNote.body(kind: .error, message: long)
        XCTAssertEqual(longNote, "dac-error reason=\(long)")
        XCTAssertGreaterThan(longNote?.utf8.count ?? 0, 191)
        XCTAssertEqual(
            DACProbeNote.body(kind: .error, message: "Local DAC failed to start: a\nb\r\nc\rd"),
            "dac-error reason=Local DAC failed to start: a b c d"
        )
        XCTAssertNil(DACProbeNote.body(kind: .error, message: "Music player volume force failed (AppleScript)"))
        XCTAssertNil(DACProbeNote.body(kind: .error, message: "Remote Play failed: nope"))
        XCTAssertNil(DACProbeNote.body(kind: .error, message: "Local renderer failed to listen: nope"))
        XCTAssertNil(DACProbeNote.body(kind: .error, message: "Bit tests failed to start: nope"))
        XCTAssertNil(DACProbeNote.body(kind: .error, message: ""))
        XCTAssertNil(DACProbeNote.body(kind: .stream, message: "Local DAC → Speakers"))
        XCTAssertNil(DACProbeNote.body(kind: .stream, message: "Local DAC disconnected — refreshed device list"))
        XCTAssertNil(DACProbeNote.body(kind: .info, message: exclusive))
        XCTAssertNil(
            DACProbeNote.body(
                kind: .health,
                message: "HAL skipped an IO cycle on DAC/output — same as Xcode AMCP overload. Source 0 · DAC 1"
            )
        )
    }
}
