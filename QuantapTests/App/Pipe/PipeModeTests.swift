@testable import Quantap
import XCTest

final class PipeModeTests: XCTestCase {
    func testEgressRateParameterized() {
        struct Case {
            let mix: Double
            let L: Int
            let target: PipeModeTarget
            let expect: Double
            let label: String
        }
        let cases: [Case] = [
            .init(mix: StreamFormat.cdRate, L: 16, target: .mix, expect: StreamFormat.cdRate, label: "Off → Mix"),
            .init(mix: StreamFormat.cdRate, L: 16, target: .mixTimesL, expect: 705_600, label: "On ×16"),
            .init(mix: 96_000, L: 1, target: .mixTimesL, expect: 96_000, label: "L=1 is Mix"),
            .init(mix: StreamFormat.dvdRate, L: 4, target: .mixTimesL, expect: 192_000, label: "On ×4"),
            .init(mix: StreamFormat.cdRate, L: 0, target: .mixTimesL, expect: StreamFormat.cdRate, label: "L≤0 clamps to Mix"),
            .init(mix: -1, L: 16, target: .mixTimesL, expect: 0, label: "negative mix → 0"),
        ]
        for c in cases {
            XCTAssertEqual(PipeModeEgress.rate(mixHz: c.mix, multiplier: c.L, target: c.target), c.expect, accuracy: 0.5, c.label)
        }
    }

    func testAllMatchParameterized() {
        struct Case {
            let pack, ring, usb, client: Double
            let expect: Bool
            let label: String
        }
        // Ready R-match oracle: pack ≡ ring ≡ USB ≡ client within <1 Hz.
        let cases: [Case] = [
            .init(pack: StreamFormat.cdRate, ring: StreamFormat.cdRate, usb: StreamFormat.cdRate, client: StreamFormat.cdRate, expect: true, label: "Mix Ready match"),
            .init(pack: 705_600, ring: 705_600, usb: 705_600, client: 705_600, expect: true, label: "Mix×L Ready match"),
            .init(pack: StreamFormat.cdRate, ring: StreamFormat.cdRate, usb: 705_600, client: StreamFormat.cdRate, expect: false, label: "USB miss"),
            .init(pack: StreamFormat.cdRate, ring: 705_600, usb: StreamFormat.cdRate, client: StreamFormat.cdRate, expect: false, label: "ring miss"),
            .init(pack: 705_600, ring: 705_600, usb: 705_600, client: StreamFormat.cdRate, expect: false, label: "client miss"),
            .init(pack: 96_000, ring: StreamFormat.cdRate, usb: 96_000, client: 96_000, expect: false, label: "pack vs ring miss"),
            .init(pack: 96_000, ring: 96_000.5, usb: 96_000.2, client: 95_999.7, expect: true, label: "sub-Hz OK"),
            .init(pack: 96_000, ring: 96_000, usb: 96_000.999, client: 96_000, expect: true, label: "0.999 Hz USB OK"),
            .init(pack: 96_000, ring: 96_000, usb: 96_001, client: 96_000, expect: false, label: "1.0 Hz USB miss"),
            .init(pack: 96_000, ring: 96_000, usb: 96_002, client: 96_000, expect: false, label: "2 Hz USB miss"),
        ]
        for c in cases {
            XCTAssertEqual(PipeModeEgress.allMatch(pack: c.pack, ring: c.ring, usb: c.usb, client: c.client), c.expect, c.label)
            // Same helper Ready publish calls. Mismatches pass trap: false so
            // the Debug assertion does not abort the suite.
            XCTAssertEqual(
                PipeModeEgress.debugFailUnlessAllMatch(
                    pack: c.pack, ring: c.ring, usb: c.usb, client: c.client, trap: false
                ),
                c.expect,
                "helper \(c.label)"
            )
            if c.expect {
                XCTAssertTrue(
                    PipeModeEgress.debugFailUnlessAllMatch(
                        pack: c.pack, ring: c.ring, usb: c.usb, client: c.client
                    ),
                    "trap path \(c.label)"
                )
            }
        }
        // ratesMatch edge: <1 Hz matches; exactly 1 Hz does not.
        XCTAssertTrue(PipeModeEgress.ratesMatch(StreamFormat.dvdRate, 48_000.999))
        XCTAssertFalse(PipeModeEgress.ratesMatch(StreamFormat.dvdRate, 48_001))
        XCTAssertFalse(PipeModeEgress.ratesMatch(.nan, StreamFormat.dvdRate))
        XCTAssertFalse(PipeModeEgress.ratesMatch(StreamFormat.dvdRate, .infinity))
        XCTAssertTrue(PipeModeEgress.isDSPRateHop(pack: 705_600, ring: 705_600, usb: StreamFormat.cdRate, client: StreamFormat.cdRate))
        XCTAssertFalse(
            PipeModeEgress.isDSPRateHop(pack: StreamFormat.dvdRate, ring: StreamFormat.dvdRate, usb: StreamFormat.cdRate, client: StreamFormat.cdRate)
        )
        XCTAssertFalse(
            PipeModeEgress.debugFailUnlessAllMatch(
                pack: 705_600, ring: 705_600, usb: StreamFormat.cdRate, client: StreamFormat.cdRate
            )
        )

        XCTAssertFalse(PipeModeEgress.shouldAssertReadyQuad(usb: 0, client: 0))
        XCTAssertFalse(PipeModeEgress.shouldAssertReadyQuad(usb: -1, client: 0))
        XCTAssertFalse(PipeModeEgress.shouldAssertReadyQuad(usb: 0, client: -1))
        XCTAssertTrue(PipeModeEgress.shouldAssertReadyQuad(usb: StreamFormat.cdRate, client: 0))
        XCTAssertTrue(PipeModeEgress.shouldAssertReadyQuad(usb: 0, client: StreamFormat.cdRate))
        XCTAssertTrue(PipeModeEgress.shouldAssertReadyQuad(usb: StreamFormat.cdRate, client: StreamFormat.cdRate))
    }

    func testTargetReadyAndTransitioningStates() {
        XCTAssertEqual(PipeModeTarget.mix.readyState, .mixReady)
        XCTAssertEqual(PipeModeTarget.mixTimesL.readyState, .mixTimesLReady)
        XCTAssertEqual(PipeModeTarget.mix.transitioningState, .transitioningOff)
        XCTAssertEqual(PipeModeTarget.mixTimesL.transitioningState, .transitioningOn)
        XCTAssertTrue(PipeModeTarget.mixTimesL.wantsDSPOn)
        XCTAssertFalse(PipeModeTarget.mix.wantsDSPOn)
        XCTAssertTrue(PipeModeState.mixReady.isReady)
        XCTAssertTrue(PipeModeState.mixTimesLReady.isReady)
        XCTAssertFalse(PipeModeState.transitioningOn.isReady)
        XCTAssertTrue(PipeModeState.mixTimesLReady.isDSPOnReady)
        XCTAssertFalse(PipeModeState.mixReady.isDSPOnReady)
    }

    func testMayCommitOnAndPrepareParameterized() {
        struct Case {
            let job: UInt64
            let current: UInt64
            let sessionOn: Bool
            let onOK: Bool
            let prepareOK: Bool
            let label: String
        }
        let cases: [Case] = [
            .init(job: 3, current: 3, sessionOn: true, onOK: true, prepareOK: false,
                  label: "On: gen match + session on"),
            .init(job: 3, current: 4, sessionOn: true, onOK: false, prepareOK: false,
                  label: "On: gen stale"),
            .init(job: 3, current: 3, sessionOn: false, onOK: false, prepareOK: true,
                  label: "Off prepare: session off + gen match"),
            .init(job: 3, current: 4, sessionOn: false, onOK: false, prepareOK: false,
                  label: "Off unmute blocked when gen stale and session still off"),
            .init(job: 3, current: 3, sessionOn: true, onOK: true, prepareOK: false,
                  label: "Off prepare blocked while session on"),
        ]
        for c in cases {
            XCTAssertEqual(
                DSPPipeGeneration.mayCommitOn(
                    jobGeneration: c.job,
                    currentGeneration: c.current,
                    sessionDSPOn: c.sessionOn
                ),
                c.onOK,
                "mayCommitOn: \(c.label)"
            )
            XCTAssertEqual(
                DSPPipeGeneration.mayCommitPrepare(
                    jobGeneration: c.job,
                    currentGeneration: c.current,
                    sessionDSPOn: c.sessionOn
                ),
                c.prepareOK,
                "mayCommitPrepare: \(c.label)"
            )
        }
    }

    /// Source confirm → configure → DAC Ready held → open.
    /// A held lock at the Source rate does not seek Music.
    func testPipeModeReadyHandoffSequenceLocked() {
        XCTAssertEqual(PipeModeReadyHandoff.steps, [.waitSourceRate, .configure, .waitDACReadyHeld, .playZeroWipeOpen])
        XCTAssertTrue(
            PipeModeReadyHandoff.sourceRateConfirmed(
                ownsLockRate: true,
                lockedHz: StreamFormat.cdRate,
                cadenceMatchesLocked: true
            )
        )
        XCTAssertFalse(
            PipeModeReadyHandoff.sourceRateConfirmed(
                ownsLockRate: false,
                lockedHz: StreamFormat.cdRate,
                cadenceMatchesLocked: true
            ),
            "hunting must not claim Source confirmed"
        )
        XCTAssertFalse(PipeModeReadyHandoff.mayConfigureOn(sourceConfirmed: false), "must not send to DSP before Source confirms")
        XCTAssertTrue(PipeModeReadyHandoff.mayConfigureOn(sourceConfirmed: true))
        XCTAssertTrue(PipeModeReadyHandoff.mayConfigureWithoutSource(streaming: false))
        XCTAssertFalse(PipeModeReadyHandoff.mayConfigureWithoutSource(streaming: true))
        XCTAssertFalse(PipeModeReadyHandoff.mayOpen(dacReady: true, playZeroWipeDone: false), "must not open before Play-0 flush")
        XCTAssertFalse(PipeModeReadyHandoff.mayOpen(dacReady: false, playZeroWipeDone: true), "must not open before DAC Ready")
        XCTAssertTrue(PipeModeReadyHandoff.mayOpen(dacReady: true, playZeroWipeDone: true))

        var done: Set<PipeModeReadyHandoff.Step> = []
        XCTAssertTrue(PipeModeReadyHandoff.mayPerform(.waitSourceRate, completed: done))
        XCTAssertFalse(PipeModeReadyHandoff.mayPerform(.configure, completed: done, sourceConfirmed: true))
        done.insert(.waitSourceRate)
        XCTAssertFalse(PipeModeReadyHandoff.mayPerform(.configure, completed: done, sourceConfirmed: false))
        XCTAssertTrue(PipeModeReadyHandoff.mayPerform(.configure, completed: done, sourceConfirmed: true))
        done.insert(.configure)
        XCTAssertTrue(PipeModeReadyHandoff.mayPerform(.waitDACReadyHeld, completed: done))
        done.insert(.waitDACReadyHeld)
        XCTAssertFalse(PipeModeReadyHandoff.mayPerform(.playZeroWipeOpen, completed: done, dacReady: false))
        XCTAssertTrue(PipeModeReadyHandoff.mayPerform(.playZeroWipeOpen, completed: done, dacReady: true))
    }

    func testStreamingOnDefersSessionFlagAndClockArmUntilSourceConfirms() {
        struct Case {
            let turningOn: Bool
            let streaming: Bool
            let preview: Bool
            let expect: Bool
            let label: String
        }
        let cases: [Case] = [
            .init(turningOn: true, streaming: true, preview: false, expect: false,
                  label: "streaming On waits for Source"),
            .init(turningOn: true, streaming: false, preview: false, expect: true,
                  label: "monitoring On arms immediately"),
            .init(turningOn: true, streaming: true, preview: true, expect: true,
                  label: "preview On has no Source wait"),
            .init(turningOn: true, streaming: false, preview: true, expect: true,
                  label: "preview monitoring On arms immediately"),
            .init(turningOn: false, streaming: true, preview: false, expect: true,
                  label: "streaming Off flips immediately"),
            .init(turningOn: false, streaming: false, preview: false, expect: true,
                  label: "idle Off flips immediately"),
            .init(turningOn: false, streaming: true, preview: true, expect: true,
                  label: "preview Off flips immediately"),
            .init(turningOn: false, streaming: false, preview: true, expect: true,
                  label: "preview idle Off flips immediately"),
        ]
        for c in cases {
            XCTAssertEqual(
                PipeModeReadyHandoff.armsSessionBeforeSourceConfirm(
                    turningOn: c.turningOn,
                    streaming: c.streaming,
                    preview: c.preview
                ),
                c.expect,
                c.label
            )
        }
    }

    func testColdLaunchOneReconcilePolicy() {
        XCTAssertFalse(
            quantap_dsp_cold_multiplier_before_reconcile() != 0,
            "handshake must reconcile before multiplier (no clamp→restore race)"
        )
        XCTAssertFalse(
            quantap_dsp_cold_reconfigure_before_first_handshake() != 0,
            "init must not Task reconfigureDSP before first handshake"
        )
        XCTAssertTrue(quantap_dsp_cold_should_reconfigure_after_reconcile(1, 1) != 0, "keep-on may warm FIR after reconcile")
        XCTAssertFalse(
            quantap_dsp_cold_should_reconfigure_after_reconcile(0, 1) != 0,
            "restore-on: applyPipeMode owns rebuild — no second reconfigure"
        )
        XCTAssertFalse(quantap_dsp_cold_should_reconfigure_after_reconcile(1, 0) != 0, "clamp-off: applyPipeMode owns Off prepare")
        XCTAssertFalse(quantap_dsp_cold_should_reconfigure_after_reconcile(0, 0) != 0)
    }

    /// PipeMode prepare logs from the control loop, outside the post-lock pump.
    func testMixLogWithoutAPostLockPumpDoesNotTrap() {
        var anchor = 0
        let line = "pipe-commit defer usb"
        withUnsafeMutablePointer(to: &anchor) { ptr in
            line.withCString { text in
                hostPostLockLogMix(UnsafeMutableRawPointer(ptr), text)
            }
        }
    }
}
