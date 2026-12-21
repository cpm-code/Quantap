@testable import Quantap
import Testing

struct PackedPipeTests {
    @Test func always24IsParkedWhileDSPIsOnInEveryBranch() {
        for music in [16, 24] {
            for max in [24, 32] {
                for bits in [24, 32] {
                    #expect(PackedPipe.packedDepth(musicBits: music, dspOn: true, always24: true, rendererMax: max, dspOutputBits: bits) == PackedPipe.packedDepth(musicBits: music, dspOn: true, always24: false, rendererMax: max, dspOutputBits: bits), "music=\(music) max=\(max) bits=\(bits)")
                }
            }
        }
        #expect(PackedPipe.always24Name == "Always-24")
        #expect(PackedPipe.always24Help(dspOn: false) == PackedPipe.always24Help)
        #expect(PackedPipe.always24Help.hasPrefix("Pads 16-bit tracks to 24-bit"))
        #expect(PackedPipe.always24Help(dspOn: true).hasPrefix("Applies when DSP is off."))
        #expect(PackedPipe.always24Help(dspOn: true).contains("Pads 16-bit tracks to 24-bit"))
        #expect(PackedPipe.always24Help(dspOn: true).hasSuffix(PackedPipe.always24Help))
        #expect(PackedPipe.always24Help.contains("16-bit outputs stay 16-bit"))
        #expect(PackedPipe.always24Help.contains("sample-rate changes still reclock"))
        #expect(!(PackedPipe.always24Help.contains("TAP stays")))
        #expect(!(PackedPipe.always24Help.contains("TAP container")))
        #expect(!(PackedPipe.always24Help.contains("Always int24 handoff")))
        #expect(!(PackedPipe.always24Name.contains("Handoff 24")))

        #expect(PackedPipe.always24Log(on: true, dspOn: false).hasPrefix("\(PackedPipe.always24Name) — Source stays native"))
        #expect(PackedPipe.always24Log(on: false, dspOn: false).hasPrefix("Handoff follows native 16/24"))
        #expect(PackedPipe.always24Log(on: true, dspOn: true).contains("parked while DSP is on"))
        #expect(PackedPipe.always24Log(on: true, dspOn: true).contains("stored"))
        #expect(PackedPipe.always24Log(on: true, dspOn: true).hasPrefix("\(PackedPipe.always24Name) stored"))
        #expect(PackedPipe.always24Log(on: false, dspOn: true).contains("parked while DSP is on"))
        #expect(PackedPipe.always24Log(on: false, dspOn: true).hasPrefix("Handoff will follow native 16/24"))
        let logs = [true, false].flatMap { on in [true, false].map { PackedPipe.always24Log(on: on, dspOn: $0) } }
        #expect(Set(logs).count == 4, "each on × dspOn pair has its own line")
        for line in logs {
            #expect(!(line.contains("Always int24 handoff")), "\(line)")
            #expect(!(line.contains("Handoff 24")), "\(line)")
        }

        #expect(PackedPipe.always24Rebuilds(dspOn: false))
        #expect(!(PackedPipe.always24Rebuilds(dspOn: true)))
    }

    @Test func chainDepthStoryEveryRoleAndHelpBranch() {
        let roles: [(Int32, String)] = [
            (Int32(quantapChainDepthAlways24), "always24"),
            (Int32(quantapChainDepthHandoff), "handoff"),
            (Int32(quantapChainDepthWire), "wire"),
            (Int32(quantapChainDepthVolume), "volume"),
        ]
        let titles: [Int32: String] = [
            Int32(quantapChainDepthAlways24): PackedPipe.always24Name,
            Int32(quantapChainDepthHandoff): DSPOutputDepth.cardLabel,
            Int32(quantapChainDepthWire): "Wire",
            Int32(quantapChainDepthVolume): "Volume",
        ]
        for (role, name) in roles {
            let title = OutputRouter.chainDepthTitle(role)
            let line = OutputRouter.chainDepthLine(role)
            #expect(title == titles[role], "\(name)")
            #expect(!(title.isEmpty), "\(name)")
            #expect(!(line.isEmpty), "\(name)")
            #expect(line.contains(title), "\(name): \(line)")
            #expect(OutputRouter.chainDepthHelp(role, detail: "") == line)
            #expect(OutputRouter.chainDepthHelp(role, detail: "   \n") == line)
            let withDetail = OutputRouter.chainDepthHelp(role, detail: "Detail stays after the gloss.")
            #expect(withDetail.hasPrefix(line), "\(withDetail)")
            #expect(withDetail.hasSuffix("Detail stays after the gloss."), "\(withDetail)")
            #expect(!(title.contains("Out")), "\(name)")
            #expect(!(line.contains("Always int24 handoff")), "\(line)")
            #expect(!(line.contains("Handoff 24")), "\(line)")
        }
        #expect(OutputRouter.chainDepthTitle(Int32(quantapChainDepthAlways24)) == PackedPipe.always24Name)
        #expect(OutputRouter.chainDepthTitle(Int32(quantapChainDepthHandoff)) == "Handoff")
        #expect(OutputRouter.chainDepthTitle(Int32(quantapChainDepthHandoff)) != "Out")
        let always24 = OutputRouter.chainDepthLine(Int32(quantapChainDepthAlways24))
        let handoffLine = OutputRouter.chainDepthLine(Int32(quantapChainDepthHandoff))
        let wire = OutputRouter.chainDepthLine(Int32(quantapChainDepthWire))
        #expect(always24.contains("Source native"))
        #expect(always24.contains("renderer/DAC egress"))
        #expect(!(always24.contains("TAP container")))
        #expect(!(always24.contains("Always int24")))
        #expect(!(handoffLine.contains("Handoff 24")))
        #expect(!(wire.contains(PackedPipe.always24Name)))
        #expect(!(handoffLine.contains("Wire")))
        #expect(!(always24.contains("Wire")))

        let handoff = TapHandoff.int16.asGiven(nativeBits: 16, lock24: true, rendererMax: 24, rate: nil)
        #expect(handoff.width == .int16in32)
        #expect(handoff.help.hasPrefix("\(PackedPipe.always24Name): Source stays"), "\(handoff.help)")
        #expect(handoff.help.contains("Renderer/DAC egress"), "\(handoff.help)")
        #expect(TapHandoff.int16.givenHelp(lock24: true, nativeLabel: HopWidth.int16.label) == handoff.help)
        let unlocked = TapHandoff.int16.asGiven(nativeBits: 16, lock24: false, rendererMax: 24, rate: nil)
        #expect(unlocked.help == "Handoff follows Source native 16/24.")
        #expect(TapHandoff.int16.givenHelp(lock24: false, nativeLabel: HopWidth.int16.label) == "Handoff follows Source native 16/24.")
        let native24Locked = TapHandoff.int24.asGiven(nativeBits: 24, lock24: true, rendererMax: 24, rate: nil)
        #expect(native24Locked.help == "Handoff follows Source native 16/24.", "Always-24 on a native-24 TAP is not 16-in-int24 chrome")
        #expect(TapHandoff.int24.givenHelp(lock24: true, nativeLabel: HopWidth.int24.label) == "Handoff follows Source native 16/24.")
    }

    @Test func packedDepthTable() {
        struct Row {
            var music: Int
            var dspOn: Bool
            var always24: Bool
            var rendererMax: Int
            var packed: Int
        }
        let rows: [Row] = [
            Row(music: 16, dspOn: false, always24: false, rendererMax: 24, packed: 32),
            Row(music: 16, dspOn: false, always24: true, rendererMax: 24, packed: 32),
            Row(music: 16, dspOn: false, always24: true, rendererMax: 16, packed: 16),
            Row(music: 24, dspOn: false, always24: false, rendererMax: 24, packed: 32),
            Row(music: 24, dspOn: false, always24: true, rendererMax: 24, packed: 32),
            Row(music: 16, dspOn: true, always24: false, rendererMax: 24, packed: 32),
            Row(music: 24, dspOn: true, always24: false, rendererMax: 24, packed: 32),
            Row(music: 16, dspOn: true, always24: true, rendererMax: 24, packed: 32),
            Row(music: 24, dspOn: true, always24: true, rendererMax: 24, packed: 32),
            Row(music: 16, dspOn: true, always24: false, rendererMax: 16, packed: 16),
            Row(music: 16, dspOn: true, always24: false, rendererMax: 32, packed: 32),
            Row(music: 24, dspOn: true, always24: false, rendererMax: 32, packed: 32),
        ]
        for row in rows {
            let got = PackedPipe.packedDepth(
                musicBits: row.music,
                dspOn: row.dspOn,
                always24: row.always24,
                rendererMax: row.rendererMax
            )
            #expect(got == row.packed, "music=\(row.music) dsp=\(row.dspOn) lock=\(row.always24) max=\(row.rendererMax)")
        }
    }

    @Test func hTTPHoldsDepthAtSameRateWhenLocked() {
        let lockOn16 = PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24)
        let lockOn24 = PackedPipe.packedDepth(musicBits: 24, dspOn: false, always24: true, rendererMax: 24)
        #expect(lockOn16 == 32)
        #expect(lockOn24 == 32)
        #expect(lockOn16 == lockOn24)

        let lockOff16 = PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: false, rendererMax: 24)
        let lockOff24 = PackedPipe.packedDepth(musicBits: 24, dspOn: false, always24: false, rendererMax: 24)
        #expect(lockOff16 == 32)
        #expect(lockOff24 == 32)
        #expect(lockOff16 == lockOff24)
    }

    @Test func localDACUsesTheSamePackedDepthAsHTTP() {
        let depth = PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24)
        #expect(depth == 32)
    }

    @Test func lockDoesNotHoldRate() {
        let at441 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let at96 = StreamFormat(sampleRate: 96_000, bitDepth: 16, channels: 2)
        let pipe441 = StreamFormat(
            sampleRate: StreamFormat.cdRate,
            bitDepth: PackedPipe.packedDepth(
                musicBits: 16, dspOn: false, always24: true, rendererMax: 24
            ),
            channels: 2
        )
        let pipe96 = StreamFormat(
            sampleRate: 96_000,
            bitDepth: PackedPipe.packedDepth(
                musicBits: 16, dspOn: false, always24: true, rendererMax: 24
            ),
            channels: 2
        )
        #expect(pipe441.bitDepth == 32)
        #expect(pipe96.bitDepth == 32)
        #expect(at96.matchesRate(pipe96.sampleRate))
        #expect(!(at441.matchesRate(pipe96.sampleRate)))
        #expect(!(PackedPipe.nativeMatchesPipe(at441, pipe96, always24: true)))
        #expect(PackedPipe.nativeMatchesPipe(at441, pipe441, always24: true))
    }

    @Test func nativeMatchesLocked16in24() {
        let native16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let pipe24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let native24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        #expect(PackedPipe.nativeMatchesPipe(native16, pipe24, always24: true))
        #expect(!(PackedPipe.nativeMatchesPipe(native16, pipe24, always24: false)))
        #expect(PackedPipe.nativeMatchesPipe(native24, pipe24, always24: false))
        #expect(PackedPipe.nativeMatchesPipe(native24, pipe24, always24: true))
        let pipe96 = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        #expect(!(PackedPipe.nativeMatchesPipe(native16, pipe96, always24: true)))
    }

    @Test func heldSameRateContainerHoldsBothDirectionsWhileStreaming() {
        let at16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let at24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let at96 = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        let idle = StreamFormat.fallback
        #expect(PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true) == at24, "24→16 at 44.1 must keep the 24 container")
        #expect(PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true).bitDepth == 24, "Always-24 off still holds 24→16 while streaming — USB restamp is the click")
        #expect(PackedPipe.heldSameRateContainer(live: at16, next: at24, streaming: true) == at16, "16→24 at same Hz must hold — widen Stop/Start skipped Local DAC IO")
        #expect(PackedPipe.heldSameRateContainer(live: at16, next: at16, streaming: true) == at16)
        #expect(PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: false) == at16, "idle follows the next file")
        #expect(PackedPipe.heldSameRateContainer(live: at24, next: at96, streaming: true) == at96, "rate change is not a depth hold")
        #expect(PackedPipe.heldSameRateContainer(live: idle, next: at16, streaming: true) == at16, "sub-floor live is not a container yet")
        var nanLive = at24
        nanLive.sampleRate = .nan
        #expect(PackedPipe.heldSameRateContainer(live: nanLive, next: at16, streaming: true) == at16)
        #expect(PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true).bitDepth == 24)
        for rate in StreamFormat.usbPCMRates {
            let at16 = StreamFormat(sampleRate: rate, bitDepth: 16, channels: 2)
            let at24 = StreamFormat(sampleRate: rate, bitDepth: 24, channels: 2)
            #expect(PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true) == at24, "24→16 at \(rate) must keep the 24 container")
            #expect(PackedPipe.heldSameRateContainer(live: at16, next: at24, streaming: true) == at16, "16→24 at \(rate) must hold while streaming")
        }
        for fromHz in StreamFormat.usbPCMRates {
            for toHz in StreamFormat.usbPCMRates where abs(fromHz - toHz) >= 1 {
                let live = StreamFormat(sampleRate: fromHz, bitDepth: 24, channels: 2)
                let next = StreamFormat(sampleRate: toHz, bitDepth: 16, channels: 2)
                #expect(PackedPipe.heldSameRateContainer(live: live, next: next, streaming: true) == next, "\(fromHz)→\(toHz) must not hold the old container")
            }
        }
    }

    @Test func playRateRejects192kPipeOn48kTap() {
        #expect(!(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: StreamFormat.dvdRate, tap: StreamFormat.dvdRate, dspL: 1)))
        #expect(!(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: 192_000, tap: StreamFormat.dvdRate, dspL: 1)))
        #expect(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: StreamFormat.dvdRate, tap: StreamFormat.dvdRate, dspL: 4))
        #expect(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: 0, tap: 192_000, dspL: 1))
        #expect(PackedPipe.playRateMatchesCapture(pipe: StreamFormat.cdRate, mix: StreamFormat.cdRate, tap: StreamFormat.dvdRate, dspL: 1))
    }

    @Test func playRateIsMixTimesLNotMix() {
        #expect(PackedPipe.playRate(capture: StreamFormat.dvdRate, dspL: 4) == 192_000)
        #expect(PackedPipe.playRate(capture: StreamFormat.dvdRate, dspL: 1) == StreamFormat.dvdRate)
        #expect(PackedPipe.playRate(capture: StreamFormat.cdRate, dspL: 4) == 176_400)
        #expect(PackedPipe.playRate(capture: 0, dspL: 4) == 0)
        #expect(PackedPipe.playRateMatchesCapture(
            pipe: PackedPipe.playRate(capture: StreamFormat.dvdRate, dspL: 4),
            mix: StreamFormat.dvdRate,
            tap: StreamFormat.dvdRate,
            dspL: 4
        ))
        #expect(!(PackedPipe.playRateMatchesCapture(
            pipe: StreamFormat.dvdRate,
            mix: StreamFormat.dvdRate,
            tap: StreamFormat.dvdRate,
            dspL: 4
        )))
        #expect(PackedPipe.playRate(capture: StreamFormat.cdRate, dspL: 1) == StreamFormat.cdRate)
    }

    @Test func mixHALDoesNotWriteLocalDACWhenLoopbackExists() {
        #expect(!(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: true, musicSharesLocalDAC: false)))
        #expect(!(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: true, musicSharesLocalDAC: true)))
        #expect(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: false, musicSharesLocalDAC: true))
        #expect(!(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: false, musicSharesLocalDAC: false)))
    }
}
