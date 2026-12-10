import Darwin
import Foundation
import QuantapCore

enum OnDeviceNoteAvailability: Equatable, Sendable {
    case available
    case unavailable
}

enum OnDeviceNoteCopy {
    static let instructions = """
    Act as a music historian. If you cannot supply real details for this recording, set isWellKnown to false and leave trackStory, albumContext, and funFact empty. isWellKnown false means you could not create details — not that the track lacks published history. Do not invent session credits, chart positions, or a remaster year.
    """
}

enum OnDeviceNoteMap {
    static func note(
        trackStory: String,
        albumContext: String,
        funFact: String,
        genre: String,
        isWellKnown: Bool
    ) -> TrackNote {
        TrackNote(
            trackStory: clip(trackStory),
            albumContext: clip(albumContext),
            funFact: clip(funFact),
            genre: clip(genre),
            isWellKnown: isWellKnown
        )
    }

    private static func clip(_ raw: String) -> String {
        TrackNoteParse.clip(raw.trimmingCharacters(in: .whitespacesAndNewlines))
    }
}

enum OnDeviceNoteClient {
    static let notesFileName = TrackNoteFile.name

    private struct CachedFile: Sendable {
        var stamp: FileStatStamp
        var cache: TrackNoteCache
    }

    private static let fileCache = LockedBoundedCache<String, CachedFile>(capacity: 8)

    static func notesFileURL() -> URL {
        TrackNoteFile.applicationURL()
    }

    static func readNotes(_ url: URL) -> TrackNoteCache {
        let key = url.standardizedFileURL.path
        guard let stamp = FileStatStamp.read(path: key) else {
            fileCache.remove(key)
            return TrackNoteCache()
        }
        if let hit = fileCache.value(for: key), hit.stamp == stamp {
            return hit.cache
        }
        let parsed = TrackNoteFile.read(url)
        fileCache.store(CachedFile(stamp: stamp, cache: parsed), for: key)
        return parsed
    }

    @discardableResult
    static func writeNotes(_ cache: TrackNoteCache, to url: URL) -> Bool {
        let key = url.standardizedFileURL.path
        guard TrackNoteFile.write(cache, to: url) else {
            fileCache.remove(key)
            return false
        }
        if let stamp = FileStatStamp.read(path: key) {
            fileCache.store(CachedFile(stamp: stamp, cache: cache), for: key)
        } else {
            fileCache.remove(key)
        }
        return true
    }

    static func load(
        query: MusicInsightQuery.Request,
        cache: TrackNoteCache,
        generate: @Sendable (String) async -> TrackNote?
    ) async -> (note: TrackNote?, cache: TrackNoteCache, stored: Bool) {
        let artist = query.artist.trimmingCharacters(in: .whitespacesAndNewlines)
        let displayTitle = query.title.trimmingCharacters(in: .whitespacesAndNewlines)
        let title = query.lookupTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !artist.isEmpty, !displayTitle.isEmpty else { return (nil, cache, false) }
        let cacheKey = MusicInsightQuery.cacheKey(query)
        if let hit = cache.get(cacheKey) {
            return (hit, cache, false)
        }
        let prompt = TrackNotePrompt.text(artist: artist, title: title, album: query.lookupAlbum)
        guard let note = await generate(prompt) else { return (nil, cache, false) }
        var next = cache
        next.insert(note, key: cacheKey)
        return (note, next, true)
    }
}

#if canImport(FoundationModels)
import FoundationModels

enum OnDeviceNoteModel {
    static func availability() -> OnDeviceNoteAvailability {
        guard #available(macOS 26, *) else { return .unavailable }
        return SystemLanguageModel.default.isAvailable ? .available : .unavailable
    }

    static func generate(_ prompt: String) async -> TrackNote? {
        guard #available(macOS 26, *) else { return nil }
        return await OnDeviceNoteSession.generate(prompt)
    }
}

@available(macOS 26, *)
@Generable
struct OnDeviceTrackFields {
    @Guide(description: "Background on how the song was written or recorded. Empty when unknown.")
    var trackStory: String

    @Guide(description: "Where this album fits in the artist's career. Empty when unknown.")
    var albumContext: String

    @Guide(description: "A short piece of trivia. Empty when unknown.")
    var funFact: String

    @Guide(description: "Broad style. Empty when unknown.")
    var genre: String

    @Guide(description: "True when you can state real details for this recording. False when you cannot create details or would have to invent — not a claim that published history is missing.")
    var isWellKnown: Bool
}

@available(macOS 26, *)
enum OnDeviceNoteSession {
    static func generate(_ prompt: String) async -> TrackNote? {
        let session = LanguageModelSession(instructions: OnDeviceNoteCopy.instructions)
        do {
            let response = try await session.respond(to: prompt, generating: OnDeviceTrackFields.self)
            let fields = response.content
            return OnDeviceNoteMap.note(
                trackStory: fields.trackStory,
                albumContext: fields.albumContext,
                funFact: fields.funFact,
                genre: fields.genre,
                isWellKnown: fields.isWellKnown
            )
        } catch {
            return nil
        }
    }
}
#else
enum OnDeviceNoteModel {
    static func availability() -> OnDeviceNoteAvailability {
        .unavailable
    }

    static func generate(_ prompt: String) async -> TrackNote? {
        nil
    }
}
#endif
