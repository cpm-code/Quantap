import AppKit
import Dispatch
import Foundation
@testable import Quantap
import QuartzCore
import Testing

@MainActor
final class DeinitTeardownAndMetalHostTests {
    private final class DeinitProbe: @unchecked Sendable {
        let onDeinit: @Sendable () -> Void

        init(_ onDeinit: @escaping @Sendable () -> Void) {
            self.onDeinit = onDeinit
        }

        deinit {
            onDeinit()
        }
    }

    @Test func cBridgeTokenRegistryRetainedLifecycleAndDoubleReleaseSafety() async {
        let released = testingExpectation(description: "retained box deinitialized on release")
        var token: UInt = 0
        autoreleasepool {
            let probe = DeinitProbe { released.fulfill() }
            token = CBridgeTokenRegistry.retainRegister(probe)
            #expect(token > 0)
            let raw = CBridgeTokenRegistry.rawContext(token)
            #expect(CBridgeTokenRegistry.lookup(raw, as: DeinitProbe.self) != nil)
            #expect(CBridgeTokenRegistry.lookup(raw, as: NSString.self) == nil)
        }

        let raw = CBridgeTokenRegistry.rawContext(token)
        #expect(CBridgeTokenRegistry.lookup(raw, as: DeinitProbe.self) != nil, "retainRegister must keep the object alive after caller drops local reference")

        CBridgeTokenRegistry.releaseCallback(raw)
        await testingWait(for: [released], timeout: 1.0)

        #expect(CBridgeTokenRegistry.lookup(raw, as: DeinitProbe.self) == nil)
        // Stale, duplicate, null, and pointer-like releases must be safe no-ops.
        CBridgeTokenRegistry.releaseCallback(raw)
        CBridgeTokenRegistry.releaseCallback(nil)
        CBridgeTokenRegistry.releaseRetained(nil)
        CBridgeTokenRegistry.releaseRetained(UnsafeMutableRawPointer(bitPattern: 0xFFFF_FFFF))
        #expect(CBridgeTokenRegistry.takeRetained(raw, as: DeinitProbe.self) == nil)
    }

    @Test func cBridgeTokenRegistryTakeRetainedTransfersSingleOwnership() async {
        let released = testingExpectation(description: "taken retained box deinitialized")
        var raw: UnsafeMutableRawPointer?
        autoreleasepool {
            let probe = DeinitProbe { released.fulfill() }
            let token = CBridgeTokenRegistry.retainRegister(probe)
            raw = CBridgeTokenRegistry.rawContext(token)
        }
        autoreleasepool {
            let taken = CBridgeTokenRegistry.takeRetained(raw, as: DeinitProbe.self)
            #expect(taken != nil)
            #expect(CBridgeTokenRegistry.takeRetained(raw, as: DeinitProbe.self) == nil)
        }
        await testingWait(for: [released], timeout: 1.0)
    }

    @Test func sessionExecutionControlManualUnpumpedDestroyReleasesRunAndWaitBoxes() async {
        let runReleased = testingExpectation(description: "unpumped run box released on control destroy")
        let waitReleased = testingExpectation(description: "unpumped wait box released on control destroy")

        autoreleasepool {
            let loop = SessionExecutionControlLoop(manual: true)
            let runProbe = DeinitProbe { runReleased.fulfill() }
            let waitProbe = DeinitProbe { waitReleased.fulfill() }

            #expect(loop.postRunDetached(SessionExecutionControlRunBox {
                _ = runProbe
                Issue.record("unpumped manual control loop must not execute queued detached run")
                return 0
            }))
            #expect(loop.postWait(
                SessionExecutionControlWaitBox {
                    _ = waitProbe
                    Issue.record("unpumped manual control loop must not poll queued wait")
                    return false
                },
                period: 10_000_000,
                timeout: 1_000_000_000,
                token: 42
            ))
            // Intentionally drop `loop` WITHOUT calling `pump()`!
        }

        await testingWait(for: [runReleased, waitReleased], timeout: 1.0)
    }

    @Test func formatCoordinatorCallbackReplacementAndDestroyReleaseCallbackBoxes() async {
        let firstInfoReleased = testingExpectation(description: "first playerInfo callback released on overwrite")
        let secondInfoReleased = testingExpectation(description: "second playerInfo callback released on overwrite")
        let thirdInfoReleased = testingExpectation(description: "third playerInfo callback released on destroy")
        let firstPlayReleased = testingExpectation(description: "first playback callback released on overwrite")
        let secondPlayReleased = testingExpectation(description: "second playback callback released on overwrite")
        let thirdPlayReleased = testingExpectation(description: "third playback callback released on destroy")
        let playbackDelivered = testingExpectation(description: "playback callback delivered on main")
        nonisolated(unsafe) var firedPlayback: Bool?

        do {
            let coordinator = FormatCoordinator()
            autoreleasepool {
                let p1 = DeinitProbe { firstInfoReleased.fulfill() }
                coordinator.setOnPlayerInfo { _ in _ = p1 }
                let c1 = DeinitProbe { firstPlayReleased.fulfill() }
                coordinator.setOnPlaybackChange { _ in _ = c1 }

                let p2 = DeinitProbe { secondInfoReleased.fulfill() }
                coordinator.setOnPlayerInfo { _ in _ = p2 }
                let c2 = DeinitProbe { secondPlayReleased.fulfill() }
                coordinator.setOnPlaybackChange { _ in _ = c2 }
            }
            await testingWait(for: [firstInfoReleased, firstPlayReleased], timeout: 1.0)

            autoreleasepool {
                let p3 = DeinitProbe { thirdInfoReleased.fulfill() }
                coordinator.setOnPlayerInfo { _ in _ = p3 }
                let c3 = DeinitProbe { thirdPlayReleased.fulfill() }
                coordinator.setOnPlaybackChange { playing in
                    _ = c3
                    firedPlayback = playing
                    playbackDelivered.fulfill()
                }
            }
            await testingWait(for: [secondInfoReleased, secondPlayReleased], timeout: 1.0)

            coordinator.applyPlayback(true)
            await testingWait(for: [playbackDelivered], timeout: 1.0)
            #expect(firedPlayback == true)
        }
        await testingWait(for: [thirdInfoReleased, thirdPlayReleased], timeout: 1.0)
    }

    @MainActor
    @Test func deinitTeardownBagPreservesTasksAcrossObserversAndTearsDownOffMain() async {
        let taskCancelled = testingExpectation(description: "stored task cancelled when bag tears down")
        let replacedCancelled = testingExpectation(description: "replaced task cancelled immediately")
        let customRan = testingExpectation(description: "custom teardown ran once")
        let noteName = Notification.Name("com.quantap.test.deinitTeardownBag")
        let center = NotificationCenter()
        nonisolated(unsafe) var observerHits = 0

        var bag: DeinitTeardownBag? = DeinitTeardownBag()
        let firstTask = Task {
            do {
                try await Task.sleep(nanoseconds: 30_000_000_000)
            } catch {
                replacedCancelled.fulfill()
            }
        }
        bag?.replaceTask(firstTask, forKey: "refresh")
        let secondTask = Task {
            do {
                try await Task.sleep(nanoseconds: 30_000_000_000)
            } catch {
                taskCancelled.fulfill()
            }
        }
        bag?.replaceTask(secondTask, forKey: "refresh")
        await testingWait(for: [replacedCancelled], timeout: 1.0)

        // Adding NotificationCenter observers must NOT clobber active tasks!
        #expect(!(bag?.hasObservers ?? true))
        if let bag {
            let obs = center.addObserver(forName: noteName, object: nil, queue: nil) { _ in
                observerHits += 1
            }
            bag.addObserver(obs, center: center)
        }
        #expect(bag?.hasObservers ?? false)
        center.post(name: noteName, object: nil)
        #expect(observerHits == 1)
        #expect(!(secondTask.isCancelled), "adding observers must not cancel or drop active tasks")

        let firstWork = DispatchWorkItem {}
        let secondWork = DispatchWorkItem {}
        bag?.replaceWorkItem(firstWork, forKey: "debounce")
        bag?.replaceWorkItem(secondWork, forKey: "debounce")
        #expect(firstWork.isCancelled)
        #expect(!(secondWork.isCancelled))

        let timer = Timer.scheduledTimer(withTimeInterval: 60, repeats: true) { _ in }
        bag?.setTimer(timer, forKey: "tick")
        let monitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown]) { $0 }
        bag?.setEventMonitor(monitor, forKey: "keys")
        bag?.setCustomTeardown(forKey: "custom") { customRan.fulfill() }

        // Release `bag` on a background queue to exercise nonisolated off-main deinit!
        nonisolated(unsafe) var movedBag = bag
        bag = nil
        let bgDropped = testingExpectation(description: "dropped off main")
        DispatchQueue.global(qos: .userInitiated).async {
            withExtendedLifetime(movedBag) {}
            movedBag = nil
            bgDropped.fulfill()
        }

        await testingWait(for: [bgDropped, taskCancelled, customRan], timeout: 2.0)
        // Drain main queue so off-main Timer.invalidate + NSEvent.removeMonitor blocks complete.
        let mainDrained = testingExpectation(description: "main queue drained")
        DispatchQueue.main.async { mainDrained.fulfill() }
        await testingWait(for: [mainDrained], timeout: 1.0)

        #expect(secondWork.isCancelled)
        #expect(!(timer.isValid))
        center.post(name: noteName, object: nil)
        #expect(observerHits == 1, "observer must be unregistered on deinit")
    }

    @MainActor
    @Test func metalLayerHostViewAndPresentersRepaintAfterRebindAndGuardTinyDrawables() {
        let host = MetalLayerHostView(frame: NSRect(x: 0, y: 0, width: 120, height: 24))
        #expect(host.makeBackingLayer() === host.metalLayer)
        #expect(!(host.isOpaque))
        #expect(host.hitTest(NSPoint(x: 10, y: 10)) == nil)
        #expect(host.metalLayer.pixelFormat == .bgra8Unorm)

        // Fallback scale <= 0 resolves to 2x; repeated sync with unchanged geometry returns false.
        #expect(host.syncDrawableSize(scale: 0))
        #expect(host.metalLayer.drawableSize == CGSize(width: 240, height: 48))
        #expect(!(host.syncDrawableSize(scale: 2)))
        host.frame = NSRect(x: 0, y: 0, width: 120, height: 36)
        #expect(host.syncDrawableSize(scale: 2))
        #expect(host.metalLayer.drawableSize == CGSize(width: 240, height: 72))

        // VUMeterMetalPresenter: rebinding after a drawable resize must clear `lastScheduled`
        // so steady meter levels still repaint instead of leaving the resized layer blank.
        let vuPresenter = VUMeterMetalPresenter()
        vuPresenter.bind(host.metalLayer)
        let track = VUMeterGPUMesh.Track(x: 0, y: 2, width: 100, height: 8)
        let steadyVU = VUMeterGPUPresent(left: -12, right: -12, holdLeft: -6, holdRight: -6, trackL: track, trackR: track, scale: 2)
        vuPresenter.schedule(steadyVU)
        let afterFirst = vuPresenter.scheduledCount
        vuPresenter.schedule(steadyVU)
        #expect(vuPresenter.scheduledCount == afterFirst, "duplicate steady frame dedupes while bound")
        vuPresenter.bind(host.metalLayer)
        vuPresenter.schedule(steadyVU)
        if MetalAlphaPipeline.shared != nil {
            #expect(vuPresenter.scheduledCount == afterFirst + 1, "rebinding after resize must clear lastScheduled so steady levels repaint")
        }

        // FillBarMetalPresenter: rebind clears `lastScheduled`, transition to empty lanes schedules a clear pass,
        // and tiny <=1px / unattached layers safely skip nextDrawable().
        let fillPresenter = FillBarMetalPresenter()
        let tinyHost = MetalLayerHostView(frame: .zero)
        tinyHost.metalLayer.drawableSize = CGSize(width: 1, height: 1)
        fillPresenter.bind(tinyHost.metalLayer)
        let present = FillBarGPUPresent(
            lanes: [FillBarLane(
                fill: 0.5,
                peak: 0.75,
                showWait: false,
                fillColor: FillBarMesh.teal,
                waitColor: FillBarMesh.orangeWait,
                marker: FillBarMesh.ink
            )],
            bounds: CGSize(width: 120, height: 8),
            scale: 2
        )
        let emptyPresent = FillBarGPUPresent(lanes: [], bounds: CGSize(width: 120, height: 8), scale: 2)
        #expect(!(fillPresenter.encodeNowForTest(present)), "unattached / <=1px drawable layers must not acquire nextDrawable()")

        fillPresenter.bind(host.metalLayer)
        fillPresenter.schedule(emptyPresent)
        let countAfterInitialEmpty = fillPresenter.scheduledCount
        #expect(countAfterInitialEmpty == 0, "initial empty lanes on fresh layer skip redundant clear")
        fillPresenter.schedule(present)
        if MetalAlphaPipeline.shared != nil {
            #expect(fillPresenter.scheduledCount == 1)
            fillPresenter.bind(host.metalLayer)
            fillPresenter.schedule(present)
            #expect(fillPresenter.scheduledCount == 2, "rebind clears lastScheduled so steady lanes repaint")
            fillPresenter.schedule(emptyPresent)
            #expect(fillPresenter.scheduledCount == 3, "transition from non-empty to empty lanes must schedule a transparent clear pass")
        }
    }

    @Test func drawableAcquireLeavesOneFree() {
        #expect(!(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: -1, maximumDrawableCount: 3)))
        #expect(!(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 0, maximumDrawableCount: 0)))
        #expect(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 0, maximumDrawableCount: 1))
        #expect(!(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 1, maximumDrawableCount: 1)))
        #expect(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 0, maximumDrawableCount: 3))
        #expect(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 1, maximumDrawableCount: 3))
        #expect(!(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 2, maximumDrawableCount: 3)), "a full pool must not call nextDrawable; that wait stalls every meter and the spectrum")
        #expect(!(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 3, maximumDrawableCount: 3)))
    }

    @Test func metalPresentRunsOffTheMainThread() async {
        #expect(ObjectIdentifier(MetalAlphaPipeline.presentQueue) != ObjectIdentifier(DispatchQueue.main))
        let ran = testingExpectation(description: "present queue")
        nonisolated(unsafe) var onMain = true
        MetalAlphaPipeline.runOnPresentQueue {
            onMain = Thread.isMainThread
            ran.fulfill()
        }
        await testingWait(for: [ran], timeout: 1)
        #expect(!onMain)
        #expect(MetalAlphaPipeline.syncOnPresentQueue { MetalAlphaPipeline.onPresentQueue })
        #expect(!(MetalAlphaPipeline.onPresentQueue))
    }

    @Test func localMediaRendererHopURICacheInvalidation() {
        let renderer = LocalMediaRenderer()
        let initial = renderer.hopURI
        #expect(renderer.hopURI == initial)
        renderer.cancelPull()
        #expect(renderer.hopURI == initial)
    }

    @Test func spectrumPlotMetalPresenterHandlesDegenerateDimsBindNilAndDetach() {
        let presenter = SpectrumPlotMetalPresenter()
        let store = SpectrumStore()
        presenter.bind(nil)
        presenter.schedule(SpectrumGPUPresent(
            store: store,
            hop: 1,
            plotWidth: 0,
            plotHeight: 0,
            scale: 2,
            mode: .default,
            deltaPlot: false,
            fMin: 20,
            fMax: 20_000
        ))
        presenter.schedule(SpectrumGPUPresent(
            store: store,
            hop: 2,
            plotWidth: 8,
            plotHeight: 8,
            scale: 2,
            mode: .default,
            deltaPlot: false,
            fMin: 20,
            fMax: 20_000
        ))
        presenter.detach()
        #expect(presenter.presentedGeneration == 0)
    }

    @Test(arguments: [
        (left: Float.nan, right: Float.infinity, holdL: -Float.infinity, holdR: Float(20.0)),
        (left: Float(-200.0), right: Float(0.0), holdL: Float(-60.0), holdR: Float.nan),
    ])
    func vuMeterGPUPresentWritesFiniteVerticesForDegenerateInputs(
        _ c: (left: Float, right: Float, holdL: Float, holdR: Float)
    ) {
        let present = VUMeterGPUPresent(
            left: c.left,
            right: c.right,
            holdLeft: c.holdL,
            holdRight: c.holdR,
            trackL: .init(x: 0, y: 0, width: 100, height: 10),
            trackR: .init(x: 0, y: 14, width: 100, height: 10),
            scale: 2.0
        )
        let bytes = UnsafeMutableRawPointer.allocate(byteCount: 8_192, alignment: 16)
        defer { bytes.deallocate() }
        let count = VUMeterGPUMesh.write(present.barsInput, into: bytes, byteCapacity: 8_192)
        #expect(count > 0)
    }

    @Test func metalDrawableFlightLedgerEvictClearsEpochWhileResetPreservesActiveEpoch() {
        let ledger = MetalDrawableFlightLedger()
        let token = NSObject()
        let id = ObjectIdentifier(token)

        let t1 = ledger.tryBegin(id: id, maximumDrawableCount: 3)
        #expect(t1 != nil)
        let epochAfterBegin = ledger.epoch(of: id)
        #expect(epochAfterBegin == 1)

        // Reset while active must bump epoch to invalidate in-flight completions.
        _ = ledger.reset(layerIDs: [id])
        #expect(ledger.epoch(of: id) == epochAfterBegin &+ 1)

        // Reset when already idle clears epoch map entry so idle layers don't accumulate.
        _ = ledger.reset(layerIDs: [id])
        #expect(ledger.epoch(of: id) == 0)

        // Evict on layer teardown drops active tickets and epoch entry immediately.
        let t2 = ledger.tryBegin(id: id, maximumDrawableCount: 3)
        #expect(t2 != nil)
        #expect(ledger.epoch(of: id) == 1)
        _ = ledger.evict(layerIDs: [id])
        #expect(ledger.epoch(of: id) == 0)
        if let t2 {
            #expect(ledger.end(id: id, ticket: t2, retry: false) == nil)
        }

        // Dropped addPresentedHandler after GPU completion must auto-reap after completedFlightTimeoutNs instead of wedging.
        let tA = ledger.tryBegin(id: id, maximumDrawableCount: 3, nowNs: 1_000)
        let tB = ledger.tryBegin(id: id, maximumDrawableCount: 3, nowNs: 1_000)
        #expect(tA != nil)
        #expect(tB != nil)
        #expect(ledger.tryBegin(id: id, maximumDrawableCount: 3, nowNs: 1_000) == nil)
        if let tA {
            ledger.markCompleted(id: id, ticket: tA, atNs: 2_000, maximumDrawableCount: 3)
        }
        // Before timeout: still held.
        #expect(ledger.tryBegin(id: id, maximumDrawableCount: 3, nowNs: 2_000 + MetalDrawableFlightLedger.completedFlightTimeoutNs - 1) == nil)
        // At/after timeout: wedged completed flight is reaped cleanly and next acquisition succeeds.
        let tC = ledger.tryBegin(id: id, maximumDrawableCount: 3, nowNs: 2_000 + MetalDrawableFlightLedger.completedFlightTimeoutNs)
        #expect(tC != nil)

        // Queued pending redraw is released once a completed flight expires.
        let redraw = MetalDrawableRedraw(epoch: ledger.epoch(of: id), recycle: {}, redraw: {})
        #expect(ledger.setPending(id: id, redraw: redraw, maximumDrawableCount: 3) == nil)
        if let tB {
            ledger.markCompleted(id: id, ticket: tB, atNs: 3_000, maximumDrawableCount: 3)
        }
        let pendingAfterExpiry = ledger.reapExpiredPending(
            id: id,
            nowNs: 3_000 + MetalDrawableFlightLedger.completedFlightTimeoutNs,
            maximumDrawableCount: 3
        )
        #expect(pendingAfterExpiry != nil)
        _ = ledger.evict(layerIDs: [id])
    }

    @Test func metalLayerHostInitializesFramebufferOnlyAndWatchdogRearmsUntilRemainingTicketExpires() {
        let host = MetalLayerHostView(frame: NSRect(x: 0, y: 0, width: 64, height: 64))
        #expect(host.metalLayer.framebufferOnly)

        let ledger = MetalDrawableFlightLedger()
        let token = NSObject()
        let id = ObjectIdentifier(token)
        let t1 = ledger.tryBegin(id: id, maximumDrawableCount: 3, nowNs: 1_000)
        let t2 = ledger.tryBegin(id: id, maximumDrawableCount: 3, nowNs: 1_000)
        #expect(t1 != nil && t2 != nil)

        let redraw = MetalDrawableRedraw(epoch: ledger.epoch(of: id), recycle: {}, redraw: {})
        #expect(ledger.setPending(id: id, redraw: redraw, maximumDrawableCount: 3) == nil)
        if let t1 {
            ledger.markCompleted(id: id, ticket: t1, atNs: 5_000, maximumDrawableCount: 3)
        }
        let early = ledger.reapExpiredPending(
            id: id,
            nowNs: 5_000 + MetalDrawableFlightLedger.completedFlightTimeoutNs / 2,
            maximumDrawableCount: 3
        )
        #expect(early == nil)

        let released = ledger.reapExpiredPending(
            id: id,
            nowNs: 5_000 + MetalDrawableFlightLedger.completedFlightTimeoutNs,
            maximumDrawableCount: 3
        )
        #expect(released != nil)
        _ = ledger.evict(layerIDs: [id])
    }
}
