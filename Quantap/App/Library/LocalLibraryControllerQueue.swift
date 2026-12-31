import AppKit
import Foundation
import SwiftUI

struct FilePlaybackControlBridge: Sendable {
    var start: @Sendable (String, String?, UInt32, Int32, Bool, Int32, UInt64, Bool, Bool, Bool, Int32, Int32) -> Bool
    var stop: @Sendable () -> Void
    var setPaused: @Sendable (Bool) -> Void
    var seek: @Sendable (UInt64) -> Bool
    var reconfigure: @Sendable (UInt32, Int32, Bool, Int32, Bool) -> Bool
    var advanceFormatSwitch: @Sendable (Int32, Int32, Bool) -> Bool
    var setNext: @Sendable (String?, Bool, Int32, Int32) -> Bool
    var status: @Sendable () -> LocalFilePlaybackStatus

    static let live = FilePlaybackControlBridge(
        start: { path, nextPath, outputDevice, endpointBits, dspOn, multiplier, startFrame, startPaused, dopEnabled, nextDopEnabled, dsdLowPassHz, dsdGainDb in
            FilePlaybackBridge.start(
                path: path,
                nextPath: nextPath,
                outputDevice: outputDevice,
                endpointBits: endpointBits,
                dspOn: dspOn,
                multiplier: multiplier,
                startFrame: startFrame,
                startPaused: startPaused,
                dopEnabled: dopEnabled,
                nextDopEnabled: nextDopEnabled,
                dsdLowPassHz: dsdLowPassHz,
                dsdGainDb: dsdGainDb
            )
        },
        stop: { FilePlaybackBridge.stop() },
        setPaused: { FilePlaybackBridge.setPaused($0) },
        seek: { FilePlaybackBridge.seek(frame: $0) },
        reconfigure: { outputDevice, endpointBits, dspOn, multiplier, dopEnabled in
            FilePlaybackBridge.reconfigure(
                outputDevice: outputDevice,
                endpointBits: endpointBits,
                dspOn: dspOn,
                multiplier: multiplier,
                dopEnabled: dopEnabled
            )
        },
        advanceFormatSwitch: { endpointBits, multiplier, dopEnabled in
            FilePlaybackBridge.advanceFormatSwitch(endpointBits: endpointBits, multiplier: multiplier, dopEnabled: dopEnabled)
        },
        setNext: { FilePlaybackBridge.setNext($0, dopEnabled: $1, dsdLowPassHz: $2, dsdGainDb: $3) },
        status: { FilePlaybackBridge.status() }
    )
}

extension LocalLibraryController {
    var probeTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "probe") } set { teardownBag.storeTask(newValue, forKey: "probe") }
    }

    var directoryLoadTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "directoryLoad") } set { teardownBag.storeTask(newValue, forKey: "directoryLoad") }
    }

    var searchTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "search") } set { teardownBag.storeTask(newValue, forKey: "search") }
    }

    var indexTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "index") } set { teardownBag.storeTask(newValue, forKey: "index") }
    }

    var startTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "start") } set { teardownBag.storeTask(newValue, forKey: "start") }
    }

    var stopTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "stop") } set { teardownBag.storeTask(newValue, forKey: "stop") }
    }

    var reconfigureTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "reconfigure") } set { teardownBag.storeTask(newValue, forKey: "reconfigure") }
    }

    var formatSwitchTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "formatSwitch") } set { teardownBag.storeTask(newValue, forKey: "formatSwitch") }
    }

    var coverLoadTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "coverLoad") } set { teardownBag.storeTask(newValue, forKey: "coverLoad") }
    }

    var coverDecodeTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "coverDecode") } set { teardownBag.storeTask(newValue, forKey: "coverDecode") }
    }

    var httpOutputTask: Task<Void, Never>? {
        get { teardownBag.task(forKey: "httpOutput") } set { teardownBag.storeTask(newValue, forKey: "httpOutput") }
    }

    func enqueueFileControl(_ work: @escaping @Sendable () -> Void) {
        fileControlQueue.async(execute: work)
    }

    func runFileControl<T: Sendable>(_ work: @escaping @Sendable () -> T) async -> T {
        await withCheckedContinuation { continuation in
            fileControlQueue.async {
                continuation.resume(returning: work())
            }
        }
    }

    func setQueue(_ items: [LocalQueueItem], startingAt index: Int) {
        guard items.indices.contains(index) else { return }
        markQueueMutated()
        pendingResumeSeconds = 0
        if shuffleEnabled {
            unshuffledQueue = items
            let chosen = items[index]
            var rest = items
            rest.remove(at: index)
            rest.shuffle()
            queue = [chosen] + rest
            currentIndex = 0
            if let session, session.inputSource != .localFiles {
                session.setInputSource(.localFiles)
            }
            startQueueItem(at: 0)
        } else {
            unshuffledQueue = []
            queue = items
            currentIndex = index
            if let session, session.inputSource != .localFiles {
                session.setInputSource(.localFiles)
            }
            startQueueItem(at: index)
        }
        persistQueueState()
    }

    func playTrackFromDisplayedList(_ entry: LocalLibraryEntry, orderedEntries: [LocalLibraryEntry]? = nil) {
        guard !entry.isDirectory else {
            openDirectory(entry.url)
            return
        }
        let source = orderedEntries ?? displayedEntries
        let audioEntries = source.filter { !$0.isDirectory }
        guard let targetIdx = audioEntries.firstIndex(where: { $0.id == entry.id }) else { return }
        let items = audioEntries.map {
            LocalQueueItem(
                url: $0.url,
                info: $0.info,
                metadata: $0.metadata,
                cueStartSeconds: $0.cueStartSeconds,
                cueEndSeconds: $0.cueEndSeconds
            )
        }
        setQueue(items, startingAt: targetIdx)
    }

    func enqueueNext(_ entry: LocalLibraryEntry) {
        guard !entry.isDirectory else { return }
        markQueueMutated()
        let item = LocalQueueItem(
            url: entry.url,
            info: entry.info,
            metadata: entry.metadata,
            cueStartSeconds: entry.cueStartSeconds,
            cueEndSeconds: entry.cueEndSeconds
        )
        if let idx = currentIndex, idx + 1 <= queue.count {
            queue.insert(item, at: idx + 1)
        } else {
            queue.append(item)
        }
        if shuffleEnabled {
            unshuffledQueue.append(item)
        }
        syncPreArmedNext()
        session?.syncReplayGainForActiveTrack()
        persistQueueState()
    }

    func appendToQueue(_ entry: LocalLibraryEntry) {
        guard !entry.isDirectory else { return }
        markQueueMutated()
        let item = LocalQueueItem(
            url: entry.url,
            info: entry.info,
            metadata: entry.metadata,
            cueStartSeconds: entry.cueStartSeconds,
            cueEndSeconds: entry.cueEndSeconds
        )
        queue.append(item)
        if shuffleEnabled {
            unshuffledQueue.append(item)
        }
        syncPreArmedNext()
        session?.syncReplayGainForActiveTrack()
        persistQueueState()
    }

    func removeFromQueue(at index: Int) {
        guard queue.indices.contains(index) else { return }
        markQueueMutated()
        let removedID = queue[index].id
        unshuffledQueue.removeAll { $0.id == removedID }
        if let cur = currentIndex {
            if index == cur {
                queue.remove(at: index)
                let nextIndex: Int? = queue.indices.contains(index) ? index : (queue.isEmpty ? nil : queue.count - 1)
                if let nextIndex {
                    if isPlaying {
                        currentIndex = nextIndex
                        pendingResumeSeconds = 0
                        currentSeconds = 0
                        startQueueItem(at: nextIndex)
                    } else {
                        currentIndex = nextIndex
                        setCurrentCoverData(queue[nextIndex].metadata?.coverData)
                        pendingResumeSeconds = 0
                        currentSeconds = 0
                        durationSeconds = queue[nextIndex].effectiveDurationSeconds
                        syncPreArmedNext()
                        session?.syncReplayGainForActiveTrack()
                        publishNowPlaying(force: true)
                    }
                } else {
                    stop()
                    currentIndex = nil
                    setCurrentCoverData(nil)
                    pendingResumeSeconds = 0
                    currentSeconds = 0
                    durationSeconds = 0
                    session?.syncReplayGainForActiveTrack()
                }
                persistQueueState()
                return
            }
            if index < cur {
                currentIndex = cur - 1
            }
        }
        queue.remove(at: index)
        syncPreArmedNext()
        session?.syncReplayGainForActiveTrack()
        persistQueueState()
    }

    func moveQueueItems(fromOffsets source: IndexSet, toOffset destination: Int) {
        guard !queue.isEmpty else { return }
        markQueueMutated()
        let activeID = currentTrack?.id
        queue.move(fromOffsets: source, toOffset: destination)
        if let activeID {
            currentIndex = queue.firstIndex(where: { $0.id == activeID })
        }
        if !shuffleEnabled {
            unshuffledQueue = []
        }
        syncPreArmedNext()
        session?.syncReplayGainForActiveTrack()
        persistQueueState()
    }

    func clearQueue() {
        markQueueMutated()
        guard let cur = currentTrack else {
            queue.removeAll()
            unshuffledQueue.removeAll()
            currentIndex = nil
            setCurrentCoverData(nil)
            currentSeconds = 0
            durationSeconds = 0
            pendingResumeSeconds = 0
            preArmedNext = nil
            session?.syncReplayGainForActiveTrack()
            persistQueueState()
            publishNowPlaying(force: true)
            return
        }
        queue = [cur]
        unshuffledQueue = shuffleEnabled ? [cur] : []
        currentIndex = 0
        syncPreArmedNext()
        session?.syncReplayGainForActiveTrack()
        persistQueueState()
        publishNowPlaying(force: true)
    }

    func playQueueItem(at index: Int) {
        guard queue.indices.contains(index) else { return }
        pendingResumeSeconds = 0
        startQueueItem(at: index)
        persistQueueState()
    }

    func toggleShuffle() {
        setShuffleEnabled(!shuffleEnabled)
    }

    func setShuffleEnabled(_ enabled: Bool) {
        guard shuffleEnabled != enabled else { return }
        shuffleEnabled = enabled
        if enabled {
            unshuffledQueue = queue
            if let curIdx = currentIndex, queue.indices.contains(curIdx) {
                let current = queue[curIdx]
                var rest = queue
                rest.remove(at: curIdx)
                rest.shuffle()
                queue = [current] + rest
                currentIndex = 0
            } else {
                queue.shuffle()
            }
        } else if !unshuffledQueue.isEmpty {
            let activeID = currentTrack?.id
            let presentIDs = Set(queue.map(\.id))
            var restored = unshuffledQueue.filter { presentIDs.contains($0.id) }
            let restoredIDs = Set(restored.map(\.id))
            let extras = queue.filter { !restoredIDs.contains($0.id) }
            restored.append(contentsOf: extras)
            queue = restored
            if let activeID {
                currentIndex = queue.firstIndex(where: { $0.id == activeID })
            }
            unshuffledQueue = []
        }
        syncPreArmedNext()
        session?.syncReplayGainForActiveTrack()
        persistQueueState()
        publishNowPlaying(force: true)
    }

    var isCurrentTrackInAlbumSequence: Bool {
        isTrackInAlbumSequence(at: currentIndex)
    }

    func isTrackInAlbumSequence(at index: Int?) -> Bool {
        guard let idx = index, queue.indices.contains(idx) else { return false }
        let cur = queue[idx]
        let curAlbum = cur.displayAlbum.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        func sharesAlbum(_ other: LocalQueueItem) -> Bool {
            if cur.cueStartSeconds != nil, other.cueStartSeconds != nil, cur.url == other.url {
                return true
            }
            guard !curAlbum.isEmpty else { return false }
            return other.displayAlbum.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() == curAlbum
        }
        return (idx > 0 && sharesAlbum(queue[idx - 1]))
            || (idx + 1 < queue.count && sharesAlbum(queue[idx + 1]))
    }

    func cycleRepeatMode() {
        repeatMode = repeatMode.next
        syncPreArmedNext()
        persistQueueState()
        publishNowPlaying(force: true)
    }

    func nextAutoAdvanceIndex(after index: Int) -> Int? {
        guard !queue.isEmpty else { return nil }
        switch repeatMode {
        case .one:
            return queue.indices.contains(index) ? index : nil
        case .all:
            return (index + 1) % queue.count
        case .off:
            return index + 1 < queue.count ? index + 1 : nil
        }
    }

    func manualNextIndex(after index: Int) -> Int? {
        guard !queue.isEmpty else { return nil }
        if index + 1 < queue.count {
            return index + 1
        }
        return repeatMode == .off ? nil : 0
    }

    func preArmPath(forCurrentItem current: LocalQueueItem, nextIndex: Int?) -> String? {
        guard let nextIdx = nextIndex, queue.indices.contains(nextIdx) else { return nil }
        if current.cueEndSeconds != nil { return nil }
        if (queue[nextIdx].cueStartSeconds ?? 0) > 0 { return nil }
        if session?.dsp.isUpsamplingEnabled == true,
           session?.dsp.dsdPCMGain != .db0,
           current.info?.isDSD != queue[nextIdx].info?.isDSD {
            return nil
        }
        return queue[nextIdx].url.path
    }

    func resolveNextPreArm(forCurrentItem current: LocalQueueItem, currentIndex: Int) -> PreArmedNext? {
        guard let nextIdx = nextAutoAdvanceIndex(after: currentIndex),
              let path = preArmPath(forCurrentItem: current, nextIndex: nextIdx)
        else { return nil }
        let nextItem = queue[nextIdx]
        let nextCfg = currentPlaybackConfig(forSampleRate: nextItem.info?.sampleRate, codec: nextItem.info?.codec)
        let isNextDSDDecimated = nextItem.info?.isDSD == true && !nextCfg.dopEnabled
        let preGainDb = session?.resolvedTrackPreGainDb(
            tags: nextItem.metadata?.replayGain,
            adjacentSameAlbum: isTrackInAlbumSequence(at: nextIdx),
            isDecimatedDSD: isNextDSDDecimated
        )
        return PreArmedNext(
            path: path,
            dopEnabled: nextCfg.dopEnabled,
            dsdLowPassHz: isNextDSDDecimated ? nextCfg.dsdLowPassHz : 0,
            dsdGainDb: isNextDSDDecimated ? nextCfg.dsdGainDb : 0,
            preGainDb: preGainDb
        )
    }

    func syncPreArmedNext() {
        let nextIdx = currentIndex.flatMap { nextAutoAdvanceIndex(after: $0) }
        let nextArm = currentIndex.flatMap { idx in
            currentTrack.flatMap { resolveNextPreArm(forCurrentItem: $0, currentIndex: idx) }
        }
        if let nextIdx, queue.indices.contains(nextIdx), queue[nextIdx].info == nil || queue[nextIdx].metadata == nil {
            let nextItemID = queue[nextIdx].id
            let nextProbePath = queue[nextIdx].url.path
            let probeTask = Task { @MainActor [weak self] in
                let probed = await runDetachedCancellable(priority: .utility) {
                    FilePlaybackBridge.probeMetadata(path: nextProbePath, loadCover: false)
                }
                guard let self, !Task.isCancelled, let probed,
                      let liveIdx = queue.firstIndex(where: { $0.id == nextItemID }),
                      queue[liveIdx].info == nil || queue[liveIdx].metadata == nil else { return }
                let hadInfo = queue[liveIdx].info != nil
                let hadMetadata = queue[liveIdx].metadata != nil
                queue[liveIdx].mergeProbed(info: probed.info, metadata: probed.metadata)
                if !hadInfo || !hadMetadata {
                    syncPreArmedNext()
                }
            }
            teardownBag.replaceTask(probeTask, forKey: "nextMetaProbe")
        }
        guard nextArm != preArmedNext else { return }
        let prevArm = preArmedNext
        preArmedNext = nextArm
        if isPlaying, session?.isPreview != true {
            session?.stageSourceToSinkTrackPreGain()
            let feederChanged: Bool = switch (prevArm, nextArm) {
            case (nil, nil): false
            case (let prev?, let next?): !prev.sameFeederTarget(as: next)
            default: true
            }
            guard feederChanged else { return }
            let bridge = fileBridge
            let dspOn = session?.dsp.isUpsamplingEnabled == true
            let defaultLP = session.map { $0.dsp.dsdPCMFilterPhase.encodeLowPassHz($0.dsp.dsdPCMLowPass) } ?? 0
            let defaultGain: Int32 = dspOn ? 0 : Int32(session?.dsp.dsdPCMGain.rawValue ?? 0)
            let isNextDSDDecimated = nextIdx.flatMap { queue.indices.contains($0) ? queue[$0].info?.isDSD : nil } == true
                && nextArm?.dopEnabled == false
            let dsdLP = isNextDSDDecimated ? (nextArm?.dsdLowPassHz ?? defaultLP) : defaultLP
            let dsdGain = isNextDSDDecimated ? (nextArm?.dsdGainDb ?? defaultGain) : defaultGain
            enqueueFileControl {
                _ = bridge.setNext(nextArm?.path, nextArm?.dopEnabled ?? false, dsdLP, dsdGain)
            }
        }
    }
}
