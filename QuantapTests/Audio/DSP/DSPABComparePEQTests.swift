@testable import Quantap
import Testing

extension DSPABCompareTests {
    @Test func pEQPresetEligibility() throws {
        let flat = DSPToneUserConfig.factory[0]
        let phones = try #require(DSPToneUserConfig.factory.first { $0.curve.isShaping })
        #expect(!(flat.curve.isShaping))
        #expect(DSPABCompare.verdictShort(.peq(flat.id), shaping: true, peqPreset: flat) == .block(Int32(quantapDSPABBlockPEQNotShaping), liveL: 4, wantL: 4))
        #expect(DSPABCompare.verdictShort(.peq(phones.id), shaping: true, peqPreset: phones) == .allow)
    }

    @Test func sameAutoModeMatchesLiveL() {
        #expect(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 0,
            presetResolvedL: 1
        ))
        #expect(DSPABCompare.resolvedLMatches(
            liveMode: 4,
            liveL: 4,
            presetMode: 4,
            presetResolvedL: 4
        ))
        #expect(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 8,
            presetResolvedL: 8
        ))
        #expect(!(DSPABCompare.resolvedLMatches(
            liveMode: 0,
            liveL: 8,
            presetMode: 4,
            presetResolvedL: 4
        )))
    }

    @Test func modeCopyNamesHearingAndTarget() {
        #expect(DSPABCopy.modeRow(
            interpLabel: "Live",
            peqLabel: "Live",
            output: Int32(quantapDSPABOutputLiveFIR),
            designing: false,
            filling: false
        ) == "Live · Live")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Bypass",
            peqLabel: "Live",
            output: Int32(quantapDSPABOutputHold),
            designing: false,
            filling: false
        ) == "Hearing Hold")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Linear-phase",
            peqLabel: "Live",
            output: Int32(quantapDSPABOutputLiveFIR),
            designing: false,
            filling: false
        ) == "Linear-phase · Live")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Linear-phase",
            peqLabel: "Harman",
            output: Int32(quantapDSPABOutputDual),
            designing: false,
            filling: false
        ) == "Hearing Linear-phase · Harman")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Live",
            peqLabel: "Bypass",
            output: Int32(quantapDSPABOutputDual),
            designing: false,
            filling: true
        ) == "Live · Bypass · filling")
        #expect(DSPABCopy.modeRow(
            interpLabel: "Live",
            peqLabel: "Transient bandwidth",
            output: Int32(quantapDSPABOutputDual),
            designing: true,
            filling: false
        ) == "Live · Transient bandwidth · designing")
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for designing in [false, true] {
                for filling in [false, true] {
                    let row = DSPABCopy.modeRow(
                        interpLabel: "A",
                        peqLabel: "B",
                        output: output,
                        designing: designing,
                        filling: filling
                    )
                    #expect(!(row.isEmpty), "\(output) d=\(designing) f=\(filling)")
                    if designing {
                        #expect(row.contains("designing"), "\(row)")
                    } else if filling {
                        #expect(row.contains("filling"), "\(row)")
                    }
                }
            }
        }
        #expect(DSPABCopy.cardStatus(
            dspOn: false,
            output: Int32(quantapDSPABOutputDual),
            interpLabel: "Linear-phase",
            peqLabel: "Live"
        ) == "Idle")
        #expect(DSPABCopy.cardStatus(
            dspOn: true,
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Linear-phase",
            peqLabel: "Live"
        ) == "On")
        #expect(DSPABCopy.cardStatus(
            dspOn: true,
            output: Int32(quantapDSPABOutputHold),
            interpLabel: "Bypass",
            peqLabel: "Live"
        ) == "Hold")
        #expect(DSPABCopy.cardStatus(
            dspOn: true,
            output: Int32(quantapDSPABOutputDual),
            interpLabel: "Live",
            peqLabel: "Bypass"
        ) == DSPABCopy.outlineTitle + " Live · Bypass")
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for dspOn in [false, true] {
                let status = DSPABCopy.cardStatus(dspOn: dspOn, output: output, interpLabel: "I", peqLabel: "P")
                #expect(!(status.isEmpty), "\(output) on=\(dspOn)")
                if !dspOn { #expect(status == "Idle") }
            }
        }
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputDual),
            interpLabel: "Linear-phase",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true
        ) == nil)
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputHold),
            interpLabel: "Bypass",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true
        ) == nil)
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: true,
            peqOn: true
        ) == "PEQ Bypass")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true
        ) == "PEQ")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true,
            toneBadge: "GEQ"
        ) == "GEQ")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true,
            toneBadge: "IR"
        ) == "IR")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: true,
            peqOn: true,
            toneBadge: "GEQ",
            toneActiveBadge: "GEQ · Linear"
        ) == "GEQ Bypass")
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: true,
            toneBadge: "GEQ",
            toneActiveBadge: "GEQ · Linear"
        ) == "GEQ · Linear")
        let geqLinear = DSPToneCurve(
            on: true,
            trimDb: 0,
            bands: [],
            graphicNodes: [
                DSPToneGraphicNode(hz: 100, db: 0),
                DSPToneGraphicNode(hz: 1_000, db: 0),
            ],
            convolution: nil,
            linearPhase: true
        )
        var geqMin = geqLinear
        geqMin.linearPhase = false
        let peqLinear = DSPToneCurve(on: true, trimDb: 0, bands: [], graphicNodes: [], convolution: nil, linearPhase: true)
        var peqMin = peqLinear
        peqMin.linearPhase = false
        let irCurve = DSPToneCurve(
            on: true,
            trimDb: 0,
            bands: [],
            graphicNodes: [],
            convolution: DSPToneConvolution(
                id: UUID(),
                name: "Test",
                fileName: "test.wav",
                fileSampleRate: 48_000,
                channelCount: 1,
                tapCountAtFileRate: 1_024
            )
        )
        #expect(geqLinear.cardActiveBadge == "GEQ · Linear")
        #expect(geqMin.cardActiveBadge == "GEQ · Min")
        #expect(peqLinear.cardActiveBadge == "PEQ · Linear")
        #expect(peqMin.cardActiveBadge == "PEQ · Min")
        #expect(irCurve.cardActiveBadge == "IR")
        var health = DSPLoopHealth()
        health.tapHz = 48_000
        health.peqDelaySamples = 4_800
        health.limitDelaySamples = 480
        #expect(abs(health.eqDelaySeconds(fallbackRate: 44_100) - 0.1) < 1e-9)
        #expect(abs(health.limiterDelaySeconds(fallbackRate: 44_100) - 0.01) < 1e-9)
        #expect(abs(health.totalDelaySeconds(interpolatorSeconds: 0.02, fallbackRate: 44_100) - 0.13) < 1e-9)
        #expect(DSPABCopy.cardBadge(
            output: Int32(quantapDSPABOutputLiveFIR),
            interpLabel: "Live",
            peqLabel: "Live",
            cheapCurveOff: false,
            peqOn: false
        ) == nil)
        for output in [
            Int32(quantapDSPABOutputLiveFIR),
            Int32(quantapDSPABOutputHold),
            Int32(quantapDSPABOutputDual),
        ] {
            for cheap in [false, true] {
                for peqOn in [false, true] {
                    let badge = DSPABCopy.cardBadge(
                        output: output,
                        interpLabel: "I",
                        peqLabel: "P",
                        cheapCurveOff: cheap,
                        peqOn: peqOn
                    )
                    switch output {
                    case Int32(quantapDSPABOutputHold), Int32(quantapDSPABOutputDual):
                        #expect(badge == nil, "\(output)")
                    case Int32(quantapDSPABOutputLiveFIR):
                        if cheap || peqOn {
                            #expect(badge != nil, "live cheap=\(cheap) peq=\(peqOn)")
                        } else {
                            #expect(badge == nil)
                        }
                    default:
                        break
                    }
                }
            }
        }
    }

    @MainActor
    @Test func overwriteActiveComparePEQPresetBumpsGeneration() {
        let session = StreamSession(preview: .streaming)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspTone = DSPToneCurve(on: true, trimDb: 0, bands: [
            DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 3.0, q: 1.0),
        ])
        #expect(session.saveDSPToneUserConfig(named: "CustomB"))
        let presetID = session.dsp.dspToneUserConfigs.first { $0.name == "CustomB" }?.id
        #expect(presetID != nil)
        session.dspAB.abArmed = true
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = presetID
        let genBefore = session.dspAB.abCompareToneGen

        session.dsp.dspTone = DSPToneCurve(on: true, trimDb: -1.5, bands: [
            DSPToneBand(enabled: true, kind: .peak, frequency: 1_000, gainDb: 4.5, q: 1.0),
        ])
        #expect(session.saveDSPToneUserConfig(named: "customb"))
        #expect(session.dspAB.abCompareToneGen == genBefore &+ 1)
    }

    @Test(arguments: [
        (trials: 0, correct: 0, wantP: 1.0),
        (trials: 10, correct: 0, wantP: 1.0),
        (trials: 10, correct: 10, wantP: pow(0.5, 10)),
        (trials: 1, correct: 1, wantP: 0.5),
    ])
    func abxSessionPValueBoundaries(_ c: (trials: Int, correct: Int, wantP: Double)) {
        var abx = DSPABXSession()
        if c.trials > 0 {
            abx.start(totalTrials: c.trials, nextRandom: { true })
            for i in 0..<c.trials {
                let guess = i < c.correct
                abx.vote(guessIsB: guess, nextRandom: { true })
            }
            #expect(!abx.isRunning)
            #expect(abx.isRevealed)
        }
        #expect(abs(abx.pValue - c.wantP) < 1e-12)
    }

    @Test func abxSessionStartClampsTrialsVoteNoOpAndRevealEarly() {
        var abx = DSPABXSession()
        abx.revealEarly()
        #expect(!abx.isRevealed)
        abx.vote(guessIsB: true)
        #expect(abx.trials.isEmpty)

        abx.start(totalTrials: 0, nextRandom: { false })
        #expect(abx.totalTrials == 1)
        abx.start(totalTrials: 999, nextRandom: { true })
        #expect(abx.totalTrials == 50)
        #expect(abx.isRunning)
        #expect(abx.effectiveListenIsB(for: .a) == false)
        #expect(abx.effectiveListenIsB(for: .b) == true)
        #expect(abx.effectiveListenIsB(for: .x) == true)

        abx.vote(guessIsB: true, nextRandom: { false })
        abx.revealEarly()
        #expect(!abx.isRunning)
        #expect(abx.isRevealed)
        let countAfterReveal = abx.trials.count
        abx.vote(guessIsB: false)
        #expect(abx.trials.count == countAfterReveal)

        abx.reset()
        #expect(abx.trials.isEmpty)
        #expect(!abx.isRunning)
        #expect(!abx.isRevealed)
    }

    @Test @MainActor func coordinatorABDisarmCompareGainClampingAndCrossfeedFallback() {
        let session = StreamSession()
        session.setDSPABCompareGainDb(25.0)
        #expect(session.dspAB.abCompareGainDb == 12.0)
        session.setDSPABCompareGainDb(-25.0)
        #expect(session.dspAB.abCompareGainDb == -12.0)

        session.setDSPABCompareCrossfeed(9_999)
        #expect(session.dspAB.abCompareCrossfeedCode == 0)
        session.setDSPABCompareCrossfeed(-1)
        #expect(session.dspAB.abCompareCrossfeedCode == -1)

        session.dspAB.abArmed = true
        session.dspAB.abMode = .abx
        session.dspAB.abListen = .x
        session.dspAB.abx.start(totalTrials: 4, nextRandom: { true })
        session.clearDSPAB()
        #expect(!session.dspAB.abArmed)
        #expect(session.dspAB.abMode == .ab)
        #expect(session.dspAB.abListen == .a)
        #expect(session.dspAB.abx.trials.isEmpty)
        #expect(session.dspAB.dspABInterpSlot == .live)
        #expect(session.dspAB.dspABPEQSlot == .live)

        session.autoLevelMatchDSPAB()
        #expect(abs(session.dspAB.abCompareGainDb) <= 12.0)
    }

    @Test(arguments: [
        (interp: DSPABSlot.live, peq: DSPABSlot.live, toneShaping: false, running: false),
        (interp: DSPABSlot.live, peq: DSPABSlot.bypass, toneShaping: true, running: true),
        (interp: DSPABSlot.preset, peq: DSPABSlot.live, toneShaping: true, running: true),
        (interp: DSPABSlot.bypass, peq: DSPABSlot.bypass, toneShaping: false, running: true),
    ])
    @MainActor func abModelOutputAndCostMatrix(
        _ c: (interp: DSPABSlot, peq: DSPABSlot, toneShaping: Bool, running: Bool)
    ) {
        let session = StreamSession(preview: .idle)
        session.dspAB.abArmed = c.interp != .live || c.peq != .live
        session.dspAB.dspABInterpSlot = c.interp
        session.dspAB.dspABPEQSlot = c.peq
        let output = session.dspAB.dspABEffectiveOutput
        let usesSecond = session.dspAB.dspABUsesSecondInterpolator
        let secondLive = session.dspAB.dspABSecondInterpolatorLive
        let caption = session.dspAB.dspABCostCaption
        #expect(usesSecond == (output == Int32(quantapDSPABOutputDual)))
        if !c.running {
            #expect(!secondLive)
        }
        #expect(!caption.isEmpty)
    }

    @Test @MainActor func dspParametersSettersUserConfigClampAndDiagnosticRestore() async {
        let session = StreamSession(preview: .idle)
        session.dsp.setUpsampleFilterLength(127)
        session.dsp.setDSPPassband(.steep)
        session.dsp.setDSPAllowImaging(true)
        session.dsp.applyDSPSoloDelta(true)
        session.dsp.setDSPPhase(.minimum)
        session.dsp.setDSPPrototype(.kaiser)
        session.dsp.setDSPPhaseMath(session.dsp.dspPhaseMath)
        session.dsp.setDSPHybridSplit(session.dsp.dspHybridSplit)
        session.dsp.setDSPConvolve(session.dsp.dspConvolve)

        let cfg = DSPUserConfig(
            id: UUID(),
            name: "Custom",
            isUpsamplingEnabled: true,
            upsampleMultiplierMode: session.dsp.upsampleMultiplierMode,
            taps: 16_384,
            phase: .linear,
            passband: .steep,
            allowImaging: false,
            prototype: .hann,
            phaseMath: session.dsp.dspPhaseMath,
            hybridSplit: session.dsp.dspHybridSplit,
            convolve: session.dsp.dspConvolve
        )
        session.dsp.applyDSPUserConfig(cfg)
        #expect(session.dsp.upsampleFilterLength == 16_384)
        #expect(session.dsp.dspPhase == DSPPhase.linear)
        _ = session.dsp.applyDSPClamp()

        let snap = EngineDiagnosticSnapshot(
            dspEnabled: false,
            toneABBypass: true,
            toneShaping: false,
            outputVolume: 0.5,
            allowAboveSafety: false,
            outputMuted: true,
            always24BitPipe: true,
            always32BitPipe: false
        )
        await session.dsp.restoreDiagnosticSnapshot(snap, rebuildPipe: false)
        #expect(session.volume.outputMuted == true)
        #expect(session.dsp.always24BitPipe == true)
        session.diagnostics.bitExactDiagnosticPipeFormat = StreamFormat(sampleRate: 48_000, bitDepth: 24, channels: 2)
        await session.dsp.restoreDiagnosticPipeFormat(rebuild: false)
        #expect(session.diagnostics.bitExactDiagnosticPipeFormat == nil)
    }

    @Test @MainActor func autoLevelMatchSignAndClearResetAndLoudnessGate() {
        let session = StreamSession(preview: .idle)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.dspLoudnessEnabled = true
        session.dsp.dspLoudnessRefDb = 0.0
        session.volume.outputVolume = 0.25

        var boosted = DSPToneCurve.default
        boosted.on = true
        boosted.trimDb = 6.0

        session.dsp.dspTone = boosted
        session.dspAB.dspABPEQSlot = .bypass
        session.autoLevelMatchDSPAB()
        #expect(session.dspAB.abCompareGainDb > 4.0)

        let preset = DSPToneUserConfig(id: UUID(), name: "Boosted", curve: boosted)
        session.dsp.dspToneUserConfigs = [preset]
        session.dsp.dspTone = .default
        session.dspAB.dspABPEQSlot = .preset
        session.dspAB.dspABPEQPresetID = preset.id
        session.autoLevelMatchDSPAB()
        #expect(session.dspAB.abCompareGainDb < -4.0)

        session.dspAB.abCompareCrossfeedCode = 2
        session.clearDSPAB()
        #expect(session.dspAB.abCompareGainDb == 0.0)
        #expect(session.dspAB.abCompareCrossfeedCode == -1)

        session.lan.setOutputModeState(.localDAC)
        #expect(quantap_loudness_code_enabled(session.currentLoudnessCode()) == 1)
        session.lan.setOutputModeState(.remoteRenderer)
        session.lan.setLANMonitorEnabledState(false)
        #expect(quantap_loudness_code_enabled(session.currentLoudnessCode()) == 0)
    }
}
