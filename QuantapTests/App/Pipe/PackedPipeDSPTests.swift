@testable import Quantap
import XCTest

extension PackedPipeTests {
    func testDSPOutputDepthPickerNeverEmits16() {
        XCTAssertEqual(DSPOutputDepth.allowed(rendererMax: 16), [])
        XCTAssertEqual(DSPOutputDepth.allowed(rendererMax: 24), [24])
        XCTAssertEqual(DSPOutputDepth.allowed(rendererMax: 32), [24, 32])
        XCTAssertEqual(DSPOutputDepth.default, 32)
        XCTAssertEqual(DSPOutputDepth.followSink, 0)
        XCTAssertEqual(DSPOutputDepth.cardLabel, "Handoff")
        XCTAssertEqual(DSPOutputDepth.cardLabel, HopLaneID.dspOut.hoverTitle)
        XCTAssertNotEqual(DSPOutputDepth.cardLabel, "Out")
        XCTAssertEqual(DACPhysicalDepth.default, 32)
        XCTAssertEqual(DACPhysicalDepth.followInput, 0)
        XCTAssertEqual(RendererProfile.defaultMaxDepth, 32)
        XCTAssertTrue(DSPOutputDepth.isFollow(0))
        XCTAssertFalse(DSPOutputDepth.isFollow(24))
        XCTAssertFalse(DSPOutputDepth.isFollow(32))
        XCTAssertEqual(DSPOutputDepth.pickerLabel(0), "Auto")
        XCTAssertEqual(DSPOutputDepth.pickerLabel(24), "24")
        XCTAssertEqual(DSPOutputDepth.pickerLabel(32), "32")
        XCTAssertEqual(
            DSPOutputDepth.pickerLabel(0, followed: 32),
            "Auto",
            "Handoff Auto chrome is mode-only — resolved emit stays on the numbered segment"
        )
        XCTAssertEqual(DSPOutputDepth.pickerLabel(0, followed: 24), "Auto")
        XCTAssertEqual(DSPOutputDepth.pickerLabel(0, followed: 0), "Auto")
        XCTAssertEqual(DSPOutputDepth.pickerLabel(0, followed: nil), "Auto")
        XCTAssertEqual(DSPOutputDepth.pickerLabel(24, followed: 32), "24", "pinned ignores followed")
        XCTAssertEqual(DSPOutputDepth.pickerLabel(32, followed: 24), "32", "pinned ignores followed")
        XCTAssertEqual(
            PackedPipe.packedDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 24
            ),
            32,
            "int32 container on a 32-capable sink"
        )
        XCTAssertEqual(
            PackedPipe.packedContentDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 24
            ),
            24,
            "manual Handoff 24 packs 24-bit content in the int32 pipe"
        )
        XCTAssertEqual(
            PackedPipe.packedDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 32
            ),
            32,
            "manual Handoff 32 packs 32"
        )
        XCTAssertNotEqual(
            PackedPipe.packedContentDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 24
            ),
            PackedPipe.packedContentDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 32
            ),
            "Handoff 24↔32 must change content depth (not a chrome-only no-op)"
        )
        XCTAssertEqual(
            PackedPipe.packedHopWidth(
                nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32, dspOutputBits: 24
            ),
            .int24
        )
        XCTAssertEqual(
            PackedPipe.packedHopWidth(
                nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32, dspOutputBits: 32
            ),
            .int32
        )
        let emit24 = StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)
        let emit32 = StreamFormat(sampleRate: 176_400, bitDepth: 32, channels: 2)
        XCTAssertEqual(DSPOutputDepth.liveEmitBits(packed: emit24), 24)
        XCTAssertEqual(DSPOutputDepth.liveEmitBits(packed: emit32), 32)
        XCTAssertNotEqual(DSPOutputDepth.liveEmitBits(packed: emit24), DSPOutputDepth.liveEmitBits(packed: emit32))
        XCTAssertEqual(DSPOutputDepth.following(0, rendererMax: 24), 24, "Wire-24 ceilings Auto to 24")
        XCTAssertEqual(DSPOutputDepth.pickerChoices(rendererMax: 16), [])
        XCTAssertEqual(DSPOutputDepth.pickerChoices(rendererMax: 24), [0, 24, 32])
        XCTAssertEqual(DSPOutputDepth.pickerChoices(rendererMax: 32), [0, 24, 32])
        XCTAssertFalse(DSPOutputDepth.isEnabled(0, rendererMax: 16))
        XCTAssertFalse(DSPOutputDepth.isEnabled(24, rendererMax: 16))
        XCTAssertFalse(DSPOutputDepth.isEnabled(32, rendererMax: 16))
        XCTAssertTrue(DSPOutputDepth.isEnabled(0, rendererMax: 24))
        XCTAssertTrue(DSPOutputDepth.isEnabled(24, rendererMax: 24))
        XCTAssertFalse(DSPOutputDepth.isEnabled(32, rendererMax: 24))
        XCTAssertTrue(DSPOutputDepth.isEnabled(0, rendererMax: 32))
        XCTAssertTrue(DSPOutputDepth.isEnabled(24, rendererMax: 32))
        XCTAssertTrue(DSPOutputDepth.isEnabled(32, rendererMax: 32))
        XCTAssertEqual(DSPOutputDepth.clamp(0, rendererMax: 32), 0, "Auto persists as 0")
        XCTAssertEqual(DSPOutputDepth.clamp(0, rendererMax: 16), 0, "Auto persists even on a 16-only sink")
        XCTAssertEqual(DSPOutputDepth.clamp(16, rendererMax: 32), 32)
        XCTAssertEqual(DSPOutputDepth.clamp(32, rendererMax: 24), 24)
        XCTAssertEqual(DSPOutputDepth.clamp(32, rendererMax: 32), 32)
        XCTAssertEqual(DSPOutputDepth.following(rendererMax: 32), 32, "Auto prefers 32")
        XCTAssertEqual(DSPOutputDepth.following(rendererMax: 24), 24)
        XCTAssertEqual(DSPOutputDepth.following(rendererMax: 16), 16, "Auto must not invent 24|32 on a 16 sink")
        XCTAssertEqual(DSPOutputDepth.following(0, rendererMax: 32), 32)
        XCTAssertEqual(DSPOutputDepth.following(0, rendererMax: 24), 24)
        XCTAssertEqual(DSPOutputDepth.following(0, rendererMax: 16), 16)
        XCTAssertEqual(DSPOutputDepth.following(32, rendererMax: 24), 24)
        XCTAssertEqual(DSPOutputDepth.following(24, rendererMax: 32), 24, "manual 24 stays 24 on a 32-capable sink")
        // Pinned Wire ceiling — every localDAC × wireFollow × pin branch.
        // Never liveDACPhysicalBits (packed → process → liveDSP → ceiling).
        XCTAssertEqual(
            DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: false, wireFollowsInput: false, pinnedWireBits: 24),
            32,
            "non-Local-DAC ignores Wire pin"
        )
        XCTAssertEqual(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: false, wireFollowsInput: true, pinnedWireBits: 16), 32)
        XCTAssertEqual(
            DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: true, pinnedWireBits: 24),
            32,
            "Wire Auto must not read the pin"
        )
        XCTAssertEqual(
            DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 24),
            24,
            "pinned Wire-24 caps Auto so it cannot invent 32"
        )
        XCTAssertEqual(
            DSPOutputDepth.outputCeiling(rendererMax: 24, localDAC: true, wireFollowsInput: false, pinnedWireBits: 32),
            24,
            "renderer max still wins when below the pin"
        )
        XCTAssertEqual(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 16), 16)
        XCTAssertEqual(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 32), 32)
        XCTAssertEqual(StreamFormat.pcmWidth(0), 16, "pcmWidth floor is 16")
        XCTAssertEqual(
            DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 0),
            16,
            "follow-sentinel pin still pcmWidth — session only passes this when !wireFollowsInput"
        )
        XCTAssertEqual(
            PackedPipe.packedDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 0
            ),
            32,
            "packed pipe resolves Auto to the sink max"
        )
        XCTAssertEqual(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 0), 32)
        XCTAssertEqual(
            PackedPipe.packedContentDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 0
            ),
            24
        )
        XCTAssertEqual(
            PackedPipe.packedDepth(
                musicBits: 16, dspOn: true, always24: false, rendererMax: 16, dspOutputBits: 0
            ),
            16,
            "Auto on a 16 sink does not invent a 24|32 emit"
        )
        let autoProfile = RendererProfile(key: "auto", name: "Auto", dspOutputBits: 0)
        XCTAssertEqual(autoProfile.dspOutputBits, 0)
        XCTAssertTrue(DSPOutputDepth.isFollow(autoProfile.dspOutputBits))
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32), .int32)
        let fresh = RendererProfile(key: "box", name: "Box")
        XCTAssertEqual(fresh.maxDepth, 32)
        XCTAssertEqual(fresh.dspOutputBits, 32)
        XCTAssertEqual(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 32), 32)
        XCTAssertEqual(PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 32), 32)
        XCTAssertEqual(PackedPipe.packedContentDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 32), 16)
        XCTAssertEqual(
            PackedPipe.packedHopWidth(
                nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32, dspOutputBits: 32
            ),
            .int32
        )
        XCTAssertEqual(
            PipelineHandoff.fromProcess(
                dspOn: true, tap: .int16, nativeBits: 16, lock24: true, rendererMax: 32, dspOutputBits: 32
            ),
            .int32
        )
        let live32 = DSPHop.live(
            ingest: TapHandoff.int16.asGiven(
                nativeBits: 16, lock24: true, rendererMax: 32, rate: "44.1 kHz"
            ),
            playRate: "176.4 kHz",
            outputBits: 32
        )
        XCTAssertEqual(live32.output, .int32)
        XCTAssertEqual(USBPhysicalMatrix.packed(32), .int32)
        XCTAssertEqual(USBPhysicalMatrix.auhal(pipe: 32, device: 32), .int32)
        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 32, advertised: [16, 24, 32]), 32)
        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 24, advertised: [16, 24, 32]), 24)
        XCTAssertEqual(USBPhysicalMatrix.deviceWidth(pipe: 32, advertised: [32]), 32)
        XCTAssertEqual(HopWidth.native(32).label, "int32")
        let native16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let packed32 = StreamFormat(sampleRate: 176_400, bitDepth: 32, channels: 2)
        XCTAssertEqual(DSPOutputDepth.liveEmitBits(packed: packed32), 32)
        XCTAssertEqual(DSPOutputDepth.liveEmitBits(packed: StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)), 24)
        XCTAssertEqual(DSPOutputDepth.liveEmitBits(packed: .dspFloat32(sampleRate: StreamFormat.cdRate)), 24)
        XCTAssertEqual(native16.bitDepth >= 32 ? 32 : 24, 24)
        XCTAssertNotEqual(DSPOutputDepth.liveEmitBits(packed: packed32), native16.bitDepth >= 32 ? 32 : 24)
    }
}

extension PackedPipeTests {
    func testDACPhysicalDepthPicker() {
        XCTAssertEqual(DACPhysicalDepth.advertised(.unknown), [])
        XCTAssertEqual(
            DACPhysicalDepth.advertised(
                RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [32], channels: 2)
            ),
            [32]
        )
        XCTAssertEqual(DACPhysicalDepth.allowed(advertised: [32], packedBits: 24), [32])
        XCTAssertEqual(DACPhysicalDepth.allowed(advertised: [16, 24, 32], packedBits: 16), [16, 24, 32])
        XCTAssertEqual(DACPhysicalDepth.clamp(16, advertised: [16, 24, 32], packedBits: 16), 16)
        XCTAssertFalse(DACPhysicalDepth.dropsDSP32To24(wireBits: 16, dspBits: 32, dspAllows24: true))
        XCTAssertTrue(DACPhysicalDepth.dropsDSP32To24(wireBits: 24, dspBits: 32, dspAllows24: true))
        XCTAssertFalse(DACPhysicalDepth.tracksDSPOutput(16))
        XCTAssertTrue(DACPhysicalDepth.tracksDSPOutput(24))
        XCTAssertTrue(DACPhysicalDepth.tracksDSPOutput(32))
        XCTAssertEqual(DSPOutputDepth.clamp(16, rendererMax: 32), 32, "DSP floor is 24, so 16 falls through to 32")
        XCTAssertEqual(DACPhysicalDepth.allowed(advertised: [16, 24, 32], packedBits: 24), [24, 32])
        XCTAssertEqual(DACPhysicalDepth.allowed(advertised: [16, 24, 32], packedBits: 32), [32])
        XCTAssertEqual(DACPhysicalDepth.clamp(24, advertised: [16, 24, 32], packedBits: 32), 32)
        XCTAssertEqual(DACPhysicalDepth.clamp(24, advertised: [32], packedBits: 24), 32)
        XCTAssertEqual(DACPhysicalDepth.clamp(16, advertised: [16, 24, 32], packedBits: 24), 32)
        XCTAssertEqual(DACPhysicalDepth.followInput, 0)
        XCTAssertEqual(DACPhysicalDepth.deviceWidth(16), .int16)
        XCTAssertEqual(DACPhysicalDepth.deviceWidth(24), .int24)
        XCTAssertEqual(DACPhysicalDepth.deviceWidth(32), .int32)
        XCTAssertEqual(DACPhysicalDepth.deviceWidth(32).cardLabel, "int32")
        XCTAssertNotEqual(
            DACPhysicalDepth.deviceWidth(24),
            DACPhysicalDepth.deviceWidth(32),
            "Wire pin 24 vs 32 must change Device physical width"
        )
        XCTAssertEqual(DACPhysicalDepth.clamp(24, advertised: [16, 24, 32], packedBits: 24), 24)
        XCTAssertEqual(
            DACPhysicalDepth.clamp(32, advertised: [16, 24, 32], packedBits: 24),
            32,
            "Wire may pin 32 while packed is still 24 — Handoff then follows"
        )
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(0), "Auto")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(16), "16")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(24), "24")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(32), "32")
        XCTAssertEqual(
            DACPhysicalDepth.pickerLabel(0, followed: 32),
            "Auto",
            "Wire Auto chrome is mode-only — resolved width stays on the numbered segment"
        )
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(0, followed: 24), "Auto")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(0, followed: 16), "Auto")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(0, followed: 0), "Auto")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(0, followed: nil), "Auto")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(32, followed: 24), "32")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(24, followed: 32), "24", "pinned ignores followed")
        XCTAssertEqual(DACPhysicalDepth.pickerLabel(16, followed: 32), "16", "pinned ignores followed")
        XCTAssertEqual(DACPhysicalDepth.pickerChoices(advertised: [16, 24, 32], packedBits: 16), [0, 16, 24, 32])
        XCTAssertEqual(DACPhysicalDepth.pickerChoices(advertised: [16, 24, 32], packedBits: 24), [0, 16, 24, 32])
        XCTAssertEqual(DACPhysicalDepth.pickerChoices(advertised: [32], packedBits: 32), [0, 16, 24, 32])
        XCTAssertTrue(DACPhysicalDepth.isEnabled(0, advertised: [32], packedBits: 32))
        XCTAssertTrue(DACPhysicalDepth.isEnabled(0, advertised: [16, 24, 32], packedBits: 24))
        XCTAssertFalse(DACPhysicalDepth.isEnabled(16, advertised: [16, 24, 32], packedBits: 24))
        XCTAssertFalse(DACPhysicalDepth.isEnabled(16, advertised: [32], packedBits: 16))
        XCTAssertFalse(DACPhysicalDepth.isEnabled(24, advertised: [16, 24, 32], packedBits: 32))
        XCTAssertTrue(DACPhysicalDepth.isEnabled(32, advertised: [16, 24, 32], packedBits: 32))
        XCTAssertTrue(DACPhysicalDepth.isEnabled(16, advertised: [16, 24, 32], packedBits: 16))
        XCTAssertFalse(DACPhysicalDepth.isEnabled(0, advertised: [], packedBits: 16))
        XCTAssertEqual(DACPhysicalDepth.inputBits(.int16), 16)
        XCTAssertEqual(DACPhysicalDepth.inputBits(.int24), 24)
        XCTAssertEqual(DACPhysicalDepth.inputBits(.int16in24), 24)
        XCTAssertEqual(DACPhysicalDepth.inputBits(.int32), 32)
        XCTAssertEqual(DACPhysicalDepth.following(16, advertised: [16, 24, 32]), 16)
        XCTAssertEqual(DACPhysicalDepth.following(24, advertised: [16, 24, 32]), 24, "a 24 input stays 24")
        XCTAssertNotEqual(DACPhysicalDepth.following(24, advertised: [16, 24, 32]), 32)
        XCTAssertEqual(DACPhysicalDepth.following(16, advertised: [24, 32]), 24)
        XCTAssertEqual(DACPhysicalDepth.following(32, advertised: [16, 24, 32]), 32)
        XCTAssertTrue(DACPhysicalDepth.matchPipe(packedBits: 24, deviceBits: 24))
        XCTAssertFalse(DACPhysicalDepth.matchPipe(packedBits: 24, deviceBits: 32))
        XCTAssertTrue(DACPhysicalDepth.matchPipe(packedBits: 32, deviceBits: 32))
        XCTAssertEqual(DACPhysicalDepth.allowed(advertised: [], packedBits: 24), [])
        XCTAssertEqual(DACPhysicalDepth.allowed(advertised: [8], packedBits: 24), [16])
        XCTAssertEqual(DACPhysicalDepth.allowed(advertised: [32], packedBits: 32), [32])
        XCTAssertEqual(DACPhysicalDepth.following(24, advertised: []), 24)
        XCTAssertEqual(DACPhysicalDepth.following(16, advertised: [32]), 32)
        XCTAssertEqual(DACPhysicalDepth.following(24, advertised: [16]), 16)
        XCTAssertEqual(DACPhysicalDepth.clamp(20, advertised: [], packedBits: 24), 16)
        XCTAssertEqual(DACPhysicalDepth.pickerChoices(advertised: [], packedBits: 16), [])
        XCTAssertFalse(DACPhysicalDepth.dropsDSP32To24(wireBits: 24, dspBits: 32, dspAllows24: false))
        XCTAssertFalse(DACPhysicalDepth.dropsDSP32To24(wireBits: 24, dspBits: 24, dspAllows24: true))
        XCTAssertFalse(DACPhysicalDepth.tracksDSPOutput(8))
        XCTAssertEqual(DSPOutputDepth.clamp(24, rendererMax: 16), 16)
        XCTAssertEqual(DSPOutputDepth.clamp(24, rendererMax: 20), 16)
        XCTAssertEqual(DSPOutputDepth.allowed(rendererMax: 23), [])
        XCTAssertEqual(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: true, rendererMax: 16), 16)
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 24, dspOn: false, lock24: false, rendererMax: 16), .int16)
    }
}

extension PackedPipeTests {
    func testUnconfirmedTapVoteDoesNotHideAlways24Handoff() {
        let music16 = PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: false, tapModified: false, musicBits: 16)
        XCTAssertEqual(music16, 16)
        let off = PackedPipe.handoffDepth(nativeBits: music16, dspOn: false, lock24: false, rendererMax: 24)
        _ = PackedPipe.handoffDepth(nativeBits: music16, dspOn: false, lock24: true, rendererMax: 24)
        XCTAssertEqual(HopWidth.packedContainer(nativeBits: music16, handoffBits: off).label, "16-in-int32")
        XCTAssertEqual(
            PackedPipe.packedHopWidth(
                nativeBits: music16, dspOn: false, lock24: true, rendererMax: 24
            ).label,
            "16-in-int32"
        )
        XCTAssertEqual(PackedPipe.hopNativeBits(tapBadge: "INT16", tapConfirmed: true, tapModified: false, musicBits: 16), 16)
        XCTAssertEqual(PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: true, tapModified: false, musicBits: 16), 24)
        let packedFromMusic = PackedPipe.packedNativeBits(musicBits: 16)
        XCTAssertEqual(packedFromMusic, 16)
        XCTAssertEqual(
            HopWidth.packedContainer(
                nativeBits: packedFromMusic,
                handoffBits: PackedPipe.handoffDepth(
                    nativeBits: packedFromMusic, dspOn: false, lock24: false, rendererMax: 24
                )
            ).label,
            "16-in-int32"
        )
        XCTAssertEqual(
            PackedPipe.packedHopWidth(
                nativeBits: packedFromMusic, dspOn: false, lock24: true, rendererMax: 24
            ).label,
            "16-in-int32"
        )
    }

    func testHopCapsLabelIsARangeNotEveryRate() {
        let dac = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000])
        XCTAssertEqual(dac.hopCapsLabel, "16/24 · 44.1–384 kHz")
        XCTAssertEqual(dac.capsHover, "Depth 16/24\n44.1 kHz\n48 kHz\n88.2 kHz\n96 kHz\n176.4 kHz\n192 kHz\n352.8 kHz\n384 kHz")
        XCTAssertFalse(dac.hopCapsLabel.contains(" / "))
        XCTAssertTrue(dac.detailLabel.contains(" / "))
        XCTAssertEqual(RendererCapabilities.unknown.hopCapsLabel, "—")
        let dac32 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000], bits: [16, 24, 32])
        XCTAssertEqual(dac32.hopCapsLabel, "16/24/32 · 44.1–96 kHz")
        XCTAssertEqual(dac32.capsHover, "Depth 16/24/32\n44.1 kHz\n48 kHz\n88.2 kHz\n96 kHz")
        let oneRate = RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [24], channels: 2)
        XCTAssertEqual(oneRate.capsHover, "Depth 24\n44.1 kHz")
        XCTAssertEqual(RendererCapabilities.usbGrid(maxRate: 192_000, maxDepth: 32).detailLabel, "16/24/32-bit · user max 192 kHz")
    }

    func testNewDACMatchIgnoresLeftoverPreviousClock() {
        let packed = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let dac = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        XCTAssertEqual(PackedPipe.dacMatch(packed: packed, caps: dac, deviceHz: StreamFormat.dvdRate), .match)
        XCTAssertEqual(PackedPipe.dacMatch(packed: packed, caps: dac, deviceHz: 0), .match)
        XCTAssertNil(PackedPipe.dacMatch(packed: packed, caps: .unknown, deviceHz: StreamFormat.dvdRate))
    }

    func testDACMatchSRCWhenThisChipCannotRunPackedRate() {
        let packed = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        let dac48 = RendererCapabilities(rates: [StreamFormat.dvdRate], bitDepths: [16, 24], channels: 2)
        XCTAssertEqual(PackedPipe.dacMatch(packed: packed, caps: dac48, deviceHz: StreamFormat.dvdRate), .src)
        let dac16 = RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [16], channels: 2)
        let packed24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        XCTAssertEqual(PackedPipe.dacMatch(packed: packed24, caps: dac16, deviceHz: StreamFormat.cdRate), .src)
    }

    @MainActor
    func testMidSessionInt24ConfirmRefreshesMusicBitsAndHandoff() {
        let bar = AudioFormatAnalyzer.confirmWindows
        let short = bar - 1
        func widen(
            _ music: Int,
            _ kind: TapPayloadKind,
            confirm: Int,
            modified: Bool = false,
            playing: Bool = true
        ) -> Int? {
            let bits = quantap_source_pack_widened_music_bits(
                pipeInt(music),
                kind.doorCode,
                CaptureChrome.isDepthConfirmed(gridConfirm: confirm) ? 1 : 0,
                modified ? 1 : 0,
                playing ? 1 : 0
            )
            return bits > 0 ? Int(bits) : nil
        }
        XCTAssertEqual(widen(16, .int24, confirm: bar), 24)
        XCTAssertEqual(widen(8, .int24, confirm: bar), 24)
        XCTAssertEqual(widen(16, .unknown, confirm: bar), 24)
        XCTAssertEqual(widen(16, .float32, confirm: bar), 24)
        XCTAssertEqual(widen(16, .float24, confirm: bar), 24)
        XCTAssertEqual(widen(16, .modified24, confirm: bar), 24)
        XCTAssertNil(widen(16, .int24, confirm: short))
        XCTAssertNil(widen(16, .int24, confirm: 0))
        XCTAssertNil(widen(16, .int16, confirm: bar))
        XCTAssertNil(widen(24, .int24, confirm: bar))
        XCTAssertNil(widen(32, .int24, confirm: bar))
        XCTAssertNil(widen(16, .int24, confirm: bar, playing: false))
        XCTAssertEqual(widen(16, .int24, confirm: bar, modified: true), 24)
        XCTAssertEqual(widen(16, .modified24, confirm: bar, modified: true), 24)
        XCTAssertNil(widen(16, .int16, confirm: bar, modified: true))
    }

    @MainActor
    func testConfirmAdoptRefreshesPackWithoutOpeningEgressDuringTransition() {
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.isStreaming = false
        }
        session.gridHuntState = .playing
        session.isStreaming = true
        session.pipeMode = .mixReady
        session.pipeMode = .transitioningOff
        XCTAssertFalse(session.analyser.confirmAdoptOpensEgress())

        session.pipeMode = .transitioningOn
        XCTAssertFalse(session.analyser.confirmAdoptOpensEgress())

        for phase in [GridSessionPhase.hunting, .held] {
            session.gridHuntState = phase
            session.pipeMode = .mixReady
            XCTAssertFalse(session.analyser.confirmAdoptOpensEgress(), "\(phase)")
        }

        session.gridHuntState = .playing
        session.pipeMode = .mixReady
        XCTAssertTrue(session.analyser.confirmAdoptOpensEgress(), "proven Play may request egress when PipeMode is ready")
    }

    @MainActor
    func testAlways24AndAlways32AreMutuallyExclusive() {
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.isStreaming = false
        }

        session.setAlways24BitPipe(true)
        XCTAssertTrue(session.dsp.always24BitPipe)
        XCTAssertFalse(session.dsp.always32BitPipe)

        session.setAlways32BitPipe(true)
        XCTAssertTrue(session.dsp.always32BitPipe)
        XCTAssertFalse(session.dsp.always24BitPipe, "Always-32 must clear Always-24")

        session.setAlways24BitPipe(true)
        XCTAssertTrue(session.dsp.always24BitPipe)
        XCTAssertFalse(session.dsp.always32BitPipe, "Always-24 must clear Always-32")

        session.setAlways24BitPipe(false)
        XCTAssertFalse(session.dsp.always24BitPipe)
        XCTAssertFalse(session.dsp.always32BitPipe)

        let both = RendererProfile(key: "mutex", name: "Mutex", always24BitPipe: true, always32BitPipe: true)
        XCTAssertTrue(both.always32BitPipe)
        XCTAssertFalse(both.always24BitPipe, "profile init prefers Always-32 when both set")
    }

    @MainActor
    func testAlways24BadgeLightsOnInt16In32() {
        XCTAssertEqual(
            PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 32),
            .int16in32,
            "Always-24 mid-pipe hop under int32 container is 16-in-int32"
        )
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.isStreaming = false
        }
        let cd16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        session.music.lastMusicFormat = cd16
        session.inputFormat = cd16
        session.dsp.isUpsamplingEnabled = false
        session.setAlways24BitPipe(true)
        XCTAssertTrue(session.dsp.always24BitPipe)
        let width = session.tapPackedHandoff.width
        XCTAssertTrue(
            width == .int16in32 || width == .int16in24,
            "handoff under Always-24+16 should be 16-in-int* container, got \(width)"
        )
        XCTAssertTrue(session.showsHandoff24Badge, "Source Always-24 badge must light on \(width)")
        session.setAlways24BitPipe(false)
        XCTAssertFalse(session.showsHandoff24Badge)
    }

    @MainActor
    func testAlways32BadgeLightsOnInt16In32AndInt24In32() {
        XCTAssertEqual(
            PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: false, rendererMax: 32),
            .int16in32,
            "Always-32 mid-pipe hop under int32 container + 16 content is 16-in-int32"
        )
        XCTAssertEqual(
            PackedPipe.packedHopWidth(nativeBits: 24, dspOn: false, lock24: false, rendererMax: 32),
            .int24in32,
            "Always-32 mid-pipe hop under int32 container + 24 content is 24-in-int32"
        )
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.isStreaming = false
        }
        let cd16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        session.music.lastMusicFormat = cd16
        session.inputFormat = cd16
        session.dsp.isUpsamplingEnabled = false
        session.setAlways32BitPipe(true)
        XCTAssertTrue(session.dsp.always32BitPipe)
        XCTAssertFalse(session.dsp.always24BitPipe)
        let width16 = session.tapPackedHandoff.width
        XCTAssertTrue(
            width16 == .int16in32 || width16 == .int16in24,
            "handoff under Always-32+16 should be 16-in-int* container, got \(width16)"
        )
        XCTAssertTrue(session.showsHandoff32Badge, "Source Always-32 badge must light on \(width16)")
        XCTAssertEqual(session.alwaysWidenBadgeName, PackedPipe.always32Name)
        XCTAssertFalse(session.showsHandoff24Badge)

        let hi24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        session.music.lastMusicFormat = hi24
        session.inputFormat = hi24
        let width24 = session.tapPackedHandoff.width
        XCTAssertTrue(
            width24 == .int24in32 || width24 == .int16in32,
            "handoff under Always-32+24 should be *-in-int32, got \(width24)"
        )
        XCTAssertTrue(session.showsHandoff32Badge, "Source Always-32 badge must light on \(width24)")
        XCTAssertEqual(session.alwaysWidenBadgeName, PackedPipe.always32Name)

        session.setAlways32BitPipe(false)
        XCTAssertFalse(session.showsHandoff32Badge)
        XCTAssertNil(session.alwaysWidenBadgeName)
    }
}
