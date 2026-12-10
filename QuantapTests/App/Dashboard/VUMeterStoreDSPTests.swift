@testable import Quantap
import SwiftUI
import XCTest

extension VUMeterStoreTests {
    func testHiddenVUDotIsOffAtZeroAndSilence() {
        XCTAssertEqual(VUHiddenDot.tone(left: 0, right: 0), .off)
        XCTAssertEqual(VUHiddenDot.tone(left: VUMeterGPUMesh.meterSilence, right: 0), .off)
        XCTAssertEqual(VUHiddenDot.tone(left: .nan, right: -.infinity), .off)
        XCTAssertEqual(VUHiddenDot.tone(left: -1, right: -0.5), .off)
        XCTAssertEqual(VUHiddenDot.tone(left: .infinity, right: 0), .off)
    }

    func testHiddenVUDotTakesTheMeterToneOfTheHotterChannel() {
        let levels: [Float] = [0.0001, 0.001, 0.01, 0.1, 0.25, 0.49, 0.5, 0.51, 0.8, 0.8912, 0.8913, 0.9, 1]
        for level in levels {
            let meter = VUMeterGPUTone.tone(db: LevelMeterScale.db(from: level))
            XCTAssertEqual(VUHiddenDot.tone(left: level, right: 0), .lit(meter), "L \(level)")
            XCTAssertEqual(VUHiddenDot.tone(left: 0, right: level), .lit(meter), "R \(level)")
        }
        // −6 / −1 dBFS boundaries are the bar's own thresholds.
        XCTAssertEqual(VUHiddenDot.tone(left: 0.1, right: 0), .lit(.green))
        XCTAssertEqual(VUHiddenDot.tone(left: 0.6, right: 0), .lit(.orange))
        XCTAssertEqual(VUHiddenDot.tone(left: 0.95, right: 0), .lit(.red))
        XCTAssertEqual(VUHiddenDot.tone(left: 0.1, right: 0.95), .lit(.red))
        XCTAssertEqual(VUHiddenDot.tone(left: 0.6, right: 0.1), .lit(.orange))
    }

    func testHiddenVUDotColourIsTheBarColour() {
        XCTAssertEqual(VUMeterGPUTone.green.systemColor, .systemGreen)
        XCTAssertEqual(VUMeterGPUTone.orange.systemColor, .systemOrange)
        XCTAssertEqual(VUMeterGPUTone.red.systemColor, .systemRed)
        let layer = VUHiddenDotLayer()
        XCTAssertEqual(layer.opacity, 0)
        layer.apply(.lit(.orange))
        XCTAssertEqual(layer.shown, .lit(.orange))
        XCTAssertEqual(layer.opacity, VUHiddenDot.litOpacity)
        XCTAssertEqual(layer.backgroundColor, NSColor.systemOrange.cgColor)
        layer.apply(.off)
        XCTAssertEqual(layer.shown, .off)
        XCTAssertEqual(layer.opacity, 0)
    }

    @MainActor
    func testHiddenVUDotShowsOnTheHiddenCardInTheMeterColour() throws {
        let session = StreamSession(preview: .streaming)
        let status = StageStatusView(session: session)
        for meterHidden in [false, true] {
            session.hopCards.hiddenStageMeters = meterHidden ? [.tap] : []
            session.hopCards.collapsedHopCards = []
            XCTAssertEqual(status.stageMeterDot(.tap) != nil, meterHidden, "card shown: dot only while VU hidden")
            session.hopCards.collapsedHopCards = [.tap]
            XCTAssertNotNil(status.stageMeterDot(.tap), "card hidden, VU \(meterHidden ? "hidden" : "shown")")
        }
        session.hopCards.hiddenStageMeters = []
        session.hopCards.collapsedHopCards = []

        for metersOn in [true, false] {
            for (level, tone) in [(Float(0), nil), (0.1, VUMeterGPUTone.green), (0.6, .orange), (0.95, .red)] {
                XCTAssertEqual(VUHiddenDot.tone(left: level, right: 0), tone.map { .lit($0) } ?? .off)
                let card = StageCard(
                    title: "Source",
                    systemImage: DashboardSymbol.tap,
                    status: "Idle",
                    statusColor: .gray,
                    format: nil,
                    metersOn: metersOn,
                    onToggleMeters: {},
                    meterDot: AnyView(VUDotFixture(tone: VUHiddenDot.tone(left: level, right: 0))),
                    collapsed: true,
                    onToggleCollapsed: {}
                )
                let counts = try Self.toneInk(card)
                for other in VUMeterGPUTone.allCases {
                    let label = "VU \(metersOn ? "shown" : "hidden"), level \(level), \(other)"
                    if other == tone {
                        XCTAssertGreaterThanOrEqual(counts[other, default: 0], 8, label)
                    } else {
                        XCTAssertEqual(counts[other, default: 0], 0, label)
                    }
                }
            }
        }
    }

    /// Pixels of each meter tone in a hidden-card render.
    @MainActor
    static func toneInk(_ card: StageCard) throws -> [VUMeterGPUTone: Int] {
        let sized = card.frame(width: HopCardSlice.width, height: MusicCardArtChrome.siblingCardHeight)
        let host = NSHostingView(rootView: sized)
        let size = NSSize(width: HopCardSlice.width, height: MusicCardArtChrome.siblingCardHeight)
        let window = NSWindow(
            contentRect: NSRect(origin: .zero, size: size),
            styleMask: [.borderless], backing: .buffered, defer: false
        )
        window.isReleasedWhenClosed = false
        window.appearance = NSAppearance(named: .darkAqua)
        window.contentView = host
        host.frame = NSRect(origin: .zero, size: size)
        host.layoutSubtreeIfNeeded()
        host.display()
        let rep = try XCTUnwrap(host.bitmapImageRepForCachingDisplay(in: host.bounds))
        host.cacheDisplay(in: host.bounds, to: rep)
        window.close()
        let targets: [(VUMeterGPUTone, NSColor)] = [
            (.green, NSColor.systemGreen.usingColorSpace(.deviceRGB) ?? .systemGreen),
            (.orange, NSColor.systemOrange.usingColorSpace(.deviceRGB) ?? .systemOrange),
            (.red, NSColor.systemRed.usingColorSpace(.deviceRGB) ?? .systemRed),
        ]
        var counts: [VUMeterGPUTone: Int] = [:]
        for y in 0..<rep.pixelsHigh {
            for x in 0..<rep.pixelsWide {
                guard let c = rep.colorAt(x: x, y: y)?.usingColorSpace(.deviceRGB), c.alphaComponent > 0.55 else { continue }
                let (r, g, b) = (c.redComponent, c.greenComponent, c.blueComponent)
                // Skip near-grey / near-white status circles and chrome.
                let spread = max(r, g, b) - min(r, g, b)
                guard spread > 0.12 else { continue }
                var best: VUMeterGPUTone?
                var bestDist = 0.55
                for (tone, t) in targets {
                    let d = abs(r - t.redComponent) + abs(g - t.greenComponent) + abs(b - t.blueComponent)
                    if d < bestDist { bestDist = d; best = tone }
                }
                if let best { counts[best, default: 0] += 1 }
            }
        }
        return counts
    }

    /// One live-route meter tick: Source→Sink tap + DSP peaks through the C++ gather into the store.
    private func gatherDSPTick(
        _ store: VUMeterStore,
        tap: Float,
        dsp: Float,
        dspOn: Bool
    ) {
        var tick = QuantapVUMeterGatherTickIn()
        tick.store = store.cpp
        tick.rawTapL = tap
        tick.rawTapR = tap
        tick.dspPeakL = dsp
        tick.dspPeakR = dsp
        tick.dspOn = dspOn ? 1 : 0
        quantap_vu_meter_gather_tick(&tick)
    }

    func testLiveDSPLaneShowsTheDSPOutputAndClearsWhenOff() {
        let store = VUMeterStore()
        let rows: [(tap: Float, dsp: Float, on: Bool, want: Float)] = [
            (0.2, 0.6, true, 0.6),
            (0.6, 0.2, true, 0.2),
            (0, 0, true, 0),
            (0.3, 0, true, 0),
            (0.99, 0.5, true, 0.5),
            (0.5, 1.0, true, 1.0),
            (0.5, 1.4, true, 1.4),
            (0.5, .nan, true, 0),
            (.nan, 0.5, true, 0.5),
            (0.5, .infinity, true, 0),
            (0.5, -.infinity, true, 0),
            (-0.5, -0.1, true, 0),
            (0.4, 0.9, false, 0),
            (0.4, 0.9, true, 0.9),
        ]
        for row in rows {
            gatherDSPTick(store, tap: row.tap, dsp: row.dsp, dspOn: row.on)
            let frame = store.takeDisplayFrame()
            XCTAssertEqual(frame.dsp.l, row.want, "\(row)")
            XCTAssertEqual(frame.dsp.r, row.want, "\(row)")
            if row.tap.isFinite {
                XCTAssertEqual(frame.tap.l, row.tap, "\(row)")
            }
        }
    }

    /// 120 Hz meter ticks read by 60 and 120 Hz displays: the DSP spike reaches both, and the
    /// ballistics (real dt) end on the same level and hold.
    func testLiveDSPLaneBallisticsMatchAt60And120Hz() {
        let ticks: [(tap: Float, dsp: Float)] = Array(repeating: (0.1, 0.3), count: 24)
            + [(0.1, 0.95)]
            + Array(repeating: (0.1, 0), count: 47)
            + Array(repeating: (0.0, 0), count: 480)
        var results: [Double: (seen: Float, channel: QuantapLiveMeterChannel)] = [:]
        for displayHz in [60.0, 120.0] {
            let store = VUMeterStore()
            let perFrame = Int(120 / displayHz)
            var channel = QuantapLiveMeterChannel()
            var seen: Float = 0
            var now = 0.0
            for start in stride(from: 0, to: ticks.count, by: perFrame) {
                for tick in ticks[start..<min(start + perFrame, ticks.count)] {
                    gatherDSPTick(store, tap: tick.tap, dsp: tick.dsp, dspOn: true)
                }
                let frame = store.takeDisplayFrame()
                seen = max(seen, frame.dsp.l)
                now += 1 / displayHz
                VUMeterGPUMesh.ballisticsStep(&channel, instant: frame.dsp.l, dt: 1 / displayHz, now: now)
            }
            results[displayHz] = (seen, channel)
        }
        let slow = try? XCTUnwrap(results[60])
        let fast = try? XCTUnwrap(results[120])
        XCTAssertEqual(slow?.seen, 0.95)
        XCTAssertEqual(fast?.seen, 0.95)
        XCTAssertEqual(slow?.channel.level ?? -1, fast?.channel.level ?? 1, accuracy: 1e-3)
        XCTAssertEqual(slow?.channel.hold ?? -1, fast?.channel.hold ?? 1, accuracy: 1e-3)
    }
}
