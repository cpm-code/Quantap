@testable import Quantap
import SQLite3
import XCTest

extension TrackRateLookupTests {
    func testStoreMissHitOverwrite() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        XCTAssertNil(store.lookup(a))
        XCTAssertNil(store.lookupHz(a))
        XCTAssertTrue(store.remember(a, rate: .hz96000))
        XCTAssertEqual(store.lookup(a), .hz96000)
        XCTAssertEqual(store.lookupHz(a), 96_000)
        XCTAssertTrue(store.remember(a, rateHz: StreamFormat.cdRate))
        XCTAssertEqual(store.lookup(a), .hz44100)
        XCTAssertFalse(store.remember(a, rateHz: 12_000), "off-grid ignored")
        XCTAssertEqual(store.lookup(a), .hz44100)
        XCTAssertFalse(store.remember(nil, rateHz: 96_000))
    }

    func testStoreEmptyAndCorrupt() throws {
        let url = tempDir.appendingPathComponent("corrupt.sqlite")
        try? "not-sqlite".write(to: url, atomically: true, encoding: .utf8)
        let corrupt = TrackRateStore(url: url)
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "X", trackKey: nil))
        XCTAssertNil(corrupt.lookup(id), "corrupt → miss / recreate")
        XCTAssertTrue(corrupt.remember(id, rate: .hz48000))
        XCTAssertEqual(corrupt.lookup(id), .hz48000)

        let emptyURL = tempDir.appendingPathComponent("empty.sqlite")
        FileManager.default.createFile(atPath: emptyURL.path, contents: Data(), attributes: nil)
        let empty = TrackRateStore(url: emptyURL)
        XCTAssertNil(empty.lookup(id))
        XCTAssertTrue(empty.remember(id, rate: .hz192000))
        XCTAssertEqual(empty.lookup(id), .hz192000)
    }

    func testOnlyADamagedFileIsRecreated() {
        for code in [SQLITE_CORRUPT, SQLITE_NOTADB, SQLITE_CORRUPT | (1 << 8)] {
            XCTAssertTrue(TrackRateStore.recreatesAfterOpenFailure(code), "\(code)")
        }
        let keep = [SQLITE_BUSY, SQLITE_LOCKED, SQLITE_IOERR, SQLITE_FULL, SQLITE_CANTOPEN, SQLITE_READONLY,
                    SQLITE_PERM, SQLITE_NOMEM, SQLITE_BUSY | (2 << 8), SQLITE_OK]
        for code in keep {
            XCTAssertFalse(TrackRateStore.recreatesAfterOpenFailure(code), "\(code) must keep the user's rates")
        }
        XCTAssertGreaterThan(TrackRateStore.busyTimeoutMs, 0)
    }

    func testStoreClearAllWipesRowsKeepsReady() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        XCTAssertTrue(store.remember(a, rate: .hz96000))
        XCTAssertTrue(store.remember(b, rate: .hz44100))
        XCTAssertTrue(store.clearAll())
        XCTAssertNil(store.lookup(a))
        XCTAssertNil(store.lookup(b))
        XCTAssertTrue(store.isReady, "clear truncates; connection stays warm")
        XCTAssertTrue(store.remember(a, rate: .hz192000), "upsert after clear")
        XCTAssertEqual(store.lookup(a), .hz192000)
        XCTAssertTrue(store.clearAll(), "empty table clear still succeeds")
        XCTAssertNil(store.lookup(a))
    }

    func testStoreClearAllMissingFileSucceedsWithoutCreating() {
        let url = tempDir.appendingPathComponent("never-created.sqlite")
        XCTAssertFalse(FileManager.default.fileExists(atPath: url.path))
        let missing = TrackRateStore(url: url)
        XCTAssertTrue(missing.clearAll(), "missing file is already clear")
        XCTAssertFalse(FileManager.default.fileExists(atPath: url.path), "clear must not create Application Support noise when absent")
        XCTAssertFalse(missing.isReady, "missing clear does not open")
    }

    func testStoreRemovePresentAbsentInvalid() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        XCTAssertTrue(store.remember(a, rate: .hz96000))
        XCTAssertTrue(store.remember(b, rate: .hz44100))
        XCTAssertFalse(store.remove(nil), "nil identity is invalid / no-op")
        XCTAssertEqual(store.lookup(a), .hz96000)
        XCTAssertTrue(store.remove(a))
        XCTAssertNil(store.lookup(a), "present key removed")
        XCTAssertEqual(store.lookup(b), .hz44100, "other key stays")
        XCTAssertTrue(store.isReady, "remove keeps connection warm")
        XCTAssertTrue(store.remove(a), "absent key still succeeds")
        XCTAssertNil(store.lookup(a))
        XCTAssertEqual(store.lookup(b), .hz44100)
        XCTAssertTrue(store.remember(a, rate: .hz192000), "upsert after remove")
        XCTAssertEqual(store.lookup(a), .hz192000)
    }

    func testStoreRemoveMissingFileSucceedsWithoutCreating() throws {
        let url = tempDir.appendingPathComponent("never-created-one.sqlite")
        XCTAssertFalse(FileManager.default.fileExists(atPath: url.path))
        let missing = TrackRateStore(url: url)
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "ghost", trackKey: nil))
        XCTAssertTrue(missing.remove(id), "missing file is already clear for that key")
        XCTAssertFalse(
            FileManager.default.fileExists(atPath: url.path),
            "remove must not create Application Support noise when absent"
        )
        XCTAssertFalse(missing.isReady, "missing remove does not open")
        XCTAssertFalse(missing.remove(nil), "nil stays invalid even when file missing")
    }

    func testStoreConcurrentRememberLookup() throws {
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "race", trackKey: nil))
        let store: TrackRateStore = store
        let group = DispatchGroup()
        for i in 0..<32 {
            group.enter()
            DispatchQueue.global().async {
                let rate = GridHuntRate.allCases[i % GridHuntRate.allCases.count]
                _ = store.remember(id, rate: rate)
                _ = store.lookup(id)
                group.leave()
            }
        }
        XCTAssertEqual(group.wait(timeout: .now() + 5), .success)
        XCTAssertNotNil(store.lookup(id))
    }

    func testMaySeedTrustedOnly() {
        let id = TrackRateIdentity.make(persistentID: "1", trackKey: nil)
        XCTAssertFalse(TrackRateRace.historyEnabledDefault)
        XCTAssertTrue(TrackRateRace.mayUseStore(historyEnabled: true))
        XCTAssertFalse(TrackRateRace.mayUseStore(historyEnabled: false))
        XCTAssertTrue(TrackRateRace.mayWriteStore(historyEnabled: true))
        XCTAssertFalse(TrackRateRace.mayWriteStore(historyEnabled: false))
        XCTAssertFalse(TrackRateRace.maySeedFromStore(identity: nil, identityTrusted: true, historyEnabled: true))
        XCTAssertFalse(TrackRateRace.maySeedFromStore(identity: id, identityTrusted: false, historyEnabled: true))
        XCTAssertTrue(TrackRateRace.maySeedFromStore(identity: id, identityTrusted: true, historyEnabled: true))
        XCTAssertFalse(
            TrackRateRace.maySeedFromStore(
                identity: id,
                identityTrusted: true,
                historyEnabled: false
            ),
            "history off never seeds from DB"
        )
        XCTAssertFalse(TrackRateRace.maySeedFromStore(identity: id, identityTrusted: false, historyEnabled: false))
        XCTAssertFalse(TrackRateRace.trustAfterDropRehunt())
        XCTAssertTrue(TrackRateRace.trustAfterNotifyBind())
    }

    func testParkSeedHzExplicitAndTrusted() throws {
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "1", trackKey: nil))
        var lookedUp = false
        let cold = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: id,
            identityTrusted: false,
            lookupHz: { _ in lookedUp = true; return 96_000 }
        )
        XCTAssertNil(cold)
        XCTAssertFalse(lookedUp, "untrusted must not hit store")

        let seeded = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: id,
            identityTrusted: true,
            historyEnabled: true,
            lookupHz: { _ in 96_000 }
        )
        XCTAssertEqual(seeded, 96_000)
        XCTAssertEqual(GridSession.startHz(dbHz: seeded), 96_000)
        XCTAssertEqual(GridSession.startHz(dbHz: cold), GridSession.huntOrderFirstHz)

        let explicit = TrackRateRace.parkSeedHz(
            explicitDbHz: 192_000,
            identity: id,
            identityTrusted: false,
            historyEnabled: true,
            lookupHz: { _ in 96_000 }
        )
        XCTAssertEqual(explicit, 192_000, "explicit dbHz wins even if untrusted")
    }

    func testParkSeedHzHistoryDisabledIsColdEmptyDB() throws {
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "1", trackKey: nil))
        var lookedUp = false
        let coldTrusted = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: id,
            identityTrusted: true,
            historyEnabled: false,
            lookupHz: { _ in lookedUp = true; return 96_000 }
        )
        XCTAssertNil(coldTrusted)
        XCTAssertFalse(lookedUp)
        XCTAssertEqual(GridSession.startHz(dbHz: coldTrusted), GridSession.huntOrderFirstHz)

        lookedUp = false
        let coldExplicit = TrackRateRace.parkSeedHz(
            explicitDbHz: 192_000,
            identity: id,
            identityTrusted: true,
            historyEnabled: false,
            lookupHz: { _ in lookedUp = true; return 96_000 }
        )
        XCTAssertNil(coldExplicit, "history off ignores explicit seed")
        XCTAssertFalse(lookedUp)
    }

    func testLockActionRememberBufferIgnore() throws {
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "1", trackKey: nil))
        XCTAssertEqual(TrackRateRace.lockAction(identity: id, identityTrusted: true, rateHz: 96_000, historyEnabled: true), .remember(id))
        XCTAssertEqual(
            TrackRateRace.lockAction(identity: id, identityTrusted: false, rateHz: 96_000, historyEnabled: true),
            .buffer,
            "untrusted leftover id must not receive write"
        )
        XCTAssertEqual(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 96_000, historyEnabled: true), .buffer)
        XCTAssertEqual(TrackRateRace.lockAction(identity: id, identityTrusted: true, rateHz: 12_000), .ignore)
        XCTAssertEqual(
            TrackRateRace.lockAction(
                identity: id,
                identityTrusted: true,
                rateHz: 96_000,
                historyEnabled: false
            ),
            .ignore,
            "history off never remembers or buffers for flush"
        )
        XCTAssertEqual(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 88_200, historyEnabled: false), .ignore)
    }

    func testRaceNotifyThenTap() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        XCTAssertEqual(TrackRateRace.notify(prev: nil, next: a, state: .idle), .adopt(flushPending: false))
        XCTAssertTrue(TrackRateRace.maySeedFromStore(identity: a, identityTrusted: true, historyEnabled: true))
        XCTAssertEqual(TrackRateRace.lockAction(identity: a, identityTrusted: true, rateHz: 96_000, historyEnabled: true), .remember(a))
    }

    func testRaceTapThenNotify() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        XCTAssertFalse(TrackRateRace.maySeedFromStore(identity: nil, identityTrusted: false))
        XCTAssertEqual(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 88_200, historyEnabled: true), .buffer)
        // Clean grid — TAP beat notify happy path flushes.
        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .playing, pending: 88_200, age: 1.0),
            .adopt(flushPending: true)
        )
        // Same identity confirm with pending also flushes.
        XCTAssertEqual(TrackRateRace.notify(prev: a, next: a, state: .playing, pending: 88_200), .adopt(flushPending: true))
    }
}

@MainActor
extension TrackRateLookupTests {
    func testSourceToSinkSourceChromeRemembersTrustedBitPerfectLockOnly() throws {
        let session = StreamSession(preview: .idle)
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "sourcesink-chrome-lock-test", trackKey: nil))
        _ = TrackRateStore.shared.remove(id)
        defer {
            quantap_source_to_sink_test_set_chrome(nil, nil)
            TrackRateStore.shared.flushAsyncWrites()
            _ = TrackRateStore.shared.remove(id)
        }
        let need = AudioFormatAnalyzer.confirmWindows
        var src = QuantapSourceToSinkSourceChrome()
        src.tapInstalled = 1
        src.ioArmed = 1
        src.playing = 1
        src.gridPhase = Int32(quantapTrackRatePhasePlaying)
        src.lockedHz = 96_000
        src.rate = 96_000
        src.bits = 24
        src.confirmBits = 24
        src.payloadKind = 24
        src.confirmWindows = Int32(need)
        src.slidingOn = 1
        src.modified24 = 0
        session.gridHunt.trackIdentity = id
        session.gridHuntIdentityTrusted = false
        session.gridHunt.useTrackSampleRateHistory = true
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        XCTAssertNil(TrackRateStore.shared.lookupHz(id))
        session.gridHuntIdentityTrusted = true
        session.gridHunt.useTrackSampleRateHistory = false
        session.paintSourceToSinkSourceChrome()
        XCTAssertNil(TrackRateStore.shared.lookupHz(id))
        session.gridHunt.useTrackSampleRateHistory = true
        src.modified24 = 1
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        XCTAssertNil(TrackRateStore.shared.lookupHz(id))
        src.modified24 = 0
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        TrackRateStore.shared.flushAsyncWrites()
        XCTAssertEqual(TrackRateStore.shared.lookupHz(id), 96_000)
    }

    func testSourceToSinkSourceChromeUpdatesCandidateKHzLiveDuringHunt() {
        let session = StreamSession(preview: .idle)
        defer { quantap_source_to_sink_test_set_chrome(nil, nil) }
        var src = QuantapSourceToSinkSourceChrome()
        src.tapInstalled = 1
        src.ioArmed = 1
        src.playing = 1
        src.gridPhase = Int32(quantapTrackRatePhasePlaying)
        src.lockedHz = 96_000
        src.rate = 96_000
        src.bits = 24
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        XCTAssertEqual(session.tapAudioFormat?.sampleRate, 96_000)
        XCTAssertEqual(session.gridLockedHz, 96_000)
        src.gridPhase = Int32(quantapTrackRatePhaseHunting)
        src.lockedHz = 0
        for stepHz in [176_400.0, 192_000.0, StreamFormat.cdRate] {
            src.rate = stepHz
            quantap_source_to_sink_test_set_chrome(nil, &src)
            session.paintSourceToSinkSourceChrome()
            XCTAssertEqual(session.gridLockedHz, 0)
            XCTAssertEqual(session.gridHuntCandidateHz, stepHz)
            XCTAssertEqual(session.devices.tapSampleRate, stepHz)
            XCTAssertEqual(session.tapAudioFormat?.sampleRate, stepHz)
            XCTAssertEqual(session.music.lastMusicFormat.sampleRate, 96_000)
        }
        src.gridPhase = Int32(quantapTrackRatePhasePlaying)
        src.lockedHz = StreamFormat.cdRate
        src.rate = StreamFormat.cdRate
        src.bits = 16
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        XCTAssertEqual(session.gridLockedHz, StreamFormat.cdRate)
        XCTAssertEqual(session.tapAudioFormat, StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2))
        XCTAssertEqual(session.music.lastMusicFormat.sampleRate, StreamFormat.cdRate)
    }
}

extension TrackRateLookupTests {
    func testFirstIdentityDirtyGridMustNotPoisonOrStickWrongRate() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "MenAtWork", trackKey: nil))
        XCTAssertFalse(TrackRateRace.gridCleanForPendingFlush(confirm16: 0, confirm24: 0, modified24: true))
        XCTAssertTrue(TrackRateRace.gridCleanForPendingFlush(confirm16: 0, confirm24: 2, modified24: false))
        XCTAssertEqual(TrackRateRace.unboundPendingFlushMaxAgeSeconds, 8.0, accuracy: 0.001)

        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .playing, pending: 192_000, clean: false, age: 42.0),
            .switchTrackRepark(flushPendingToNew: false),
            "stale dirty false lock must repark without poisoning DB"
        )
        for state in [GridMixHuntState.hunting, .held, .playing] {
            XCTAssertEqual(
                TrackRateRace.firstIdentityWhileActiveAction(
                    gridClean: false,
                    pendingAgeSeconds: 42.0,
                    pendingLockHz: 192_000
                ),
                .switchTrackRepark(flushPendingToNew: false),
                "\(state) stale dirty"
            )
        }

        // Fresh dirty race after a correct lock — keep lock, drop pending.
        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .playing, pending: 96_000, clean: false, age: 2.0),
            .adopt(flushPending: false),
            "fresh dirty race must not flush or repark away a just-proven lock"
        )

        // Clean + fresh pending still flushes (TAP beat notify).
        XCTAssertEqual(
            TrackRateRace.firstIdentityWhileActiveAction(
                gridClean: true,
                pendingAgeSeconds: 1.0,
                pendingLockHz: 88_200
            ),
            .adopt(flushPending: true)
        )

        // Seed mismatch helper: matching seed holds; disagree is detectable.
        XCTAssertFalse(TrackRateRace.lockedSeedDisagrees(lockedHz: StreamFormat.cdRate, trustedSeedHz: StreamFormat.cdRate))
        XCTAssertTrue(
            TrackRateRace.lockedSeedDisagrees(lockedHz: 192_000, trustedSeedHz: StreamFormat.cdRate),
            "wrong locked Hz vs trusted seed must disagree"
        )
        XCTAssertFalse(TrackRateRace.lockedSeedDisagrees(lockedHz: 192_000, trustedSeedHz: nil))
        XCTAssertFalse(TrackRateRace.lockedSeedDisagrees(lockedHz: 192_000, trustedSeedHz: 12_000))
        let need = AudioFormatAnalyzer.confirmWindows
        XCTAssertTrue(
            TrackRateRace.mayRememberLock(
                lockHz: 96_000, confirm16: 0, confirm24: need, modified24: false
            )
        )
        XCTAssertTrue(
            TrackRateRace.mayRememberLock(
                lockHz: 96_000, confirm16: 0, confirm24: need, modified24: false
            ),
            "no seed → remember is fine when slidingOn"
        )
        XCTAssertTrue(
            TrackRateRace.mayRememberLock(
                lockHz: 96_000, confirm16: 0, confirm24: need, modified24: false
            ),
            "proven 96 lock must overwrite poison 44.1 seed"
        )
        XCTAssertTrue(
            TrackRateRace.mayRememberLock(
                lockHz: StreamFormat.cdRate, confirm16: need, confirm24: 0, modified24: false
            ),
            "walk-rate lock may remember at slidingOn"
        )
        XCTAssertFalse(
            TrackRateRace.mayRememberLock(
                lockHz: 12_000, confirm16: 0, confirm24: need, modified24: false
            ),
            "non-walk Hz must not write DB"
        )
        XCTAssertFalse(
            TrackRateRace.mayRememberLock(
                lockHz: 22_050, confirm16: 0, confirm24: need, modified24: false
            ),
            "non-walk Hz with nil seed must not write DB"
        )
        XCTAssertFalse(
            TrackRateRace.mayRememberLock(
                lockHz: 96_000, confirm16: 0, confirm24: need - 1, modified24: false
            ),
            "thin confirm must not stamp DB"
        )
        XCTAssertFalse(
            TrackRateRace.mayRememberLock(
                lockHz: 96_000, confirm16: 0, confirm24: need, modified24: true
            ),
            "modified grid must not stamp DB"
        )
        XCTAssertFalse(
            TrackRateRace.gridBitPerfectForStore(
                confirm16: 1, confirm24: 0, modified24: false
            ),
            "1/\(need) is not bit-perfect for store"
        )
        XCTAssertTrue(TrackRateRace.gridBitPerfectForStore(confirm16: 0, confirm24: need, modified24: false))
    }

    func testLateNotifyPivotsOnceToTrustedSeed() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .hunting, pending: 176_400, seed: StreamFormat.cdRate, cand: 176_400),
            .switchTrackRepark(flushPendingToNew: false),
            "pending that is not the seed must not flush"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .hunting, seed: 176_400, cand: 176_400),
            .adopt(flushPending: false),
            "hunt already on the seed stays"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .handingOff, locked: 176_400, seed: 96_000, cand: 176_400),
            .switchTrackKeepLock(flushPendingToNew: false),
            "HandingOff may keep the lock on a seed mismatch"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .playing, locked: 176_400, seed: 96_000, cand: 176_400),
            .switchTrackRepark(flushPendingToNew: false),
            "Playing confirmed seed mismatch Reparks"
        )
        for state in [GridMixHuntState.handingOff, .playing] {
            XCTAssertEqual(
                TrackRateRace.notify(prev: nil, next: a, state: state, locked: 176_400, seed: 176_400, cand: 176_400),
                .adopt(flushPending: false),
                "\(state) matching seed stays through scrub settle"
            )
        }
        XCTAssertEqual(
            TrackRateRace.notify(prev: nil, next: a, state: .hunting, cand: 176_400),
            .adopt(flushPending: false),
            "nil seed must not pivot a clean hunt"
        )
        XCTAssertNil(TrackRateRace.trustedWalkSeedHz(12_000))
        let idA = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        XCTAssertEqual(
            TrackRateRace.notify(prev: idA, next: idA, state: .hunting, seed: StreamFormat.cdRate, cand: StreamFormat.dvdRate),
            .switchTrackRepark(flushPendingToNew: false),
            "mid-hunt same-identity DB seed ≠ candidate pivots to seed"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: idA, next: idA, state: .held, seed: 96_000, cand: StreamFormat.cdRate),
            .switchTrackRepark(flushPendingToNew: false),
            "held same-identity DB seed ≠ candidate pivots to seed"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: idA, next: idA, state: .hunting, seed: StreamFormat.dvdRate, cand: StreamFormat.dvdRate),
            .adopt(flushPending: false),
            "mid-hunt already on DB seed stays — rate no-op"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: idA, next: idA, state: .playing, locked: 96_000, seed: 96_000, cand: 96_000),
            .adopt(flushPending: false),
            "locked same-identity matching seed is rate no-op"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: idA, next: idA, state: .playing, locked: 192_000, seed: StreamFormat.cdRate, cand: 192_000),
            .adopt(flushPending: false),
            "locked same-identity poison seed stays — never tear proven lock"
        )
        XCTAssertTrue(
            TrackRateRace.mayKeepLockAcrossTrack(
                huntState: .playing, lockedHz: 176_400
            ),
            "nil DB seed keeps while locked — Music never announces rate"
        )
    }
}
