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
    private static let supportedFileTypes: Set<String> = ["WAVE", "FLAC", "AIFF", "BINARY", "MOTOROLA"]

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

            if let rest = stripDirective(line, keyword: "REM") {
                if let dateValue = stripDirective(rest, keyword: "DATE") {
                    sheetYear = unquote(dateValue)
                } else if let genreValue = stripDirective(rest, keyword: "GENRE") {
                    sheetGenre = unquote(genreValue)
                }
            } else if let rest = stripDirective(line, keyword: "FILE") {
                let parsedFileURL = parseFileURL(from: rest, baseDir: baseDir)
                if pending != nil, pending?.startSeconds == nil, let parsedFileURL {
                    pending?.audioFileURL = parsedFileURL
                } else {
                    flushPending()
                }
                currentFileURL = parsedFileURL
            } else if let rest = stripDirective(line, keyword: "TRACK") {
                flushPending()
                if let number = parseAudioTrackNumber(from: rest) {
                    pending = PendingTrack(
                        trackNumber: number,
                        title: "",
                        performer: "",
                        audioFileURL: currentFileURL,
                        startSeconds: nil
                    )
                }
            } else if let rest = stripDirective(line, keyword: "TITLE") {
                let value = unquote(rest)
                if pending != nil {
                    pending?.title = value
                } else {
                    sheetTitle = value
                }
            } else if let rest = stripDirective(line, keyword: "PERFORMER") {
                let value = unquote(rest)
                if pending != nil {
                    pending?.performer = value
                } else {
                    sheetPerformer = value
                }
            } else if let rest = stripDirective(line, keyword: "INDEX") {
                guard pending != nil else { continue }
                let parts = rest.split(whereSeparator: \.isWhitespace)
                guard parts.count >= 2, parts[0] == "01",
                      let seconds = parseTimestamp(String(parts[1])) else { continue }
                pending?.startSeconds = seconds
            }
        }
        flushPending()

        guard !completed.isEmpty else { return nil }

        for i in completed.indices {
            if let nextIdx = completed[(i + 1)...].firstIndex(where: {
                $0.audioFileURL == completed[i].audioFileURL && $0.startSeconds > completed[i].startSeconds
            }) {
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

    private static func stripDirective(_ line: String, keyword: String) -> String? {
        guard line.count > keyword.count else { return nil }
        let splitIdx = line.index(line.startIndex, offsetBy: keyword.count)
        guard line[..<splitIdx].caseInsensitiveCompare(keyword) == .orderedSame, line[splitIdx].isWhitespace else { return nil }
        return String(line[splitIdx...]).trimmingCharacters(in: .whitespaces)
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
