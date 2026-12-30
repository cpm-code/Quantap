import AppKit
@testable import Quantap
import QuartzCore
import Testing

struct QuantapSerialQueueAndDisplayClockTests {
    private enum SampleError: Error, Equatable {
        case boom
    }

    @Test func quantapSerialQueuePerInstanceIdentityAndReentrancy() {
        let queueA = DispatchQueue.quantapSerial(label: "com.quantap.test.serial.a", qos: .userInitiated)
        let queueB = DispatchQueue.quantapSerial(label: "com.quantap.test.serial.b", qos: .utility)

        #expect(!(queueA.isCurrentQuantapSerial))
        #expect(!(queueB.isCurrentQuantapSerial))

        // Two distinct instances of `TinyHTTPServer` must never alias `isOnQueue` across each other!
        let serverA = TinyHTTPServer(label: "com.quantap.test.http.a")
        let serverB = TinyHTTPServer(label: "com.quantap.test.http.b")
        serverA.queue.sync {
            #expect(serverA.isOnQueue)
            #expect(!(serverB.isOnQueue))
        }

        // Off-queue + nested reentrant `syncReentrant` + nested `drainReentrant` must never deadlock.
        let result = queueA.syncReentrant { () -> Int in
            #expect(queueA.isCurrentQuantapSerial)
            #expect(!(queueB.isCurrentQuantapSerial))
            queueA.drainReentrant()
            return queueA.syncReentrant {
                #expect(queueA.isCurrentQuantapSerial)
                return 42
            }
        }
        #expect(result == 42)
        queueA.drainReentrant()

        let error = #expect(throws: (any Error).self) {
            try queueA.syncReentrant {
                throw SampleError.boom
            }
        }
        #expect(error as? SampleError == .boom)
    }

    @MainActor
    @Test func previewSessionDoesNotClobberLiveUSBChainWatchAndTokenRoutesCleanly() {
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
        #expect(callbackCount == 1)
    }

    @MainActor
    @Test func displayLinkViewClockHostFailoverWindowMovePauseAndTick() {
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
        #expect(clock.count == 1)
        #expect(clock.currentHost === viewA)
        #expect(!(clock.isPaused))

        clock.add(viewB)
        #expect(clock.count == 2)
        #expect(clock.currentHost === viewA)

        // Removing the host view fails over cleanly to sibling `viewB`.
        clock.remove(viewA)
        #expect(clock.count == 1)
        #expect(clock.currentHost === viewB)

        // Moving `viewB` to `win2` and re-adding re-attaches the display clock to `win2`.
        viewB.removeFromSuperview()
        content2.addSubview(viewB)
        clock.add(viewB)
        #expect(clock.currentHost === viewB)

        // Changing the preferred rate updates the live vsync wait without re-attaching.
        desiredHertz = 30
        clock.updateRunning()
        #expect(clock.appliedHertz == 30)

        desiredHertz = 60
        clock.syncFrameRateToScreen()
        #expect(clock.appliedHertz == 60)

        // Inactive views pause the link; becoming active again unpauses and fires `onPauseChanged`.
        activeFlags[ObjectIdentifier(viewB)] = false
        clock.updateRunning()
        #expect(clock.isPaused)
        #expect(clock.appliedHertz == 0)

        activeFlags[ObjectIdentifier(viewB)] = true
        clock.updateRunning()
        #expect(!(clock.isPaused))
        #expect(clock.appliedHertz == 60)
        #expect(pauseTransitions.contains(where: { $0.0 == true && $0.1 == false }))

        simulatedAppHidden = true
        clock.updateRunning()
        #expect(clock.isPaused)
        simulatedAppHidden = false
        clock.updateRunning()
        #expect(!(clock.isPaused))

        clock.tick(duration: 1.0 / 60.0, targetTimestamp: 10.0)
        #expect(tickedCounts == [1])

        clock.pauseLink()
        #expect(clock.isPaused)

        clock.remove(viewB)
        #expect(clock.count == 0)
        #expect(clock.currentHost == nil)
        #expect(resets > 0)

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
        #expect(SpectrumPlotClock.sharedVsyncPresentCount == before + 1)
        #expect(SpectrumPlotClock.lastSharedVsyncTarget == target)
        #expect(FillBarClock.sharedVsyncPresentCount == fillBefore + 1)
        #expect(FillBarClock.lastSharedVsyncTarget == target)
        FillBarClock.tick()
        SpectrumPlotClock.tick(targetHostSeconds: target + 1.0)
    }

    @MainActor
    @Test func meterFrameSecondsAndPumpVisibility() {
        let sixtieth = 1.0 / 60.0
        let previous = 8.0
        let target = 8.0 + sixtieth
        #expect(VUMeterGPUMesh.frameSeconds(previousTarget: previous, target: target, duration: 0) == target - previous)
        #expect(VUMeterGPUMesh.frameSeconds(previousTarget: 0, target: 0, duration: sixtieth) == sixtieth)
        #expect(!(SpectrumPlotPaint.intervalIsUncapped(sixtieth, preferredHertz: 60)))
        #expect(SpectrumPlotPaint.intervalIsUncapped(0.001, preferredHertz: 60))
        #expect(SpectrumPlotPaint.displayLinkCallbackAction(onScreen: false) == quantapDisplayLinkStop)
        #expect(SpectrumPlotPaint.displayLinkCallbackAction(onScreen: true) == quantapDisplayLinkFallback)
        #expect(SpectrumPlotPaint.displayClockSource(onScreen: false) == Int(quantapDisplayClockSourceNone))
        #expect(SpectrumPlotPaint.displayClockSource(onScreen: true) == Int(quantapDisplayClockSourceVsyncWait))
        #expect(SpectrumPlotPaint.displayClockSource(onScreen: true) != Int(quantapDisplayClockSourceDisplayLink))
        #expect(!(SpectrumPlotPaint.intervalIsUncapped(1.0 / 120.0, preferredHertz: 120)))
        #expect(SpectrumPlotPaint.displayLinkFallbackHertz(preferredHertz: 120) == 120)
        #expect(SpectrumPlotPaint.displayLinkFallbackHertz(preferredHertz: 60) == 60)
        #expect(SpectrumPlotPaint.displayLinkFallbackHertz(preferredHertz: 0) == 120)
        #expect(SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true, appHidden: false, anyWindowVisible: true
        ))
        #expect(!(SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true, appHidden: true, anyWindowVisible: true
        )))
        #expect(!(SessionChromeCadence.meterPumpShouldRun(
            streamingOrMonitoring: true, appHidden: false, anyWindowVisible: false
        )))
    }

    @Test func displayVsyncWaitRestartAndStopHandlesInvalidDisplaysCleanly() {
        let first = quantap_display_vsync_wait_start(nil, 0xFFFF_FFFF, 60.0, nil, nil)
        let restarted = quantap_display_vsync_wait_start(first, 0xFFFF_FFFE, 120.0, nil, nil)
        quantap_display_vsync_wait_stop(restarted)
        quantap_display_vsync_wait_stop(nil)
    }
}
