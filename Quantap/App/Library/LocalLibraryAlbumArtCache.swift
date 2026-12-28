import AppKit
import ImageIO
import Synchronization

@MainActor
enum LocalLibraryAlbumArtCache {
    private static let maxMissedPaths = 1_024
    private static let cache: NSCache<NSString, NSImage> = {
        let c = NSCache<NSString, NSImage>()
        c.countLimit = 256
        return c
    }()

    private static let probeQueue: OperationQueue = {
        let q = OperationQueue()
        q.name = "com.quantap.library.album-art"
        q.qualityOfService = .utility
        q.maxConcurrentOperationCount = 4
        return q
    }()

    private static var missedPaths: Set<String> = []
    private static var missedOrder: [String] = []

    static func cachedThumbnail(forPath path: String) -> NSImage? {
        guard !path.isEmpty else { return nil }
        return cache.object(forKey: path as NSString)
    }

    static func isKnownMiss(forPath path: String) -> Bool {
        !path.isEmpty && missedPaths.contains(path)
    }

    static func store(_ image: NSImage, forPath path: String) {
        guard !path.isEmpty else { return }
        if missedPaths.remove(path) != nil {
            missedOrder.removeAll { $0 == path }
        }
        cache.setObject(image, forKey: path as NSString)
    }

    static func clearMisses() {
        missedPaths.removeAll()
        missedOrder.removeAll()
    }

    static func storeMiss(forPath path: String) {
        guard !path.isEmpty, missedPaths.insert(path).inserted else { return }
        missedOrder.append(path)
        while missedOrder.count > maxMissedPaths {
            missedPaths.remove(missedOrder.removeFirst())
        }
    }

    static func loadThumbnail(forPath path: String, maxPixelSize: Int = 320) async -> CGImage? {
        guard !path.isEmpty, !Task.isCancelled else { return nil }
        let cancelled = Mutex(false)
        let queue = probeQueue
        return await withTaskCancellationHandler {
            await withCheckedContinuation { continuation in
                queue.addOperation {
                    if cancelled.withLock({ $0 }) {
                        continuation.resume(returning: nil)
                        return
                    }
                    continuation.resume(returning: loadThumbnailData(forPath: path, maxPixelSize: maxPixelSize))
                }
            }
        } onCancel: {
            cancelled.withLock { $0 = true }
        }
    }

    nonisolated static func loadThumbnailData(forPath path: String, maxPixelSize: Int = 320) -> CGImage? {
        guard !path.isEmpty else { return nil }
        let item = LocalQueueItem(url: URL(fileURLWithPath: path))
        if let sidecarURL = LocalLibraryController.sidecarCoverURL(for: item),
           let thumb = downsample(url: sidecarURL, maxPixelSize: maxPixelSize) {
            return thumb
        }
        guard let data = FilePlaybackBridge.probeMetadata(path: path, loadCover: true)?.metadata.coverData else {
            return nil
        }
        return downsample(data: data, maxPixelSize: maxPixelSize)
    }

    private nonisolated static func downsample(url: URL, maxPixelSize: Int) -> CGImage? {
        guard let source = CGImageSourceCreateWithURL(url as CFURL, nil) else { return nil }
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: maxPixelSize,
        ]
        return CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
    }

    private nonisolated static func downsample(data: Data, maxPixelSize: Int) -> CGImage? {
        guard let source = CGImageSourceCreateWithData(data as CFData, nil) else { return nil }
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: maxPixelSize,
        ]
        return CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
    }
}
