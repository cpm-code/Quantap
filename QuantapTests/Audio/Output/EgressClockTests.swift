import os
@testable import Quantap
import Testing

struct EgressClockTests {
    @Test func resolveParameterized() {
        struct Case {
            let wantHz: Double
            let mixHz: Double
            let dspOn: Bool
            let expectHz: Double
            let snapped: Bool
            let label: String
        }
        let cases: [Case] = [
            .init(wantHz: 705_600, mixHz: StreamFormat.cdRate, dspOn: false, expectHz: StreamFormat.cdRate, snapped: true,
                  label: "DSP-off snaps Mix×L → Mix"),
            .init(wantHz: 705_600, mixHz: StreamFormat.cdRate, dspOn: true, expectHz: 705_600, snapped: false,
                  label: "DSP-on keeps Mix×L"),
            .init(wantHz: 96_000, mixHz: StreamFormat.cdRate, dspOn: false, expectHz: 96_000, snapped: false,
                  label: "DSP-off keeps hunt rate"),
            .init(wantHz: 192_000, mixHz: 96_000, dspOn: false, expectHz: 192_000, snapped: false,
                  label: "DSP-off keeps higher hunt rate"),
            .init(wantHz: 352_800, mixHz: StreamFormat.cdRate, dspOn: false, expectHz: StreamFormat.cdRate, snapped: true,
                  label: "DSP-off snaps ×8 (USB grid, not walk) → Mix"),
            .init(wantHz: 768_000, mixHz: StreamFormat.dvdRate, dspOn: false, expectHz: StreamFormat.dvdRate, snapped: true,
                  label: "DSP-off snaps dvd×16 → Mix"),
            .init(wantHz: 88_200, mixHz: StreamFormat.cdRate, dspOn: true, expectHz: 88_200, snapped: false,
                  label: "DSP-on keeps non-×L want"),
        ]
        for c in cases {
            let want = StreamFormat(sampleRate: c.wantHz, bitDepth: 24, channels: 2)
            let r = EgressClock.resolve(want: want, mixHz: c.mixHz, dspOn: c.dspOn)
            #expect(r.snapped == c.snapped, "\(c.label)")
            #expect(abs((r.format.sampleRate) - (c.expectHz)) <= 0.5, "\(c.label)")
            #expect(r.format.bitDepth == 24, "\(c.label)")
        }
    }

    @Test func resolveDSPOnCoalescesMixToMixTimesL() {
        let want = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let r = EgressClock.resolve(want: want, mixHz: StreamFormat.cdRate, dspOn: true, multiplier: 16)
        #expect(r.snapped, "Mix→Mix×L coalesce marks snapped for log")
        #expect(abs((r.format.sampleRate) - 705_600) <= 0.5)
        let keep = EgressClock.resolve(
            want: StreamFormat(sampleRate: 705_600, bitDepth: 24, channels: 2),
            mixHz: StreamFormat.cdRate, dspOn: true, multiplier: 16
        )
        #expect(!(keep.snapped))
        #expect(abs((keep.format.sampleRate) - 705_600) <= 0.5)
        // L=1: no invent
        let noop = EgressClock.resolve(want: want, mixHz: StreamFormat.cdRate, dspOn: true, multiplier: 1)
        #expect(!(noop.snapped))
        #expect(abs((noop.format.sampleRate) - (StreamFormat.cdRate)) <= 0.5)
        let line = EgressClock.snapLine(want: want, wrote: r.format, reason: .huntPlay)
        #expect(line.contains("coalesce"), "\(line)")
        #expect(line.contains("Mix×L"), "\(line)")
    }

    @Test func resolveReadyParameterized() {
        struct Case {
            let wantHz: Double
            let readyR: Double
            let mixHz: Double
            let dspOn: Bool
            let pipeReady: Bool
            let expectHz: Double
            let label: String
        }
        let cases: [Case] = [
            .init(wantHz: 192_000, readyR: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, dspOn: false, pipeReady: true,
                  expectHz: StreamFormat.cdRate, label: "Ready prefers pipe R"),
            .init(wantHz: 192_000, readyR: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, dspOn: false, pipeReady: false,
                  expectHz: 192_000, label: "not Ready → resolve(want) hunt rate"),
            .init(wantHz: 705_600, readyR: 705_600, mixHz: StreamFormat.cdRate, dspOn: true, pipeReady: true,
                  expectHz: 705_600, label: "Ready On keeps Mix×L R"),
            .init(wantHz: 705_600, readyR: 705_600, mixHz: StreamFormat.cdRate, dspOn: false, pipeReady: true,
                  expectHz: StreamFormat.cdRate, label: "Ready Off snaps stale ×L R → Mix"),
            .init(wantHz: 96_000, readyR: 0, mixHz: StreamFormat.cdRate, dspOn: false, pipeReady: true,
                  expectHz: 96_000, label: "Ready but readyR below floor → resolve(want)"),
        ]
        for c in cases {
            let want = StreamFormat(sampleRate: c.wantHz, bitDepth: 24, channels: 2)
            let r = EgressClock.resolveReady(want: want, readyR: c.readyR, mixHz: c.mixHz, dspOn: c.dspOn, pipeReady: c.pipeReady)
            #expect(abs((r.format.sampleRate) - (c.expectHz)) <= 0.5, "\(c.label)")
        }
    }

    @Test func reasonsPartitionClockOnlyVsPlay() {
        // Partition is the contract — not merely CaseIterable.count.
        // Off Ready owns silent Mix AUHAL adopt (SM pack+USB+client) — play path.
        let clockOnly: Set<EgressClockReason> = [.volumeWire]
        let playPath: Set<EgressClockReason> = [
            .pipeReadyOff, .pipeReadyOn, .readyOutput, .huntPlay, .coldStart,
        ]
        #expect(clockOnly.union(playPath) == Set(EgressClockReason.allCases))
        #expect(clockOnly.isDisjoint(with: playPath))
        for r in clockOnly {
            #expect(r.clockOnly, "\(r)")
        }
        for r in playPath {
            #expect(!(r.clockOnly), "\(r)")
        }
        #expect(EgressClockReason.huntPlay.staysSilent)
        #expect(EgressClockReason.coldStart.staysSilent)
        #expect(EgressClockReason.pipeReadyOn.staysSilent)
        #expect(EgressClockReason.pipeReadyOff.staysSilent)
        #expect(EgressClockReason.readyOutput.staysSilent)
        #expect(!(EgressClockReason.volumeWire.staysSilent))
    }

    @Test func egressClockRequestCallersAreTheSessionWriters() {
        #expect(EgressClock.requestEgressCallers == Set([
            "StreamSessionEgressClock.swift",
            "SessionOutputControllerMonitor.swift",
            "StreamSessionPipeMode.swift",
        ]))
        #expect(EgressClock.sessionAllowList == Set(["StreamSessionEgressClock.swift"]))
    }

    @Test func readyOutputActionForcesPlayWhenExclusiveNotLive() {
        // Idle Local DAC: hint only.
        #expect(EgressClock.readyOutputAction(
            isLocalDACMode: true, ioLive: false, isExclusive: false
        ) == .idleHint, "cold idle Local DAC")
        #expect(EgressClock.readyOutputAction(
            isLocalDACMode: true, ioLive: false, isExclusive: true
        ) == .play(force: true), "DSP-off mid-switch exclusive hog")
        // Live IO: normal play, no force.
        #expect(EgressClock.readyOutputAction(
            isLocalDACMode: true, ioLive: true, isExclusive: true
        ) == .play(force: false), "live exclusive")
        // Non-Local-DAC + exclusive stopped still forces adopt (renderer hog).
        #expect(EgressClock.readyOutputAction(
            isLocalDACMode: false, ioLive: false, isExclusive: true
        ) == .play(force: true), "exclusive hog outside Local DAC mode")
        #expect(EgressClock.readyOutputAction(
            isLocalDACMode: false, ioLive: false, isExclusive: false
        ) == .play(force: false), "remote/idle without hog → hogAssociatedDAC path")
    }

    @Test func rateFoundUSBRestampOwnerInSources() {
        #expect(EgressClock.requestEgressCallers.contains("SessionOutputControllerMonitor.swift"))
        #expect(EgressClock.sessionAllowList.contains("StreamSessionEgressClock.swift"))
    }

    /// want already matches resolve; `.program` must not adopt belt snaps.
    @Test func wantAlreadyMatchesResolveParameterized() {
        struct Case {
            let want: Double
            let mix: Double
            let dspOn: Bool
            let multiplier: Int
            let followed: Bool
            let gated: Double
            let blocked: Bool
            let decision: DACIOPhaseMachine.ClockDecision
            let expect: Bool
            let label: String
        }
        let cases: [Case] = [
            .init(want: StreamFormat.cdRate, mix: StreamFormat.cdRate, dspOn: false, multiplier: 1,
                  followed: false, gated: StreamFormat.cdRate, blocked: false, decision: .program,
                  expect: true, label: "DSP-off Mix program matches resolve"),
            .init(want: 705_600, mix: StreamFormat.cdRate, dspOn: false, multiplier: 1,
                  followed: true, gated: StreamFormat.cdRate, blocked: true, decision: .program,
                  expect: false, label: "DSP-off Mix×L program disagrees with resolve"),
            .init(want: 705_600, mix: StreamFormat.cdRate, dspOn: true, multiplier: 1,
                  followed: false, gated: 705_600, blocked: false, decision: .program,
                  expect: true, label: "DSP-on Mix×L program, HAL multiplier 1"),
            .init(want: StreamFormat.cdRate, mix: StreamFormat.cdRate, dspOn: true, multiplier: 16,
                  followed: false, gated: StreamFormat.cdRate, blocked: false, decision: .program,
                  expect: false, label: "session L=16 would coalesce Mix→Mix×L"),
            .init(want: StreamFormat.cdRate, mix: StreamFormat.cdRate, dspOn: true, multiplier: 1,
                  followed: false, gated: StreamFormat.cdRate, blocked: false, decision: .program,
                  expect: true, label: "HAL write does not upscale (multiplier 1)"),
            .init(want: 96_000, mix: StreamFormat.cdRate, dspOn: false, multiplier: 1,
                  followed: false, gated: 96_000, blocked: false, decision: .program,
                  expect: true, label: "hunt rate stays"),
            .init(want: StreamFormat.cdRate, mix: StreamFormat.cdRate, dspOn: false, multiplier: 1,
                  followed: false, gated: StreamFormat.cdRate, blocked: false, decision: .skipReadyMatched,
                  expect: true, label: "skip is not a program rewrite"),
            .init(want: 705_600, mix: 0, dspOn: false, multiplier: 1,
                  followed: false, gated: 705_600, blocked: true, decision: .program,
                  expect: false, label: "blocked Mix×L with no snap still fails program"),
            .init(want: 705_600, mix: StreamFormat.cdRate, dspOn: false, multiplier: 1,
                  followed: true, gated: StreamFormat.cdRate, blocked: true, decision: .skipMixPendingFinal,
                  expect: false, label: "resolve disagreement fails even when not programming"),
            .init(want: StreamFormat.dvdRate, mix: StreamFormat.cdRate, dspOn: false, multiplier: 1,
                  followed: false, gated: StreamFormat.cdRate, blocked: false, decision: .program,
                  expect: false, label: "gated rate must not differ on program"),
        ]
        for c in cases {
            #expect(EgressClock.wantAlreadyMatchesResolve(
                wantHz: c.want,
                mixHz: c.mix,
                dspOn: c.dspOn,
                multiplier: c.multiplier,
                followed: c.followed,
                gatedRate: c.gated,
                gatedBlocked: c.blocked,
                decision: c.decision
            ) == c.expect, "\(c.label)")
        }
        // Matching program does not trap.
        EgressClock.debugAssertWantAlreadyResolved(
            wantHz: StreamFormat.cdRate,
            mixHz: StreamFormat.cdRate,
            dspOn: false,
            followed: false,
            gatedRate: StreamFormat.cdRate,
            gatedBlocked: false,
            decision: .program
        )
    }

    @Test func dSPOffRestampBudgetPerGeneration() {
        #expect(Int(quantap_dsp_off_restamp_pipe_ready_off_play_usb_sets()) == 1)
        #expect(Int(quantap_dsp_off_restamp_rebuild_usb_sets(1, 0)) == 0)
        #expect(Int(quantap_dsp_off_restamp_rebuild_usb_sets(0, 0)) == 1)
        #expect(Int(quantap_dsp_off_restamp_rebuild_usb_sets(0, 1)) == 0, "mismatch after the Off program is not a second USB Set")
        #expect(Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(1)) == 1, "Mix live: play owns one Set; rebuild adds zero")
        #expect(Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(0)) == 1, "mismatch after the Off program still adds zero rebuild Sets")
        for n in [1, 3, 5] {
            #expect(Int(quantap_dsp_off_restamp_usb_sets_across_generations(Int32(n), 1)) == n, "\(n) Off gens → \(n) Sets (not 2N storm)")
        }
    }

    /// After the Off program, clock/client/ring mismatch does not add a rebuild Set.
    @Test func dSPOffRestampBudgetWhenMixNotLive() {
        #expect(Int(quantap_dsp_off_restamp_usb_sets_per_off_toggle(0)) == 1, "Off program is the only Set; rebuild does not Set again")
        #expect(Int(quantap_dsp_off_restamp_rebuild_usb_sets(0, 0)) == 1)
        #expect(Int(quantap_dsp_off_restamp_rebuild_usb_sets(0, 1)) == 0)
        for n in [1, 2, 4] {
            #expect(Int(quantap_dsp_off_restamp_usb_sets_across_generations(Int32(n), 0)) == n, "\(n) Off gens → \(n) Sets (play only)")
        }
        #expect(Int(quantap_dsp_off_restamp_usb_sets_across_generations(0, 0)) == 0)
        #expect(Int(quantap_dsp_off_restamp_usb_sets_across_generations(-3, 0)) == 0, "negative gens clamp to 0")
    }
}
