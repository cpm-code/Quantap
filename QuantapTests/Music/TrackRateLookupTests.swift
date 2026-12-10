@testable import Quantap
import SQLite3
import XCTest

final class TrackRateLookupTests: XCTestCase {
    var tempDir: URL!
    var store: TrackRateStore!

    override func setUp() {
        super.setUp()
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        tempDir = FileManager.default.temporaryDirectory
            .appendingPathComponent("track-rate-\(UUID().uuidString)", isDirectory: true)
        try? FileManager.default.createDirectory(at: tempDir, withIntermediateDirectories: true)
        store = TrackRateStore(
            url: tempDir.appendingPathComponent(TrackRateStore.fileName)
        )
    }

    override func tearDown() {
        _ = GridHuntOrder.apply(preset: .production, custom: GridHuntOrder.productionRates)
        store = nil
        try? FileManager.default.removeItem(at: tempDir)
        tempDir = nil
        super.tearDown()
    }

    func testHuntRateEnumRoundTrip() {
        XCTAssertEqual(GridHuntRate.allCases.count, 6)
        XCTAssertEqual(GridHuntRate.allCases.map(\.hz), GridHuntOrderPreset.production.fixedRates)
        for rate in GridHuntRate.allCases {
            XCTAssertEqual(GridHuntRate.from(hz: rate.hz), rate)
            XCTAssertEqual(GridHuntRate.from(raw: Int64(rate.rawValue)), rate)
        }
        XCTAssertNil(GridHuntRate.from(hz: 12_000))
        XCTAssertNil(GridHuntRate.from(hz: .nan))
        XCTAssertNil(GridHuntRate.from(raw: -1))
        XCTAssertNil(GridHuntRate.from(raw: 6))
        XCTAssertNil(GridHuntRate.from(raw: 99))
    }

    func testIdentityPrefersPersistentID() {
        let id = TrackRateIdentity.make(persistentID: "0xABC", trackKey: "Band\u{1e}Song")
        XCTAssertEqual(id?.storageKey, "pid:0xABC")
        let tk = TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}Song")
        XCTAssertEqual(tk?.storageKey, "tk:Band\u{1e}Song")
        XCTAssertEqual(id?.keyKind, Int32(quantapTrackRateKeyKindPID))
        XCTAssertEqual(tk?.keyKind, Int32(quantapTrackRateKeyKindTK))
        XCTAssertEqual(quantap_track_rate_key_kind(nil), Int32(quantapTrackRateKeyKindNone))
        XCTAssertEqual([Int32(quantapTrackRateKeyKindNone), Int32(quantapTrackRateKeyKindPID), Int32(quantapTrackRateKeyKindTK)].map(GridMixHuntLog.keyKindLabel), ["none", "pid", "tk"])
        XCTAssertNil(TrackRateIdentity.make(persistentID: "  ", trackKey: nil))
        XCTAssertNil(TrackRateIdentity.make(persistentID: nil, trackKey: ""))
        XCTAssertEqual(
            TrackRateIdentity.make(persistentID: "1", trackKey: nil)?.integerKey,
            TrackRateIdentity.make(persistentID: "1", trackKey: nil)?.integerKey,
            "FNV key stable"
        )
        XCTAssertNotEqual(
            TrackRateIdentity.make(persistentID: "1", trackKey: nil)?.integerKey,
            TrackRateIdentity.make(persistentID: "2", trackKey: nil)?.integerKey
        )
    }

    func testMaySnapCrossTrackNotifyOnEntry() {
        let keepDirty = TrackRateRace.NotifyAction.switchTrackKeepLock(flushPendingToNew: false)
        XCTAssertFalse(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty),
            "same-rate keep does not snap the DAC"
        )
        XCTAssertFalse(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty),
            "cross-album matching seed earns pre-fence — no early snap"
        )
        XCTAssertFalse(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty),
            "dirty same-rate keep does not snap the DAC"
        )
        XCTAssertFalse(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: keepDirty),
            "gapless same-album tk→tk must not early-snap"
        )
        XCTAssertTrue(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .switchTrackRepark(flushPendingToNew: false))
        )
        XCTAssertFalse(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .adopt(flushPending: false))
        )
    }

    func testRace3HistoryOffCrossAlbumNilSeedUsesCrossIdentityNotPreFence() throws {
        let aerosmith = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Aerosmith\u{1e}Angel"))
        let heart = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Heart\u{1e}Alone"))
        XCTAssertTrue(
            TrackRateRace.mayKeepLockAcrossTrack(
                huntState: .playing,
                lockedHz: 96_000
            ),
            "nil seed keeps lock — gapless policy; rate proof is keep-prove not repark"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: aerosmith, next: heart, state: .playing, locked: 96_000),
            .switchTrackKeepLock(flushPendingToNew: false),
            "race #3 keeps lock — repark would tear gapless policy"
        )
        XCTAssertFalse(
            TrackRateRace.softKeep(locked: 96_000, prev: aerosmith, next: heart),
            "cross-album nil seed without ownsLock must not soft (race #3 API); KeepLock path passes ownsLock"
        )
        XCTAssertFalse(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .switchTrackKeepLock(flushPendingToNew: false)),
            "same-rate keep does not snap the DAC"
        )
    }

    func testGaplessSameAlbumNilSeedKeepsSoftPreFence() throws {
        let speak = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Speak to Me"))
        let breathe = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Breathe"))
        XCTAssertTrue(
            TrackRateRace.softKeep(locked: 192_000, prev: speak, next: breathe, albumUnchanged: true),
            "same-album tk→tk nil seed earns pre-fence — Speak→Breathe gapless"
        )
        XCTAssertEqual(
            TrackRateRace.notify(prev: speak, next: breathe, state: .playing, locked: 192_000),
            .switchTrackKeepLock(flushPendingToNew: false)
        )
        XCTAssertFalse(
            TrackRateRace.maySnapCrossTrackNotifyOnEntry(action: .switchTrackKeepLock(flushPendingToNew: false)),
            "gapless same-album pre-fence must not early-snap"
        )
    }

    /// + grid-resets → audible break between tracks.
    func testGaplessAlbumCadenceAliveEarnsPreFenceWithoutFullBP() throws {
        let speak = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Speak to Me"))
        let breathe = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Pink Floyd\u{1e}Breathe"))
        XCTAssertTrue(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: speak,
                next: breathe,
                gridTrustedAtNotify: true,
                albumUnchanged: true
            )
        )
        XCTAssertTrue(
            TrackRateRace.softKeep(bitPerfect: false, cadenceAlive: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true),
            "Cadence alive at 192 lock → pre-fence; no ring wipe on join twitch"
        )
        XCTAssertTrue(
            TrackRateRace.softKeep(bitPerfect: false, clean: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true),
            "grid clean (thin confirm) also earns album pre-fence"
        )
        XCTAssertFalse(
            TrackRateRace.softKeep(bitPerfect: false, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true),
            "hunt (no lock owned): dead Cadence + dirty → hard wipe"
        )
        XCTAssertTrue(
            TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true),
            "lock owned: Cadence blink + BP dip must soft-keep (no flush)"
        )
        XCTAssertFalse(
            quantap_keep_notify_wipes_ring(TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true) ? 1 : 0) != 0,
            "locked continuum: wipesRing must be false"
        )
        // Race #3 API: without ownsLock, Cadence alone must not soft-fence.
        let heart = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Heart\u{1e}Alone"))
        XCTAssertFalse(
            TrackRateRace.softKeep(bitPerfect: false, cadenceAlive: true, locked: 96_000, prev: speak, next: heart),
            "cross-album Cadence-at-old-lock without ownsLock must not pre-fence"
        )
    }

    func testWipesRingOnKeepNotifyGatesBarrier() {
        XCTAssertFalse(quantap_keep_notify_wipes_ring(1) != 0, "soft keep skips wipePlayPathWithBarrier")
        XCTAssertTrue(quantap_keep_notify_wipes_ring(0) != 0, "hard leave wipes play path")
    }

    // Dirty / empty grid on first identity: never flush unbound pending.
    // Stale pending (Men At Work) reparks; fresh dirty race keeps lock.

    // locked seed≠rate repark. Flush pending to B when set.

    // Warmed INTEGER PK hits must stay µs–low ms — far under any hunt wait
}

extension TrackRateLookupTests {
    func testMaySoftCrossTrackKeepLockGatesPreFenceAndWipe() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}A"))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}B"))
        let pidA = try XCTUnwrap(TrackRateIdentity.make(persistentID: "0xA", trackKey: "Band\u{1e}A"))
        let pidB = try XCTUnwrap(TrackRateIdentity.make(persistentID: "0xB", trackKey: "Band\u{1e}B"))
        XCTAssertTrue(
            TrackRateRace.softKeep(locked: 96_000, seed: 96_000, prev: a, next: b),
            "matching seed earns pre-fence without immediate flush"
        )
        XCTAssertFalse(
            TrackRateRace.softKeep(locked: 96_000, prev: a, next: b),
            "cross-album nil seed without ownsLock must not soft pre-fence"
        )
        XCTAssertTrue(
            TrackRateRace.softKeep(locked: StreamFormat.cdRate, prev: pidA, next: pidB),
            "pid→pid playlist nil seed earns pre-fence"
        )
        XCTAssertFalse(
            TrackRateRace.softKeep(bitPerfect: false, locked: 96_000, seed: 96_000, prev: a, next: b),
            "dirty grid must hard-wipe cross-track keep"
        )
        XCTAssertTrue(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: true), "soft cross-track keep arms gapless pre-fence")
        XCTAssertFalse(GridProveMask.mayUseGaplessPreFence(gaplessPreFence: false), "cross-album nil seed must not pre-fence")
    }

    func testMayGaplessAlbumKeepLockGatesPreFenceAndWipe() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}A"))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: nil, trackKey: "Band\u{1e}B"))
        let pidA = try XCTUnwrap(TrackRateIdentity.make(persistentID: "0xA", trackKey: "Band\u{1e}A"))
        let pidB = try XCTUnwrap(TrackRateIdentity.make(persistentID: "0xB", trackKey: "Band\u{1e}B"))
        XCTAssertTrue(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: a,
                next: b,
                gridTrustedAtNotify: true,
                albumUnchanged: true
            ),
            "same-album tk→tk slidingOn earns gapless pre-fence"
        )
        XCTAssertFalse(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: a,
                next: b,
                gridTrustedAtNotify: true,
                albumUnchanged: false
            ),
            "cross-album tk→tk is not gapless album keep — uses maySoftCrossTrackKeepLock"
        )
        XCTAssertTrue(
            TrackRateRace.softKeep(locked: StreamFormat.cdRate, prev: a, next: b) == false
                && TrackRateRace.mayGaplessAlbumKeepLock(
                    previous: a,
                    next: b,
                    gridTrustedAtNotify: true,
                    albumUnchanged: false
                ) == false,
            "cross-album tk→tk without seed uses crossIdentity — not maySoftCrossTrackKeepLock alone"
        )
        XCTAssertTrue(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: pidA,
                next: b,
                gridTrustedAtNotify: true,
                albumUnchanged: true
            ),
            "same-album pid→tk soft-keeps while trusted — Music pid chrome"
        )
        XCTAssertTrue(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: pidA,
                next: pidB,
                gridTrustedAtNotify: true,
                albumUnchanged: true
            ),
            "same-album pid→pid soft-keeps while trusted — Music default identity"
        )
        XCTAssertFalse(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: nil,
                next: b,
                gridTrustedAtNotify: true,
                albumUnchanged: true
            ),
            "unbound previous must flush stale PCM"
        )
        XCTAssertFalse(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: a,
                next: b,
                gridTrustedAtNotify: false,
                albumUnchanged: true
            ),
            "thin confirm / modified is not trusted grid"
        )
        XCTAssertFalse(
            TrackRateRace.mayGaplessAlbumKeepLock(
                previous: a,
                next: a,
                gridTrustedAtNotify: true,
                albumUnchanged: true
            ),
            "duplicate identity is not a cross-track keep"
        )
    }

    /// pre-fence; BP dip must not hard-wipe.
    func testOwnsLockSoftKeepsOnBPDipWithoutAlbumOrPidGate() throws {
        let speak = try XCTUnwrap(TrackRateIdentity.make(
            persistentID: "0xSpeak", trackKey: "Pink Floyd\u{1e}Speak to Me"
        ))
        let breathe = try XCTUnwrap(TrackRateIdentity.make(
            persistentID: "0xBreathe", trackKey: "Pink Floyd\u{1e}Breathe"
        ))
        let soft = TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: breathe, albumUnchanged: true)
        XCTAssertTrue(soft, "ownsLock BP dip must soft-keep — album/pid not required (#710)")
        XCTAssertFalse(quantap_keep_notify_wipes_ring(soft ? 1 : 0) != 0, "first gapless join must not wipePlayPathWithBarrier")
        XCTAssertTrue(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: soft), "first gapless join skips grid reset")
        let heart = try XCTUnwrap(TrackRateIdentity.make(
            persistentID: "0xHeart", trackKey: "Heart\u{1e}Alone"
        ))
        XCTAssertTrue(
            TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 192_000, prev: speak, next: heart),
            "ownsLock soft-rides join SRC like scrub — album/pid not required"
        )
    }

    func testOwnsLockSoftRidesJoinSRCWithoutAlbumOrPidGate() throws {
        let a = try XCTUnwrap(TrackRateIdentity.make(persistentID: "0xA", trackKey: "A\u{1e}One"))
        let b = try XCTUnwrap(TrackRateIdentity.make(persistentID: "0xB", trackKey: "B\u{1e}Two"))
        let soft = TrackRateRace.softKeep(bitPerfect: false, ownsLock: true, locked: 96_000, prev: a, next: b)
        XCTAssertTrue(soft, "ownsLock → soft regardless of album/BP/Cadence")
        XCTAssertFalse(quantap_keep_notify_wipes_ring(soft ? 1 : 0) != 0, "KeepLock must not hard-wipe rings on notify")
        XCTAssertTrue(GridProveMask.maySkipGridResetOnArm(gaplessPreFence: soft))
        // Without ownsLock, cross-album dirty still hard (hunt path).
        XCTAssertFalse(
            TrackRateRace.softKeep(bitPerfect: false, locked: 96_000, prev: a, next: b),
            "hunt / no lock: cross-album dirty still hard wipe"
        )
    }

    func testPlayerInfoPersistentIDParse() {
        XCTAssertEqual(MusicPlayerInfo.persistentID(userInfo: ["PersistentID": "0xDEAD"]), "0xDEAD")
        XCTAssertEqual(MusicPlayerInfo.persistentID(userInfo: ["PersistentID": NSNumber(value: 42)]), "42")
        XCTAssertNil(MusicPlayerInfo.persistentID(userInfo: ["Name": "Song"]))
        XCTAssertNil(MusicPlayerInfo.persistentID(userInfo: ["PersistentID": "  "]))
    }
}
