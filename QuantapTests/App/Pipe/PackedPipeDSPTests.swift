@testable import Quantap
import Testing

extension PackedPipeTests {
    @Test func dSPOutputDepthPickerNeverEmits16() {
        #expect(DSPOutputDepth.allowed(rendererMax: 16) == [])
        #expect(DSPOutputDepth.allowed(rendererMax: 24) == [24])
        #expect(DSPOutputDepth.allowed(rendererMax: 32) == [24, 32])
        #expect(DSPOutputDepth.default == 32)
        #expect(DSPOutputDepth.followSink == 0)
        #expect(DSPOutputDepth.cardLabel == "Handoff")
        #expect(DSPOutputDepth.cardLabel == HopLaneID.dspOut.hoverTitle)
        #expect(DSPOutputDepth.cardLabel != "Out")
        #expect(DACPhysicalDepth.default == 32)
        #expect(DACPhysicalDepth.followInput == 0)
        #expect(RendererProfile.defaultMaxDepth == 32)
        #expect(DSPOutputDepth.isFollow(0))
        #expect(!(DSPOutputDepth.isFollow(24)))
        #expect(!(DSPOutputDepth.isFollow(32)))
        #expect(DSPOutputDepth.pickerLabel(0) == "Auto")
        #expect(DSPOutputDepth.pickerLabel(24) == "24")
        #expect(DSPOutputDepth.pickerLabel(32) == "32")
        #expect(DSPOutputDepth.pickerLabel(0, followed: 32) == "Auto", "Handoff Auto chrome is mode-only — resolved emit stays on the numbered segment")
        #expect(DSPOutputDepth.pickerLabel(0, followed: 24) == "Auto")
        #expect(DSPOutputDepth.pickerLabel(0, followed: 0) == "Auto")
        #expect(DSPOutputDepth.pickerLabel(0, followed: nil) == "Auto")
        #expect(DSPOutputDepth.pickerLabel(24, followed: 32) == "24", "pinned ignores followed")
        #expect(DSPOutputDepth.pickerLabel(32, followed: 24) == "32", "pinned ignores followed")
        #expect(PackedPipe.packedDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 24
        ) == 32, "int32 container on a 32-capable sink")
        #expect(PackedPipe.packedContentDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 24
        ) == 24, "manual Handoff 24 packs 24-bit content in the int32 pipe")
        #expect(PackedPipe.packedDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 32
        ) == 32, "manual Handoff 32 packs 32")
        #expect(PackedPipe.packedContentDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 24
        ) != PackedPipe.packedContentDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 32
        ), "Handoff 24↔32 must change content depth (not a chrome-only no-op)")
        #expect(PackedPipe.packedHopWidth(
            nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32, dspOutputBits: 24
        ) == .int24)
        #expect(PackedPipe.packedHopWidth(
            nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32, dspOutputBits: 32
        ) == .int32)
        let emit24 = StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)
        let emit32 = StreamFormat(sampleRate: 176_400, bitDepth: 32, channels: 2)
        #expect(DSPOutputDepth.liveEmitBits(packed: emit24) == 24)
        #expect(DSPOutputDepth.liveEmitBits(packed: emit32) == 32)
        #expect(DSPOutputDepth.liveEmitBits(packed: emit24) != DSPOutputDepth.liveEmitBits(packed: emit32))
        #expect(DSPOutputDepth.following(0, rendererMax: 24) == 24, "Wire-24 ceilings Auto to 24")
        #expect(DSPOutputDepth.pickerChoices(rendererMax: 16) == [])
        #expect(DSPOutputDepth.pickerChoices(rendererMax: 24) == [0, 24, 32])
        #expect(DSPOutputDepth.pickerChoices(rendererMax: 32) == [0, 24, 32])
        #expect(!(DSPOutputDepth.isEnabled(0, rendererMax: 16)))
        #expect(!(DSPOutputDepth.isEnabled(24, rendererMax: 16)))
        #expect(!(DSPOutputDepth.isEnabled(32, rendererMax: 16)))
        #expect(DSPOutputDepth.isEnabled(0, rendererMax: 24))
        #expect(DSPOutputDepth.isEnabled(24, rendererMax: 24))
        #expect(!(DSPOutputDepth.isEnabled(32, rendererMax: 24)))
        #expect(DSPOutputDepth.isEnabled(0, rendererMax: 32))
        #expect(DSPOutputDepth.isEnabled(24, rendererMax: 32))
        #expect(DSPOutputDepth.isEnabled(32, rendererMax: 32))
        #expect(DSPOutputDepth.clamp(0, rendererMax: 32) == 0, "Auto persists as 0")
        #expect(DSPOutputDepth.clamp(0, rendererMax: 16) == 0, "Auto persists even on a 16-only sink")
        #expect(DSPOutputDepth.clamp(16, rendererMax: 32) == 32)
        #expect(DSPOutputDepth.clamp(32, rendererMax: 24) == 24)
        #expect(DSPOutputDepth.clamp(32, rendererMax: 32) == 32)
        #expect(DSPOutputDepth.following(rendererMax: 32) == 32, "Auto prefers 32")
        #expect(DSPOutputDepth.following(rendererMax: 24) == 24)
        #expect(DSPOutputDepth.following(rendererMax: 16) == 16, "Auto must not invent 24|32 on a 16 sink")
        #expect(DSPOutputDepth.following(0, rendererMax: 32) == 32)
        #expect(DSPOutputDepth.following(0, rendererMax: 24) == 24)
        #expect(DSPOutputDepth.following(0, rendererMax: 16) == 16)
        #expect(DSPOutputDepth.following(32, rendererMax: 24) == 24)
        #expect(DSPOutputDepth.following(24, rendererMax: 32) == 24, "manual 24 stays 24 on a 32-capable sink")
        // Pinned Wire ceiling — every localDAC × wireFollow × pin branch.
        // Never liveDACPhysicalBits (packed → process → liveDSP → ceiling).
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: false, wireFollowsInput: false, pinnedWireBits: 24) == 32, "non-Local-DAC ignores Wire pin")
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: false, wireFollowsInput: true, pinnedWireBits: 16) == 32)
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: true, pinnedWireBits: 24) == 32, "Wire Auto must not read the pin")
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 24) == 24, "pinned Wire-24 caps Auto so it cannot invent 32")
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 24, localDAC: true, wireFollowsInput: false, pinnedWireBits: 32) == 24, "renderer max still wins when below the pin")
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 16) == 16)
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 32) == 32)
        #expect(StreamFormat.pcmWidth(0) == 16, "pcmWidth floor is 16")
        #expect(DSPOutputDepth.outputCeiling(rendererMax: 32, localDAC: true, wireFollowsInput: false, pinnedWireBits: 0) == 16, "follow-sentinel pin still pcmWidth — session only passes this when !wireFollowsInput")
        #expect(PackedPipe.packedDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 0
        ) == 32, "packed pipe resolves Auto to the sink max")
        #expect(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 0) == 32)
        #expect(PackedPipe.packedContentDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 24, dspOutputBits: 0
        ) == 24)
        #expect(PackedPipe.packedDepth(
            musicBits: 16, dspOn: true, always24: false, rendererMax: 16, dspOutputBits: 0
        ) == 16, "Auto on a 16 sink does not invent a 24|32 emit")
        let autoProfile = RendererProfile(key: "auto", name: "Auto", dspOutputBits: 0)
        #expect(autoProfile.dspOutputBits == 0)
        #expect(DSPOutputDepth.isFollow(autoProfile.dspOutputBits))
        #expect(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32) == .int32)
        let fresh = RendererProfile(key: "box", name: "Box")
        #expect(fresh.maxDepth == 32)
        #expect(fresh.dspOutputBits == 32)
        #expect(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: false, rendererMax: 32, dspOutputBits: 32) == 32)
        #expect(PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 32) == 32)
        #expect(PackedPipe.packedContentDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 32) == 16)
        #expect(PackedPipe.packedHopWidth(
            nativeBits: 16, dspOn: true, lock24: false, rendererMax: 32, dspOutputBits: 32
        ) == .int32)
        #expect(PipelineHandoff.fromProcess(
            dspOn: true, tap: .int16, nativeBits: 16, lock24: true, rendererMax: 32, dspOutputBits: 32
        ) == .int32)
        let live32 = DSPHop.live(
            ingest: TapHandoff.int16.asGiven(
                nativeBits: 16, lock24: true, rendererMax: 32, rate: "44.1 kHz"
            ),
            playRate: "176.4 kHz",
            outputBits: 32
        )
        #expect(live32.output == .int32)
        #expect(USBPhysicalMatrix.packed(32) == .int32)
        #expect(USBPhysicalMatrix.auhal(pipe: 32, device: 32) == .int32)
        #expect(USBPhysicalMatrix.deviceWidth(pipe: 32, advertised: [16, 24, 32]) == 32)
        #expect(USBPhysicalMatrix.deviceWidth(pipe: 24, advertised: [16, 24, 32]) == 24)
        #expect(USBPhysicalMatrix.deviceWidth(pipe: 32, advertised: [32]) == 32)
        #expect(HopWidth.native(32).label == "int32")
        let native16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let packed32 = StreamFormat(sampleRate: 176_400, bitDepth: 32, channels: 2)
        #expect(DSPOutputDepth.liveEmitBits(packed: packed32) == 32)
        #expect(DSPOutputDepth.liveEmitBits(packed: StreamFormat(sampleRate: 176_400, bitDepth: 24, channels: 2)) == 24)
        #expect(DSPOutputDepth.liveEmitBits(packed: .dspFloat32(sampleRate: StreamFormat.cdRate)) == 24)
        #expect((native16.bitDepth >= 32 ? 32 : 24) == 24)
        #expect(DSPOutputDepth.liveEmitBits(packed: packed32) != (native16.bitDepth >= 32 ? 32 : 24))
    }
}

extension PackedPipeTests {
    @Test func dACPhysicalDepthPicker() {
        #expect(DACPhysicalDepth.advertised(.unknown) == [])
        #expect(DACPhysicalDepth.advertised(
            RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [32], channels: 2)
        ) == [32])
        #expect(DACPhysicalDepth.allowed(advertised: [32], packedBits: 24) == [32])
        #expect(DACPhysicalDepth.allowed(advertised: [16, 24, 32], packedBits: 16) == [16, 24, 32])
        #expect(DACPhysicalDepth.clamp(16, advertised: [16, 24, 32], packedBits: 16) == 16)
        #expect(!(DACPhysicalDepth.dropsDSP32To24(wireBits: 16, dspBits: 32, dspAllows24: true)))
        #expect(DACPhysicalDepth.dropsDSP32To24(wireBits: 24, dspBits: 32, dspAllows24: true))
        #expect(!(DACPhysicalDepth.tracksDSPOutput(16)))
        #expect(DACPhysicalDepth.tracksDSPOutput(24))
        #expect(DACPhysicalDepth.tracksDSPOutput(32))
        #expect(DSPOutputDepth.clamp(16, rendererMax: 32) == 32, "DSP floor is 24, so 16 falls through to 32")
        #expect(DACPhysicalDepth.allowed(advertised: [16, 24, 32], packedBits: 24) == [24, 32])
        #expect(DACPhysicalDepth.allowed(advertised: [16, 24, 32], packedBits: 32) == [32])
        #expect(DACPhysicalDepth.clamp(24, advertised: [16, 24, 32], packedBits: 32) == 32)
        #expect(DACPhysicalDepth.clamp(24, advertised: [32], packedBits: 24) == 32)
        #expect(DACPhysicalDepth.clamp(16, advertised: [16, 24, 32], packedBits: 24) == 32)
        #expect(DACPhysicalDepth.followInput == 0)
        #expect(DACPhysicalDepth.deviceWidth(16) == .int16)
        #expect(DACPhysicalDepth.deviceWidth(24) == .int24)
        #expect(DACPhysicalDepth.deviceWidth(32) == .int32)
        #expect(DACPhysicalDepth.deviceWidth(32).cardLabel == "int32")
        #expect(DACPhysicalDepth.deviceWidth(24) != DACPhysicalDepth.deviceWidth(32), "Wire pin 24 vs 32 must change Device physical width")
        #expect(DACPhysicalDepth.clamp(24, advertised: [16, 24, 32], packedBits: 24) == 24)
        #expect(DACPhysicalDepth.clamp(32, advertised: [16, 24, 32], packedBits: 24) == 32, "Wire may pin 32 while packed is still 24 — Handoff then follows")
        #expect(DACPhysicalDepth.pickerLabel(0) == "Auto")
        #expect(DACPhysicalDepth.pickerLabel(16) == "16")
        #expect(DACPhysicalDepth.pickerLabel(24) == "24")
        #expect(DACPhysicalDepth.pickerLabel(32) == "32")
        #expect(DACPhysicalDepth.pickerLabel(0, followed: 32) == "Auto", "Wire Auto chrome is mode-only — resolved width stays on the numbered segment")
        #expect(DACPhysicalDepth.pickerLabel(0, followed: 24) == "Auto")
        #expect(DACPhysicalDepth.pickerLabel(0, followed: 16) == "Auto")
        #expect(DACPhysicalDepth.pickerLabel(0, followed: 0) == "Auto")
        #expect(DACPhysicalDepth.pickerLabel(0, followed: nil) == "Auto")
        #expect(DACPhysicalDepth.pickerLabel(32, followed: 24) == "32")
        #expect(DACPhysicalDepth.pickerLabel(24, followed: 32) == "24", "pinned ignores followed")
        #expect(DACPhysicalDepth.pickerLabel(16, followed: 32) == "16", "pinned ignores followed")
        #expect(DACPhysicalDepth.pickerChoices(advertised: [16, 24, 32], packedBits: 16) == [0, 16, 24, 32])
        #expect(DACPhysicalDepth.pickerChoices(advertised: [16, 24, 32], packedBits: 24) == [0, 16, 24, 32])
        #expect(DACPhysicalDepth.pickerChoices(advertised: [32], packedBits: 32) == [0, 16, 24, 32])
        #expect(DACPhysicalDepth.isEnabled(0, advertised: [32], packedBits: 32))
        #expect(DACPhysicalDepth.isEnabled(0, advertised: [16, 24, 32], packedBits: 24))
        #expect(!(DACPhysicalDepth.isEnabled(16, advertised: [16, 24, 32], packedBits: 24)))
        #expect(!(DACPhysicalDepth.isEnabled(16, advertised: [32], packedBits: 16)))
        #expect(!(DACPhysicalDepth.isEnabled(24, advertised: [16, 24, 32], packedBits: 32)))
        #expect(DACPhysicalDepth.isEnabled(32, advertised: [16, 24, 32], packedBits: 32))
        #expect(DACPhysicalDepth.isEnabled(16, advertised: [16, 24, 32], packedBits: 16))
        #expect(!(DACPhysicalDepth.isEnabled(0, advertised: [], packedBits: 16)))
        #expect(DACPhysicalDepth.inputBits(.int16) == 16)
        #expect(DACPhysicalDepth.inputBits(.int24) == 24)
        #expect(DACPhysicalDepth.inputBits(.int16in24) == 24)
        #expect(DACPhysicalDepth.inputBits(.int32) == 32)
        #expect(DACPhysicalDepth.following(16, advertised: [16, 24, 32]) == 16)
        #expect(DACPhysicalDepth.following(24, advertised: [16, 24, 32]) == 24, "a 24 input stays 24")
        #expect(DACPhysicalDepth.following(24, advertised: [16, 24, 32]) != 32)
        #expect(DACPhysicalDepth.following(16, advertised: [24, 32]) == 24)
        #expect(DACPhysicalDepth.following(32, advertised: [16, 24, 32]) == 32)
        #expect(DACPhysicalDepth.matchPipe(packedBits: 24, deviceBits: 24))
        #expect(!(DACPhysicalDepth.matchPipe(packedBits: 24, deviceBits: 32)))
        #expect(DACPhysicalDepth.matchPipe(packedBits: 32, deviceBits: 32))
        #expect(DACPhysicalDepth.allowed(advertised: [], packedBits: 24) == [])
        #expect(DACPhysicalDepth.allowed(advertised: [8], packedBits: 24) == [16])
        #expect(DACPhysicalDepth.allowed(advertised: [32], packedBits: 32) == [32])
        #expect(DACPhysicalDepth.following(24, advertised: []) == 24)
        #expect(DACPhysicalDepth.following(16, advertised: [32]) == 32)
        #expect(DACPhysicalDepth.following(24, advertised: [16]) == 16)
        #expect(DACPhysicalDepth.clamp(20, advertised: [], packedBits: 24) == 16)
        #expect(DACPhysicalDepth.pickerChoices(advertised: [], packedBits: 16) == [])
        #expect(!(DACPhysicalDepth.dropsDSP32To24(wireBits: 24, dspBits: 32, dspAllows24: false)))
        #expect(!(DACPhysicalDepth.dropsDSP32To24(wireBits: 24, dspBits: 24, dspAllows24: true)))
        #expect(!(DACPhysicalDepth.tracksDSPOutput(8)))
        #expect(DSPOutputDepth.clamp(24, rendererMax: 16) == 16)
        #expect(DSPOutputDepth.clamp(24, rendererMax: 20) == 16)
        #expect(DSPOutputDepth.allowed(rendererMax: 23) == [])
        #expect(PackedPipe.packedDepth(musicBits: 16, dspOn: true, always24: true, rendererMax: 16) == 16)
        #expect(PackedPipe.packedHopWidth(nativeBits: 24, dspOn: false, lock24: false, rendererMax: 16) == .int16)
    }
}

extension PackedPipeTests {
    @Test func unconfirmedTapVoteDoesNotHideAlways24Handoff() {
        let music16 = PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: false, tapModified: false, musicBits: 16)
        #expect(music16 == 16)
        let off = PackedPipe.handoffDepth(nativeBits: music16, dspOn: false, lock24: false, rendererMax: 24)
        _ = PackedPipe.handoffDepth(nativeBits: music16, dspOn: false, lock24: true, rendererMax: 24)
        #expect(HopWidth.packedContainer(nativeBits: music16, handoffBits: off).label == "16-in-int32")
        #expect(PackedPipe.packedHopWidth(
            nativeBits: music16, dspOn: false, lock24: true, rendererMax: 24
        ).label == "16-in-int32")
        #expect(PackedPipe.hopNativeBits(tapBadge: "INT16", tapConfirmed: true, tapModified: false, musicBits: 16) == 16)
        #expect(PackedPipe.hopNativeBits(tapBadge: "INT24", tapConfirmed: true, tapModified: false, musicBits: 16) == 24)
        let packedFromMusic = PackedPipe.packedNativeBits(musicBits: 16)
        #expect(packedFromMusic == 16)
        #expect(HopWidth.packedContainer(
            nativeBits: packedFromMusic,
            handoffBits: PackedPipe.handoffDepth(
                nativeBits: packedFromMusic, dspOn: false, lock24: false, rendererMax: 24
            )
        ).label == "16-in-int32")
        #expect(PackedPipe.packedHopWidth(
            nativeBits: packedFromMusic, dspOn: false, lock24: true, rendererMax: 24
        ).label == "16-in-int32")
    }

    @Test func hopCapsLabelIsARangeNotEveryRate() {
        let dac = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000, 352_800, 384_000])
        #expect(dac.hopCapsLabel == "16/24 · 44.1–384 kHz")
        #expect(dac.capsHover == "Depth 16/24\n44.1 kHz\n48 kHz\n88.2 kHz\n96 kHz\n176.4 kHz\n192 kHz\n352.8 kHz\n384 kHz")
        #expect(!(dac.hopCapsLabel.contains(" / ")))
        #expect(dac.detailLabel.contains(" / "))
        #expect(RendererCapabilities.unknown.hopCapsLabel == "—")
        let dac32 = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000], bits: [16, 24, 32])
        #expect(dac32.hopCapsLabel == "16/24/32 · 44.1–96 kHz")
        #expect(dac32.capsHover == "Depth 16/24/32\n44.1 kHz\n48 kHz\n88.2 kHz\n96 kHz")
        let oneRate = RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [24], channels: 2)
        #expect(oneRate.capsHover == "Depth 24\n44.1 kHz")
        #expect(RendererCapabilities.usbGrid(maxRate: 192_000, maxDepth: 32).detailLabel == "16/24/32-bit · user max 192 kHz")
    }

    @Test func newDACMatchIgnoresLeftoverPreviousClock() {
        let packed = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let dac = RendererCapabilities.make(rates: [StreamFormat.cdRate, StreamFormat.dvdRate, 88_200, 96_000, 176_400, 192_000])
        #expect(PackedPipe.dacMatch(packed: packed, caps: dac, deviceHz: StreamFormat.dvdRate) == .match)
        #expect(PackedPipe.dacMatch(packed: packed, caps: dac, deviceHz: 0) == .match)
        #expect(PackedPipe.dacMatch(packed: packed, caps: .unknown, deviceHz: StreamFormat.dvdRate) == nil)
    }

    @Test func dACMatchSRCWhenThisChipCannotRunPackedRate() {
        let packed = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        let dac48 = RendererCapabilities(rates: [StreamFormat.dvdRate], bitDepths: [16, 24], channels: 2)
        #expect(PackedPipe.dacMatch(packed: packed, caps: dac48, deviceHz: StreamFormat.dvdRate) == .src)
        let dac16 = RendererCapabilities(rates: [StreamFormat.cdRate], bitDepths: [16], channels: 2)
        let packed24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        #expect(PackedPipe.dacMatch(packed: packed24, caps: dac16, deviceHz: StreamFormat.cdRate) == .src)
    }

    @MainActor
    @Test func midSessionInt24ConfirmRefreshesMusicBitsAndHandoff() {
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
                kind.bridgeCode,
                CaptureChrome.isDepthConfirmed(gridConfirm: confirm) ? 1 : 0,
                modified ? 1 : 0,
                playing ? 1 : 0
            )
            return bits > 0 ? Int(bits) : nil
        }
        #expect(widen(16, .int24, confirm: bar) == 24)
        #expect(widen(8, .int24, confirm: bar) == 24)
        #expect(widen(16, .unknown, confirm: bar) == 24)
        #expect(widen(16, .float32, confirm: bar) == 24)
        #expect(widen(16, .float24, confirm: bar) == 24)
        #expect(widen(16, .modified24, confirm: bar) == 24)
        #expect(widen(16, .int24, confirm: short) == nil)
        #expect(widen(16, .int24, confirm: 0) == nil)
        #expect(widen(16, .int16, confirm: bar) == nil)
        #expect(widen(24, .int24, confirm: bar) == nil)
        #expect(widen(32, .int24, confirm: bar) == nil)
        #expect(widen(16, .int24, confirm: bar, playing: false) == nil)
        #expect(widen(16, .int24, confirm: bar, modified: true) == 24)
        #expect(widen(16, .modified24, confirm: bar, modified: true) == 24)
        #expect(widen(16, .int16, confirm: bar, modified: true) == nil)
    }

    @MainActor
    @Test func confirmAdoptRefreshesPackWithoutOpeningEgressDuringTransition() {
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.setIsStreaming(false)
        }
        session.gridHuntState = .playing
        session.setIsStreaming(true)
        session.pipeMode = .mixReady
        session.pipeMode = .transitioningOff
        #expect(!(session.analyser.confirmAdoptOpensEgress()))

        session.pipeMode = .transitioningOn
        #expect(!(session.analyser.confirmAdoptOpensEgress()))

        for phase in [GridSessionPhase.hunting, .held] {
            session.gridHuntState = phase
            session.pipeMode = .mixReady
            #expect(!(session.analyser.confirmAdoptOpensEgress()), "\(phase)")
        }

        session.gridHuntState = .playing
        session.pipeMode = .mixReady
        #expect(session.analyser.confirmAdoptOpensEgress(), "proven Play may request egress when PipeMode is ready")
    }

    @MainActor
    @Test func always24AndAlways32AreMutuallyExclusive() {
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.setIsStreaming(false)
        }

        session.setAlways24BitPipe(true)
        #expect(session.dsp.always24BitPipe)
        #expect(!(session.dsp.always32BitPipe))

        session.setAlways32BitPipe(true)
        #expect(session.dsp.always32BitPipe)
        #expect(!(session.dsp.always24BitPipe), "Always-32 must clear Always-24")

        session.setAlways24BitPipe(true)
        #expect(session.dsp.always24BitPipe)
        #expect(!(session.dsp.always32BitPipe), "Always-24 must clear Always-32")

        session.setAlways24BitPipe(false)
        #expect(!(session.dsp.always24BitPipe))
        #expect(!(session.dsp.always32BitPipe))

        let both = RendererProfile(key: "mutex", name: "Mutex", always24BitPipe: true, always32BitPipe: true)
        #expect(both.always32BitPipe)
        #expect(!(both.always24BitPipe), "profile init prefers Always-32 when both set")
    }

    @MainActor
    @Test func always24BadgeLightsOnInt16In32() {
        #expect(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 32) == .int16in32, "Always-24 mid-pipe hop under int32 container is 16-in-int32")
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.setIsStreaming(false)
        }
        let cd16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        session.music.lastMusicFormat = cd16
        session.inputFormat = cd16
        session.dsp.setIsUpsamplingEnabled(false)
        session.setAlways24BitPipe(true)
        #expect(session.dsp.always24BitPipe)
        let width = session.tapPackedHandoff.width
        #expect(width == .int16in32 || width == .int16in24, "handoff under Always-24+16 should be 16-in-int* container, got \(width)")
        #expect(session.showsHandoff24Badge, "Source Always-24 badge must light on \(width)")
        session.setAlways24BitPipe(false)
        #expect(!(session.showsHandoff24Badge))
    }

    @MainActor
    @Test func always32BadgeLightsOnInt16In32AndInt24In32() {
        #expect(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: false, rendererMax: 32) == .int16in32, "Always-32 mid-pipe hop under int32 container + 16 content is 16-in-int32")
        #expect(PackedPipe.packedHopWidth(nativeBits: 24, dspOn: false, lock24: false, rendererMax: 32) == .int24in32, "Always-32 mid-pipe hop under int32 container + 24 content is 24-in-int32")
        let session = StreamSession(preview: .streaming)
        defer {
            session.http.stop()
            session.setIsStreaming(false)
        }
        let cd16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        session.music.lastMusicFormat = cd16
        session.inputFormat = cd16
        session.dsp.setIsUpsamplingEnabled(false)
        session.setAlways32BitPipe(true)
        #expect(session.dsp.always32BitPipe)
        #expect(!(session.dsp.always24BitPipe))
        let width16 = session.tapPackedHandoff.width
        #expect(width16 == .int16in32 || width16 == .int16in24, "handoff under Always-32+16 should be 16-in-int* container, got \(width16)")
        #expect(session.showsHandoff32Badge, "Source Always-32 badge must light on \(width16)")
        #expect(session.alwaysWidenBadgeName == PackedPipe.always32Name)
        #expect(!(session.showsHandoff24Badge))

        let hi24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        session.music.lastMusicFormat = hi24
        session.inputFormat = hi24
        let width24 = session.tapPackedHandoff.width
        #expect(width24 == .int24in32 || width24 == .int16in32, "handoff under Always-32+24 should be *-in-int32, got \(width24)")
        #expect(session.showsHandoff32Badge, "Source Always-32 badge must light on \(width24)")
        #expect(session.alwaysWidenBadgeName == PackedPipe.always32Name)

        session.setAlways32BitPipe(false)
        #expect(!(session.showsHandoff32Badge))
        #expect(session.alwaysWidenBadgeName == nil)
    }
}
