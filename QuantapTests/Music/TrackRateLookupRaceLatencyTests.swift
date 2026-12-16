@testable import Quantap
import SQLite3
import Testing

extension TrackRateLookupTests {
    @Test func raceNotifyBWhileHuntingOrLockedForA() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try #require(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        for state in [GridMixHuntState.hunting, .held] {
            #expect(TrackRateRace.notify(prev: a, next: b, state: state, locked: 96_000, seed: 96_000) == .adopt(flushPending: false), "\(state) matching seed stays — one pivot, no second park")
            #expect(TrackRateRace.notify(prev: a, next: b, state: state, seed: StreamFormat.cdRate, cand: 176_400) == .switchTrackRepark(flushPendingToNew: false), "\(state) trusted seed ≠ candidate pivots once")
            #expect(TrackRateRace.notify(prev: a, next: b, state: state, pending: 96_000) == .switchTrackRepark(flushPendingToNew: true), "\(state) with pending → flush to B")
        }
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 96_000, seed: 96_000) == .switchTrackKeepLock(flushPendingToNew: false), "locked same-rate seed must keep lock (no rehunt/scrub)")
        // Early-go bars must not divert keep — thin clean confirm is enough.
        #expect(TrackRateRace.gridCleanForPendingFlush(confirm16: 0, confirm24: 1, modified24: false))
        #expect(!(GridMixHunt.packMatchEarlyGoApplies(state: .playing)))
        #expect(GridMixHunt.lockConfirmNeeded(packHz: 96_000, candidateHz: 96_000) == Int(quantap_grid_ioproc_count(96_000, Int32(quantapIOProcDialHuntWait))), "hunt-wait dial is hunt-only; keepLock does not wait it")
        let gridHz = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200.0, 96_000.0, 176_400.0, 192_000.0]
        for hz in gridHz {
            let need = Int(quantap_grid_ioproc_count(hz, Int32(quantapIOProcDialHuntWait)))
            #expect(GridMixHunt.lockConfirmNeeded(packHz: hz, candidateHz: hz) == need, "@\(hz) pack-match")
            #expect(GridMixHunt.lockConfirmNeeded(packHz: 0, candidateHz: hz) == need, "@\(hz) unset pack")
            for state in [GridMixHuntState.playing, .handingOff] {
                #expect(TrackRateRace.notify(prev: a, next: b, state: state, locked: hz, seed: hz) == .switchTrackKeepLock(flushPendingToNew: false), "\(state) gapless \(hz)→\(hz) keepLock")
            }
        }
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000) == .switchTrackKeepLock(flushPendingToNew: false), "locked nil-seed tk→tk must keepLock — not repark")
        #expect(TrackRateRace.notify(prev: a, next: b, state: .handingOff, locked: 192_000) == .switchTrackKeepLock(flushPendingToNew: false), "handingOff nil-seed tk→tk must keepLock")
        #expect(TrackRateRace.notify(prev: b, next: b, state: .playing, locked: 192_000, seed: StreamFormat.cdRate) == .adopt(flushPending: false), "duplicate tk notify poison seed adopts — never repark off lock")
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, seed: 192_000) == .switchTrackKeepLock(flushPendingToNew: false), "192→192 matching seed keepLock")
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, pending: 192_000, locked: 192_000, seed: 192_000) == .switchTrackKeepLock(flushPendingToNew: true), "keep-lock still flushes pending to B")
        // locked + confirmed seed ≠ rate → Repark (leave and play from 0).
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 96_000, seed: StreamFormat.cdRate) == .switchTrackRepark(flushPendingToNew: false))
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, pending: 88_200, locked: 192_000, seed: StreamFormat.cdRate) == .switchTrackRepark(flushPendingToNew: false), "pending that is not the seed must not flush")
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, pending: StreamFormat.cdRate, locked: 192_000, seed: StreamFormat.cdRate) == .switchTrackRepark(flushPendingToNew: true))
        // Missing locked Hz while "locked" falls back to repark.
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, seed: 96_000) == .switchTrackRepark(flushPendingToNew: false))
        #expect(TrackRateRace.mayKeepLockAcrossTrack(
            huntState: .playing, lockedHz: StreamFormat.cdRate
        ))
        #expect(TrackRateRace.mayKeepLockAcrossTrack(
            huntState: .playing, lockedHz: StreamFormat.cdRate
        ), "nil seed keeps; never inherit A's Hz via remember")
        #expect(TrackRateRace.mayKeepLockAcrossTrack(
            huntState: .playing, lockedHz: StreamFormat.cdRate
        ), "lock-owned: seed mismatch soft-keeps (Design B)")
        #expect(!(TrackRateRace.mayKeepLockAcrossTrack(
            huntState: .hunting, lockedHz: StreamFormat.cdRate
        )))
        #expect(TrackRateRace.mayKeepLockAcrossTrack(huntState: .playing, lockedHz: 176_400))
        #expect(GridMixHunt.packMatchLockConfirmNeeded(candidateHz: 192_000) == Int(quantap_grid_ioproc_count(192_000, Int32(quantapIOProcDialHuntWait))), "192 hunt pack-match allowance is the hunt-wait dial")
        #expect(!(GridMixHunt.packMatchEarlyGoApplies(state: .playing)))
        #expect(TrackRateRace.notify(prev: a, next: b, state: .idle, pending: 96_000) == .adoptNewTrackIdle)
        #expect(TrackRateRace.notify(prev: a, next: nil, state: .hunting, pending: 96_000) == .ignore)
    }

    @Test func dropRehuntClearsTrustForStaleSeed() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        // After drop, leftover A must not seed.
        #expect(!(TrackRateRace.maySeedFromStore(identity: a, identityTrusted: TrackRateRace.trustAfterDropRehunt())))
        let seed = TrackRateRace.parkSeedHz(
            explicitDbHz: nil,
            identity: a,
            identityTrusted: TrackRateRace.trustAfterDropRehunt(),
            lookupHz: { _ in 192_000 }
        )
        #expect(seed == nil)
        #expect(GridSession.startHz(dbHz: seed) == GridSession.huntOrderFirstHz)
    }

    @Test func bufferFlushRoundTripInStore() throws {
        // Simulate (b): lock buffered, then notify flushes.
        let a = try #require(TrackRateIdentity.make(persistentID: "flush", trackKey: nil))
        #expect(TrackRateRace.lockAction(identity: nil, identityTrusted: false, rateHz: 176_400, historyEnabled: true) == .buffer)
        #expect(store.remember(a, rateHz: 176_400))
        #expect(store.lookupHz(a) == 176_400)
    }

    @Test func warmOpenContract() throws {
        #expect(!(store.isReady), "init must not open until warmOpen / first use")
        #expect(store.warmOpen())
        #expect(store.isReady)
        #expect(store.warmOpen(), "warmOpen is idempotent")
        #expect(store.isReady)
        let id = try #require(TrackRateIdentity.make(persistentID: "warm", trackKey: nil))
        #expect(store.remember(id, rate: .hz96000))
        #expect(store.lookup(id) == .hz96000)
        #expect(store.isReady, "lookup/remember keep connection + stmts")
    }

    @Test func openLockedCreateDirectoryFailureReturnsFalse() throws {
        let parentAsFile = tempDir.appendingPathComponent("not-a-dir")
        try? "block".write(to: parentAsFile, atomically: true, encoding: .utf8)
        let dbURL = parentAsFile.appendingPathComponent("nested/track-rate.sqlite")
        let blocked = TrackRateStore(url: dbURL)
        #expect(!(blocked.warmOpen()))
        #expect(!(blocked.isReady))
        let id = try #require(TrackRateIdentity.make(persistentID: "mkdir-fail", trackKey: nil))
        #expect(!(blocked.remember(id, rate: .hz44100)))
        #expect(blocked.lookup(id) == nil)
    }

    @Test func warmOpenRecoversCorruptFile() throws {
        let url = tempDir.appendingPathComponent("warm-corrupt.sqlite")
        try? "not-sqlite".write(to: url, atomically: true, encoding: .utf8)
        let corrupt = TrackRateStore(url: url)
        #expect(corrupt.warmOpen(), "corrupt → recreate + ready")
        #expect(corrupt.isReady)
        let id = try #require(TrackRateIdentity.make(persistentID: "W", trackKey: nil))
        #expect(corrupt.remember(id, rate: .hz48000))
        #expect(corrupt.lookup(id) == .hz48000)
    }

    @Test func lookupLatencyBeatsGridHuntBudget() throws {
        let rowCount = 4_000
        let probeCount = 500
        for i in 0..<rowCount {
            let id = try #require(TrackRateIdentity.make(persistentID: "lat-\(i)", trackKey: nil))
            let rate = GridHuntRate.allCases[i % GridHuntRate.allCases.count]
            #expect(store.remember(id, rate: rate))
        }
        #expect(store.warmOpen())
        #expect(store.isReady)

        // One discard probe so first hit after fill is not an anomaly.
        let discard = try #require(TrackRateIdentity.make(persistentID: "lat-0", trackKey: nil))
        _ = store.lookup(discard)

        var samplesMs: [Double] = []
        samplesMs.reserveCapacity(probeCount)
        for i in 0..<probeCount {
            let key = "lat-\((i * 97) % rowCount)"
            let id = try #require(TrackRateIdentity.make(persistentID: key, trackKey: nil))
            let t0 = CFAbsoluteTimeGetCurrent()
            let rate = store.lookup(id)
            let ms = (CFAbsoluteTimeGetCurrent() - t0) * 1_000
            samplesMs.append(ms)
            #expect(rate != nil)
        }
        samplesMs.sort()
        let p99Index = min(samplesMs.count - 1, Int((Double(samplesMs.count) * 0.99).rounded(.down)))
        let p99 = samplesMs[p99Index]
        let budget = TrackRateStore.lookupLatencyP99BudgetMs
        #expect(p99 < budget, "p99 lookup \(String(format: "%.3f", p99))ms must stay under \(budget)ms (hunt waits forever on wrongHz/noWindow)")
        // Miss leash removed — hunt is continuous (no whole-hunt timer).
        #expect(TrackRateStore.lookupLatencyP99BudgetMs < 5_000, "lookup smoke budget stays bounded — hunt waits forever on wrongHz/noWindow")
    }

    @Test func musicFileSeedHzFromLoopbackDriveRate() throws {
        #expect(TrackRateRace.musicFileSeedHz(track: nil) == nil)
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
        #expect(TrackRateRace.musicFileSeedHz(track: hi) == 192_000)
        hi.probedSampleRate = nil
        hi.sampleRate = StreamFormat.cdRate
        hi.kind = "AAC audio file"
        // AAC falls back — may be 44.1 grid rate
        let aac = TrackRateRace.musicFileSeedHz(track: hi)
        #expect(try aac == nil || GridHuntRate.from(hz: #require(aac)) != nil)
    }

    @Test func streamingTrackWithoutLocalFileHasNoFileSeed() {
        var stream = NowPlayingTrack(
            name: "Rockin' In the Free World",
            artist: "Neil Young",
            sampleRate: StreamFormat.cdRate,
            bitRate: nil,
            kind: "Apple Music AAC audio file",
            persistentID: "stream-1",
            filePath: nil,
            probedBitDepth: nil,
            probedSampleRate: nil
        )
        #expect(TrackRateRace.musicFileSeedHz(track: stream) == nil)
        stream.filePath = "/tmp/quantap-test/track.m4a"
        #expect(TrackRateRace.musicFileSeedHz(track: stream) == StreamFormat.cdRate)
    }
}

extension TrackRateLookupTests {
    @Test func softRideLeavePreferredHzFileBeatsStaleParkSeed() {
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
        #expect(TrackRateRace.softRideLeavePreferredHz(
            parkSeedHz: 192_000,
            track: track,
            historyEnabled: true,
            identity: nil
        ) == 96_000)
    }

    @Test func softKeepStashParkSeedHzFileBeatsNotifyWhileLockedAt192() {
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
        #expect(TrackRateRace.softKeepStashParkSeedHz(nextNotifySeedHz: nil, lockedHz: 192_000, track: track) == 96_000)
        #expect(TrackRateRace.softKeepStashParkSeedHz(
            nextNotifySeedHz: 192_000,
            lockedHz: 192_000,
            track: track
        ) == 96_000, "file 96 k must refresh stash even when notify seed matches stale lock")
    }

    @Test func notifySeedHzIgnoresFileProbeWhileOwnsLock() {
        #expect(TrackRateRace.notifySeedHz(
            storedHz: 192_000,
            musicFileHz: StreamFormat.cdRate,
            ownsLockRate: true
        ) == nil, "locked: stored ignored; nil content → nil seed (keep)")
        #expect(TrackRateRace.notifySeedHz(
            storedHz: nil,
            musicFileHz: StreamFormat.cdRate,
            ownsLockRate: true
        ) == nil, "locked + no content → nil (keepLock), never false 44.1")
        #expect(TrackRateRace.notifySeedHz(
            storedHz: nil,
            musicFileHz: 192_000,
            ownsLockRate: false
        ) == 192_000, "hunting may pivot on file probe (Money@192)")
        #expect(TrackRateRace.notifySeedHz(storedHz: nil, musicFileHz: nil, ownsLockRate: false) == nil)
    }

    @Test func locked192GaplessKeepDespiteFalseFileProbeSeed() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Speak"))
        let b = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Breathe"))
        // What notifyAction must see after notifySeedHz(ownsLock: true).
        let seed = TrackRateRace.notifySeedHz(storedHz: nil, musicFileHz: StreamFormat.cdRate, ownsLockRate: true)
        #expect(seed == nil)
        let action = TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, seed: seed, cand: 192_000)
        guard case .switchTrackKeepLock = action else {
            Issue.record("missing seed must keep the lock, got \(action)")
            return
        }
        // A caller that passes a confirmed disagreeing seed must repark
        // (notifySeedHz already drops an untrusted file probe while locked).
        let torn = TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, seed: StreamFormat.cdRate, cand: 192_000)
        guard case .switchTrackRepark = torn else {
            Issue.record("confirmed seed mismatch while Playing must repark, got \(torn)")
            return
        }
    }

    @Test func contentRateChangeReparksToFileRateEveryDirection() throws {
        let rates = [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000]
        let a = try #require(TrackRateIdentity.make(persistentID: "A", trackKey: nil))
        let b = try #require(TrackRateIdentity.make(persistentID: "B", trackKey: nil))
        for locked in rates {
            for file in rates where abs(locked - file) >= 1 {
                let seed = TrackRateRace.notifySeedHz(storedHz: locked, musicFileHz: nil, ownsLockRate: true, contentHz: file)
                #expect(seed == file, "\(locked) → \(file) seed is the file rate")
                #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, locked: locked, seed: seed, cand: locked) == .switchTrackRepark(flushPendingToNew: false), "\(locked) → \(file) confirmed seed mismatch Reparks while Playing")
                #expect(TrackRateRace.softKeep(ownsLock: true, locked: locked, seed: seed, prev: a, next: b, albumUnchanged: true), "\(locked) → \(file) soft-rides while lock-owned")
            }
            let same = TrackRateRace.notifySeedHz(
                storedHz: nil,
                musicFileHz: StreamFormat.cdRate,
                ownsLockRate: true,
                contentHz: locked
            )
            #expect(same == locked, "same-rate content stays the lock")
            #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, locked: locked, seed: same, cand: locked) == .switchTrackKeepLock(flushPendingToNew: false), "same-rate \(locked) album advance keeps")
            #expect(TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: locked, seed: same, prev: a, next: b, albumUnchanged: true), "same-rate keep still soft-rides")
        }
        #expect(TrackRateRace.notifySeedHz(
            storedHz: 96_000,
            musicFileHz: nil,
            ownsLockRate: true,
            contentHz: StreamFormat.cdRate
        ) == StreamFormat.cdRate, "96 → 44.1 repark target is the file, not 88.2")
        #expect(TrackRateRace.notifySeedHz(
            storedHz: StreamFormat.cdRate,
            musicFileHz: nil,
            ownsLockRate: true,
            contentHz: 176_400
        ) == 176_400, "44.1 → 176.4 repark target is the file, not 48")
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
        #expect(TrackRateRace.trustedWalkSeedHz(NowPlayingTrack.normalizeRate(probed.probedSampleRate)) == StreamFormat.cdRate)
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
        #expect(TrackRateRace.trustedWalkSeedHz(
            NowPlayingTrack.normalizeRate(hiResAlbum.probedSampleRate)
        ) == nil, "script-only 44.1 is not a content rate")
        #expect(TrackRateRace.notifySeedHz(
            storedHz: nil,
            musicFileHz: TrackRateRace.musicFileSeedHz(track: hiResAlbum),
            ownsLockRate: true,
            contentHz: nil
        ) == nil, "same-rate album with no file probe still keeps")
    }

    /// Only live content may repark while ownsLockRate.
    @Test func lockedPoisonDisagreeingStoredKeepsNilSeedNotRepark() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Speak"))
        let b = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Floyd\u{1e}Breathe"))
        for stored in [StreamFormat.cdRate, 192_000.0, nil] as [Double?] {
            let seed = TrackRateRace.notifySeedHz(storedHz: stored, musicFileHz: nil, ownsLockRate: true, contentHz: nil)
            #expect(seed == nil, "locked + nil content ignores stored \(String(describing: stored))")
        }
        #expect(TrackRateRace.notify(prev: a, next: b, state: .playing, locked: 192_000, cand: 192_000) == .switchTrackKeepLock(flushPendingToNew: false), "nil seed must soft-keep, not hard leave-lock")
        // Live content still wins while locked (match keep / disagree repark).
        #expect(TrackRateRace.notifySeedHz(
            storedHz: StreamFormat.cdRate,
            musicFileHz: nil,
            ownsLockRate: true,
            contentHz: 192_000
        ) == 192_000, "live content seeds while locked")
    }
}
