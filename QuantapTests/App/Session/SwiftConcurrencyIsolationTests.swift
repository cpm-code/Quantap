import Foundation
@testable import Quantap
import Synchronization
import Testing

@Suite("Swift Concurrency Isolation")
struct SwiftConcurrencyIsolationTests {
    private func repoRoot() -> URL {
        URL(fileURLWithPath: #filePath)
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .deletingLastPathComponent()
            .deletingLastPathComponent()
    }

    @Test func localLibraryStoreHandlesConcurrentUpsertsReadsAndPrunes() async throws {
        let store = LocalLibraryStore(url: URL(fileURLWithPath: ":memory:"))
        try #require(store.isReady)
        let rootID = UUID()
        let workers = 8
        let perWorker = 10

        await withTaskGroup(of: Void.self) { group in
            for worker in 0..<workers {
                group.addTask {
                    var tracks: [LocalIndexedTrack] = []
                    for item in 0..<perWorker {
                        let path = "/tmp/quantap-concurrency-\(worker)-\(item).flac"
                        tracks.append(
                            LocalIndexedTrack(
                                path: path,
                                rootID: rootID,
                                mtime: Double(item + 1),
                                size: Int64(1_024 * (item + 1)),
                                info: LocalAudioFileInfo(
                                    sampleRate: 44_100,
                                    bitsPerSample: 16,
                                    channels: 2,
                                    totalFrames: 44_100 * 120,
                                    codec: "FLAC"
                                ),
                                metadata: LocalAudioTrackMetadata(
                                    title: "Track \(worker)-\(item)",
                                    artist: "Artist",
                                    album: "Album",
                                    albumArtist: "Artist",
                                    year: "2026",
                                    genre: "",
                                    trackNumber: item + 1,
                                    trackTotal: perWorker,
                                    discNumber: 1,
                                    coverData: nil,
                                    coverMime: ""
                                )
                            )
                        )
                    }
                    _ = store.upsertTracks(tracks)
                    _ = store.existingFileFingerprints(rootID: rootID)
                }
            }
        }

        let allFingerprints = store.existingFileFingerprints(rootID: rootID)
        #expect(allFingerprints.count == workers * perWorker)

        let kept = Set(allFingerprints.keys.prefix(5))
        #expect(store.pruneRoot(rootID: rootID, keepingPaths: kept))
        let afterPrune = store.existingFileFingerprints(rootID: rootID)
        #expect(Set(afterPrune.keys) == kept)
    }

    @Test func teardownBagReplaceObserversRemovesPreviousTokens() {
        let bag = DeinitTeardownBag()
        let center = NotificationCenter()
        let name = Notification.Name("com.quantap.test.replace-observers")
        let counts = Mutex((first: 0, second: 0))

        let token1 = center.addObserver(forName: name, object: nil, queue: nil) { _ in
            counts.withLock { $0.first += 1 }
        }
        bag.replaceObservers(forKey: "obs", [(token1, center)])
        center.post(name: name, object: nil)
        #expect(counts.withLock { $0.first } == 1)

        let token2 = center.addObserver(forName: name, object: nil, queue: nil) { _ in
            counts.withLock { $0.second += 1 }
        }
        bag.replaceObservers(forKey: "obs", [(token2, center)])
        center.post(name: name, object: nil)
        #expect(counts.withLock { $0.first } == 1)
        #expect(counts.withLock { $0.second } == 1)

        bag.tearDown()
        center.post(name: name, object: nil)
        #expect(counts.withLock { $0.first } == 1)
        #expect(counts.withLock { $0.second } == 1)
    }

    @Test func audioFormatAnalyzerHandlesConcurrentProbes() async {
        let analyzer = AudioFormatAnalyzer(maxSamples: 128)
        let sample: [Float] = (0..<128).map { sinf(Float($0) * 0.1) * 0.25 }
        await withTaskGroup(of: Int.self) { group in
            for _ in 0..<8 {
                group.addTask {
                    sample.withUnsafeBufferPointer { buf in
                        guard let base = buf.baseAddress else { return 0 }
                        return analyzer.probe(buffer: base, count: buf.count).samples
                    }
                }
            }
            for await count in group {
                #expect(count > 0)
            }
        }
    }

    @Test func musicCacheResetsCancelInFlightTasks() async throws {
        let badgeStore = AlbumBadgeLookupStore()
        let badgeCancelled = Mutex(false)
        let badgeStarted = AsyncStream<Void>.makeStream()
        let badgeTask = Task {
            await badgeStore.coalesced(key: "artist|album") { _ in
                badgeStarted.continuation.yield()
                try? await Task.sleep(for: .seconds(10))
                if Task.isCancelled { badgeCancelled.withLock { $0 = true } }
                return .failed
            }
        }
        for await _ in badgeStarted.stream {
            break
        }
        await badgeStore.reset()
        _ = await badgeTask.value
        #expect(badgeCancelled.withLock { $0 })

        let catalog = MusicCatalogCoordinator()
        let query = try #require(MusicInsightQuery.request(artist: "Artist", title: "Title", cardLine: "Artist — Title", album: "Album"))
        let insightCancelled = Mutex(false)
        let insightStarted = AsyncStream<Void>.makeStream()
        let insightTask = Task {
            await catalog.resolveSong(query: query, country: "US") { _ in
                insightStarted.continuation.yield()
                try? await Task.sleep(for: .seconds(10))
                if Task.isCancelled { insightCancelled.withLock { $0 = true } }
                return .failed
            }
        }
        for await _ in insightStarted.stream {
            break
        }
        await catalog.reset()
        _ = await insightTask.value
        #expect(insightCancelled.withLock { $0 })
    }

    @Test @MainActor func postControlSessionAdvancesEngineSnapshotVersion() {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        let before = session.readEngineSnapshot().appliedIntentVersion
        session.postControlSession(op: Int32(quantapControlSessionSettings))
        let after = session.readEngineSnapshot().appliedIntentVersion
        #expect(after > before)
    }

    @Test(arguments: [
        "scripts/check-swift-concurrency-escapes.py",
        "scripts/check-detached-task-hygiene.py",
        "scripts/gen-c-bridge-fuzz.py",
        "scripts/check-signed-cap-casts.py",
        "scripts/check-native-pointer-identity.py",
        "scripts/check-session-ownership.py",
    ])
    func structuralGateSelfTestPasses(relativePath: String) throws {
        let script = repoRoot().appendingPathComponent(relativePath)
        try #require(FileManager.default.isExecutableFile(atPath: script.path))
        let process = Process()
        process.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        process.arguments = ["python3", script.path, "--self-test"]
        let pipe = Pipe()
        process.standardOutput = pipe
        process.standardError = pipe
        try process.run()
        process.waitUntilExit()
        #expect(process.terminationStatus == 0, "self-test failed for \(relativePath)")
    }
}
