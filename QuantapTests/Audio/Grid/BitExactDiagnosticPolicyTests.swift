import CoreAudio
@testable import Quantap
import XCTest

/// Exhaustive policy / copy / WAV / hop / verdict coverage for Diagnostics
/// Bit tests Play. Pipeline E2E stays in `SyntheticTapPipelineTests`.
final class BitExactDiagnosticPolicyTests: XCTestCase {
    func testClampedDurationCoversFiniteAndNonFinite() {
        XCTAssertEqual(EngineDiagnosticModeController.duration, 5)
        XCTAssertEqual(EngineDiagnosticModeController.durationRange, 5...10)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(5), 5)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(10), 10)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(8), 8)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(1), 5)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(-4), 5)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(11), 10)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(30), 10)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(.nan), 5)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(.infinity), 5)
        XCTAssertEqual(EngineDiagnosticModeController.clampedDuration(-.infinity), 5)
    }

    func testWAVPlayDurationIgnoresFileLengthExceptNonFinite() {
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 0.01), EngineDiagnosticModeController.wavSafetyCap)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: 1_000), 120)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: .nan), 5)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: .infinity), 5)
        XCTAssertEqual(EngineDiagnosticModeController.wavPlayDuration(fileSeconds: -.infinity), 5)
    }

    func testLockDurationKeepsSafetyCapsAndRejectsNonPositive() {
        let snap = cleanSnapshot()
        XCTAssertEqual(EngineDiagnosticModeController.lock(from: snap).duration, 5)
        XCTAssertEqual(
            EngineDiagnosticModeController.lock(
                from: snap,
                duration: EngineDiagnosticModeController.syntheticSafetyCap
            ).duration,
            30,
            "Play Quantap Test uses 30 s via lock duration, not clampedDuration’s 10 s ceiling"
        )
        XCTAssertEqual(
            EngineDiagnosticModeController.lock(
                from: snap,
                duration: EngineDiagnosticModeController.wavSafetyCap
            ).duration,
            120
        )
        XCTAssertEqual(EngineDiagnosticModeController.lock(from: snap, duration: 0).duration, 5)
        XCTAssertEqual(EngineDiagnosticModeController.lock(from: snap, duration: -1).duration, 5)
        XCTAssertEqual(EngineDiagnosticModeController.lock(from: snap, duration: .nan).duration, 5)
        XCTAssertEqual(EngineDiagnosticModeController.lock(from: snap, duration: .infinity).duration, 5)
    }

    func testLockForcesDSPOffFullScaleAndToneBypass() {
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
        XCTAssertFalse(lock.dspEnabled)
        XCTAssertFalse(lock.dspABBypass)
        XCTAssertTrue(lock.toneABBypass)
        XCTAssertEqual(lock.outputVolume, EngineDiagnosticModeController.fullScaleVolume)
        XCTAssertTrue(lock.allowAboveSafety)
        XCTAssertFalse(lock.outputMuted)
        XCTAssertEqual(lock.duration, 30)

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
        XCTAssertTrue(EngineDiagnosticModeController.lock(from: alreadyBypassed).toneABBypass)

        let quiet = cleanSnapshot()
        XCTAssertFalse(EngineDiagnosticModeController.lock(from: quiet).toneABBypass)
        XCTAssertEqual(quiet, cleanSnapshot())
        XCTAssertEqual(lock, EngineDiagnosticModeController.lock(from: noisy, duration: 30))
    }

    func testPackedPipeAndVolumeNeedFlags() {
        XCTAssertFalse(EngineDiagnosticModeController.needsPackedPipeRebuild(from: cleanSnapshot()))
        XCTAssertFalse(EngineDiagnosticModeController.needsDSPKernelRebuild(from: cleanSnapshot()))
        XCTAssertFalse(EngineDiagnosticModeController.volumeNeedsFullScale(from: cleanSnapshot()))

        var muted = cleanSnapshot()
        muted.outputMuted = true
        XCTAssertTrue(EngineDiagnosticModeController.volumeNeedsFullScale(from: muted))

        var safety = cleanSnapshot()
        safety.allowAboveSafety = false
        XCTAssertTrue(EngineDiagnosticModeController.volumeNeedsFullScale(from: safety))

        var low = cleanSnapshot()
        low.outputVolume = 0.9994
        XCTAssertTrue(EngineDiagnosticModeController.volumeNeedsFullScale(from: low))

        var edge = cleanSnapshot()
        edge.outputVolume = 0.9995
        XCTAssertFalse(EngineDiagnosticModeController.volumeNeedsFullScale(from: edge))

        var almost = cleanSnapshot()
        almost.outputVolume = 0.9996
        XCTAssertFalse(EngineDiagnosticModeController.volumeNeedsFullScale(from: almost))

        var dsp = cleanSnapshot()
        dsp.dspEnabled = true
        XCTAssertTrue(EngineDiagnosticModeController.needsPackedPipeRebuild(from: dsp))
        XCTAssertTrue(EngineDiagnosticModeController.needsDSPKernelRebuild(from: dsp))

        var parked = cleanSnapshot()
        parked.always24BitPipe = true
        XCTAssertTrue(EngineDiagnosticModeController.needsPackedPipeRebuild(from: parked))
        XCTAssertFalse(EngineDiagnosticModeController.needsDSPKernelRebuild(from: parked))
    }

    func testMusicGateMayBeginMatrix() {
        XCTAssertTrue(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: false))
        XCTAssertFalse(BitExactMusicBanner.mayBegin(ingestOn: true, musicPlaying: true))
        XCTAssertFalse(BitExactMusicBanner.mayBegin(ingestOn: false, musicPlaying: false))
        XCTAssertFalse(BitExactMusicBanner.mayBegin(ingestOn: false, musicPlaying: true))
    }

    func testMusicGateBannerMatrix() {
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
            XCTAssertEqual(banner?.text, c.text, "active=\(c.active) ingest=\(c.ingest) playing=\(c.playing)")
            XCTAssertEqual(banner?.urgent, c.urgent, "urgent active=\(c.active) ingest=\(c.ingest) playing=\(c.playing)")
        }
        XCTAssertEqual(BitExactMusicBanner.banner(active: false, ingestOn: false, musicPlaying: false), .startIngestFirst)
        XCTAssertEqual(BitExactMusicBanner.banner(active: false, ingestOn: true, musicPlaying: true), .pauseBeforePlay)
        XCTAssertEqual(BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: false), .doNotStart)
        XCTAssertEqual(BitExactMusicBanner.banner(active: true, ingestOn: true, musicPlaying: true), .pauseBeforeStop)
        XCTAssertTrue(BitExactMusicBanner.pauseBeforePlay.contains("Pause it in Music.app before Play"))
        XCTAssertTrue(BitExactMusicBanner.pauseBeforeStop.contains("before Stop"))
        XCTAssertTrue(BitExactMusicBanner.doNotStart.contains("Do not start Music"))
        XCTAssertEqual(BitExactMusicBanner.startIngestFirst, "Start ingest first")
    }
}
