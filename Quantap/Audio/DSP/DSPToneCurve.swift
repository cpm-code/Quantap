import Foundation

enum DSPAmplitude {
    static func fromDecibels(_ db: Double) -> Double {
        quantap_tone_from_db(db)
    }
}

enum DSPToneTopology: String, Codable, Sendable {
    case cookbook
    case analogMatched

    var pickerLabel: String {
        switch self {
        case .cookbook: loc("Cookbook")
        case .analogMatched: loc("Analog-matched")
        }
    }
}

struct DSPToneGraphicNode: Equatable, Codable, Hashable, Sendable {
    var hz: Double
    var db: Double

    static func interpolateDb(_ hz: Double, freqs: [Double], gains: [Double]) -> Double {
        guard !freqs.isEmpty, freqs.count == gains.count else { return 0 }
        return freqs.withUnsafeBufferPointer { f in
            gains.withUnsafeBufferPointer { d in
                quantap_tone_interp_db(f.baseAddress, d.baseAddress, Int32(f.count), hz)
            }
        }
    }

    static func interpolateDb(_ hz: Double, nodes: [DSPToneGraphicNode]) -> Double {
        guard !nodes.isEmpty else { return 0 }
        var freqs: [Double] = []
        var gains: [Double] = []
        freqs.reserveCapacity(nodes.count)
        gains.reserveCapacity(nodes.count)
        for node in nodes {
            freqs.append(node.hz)
            gains.append(node.db)
        }
        return interpolateDb(hz, freqs: freqs, gains: gains)
    }
}

struct DSPToneCurve: Equatable, Codable, Hashable, Sendable {
    var on: Bool
    var trimDb: Double
    var bands: [DSPToneBand]
    var graphicNodes: [DSPToneGraphicNode]
    var convolution: DSPToneConvolution?
    var linearPhase: Bool
    var tiltDb: Double
    var bassDb: Double
    var trebleDb: Double

    static var defaultSlotCount: Int {
        Int(quantap_dsp_tone_curve_default_slot_count())
    }

    static var maxBandCount: Int {
        Int(quantap_dsp_tone_curve_max_band_count())
    }

    static var maxGraphicNodes: Int {
        Int(quantap_dsp_tone_curve_max_graphic_nodes())
    }

    static var minTrimDb: Double {
        quantap_dsp_tone_curve_min_trim_db()
    }

    static var maxTrimDb: Double {
        quantap_dsp_tone_curve_max_trim_db()
    }

    static func clampTrimDb(_ db: Double) -> Double {
        quantap_dsp_tone_curve_clamp_trim_db(db)
    }

    static var minTiltDb: Double {
        quantap_dsp_tone_curve_min_tilt_db()
    }

    static var maxTiltDb: Double {
        quantap_dsp_tone_curve_max_tilt_db()
    }

    static func clampTiltDb(_ db: Double) -> Double {
        quantap_dsp_tone_curve_clamp_tilt_db(db)
    }

    static var minShelfDb: Double {
        quantap_dsp_tone_curve_min_shelf_db()
    }

    static var maxShelfDb: Double {
        quantap_dsp_tone_curve_max_shelf_db()
    }

    static func clampShelfDb(_ db: Double) -> Double {
        quantap_dsp_tone_curve_clamp_shelf_db(db)
    }

    var hasVoicing: Bool {
        abs(tiltDb) >= 0.05 || abs(bassDb) >= 0.05 || abs(trebleDb) >= 0.05
    }

    static let `default` = DSPToneCurve(on: false, trimDb: 0, bands: defaultGrid, graphicNodes: [], convolution: nil)

    static var defaultGrid: [DSPToneBand] {
        var bands = [QuantapDSPToneBand](repeating: QuantapDSPToneBand(), count: defaultSlotCount)
        let count = quantap_dsp_tone_curve_default_grid(&bands, Int32(bands.count))
        return Array(bands.prefix(Int(count)))
    }

    var usesGraphicEQ: Bool {
        quantap_dsp_tone_curve_uses_graphic_eq(convolution == nil ? 0 : 1, Int32(graphicNodes.count)) != 0
    }

    var usesConvolution: Bool {
        convolution != nil
    }

    var shortBadge: String {
        if usesConvolution { return "IR" }
        if usesGraphicEQ { return "GEQ" }
        return "PEQ"
    }

    var cardActiveBadge: String {
        if usesConvolution { return "IR" }
        return "\(shortBadge) · \(linearPhase ? loc("Linear") : loc("Min"))"
    }

    var cardActiveHelp: String {
        if usesConvolution {
            return loc("Convolution IR — FIR is in the path.")
        }
        if usesGraphicEQ {
            return linearPhase
                ? loc("Graphic EQ — Linear-phase FIR is in the path.")
                : loc("Graphic EQ — Minimum-phase FIR is in the path.")
        }
        return linearPhase
            ? loc("Parametric EQ — Linear-phase FIR is in the path.")
            : loc("Parametric EQ — Minimum-phase IIR is in the path.")
    }

    var sectionTitle: String {
        if usesConvolution { return loc("EQ · Convolution") }
        if usesGraphicEQ { return loc("EQ · Graphic") }
        return loc("EQ · Parametric")
    }

    var explainerToneKindCode: Int32 {
        if usesConvolution { return 3 }
        if usesGraphicEQ { return 2 }
        return 1
    }

    var isShaping: Bool {
        if on, hasVoicing { return true }
        let dbs = graphicNodes.map(\.db)
        return dbs.withUnsafeBufferPointer { graphic in
            bands.withUnsafeBufferPointer { band in
                quantap_dsp_tone_curve_is_shaping(
                    on ? 1 : 0,
                    trimDb,
                    usesConvolution ? 1 : 0,
                    usesGraphicEQ ? 1 : 0,
                    graphic.baseAddress,
                    Int32(dbs.count),
                    band.baseAddress,
                    Int32(bands.count)
                ) != 0
            }
        }
    }

    static func trimCaption(_ trimDb: Double) -> String {
        QuantapCString.fill(24) { quantap_dsp_tone_curve_trim_caption(trimDb, $0, $1) }
    }

    var trimCaption: String {
        Self.trimCaption(trimDb)
    }

    func matchesBaseShape(of other: DSPToneCurve) -> Bool {
        on == other.on
            && trimDb == other.trimDb
            && bands == other.bands
            && graphicNodes == other.graphicNodes
            && convolution == other.convolution
    }

    func matchesShape(of other: DSPToneCurve) -> Bool {
        matchesBaseShape(of: other)
            && tiltDb == other.tiltDb
            && bassDb == other.bassDb
            && trebleDb == other.trebleDb
    }

    enum CodingKeys: String, CodingKey {
        case on, trimDb, bands, graphicNodes, convolution, linearPhase, tiltDb, bassDb, trebleDb
    }

    init(
        on: Bool,
        trimDb: Double,
        bands: [DSPToneBand],
        graphicNodes: [DSPToneGraphicNode] = [],
        convolution: DSPToneConvolution? = nil,
        linearPhase: Bool = true,
        tiltDb: Double = 0,
        bassDb: Double = 0,
        trebleDb: Double = 0
    ) {
        self.on = on
        self.trimDb = trimDb
        self.bands = bands
        self.graphicNodes = graphicNodes
        self.convolution = convolution
        self.linearPhase = linearPhase
        self.tiltDb = tiltDb
        self.bassDb = bassDb
        self.trebleDb = trebleDb
    }

    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        on = try c.decode(Bool.self, forKey: .on)
        trimDb = try c.decode(Double.self, forKey: .trimDb)
        bands = try c.decode([DSPToneBand].self, forKey: .bands)
        graphicNodes = try c.decodeIfPresent([DSPToneGraphicNode].self, forKey: .graphicNodes) ?? []
        convolution = try c.decodeIfPresent(DSPToneConvolution.self, forKey: .convolution)
        linearPhase = try c.decodeIfPresent(Bool.self, forKey: .linearPhase) ?? true
        tiltDb = try c.decodeIfPresent(Double.self, forKey: .tiltDb) ?? 0
        bassDb = try c.decodeIfPresent(Double.self, forKey: .bassDb) ?? 0
        trebleDb = try c.decodeIfPresent(Double.self, forKey: .trebleDb) ?? 0
    }

    func encode(to encoder: Encoder) throws {
        var c = encoder.container(keyedBy: CodingKeys.self)
        try c.encode(on, forKey: .on)
        try c.encode(trimDb, forKey: .trimDb)
        try c.encode(bands, forKey: .bands)
        if !graphicNodes.isEmpty { try c.encode(graphicNodes, forKey: .graphicNodes) }
        if let convolution { try c.encode(convolution, forKey: .convolution) }
        try c.encode(linearPhase, forKey: .linearPhase)
        if abs(tiltDb) >= 0.05 { try c.encode(tiltDb, forKey: .tiltDb) }
        if abs(bassDb) >= 0.05 { try c.encode(bassDb, forKey: .bassDb) }
        if abs(trebleDb) >= 0.05 { try c.encode(trebleDb, forKey: .trebleDb) }
    }

    private var paint: QuantapDSPToneCurvePresentation {
        QuantapDSPToneCurvePresentation(
            on: on ? 1 : 0,
            trimDb: trimDb,
            bandCount: Int32(bands.count),
            nodeCount: Int32(graphicNodes.count),
            hasConvolution: usesConvolution ? 1 : 0
        )
    }

    func clamped(sampleRate: Double) -> DSPToneCurve {
        var outPaint = QuantapDSPToneCurvePresentation()
        var outBands = [QuantapDSPToneBand](repeating: QuantapDSPToneBand(), count: Self.maxBandCount)
        var nodes = graphicNodes.map { QuantapDSPToneGraphicNode(hz: $0.hz, db: $0.db) }
        if nodes.isEmpty { nodes.append(QuantapDSPToneGraphicNode()) }
        bands.withUnsafeBufferPointer { band in
            quantap_dsp_tone_curve_clamp(
                paint,
                sampleRate,
                band.baseAddress,
                nodes,
                &outPaint,
                &outBands,
                Int32(outBands.count),
                &nodes,
                Int32(nodes.count)
            )
        }
        var copy = self
        copy.trimDb = outPaint.trimDb
        copy.tiltDb = Self.clampTiltDb(tiltDb)
        copy.bassDb = Self.clampShelfDb(bassDb)
        copy.trebleDb = Self.clampShelfDb(trebleDb)
        copy.bands = Array(outBands.prefix(Int(outPaint.bandCount)))
        if outPaint.hasConvolution != 0 {
            copy.graphicNodes = []
            return copy
        }
        copy.graphicNodes = nodes.prefix(Int(outPaint.nodeCount)).map { DSPToneGraphicNode(hz: $0.hz, db: $0.db) }
        if outPaint.bandCount == 0 {
            copy.bands = []
            copy.convolution = nil
        }
        return copy
    }

    func soloing(band index: Int) -> DSPToneCurve {
        var outPaint = paint
        var outBands = [QuantapDSPToneBand](repeating: QuantapDSPToneBand(), count: max(bands.count, 1))
        var changed: Int32 = 0
        bands.withUnsafeBufferPointer { band in
            quantap_dsp_tone_curve_soloing(
                paint, Int32(index), band.baseAddress, &outPaint, &outBands, Int32(outBands.count), &changed
            )
        }
        guard changed != 0 else { return self }
        var copy = self
        copy.bands = Array(outBands.prefix(bands.count))
        return copy
    }

    func flattened() -> DSPToneCurve {
        var outPaint = QuantapDSPToneCurvePresentation()
        var outBands = [QuantapDSPToneBand](repeating: QuantapDSPToneBand(), count: Self.maxBandCount)
        bands.withUnsafeBufferPointer { band in
            quantap_dsp_tone_curve_flattened(paint, band.baseAddress, &outPaint, &outBands, Int32(outBands.count))
        }
        return DSPToneCurve(
            on: outPaint.on != 0,
            trimDb: outPaint.trimDb,
            bands: Array(outBands.prefix(Int(outPaint.bandCount))),
            graphicNodes: [],
            convolution: nil,
            linearPhase: linearPhase
        )
    }

    static func cookbookBands(_ curve: DSPToneCurve) -> DSPToneCurve {
        var out = curve.bands
        var count: Int32 = 0
        out.withUnsafeMutableBufferPointer { band in
            quantap_dsp_tone_curve_cookbook_bands(
                band.baseAddress, Int32(curve.bands.count), band.baseAddress, Int32(band.count), &count
            )
        }
        var copy = curve
        copy.bands = Array(out.prefix(Int(count)))
        return copy
    }

    private static func shipped(
        _ fill: (UnsafeMutablePointer<QuantapDSPToneBand>?, Int32) -> Int32
    ) -> DSPToneCurve {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.bands = QuantapCBuffer.fill(defaultSlotCount, default: QuantapDSPToneBand(), fill)
        return curve
    }

    static func shippedHeadphones() -> DSPToneCurve {
        shipped { quantap_dsp_tone_curve_shipped_headphones($0, $1) }
    }

    static func shippedSmallRoom() -> DSPToneCurve {
        shipped { quantap_dsp_tone_curve_shipped_small_room($0, $1) }
    }

    static func shippedTilt() -> DSPToneCurve {
        shipped { quantap_dsp_tone_curve_shipped_tilt($0, $1) }
    }

    static func trimToMinusPeak(curve: DSPToneCurve, sampleRate: Double) -> Double {
        var probe = curve
        probe.trimDb = 0
        probe.on = true
        let peak = DSPToneResponse.peakMagnitude(
            probe,
            sampleRate: sampleRate,
            minHz: ToneHearing.minHz,
            maxHz: ToneHearing.maxHz(sampleRate),
            count: 256
        )
        return clampTrimDb(-peak.db)
    }

    static func bypassLevelMatchDb(curve: DSPToneCurve, sampleRate: Double) -> Double {
        guard curve.on, curve.isShaping else { return 0 }
        return DSPToneResponse.peakMagnitude(
            curve,
            sampleRate: sampleRate,
            minHz: ToneHearing.minHz,
            maxHz: ToneHearing.maxHz(sampleRate),
            count: 128
        ).db
    }

    func withQuantapToneSpec<R>(_ body: (UnsafePointer<QuantapToneSpec>) -> R) -> R {
        let nodes = graphicNodes.map { QuantapDSPToneGraphicNode(hz: $0.hz, db: $0.db) }
        let loadedIR: (sampleRate: Double, left: [Double], right: [Double]?)? = on
            ? convolution.flatMap { DSPConvolutionStore.load(id: $0.id) }
            : nil
        let irLeft = loadedIR?.left ?? []
        let irRight = loadedIR?.right ?? []
        let irSampleRate = loadedIR?.sampleRate ?? 0
        return bands.withUnsafeBufferPointer { bandBuf in
            nodes.withUnsafeBufferPointer { nodeBuf in
                irLeft.withUnsafeBufferPointer { leftBuf in
                    irRight.withUnsafeBufferPointer { rightBuf in
                        var spec = QuantapToneSpec(
                            on: on ? 1 : 0,
                            trimDb: trimDb,
                            linearPhase: linearPhase ? 1 : 0,
                            bands: bandBuf.baseAddress,
                            bandCount: Int32(clamping: bandBuf.count),
                            nodes: nodeBuf.baseAddress,
                            nodeCount: Int32(clamping: nodeBuf.count),
                            hasConvolution: usesConvolution ? 1 : 0,
                            irSampleRate: irSampleRate,
                            irLeft: leftBuf.baseAddress,
                            irRight: irRight.count == irLeft.count && !irRight.isEmpty ? rightBuf.baseAddress : nil,
                            irTapCount: Int32(clamping: irLeft.count),
                            tiltDb: tiltDb,
                            bassDb: bassDb,
                            trebleDb: trebleDb
                        )
                        return withUnsafePointer(to: &spec, body)
                    }
                }
            }
        }
    }
}

enum ToneHearing {
    static var minHz: Double {
        quantap_tone_audible_min_hz()
    }

    static func maxHz(_ sampleRate: Double) -> Double {
        quantap_tone_audible_max_hz(sampleRate)
    }
}
