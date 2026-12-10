@testable import Quantap
import XCTest

final class MusicPlaybackSettingsTests: XCTestCase {
    func testHiResOffAtmosSoundCheckClear() {
        let snap = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .hiResLossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        )
        XCTAssertTrue(snap.conflicts.isEmpty)
        XCTAssertTrue(snap.looksConfirmedHiRes)
    }

    func testThisMacStyleLosslessStreamingIsOK() {
        let snap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 20,
            "preferredDownloadAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 100, eqEnabled: false)
        XCTAssertTrue(snap.conflicts.isEmpty)
        XCTAssertEqual(snap.streamQuality, .lossless)
        XCTAssertTrue(snap.looksConfirmedLossless)
        XCTAssertFalse(snap.looksConfirmedHiRes)
        XCTAssertEqual(snap.atmos, .off)
    }

    func testHighQualityAACIsAStreamConflict() {
        let snap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 10,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 100, eqEnabled: false)
        XCTAssertEqual(snap.conflicts.map(\.key), ["stream"])
        XCTAssertEqual(snap.conflicts.first?.found, "High Quality")
    }

    func testLosslessOffAndLowVolume() {
        let snap = MusicPlaybackSnapshot(
            losslessEnabled: false,
            streamQuality: .highQuality,
            downloadQuality: nil,
            atmos: .automatic,
            soundCheck: true,
            eqEnabled: true,
            soundVolume: 80
        )
        let keys = snap.conflicts.map(\.key)
        XCTAssertEqual(keys, ["lossless", "stream", "atmos", "soundCheck", "eq", "volume"])
    }

    func testMissingKeysAreNotConflicts() {
        let snap = MusicPlaybackSnapshot.fromPlist([:])
        XCTAssertTrue(snap.conflicts.isEmpty)
    }

    func testQualityAndAtmosLabels() {
        for (raw, label) in [(20, "Lossless"), (30, "Hi-Res Lossless")] as [(Int32, String)] {
            XCTAssertEqual(MusicAudioQuality(rawValue: raw)?.label, label)
        }
        for (raw, label) in [(10, "Automatic"), (20, "Always On"), (30, "Off")] as [(Int32, String)] {
            XCTAssertEqual(MusicAtmosMode(rawValue: raw)?.label, label)
        }
    }

    func testAtmosAlwaysOnStillConflicts() {
        let snap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 30,
            "preferredDolbyAtmosPlaySetting": 20,
        ])
        XCTAssertEqual(snap.atmos, .alwaysOn)
        XCTAssertEqual(snap.conflicts.map(\.key), ["atmos"])
    }

    func testDownloadQualityIsNotAConflict() {
        let snap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 30,
            "preferredDownloadAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ])
        XCTAssertTrue(snap.conflicts.isEmpty)
        XCTAssertTrue(snap.looksConfirmedHiRes)
    }

    func testPlistRereadKeepsLaunchVolumeAndEQ() {
        let prior = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 30,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 80, eqEnabled: true)
        let next = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 30,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).preservingControls(from: prior).merging(volume: nil, eqEnabled: nil)
        XCTAssertEqual(next.soundVolume, 80)
        XCTAssertEqual(next.eqEnabled, true)
        XCTAssertEqual(Set(next.conflicts.map(\.key)), ["volume", "eq"])
    }

    func testConflictChromeIsTheTypedKind() {
        XCTAssertEqual(
            (0...5).compactMap { MusicPlaybackConflictKind(rawValue: $0) }.map { $0.chrome(found: "x") },
            [
                "Lossless off",
                "Streaming x",
                "Atmos x",
                "Sound Check on",
                "EQ on",
                "Volume x",
            ]
        )
        XCTAssertEqual(
            MusicPlaybackSnapshot(
                losslessEnabled: false,
                streamQuality: nil,
                downloadQuality: nil,
                atmos: nil,
                soundCheck: nil,
                eqEnabled: nil,
                soundVolume: nil
            ).conflicts.map(\.kind),
            [.lossless]
        )
        XCTAssertEqual(
            MusicPlaybackSnapshot(
                losslessEnabled: true,
                streamQuality: .lossless,
                downloadQuality: nil,
                atmos: .off,
                soundCheck: false,
                eqEnabled: false,
                soundVolume: 100
            ).conflicts.map(\.kind),
            []
        )
    }

    func testNilMergeDoesNotClearVolume() {
        let snap = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .hiResLossless,
            downloadQuality: nil,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        ).merging(volume: nil, eqEnabled: nil)
        XCTAssertEqual(snap.soundVolume, 100)
        XCTAssertEqual(snap.eqEnabled, false)
        XCTAssertTrue(snap.conflicts.isEmpty)
    }

    func testQualityAndAtmosLabelsAndPlistBoolNSNumber() {
        XCTAssertEqual(
            [10, 20, 30].compactMap { MusicAudioQuality(rawValue: $0) },
            [.highQuality, .lossless, .hiResLossless]
        )
        XCTAssertEqual(MusicAudioQuality.highQuality.label, "High Quality")
        XCTAssertEqual(MusicAudioQuality.lossless.label, "Lossless")
        XCTAssertEqual(MusicAudioQuality.hiResLossless.label, "Hi-Res Lossless")
        XCTAssertEqual(
            [10, 20, 30].compactMap { MusicAtmosMode(rawValue: $0) },
            [.automatic, .alwaysOn, .off]
        )
        XCTAssertEqual(MusicAtmosMode.automatic.label, "Automatic")
        XCTAssertEqual(MusicAtmosMode.alwaysOn.label, "Always On")
        XCTAssertEqual(MusicAtmosMode.off.label, "Off")

        let numbered = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": NSNumber(value: true),
            "preferredStreamPlaybackAudioQuality": NSNumber(value: 20),
            "preferredDownloadAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": NSNumber(value: 30),
            "optimizeSongVolume": NSNumber(value: false),
        ]).merging(volume: 100, eqEnabled: false)
        XCTAssertTrue(numbered.conflicts.isEmpty)
        XCTAssertEqual(numbered.streamQuality, .lossless)
        XCTAssertEqual(numbered.soundCheck, false)

        let flagged = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": true,
        ]).merging(volume: 100, eqEnabled: false)
        XCTAssertEqual(flagged.conflicts.map(\.kind), [.soundCheck])
    }

    private func track(
        kind: String,
        sampleRate: Double? = nil,
        bitRate: Int? = nil,
        probedBitDepth: Int? = nil,
        probedSampleRate: Double? = nil
    ) -> NowPlayingTrack {
        NowPlayingTrack(
            name: "Track",
            artist: "Artist",
            sampleRate: sampleRate,
            bitRate: bitRate,
            kind: kind,
            persistentID: "1",
            filePath: nil,
            probedBitDepth: probedBitDepth,
            probedSampleRate: probedSampleRate
        )
    }

    func testAACIsSixteenAtFileRate() {
        let t = track(kind: "AAC audio file", sampleRate: StreamFormat.cdRate, probedSampleRate: StreamFormat.cdRate)
        let format = t.inferredFormat()
        XCTAssertEqual(format.bitDepth, 16)
        XCTAssertTrue(format.matchesRate(StreamFormat.cdRate))
        XCTAssertEqual(t.loopbackDriveRate(), StreamFormat.cdRate)
    }

    func testALACTwentyFourNinetySixUsesFileProbe() {
        let t = track(kind: "Apple Lossless audio file", sampleRate: StreamFormat.cdRate, probedBitDepth: 24, probedSampleRate: 96_000)
        let format = t.inferredFormat()
        XCTAssertEqual(format.bitDepth, 24)
        XCTAssertTrue(format.matchesRate(96_000))
        XCTAssertEqual(t.loopbackDriveRate(), 96_000)
    }

    func testSixteenBitCDDrivesLoopbackAt441() {
        let t = track(
            kind: "Apple Lossless audio file",
            sampleRate: StreamFormat.cdRate,
            bitRate: 1_411,
            probedBitDepth: 16,
            probedSampleRate: StreamFormat.cdRate
        )
        XCTAssertEqual(t.inferredFormat().bitDepth, 16)
        XCTAssertEqual(t.loopbackDriveRate(), StreamFormat.cdRate)
    }

    func testInferredFormatKindStringsAndUncompressedKbps() {
        struct Row {
            let kind: String
            let rate: Double?
            let bitRate: Int?
            let probed: Double?
            let depth: Int
            let drive: Double?
        }
        for row in [
            Row(kind: "MPEG audio file", rate: StreamFormat.cdRate, bitRate: nil, probed: nil, depth: 16, drive: StreamFormat.cdRate),
            Row(kind: "mpeg-4 audio", rate: StreamFormat.dvdRate, bitRate: nil, probed: StreamFormat.dvdRate, depth: 16, drive: StreamFormat.dvdRate),
            Row(kind: "24-bit AIFF audio file", rate: 96_000, bitRate: nil, probed: 96_000, depth: 24, drive: 96_000),
            Row(kind: "32-bit float WAV", rate: StreamFormat.dvdRate, bitRate: nil, probed: StreamFormat.dvdRate, depth: 24, drive: nil),
            Row(kind: "Hi-Res Lossless", rate: StreamFormat.cdRate, bitRate: nil, probed: nil, depth: 24, drive: StreamFormat.dvdRate),
            Row(kind: "16-bit Apple Lossless audio file", rate: StreamFormat.cdRate, bitRate: nil, probed: StreamFormat.cdRate, depth: 16, drive: StreamFormat.cdRate),
            Row(kind: "WAV audio file", rate: StreamFormat.cdRate, bitRate: 2_116, probed: StreamFormat.cdRate, depth: 24, drive: nil),
            Row(kind: "WAV audio file", rate: StreamFormat.cdRate, bitRate: 1_411, probed: StreamFormat.cdRate, depth: 16, drive: nil),
            Row(kind: "AIFF audio file", rate: StreamFormat.dvdRate, bitRate: 2_304, probed: StreamFormat.dvdRate, depth: 24, drive: nil),
            Row(kind: "FLAC audio file", rate: StreamFormat.cdRate, bitRate: 1_411, probed: StreamFormat.cdRate, depth: 16, drive: nil),
        ] {
            let t = track(kind: row.kind, sampleRate: row.rate, bitRate: row.bitRate, probedSampleRate: row.probed)
            XCTAssertEqual(t.inferredFormat().bitDepth, row.depth, row.kind)
            if let drive = row.drive { XCTAssertEqual(t.loopbackDriveRate(), drive, row.kind) }
        }
        let leftover = track(kind: "16-bit Apple Lossless audio file", sampleRate: StreamFormat.dvdRate)
        XCTAssertEqual(leftover.inferredFormat().bitDepth, 16)
        XCTAssertTrue(leftover.inferredFormat().matchesRate(StreamFormat.dvdRate))
        XCTAssertNil(leftover.loopbackDriveRate())
    }

    func testNormalizeKilohertzScriptRate() {
        XCTAssertEqual(NowPlayingTrack.normalizeRate(44.1), StreamFormat.cdRate)
        XCTAssertEqual(NowPlayingTrack.normalizeRate(96_000), 96_000)
        XCTAssertNil(NowPlayingTrack.normalizeRate(0))
        XCTAssertNil(NowPlayingTrack.normalizeRate(-1))
    }
}

extension MusicPlaybackSettingsTests {
    func testResolvedSampleRateFileWins() {
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: 88_200,
                appleScript: StreamFormat.cdRate,
                decoder: StreamFormat.dvdRate,
                bitDepth: 24,
                kind: "Apple Lossless audio file"
            ),
            88_200
        )
    }

    func testNormalizeRateKilohertzBandAndFloor() {
        let hit: [(Double?, Double?)] = [(44.1, StreamFormat.cdRate), (48, StreamFormat.dvdRate), (400, 400_000), (96_000, 96_000)]
        let miss: [Double?] = [8, 22.05, 32, 7, 401, 7_999, 8_000, 32_000, 44_099, .nan, .infinity, -.infinity, nil]
        for (hz, want) in hit {
            XCTAssertEqual(NowPlayingTrack.normalizeRate(hz), want, "\(String(describing: hz))")
        }
        for hz in miss {
            XCTAssertNil(NowPlayingTrack.normalizeRate(hz), "\(String(describing: hz))")
        }
    }

    func testResolvedSampleRateDecoderWinsOnMislabelledCD() {
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: StreamFormat.cdRate,
                appleScript: StreamFormat.cdRate,
                decoder: StreamFormat.dvdRate,
                bitDepth: 24,
                kind: "Apple Lossless audio file"
            ),
            StreamFormat.dvdRate,
            "24-bit file at 44.1 with decoder ≥ 47.9 is Hi-Res"
        )
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: nil,
                appleScript: StreamFormat.cdRate,
                decoder: 96_000,
                bitDepth: 24,
                kind: "Apple Lossless audio file"
            ),
            96_000
        )
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: nil,
                appleScript: 96_000,
                decoder: nil,
                bitDepth: 24,
                kind: "Apple Lossless audio file"
            ),
            96_000
        )
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: nil,
                appleScript: StreamFormat.cdRate,
                decoder: nil,
                bitDepth: 24,
                kind: "Apple Lossless audio file"
            ),
            StreamFormat.dvdRate,
            "Hi-Res 24 without a 44.1 file confirmation is 48 kHz"
        )
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: nil,
                appleScript: StreamFormat.cdRate,
                decoder: nil,
                bitDepth: 16,
                kind: "hi-res lossless"
            ),
            StreamFormat.dvdRate
        )
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: nil,
                appleScript: StreamFormat.cdRate,
                decoder: nil,
                bitDepth: 16,
                kind: "high-resolution audio"
            ),
            StreamFormat.dvdRate
        )
        XCTAssertEqual(
            NowPlayingTrack.resolvedSampleRate(
                file: nil,
                appleScript: nil,
                decoder: nil,
                bitDepth: 16,
                kind: "Apple Lossless audio file"
            ),
            StreamFormat.fallback.sampleRate
        )
    }
}
