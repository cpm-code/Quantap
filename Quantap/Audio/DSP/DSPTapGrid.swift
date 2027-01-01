import Foundation

typealias TapHandoff = QuantapTapIdentify

extension QuantapTapIdentify: Equatable {
    public static func == (lhs: QuantapTapIdentify, rhs: QuantapTapIdentify) -> Bool {
        lhs.ingestCode == rhs.ingestCode && lhs.gridCode == rhs.gridCode
    }

    static let catap = QuantapTapIdentify(
        ingestCode: Int32(quantapHopWidthFloat32),
        gridCode: 0
    )

    func givenToNext(
        nativeBits: Int,
        lock24: Bool,
        rendererMax: Int
    ) -> HopWidth {
        PackedPipe.packedHopWidth(nativeBits: nativeBits, dspOn: false, lock24: lock24, rendererMax: rendererMax)
    }

    func asGiven(
        nativeBits: Int,
        lock24: Bool,
        rendererMax: Int,
        rate: String?
    ) -> StageHandoff {
        StageHandoff(
            width: givenToNext(
                nativeBits: nativeBits,
                lock24: lock24,
                rendererMax: rendererMax
            ),
            rate: rate,
            help: givenHelp(
                lock24: lock24,
                nativeLabel: HopWidth.native(nativeBits).label
            )
        )
    }

    func givenHelp(lock24: Bool, nativeLabel: String) -> String {
        QuantapCString.fill(256) { _ = quantap_tap_given_help(lock24 ? 1 : 0, nativeLabel, $0, $1) }
    }
}

enum OPRAApply {
    enum Outcome: Equatable {
        case applied(DSPToneUserConfig)
        case failed(String)
    }

    static func kind(forOPRA type: String) -> DSPToneKind? {
        let code = type.withCString { quantap_opra_kind($0) }
        return toneKind(fromBridgeCode: code)
    }

    private static func toneKind(fromBridgeCode code: Int32) -> DSPToneKind? {
        guard let kind = QuantapDSPToneKind(rawValue: code) else { return nil }
        switch kind {
        case .peak: return .peak
        case .lowShelf: return .lowShelf
        case .highShelf: return .highShelf
        case .lowCut: return .lowCut
        case .highCut: return .highCut
        case .notch: return .notch
        case .bandPass: return .bandPass
        case .bandStop: return .bandStop
        @unknown default:
            return nil
        }
    }

    enum CurveError: Error, Equatable {
        case message(String)
        var text: String {
            switch self {
            case .message(let s): s
            }
        }
    }

    static func curve(from profile: OPRACatalog.EQProfile) -> Result<DSPToneCurve, CurveError> {
        var bands: [DSPToneBand] = []
        for b in profile.bands {
            guard let kind = kind(forOPRA: b.type) else {
                return .failure(.message("Unsupported OPRA band type “\(b.type)”."))
            }
            let q = b.q ?? 0.707
            var slope: Int? = nil
            if kind.usesSlope {
                let s = b.slope ?? 12
                guard quantap_opra_slope_legal(Int32(s)) != 0 else {
                    return .failure(.message("Unsupported OPRA slope \(s) dB/oct."))
                }
                slope = s
            }
            bands.append(DSPToneBand(
                enabled: true,
                kind: kind,
                frequency: b.frequency,
                gainDb: b.gainDb,
                q: q,
                topology: .cookbook,
                slope: slope
            ))
        }
        guard !bands.isEmpty else { return .failure(.message("EQ has no bands.")) }
        let maxBands = DSPToneCurve.maxBandCount
        if bands.count > maxBands {
            return .failure(.message("EQ has \(bands.count) bands; Quantap supports \(maxBands)."))
        }
        let trim = DSPToneCurve.clampTrimDb(profile.gainDb)
        var curve = DSPToneCurve(on: true, trimDb: trim, bands: bands, graphicNodes: [])
        // Pad with disabled bands so the editor table keeps its minimum row count.
        let slotCount = DSPToneCurve.defaultSlotCount
        while curve.bands.count < slotCount {
            curve.bands.append(DSPToneBand(
                enabled: false, kind: .peak, frequency: 1_000, gainDb: 0, q: 1, topology: .cookbook
            ))
        }
        return .success(curve.clamped(sampleRate: StreamFormat.cdRate))
    }

    static func userConfig(
        profile: OPRACatalog.EQProfile,
        product: OPRACatalog.Product?,
        vendor: OPRACatalog.Vendor?
    ) -> Outcome {
        switch curve(from: profile) {
        case .failure(let err):
            return .failed(err.text)
        case .success(let curve):
            let productName = product?.name ?? profile.productID
            let vendorName = vendor?.name
            let nameBase = vendorName.map { "\($0) \(productName)" } ?? productName
            let name = DSPToneUserConfig.sanitizeName("\(nameBase) · \(profile.author)")
            let config = DSPToneUserConfig(
                id: UUID(),
                name: name.isEmpty ? profile.id : name,
                curve: curve,
                author: profile.author,
                sourceID: profile.id,
                sourceKind: "opra"
            )
            return .applied(config)
        }
    }
}
