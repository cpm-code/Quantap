import AudioToolbox
import CoreAudio
@testable import Quantap
import XCTest

extension SharedPrimitivesTests {
    func testIsLiveRateRejectsNonFiniteAndSubFloor() {
        XCTAssertTrue(StreamFormat.isLiveRate(StreamFormat.minRate))
        XCTAssertTrue(StreamFormat.isLiveRate(StreamFormat.cdRate))
        XCTAssertTrue(StreamFormat.isLiveRate(44_101))
        XCTAssertTrue(StreamFormat.isLiveRate(768_000))
        XCTAssertFalse(StreamFormat.isLiveRate(8_000))
        XCTAssertFalse(StreamFormat.isLiveRate(8_001))
        XCTAssertFalse(StreamFormat.isLiveRate(11_025))
        XCTAssertFalse(StreamFormat.isLiveRate(16_000))
        XCTAssertFalse(StreamFormat.isLiveRate(22_050))
        XCTAssertFalse(StreamFormat.isLiveRate(32_000))
        XCTAssertFalse(StreamFormat.isLiveRate(44_099))
        XCTAssertFalse(StreamFormat.isLiveRate(7_999))
        XCTAssertFalse(StreamFormat.isLiveRate(0))
        XCTAssertFalse(StreamFormat.isLiveRate(-StreamFormat.cdRate))
        XCTAssertFalse(StreamFormat.isLiveRate(.nan))
        XCTAssertFalse(StreamFormat.isLiveRate(.infinity))
        XCTAssertFalse(StreamFormat.isLiveRate(-.infinity))
        XCTAssertEqual(StreamFormat.sanitizedRate(8_001), StreamFormat.minRate)
        XCTAssertFalse(StreamFormat.isLiveRate(8_001), "sanitizedRate snaps; isLiveRate does not")
        XCTAssertTrue(StreamFormat.isSubFloorClock(8_000))
        XCTAssertTrue(StreamFormat.isSubFloorClock(32_000))
        XCTAssertFalse(StreamFormat.isSubFloorClock(0))
        XCTAssertFalse(StreamFormat.isSubFloorClock(StreamFormat.cdRate))
        XCTAssertFalse(StreamFormat.isSubFloorClock(.nan))
        XCTAssertFalse(SRCDesign.supports(inRate: .infinity, outRate: StreamFormat.cdRate))
        XCTAssertTrue(SRCDesign.supports(inRate: StreamFormat.minRate, outRate: StreamFormat.dvdRate))
        XCTAssertEqual(
            StreamFormat.usbPCMRates,
            [
                StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000,
                176_400, 192_000, 352_800, 384_000,
                705_600, 768_000,
            ]
        )
        XCTAssertFalse(StreamFormat.usbPCMRates.contains { $0 < StreamFormat.minRate })
        for rate in StreamFormat.usbPCMRates + [
            StreamFormat.minRate, 8_001, 12_000, 0, .nan, .infinity, -.infinity,
        ] {
            XCTAssertEqual(
                StreamFormat.rateLabel(for: rate),
                StreamFormat(sampleRate: rate, bitDepth: 16, channels: 2).rateLabel,
                "\(rate)"
            )
        }
        XCTAssertEqual(StreamFormat.minRate, quantap_pcm_min_rate())
        XCTAssertEqual(StreamFormat.rateLabel(for: 8_000), "44.1 kHz", "sub-floor labels as the CD fallback")
        XCTAssertEqual(StreamFormat.rateLabel(for: 12_000), "44.1 kHz")
        XCTAssertEqual(StreamFormat.rateLabel(for: StreamFormat.cdRate), "44.1 kHz")
        // Sub-floor / non-finite go through sanitizedRate → 44.1 before rateLabel;
        // the C helper alone still formats 500 Hz / empty (below).
        var named = [CChar](repeating: 0, count: 64)
        quantap_rate_label(StreamFormat.cdRate, Int32(StreamFormat.cdRateHz), &named, 64)
        XCTAssertEqual(Self.utf8CString(named), "44.1 kHz")
        var kilohertz = [CChar](repeating: 0, count: 64)
        quantap_rate_label(12_000, 12_000, &kilohertz, 64)
        XCTAssertEqual(Self.utf8CString(kilohertz), "12.0 kHz")
        var hertz = [CChar](repeating: 0, count: 64)
        quantap_rate_label(500, 500, &hertz, 64)
        XCTAssertEqual(Self.utf8CString(hertz), "500 Hz")
        var quiet = [CChar](repeating: 0, count: 64)
        quantap_rate_label(.nan, 0, &quiet, 0)
        XCTAssertEqual(Self.utf8CString(quiet), "")
    }

    /// Same null-truncation UTF-8 decode as `StreamFormat.rateLabel`.
    static func utf8CString(_ buf: [CChar]) -> String {
        let nul = buf.prefix { $0 != 0 }.count
        return buf.withUnsafeBytes { raw in
            String(decoding: raw.prefix(nul), as: UTF8.self)
        }
    }

    func testHALOutputDescriptionAndFloatClient() throws {
        // Production FindNext lives in AudioHALAUHAL (DACAUHALDoor).
        var component: AudioComponent?
        XCTAssertEqual(quantap_dac_auhal_find_hal_output(&component), noErr)
        let found = try XCTUnwrap(component)
        var desc = AudioComponentDescription()
        XCTAssertEqual(AudioComponentGetDescription(found, &desc), noErr)
        XCTAssertEqual(desc.componentType, kAudioUnitType_Output)
        XCTAssertEqual(desc.componentSubType, kAudioUnitSubType_HALOutput)
        XCTAssertEqual(desc.componentManufacturer, kAudioUnitManufacturer_Apple)

        let stereo = DACIntegerFill.floatClient(rate: StreamFormat.cdRate)
        XCTAssertEqual(stereo.mSampleRate, StreamFormat.cdRate, accuracy: 0)
        XCTAssertEqual(stereo.mFormatID, kAudioFormatLinearPCM)
        XCTAssertEqual(stereo.mFormatFlags, kAudioFormatFlagsNativeFloatPacked | kAudioFormatFlagIsNonInterleaved)
        XCTAssertEqual(stereo.mBitsPerChannel, 32)
        XCTAssertEqual(stereo.mChannelsPerFrame, 2)
        XCTAssertEqual(stereo.mBytesPerFrame, 4)
        let quad = DACIntegerFill.floatClient(rate: 96_000, channels: 4)
        XCTAssertEqual(quad.mChannelsPerFrame, 4)
        XCTAssertEqual(quad.mSampleRate, 96_000, accuracy: 0)
        XCTAssertEqual(quad.mFormatFlags, stereo.mFormatFlags)
    }

    func testHopLaneIDAllCasesHaveHoverTitles() {
        XCTAssertEqual(
            HopLaneID.allCases.map(\.rawValue),
            [
                "music-content", "music-mix",
                "tap-in", "tap-out", "tap-handoff",
                "dsp-in", "dsp-process", "dsp-out",
                "http-out-in", "http-in-in", "http-out-out", "http-in-out",
                "dac-packed", "dac-auhal", "dac-device",
            ]
        )
        let titles: [HopLaneID: String] = [
            .musicContent: "File",
            .musicMix: "Handoff",
            .tapIn: "Source In",
            .tapOut: "Source Out",
            .tapHandoff: "Handoff",
            .dspIn: "DSP In",
            .dspProcess: "Process",
            .dspOut: "Handoff",
            .httpOutIn: "In",
            .httpInIn: "In",
            .httpOutOut: "Handoff",
            .httpInOut: "Handoff",
            .dacPacked: "Packed",
            .dacAUHAL: "AUHAL",
            .dacDevice: "Device",
        ]
        XCTAssertEqual(Set(titles.keys), Set(HopLaneID.allCases))
        for id in HopLaneID.allCases {
            XCTAssertEqual(id.hoverTitle, titles[id], id.rawValue)
            XCTAssertEqual(id.id, id.rawValue)
            XCTAssertEqual(HopLaneID(rawValue: id.rawValue), id)
        }
        XCTAssertEqual(HopLaneID.dspOut.hoverTitle, "Handoff")
        XCTAssertEqual(DSPOutputDepth.cardLabel, HopLaneID.dspOut.hoverTitle)
        XCTAssertNotEqual(DSPOutputDepth.cardLabel, "Out")
        XCTAssertEqual(HopLaneID.tapOut.hoverTitle, CaptureChrome.GridVoteHop.hopTitle)
        XCTAssertNotEqual(HopLaneID.tapOut.hoverTitle, CaptureChrome.GridVoteHop.gridAlias)
        for id in HopLaneID.allCases {
            XCTAssertNotEqual(id.hoverTitle, "TAP Out", "\(id.rawValue): TAP Out is grid alias only, never a hop title")
        }
        XCTAssertNil(HopLaneID(rawValue: "handoff"))
        XCTAssertNil(HopLaneID(rawValue: ""))
    }

    func testMusicPlaybackConflictKindChromeAndConflictOrder() {
        let kinds = (0...5).compactMap { MusicPlaybackConflictKind(rawValue: $0) }
        XCTAssertEqual(kinds, [.lossless, .stream, .atmos, .soundCheck, .eq, .volume])
        XCTAssertEqual(MusicPlaybackConflictKind.lossless.chrome(found: "off"), "Lossless off")
        XCTAssertEqual(MusicPlaybackConflictKind.stream.chrome(found: "High Quality"), "Streaming High Quality")
        XCTAssertEqual(MusicPlaybackConflictKind.atmos.chrome(found: "Automatic"), "Atmos Automatic")
        XCTAssertEqual(MusicPlaybackConflictKind.soundCheck.chrome(found: "on"), "Sound Check on")
        XCTAssertEqual(MusicPlaybackConflictKind.eq.chrome(found: "on"), "EQ on")
        XCTAssertEqual(MusicPlaybackConflictKind.volume.chrome(found: "80%"), "Volume 80%")
        for kind in kinds {
            XCTAssertEqual(MusicPlaybackConflictKind(rawValue: kind.rawValue), kind)
            let item = MusicPlaybackConflict(kind: kind, found: "x", want: "y", logLine: "z")
            XCTAssertEqual(item.key, kind.persistName)
            XCTAssertEqual(item.id, kind.persistName)
        }
        XCTAssertFalse(kinds.map(\.persistName).contains("download"))
        let snap = MusicPlaybackSnapshot(
            losslessEnabled: false,
            streamQuality: .highQuality,
            downloadQuality: nil,
            atmos: .automatic,
            soundCheck: true,
            eqEnabled: true,
            soundVolume: 80
        )
        XCTAssertEqual(snap.conflicts.map(\.kind), kinds)
        XCTAssertEqual(
            snap.conflicts.map { $0.kind.chrome(found: $0.found) },
            [
                "Lossless off",
                "Streaming High Quality",
                "Atmos Automatic",
                "Sound Check on",
                "EQ on",
                "Volume 80%",
            ]
        )
    }

    func testDSPAmplitudeFromDecibelsAndTrimCaptionEveryBranch() {
        func linear(
            _ db: Double,
            _ want: Double,
            accuracy: Double,
            file: StaticString = #filePath,
            line: UInt = #line
        ) {
            let exported = quantap_tone_from_db(db)
            XCTAssertEqual(exported, want, accuracy: accuracy, file: file, line: line)
            XCTAssertEqual(
                DSPAmplitude.fromDecibels(db).bitPattern,
                exported.bitPattern,
                "shell bits db=\(db)",
                file: file,
                line: line
            )
        }
        linear(0, 1, accuracy: 0)
        linear(20, 10, accuracy: 1e-12)
        linear(-20, 0.1, accuracy: 1e-12)
        linear(6.020599913, 2, accuracy: 1e-9)
        linear(40 / 2, pow(10, 40.0 / 40), accuracy: 1e-15)

        let nanGain = quantap_tone_from_db(.nan)
        XCTAssertTrue(nanGain.isNaN)
        XCTAssertTrue(DSPAmplitude.fromDecibels(.nan).isNaN)

        let posInf = quantap_tone_from_db(.infinity)
        XCTAssertEqual(posInf, .infinity)
        XCTAssertEqual(DSPAmplitude.fromDecibels(.infinity).bitPattern, posInf.bitPattern)

        let negInf = quantap_tone_from_db(-.infinity)
        XCTAssertEqual(negInf, 0)
        XCTAssertEqual(DSPAmplitude.fromDecibels(-.infinity).bitPattern, negInf.bitPattern)

        XCTAssertEqual(DSPToneCurve.trimCaption(0), "0 dB")
        XCTAssertEqual(DSPToneCurve.trimCaption(0.049), "0 dB")
        XCTAssertEqual(DSPToneCurve.trimCaption(-0.049), "0 dB")
        XCTAssertEqual(DSPToneCurve.trimCaption(0.06), "+0.1 dB")
        XCTAssertEqual(DSPToneCurve.trimCaption(-0.06), "-0.1 dB")
        XCTAssertEqual(DSPToneCurve.trimCaption(1.0), "+1.0 dB")
        XCTAssertEqual(DSPToneCurve.trimCaption(-1.24), "-1.2 dB")
        XCTAssertEqual(DSPToneCurve(on: true, trimDb: 1.0, bands: []).trimCaption, DSPToneCurve.trimCaption(1.0))
    }

    /// macOS worktrees alias `/tmp` and `/var` as `/private/tmp` and `/private/var`.
    /// Drop `/private` and keep the slash so the relative path is `Quantap/...`.
    func testRepoRelativePathKeepsTheSlashAfterPrivate() {
        let want = "Quantap/Audio/Native/TapSlidingGrid.cpp"
        XCTAssertEqual(
            TestSourceLayout.relativePath(
                "/private/var/folders/work/Quantap/Audio/Native/TapSlidingGrid.cpp",
                under: "/var/folders/work"
            ),
            want
        )
        XCTAssertEqual(
            TestSourceLayout.relativePath(
                "/var/folders/work/Quantap/Audio/Native/TapSlidingGrid.cpp",
                under: "/private/var/folders/work"
            ),
            want
        )
        XCTAssertEqual(
            TestSourceLayout.relativePath(
                "/private/tmp/work/Quantap/Audio/Native/TapSlidingGrid.cpp",
                under: "/private/tmp/work"
            ),
            want
        )
        XCTAssertEqual(TestSourceLayout.relativePath("/tmp/work/Quantap/Audio/Native/TapSlidingGrid.cpp", under: "/tmp/work"), want)
        XCTAssertEqual(TestSourceLayout.relativePath("/privateer/Quantap/Foo.swift", under: "/privateer"), "Quantap/Foo.swift")
        XCTAssertEqual(
            TestSourceLayout.relativePath(
                of: URL(fileURLWithPath: "/private/var/folders/work/Quantap/Audio/Native/TapSlidingGrid.cpp"),
                under: URL(fileURLWithPath: "/var/folders/work")
            ),
            want
        )
        XCTAssertEqual(
            TestSourceLayout.relativePath(
                of: URL(fileURLWithPath: "/private/var/folders/work/Quantap/Audio/Foo.swift"),
                under: URL(fileURLWithPath: "/var/folders/work/Quantap"),
                prefix: "Quantap/"
            ),
            "Quantap/Audio/Foo.swift"
        )
    }
}
