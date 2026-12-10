@testable import Quantap
import XCTest

extension CaptureChromeTests {
    func testProcessTapAudioFormatRateFallbackAndFloor() {
        let music16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let music96 = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        struct RateRow { var tap: Double; var loop: Double }
        let samples: [Double] = [.nan, -1, 0, 7_999.9, 8_000, StreamFormat.cdRate, 96_000]
        for row in samples.flatMap({ t in samples.map { RateRow(tap: t, loop: $0) } }) {
            for kind in TapPayloadKind.allCases {
                let got = CaptureChrome.fmt(tapIO: music96, tapHz: row.tap, loopbackHz: row.loop, input: music96, lastMusic: music16, kind: kind)
                let wantRate: Double = if row.tap >= StreamFormat.minRate {
                    row.tap
                } else if row.loop >= StreamFormat.minRate {
                    row.loop
                } else {
                    music96.sampleRate
                }
                if wantRate >= StreamFormat.minRate {
                    XCTAssertNotNil(got, "tap=\(row.tap) loop=\(row.loop) \(kind)")
                    XCTAssertEqual(got?.bitDepth, kind.nativeBitDepth(fallback: 16), "\(kind)")
                    if wantRate.isFinite {
                        XCTAssertEqual(
                            got?.sampleRate,
                            StreamFormat(sampleRate: wantRate, bitDepth: 16, channels: 2).sampleRate,
                            "tap=\(row.tap) loop=\(row.loop)"
                        )
                    }
                }
            }
        }
        XCTAssertNil(
            CaptureChrome.fmt(loopbackHz: 7_999, lastMusic: {
                var dead = StreamFormat.fallback
                dead.sampleRate = 0
                return dead
            }())
        )
        XCTAssertNil(
            CaptureChrome.fmt(tapHz: .nan, loopbackHz: .nan, lastMusic: {
                var dead = StreamFormat.fallback
                dead.sampleRate = .nan
                return dead
            }(), kind: .int24)
        )
        let fromInput = CaptureChrome.fmt(input: music96, lastMusic: music16, kind: .int24)
        XCTAssertEqual(fromInput?.sampleRate, 96_000)
        let fromLast = CaptureChrome.fmt(lastMusic: music16)
        XCTAssertEqual(fromLast?.sampleRate, StreamFormat.cdRate)
        XCTAssertEqual(fromLast?.bitDepth, 16)
        XCTAssertEqual(fromLast?.channels, 2)
        var monoLast = music16
        monoLast.channels = 1
        XCTAssertEqual(
            CaptureChrome.fmt(tapHz: StreamFormat.cdRate, lastMusic: monoLast)?.channels,
            2,
            "TAP card is stereo even when lastMusic is not"
        )
        var subFloorInput = music96
        subFloorInput.sampleRate = 0
        XCTAssertNil(
            CaptureChrome.fmt(loopbackHz: 7_999, input: subFloorInput, lastMusic: music16, kind: .int24),
            "present sub-floor input must not fall through to lastMusic"
        )
        var nanInput = music96
        nanInput.sampleRate = .nan
        XCTAssertNil(
            CaptureChrome.fmt(input: nanInput, lastMusic: music16, kind: .int24),
            "present NaN input must not fall through to lastMusic"
        )
        var justUnderFloor = music96
        justUnderFloor.sampleRate = 7_999.9
        XCTAssertNil(
            CaptureChrome.fmt(tapHz: .nan, loopbackHz: -.infinity, input: justUnderFloor, lastMusic: music16, kind: .int16),
            "present 7999.9 input is first-match, then the 44.1 kHz floor"
        )
        let wideFallback = CaptureChrome.fmt(tapHz: StreamFormat.cdRate, lastMusic: StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2))
        XCTAssertEqual(wideFallback?.bitDepth, 24, "TAP card never shows 32")
        XCTAssertEqual(
            CaptureChrome.fmt(tapHz: 8_000, loopbackHz: 96_000, input: music16, lastMusic: music16, kind: .int16)?.sampleRate,
            96_000,
            "8 kHz TAP is not a clock; loopback wins"
        )
    }

    func testAudioFormatDepthIsVoteNotHopNativeBeforeConfirm() {
        let music16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let fmt = CaptureChrome.fmt(tapHz: StreamFormat.cdRate, input: music16, lastMusic: music16, kind: .int24)
        XCTAssertEqual(fmt?.bitDepth, 24, "INT24 chrome before slidingOn is 24 on the TAP card")
        let bits = CaptureChrome.nativeBits(kind: .int24, confirmed: false, modified: false, musicBits: 16)
        XCTAssertEqual(bits, 16, "packed hop native stays 16 until confirm")
        XCTAssertNotEqual(fmt?.bitDepth, bits)
    }

    func testNativeBitsWrapsPackedPipeEveryKindConfirmModifiedAndMusicBits() {
        let musicBits = [Int.min, -1, 0, 16, 24, 32, Int.max]
        for kind in TapPayloadKind.allCases {
            for confirmed in [false, true] {
                for modified in [false, true] {
                    for music in musicBits {
                        let got = CaptureChrome.nativeBits(kind: kind, confirmed: confirmed, modified: modified, musicBits: music)
                        let want = PackedPipe.hopNativeBits(
                            kind: kind,
                            tapConfirmed: confirmed,
                            tapModified: modified,
                            musicBits: music
                        )
                        XCTAssertEqual(got, want, "\(kind) conf=\(confirmed) mod=\(modified) music=\(music)")
                        XCTAssertTrue(got == 16 || got == 24, "TAP native is 16/24, got \(got)")
                    }
                }
            }
        }
        var snap = CaptureChrome.default
        snap.payloadKind = .int16
        snap.depthConfirmed = false
        XCTAssertEqual(snap.nativeBits, 16)
        snap.payloadKind = .int24
        snap.slidingOn = true
        snap.depthConfirmed = true
        XCTAssertEqual(snap.nativeBits, 24)
    }

    func testRateLabelClockFloorThenAudioFormatFallback() {
        let fmt = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        XCTAssertEqual(
            CaptureChrome.rateLabel(clockHz: StreamFormat.cdRate, audioFormat: fmt),
            StreamFormat.rateLabel(for: StreamFormat.cdRate)
        )
        XCTAssertEqual(
            CaptureChrome.rateLabel(clockHz: 8_000, audioFormat: fmt),
            fmt.rateLabel,
            "8 kHz clock falls through to the audio format"
        )
        XCTAssertEqual(CaptureChrome.rateLabel(clockHz: 32_000, audioFormat: fmt), fmt.rateLabel)
        XCTAssertEqual(CaptureChrome.rateLabel(clockHz: 7_999, audioFormat: fmt), fmt.rateLabel)
        XCTAssertEqual(CaptureChrome.rateLabel(clockHz: 7_999.9, audioFormat: fmt), fmt.rateLabel)
        XCTAssertEqual(CaptureChrome.rateLabel(clockHz: 0, audioFormat: fmt), fmt.rateLabel)
        XCTAssertEqual(CaptureChrome.rateLabel(clockHz: .nan, audioFormat: fmt), fmt.rateLabel)
        XCTAssertEqual(CaptureChrome.rateLabel(clockHz: -.infinity, audioFormat: fmt), fmt.rateLabel)
        XCTAssertNil(CaptureChrome.rateLabel(clockHz: 0, audioFormat: nil))
        XCTAssertNil(CaptureChrome.rateLabel(clockHz: .nan, audioFormat: nil))
        XCTAssertNil(CaptureChrome.rateLabel(clockHz: -.infinity, audioFormat: nil))
        XCTAssertEqual(CaptureChrome.rateLabel(clockHz: .infinity, audioFormat: nil), StreamFormat.rateLabel(for: .infinity))
        var snap = CaptureChrome.default
        snap.clockHz = StreamFormat.dvdRate
        snap.tapSampleRate = StreamFormat.dvdRate
        XCTAssertEqual(snap.rateLabel, "48 kHz")
        snap.clockHz = 0
        snap.tapSampleRate = 96_000
        XCTAssertEqual(snap.rateLabel, snap.audioFormat?.rateLabel)
    }

    func testIdentifiedWidthSilentModifiedAndNative() {
        for modified in [false, true] {
            for bits in [Int.min, 0, 16, 24, 32, Int.max] {
                let got = CaptureChrome.identifiedWidth(modified: modified, nativeBits: bits)
                XCTAssertEqual(got, HopWidth.tapIdentified(modified: modified, nativeBits: bits))
                if modified {
                    XCTAssertEqual(got, .unknown, "modified names no bit width")
                } else {
                    XCTAssertEqual(got, HopWidth.native(bits))
                }
            }
        }
        var snap = CaptureChrome.default
        snap.silent = true
        snap.payloadKind = .int24
        snap.depthConfirmed = true
        XCTAssertEqual(snap.identifiedWidth, .int24, "silent int24 stays int24")
        snap.silent = false
        snap.modified24 = true
        XCTAssertEqual(snap.identifiedWidth, .unknown)
        snap.modified24 = false
        snap.payloadKind = .int16
        XCTAssertEqual(snap.identifiedWidth, .int16)
    }

    func testStartStraightInWhenLockedPreservesLiveBitPerfect() {
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.huntCadence = .inactive
        snap.slidingOn = true
        snap.reclockPhase = .ready
        snap.holdCause = .none
        XCTAssertEqual(snap.qualityLabel, "bit-perfect", "locked straight-in must not force cadence chrome")
        XCTAssertTrue(snap.showsBitPerfect)
        XCTAssertEqual(snap.qualityTone, .green)
        XCTAssertNil(MixHuntChrome.huntCadenceHop(
            TapHopChromeSnapshot(
                huntCadence: .inactive,
                streaming: true,
                gridPhase: .playing,
                silent: false,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false
            )
        ))
    }

    func testMayPaintSlidingHopQualityEveryBranch() {
        let cadencePending = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        let cadenceFed = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: true)
        for (cadence, streaming, phase, expected, label) in [
            (cadencePending, true, GridSessionPhase.hunting, false, "hunt cadence pending"),
            (cadenceFed, true, GridSessionPhase.hunting, false, "hunt cadence fed still hunting"),
            (.inactive, false, GridSessionPhase.idle, true, "Stop monitoring live TAP"),
            (.inactive, false, GridSessionPhase.playing, true, "Stop monitoring locked TAP"),
            (.inactive, true, GridSessionPhase.hunting, false, "re-hunt stale sliding blocked"),
            (.inactive, true, GridSessionPhase.playing, true, "locked straight-in play"),
            (.inactive, true, GridSessionPhase.handingOff, true, "handoff owns lock"),
            (.inactive, true, GridSessionPhase.held, false, "Held timeout"),
        ] as [(MixHuntCadenceSnapshot, Bool, GridSessionPhase, Bool, String)] {
            XCTAssertEqual(
                MixHuntChrome.mayPaintSlidingHopQuality(
                    huntCadence: cadence,
                    streaming: streaming,
                    gridPhase: phase
                ),
                expected,
                label
            )
        }
    }

    func testMatchingLeftoverSnapshotAllowsGreen() throws {
        let cadencePending = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        var snap = CaptureChrome.default
        snap.tapSampleRate = StreamFormat.cdRate
        snap.clockHz = StreamFormat.cdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try XCTUnwrap(snap.inputFormat)
        snap.payloadKind = .int24
        snap.slidingOn = true
        snap.depthConfirmed = true
        snap.stateKind = .running
        snap.streaming = true
        snap.gridPhase = .hunting
        snap.huntCadence = cadencePending
        snap.reclockPhase = .matching
        snap.tapAllowed = true
        XCTAssertEqual(snap.huntLabel, "Matching")
        XCTAssertEqual(snap.status, "Matching")
        XCTAssertEqual(snap.statusTone(pipeBitPerfect: true), .green)
        XCTAssertFalse(snap.showsBitPerfect, "Matching hop waits on cadence, not stale slidingOn")
        XCTAssertEqual(snap.qualityLabel, "proving")
        XCTAssertEqual(snap.qualityTone, .secondary)
    }
}

extension CaptureChromeTests {
    func testRateMatchEveryNilFloorMatchSrcAndMutatedMismatch() {
        XCTAssertNil(CaptureChrome.rateMatch(nil, nil))
        XCTAssertNil(CaptureChrome.rateMatch(StreamFormat.fallback, nil))
        XCTAssertNil(CaptureChrome.rateMatch(nil, StreamFormat.fallback))
        let a = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let b = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        XCTAssertEqual(CaptureChrome.rateMatch(a, b), .match, "depth is not Match")
        let c = StreamFormat(sampleRate: 96_000, bitDepth: 16, channels: 2)
        XCTAssertEqual(CaptureChrome.rateMatch(a, c), .src)
        var low = StreamFormat.fallback
        low.sampleRate = 0
        XCTAssertEqual(CaptureChrome.rateMatch(a, low), .mismatch)
        XCTAssertEqual(CaptureChrome.rateMatch(low, a), .mismatch)
        var nan = StreamFormat.fallback
        nan.sampleRate = .nan
        XCTAssertEqual(CaptureChrome.rateMatch(a, nan), .mismatch)
        var floor = StreamFormat.fallback
        floor.sampleRate = 7_999
        XCTAssertEqual(CaptureChrome.rateMatch(a, floor), .mismatch)
        var eight = StreamFormat.fallback
        eight.sampleRate = 8_000
        XCTAssertEqual(CaptureChrome.rateMatch(a, eight), .mismatch, "8 kHz is not a live Source clock")
        XCTAssertEqual(CaptureChrome.rateMatch(eight, eight), .match, "equal sub-floor rates still agree")
        var inf = StreamFormat.fallback
        inf.sampleRate = .infinity
        XCTAssertEqual(CaptureChrome.rateMatch(a, inf), .src)
        for kind in CaptureChrome.Match.allCases {
            XCTAssertEqual(CaptureChrome.Match(rawValue: kind.rawValue), kind)
        }
    }

    func testMatchRowIdleFailedWarningRateAndMismatch() {
        let music = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let tap = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let src = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        for kind in CaptureChrome.StateKind.allCases {
            for source in [false, true] {
                for known in [false, true] {
                    let idle = CaptureChrome.match(kind, musicSource: source, known: known, warn: "SRC warning", music: music, tap: tap)
                    if kind == .idle || kind == .failed {
                        if source, known {
                            XCTAssertEqual(idle, "Track known — Source idle")
                        } else {
                            XCTAssertEqual(idle, "Waiting for Music")
                        }
                    }
                }
            }
        }
        XCTAssertEqual(CaptureChrome.match(.running, warn: "hog 48", music: music, tap: tap), "hog 48")
        XCTAssertEqual(
            CaptureChrome.match(.switching, known: false, warn: "hog 48", music: music, tap: tap),
            "hog 48",
            "warning beats rate match while rebuilding"
        )
        XCTAssertEqual(
            CaptureChrome.match(.running, known: false, warn: "", music: music, tap: tap),
            "",
            "empty warning is still a warning"
        )
        XCTAssertEqual(CaptureChrome.match(.running, known: false, music: music, tap: tap), "Rate match · \(tap.rateLabel)")
        XCTAssertEqual(
            CaptureChrome.match(.switching, known: false, music: music, tap: src),
            "Resampled · Music \(music.rateLabel) → Source \(src.rateLabel)"
        )
        XCTAssertEqual(CaptureChrome.match(.running, known: false, tap: tap), "—")
        XCTAssertEqual(CaptureChrome.match(.running, known: false, music: music), "—")
        var low = StreamFormat.fallback
        low.sampleRate = 0
        XCTAssertEqual(CaptureChrome.match(.running, known: false, music: music, tap: low), "Mismatch")
        var snap = CaptureChrome.default
        snap.stateKind = .idle
        snap.musicSource = true
        snap.musicTrackKnown = true
        XCTAssertEqual(snap.matchRow, "Track known — Source idle")
        snap.musicSource = false
        XCTAssertEqual(snap.matchRow, "Waiting for Music")
        snap.stateKind = .running
        snap.tapSampleRate = StreamFormat.cdRate
        snap.inputFormat = music
        XCTAssertEqual(snap.match, .match)
    }

    func testInstanceMatchUsesAudioFormatNotRawTapIOOnProcessTap() throws {
        var snap = CaptureChrome.default
        snap.usesLoopback = false
        snap.stateKind = .running
        snap.tapSampleRate = StreamFormat.dvdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try XCTUnwrap(snap.inputFormat)
        XCTAssertEqual(snap.match, .src)
        XCTAssertTrue(snap.matchRow.hasPrefix("Resampled"))
    }

    func testDefaultSnapshotIsIdleWaitingChrome() {
        var snap = CaptureChrome.default
        snap.musicPlaying = true
        XCTAssertEqual(snap.qualityLabel, "no data")
        XCTAssertEqual(snap.status, "Waiting for Music")
        XCTAssertEqual(snap.matchRow, "Waiting for Music")
        XCTAssertNil(snap.match)
        XCTAssertNil(snap.huntLabel)
        XCTAssertEqual(snap.qualityTone, .secondary)
        XCTAssertEqual(snap.statusTone(pipeBitPerfect: true), .gray)
        XCTAssertEqual(snap.identifiedWidth, .int16)
        XCTAssertEqual(snap.nativeBits, 16)
        XCTAssertEqual(snap.audioFormat, StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2))
        XCTAssertEqual(snap.rateLabel, "44.1 kHz")
        XCTAssertFalse(snap.showsBitPerfect)
        XCTAssertEqual(snap.qualityHelp(handoff24: false), "No Source PCM callbacks arriving.")
    }

    func testLiveOnGridInt24Snapshot() throws {
        var snap = CaptureChrome.default
        snap.tapSampleRate = StreamFormat.cdRate
        snap.clockHz = StreamFormat.cdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try XCTUnwrap(snap.inputFormat)
        snap.payloadKind = .int24
        snap.slidingOn = true
        snap.depthConfirmed = true
        snap.stateKind = .running
        snap.streaming = true
        snap.musicPlaying = true
        snap.gridPhase = .playing
        snap.reclockPhase = .ready
        snap.tapAllowed = true
        XCTAssertEqual(snap.qualityLabel, "bit-direct")
        XCTAssertEqual(snap.audioFormat?.bitDepth, 24)
        XCTAssertEqual(snap.nativeBits, 24)
        XCTAssertEqual(snap.identifiedWidth, .int24)
        XCTAssertEqual(snap.rateLabel, "44.1 kHz")
        XCTAssertEqual(snap.status, "Ingest on")
        XCTAssertEqual(snap.statusTone(pipeBitPerfect: true), .green)
        XCTAssertEqual(snap.match, .match)
        XCTAssertEqual(snap.qualityHelp(handoff24: false), "Bit-direct on-grid. Pack raw i24.")
        XCTAssertTrue(snap.showsBitPerfect)
    }
}
