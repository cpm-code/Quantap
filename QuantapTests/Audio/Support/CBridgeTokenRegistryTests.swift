import Foundation
import os
@testable import Quantap
import XCTest

final class CBridgeTokenRegistryTests: XCTestCase {
    private final class AlphaTarget {}
    private final class BetaTarget {}

    func testTokenAllocationTypeCheckedLookupAndWeakAutoExpiry() throws {
        var alpha: AlphaTarget? = AlphaTarget()
        let beta = BetaTarget()

        let alphaToken = try CBridgeTokenRegistry.register(XCTUnwrap(alpha))
        let betaToken = CBridgeTokenRegistry.allocate()
        CBridgeTokenRegistry.bind(betaToken, to: beta)

        XCTAssertNotEqual(alphaToken, 0)
        XCTAssertNotEqual(betaToken, 0)
        XCTAssertNotEqual(alphaToken, betaToken)
        XCTAssertFalse(CBridgeTokenRegistry.looksLikeRawPointer(alphaToken))
        XCTAssertFalse(CBridgeTokenRegistry.looksLikeRawPointer(betaToken))

        let alphaCtx = CBridgeTokenRegistry.rawContext(alphaToken)
        let betaCtx = CBridgeTokenRegistry.rawContext(betaToken)

        // Exact type match succeeds; mismatched type, zero, and nil return nil safely.
        XCTAssertTrue(CBridgeTokenRegistry.lookup(alphaCtx, as: AlphaTarget.self) === alpha)
        XCTAssertNil(CBridgeTokenRegistry.lookup(alphaCtx, as: BetaTarget.self))
        XCTAssertTrue(CBridgeTokenRegistry.lookup(betaCtx, as: BetaTarget.self) === beta)
        XCTAssertNil(CBridgeTokenRegistry.lookup(0, as: AlphaTarget.self))
        XCTAssertNil(CBridgeTokenRegistry.lookup(nil, as: AlphaTarget.self))
        CBridgeTokenRegistry.bind(0, to: beta)
        CBridgeTokenRegistry.unregister(0)

        // Dropping the last strong reference weakens the slot automatically even before unregister.
        alpha = nil
        XCTAssertNil(CBridgeTokenRegistry.lookup(alphaCtx, as: AlphaTarget.self))
        CBridgeTokenRegistry.unregister(alphaToken)

        // Explicit unregister clears a still-live object immediately.
        CBridgeTokenRegistry.unregister(betaToken)
        XCTAssertNil(CBridgeTokenRegistry.lookup(betaCtx, as: BetaTarget.self))
    }

    @MainActor
    func testNonManualSessionExecutionControlDeallocatesWithoutRetainCycleLeak() async {
        weak var weakControl: SessionExecutionControl?
        weak var weakLoop: SessionExecutionControlLoop?

        do {
            let control = SessionExecutionControl(manual: false, virtualClock: true)
            weakControl = control
            weakLoop = control.loop

            let run = SessionExecutionRun()
            var wakePlan = QuantapGridHuntApplyWakePlan()
            wakePlan.count = 1
            wakePlan.ops.0 = Int32(quantapGridHuntApplyWakeOpTickProveRelease)
            XCTAssertTrue(run.begin(kind: Int32(quantapSessionExecutionPlanGridHuntApplyWake), plan: wakePlan))
            let status = await control.step(run)
            XCTAssertEqual(status, Int32(quantapSessionExecRunFinished))
        }

        XCTAssertNil(weakControl, "Non-manual SessionExecutionControl must not leak via setMainNotify")
        XCTAssertNil(weakLoop, "SessionExecutionControlLoop must deallocate and stop its worker thread")
    }

    func testBridgedSubsystemsExerciseTokenCallbacksAndDeallocateCleanly() async throws {
        weak var weakGate: ReclockGate?
        weak var weakWatcher: HALDeviceWatcher?
        weak var weakTiny: TinyHTTPServer?
        weak var weakPCM: PCMHTTPServer?
        weak var weakRenderer: LocalMediaRenderer?
        weak var weakAdvertiser: SSDPAdvertiser?
        weak var weakBrowser: SSDPBrowser?
        weak var weakPump: VUMeterPump?

        let gateEvents = OSAllocatedUnfairLock(initialState: [Bool]())

        do {
            let gate = ReclockGate()
            weakGate = gate
            gate.onIngestChanged = { enabled in gateEvents.withLock { $0.append(enabled) } }
            gate.setStreaming(true)
            XCTAssertTrue(gate.markReadyUnchecked(generation: 0))
            gate.disableIngest()
            gate.parkMatching()

            let watcher = HALDeviceWatcher()
            weakWatcher = watcher
            watcher.start()
            watcher.stop()

            let tiny = TinyHTTPServer(label: "com.quantap.test.cbridge.tiny")
            weakTiny = tiny
            try tiny.start()
            tiny.stop()

            let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
            let ring = PCMRingBuffer(capacitySeconds: 0.25, format: fmt)
            let pcm = PCMHTTPServer(buffer: ring, format: fmt)
            weakPCM = pcm
            try pcm.start(format: fmt, sourceCaps: .unknown)
            pcm.stop()

            let renderer = LocalMediaRenderer()
            weakRenderer = renderer
            try renderer.start()
            await renderer.stop(reason: .serverShutdown)

            let advertiser = SSDPAdvertiser()
            weakAdvertiser = advertiser
            advertiser.stop()

            let browser = SSDPBrowser()
            weakBrowser = browser
            browser.stop()

            let pump = VUMeterPump(captureRing: ring, playRing: ring, store: VUMeterStore())
            weakPump = pump
            pump.start()
            pump.stop()
        }

        XCTAssertEqual(gateEvents.withLock { $0 }, [true, false])
        XCTAssertNil(weakGate)
        XCTAssertNil(weakWatcher)
        XCTAssertNil(weakTiny)
        XCTAssertNil(weakPCM)
        XCTAssertNil(weakRenderer)
        XCTAssertNil(weakAdvertiser)
        XCTAssertNil(weakBrowser)
        XCTAssertNil(weakPump)
    }
}
