import AppKit
@testable import Quantap
import XCTest

@MainActor
final class LiveScrollTests: XCTestCase {
    func testOrphanLiveStartDoesNotFreeze() {
        var gate = LiveScrollGate(); gate.handle(.liveWillStart, now: 0)
        XCTAssertFalse(gate.isFrozen, "list autoscroll / leftover willStart must not stick chrome")
        gate.handle(.liveDidScroll, now: 0.01); XCTAssertFalse(gate.isFrozen)
    }

    func testProgrammaticScrollDoesNotOpenLiveSession() {
        var gate = LiveScrollGate(); gate.handle(.beginProgrammatic, now: 0)
        gate.handle(.liveWillStart, now: 0); XCTAssertFalse(gate.isFrozen)
        gate.handle(.endProgrammatic, now: 0); gate.handle(.liveWillStart, now: 0.01)
        XCTAssertFalse(gate.isFrozen, "clip.scroll willStart without a user gesture is ignored")
    }

    func testWheelThenLiveStartFreezesUntilDidEnd() {
        var gate = LiveScrollGate(); gate.handle(.wheelBegan, now: 0)
        XCTAssertTrue(gate.isFrozen); XCTAssertTrue(gate.pausesPaint)
        gate.handle(.liveWillStart, now: 0); gate.handle(.wheelEnded, now: 0.05)
        XCTAssertTrue(gate.isFrozen, "bounce / momentum keeps freeze via live session")
        gate.handle(.liveDidScroll, now: 0.1); XCTAssertTrue(gate.isFrozen)
        gate.handle(.liveDidEnd, now: 0.2); XCTAssertFalse(gate.isFrozen)
    }

    func testAutoscrollWillStartAfterTextSelectDoesNotStick() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        XCTAssertTrue(gate.isFrozen); gate.handle(.liveWillStart, now: 0.05); gate.handle(.pointerUp, now: 0.2)
        XCTAssertFalse(gate.isFrozen, "selection autoscroll willStart has no didEnd")
        gate.handle(.liveWillStart, now: 0.21); XCTAssertFalse(gate.isFrozen)
    }

    func testControlClickDoesNotFreeze() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.control), now: 0)
        XCTAssertFalse(gate.isFrozen, "hop-card resize must still layout")
        XCTAssertTrue(gate.pausesPaint, "120 Hz hop VU on .default skips TAP during a picker press")
        XCTAssertFalse(gate.needsIdleWatchdog); gate.handle(.pointerUp, now: 0.05)
        XCTAssertFalse(gate.isFrozen); XCTAssertFalse(gate.pausesPaint)
    }

    func testTrackChangeFreezesLayoutAndPaintUntilEnded() {
        var gate = LiveScrollGate(); gate.handle(.trackChangeBegan, now: 0)
        XCTAssertTrue(gate.isFrozen, "playerInfo title rewrite must not layout under TAP IO")
        XCTAssertTrue(gate.pausesPaint); XCTAssertTrue(gate.needsIdleWatchdog)
        gate.handle(.trackChangeEnded, now: LiveScrollGate.trackChangeFreezeSeconds); XCTAssertFalse(gate.isFrozen)
        XCTAssertFalse(gate.pausesPaint)
        XCTAssertEqual(LiveScrollGate.trackChangeFreezeSeconds, 0.22, accuracy: 0.001)
        gate.handle(.trackChangeBegan, now: 1); gate.handle(.resign, now: 1.1)
        XCTAssertFalse(gate.isFrozen, "resign must clear track-change freeze")
    }

    func testMenuStaysFrozenAfterTheMouseUp() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        gate.handle(.menuBegan, now: 0.02); gate.handle(.pointerUp, now: 0.05)
        XCTAssertTrue(gate.isFrozen); XCTAssertTrue(gate.pausesPaint)
        gate.handle(.watchdog, now: 5); XCTAssertTrue(gate.isFrozen, "a context menu outlives the click")
        gate.handle(.menuEnded, now: 5.1); XCTAssertFalse(gate.isFrozen)
        XCTAssertFalse(gate.pausesPaint); gate.handle(.menuBegan, now: 6)
        gate.handle(.resign, now: 6.1); XCTAssertFalse(gate.isFrozen)
    }

    func testEveryPointerKindPausesPaintAndOnlyControlKeepsLayout() {
        for kind in LiveScrollGate.Pointer.allCases {
            var gate = LiveScrollGate(); gate.handle(.pointerDown(kind), now: 0)
            XCTAssertTrue(gate.pausesPaint, "\(kind)"); XCTAssertEqual(gate.isFrozen, kind != .control, "\(kind)")
            gate.handle(.pointerUp, now: 0.1); XCTAssertFalse(gate.pausesPaint, "\(kind)")
            XCTAssertFalse(gate.isFrozen, "\(kind)")
        }
        XCTAssertEqual(LiveScrollGate.Pointer.allCases, [.textOrChrome, .scroller, .control])
    }

    func testControlAbandonedAndResignThawPaint() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.control), now: 0)
        gate.handle(.pointerAbandoned, now: 0.2); XCTAssertFalse(gate.pausesPaint)
        XCTAssertFalse(gate.isFrozen); gate.handle(.pointerDown(.control), now: 0.3)
        gate.handle(.resign, now: 1); XCTAssertFalse(gate.pausesPaint); XCTAssertFalse(gate.isFrozen)
    }

    func testWatchdogDoesNotClearControlPaintPause() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.control), now: 0)
        gate.handle(.watchdog, now: 5); XCTAssertTrue(gate.pausesPaint)
        XCTAssertFalse(gate.isFrozen); gate.handle(.pointerUp, now: 5.1); XCTAssertFalse(gate.pausesPaint)
    }

    func testScrollerThumbOpensLiveSession() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.scroller), now: 0)
        XCTAssertTrue(gate.isFrozen); gate.handle(.liveWillStart, now: 0.01)
        gate.handle(.pointerUp, now: 0.2); XCTAssertTrue(gate.isFrozen, "thumb drag live session lasts until didEnd")
        gate.handle(.liveDidEnd, now: 0.3); XCTAssertFalse(gate.isFrozen)
    }

    func testWatchdogEndsLiveSessionWithoutDidEnd() {
        var gate = LiveScrollGate(); gate.handle(.wheelBegan, now: 0)
        gate.handle(.liveWillStart, now: 0); gate.handle(.wheelEnded, now: 0.02)
        XCTAssertTrue(gate.isFrozen); gate.handle(.watchdog, now: 0.1)
        XCTAssertTrue(gate.isFrozen, "idle timeout not reached")
        gate.handle(.watchdog, now: 0.02 + LiveScrollGate.liveIdleTimeout); XCTAssertFalse(gate.isFrozen)
    }

    func testWatchdogDoesNotEndTextSelection() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        gate.handle(.watchdog, now: 5); XCTAssertTrue(gate.isFrozen)
        gate.handle(.pointerUp, now: 5.1); XCTAssertFalse(gate.isFrozen)
    }

    func testPointerAbandonedClearsFreezeAfterMissedMouseUp() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        XCTAssertTrue(gate.isFrozen); gate.handle(.pointerAbandoned, now: 0.2)
        XCTAssertFalse(gate.isFrozen, "USB/sheet/syncEngine can swallow mouse-up; abandoned must thaw")
    }

    func testResignClearsStuckFreeze() {
        var gate = LiveScrollGate(); gate.handle(.wheelBegan, now: 0)
        gate.handle(.liveWillStart, now: 0); gate.handle(.resign, now: 1); XCTAssertFalse(gate.isFrozen)
    }

    func testDSPToggleIsAControlAndDoesNotLookLikeTextSelection() {
        let button = NSButton(title: "DSP", target: nil, action: nil)
        XCTAssertEqual(LiveScrollHit.pointerKind(button), .control)
        let segment = NSSegmentedControl(labels: ["Software", "USB"], trackingMode: .selectOne, target: nil, action: nil)
        XCTAssertEqual(LiveScrollHit.pointerKind(segment), .control, "Software/USB picker must not start a text-select freeze")
        let text = NSTextView(frame: NSRect(x: 0, y: 0, width: 80, height: 20)); text.string = "Source Out"
        XCTAssertEqual(LiveScrollHit.pointerKind(text), .textOrChrome)
        let titleButton = NSButton(title: "Outputs", target: nil, action: nil)
        let label = NSTextField(labelWithString: "Outputs"); titleButton.addSubview(label)
        XCTAssertEqual(LiveScrollHit.pointerKind(label), .control, "a click on a title inside a button must not freeze layout")
        XCTAssertTrue(LiveScrollHit.isTextSelection(label), "dragging that title is text selection and must freeze")
        var selecting = LiveScrollGate(); selecting.handle(.pointerDown(.control), now: 0)
        XCTAssertFalse(selecting.isFrozen); selecting.handle(.pointerDown(.textOrChrome), now: 0.05)
        XCTAssertTrue(selecting.isFrozen, "text drag stops session policy on the UI run loop")
        let scroller = NSScroller(frame: NSRect(x: 0, y: 0, width: 15, height: 80))
        XCTAssertEqual(LiveScrollHit.pointerKind(scroller), .scroller)
    }

    func testHoverTrackingDoesNotStealClicks() {
        let view = HoverTrackingNSView(frame: NSRect(x: 0, y: 0, width: 80, height: 40))
        XCTAssertNil(view.hitTest(NSPoint(x: 40, y: 20)))
    }

    func testClipOriginStaysPutWhenDocumentGrowsFromTop() {
        XCTAssertEqual(DashboardScrollLayout.clipOriginY(current: 0, documentHeight: 2_000, viewport: 800), 0)
    }

    func testClipOriginClampsWhenDocumentShrinks() {
        XCTAssertEqual(DashboardScrollLayout.clipOriginY(current: 1_400, documentHeight: 1_600, viewport: 800), 800)
    }

    func testShortDocumentPinsClipToTop() {
        XCTAssertEqual(DashboardScrollLayout.clipOriginY(current: 40, documentHeight: 500, viewport: 800), 0)
    }

    func testHeightChangeDurationIsAShortEase() {
        XCTAssertGreaterThan(DashboardScrollLayout.heightChangeDuration, 0.1)
        XCTAssertLessThan(DashboardScrollLayout.heightChangeDuration, 0.4)
    }

    func testPrepareSlackGrowsHostAndKeepsClipOrigin() {
        DashboardScrollLayout.resetForTests()
        defer { DashboardScrollLayout.resetForTests() }
        let content: CGFloat = 1_600; XCTAssertEqual(DashboardScrollLayout.hostHeight(content: content), 1_600)
        XCTAssertEqual(DashboardScrollLayout.hostHeight(content: 0), 1); DashboardScrollLayout.prepareHeightChange()
        XCTAssertEqual(DashboardScrollLayout.hostHeight(content: content), 1_600 + DashboardScrollLayout.expandSlack)
        XCTAssertEqual(
            DashboardScrollLayout.clipOriginY(
                current: 200,
                documentHeight: DashboardScrollLayout.hostHeight(content: content),
                viewport: 800
            ),
            200
        )
        XCTAssertEqual(
            DashboardScrollLayout.clipOriginY(
                current: 0,
                documentHeight: DashboardScrollLayout.hostHeight(content: content),
                viewport: 800
            ),
            0
        )
    }

    func testPrepareHeightChangeInvokesApplySize() {
        DashboardScrollLayout.resetForTests()
        defer { DashboardScrollLayout.resetForTests() }
        var calls = 0
        DashboardScrollLayout.applySize = { calls += 1 }
        DashboardScrollLayout.prepareHeightChange(); XCTAssertEqual(calls, 1)
        XCTAssertEqual(DashboardScrollLayout.hostSlack, DashboardScrollLayout.expandSlack)
    }

    func testClipRevealEveryExpandedAndGapBranch() {
        let gaps: [CGFloat] = [0, 0.001, 0.25, 12, 10_000, -0.001, -4, .nan, .infinity, -.infinity]
        let open = DashboardClipReveal.Layout(
            topGap: 12,
            bottomGap: 10,
            locksHeight: false,
            opacity: 1,
            allowsHitTesting: true,
            accessibilityHidden: false
        )
        XCTAssertEqual(DashboardClipReveal.layout(expanded: true, gap: 12, bottomGap: 10), open)
        XCTAssertNil(open.height)
        let shut = DashboardClipReveal.Layout(
            topGap: 0,
            bottomGap: 0,
            locksHeight: true,
            opacity: 0,
            allowsHitTesting: false,
            accessibilityHidden: true
        )
        XCTAssertEqual(DashboardClipReveal.layout(expanded: false, gap: 12, bottomGap: 10), shut)
        XCTAssertEqual(shut.height, 0)
        XCTAssertEqual(
            DashboardClipReveal.layout(expanded: true, gap: 8),
            DashboardClipReveal.Layout(
                topGap: 8,
                bottomGap: 0,
                locksHeight: false,
                opacity: 1,
                allowsHitTesting: true,
                accessibilityHidden: false
            ),
            "bottom gap defaults to zero"
        )
        for expanded in [false, true] {
            for gap in gaps {
                for bottom in gaps {
                    let layout = DashboardClipReveal.layout(expanded: expanded, gap: gap, bottomGap: bottom)
                    XCTAssertEqual(layout.topGap, Self.shownClipGap(expanded: expanded, gap: gap), "top expanded=\(expanded) gap=\(gap)")
                    XCTAssertEqual(
                        layout.bottomGap,
                        Self.shownClipGap(expanded: expanded, gap: bottom),
                        "bottom expanded=\(expanded) gap=\(bottom)"
                    )
                    XCTAssertEqual(layout.locksHeight, !expanded); XCTAssertEqual(layout.opacity, expanded ? 1 : 0)
                    XCTAssertEqual(layout.allowsHitTesting, expanded)
                    XCTAssertEqual(layout.accessibilityHidden, !expanded)
                    if expanded {
                        XCTAssertNil(layout.height)
                    } else {
                        XCTAssertEqual(layout.height, 0)
                    }
                }
            }
        }
    }

    func testDelayFillTracksTapFramesAndSyncTarget() {
        XCTAssertEqual(DelayFillPaint.fraction(frames: 0, multiplier: 4, taps: 1_000), 0)
        XCTAssertEqual(DelayFillPaint.fraction(frames: 100, multiplier: 4, taps: 1_000), 0.4)
        XCTAssertEqual(DelayFillPaint.fraction(frames: 500, multiplier: 4, taps: 1_000), 1)
        XCTAssertEqual(DelayFillPaint.fraction(frames: -3, multiplier: 2, taps: 0), 0)
        XCTAssertEqual(DelayFillPaint.syncFill(seconds: 0.05, target: 0.2), 0.25)
        XCTAssertEqual(DelayFillPaint.syncFill(seconds: 1, target: 0.2), 1)
        XCTAssertEqual(DelayFillPaint.syncFill(seconds: .nan, target: 0.2), 0)
        XCTAssertEqual(DelayFillPaint.syncFill(seconds: 0.1, target: 0), 0)
        XCTAssertEqual(SyncFillSmooth.seconds, 0.80)
        let idle = SyncFillSmooth.step(shown: 0.2, sample: .nan, dt: 0.01, primed: false)
        XCTAssertEqual(idle.shown, 0.2); XCTAssertFalse(idle.primed)
        let held = SyncFillSmooth.step(shown: 0.2, sample: .infinity, dt: 0.01, primed: true)
        XCTAssertEqual(held.shown, 0.2); XCTAssertTrue(held.primed)
        let start = SyncFillSmooth.step(shown: 9, sample: -0.4, dt: 1, primed: false); XCTAssertEqual(start.shown, 0)
        XCTAssertTrue(start.primed); let open = SyncFillSmooth.step(shown: 0, sample: 0.4, dt: 0, primed: false)
        XCTAssertEqual(open.shown, 0.4); let stuck = SyncFillSmooth.step(shown: 0.4, sample: 0.1, dt: 0, primed: true)
        XCTAssertEqual(stuck.shown, 0.4)
        let badClock = SyncFillSmooth.step(shown: 0.4, sample: 0.1, dt: .nan, primed: true)
        XCTAssertEqual(badClock.shown, 0.4)
        let rewind = SyncFillSmooth.step(shown: 0.4, sample: 0.1, dt: -0.01, primed: true)
        XCTAssertEqual(rewind.shown, 0.4); let blendDt = 0.08; let alpha = 1 - exp(-blendDt / SyncFillSmooth.seconds)
        let blended = SyncFillSmooth.step(shown: 0.1, sample: 0.4, dt: blendDt, primed: true)
        XCTAssertEqual(blended.shown, 0.1 + (0.4 - 0.1) * alpha, accuracy: 1e-12); XCTAssertTrue(blended.primed)
        let settled = SyncFillSmooth.step(shown: 0.1, sample: 0.4, dt: SyncFillSmooth.seconds * 40, primed: true)
        XCTAssertEqual(settled.shown, 0.1, accuracy: 1e-9)
        let afterClick = SyncFillSmooth.step(shown: 0.20, sample: 0.05, dt: 0.4, primed: true)
        XCTAssertEqual(afterClick.shown, 0.20, accuracy: 1e-9)

        let state = SyncFillSmoothState(); XCTAssertEqual(state.push(.nan, now: 1), 0)
        XCTAssertEqual(state.push(0.5, now: .nan), 0.5); XCTAssertEqual(state.push(0.5, now: 2), 0.5)
        let moved = state.push(0.2, now: 2 + 0.05); let alphaShort = 1 - exp(-0.05 / SyncFillSmooth.seconds)
        XCTAssertEqual(moved, 0.5 + (0.2 - 0.5) * alphaShort, accuracy: 1e-12)
        XCTAssertEqual(state.push(0.0, now: 2), moved, accuracy: 1e-12); let store = VUMeterStore()
        XCTAssertEqual(store.delayFramesSnapshot(), .idle)
        store.publishDelayFrames(DelayFrameSnap(dspOn: true, tapFrames: 12, compareFrames: 4, multiplier: 1))
        XCTAssertEqual(store.delayFramesSnapshot().tapFrames, 12)
        XCTAssertEqual(store.delayFramesSnapshot().compareFrames, 4); store.reset()
        XCTAssertEqual(store.delayFramesSnapshot(), .idle)
        let verts = FillBarMesh.triangles(
            lanes: [FillBarLane(
                fill: 0.5,
                peak: 1,
                showWait: false,
                fillColor: FillBarMesh.teal,
                waitColor: .init(0, 0, 0, 0),
                marker: FillBarMesh.ink
            )],
            bounds: CGSize(width: 100, height: 10),
            scale: 2
        )
        XCTAssertGreaterThanOrEqual(verts.count, 6); XCTAssertEqual(verts.count % 6, 0)
    }

    func testFillBarAndSpectrumPaintFrameHertzFollowTheScreen() {
        XCTAssertEqual(FillBarMesh.maxFrameHertz, 30)
        XCTAssertEqual(FillBarMesh.maxFrameHertz, SessionChromeCadence.fillBarHertz)
        XCTAssertEqual(FillBarMesh.preferredFrameHertz(screenMaximum: 60), 30)
        XCTAssertEqual(FillBarMesh.preferredFrameHertz(screenMaximum: 120), 30)
        XCTAssertEqual(FillBarMesh.preferredFrameHertz(screenMaximum: 144), 30)
        XCTAssertEqual(FillBarMesh.preferredFrameHertz(screenMaximum: 0), 30)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120), 120)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 60), 60)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 120), 120)
        XCTAssertEqual(SpectrumPumpCadence.tapVU.hertz, 120)
        XCTAssertEqual(DisplayPaintRate.title, "VU and spectrum refresh")
        XCTAssertTrue(DisplayPaintRate.help.contains("VU meters"))
        XCTAssertTrue(DisplayPaintRate.help.contains("spectrum"))
        XCTAssertEqual(DisplayPaintRate.allCases.map(\.pickerLabel), ["Auto", "30", "60", "120"])
        XCTAssertEqual(DisplayPaintRate.allCases.map(\.id), DisplayPaintRate.allCases)
        let paintKey = DisplayPaintRateStore.defaultsKey
        let priorPaint = UserDefaults.standard.object(forKey: paintKey)
        defer {
            if let priorPaint {
                UserDefaults.standard.set(priorPaint, forKey: paintKey)
            } else {
                UserDefaults.standard.removeObject(forKey: paintKey)
            }
        }
        for rate in DisplayPaintRate.allCases {
            DisplayPaintRateStore.choice = rate
            XCTAssertEqual(DisplayPaintRateStore.choice, rate)
        }
        XCTAssertEqual(DisplayPaintRate.resolved(nil), .auto)
        XCTAssertEqual(DisplayPaintRate.resolved(30), .hz30)
        XCTAssertEqual(DisplayPaintRate.resolved(15), .auto)
        XCTAssertTrue(DisplayPaintRate.hz30.isEnabled(screenMaximum: 59))
        XCTAssertFalse(DisplayPaintRate.hz60.isEnabled(screenMaximum: 59))
        XCTAssertTrue(DisplayPaintRate.hz60.isEnabled(screenMaximum: 60))
        XCTAssertFalse(DisplayPaintRate.hz120.isEnabled(screenMaximum: 90))
        XCTAssertTrue(DisplayPaintRate.hz120.isEnabled(screenMaximum: 120))
        XCTAssertTrue(DisplayPaintRate.auto.isEnabled(screenMaximum: 0))
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 144, choice: .hz30), 30)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 144, choice: .hz60), 60)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 60, choice: .hz120), 60)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120, choice: .hz30), 30)
        XCTAssertEqual(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 144, choice: .auto), 120)
    }

    func testChevronSymbolEveryExpandedBranch() {
        XCTAssertEqual(DashboardChevron.symbol(expanded: false), "chevron.right")
        XCTAssertEqual(DashboardChevron.symbol(expanded: true), "chevron.down")
        XCTAssertNotEqual(DashboardChevron.symbol(expanded: false), DashboardChevron.symbol(expanded: true))
    }

    static func shownClipGap(expanded: Bool, gap: CGFloat) -> CGFloat {
        guard expanded, gap.isFinite, gap > 0 else { return 0 }
        return gap
    }
}
