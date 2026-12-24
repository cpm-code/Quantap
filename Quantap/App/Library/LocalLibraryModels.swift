import AppKit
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
        case .off: "Repeat Off"
        case .all: "Repeat All"
        case .one: "Repeat One"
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
        guard let info, info.durationSeconds > 0 else { return "—" }
        return LocalLibraryTimeFormat.mmss(info.durationSeconds)
    }

    var sortTrackNumber: Int {
        metadata?.trackNumber ?? 0
    }

    var sortDurationSeconds: Double {
        info?.durationSeconds ?? 0
    }
}

struct LocalQueueItem: Identifiable, Equatable, Sendable {
    let id = UUID()
    let url: URL
    var info: LocalAudioFileInfo?
    var metadata: LocalAudioTrackMetadata?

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

    func loadCoverImage() -> NSImage? {
        if let data = metadata?.coverData, let img = NSImage(data: data) {
            return img
        }
        let dir = url.deletingLastPathComponent()
        for name in ["cover.jpg", "cover.jpeg", "cover.png", "folder.jpg", "folder.png"] {
            let candidate = dir.appendingPathComponent(name)
            if FileManager.default.fileExists(atPath: candidate.path),
               let img = NSImage(contentsOf: candidate) {
                return img
            }
        }
        return nil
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
        let fm = FileManager.default
        guard fm.fileExists(atPath: url.path) else { return }
        let existing = store.existingFileFingerprints(rootID: id)
        var seen: Set<String> = []
        var batch: [LocalIndexedTrack] = []
        var enumerationFailed = false
        guard let enumerator = fm.enumerator(
            at: url,
            includingPropertiesForKeys: [.isRegularFileKey, .contentModificationDateKey, .fileSizeKey],
            options: [.skipsHiddenFiles],
            errorHandler: { _, _ in
                enumerationFailed = true
                return true
            }
        ) else { return }
        for case let fileURL as URL in enumerator {
            if Task.isCancelled { return }
            guard FilePlaybackDoor.supportsPath(fileURL.path) else { continue }
            let values = try? fileURL.resourceValues(forKeys: [.isRegularFileKey, .contentModificationDateKey, .fileSizeKey])
            guard values?.isRegularFile == true else { continue }
            let path = fileURL.path
            seen.insert(path)
            let mtime = values?.contentModificationDate?.timeIntervalSince1970 ?? 0
            let size = Int64(values?.fileSize ?? 0)
            if let prev = existing[path], abs(prev.mtime - mtime) < 0.001, prev.size == size {
                continue
            }
            guard let probed = FilePlaybackDoor.probeMetadata(path: path, loadCover: false) else { continue }
            batch.append(LocalIndexedTrack(path: path, rootID: id, mtime: mtime, size: size, info: probed.info, metadata: probed.metadata))
            if batch.count >= 64 {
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
