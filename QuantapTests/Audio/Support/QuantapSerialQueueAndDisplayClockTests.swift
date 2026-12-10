import AppKit
@testable import Quantap
import QuartzCore
import XCTest

final class QuantapSerialQueueAndDisplayClockTests: XCTestCase {
    private enum SampleError: Error, Equatable {
        case boom
    }

    func testQuantapSerialQueuePerInstanceIdentityAndReentrancy() throws {
        let queueA = DispatchQueue.quantapSerial(label: "com.quantap.test.serial.a", qos: .userInitiated)
        let queueB = DispatchQueue.quantapSerial(label: "com.quantap.test.serial.b", qos: .utility)

        XCTAssertFalse(queueA.isCurrentQuantapSerial)
        XCTAssertFalse(queueB.isCurrentQuantapSerial)

        // Two distinct instances of `TinyHTTPServer` must never alias `isOnQueue` across each other!
        let serverA = TinyHTTPServer(label: "com.quantap.test.http.a")
        let serverB = TinyHTTPServer(label: "com.quantap.test.http.b")
        serverA.queue.sync {
            XCTAssertTrue(serverA.isOnQueue)
            XCTAssertFalse(serverB.isOnQueue)
        }

        // Off-queue + nested reentrant `syncReentrant` + nested `drainReentrant` must never deadlock.
        let result = queueA.syncReentrant { () -> Int in
            XCTAssertTrue(queueA.isCurrentQuantapSerial)
            XCTAssertFalse(queueB.isCurrentQuantapSerial)
            queueA.drainReentrant()
            return queueA.syncReentrant {
                XCTAssertTrue(queueA.isCurrentQuantapSerial)
                return 42
            }
        }
        XCTAssertEqual(result, 42)
        queueA.drainReentrant()

        XCTAssertThrowsError(try queueA.syncReentrant {
            throw SampleError.boom
        }) { error in
            XCTAssertEqual(error as? SampleError, .boom)
        }
    }

    @MainActor
    func testPreviewSessionDoesNotClobberLiveUSBChainWatchAndTokenRoutesCleanly() {
        var callbackCount = 0
        let token = CBridgeTokenRegistry.allocate()
        final class WatchProbe {}
        let probe = WatchProbe()
        CBridgeTokenRegistry.bind(token, to: probe)
        defer {
            CBridgeTokenRegistry.unregister(token)
            quantap_usb_chain_watch_stop()
        }

        _ = quantap_usb_chain_watch_start(
            { ctx in
                guard CBridgeTokenRegistry.lookup(ctx, as: WatchProbe.self) != nil else { return }
                // Verified live before preview session refreshes.
            },
            CBridgeTokenRegistry.rawContext(token)
        )

        // Creating and refreshing a preview `StreamSession` must NOT call `quantap_usb_chain_watch_stop()`.
        let preview = StreamSession(preview: .idle)
        preview.output.refreshUSBChainForSelectedMonitor()

        // Re-verify our watch is still armed by installing a counter probe and firing test hook.
        final class HitCounter {
            var count = 0
        }
        let counter = HitCounter()
        let counterToken = CBridgeTokenRegistry.register(counter)
        defer { CBridgeTokenRegistry.unregister(counterToken) }
        _ = quantap_usb_chain_watch_start(
            { ctx in
                CBridgeTokenRegistry.lookup(ctx, as: HitCounter.self)?.count += 1
            },
            CBridgeTokenRegistry.rawContext(counterToken)
        )
        preview.output.refreshUSBChainForSelectedMonitor()
        quantap_usb_chain_watch_test_fire()
        callbackCount = counter.count
        XCTAssertEqual(callbackCount, 1)
    }

    @MainActor
    func testDisplayLinkViewClockHostFailoverWindowMovePauseAndTick() {
        var resets = 0
        var pauseTransitions: [(Bool, Bool)] = []
        var tickedCounts: [Int] = []
        var activeFlags: [ObjectIdentifier: Bool] = [:]
        var simulatedAppHidden = false
        var desiredHertz: Float = 120

        let clock = DisplayLinkViewClock<NSView>(
            preferredHertz: { maxHz in min(Float(maxHz), desiredHertz) },
            isViewActive: { view in activeFlags[ObjectIdentifier(view)] ?? false },
            computePaused: { _, allowsPaint, anyActive in
                simulatedAppHidden || !allowsPaint || !anyActive
            },
            onResetTiming: { resets += 1 },
            onPauseChanged: { wasPaused, paused, _ in
                pauseTransitions.append((wasPaused, paused))
            },
            onTick: { _, _, views in
                tickedCounts.append(views.count)
            }
        )

        let win1 = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 120, height: 80),
            styleMask: [.borderless],
            backing: .buffered,
            defer: false
        )
        let win2 = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 120, height: 80),
            styleMask: [.borderless],
            backing: .buffered,
            defer: false
        )
        let content1 = NSView(frame: NSRect(x: 0, y: 0, width: 120, height: 80))
        let content2 = NSView(frame: NSRect(x: 0, y: 0, width: 120, height: 80))
        win1.contentView = content1
        win2.contentView = content2

        let viewA = NSView(frame: NSRect(x: 0, y: 0, width: 40, height: 40))
        let viewB = NSView(frame: NSRect(x: 40, y: 0, width: 40, height: 40))
        content1.addSubview(viewA)
        content1.addSubview(viewB)

        activeFlags[ObjectIdentifier(viewA)] = true
        activeFlags[ObjectIdentifier(viewB)] = true

        clock.add(viewA)
        XCTAssertEqual(clock.count, 1)
        XCTAssertTrue(clock.currentHost === viewA)
        XCTAssertFalse(clock.isPaused)

        clock.add(viewB)
        XCTAssertEqual(clock.count, 2)
        XCTAssertTrue(clock.currentHost === viewA)

        // Removing the host view fails over cleanly to sibling `viewB`.
        clock.remove(viewA)
        XCTAssertEqual(clock.count, 1)
        XCTAssertTrue(clock.currentHost === viewB)

        // Moving `viewB` to `win2` and re-adding re-attaches the display clock to `win2`.
        viewB.removeFromSuperview()
        content2.addSubview(viewB)
        clock.add(viewB)
        XCTAssertTrue(clock.currentHost === viewB)

        // Changing the preferred rate updates the live vsync wait without re-attaching.
        desiredHertz = 30
        clock.updateRunning()
        XCTAssertEqual(clock.appliedHertz, 30)

        desiredHertz = 60
        clock.syncFrameRateToScreen()
        XCTAssertEqual(clock.appliedHertz, 60)

        // Inactive views pause the link; becoming active again unpauses and fires `onPauseChanged`.
        activeFlags[ObjectIdentifier(viewB)] = false
        clock.updateRunning()
        XCTAssertTrue(clock.isPaused)
        XCTAssertEqual(clock.appliedHertz, 0)

        activeFlags[ObjectIdentifier(viewB)] = true
        clock.updateRunning()
        XCTAssertFalse(clock.isPaused)
        XCTAssertEqual(clock.appliedHertz, 60)
        XCTAssertTrue(pauseTransitions.contains(where: { $0.0 == true && $0.1 == false }))

        simulatedAppHidden = true
        clock.updateRunning()
        XCTAssertTrue(clock.isPaused)
        simulatedAppHidden = false
        clock.updateRunning()
        XCTAssertFalse(clock.isPaused)

        clock.tick(duration: 1.0 / 60.0, targetTimestamp: 10.0)
        XCTAssertEqual(tickedCounts, [1])

        clock.pauseLink()
        XCTAssertTrue(clock.isPaused)

        clock.remove(viewB)
        XCTAssertEqual(clock.count, 0)
        XCTAssertNil(clock.currentHost)
        XCTAssertGreaterThan(resets, 0)

        // Pause the shared vsync wait first. The test host can already have
        // live meters ticking with real host times; a synthetic target of 12
        // would then be in the past and the fill-bar rate gate would skip it.
        LiveMeterClock.pauseLink()
        FillBarClock.pauseLink()
        SpectrumPlotClock.pauseLink()
        let target = max(CACurrentMediaTime(), FillBarClock.lastSharedVsyncTarget) + (1.0 / 30.0) + 0.001
        let before = SpectrumPlotClock.sharedVsyncPresentCount
        let fillBefore = FillBarClock.sharedVsyncPresentCount
        LiveMeterClock.tick(duration: 1.0 / 60.0, targetTimestamp: target)
        XCTAssertEqual(SpectrumPlotClock.sharedVsyncPresentCount, before + 1)
        XCTAssertEqual(SpectrumPlotClock.lastSharedVsyncTarget, target)
        XCTAssertEqual(FillBarClock.sharedVsyncPresentCount, fillBefore + 1)
        XCTAssertEqual(FillBarClock.lastSharedVsyncTarget, target)
        FillBarClock.tick()
        SpectrumPlotClock.tick(targetHostSeconds: target + 1.0)
    }

    @MainActor
    func testMeterFrameSecondsAndPumpVisibility() {
        let sixtieth = 1.0 / 60.0
        let previous = 8.0
        let target = 8.0 + sixtieth
        XCTAssertEqual(VUMeterGPUMesh.frameSeconds(previousTarget: previous, target: target, duration: 0), target - previous)
        XCTAssertEqual(VUMeterGPUMesh.frameSeconds(previousTarget: 0, target: 0, duration: sixtieth), sixtieth)
        XCTAssertFalse(SpectrumPlotPaint.intervalIsUncapped(sixtieth, preferredHertz: 60))
        XCTAssertTrue(SpectrumPlotPaint.intervalIsUncapped(0.001, preferredHertz: 60))
        XCTAssertEqual(SpectrumPlotPaint.displayLinkCallbackAction(onScreen: false), quantapDisplayLinkStop)
        XCTAssertEqual(SpectrumPlotPaint.displayLinkCallbackAction(onScreen: true), quantapDisplayLinkFallback)
        XCTAssertEqual(SpectrumPlotPaint.displayClockSource(onScreen: false), Int(quantapDisplayClockSourceNone))
        XCTAssertEqual(SpectrumPlotPaint.displayClockSource(onScreen: true), Int(quantapDisplayClockSourceVsyncWait))
        XCTAssertNotEqual(SpectrumPlotPaint.displayClockSource(onScreen: true), Int(quantapDisplayClockSourceDisplayLink))
        XCTAssertFalse(SpectrumPlotPaint.intervalIsUncapped(1.0 / 120.0, preferredHertz: 120))
        XCTAssertEqual(SpectrumPlotPaint.displayLinkFallbackHertz(preferredHertz: 120), 120)
        XCTAssertEqual(SpectrumPlotPaint.displayLinkFallbackHertz(preferredHertz: 60), 60)
        XCTAssertEqual(SpectrumPlotPaint.displayLinkFallbackHertz(preferredHertz: 0), 120)
        XCTAssertTrue(SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true, appHidden: false, anyWindowVisible: true
        ))
        XCTAssertFalse(SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true, appHidden: true, anyWindowVisible: true
        ))
        XCTAssertFalse(SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true, appHidden: false, anyWindowVisible: false
        ))
    }
}
