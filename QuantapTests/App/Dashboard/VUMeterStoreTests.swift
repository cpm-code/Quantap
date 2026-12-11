@testable import Quantap
import SwiftUI
import Testing

struct VUMeterStoreTests {
    @Test func vUMeterGPUBarsStayOffTheMeterQueue() {
        #expect(VUMeterGPUTone.allCases == [.green, .orange, .red])
        #expect(VUMeterGPUTone.green.rawValue == 0)
        #expect(VUMeterGPUTone.orange.rawValue == 1)
        #expect(VUMeterGPUTone.red.rawValue == 2)
        #expect(VUMeterGPUTone.tone(db: -24) == .green)
        #expect(VUMeterGPUTone.tone(db: -6) == .green)
        #expect(VUMeterGPUTone.tone(db: -5.999) == .orange)
        #expect(VUMeterGPUTone.tone(db: -1) == .orange)
        #expect(VUMeterGPUTone.tone(db: -0.999) == .red)
        #expect(VUMeterGPUTone.tone(db: 0) == .red)
        #expect(VUMeterGPUTone.tone(db: .nan) == .green)
        #expect(VUMeterGPUTone.tone(db: .infinity) == .green)
        #expect(VUMeterGPUTone.tone(db: -.infinity) == .green)
        #expect(VUMeterGPUTone.red.peakColor == VUMeterGPUTone.red.color)
        #expect(VUMeterGPUTone.green.peakColor != VUMeterGPUTone.green.color)
        #expect(VUMeterGPUTone.orange.peakColor != VUMeterGPUTone.orange.color)
        #expect(VUMeterGPUMesh.minDB == -60)
        #expect(VUMeterGPUMesh.db(from: 0) == -.infinity)
        #expect(abs((VUMeterGPUMesh.db(from: 1)) - 0) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: 0)) - 1) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: -60)) - 0) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: .nan)) - 0) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: 6)) - 1) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fillWidth(level: 0, trackWidth: 100)) - 3) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fillWidth(level: 1, trackWidth: 100)) - 100) <= 1e-6)
        #expect(abs((VUMeterGPUMesh.fillWidth(level: 0.031622776, trackWidth: 100)) - 50) <= 0.02)
        #expect(abs((VUMeterGPUMesh.fraction(db: -30)) - 0.5) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: -12, floor: -12)) - 0) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: -6, floor: -12)) - 0.5) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: 0, floor: -12)) - 1) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: -60, floor: -12)) - 0) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.db(from: 1)) - 0) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.db(from: 0.5)) - -6.020599913279624) <= 1e-5)
        #expect(VUMeterGPUMesh.db(from: 0) == -.infinity)
        #expect(abs((VUMeterGPUMesh.fraction(db: 0, floor: 0, ceiling: 0)) - 0) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.fraction(db: .nan, floor: -70, ceiling: -16)) - 0) <= 1e-9)
        #expect(MeterScalePreset.allCases.map(\.menuTitle) == ["Peak −60", "24-bit −144", "K-14", "LUFS −16"])
        let names = MeterScalePreset.allCases.map(\.persistName)
        for gone in ["k20", "k12", "dorrough", "bbc", "nordic"] {
            #expect(!(names.contains(gone)), "\(gone)")
        }
        for preset in MeterScalePreset.allCases {
            #expect(preset.floor < preset.ceiling, "\(preset.menuTitle)")
            #expect(abs((VUMeterGPUMesh.fraction(db: preset.floor, floor: preset.floor, ceiling: preset.ceiling)) - 0) <= 1e-9, "\(preset.menuTitle)")
            #expect(abs((VUMeterGPUMesh.fraction(db: preset.ceiling, floor: preset.floor, ceiling: preset.ceiling)) - 1) <= 1e-9, "\(preset.menuTitle)")
            #expect(abs((VUMeterGPUMesh.fraction(db: preset.ceiling + 6, floor: preset.floor, ceiling: preset.ceiling)) - 1) <= 1e-9, "\(preset.menuTitle)")
            #expect(abs((VUMeterGPUMesh.fraction(db: preset.floor - 6, floor: preset.floor, ceiling: preset.ceiling)) - 0) <= 1e-9, "\(preset.menuTitle)")
            let mid = (preset.floor + preset.ceiling) / 2
            #expect(abs((VUMeterGPUMesh.fraction(db: mid, floor: preset.floor, ceiling: preset.ceiling)) - 0.5) <= 1e-9, "\(preset.menuTitle)")
            #expect(!(preset.menuTitle.isEmpty))
            #expect(!(preset.caption.isEmpty))
            #expect(!(preset.help.isEmpty))
            if let reference = preset.reference {
                #expect(reference > preset.floor, "\(preset.menuTitle)")
                #expect(reference < preset.ceiling, "\(preset.menuTitle)")
            }
        }
        #expect(MeterScalePreset.peak.floor == -60)
        #expect(MeterScalePreset.peak.ceiling == 0)
        #expect(MeterScalePreset.peak.reference == nil)
        #expect(MeterScalePreset.deep24.floor == -144)
        #expect(MeterScalePreset.deep24.reference == -96)
        #expect(MeterScalePreset.k14.floor == -64)
        #expect(MeterScalePreset.k14.ceiling == -10)
        #expect(MeterScalePreset.k14.reference == -14)
        #expect(MeterScalePreset.lufs.floor == -46)
        #expect(MeterScalePreset.lufs.ceiling == 0)
        #expect(MeterScalePreset.lufs.reference == -16)

        let quiet = VUMeterGPUMesh.Track(x: 10, y: 20, width: 80, height: 8)
        #expect(VUMeterGPUMesh.bars(
            left: 0, right: 0, holdLeft: 0, holdRight: 0,
            trackL: quiet, trackR: VUMeterGPUMesh.Track(x: 0, y: 0, width: 0, height: 8),
            scale: 0
        ).isEmpty)
        #expect(VUMeterGPUMesh.rect(x: 0, y: 0, width: 0, height: 8, color: VUMeterGPUTone.green.color, scale: 2).isEmpty)
        #expect(VUMeterGPUMesh.rect(x: 0, y: 0, width: 8, height: 0, color: VUMeterGPUTone.green.color, scale: 2).isEmpty)
        #expect(VUMeterGPUMesh.rect(x: 0, y: 0, width: 8, height: 8, color: VUMeterGPUTone.green.color, scale: 0).isEmpty)
        let fill = VUMeterGPUMesh.rect(x: 10, y: 20, width: 40, height: 8, color: VUMeterGPUTone.green.color, scale: 2)
        #expect(fill.count == 6)
        #expect(abs((fill[0].x) - 20) <= 1e-4)
        #expect(abs((fill[0].y) - 40) <= 1e-4)
        #expect(abs((fill[4].x) - 100) <= 1e-4)
        #expect(abs((fill[4].y) - 56) <= 1e-4)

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
        #expect(bars.count == 24)
        #expect(abs((bars[0].r) - (VUMeterGPUTone.red.color.x)) <= 1e-5)
        #expect(abs((bars[6].x) - 209) <= 1e-3)
        #expect(abs((bars[6].r) - (VUMeterGPUTone.red.peakColor.x)) <= 1e-5)
        let halfDB = VUMeterGPUMesh.db(from: 0.5)
        #expect(VUMeterGPUTone.tone(db: halfDB) == .green)
        let halfX = 12 + 200 * VUMeterGPUMesh.fraction(db: halfDB) - 1
        #expect(abs(Double(bars[18].x) - halfX) <= 1e-3)
        #expect(abs((bars[18].r) - (VUMeterGPUTone.green.peakColor.x)) <= 1e-5)
        let quietHold = VUMeterGPUMesh.bars(left: 0.1, right: 0.1, holdLeft: 0, holdRight: 0, trackL: track, trackR: track, scale: 1)
        #expect(quietHold.count == 12)
        let narrow = VUMeterGPUMesh.bars(
            left: 1,
            right: 0,
            holdLeft: 1,
            holdRight: 0,
            trackL: VUMeterGPUMesh.Track(x: 0, y: 0, width: 4, height: 8),
            trackR: VUMeterGPUMesh.Track(x: 0, y: 0, width: 1, height: 8),
            scale: 1
        )
        #expect(narrow.count == 6)
        let edgeHold = VUMeterGPUMesh.bars(
            left: 0.00005,
            right: 0.00006,
            holdLeft: 0.00005,
            holdRight: 0.00006,
            trackL: track,
            trackR: track,
            scale: 1
        )
        #expect(edgeHold.count == 18)
        #expect(VUMeterGPUMesh.bars(
            left: 1, right: 1, holdLeft: 1, holdRight: 1,
            trackL: VUMeterGPUMesh.Track(x: 0, y: 0, width: 80, height: 0),
            trackR: VUMeterGPUMesh.Track(x: 0, y: 0, width: 80, height: -1),
            scale: 2
        ).isEmpty)

        var appended: [VUMeterGPUVertex] = []
        VUMeterGPUMesh.appendRect(into: &appended, x: 1, y: 2, width: 3, height: 4, color: VUMeterGPUTone.orange.color, scale: 1)
        #expect(appended.count == 6)
        VUMeterGPUMesh.appendRect(into: &appended, x: 0, y: 0, width: 0, height: 4, color: VUMeterGPUTone.green.color, scale: 1)
        #expect(appended.count == 6, "zero-width append is a no-op")
    }

    @Test func meterZoomOffers12And24() {
        let peak12 = MeterScalePreset.peak.displayWindow(.db12)
        #expect(peak12.floor == -12)
        #expect(peak12.ceiling == 0)
        #expect(peak12.marks == [0, -6, -12])
        let peak24 = MeterScalePreset.peak.displayWindow(.db24)
        #expect(peak24.floor == -24)
        #expect(peak24.ceiling == 0)
        #expect(peak24.marks == [0, -12, -24])
        let peakFull = MeterScalePreset.peak.displayWindow(.full)
        #expect(peakFull.floor == -60)
        #expect(peakFull.ceiling == 0)
        #expect(peakFull.marks == [-60, 0])
        let k12 = MeterScalePreset.k14.displayWindow(.db12)
        #expect(k12.floor == -22)
        #expect(k12.ceiling == -10)
        #expect(k12.marks == [-10, -16, -22])
        let k24 = MeterScalePreset.k14.displayWindow(.db24)
        #expect(k24.floor == -34)
        #expect(k24.ceiling == -10)
        #expect(k24.marks == [-10, -22, -34])
        #expect(MeterScalePreset.deep24.displayWindow(.db24).floor == -24)
        #expect(MeterScalePreset.lufs.displayWindow(.db24).floor == -24)
        #expect(MeterScalePreset.lufs.displayWindow(.db12).floor == -12)
        let deep = MeterScalePreset.deep24.displayWindow(.full)
        #expect(deep.floor == -144)
        #expect(deep.marks == [-144, 0, -96])
        #expect(LevelMeterZoomSpan.choices == [.db12, .db24])
        #expect(LevelMeterZoomSpan.db12.label == "12")
        #expect(LevelMeterZoomSpan.db24.label == "24")
        #expect(LevelMeterZoomSpan.full.loudSpan == nil)
        #expect(LevelMeterZoomSpan.db12.loudSpan == 12)
        #expect(LevelMeterZoomSpan.db24.loudSpan == 24)
    }

    @Test func liveMeterPaintKeepsThe120HzCeilingAndSkipsSettledSilence() {
        #expect(VUMeterGPUMesh.meterMaxFrameHertz == 120)
        #expect(VUMeterGPUMesh.meterMaxFrameHertz == SpectrumPumpCadence.tapVU.hertz)
        #expect(VUMeterGPUMesh.meterSilence == 0.00005)
        #expect(abs((VUMeterGPUMesh.meterPaintQuantum) - 0.0001) <= 0)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 60) == 60)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 120) == 120)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 144) == 120)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 0) == 60)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: -30) == 60)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 59) == 60)
        #expect(VUMeterGPUMesh.preferredMeterFrameHertz(screenMaximum: 120) == Float(SpectrumPumpCadence.tapVU.hertz))
        #expect(!(VUMeterGPUMesh.meterIsAudible(0)))
        #expect(!(VUMeterGPUMesh.meterIsAudible(VUMeterGPUMesh.meterSilence)))
        #expect(!(VUMeterGPUMesh.meterIsAudible(.nan)))
        #expect(!(VUMeterGPUMesh.meterIsAudible(-0.1)))
        #expect(!(VUMeterGPUMesh.meterIsAudible(.infinity)))
        #expect(VUMeterGPUMesh.meterIsAudible(VUMeterGPUMesh.meterSilence + 1e-9))
        #expect(VUMeterGPUMesh.meterIsAudible(0.5))
        #expect(VUMeterGPUMesh.maySkipMeterFrame(instantL: 0, instantR: 0, left: 0, right: 0, holdL: 0, holdR: 0))
        #expect(VUMeterGPUMesh.maySkipMeterFrame(
            instantL: VUMeterGPUMesh.meterSilence, instantR: VUMeterGPUMesh.meterSilence,
            left: VUMeterGPUMesh.meterSilence, right: VUMeterGPUMesh.meterSilence,
            holdL: VUMeterGPUMesh.meterSilence, holdR: VUMeterGPUMesh.meterSilence
        ))
        #expect(!(VUMeterGPUMesh.maySkipMeterFrame(
            instantL: 0.01, instantR: 0,
            left: 0, right: 0,
            holdL: 0, holdR: 0
        )), "instant audio must wake paint")
        #expect(!(VUMeterGPUMesh.maySkipMeterFrame(
            instantL: 0, instantR: 0,
            left: 0.2, right: 0,
            holdL: 0, holdR: 0
        )), "fluid release must keep painting")
        #expect(!(VUMeterGPUMesh.maySkipMeterFrame(
            instantL: 0, instantR: 0,
            left: 0, right: 0,
            holdL: 0.3, holdR: 0
        )), "peak hold must keep painting")
        #expect(!(VUMeterGPUMesh.maySkipMeterFrame(instantL: 0, instantR: 0.02, left: 0, right: 0, holdL: 0, holdR: 0)))
        #expect(abs((VUMeterGPUMesh.meterPaintKey(0)) - 0) <= 0)
        #expect(abs((VUMeterGPUMesh.meterPaintKey(0.00004)) - 0) <= 0)
        #expect(abs((VUMeterGPUMesh.meterPaintKey(0.00006)) - 0.0001) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.meterPaintKey(0.12345)) - 0.1235) <= 1e-9)
        #expect(abs((VUMeterGPUMesh.meterPaintKey(.nan)) - 0) <= 0)
        #expect(abs((VUMeterGPUMesh.meterPaintKey(-1)) - 0) <= 0)
        #expect(VUMeterGPUMesh.meterLabelBucket(-.infinity) == Int.min)
        #expect(VUMeterGPUMesh.meterLabelBucket(.nan) == Int.min)
        #expect(VUMeterGPUMesh.meterLabelBucket(0) == 0)
        #expect(VUMeterGPUMesh.meterLabelBucket(0.04) == 0)
        #expect(VUMeterGPUMesh.meterLabelBucket(0.05) == 1)
        #expect(VUMeterGPUMesh.meterLabelBucket(-12.34) == -123)
        #expect(VUMeterGPUMesh.meterLabelBucket(-12.35) == -124)
        #expect(VUMeterGPUMesh.meterLabelBucket(1.0) == 10)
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
    @Test func publishSnapshotAndReset() {
        let store = VUMeterStore()
        var frame = VUMeterFrame.silent
        frame.tap = VUMeterLane(l: 0.4, r: 0.5, holdL: 0.4, holdR: 0.5)
        frame.fill = 0.25
        frame.seconds = 0.2
        frame.holding = true
        store.publish(frame)
        let snap = store.snapshot()
        #expect(snap.tap.l == 0.4)
        #expect(snap.tap.r == 0.5)
        #expect(snap.fill == 0.25)
        #expect(snap.holding)
        store.reset()
        let quiet = store.snapshot()
        #expect(quiet.tap.l == 0)
        #expect(quiet.fill == 0)
        #expect(!(quiet.holding))
        #expect(!(store.dacIsLive))
    }

    @Test func dACDeadlineRetainAcrossConcurrentDestroyAndUnbind() {
        let store = VUMeterStore()
        #expect(store.boundDACDeadline == nil)
        #expect(store.peekDAC().l == 0)
        #expect(store.peekDAC().r == 0)

        let deadline = quantap_dac_deadline_create()
        #expect(deadline != nil)
        store.bindDACDeadline(deadline)
        #expect(store.boundDACDeadline == deadline)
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
        #expect(store.boundDACDeadline == nil)
        store.syncSourceToSinkDeadline()
        #expect(store.boundDACDeadline == nil)
    }

    @Test func displayPaintRateKeepsTheStoredChoiceWhenTheScreenCannotShowThePick() {
        #expect(DisplayPaintRate.accepted(.auto, picking: .hz30, screenMaximum: 120) == .hz30)
        #expect(DisplayPaintRate.accepted(.hz120, picking: .hz60, screenMaximum: 120) == .hz60)
        #expect(DisplayPaintRate.accepted(.hz120, picking: .auto, screenMaximum: 120) == .auto)
        #expect(DisplayPaintRate.accepted(.hz30, picking: .hz120, screenMaximum: 90) == .hz30)
        #expect(DisplayPaintRate.accepted(.hz30, picking: .hz60, screenMaximum: 59) == .hz30)
        #expect(DisplayPaintRate.accepted(.auto, picking: .hz60, screenMaximum: 0) == .hz60)
    }

    @MainActor
    @Test func liveHopMeterAccessibilityTracksHopAndLevel() {
        let view = LiveHopMeterNSView()
        #expect(view.accessibilityLabel() == "Source level meter")
        #expect((view.accessibilityValue() as? String) == "Silent")

        view.hop = .dac
        #expect(view.accessibilityLabel() == "DAC level meter")

        var frame = VUMeterFrame.silent
        frame.dac = VUMeterLane(l: 0.5, r: 0.25, holdL: 0.5, holdR: 0.25)
        view.applyMeterFrame(frame, dacLive: nil, dt: 1.0, now: 10.0)
        let value = view.accessibilityValue() as? String ?? ""
        #expect(value.hasPrefix("Left "))
        #expect(value.contains(" dBFS, right "))
        #expect(value.hasSuffix(" dBFS"))
    }

    @MainActor
    @Test func spectrumPlotAccessibilityTracksRoleAndFrame() {
        let view = SpectrumPlotNSView()
        #expect(view.accessibilityLabel() == "Spectrum analyser plot")
        #expect((view.accessibilityValue() as? String) == "Silent")

        var active = SpectrumFrame.silent
        active.tap = SpectrumLane(
            db: [],
            dbSecondary: [],
            sampleRate: 96_000,
            fftSize: 0
        )
        active.hold = true
        view.frameSnapshot = active
        #expect((view.accessibilityValue() as? String) == "Active, up to 48.0 kHz, hold on")

        view.role = .delta
        #expect(view.accessibilityLabel() == "Spectrum delta plot")
        #expect((view.accessibilityValue() as? String) == "Delta inactive")
        active.deltaTitle = "Tone vs Source"
        view.frameSnapshot = active
        #expect((view.accessibilityValue() as? String) == "Tone vs Source")
    }
}
