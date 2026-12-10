import AppKit
import Dispatch
import Foundation
@testable import Quantap
import QuartzCore
import XCTest

final class DeinitTeardownAndMetalHostTests: XCTestCase {
    private final class DeinitProbe: @unchecked Sendable {
        let onDeinit: @Sendable () -> Void

        init(_ onDeinit: @escaping @Sendable () -> Void) {
            self.onDeinit = onDeinit
        }

        deinit {
            onDeinit()
        }
    }

    func testCBridgeTokenRegistryRetainedLifecycleAndDoubleReleaseSafety() {
        let released = expectation(description: "retained box deinitialized on release")
        var token: UInt = 0
        autoreleasepool {
            let probe = DeinitProbe { released.fulfill() }
            token = CBridgeTokenRegistry.retainRegister(probe)
            XCTAssertGreaterThan(token, 0)
            let raw = CBridgeTokenRegistry.rawContext(token)
            XCTAssertNotNil(CBridgeTokenRegistry.lookup(raw, as: DeinitProbe.self))
            XCTAssertNil(CBridgeTokenRegistry.lookup(raw, as: NSString.self))
        }

        let raw = CBridgeTokenRegistry.rawContext(token)
        XCTAssertNotNil(
            CBridgeTokenRegistry.lookup(raw, as: DeinitProbe.self),
            "retainRegister must keep the object alive after caller drops local reference"
        )

        CBridgeTokenRegistry.releaseCallback(raw)
        wait(for: [released], timeout: 1.0)

        XCTAssertNil(CBridgeTokenRegistry.lookup(raw, as: DeinitProbe.self))
        // Stale, duplicate, null, and pointer-like releases must be safe no-ops.
        CBridgeTokenRegistry.releaseCallback(raw)
        CBridgeTokenRegistry.releaseCallback(nil)
        CBridgeTokenRegistry.releaseRetained(nil)
        CBridgeTokenRegistry.releaseRetained(UnsafeMutableRawPointer(bitPattern: 0xFFFF_FFFF))
        XCTAssertNil(CBridgeTokenRegistry.takeRetained(raw, as: DeinitProbe.self))
    }

    func testCBridgeTokenRegistryTakeRetainedTransfersSingleOwnership() {
        let released = expectation(description: "taken retained box deinitialized")
        var raw: UnsafeMutableRawPointer?
        autoreleasepool {
            let probe = DeinitProbe { released.fulfill() }
            let token = CBridgeTokenRegistry.retainRegister(probe)
            raw = CBridgeTokenRegistry.rawContext(token)
        }
        autoreleasepool {
            let taken = CBridgeTokenRegistry.takeRetained(raw, as: DeinitProbe.self)
            XCTAssertNotNil(taken)
            XCTAssertNil(CBridgeTokenRegistry.takeRetained(raw, as: DeinitProbe.self))
        }
        wait(for: [released], timeout: 1.0)
    }

    func testSessionExecutionControlManualUnpumpedDestroyReleasesRunAndWaitBoxes() {
        let runReleased = expectation(description: "unpumped run box released on control destroy")
        let waitReleased = expectation(description: "unpumped wait box released on control destroy")

        autoreleasepool {
            let loop = SessionExecutionControlLoop(manual: true)
            let runProbe = DeinitProbe { runReleased.fulfill() }
            let waitProbe = DeinitProbe { waitReleased.fulfill() }

            XCTAssertTrue(loop.postRunDetached(SessionExecutionControlRunBox {
                _ = runProbe
                XCTFail("unpumped manual control loop must not execute queued detached run")
                return 0
            }))
            XCTAssertTrue(loop.postWait(
                SessionExecutionControlWaitBox {
                    _ = waitProbe
                    XCTFail("unpumped manual control loop must not poll queued wait")
                    return false
                },
                period: 10_000_000,
                timeout: 1_000_000_000,
                token: 42
            ))
            // Intentionally drop `loop` WITHOUT calling `pump()`!
        }

        wait(for: [runReleased, waitReleased], timeout: 1.0)
    }

    func testFormatCoordinatorCallbackReplacementAndDestroyReleaseCallbackBoxes() {
        let firstInfoReleased = expectation(description: "first playerInfo callback released on overwrite")
        let secondInfoReleased = expectation(description: "second playerInfo callback released on overwrite")
        let thirdInfoReleased = expectation(description: "third playerInfo callback released on destroy")
        let firstPlayReleased = expectation(description: "first playback callback released on overwrite")
        let secondPlayReleased = expectation(description: "second playback callback released on overwrite")
        let thirdPlayReleased = expectation(description: "third playback callback released on destroy")
        let playbackDelivered = expectation(description: "playback callback delivered on main")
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
            wait(for: [firstInfoReleased, firstPlayReleased], timeout: 1.0)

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
            wait(for: [secondInfoReleased, secondPlayReleased], timeout: 1.0)

            coordinator.applyPlayback(true)
            wait(for: [playbackDelivered], timeout: 1.0)
            XCTAssertEqual(firedPlayback, true)
        }
        wait(for: [thirdInfoReleased, thirdPlayReleased], timeout: 1.0)
    }

    @MainActor
    func testDeinitTeardownBagPreservesTasksAcrossObserversAndTearsDownOffMain() async {
        let taskCancelled = expectation(description: "stored task cancelled when bag tears down")
        let replacedCancelled = expectation(description: "replaced task cancelled immediately")
        let customRan = expectation(description: "custom teardown ran once")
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
        await fulfillment(of: [replacedCancelled], timeout: 1.0)

        // Adding NotificationCenter observers must NOT clobber active tasks!
        XCTAssertFalse(bag?.hasObservers ?? true)
        if let bag {
            let obs = center.addObserver(forName: noteName, object: nil, queue: nil) { _ in
                observerHits += 1
            }
            bag.addObserver(obs, center: center)
        }
        XCTAssertTrue(bag?.hasObservers ?? false)
        center.post(name: noteName, object: nil)
        XCTAssertEqual(observerHits, 1)
        XCTAssertFalse(secondTask.isCancelled, "adding observers must not cancel or drop active tasks")

        let firstWork = DispatchWorkItem {}
        let secondWork = DispatchWorkItem {}
        bag?.replaceWorkItem(firstWork, forKey: "debounce")
        bag?.replaceWorkItem(secondWork, forKey: "debounce")
        XCTAssertTrue(firstWork.isCancelled)
        XCTAssertFalse(secondWork.isCancelled)

        let timer = Timer.scheduledTimer(withTimeInterval: 60, repeats: true) { _ in }
        bag?.setTimer(timer, forKey: "tick")
        let monitor = NSEvent.addLocalMonitorForEvents(matching: [.keyDown]) { $0 }
        bag?.setEventMonitor(monitor, forKey: "keys")
        bag?.setCustomTeardown(forKey: "custom") { customRan.fulfill() }

        // Release `bag` on a background queue to exercise nonisolated off-main deinit!
        nonisolated(unsafe) var movedBag = bag
        bag = nil
        let bgDropped = expectation(description: "dropped off main")
        DispatchQueue.global(qos: .userInitiated).async {
            withExtendedLifetime(movedBag) {}
            movedBag = nil
            bgDropped.fulfill()
        }

        await fulfillment(of: [bgDropped, taskCancelled, customRan], timeout: 2.0)
        // Drain main queue so off-main Timer.invalidate + NSEvent.removeMonitor blocks complete.
        let mainDrained = expectation(description: "main queue drained")
        DispatchQueue.main.async { mainDrained.fulfill() }
        await fulfillment(of: [mainDrained], timeout: 1.0)

        XCTAssertTrue(secondWork.isCancelled)
        XCTAssertFalse(timer.isValid)
        center.post(name: noteName, object: nil)
        XCTAssertEqual(observerHits, 1, "observer must be unregistered on deinit")
    }

    @MainActor
    func testMetalLayerHostViewAndPresentersRepaintAfterRebindAndGuardTinyDrawables() {
        let host = MetalLayerHostView(frame: NSRect(x: 0, y: 0, width: 120, height: 24))
        XCTAssertTrue(host.makeBackingLayer() === host.metalLayer)
        XCTAssertFalse(host.isOpaque)
        XCTAssertNil(host.hitTest(NSPoint(x: 10, y: 10)))
        XCTAssertEqual(host.metalLayer.pixelFormat, .bgra8Unorm)

        // Fallback scale <= 0 resolves to 2x; repeated sync with unchanged geometry returns false.
        XCTAssertTrue(host.syncDrawableSize(scale: 0))
        XCTAssertEqual(host.metalLayer.drawableSize, CGSize(width: 240, height: 48))
        XCTAssertFalse(host.syncDrawableSize(scale: 2))
        host.frame = NSRect(x: 0, y: 0, width: 120, height: 36)
        XCTAssertTrue(host.syncDrawableSize(scale: 2))
        XCTAssertEqual(host.metalLayer.drawableSize, CGSize(width: 240, height: 72))

        // VUMeterMetalPresenter: rebinding after a drawable resize must clear `lastScheduled`
        // so steady meter levels still repaint instead of leaving the resized layer blank.
        let vuPresenter = VUMeterMetalPresenter()
        vuPresenter.bind(host.metalLayer)
        let track = VUMeterGPUMesh.Track(x: 0, y: 2, width: 100, height: 8)
        let steadyVU = VUMeterGPUPresent(left: -12, right: -12, holdLeft: -6, holdRight: -6, trackL: track, trackR: track, scale: 2)
        vuPresenter.schedule(steadyVU)
        let afterFirst = vuPresenter.scheduledCount
        vuPresenter.schedule(steadyVU)
        XCTAssertEqual(vuPresenter.scheduledCount, afterFirst, "duplicate steady frame dedupes while bound")
        vuPresenter.bind(host.metalLayer)
        vuPresenter.schedule(steadyVU)
        if MetalAlphaPipeline.shared != nil {
            XCTAssertEqual(
                vuPresenter.scheduledCount,
                afterFirst + 1,
                "rebinding after resize must clear lastScheduled so steady levels repaint"
            )
        }

        // FillBarMetalPresenter: rebind clears `lastVerts`, transition to `[]` schedules a clear pass,
        // and tiny <=1px / unattached layers safely skip nextDrawable().
        let fillPresenter = FillBarMetalPresenter()
        let tinyHost = MetalLayerHostView(frame: .zero)
        tinyHost.metalLayer.drawableSize = CGSize(width: 1, height: 1)
        fillPresenter.bind(tinyHost.metalLayer)
        let verts = FillBarMesh.triangles(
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
        XCTAssertFalse(fillPresenter.encodeNowForTest(verts), "unattached / <=1px drawable layers must not acquire nextDrawable()")

        fillPresenter.bind(host.metalLayer)
        fillPresenter.schedule([])
        let countAfterInitialEmpty = fillPresenter.scheduledCount
        XCTAssertEqual(countAfterInitialEmpty, 0, "initial empty lanes on fresh layer skip redundant clear")
        fillPresenter.schedule(verts)
        if MetalAlphaPipeline.shared != nil {
            XCTAssertEqual(fillPresenter.scheduledCount, 1)
            fillPresenter.bind(host.metalLayer)
            fillPresenter.schedule(verts)
            XCTAssertEqual(fillPresenter.scheduledCount, 2, "rebind clears lastVerts so steady lanes repaint")
            fillPresenter.schedule([])
            XCTAssertEqual(
                fillPresenter.scheduledCount,
                3,
                "transition from non-empty to empty lanes must schedule a transparent clear pass"
            )
        }
    }

    func testDrawableAcquireLeavesOneFree() {
        XCTAssertFalse(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: -1, maximumDrawableCount: 3))
        XCTAssertFalse(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 0, maximumDrawableCount: 0))
        XCTAssertTrue(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 0, maximumDrawableCount: 1))
        XCTAssertFalse(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 1, maximumDrawableCount: 1))
        XCTAssertTrue(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 0, maximumDrawableCount: 3))
        XCTAssertTrue(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 1, maximumDrawableCount: 3))
        XCTAssertFalse(
            MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 2, maximumDrawableCount: 3),
            "a full pool must not call nextDrawable; that wait stalls every meter and the spectrum"
        )
        XCTAssertFalse(MetalAlphaPipeline.shouldAcquireDrawable(inFlight: 3, maximumDrawableCount: 3))
    }

    func testMetalPresentRunsOffTheMainThread() {
        XCTAssertNotEqual(ObjectIdentifier(MetalAlphaPipeline.presentQueue), ObjectIdentifier(DispatchQueue.main))
        let ran = expectation(description: "present queue")
        nonisolated(unsafe) var onMain = true
        MetalAlphaPipeline.runOnPresentQueue {
            onMain = Thread.isMainThread
            ran.fulfill()
        }
        wait(for: [ran], timeout: 1)
        XCTAssertFalse(onMain)
        XCTAssertTrue(MetalAlphaPipeline.syncOnPresentQueue { MetalAlphaPipeline.onPresentQueue })
        XCTAssertFalse(MetalAlphaPipeline.onPresentQueue)
    }
}
