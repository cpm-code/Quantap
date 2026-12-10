import Foundation
@testable import Quantap

/// Resolve a source file by basename under a Quantap/ (or QuantapTests/) subtree.
/// Works from any nested test file depth.
enum TestSourceLayout {
    /// Walk up from `#filePath` until both `Quantap/` and `QuantapTests/` exist.
    static func repoRoot(fromFilePath filePath: String = #filePath) -> URL {
        var url = URL(fileURLWithPath: filePath).deletingLastPathComponent()
        let fm = FileManager.default
        while url.path != "/" {
            let quantap = url.appendingPathComponent("Quantap", isDirectory: true)
            let tests = url.appendingPathComponent("QuantapTests", isDirectory: true)
            var isDir: ObjCBool = false
            if fm.fileExists(atPath: quantap.path, isDirectory: &isDir), isDir.boolValue,
               fm.fileExists(atPath: tests.path, isDirectory: &isDir), isDir.boolValue {
                return url
            }
            let parent = url.deletingLastPathComponent()
            if parent.path == url.path { break }
            url = parent
        }
        // Fallback: historical flat layout (QuantapTests/<file> → repo).
        return URL(fileURLWithPath: filePath)
            .deletingLastPathComponent()
            .deletingLastPathComponent()
    }

    /// Drop a leading `/private` and keep the slash (`/private/tmp` → `/tmp`).
    /// `/privateer` stays. macOS aliases `/tmp` and `/var` under `/private`.
    private static func withoutPrivatePrefix(_ path: String) -> String {
        let marker = "/private"
        guard path.hasPrefix(marker) else { return path }
        let rest = path.dropFirst(marker.count)
        guard rest.first == "/" else { return path }
        return String(rest)
    }

    /// Path of `path` relative to `rootPath`.
    /// Enumerator URLs may be `/private/var/...` while `#filePath` is `/var/...`.
    /// Stripping `/private` keeps the following slash, so the worktree prefix
    /// does not glue on as `/privateQuantap/...`.
    static func relativePath(_ path: String, under rootPath: String) -> String {
        func trimmed(_ raw: String) -> String {
            var p = withoutPrivatePrefix(raw)
            if p.count > 1, p.hasSuffix("/") { p.removeLast() }
            return p
        }
        let file = trimmed(path)
        let root = trimmed(rootPath)
        let prefix = root + "/"
        guard !root.isEmpty, file.hasPrefix(prefix) else { return path }
        return String(file.dropFirst(prefix.count))
    }

    /// `relativePath(_:under:)` after resolving symlinks, then the original paths.
    static func relativePath(of url: URL, under root: URL) -> String {
        let resolved = relativePath(url.resolvingSymlinksInPath().path, under: root.resolvingSymlinksInPath().path)
        if !resolved.hasPrefix("/") { return resolved }
        return relativePath(url.path, under: root.path)
    }

    /// Relative path with a display prefix (`Quantap/` or `QuantapTests/`).
    static func relativePath(of url: URL, under root: URL, prefix: String) -> String {
        let rel = relativePath(of: url, under: root)
        guard !rel.hasPrefix("/") else { return rel }
        return prefix + rel
    }

    static func url(
        named name: String,
        under folder: String,
        repoRoot: URL = TestSourceLayout.repoRoot()
    ) -> URL {
        let root = repoRoot.appendingPathComponent(folder, isDirectory: true)
        let direct = root.appendingPathComponent(name)
        if FileManager.default.fileExists(atPath: direct.path) { return direct }
        if let enumr = FileManager.default.enumerator(
            at: root,
            includingPropertiesForKeys: [.isRegularFileKey],
            options: [.skipsHiddenFiles]
        ) {
            while let url = enumr.nextObject() as? URL {
                if url.lastPathComponent == name { return url }
            }
        }
        return direct
    }
}

/// Test names for the Swift Music Insight types.
extension TrackNote {
    static func make(
        trackStory: String,
        albumContext: String,
        funFact: String,
        genre: String,
        isWellKnown: Bool
    ) -> TrackNote {
        TrackNote(trackStory: trackStory, albumContext: albumContext, funFact: funFact, genre: genre, isWellKnown: isWellKnown)
    }

    static func prompt(artist: String, title: String, album: String) -> String {
        TrackNotePrompt.text(artist: artist, title: title, album: album)
    }

    static func clip(_ raw: String, limit: Int = TrackNoteParse.clipLimit) -> String {
        TrackNoteParse.clip(raw, limit: limit)
    }

    static func parse(fields: [String: Any]) -> TrackNote? {
        TrackNoteParse.note(fields: fields)
    }

    static func string(_ value: Any?) -> String? {
        TrackNoteParse.string(value)
    }

    static func jsonBool(_ value: Any?) -> Bool? {
        TrackNoteParse.jsonBool(value)
    }

    var storyText: String {
        trackStory
    }

    var albumText: String {
        albumContext
    }

    var factText: String {
        funFact
    }

    var genreText: String {
        genre
    }

    var wellKnown: Bool {
        isWellKnown
    }
}

extension MusicInsightURLFetch {
    static func timeoutInterval(_ requested: TimeInterval) -> TimeInterval {
        TrackNoteTimeout.interval(requested)
    }
}

extension MusicInsightImageRole {
    var persistName: String {
        rawValue
    }
}

extension MusicInsightCreditKind {
    var persistName: String {
        rawValue
    }
}
