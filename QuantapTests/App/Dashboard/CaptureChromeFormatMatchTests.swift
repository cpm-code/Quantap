@testable import Quantap
import Testing

extension CaptureChromeTests {
    @Test func processTapAudioFormatRateFallbackAndFloor() {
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
                    #expect(got != nil, "tap=\(row.tap) loop=\(row.loop) \(kind)")
                    #expect(got?.bitDepth == kind.nativeBitDepth(fallback: 16), "\(kind)")
                    if wantRate.isFinite {
                        #expect(got?.sampleRate == StreamFormat(sampleRate: wantRate, bitDepth: 16, channels: 2).sampleRate, "tap=\(row.tap) loop=\(row.loop)")
                    }
                }
            }
        }
        #expect(CaptureChrome.fmt(loopbackHz: 7_999, lastMusic: {
            var dead = StreamFormat.fallback
            dead.sampleRate = 0
            return dead
        }()) == nil)
        #expect(CaptureChrome.fmt(tapHz: .nan, loopbackHz: .nan, lastMusic: {
            var dead = StreamFormat.fallback
            dead.sampleRate = .nan
            return dead
        }(), kind: .int24) == nil)
        let fromInput = CaptureChrome.fmt(input: music96, lastMusic: music16, kind: .int24)
        #expect(fromInput?.sampleRate == 96_000)
        let fromLast = CaptureChrome.fmt(lastMusic: music16)
        #expect(fromLast?.sampleRate == StreamFormat.cdRate)
        #expect(fromLast?.bitDepth == 16)
        #expect(fromLast?.channels == 2)
        var monoLast = music16
        monoLast.channels = 1
        #expect(CaptureChrome.fmt(tapHz: StreamFormat.cdRate, lastMusic: monoLast)?.channels == 2, "TAP card is stereo even when lastMusic is not")
        var subFloorInput = music96
        subFloorInput.sampleRate = 0
        #expect(CaptureChrome.fmt(loopbackHz: 7_999, input: subFloorInput, lastMusic: music16, kind: .int24) == nil, "present sub-floor input must not fall through to lastMusic")
        var nanInput = music96
        nanInput.sampleRate = .nan
        #expect(CaptureChrome.fmt(input: nanInput, lastMusic: music16, kind: .int24) == nil, "present NaN input must not fall through to lastMusic")
        var justUnderFloor = music96
        justUnderFloor.sampleRate = 7_999.9
        #expect(CaptureChrome.fmt(tapHz: .nan, loopbackHz: -.infinity, input: justUnderFloor, lastMusic: music16, kind: .int16) == nil, "present 7999.9 input is first-match, then the 44.1 kHz floor")
        let wideFallback = CaptureChrome.fmt(tapHz: StreamFormat.cdRate, lastMusic: StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 32, channels: 2))
        #expect(wideFallback?.bitDepth == 24, "TAP card never shows 32")
        #expect(CaptureChrome.fmt(tapHz: 8_000, loopbackHz: 96_000, input: music16, lastMusic: music16, kind: .int16)?.sampleRate == 96_000, "8 kHz TAP is not a clock; loopback wins")
    }

    @Test func audioFormatDepthIsVoteNotHopNativeBeforeConfirm() {
        let music16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let fmt = CaptureChrome.fmt(tapHz: StreamFormat.cdRate, input: music16, lastMusic: music16, kind: .int24)
        #expect(fmt?.bitDepth == 24, "INT24 chrome before slidingOn is 24 on the TAP card")
        let bits = CaptureChrome.nativeBits(kind: .int24, confirmed: false, modified: false, musicBits: 16)
        #expect(bits == 16, "packed hop native stays 16 until confirm")
        #expect(fmt?.bitDepth != bits)
    }

    @Test func nativeBitsWrapsPackedPipeEveryKindConfirmModifiedAndMusicBits() {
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
                        #expect(got == want, "\(kind) conf=\(confirmed) mod=\(modified) music=\(music)")
                        #expect(got == 16 || got == 24, "TAP native is 16/24, got \(got)")
                    }
                }
            }
        }
        var snap = CaptureChrome.default
        snap.payloadKind = .int16
        snap.depthConfirmed = false
        #expect(snap.nativeBits == 16)
        snap.payloadKind = .int24
        snap.slidingOn = true
        snap.depthConfirmed = true
        #expect(snap.nativeBits == 24)
    }

    @Test func rateLabelClockFloorThenAudioFormatFallback() {
        let fmt = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        #expect(CaptureChrome.rateLabel(clockHz: StreamFormat.cdRate, audioFormat: fmt) == StreamFormat.rateLabel(for: StreamFormat.cdRate))
        #expect(CaptureChrome.rateLabel(clockHz: 8_000, audioFormat: fmt) == fmt.rateLabel, "8 kHz clock falls through to the audio format")
        #expect(CaptureChrome.rateLabel(clockHz: 32_000, audioFormat: fmt) == fmt.rateLabel)
        #expect(CaptureChrome.rateLabel(clockHz: 7_999, audioFormat: fmt) == fmt.rateLabel)
        #expect(CaptureChrome.rateLabel(clockHz: 7_999.9, audioFormat: fmt) == fmt.rateLabel)
        #expect(CaptureChrome.rateLabel(clockHz: 0, audioFormat: fmt) == fmt.rateLabel)
        #expect(CaptureChrome.rateLabel(clockHz: .nan, audioFormat: fmt) == fmt.rateLabel)
        #expect(CaptureChrome.rateLabel(clockHz: -.infinity, audioFormat: fmt) == fmt.rateLabel)
        #expect(CaptureChrome.rateLabel(clockHz: 0, audioFormat: nil) == nil)
        #expect(CaptureChrome.rateLabel(clockHz: .nan, audioFormat: nil) == nil)
        #expect(CaptureChrome.rateLabel(clockHz: -.infinity, audioFormat: nil) == nil)
        #expect(CaptureChrome.rateLabel(clockHz: .infinity, audioFormat: nil) == StreamFormat.rateLabel(for: .infinity))
        var snap = CaptureChrome.default
        snap.clockHz = StreamFormat.dvdRate
        snap.tapSampleRate = StreamFormat.dvdRate
        #expect(snap.rateLabel == "48 kHz")
        snap.clockHz = 0
        snap.tapSampleRate = 96_000
        #expect(snap.rateLabel == snap.audioFormat?.rateLabel)
    }

    @Test func identifiedWidthSilentModifiedAndNative() {
        for modified in [false, true] {
            for bits in [Int.min, 0, 16, 24, 32, Int.max] {
                let got = CaptureChrome.identifiedWidth(modified: modified, nativeBits: bits)
                #expect(got == HopWidth.tapIdentified(modified: modified, nativeBits: bits))
                if modified {
                    #expect(got == .unknown, "modified names no bit width")
                } else {
                    #expect(got == HopWidth.native(bits))
                }
            }
        }
        var snap = CaptureChrome.default
        snap.silent = true
        snap.payloadKind = .int24
        snap.depthConfirmed = true
        #expect(snap.identifiedWidth == .int24, "silent int24 stays int24")
        snap.silent = false
        snap.modified24 = true
        #expect(snap.identifiedWidth == .unknown)
        snap.modified24 = false
        snap.payloadKind = .int16
        #expect(snap.identifiedWidth == .int16)
    }

    @Test func startStraightInWhenLockedPreservesLiveBitPerfect() {
        var snap = CaptureChrome.default
        snap.streaming = true
        snap.gridPhase = .playing
        snap.huntCadence = .inactive
        snap.slidingOn = true
        snap.reclockPhase = .ready
        snap.holdCause = .none
        #expect(snap.qualityLabel == "bit-perfect", "locked straight-in must not force cadence chrome")
        #expect(snap.showsBitPerfect)
        #expect(snap.qualityTone == .green)
        #expect(MixHuntChrome.huntCadenceHop(
            TapHopChromeSnapshot(
                huntCadence: .inactive,
                streaming: true,
                gridPhase: .playing,
                silent: false,
                slidingOn: true,
                slidingOff: false,
                slidingBuilding: false
            )
        ) == nil)
    }

    @Test func mayPaintSlidingHopQualityEveryBranch() {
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
            #expect(MixHuntChrome.mayPaintSlidingHopQuality(
                huntCadence: cadence,
                streaming: streaming,
                gridPhase: phase
            ) == expected, "\(label)")
        }
    }

    @Test func matchingLeftoverSnapshotAllowsGreen() throws {
        let cadencePending = MixHuntCadenceSnapshot(huntActive: true, cadenceReady: false)
        var snap = CaptureChrome.default
        snap.tapSampleRate = StreamFormat.cdRate
        snap.clockHz = StreamFormat.cdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try #require(snap.inputFormat)
        snap.payloadKind = .int24
        snap.slidingOn = true
        snap.depthConfirmed = true
        snap.stateKind = .running
        snap.streaming = true
        snap.gridPhase = .hunting
        snap.huntCadence = cadencePending
        snap.reclockPhase = .matching
        snap.tapAllowed = true
        #expect(snap.huntLabel == "Matching")
        #expect(snap.status == "Matching")
        #expect(snap.statusTone(pipeBitPerfect: true) == .green)
        #expect(!(snap.showsBitPerfect), "Matching hop waits on cadence, not stale slidingOn")
        #expect(snap.qualityLabel == "proving")
        #expect(snap.qualityTone == .secondary)
    }
}

extension CaptureChromeTests {
    @Test func rateMatchEveryNilFloorMatchSrcAndMutatedMismatch() {
        #expect(CaptureChrome.rateMatch(nil, nil) == nil)
        #expect(CaptureChrome.rateMatch(StreamFormat.fallback, nil) == nil)
        #expect(CaptureChrome.rateMatch(nil, StreamFormat.fallback) == nil)
        let a = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let b = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        #expect(CaptureChrome.rateMatch(a, b) == .match, "depth is not Match")
        let c = StreamFormat(sampleRate: 96_000, bitDepth: 16, channels: 2)
        #expect(CaptureChrome.rateMatch(a, c) == .src)
        var low = StreamFormat.fallback
        low.sampleRate = 0
        #expect(CaptureChrome.rateMatch(a, low) == .mismatch)
        #expect(CaptureChrome.rateMatch(low, a) == .mismatch)
        var nan = StreamFormat.fallback
        nan.sampleRate = .nan
        #expect(CaptureChrome.rateMatch(a, nan) == .mismatch)
        var floor = StreamFormat.fallback
        floor.sampleRate = 7_999
        #expect(CaptureChrome.rateMatch(a, floor) == .mismatch)
        var eight = StreamFormat.fallback
        eight.sampleRate = 8_000
        #expect(CaptureChrome.rateMatch(a, eight) == .mismatch, "8 kHz is not a live Source clock")
        #expect(CaptureChrome.rateMatch(eight, eight) == .match, "equal sub-floor rates still agree")
        var inf = StreamFormat.fallback
        inf.sampleRate = .infinity
        #expect(CaptureChrome.rateMatch(a, inf) == .src)
        for kind in CaptureChrome.Match.allCases {
            #expect(CaptureChrome.Match(rawValue: kind.rawValue) == kind)
        }
    }

    @Test func matchRowIdleFailedWarningRateAndMismatch() {
        let music = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let tap = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let src = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        for kind in CaptureChrome.StateKind.allCases {
            for source in [false, true] {
                for known in [false, true] {
                    let idle = CaptureChrome.match(kind, musicSource: source, known: known, warn: "SRC warning", music: music, tap: tap)
                    if kind == .idle || kind == .failed {
                        if source, known {
                            #expect(idle == "Track known — Source idle")
                        } else {
                            #expect(idle == "Waiting for Music")
                        }
                    }
                }
            }
        }
        #expect(CaptureChrome.match(.running, warn: "hog 48", music: music, tap: tap) == "hog 48")
        #expect(CaptureChrome.match(.switching, known: false, warn: "hog 48", music: music, tap: tap) == "hog 48", "warning beats rate match while rebuilding")
        #expect(CaptureChrome.match(.running, known: false, warn: "", music: music, tap: tap) == "", "empty warning is still a warning")
        #expect(CaptureChrome.match(.running, known: false, music: music, tap: tap) == "Rate match · \(tap.rateLabel)")
        #expect(CaptureChrome.match(.switching, known: false, music: music, tap: src) == "Resampled · Music \(music.rateLabel) → Source \(src.rateLabel)")
        #expect(CaptureChrome.match(.running, known: false, tap: tap) == "—")
        #expect(CaptureChrome.match(.running, known: false, music: music) == "—")
        var low = StreamFormat.fallback
        low.sampleRate = 0
        #expect(CaptureChrome.match(.running, known: false, music: music, tap: low) == "Mismatch")
        var snap = CaptureChrome.default
        snap.stateKind = .idle
        snap.musicSource = true
        snap.musicTrackKnown = true
        #expect(snap.matchRow == "Track known — Source idle")
        snap.musicSource = false
        #expect(snap.matchRow == "Waiting for Music")
        snap.stateKind = .running
        snap.tapSampleRate = StreamFormat.cdRate
        snap.inputFormat = music
        #expect(snap.match == .match)
    }

    @Test func instanceMatchUsesAudioFormatNotRawTapIOOnProcessTap() throws {
        var snap = CaptureChrome.default
        snap.usesLoopback = false
        snap.stateKind = .running
        snap.tapSampleRate = StreamFormat.dvdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try #require(snap.inputFormat)
        #expect(snap.match == .src)
        #expect(snap.matchRow.hasPrefix("Resampled"))
    }

    @Test func defaultSnapshotIsIdleWaitingChrome() {
        var snap = CaptureChrome.default
        snap.musicPlaying = true
        #expect(snap.qualityLabel == "no data")
        #expect(snap.status == "Waiting for Music")
        #expect(snap.matchRow == "Waiting for Music")
        #expect(snap.match == nil)
        #expect(snap.huntLabel == nil)
        #expect(snap.qualityTone == .secondary)
        #expect(snap.statusTone(pipeBitPerfect: true) == .gray)
        #expect(snap.identifiedWidth == .int16)
        #expect(snap.nativeBits == 16)
        #expect(snap.audioFormat == StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2))
        #expect(snap.rateLabel == "44.1 kHz")
        #expect(!(snap.showsBitPerfect))
        #expect(snap.qualityHelp(handoff24: false) == "No Source PCM callbacks arriving.")
    }

    @Test func liveOnGridInt24Snapshot() throws {
        var snap = CaptureChrome.default
        snap.tapSampleRate = StreamFormat.cdRate
        snap.clockHz = StreamFormat.cdRate
        snap.inputFormat = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        snap.lastMusicFormat = try #require(snap.inputFormat)
        snap.payloadKind = .int24
        snap.slidingOn = true
        snap.depthConfirmed = true
        snap.stateKind = .running
        snap.streaming = true
        snap.musicPlaying = true
        snap.gridPhase = .playing
        snap.reclockPhase = .ready
        snap.tapAllowed = true
        #expect(snap.qualityLabel == "bit-perfect")
        #expect(snap.audioFormat?.bitDepth == 24)
        #expect(snap.nativeBits == 24)
        #expect(snap.identifiedWidth == .int24)
        #expect(snap.rateLabel == "44.1 kHz")
        #expect(snap.status == "Ingest on")
        #expect(snap.statusTone(pipeBitPerfect: true) == .green)
        #expect(snap.match == .match)
        #expect(snap.qualityHelp(handoff24: false) == "Bit-perfect on-grid. Pack raw i24.")
        #expect(snap.showsBitPerfect)
    }
}
