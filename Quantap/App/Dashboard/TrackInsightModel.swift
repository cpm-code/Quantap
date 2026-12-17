import Darwin
import Foundation
import os
import SwiftUI

@MainActor
@Observable
final class TrackInsightModel {
    var phase: MusicInsightPhase = .idle
    var note: TrackNotePhase = .idle
    var httpFetch: (@Sendable (URLRequest) async -> MusicInsightHTTP)?
    var noteAvailabilityOverride: Bool?

    @ObservationIgnored private let teardownBag = DeinitTeardownBag()
    private var shown: MusicInsightQuery.Request?
    private var inFlightInsightQuery: MusicInsightQuery.Request?
    private var inFlightNoteQuery: MusicInsightQuery.Request?
    private var noteState = TrackNoteState()
    private var lastNoteAvailable: Bool?

    func cancelInFlight() {
        teardownBag.cancelTask(forKey: "insight")
        teardownBag.cancelTask(forKey: "note")
        inFlightInsightQuery = nil
        inFlightNoteQuery = nil
        if case .loading = phase { phase = .idle }
        if noteState.phase == .loading {
            noteState = TrackNoteState()
            note = .idle
        }
    }

    func follow(session: StreamSession) {
        follow(
            artist: session.music.track?.artist ?? "",
            title: session.music.track?.name ?? "",
            cardLine: session.musicCardTrackName,
            album: session.music.musicAlbumName
        )
    }

    func follow(artist: String, title: String, cardLine: String, album: String) {
        let query = MusicInsightQuery.request(artist: artist, title: title, cardLine: cardLine, album: album)
        shown = query
        let trackCached = query.map { MusicInsightMemory.get(MusicInsightQuery.cacheKey($0)) } ?? nil
        let priorPhase = phase
        var next = MusicInsightFollow.begin(phase: priorPhase, query: query, cached: trackCached)
        if next.fetch, trackCached == nil, let query,
           case .loading = next.0,
           let releaseKey = MusicInsightQuery.releaseCacheKey(query),
           case .ready(let warm)? = MusicInsightMemory.get(releaseKey),
           MusicInsightFollow.hasArtwork(warm) {
            next = (.ready(MusicInsightFollow.retitled(warm, to: query)), true)
        }
        if phase != next.0 {
            phase = next.0
        }
        let previous: MusicInsightPhase = if case .ready = next.0 {
            next.0
        } else {
            priorPhase
        }
        let version = QuantapVersion.current()?.markedVersion ?? "0"
        let agent = "Quantap/\(version) (com.quantap.app)"
        let noteAvail = noteAvailabilityOverride ?? (OnDeviceNoteModel.availability() == .available)
        followNote(query: query, available: noteAvail)
        guard next.fetch, let query, inFlightInsightQuery != query else { return }
        inFlightInsightQuery = query
        let country = Locale.current.region?.identifier ?? "US"
        let customFetch = httpFetch
        let spawned = Task { [weak self] in
            let load = await MusicInsightClient.load(query, country: country, userAgent: agent) { request in
                if let customFetch { return await customFetch(request) }
                return await MusicInsightURLFetch.data(for: request)
            }
            guard !Task.isCancelled, let self else { return }
            if inFlightInsightQuery == query {
                inFlightInsightQuery = nil
            }
            MusicInsightMemory.insert(load, query: query)
            guard let applied = MusicInsightFollow.apply(
                load: load,
                query: query,
                shown: shown,
                previous: previous
            ) else { return }
            if phase != applied {
                phase = applied
            }
        }
        teardownBag.replaceTask(spawned, forKey: "insight")
    }

    private func followNote(query: MusicInsightQuery.Request?, available: Bool) {
        if query == noteState.query, lastNoteAvailable == available {
            switch noteState.phase {
            case .loading, .note:
                return
            case .idle, .unavailable, .missed, .saveFailed:
                break
            }
        }
        if let query, inFlightNoteQuery == query, lastNoteAvailable == available {
            return
        }
        lastNoteAvailable = available
        let file = OnDeviceNoteClient.notesFileURL()
        inFlightNoteQuery = query
        let spawned = Task { [weak self] in
            let cache = await TrackNoteFile.readOffCaller(file)
            guard !Task.isCancelled, let self else { return }
            if inFlightNoteQuery == query {
                inFlightNoteQuery = nil
            }
            let cached = query.flatMap { cache.get(MusicInsightQuery.cacheKey($0)) }
            let started = trackNoteFollowStep(state: noteState, query: query, available: available, cached: cached)
            noteState = started.0
            if note != started.0.phase {
                note = started.0.phase
            }
            guard started.fetch, let query else { return }
            let loaded = await OnDeviceNoteClient.load(query: query, cache: cache) { prompt in
                await OnDeviceNoteModel.generate(prompt)
            }
            guard !Task.isCancelled else { return }
            let wrote = loaded.stored
                ? await Task.detached(priority: .utility) { OnDeviceNoteClient.writeNotes(loaded.cache, to: file) }.value
                : true
            guard !Task.isCancelled else { return }
            let applied = trackNotePhaseAfterSave(
                trackNoteFollowApply(state: noteState, query: query, note: wrote ? loaded.note : nil),
                stored: loaded.stored,
                wrote: wrote
            )
            guard applied.query == query, noteState.phase == .loading else { return }
            noteState = applied
            if note != applied.phase {
                note = applied.phase
            }
        }
        teardownBag.replaceTask(spawned, forKey: "note")
    }
}

func trackNoteFollowStep(
    state: TrackNoteState,
    query: MusicInsightQuery.Request?,
    available: Bool,
    cached: TrackNote?
) -> (TrackNoteState, fetch: Bool) {
    var current = trackNoteFollowState(state)
    var next = QuantapTrackNoteFollowState()
    var fetch: Int32 = 0
    if let query {
        query.artist.withCString { artist in
            query.title.withCString { title in
                query.album.withCString { album in
                    if let cached {
                        var table = cached.packedTable()
                        TrackNoteCopy.uncertain.withCString { uncertain in
                            _ = quantap_track_note_follow_step(
                                &current,
                                1,
                                artist,
                                title,
                                album,
                                available ? 1 : 0,
                                1,
                                &table,
                                uncertain,
                                &next,
                                &fetch
                            )
                        }
                    } else {
                        TrackNoteCopy.uncertain.withCString { uncertain in
                            _ = quantap_track_note_follow_step(
                                &current,
                                1,
                                artist,
                                title,
                                album,
                                available ? 1 : 0,
                                0,
                                nil,
                                uncertain,
                                &next,
                                &fetch
                            )
                        }
                    }
                }
            }
        }
    } else {
        TrackNoteCopy.uncertain.withCString { uncertain in
            _ = quantap_track_note_follow_step(&current, 0, nil, nil, nil, available ? 1 : 0, 0, nil, uncertain, &next, &fetch)
        }
    }
    return (trackNoteState(next), fetch: fetch != 0)
}

func trackNoteFollowApply(
    state: TrackNoteState,
    query: MusicInsightQuery.Request,
    note: TrackNote?
) -> TrackNoteState {
    var current = trackNoteFollowState(state)
    var next = QuantapTrackNoteFollowState()
    query.artist.withCString { artist in
        query.title.withCString { title in
            query.album.withCString { album in
                TrackNoteCopy.uncertain.withCString { uncertain in
                    if let note {
                        var stored = note.packedTable()
                        _ = quantap_track_note_follow_apply(&current, artist, title, album, 1, &stored, uncertain, &next)
                    } else {
                        _ = quantap_track_note_follow_apply(&current, artist, title, album, 0, nil, uncertain, &next)
                    }
                }
            }
        }
    }
    return trackNoteState(next)
}

private func trackNoteFollowState(_ state: TrackNoteState) -> QuantapTrackNoteFollowState {
    var packed = QuantapTrackNoteFollowState()
    packed.phase = state.phase.code
    switch state.phase {
    case .note(let text), .saveFailed(let text):
        quantapBridgedCopyFixedCString(&packed.noteText, text)
    default:
        break
    }
    if let query = state.query {
        packed.hasQuery = 1
        quantapBridgedCopyFixedCString(&packed.artist, query.artist)
        quantapBridgedCopyFixedCString(&packed.title, query.title)
        quantapBridgedCopyFixedCString(&packed.album, query.album)
    }
    return packed
}

private func trackNoteState(_ packed: QuantapTrackNoteFollowState) -> TrackNoteState {
    var state = TrackNoteState()
    if packed.hasQuery != 0 {
        state.query = MusicInsightQuery.Request(
            artist: quantapBridgedFixedCString(packed.artist),
            title: quantapBridgedFixedCString(packed.title),
            album: quantapBridgedFixedCString(packed.album)
        )
    }
    state.phase = TrackNotePhase.from(code: packed.phase, text: quantapBridgedFixedCString(packed.noteText))
    return state
}
