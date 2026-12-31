import Foundation

enum AutoEQCatalog {
    static let defaultIndexURL = URL(
        string: "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/INDEX.md"
    )!
    static let resultsBaseURL = URL(
        string: "https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/"
    )!
    static let repoURL = URL(string: "https://github.com/jaakkopasanen/AutoEq")!
    static let blurb = loc("AutoEq is an open, MIT-licensed catalogue of 127-band headphone Graphic EQ curves.")

    enum ParseError: Error, Sendable {
        case empty
        case malformed
    }

    struct Entry: Equatable, Sendable, Identifiable {
        var id: String {
            relativePath
        }

        var name: String
        var relativePath: String
        var source: String
        var formFactor: String

        static func isSafeRelativePath(_ path: String) -> Bool {
            guard !path.isEmpty, !path.hasPrefix("/") else { return false }
            if path.contains("?") || path.contains("#") || path.contains("\\") { return false }
            guard let decoded = path.removingPercentEncoding else { return false }
            if decoded.contains("?") || decoded.contains("#") || decoded.contains("\\") { return false }
            for segment in decoded.split(separator: "/", omittingEmptySubsequences: false) {
                if segment.isEmpty || segment == "." || segment == ".." {
                    return false
                }
            }
            return true
        }

        var graphicEQURL: URL? {
            guard Self.isSafeRelativePath(relativePath) else { return nil }
            let fileBase: Substring = if let slash = relativePath.lastIndex(of: "/") {
                relativePath[relativePath.index(after: slash)...]
            } else {
                relativePath[...]
            }
            guard !fileBase.isEmpty,
                  let url = URL(string: "\(resultsBaseURL.absoluteString)\(relativePath)/\(fileBase)%20GraphicEQ.txt"),
                  url.standardized.absoluteString.hasPrefix(resultsBaseURL.absoluteString) else {
                return nil
            }
            return url
        }
    }

    struct HeadphoneGroup: Equatable, Sendable, Identifiable {
        var id: String {
            name
        }

        var name: String
        var entries: [Entry]
    }

    struct Snapshot: Equatable, Sendable {
        var fetchedAt: Date
        var groups: [HeadphoneGroup]
        var totalEntries: Int
    }

    static func parseIndex(_ data: Data, fetchedAt: Date) throws -> Snapshot {
        guard let text = String(data: data, encoding: .utf8) else {
            throw ParseError.malformed
        }
        var grouped: [String: [Entry]] = [:]
        var totalEntries = 0

        for rawLine in text.split(whereSeparator: \.isNewline) {
            let line = rawLine.trimmingCharacters(in: .whitespaces)
            guard line.hasPrefix("- ["), let nameEnd = line.range(of: "]("),
                  let linkEnd = line.range(of: ") by ", options: .backwards),
                  linkEnd.lowerBound > nameEnd.upperBound else { continue }

            let nameStart = line.index(line.startIndex, offsetBy: 3)
            let name = String(line[nameStart..<nameEnd.lowerBound]).trimmingCharacters(in: .whitespaces)
            let rawLink = String(line[nameEnd.upperBound..<linkEnd.lowerBound]).trimmingCharacters(in: .whitespaces)
            let source = String(line[linkEnd.upperBound...]).trimmingCharacters(in: .whitespaces)
            guard !name.isEmpty, rawLink.hasPrefix("./"), !source.isEmpty else { continue }

            let relativePath = String(rawLink.dropFirst(2))
            guard Entry.isSafeRelativePath(relativePath) else { continue }

            let formFactor = inferFormFactor(from: relativePath)
            let entry = Entry(
                name: name,
                relativePath: relativePath,
                source: source,
                formFactor: formFactor
            )
            grouped[name, default: []].append(entry)
            totalEntries += 1
        }

        guard totalEntries > 0 else {
            throw ParseError.empty
        }

        let groups = grouped.map { name, entries in
            let sorted = entries.sorted { lhs, rhs in
                let lhsOratory = lhs.source.lowercased().hasPrefix("oratory1990")
                let rhsOratory = rhs.source.lowercased().hasPrefix("oratory1990")
                if lhsOratory != rhsOratory { return lhsOratory }
                let bySource = lhs.source.localizedStandardCompare(rhs.source)
                if bySource != .orderedSame { return bySource == .orderedAscending }
                return lhs.relativePath.localizedStandardCompare(rhs.relativePath) == .orderedAscending
            }
            return HeadphoneGroup(name: name, entries: sorted)
        }
        .sorted { $0.name.localizedStandardCompare($1.name) == .orderedAscending }

        return Snapshot(fetchedAt: fetchedAt, groups: groups, totalEntries: totalEntries)
    }

    static func userConfig(entry: Entry, rawGraphicEQ: String) -> Result<DSPToneUserConfig, Error> {
        switch DSPToneImport.parse(rawGraphicEQ) {
        case .failure:
            return .failure(ParseError.malformed)
        case .success(let parsed):
            guard parsed.curve.usesGraphicEQ else {
                return .failure(ParseError.malformed)
            }
            var curve = parsed.curve
            if curve.trimDb == 0 {
                let maxDb = curve.graphicNodes.map(\.db).max() ?? 0
                if maxDb > 0 {
                    curve.trimDb = max(DSPToneCurve.minTrimDb, -((maxDb * 10.0).rounded(.up) / 10.0))
                }
            }
            let rawName = "\(entry.name) (\(entry.source)) · GEQ"
            let config = DSPToneUserConfig(
                id: UUID(),
                name: DSPToneUserConfig.sanitizeName(rawName),
                curve: curve,
                author: entry.source,
                sourceID: "autoeq:\(entry.id)",
                sourceKind: "autoeq"
            )
            return .success(config)
        }
    }

    private static func inferFormFactor(from relativePath: String) -> String {
        let decoded = relativePath.removingPercentEncoding ?? relativePath
        for segment in decoded.split(separator: "/") {
            let lower = segment.lowercased()
            if lower.contains("over-ear") { return "over-ear" }
            if lower.contains("in-ear") { return "in-ear" }
            if lower.contains("earbud") { return "earbud" }
        }
        return ""
    }
}
