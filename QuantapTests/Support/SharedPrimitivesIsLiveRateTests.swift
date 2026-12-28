import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

extension SharedPrimitivesTests {
    @Test func isLiveRateRejectsNonFiniteAndSubFloor() {
        #expect(StreamFormat.isLiveRate(StreamFormat.minRate))
        #expect(StreamFormat.isLiveRate(StreamFormat.cdRate))
        #expect(StreamFormat.isLiveRate(44_101))
        #expect(StreamFormat.isLiveRate(768_000))
        #expect(!(StreamFormat.isLiveRate(8_000)))
        #expect(!(StreamFormat.isLiveRate(8_001)))
        #expect(!(StreamFormat.isLiveRate(11_025)))
        #expect(!(StreamFormat.isLiveRate(16_000)))
        #expect(!(StreamFormat.isLiveRate(22_050)))
        #expect(!(StreamFormat.isLiveRate(32_000)))
        #expect(!(StreamFormat.isLiveRate(44_099)))
        #expect(!(StreamFormat.isLiveRate(7_999)))
        #expect(!(StreamFormat.isLiveRate(0)))
        #expect(!(StreamFormat.isLiveRate(-StreamFormat.cdRate)))
        #expect(!(StreamFormat.isLiveRate(.nan)))
        #expect(!(StreamFormat.isLiveRate(.infinity)))
        #expect(!(StreamFormat.isLiveRate(-.infinity)))
        #expect(StreamFormat.sanitizedRate(8_001) == StreamFormat.minRate)
        #expect(!(StreamFormat.isLiveRate(8_001)), "sanitizedRate snaps; isLiveRate does not")
        #expect(StreamFormat.isSubFloorClock(8_000))
        #expect(StreamFormat.isSubFloorClock(32_000))
        #expect(!(StreamFormat.isSubFloorClock(0)))
        #expect(!(StreamFormat.isSubFloorClock(StreamFormat.cdRate)))
        #expect(!(StreamFormat.isSubFloorClock(.nan)))
        #expect(!(SRCDesign.supports(inRate: .infinity, outRate: StreamFormat.cdRate)))
        #expect(SRCDesign.supports(inRate: StreamFormat.minRate, outRate: StreamFormat.dvdRate))
        #expect(StreamFormat.usbPCMRates == [
            StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000,
            176_400, 192_000, 352_800, 384_000,
            705_600, 768_000,
        ])
        #expect(!(StreamFormat.usbPCMRates.contains { $0 < StreamFormat.minRate }))
        for rate in StreamFormat.usbPCMRates + [
            StreamFormat.minRate, 8_001, 12_000, 0, .nan, .infinity, -.infinity,
        ] {
            #expect(StreamFormat.rateLabel(for: rate) == StreamFormat(sampleRate: rate, bitDepth: 16, channels: 2).rateLabel, "\(rate)")
        }
        #expect(StreamFormat.minRate == quantap_pcm_min_rate())
        #expect(StreamFormat.rateLabel(for: 8_000) == "44.1 kHz", "sub-floor labels as the CD fallback")
        #expect(StreamFormat.rateLabel(for: 12_000) == "44.1 kHz")
        #expect(StreamFormat.rateLabel(for: StreamFormat.cdRate) == "44.1 kHz")
        // Sub-floor / non-finite go through sanitizedRate → 44.1 before rateLabel;
        // the C helper alone still formats 500 Hz / empty (below).
        var named = [CChar](repeating: 0, count: 64)
        quantap_rate_label(StreamFormat.cdRate, Int32(StreamFormat.cdRateHz), &named, 64)
        #expect(Self.utf8CString(named) == "44.1 kHz")
        var kilohertz = [CChar](repeating: 0, count: 64)
        quantap_rate_label(12_000, 12_000, &kilohertz, 64)
        #expect(Self.utf8CString(kilohertz) == "12.0 kHz")
        var hertz = [CChar](repeating: 0, count: 64)
        quantap_rate_label(500, 500, &hertz, 64)
        #expect(Self.utf8CString(hertz) == "500 Hz")
        var quiet = [CChar](repeating: 0, count: 64)
        quantap_rate_label(.nan, 0, &quiet, 0)
        #expect(Self.utf8CString(quiet) == "")
    }

    /// Same null-truncation UTF-8 decode as `StreamFormat.rateLabel`.
    static func utf8CString(_ buf: [CChar]) -> String {
        let nul = buf.prefix { $0 != 0 }.count
        return buf.withUnsafeBytes { raw in
            String(decoding: raw.prefix(nul), as: UTF8.self)
        }
    }

    @Test func hALOutputDescriptionAndFloatClient() throws {
        // Production FindNext lives in AudioHALAUHAL (DACAUHALBridge).
        var component: AudioComponent?
        #expect(quantap_dac_auhal_find_hal_output(&component) == noErr)
        let found = try #require(component)
        var desc = AudioComponentDescription()
        #expect(AudioComponentGetDescription(found, &desc) == noErr)
        #expect(desc.componentType == kAudioUnitType_Output)
        #expect(desc.componentSubType == kAudioUnitSubType_HALOutput)
        #expect(desc.componentManufacturer == kAudioUnitManufacturer_Apple)

        let stereo = DACIntegerFill.floatClient(rate: StreamFormat.cdRate)
        #expect(abs((stereo.mSampleRate) - (StreamFormat.cdRate)) <= 0)
        #expect(stereo.mFormatID == kAudioFormatLinearPCM)
        #expect(stereo.mFormatFlags == kAudioFormatFlagsNativeFloatPacked | kAudioFormatFlagIsNonInterleaved)
        #expect(stereo.mBitsPerChannel == 32)
        #expect(stereo.mChannelsPerFrame == 2)
        #expect(stereo.mBytesPerFrame == 4)
        let quad = DACIntegerFill.floatClient(rate: 96_000, channels: 4)
        #expect(quad.mChannelsPerFrame == 4)
        #expect(abs((quad.mSampleRate) - 96_000) <= 0)
        #expect(quad.mFormatFlags == stereo.mFormatFlags)
    }

    @Test func hopLaneIDAllCasesHaveHoverTitles() {
        #expect(HopLaneID.allCases.map(\.rawValue) == [
            "music-content", "music-mix",
            "tap-in", "tap-out", "tap-handoff",
            "dsp-in", "dsp-process", "dsp-out",
            "http-out-in", "http-in-in", "http-out-out", "http-in-out",
            "dac-packed", "dac-auhal", "dac-device",
        ])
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
        #expect(Set(titles.keys) == Set(HopLaneID.allCases))
        for id in HopLaneID.allCases {
            #expect(id.hoverTitle == titles[id], "\(id.rawValue)")
            #expect(id.id == id.rawValue)
            #expect(HopLaneID(rawValue: id.rawValue) == id)
        }
        #expect(HopLaneID.dspOut.hoverTitle == "Handoff")
        #expect(DSPOutputDepth.cardLabel == HopLaneID.dspOut.hoverTitle)
        #expect(DSPOutputDepth.cardLabel != "Out")
        #expect(HopLaneID.tapOut.hoverTitle == CaptureChrome.GridVoteHop.hopTitle)
        #expect(HopLaneID.tapOut.hoverTitle != CaptureChrome.GridVoteHop.gridAlias)
        for id in HopLaneID.allCases {
            #expect(id.hoverTitle != "TAP Out", "\(id.rawValue): TAP Out is grid alias only, never a hop title")
        }
        #expect(HopLaneID(rawValue: "handoff") == nil)
        #expect(HopLaneID(rawValue: "") == nil)
    }

    @Test func musicPlaybackConflictKindChromeAndConflictOrder() {
        let kinds = (0...5).compactMap { MusicPlaybackConflictKind(rawValue: $0) }
        #expect(kinds == [.lossless, .stream, .atmos, .soundCheck, .eq, .volume])
        #expect(MusicPlaybackConflictKind.lossless.chrome(found: "off") == "Lossless off")
        #expect(MusicPlaybackConflictKind.stream.chrome(found: "High Quality") == "Streaming High Quality")
        #expect(MusicPlaybackConflictKind.atmos.chrome(found: "Automatic") == "Atmos Automatic")
        #expect(MusicPlaybackConflictKind.soundCheck.chrome(found: "on") == "Sound Check on")
        #expect(MusicPlaybackConflictKind.eq.chrome(found: "on") == "EQ on")
        #expect(MusicPlaybackConflictKind.volume.chrome(found: "80%") == "Volume 80%")
        for kind in kinds {
            #expect(MusicPlaybackConflictKind(rawValue: kind.rawValue) == kind)
            let item = MusicPlaybackConflict(kind: kind, found: "x", want: "y", logLine: "z")
            #expect(item.key == kind.persistName)
            #expect(item.id == kind.persistName)
        }
        #expect(!(kinds.map(\.persistName).contains("download")))
        let snap = MusicPlaybackSnapshot(
            losslessEnabled: false,
            streamQuality: .highQuality,
            downloadQuality: nil,
            atmos: .automatic,
            soundCheck: true,
            eqEnabled: true,
            soundVolume: 80
        )
        #expect(snap.conflicts.map(\.kind) == kinds)
        #expect(snap.conflicts.map { $0.kind.chrome(found: $0.found) } == [
            "Lossless off",
            "Streaming High Quality",
            "Atmos Automatic",
            "Sound Check on",
            "EQ on",
            "Volume 80%",
        ])
    }

    @Test func dSPAmplitudeFromDecibelsAndTrimCaptionEveryBranch() {
        func linear(
            _ db: Double,
            _ want: Double,
            accuracy: Double,
            sourceLocation: SourceLocation = #_sourceLocation
        ) {
            let exported = quantap_tone_from_db(db)
            #expect(abs(exported - want) <= accuracy, sourceLocation: sourceLocation)
            #expect(DSPAmplitude.fromDecibels(db).bitPattern == exported.bitPattern, "shell bits db=\(db)", sourceLocation: sourceLocation)
        }
        linear(0, 1, accuracy: 0)
        linear(20, 10, accuracy: 1e-12)
        linear(-20, 0.1, accuracy: 1e-12)
        linear(6.020599913, 2, accuracy: 1e-9)
        linear(40 / 2, pow(10, 40.0 / 40), accuracy: 1e-15)

        let nanGain = quantap_tone_from_db(.nan)
        #expect(nanGain.isNaN)
        #expect(DSPAmplitude.fromDecibels(.nan).isNaN)

        let posInf = quantap_tone_from_db(.infinity)
        #expect(posInf == .infinity)
        #expect(DSPAmplitude.fromDecibels(.infinity).bitPattern == posInf.bitPattern)

        let negInf = quantap_tone_from_db(-.infinity)
        #expect(negInf == 0)
        #expect(DSPAmplitude.fromDecibels(-.infinity).bitPattern == negInf.bitPattern)

        #expect(DSPToneCurve.trimCaption(0) == "0 dB")
        #expect(DSPToneCurve.trimCaption(0.049) == "0 dB")
        #expect(DSPToneCurve.trimCaption(-0.049) == "0 dB")
        #expect(DSPToneCurve.trimCaption(0.06) == "+0.1 dB")
        #expect(DSPToneCurve.trimCaption(-0.06) == "-0.1 dB")
        #expect(DSPToneCurve.trimCaption(1.0) == "+1.0 dB")
        #expect(DSPToneCurve.trimCaption(-1.24) == "-1.2 dB")
        #expect(DSPToneCurve(on: true, trimDb: 1.0, bands: []).trimCaption == DSPToneCurve.trimCaption(1.0))
    }

    /// macOS worktrees alias `/tmp` and `/var` as `/private/tmp` and `/private/var`.
    /// Drop `/private` and keep the slash so the relative path is `Quantap/...`.
    @Test func repoRelativePathKeepsTheSlashAfterPrivate() {
        let want = "Quantap/Audio/Native/TapSlidingGrid.cpp"
        #expect(TestSourceLayout.relativePath(
            "/private/var/folders/work/Quantap/Audio/Native/TapSlidingGrid.cpp",
            under: "/var/folders/work"
        ) == want)
        #expect(TestSourceLayout.relativePath(
            "/var/folders/work/Quantap/Audio/Native/TapSlidingGrid.cpp",
            under: "/private/var/folders/work"
        ) == want)
        #expect(TestSourceLayout.relativePath(
            "/private/tmp/work/Quantap/Audio/Native/TapSlidingGrid.cpp",
            under: "/private/tmp/work"
        ) == want)
        #expect(TestSourceLayout.relativePath("/tmp/work/Quantap/Audio/Native/TapSlidingGrid.cpp", under: "/tmp/work") == want)
        #expect(TestSourceLayout.relativePath("/privateer/Quantap/Foo.swift", under: "/privateer") == "Quantap/Foo.swift")
        #expect(TestSourceLayout.relativePath(
            of: URL(fileURLWithPath: "/private/var/folders/work/Quantap/Audio/Native/TapSlidingGrid.cpp"),
            under: URL(fileURLWithPath: "/var/folders/work")
        ) == want)
        #expect(TestSourceLayout.relativePath(
            of: URL(fileURLWithPath: "/private/var/folders/work/Quantap/Audio/Foo.swift"),
            under: URL(fileURLWithPath: "/var/folders/work/Quantap"),
            prefix: "Quantap/"
        ) == "Quantap/Audio/Foo.swift")
    }
}
