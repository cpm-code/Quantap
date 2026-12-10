@testable import Quantap
import XCTest

final class PackedPipeTests: XCTestCase {
    func testAlways24IsParkedWhileDSPIsOnInEveryBranch() {
        for music in [16, 24] {
            for max in [24, 32] {
                for bits in [24, 32] {
                    XCTAssertEqual(
                        PackedPipe.packedDepth(musicBits: music, dspOn: true, always24: true, rendererMax: max, dspOutputBits: bits),
                        PackedPipe.packedDepth(musicBits: music, dspOn: true, always24: false, rendererMax: max, dspOutputBits: bits),
                        "music=\(music) max=\(max) bits=\(bits)"
                    )
                }
            }
        }
        XCTAssertEqual(PackedPipe.always24Name, "Always-24")
        XCTAssertEqual(PackedPipe.always24Help(dspOn: false), PackedPipe.always24Help)
        XCTAssertTrue(PackedPipe.always24Help.hasPrefix("Always-24."))
        XCTAssertTrue(PackedPipe.always24Help(dspOn: true).hasPrefix("Applies when DSP is off."))
        XCTAssertTrue(PackedPipe.always24Help(dspOn: true).contains("Always-24."))
        XCTAssertTrue(PackedPipe.always24Help(dspOn: true).hasSuffix(PackedPipe.always24Help))
        XCTAssertTrue(PackedPipe.always24Help.contains("A 16-bit sink stays 16"))
        XCTAssertTrue(PackedPipe.always24Help.contains("Source stays native"))
        XCTAssertFalse(PackedPipe.always24Help.contains("TAP stays"))
        XCTAssertFalse(PackedPipe.always24Help.contains("TAP container"))
        XCTAssertFalse(PackedPipe.always24Help.contains("Always int24 handoff"))
        XCTAssertFalse(PackedPipe.always24Name.contains("Handoff 24"))

        XCTAssertTrue(PackedPipe.always24Log(on: true, dspOn: false).hasPrefix("\(PackedPipe.always24Name) — Source stays native"))
        XCTAssertTrue(PackedPipe.always24Log(on: false, dspOn: false).hasPrefix("Handoff follows native 16/24"))
        XCTAssertTrue(PackedPipe.always24Log(on: true, dspOn: true).contains("parked while DSP is on"))
        XCTAssertTrue(PackedPipe.always24Log(on: true, dspOn: true).contains("stored"))
        XCTAssertTrue(PackedPipe.always24Log(on: true, dspOn: true).hasPrefix("\(PackedPipe.always24Name) stored"))
        XCTAssertTrue(PackedPipe.always24Log(on: false, dspOn: true).contains("parked while DSP is on"))
        XCTAssertTrue(PackedPipe.always24Log(on: false, dspOn: true).hasPrefix("Handoff will follow native 16/24"))
        let logs = [true, false].flatMap { on in [true, false].map { PackedPipe.always24Log(on: on, dspOn: $0) } }
        XCTAssertEqual(Set(logs).count, 4, "each on × dspOn pair has its own line")
        for line in logs {
            XCTAssertFalse(line.contains("Always int24 handoff"), line)
            XCTAssertFalse(line.contains("Handoff 24"), line)
        }

        XCTAssertTrue(PackedPipe.always24Rebuilds(dspOn: false))
        XCTAssertFalse(PackedPipe.always24Rebuilds(dspOn: true))
    }

    func testChainDepthStoryEveryRoleAndHelpBranch() {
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
            XCTAssertEqual(title, titles[role], name)
            XCTAssertFalse(title.isEmpty, name)
            XCTAssertFalse(line.isEmpty, name)
            XCTAssertTrue(line.contains(title), "\(name): \(line)")
            XCTAssertEqual(OutputRouter.chainDepthHelp(role, detail: ""), line)
            XCTAssertEqual(OutputRouter.chainDepthHelp(role, detail: "   \n"), line)
            let withDetail = OutputRouter.chainDepthHelp(role, detail: "Detail stays after the gloss.")
            XCTAssertTrue(withDetail.hasPrefix(line), withDetail)
            XCTAssertTrue(withDetail.hasSuffix("Detail stays after the gloss."), withDetail)
            XCTAssertFalse(title.contains("Out"), name)
            XCTAssertFalse(line.contains("Always int24 handoff"), line)
            XCTAssertFalse(line.contains("Handoff 24"), line)
        }
        XCTAssertEqual(OutputRouter.chainDepthTitle(Int32(quantapChainDepthAlways24)), PackedPipe.always24Name)
        XCTAssertEqual(OutputRouter.chainDepthTitle(Int32(quantapChainDepthHandoff)), "Handoff")
        XCTAssertNotEqual(OutputRouter.chainDepthTitle(Int32(quantapChainDepthHandoff)), "Out")
        let always24 = OutputRouter.chainDepthLine(Int32(quantapChainDepthAlways24))
        let handoffLine = OutputRouter.chainDepthLine(Int32(quantapChainDepthHandoff))
        let wire = OutputRouter.chainDepthLine(Int32(quantapChainDepthWire))
        XCTAssertTrue(always24.contains("Source native"))
        XCTAssertTrue(always24.contains("renderer/DAC egress"))
        XCTAssertFalse(always24.contains("TAP container"))
        XCTAssertFalse(always24.contains("Always int24"))
        XCTAssertFalse(handoffLine.contains("Handoff 24"))
        XCTAssertFalse(wire.contains(PackedPipe.always24Name))
        XCTAssertFalse(handoffLine.contains("Wire"))
        XCTAssertFalse(always24.contains("Wire"))

        let handoff = TapHandoff.int16.asGiven(nativeBits: 16, lock24: true, rendererMax: 24, rate: nil)
        XCTAssertEqual(handoff.width, .int16in32)
        XCTAssertTrue(handoff.help.hasPrefix("\(PackedPipe.always24Name): Source stays"), handoff.help)
        XCTAssertTrue(handoff.help.contains("Renderer/DAC egress"), handoff.help)
        XCTAssertEqual(TapHandoff.int16.givenHelp(lock24: true, nativeLabel: HopWidth.int16.label), handoff.help)
        let unlocked = TapHandoff.int16.asGiven(nativeBits: 16, lock24: false, rendererMax: 24, rate: nil)
        XCTAssertEqual(unlocked.help, "Handoff follows Source native 16/24.")
        XCTAssertEqual(
            TapHandoff.int16.givenHelp(lock24: false, nativeLabel: HopWidth.int16.label),
            "Handoff follows Source native 16/24."
        )
        let native24Locked = TapHandoff.int24.asGiven(nativeBits: 24, lock24: true, rendererMax: 24, rate: nil)
        XCTAssertEqual(
            native24Locked.help,
            "Handoff follows Source native 16/24.",
            "Always-24 on a native-24 TAP is not 16-in-int24 chrome"
        )
        XCTAssertEqual(
            TapHandoff.int24.givenHelp(lock24: true, nativeLabel: HopWidth.int24.label),
            "Handoff follows Source native 16/24."
        )
    }

    func testPackedDepthTable() {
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
            XCTAssertEqual(got, row.packed, "music=\(row.music) dsp=\(row.dspOn) lock=\(row.always24) max=\(row.rendererMax)")
        }
    }

    func testHTTPHoldsDepthAtSameRateWhenLocked() {
        let lockOn16 = PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24)
        let lockOn24 = PackedPipe.packedDepth(musicBits: 24, dspOn: false, always24: true, rendererMax: 24)
        XCTAssertEqual(lockOn16, 32)
        XCTAssertEqual(lockOn24, 32)
        XCTAssertEqual(lockOn16, lockOn24)

        let lockOff16 = PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: false, rendererMax: 24)
        let lockOff24 = PackedPipe.packedDepth(musicBits: 24, dspOn: false, always24: false, rendererMax: 24)
        XCTAssertEqual(lockOff16, 32)
        XCTAssertEqual(lockOff24, 32)
        XCTAssertEqual(lockOff16, lockOff24)
    }

    func testLocalDACUsesTheSamePackedDepthAsHTTP() {
        let depth = PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24)
        XCTAssertEqual(depth, 32)
    }

    func testLockDoesNotHoldRate() {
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
        XCTAssertEqual(pipe441.bitDepth, 32)
        XCTAssertEqual(pipe96.bitDepth, 32)
        XCTAssertTrue(at96.matchesRate(pipe96.sampleRate))
        XCTAssertFalse(at441.matchesRate(pipe96.sampleRate))
        XCTAssertFalse(PackedPipe.nativeMatchesPipe(at441, pipe96, always24: true))
        XCTAssertTrue(PackedPipe.nativeMatchesPipe(at441, pipe441, always24: true))
    }

    func testNativeMatchesLocked16in24() {
        let native16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let pipe24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let native24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        XCTAssertTrue(PackedPipe.nativeMatchesPipe(native16, pipe24, always24: true))
        XCTAssertFalse(PackedPipe.nativeMatchesPipe(native16, pipe24, always24: false))
        XCTAssertTrue(PackedPipe.nativeMatchesPipe(native24, pipe24, always24: false))
        XCTAssertTrue(PackedPipe.nativeMatchesPipe(native24, pipe24, always24: true))
        let pipe96 = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        XCTAssertFalse(PackedPipe.nativeMatchesPipe(native16, pipe96, always24: true))
    }

    func testHeldSameRateContainerHoldsBothDirectionsWhileStreaming() {
        let at16 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2)
        let at24 = StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 24, channels: 2)
        let at96 = StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2)
        let idle = StreamFormat.fallback
        XCTAssertEqual(
            PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true),
            at24,
            "24→16 at 44.1 must keep the 24 container"
        )
        XCTAssertEqual(
            PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true).bitDepth,
            24,
            "Always-24 off still holds 24→16 while streaming — USB restamp is the click"
        )
        XCTAssertEqual(
            PackedPipe.heldSameRateContainer(live: at16, next: at24, streaming: true),
            at16,
            "16→24 at same Hz must hold — widen Stop/Start skipped Local DAC IO"
        )
        XCTAssertEqual(PackedPipe.heldSameRateContainer(live: at16, next: at16, streaming: true), at16)
        XCTAssertEqual(PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: false), at16, "idle follows the next file")
        XCTAssertEqual(
            PackedPipe.heldSameRateContainer(live: at24, next: at96, streaming: true),
            at96,
            "rate change is not a depth hold"
        )
        XCTAssertEqual(
            PackedPipe.heldSameRateContainer(live: idle, next: at16, streaming: true),
            at16,
            "sub-floor live is not a container yet"
        )
        var nanLive = at24
        nanLive.sampleRate = .nan
        XCTAssertEqual(PackedPipe.heldSameRateContainer(live: nanLive, next: at16, streaming: true), at16)
        XCTAssertEqual(PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true).bitDepth, 24)
        for rate in StreamFormat.usbPCMRates {
            let at16 = StreamFormat(sampleRate: rate, bitDepth: 16, channels: 2)
            let at24 = StreamFormat(sampleRate: rate, bitDepth: 24, channels: 2)
            XCTAssertEqual(
                PackedPipe.heldSameRateContainer(live: at24, next: at16, streaming: true),
                at24,
                "24→16 at \(rate) must keep the 24 container"
            )
            XCTAssertEqual(
                PackedPipe.heldSameRateContainer(live: at16, next: at24, streaming: true),
                at16,
                "16→24 at \(rate) must hold while streaming"
            )
        }
        for fromHz in StreamFormat.usbPCMRates {
            for toHz in StreamFormat.usbPCMRates where abs(fromHz - toHz) >= 1 {
                let live = StreamFormat(sampleRate: fromHz, bitDepth: 24, channels: 2)
                let next = StreamFormat(sampleRate: toHz, bitDepth: 16, channels: 2)
                XCTAssertEqual(
                    PackedPipe.heldSameRateContainer(live: live, next: next, streaming: true),
                    next,
                    "\(fromHz)→\(toHz) must not hold the old container"
                )
            }
        }
    }

    func testPlayRateRejects192kPipeOn48kTap() {
        XCTAssertFalse(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: StreamFormat.dvdRate, tap: StreamFormat.dvdRate, dspL: 1))
        XCTAssertFalse(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: 192_000, tap: StreamFormat.dvdRate, dspL: 1))
        XCTAssertTrue(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: StreamFormat.dvdRate, tap: StreamFormat.dvdRate, dspL: 4))
        XCTAssertTrue(PackedPipe.playRateMatchesCapture(pipe: 192_000, mix: 0, tap: 192_000, dspL: 1))
        XCTAssertTrue(
            PackedPipe.playRateMatchesCapture(pipe: StreamFormat.cdRate, mix: StreamFormat.cdRate, tap: StreamFormat.dvdRate, dspL: 1)
        )
    }

    func testPlayRateIsMixTimesLNotMix() {
        XCTAssertEqual(PackedPipe.playRate(capture: StreamFormat.dvdRate, dspL: 4), 192_000)
        XCTAssertEqual(PackedPipe.playRate(capture: StreamFormat.dvdRate, dspL: 1), StreamFormat.dvdRate)
        XCTAssertEqual(PackedPipe.playRate(capture: StreamFormat.cdRate, dspL: 4), 176_400)
        XCTAssertEqual(PackedPipe.playRate(capture: 0, dspL: 4), 0)
        XCTAssertTrue(
            PackedPipe.playRateMatchesCapture(
                pipe: PackedPipe.playRate(capture: StreamFormat.dvdRate, dspL: 4),
                mix: StreamFormat.dvdRate,
                tap: StreamFormat.dvdRate,
                dspL: 4
            )
        )
        XCTAssertFalse(
            PackedPipe.playRateMatchesCapture(
                pipe: StreamFormat.dvdRate,
                mix: StreamFormat.dvdRate,
                tap: StreamFormat.dvdRate,
                dspL: 4
            )
        )
        XCTAssertEqual(PackedPipe.playRate(capture: StreamFormat.cdRate, dspL: 1), StreamFormat.cdRate)
    }

    func testMixHALDoesNotWriteLocalDACWhenLoopbackExists() {
        XCTAssertFalse(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: true, musicSharesLocalDAC: false))
        XCTAssertFalse(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: true, musicSharesLocalDAC: true))
        XCTAssertTrue(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: false, musicSharesLocalDAC: true))
        XCTAssertFalse(PackedPipe.mixHALWritesLocalDAC(loopbackPresent: false, musicSharesLocalDAC: false))
    }
}
