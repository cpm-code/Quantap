@testable import Quantap
import Testing

extension EgressClockTests {
    @Test func pipeModeReadyUnmuteAfterAwaitRechecksDualAndScrub() {
        #expect(!(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: EgressPipeReadyGate.dualHold(.hunting, streaming: true),
            postLockScrubPending: false
        )), "streaming hunting after await must not Ready-unmute")
        #expect(!(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: EgressPipeReadyGate.dualHold(.playing, streaming: true),
            postLockScrubPending: true
        )), "scrub pending after await — post-lock owns handoff")
        #expect(PipeModeEgress.mayRestorePlaybackAfterPipeModeReady(
            holdsUntilLock: EgressPipeReadyGate.dualHold(.playing, streaming: true),
            postLockScrubPending: false
        ), "playing + no scrub after await may Ready-unmute")
    }

    @Test func pipeReadyOffAfterStampBlocksUntilOwnsLockRate() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
            )), "streaming \(hold) after stamp blocked")
        }
        EgressPipeReadyGate.assertMayProgramUSBDual(
            phases: EgressPipeReadyGate.openPhases,
            streaming: true,
            want: true,
            label: { "streaming \($0) after stamp allowed" }
        )
        #expect(PipeModeEgress.mayProgramPipeReadyUSB(
            holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: false)
        ), "monitoring idle after stamp may pipeReadyOff")
    }

    @Test func resumeOrStartVolumeAfterPlayBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) post-Play volume must hold" },
            openMessage: { "\($0) post-Play volume may apply" }
        )
    }

    @Test func reenterGatesMatchHoldAPIs() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) egress proven hold")
            #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
            )), "\(hold) streaming pipeReady USB blocked")
        }
        for open in EgressPipeReadyGate.openPhases {
            #expect(!(GridSession.holdsEgressUntilProven(phase: open)), "\(open) egress proven clear")
            #expect(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(open, streaming: true)
            ), "\(open) streaming pipeReady USB allowed")
        }
        #expect(PipeModeEgress.mayProgramPipeReadyUSB(
            holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: false)
        ), "monitoring idle pipeReady USB allowed")
    }

    @Test func huntPlayPostAwaitUsesEgressProvenNotReadyDual() {
        #expect(!(EgressPipeReadyGate.dualHold(.idle, streaming: false)), "monitoring idle Ready dual open")
        #expect(GridSession.holdsEgressUntilProven(phase: .idle), "monitoring idle egress proven holds — huntPlay post-await must use this")
        #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
            holdsUntilLock: GridSession.holdsEgressUntilProven(phase: .idle)
        )), "huntPlay retryInteger blocked at monitoring idle")
        for hold in EgressPipeReadyGate.holdHuntingHeld {
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) huntPlay post-await holds")
        }
        for open in EgressPipeReadyGate.openPhases {
            #expect(!(GridSession.holdsEgressUntilProven(phase: open)), "\(open) huntPlay post-await may retryInteger")
        }
    }

    @Test func postLockUnmuteOpenBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) must not open hunt egress / fanout" },
            openMessage: { "\($0) may open after post-lock / keep-open" }
        )
    }

    @Test func pipeModePlayZeroSeekOpenBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) must not open hunt egress at Play-0 / post-lock seek arm" },
            openMessage: { "\($0) may open hunt egress at Play-0 / post-lock seek arm" }
        )
        #expect(EgressPipeReadyGate.dualHold(.hunting, streaming: true), "streaming hunting blocks Play-0 after DAC await")
        #expect(!(EgressPipeReadyGate.dualHold(.playing, streaming: true)), "streaming playing may Play-0 after DAC await")
    }

    @Test func applyReadyOutputMarkReadyAfterAwaitBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertStreamingUSBMarkReadyAfterAwaitBlocked()
    }

    @Test func confirmAdoptMarkReadyAfterAwaitBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertStreamingUSBMarkReadyAfterAwaitBlocked()
    }

    @Test func postLockRestampMarkReadyAfterHuntPlayBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) must not markReady after restamp huntPlay await" },
            openMessage: { "\($0) may markReady after restamp huntPlay await" }
        )
    }

    @Test func restoreFailAfterOpenMustHoldWhileUnproven() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) restore-fail after open must holdDownstream")
            #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
            )), "\(hold) streaming restore-fail dual holds")
        }
    }

    @Test func openWithoutSilenceFailCloseWhileUnproven() {
        EgressPipeReadyGate.assertEgressProvenHoldsOnIdleHuntingHeld(
            holdMessage: { "\($0) open-without-silence fail must holdDownstream" },
            openMessage: { "\($0) may keep egress open" }
        )
    }

    @Test func acceptOnlyCloseIsNotDACZeroGateWhileUnproven() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) accept=0 fail-close must also silence (holdDownstream)")
            #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
                holdsUntilLock: EgressPipeReadyGate.dualHold(hold, streaming: true)
            )), "\(hold) streaming dual holds after accept-only would leak")
        }
    }

    @Test func pipeModeHopSoftFailMustHoldWhileUnproven() {
        for hold in EgressPipeReadyGate.holdUntilProven {
            #expect(GridSession.holdsEgressUntilProven(phase: hold), "\(hold) accept-only mute soft-return must holdDownstream")
        }
    }

    @Test func destroyLeavesEgressGateStickyClosed() {
        guard let hunt = quantap_grid_hunt_create() else {
            Issue.record("hunt create")
            return
        }
        quantap_grid_hunt_arm(hunt, Int32(quantapGridHuntStateHunting), 96_000, 96_000, 0, 1, 1, 24)
        quantap_grid_hunt_set_proven_rate(hunt, 96_000)
        quantap_grid_hunt_open_egress(hunt)
        #expect(quantap_audio_hunt_egress_gated() == 0, "open")
        quantap_grid_hunt_destroy(hunt)
        #expect(quantap_audio_hunt_egress_gated() == 1, "destroy sticky-closes")
    }

    /// Streaming Ready unmute / USB share holdsPipeReadyUSB (idle
    /// Start-before-park). Monitoring still uses holdsUntilLock so idle DSP
    /// On/Off may unmute / program without a hunt lock.
    @Test func pipeReadyUnmuteStreamingIdleUsesEgressUntilProven() {
        #expect(EgressPipeReadyGate.dualHold(.idle, streaming: true))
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
        #expect(!(EgressPipeReadyGate.dualHold(.idle, streaming: false)))
    }

    /// Ready On/Off / Volume·Wire / readyOutput USB — same dual as Ready unmute.
    @Test func pipeReadyUSBStreamingIdleUsesEgressUntilProven() {
        #expect(!(PipeModeEgress.mayProgramPipeReadyUSB(
            holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: true)
        )), "streaming idle Start must not Ready-USB before park/Play")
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
        #expect(PipeModeEgress.mayProgramPipeReadyUSB(
            holdsUntilLock: EgressPipeReadyGate.dualHold(.idle, streaming: false)
        ), "monitoring idle DSP Ready may USB-program")
    }

    @Test func claimReopenStreamingIdleUsesPipeReadyUSB() {
        #expect(EgressPipeReadyGate.dualHold(.idle, streaming: true), "streaming idle Start must not claim/reopen Mix×L before park/Play")
        #expect(!(EgressPipeReadyGate.dualHold(.idle, streaming: false)), "monitoring idle DSP may claim/reopen at pipe R")
        for hold in EgressPipeReadyGate.holdHuntingHeld {
            for streaming in [true, false] {
                #expect(EgressPipeReadyGate.dualHold(hold, streaming: streaming), "\(hold) \(streaming ? "streaming" : "monitoring") claim held")
            }
        }
        for open in EgressPipeReadyGate.openPhases {
            #expect(!(EgressPipeReadyGate.dualHold(open, streaming: true)), "\(open) claim/reopen allowed")
        }
    }

    @Test func confirmAdoptStreamingIdleUsesPipeReadyUSB() {
        EgressPipeReadyGate.assertConfirmAdoptOpenWhenPipeReady()
    }

    @Test func huntPlayUSBBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertMayProgramUSBEgressProvenBelt(
            blocked: { "\($0) huntPlay USB blocked" },
            allowed: { "\($0) huntPlay USB allowed" },
            onOpen: { #expect(GridSession.ownsLockRate($0)) }
        )
    }

    @Test func coldStartUSBBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertMayProgramUSBEgressProvenBelt(
            blocked: { "\($0) coldStart USB blocked" },
            allowed: { "\($0) coldStart USB allowed" }
        )
    }

    @Test func restorePlaybackAfterSwitchBlocksUnderPipeReadyDual() {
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

    @Test func aVTransportPlayAfterSetURIBlocksUntilOwnsLockRate() {
        EgressPipeReadyGate.assertMayProgramUSBEgressProvenBelt(
            blocked: { "\($0) Play after SetURI blocked" },
            allowed: { "\($0) Play after SetURI allowed" }
        )
    }
}
