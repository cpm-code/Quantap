import Foundation
import QuantapCore

enum DSPToneImport {
    enum Format: String, Equatable, CaseIterable, Sendable {
        case apoFilters
        case graphicEQ
        case json

        var bridgeCode: Int32 {
            policyCode(self)
        }
    }

    struct Result: Equatable, Sendable {
        var curve: DSPToneCurve
        var format: Format
        var droppedFilters: Int

        var caption: String {
            let n: Int32 = switch format {
            case .json: 0
            case .apoFilters: Int32(curve.bands.filter(\.enabled).count)
            default: Int32(curve.graphicNodes.count)
            }
            return QuantapCString.fill(160) {
                quantap_tone_import_caption(format.bridgeCode, Int32(droppedFilters), n, $0, $1)
            }
        }

        var needsNote: Bool {
            droppedFilters > 0
        }
    }

    enum Failure: Error, Equatable { case empty, unrecognized }

    private static let regexCache = LockedBoundedCache<String, NSRegularExpression>(capacity: 32)

    static func regex(
        _ pattern: String,
        options: NSRegularExpression.Options = []
    ) -> NSRegularExpression? {
        let key = options.isEmpty ? pattern : "\(options.rawValue)\n\(pattern)"
        if let hit = regexCache.value(for: key) { return hit }
        guard let compiled = try? NSRegularExpression(pattern: pattern, options: options) else {
            return nil
        }
        return regexCache.storeIfAbsent(compiled, for: key)
    }

    static func parse(_ raw: String) -> Swift.Result<Result, Failure> {
        let text = raw.replacingOccurrences(of: "\u{FEFF}", with: "")
            .trimmingCharacters(in: .whitespacesAndNewlines)
        guard !text.isEmpty else { return .failure(.empty) }
        if let json = parseJSON(text) { return .success(json) }
        let preamp = parsePreamp(text)
        let filters = parseFilterLines(text)
        if !filters.isEmpty {
            return .success(packFilters(filters, preamp: preamp ?? 0, format: .apoFilters))
        }
        if let nodes = parseGraphicEQ(text), !nodes.isEmpty {
            return .success(packGraphicEQ(nodes, preamp: preamp ?? 0))
        }
        if let preamp {
            return .success(packFilters([], preamp: preamp, format: .apoFilters))
        }
        return .failure(.unrecognized)
    }

    static func apoText(_ curve: DSPToneCurve) -> String {
        if curve.usesGraphicEQ {
            var lines: [String] = [String(format: "Preamp: %.1f dB", curve.trimDb)]
            let body = curve.graphicNodes.map { node in
                "\(formatHz(node.hz)) \(formatGain(node.db))"
            }.joined(separator: "; ")
            lines.append("GraphicEQ: \(body)")
            return lines.joined(separator: "\n") + "\n"
        }
        var lines: [String] = [String(format: "Preamp: %.1f dB", curve.trimDb)]
        var n = 1
        for band in curve.bands where band.shapes {
            let type = apoType(band.kind)
            var line = if band.kind.usesGain {
                "Filter \(n): ON \(type) Fc \(formatHz(band.frequency)) Hz Gain \(formatGain(band.gainDb)) dB Q \(formatQ(band.q))"
            } else {
                "Filter \(n): ON \(type) Fc \(formatHz(band.frequency)) Hz Q \(formatQ(band.q))"
            }
            if band.kind.usesTopology, band.topology == .analogMatched {
                line += " Topology AnalogMatched"
            }
            lines.append(line)
            n += 1
        }
        return lines.joined(separator: "\n") + "\n"
    }

    private static func apoType(_ kind: DSPToneKind) -> String {
        QuantapCString.fill(8) { quantap_tone_import_apo_type(DSPToneSOS.kindCode(kind), $0, $1) }
    }

    private static func formatHz(_ hz: Double) -> String {
        if abs(hz - hz.rounded()) < 0.05 { return String(format: "%.0f", hz) }
        return String(format: "%.1f", hz)
    }

    private static func formatGain(_ db: Double) -> String {
        String(format: "%.1f", db)
    }

    private static func formatQ(_ q: Double) -> String {
        String(format: "%.2f", q)
    }

    private static func parseJSON(_ text: String) -> Result? {
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard trimmed.first == "{" || trimmed.first == "[" else { return nil }
        let data = Data(trimmed.utf8)
        if let curve = QuantapJSON.decode(DSPToneCurve.self, from: data) {
            var next = curve
            next.on = true
            return Result(curve: next.clamped(sampleRate: StreamFormat.cdRate), format: .json, droppedFilters: 0)
        }
        if let config = QuantapJSON.decode(DSPToneUserConfig.self, from: data) {
            var next = config.curve
            next.on = true
            return Result(curve: next.clamped(sampleRate: StreamFormat.cdRate), format: .json, droppedFilters: 0)
        }
        return nil
    }

    private static func parsePreamp(_ text: String) -> Double? {
        let pattern = #"(?i)preamp:\s*([+-]?\d+(?:\.\d+)?)\s*dB"#
        guard let compiled = regex(pattern) else { return nil }
        let ns = text as NSString
        guard let match = compiled.firstMatch(in: text, range: NSRange(location: 0, length: ns.length)),
              match.numberOfRanges > 1,
              let value = Double(ns.substring(with: match.range(at: 1)))
        else { return nil }
        return value
    }

    private static func parseFilterLines(_ text: String) -> [DSPToneBand] {
        text.split(whereSeparator: \.isNewline).compactMap { parseFilterLine(String($0)) }
    }

    static func parseFilterLine(_ line: String) -> DSPToneBand? {
        var shape = QuantapToneImportFilter()
        line.withCString { shape = quantap_tone_import_filter_line($0) }
        guard shape.ok != 0, let kind = DSPToneKind(rawValue: DSPToneKind.RawValue(shape.kind)) else {
            return nil
        }
        return DSPToneBand(
            enabled: true,
            kind: kind,
            frequency: shape.frequency,
            gainDb: shape.gainDb,
            q: shape.q,
            topology: shape.analogMatched != 0 ? .analogMatched : .cookbook
        )
    }

    static func qFromBandwidthOctaves(_ bw: Double) -> Double {
        quantap_tone_q_from_bandwidth_octaves(bw)
    }

    private static func parseGraphicEQ(_ text: String) -> [(Double, Double)]? {
        let pattern = #"(?i)graphiceq:\s*(.+)"#
        guard let compiled = regex(pattern, options: [.dotMatchesLineSeparators]) else { return nil }
        let ns = text as NSString
        guard let match = compiled.firstMatch(in: text, range: NSRange(location: 0, length: ns.length)),
              match.numberOfRanges > 1
        else { return nil }
        var body = ns.substring(with: match.range(at: 1))
        if let cutCompiled = regex(#"^(preamp|filter)\b"#, options: [.caseInsensitive, .anchorsMatchLines]) {
            let bodyNS = body as NSString
            if let cutMatch = cutCompiled.firstMatch(in: body, range: NSRange(location: 0, length: bodyNS.length)),
               let cutRange = Range(cutMatch.range, in: body) {
                body = String(body[..<cutRange.lowerBound])
            }
        }
        body = body.replacingOccurrences(of: "\n", with: " ")
        var nodes: [(Double, Double)] = []
        for chunk in body.split(separator: ";") {
            let parts = chunk.split { $0.isWhitespace }.compactMap { Double($0.replacingOccurrences(of: ",", with: ".")) }
            guard parts.count >= 2, parts[0].isFinite, parts[1].isFinite else { continue }
            nodes.append((parts[0], parts[1]))
        }
        return nodes.isEmpty ? nil : nodes
    }

    private static func packFilters(_ filters: [DSPToneBand], preamp: Double, format: Format) -> Result {
        let dropped = max(0, filters.count - DSPToneCurve.maxBandCount)
        let bands = Array(filters.prefix(DSPToneCurve.maxBandCount))
        let curve = DSPToneCurve(on: true, trimDb: preamp, bands: bands).clamped(sampleRate: StreamFormat.cdRate)
        return Result(curve: curve, format: format, droppedFilters: dropped)
    }

    private static func packGraphicEQ(_ nodes: [(Double, Double)], preamp: Double) -> Result {
        let sorted = nodes.sorted { $0.0 < $1.0 }
        let dropped = max(0, sorted.count - DSPToneCurve.maxGraphicNodes)
        let graphicNodes = Array(sorted.prefix(DSPToneCurve.maxGraphicNodes)).map {
            DSPToneGraphicNode(hz: $0.0, db: $0.1)
        }
        let curve = DSPToneCurve(on: true, trimDb: preamp, bands: [], graphicNodes: graphicNodes)
            .clamped(sampleRate: StreamFormat.cdRate)
        return Result(curve: curve, format: .graphicEQ, droppedFilters: dropped)
    }
}
