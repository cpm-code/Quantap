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
        let input = session.playbackEngine.trackInsightInput
        follow(
            artist: input.artist,
            title: input.title,
            cardLine: input.cardLine,
            album: input.album,
            durationMs: input.durationMs
        )
    }

    func follow(artist: String, title: String, cardLine: String, album: String, durationMs: Int = 0) {
        let query = MusicInsightQuery.request(artist: artist, title: title, cardLine: cardLine, album: album, durationMs: durationMs)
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
        guard next.fetch, let query else {
            if inFlightInsightQuery != query {
                teardownBag.cancelTask(forKey: "insight")
                inFlightInsightQuery = nil
            }
            return
        }
        guard inFlightInsightQuery != query else { return }
        inFlightInsightQuery = query
        let country = Locale.current.region?.identifier ?? "US"
        let customFetch = httpFetch
        let spawned = Task { [weak self] in
            let load = await MusicInsightClient.load(
                query,
                country: country,
                userAgent: agent,
                useSharedCatalog: customFetch == nil
            ) { request in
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
                ? await runDetachedCancellable(priority: .utility) { OnDeviceNoteClient.writeNotes(loaded.cache, to: file) }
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
    guard let query else { return (TrackNoteState(), fetch: false) }
    if state.query == query {
        switch state.phase {
        case .loading, .note, .missed, .saveFailed:
            return (state, fetch: false)
        case .unavailable where !available:
            return (state, fetch: false)
        case .idle, .unavailable:
            break
        }
    }
    var next = TrackNoteState(query: query, phase: .idle)
    if let cached {
        let body = TrackNoteCopy.text(cached)
        next.phase = body.isEmpty ? .missed : .note(body)
        return (next, fetch: false)
    }
    if available {
        next.phase = .loading
        return (next, fetch: true)
    }
    next.phase = .unavailable
    return (next, fetch: false)
}

func trackNoteFollowApply(
    state: TrackNoteState,
    query: MusicInsightQuery.Request,
    note: TrackNote?
) -> TrackNoteState {
    guard state.query == query, case .loading = state.phase else { return state }
    var next = state
    guard let note else {
        next.phase = .missed
        return next
    }
    let body = TrackNoteCopy.text(note)
    next.phase = body.isEmpty ? .missed : .note(body)
    return next
}
