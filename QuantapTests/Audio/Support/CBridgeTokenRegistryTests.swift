import Foundation
import os
@testable import Quantap
import Testing

struct CBridgeTokenRegistryTests {
    private final class AlphaTarget {}
    private final class BetaTarget {}

    @Test func tokenAllocationTypeCheckedLookupAndWeakAutoExpiry() throws {
        var alpha: AlphaTarget? = AlphaTarget()
        let beta = BetaTarget()

        let alphaToken = try CBridgeTokenRegistry.register(#require(alpha))
        let betaToken = CBridgeTokenRegistry.allocate()
        CBridgeTokenRegistry.bind(betaToken, to: beta)

        #expect(alphaToken != 0)
        #expect(betaToken != 0)
        #expect(alphaToken != betaToken)
        #expect(!(CBridgeTokenRegistry.looksLikeRawPointer(alphaToken)))
        #expect(!(CBridgeTokenRegistry.looksLikeRawPointer(betaToken)))

        let alphaCtx = CBridgeTokenRegistry.rawContext(alphaToken)
        let betaCtx = CBridgeTokenRegistry.rawContext(betaToken)

        // Exact type match succeeds; mismatched type, zero, and nil return nil safely.
        #expect(CBridgeTokenRegistry.lookup(alphaCtx, as: AlphaTarget.self) === alpha)
        #expect(CBridgeTokenRegistry.lookup(alphaCtx, as: BetaTarget.self) == nil)
        #expect(CBridgeTokenRegistry.lookup(betaCtx, as: BetaTarget.self) === beta)
        #expect(CBridgeTokenRegistry.lookup(0, as: AlphaTarget.self) == nil)
        #expect(CBridgeTokenRegistry.lookup(nil, as: AlphaTarget.self) == nil)
        CBridgeTokenRegistry.bind(0, to: beta)
        CBridgeTokenRegistry.unregister(0)

        // Dropping the last strong reference weakens the slot automatically even before unregister.
        alpha = nil
        #expect(CBridgeTokenRegistry.lookup(alphaCtx, as: AlphaTarget.self) == nil)
        CBridgeTokenRegistry.unregister(alphaToken)

        // Explicit unregister clears a still-live object immediately.
        CBridgeTokenRegistry.unregister(betaToken)
        #expect(CBridgeTokenRegistry.lookup(betaCtx, as: BetaTarget.self) == nil)
    }

    @MainActor
    @Test func nonManualSessionExecutionControlDeallocatesWithoutRetainCycleLeak() async {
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
            #expect(run.begin(kind: Int32(quantapSessionExecutionPlanGridHuntApplyWake), plan: wakePlan))
            let status = await control.step(run)
            #expect(status == Int32(quantapSessionExecRunFinished))
        }

        #expect(weakControl == nil, "Non-manual SessionExecutionControl must not leak via setMainNotify")
        #expect(weakLoop == nil, "SessionExecutionControlLoop must deallocate and stop its worker thread")
    }

    @Test func bridgedSubsystemsExerciseTokenCallbacksAndDeallocateCleanly() async throws {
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
            #expect(gate.markReadyUnchecked(generation: 0))
            gate.disableIngest()
            gate.parkMatching()

            let watcher = HALDeviceWatcher()
            weakWatcher = watcher
            watcher.start()
            watcher.stop()

            let tiny = TinyHTTPServer(label: "com.quantap.test.cbridge.tiny")
            weakTiny = tiny
            quantap_http_tcp_server_set_bind_address(tiny.serverRaw, "127.0.0.1")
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

        #expect(gateEvents.withLock { $0 } == [true, false])
        #expect(weakGate == nil)
        #expect(weakWatcher == nil)
        #expect(weakTiny == nil)
        #expect(weakPCM == nil)
        #expect(weakRenderer == nil)
        #expect(weakAdvertiser == nil)
        #expect(weakBrowser == nil)
        #expect(weakPump == nil)
    }
}
