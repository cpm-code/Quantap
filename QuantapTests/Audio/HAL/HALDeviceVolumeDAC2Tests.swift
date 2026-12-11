import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

extension HALDeviceVolumeTests {
    @Test func dACIOPhaseMachineCoalescesRateStorms() {
        #expect(DACIOPhaseMachine.clock(.ready, target: StreamFormat.cdRate, want: StreamFormat.cdRate, matched: true) == .skipReadyMatched)
        #expect(DACIOPhaseMachine.clock(.settling, target: 96_000, want: 96_000) == .skipSettlingSame)
        #expect(DACIOPhaseMachine.clock(.settling, target: 96_000, want: 96_000, matched: true) == .skipSettlingSame)
        #expect(DACIOPhaseMachine.clock(.settling, target: StreamFormat.dvdRate, want: 96_000) == .program)
        #expect(DACIOPhaseMachine.clock(.ready, target: StreamFormat.cdRate, want: 96_000) == .program)
        #expect(!(DACIOPhaseMachine.mayEgress(.ready, target: 96_000, want: 96_000)))
        #expect(!(DACIOPhaseMachine.mayEgress(.settling, target: 96_000, want: 96_000, clockMatched: false, clientMatched: false)), "Settling owns in-flight program — coalesce when client still cleared")
        #expect(!(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .settling, targetHz: 96_000, wantHz: 96_000,
            clientRateMatched: false, clockMatched: false, downstream: .present
        )), "Settling must not Stop·Start again while client still cleared")
        #expect(DACIOPhaseMachine.mayEgress(.ready, target: StreamFormat.cdRate, want: 96_000, clockMatched: false, clientMatched: false))
        #expect(DACIOPhaseMachine.afterMuteStop() == .reopening)
        #expect(DACIOPhaseMachine.afterClockProgramBegan(wantHz: 96_000).phase == .settling)
        #expect(DACIOPhaseMachine.afterSettled(at: 96_000).phase == .ready)
        #expect(DACIOPhaseMachine.alreadySettled(
            phase: .ready, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate, downstream: .present
        ))
        #expect(!(DACIOPhaseMachine.alreadySettled(
            phase: .ready, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate, downstream: .absent
        )))
        #expect(DACIOPhaseMachine.shouldParkSilentKeepAUHAL(
            phase: .ready, targetHz: 705_600, downstream: .present, hasUnit: true
        ))
        #expect(!(DACIOPhaseMachine.shouldParkSilentKeepAUHAL(
            phase: .ready, targetHz: 705_600, downstream: .present, hasUnit: false
        )), "no unit → full teardown")
        #expect(!(DACIOPhaseMachine.shouldParkSilentKeepAUHAL(
            phase: .ready, targetHz: 0, downstream: .present, hasUnit: true
        )), "unknown owned R → full Stop")
        #expect(!(DACIOPhaseMachine.shouldParkSilentKeepAUHAL(
            phase: .ready, targetHz: 705_600, downstream: .absent, hasUnit: true
        )))
        #expect(!(DACIOPhaseMachine.shouldParkSilentKeepAUHAL(
            phase: .settling, targetHz: 705_600, downstream: .present, hasUnit: true
        )), "Settling target is not owned R — full Stop")
        #expect(!(DACIOPhaseMachine.shouldParkSilentKeepAUHAL(
            phase: .reopening, targetHz: 705_600, downstream: .present, hasUnit: true
        )), "Reopening is not owned R — full Stop")
        #expect(DACAUHALPolicy.mayParkSilentResume(
            parkedSilentKeepAUHAL: true,
            alreadySettledAtWant: true
        ), "park-silent + owned want → resume open-egress only")
        #expect(!(DACAUHALPolicy.mayParkSilentResume(
            parkedSilentKeepAUHAL: true,
            alreadySettledAtWant: false
        )), "unsettled want is not park-silent resume")
        #expect(!(DACAUHALPolicy.mayParkSilentResume(parkedSilentKeepAUHAL: false, alreadySettledAtWant: true)))
        #expect(DACIOPhaseMachine.clock(.ready, target: StreamFormat.cdRate, want: StreamFormat.cdRate) == .skipReadyMatched)
        #expect(DACIOPhaseMachine.clock(.ready, target: 0, want: StreamFormat.cdRate, downstream: .absent) == .program)
        #expect(!(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .ready, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate,
            clientRateMatched: true, clockMatched: true, downstream: .present
        )), "owned Hz + matched → skip Stop·Start (bit-width deferred)")
        #expect(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .ready, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate,
            clientRateMatched: false, clockMatched: false, downstream: .present
        ), "owned Hz with client/clock disagree → adopt (not soft reopen stale)")
        #expect(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .reopening, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate,
            clientRateMatched: false, clockMatched: true, downstream: .present
        ), "DSP-off stamp: clientSampleRate=0 while Mix owned → StreamFormat adopt")
        #expect(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .ready, targetHz: StreamFormat.cdRate, wantHz: StreamFormat.cdRate,
            clientRateMatched: false, clockMatched: false, downstream: .absent
        ))
        #expect(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .ready, targetHz: StreamFormat.cdRate, wantHz: 96_000,
            clientRateMatched: false, clockMatched: false, downstream: .present
        ))
        #expect(DACIOPhaseMachine.mayEgress(.ready, target: StreamFormat.cdRate, want: StreamFormat.cdRate, clockMatched: false, clientMatched: false), "owned Mix after stamp must still program when client cleared")
        #expect(DACIOPhaseMachine.mayEgress(.reopening, target: StreamFormat.cdRate, want: StreamFormat.cdRate, clientMatched: false), "DSP-off stamp Mute·Stop → Reopening + cleared client must program StreamFormat")
        #expect(!(DACIOPhaseMachine.mayEgress(.ready, target: StreamFormat.cdRate, want: StreamFormat.cdRate)), "owned + matched → no second USB")
        #expect(DACIOPhaseMachine.mayEgress(.ready, target: 0, want: StreamFormat.cdRate, clockMatched: false, clientMatched: false, downstream: .absent))
        #expect(DACIOPhaseMachine.shouldSkipMixPendingFinal(
            wantHz: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, finalHz: 705_600, downstream: .present
        ))
        #expect(!(DACIOPhaseMachine.shouldSkipMixPendingFinal(
            wantHz: 705_600, mixHz: StreamFormat.cdRate, finalHz: 705_600, downstream: .present
        )), "final Mix×L want must program")
        #expect(!(DACIOPhaseMachine.shouldSkipMixPendingFinal(
            wantHz: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, finalHz: 0, downstream: .present
        )), "unknown final → program Mix")
        #expect(!(DACIOPhaseMachine.shouldSkipMixPendingFinal(
            wantHz: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, finalHz: StreamFormat.cdRate, downstream: .present
        )), "final Mix → program Mix")
        #expect(DACIOPhaseMachine.clock(.ready, target: 0, want: StreamFormat.cdRate, mixHz: StreamFormat.cdRate, finalHz: 705_600) == .skipMixPendingFinal)
        #expect(DACIOPhaseMachine.clock(.ready, target: 0, want: 705_600, mixHz: StreamFormat.cdRate, finalHz: 705_600) == .program)
        #expect(!(DACIOPhaseMachine.mayEgress(.ready, target: 0, want: StreamFormat.cdRate, clockMatched: false, clientMatched: false, mixHz: StreamFormat.cdRate, finalHz: 705_600)))
        #expect(DACIOPhaseMachine.mayEgress(.ready, target: 0, want: 705_600, clockMatched: false, clientMatched: false, mixHz: StreamFormat.cdRate, finalHz: 705_600))
        #expect(!(DACIOPhaseMachine.mayRestartAUHAL(
            phase: .ready, targetHz: 0, wantHz: StreamFormat.cdRate,
            clientRateMatched: false, clockMatched: false, downstream: .present,
            mixHz: StreamFormat.cdRate, finalHz: 705_600
        )))
        let lost = DACIOPhaseMachine.afterDownstreamLost()
        #expect(lost.phase == .ready)
        #expect(lost.targetHz == 0)
    }
}

extension HALDeviceVolumeTests {
    @Test func dACFadeAndSameRateAdoptPolicy() {
        #expect(DACIOPhaseMachine.shouldFadeOutBeforeSilentHold(
            egressAccepting: true, gain: 1
        ), "audible clock-only / toggle must fade out")
        #expect(DACIOPhaseMachine.shouldFadeOutBeforeSilentHold(egressAccepting: true, gain: 0.01))
        #expect(!(DACIOPhaseMachine.shouldFadeOutBeforeSilentHold(
            egressAccepting: true, gain: 0
        )), "already digital zero — no fade")
        #expect(!(DACIOPhaseMachine.shouldFadeOutBeforeSilentHold(
            egressAccepting: false, gain: 1
        )), "egress already held — no fade")
        #expect(!(DACIOPhaseMachine.shouldMuteFadeOnPipeAdopt(
            rateOwned: true, digitallySilent: false
        )), "same-rate audible adopt — no mute/fade dip")
        #expect(DACIOPhaseMachine.shouldMuteFadeOnPipeAdopt(
            rateOwned: true, digitallySilent: true
        ), "held silent still restores via fade-in path")
        #expect(DACIOPhaseMachine.shouldMuteFadeOnPipeAdopt(
            rateOwned: false, digitallySilent: false
        ), "rate change still mutes/fades")
        #expect(MixHuntFade.outFrames == Int(quantapDSPSourceBlockFrames))
        #expect(MixHuntFade.inFrames == Int(quantapDSPSourceBlockFrames))
    }

    /// Timeout without USB physical stays Settling at requested A. Same-R
    /// storms `skipSettlingSame`. A later different want B is `.program`.
    @Test func dACIOPhaseTimeoutReadyAtAProgramsDifferentWant() {
        struct Row {
            var label: String
            var requestedHz: Double
            var wantHz: Double
            var alreadyMatched: Bool
            var mixHz: Double = 0
            var finalHz: Double = 0
            var decision: DACIOPhaseMachine.ClockDecision
        }
        let rows: [Row] = [
            Row(
                label: "timeout Settling at A, storm want A",
                requestedHz: 96_000, wantHz: 96_000, alreadyMatched: false,
                decision: .skipSettlingSame
            ),
            Row(
                label: "timeout Settling at A, device already at A",
                requestedHz: 96_000, wantHz: 96_000, alreadyMatched: true,
                decision: .skipSettlingSame
            ),
            Row(
                label: "timeout Settling at A, want B",
                requestedHz: 96_000, wantHz: StreamFormat.cdRate, alreadyMatched: false,
                decision: .program
            ),
            Row(
                label: "timeout Settling at 44.1, want 48",
                requestedHz: StreamFormat.cdRate, wantHz: StreamFormat.dvdRate, alreadyMatched: false,
                decision: .program
            ),
            Row(
                label: "timeout Settling at 176.4, want 88.2",
                requestedHz: 176_400, wantHz: 88_200, alreadyMatched: false,
                decision: .program
            ),
            Row(
                label: "sub-hertz still the same-R storm",
                requestedHz: StreamFormat.cdRate, wantHz: 44_100.4, alreadyMatched: false,
                decision: .skipSettlingSame
            ),
            Row(
                label: "1 Hz apart is a different want",
                requestedHz: StreamFormat.dvdRate, wantHz: 48_001, alreadyMatched: false,
                decision: .program
            ),
            Row(
                label: "USB already at B stays skipReadyMatched",
                requestedHz: 96_000, wantHz: StreamFormat.cdRate, alreadyMatched: true,
                decision: .skipReadyMatched
            ),
            Row(
                label: "different want that is pending Mix stays skipped",
                requestedHz: 176_400, wantHz: StreamFormat.cdRate, alreadyMatched: false,
                mixHz: StreamFormat.cdRate, finalHz: 176_400,
                decision: .skipMixPendingFinal
            ),
            Row(
                label: "sub-floor want is not a program",
                requestedHz: 96_000, wantHz: 32_000, alreadyMatched: false,
                decision: .skipReadyMatched
            ),
            Row(
                label: "non-finite want is not a program",
                requestedHz: 96_000, wantHz: .nan, alreadyMatched: false,
                decision: .skipReadyMatched
            ),
        ]
        guard let lock = rows.first(where: { $0.label == "timeout Settling at A, want B" }) else {
            Issue.record("missing timeout Settling at A, want B row")
            return
        }
        #expect(lock.requestedHz == 96_000)
        #expect(lock.wantHz == StreamFormat.cdRate)
        #expect(!(lock.alreadyMatched))
        #expect(lock.decision == .program)
        let matched = DACIOPhaseMachine.afterPhysicalSettle(wantHz: 96_000, physicalHz: 96_000)
        #expect(matched.phase == .ready)
        #expect(abs((matched.targetHz) - 96_000) <= 0.001)
        let missed = DACIOPhaseMachine.afterPhysicalSettle(wantHz: 96_000, physicalHz: StreamFormat.cdRate)
        #expect(missed.phase == .settling)
        #expect(abs((missed.targetHz) - 96_000) <= 0.001)
        let unknown = DACIOPhaseMachine.afterPhysicalSettle(wantHz: 96_000, physicalHz: nil)
        #expect(unknown.phase == .settling)
        var programs = 0
        var skips = 0
        for row in rows {
            let settled = DACIOPhaseMachine.afterPhysicalSettle(wantHz: row.requestedHz, physicalHz: nil)
            #expect(settled.phase == .settling, "\(row.label)")
            #expect(abs((settled.targetHz) - (row.requestedHz)) <= 0.001, "\(row.label)")
            #expect(row.requestedHz >= StreamFormat.minRate, "\(row.label)")
            let got = DACIOPhaseMachine.clock(settled.phase, target: settled.targetHz, want: row.wantHz, matched: row.alreadyMatched, mixHz: row.mixHz, finalHz: row.finalHz)
            #expect(got == row.decision, "\(row.label)")
            if row.decision == .program {
                programs += 1
                #expect(!(DACIOPhaseMachine.ratesMatch(row.requestedHz, row.wantHz)), "\(row.label)")
            } else {
                skips += 1
            }
        }
        #expect(programs == 4)
        #expect(skips == 7)
        #expect(rows.count == programs + skips)
    }
}

extension HALDeviceVolumeTests {
    @Test func unitVolumeDACBumpIsOffUnlessPEQLowersAndTheDACHasRoom() {
        #expect(UnitVolumeDACBump.defaultEnabled)
        #expect(abs((UnitVolumeDACBump.epsilonDb) - 0.05) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.decibels(enabled: false, peqLowersDb: 6, headroomDb: 12)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: 3)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: 0)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: -0.04)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: .nan)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: -6)) - 6) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.headroomDb(currentDb: -20, ceilingDb: 0)) - 20) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.headroomDb(currentDb: .nan, ceilingDb: 0)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.headroomDb(currentDb: 0, ceilingDb: 0)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.headroomDb(currentDb: -0.04, ceilingDb: 0)) - 0) <= 1e-9)
        #expect(abs((UnitVolumeDACBump.headroomDb(currentDb: -8, ceilingDb: -2)) - 6) <= 1e-9)

        let rows: [(String, UnitVolumeDACBump.Decision)] = [
            ("off ignores a real cut", UnitVolumeDACBump.decision(
                enabled: false, dspOn: true, hearing: true,
                levelDb: -6, currentDb: -20, ceilingDb: 0
            )),
            ("software volume matches the USB bump", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: -6, currentDb: -20, ceilingDb: 0
            )),
            ("dsp off", UnitVolumeDACBump.decision(
                enabled: true, dspOn: false, hearing: true,
                levelDb: -6, currentDb: -20, ceilingDb: 0
            )),
            ("bypass", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: false,
                levelDb: -6, currentDb: -20, ceilingDb: 0
            )),
            ("boost is not a lowering", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: 4, currentDb: -20, ceilingDb: 0
            )),
            ("non-finite peak", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: .infinity, currentDb: -20, ceilingDb: 0
            )),
            ("dac already full", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: -6, currentDb: 0, ceilingDb: 0
            )),
            ("non-finite slider", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: -6, currentDb: .nan, ceilingDb: 0
            )),
            ("partial headroom", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: -6, currentDb: -2, ceilingDb: 0
            )),
            ("full cut fits", UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: -6, currentDb: -20, ceilingDb: 0
            )),
        ]
        #expect(rows[0].1 == .off)
        #expect(rows[1].1 == .bumped(6))
        #expect(rows[2].1 == .peqNotLower)
        #expect(rows[3].1 == .peqNotLower)
        #expect(rows[4].1 == .peqNotLower)
        #expect(rows[5].1 == .peqNotLower)
        #expect(rows[6].1 == .dacFull)
        #expect(rows[7].1 == .dacFull)
        #expect(rows[8].1 == .bumped(2))
        #expect(rows[9].1 == .bumped(6))
        #expect(UnitVolumeDACBump.caption(.off) == "Off")
        #expect(UnitVolumeDACBump.caption(.needsHardware) == "On · DAC volume is not in use")
        #expect(UnitVolumeDACBump.caption(.peqNotLower) == "On · PEQ is not quieter than bypass")
        #expect(UnitVolumeDACBump.caption(.dacFull) == "On · DAC volume is already full")
        #expect(UnitVolumeDACBump.caption(.bumped(6)) == "On · DAC +6.0 dB")
        #expect(UnitVolumeDACBump.caption(
            UnitVolumeDACBump.decision(
                enabled: true, dspOn: true, hearing: true,
                levelDb: -6, currentDb: -20, ceilingDb: 0
            )
        ) == "On · DAC +6.0 dB")
        let range: ClosedRange<Float> = -60...0
        let pinnedSlider = HALDeviceVolume.scalar(decibels: -30, range: range)
        #expect(UnitVolumeDACBump.capPinsDecibels(
            slider: pinnedSlider, lowersDb: 40, range: range, ceilingDb: -12
        ))
        #expect(!(UnitVolumeDACBump.capPinsDecibels(
            slider: pinnedSlider, lowersDb: 6, range: range, ceilingDb: 0
        )))
        #expect(!(UnitVolumeDACBump.capPinsDecibels(
            slider: .nan, lowersDb: 12, range: range, ceilingDb: 0
        )))
        #expect(VolumeRowChrome.peqCapNote(pinsDecibels: true) == "PEQ fills this cap. A higher percent will not raise the dB.")
        #expect(VolumeRowChrome.peqCapNote(pinsDecibels: false) == "")
        #expect(UnitVolumeDACBump.capMarkPercent(lowersDb: 6, range: range, ceilingDb: -36, safetyPercent: 40) == 30)
        #expect(UnitVolumeDACBump.capMarkPercent(lowersDb: 0, range: range, ceilingDb: 0, safetyPercent: 100) == nil)
        #expect(UnitVolumeDACBump.capMarkPercent(lowersDb: 6, range: range, ceilingDb: 0, safetyPercent: 40) == nil)
        #expect(VolumeRowChrome.markFraction(markPercent: 30, capPercent: 40) == 0.75)
        #expect(VolumeRowChrome.markFraction(markPercent: 0, capPercent: 40) == 0)
        #expect(VolumeRowChrome.markFraction(markPercent: 40, capPercent: 40) == nil)
        #expect(VolumeRowChrome.markFraction(markPercent: nil, capPercent: 40) == nil)
        #expect(VolumeRowChrome.markFraction(markPercent: 10, capPercent: 0) == nil)
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: true, decibels: "-12.0 dB") == "-12.0 dB")
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: false, decibels: "-12.0 dB") == nil)
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: true, decibels: nil) == nil)
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: true, decibels: "") == nil)
        #expect(VolumeRowChrome.rowHelp(base: "Volume", note: "note") == "Volume note")
        #expect(VolumeRowChrome.rowHelp(base: "Volume", note: "") == "Volume")
        for row in rows {
            let caption = UnitVolumeDACBump.caption(row.1)
            #expect(!(caption.isEmpty), "\(row.0)")
        }

        let slider = HALDeviceVolume.scalar(decibels: -30, range: range)
        #expect(abs((UnitVolumeDACBump.scalar(slider: slider, bumpDb: 0, range: range, ceilingDb: 0)) - slider) <= 1e-12)
        let raised = UnitVolumeDACBump.scalar(slider: slider, bumpDb: 6, range: range, ceilingDb: 0)
        #expect(abs((HALDeviceVolume.decibels(scalar: raised, range: range)) - -24) <= 0.5)
        let capped = UnitVolumeDACBump.scalar(slider: slider, bumpDb: 40, range: range, ceilingDb: -12)
        #expect(HALDeviceVolume.decibels(scalar: capped, range: range) <= -12)
        #expect(abs((HALDeviceVolume.decibels(scalar: capped, range: range)) - -12) <= 0.5)

        let trimOnly = unitVolumeCurve(trim: -6, band: nil)
        let trimPeak = unitVolumePeak(trimOnly)
        #expect(abs(trimPeak - -6) <= 0.2)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: trimPeak)) - 6) <= 0.2)

        let boost = unitVolumeCurve(trim: 0, band: (kind: .peak, gain: 6))
        let boostPeak = unitVolumePeak(boost)
        #expect(boostPeak > 3)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: boostPeak)) - 0) <= 1e-9)

        let notch = unitVolumeCurve(trim: 0, band: (kind: .peak, gain: -12))
        let notchPeak = unitVolumePeak(notch)
        #expect(notchPeak > -1)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: notchPeak)) - 0) <= 1e-9)

        var graphic = DSPToneCurve(
            on: true,
            trimDb: 0,
            bands: [],
            graphicNodes: [
                DSPToneGraphicNode(hz: 30, db: -4),
                DSPToneGraphicNode(hz: 1_000, db: -4),
                DSPToneGraphicNode(hz: 16_000, db: -4),
            ]
        )
        graphic = graphic.clamped(sampleRate: StreamFormat.dvdRate)
        let graphicPeak = unitVolumePeak(graphic)
        #expect(abs(graphicPeak - -4) <= 0.2)
        #expect(abs((UnitVolumeDACBump.peqLowersDb(levelDb: graphicPeak)) - 4) <= 0.2)
        #expect(abs(unitVolumeLevel(graphic) - -4) <= 0.4)
        #expect(abs(unitVolumeLevel(trimOnly) - -6) <= 0.2)

        let notchLevel = unitVolumeLevel(notch)
        #expect(notchLevel < -0.2)
        #expect(notchLevel > -6)
        #expect(UnitVolumeDACBump.peqLowersDb(levelDb: notchLevel) > 0.2)

        let shaped = unitVolumeCurve(trim: -6, band: (kind: .peak, gain: 6))
        #expect(unitVolumePeak(shaped) > -1)
        let shapedLevel = unitVolumeLevel(shaped)
        #expect(shapedLevel < -2)
        let shapedBump = UnitVolumeDACBump.peqLowersDb(levelDb: shapedLevel)
        #expect(shapedBump > 2)
        #expect(UnitVolumeDACBump.decision(
            enabled: true, dspOn: true, hearing: true,
            levelDb: shapedLevel, currentDb: -40, ceilingDb: 0
        ) == .bumped(shapedBump))
    }

    func unitVolumeCurve(
        trim: Double,
        band: (kind: DSPToneKind, gain: Double)?
    ) -> DSPToneCurve {
        var curve = DSPToneCurve.default
        curve.on = true
        curve.trimDb = trim
        curve.bands = curve.bands.enumerated().map { index, row in
            var next = row
            next.enabled = band != nil && index == 0
            if index == 0, let band {
                next.kind = band.kind
                next.frequency = 1_000
                next.gainDb = band.gain
                next.q = 1
                next.topology = .cookbook
            }
            return next
        }
        return curve.clamped(sampleRate: StreamFormat.dvdRate)
    }

    func unitVolumeLevel(_ curve: DSPToneCurve) -> Double {
        DSPParametricEQ.meanLevelDb(curve, sampleRate: StreamFormat.dvdRate, minHz: DSPToneBand.minHz, maxHz: 20_000)
    }

    func unitVolumePeak(_ curve: DSPToneCurve) -> Double {
        DSPParametricEQ.peakMagnitude(curve, sampleRate: StreamFormat.dvdRate, minHz: DSPToneBand.minHz, maxHz: 20_000).db
    }

    @Test func speakerInTheNameIsNotBuiltin() {
        #expect(HALAudioDevice.deviceIsBuiltin(name: "USB DAC", transport: 0x626C_746E))
        #expect(!(HALAudioDevice.deviceIsBuiltin(name: "USB DAC", transport: 0)))
        #expect(HALAudioDevice.nameLooksBuiltin("MacBook Pro Speakers"))
        #expect(HALAudioDevice.nameLooksBuiltin("Built-in Output"))
        #expect(!(HALAudioDevice.nameLooksBuiltin("USB Audio Speaker")))
        #expect(!(HALAudioDevice.nameLooksBuiltin("External Speaker")))
    }
}
