import Foundation

struct TrackNote: Equatable, Sendable {
    var trackStory: String
    var albumContext: String
    var funFact: String
    var genre: String
    var isWellKnown: Bool

    func packedTable() -> QuantapTrackNoteTable {
        var table = QuantapTrackNoteTable()
        trackStory.withCString { story in
            albumContext.withCString { album in
                funFact.withCString { fact in
                    genre.withCString { genre in
                        quantap_track_note_table_set(&table, story, album, fact, genre, MusicInsightCText.flag(isWellKnown))
                    }
                }
            }
        }
        return table
    }
}

enum TrackNoteTimeout {
    static let capped: TimeInterval = 12

    static func interval(_ requested: TimeInterval) -> TimeInterval {
        quantap_track_note_timeout_interval(requested)
    }
}

enum TrackNotePrompt {
    static func text(artist: String, title: String, album: String) -> String {
        QuantapCString.withCStrings(artist, title, album) { a, t, al in
            MusicInsightCText.fill(2_048) { out, cap in
                _ = quantap_track_note_prompt(a, t, al, out, cap)
            }
        }
    }
}

enum TrackNoteParse {
    static let clipLimit = 600

    static func note(fields: [String: Any]) -> TrackNote? {
        guard let known = jsonBool(fields["isWellKnown"]),
              let story = string(fields["trackStory"]),
              let album = string(fields["albumContext"]),
              let fact = string(fields["funFact"]),
              let genre = string(fields["genre"]) else {
            return nil
        }
        return TrackNote(
            trackStory: clip(story),
            albumContext: clip(album),
            funFact: clip(fact),
            genre: clip(genre),
            isWellKnown: known
        )
    }

    static func string(_ value: Any?) -> String? {
        guard let text = value as? String else { return nil }
        return text.trimmingCharacters(in: .whitespacesAndNewlines)
    }

    static func jsonBool(_ value: Any?) -> Bool? {
        guard let number = value as? NSNumber, CFGetTypeID(number) == CFBooleanGetTypeID() else { return nil }
        return number.boolValue
    }

    static func clip(_ raw: String, limit: Int = clipLimit) -> String {
        raw.withCString { cstr in
            MusicInsightCText.fill(max(raw.utf8.count + 8, 16)) { out, cap in
                _ = quantap_track_note_clip(cstr, Int32(limit), out, cap)
            }
        }
    }
}

enum TrackNoteCopy {
    static let sectionTitle = "Apple Intelligence"
    static let loading = "Writing a note…"
    static let unavailable = "Apple Intelligence is not available on this Mac."
    static let missed = "Could not write a note for this track."
    static let saveFailed = "Could not save this note."
    /// Never claim the catalog lacks history when `isWellKnown` is false.
    static let uncertain = "Could not create details for this track."

    static func line(for chrome: TrackNoteChrome) -> String? {
        switch chrome {
        case .idle:
            nil
        case .loading:
            loading
        case .unavailable:
            unavailable
        case .missed:
            missed
        case .saveFailed:
            saveFailed
        case .note:
            nil
        }
    }

    static func text(_ note: TrackNote) -> String {
        var table = note.packedTable()
        return uncertain.withCString { fallback in
            MusicInsightCText.fill(2_048) { out, cap in
                _ = quantap_track_note_copy_text(&table, fallback, out, cap)
            }
        }
    }

    static func credit(_ sources: [MusicInsightSource], noteShown: Bool) -> String {
        var names = sources.map(\.rawValue)
        if noteShown { names.append(sectionTitle) }
        return names.joined(separator: " · ")
    }
}

struct TrackNoteCache: Equatable, Sendable {
    static let cap = 64

    private(set) var order: [String] = []
    private(set) var notes: [String: TrackNote] = [:]

    func get(_ key: String) -> TrackNote? {
        notes[key]
    }

    mutating func insert(_ note: TrackNote, key: String) {
        if notes[key] != nil {
            order.removeAll { $0 == key }
        }
        notes[key] = note
        order.append(key)
        while order.count > Self.cap {
            let dropped = order.removeFirst()
            notes[dropped] = nil
        }
    }
}

enum TrackNoteFile {
    static let name = "track-notes.json"

    static func applicationURL() -> URL {
        QuantapPaths.applicationSupportDirectory().appendingPathComponent(name)
    }

    static func read(_ url: URL) -> TrackNoteCache {
        guard let data = try? Data(contentsOf: url), let root = MusicInsightJSON.object(data) else {
            return TrackNoteCache()
        }
        let stored = root["notes"] as? [String: Any] ?? [:]
        var listed: [String] = []
        if let order = root["order"] as? [Any] {
            listed = order.compactMap { $0 as? String }
        }
        let extras = stored.keys.filter { !listed.contains($0) }.sorted()
        listed.append(contentsOf: extras)
        var cache = TrackNoteCache()
        for key in listed {
            guard let row = stored[key] as? [String: Any], let note = TrackNoteParse.note(fields: row) else { continue }
            cache.insert(note, key: key)
        }
        return cache
    }

    static func write(_ cache: TrackNoteCache, to url: URL) -> Bool {
        var notes: [String: Any] = [:]
        for key in cache.order {
            guard let note = cache.get(key) else { continue }
            notes[key] = [
                "trackStory": note.trackStory,
                "albumContext": note.albumContext,
                "funFact": note.funFact,
                "genre": note.genre,
                "isWellKnown": note.isWellKnown,
            ]
        }
        let root: [String: Any] = ["order": cache.order, "notes": notes]
        guard let data = try? JSONSerialization.data(withJSONObject: root, options: [.prettyPrinted, .sortedKeys]) else {
            return false
        }
        do {
            try FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try data.write(to: url, options: .atomic)
            return true
        } catch {
            return false
        }
    }

    /// Decode the notes file off the caller. Follow hops back only to publish the phase.
    static func readOffCaller(_ url: URL) async -> TrackNoteCache {
        await Task.detached(priority: .utility) {
            OnDeviceNoteClient.readNotes(url)
        }.value
    }
}

enum TrackNoteChrome: String, Equatable, Sendable, CaseIterable {
    case idle
    case loading
    case unavailable
    case missed
    case saveFailed
    case note
}

enum TrackNotePhase: Equatable, Sendable {
    case idle
    case loading
    case unavailable
    case missed
    case saveFailed(String)
    case note(String)

    var code: Int32 {
        switch self {
        case .idle: Int32(quantapTrackNotePhaseIdle)
        case .loading: Int32(quantapTrackNotePhaseLoading)
        case .unavailable: Int32(quantapTrackNotePhaseUnavailable)
        case .missed: Int32(quantapTrackNotePhaseMissed)
        case .saveFailed: Int32(quantapTrackNotePhaseSaveFailed)
        case .note: Int32(quantapTrackNotePhaseNote)
        }
    }

    static func from(code: Int32, text: String) -> TrackNotePhase {
        switch code {
        case Int32(quantapTrackNotePhaseLoading): .loading
        case Int32(quantapTrackNotePhaseUnavailable): .unavailable
        case Int32(quantapTrackNotePhaseMissed): .missed
        case Int32(quantapTrackNotePhaseSaveFailed):
            .saveFailed(text.isEmpty ? TrackNoteCopy.saveFailed : text)
        case Int32(quantapTrackNotePhaseNote):
            text.isEmpty ? .missed : .note(text)
        default: .idle
        }
    }

    var chrome: TrackNoteChrome {
        switch self {
        case .idle: .idle
        case .loading: .loading
        case .unavailable: .unavailable
        case .missed: .missed
        case .saveFailed: .saveFailed
        case .note: .note
        }
    }
}

func trackNotePhaseAfterSave(_ applied: TrackNoteState, stored: Bool, wrote: Bool) -> TrackNoteState {
    guard stored, !wrote else { return applied }
    var next = applied
    next.phase = .saveFailed(TrackNoteCopy.saveFailed)
    return next
}

struct TrackNoteState: Equatable, Sendable {
    var query: MusicInsightQuery.Request?
    var phase: TrackNotePhase = .idle

    var missed: Bool {
        if case .missed = phase { return true }
        return false
    }
}
