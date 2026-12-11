import AppKit
@testable import Quantap
import Testing

@MainActor
struct LiveScrollTests {
    @Test func orphanLiveStartDoesNotFreeze() {
        var gate = LiveScrollGate(); gate.handle(.liveWillStart, now: 0)
        #expect(!(gate.isFrozen), "list autoscroll / leftover willStart must not stick chrome")
        gate.handle(.liveDidScroll, now: 0.01); #expect(!(gate.isFrozen))
    }

    @Test func programmaticScrollDoesNotOpenLiveSession() {
        var gate = LiveScrollGate(); gate.handle(.beginProgrammatic, now: 0)
        gate.handle(.liveWillStart, now: 0); #expect(!(gate.isFrozen))
        gate.handle(.endProgrammatic, now: 0); gate.handle(.liveWillStart, now: 0.01)
        #expect(!(gate.isFrozen), "clip.scroll willStart without a user gesture is ignored")
    }

    @Test func wheelThenLiveStartFreezesUntilDidEnd() {
        var gate = LiveScrollGate(); gate.handle(.wheelBegan, now: 0)
        #expect(gate.isFrozen); #expect(gate.pausesPaint)
        gate.handle(.liveWillStart, now: 0); gate.handle(.wheelEnded, now: 0.05)
        #expect(gate.isFrozen, "bounce / momentum keeps freeze via live session")
        gate.handle(.liveDidScroll, now: 0.1); #expect(gate.isFrozen)
        gate.handle(.liveDidEnd, now: 0.2); #expect(!(gate.isFrozen))
    }

    @Test func autoscrollWillStartAfterTextSelectDoesNotStick() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        #expect(gate.isFrozen); gate.handle(.liveWillStart, now: 0.05); gate.handle(.pointerUp, now: 0.2)
        #expect(!(gate.isFrozen), "selection autoscroll willStart has no didEnd")
        gate.handle(.liveWillStart, now: 0.21); #expect(!(gate.isFrozen))
    }

    @Test func controlClickDoesNotFreeze() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.control), now: 0)
        #expect(!(gate.isFrozen), "hop-card resize must still layout")
        #expect(gate.pausesPaint, "120 Hz hop VU on .default skips TAP during a picker press")
        #expect(!(gate.needsIdleWatchdog)); gate.handle(.pointerUp, now: 0.05)
        #expect(!(gate.isFrozen)); #expect(!(gate.pausesPaint))
    }

    @Test func trackChangeFreezesLayoutAndPaintUntilEnded() {
        var gate = LiveScrollGate(); gate.handle(.trackChangeBegan, now: 0)
        #expect(gate.isFrozen, "playerInfo title rewrite must not layout under TAP IO")
        #expect(gate.pausesPaint); #expect(gate.needsIdleWatchdog)
        gate.handle(.trackChangeEnded, now: LiveScrollGate.trackChangeFreezeSeconds); #expect(!(gate.isFrozen))
        #expect(!(gate.pausesPaint))
        #expect(abs((LiveScrollGate.trackChangeFreezeSeconds) - 0.22) <= 0.001)
        gate.handle(.trackChangeBegan, now: 1); gate.handle(.resign, now: 1.1)
        #expect(!(gate.isFrozen), "resign must clear track-change freeze")
    }

    @Test func menuStaysFrozenAfterTheMouseUp() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        gate.handle(.menuBegan, now: 0.02); gate.handle(.pointerUp, now: 0.05)
        #expect(gate.isFrozen); #expect(gate.pausesPaint)
        gate.handle(.watchdog, now: 5); #expect(gate.isFrozen, "a context menu outlives the click")
        gate.handle(.menuEnded, now: 5.1); #expect(!(gate.isFrozen))
        #expect(!(gate.pausesPaint)); gate.handle(.menuBegan, now: 6)
        gate.handle(.resign, now: 6.1); #expect(!(gate.isFrozen))
    }

    @Test func everyPointerKindPausesPaintAndOnlyControlKeepsLayout() {
        for kind in LiveScrollGate.Pointer.allCases {
            var gate = LiveScrollGate(); gate.handle(.pointerDown(kind), now: 0)
            #expect(gate.pausesPaint, "\(kind)"); #expect(gate.isFrozen == (kind != .control), "\(kind)")
            gate.handle(.pointerUp, now: 0.1); #expect(!(gate.pausesPaint), "\(kind)")
            #expect(!(gate.isFrozen), "\(kind)")
        }
        #expect(LiveScrollGate.Pointer.allCases == [.textOrChrome, .scroller, .control])
    }

    @Test func controlAbandonedAndResignThawPaint() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.control), now: 0)
        gate.handle(.pointerAbandoned, now: 0.2); #expect(!(gate.pausesPaint))
        #expect(!(gate.isFrozen)); gate.handle(.pointerDown(.control), now: 0.3)
        gate.handle(.resign, now: 1); #expect(!(gate.pausesPaint)); #expect(!(gate.isFrozen))
    }

    @Test func watchdogDoesNotClearControlPaintPause() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.control), now: 0)
        gate.handle(.watchdog, now: 5); #expect(gate.pausesPaint)
        #expect(!(gate.isFrozen)); gate.handle(.pointerUp, now: 5.1); #expect(!(gate.pausesPaint))
    }

    @Test func scrollerThumbOpensLiveSession() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.scroller), now: 0)
        #expect(gate.isFrozen); gate.handle(.liveWillStart, now: 0.01)
        gate.handle(.pointerUp, now: 0.2); #expect(gate.isFrozen, "thumb drag live session lasts until didEnd")
        gate.handle(.liveDidEnd, now: 0.3); #expect(!(gate.isFrozen))
    }

    @Test func watchdogEndsLiveSessionWithoutDidEnd() {
        var gate = LiveScrollGate(); gate.handle(.wheelBegan, now: 0)
        gate.handle(.liveWillStart, now: 0); gate.handle(.wheelEnded, now: 0.02)
        #expect(gate.isFrozen); gate.handle(.watchdog, now: 0.1)
        #expect(gate.isFrozen, "idle timeout not reached")
        gate.handle(.watchdog, now: 0.02 + LiveScrollGate.liveIdleTimeout); #expect(!(gate.isFrozen))
    }

    @Test func watchdogDoesNotEndTextSelection() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        gate.handle(.watchdog, now: 5); #expect(gate.isFrozen)
        gate.handle(.pointerUp, now: 5.1); #expect(!(gate.isFrozen))
    }

    @Test func pointerAbandonedClearsFreezeAfterMissedMouseUp() {
        var gate = LiveScrollGate(); gate.handle(.pointerDown(.textOrChrome), now: 0)
        #expect(gate.isFrozen); gate.handle(.pointerAbandoned, now: 0.2)
        #expect(!(gate.isFrozen), "USB/sheet/syncEngine can swallow mouse-up; abandoned must thaw")
    }

    @Test func resignClearsStuckFreeze() {
        var gate = LiveScrollGate(); gate.handle(.wheelBegan, now: 0)
        gate.handle(.liveWillStart, now: 0); gate.handle(.resign, now: 1); #expect(!(gate.isFrozen))
    }

    @Test func dSPToggleIsAControlAndDoesNotLookLikeTextSelection() {
        let button = NSButton(title: "DSP", target: nil, action: nil)
        #expect(LiveScrollHit.pointerKind(button) == .control)
        let segment = NSSegmentedControl(labels: ["Software", "USB"], trackingMode: .selectOne, target: nil, action: nil)
        #expect(LiveScrollHit.pointerKind(segment) == .control, "Software/USB picker must not start a text-select freeze")
        let text = NSTextView(frame: NSRect(x: 0, y: 0, width: 80, height: 20)); text.string = "Source Out"
        #expect(LiveScrollHit.pointerKind(text) == .textOrChrome)
        let titleButton = NSButton(title: "Outputs", target: nil, action: nil)
        let label = NSTextField(labelWithString: "Outputs"); titleButton.addSubview(label)
        #expect(LiveScrollHit.pointerKind(label) == .control, "a click on a title inside a button must not freeze layout")
        #expect(LiveScrollHit.isTextSelection(label), "dragging that title is text selection and must freeze")
        var selecting = LiveScrollGate(); selecting.handle(.pointerDown(.control), now: 0)
        #expect(!(selecting.isFrozen)); selecting.handle(.pointerDown(.textOrChrome), now: 0.05)
        #expect(selecting.isFrozen, "text drag stops session policy on the UI run loop")
        let scroller = NSScroller(frame: NSRect(x: 0, y: 0, width: 15, height: 80))
        #expect(LiveScrollHit.pointerKind(scroller) == .scroller)
    }

    @Test func hoverTrackingDoesNotStealClicks() {
        let view = HoverTrackingNSView(frame: NSRect(x: 0, y: 0, width: 80, height: 40))
        #expect(view.hitTest(NSPoint(x: 40, y: 20)) == nil)
    }

    @Test func clipOriginStaysPutWhenDocumentGrowsFromTop() {
        #expect(DashboardScrollLayout.clipOriginY(current: 0, documentHeight: 2_000, viewport: 800) == 0)
    }

    @Test func clipOriginClampsWhenDocumentShrinks() {
        #expect(DashboardScrollLayout.clipOriginY(current: 1_400, documentHeight: 1_600, viewport: 800) == 800)
    }

    @Test func shortDocumentPinsClipToTop() {
        #expect(DashboardScrollLayout.clipOriginY(current: 40, documentHeight: 500, viewport: 800) == 0)
    }

    @Test func heightChangeDurationIsAShortEase() {
        #expect(DashboardScrollLayout.heightChangeDuration > 0.1)
        #expect(DashboardScrollLayout.heightChangeDuration < 0.4)
    }

    @Test func prepareSlackGrowsHostAndKeepsClipOrigin() {
        DashboardScrollLayout.resetForTests()
        defer { DashboardScrollLayout.resetForTests() }
        let content: CGFloat = 1_600; #expect(DashboardScrollLayout.hostHeight(content: content) == 1_600)
        #expect(DashboardScrollLayout.hostHeight(content: 0) == 1); DashboardScrollLayout.prepareHeightChange()
        #expect(DashboardScrollLayout.hostHeight(content: content) == 1_600 + DashboardScrollLayout.expandSlack)
        #expect(DashboardScrollLayout.clipOriginY(
            current: 200,
            documentHeight: DashboardScrollLayout.hostHeight(content: content),
            viewport: 800
        ) == 200)
        #expect(DashboardScrollLayout.clipOriginY(
            current: 0,
            documentHeight: DashboardScrollLayout.hostHeight(content: content),
            viewport: 800
        ) == 0)
    }

    @Test func prepareHeightChangeInvokesApplySize() {
        DashboardScrollLayout.resetForTests()
        defer { DashboardScrollLayout.resetForTests() }
        var calls = 0
        DashboardScrollLayout.applySize = { calls += 1 }
        DashboardScrollLayout.prepareHeightChange(); #expect(calls == 1)
        #expect(DashboardScrollLayout.hostSlack == DashboardScrollLayout.expandSlack)
    }

    @Test func clipRevealEveryExpandedAndGapBranch() {
        let gaps: [CGFloat] = [0, 0.001, 0.25, 12, 10_000, -0.001, -4, .nan, .infinity, -.infinity]
        let open = DashboardClipReveal.Layout(
            topGap: 12,
            bottomGap: 10,
            locksHeight: false,
            opacity: 1,
            allowsHitTesting: true,
            accessibilityHidden: false
        )
        #expect(DashboardClipReveal.layout(expanded: true, gap: 12, bottomGap: 10) == open)
        #expect(open.height == nil)
        let shut = DashboardClipReveal.Layout(
            topGap: 0,
            bottomGap: 0,
            locksHeight: true,
            opacity: 0,
            allowsHitTesting: false,
            accessibilityHidden: true
        )
        #expect(DashboardClipReveal.layout(expanded: false, gap: 12, bottomGap: 10) == shut)
        #expect(shut.height == 0)
        #expect(DashboardClipReveal.layout(expanded: true, gap: 8) == DashboardClipReveal.Layout(
            topGap: 8,
            bottomGap: 0,
            locksHeight: false,
            opacity: 1,
            allowsHitTesting: true,
            accessibilityHidden: false
        ), "bottom gap defaults to zero")
        for expanded in [false, true] {
            for gap in gaps {
                for bottom in gaps {
                    let layout = DashboardClipReveal.layout(expanded: expanded, gap: gap, bottomGap: bottom)
                    #expect(layout.topGap == Self.shownClipGap(expanded: expanded, gap: gap), "top expanded=\(expanded) gap=\(gap)")
                    #expect(layout.bottomGap == Self.shownClipGap(expanded: expanded, gap: bottom), "bottom expanded=\(expanded) gap=\(bottom)")
                    #expect(layout.locksHeight == !expanded); #expect(layout.opacity == (expanded ? 1 : 0))
                    #expect(layout.allowsHitTesting == expanded)
                    #expect(layout.accessibilityHidden == !expanded)
                    if expanded {
                        #expect(layout.height == nil)
                    } else {
                        #expect(layout.height == 0)
                    }
                }
            }
        }
    }

    @Test func delayFillTracksTapFramesAndSyncTarget() {
        #expect(DelayFillPaint.fraction(frames: 0, multiplier: 4, taps: 1_000) == 0)
        #expect(DelayFillPaint.fraction(frames: 100, multiplier: 4, taps: 1_000) == 0.4)
        #expect(DelayFillPaint.fraction(frames: 500, multiplier: 4, taps: 1_000) == 1)
        #expect(DelayFillPaint.fraction(frames: -3, multiplier: 2, taps: 0) == 0)
        #expect(DelayFillPaint.syncFill(seconds: 0.05, target: 0.2) == 0.25)
        #expect(DelayFillPaint.syncFill(seconds: 1, target: 0.2) == 1)
        #expect(DelayFillPaint.syncFill(seconds: .nan, target: 0.2) == 0)
        #expect(DelayFillPaint.syncFill(seconds: 0.1, target: 0) == 0)
        #expect(SyncFillSmooth.seconds == 0.80)
        let idle = SyncFillSmooth.step(shown: 0.2, sample: .nan, dt: 0.01, primed: false)
        #expect(idle.shown == 0.2); #expect(!(idle.primed))
        let held = SyncFillSmooth.step(shown: 0.2, sample: .infinity, dt: 0.01, primed: true)
        #expect(held.shown == 0.2); #expect(held.primed)
        let start = SyncFillSmooth.step(shown: 9, sample: -0.4, dt: 1, primed: false); #expect(start.shown == 0)
        #expect(start.primed); let open = SyncFillSmooth.step(shown: 0, sample: 0.4, dt: 0, primed: false)
        #expect(open.shown == 0.4); let stuck = SyncFillSmooth.step(shown: 0.4, sample: 0.1, dt: 0, primed: true)
        #expect(stuck.shown == 0.4)
        let badClock = SyncFillSmooth.step(shown: 0.4, sample: 0.1, dt: .nan, primed: true)
        #expect(badClock.shown == 0.4)
        let rewind = SyncFillSmooth.step(shown: 0.4, sample: 0.1, dt: -0.01, primed: true)
        #expect(rewind.shown == 0.4); let blendDt = 0.08; let alpha = 1 - exp(-blendDt / SyncFillSmooth.seconds)
        let blended = SyncFillSmooth.step(shown: 0.1, sample: 0.4, dt: blendDt, primed: true)
        #expect(abs((blended.shown) - (0.1 + (0.4 - 0.1) * alpha)) <= 1e-12); #expect(blended.primed)
        let settled = SyncFillSmooth.step(shown: 0.1, sample: 0.4, dt: SyncFillSmooth.seconds * 40, primed: true)
        #expect(abs((settled.shown) - 0.1) <= 1e-9)
        let afterClick = SyncFillSmooth.step(shown: 0.20, sample: 0.05, dt: 0.4, primed: true)
        #expect(abs((afterClick.shown) - 0.20) <= 1e-9)

        let state = SyncFillSmoothState(); #expect(state.push(.nan, now: 1) == 0)
        #expect(state.push(0.5, now: .nan) == 0.5); #expect(state.push(0.5, now: 2) == 0.5)
        let moved = state.push(0.2, now: 2 + 0.05); let alphaShort = 1 - exp(-0.05 / SyncFillSmooth.seconds)
        #expect(abs(moved - (0.5 + (0.2 - 0.5) * alphaShort)) <= 1e-12)
        #expect(abs((state.push(0.0, now: 2)) - moved) <= 1e-12); let store = VUMeterStore()
        #expect(store.delayFramesSnapshot() == .idle)
        store.publishDelayFrames(DelayFrameSnap(dspOn: true, tapFrames: 12, compareFrames: 4, multiplier: 1))
        #expect(store.delayFramesSnapshot().tapFrames == 12)
        #expect(store.delayFramesSnapshot().compareFrames == 4); store.reset()
        #expect(store.delayFramesSnapshot() == .idle)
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
        #expect(verts.count >= 6); #expect(verts.count % 6 == 0)
    }

    @Test func fillBarAndSpectrumPaintFrameHertzFollowTheScreen() {
        #expect(FillBarMesh.maxFrameHertz == 30)
        #expect(FillBarMesh.maxFrameHertz == SessionChromeCadence.fillBarHertz)
        #expect(FillBarMesh.preferredFrameHertz(screenMaximum: 60) == 30)
        #expect(FillBarMesh.preferredFrameHertz(screenMaximum: 120) == 30)
        #expect(FillBarMesh.preferredFrameHertz(screenMaximum: 144) == 30)
        #expect(FillBarMesh.preferredFrameHertz(screenMaximum: 0) == 30)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120) == 120)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 60) == 60)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 120) == 120)
        #expect(SpectrumPumpCadence.tapVU.hertz == 120)
        #expect(DisplayPaintRate.title == "VU and spectrum refresh")
        #expect(DisplayPaintRate.help.contains("VU meters"))
        #expect(DisplayPaintRate.help.contains("spectrum"))
        #expect(DisplayPaintRate.allCases.map(\.pickerLabel) == ["Auto", "30", "60", "120"])
        #expect(DisplayPaintRate.allCases.map(\.id) == DisplayPaintRate.allCases)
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
            #expect(DisplayPaintRateStore.choice == rate)
        }
        #expect(DisplayPaintRate.resolved(nil) == .auto)
        #expect(DisplayPaintRate.resolved(30) == .hz30)
        #expect(DisplayPaintRate.resolved(15) == .auto)
        #expect(DisplayPaintRate.hz30.isEnabled(screenMaximum: 59))
        #expect(!(DisplayPaintRate.hz60.isEnabled(screenMaximum: 59)))
        #expect(DisplayPaintRate.hz60.isEnabled(screenMaximum: 60))
        #expect(!(DisplayPaintRate.hz120.isEnabled(screenMaximum: 90)))
        #expect(DisplayPaintRate.hz120.isEnabled(screenMaximum: 120))
        #expect(DisplayPaintRate.auto.isEnabled(screenMaximum: 0))
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 144, choice: .hz30) == 30)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 144, choice: .hz60) == 60)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 60, choice: .hz120) == 60)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 120, choice: .hz30) == 30)
        #expect(SpectrumPlotPaint.preferredFrameHertz(screenMaximum: 144, choice: .auto) == 120)
    }

    @Test func chevronSymbolEveryExpandedBranch() {
        #expect(DashboardChevron.symbol(expanded: false) == "chevron.right")
        #expect(DashboardChevron.symbol(expanded: true) == "chevron.down")
        #expect(DashboardChevron.symbol(expanded: false) != DashboardChevron.symbol(expanded: true))
    }

    static func shownClipGap(expanded: Bool, gap: CGFloat) -> CGFloat {
        guard expanded, gap.isFinite, gap > 0 else { return 0 }
        return gap
    }
}
