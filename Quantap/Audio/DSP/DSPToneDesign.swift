import Foundation

typealias DSPToneSOS = QuantapToneSOSCoeff

extension QuantapToneSOSCoeff: @retroactive Equatable {
    public static func == (lhs: QuantapToneSOSCoeff, rhs: QuantapToneSOSCoeff) -> Bool {
        lhs.b0 == rhs.b0 && lhs.b1 == rhs.b1 && lhs.b2 == rhs.b2 && lhs.a1 == rhs.a1 && lhs.a2 == rhs.a2
    }

    static let identity = DSPToneSOS(b0: 1, b1: 0, b2: 0, a1: 0, a2: 0)

    static func kindCode(_ kind: DSPToneKind) -> Int32 {
        switch kind {
        case .peak: 0
        case .lowShelf: 1
        case .highShelf: 2
        case .lowCut: 3
        case .highCut: 4
        case .notch: 5
        case .bandPass: 6
        case .bandStop: 7
        @unknown default:
            0
        }
    }

    static func make(band: DSPToneBand, sampleRate: Double) -> DSPToneSOS? {
        var coeff = QuantapToneSOSCoeff(b0: 0, b1: 0, b2: 0, a1: 0, a2: 0)
        let kind = kindCode(band.kind)
        let topology: Int32 = band.topology == .analogMatched && band.kind.usesTopology ? 1 : 0
        guard quantap_tone_sos_make(
            kind,
            topology,
            band.enabled ? 1 : 0,
            band.frequency,
            band.gainDb,
            band.q,
            sampleRate,
            &coeff
        ) != 0 else { return nil }
        return coeff
    }

    static func makeAll(band: DSPToneBand, sampleRate: Double) -> [DSPToneSOS] {
        var coeffs = Array(repeating: QuantapToneSOSCoeff(b0: 0, b1: 0, b2: 0, a1: 0, a2: 0), count: 8)
        let topology: Int32 = band.topology == .analogMatched && band.kind.usesTopology ? 1 : 0
        let n = coeffs.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return 0 }
            return quantap_tone_sos_make_all(
                kindCode(band.kind),
                topology,
                band.enabled ? 1 : 0,
                band.frequency,
                band.gainDb,
                band.q,
                Int32(band.slope ?? 12),
                sampleRate,
                base,
                Int32(buf.count)
            )
        }
        return n > 0 ? Array(coeffs.prefix(Int(n))) : []
    }

    func magnitude(atHz frequency: Double, sampleRate: Double) -> Double {
        var coeff = self
        return quantap_tone_sos_coeff_magnitude(&coeff, frequency, sampleRate)
    }

    static func analogLowpassMag(omega: Double, omega0: Double, q: Double) -> Double {
        quantap_tone_analog_lowpass(omega, omega0, q)
    }

    static func analogHighpassMag(omega: Double, omega0: Double, q: Double) -> Double {
        quantap_tone_analog_highpass(omega, omega0, q)
    }

    static func analogPeakMag(omega: Double, omega0: Double, q: Double, gainLinear: Double) -> Double {
        quantap_tone_analog_peak(omega, omega0, q, gainLinear)
    }

    static func analogLowShelfMag(omega: Double, omega0: Double, q: Double, gainLinear: Double) -> Double {
        quantap_tone_analog_low_shelf(omega, omega0, q, gainLinear)
    }

    static func analogHighShelfMag(omega: Double, omega0: Double, q: Double, gainLinear: Double) -> Double {
        quantap_tone_analog_high_shelf(omega, omega0, q, gainLinear)
    }
}

enum DSPToneGraphicKernel {
    /// 44.1 / 48 kHz length.
    static var tapCount: Int {
        Int(quantap_tone_graphic_tap_count())
    }

    static func tapCount(sampleRate: Double) -> Int {
        Int(quantap_tone_graphic_tap_count_for_rate(sampleRate))
    }

    static func make(nodes: [DSPToneGraphicNode], sampleRate: Double) -> [Double] {
        var ir = [Double](repeating: 0, count: tapCount(sampleRate: sampleRate))
        let hz = nodes.map(\.hz)
        let db = nodes.map(\.db)
        hz.withUnsafeBufferPointer { h in
            db.withUnsafeBufferPointer { d in
                ir.withUnsafeMutableBufferPointer { o in
                    guard let base = o.baseAddress else { return }
                    quantap_tone_graphic_make(h.baseAddress, d.baseAddress, Int32(nodes.count), sampleRate, base)
                }
            }
        }
        return ir
    }
}

struct DSPToneDesign: Sendable {
    var curve: DSPToneCurve
    var sampleRate: Double
    var sections: [DSPToneSOS]
    var sosCoeffs: [Double]
    var graphicIR: [Double]
    var graphicIRR: [Double]
    var trimGain: Double
    var bypass: Bool
    var kindLabel: String

    static func make(curve: DSPToneCurve, sampleRate: Double) -> DSPToneDesign {
        let sr = max(sampleRate.isFinite ? sampleRate : 1, 1)
        let clamped = curve.clamped(sampleRate: sr)
        let trimGain = DSPAmplitude.fromDecibels(clamped.trimDb)
        let sections: [DSPToneSOS]
        let graphicIR: [Double]
        let graphicIRR: [Double]
        if clamped.usesConvolution {
            if let meta = clamped.convolution,
               let pair = DSPConvolutionImport.sourceRateIR(meta, sourceRate: sr) {
                graphicIR = pair.left
                graphicIRR = pair.right ?? []
            } else {
                graphicIR = []
                graphicIRR = []
            }
            sections = []
        } else if clamped.usesGraphicEQ {
            graphicIR = DSPToneGraphicKernel.make(nodes: clamped.graphicNodes, sampleRate: sr)
            graphicIRR = []
            sections = []
        } else {
            graphicIR = []
            graphicIRR = []
            sections = clamped.bands.flatMap { DSPToneSOS.makeAll(band: $0, sampleRate: sr) }
        }
        var classified = QuantapToneDesignClass()
        quantap_tone_design_classify(
            clamped.isShaping ? 1 : 0,
            clamped.usesConvolution ? 1 : 0,
            Int32(clamping: graphicIR.count),
            Int32(clamping: sections.count),
            trimGain,
            &classified
        )
        let bypass = classified.bypass != 0
        let kindLabel = withUnsafePointer(to: classified.kind) { ptr in
            String(cString: UnsafeRawPointer(ptr).assumingMemoryBound(to: CChar.self))
        }
        return DSPToneDesign(
            curve: clamped,
            sampleRate: sr,
            sections: sections,
            sosCoeffs: sections.flatMap { [$0.b0, $0.b1, $0.b2, $0.a1, $0.a2] },
            graphicIR: graphicIR,
            graphicIRR: graphicIRR,
            trimGain: trimGain,
            bypass: bypass,
            kindLabel: kindLabel
        )
    }

    func matchesRate(_ rate: Double) -> Bool {
        LocalDACClock.rateMatches(rate, sampleRate)
    }

    /// Evaluates combined magnitude in dB (using the left IR channel for stereo convolution).
    func magnitudeDb(atHz frequency: Double) -> Double {
        let hz = curve.graphicNodes.map(\.hz)
        let db = curve.graphicNodes.map(\.db)
        return sections.withUnsafeBufferPointer { sec in
            graphicIR.withUnsafeBufferPointer { ir in
                hz.withUnsafeBufferPointer { h in
                    db.withUnsafeBufferPointer { d in
                        sec.withMemoryRebound(to: QuantapToneSOSCoeff.self) { coeffs in
                            quantap_tone_design_magnitude_db(
                                bypass ? 1 : 0,
                                curve.usesConvolution ? 1 : 0,
                                curve.usesGraphicEQ ? 1 : 0,
                                frequency,
                                sampleRate,
                                trimGain,
                                ir.baseAddress,
                                Int32(graphicIR.count),
                                h.baseAddress,
                                d.baseAddress,
                                Int32(h.count),
                                coeffs.baseAddress,
                                Int32(sections.count)
                            )
                        }
                    }
                }
            }
        }
    }

    func withToneBlob<R>(_ body: (UnsafePointer<QuantapToneBlob>) -> R) -> R {
        sosCoeffs.withUnsafeBufferPointer { sos in
            graphicIR.withUnsafeBufferPointer { ir in
                graphicIRR.withUnsafeBufferPointer { irR in
                    kindLabel.withCString { kind in
                        var blob = QuantapToneBlob(
                            sos: sos.baseAddress,
                            nSections: Int32(sections.count),
                            ir: ir.baseAddress,
                            nTaps: Int32(graphicIR.count),
                            trimGain: trimGain,
                            bypass: bypass ? 1 : 0,
                            kind: kind,
                            irR: graphicIRR.count == graphicIR.count && !graphicIRR.isEmpty ? irR.baseAddress : nil
                        )
                        return withUnsafePointer(to: &blob, body)
                    }
                }
            }
        }
    }
}

enum DSPToneGraphicEngine: CaseIterable, Sendable {
    case fft
    case timeDomain

    static let live = DSPToneGraphicEngine.fft
}

extension DSPToneDesign {
    func magnitudeTrace(minHz: Double, maxHz: Double, count: Int) -> [(hz: Double, db: Double)] {
        let steps = max(count, 2)
        let points = steps + 1
        var hzOut = [Double](repeating: 0, count: points)
        var dbOut = [Double](repeating: 0, count: points)
        let nodeHz = curve.graphicNodes.map(\.hz)
        let nodeDb = curve.graphicNodes.map(\.db)
        let written = sections.withUnsafeBufferPointer { sec in
            graphicIR.withUnsafeBufferPointer { ir in
                nodeHz.withUnsafeBufferPointer { h in
                    nodeDb.withUnsafeBufferPointer { d in
                        hzOut.withUnsafeMutableBufferPointer { hzBuf in
                            dbOut.withUnsafeMutableBufferPointer { dbBuf in
                                sec.withMemoryRebound(to: QuantapToneSOSCoeff.self) { coeffs in
                                    quantap_tone_magnitude_trace(
                                        bypass ? 1 : 0,
                                        curve.usesConvolution ? 1 : 0,
                                        curve.usesGraphicEQ ? 1 : 0,
                                        sampleRate,
                                        trimGain,
                                        ir.baseAddress,
                                        Int32(graphicIR.count),
                                        h.baseAddress,
                                        d.baseAddress,
                                        Int32(h.count),
                                        coeffs.baseAddress,
                                        Int32(sections.count),
                                        minHz,
                                        maxHz,
                                        Int32(count),
                                        hzBuf.baseAddress,
                                        dbBuf.baseAddress,
                                        Int32(points)
                                    )
                                }
                            }
                        }
                    }
                }
            }
        }
        let take = max(Int(written), 0)
        return (0..<take).map { (hzOut[$0], dbOut[$0]) }
    }

    func peakMagnitude(minHz: Double, maxHz: Double, count: Int) -> (hz: Double, db: Double) {
        var hz = 0.0
        var db = 0.0
        let nodeHz = curve.graphicNodes.map(\.hz)
        let nodeDb = curve.graphicNodes.map(\.db)
        sections.withUnsafeBufferPointer { sec in
            graphicIR.withUnsafeBufferPointer { ir in
                nodeHz.withUnsafeBufferPointer { h in
                    nodeDb.withUnsafeBufferPointer { d in
                        sec.withMemoryRebound(to: QuantapToneSOSCoeff.self) { coeffs in
                            quantap_tone_magnitude_peak(
                                bypass ? 1 : 0,
                                curve.usesConvolution ? 1 : 0,
                                curve.usesGraphicEQ ? 1 : 0,
                                sampleRate,
                                trimGain,
                                ir.baseAddress,
                                Int32(graphicIR.count),
                                h.baseAddress,
                                d.baseAddress,
                                Int32(h.count),
                                coeffs.baseAddress,
                                Int32(sections.count),
                                minHz,
                                maxHz,
                                Int32(count),
                                &hz,
                                &db
                            )
                        }
                    }
                }
            }
        }
        return (hz, db)
    }
}
