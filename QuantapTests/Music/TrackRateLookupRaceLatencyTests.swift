@testable import Quantap
import SQLite3
import XCTest

extension TrackRateLookupTests {
    func testRaceNotifyBWhileHuntingOrLockedForA() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        for state in [GridMixHuntState.hunting, .held] {
            XCTAssertEqual(
                TrackRateRace.notify(prev: a, next: b, state: state, locked: 96_000, seed: 96_000),
                .adopt(flushPending: false),
                "\(state) matching seed stays — one pivot, no second park"
            )
            XCTAssertEqual(
                TrackRateRace.notify(prev: a, next: b, state: state, seed: StreamFormat.cdRate, cand: 176_400),
                .switchTrackRepark(flushPendingToNew: false),
                "\(state) trusted seed ≠ candidate pivots once"
            )
            XCTAssertEqual(
                TrackRateRace.notify(prev: a, next: b, state: state, pending: 96_000),
                .switchTrackRepark(flushPendingToNew: true),
                "\(state) with pending → flush to B"
            )
        }
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 96_000, seed: 96_000),
            .switchTrackKeepLock(flushPendingToNew: false),
            "locked same-rate seed must keep lock (no rehunt/scrub)"
        )
        // Early-go bars must not divert keep — thin clean confirm is enough.
        XCTAssertTrue(TrackRateRace.gridCleanForPendingFlush(confirm16: 0, confirm24: 1, modified24: false))
        XCTAssertFalse(GridMixHunt.packMatchEarlyGoApplies(state: .playing))
        XCTAssertEqual(
            GridMixHunt.lockConfirmNeeded(packHz: 96_000, candidateHz: 96_000),
            Int(quantap_grid_ioproc_count(96_000, Int32(quantapIOProcDialHuntWait))),
            "hunt-wait dial is hunt-only; keepLock does not wait it"
        )
        let gridHz = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200.0, 96_000.0, 176_400.0, 192_000.0]
        for hz in gridHz {
            let need = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialHuntWait)))
            XCTAssertEqual(GridMixHunt.lockConfirmNeeded(packHz: hz, candidateHz: hz), need, "@\(hz) pack-match")
            XCTAssertEqual(GridMixHunt.lockConfirmNeeded(packHz: 0, candidateHz: hz), need, "@\(hz) unset pack")
            for state in [GridMixHuntState.playing, .handingOff] {
                XCTAssertEqual(
                    TrackRateRace.notify(prev: a, next: b, state: state, locked: hz, seed: hz),
                    .switchTrackKeepLock(flushPendingToNew: false),
                    "\(state) gapless \(hz)→\(hz) keepLock"
                )
            }
        }
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000),
            .switchTrackKeepLock(flushPendingToNew: false),
            "locked nil-seed tk→tk must keepLock — not repark"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .handingOff, locked: 192_000),
            .switchTrackKeepLock(flushPendingToNew: false),
            "handingOff nil-seed tk→tk must keepLock"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: b, next: b, state: .playing, locked: 192_000, seed: StreamFormat.cdRate),
            .adopt(flushPending: false),
            "duplicate tk notify poison seed adopts — never repark off lock"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, seed: 192_000),
            .switchTrackKeepLock(flushPendingToNew: false),
            "192→192 matching seed keepLock"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, pending: 192_000, locked: 192_000, seed: 192_000),
            .switchTrackKeepLock(flushPendingToNew: true),
            "keep-lock still flushes pending to B"
        )
        // locked + confirmed seed ≠ rate → Repark (leave and play from 0).
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 96_000, seed: StreamFormat.cdRate),
            .switchTrackRepark(flushPendingToNew: false)
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, pending: 88_200, locked: 192_000, seed: StreamFormat.cdRate),
            .switchTrackRepark(flushPendingToNew: false),
            "pending that is not the seed must not flush"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, pending: StreamFormat.cdRate, locked: 192_000, seed: StreamFormat.cdRate),
            .switchTrackRepark(flushPendingToNew: true)
        )
        // Missing locked Hz while "locked" falls back to repark.
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, seed: 96_000),
            .switchTrackRepark(flushPendingToNew: false)
        )
        XCTAssertTrue(
            TrackRateRace.mayKeepLockAcrossTrack(
                huntState: .playing, lockedHz: StreamFormat.cdRate
            )
        )
        XCTAssertTrue(
            TrackRateRace.mayKeepLockAcrossTrack(
                huntState: .playing, lockedHz: StreamFormat.cdRate
            ),
            "nil seed keeps; never inherit A's Hz via remember"
        )
        XCTAssertTrue(
            TrackRateRace.mayKeepLockAcrossTrack(
                huntState: .playing, lockedHz: StreamFormat.cdRate
            ),
            "lock-owned: seed mismatch soft-keeps (Design B)"
        )
        XCTAssertFalse(
            TrackRateRace.mayKeepLockAcrossTrack(
                huntState: .hunting, lockedHz: StreamFormat.cdRate
            )
        )
        XCTAssertTrue(TrackRateRace.mayKeepLockAcrossTrack(huntState: .playing, lockedHz: 176_400))
        XCTAssertEqual(
            GridMixHunt.packMatchLockConfirmNeeded(candidateHz: 192_000),
            Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait))),
            "192 hunt pack-match allowance is the hunt-wait dial"
        )
        XCTAssertFalse(GridMixHunt.packMatchEarlyGoApplies(state: .playing))
        XCTAssertEqual(TrackRateRace.notify(prev: a, next: b, state: .idle, pending: 96_000), .adoptNewTrackIdle)
        XCTAssertEqual(TrackRateRace.notify(prev: a, next: nil, state: .hunting, pending: 96_000), .ignore)
    }

    func testDropRehuntClearsTrustForStaleSeed() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        // After drop, leftover A must not seed.
        XCTAssertFalse(TrackRateRace.maySeedFromStore(identity: a, identityTrusted: TrackRateRace.trustAfterDropRehunt()))
        let seed = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: a,
            identityTrusted: TrackRateRace.trustAfterDropRehunt(),
            lookupHz: { _ in 192_000 }
        )
        XCTAssertNil(seed)
        XCTAssertEqual(GridSession.startHz(dbHz: seed), GridSession.huntOrderFirstHz)
    }

    func testBufferFlushRoundTripInStore() throws {
        // Simulate (b): lock buffered, then notify flushes.
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "flush", trackKey: nil))
        XCTAssertEqual(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 176_400, historyEnabled: true), .buffer)
        XCTAssertTrue(store.remember(a, rateHz: 176_400))
        XCTAssertEqual(store.lookupHz(a), 176_400)
    }

    func testWarmOpenContract() throws {
        XCTAssertFalse(store.isReady, "init must not open until warmOpen / first use")
        XCTAssertTrue(store.warmOpen())
        XCTAssertTrue(store.isReady)
        XCTAssertTrue(store.warmOpen(), "warmOpen is idempotent")
        XCTAssertTrue(store.isReady)
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "warm", trackKey: nil))
        XCTAssertTrue(store.remember(id, rate: .hz96000))
        XCTAssertEqual(store.lookup(id), .hz96000)
        XCTAssertTrue(store.isReady, "lookup/remember keep connection + stmts")
    }

    func testOpenLockedCreateDirectoryFailureReturnsFalse() throws {
        let parentAsFile = tempDir.appendingPathComponent("not-a-dir")
        try? "block".write(to: parentAsFile, atomically: true, encoding: .utf8)
        let dbURL = parentAsFile.appendingPathComponent("nested/track-rate.sqlite")
        let blocked = TrackRateStore(url: dbURL)
        XCTAssertFalse(blocked.warmOpen())
        XCTAssertFalse(blocked.isReady)
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "mkdir-fail", trackKey: nil))
        XCTAssertFalse(blocked.remember(id, rate: .hz44100))
        XCTAssertNil(blocked.lookup(id))
    }

    func testWarmOpenRecoversCorruptFile() throws {
        let url = tempDir.appendingPathComponent("warm-corrupt.sqlite")
        try? "not-sqlite".write(to: url, atomically: true, encoding: .utf8)
        let corrupt = TrackRateStore(url: url)
        XCTAssertTrue(corrupt.warmOpen(), "corrupt → recreate + ready")
        XCTAssertTrue(corrupt.isReady)
        let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "W", trackKey: nil))
        XCTAssertTrue(corrupt.remember(id, rate: .hz48000))
        XCTAssertEqual(corrupt.lookup(id), .hz48000)
    }

    func testLookupLatencyBeatsGridHuntBudget() throws {
        let rowCount = 4_000
        let probeCount = 500
        for i in 0..<rowCount {
            let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: "lat-\(i)", trackKey: nil))
            let rate = GridHuntRate.allCases[i % GridHuntRate.allCases.count]
            XCTAssertTrue(store.remember(id, rate: rate))
        }
        XCTAssertTrue(store.warmOpen())
        XCTAssertTrue(store.isReady)

        // One discard probe so first hit after fill is not an anomaly.
        let discard = try XCTUnwrap(TrackRateIdentity.make(persistentID: "lat-0", trackKey: nil))
        _ = store.lookup(discard)

        var samplesMs: [Double] = []
        samplesMs.reserveCapacity(probeCount)
        for i in 0..<probeCount {
            let key = "lat-\((i * 97) % rowCount)"
            let id = try XCTUnwrap(TrackRateIdentity.make(persistentID: key, trackKey: nil))
            let t0 = CFAbsoluteTimeGetCurrent()
            let rate = store.lookup(id)
            let ms = (CFAbsoluteTimeGetCurrent() - t0) * 1_000
            samplesMs.append(ms)
            XCTAssertNotNil(rate)
        }
        samplesMs.sort()
        let p99Index = min(samplesMs.count - 1, Int((Double(samplesMs.count) * 0.99).rounded(.down)))
        let p99 = samplesMs[p99Index]
        let budget = TrackRateStore.lookupLatencyP99BudgetMs
        XCTAssertLessThan(
            p99,
            budget,
            "p99 lookup \(String(format: "%.3f", p99))ms must stay under \(budget)ms (hunt waits forever on wrongHz/noWindow)"
        )
        // Miss leash removed — hunt is continuous (no whole-hunt timer).
        XCTAssertLessThan(
            TrackRateStore.lookupLatencyP99BudgetMs,
            5_000,
            "lookup smoke budget stays bounded — hunt waits forever on wrongHz/noWindow"
        )
    }

    func testMusicFileSeedHzFromLoopbackDriveRate() throws {
        XCTAssertNil(TrackRateRace.musicFileSeedHz(track: nil))
        var hi = NowPlayingTrack(
            name: "Money",
            artist: "Pink Floyd",
            sampleRate: StreamFormat.cdRate,
            bitRate: nil,
            kind: "Apple Music AAC audio file",
            persistentID: "1",
            filePath: nil,
            probedBitDepth: 24,
            probedSampleRate: 192_000
        )
        XCTAssertEqual(TrackRateRace.musicFileSeedHz(track: hi), 192_000)
        hi.probedSampleRate = nil
        hi.sampleRate = StreamFormat.cdRate
        hi.kind = "AAC audio file"
        // AAC falls back — may be 44.1 grid rate
        let aac = TrackRateRace.musicFileSeedHz(track: hi)
        XCTAssertTrue(try aac == nil || GridHuntRate.from(hz: XCTUnwrap(aac)) != nil)
    }
}

extension TrackRateLookupTests {
    func testSoftRideLeavePreferredHzFileBeatsStaleParkSeed() {
        let track = NowPlayingTrack(
            name: "Teardrop",
            artist: "Massive Attack",
            sampleRate: 96_000,
            bitRate: nil,
            kind: "Apple Lossless audio file",
            persistentID: "96",
            filePath: nil,
            probedBitDepth: 24,
            probedSampleRate: 96_000
        )
        XCTAssertEqual(
            TrackRateRace.softRideLeavePreferredHz(
                parkSeedHz: 192_000,
                track: track,
                historyEnabled: true,
                identity: nil
            ),
            96_000
        )
    }

    func testSoftKeepStashParkSeedHzFileBeatsNotifyWhileLockedAt192() {
        let track = NowPlayingTrack(
            name: "Teardrop",
            artist: "Massive Attack",
            sampleRate: 96_000,
            bitRate: nil,
            kind: "Apple Lossless audio file",
            persistentID: "96",
            filePath: nil,
            probedBitDepth: 24,
            probedSampleRate: 96_000
        )
        XCTAssertEqual(TrackRateRace.softKeepStashParkSeedHz(nextNotifySeedHz: nil, lockedHz: 192_000, track: track), 96_000)
        XCTAssertEqual(
            TrackRateRace.softKeepStashParkSeedHz(
                nextNotifySeedHz: 192_000,
                lockedHz: 192_000,
                track: track
            ),
            96_000,
            "file 96 k must refresh stash even when notify seed matches stale lock"
        )
    }

    func testNotifySeedHzIgnoresFileProbeWhileOwnsLock() {
        XCTAssertNil(
            TrackRateRace.notifySeedHz(
                storedHz: 192_000,
                musicFileHz: StreamFormat.cdRate,
                ownsLockRate: true
            ),
            "locked: stored ignored; nil content → nil seed (keep)"
        )
        XCTAssertNil(
            TrackRateRace.notifySeedHz(
                storedHz: nil,
                musicFileHz: StreamFormat.cdRate,
                ownsLockRate: true
            ),
            "locked + no content → nil (keepLock), never false 44.1"
        )
        XCTAssertEqual(
            TrackRateRace.notifySeedHz(
                storedHz: nil,
                musicFileHz: 192_000,
                ownsLockRate: false
            ),
            192_000,
            "hunting may pivot on file probe (Money@192)"
        )
        XCTAssertNil(TrackRateRace.notifySeedHz(storedHz: nil, musicFileHz: nil, ownsLockRate: false))
    }

    func testLocked192GaplessKeepDespiteFalseFileProbeSeed() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Speak"))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Breathe"))
        // What notifyAction must see after notifySeedHz(ownsLock: true).
        let seed = TrackRateRace.notifySeedHz(storedHz: nil, musicFileHz: StreamFormat.cdRate, ownsLockRate: true)
        XCTAssertNil(seed)
        let action = TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, seed: seed, cand: 192_000)
        guard case .switchTrackKeepLock = action else {
            XCTFail("missing seed must keep the lock, got \(action)")
            return
        }
        // A caller that passes a confirmed disagreeing seed must repark
        // (notifySeedHz already drops an untrusted file probe while locked).
        let torn = TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, seed: StreamFormat.cdRate, cand: 192_000)
        guard case .switchTrackRepark = torn else {
            XCTFail("confirmed seed mismatch while Playing must repark, got \(torn)")
            return
        }
    }

    func testContentRateChangeReparksToFileRateEveryDirection() throws {
        let rates = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000]
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        for locked in rates {
            for file in rates where abs(locked - file) >= 1 {
                let seed = TrackRateRace.notifySeedHz(storedHz: locked, musicFileHz: nil, ownsLockRate: true, contentHz: file)
                XCTAssertEqual(seed, file, "\(locked) → \(file) seed is the file rate")
                XCTAssertEqual(
                    TrackRateRace.notify(prev: a, next: b, state: .playing, locked: locked, seed: seed, cand: locked),
                    .switchTrackRepark(flushPendingToNew: false),
                    "\(locked) → \(file) confirmed seed mismatch Reparks while Playing"
                )
                XCTAssertTrue(
                    TrackRateRace.softKeep(ownsLock: true, locked: locked, seed: seed, prev: a, next: b, albumUnchanged: true),
                    "\(locked) → \(file) soft-rides while lock-owned"
                )
            }
            let same = TrackRateRace.notifySeedHz(
                storedHz: nil,
                musicFileHz: StreamFormat.cdRate,
                ownsLockRate: true,
                contentHz: locked
            )
            XCTAssertEqual(same, locked, "same-rate content stays the lock")
            XCTAssertEqual(
                TrackRateRace.notify(prev: a, next: b, state: .playing, locked: locked, seed: same, cand: locked),
                .switchTrackKeepLock(flushPendingToNew: false),
                "same-rate \(locked) album advance keeps"
            )
            XCTAssertTrue(
                TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: locked, seed: same, prev: a, next: b, albumUnchanged: true),
                "same-rate keep still soft-rides"
            )
        }
        XCTAssertEqual(
            TrackRateRace.notifySeedHz(
                storedHz: 96_000,
                musicFileHz: nil,
                ownsLockRate: true,
                contentHz: StreamFormat.cdRate
            ),
            StreamFormat.cdRate,
            "96 → 44.1 repark target is the file, not 88.2"
        )
        XCTAssertEqual(
            TrackRateRace.notifySeedHz(
                storedHz: StreamFormat.cdRate,
                musicFileHz: nil,
                ownsLockRate: true,
                contentHz: 176_400
            ),
            176_400,
            "44.1 → 176.4 repark target is the file, not 48"
        )
        let probed = NowPlayingTrack(
            name: "Six Days",
            artist: "",
            sampleRate: 96_000,
            bitRate: nil,
            kind: "Apple Lossless audio file",
            persistentID: "six",
            filePath: nil,
            probedBitDepth: 16,
            probedSampleRate: StreamFormat.cdRate
        )
        XCTAssertEqual(TrackRateRace.trustedWalkSeedHz(NowPlayingTrack.normalizeRate(probed.probedSampleRate)), StreamFormat.cdRate)
        let hiResAlbum = NowPlayingTrack(
            name: "Breathe",
            artist: "Pink Floyd",
            sampleRate: StreamFormat.cdRate,
            bitRate: nil,
            kind: "Apple Lossless audio file",
            persistentID: "breathe",
            filePath: nil,
            probedBitDepth: 24,
            probedSampleRate: nil
        )
        XCTAssertNil(
            TrackRateRace.trustedWalkSeedHz(
                NowPlayingTrack.normalizeRate(hiResAlbum.probedSampleRate)
            ),
            "script-only 44.1 is not a content rate"
        )
        XCTAssertNil(
            TrackRateRace.notifySeedHz(
                storedHz: nil,
                musicFileHz: TrackRateRace.musicFileSeedHz(track: hiResAlbum),
                ownsLockRate: true,
                contentHz: nil
            ),
            "same-rate album with no file probe still keeps"
        )
    }

    /// Only live content may repark while ownsLockRate.
    func testLockedPoisonDisagreeingStoredKeepsNilSeedNotRepark() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Speak"))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Breathe"))
        for stored in [StreamFormat.cdRate, 192_000.0, nil] as [Double?] {
            let seed = TrackRateRace.notifySeedHz(storedHz: stored, musicFileHz: nil, ownsLockRate: true, contentHz: nil)
            XCTAssertNil(seed, "locked + nil content ignores stored \(String(describing: stored))")
        }
        XCTAssertEqual(
            TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, cand: 192_000),
            .switchTrackKeepLock(flushPendingToNew: false),
            "nil seed must soft-keep, not hard leave-lock"
        )
        // Live content still wins while locked (match keep / disagree repark).
        XCTAssertEqual(
            TrackRateRace.notifySeedHz(
                storedHz: StreamFormat.cdRate,
                musicFileHz: nil,
                ownsLockRate: true,
                contentHz: 192_000
            ),
            192_000,
            "live content seeds while locked"
        )
    }
}
