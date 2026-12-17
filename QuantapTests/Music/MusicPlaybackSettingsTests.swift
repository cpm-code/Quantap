@testable import Quantap
import Testing

struct MusicPlaybackSettingsTests {
    @Test func hiResOffAtmosSoundCheckClear() {
        let snap = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .hiResLossless,
            downloadQuality: .lossless,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        )
        #expect(snap.conflicts.isEmpty)
        #expect(snap.looksConfirmedHiRes)
    }

    @Test func thisMacStyleLosslessStreamingIsOK() {
        let snap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 15,
            "preferredDownloadAudioQuality": 15,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 100, eqEnabled: false)
        #expect(snap.conflicts.isEmpty)
        #expect(snap.streamQuality == .lossless)
        #expect(snap.looksConfirmedLossless)
        #expect(!(snap.looksConfirmedHiRes))
        #expect(snap.atmos == .off)

        let hiRes20 = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 100, eqEnabled: false)
        #expect(hiRes20.streamQuality == .hiResLossless)
        #expect(hiRes20.looksConfirmedHiRes)

        let hiRes30 = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 30,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 100, eqEnabled: false)
        #expect(hiRes30.streamQuality == .hiResLossless)
        #expect(hiRes30.looksConfirmedHiRes)
    }

    @Test func highQualityAACIsAStreamConflict() {
        let snap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 10,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 100, eqEnabled: false)
        #expect(snap.conflicts.map(\.key) == ["stream"])
        #expect(snap.conflicts.first?.found == "High Quality")
    }

    @Test func losslessOffAndLowVolume() {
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
        #expect(keys == ["lossless", "stream", "atmos", "soundCheck", "eq", "volume"])
    }

    @Test func missingKeysAreNotConflicts() {
        let empty = MusicPlaybackSnapshot.fromPlist([:])
        #expect(empty.conflicts.isEmpty)
        #expect(empty.soundEnhancer == nil)

        // When losslessEnabled is true and preferredStreamPlaybackAudioQuality is absent,
        // Apple Music is set to High Quality (AAC 256 kbps).
        let aacDefault = MusicPlaybackSnapshot.fromPlist(["losslessEnabled": true])
        #expect(aacDefault.streamQuality == .highQuality)
        #expect(aacDefault.conflicts.map(\.kind) == [.stream])
        #expect(aacDefault.soundEnhancer == false)

        let readable = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 15,
        ])
        #expect(readable.conflicts.isEmpty)
        #expect(readable.soundEnhancer == false)
    }

    @Test func qualityAndAtmosLabels() {
        for (raw, label) in [(15, "Lossless"), (20, "Hi-Res Lossless")] as [(Int32, String)] {
            #expect(MusicAudioQuality(rawValue: raw)?.label == label)
        }
        for (raw, label) in [(10, "Automatic"), (20, "Always On"), (30, "Off")] as [(Int32, String)] {
            #expect(MusicAtmosMode(rawValue: raw)?.label == label)
        }
    }

    @Test func atmosAlwaysOnStillConflicts() {
        let snap = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 30,
            "preferredDolbyAtmosPlaySetting": 20,
        ])
        #expect(snap.atmos == .alwaysOn)
        #expect(snap.conflicts.map(\.key) == ["atmos"])
    }

    @Test func downloadQualityIsNotAConflict() {
        let plistOnly = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 20,
            "preferredDownloadAudioQuality": 15,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ])
        #expect(plistOnly.conflicts.isEmpty)
        #expect(!plistOnly.controlsVerified)
        #expect(!plistOnly.looksConfirmedLossless)

        let snap = plistOnly.merging(volume: 100, eqEnabled: false)
        #expect(snap.conflicts.isEmpty)
        #expect(snap.controlsVerified)
        #expect(snap.looksConfirmedHiRes)
    }

    @Test func plistEQEnabledConflictsWithoutAppleScript() {
        let plistOnly = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 15,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
            "eqEnabled": 1,
        ]).merging(volume: nil, eqEnabled: nil)
        #expect(plistOnly.eqEnabled == true)
        #expect(plistOnly.conflicts.map(\.kind) == [.eq])

        // AppleScript's broken `EQ enabled == false` on macOS 27.2.1 must not mask plist eqEnabled = 1.
        let maskedByScript = plistOnly.merging(volume: 100, eqEnabled: false)
        #expect(maskedByScript.eqEnabled == true)
        #expect(maskedByScript.conflicts.map(\.kind) == [.eq])

        // Once Music quits and clears eqEnabled from the plist, a subsequent refresh clears the conflict.
        let clearedAfterQuit = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 15,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
        ]).merging(volume: 100, eqEnabled: false).preservingControls(from: maskedByScript)
        #expect(clearedAfterQuit.eqEnabled == false)
        #expect(clearedAfterQuit.conflicts.isEmpty)
    }

    @Test func plistRereadKeepsLaunchVolumeAndEQ() {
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
        #expect(next.soundVolume == 80)
        #expect(next.eqEnabled == true)
        #expect(Set(next.conflicts.map(\.key)) == ["volume", "eq"])
    }

    @Test func conflictChromeIsTheTypedKind() {
        #expect((0...7).compactMap { MusicPlaybackConflictKind(rawValue: $0) }.map { $0.chrome(found: "x") } == [
            "Lossless off",
            "Streaming x",
            "Atmos x",
            "Sound Check on",
            "EQ on",
            "Volume x",
            "Sound Enhancer on",
            "Song Transitions on",
        ])
        let enhancerPlist = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 30,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": 0,
            "soundEnhancerEnabled": true,
            "TransitionsEnabled": true,
        ]).merging(volume: 100, eqEnabled: false)
        #expect(enhancerPlist.conflicts.map(\.kind) == [.soundEnhancer, .transitions])
        #expect(!enhancerPlist.looksConfirmedLossless)

        let crossfadePlist = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": 30,
            "crossfadeEnabled": true,
        ]).merging(volume: 100, eqEnabled: false)
        #expect(crossfadePlist.conflicts.map(\.kind) == [.transitions])
        #expect(!crossfadePlist.looksConfirmedLossless)
        #expect(MusicPlaybackSnapshot(
            losslessEnabled: false,
            streamQuality: nil,
            downloadQuality: nil,
            atmos: nil,
            soundCheck: nil,
            eqEnabled: nil,
            soundVolume: nil
        ).conflicts.map(\.kind) == [.lossless])
        #expect(MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .lossless,
            downloadQuality: nil,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        ).conflicts.map(\.kind) == [])
    }

    @Test func nilMergeDoesNotClearVolume() {
        let snap = MusicPlaybackSnapshot(
            losslessEnabled: true,
            streamQuality: .hiResLossless,
            downloadQuality: nil,
            atmos: .off,
            soundCheck: false,
            eqEnabled: false,
            soundVolume: 100
        ).merging(volume: nil, eqEnabled: nil)
        #expect(snap.soundVolume == 100)
        #expect(snap.eqEnabled == false)
        #expect(snap.conflicts.isEmpty)
    }

    @Test func qualityAndAtmosLabelsAndPlistBoolNSNumber() {
        #expect([10, 15, 20].compactMap { MusicAudioQuality(rawValue: $0) } == [.highQuality, .lossless, .hiResLossless])
        #expect(MusicAudioQuality.highQuality.label == "High Quality")
        #expect(MusicAudioQuality.lossless.label == "Lossless")
        #expect(MusicAudioQuality.hiResLossless.label == "Hi-Res Lossless")
        #expect([10, 20, 30].compactMap { MusicAtmosMode(rawValue: $0) } == [.automatic, .alwaysOn, .off])
        #expect(MusicAtmosMode.automatic.label == "Automatic")
        #expect(MusicAtmosMode.alwaysOn.label == "Always On")
        #expect(MusicAtmosMode.off.label == "Off")

        let numbered = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": NSNumber(value: true),
            "preferredStreamPlaybackAudioQuality": NSNumber(value: 15),
            "preferredDownloadAudioQuality": 15,
            "preferredDolbyAtmosPlaySetting": NSNumber(value: 30),
            "optimizeSongVolume": NSNumber(value: false),
        ]).merging(volume: 100, eqEnabled: false)
        #expect(numbered.conflicts.isEmpty)
        #expect(numbered.streamQuality == .lossless)
        #expect(numbered.soundCheck == false)

        let flagged = MusicPlaybackSnapshot.fromPlist([
            "losslessEnabled": true,
            "preferredStreamPlaybackAudioQuality": 20,
            "preferredDolbyAtmosPlaySetting": 30,
            "optimizeSongVolume": true,
        ]).merging(volume: 100, eqEnabled: false)
        #expect(flagged.conflicts.map(\.kind) == [.soundCheck])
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

    @Test func aACIsSixteenAtFileRate() {
        let t = track(kind: "AAC audio file", sampleRate: StreamFormat.cdRate, probedSampleRate: StreamFormat.cdRate)
        let format = t.inferredFormat()
        #expect(format.bitDepth == 16)
        #expect(format.matchesRate(StreamFormat.cdRate))
        #expect(t.loopbackDriveRate() == StreamFormat.cdRate)
    }

    @Test func aLACTwentyFourNinetySixUsesFileProbe() {
        let t = track(kind: "Apple Lossless audio file", sampleRate: StreamFormat.cdRate, probedBitDepth: 24, probedSampleRate: 96_000)
        let format = t.inferredFormat()
        #expect(format.bitDepth == 24)
        #expect(format.matchesRate(96_000))
        #expect(t.loopbackDriveRate() == 96_000)
    }

    @Test func sixteenBitCDDrivesLoopbackAt441() {
        let t = track(
            kind: "Apple Lossless audio file",
            sampleRate: StreamFormat.cdRate,
            bitRate: 1_411,
            probedBitDepth: 16,
            probedSampleRate: StreamFormat.cdRate
        )
        #expect(t.inferredFormat().bitDepth == 16)
        #expect(t.loopbackDriveRate() == StreamFormat.cdRate)
    }

    @Test func inferredFormatKindStringsAndUncompressedKbps() {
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
            #expect(t.inferredFormat().bitDepth == row.depth, "\(row.kind)")
            if let drive = row.drive { #expect(t.loopbackDriveRate() == drive, "\(row.kind)") }
        }
        let leftover = track(kind: "16-bit Apple Lossless audio file", sampleRate: StreamFormat.dvdRate)
        #expect(leftover.inferredFormat().bitDepth == 16)
        #expect(leftover.inferredFormat().matchesRate(StreamFormat.dvdRate))
        #expect(leftover.loopbackDriveRate() == nil)
    }

    @Test func normalizeKilohertzScriptRate() {
        #expect(NowPlayingTrack.normalizeRate(44.1) == StreamFormat.cdRate)
        #expect(NowPlayingTrack.normalizeRate(96_000) == 96_000)
        #expect(NowPlayingTrack.normalizeRate(0) == nil)
        #expect(NowPlayingTrack.normalizeRate(-1) == nil)
    }
}

extension MusicPlaybackSettingsTests {
    @Test func resolvedSampleRateFileWins() {
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: 88_200,
            appleScript: StreamFormat.cdRate,
            decoder: StreamFormat.dvdRate,
            bitDepth: 24,
            kind: "Apple Lossless audio file"
        ) == 88_200)
    }

    @Test func normalizeRateKilohertzBandAndFloor() {
        let hit: [(Double?, Double?)] = [(44.1, StreamFormat.cdRate), (48, StreamFormat.dvdRate), (400, 400_000), (96_000, 96_000)]
        let miss: [Double?] = [8, 22.05, 32, 7, 401, 7_999, 8_000, 32_000, 44_099, .nan, .infinity, -.infinity, nil]
        for (hz, want) in hit {
            #expect(NowPlayingTrack.normalizeRate(hz) == want, "\(String(describing: hz))")
        }
        for hz in miss {
            #expect(NowPlayingTrack.normalizeRate(hz) == nil, "\(String(describing: hz))")
        }
    }

    @Test func resolvedSampleRateDecoderWinsOnMislabelledCD() {
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: StreamFormat.cdRate,
            appleScript: StreamFormat.cdRate,
            decoder: StreamFormat.dvdRate,
            bitDepth: 24,
            kind: "Apple Lossless audio file"
        ) == StreamFormat.dvdRate, "24-bit file at 44.1 with decoder ≥ 47.9 is Hi-Res")
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: nil,
            appleScript: StreamFormat.cdRate,
            decoder: 96_000,
            bitDepth: 24,
            kind: "Apple Lossless audio file"
        ) == 96_000)
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: nil,
            appleScript: 96_000,
            decoder: nil,
            bitDepth: 24,
            kind: "Apple Lossless audio file"
        ) == 96_000)
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: nil,
            appleScript: StreamFormat.cdRate,
            decoder: nil,
            bitDepth: 24,
            kind: "Apple Lossless audio file"
        ) == StreamFormat.dvdRate, "Hi-Res 24 without a 44.1 file confirmation is 48 kHz")
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: nil,
            appleScript: StreamFormat.cdRate,
            decoder: nil,
            bitDepth: 16,
            kind: "hi-res lossless"
        ) == StreamFormat.dvdRate)
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: nil,
            appleScript: StreamFormat.cdRate,
            decoder: nil,
            bitDepth: 16,
            kind: "high-resolution audio"
        ) == StreamFormat.dvdRate)
        #expect(NowPlayingTrack.resolvedSampleRate(
            file: nil,
            appleScript: nil,
            decoder: nil,
            bitDepth: 16,
            kind: "Apple Lossless audio file"
        ) == StreamFormat.fallback.sampleRate)
    }
}
