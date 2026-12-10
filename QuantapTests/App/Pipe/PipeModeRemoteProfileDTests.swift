@testable import Quantap
import XCTest

extension PipeModeTests {
    func testRemoteProfileDSPIntentParameterized() {
        struct Case {
            let profile: Bool
            let allowed: Bool
            let sessionOn: Bool
            let expect: RemoteProfileDSPIntent
            let pipeTarget: PipeModeTarget?
            let label: String
        }
        let cases: [Case] = [
            .init(profile: true, allowed: true, sessionOn: false, expect: .on,
                  pipeTarget: .mixTimesL, label: "profile on + allowed + session off → on"),
            .init(profile: true, allowed: true, sessionOn: true, expect: .keep,
                  pipeTarget: nil, label: "already on → keep"),
            .init(profile: false, allowed: true, sessionOn: true, expect: .off(showProfileNotice: true),
                  pipeTarget: .mix, label: "profile off → Off"),
            .init(profile: true, allowed: false, sessionOn: true, expect: .off(showProfileNotice: true),
                  pipeTarget: .mix, label: "caps block → Off"),
            .init(profile: false, allowed: true, sessionOn: false, expect: .keep,
                  pipeTarget: nil, label: "both off → keep"),
            .init(profile: true, allowed: false, sessionOn: false, expect: .keep,
                  pipeTarget: nil, label: "want on but caps block + session off → keep"),
            .init(profile: false, allowed: false, sessionOn: true, expect: .off(showProfileNotice: true),
                  pipeTarget: .mix, label: "session on + profile off + caps block → Off"),
        ]
        for c in cases {
            let got = RemoteProfileDSPIntent.resolve(profileEnabled: c.profile, allowed: c.allowed, sessionOn: c.sessionOn)
            XCTAssertEqual(got, c.expect, c.label)
            XCTAssertEqual(got.pipeTarget, c.pipeTarget, c.label)
        }
        XCTAssertFalse(RemoteProfileDSPIntent.adoptPersist)
        XCTAssertTrue(RemoteProfileDSPIntent.menuPersist)
    }

    func testDSPIntentTruthParameterized() {
        struct Want {
            let userOff: Bool
            let global: Bool?
            let uid: Bool?
            let expect: Bool
            let label: String
        }
        let wants: [Want] = [
            .init(userOff: true, global: true, uid: true, expect: false, label: "userChoseOff wins"),
            .init(userOff: false, global: false, uid: true, expect: false, label: "global off wins over UID"),
            .init(userOff: false, global: true, uid: nil, expect: true, label: "global on, no UID"),
            .init(userOff: false, global: nil, uid: true, expect: true, label: "UID on, no global"),
            .init(userOff: false, global: nil, uid: nil, expect: false, label: "nothing → off"),
        ]
        for w in wants {
            XCTAssertEqual(
                DSPIntentTruth.persistedWantOn(
                    userChoseOff: w.userOff,
                    global: w.global,
                    uidEnabled: w.uid
                ),
                w.expect,
                w.label
            )
        }
        struct Heal {
            let userOff: Bool
            let globalOff: Bool
            let uid: Bool?
            let expect: Bool
            let label: String
        }
        let heals: [Heal] = [
            .init(userOff: true, globalOff: false, uid: true, expect: true, label: "heal UID after user off"),
            .init(userOff: false, globalOff: true, uid: true, expect: true, label: "heal UID after global off"),
            .init(userOff: true, globalOff: true, uid: false, expect: false, label: "UID already false"),
        ]
        for h in heals {
            XCTAssertEqual(
                DSPIntentTruth.uidNeedsHeal(
                    userChoseOff: h.userOff,
                    globalOff: h.globalOff,
                    uidEnabled: h.uid
                ),
                h.expect,
                h.label
            )
        }
        XCTAssertTrue(DSPIntentTruth.captureIsDownstreamMirror)
        XCTAssertTrue(DSPIntentTruth.readyMirrorsMatch(sessionOn: false, pipeMode: .mixReady))
        XCTAssertTrue(DSPIntentTruth.readyMirrorsMatch(sessionOn: true, pipeMode: .mixTimesLReady))
        XCTAssertFalse(DSPIntentTruth.readyMirrorsMatch(sessionOn: true, pipeMode: .mixReady))
        XCTAssertTrue(
            DSPIntentTruth.readyMirrorsMatch(sessionOn: false, pipeMode: .transitioningOff),
            "transitioning is not a Ready mirror check failure"
        )
    }

    func testDSPPipeGenerationAbortGate() {
        var gen: UInt64 = 0
        let job = DSPPipeGeneration.bump(&gen)
        XCTAssertEqual(job, 1)
        XCTAssertEqual(gen, 1)
        XCTAssertTrue(DSPPipeGeneration.mayCommitPrepare(jobGeneration: job, currentGeneration: gen, sessionDSPOn: false))
        XCTAssertFalse(
            DSPPipeGeneration.mayCommitPrepare(
                jobGeneration: job,
                currentGeneration: gen,
                sessionDSPOn: true
            ),
            "session DSP-on must abort stale off-prepare"
        )
        _ = DSPPipeGeneration.bump(&gen)
        XCTAssertFalse(
            DSPPipeGeneration.mayCommitPrepare(
                jobGeneration: job,
                currentGeneration: gen,
                sessionDSPOn: false
            ),
            "newer generation must abort stale off-prepare"
        )
        let line = DSPPipeGeneration.abortPrepareLine(jobGeneration: job, currentGeneration: gen, sessionDSPOn: true)
        XCTAssertTrue(line.contains("dsp-off prepare abort"))
        XCTAssertTrue(line.contains("sessionOn=1"))
        let restore = DSPPipeGeneration.restoreAfterAbortLine(jobGeneration: job)
        XCTAssertTrue(restore.contains("restoring Mix×L"))
    }

    func testNamedGridRatesMatchUSBGrid() {
        XCTAssertEqual(StreamFormat.cdRate, 44_100, accuracy: 0.5)
        XCTAssertEqual(StreamFormat.dvdTimes4, 192_000, accuracy: 0.5)
        XCTAssertEqual(StreamFormat.cdTimes16, 705_600, accuracy: 0.5)
        XCTAssertEqual(StreamFormat.usbPCMRates.count, 10)
        XCTAssertEqual(StreamFormat.usbPCMRates.first, StreamFormat.cdRate)
        XCTAssertEqual(StreamFormat.usbPCMRates.last, StreamFormat.dvdTimes16)
        XCTAssertEqual(StreamFormat.fallback.sampleRate, StreamFormat.cdRate, accuracy: 0.5)
        XCTAssertEqual(DSPLive.fallbackRate, StreamFormat.cdRate, accuracy: 0.5)
    }

    func testDuplicatePipeModeClickIgnoredWhileTransitioning() {
        XCTAssertTrue(
            PipeModeEgress.ignoresDuplicatePipeModeClick(
                wantOn: true, pipeMode: .transitioningOn
            ),
            "second On while transitioningOn"
        )
        XCTAssertTrue(
            PipeModeEgress.ignoresDuplicatePipeModeClick(
                wantOn: false, pipeMode: .transitioningOff
            ),
            "second Off while transitioningOff"
        )
        XCTAssertFalse(
            PipeModeEgress.ignoresDuplicatePipeModeClick(
                wantOn: false, pipeMode: .transitioningOn
            ),
            "Off cancels pending On — not a duplicate"
        )
        XCTAssertFalse(
            PipeModeEgress.ignoresDuplicatePipeModeClick(
                wantOn: true, pipeMode: .transitioningOff
            ),
            "On during Off transition is a new intent"
        )
        for ready in [PipeModeState.mixReady, .mixTimesLReady] {
            XCTAssertFalse(PipeModeEgress.ignoresDuplicatePipeModeClick(wantOn: true, pipeMode: ready), "\(ready) On is not in-flight")
            XCTAssertFalse(
                PipeModeEgress.ignoresDuplicatePipeModeClick(
                    wantOn: false, pipeMode: ready
                ),
                "\(ready) Off is not in-flight"
            )
        }
    }
}
