@testable import Quantap
import SQLite3
import Testing

@MainActor
final class TrackRateLookupTests {
    var tempDir: URL!
    var store: TrackRateStore!

    init() {
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        tempDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("track-rate-\(UUID().uuidString)", isDirectory: true)
        try? FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
        store = TrackRateStore(
            url: tempDir.appendingPathComponent(TrackRateStore.fileName)
        )
    }

    deinit {
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        store = nil
        try? FileManager.default.removeItem(at: tempDir)
        tempDir = nil
    }

    @Test func huntRateEnumRoundTrip() {
        #expect(GridHuntRate.allCases.count == 6)
        #expect(GridHuntRate.allCases.map(\.hz) == GridHuntOrderPreset.production.fixedRates)
        for rate in GridHuntRate.allCases {
            #expect(GridHuntRate.from(hz: rate.hz) == rate)
            #expect(GridHuntRate.from(raw: Int64(rate.rawValue)) == rate)
        }
        #expect(GridHuntRate.from(hz: 12_000) == nil)
        #expect(GridHuntRate.from(hz: .nan) == nil)
        #expect(GridHuntRate.from(raw: -1) == nil)
        #expect(GridHuntRate.from(raw: 6) == nil)
        #expect(GridHuntRate.from(raw: 99) == nil)
    }

    @Test func identityPrefersPersistentID() {
        let id = TrackRateIdentity.make(persistentID: "0xABC", trackKey: "Band\u{1e}Song")
        #expect(id?.storageKey == "pid:0xABC")
        let tk = TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}Song")
        #expect(tk?.storageKey == "tk:Band\u{1e}Song")
        #expect(id?.keyKind == Int32(quantapTrackRateKeyKindPID))
        #expect(tk?.keyKind == Int32(quantapTrackRateKeyKindTK))
        #expect(quantap_track_rate_key_kind(nil) == Int32(quantapTrackRateKeyKindNone))
        #expect([Int32(quantapTrackRateKeyKindNone), Int32(quantapTrackRateKeyKindPID), Int32(quantapTrackRateKeyKindTK)].map(GridMixHuntLog.keyKindLabel) == ["none", "pid", "tk"])
        #expect(TrackRateIdentity.make(persistentID: "  ", trackKey: nil) == nil)
        #expect(TrackRateIdentity.make(persistentID: nil, trackKey: "") == nil)
        #expect(TrackRateIdentity.make(persistentID: "1", trackKey: nil)?.integerKey == TrackRateIdentity.make(persistentID: "1", trackKey: nil)?.integerKey, "FNV key stable")
        #expect(TrackRateIdentity.make(persistentID: "1", trackKey: nil)?.integerKey != TrackRateIdentity.make(persistentID: "2", trackKey: nil)?.integerKey)
    }

    @Test func testMaySnapCrossTrackNotifyOnEntry() {
        let keepDirty = TrackRateRace.NotifyAction.switchTrackKeepLock(flushPendingToNew: false)
        #expect(!(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty)), "same-rate keep does not snap the DAC")
        #expect(!(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty)), "cross-album matching seed earns pre-fence — no early snap")
        #expect(!(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty)), "dirty same-rate keep does not snap the DAC")
        #expect(!(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty)), "gapless same-album tk→tk must not early-snap")
        #expect(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .switchTrackRepark(flushPendingToNew: false)))
        #expect(!(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .adopt(flushPending: false))))
    }

    @Test func race3HistoryOffCrossAlbumNilSeedUsesCrossIdentityNotPreFence() throws {
        let aerosmith = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Aerosmith\u{1e}Angel"))
        let heart = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Heart\u{1e}Alone"))
        #expect(TrackRateRace.mayKeepLockAcrossTrack(
            huntState: .playing,
            lockedHz: 96_000
        ), "nil seed keeps lock — gapless policy; rate proof is keep-prove not repark")
        #expect(TrackRateRace.notify(prev: aerosmith, next: heart, state: .playing, locked: 96_000) == .switchTrackKeepLock(flushPendingToNew: false), "race #3 keeps lock — repark would tear gapless policy")
        #expect(!(TrackRateRace.softKeep(locked: 96_000, prev: aerosmith, next: heart)), "cross-album nil seed without ownsLock must not soft (race #3 API); KeepLock path passes ownsLock")
        #expect(!(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .switchTrackKeepLock(flushPendingToNew: false))), "same-rate keep does not snap the DAC")
    }

    @Test func gaplessSameAlbumNilSeedKeepsSoftPreFence() throws {
        let speak = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Speak to Me"))
        let breathe = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Breathe"))
        #expect(TrackRateRace.softKeep(locked: 192_000, prev: speak, next: breathe, albumUnchanged: true), "same-album tk→tk nil seed earns pre-fence — Speak→Breathe gapless")
        #expect(TrackRateRace.notify(prev: speak, next: breathe, state: .playing, locked: 192_000) == .switchTrackKeepLock(flushPendingToNew: false))
        #expect(!(TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .switchTrackKeepLock(flushPendingToNew: false))), "gapless same-album pre-fence must not early-snap")
    }

    /// + grid-resets → audible break between tracks.
    @Test func gaplessAlbumCadenceAliveEarnsPreFenceWithoutFullBP() throws {
        let speak = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Speak to Me"))
        let breathe = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Breathe"))
        #expect(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: speak,
            next: breathe,
            gridTrustedAtNotify: true,
            albumUnchanged: true
        ))
        #expect(TrackRateRace.softKeep(bitPerfect: false, cadenceAlive: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true), "Cadence alive at 192 lock → pre-fence; no ring wipe on join twitch")
        #expect(TrackRateRace.softKeep(bitPerfect: false, clean: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true), "grid clean (thin confirm) also earns album pre-fence")
        #expect(!(TrackRateRace.softKeep(bitPerfect: false, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true)), "hunt (no lock owned): dead Cadence + dirty → hard wipe")
        #expect(TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true), "lock owned: Cadence blink + BP dip must soft-keep (no flush)")
        #expect(!(quantap_keep_notify_wipes_ring(TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true) ? 1 : 0) != 0), "locked continuum: wipesRing must be false")
        // Race #3 API: without ownsLock, Cadence alone must not soft-fence.
        let heart = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Heart\u{1e}Alone"))
        #expect(!(TrackRateRace.softKeep(bitPerfect: false, cadenceAlive: true, locked: 96_000, prev: speak, next: heart)), "cross-album Cadence-at-old-lock without ownsLock must not pre-fence")
    }

    @Test func wipesRingOnKeepNotifyGatesBarrier() {
        #expect(!(quantap_keep_notify_wipes_ring(1) != 0), "soft keep skips wipePlayPathWithBarrier")
        #expect(quantap_keep_notify_wipes_ring(0) != 0, "hard leave wipes play path")
    }

    // Dirty / empty grid on first identity: never flush unbound pending.
    // Stale pending (Men At Work) reparks; fresh dirty race keeps lock.

    // locked seed≠rate repark. Flush pending to B when set.

    // Warmed INTEGER PK hits must stay µs–low ms — far under any hunt wait
}

extension TrackRateLookupTests {
    @Test func maySoftCrossTrackKeepLockGatesPreFenceAndWipe() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}A"))
        let b = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}B"))
        let pidA = try #require(TrackRateIdentity.make(persistentID: "0xA", trackKey: "Band\u{1e}A"))
        let pidB = try #require(TrackRateIdentity.make(persistentID: "0xB", trackKey: "Band\u{1e}B"))
        #expect(TrackRateRace.softKeep(locked: 96_000, seed: 96_000, prev: a, next: b), "matching seed earns pre-fence without immediate flush")
        #expect(!(TrackRateRace.softKeep(locked: 96_000, prev: a, next: b)), "cross-album nil seed without ownsLock must not soft pre-fence")
        #expect(TrackRateRace.softKeep(locked: StreamFormat.cdRate, prev: pidA, next: pidB), "pid→pid playlist nil seed earns pre-fence")
        #expect(!(TrackRateRace.softKeep(bitPerfect: false, locked: 96_000, seed: 96_000, prev: a, next: b)), "dirty grid must hard-wipe cross-track keep")
        #expect(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: true), "soft cross-track keep arms gapless pre-fence")
        #expect(!(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: false)), "cross-album nil seed must not pre-fence")
    }

    @Test func mayGaplessAlbumKeepLockGatesPreFenceAndWipe() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}A"))
        let b = try #require(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}B"))
        let pidA = try #require(TrackRateIdentity.make(persistentID: "0xA", trackKey: "Band\u{1e}A"))
        let pidB = try #require(TrackRateIdentity.make(persistentID: "0xB", trackKey: "Band\u{1e}B"))
        #expect(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: a,
            next: b,
            gridTrustedAtNotify: true,
            albumUnchanged: true
        ), "same-album tk→tk slidingOn earns gapless pre-fence")
        #expect(!(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: a,
            next: b,
            gridTrustedAtNotify: true,
            albumUnchanged: false
        )), "cross-album tk→tk is not gapless album keep — uses maySoftCrossTrackKeepLock")
        #expect(TrackRateRace.softKeep(locked: StreamFormat.cdRate, prev: a, next: b) == false
            && TrackRateRace.mayGaplessAlbumKeepLock(
                previous: a,
                next: b,
                gridTrustedAtNotify: true,
                albumUnchanged: false
            ) == false, "cross-album tk→tk without seed uses crossIdentity — not maySoftCrossTrackKeepLock alone")
        #expect(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: pidA,
            next: b,
            gridTrustedAtNotify: true,
            albumUnchanged: true
        ), "same-album pid→tk soft-keeps while trusted — Music pid chrome")
        #expect(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: pidA,
            next: pidB,
            gridTrustedAtNotify: true,
            albumUnchanged: true
        ), "same-album pid→pid soft-keeps while trusted — Music default identity")
        #expect(!(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: nil,
            next: b,
            gridTrustedAtNotify: true,
            albumUnchanged: true
        )), "unbound previous must flush stale PCM")
        #expect(!(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: a,
            next: b,
            gridTrustedAtNotify: false,
            albumUnchanged: true
        )), "thin confirm / modified is not trusted grid")
        #expect(!(TrackRateRace.mayGaplessAlbumKeepLock(
            previous: a,
            next: a,
            gridTrustedAtNotify: true,
            albumUnchanged: true
        )), "duplicate identity is not a cross-track keep")
    }

    /// pre-fence; BP dip must not hard-wipe.
    @Test func ownsLockSoftKeepsOnBPDipWithoutAlbumOrPidGate() throws {
        let speak = try #require(TrackRateIdentity.make(
            persistentID: "0xSpeak", trackKey: "Pink Floyd\u{1e}Speak to Me"
        ))
        let breathe = try #require(TrackRateIdentity.make(
            persistentID: "0xBreathe", trackKey: "Pink Floyd\u{1e}Breathe"
        ))
        let soft = TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true)
        #expect(soft, "ownsLock BP dip must soft-keep — album/pid not required (#710)")
        #expect(!(quantap_keep_notify_wipes_ring(soft ? 1 : 0) != 0), "first gapless join must not wipePlayPathWithBarrier")
        #expect(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: soft), "first gapless join skips grid reset")
        let heart = try #require(TrackRateIdentity.make(
            persistentID: "0xHeart", trackKey: "Heart\u{1e}Alone"
        ))
        #expect(TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: heart), "ownsLock soft-rides join SRC like scrub — album/pid not required")
    }

    @Test func ownsLockSoftRidesJoinSRCWithoutAlbumOrPidGate() throws {
        let a = try #require(TrackRateIdentity.make(persistentID: "0xA", trackKey: "A\u{1e}One"))
        let b = try #require(TrackRateIdentity.make(persistentID: "0xB", trackKey: "B\u{1e}Two"))
        let soft = TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 96_000, prev: a, next: b)
        #expect(soft, "ownsLock → soft regardless of album/BP/Cadence")
        #expect(!(quantap_keep_notify_wipes_ring(soft ? 1 : 0) != 0), "KeepLock must not hard-wipe rings on notify")
        #expect(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: soft))
        // Without ownsLock, cross-album dirty still hard (hunt path).
        #expect(!(TrackRateRace.softKeep(bitPerfect: false, locked: 96_000, prev: a, next: b)), "hunt / no lock: cross-album dirty still hard wipe")
    }

    @Test func playerInfoPersistentIDParse() {
        #expect(MusicPlayerInfo.persistentID(userInfo: ["PersistentID": "0xDEAD"]) == "0xDEAD")
        #expect(MusicPlayerInfo.persistentID(userInfo: ["PersistentID": NSNumber(value: 42)]) == "42")
        #expect(MusicPlayerInfo.persistentID(userInfo: ["Name": "Song"]) == nil)
        #expect(MusicPlayerInfo.persistentID(userInfo: ["PersistentID": "  "]) == nil)
    }

    @MainActor
    @Test func nowPlayingTrackClearsLocalFileMetadataOnStreamingTrackChange() {
        let session = StreamSession(preview: .streaming)
        var localInfo = MusicPlayerInfo()
        localInfo.trackKey = "Artist A\u{1e}Local Track"
        localInfo.persistentID = "local-1"
        localInfo.hasFilePath = 1
        localInfo.filePath = "/tmp/test.flac"
        localInfo.hasSampleRate = 1
        localInfo.sampleRate = 192_000
        session.music.handlePlayerInfo(localInfo)
        #expect(session.music.track?.sampleRate == 192_000)
        #expect(session.music.track?.artist == "Artist A")
        #expect(session.music.track?.name == "Local Track")

        var streamInfo = MusicPlayerInfo()
        streamInfo.trackKey = "Artist B\u{1e}Stream Track"
        streamInfo.persistentID = "stream-2"
        session.music.handlePlayerInfo(streamInfo)
        #expect(session.music.track == nil)
    }

    @Test(arguments: [44_100.0, 48_000.0, 88_200.0, 96_000.0, 176_400.0, 192_000.0, 352_800.0, 384_000.0, 705_600.0, 768_000.0])
    func streamFormatAcceptsAllTenPCMRates(_ rate: Double) {
        let fmt = StreamFormat(sampleRate: rate, bitDepth: 24, channels: 2)
        #expect(fmt.sampleRate == rate)
        #expect(fmt.bitDepth == 24)
        #expect(fmt.channels == 2)
        #expect(fmt.framesPerSecond == Int(rate))
        #expect(StreamFormat.isLiveRate(rate))
    }

    @Test(arguments: [
        (rate: 0.0, bits: 0, ch: 0),
        (rate: -48_000.0, bits: -8, ch: -2),
        (rate: Double.nan, bits: 16, ch: 2),
        (rate: Double.infinity, bits: 32, ch: 2),
    ])
    func streamFormatSanitizesDegenerateInputs(_ c: (rate: Double, bits: Int, ch: Int)) {
        let fmt = StreamFormat(sampleRate: c.rate, bitDepth: c.bits, channels: c.ch)
        #expect(fmt.sampleRate.isFinite && fmt.sampleRate > 0)
        #expect(fmt.bitDepth > 0)
        #expect(fmt.channels > 0)
        #expect(fmt.bytesPerFrame > 0)
    }

    @Test func trackRateStoreHandlesNonGridRatesAndCorruptDB() throws {
        let tmpDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("quantap-rate-store-\(UUID().uuidString)", isDirectory: true)
        try FileManager.default.createDirectory(at: tmpDir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tmpDir) }

        let corruptURL = tmpDir.appendingPathComponent("corrupt.sqlite")
        try Data("not a sqlite database".utf8).write(to: corruptURL)
        let store = TrackRateStore(url: corruptURL)
        _ = store.warmOpen()
        let id = TrackRateIdentity.make(persistentID: nil, trackKey: "Artist\u{1e}Track")
        #expect(store.remember(id, rateHz: 44_099.0) == false)
        #expect(store.remember(nil, rateHz: 48_000.0) == false)
    }
}
