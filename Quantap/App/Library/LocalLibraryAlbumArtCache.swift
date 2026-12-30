import AppKit
import ImageIO

@MainActor
enum LocalLibraryAlbumArtCache {
    private static let maxMissedPaths = 1_024
    private static let totalCostLimitBytes = 32 * 1_024 * 1_024
    private static let cache: NSCache<NSString, NSImage> = {
        let c = NSCache<NSString, NSImage>()
        c.countLimit = 256
        c.totalCostLimit = totalCostLimitBytes
        return c
    }()

    private struct ThumbnailKey: Hashable, Sendable {
        let path: String
        let maxPixelSize: Int
    }

    private actor ThumbnailLoader {
        private struct Entry {
            let id: UUID
            var waiters: Set<UUID>
            let task: Task<CGImage?, Never>
        }

        private let maxConcurrent = 4
        private var activeDecodes = 0
        private var slotWaiters: [(id: UUID, cont: CheckedContinuation<Bool, Never>)] = []
        private var inFlight: [ThumbnailKey: Entry] = [:]

        func load(key: ThumbnailKey) async -> CGImage? {
            guard !Task.isCancelled else { return nil }
            let waiterID = UUID()
            let (entryID, task) = acquireOrStart(key: key, waiterID: waiterID)
            return await withTaskCancellationHandler {
                let image = await task.value
                removeWaiter(key: key, entryID: entryID, waiterID: waiterID)
                return Task.isCancelled ? nil : image
            } onCancel: {
                Task { await self.cancelWaiter(key: key, entryID: entryID, waiterID: waiterID) }
            }
        }

        private func acquireOrStart(key: ThumbnailKey, waiterID: UUID) -> (UUID, Task<CGImage?, Never>) {
            if var existing = inFlight[key] {
                existing.waiters.insert(waiterID)
                inFlight[key] = existing
                return (existing.id, existing.task)
            }
            let entryID = UUID()
            let task = Task(priority: .utility) { [weak self] () -> CGImage? in
                guard let self else { return nil }
                guard await acquireSlot() else {
                    await finish(key: key, entryID: entryID)
                    return nil
                }
                let image: CGImage? = if Task.isCancelled {
                    nil
                } else {
                    await runDetachedCancellable(priority: .utility) {
                        LocalLibraryAlbumArtCache.loadThumbnailData(
                            forPath: key.path,
                            maxPixelSize: key.maxPixelSize
                        )
                    }
                }
                await releaseSlot()
                await finish(key: key, entryID: entryID)
                return image
            }
            inFlight[key] = Entry(id: entryID, waiters: [waiterID], task: task)
            return (entryID, task)
        }

        private func removeWaiter(key: ThumbnailKey, entryID: UUID, waiterID: UUID) {
            guard var entry = inFlight[key], entry.id == entryID else { return }
            entry.waiters.remove(waiterID)
            inFlight[key] = entry
        }

        private func cancelWaiter(key: ThumbnailKey, entryID: UUID, waiterID: UUID) {
            guard var entry = inFlight[key], entry.id == entryID else { return }
            entry.waiters.remove(waiterID)
            if entry.waiters.isEmpty {
                inFlight.removeValue(forKey: key)
                entry.task.cancel()
            } else {
                inFlight[key] = entry
            }
        }

        private func finish(key: ThumbnailKey, entryID: UUID) {
            if inFlight[key]?.id == entryID {
                inFlight.removeValue(forKey: key)
            }
        }

        private func acquireSlot() async -> Bool {
            if Task.isCancelled { return false }
            if activeDecodes < maxConcurrent {
                activeDecodes += 1
                return true
            }
            let slotID = UUID()
            return await withTaskCancellationHandler {
                await withCheckedContinuation { cont in
                    if Task.isCancelled {
                        cont.resume(returning: false)
                        return
                    }
                    if activeDecodes < maxConcurrent {
                        activeDecodes += 1
                        cont.resume(returning: true)
                        return
                    }
                    slotWaiters.append((slotID, cont))
                }
            } onCancel: {
                Task { await self.cancelSlotWaiter(id: slotID) }
            }
        }

        private func cancelSlotWaiter(id: UUID) {
            guard let idx = slotWaiters.firstIndex(where: { $0.id == id }) else { return }
            let waiter = slotWaiters.remove(at: idx)
            waiter.cont.resume(returning: false)
        }

        private func releaseSlot() {
            if !slotWaiters.isEmpty {
                let next = slotWaiters.removeFirst()
                next.cont.resume(returning: true)
            } else {
                activeDecodes = max(0, activeDecodes - 1)
            }
        }
    }

    private nonisolated static let loader = ThumbnailLoader()
    private static var missedPaths: Set<String> = []
    private static var missedOrder: [String] = []

    private static func cacheKey(path: String, maxPixelSize: Int) -> NSString {
        "\(path)#\(maxPixelSize)" as NSString
    }

    static func cachedThumbnail(forPath path: String, maxPixelSize: Int = 320) -> NSImage? {
        guard !path.isEmpty else { return nil }
        return cache.object(forKey: cacheKey(path: path, maxPixelSize: maxPixelSize))
    }

    static func isKnownMiss(forPath path: String) -> Bool {
        !path.isEmpty && missedPaths.contains(path)
    }

    static func store(_ image: NSImage, forPath path: String, maxPixelSize: Int = 320) {
        guard !path.isEmpty else { return }
        if missedPaths.remove(path) != nil {
            missedOrder.removeAll { $0 == path }
        }
        cache.setObject(image, forKey: cacheKey(path: path, maxPixelSize: maxPixelSize), cost: imageCostBytes(image))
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
        let key = ThumbnailKey(path: path, maxPixelSize: maxPixelSize)
        return await loader.load(key: key)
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

    nonisolated static func downsample(data: Data, maxPixelSize: Int) -> CGImage? {
        let sourceOptions: [CFString: Any] = [kCGImageSourceShouldCache: false]
        guard let source = CGImageSourceCreateWithData(data as CFData, sourceOptions as CFDictionary) else {
            return nil
        }
        return createThumbnail(from: source, maxPixelSize: maxPixelSize)
    }

    private nonisolated static func downsample(url: URL, maxPixelSize: Int) -> CGImage? {
        let sourceOptions: [CFString: Any] = [kCGImageSourceShouldCache: false]
        guard let source = CGImageSourceCreateWithURL(url as CFURL, sourceOptions as CFDictionary) else {
            return nil
        }
        return createThumbnail(from: source, maxPixelSize: maxPixelSize)
    }

    private nonisolated static func createThumbnail(from source: CGImageSource, maxPixelSize: Int) -> CGImage? {
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceShouldCacheImmediately: true,
            kCGImageSourceThumbnailMaxPixelSize: maxPixelSize,
        ]
        return CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
    }

    private static func imageCostBytes(_ image: NSImage) -> Int {
        if let rep = image.representations.first, rep.pixelsWide > 0, rep.pixelsHigh > 0 {
            return max(1, rep.pixelsWide * rep.pixelsHigh * 4)
        }
        return max(1, Int(image.size.width * image.size.height) * 4)
    }
}
