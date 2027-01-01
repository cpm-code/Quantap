import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

extension HALDeviceVolumeTests {
    @Test func dACMixHuntFadeFramesMatchSourceBlock() {
        #expect(MixHuntFade.outFrames == Int(quantapDSPSourceBlockFrames))
        #expect(MixHuntFade.inFrames == Int(quantapDSPSourceBlockFrames))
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
        #expect(UnitVolumeDACBump.caption(.peqNotLower) == "On · No headroom cut active")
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
        #expect(VolumeRowChrome.peqCapNote(pinsDecibels: true) == "Headroom compensation is active; raising the slider past this mark will not increase output level.")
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
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: false, decibels: "-24.0 dB", boost: "(+3.0 dB)") == "(+3.0 dB)")
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: true, decibels: "+0.0 dB", boost: "(+1.5 dB)") == "+0.0 dB (+1.5 dB)")
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: true, decibels: "+0.0 dB", boost: nil) == "+0.0 dB")
        #expect(VolumeRowChrome.decibelAccent(atPEQCap: false, decibels: "-27.0 dB", boost: nil) == nil)
        #expect(VolumeRowChrome.boostNote(decibels: 3.0) == "Headroom compensation is adding +3.0 dB to match bypass loudness.")
        #expect(VolumeRowChrome.boostNote(decibels: 0) == "")
        #expect(VolumeRowChrome.boostNote(decibels: nil) == "")
        let capNote = VolumeRowChrome.peqCapNote(pinsDecibels: true)
        #expect(
            VolumeRowChrome.volumeNote(capNote: capNote, boostDecibels: 1.5)
                == "Headroom compensation is adding +1.5 dB at the ceiling; raising the slider past this mark will not increase output level."
        )
        #expect(VolumeRowChrome.volumeNote(capNote: capNote, boostDecibels: nil) == capNote)
        #expect(VolumeRowChrome.volumeNote(capNote: capNote, boostDecibels: 0) == capNote)
        #expect(
            VolumeRowChrome.volumeNote(capNote: "", boostDecibels: 3.0)
                == "Headroom compensation is adding +3.0 dB to match bypass loudness."
        )
        #expect(VolumeRowChrome.volumeNote(capNote: "", boostDecibels: nil) == "")
        #expect(VolumeRowChrome.volumeNote(capNote: "", boostDecibels: 0) == "")
        let both = DACVolumeBoostBreakdown(eqDb: 4.0, ispDb: 3.0)
        let ispOnly = DACVolumeBoostBreakdown(eqDb: 0.0, ispDb: 3.0)
        let eqOnly = DACVolumeBoostBreakdown(eqDb: 4.0, ispDb: 0.0)
        #expect(
            VolumeRowChrome.volumeNote(capNote: "", boostDecibels: 7.0, breakdown: both)
                == "Headroom compensation is adding +7.0 dB (EQ +4.0 dB, ISP +3.0 dB) to match bypass loudness."
        )
        #expect(
            VolumeRowChrome.volumeNote(capNote: "", boostDecibels: 3.0, breakdown: ispOnly)
                == "Headroom compensation is adding +3.0 dB (ISP +3.0 dB) to match bypass loudness."
        )
        #expect(
            VolumeRowChrome.volumeNote(capNote: "", boostDecibels: 4.0, breakdown: eqOnly)
                == "Headroom compensation is adding +4.0 dB (EQ +4.0 dB) to match bypass loudness."
        )
        #expect(
            VolumeRowChrome.volumeNote(capNote: capNote, boostDecibels: 1.5, breakdown: both)
                == "Headroom compensation is adding +1.5 dB at the ceiling (EQ +4.0 dB, ISP +3.0 dB requested); raising the slider past this mark will not increase output level."
        )
        #expect(
            VolumeRowChrome.volumeNote(capNote: capNote, boostDecibels: nil, breakdown: both)
                == "Headroom compensation is active (EQ +4.0 dB, ISP +3.0 dB); raising the slider past this mark will not increase output level."
        )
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

    @Test @MainActor func dacVolumeRowShowsBoostSuffixAndAccent() {
        let session = StreamSession(preview: .idle)
        session.dsp.setIsUpsamplingEnabled(true)
        session.dsp.setUpsampleMultiplier(2)
        session.dsp.dspISPHeadroom = true
        session.volume.unitVolumeDACBumpEnabled = true
        session.volume.outputMuted = false
        session.volume.outputVolumeSafetyPercent = 100

        session.volume.outputVolume = 0.5
        session.volume.hardwareVolumeDecibels = -27.0
        #expect(session.volume.dacVolumeBoostBreakdown == DACVolumeBoostBreakdown(eqDb: 0, ispDb: 3.0))
        #expect(session.volume.dacVolumeBoostText == "(+3.0 dB)")
        #expect(session.volume.dacVolumeRow.hasSuffix("(+3.0 dB)"))
        let belowCapAccent = VolumeRowChrome.decibelAccent(
            atPEQCap: !session.volume.volumePEQCapChrome.note.isEmpty,
            decibels: session.volume.dacVolumeDecibelText,
            boost: session.volume.dacVolumeBoostText
        )
        #expect(belowCapAccent == "(+3.0 dB)")
        #expect(belowCapAccent.map { session.volume.dacVolumeRow.hasSuffix($0) } == true)

        session.volume.outputVolume = 1.0
        session.volume.hardwareVolumeDecibels = -0.01
        #expect(session.volume.dacVolumeDecibelText == "+0.0 dB")
        session.volume.hardwareVolumeDecibels = 0.0
        let atCapAccent = VolumeRowChrome.decibelAccent(
            atPEQCap: !session.volume.volumePEQCapChrome.note.isEmpty,
            decibels: session.volume.dacVolumeDecibelText,
            boost: session.volume.dacVolumeBoostText
        )
        #expect(atCapAccent != nil)
        #expect(atCapAccent.map { session.volume.dacVolumeRow.hasSuffix($0) } == true)

        session.volume.outputMuted = true
        #expect(session.volume.dacVolumeRow == "Mute")
        #expect(session.volume.dacVolumeBoostText == nil)
    }

    @Test func ispHeadroomNoticeFlags16BitAndRendererPaths() {
        #expect(DSPISPHeadroomChrome.notice(enabled: false, outputBits: 16, usesHTTPOut: true) == nil)
        #expect(DSPISPHeadroomChrome.notice(enabled: true, outputBits: 24, usesHTTPOut: false) == nil)
        #expect(DSPISPHeadroomChrome.notice(enabled: true, outputBits: 32, usesHTTPOut: false) == nil)

        let dac16 = DSPISPHeadroomChrome.notice(enabled: true, outputBits: 16, usesHTTPOut: false)
        #expect(dac16?.isWarning == true)
        #expect(dac16?.text == "16-bit output: −3 dB costs 0.5 bit SNR. Use 24-bit or 32-bit output for lossless headroom.")

        let renderer16 = DSPISPHeadroomChrome.notice(enabled: true, outputBits: 16, usesHTTPOut: true)
        #expect(renderer16?.isWarning == true)
        #expect(renderer16?.text == "16-bit renderer output: −3 dB costs 0.5 bit SNR and is not volume-compensated.")

        let renderer24 = DSPISPHeadroomChrome.notice(enabled: true, outputBits: 24, usesHTTPOut: true)
        #expect(renderer24?.isWarning == false)
        #expect(renderer24?.text == "Renderer path: output is 3 dB quieter (no local DAC reboost).")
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
