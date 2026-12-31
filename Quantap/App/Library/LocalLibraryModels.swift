import Foundation

enum LocalLibraryRepeatMode: Int, CaseIterable, Equatable, Sendable {
    case off = 0
    case all = 1
    case one = 2

    var next: LocalLibraryRepeatMode {
        switch self {
        case .off: .all
        case .all: .one
        case .one: .off
        }
    }

    var symbolName: String {
        switch self {
        case .off, .all: "repeat"
        case .one: "repeat.1"
        }
    }

    var label: String {
        switch self {
        case .off: loc("Repeat Off")
        case .all: loc("Repeat All")
        case .one: loc("Repeat One")
        }
    }
}

struct LocalQueueSnapshot: Equatable, Sendable {
    let items: [LocalLibraryEntry]
    let currentIndex: Int?
    let resumeSeconds: Double
    let shuffleEnabled: Bool
    let repeatMode: LocalLibraryRepeatMode
}

struct LocalLibraryRoot: Identifiable, Equatable, Sendable {
    let id: UUID
    let url: URL
    let name: String
    let isReachable: Bool
}

struct LocalLibraryEntry: Identifiable, Equatable, Sendable {
    let id: String
    let url: URL
    let isDirectory: Bool
    let fileName: String
    var info: LocalAudioFileInfo?
    var metadata: LocalAudioTrackMetadata?
    var cueStartSeconds: Double?
    var cueEndSeconds: Double?

    var displayTitle: String {
        if isDirectory { return fileName }
        if let title = metadata?.title, !title.isEmpty { return title }
        return url.deletingPathExtension().lastPathComponent
    }

    var displayArtist: String {
        metadata?.artist ?? ""
    }

    var displayAlbum: String {
        metadata?.album ?? ""
    }

    var displayTrackNumber: String {
        guard let n = metadata?.trackNumber, n > 0 else { return "" }
        return String(n)
    }

    var displayFormat: String {
        info?.formatSummary ?? ""
    }

    var displayDuration: String {
        if let start = cueStartSeconds {
            let end = cueEndSeconds ?? info?.durationSeconds ?? 0
            let span = end - start
            return span > 0 ? LocalLibraryTimeFormat.mmss(span) : "—"
        }
        guard let info, info.durationSeconds > 0 else { return "—" }
        return LocalLibraryTimeFormat.mmss(info.durationSeconds)
    }

    var sortTrackNumber: Int {
        metadata?.trackNumber ?? 0
    }

    var sortDurationSeconds: Double {
        if let start = cueStartSeconds {
            let end = cueEndSeconds ?? info?.durationSeconds ?? 0
            return max(0, end - start)
        }
        return info?.durationSeconds ?? 0
    }
}

struct LocalQueueItem: Identifiable, Equatable, Sendable {
    let id = UUID()
    let url: URL
    var info: LocalAudioFileInfo?
    var metadata: LocalAudioTrackMetadata?
    var cueStartSeconds: Double?
    var cueEndSeconds: Double?

    var cueOffsetSeconds: Double {
        cueStartSeconds ?? 0
    }

    var effectiveDurationSeconds: Double {
        max(0, (cueEndSeconds ?? info?.durationSeconds ?? 0) - (cueStartSeconds ?? 0))
    }

    mutating func mergeProbed(info: LocalAudioFileInfo, metadata: LocalAudioTrackMetadata) {
        self.info = info
        if cueStartSeconds != nil, let existing = self.metadata {
            self.metadata = LocalAudioTrackMetadata(
                title: existing.title,
                artist: existing.artist,
                album: existing.album,
                albumArtist: existing.albumArtist,
                year: existing.year,
                genre: existing.genre,
                trackNumber: existing.trackNumber,
                trackTotal: existing.trackTotal,
                discNumber: existing.discNumber,
                coverData: existing.coverData ?? metadata.coverData,
                coverMime: existing.coverMime.isEmpty ? metadata.coverMime : existing.coverMime,
                replayGain: existing.replayGain ?? metadata.replayGain
            )
        } else {
            self.metadata = metadata
        }
    }

    var displayTitle: String {
        if let title = metadata?.title, !title.isEmpty { return title }
        return url.deletingPathExtension().lastPathComponent
    }

    var displayArtist: String {
        metadata?.artist ?? ""
    }

    var displayAlbum: String {
        metadata?.album ?? ""
    }

    var formatSummary: String {
        info?.formatSummary ?? ""
    }
}

enum LocalLibraryTimeFormat {
    static func mmss(_ seconds: Double) -> String {
        guard seconds.isFinite, seconds >= 0 else { return "0:00" }
        let total = Int(seconds.rounded(.down))
        let h = total / 3_600
        let m = (total % 3_600) / 60
        let s = total % 60
        if h > 0 {
            return String(format: "%d:%02d:%02d", h, m, s)
        }
        return String(format: "%d:%02d", m, s)
    }
}

extension LocalLibraryRoot {
    nonisolated func index(into store: LocalLibraryStore) {
        #if DEBUG
        assert(!Thread.isMainThread || QuantapLog.isRunningUnderXCTest, "LocalLibraryRoot.index(into:) must run off the main thread")
        #endif
        let fm = FileManager.default
        let canonicalRoot = LocalLibraryController.canonicalFileURL(url)
        guard fm.fileExists(atPath: canonicalRoot.path) else { return }
        let existing = store.existingFileFingerprints(rootID: id)
        var seen: Set<String> = []
        var batch: [LocalIndexedTrack] = []
        var enumerationFailed = false
        let prefetchKeys: [URLResourceKey] = [
            .isRegularFileKey,
            .isSymbolicLinkKey,
            .contentModificationDateKey,
            .fileSizeKey,
        ]
        guard let enumerator = fm.enumerator(
            at: canonicalRoot,
            includingPropertiesForKeys: prefetchKeys,
            options: [.skipsHiddenFiles],
            errorHandler: { _, _ in
                enumerationFailed = true
                return true
            }
        ) else { return }
        let prefetchSet = Set(prefetchKeys)
        for case let fileURL as URL in enumerator {
            if Task.isCancelled { return }
            let values = try? fileURL.resourceValues(forKeys: prefetchSet)
            let isSymlink = values?.isSymbolicLink == true
            let resolvedURL: URL
            let resolvedValues: URLResourceValues?
            if isSymlink {
                resolvedURL = LocalLibraryController.canonicalFileURL(fileURL)
                guard FilePlaybackBridge.supportsPath(resolvedURL.path) else { continue }
                resolvedValues = try? resolvedURL.resourceValues(forKeys: prefetchSet)
                guard resolvedValues?.isRegularFile == true else { continue }
            } else {
                guard values?.isRegularFile == true, FilePlaybackBridge.supportsPath(fileURL.path) else { continue }
                resolvedURL = fileURL
                resolvedValues = values
            }
            let path = resolvedURL.path
            seen.insert(path)
            let mtime = resolvedValues?.contentModificationDate?.timeIntervalSince1970 ?? 0
            let size = Int64(resolvedValues?.fileSize ?? 0)
            if let prev = existing[path], abs(prev.mtime - mtime) < 0.001, prev.size == size {
                continue
            }
            guard let probed = FilePlaybackBridge.probeMetadata(path: path, loadCover: false) else { continue }
            batch.append(LocalIndexedTrack(path: path, rootID: id, mtime: mtime, size: size, info: probed.info, metadata: probed.metadata))
            if batch.count >= 64 {
                if Task.isCancelled { return }
                store.upsertTracks(batch)
                batch.removeAll(keepingCapacity: true)
            }
        }
        if Task.isCancelled { return }
        if !batch.isEmpty {
            store.upsertTracks(batch)
        }
        // Only prune missing paths after a complete scan of a still-reachable root.
        guard !enumerationFailed, fm.fileExists(atPath: url.path) else { return }
        store.pruneRoot(rootID: id, keepingPaths: seen)
    }
}
