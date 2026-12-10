@testable import Quantap
import XCTest

extension CaptureChromeTests {
    func testTapPCMTraceWaitingResolveSplitsPauseFromZerosAndCoversCaptureState() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        XCTAssertEqual(TapPCMTraceWaiting.resolve(tapSilent: true, musicPlaying: false, state: .running(fmt)), .paused)
        XCTAssertEqual(TapPCMTraceWaiting.resolve(tapSilent: true, musicPlaying: true, state: .running(fmt)), .tapZeros)
        XCTAssertEqual(
            TapPCMTraceWaiting.resolve(tapSilent: true, musicPlaying: true, state: .idle),
            .tapZeros,
            "silence wins over capture state"
        )
        XCTAssertEqual(TapPCMTraceWaiting.resolve(tapSilent: false, musicPlaying: true, state: .running(fmt)), .waitingPCM)
        XCTAssertEqual(
            TapPCMTraceWaiting.resolve(
                tapSilent: false,
                musicPlaying: false,
                state: .switching(from: fmt, to: fmt)
            ),
            .waitingPCM
        )
        XCTAssertEqual(TapPCMTraceWaiting.resolve(tapSilent: false, musicPlaying: false, state: .failed("x")), .sourceFailed)
        XCTAssertEqual(TapPCMTraceWaiting.resolve(tapSilent: false, musicPlaying: false, state: .idle), .sourceNotInstalled)
        XCTAssertEqual(
            TapPCMTraceWaiting.line(
                tapSilent: false,
                musicPlaying: false,
                state: .failed("no PCM")
            ),
            "Source failed — no PCM"
        )
        XCTAssertEqual(TapPCMTraceWaiting.line(tapSilent: true, musicPlaying: false, state: .idle), TapPCMTraceWaiting.paused.line())
        XCTAssertEqual(
            TapPCMTraceWaiting.line(tapSilent: true, musicPlaying: true, state: .running(fmt)),
            TapPCMTraceWaiting.tapZeros.line()
        )
        for silent in [false, true] {
            for playing in [false, true] {
                for state in [
                    CaptureState.idle,
                    .running(fmt),
                    .switching(from: fmt, to: fmt),
                    .failed("err"),
                ] {
                    let got = TapPCMTraceWaiting.resolve(tapSilent: silent, musicPlaying: playing, state: state)
                    XCTAssertTrue(TapPCMTraceWaiting.allCases.contains(got), "\(silent) \(playing) \(state)")
                    let line = TapPCMTraceWaiting.line(tapSilent: silent, musicPlaying: playing, state: state)
                    XCTAssertEqual(line, got.line(failedMessage: {
                        if case .failed(let message) = state { return message }
                        return ""
                    }()))
                }
            }
        }
    }

    func testLocalDACHoldCauseUserChromeSaysSourceNotTap() {
        XCTAssertEqual(LocalDACHoldCause.allCases, [.none, .mixHuntWait, .startHog, .waitExpired, .keepProve])
        for cause in LocalDACHoldCause.allCases {
            if let help = cause.qualityHelp {
                XCTAssertTrue(help.contains("Source"), "\(cause): \(help)")
                XCTAssertFalse(help.contains("TAP IO"), "\(cause): \(help)")
                XCTAssertFalse(help.contains("TAP container"), "\(cause): \(help)")
            }
            if cause.isHolding {
                let menuOk = cause.menuBarLabel.contains("Source")
                    || cause == .keepProve
                XCTAssertTrue(menuOk, "\(cause): \(cause.menuBarLabel)")
                let playOk = cause.playReason.contains("Source")
                    || cause == .keepProve
                XCTAssertTrue(playOk, "\(cause): \(cause.playReason)")
                XCTAssertFalse(cause.menuBarLabel.contains("TAP"), "\(cause)")
                XCTAssertFalse(cause.playReason.contains("TAP"), "\(cause)")
            }
        }
        XCTAssertEqual(
            LocalDACHoldCause.mixHuntWait.qualityHelp,
            "Local DAC muted — waiting for Source clock to match the file. Mix Get is not Source IO."
        )
        XCTAssertEqual(
            LocalDACHoldCause.startHog.qualityHelp,
            "Local DAC muted — Source still settling after Start. Mix Get is not Source IO."
        )
        XCTAssertEqual(
            LocalDACHoldCause.waitExpired.qualityHelp,
            "Local DAC stayed muted — Source never matched this hop. Stop/Start ingest or skip the track."
        )
        XCTAssertEqual(
            LocalDACHoldCause.keepProve.qualityHelp,
            "Local DAC muted — proving next track still matches the locked Source rate. Wrong rate never reaches the DAC."
        )
    }

    func testLaunchWhilePlayingBeforePlayerInfoIsNotSilent() {
        let coordinator = FormatCoordinator()
        XCTAssertFalse(coordinator.isPlaying, "default before any notify")
        XCTAssertNil(coordinator.notifiedPlaying)
        XCTAssertTrue(coordinator.chromePlaying(tapMusicIO: true))
        XCTAssertFalse(coordinator.chromePlaying(tapMusicIO: false))

        for phase in [GridSessionPhase.playing, .handingOff, .idle] {
            for streaming in [true, false] {
                for gridOff in [true, false] {
                    var snap = CaptureChrome.default
                    snap.musicSource = true
                    snap.streaming = streaming
                    snap.gridPhase = phase
                    snap.silent = false
                    snap.slidingOn = false
                    snap.slidingOff = gridOff
                    snap.slidingBuilding = !gridOff
                    snap.musicPlaying = coordinator.chromePlaying(tapMusicIO: true)
                    let ctx = "\(phase) streaming=\(streaming) gridOff=\(gridOff)"
                    XCTAssertNotEqual(snap.qualityLabel, "paused", ctx)
                    XCTAssertNotEqual(snap.qualityHelp(handoff24: false), TapPCMTraceWaiting.paused.line(), ctx)

                    let paused = FormatCoordinator()
                    paused.applyPlayback(false)
                    XCTAssertEqual(paused.notifiedPlaying, false)
                    snap.musicPlaying = paused.chromePlaying(tapMusicIO: true)
                    XCTAssertFalse(snap.musicPlaying, "notify owns playing: \(ctx)")
                    XCTAssertEqual(snap.qualityLabel, "paused", "paused hold: \(ctx)")

                    let playing = FormatCoordinator()
                    playing.applyPlayback(true)
                    XCTAssertTrue(playing.chromePlaying(tapMusicIO: false), ctx)
                }
            }
        }
    }

    /// bit-exact, no cause, nothing about Music.
    func assertScrubProveHelpNamesNoCause(_ help: String, _ ctx: String) {
        for term in ["bit-perfect", "bit-exact", "lossy", "resampl", "Music", "AAC", "because", "seek", "since"] {
            XCTAssertFalse(help.localizedCaseInsensitiveContains(term), "\(ctx): \(term)")
        }
    }

    func testLockedSlidingOffIsNotCadenceAfterScrubSettle() {
        for phase in [GridSessionPhase.playing, .handingOff] {
            var snap = CaptureChrome.default
            snap.streaming = true
            snap.gridPhase = phase
            snap.musicPlaying = true
            snap.scrubProving = true
            snap.slidingOn = false
            snap.slidingOff = true
            XCTAssertEqual(snap.qualityLabel, "proving", "\(phase) scrub")
            snap.scrubProving = false
            XCTAssertEqual(snap.qualityLabel, "off-grid", "\(phase) post-settle slidingOff paints off-grid data")
            snap.slidingOff = false
            snap.slidingOn = true
            XCTAssertEqual(snap.qualityLabel, "bit-perfect", "\(phase) clean")
        }
        // Unlocked / hunting also paints off-grid on slidingOff (cadence moved to IOProc row).
        var hunt = CaptureChrome.default
        hunt.streaming = true
        hunt.gridPhase = .hunting
        hunt.musicPlaying = true
        hunt.slidingOff = true
        XCTAssertEqual(hunt.qualityLabel, "off-grid")
    }

    /// soft-join does not set scrubProving.
    func testScrubProveUnreleasedIsNotBitPerfectOrLocked() {
        for kind in TapPayloadKind.allCases {
            for phase in [GridSessionPhase.playing, .handingOff] {
                var snap = CaptureChrome.default
                snap.streaming = true
                snap.gridPhase = phase
                snap.musicPlaying = true
                snap.payloadKind = kind
                snap.depthConfirmed = true
                snap.slidingOn = true
                let ctx = "\(kind) \(phase)"
                XCTAssertEqual(snap.qualityLabel, kind.cleanHopWord, "released control: \(ctx)")

                snap.scrubProving = true
                XCTAssertFalse(snap.showsBitPerfect, ctx)
                XCTAssertEqual(snap.qualityLabel, "proving", ctx)
                XCTAssertEqual(snap.qualityTone, .secondary, ctx)
                let provingHelp = snap.qualityHelp(handoff24: false)
                XCTAssertEqual(provingHelp, IOProcAllowance.provingMark(), ctx)
                assertScrubProveHelpNamesNoCause(provingHelp, ctx)
                XCTAssertNotEqual(
                    MenuBarStatus.grid(
                        streaming: true,
                        holdCause: .none,
                        silent: false,
                        modified24: false,
                        slidingOn: true,
                        scrubProving: true
                    ),
                    .bitPerfect,
                    ctx
                )

                snap.slidingOn = false
                snap.slidingOff = true
                XCTAssertFalse(snap.showsBitPerfect, ctx)
                XCTAssertEqual(snap.qualityLabel, "proving", ctx)
                XCTAssertNotEqual(snap.qualityLabel, "Source off-grid", ctx)
                assertScrubProveHelpNamesNoCause(snap.qualityLabel, ctx)
                let offGridHelp = snap.qualityHelp(handoff24: false)
                XCTAssertEqual(offGridHelp, IOProcAllowance.provingMark(), ctx)
                assertScrubProveHelpNamesNoCause(offGridHelp, ctx)
            }
        }
    }

    /// prove is mutually exclusive (tapHasGridLock).
    func testHuntGridOffWithMusicLiveSaysSourceOffGridNoCause() {
        var step = QuantapGridHuntDecision()
        step.action = Int32(quantapGridHuntActionStep)
        step.why = Int32(quantapGridHuntWhyGridOff)
        step.musicIO = 1
        XCTAssertTrue(MixHuntCadenceSnapshot.gridOffMusicLive(step))
        var wait = step
        wait.action = Int32(quantapGridHuntActionWait)
        XCTAssertTrue(MixHuntCadenceSnapshot.gridOffMusicLive(wait))
        var idle = step
        idle.musicIO = 0
        XCTAssertFalse(MixHuntCadenceSnapshot.gridOffMusicLive(idle), "musicIO off")
        var wrongHz = step
        wrongHz.why = Int32(quantapGridHuntWhyWrongHz)
        XCTAssertFalse(MixHuntCadenceSnapshot.gridOffMusicLive(wrongHz), "not gridOff")
        XCTAssertFalse(MixHuntCadenceSnapshot.inactive.gridOffMusicLive)

        let forbidden = ["lossy", "resampl", "Music", "AAC", "SRC", "Atmos",
                         "crossfade", "because", ":", "bit-perfect", "bit-exact"]
        func assertOffGridHelp(_ help: String, _ ctx: String) {
            XCTAssertEqual(help, "Source off-grid", ctx)
            for cause in forbidden {
                XCTAssertFalse(help.localizedCaseInsensitiveContains(cause), "\(ctx) names a cause or product term: \(cause)")
            }
        }

        // Hunting / Park (phase hunting, huntActive — Park is hunting+armed).
        var hunt = CaptureChrome.default
        hunt.streaming = true
        hunt.gridPhase = .hunting
        hunt.musicPlaying = true
        hunt.slidingOff = true
        hunt.huntCadence = MixHuntCadenceSnapshot(
            huntActive: true,
            cadenceReady: false,
            gridOffMusicLive: true
        )
        assertOffGridHelp(hunt.qualityHelp(handoff24: false), "hunting/Park")
        XCTAssertEqual(hunt.qualityLabel, "off-grid", "hop label shows off-grid data")
        hunt.slidingOff = false
        hunt.huntCadence.gridOffMusicLive = false
        XCTAssertTrue(hunt.qualityHelp(handoff24: false).hasPrefix("Cadence at the hunt candidate"), "clean hunting keeps prove hover")

        // Held: huntActive false (cadence hop hunting-only), but armed C++
        var held = CaptureChrome.default
        held.streaming = true
        held.gridPhase = .held
        held.musicPlaying = true
        held.slidingOff = true
        held.huntCadence = MixHuntCadenceSnapshot(
            huntActive: false,
            cadenceReady: false,
            gridOffMusicLive: true
        )
        assertOffGridHelp(held.qualityHelp(handoff24: false), "Held")
        held.huntCadence.gridOffMusicLive = false
        XCTAssertNotEqual(held.qualityHelp(handoff24: false), "Source off-grid", "Held clean")

        var locked = CaptureChrome.default
        locked.streaming = true
        locked.gridPhase = .playing
        locked.musicPlaying = true
        locked.slidingOff = true
        locked.scrubProving = true
        locked.huntCadence = MixHuntCadenceSnapshot(
            huntActive: false,
            cadenceReady: false,
            gridOffMusicLive: true
        )
        let lockedHelp = locked.qualityHelp(handoff24: false)
        XCTAssertNotEqual(lockedHelp, "Source off-grid", "locked prefers scrub-prove")
        XCTAssertEqual(
            lockedHelp,
            IOProcAllowance.provingMark(),
            "locked scrub seek-hold keeps scrub-allowance hover, not Source off-grid"
        )
    }

    func testDSPHandoffCardLabelMatchesHopLane() {
        XCTAssertEqual(HopLaneID.dspOut.hoverTitle, "Handoff")
        XCTAssertEqual(DSPOutputDepth.cardLabel, HopLaneID.dspOut.hoverTitle)
        XCTAssertNotEqual(DSPOutputDepth.cardLabel, "Out")
    }

    func testTapPCMTraceWaitingCaseIterableAndLines() {
        XCTAssertEqual(TapPCMTraceWaiting.allCases, [.paused, .tapZeros, .waitingPCM, .sourceFailed, .sourceNotInstalled])
        for kind in TapPCMTraceWaiting.allCases {
            let line = kind.line()
            XCTAssertFalse(line.isEmpty, "\(kind)")
            XCTAssertFalse(line.contains("pause / zeros"), "\(kind)")
        }
        XCTAssertEqual(TapPCMTraceWaiting.paused.line(), "Source paused — play Music")
        XCTAssertEqual(TapPCMTraceWaiting.tapZeros.line(), "Source silent (digital zeros) — Music is playing with digital-zero PCM")
        XCTAssertEqual(TapPCMTraceWaiting.sourceFailed.line(failedMessage: "  boom  "), "Source failed — boom")
    }
}
