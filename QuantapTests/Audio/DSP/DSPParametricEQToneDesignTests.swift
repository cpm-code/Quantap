import CoreGraphics
@testable import Quantap
import Testing

extension DSPParametricEQTests {
    @Test func toneDesignIsAValueAndAdoptSwapsWithoutRedesign() {
        var peak = DSPToneCurve.default
        peak.on = true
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
}
