@testable import Quantap
import XCTest

extension EgressClockTests {
    func testPipeModeReadyUnmuteAfterAwaitRechecksDualAndScrub() {
        XCTAssertFalse(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: EgressPipeReadyGate.dualHold(.hunting, streaming: true),
                postLockScrubPending: false
            ),
            "streaming hunting after await must not Ready-unmute"
        )
        XCTAssertFalse(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: EgressPipeReadyGate.dualHold(.playing, streaming: true),
                postLockScrubPending: true
            ),
            "scrub pending after await — post-lock owns handoff"
        )
        XCTAssertTrue(
            PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
                holdsUntilLock: EgressPipeReadyGate.dualHold(.playing, streaming: true),
                postLockScrubPending: false
            ),
            "playing + no scrub after await may Ready-unmute"
        )
    }

    func testPipeReadyOffAfterStampBlocksUntilOwnsLockRate() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            XCTAssertFalse(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
                ),
                "streaming \(hold) after stamp blocked"
            )
        }
        EgressPipeReadyGate.assertMayProgramUSBDual(
            phases: EgressPipeReadyGate.openPhases,
            streaming: true,
            want: true,
            label: { "streaming \($0) after stamp allowed" }
        )
        XCTAssertTrue(
            PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: false)
            ),
            "monitoring idle after stamp may pipeReadyOff"
        )
    }

    func testResumeOrStartVolumeAfterPlayBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) post-Play volume must hold" },
            openMessage: { "\($0) post-Play volume may apply" }
        )
    }

    func testReenterGatesMatchHoldAPIs() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) egress proven hold")
            XCTAssertFalse(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
                ),
                "\(hold) streaming pipeReady USB blocked"
            )
        }
        for open in EgressPipeReadyGate.openPhases {
            XCTAssertFalse(GridSession.holdsEgressUntilProven(phase: open), "\(open) egress proven clear")
            XCTAssertTrue(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: EgressPipeReadyGate.dualHold(open, streaming: true)
                ),
                "\(open) streaming pipeReady USB allowed"
            )
        }
        XCTAssertTrue(
            PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: false)
            ),
            "monitoring idle pipeReady USB allowed"
        )
    }

    func testHuntPlayPostAwaitUsesEgressProvenNotReadyDual() {
        XCTAssertFalse(EgressPipeReadyGate.dualHold(.idle, streaming: false), "monitoring idle Ready dual open")
        XCTAssertTrue(
            GridSession.holdsEgressUntilProven(phase: .idle),
            "monitoring idle egress proven holds — huntPlay post-await must use this"
        )
        XCTAssertFalse(
            PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: GridSession.holdsEgressUntilProven(phase: .idle)
            ),
            "huntPlay retryInteger blocked at monitoring idle"
        )
        for hold in EgressPipeReadyGate.holdHuntingHeld {
            XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) huntPlay post-await holds")
        }
        for open in EgressPipeReadyGate.openPhases {
            XCTAssertFalse(GridSession.holdsEgressUntilProven(phase: open), "\(open) huntPlay post-await may retryInteger")
        }
    }

    func testPostLockUnmuteOpenBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) must not open hunt egress / fanout" },
            openMessage: { "\($0) may open after post-lock / keep-open" }
        )
    }

    func testPipeModePlayZeroSeekOpenBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) must not open hunt egress at Play-0 / post-lock seek arm" },
            openMessage: { "\($0) may open hunt egress at Play-0 / post-lock seek arm" }
        )
        XCTAssertTrue(EgressPipeReadyGate.dualHold(.hunting, streaming: true), "streaming hunting blocks Play-0 after DAC await")
        XCTAssertFalse(EgressPipeReadyGate.dualHold(.playing, streaming: true), "streaming playing may Play-0 after DAC await")
    }

    func testApplyReadyOutputMarkReadyAfterAwaitBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertStreamingUSBMarkReadyAfterAwaitBlocked()
    }

    func testConfirmAdoptMarkReadyAfterAwaitBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertStreamingUSBMarkReadyAfterAwaitBlocked()
    }

    func testPostLockRestampMarkReadyAfterHuntPlayBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) must not markReady after restamp huntPlay await" },
            openMessage: { "\($0) may markReady after restamp huntPlay await" }
        )
    }

    func testRestoreFailAfterOpenMustHoldWhileUnproven() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) restore-fail after open must holdDownstream")
            XCTAssertFalse(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
                ),
                "\(hold) streaming restore-fail dual holds"
            )
        }
    }

    func testOpenWithoutSilenceFailCloseWhileUnproven() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) open-without-silence fail must holdDownstream" },
            openMessage: { "\($0) may keep egress open" }
        )
    }

    func testAcceptOnlyCloseIsNotDACZeroGateWhileUnproven() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            XCTAssertTrue(
                GridSession.holdsEgressUntilProven(phase: hold),
                "\(hold) accept=0 fail-close must also silence (holdDownstream)"
            )
            XCTAssertFalse(
                PipeModeEgress.mayProgramPipeReadyUSB(
                    holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
                ),
                "\(hold) streaming dual holds after accept-only would leak"
            )
        }
    }

    func testPipeModeHopSoftFailMustHoldWhileUnproven() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            XCTAssertTrue(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) accept-only mute soft-return must holdDownstream")
        }
    }

    func testDestroyLeavesEgressGateStickyClosed() {
        guard let hunt = quantap_grid_hunt_create() else {
            return XCTFail("hunt create")
        }
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), 96_000, 96_000, 0, 1, 1, 24)
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        quantap_grid_hunt_open_egress(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 0, "open")
        quantap_grid_hunt_destroy(hunt)
        XCTAssertEqual(quantap_audio_hunt_egress_gated(), 1, "destroy sticky-closes")
    }

    /// Streaming Ready unmute / USB share holdsPipeReadyUSB (idle
    /// Start-before-park). Monitoring still uses holdsUntilLock so idle DSP
    /// On/Off may unmute / program without a hunt lock.
    func testPipeReadyUnmuteStreamingIdleUsesEgressUntilProven() {
        XCTAssertTrue(EgressPipeReadyGate.dualHold(.idle, streaming: true))
        EgressPipeReadyGate.assertMayRestorePlaybackStreamingDual(
            idleStreamingBlocks: true,
            idleStreamingMessage: "streaming idle Start must not Ready-unmute before park/Play",
            holdStreamingBlocks: true,
            holdMessage: { "\($0) streaming Ready unmute blocked" },
            openStreamingAllows: true,
            openMessage: { "\($0) streaming Ready unmute allowed" },
            idleMonitoringAllows: true,
            idleMonitoringMessage: "monitoring idle DSP Ready may unmute"
        )
        XCTAssertFalse(EgressPipeReadyGate.dualHold(.idle, streaming: false))
    }

    /// Ready On/Off / Volume·Wire / readyOutput USB — same dual as Ready unmute.
    func testPipeReadyUSBStreamingIdleUsesEgressUntilProven() {
        XCTAssertFalse(
            PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: true)
            ),
            "streaming idle Start must not Ready-USB before park/Play"
        )
        for hold in EgressPipeReadyGate.holdHuntingHeld {
            for streaming in [true, false] {
                EgressPipeReadyGate.assertMayProgramUSBDual(
                    phases: [hold],
                    streaming: streaming,
                    want: false,
                    label: { "\($0) \(streaming ? "streaming" : "monitoring") Ready USB blocked" }
                )
            }
        }
        EgressPipeReadyGate.assertMayProgramUSBDual(
            phases: EgressPipeReadyGate.openPhases,
            streaming: true,
            want: true,
            label: { "\($0) streaming Ready USB allowed" }
        )
        XCTAssertTrue(
            PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: false)
            ),
            "monitoring idle DSP Ready may USB-program"
        )
    }

    func testClaimReopenStreamingIdleUsesPipeReadyUSB() {
        XCTAssertTrue(
            EgressPipeReadyGate.dualHold(.idle, streaming: true),
            "streaming idle Start must not claim/reopen Mix×L before park/Play"
        )
        XCTAssertFalse(EgressPipeReadyGate.dualHold(.idle, streaming: false), "monitoring idle DSP may claim/reopen at pipe R")
        for hold in EgressPipeReadyGate.holdHuntingHeld {
            for streaming in [true, false] {
                XCTAssertTrue(
                    EgressPipeReadyGate.dualHold(hold, streaming: streaming),
                    "\(hold) \(streaming ? "streaming" : "monitoring") claim held"
                )
            }
        }
        for open in EgressPipeReadyGate.openPhases {
            XCTAssertFalse(EgressPipeReadyGate.dualHold(open, streaming: true), "\(open) claim/reopen allowed")
        }
    }

    func testConfirmAdoptStreamingIdleUsesPipeReadyUSB() {
        EgressPipeReadyGate.assertConfirmAdoptOpenWhenPipeReady()
    }

    func testHuntPlayUSBBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertMayProgramUSBEgressProvenBelt(
            blocked: { "\($0) huntPlay USB blocked" },
            allowed: { "\($0) huntPlay USB allowed" },
            onOpen: { XCTAssertTrue(GridSession.ownsLockRate($0)) }
        )
    }

    func testColdStartUSBBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertMayProgramUSBEgressProvenBelt(
            blocked: { "\($0) coldStart USB blocked" },
            allowed: { "\($0) coldStart USB allowed" }
        )
    }

    func testRestorePlaybackAfterSwitchBlocksUnderPipeReadyDual() {
        EgressPipeReadyGate.assertMayRestorePlaybackStreamingDual(
            idleStreamingBlocks: true,
            idleStreamingMessage:
            "streaming idle Start must not post-switch unmute before park/Play",
            holdStreamingBlocks: true,
            holdMessage: { "\($0) streaming post-switch unmute blocked" },
            openStreamingAllows: true,
            openMessage: { "\($0) streaming post-switch unmute allowed" },
            idleMonitoringAllows: true,
            idleMonitoringMessage: "monitoring idle DSP may post-switch unmute"
        )
    }

    func testAVTransportPlayAfterSetURIBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertMayProgramUSBEgressProvenBelt(
            blocked: { "\($0) Play after SetURI blocked" },
            allowed: { "\($0) Play after SetURI allowed" }
        )
    }
}
