@testable import Quantap
import Testing

extension CaptureChromeTests {
    @Test func tapPCMTraceWaitingResolveSplitsPauseFromZerosAndCoversCaptureState() {
        let fmt = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        #expect(TapPCMTraceWaiting.resolve(tapSilent: true, musicPlaying: false, state: .running(fmt)) == .paused)
        #expect(TapPCMTraceWaiting.resolve(tapSilent: true, musicPlaying: true, state: .running(fmt)) == .tapZeros)
        #expect(TapPCMTraceWaiting.resolve(tapSilent: true, musicPlaying: true, state: .idle) == .tapZeros, "silence wins over capture state")
        #expect(TapPCMTraceWaiting.resolve(tapSilent: false, musicPlaying: true, state: .running(fmt)) == .waitingPCM)
        #expect(TapPCMTraceWaiting.resolve(
            tapSilent: false,
            musicPlaying: false,
            state: .switching(from: fmt, to: fmt)
        ) == .waitingPCM)
        #expect(TapPCMTraceWaiting.resolve(tapSilent: false, musicPlaying: false, state: .failed("x")) == .sourceFailed)
        #expect(TapPCMTraceWaiting.resolve(tapSilent: false, musicPlaying: false, state: .idle) == .sourceNotInstalled)
        #expect(TapPCMTraceWaiting.line(
            tapSilent: false,
            musicPlaying: false,
            state: .failed("no PCM")
        ) == "Source failed — no PCM")
        #expect(TapPCMTraceWaiting.line(tapSilent: true, musicPlaying: false, state: .idle) == TapPCMTraceWaiting.paused.line())
        #expect(TapPCMTraceWaiting.line(tapSilent: true, musicPlaying: true, state: .running(fmt)) == TapPCMTraceWaiting.tapZeros.line())
        for silent in [false, true] {
            for playing in [false, true] {
                for state in [
                    CaptureState.idle,
                    .running(fmt),
                    .switching(from: fmt, to: fmt),
                    .failed("err"),
                ] {
                    let got = TapPCMTraceWaiting.resolve(tapSilent: silent, musicPlaying: playing, state: state)
                    #expect(TapPCMTraceWaiting.allCases.contains(got), "\(silent) \(playing) \(state)")
                    let line = TapPCMTraceWaiting.line(tapSilent: silent, musicPlaying: playing, state: state)
                    #expect(line == got.line(failedMessage: {
                        if case .failed(let message) = state { return message }
                        return ""
                    }()))
                }
            }
        }
    }

    @Test func localDACHoldCauseUserChromeSaysSourceNotTap() {
        #expect(LocalDACHoldCause.allCases == [.none, .mixHuntWait, .startHog, .waitExpired, .keepProve])
        for cause in LocalDACHoldCause.allCases {
            if let help = cause.qualityHelp {
                #expect(help.contains("Source"), "\(cause): \(help)")
                #expect(!(help.contains("TAP IO")), "\(cause): \(help)")
                #expect(!(help.contains("TAP container")), "\(cause): \(help)")
            }
            if cause.isHolding {
                let menuOk = cause.menuBarLabel.contains("Source")
                    || cause == .keepProve
                #expect(menuOk, "\(cause): \(cause.menuBarLabel)")
                let playOk = cause.playReason.contains("Source")
                    || cause == .keepProve
                #expect(playOk, "\(cause): \(cause.playReason)")
                #expect(!(cause.menuBarLabel.contains("TAP")), "\(cause)")
                #expect(!(cause.playReason.contains("TAP")), "\(cause)")
            }
        }
        #expect(LocalDACHoldCause.mixHuntWait.qualityHelp == "Local DAC muted — waiting for Source clock to match the file. Mix Get is not Source IO.")
        #expect(LocalDACHoldCause.startHog.qualityHelp == "Local DAC muted — Source still settling after Start. Mix Get is not Source IO.")
        #expect(LocalDACHoldCause.waitExpired.qualityHelp == "Local DAC stayed muted — Source never matched this hop. Stop/Start ingest or skip the track.")
        #expect(LocalDACHoldCause.keepProve.qualityHelp == "Local DAC muted — proving next track still matches the locked Source rate. Wrong rate never reaches the DAC.")
    }

    @Test func launchWhilePlayingBeforePlayerInfoIsNotSilent() {
        let coordinator = FormatCoordinator()
        #expect(!(coordinator.isPlaying), "default before any notify")
        #expect(coordinator.notifiedPlaying == nil)
        #expect(coordinator.chromePlaying(tapMusicIO: true))
        #expect(!(coordinator.chromePlaying(tapMusicIO: false)))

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
                    #expect(snap.qualityLabel != "paused", "\(ctx)")
                    #expect(snap.qualityHelp(handoff24: false) != TapPCMTraceWaiting.paused.line(), "\(ctx)")

                    let paused = FormatCoordinator()
                    paused.applyPlayback(false)
                    #expect(paused.notifiedPlaying == false)
                    snap.musicPlaying = paused.chromePlaying(tapMusicIO: true)
                    #expect(!(snap.musicPlaying), "notify owns playing: \(ctx)")
                    #expect(snap.qualityLabel == "paused", "paused hold: \(ctx)")

                    let playing = FormatCoordinator()
                    playing.applyPlayback(true)
                    #expect(playing.chromePlaying(tapMusicIO: false), "\(ctx)")
                }
            }
        }
    }

    /// bit-exact, no cause, nothing about Music.
    func assertScrubProveHelpNamesNoCause(_ help: String, _ ctx: String) {
        for term in ["bit-perfect", "bit-exact", "lossy", "resampl", "Music", "AAC", "because", "seek", "since"] {
            #expect(!(help.localizedCaseInsensitiveContains(term)), "\(ctx): \(term)")
        }
    }

    @Test func lockedSlidingOffIsNotCadenceAfterScrubSettle() {
        for phase in [GridSessionPhase.playing, .handingOff] {
            var snap = CaptureChrome.default
            snap.streaming = true
            snap.gridPhase = phase
            snap.musicPlaying = true
            snap.scrubProving = true
            snap.slidingOn = false
            snap.slidingOff = true
            #expect(snap.qualityLabel == "proving", "\(phase) scrub")
            snap.scrubProving = false
            #expect(snap.qualityLabel == "bit-perfect", "\(phase) locked scrub allowance stays bit-perfect while ScrubWitnessDot marks it")
            #expect(snap.qualityTone == .green)
            snap.slidingOff = false
            snap.slidingOn = true
            #expect(snap.qualityLabel == "bit-perfect", "\(phase) clean")
        }
        // Unlocked / hunting also paints off-grid on slidingOff (cadence moved to IOProc row).
        var hunt = CaptureChrome.default
        hunt.streaming = true
        hunt.gridPhase = .hunting
        hunt.musicPlaying = true
        hunt.slidingOff = true
        #expect(hunt.qualityLabel == "off-grid")
    }

    /// soft-join does not set scrubProving.
    @Test func scrubProveUnreleasedIsNotBitPerfectOrLocked() {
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
                #expect(snap.qualityLabel == kind.cleanHopWord, "released control: \(ctx)")

                snap.scrubProving = true
                #expect(!(snap.showsBitPerfect), "\(ctx)")
                #expect(snap.qualityLabel == "proving", "\(ctx)")
                #expect(snap.qualityTone == .secondary, "\(ctx)")
                let provingHelp = snap.qualityHelp(handoff24: false)
                #expect(provingHelp == IOProcAllowance.provingMark(), "\(ctx)")
                assertScrubProveHelpNamesNoCause(provingHelp, ctx)
                #expect(MenuBarStatus.grid(
                    streaming: true,
                    holdCause: .none,
                    silent: false,
                    modified24: false,
                    slidingOn: true,
                    scrubProving: true
                ) != .bitPerfect, "\(ctx)")

                snap.slidingOn = false
                snap.slidingOff = true
                #expect(!(snap.showsBitPerfect), "\(ctx)")
                #expect(snap.qualityLabel == "proving", "\(ctx)")
                #expect(snap.qualityLabel != "Source off-grid", "\(ctx)")
                assertScrubProveHelpNamesNoCause(snap.qualityLabel, ctx)
                let offGridHelp = snap.qualityHelp(handoff24: false)
                #expect(offGridHelp == IOProcAllowance.provingMark(), "\(ctx)")
                assertScrubProveHelpNamesNoCause(offGridHelp, ctx)
            }
        }
    }

    /// prove is mutually exclusive (tapHasGridLock).
    @Test func huntGridOffWithMusicLiveSaysSourceOffGridNoCause() {
        var step = QuantapGridHuntDecision()
        step.action = Int32(quantapGridHuntActionStep)
        step.why = Int32(quantapGridHuntWhyGridOff)
        step.musicIO = 1
        #expect(MixHuntCadenceSnapshot.gridOffMusicLive(step))
        var wait = step
        wait.action = Int32(quantapGridHuntActionWait)
        #expect(MixHuntCadenceSnapshot.gridOffMusicLive(wait))
        var idle = step
        idle.musicIO = 0
        #expect(!(MixHuntCadenceSnapshot.gridOffMusicLive(idle)), "musicIO off")
        var wrongHz = step
        wrongHz.why = Int32(quantapGridHuntWhyWrongHz)
        #expect(!(MixHuntCadenceSnapshot.gridOffMusicLive(wrongHz)), "not gridOff")
        #expect(!(MixHuntCadenceSnapshot.inactive.gridOffMusicLive))

        let forbidden = ["lossy", "resampl", "Music", "AAC", "SRC", "Atmos",
                         "crossfade", "because", ":", "bit-perfect", "bit-exact"]
        func assertOffGridHelp(_ help: String, _ ctx: String) {
            #expect(help == "Source off-grid", "\(ctx)")
            for cause in forbidden {
                #expect(!(help.localizedCaseInsensitiveContains(cause)), "\(ctx) names a cause or product term: \(cause)")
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
        #expect(hunt.qualityLabel == "off-grid", "hop label shows off-grid data")
        hunt.slidingOff = false
        hunt.huntCadence.gridOffMusicLive = false
        #expect(hunt.qualityHelp(handoff24: false).hasPrefix("Cadence at the hunt candidate"), "clean hunting keeps prove hover")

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
        #expect(held.qualityHelp(handoff24: false) != "Source off-grid", "Held clean")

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
        #expect(lockedHelp != "Source off-grid", "locked prefers scrub-prove")
        #expect(lockedHelp == IOProcAllowance.provingMark(), "locked scrub seek-hold keeps scrub-allowance hover, not Source off-grid")
    }

    @Test func dSPHandoffCardLabelMatchesHopLane() {
        #expect(HopLaneID.dspOut.hoverTitle == "Handoff")
        #expect(DSPOutputDepth.cardLabel == HopLaneID.dspOut.hoverTitle)
        #expect(DSPOutputDepth.cardLabel != "Out")
    }

    @Test func tapPCMTraceWaitingCaseIterableAndLines() {
        #expect(TapPCMTraceWaiting.allCases == [.paused, .tapZeros, .waitingPCM, .sourceFailed, .sourceNotInstalled])
        for kind in TapPCMTraceWaiting.allCases {
            let line = kind.line()
            #expect(!(line.isEmpty), "\(kind)")
            #expect(!(line.contains("pause / zeros")), "\(kind)")
        }
        #expect(TapPCMTraceWaiting.paused.line() == "Source paused — play Music")
        #expect(TapPCMTraceWaiting.tapZeros.line() == "Source silent (digital zeros) — Music is playing with digital-zero PCM")
        #expect(TapPCMTraceWaiting.sourceFailed.line(failedMessage: "  boom  ") == "Source failed — boom")
    }
}
