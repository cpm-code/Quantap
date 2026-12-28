import Foundation

struct CueTrack: Equatable, Hashable, Sendable {
    let trackNumber: Int
    let title: String
    let performer: String
    let audioFileURL: URL
    let startSeconds: Double
    var endSeconds: Double?
}

struct CueSheet: Equatable, Sendable {
    let title: String
    let performer: String
    let year: String
    let genre: String
    let tracks: [CueTrack]
}

enum CueSheetParser {
    private static let maxFileBytes = 512 * 1_024
    private static let supportedFileTypes: Set<String> = ["WAVE", "FLAC", "AIFF", "BINARY"]

    static func parseFile(at url: URL) -> CueSheet? {
        let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .fileSizeKey])
        guard values?.isRegularFile != false else { return nil }
        if let size = values?.fileSize, size > maxFileBytes { return nil }
        guard let data = try? Data(contentsOf: url), data.count <= maxFileBytes else { return nil }
        let text = String(data: data, encoding: .utf8) ?? String(data: data, encoding: .isoLatin1)
        guard let text else { return nil }
        return parse(text: text, cueURL: url)
    }

    static func parse(text: String, cueURL: URL) -> CueSheet? {
        let cleaned = text.hasPrefix("\u{FEFF}") ? String(text.dropFirst()) : text
        let baseDir = cueURL.deletingLastPathComponent()

        var sheetTitle = ""
        var sheetPerformer = ""
        var sheetYear = ""
        var sheetGenre = ""
        var currentFileURL: URL?

        struct PendingTrack {
            let trackNumber: Int
            var title: String
            var performer: String
            var audioFileURL: URL?
            var startSeconds: Double?
        }

        var pending: PendingTrack?
        var completed: [CueTrack] = []

        func flushPending() {
            guard let track = pending,
                  let start = track.startSeconds,
                  let audioFileURL = track.audioFileURL else {
                pending = nil
                return
            }
            completed.append(CueTrack(
                trackNumber: track.trackNumber,
                title: track.title,
                performer: track.performer.isEmpty ? sheetPerformer : track.performer,
                audioFileURL: audioFileURL,
                startSeconds: start,
                endSeconds: nil
            ))
            pending = nil
        }

        for rawLine in cleaned.split(whereSeparator: \.isNewline) {
            let line = rawLine.trimmingCharacters(in: .whitespaces)
            guard !line.isEmpty else { continue }

            let upper = line.uppercased()
            if upper.hasPrefix("REM ") {
                let rest = String(line.dropFirst(4)).trimmingCharacters(in: .whitespaces)
                let restUpper = rest.uppercased()
                if restUpper.hasPrefix("DATE ") {
                    sheetYear = unquote(String(rest.dropFirst(5)))
                } else if restUpper.hasPrefix("GENRE ") {
                    sheetGenre = unquote(String(rest.dropFirst(6)))
                }
            } else if upper.hasPrefix("FILE ") {
                let parsedFileURL = parseFileURL(from: String(line.dropFirst(5)), baseDir: baseDir)
                if pending != nil, pending?.startSeconds == nil, let parsedFileURL {
                    pending?.audioFileURL = parsedFileURL
                } else {
                    flushPending()
                }
                currentFileURL = parsedFileURL
            } else if upper.hasPrefix("TRACK ") {
                flushPending()
                if let number = parseAudioTrackNumber(from: String(line.dropFirst(6))) {
                    pending = PendingTrack(
                        trackNumber: number,
                        title: "",
                        performer: "",
                        audioFileURL: currentFileURL,
                        startSeconds: nil
                    )
                }
            } else if upper.hasPrefix("TITLE ") {
                let value = unquote(String(line.dropFirst(6)))
                if pending != nil {
                    pending?.title = value
                } else {
                    sheetTitle = value
                }
            } else if upper.hasPrefix("PERFORMER ") {
                let value = unquote(String(line.dropFirst(10)))
                if pending != nil {
                    pending?.performer = value
                } else {
                    sheetPerformer = value
                }
            } else if upper.hasPrefix("INDEX ") {
                guard pending != nil else { continue }
                let parts = line.dropFirst(6).split(whereSeparator: \.isWhitespace)
                guard parts.count >= 2, parts[0] == "01",
                      let seconds = parseTimestamp(String(parts[1])) else { continue }
                pending?.startSeconds = seconds
            }
        }
        flushPending()

        guard !completed.isEmpty else { return nil }

        for i in completed.indices {
            if let nextIdx = completed[(i + 1)...].firstIndex(where: { $0.audioFileURL == completed[i].audioFileURL }) {
                completed[i].endSeconds = completed[nextIdx].startSeconds
            }
        }

        return CueSheet(
            title: sheetTitle,
            performer: sheetPerformer,
            year: sheetYear,
            genre: sheetGenre,
            tracks: completed
        )
    }

    private static func parseFileURL(from rest: String, baseDir: URL) -> URL? {
        let trimmed = rest.trimmingCharacters(in: .whitespaces)
        let path: String
        let fileType: String
        if trimmed.hasPrefix("\"") {
            let afterOpen = trimmed.dropFirst()
            guard let closeIdx = afterOpen.firstIndex(of: "\"") else { return nil }
            path = String(afterOpen[..<closeIdx])
            fileType = afterOpen[afterOpen.index(after: closeIdx)...].trimmingCharacters(in: .whitespaces).uppercased()
        } else {
            let parts = trimmed.split(whereSeparator: \.isWhitespace)
            guard parts.count >= 2, let last = parts.last else { return nil }
            fileType = String(last).uppercased()
            path = trimmed[..<last.startIndex].trimmingCharacters(in: .whitespaces)
        }
        guard !path.isEmpty, supportedFileTypes.contains(fileType) else { return nil }
        let normalizedPath = path.replacingOccurrences(of: "\\", with: "/")
        let resolvedBase = baseDir.resolvingSymlinksInPath().standardizedFileURL.path
        let candidate = baseDir.appendingPathComponent(normalizedPath).resolvingSymlinksInPath().standardizedFileURL
        let basePrefix = resolvedBase.hasSuffix("/") ? resolvedBase : resolvedBase + "/"
        guard candidate.path.hasPrefix(basePrefix) else { return nil }
        return candidate
    }

    private static func parseAudioTrackNumber(from rest: String) -> Int? {
        let parts = rest.split(whereSeparator: \.isWhitespace)
        guard parts.count >= 2, parts[1].uppercased() == "AUDIO",
              let num = Int(parts[0]), num > 0, num <= 999 else { return nil }
        return num
    }

    private static func parseTimestamp(_ token: String) -> Double? {
        let parts = token.split(separator: ":")
        guard parts.count == 3,
              let minutes = Int(parts[0]), minutes >= 0, minutes <= 1_000_000,
              let seconds = Int(parts[1]), seconds >= 0, seconds < 60,
              let frames = Int(parts[2]), frames >= 0, frames < 75 else { return nil }
        return Double(minutes * 60 + seconds) + Double(frames) / 75.0
    }

    private static func unquote(_ raw: String) -> String {
        let trimmed = raw.trimmingCharacters(in: .whitespaces)
        guard trimmed.count >= 2, trimmed.hasPrefix("\""), trimmed.hasSuffix("\"") else {
            return trimmed
        }
        return String(trimmed.dropFirst().dropLast())
    }
}
