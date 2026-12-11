import CoreAudio
@testable import Quantap
import Testing

/// Exhaustive policy / copy / WAV / hop / verdict coverage for Diagnostics
/// Bit tests Play. Pipeline E2E stays in `SyntheticTapPipelineTests`.
struct BitExactDiagnosticPolicyTests {
    @Test func clampedDurationCoversFiniteAndNonFinite() {
        #expect(EngineDiagnosticModeController.duration == 5)
        #expect(EngineDiagnosticModeController.durationRange == 5...10)
        #expect(EngineDiagnosticModeController.clampedDuration(5) == 5)
        #expect(EngineDiagnosticModeController.clampedDuration(10) == 10)
        #expect(EngineDiagnosticModeController.clampedDuration(8) == 8)
        #expect(EngineDiagnosticModeController.clampedDuration(1) == 5)
        #expect(EngineDiagnosticModeController.clampedDuration(-4) == 5)
        #expect(EngineDiagnosticModeController.clampedDuration(11) == 10)
        #expect(EngineDiagnosticModeController.clampedDuration(30) == 10)
        #expect(EngineDiagnosticModeController.clampedDuration(.nan) == 5)
        #expect(EngineDiagnosticModeController.clampedDuration(.infinity) == 5)
        #expect(EngineDiagnosticModeController.clampedDuration(-.infinity) == 5)
    }

    @Test func wAVPlayDurationIgnoresFileLengthExceptNonFinite() {
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 0.01) == EngineDiagnosticModeController.wavSafetyCap)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 1_000) == 120)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: .nan) == 5)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: .infinity) == 5)
        #expect(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: -.infinity) == 5)
    }

    @Test func lockDurationKeepsSafetyCapsAndRejectsNonPositive() {
        let snap = cleanSnapshot()
        #expect(EngineDiagnosticModeController.lock(from: snap).duration == 5)
        #expect(EngineDiagnosticModeController.lock(
            from: snap,
            duration: EngineDiagnosticModeController.syntheticSafetyCap
        ).duration == 30, "Play Quantap Test uses 30 s via lock duration, not clampedDuration’s 10 s ceiling")
        #expect(EngineDiagnosticModeController.lock(
            from: snap,
            duration: EngineDiagnosticModeController.wavSafetyCap
        ).duration == 120)
        #expect(EngineDiagnosticModeController.lock(from: snap, duration: 0).duration == 5)
        #expect(EngineDiagnosticModeController.lock(from: snap, duration: -1).duration == 5)
        #expect(EngineDiagnosticModeController.lock(from: snap, duration: .nan).duration == 5)
        #expect(EngineDiagnosticModeController.lock(from: snap, duration: .infinity).duration == 5)
    }

    @Test func lockForcesDSPOffFullScaleAndToneBypass() {
        let noisy = EngineDiagnosticSnapshot(
            dspEnabled: true,
            dspABBypass: true,
            toneABBypass: false,
            toneShaping: true,
            outputVolume: 0.4,
            allowAboveSafety: false,
            outputMuted: true,
            always24BitPipe: true,
            always32BitPipe: false
        )
        let lock = EngineDiagnosticModeController.lock(from: noisy, duration: 30)
        #expect(!(lock.dspEnabled))
        #expect(!(lock.dspABBypass))
        #expect(lock.toneABBypass)
        #expect(lock.outputVolume == EngineDiagnosticModeController.fullScaleVolume)
        #expect(lock.allowAboveSafety)
        #expect(!(lock.outputMuted))
        #expect(lock.duration == 30)

        let alreadyBypassed = EngineDiagnosticSnapshot(
            dspEnabled: false,
            dspABBypass: false,
            toneABBypass: true,
            toneShaping: false,
            outputVolume: 1,
            allowAboveSafety: true,
            outputMuted: false,
            always24BitPipe: false,
            always32BitPipe: false
        )
        #expect(EngineDiagnosticModeController.lock(from: alreadyBypassed).toneABBypass)

        let quiet = cleanSnapshot()
        #expect(!(EngineDiagnosticModeController.lock(from: quiet).toneABBypass))
        #expect(quiet == cleanSnapshot())
        #expect(lock == EngineDiagnosticModeController.lock(from: noisy, duration: 30))
    }

    @Test func packedPipeAndVolumeNeedFlags() {
        #expect(!(EngineDiagnosticModeController.needsPackedPipeRebuild(from: cleanSnapshot())))
        #expect(!(EngineDiagnosticModeController.needsDSPKernelRebuild(from: cleanSnapshot())))
        #expect(!(EngineDiagnosticModeController.volumeNeedsFullScale(from: cleanSnapshot())))

        var muted = cleanSnapshot()
        muted.outputMuted = true
        #expect(EngineDiagnosticModeController.volumeNeedsFullScale(from: muted))

        var safety = cleanSnapshot()
        safety.allowAboveSafety = false
        #expect(EngineDiagnosticModeController.volumeNeedsFullScale(from: safety))

        var low = cleanSnapshot()
        low.outputVolume = 0.9994
        #expect(EngineDiagnosticModeController.volumeNeedsFullScale(from: low))

        var edge = cleanSnapshot()
        edge.outputVolume = 0.9995
        #expect(!(EngineDiagnosticModeController.volumeNeedsFullScale(from: edge)))

        var almost = cleanSnapshot()
        almost.outputVolume = 0.9996
        #expect(!(EngineDiagnosticModeController.volumeNeedsFullScale(from: almost)))

        var dsp = cleanSnapshot()
        dsp.dspEnabled = true
        #expect(EngineDiagnosticModeController.needsPackedPipeRebuild(from: dsp))
        #expect(EngineDiagnosticModeController.needsDSPKernelRebuild(from: dsp))

        var parked = cleanSnapshot()
        parked.always24BitPipe = true
        #expect(EngineDiagnosticModeController.needsPackedPipeRebuild(from: parked))
        #expect(!(EngineDiagnosticModeController.needsDSPKernelRebuild(from: parked)))
    }

    @Test func musicGateMayBeginMatrix() {
        #expect(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: false))
        #expect(!(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: true)))
        #expect(!(BitExactMusicBanner.mayBegin(ingestOn: false, musicPlaying: false)))
        #expect(!(BitExactMusicBanner.mayBegin(ingestOn: false, musicPlaying: true)))
    }

    @Test func musicGateBannerMatrix() {
        let cases: [(active: Bool, ingest: Bool, playing: Bool, text: String?, urgent: Bool?)] = [
            (false, false, false, BitExactMusicBanner.startIngestFirst, true),
            (false, false, true, BitExactMusicBanner.pauseBeforePlay, true),
            (false, true, false, nil, nil),
            (false, true, true, BitExactMusicBanner.pauseBeforePlay, true),
            (true, false, false, BitExactMusicBanner.doNotStart, false),
            (true, false, true, BitExactMusicBanner.pauseBeforeStop, true),
            (true, true, false, BitExactMusicBanner.doNotStart, false),
            (true, true, true, BitExactMusicBanner.pauseBeforeStop, true),
        ]
        for c in cases {
            let banner = BitExactMusicBanner.banner(active: c.active, ingestOn: c.ingest, musicPlaying: c.playing)
            #expect(banner?.text == c.text, "active=\(c.active) ingest=\(c.ingest) playing=\(c.playing)")
            #expect(banner?.urgent == c.urgent, "urgent active=\(c.active) ingest=\(c.ingest) playing=\(c.playing)")
        }
        #expect(BitExactMusicBanner.banner(active: false, ingestOn: false, musicPlaying: false) == .startIngestFirst)
        #expect(BitExactMusicBanner.banner(active: false, ingestOn: true, musicPlaying: true) == .pauseBeforePlay)
        #expect(BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: false) == .doNotStart)
        #expect(BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: true) == .pauseBeforeStop)
        #expect(BitExactMusicBanner.pauseBeforePlay.contains("Pause it in Music.app before Play"))
        #expect(BitExactMusicBanner.pauseBeforeStop.contains("before Stop"))
        #expect(BitExactMusicBanner.doNotStart.contains("Do not start Music"))
        #expect(BitExactMusicBanner.startIngestFirst == "Start ingest first")
    }
}
