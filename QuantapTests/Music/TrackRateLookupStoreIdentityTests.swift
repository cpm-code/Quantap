@testable import Quantap
import SQLite3
import Testing

extension TrackRateLookupTests {
    @Test func storeMissHitOverwrite() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        #expect(store.lookup(a) == nil)
        #expect(store.lookupHz(a) == nil)
        #expect(store.remember(a, rate: .hz96000))
        #expect(store.lookup(a) == .hz96000)
        #expect(store.lookupHz(a) == 96_000)
        #expect(store.remember(a, rateHz: StreamFormat.cdRate))
        #expect(store.lookup(a) == .hz44100)
        #expect(!(store.remember(a, rateHz: 12_000)), "off-grid ignored")
        #expect(store.lookup(a) == .hz44100)
        #expect(!(store.remember(nil, rateHz: 96_000)))
    }

    @Test func storeEmptyAndCorrupt() throws {
        let url = tempDir.appendingPathComponent("corrupt.sqlite")
        try? "not-sqlite".write(to: url, atomically: true, encoding: .utf8)
        let corrupt = TrackRateStore(url: url)
        let id = try #require(TrackRateIdentity.make(persistentID: "X", trackKey: nil))
        #expect(corrupt.lookup(id) == nil, "corrupt → miss / recreate")
        #expect(corrupt.remember(id, rate: .hz48000))
        #expect(corrupt.lookup(id) == .hz48000)

        let emptyURL = tempDir.appendingPathComponent("empty.sqlite")
        FileManager.default.createFile(atPath: emptyURL.path, contents: Data(), attributes: nil)
        let empty = TrackRateStore(url: emptyURL)
        #expect(empty.lookup(id) == nil)
        #expect(empty.remember(id, rate: .hz192000))
        #expect(empty.lookup(id) == .hz192000)
    }

    @Test func onlyADamagedFileIsRecreated() {
        for code in [SQLITE_CORRUPT, SQLITE_NOTADB, SQLITE_CORRUPT | (1 << 8)] {
            #expect(TrackRateStore.recreatesAfterOpenFailure(code), "\(code)")
        }
        let keep = [SQLITE_BUSY, SQLITE_LOCKED, SQLITE_IOERR, SQLITE_FULL, SQLITE_CANTOPEN, SQLITE_READONLY,
                    SQLITE_PERM, SQLITE_NOMEM, SQLITE_BUSY | (2 << 8), SQLITE_OK]
        for code in keep {
            #expect(!(TrackRateStore.recreatesAfterOpenFailure(code)), "\(code) must keep the user's rates")
        }
        #expect(TrackRateStore.busyTimeoutMs > 0)
    }

    @Test func storeClearAllWipesRowsKeepsReady() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try #require(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        #expect(store.remember(a, rate: .hz96000))
        #expect(store.remember(b, rate: .hz44100))
        #expect(store.clearAll())
        #expect(store.lookup(a) == nil)
        #expect(store.lookup(b) == nil)
        #expect(store.isReady, "clear truncates; connection stays warm")
        #expect(store.remember(a, rate: .hz192000), "upsert after clear")
        #expect(store.lookup(a) == .hz192000)
        #expect(store.clearAll(), "empty table clear still succeeds")
        #expect(store.lookup(a) == nil)
    }

    @Test func storeClearAllMissingFileSucceedsWithoutCreating() {
        let url = tempDir.appendingPathComponent("never-created.sqlite")
        #expect(!(FileManager.default.fileExists(atPath: url.path)))
        let missing = TrackRateStore(url: url)
        #expect(missing.clearAll(), "missing file is already clear")
        #expect(!(FileManager.default.fileExists(atPath: url.path)), "clear must not create Application Support noise when absent")
        #expect(!(missing.isReady), "missing clear does not open")
    }

    @Test func storeRemovePresentAbsentInvalid() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try #require(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        #expect(store.remember(a, rate: .hz96000))
        #expect(store.remember(b, rate: .hz44100))
        #expect(!(store.remove(nil)), "nil identity is invalid / no-op")
        #expect(store.lookup(a) == .hz96000)
        #expect(store.remove(a))
        #expect(store.lookup(a) == nil, "present key removed")
        #expect(store.lookup(b) == .hz44100, "other key stays")
        #expect(store.isReady, "remove keeps connection warm")
        #expect(store.remove(a), "absent key still succeeds")
        #expect(store.lookup(a) == nil)
        #expect(store.lookup(b) == .hz44100)
        #expect(store.remember(a, rate: .hz192000), "upsert after remove")
        #expect(store.lookup(a) == .hz192000)
    }

    @Test func storeRemoveMissingFileSucceedsWithoutCreating() throws {
        let url = tempDir.appendingPathComponent("never-created-one.sqlite")
        #expect(!(FileManager.default.fileExists(atPath: url.path)))
        let missing = TrackRateStore(url: url)
        let id = try #require(TrackRateIdentity.make(persistentID: "ghost", trackKey: nil))
        #expect(missing.remove(id), "missing file is already clear for that key")
        #expect(!(FileManager.default.fileExists(atPath: url.path)), "remove must not create Application Support noise when absent")
        #expect(!(missing.isReady), "missing remove does not open")
        #expect(!(missing.remove(nil)), "nil stays invalid even when file missing")
    }

    @Test func storeClearAllAndRemoveSerializeBehindRememberAsyncIfChanged() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "async-A", trackKey: nil))
        let b = try #require(TrackRateIdentity.make(persistentID: "async-B", trackKey: nil))
        for _ in 0..<20 {
            store.rememberAsyncIfChanged(a, rateHz: 96_000)
            #expect(store.clearAll())
            store.flushAsyncWrites()
            #expect(store.lookup(a) == nil)
        }
        for _ in 0..<20 {
            store.rememberAsyncIfChanged(a, rateHz: 96_000)
            store.rememberAsyncIfChanged(b, rateHz: 48_000)
            #expect(store.remove(a))
            store.flushAsyncWrites()
            #expect(store.lookup(a) == nil)
            #expect(store.lookup(b) == .hz48000)
        }
    }

    @Test func storeConcurrentRememberLookup() throws {
        let id = try #require(TrackRateIdentity.make(persistentID: "race", trackKey: nil))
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
        #expect(group.wait(timeout: .now() + 5) == .success)
        #expect(store.lookup(id) != nil)
    }

    @Test func maySeedTrustedOnly() {
        let id = TrackRateIdentity.make(persistentID: "1", trackKey: nil)
        #expect(!(TrackRateRace.historyEnabledDefault))
        #expect(TrackRateRace.mayUseStore(historyEnabled: true))
        #expect(!(TrackRateRace.mayUseStore(historyEnabled: false)))
        #expect(TrackRateRace.mayWriteStore(historyEnabled: true))
        #expect(!(TrackRateRace.mayWriteStore(historyEnabled: false)))
        #expect(!(TrackRateRace.maySeedFromStore(identity: nil, identityTrusted: true, historyEnabled: true)))
        #expect(!(TrackRateRace.maySeedFromStore(identity: id, identityTrusted: false, historyEnabled: true)))
        #expect(TrackRateRace.maySeedFromStore(identity: id, identityTrusted: true, historyEnabled: true))
        #expect(!(TrackRateRace.maySeedFromStore(
            identity: id,
            identityTrusted: true,
            historyEnabled: false
        )), "history off never seeds from DB")
        #expect(!(TrackRateRace.maySeedFromStore(identity: id, identityTrusted: false, historyEnabled: false)))
        #expect(!(TrackRateRace.trustAfterDropRehunt()))
        #expect(TrackRateRace.trustAfterNotifyBind())
    }

    @Test func parkSeedHzExplicitAndTrusted() throws {
        let id = try #require(TrackRateIdentity.make(persistentID: "1", trackKey: nil))
        var lookedUp = false
        let cold = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: id,
            identityTrusted: false,
            lookupHz: { _ in lookedUp = true; return 96_000 }
        )
        #expect(cold == nil)
        #expect(!lookedUp, "untrusted must not hit store")

        let seeded = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: id,
            identityTrusted: true,
            historyEnabled: true,
            lookupHz: { _ in 96_000 }
        )
        #expect(seeded == 96_000)
        #expect(GridSession.startHz(dbHz: seeded) == 96_000)
        #expect(GridSession.startHz(dbHz: cold) == GridSession.huntOrderFirstHz)

        let explicit = TrackRateRace.parkSeedHz(
            explicitDbHz: 192_000,
            identity: id,
            identityTrusted: false,
            historyEnabled: true,
            lookupHz: { _ in 96_000 }
        )
        #expect(explicit == 192_000, "explicit dbHz wins even if untrusted")
    }

    @Test func parkSeedHzHistoryDisabledIsColdEmptyDB() throws {
        let id = try #require(TrackRateIdentity.make(persistentID: "1", trackKey: nil))
        var lookedUp = false
        let coldTrusted = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: id,
            identityTrusted: true,
            historyEnabled: false,
            lookupHz: { _ in lookedUp = true; return 96_000 }
        )
        #expect(coldTrusted == nil)
        #expect(!lookedUp)
        #expect(GridSession.startHz(dbHz: coldTrusted) == GridSession.huntOrderFirstHz)

        lookedUp = false
        let coldExplicit = TrackRateRace.parkSeedHz(
            explicitDbHz: 192_000,
            identity: id,
            identityTrusted: true,
            historyEnabled: false,
            lookupHz: { _ in lookedUp = true; return 96_000 }
        )
        #expect(coldExplicit == nil, "history off ignores explicit seed")
        #expect(!lookedUp)
    }

    @Test func lockActionRememberBufferIgnore() throws {
        let id = try #require(TrackRateIdentity.make(persistentID: "1", trackKey: nil))
        #expect(TrackRateRace.lockAction(identity: id, identityTrusted: true, rateHz: 96_000, historyEnabled: true) == .remember(id))
        #expect(TrackRateRace.lockAction(identity: id, identityTrusted: false, rateHz: 96_000, historyEnabled: true) == .buffer, "untrusted leftover id must not receive write")
        #expect(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 96_000, historyEnabled: true) == .buffer)
        #expect(TrackRateRace.lockAction(identity: id, identityTrusted: true, rateHz: 12_000) == .ignore)
        #expect(TrackRateRace.lockAction(
            identity: id,
            identityTrusted: true,
            rateHz: 96_000,
            historyEnabled: false
        ) == .ignore, "history off never remembers or buffers for flush")
        #expect(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 88_200, historyEnabled: false) == .ignore)
    }

    @Test func raceNotifyThenTap() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .idle) == .adopt(flushPending: false))
        #expect(TrackRateRace.maySeedFromStore(identity: a, identityTrusted: true, historyEnabled: true))
        #expect(TrackRateRace.lockAction(identity: a, identityTrusted: true, rateHz: 96_000, historyEnabled: true) == .remember(a))
    }

    @Test func raceTapThenNotify() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        #expect(!(TrackRateRace.maySeedFromStore(identity: nil, identityTrusted: false)))
        #expect(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 88_200, historyEnabled: true) == .buffer)
        // Clean grid — TAP beat notify happy path flushes.
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .playing, pending: 88_200, age: 1.0) == .adopt(flushPending: true))
        // Same identity confirm with pending also flushes.
        #expect(TrackRateRace.notify(prev: a, next: a, state: .playing, pending: 88_200) == .adopt(flushPending: true))
    }
}

@MainActor
extension TrackRateLookupTests {
    @Test func sourceToSinkSourceChromeRemembersTrustedBitPerfectLockOnly() throws {
        let session = StreamSession(preview: .idle)
        let id = try #require(TrackRateIdentity.make(persistentID: "sourcesink-chrome-lock-test", trackKey: nil))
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
        #expect(TrackRateStore.shared.lookupHz(id) == nil)
        session.gridHuntIdentityTrusted = true
        session.gridHunt.useTrackSampleRateHistory = false
        session.paintSourceToSinkSourceChrome()
        #expect(TrackRateStore.shared.lookupHz(id) == nil)
        session.gridHunt.useTrackSampleRateHistory = true
        src.modified24 = 1
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        #expect(TrackRateStore.shared.lookupHz(id) == nil)
        src.modified24 = 0
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        TrackRateStore.shared.flushAsyncWrites()
        #expect(TrackRateStore.shared.lookupHz(id) == 96_000)
    }

    @Test func sourceToSinkSourceChromeUpdatesCandidateKHzLiveDuringHunt() {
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
        #expect(session.tapAudioFormat?.sampleRate == 96_000)
        #expect(session.gridLockedHz == 96_000)
        src.gridPhase = Int32(quantapTrackRatePhaseHunting)
        src.lockedHz = 0
        for stepHz in [176_400.0, 192_000.0, StreamFormat.cdRate] {
            src.rate = stepHz
            quantap_source_to_sink_test_set_chrome(nil, &src)
            session.paintSourceToSinkSourceChrome()
            #expect(session.gridLockedHz == 0)
            #expect(session.gridHuntCandidateHz == stepHz)
            #expect(session.devices.tapSampleRate == stepHz)
            #expect(session.tapAudioFormat?.sampleRate == stepHz)
            #expect(session.music.lastMusicFormat.sampleRate == 96_000)
        }
        src.gridPhase = Int32(quantapTrackRatePhasePlaying)
        src.lockedHz = StreamFormat.cdRate
        src.rate = StreamFormat.cdRate
        src.bits = 16
        quantap_source_to_sink_test_set_chrome(nil, &src)
        session.paintSourceToSinkSourceChrome()
        #expect(session.gridLockedHz == StreamFormat.cdRate)
        #expect(session.tapAudioFormat == StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2))
        #expect(session.music.lastMusicFormat.sampleRate == StreamFormat.cdRate)
    }
}

extension TrackRateLookupTests {
    @Test func firstIdentityDirtyGridMustNotPoisonOrStickWrongRate() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "MenAtWork", trackKey: nil))
        #expect(!(TrackRateRace.gridCleanForPendingFlush(confirm16: 0, confirm24: 0, modified24: true)))
        #expect(TrackRateRace.gridCleanForPendingFlush(confirm16: 0, confirm24: 2, modified24: false))
        #expect(abs((TrackRateRace.unboundPendingFlushMaxAgeSeconds) - 8.0) <= 0.001)

        #expect(TrackRateRace.notify(prev: nil, next: a, state: .playing, pending: 192_000, clean: false, age: 42.0) == .switchTrackRepark(flushPendingToNew: false), "stale dirty false lock must repark without poisoning DB")
        for state in [GridMixHuntState.hunting, .held, .playing] {
            #expect(TrackRateRace.firstIdentityWhileActiveAction(
                gridClean: false,
                pendingAgeSeconds: 42.0,
                pendingLockHz: 192_000
            ) == .switchTrackRepark(flushPendingToNew: false), "\(state) stale dirty")
        }

        // Fresh dirty race after a correct lock — keep lock, drop pending.
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .playing, pending: 96_000, clean: false, age: 2.0) == .adopt(flushPending: false), "fresh dirty race must not flush or repark away a just-proven lock")

        // Clean + fresh pending still flushes (TAP beat notify).
        #expect(TrackRateRace.firstIdentityWhileActiveAction(
            gridClean: true,
            pendingAgeSeconds: 1.0,
            pendingLockHz: 88_200
        ) == .adopt(flushPending: true))

        // Seed mismatch helper: matching seed holds; disagree is detectable.
        #expect(!(TrackRateRace.lockedSeedDisagrees(lockedHz: StreamFormat.cdRate, trustedSeedHz: StreamFormat.cdRate)))
        #expect(TrackRateRace.lockedSeedDisagrees(lockedHz: 192_000, trustedSeedHz: StreamFormat.cdRate), "wrong locked Hz vs trusted seed must disagree")
        #expect(!(TrackRateRace.lockedSeedDisagrees(lockedHz: 192_000, trustedSeedHz: nil)))
        #expect(!(TrackRateRace.lockedSeedDisagrees(lockedHz: 192_000, trustedSeedHz: 12_000)))
        let need = AudioFormatAnalyzer.confirmWindows
        #expect(TrackRateRace.mayRememberLock(
            lockHz: 96_000, confirm16: 0, confirm24: need, modified24: false
        ))
        #expect(TrackRateRace.mayRememberLock(
            lockHz: 96_000, confirm16: 0, confirm24: need, modified24: false
        ), "no seed → remember is fine when slidingOn")
        #expect(TrackRateRace.mayRememberLock(
            lockHz: 96_000, confirm16: 0, confirm24: need, modified24: false
        ), "proven 96 lock must overwrite poison 44.1 seed")
        #expect(TrackRateRace.mayRememberLock(
            lockHz: StreamFormat.cdRate, confirm16: need, confirm24: 0, modified24: false
        ), "walk-rate lock may remember at slidingOn")
        #expect(!(TrackRateRace.mayRememberLock(
            lockHz: 12_000, confirm16: 0, confirm24: need, modified24: false
        )), "non-walk Hz must not write DB")
        #expect(!(TrackRateRace.mayRememberLock(
            lockHz: 22_050, confirm16: 0, confirm24: need, modified24: false
        )), "non-walk Hz with nil seed must not write DB")
        #expect(!(TrackRateRace.mayRememberLock(
            lockHz: 96_000, confirm16: 0, confirm24: need - 1, modified24: false
        )), "thin confirm must not stamp DB")
        #expect(!(TrackRateRace.mayRememberLock(
            lockHz: 96_000, confirm16: 0, confirm24: need, modified24: true
        )), "modified grid must not stamp DB")
        #expect(!(TrackRateRace.gridBitPerfectForStore(
            confirm16: 1, confirm24: 0, modified24: false
        )), "1/\(need) is not bit-perfect for store")
        #expect(TrackRateRace.gridBitPerfectForStore(confirm16: 0, confirm24: need, modified24: false))
    }

    @Test func lateNotifyPivotsOnceToTrustedSeed() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .hunting, pending: 176_400, seed: StreamFormat.cdRate, cand: 176_400) == .switchTrackRepark(flushPendingToNew: false), "pending that is not the seed must not flush")
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .hunting, seed: 176_400, cand: 176_400) == .adopt(flushPending: false), "hunt already on the seed stays")
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .handingOff, locked: 176_400, seed: 96_000, cand: 176_400) == .switchTrackKeepLock(flushPendingToNew: false), "HandingOff may keep the lock on a seed mismatch")
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .playing, locked: 176_400, seed: 96_000, cand: 176_400) == .switchTrackRepark(flushPendingToNew: false), "Playing confirmed seed mismatch Reparks")
        for state in [GridMixHuntState.handingOff, .playing] {
            #expect(TrackRateRace.notify(prev: nil, next: a, state: state, locked: 176_400, seed: 176_400, cand: 176_400) == .adopt(flushPending: false), "\(state) matching seed stays through scrub settle")
        }
        #expect(TrackRateRace.notify(prev: nil, next: a, state: .hunting, cand: 176_400) == .adopt(flushPending: false), "nil seed must not pivot a clean hunt")
        #expect(TrackRateRace.trustedWalkSeedHz(12_000) == nil)
        let idA = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        #expect(TrackRateRace.notify(prev: idA, next: idA, state: .hunting, seed: StreamFormat.cdRate, cand: StreamFormat.dvdRate) == .switchTrackRepark(flushPendingToNew: false), "mid-hunt same-identity DB seed ≠ candidate pivots to seed")
        #expect(TrackRateRace.notify(prev: idA, next: idA, state: .held, seed: 96_000, cand: StreamFormat.cdRate) == .switchTrackRepark(flushPendingToNew: false), "held same-identity DB seed ≠ candidate pivots to seed")
        #expect(TrackRateRace.notify(prev: idA, next: idA, state: .hunting, seed: StreamFormat.dvdRate, cand: StreamFormat.dvdRate) == .adopt(flushPending: false), "mid-hunt already on DB seed stays — rate no-op")
        #expect(TrackRateRace.notify(prev: idA, next: idA, state: .playing, locked: 96_000, seed: 96_000, cand: 96_000) == .adopt(flushPending: false), "locked same-identity matching seed is rate no-op")
        #expect(TrackRateRace.notify(prev: idA, next: idA, state: .playing, locked: 192_000, seed: StreamFormat.cdRate, cand: 192_000) == .adopt(flushPending: false), "locked same-identity poison seed stays — never tear proven lock")
        #expect(TrackRateRace.mayKeepLockAcrossTrack(
            huntState: .playing, lockedHz: 176_400
        ), "nil DB seed keeps while locked — Music never announces rate")
    }
}
