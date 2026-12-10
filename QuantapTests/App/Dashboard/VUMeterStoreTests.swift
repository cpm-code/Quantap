@testable import Quantap
import SwiftUI
import XCTest

final class VUMeterStoreTests: XCTestCase {
    func testVUMeterGPUBarsStayOffTheMeterQueue() {
        XCTAssertEqual(VUMeterGPUTone.allCases, [.green, .orange, .red])
        XCTAssertEqual(VUMeterGPUTone.green.rawValue, 0)
        XCTAssertEqual(VUMeterGPUTone.orange.rawValue, 1)
        XCTAssertEqual(VUMeterGPUTone.red.rawValue, 2)
        XCTAssertEqual(VUMeterGPUTone.tone(db: -24), .green)
        XCTAssertEqual(VUMeterGPUTone.tone(db: -6), .green)
        XCTAssertEqual(VUMeterGPUTone.tone(db: -5.999), .orange)
        XCTAssertEqual(VUMeterGPUTone.tone(db: -1), .orange)
        XCTAssertEqual(VUMeterGPUTone.tone(db: -0.999), .red)
        XCTAssertEqual(VUMeterGPUTone.tone(db: 0), .red)
        XCTAssertEqual(VUMeterGPUTone.tone(db: .nan), .green)
        XCTAssertEqual(VUMeterGPUTone.tone(db: .infinity), .green)
        XCTAssertEqual(VUMeterGPUTone.tone(db: -.infinity), .green)
        XCTAssertEqual(VUMeterGPUTone.red.peakColor, VUMeterGPUTone.red.color)
        XCTAssertNotEqual(VUMeterGPUTone.green.peakColor, VUMeterGPUTone.green.color)
        XCTAssertNotEqual(VUMeterGPUTone.orange.peakColor, VUMeterGPUTone.orange.color)
        XCTAssertEqual(VUMeterGPUMesh.minDB, -60)
        XCTAssertEqual(VUMeterGPUMesh.db(from: 0), -.infinity)
        XCTAssertEqual(VUMeterGPUMesh.db(from: 1), 0, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: 0), 1, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: -60), 0, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: .nan), 0, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: 6), 1, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fillWidth(level: 0, trackWidth: 100), 3, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fillWidth(level: 1, trackWidth: 100), 100, accuracy: 1e-6)
        XCTAssertEqual(VUMeterGPUMesh.fillWidth(level: 0.031622776, trackWidth: 100), 50, accuracy: 0.02)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: -30), 0.5, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: -12, floor: -12), 0, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: -6, floor: -12), 0.5, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: 0, floor: -12), 1, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: -60, floor: -12), 0, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.db(from: 1), 0, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.db(from: 0.5), -6.020599913279624, accuracy: 1e-5)
        XCTAssertEqual(VUMeterGPUMesh.db(from: 0), -.infinity)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: 0, floor: 0, ceiling: 0), 0, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.fraction(db: .nan, floor: -70, ceiling: -16), 0, accuracy: 1e-9)
        XCTAssertEqual(MeterScalePreset.allCases.map(\.menuTitle), ["Peak −60", "24-bit −144", "K-14", "LUFS −16"])
        let names = MeterScalePreset.allCases.map(\.persistName)
        for gone in ["k20", "k12", "dorrough", "bbc", "nordic"] {
            XCTAssertFalse(names.contains(gone), gone)
        }
        for preset in MeterScalePreset.allCases {
            XCTAssertLessThan(preset.floor, preset.ceiling, preset.menuTitle)
            XCTAssertEqual(
                VUMeterGPUMesh.fraction(db: preset.floor, floor: preset.floor, ceiling: preset.ceiling),
                0,
                accuracy: 1e-9,
                preset.menuTitle
            )
            XCTAssertEqual(
                VUMeterGPUMesh.fraction(db: preset.ceiling, floor: preset.floor, ceiling: preset.ceiling),
                1,
                accuracy: 1e-9,
                preset.menuTitle
            )
            XCTAssertEqual(
                VUMeterGPUMesh.fraction(db: preset.ceiling + 6, floor: preset.floor, ceiling: preset.ceiling),
                1,
                accuracy: 1e-9,
                preset.menuTitle
            )
            XCTAssertEqual(
                VUMeterGPUMesh.fraction(db: preset.floor - 6, floor: preset.floor, ceiling: preset.ceiling),
                0,
                accuracy: 1e-9,
                preset.menuTitle
            )
            let mid = (preset.floor + preset.ceiling) / 2
            XCTAssertEqual(
                VUMeterGPUMesh.fraction(db: mid, floor: preset.floor, ceiling: preset.ceiling),
                0.5,
                accuracy: 1e-9,
                preset.menuTitle
            )
            XCTAssertFalse(preset.menuTitle.isEmpty)
            XCTAssertFalse(preset.caption.isEmpty)
            XCTAssertFalse(preset.help.isEmpty)
            if let reference = preset.reference {
                XCTAssertGreaterThan(reference, preset.floor, preset.menuTitle)
                XCTAssertLessThan(reference, preset.ceiling, preset.menuTitle)
            }
        }
        XCTAssertEqual(MeterScalePreset.peak.floor, -60)
        XCTAssertEqual(MeterScalePreset.peak.ceiling, 0)
        XCTAssertNil(MeterScalePreset.peak.reference)
        XCTAssertEqual(MeterScalePreset.deep24.floor, -144)
        XCTAssertEqual(MeterScalePreset.deep24.reference, -96)
        XCTAssertEqual(MeterScalePreset.k14.floor, -64)
        XCTAssertEqual(MeterScalePreset.k14.ceiling, -10)
        XCTAssertEqual(MeterScalePreset.k14.reference, -14)
        XCTAssertEqual(MeterScalePreset.lufs.floor, -46)
        XCTAssertEqual(MeterScalePreset.lufs.ceiling, 0)
        XCTAssertEqual(MeterScalePreset.lufs.reference, -16)

        let quiet = VUMeterGPUMesh.Track(x: 10, y: 20, width: 80, height: 8)
        XCTAssertTrue(
            VUMeterGPUMesh.bars(
                left: 0, right: 0, holdLeft: 0, holdRight: 0,
                trackL: quiet, trackR: VUMeterGPUMesh.Track(x: 0, y: 0, width: 0, height: 8),
                scale: 0
            ).isEmpty
        )
        XCTAssertTrue(VUMeterGPUMesh.rect(x: 0, y: 0, width: 0, height: 8, color: VUMeterGPUTone.green.color, scale: 2).isEmpty)
        XCTAssertTrue(VUMeterGPUMesh.rect(x: 0, y: 0, width: 8, height: 0, color: VUMeterGPUTone.green.color, scale: 2).isEmpty)
        XCTAssertTrue(VUMeterGPUMesh.rect(x: 0, y: 0, width: 8, height: 8, color: VUMeterGPUTone.green.color, scale: 0).isEmpty)
        let fill = VUMeterGPUMesh.rect(x: 10, y: 20, width: 40, height: 8, color: VUMeterGPUTone.green.color, scale: 2)
        XCTAssertEqual(fill.count, 6)
        XCTAssertEqual(fill[0].x, 20, accuracy: 1e-4)
        XCTAssertEqual(fill[0].y, 40, accuracy: 1e-4)
        XCTAssertEqual(fill[4].x, 100, accuracy: 1e-4)
        XCTAssertEqual(fill[4].y, 56, accuracy: 1e-4)

        let track = VUMeterGPUMesh.Track(x: 12, y: 18, width: 200, height: 8)
        let bars = VUMeterGPUMesh.bars(
            left: 1,
            right: 0.5,
            holdLeft: 1,
            holdRight: 0.5,
            trackL: track,
            trackR: VUMeterGPUMesh.Track(x: 12, y: 32, width: 200, height: 8),
            scale: 1
        )
        XCTAssertEqual(bars.count, 24)
        XCTAssertEqual(bars[0].r, VUMeterGPUTone.red.color.x, accuracy: 1e-5)
        XCTAssertEqual(bars[6].x, 209, accuracy: 1e-3)
        XCTAssertEqual(bars[6].r, VUMeterGPUTone.red.peakColor.x, accuracy: 1e-5)
        let halfDB = VUMeterGPUMesh.db(from: 0.5)
        XCTAssertEqual(VUMeterGPUTone.tone(db: halfDB), .green)
        let halfX = 12 + 200 * VUMeterGPUMesh.fraction(db: halfDB) - 1
        XCTAssertEqual(Double(bars[18].x), halfX, accuracy: 1e-3)
        XCTAssertEqual(bars[18].r, VUMeterGPUTone.green.peakColor.x, accuracy: 1e-5)
        let quietHold = VUMeterGPUMesh.bars(left: 0.1, right: 0.1, holdLeft: 0, holdRight: 0, trackL: track, trackR: track, scale: 1)
        XCTAssertEqual(quietHold.count, 12)
        let narrow = VUMeterGPUMesh.bars(
            left: 1,
            right: 0,
            holdLeft: 1,
            holdRight: 0,
            trackL: VUMeterGPUMesh.Track(x: 0, y: 0, width: 4, height: 8),
            trackR: VUMeterGPUMesh.Track(x: 0, y: 0, width: 1, height: 8),
            scale: 1
        )
        XCTAssertEqual(narrow.count, 6)
        let edgeHold = VUMeterGPUMesh.bars(
            left: 0.00005,
            right: 0.00006,
            holdLeft: 0.00005,
            holdRight: 0.00006,
            trackL: track,
            trackR: track,
            scale: 1
        )
        XCTAssertEqual(edgeHold.count, 18)
        XCTAssertTrue(
            VUMeterGPUMesh.bars(
                left: 1, right: 1, holdLeft: 1, holdRight: 1,
                trackL: VUMeterGPUMesh.Track(x: 0, y: 0, width: 80, height: 0),
                trackR: VUMeterGPUMesh.Track(x: 0, y: 0, width: 80, height: -1),
                scale: 2
            ).isEmpty
        )

        var appended: [VUMeterGPUVertex] = []
        VUMeterGPUMesh.appendRect(into: &appended, x: 1, y: 2, width: 3, height: 4, color: VUMeterGPUTone.orange.color, scale: 1)
        XCTAssertEqual(appended.count, 6)
        VUMeterGPUMesh.appendRect(into: &appended, x: 0, y: 0, width: 0, height: 4, color: VUMeterGPUTone.green.color, scale: 1)
        XCTAssertEqual(appended.count, 6, "zero-width append is a no-op")
    }

    func testMeterZoomOffers12And24() {
        let peak12 = MeterScalePreset.peak.displayWindow(.db12)
        XCTAssertEqual(peak12.floor, -12)
        XCTAssertEqual(peak12.ceiling, 0)
        XCTAssertEqual(peak12.marks, [0, -6, -12])
        let peak24 = MeterScalePreset.peak.displayWindow(.db24)
        XCTAssertEqual(peak24.floor, -24)
        XCTAssertEqual(peak24.ceiling, 0)
        XCTAssertEqual(peak24.marks, [0, -12, -24])
        let peakFull = MeterScalePreset.peak.displayWindow(.full)
        XCTAssertEqual(peakFull.floor, -60)
        XCTAssertEqual(peakFull.ceiling, 0)
        XCTAssertEqual(peakFull.marks, [-60, 0])
        let k12 = MeterScalePreset.k14.displayWindow(.db12)
        XCTAssertEqual(k12.floor, -22)
        XCTAssertEqual(k12.ceiling, -10)
        XCTAssertEqual(k12.marks, [-10, -16, -22])
        let k24 = MeterScalePreset.k14.displayWindow(.db24)
        XCTAssertEqual(k24.floor, -34)
        XCTAssertEqual(k24.ceiling, -10)
        XCTAssertEqual(k24.marks, [-10, -22, -34])
        XCTAssertEqual(MeterScalePreset.deep24.displayWindow(.db24).floor, -24)
        XCTAssertEqual(MeterScalePreset.lufs.displayWindow(.db24).floor, -24)
        XCTAssertEqual(MeterScalePreset.lufs.displayWindow(.db12).floor, -12)
        let deep = MeterScalePreset.deep24.displayWindow(.full)
        XCTAssertEqual(deep.floor, -144)
        XCTAssertEqual(deep.marks, [-144, 0, -96])
        XCTAssertEqual(LevelMeterZoomSpan.choices, [.db12, .db24])
        XCTAssertEqual(LevelMeterZoomSpan.db12.label, "12")
        XCTAssertEqual(LevelMeterZoomSpan.db24.label, "24")
        XCTAssertNil(LevelMeterZoomSpan.full.loudSpan)
        XCTAssertEqual(LevelMeterZoomSpan.db12.loudSpan, 12)
        XCTAssertEqual(LevelMeterZoomSpan.db24.loudSpan, 24)
    }

    func testLiveMeterPaintKeepsThe120HzCeilingAndSkipsSettledSilence() {
        XCTAssertEqual(VUMeterGPUMesh.meterMaxFrameHertz, 120)
        XCTAssertEqual(VUMeterGPUMesh.meterMaxFrameHertz, SpectrumPumpCadence.tapVU.hertz)
        XCTAssertEqual(VUMeterGPUMesh.meterSilence, 0.00005)
        XCTAssertEqual(VUMeterGPUMesh.meterPaintQuantum, 0.0001, accuracy: 0)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 60), 60)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 120), 120)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 144), 120)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 0), 60)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: -30), 60)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 59), 60)
        XCTAssertEqual(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 120), Float(SpectrumPumpCadence.tapVU.hertz))
        XCTAssertFalse(VUMeterGPUMesh.meterIsAudible(0))
        XCTAssertFalse(VUMeterGPUMesh.meterIsAudible(VUMeterGPUMesh.meterSilence))
        XCTAssertFalse(VUMeterGPUMesh.meterIsAudible(.nan))
        XCTAssertFalse(VUMeterGPUMesh.meterIsAudible(-0.1))
        XCTAssertFalse(VUMeterGPUMesh.meterIsAudible(.infinity))
        XCTAssertTrue(VUMeterGPUMesh.meterIsAudible(VUMeterGPUMesh.meterSilence + 1e-9))
        XCTAssertTrue(VUMeterGPUMesh.meterIsAudible(0.5))
        XCTAssertTrue(VUMeterGPUMesh.maySkipMeterFrame(instantL: 0, instantR: 0, left: 0, right: 0, holdL: 0, holdR: 0))
        XCTAssertTrue(
            VUMeterGPUMesh.maySkipMeterFrame(
                instantL: VUMeterGPUMesh.meterSilence, instantR: VUMeterGPUMesh.meterSilence,
                left: VUMeterGPUMesh.meterSilence, right: VUMeterGPUMesh.meterSilence,
                holdL: VUMeterGPUMesh.meterSilence, holdR: VUMeterGPUMesh.meterSilence
            )
        )
        XCTAssertFalse(
            VUMeterGPUMesh.maySkipMeterFrame(
                instantL: 0.01, instantR: 0,
                left: 0, right: 0,
                holdL: 0, holdR: 0
            ),
            "instant audio must wake paint"
        )
        XCTAssertFalse(
            VUMeterGPUMesh.maySkipMeterFrame(
                instantL: 0, instantR: 0,
                left: 0.2, right: 0,
                holdL: 0, holdR: 0
            ),
            "fluid release must keep painting"
        )
        XCTAssertFalse(
            VUMeterGPUMesh.maySkipMeterFrame(
                instantL: 0, instantR: 0,
                left: 0, right: 0,
                holdL: 0.3, holdR: 0
            ),
            "peak hold must keep painting"
        )
        XCTAssertFalse(VUMeterGPUMesh.maySkipMeterFrame(instantL: 0, instantR: 0.02, left: 0, right: 0, holdL: 0, holdR: 0))
        XCTAssertEqual(VUMeterGPUMesh.meterPaintKey(0), 0, accuracy: 0)
        XCTAssertEqual(VUMeterGPUMesh.meterPaintKey(0.00004), 0, accuracy: 0)
        XCTAssertEqual(VUMeterGPUMesh.meterPaintKey(0.00006), 0.0001, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.meterPaintKey(0.12345), 0.1235, accuracy: 1e-9)
        XCTAssertEqual(VUMeterGPUMesh.meterPaintKey(.nan), 0, accuracy: 0)
        XCTAssertEqual(VUMeterGPUMesh.meterPaintKey(-1), 0, accuracy: 0)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(-.infinity), Int.min)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(.nan), Int.min)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(0), 0)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(0.04), 0)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(0.05), 1)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(-12.34), -123)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(-12.35), -124)
        XCTAssertEqual(VUMeterGPUMesh.meterLabelBucket(1.0), 10)
    }
}

struct VUDotFixture: NSViewRepresentable {
    var tone: VUHiddenDot.Tone

    final class Host: NSView {
        let dot = VUHiddenDotLayer()
        override func layout() {
            super.layout()
            dot.frame = bounds
        }
    }

    func makeNSView(context: Context) -> Host {
        let view = Host()
        view.wantsLayer = true
        view.layer?.addSublayer(view.dot)
        view.dot.apply(tone)
        return view
    }

    func updateNSView(_ view: Host, context: Context) {
        view.dot.apply(tone)
    }
}

extension VUMeterStoreTests {
    func testPublishSnapshotAndReset() {
        let store = VUMeterStore()
        var frame = VUMeterFrame.silent
        frame.tap = VUMeterLane(l: 0.4, r: 0.5, holdL: 0.4, holdR: 0.5)
        frame.fill = 0.25
        frame.seconds = 0.2
        frame.holding = true
        store.publish(frame)
        let snap = store.snapshot()
        XCTAssertEqual(snap.tap.l, 0.4)
        XCTAssertEqual(snap.tap.r, 0.5)
        XCTAssertEqual(snap.fill, 0.25)
        XCTAssertTrue(snap.holding)
        store.reset()
        let quiet = store.snapshot()
        XCTAssertEqual(quiet.tap.l, 0)
        XCTAssertEqual(quiet.fill, 0)
        XCTAssertFalse(quiet.holding)
        XCTAssertFalse(store.dacIsLive)
    }

    func testDACDeadlineRetainAcrossConcurrentDestroyAndUnbind() {
        let store = VUMeterStore()
        XCTAssertNil(store.boundDACDeadline)
        XCTAssertEqual(store.peekDAC().l, 0)
        XCTAssertEqual(store.peekDAC().r, 0)

        let deadline = quantap_dac_deadline_create()
        XCTAssertNotNil(deadline)
        store.bindDACDeadline(deadline)
        XCTAssertEqual(store.boundDACDeadline, deadline)
        // Destroy caller's initial +1 ownership while store still holds its retained +1 reference.
        quantap_dac_deadline_destroy(deadline)

        DispatchQueue.concurrentPerform(iterations: 32) { idx in
            _ = store.dacIsLive
            _ = store.takeDAC()
            if idx == 16 {
                store.bindDACDeadline(nil)
            }
        }
        store.bindDACDeadline(nil)
        XCTAssertNil(store.boundDACDeadline)
        store.syncSourceToSinkDeadline()
        XCTAssertNil(store.boundDACDeadline)
    }

    func testDisplayPaintRateKeepsTheStoredChoiceWhenTheScreenCannotShowThePick() {
        XCTAssertEqual(DisplayPaintRate.accepted(.auto, picking: .hz30, screenMaximum: 120), .hz30)
        XCTAssertEqual(DisplayPaintRate.accepted(.hz120, picking: .hz60, screenMaximum: 120), .hz60)
        XCTAssertEqual(DisplayPaintRate.accepted(.hz120, picking: .auto, screenMaximum: 120), .auto)
        XCTAssertEqual(DisplayPaintRate.accepted(.hz30, picking: .hz120, screenMaximum: 90), .hz30)
        XCTAssertEqual(DisplayPaintRate.accepted(.hz30, picking: .hz60, screenMaximum: 59), .hz30)
        XCTAssertEqual(DisplayPaintRate.accepted(.auto, picking: .hz60, screenMaximum: 0), .hz60)
    }
}
