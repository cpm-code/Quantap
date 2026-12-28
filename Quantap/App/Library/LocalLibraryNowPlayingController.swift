import AppKit
import Foundation
import ImageIO
import MediaPlayer

struct NowPlayingSnapshot: Equatable, Sendable {
    var title: String
    var artist: String
    var album: String
    var durationSeconds: Double
    var elapsedSeconds: Double
    var isPlaying: Bool
    var isPaused: Bool
    var artworkData: Data?
    var canPlayNext: Bool
    var canPlayPrevious: Bool

    var playbackRate: Double {
        isPlaying && !isPaused ? 1.0 : 0.0
    }
}

enum NowPlayingRemoteAction: Equatable, Sendable {
    case play
    case pause
    case togglePlayPause
    case nextTrack
    case previousTrack
    case seek(Double)
}

@MainActor
protocol NowPlayingBackend: AnyObject {
    func activate(handler: @escaping @MainActor (NowPlayingRemoteAction) -> Bool)
    func deactivate()
    func publish(_ snapshot: NowPlayingSnapshot)
    func clear()
}

enum OffMainArtworkDecoder {
    nonisolated static func decodeCGImage(data: Data, maxPixelSize: Int) async -> CGImage? {
        await withCheckedContinuation { continuation in
            DispatchQueue.global(qos: .utility).async {
                guard let source = CGImageSourceCreateWithData(data as CFData, nil) else {
                    continuation.resume(returning: nil)
                    return
                }
                let options: [CFString: Any] = [
                    kCGImageSourceCreateThumbnailFromImageAlways: true,
                    kCGImageSourceCreateThumbnailWithTransform: true,
                    kCGImageSourceShouldCacheImmediately: true,
                    kCGImageSourceThumbnailMaxPixelSize: maxPixelSize,
                ]
                let cgImage = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
                    ?? CGImageSourceCreateImageAtIndex(source, 0, nil)
                continuation.resume(returning: cgImage)
            }
        }
    }
}

@MainActor
final class SystemNowPlayingBackend: NowPlayingBackend {
    private var commandTokens: [(MPRemoteCommand, Any)] = []
    private var cachedArtworkData: Data?
    private var cachedArtwork: MPMediaItemArtwork?
    private var pendingArtworkData: Data?
    private var artworkDecodeTask: Task<Void, Never>?
    private var lastSnapshot: NowPlayingSnapshot?

    func activate(handler: @escaping @MainActor (NowPlayingRemoteAction) -> Bool) {
        deactivate()
        let center = MPRemoteCommandCenter.shared()

        register(center.playCommand) {
            handler(.play)
        }
        register(center.pauseCommand) {
            handler(.pause)
        }
        register(center.togglePlayPauseCommand) {
            handler(.togglePlayPause)
        }
        register(center.nextTrackCommand) {
            handler(.nextTrack)
        }
        register(center.previousTrackCommand) {
            handler(.previousTrack)
        }
        center.changePlaybackPositionCommand.isEnabled = true
        let seekToken = center.changePlaybackPositionCommand.addTarget { event in
            guard let posEvent = event as? MPChangePlaybackPositionCommandEvent else {
                return .commandFailed
            }
            let targetSeconds = posEvent.positionTime
            return Self.dispatchOnMain {
                handler(.seek(targetSeconds))
            }
        }
        commandTokens.append((center.changePlaybackPositionCommand, seekToken))
    }

    func deactivate() {
        for (command, token) in commandTokens {
            command.removeTarget(token)
            command.isEnabled = false
        }
        commandTokens.removeAll()
        clear()
    }

    func publish(_ snapshot: NowPlayingSnapshot) {
        lastSnapshot = snapshot
        let center = MPRemoteCommandCenter.shared()
        center.nextTrackCommand.isEnabled = snapshot.canPlayNext
        center.previousTrackCommand.isEnabled = snapshot.canPlayPrevious
        center.changePlaybackPositionCommand.isEnabled = snapshot.isPlaying && snapshot.durationSeconds > 0

        let infoCenter = MPNowPlayingInfoCenter.default()
        var info: [String: Any] = [
            MPMediaItemPropertyTitle: snapshot.title,
            MPMediaItemPropertyArtist: snapshot.artist,
            MPMediaItemPropertyAlbumTitle: snapshot.album,
            MPMediaItemPropertyPlaybackDuration: max(0, snapshot.durationSeconds),
            MPNowPlayingInfoPropertyElapsedPlaybackTime: max(0, snapshot.elapsedSeconds),
            MPNowPlayingInfoPropertyPlaybackRate: snapshot.playbackRate,
        ]
        if let artwork = resolvedArtwork(for: snapshot.artworkData) {
            info[MPMediaItemPropertyArtwork] = artwork
        }
        infoCenter.nowPlayingInfo = info
        if snapshot.isPlaying {
            infoCenter.playbackState = snapshot.isPaused ? .paused : .playing
        } else {
            infoCenter.playbackState = .stopped
        }
    }

    func clear() {
        artworkDecodeTask?.cancel()
        artworkDecodeTask = nil
        pendingArtworkData = nil
        lastSnapshot = nil
        cachedArtworkData = nil
        cachedArtwork = nil
        let infoCenter = MPNowPlayingInfoCenter.default()
        infoCenter.nowPlayingInfo = nil
        infoCenter.playbackState = .unknown
    }

    private func resolvedArtwork(for data: Data?) -> MPMediaItemArtwork? {
        guard let data, !data.isEmpty else {
            artworkDecodeTask?.cancel()
            artworkDecodeTask = nil
            pendingArtworkData = nil
            cachedArtworkData = nil
            cachedArtwork = nil
            return nil
        }
        if data == cachedArtworkData, let cachedArtwork {
            return cachedArtwork
        }
        if data != pendingArtworkData {
            artworkDecodeTask?.cancel()
            pendingArtworkData = data
            artworkDecodeTask = Task { @MainActor [weak self] in
                let cgImage = await OffMainArtworkDecoder.decodeCGImage(data: data, maxPixelSize: 600)
                guard let self, !Task.isCancelled, pendingArtworkData == data else { return }
                pendingArtworkData = nil
                artworkDecodeTask = nil
                guard let cgImage else {
                    cachedArtworkData = nil
                    cachedArtwork = nil
                    return
                }
                let img = NSImage(cgImage: cgImage, size: NSSize(width: cgImage.width, height: cgImage.height))
                let artwork = MPMediaItemArtwork(boundsSize: img.size) { _ in img }
                cachedArtworkData = data
                cachedArtwork = artwork
                if let snap = lastSnapshot, snap.artworkData == data {
                    publish(snap)
                }
            }
        }
        return nil
    }

    private func register(_ command: MPRemoteCommand, action: @escaping @MainActor () -> Bool) {
        command.isEnabled = true
        let token = command.addTarget { _ in
            Self.dispatchOnMain(action)
        }
        commandTokens.append((command, token))
    }

    /// MediaRemote may deliver remote commands on an XPC background queue; avoid trapping in assumeIsolated.
    private nonisolated static func dispatchOnMain(
        _ action: @escaping @MainActor () -> Bool
    ) -> MPRemoteCommandHandlerStatus {
        if Thread.isMainThread {
            return MainActor.assumeIsolated {
                action() ? .success : .commandFailed
            }
        }
        Task { @MainActor in
            _ = action()
        }
        return .success
    }
}

@MainActor
final class LocalLibraryNowPlayingController {
    private let backend: any NowPlayingBackend
    private(set) var isActive = false
    private var lastPublished: NowPlayingSnapshot?
    private var lastPublishedAt: Date?

    init(backend: (any NowPlayingBackend)? = nil) {
        self.backend = backend ?? SystemNowPlayingBackend()
    }

    func activate(handler: @escaping @MainActor (NowPlayingRemoteAction) -> Bool) {
        guard !isActive else { return }
        isActive = true
        lastPublished = nil
        lastPublishedAt = nil
        backend.activate(handler: handler)
    }

    func deactivate() {
        guard isActive else { return }
        isActive = false
        lastPublished = nil
        lastPublishedAt = nil
        backend.deactivate()
    }

    func publish(_ snapshot: NowPlayingSnapshot, force: Bool = false) {
        guard isActive else { return }
        let now = Date()
        if !force, let prev = lastPublished, let prevAt = lastPublishedAt,
           shouldThrottle(prev: prev, prevAt: prevAt, next: snapshot, now: now) {
            return
        }
        lastPublished = snapshot
        lastPublishedAt = now
        backend.publish(snapshot)
    }

    func clear() {
        lastPublished = nil
        lastPublishedAt = nil
        backend.clear()
    }

    private func shouldThrottle(
        prev: NowPlayingSnapshot,
        prevAt: Date,
        next: NowPlayingSnapshot,
        now: Date
    ) -> Bool {
        guard prev.title == next.title,
              prev.artist == next.artist,
              prev.album == next.album,
              prev.isPlaying == next.isPlaying,
              prev.isPaused == next.isPaused,
              prev.canPlayNext == next.canPlayNext,
              prev.canPlayPrevious == next.canPlayPrevious,
              prev.artworkData == next.artworkData,
              abs(prev.durationSeconds - next.durationSeconds) < 0.5
        else {
            return false
        }
        let dt = max(0, now.timeIntervalSince(prevAt))
        let expectedElapsed = prev.elapsedSeconds + (dt * prev.playbackRate)
        return abs(next.elapsedSeconds - expectedElapsed) < 2.0
    }
}
