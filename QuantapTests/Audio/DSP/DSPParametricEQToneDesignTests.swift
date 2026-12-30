import CoreGraphics
@testable import Quantap
import Testing

extension DSPParametricEQTests {
    @Test func toneDesignIsAValueAndAdoptSwapsWithoutRedesign() {
        var peak = DSPToneCurve.default
        peak.on = true
        peak.linearPhase = false
        peak.bands = DSPToneCurve.defaultGrid
        peak.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1)
        let design = DSPToneDesign.make(curve: peak, sampleRate: StreamFormat.dvdRate)
        #expect(design.sampleRate == StreamFormat.dvdRate)
        #expect(!(design.bypass))
        #expect(design.graphicIR.isEmpty)
        #expect(design.sections.count == 1)
        #expect(design.sosCoeffs.count == 5)
        #expect(design.kindLabel == "sos 1")
        #expect(design.matchesRate(StreamFormat.dvdRate))
        #expect(design.matchesRate(48_000.5))
        #expect(!(design.matchesRate(StreamFormat.cdRate)))

        let eq = DSPParametricEQ(sampleRate: StreamFormat.dvdRate)
        #expect(eq.processKind == "bypass")
        #expect(eq.adoptedDesignCount == 0)
        eq.adopt(design: design)
        #expect(eq.adoptedDesignCount == 1)
        #expect(eq.processKind == "sos 1")
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 6) <= 0.35)
        #expect(eq.curve == design.curve)

        eq.adopt(curve: peak)
        #expect(eq.adoptedDesignCount == 2)
        #expect(eq.designSampleRate == StreamFormat.dvdRate)
        eq.adopt(curve: peak, sampleRate: 96_000)
        #expect(eq.adoptedDesignCount == 3)
        #expect(eq.designSampleRate == 96_000, "an explicit rate moves the EQ, not just the curve")
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 6) <= 0.35)
        eq.adoptSampleRate(StreamFormat.cdRate)
        #expect(eq.designSampleRate == StreamFormat.cdRate)
        #expect(eq.adoptedDesignCount == 3, "adoptSampleRate rebuilds in place; it is not a swapped design")
        #expect(abs((eq.magnitudeDb(atHz: 1_000)) - 6) <= 0.35)

        let fortyFour = DSPParametricEQ(sampleRate: StreamFormat.cdRate)
        fortyFour.adopt(design: design)
        #expect(fortyFour.adoptedDesignCount == 1)
        #expect(abs((fortyFour.magnitudeDb(atHz: 1_000)) - 6) <= 0.35)
        #expect(abs(fortyFour.magnitudeDb(atHz: 500)) < 2.5)

        var graphic = DSPToneCurve.default
        graphic.on = true
        graphic.linearPhase = false
        graphic.graphicNodes = [
            DSPToneGraphicNode(hz: 100, db: 2),
            DSPToneGraphicNode(hz: 8_000, db: -1.5),
        ]
        let g = DSPToneDesign.make(curve: graphic, sampleRate: StreamFormat.dvdRate)
        #expect(g.graphicIR.count == 2_048)
        #expect(g.sections.isEmpty)
        #expect(g.kindLabel == "graphic 2048")
        var trim = DSPToneCurve.default
        trim.on = true
        trim.trimDb = -3
        let t = DSPToneDesign.make(curve: trim, sampleRate: StreamFormat.dvdRate)
        #expect(!(t.bypass))
        #expect(t.kindLabel == "trim")
        #expect(t.sections.isEmpty)
        #expect(abs((t.trimGain) - pow(10, -3.0 / 20)) <= 1e-12)
        let off = DSPToneDesign.make(curve: .default, sampleRate: StreamFormat.dvdRate)
        #expect(off.bypass)
        #expect(off.kindLabel == "bypass")
        #expect(DSPToneDesign.make(curve: .default, sampleRate: .nan).sampleRate == 1)
        #expect(DSPToneDesign.make(curve: .default, sampleRate: -5).sampleRate == 1)

        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.allowed[0],
            multiplier: 2,
            sampleRate: StreamFormat.dvdRate,
            blockFrames: 256
        ) else {
            Issue.record("pipeline")
            return
        }
        let viaPipe = pipe.designTone(peak)
        #expect(viaPipe.sosCoeffs == design.sosCoeffs)
        pipe.adoptTone(viaPipe)
        #expect(pipe.toneProcessKind == "sos 1")
    }

    @Test func magnitudeTraceUsesToneDesignNotALiveEQ() {
        var peak = DSPToneCurve.default
        peak.on = true
        peak.linearPhase = false
        peak.bands = DSPToneCurve.defaultGrid
        peak.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1)
        let design = DSPToneDesign.make(curve: peak, sampleRate: StreamFormat.dvdRate)
        #expect(abs((DSPParametricEQ.magnitudeDb(peak, sampleRate: StreamFormat.dvdRate, atHz: 1_000)) - (design.magnitudeDb(atHz: 1_000))) <= 0.0001)
        let points = DSPParametricEQ.magnitudeTrace(peak, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 8)
        #expect(points.count == 9)
        for point in points {
            #expect(abs((point.db) - (design.magnitudeDb(atHz: point.hz))) <= 0.0001)
        }
        let short = DSPParametricEQ.magnitudeTrace(peak, sampleRate: StreamFormat.dvdRate, minHz: 0, maxHz: 20_000, count: 0)
        #expect(short.count == 3, "count clamps to 2 → 0...2")
        #expect(short[0].hz > 0)
        let inverted = DSPParametricEQ.magnitudeTrace(.default, sampleRate: StreamFormat.cdRate, minHz: 20_000, maxHz: 20, count: 2)
        #expect(inverted.count == 3)
        #expect(inverted[0].hz > 0)
        let peakPoint = DSPParametricEQ.peakMagnitude(peak, sampleRate: StreamFormat.dvdRate, minHz: 20, maxHz: 20_000, count: 32)
        #expect(peakPoint.db > 3)
    }

    var sosBiquad: [Double] {
        [0.5, 0.25, 0.125, -0.5, 0.25]
    }

    @Test func sOSProcessDF1Golden() {
        var left: [Double] = [0.25, -0.5, 0.125]
        var right: [Double] = [1, 2, 3]
        var stateL = [Double](repeating: 0, count: 4)
        var stateR = [Double](repeating: 0, count: 4)
        processSOS([1, 0, 0, 0, 0], sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 3)
        #expect(left == [0.25, -0.5, 0.125])
        #expect(right == [1, 2, 3])
        #expect(stateL == [-0.5, 0.125, -0.5, 0.125])
        #expect(stateR == [2, 3, 2, 3])

        let impulse: [Double] = [0.5, 0.5, 0.25, 0, -0.0625, -0.03125, 0, 0.0078125]
        let dc: [Double] = [0.5, 1, 1.25, 1.25, 1.1875, 1.15625, 1.15625, 1.1640625]
        left = [1, 0, 0, 0, 0, 0, 0, 0]
        right = [Double](repeating: 1, count: 8)
        stateL = [Double](repeating: 0, count: 4)
        stateR = [Double](repeating: 0, count: 4)
        processSOS(sosBiquad, sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 8)
        #expect(left == impulse)
        #expect(right == dc)
        #expect(stateL == [0, 0, 0, 0.0078125])
        #expect(stateR == [1, 1, 1.15625, 1.1640625])

        left = [0.25]
        right = [1]
        stateL = [1, -1, 0.5, -0.25]
        stateR = [0, 0, 0, 0]
        processSOS(sosBiquad, sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 1)
        #expect(left == [-0.25])
        #expect(right == [0.5])
        #expect(stateL == [-1, 0.25, -0.25, -0.25])
        #expect(stateR == [0, 1, 0, 0.5])
        left = [0]
        right = [0]
        processSOS(sosBiquad, sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 1)
        #expect(left == [-0.125])
        #expect(right == [0.5])
        #expect(stateL == [0.25, 0, -0.25, -0.125])
        #expect(stateR == [1, 0, 0.5, 0.5])

        left = [1, 0, 0, 0]
        right = [Double](repeating: 0, count: 4)
        stateL = [Double](repeating: 0, count: 4)
        stateR = [Double](repeating: 0, count: 4)
        processSOS(sosBiquad, sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 4)
        #expect(left == Array(impulse.prefix(4)))
        #expect(stateL == [0, 0, 0.25, 0])
        left = [0, 0, 0, 0]
        right = [0, 0, 0, 0]
        processSOS(sosBiquad, sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 4)
        #expect(left == Array(impulse.suffix(4)))
        #expect(right == [0, 0, 0, 0])
        #expect(stateL == [0, 0, 0, 0.0078125])
        #expect(stateR == [0, 0, 0, 0])
    }

    @Test func sOSProcessGuardsAndChunkedStackPath() {
        var left = [1.0, 2.0]
        var right = [3.0, 4.0]
        var stateL = [9.0, 8.0, 7.0, 6.0]
        var stateR = [5.0, 4.0, 3.0, 2.0]
        let coeffs = [1.0, 0.0, 0.0, 0.0, 0.0]
        processSOS(coeffs, sections: 0, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 2)
        processSOS(coeffs, sections: -1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 2)
        processSOS(coeffs, sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 0)
        processSOS(coeffs, sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: -3)
        #expect(left == [1.0, 2.0])
        #expect(right == [3.0, 4.0])
        #expect(stateL == [9.0, 8.0, 7.0, 6.0])
        #expect(stateR == [5.0, 4.0, 3.0, 2.0])

        // Stack chunk is 8192; sample 8192 must cross the chunk seam.
        let frames = 8_193
        left = [Double](repeating: 0, count: frames)
        right = [Double](repeating: 0, count: frames)
        left[3] = 0.75
        left[8_191] = 0.5
        left[8_192] = -0.25
        right[0] = 1
        right[8_191] = -1
        right[8_192] = 0.125
        stateL = [Double](repeating: 0, count: 4)
        stateR = [Double](repeating: 0, count: 4)
        processSOS([0, 1, 0, 0, 0], sections: 1, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: Int32(frames))
        #expect(left[0] == 0)
        #expect(left[4] == 0.75)
        #expect(left[8_191] == 0)
        #expect(left[8_192] == 0.5)
        #expect(right[0] == 0)
        #expect(right[1] == 1)
        #expect(right[8_192] == -1)
        #expect(stateL == [0.5, -0.25, 0, 0.5])
        #expect(stateR == [-1, 0.125, 0, -1])
    }

    @Test func sOSProcessCascadeEvenAndOdd() {
        let impulse: [Double] = [0.5, 0.5, 0.25, 0, -0.0625, -0.03125, 0, 0.0078125]
        let gained = impulse.map { $0 * 2 }
        let biquad = sosBiquad
        let gain = [2.0, 0, 0, 0, 0]
        let unity = [1.0, 0, 0, 0, 0]

        var left = [1.0, 0, 0, 0, 0, 0, 0, 0]
        var right = [Double](repeating: 0, count: 8)
        var stateL = [Double](repeating: 0, count: 8)
        var stateR = [Double](repeating: 0, count: 8)
        processSOS(biquad + gain, sections: 2, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 8)
        #expect(left == gained)
        #expect(right == [Double](repeating: 0, count: 8))
        #expect(stateL == [0, 0, 0, 0.0078125, 0, 0.0078125, 0, 0.015625])
        #expect(stateR == [Double](repeating: 0, count: 8))

        left = [1.0, 0, 0, 0, 0, 0, 0, 0]
        right = [Double](repeating: 0, count: 8)
        stateL = [Double](repeating: 0, count: 12)
        stateR = [Double](repeating: 0, count: 12)
        processSOS(biquad + gain + unity, sections: 3, stateL: &stateL, stateR: &stateR, left: &left, right: &right, frames: 8)
        #expect(left == gained)
        #expect(right == [Double](repeating: 0, count: 8))
        #expect(stateL == [0, 0, 0, 0.0078125, 0, 0.0078125, 0, 0.015625, 0, 0.015625, 0, 0.015625])
        #expect(stateR == [Double](repeating: 0, count: 12))
    }

    func processSOS(
        _ coeffs: [Double],
        sections: Int32,
        stateL: inout [Double],
        stateR: inout [Double],
        left: inout [Double],
        right: inout [Double],
        frames: Int32
    ) {
        coeffs.withUnsafeBufferPointer { c in
            stateL.withUnsafeMutableBufferPointer { sl in
                stateR.withUnsafeMutableBufferPointer { sr in
                    left.withUnsafeMutableBufferPointer { l in
                        right.withUnsafeMutableBufferPointer { r in
                            quantap_dsp_tone_eq_process_sos(
                                c.baseAddress!,
                                sections,
                                sl.baseAddress!,
                                sr.baseAddress!,
                                l.baseAddress!,
                                r.baseAddress!,
                                frames
                            )
                        }
                    }
                }
            }
        }
    }

    @Test func cppFirstOrderCutAndFIRMagnitudeDbAndToneBlob() {
        var coeff = QuantapToneSOSCoeff()
        #expect(quantap_tone_sos_make_first_order(3, 0, 100, StreamFormat.dvdRate, &coeff) == 0)
        #expect(quantap_tone_sos_make_first_order(0, 1, 100, StreamFormat.dvdRate, &coeff) == 0)
        #expect(quantap_tone_sos_make_first_order(4, 1, 1_000, StreamFormat.dvdRate, nil) == 0)

        for kind in [DSPToneKind.lowCut, .highCut] {
            let band = DSPToneBand(enabled: true, kind: kind, frequency: 250, gainDb: 0, q: 0.707, slope: 6)
            let sections = DSPToneSOS.makeAll(band: band, sampleRate: StreamFormat.dvdRate)
            #expect(sections.count == 1, "6 dB/oct \(kind) is one first-order section")
            guard let sos = sections.first else { continue }
            #expect(quantap_tone_sos_make_first_order(DSPToneSOS.kindCode(kind), 1, 250, StreamFormat.dvdRate, &coeff) == 1)
            #expect(sos == DSPToneSOS(b0: coeff.b0, b1: coeff.b1, b2: coeff.b2, a1: coeff.a1, a2: coeff.a2))
            #expect(sos.b2 == 0)
            #expect(sos.a2 == 0)
            if kind == .lowCut {
                #expect(sos.b0 + sos.b1 == 0, "low cut has a zero at DC")
            } else {
                #expect(sos.b0 - sos.b1 == 0, "high cut has a zero at Nyquist")
            }
            let cornerDb = 20 * log10(sos.magnitude(atHz: 250, sampleRate: StreamFormat.dvdRate))
            #expect(abs(cornerDb - (20 * log10(0.5.squareRoot()))) <= 1e-9)
        }

        #expect(quantap_tone_fir_magnitude_db(nil, 0, 1_000, StreamFormat.dvdRate, 0) == -120)
        #expect(abs(quantap_tone_fir_magnitude_db(nil, 0, 1_000, StreamFormat.dvdRate, 0.5) - (20 * log10(0.5))) <= 1e-12)
        let ir: [Double] = [0.25, 0.5, 0.25]
        let omega = 2 * Double.pi * 1_000 / StreamFormat.dvdRate
        let expectedDb = 20 * log10(0.5 * (1 + cos(omega)))
        let viaCpp = ir.withUnsafeBufferPointer { buf in
            quantap_tone_fir_magnitude_db(buf.baseAddress, Int32(buf.count), 1_000, StreamFormat.dvdRate, 1.0)
        }
        #expect(abs(viaCpp - expectedDb) <= 1e-12)

        let stereoDesign = DSPToneDesign(
            curve: .default,
            sampleRate: StreamFormat.dvdRate,
            sections: [],
            sosCoeffs: [],
            graphicIR: [1.0, 0.0, 0.0, 0.0],
            graphicIRR: [0.0, 0.5, 0.0, 0.0],
            trimGain: 0.75,
            bypass: false,
            kindLabel: "Stereo IR"
        )
        stereoDesign.withToneBlob { blobPtr in
            #expect(blobPtr.pointee.bypass == 0)
            #expect(blobPtr.pointee.nTaps == 4)
            #expect(blobPtr.pointee.ir != nil)
            #expect(blobPtr.pointee.irR != nil)
            #expect(blobPtr.pointee.ir?[0] == 1.0)
            #expect(blobPtr.pointee.irR?[1] == 0.5)
        }
    }

    @Test func toneLiveSpectrumSamplerComputesBoostCutDiffs() {
        let plot = DSPTonePlot(size: CGSize(width: 400, height: 156), minHz: 20, maxHz: 24_000)
        #expect(DSPToneLiveSpectrumSampler.sample(frame: .silent, plot: plot).isEmpty)

        var frame = SpectrumFrame.silent
        let bins = 513
        frame.tap = SpectrumLane(
            db: [Float](repeating: -40, count: bins),
            dbSecondary: [],
            sampleRate: 48_000,
            fftSize: 1_024
        )
        frame.tone = SpectrumLane(
            db: [Float](repeating: -34, count: bins),
            dbSecondary: [],
            sampleRate: 48_000,
            fftSize: 1_024
        )
        let boostPoints = DSPToneLiveSpectrumSampler.sample(frame: frame, plot: plot, count: 32)
        #expect(boostPoints.count == 32)
        let boostMid = boostPoints[16]
        #expect(abs((boostMid.deltaDb ?? 0) - 6.0) < 0.01)
        #expect((boostMid.toneY ?? 0) < (boostMid.tapY ?? 0))

        frame.tone.db = [Float](repeating: -46, count: bins)
        let cutPoints = DSPToneLiveSpectrumSampler.sample(frame: frame, plot: plot, count: 32)
        let cutMid = cutPoints[16]
        #expect(abs((cutMid.deltaDb ?? 0) - -6.0) < 0.01)
        #expect((cutMid.toneY ?? 0) > (cutMid.tapY ?? 0))

        // Narrow high-frequency single-bin spike must be preserved by per-column peak-hold.
        var spikeTap = [Float](repeating: -60, count: bins)
        spikeTap[300] = -12
        frame.tap.db = spikeTap
        frame.tone.db = [Float](repeating: -60, count: bins)
        let spikePoints = DSPToneLiveSpectrumSampler.sample(frame: frame, plot: plot, count: 160)
        let minTapY = spikePoints.compactMap(\.tapY).min() ?? .infinity
        let expectedPeakY = DSPToneLiveSpectrumSampler.y(forDbfs: -12, in: plot)
        #expect(abs(minTapY - expectedPeakY) < 0.5)

        // 96 kHz ultrasonic content (-108 dBFS up to 48 kHz) must not be trimmed off early.
        let plot96 = DSPTonePlot(size: CGSize(width: 400, height: 156), minHz: 20, maxHz: 48_000)
        var frame96 = SpectrumFrame.silent
        frame96.tap = SpectrumLane(
            db: [Float](repeating: -108, count: bins),
            dbSecondary: [],
            sampleRate: 96_000,
            fftSize: 1_024
        )
        let points96 = DSPToneLiveSpectrumSampler.sample(frame: frame96, plot: plot96, count: 160)
        #expect(points96.suffix(24).allSatisfy { $0.tapY != nil })
    }

    @Test func toneUndoStackCapsAtTwentyAndCoalescesDrags() {
        var stack = DSPToneUndoStack()
        var current = DSPToneCurve.default

        for i in 1...25 {
            var next = current
            next.trimDb = Double(i) * 0.25
            stack.record(previous: current, current: next, now: Double(i))
            current = next
        }
        #expect(stack.undoStack.count == DSPToneUndoStack.maxDepth)
        #expect(stack.canUndo)
        #expect(!stack.canRedo)

        var undone: [DSPToneCurve] = []
        while let restored = stack.undo(current: current) {
            undone.append(restored)
            current = restored
        }
        #expect(undone.count == DSPToneUndoStack.maxDepth)
        #expect(abs(current.trimDb - 5 * 0.25) < 1e-9)
        #expect(!stack.canUndo)
        #expect(stack.canRedo)

        let redone = stack.redo(current: current)
        #expect(redone != nil)
        if let redone {
            current = redone
        }
        #expect(abs(current.trimDb - 6 * 0.25) < 1e-9)

        // Recording a new edit clears redo history.
        var branch = current
        branch.on.toggle()
        stack.record(previous: current, current: branch, now: 100)
        current = branch
        #expect(!stack.canRedo)

        // Rapid drag updates with the same coalesceKey within 0.45s collapse into one undo step.
        let beforeDrag = current
        for step in 1...4 {
            var dragged = current
            dragged.bands[0].gainDb = Double(step)
            stack.record(
                previous: current,
                current: dragged,
                coalesceKey: "band:0",
                now: 200.0 + Double(step) * 0.1
            )
            current = dragged
        }
        let afterUndoDrag = stack.undo(current: current)
        #expect(afterUndoDrag == beforeDrag)
    }

    @Test func abxSessionComputesExactBinomialPValuesAndBlindState() {
        var abx = DSPABXSession()
        let seq = [true, false, true, true, false, true, false, true, false, true]
        var cursor = 0
        let nextRand: () -> Bool = {
            let v = seq[cursor % seq.count]
            cursor += 1
            return v
        }
        abx.start(totalTrials: 10, nextRandom: nextRand)
        #expect(abx.isRunning)
        #expect(!abx.isRevealed)
        #expect(abx.effectiveListenIsB(for: .a) == false)
        #expect(abx.effectiveListenIsB(for: .b) == true)
        #expect(abx.effectiveListenIsB(for: .x) == true)

        for i in 0..<10 {
            let answer = seq[i]
            abx.vote(guessIsB: answer, nextRandom: nextRand)
        }
        #expect(!abx.isRunning)
        #expect(abx.isRevealed)
        #expect(abx.trials.count == 10)
        #expect(abx.correctCount == 10)
        #expect(abs(abx.pValue - (1.0 / 1_024.0)) < 1e-6)

        // 9 / 10 = (1 + 10) / 1024 = 11 / 1024
        cursor = 0
        abx.start(totalTrials: 10, nextRandom: nextRand)
        for i in 0..<10 {
            let answer = i == 0 ? !seq[i] : seq[i]
            abx.vote(guessIsB: answer, nextRandom: nextRand)
        }
        #expect(abx.correctCount == 9)
        #expect(abs(abx.pValue - (11.0 / 1_024.0)) < 1e-6)

        // Early finish reveals current trials.
        cursor = 0
        abx.start(totalTrials: 10, nextRandom: nextRand)
        abx.vote(guessIsB: seq[0], nextRandom: nextRand)
        abx.revealEarly()
        #expect(!abx.isRunning)
        #expect(abx.isRevealed)
        #expect(abx.trials.count == 1)
    }

    @Test func toneUndoStackReferencedConvolutionIDsAndCoalesceBoundaries() {
        var stack = DSPToneUndoStack()
        let id1 = UUID()
        let id2 = UUID()
        let base = DSPToneCurve.default

        var conv1 = base
        conv1.convolution = DSPToneConvolution(
            id: id1, name: "IR 1", fileName: "ir1.wav", fileSampleRate: 48_000, channelCount: 2, tapCountAtFileRate: 64
        )
        var conv2 = base
        conv2.convolution = DSPToneConvolution(
            id: id2, name: "IR 2", fileName: "ir2.wav", fileSampleRate: 48_000, channelCount: 2, tapCountAtFileRate: 64
        )

        stack.record(previous: base, current: conv1, coalesceKey: "conv", now: 100.0)
        stack.record(previous: conv1, current: conv2, coalesceKey: "band:0", now: 100.1)
        stack.record(previous: conv2, current: base, coalesceKey: "band:0", now: 101.0)
        #expect(stack.referencedConvolutionIDs.contains(id1))
        #expect(stack.referencedConvolutionIDs.contains(id2))

        _ = stack.undo(current: conv2)
        #expect(stack.referencedConvolutionIDs.contains(id2))
        stack.record(previous: base, current: conv1, coalesceKey: "band:1", now: 101.1)
        #expect(!stack.referencedConvolutionIDs.contains(id2))
    }

    @Test func liveSpectrumSamplerEdgeCases() {
        let scratch = DSPToneLiveSpectrumSampler.Scratch()
        let zeroPlot = DSPTonePlot(size: .zero, minHz: DSPToneBand.minHz, maxHz: 20_000)
        DSPToneLiveSpectrumSampler.sample(frame: .silent, plot: zeroPlot, count: 8, into: scratch)
        #expect(scratch.points.isEmpty)

        let plot = DSPTonePlot(size: CGSize(width: 240, height: 120), minHz: DSPToneBand.minHz, maxHz: 20_000)
        DSPToneLiveSpectrumSampler.sample(frame: .silent, plot: plot, count: 1, into: scratch)
        #expect(scratch.points.isEmpty)

        var frame = SpectrumFrame.silent
        frame.tap = SpectrumLane(db: [-40, .nan, -30], dbSecondary: [], sampleRate: 48_000, fftSize: 8)
        DSPToneLiveSpectrumSampler.sample(frame: frame, plot: plot, count: 16, into: scratch)
        #expect(scratch.points.count == 16)
        #expect(scratch.points.allSatisfy { $0.tapY != nil && $0.toneY == nil && $0.deltaDb == nil })
        #expect(scratch.points.allSatisfy { $0.x.isFinite && ($0.tapY?.isFinite ?? true) })
    }

    @Test
    func tonePlot2DHitTestRejectsDistantYAndPicksNearest2D() {
        let plot = DSPTonePlot(size: CGSize(width: 400, height: 156), minHz: 20, maxHz: 24_000)
        let b0 = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6.0, q: 1.0)
        let b1 = DSPToneBand(enabled: true, kind: .peak, frequency: 1_050, gainDb: -6.0, q: 1.0)
        let bands = [b0, b1]

        let p0 = CGPoint(x: plot.x(forHz: 1_000), y: plot.y(forDb: 6.0))
        let p1 = CGPoint(x: plot.x(forHz: 1_050), y: plot.y(forDb: -6.0))
        #expect(plot.hitTest(p0, bands: bands) == 0)
        #expect(plot.hitTest(p1, bands: bands) == 1)

        // Far above both dots at the same X must miss instead of snapping in 1D.
        let farAbove = CGPoint(x: p0.x, y: plot.topPad)
        #expect(plot.hitTest(farAbove, bands: bands) == nil)
    }

    @Test func droppedCascadeBandBypassesTheDesign() {
        let catalog: [Double] = [
            StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.cdTimes2, StreamFormat.dvdTimes2,
            StreamFormat.cdTimes4, StreamFormat.dvdTimes4, StreamFormat.cdTimes8, StreamFormat.dvdTimes8,
            StreamFormat.cdTimes16, StreamFormat.dvdTimes16,
        ]
        for rate in catalog {
            var curve = DSPToneCurve.default
            curve.on = true
            curve.bands = [
                DSPToneBand(enabled: true, kind: .lowCut, frequency: 80, gainDb: 0, q: 0.707, slope: 24),
            ]
            let design = DSPToneDesign.make(curve: curve, sampleRate: rate)
            #expect(design.sections.count == 2, "24 dB/oct low cut at \(rate)")
            #expect(!(design.bypass))

            var quiet = DSPToneCurve.default
            quiet.on = true
            quiet.bands = [
                DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 0, q: 1),
            ]
            let quietDesign = DSPToneDesign.make(curve: quiet, sampleRate: rate)
            #expect(quietDesign.sections.isEmpty)

            var peak = DSPToneCurve.default
            peak.on = true
            peak.bands = DSPToneCurve.defaultGrid
            peak.bands[5] = DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1)
            let peakDesign = DSPToneDesign.make(curve: peak, sampleRate: rate)
            #expect(peakDesign.sections.count == 1, "default grid peak at \(rate)")
            #expect(!(peakDesign.bypass))
        }
    }

    @Test func linearPhasePEQSynthesizesSymmetricFIRAndCodableRoundTrips() throws {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.linearPhase = true
        curve.bands = [
            DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 6, q: 1.5),
            DSPToneBand(enabled: true, kind: .lowShelf, frequency: 120, gainDb: -3, q: 0.707),
        ]
        let design = DSPToneDesign.make(curve: curve, sampleRate: StreamFormat.dvdRate)
        #expect(!design.bypass)
        #expect(design.kindLabel == "linear-peq")
        #expect(design.graphicIR.count == DSPToneGraphicKernel.tapCount(sampleRate: StreamFormat.dvdRate, linearPhase: true) - 1)
        #expect(design.graphicIR.count % 2 == 1)

        // Verify linear-phase symmetry of the synthesized Type I odd-length FIR.
        let n = design.graphicIR.count
        for i in 0..<(n / 2) {
            #expect(abs(design.graphicIR[i] - design.graphicIR[n - 1 - i]) < 1e-12)
        }

        // Magnitude query on the design stays accurate via retained sections.
        #expect(abs(design.magnitudeDb(atHz: 1_000) - 6.0) < 0.25)

        // Tone blob dispatches FIR with zero SOS sections.
        design.withToneBlob { blob in
            #expect(blob.pointee.nSections == 0)
            #expect(blob.pointee.sos == nil)
            #expect(blob.pointee.nTaps == Int32(n))
            #expect(blob.pointee.ir != nil)
        }

        // Default is Linear-phase; explicit Min encodes linearPhase:false and round-trips cleanly.
        #expect(DSPToneCurve.default.linearPhase)
        var minCurve = curve
        minCurve.linearPhase = false
        let minJSON = try JSONEncoder().encode(minCurve)
        let minJSONString = try #require(String(data: minJSON, encoding: .utf8))
        #expect(minJSONString.contains("linearPhase"))
        let decodedMin = try JSONDecoder().decode(DSPToneCurve.self, from: minJSON)
        #expect(!decodedMin.linearPhase)

        // Legacy JSON omitting linearPhase defaults to true (Linear-phase).
        let legacyJSONString = minJSONString.replacingOccurrences(of: ",\"linearPhase\":false", with: "")
            .replacingOccurrences(of: "\"linearPhase\":false,", with: "")
        let decodedLegacy = try JSONDecoder().decode(DSPToneCurve.self, from: Data(legacyJSONString.utf8))
        #expect(decodedLegacy.linearPhase)

        let linJSON = try JSONEncoder().encode(curve)
        let decodedLin = try JSONDecoder().decode(DSPToneCurve.self, from: linJSON)
        #expect(decodedLin.linearPhase)

        // flattened() preserves linearPhase.
        #expect(curve.flattened().linearPhase)

        // Multi-rate FIR symmetry (Type I odd length) including 384 kHz.
        for rate in [StreamFormat.cdRate, StreamFormat.dvdRate, StreamFormat.dvdTimes2, StreamFormat.dvdTimes4, StreamFormat.dvdTimes8] {
            let d = DSPToneDesign.make(curve: curve, sampleRate: rate)
            #expect(d.kindLabel == "linear-peq")
            let len = d.graphicIR.count
            #expect(len == DSPToneGraphicKernel.tapCount(sampleRate: rate, linearPhase: true) - 1)
            #expect(len % 2 == 1)
            for i in 0..<(len / 2) {
                #expect(abs(d.graphicIR[i] - d.graphicIR[len - 1 - i]) < 1e-12)
            }
        }

        func firMagnitudeDb(_ ir: [Double], hz: Double, sampleRate: Double) -> Double {
            let w = 2.0 * Double.pi * hz / sampleRate
            var re = 0.0
            var im = 0.0
            for (k, h) in ir.enumerated() {
                re += h * cos(w * Double(k))
                im -= h * sin(w * Double(k))
            }
            return 20.0 * log10(max(hypot(re, im), 1e-12))
        }
        let peakDb = firMagnitudeDb(design.graphicIR, hz: 1_000, sampleRate: StreamFormat.dvdRate)
        let shelfDb = firMagnitudeDb(design.graphicIR, hz: 120, sampleRate: StreamFormat.dvdRate)
        #expect(abs(peakDb - design.magnitudeDb(atHz: 1_000)) < 0.5)
        #expect(abs(shelfDb - design.magnitudeDb(atHz: 120)) < 0.5)

        // High-shelf near Nyquist must NOT have a Type II zero.
        var hiShelf = DSPToneCurve.default
        hiShelf.on = true
        hiShelf.linearPhase = true
        hiShelf.bands = [DSPToneBand(enabled: true, kind: .highShelf, frequency: 10_000, gainDb: 6, q: 0.707)]
        let hiDesign = DSPToneDesign.make(curve: hiShelf, sampleRate: StreamFormat.dvdRate)
        let hiTarget = hiDesign.magnitudeDb(atHz: 22_000)
        let hiActual = firMagnitudeDb(hiDesign.graphicIR, hz: 22_000, sampleRate: StreamFormat.dvdRate)
        #expect(abs(hiActual - hiTarget) < 0.75)

        // Sharp high-Q peak must be exact (direct per-bin SOS evaluation, no coarse log-grid flattening).
        var sharp = DSPToneCurve.default
        sharp.on = true
        sharp.linearPhase = true
        sharp.bands = [DSPToneBand(enabled: true, kind: .peak, frequency: 3_000, gainDb: 6, q: 12)]
        let sharpDesign = DSPToneDesign.make(curve: sharp, sampleRate: StreamFormat.dvdRate)
        let sharpActual = firMagnitudeDb(sharpDesign.graphicIR, hz: 3_000, sampleRate: StreamFormat.dvdRate)
        #expect(abs(sharpActual - 6.0) < 0.5)

        // End-to-end audio processing through DSPParametricEQ with linear-peq.
        let eq = DSPParametricEQ(sampleRate: StreamFormat.dvdRate)
        eq.adopt(design: design)
        let nFrames = 12_288
        var outL = [Double](repeating: 0, count: nFrames)
        var outR = [Double](repeating: 0, count: nFrames)
        for i in 0..<nFrames {
            let s = 0.25 * sin(2.0 * Double.pi * 1_000.0 * Double(i) / StreamFormat.dvdRate)
            outL[i] = s
            outR[i] = s
        }
        eq.process(left: &outL, right: &outR, frames: nFrames)
        let allLFinite = outL.allSatisfy(\.isFinite)
        let allRFinite = outR.allSatisfy(\.isFinite)
        #expect(allLFinite)
        #expect(allRFinite)
        let tailPeak = outL.suffix(1_024).map(abs).max() ?? 0
        #expect(tailPeak > 0.35 && tailPeak < 0.65)

        // Flat curve stays bypassed even when linearPhase is enabled.
        var flat = DSPToneCurve.default
        flat.on = true
        flat.linearPhase = true
        let flatDesign = DSPToneDesign.make(curve: flat, sampleRate: StreamFormat.dvdRate)
        #expect(flatDesign.bypass)
        #expect(flatDesign.graphicIR.isEmpty)

        // Graphic EQ with linearPhase produces Type I odd-length symmetric FIR matching target gain.
        var graphic = DSPToneCurve.default
        graphic.on = true
        graphic.linearPhase = false
        graphic.graphicNodes = [
            DSPToneGraphicNode(hz: 100, db: 0),
            DSPToneGraphicNode(hz: 1_000, db: 3),
            DSPToneGraphicNode(hz: 10_000, db: 0),
        ]
        let graphicMinDesign = DSPToneDesign.make(curve: graphic, sampleRate: StreamFormat.dvdRate)
        #expect(!graphicMinDesign.bypass)
        #expect(graphicMinDesign.kindLabel != "linear-peq")
        #expect(graphicMinDesign.kindLabel != "linear-graphic")

        graphic.linearPhase = true
        let graphicLinDesign = DSPToneDesign.make(curve: graphic, sampleRate: StreamFormat.dvdRate)
        #expect(!graphicLinDesign.bypass)
        #expect(graphicLinDesign.kindLabel == "linear-graphic")
        let gn = graphicLinDesign.graphicIR.count
        #expect(gn == DSPToneGraphicKernel.tapCount(sampleRate: StreamFormat.dvdRate, linearPhase: true) - 1)
        #expect(gn % 2 == 1)
        for i in 0..<(gn / 2) {
            #expect(abs(graphicLinDesign.graphicIR[i] - graphicLinDesign.graphicIR[gn - 1 - i]) < 1e-12)
        }
        let g1k = firMagnitudeDb(graphicLinDesign.graphicIR, hz: 1_000, sampleRate: StreamFormat.dvdRate)
        #expect(abs(g1k - 3.0) < 0.5)
    }

    @Test func dsdPCMFilterPhaseEncodesNegativeLowPass() {
        #expect(DSDPCMFilterPhase.linear.encodeLowPassHz(.auto) == 0)
        #expect(DSDPCMFilterPhase.linear.encodeLowPassHz(.khz24) == 24_000)
        #expect(DSDPCMFilterPhase.linear.encodeLowPassHz(.khz30) == 30_000)
        #expect(DSDPCMFilterPhase.minimum.encodeLowPassHz(.auto) == -1)
        #expect(DSDPCMFilterPhase.minimum.encodeLowPassHz(.khz24) == -24_000)
        #expect(DSDPCMFilterPhase.minimum.encodeLowPassHz(.khz30) == -30_000)
        #expect(DSDPCMFilterPhase.minimum.encodeLowPassHz(.khz50) == -50_000)
        #expect(DSDPCMFilterPhase.minimum.encodeLowPassHz(.khz70) == -70_000)
        #expect(DSDPCMFilterPhase.clamped(99) == .linear)
        #expect(DSDPCMFilterPhase.clamped(1) == .minimum)
    }

    @Test @MainActor func linearPhaseTogglePreservesMatchedHeadphoneProfile() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        defer {
            session.localLibrary.stop()
            session.http.stop()
            quantap_source_to_sink_test_clear_slots()
        }
        var curve = DSPToneCurve.shippedHeadphones()
        curve.linearPhase = false
        let preset = DSPToneUserConfig(
            id: UUID(),
            name: "Sony WH-1000XM5",
            curve: curve,
            author: "Oratory1990",
            sourceKind: "opra"
        )
        session.dsp.setDSPToneUserConfigs([preset])
        session.applyDSPToneUserConfig(preset)
        #expect(session.dsp.matchedDSPToneUserConfig?.id == preset.id)

        session.setToneLinearPhase(true)
        #expect(session.dsp.dspTone.linearPhase)
        #expect(session.dsp.matchedDSPToneUserConfig?.id == preset.id)
        #expect(session.dsp.matchedDSPToneUserConfig?.name == "Sony WH-1000XM5")

        session.setToneLinearPhase(false)
        #expect(!session.dsp.dspTone.linearPhase)
        #expect(session.dsp.matchedDSPToneUserConfig?.id == preset.id)
    }
}
