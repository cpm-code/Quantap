@testable import Quantap
import XCTest

final class PackedPipeHandoffDepthIsTests: XCTestCase {
    func testHandoffDepthIsThePackedContainer() {
        XCTAssertEqual(
            PackedPipe.handoffDepth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 24),
            PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24)
        )
        XCTAssertEqual(PackedPipe.handoffDepth(nativeBits: 16, dspOn: false, lock24: false, rendererMax: 24), 32)
        XCTAssertEqual(PackedPipe.handoffDepth(nativeBits: 24, dspOn: false, lock24: false, rendererMax: 24), 32)
    }

    func testHopWidthLabels() {
        XCTAssertEqual(HopWidth.native(16).label, "int16")
        XCTAssertEqual(HopWidth.allCases.map(\.doorCode), [
            quantapHopWidthUnknown, quantapHopWidthInt16, quantapHopWidthInt24, quantapHopWidthInt16in24,
            quantapHopWidthInt16in32, quantapHopWidthInt24in32, quantapHopWidthInt32, quantapHopWidthFloat32,
            quantapHopWidthFloat64,
        ].map { Int32($0) })
        XCTAssertEqual(HopWidth.allCases.map(\.label).joined(separator: " "),
                       "— int16 int24 16-in-int24 16-in-int32 24-in-int32 int32 float32 float64")
        XCTAssertEqual(StreamFormat(sampleRate: StreamFormat.cdRate, bitDepth: 16, channels: 2).contentDepthLabel, "16-bit content")
        XCTAssertEqual(StreamFormat(sampleRate: 96_000, bitDepth: 24, channels: 2).contentDepthLabel, "24-bit content")
        XCTAssertEqual(HopWidth.native(24).label, "int24")
        XCTAssertEqual(HopWidth.packedContainer(nativeBits: 16, handoffBits: 24).label, "16-in-int24")
        XCTAssertEqual(HopWidth.packedContainer(nativeBits: 24, handoffBits: 24).label, "int24")
        XCTAssertEqual(HopWidth.packedContainer(nativeBits: 16, handoffBits: 16).label, "int16")
        XCTAssertEqual(HopWidth.float64.label, "float64")
        XCTAssertEqual(HopWidth.float32.label, "float32")
        XCTAssertEqual(HopWidth.tapIdentified(modified: false, nativeBits: 16).label, "int16")
        XCTAssertEqual(HopWidth.tapIdentified(modified: false, nativeBits: 24).label, "int24")
        XCTAssertEqual(HopWidth.tapIdentified(modified: true, nativeBits: 16).label, "—")
        XCTAssertEqual(HopWidth.dacClient(.float32).label, "float32")
        XCTAssertEqual(HopWidth.dacClient(.idle).label, "—")
        XCTAssertEqual(HopWidth.int24in32.cardLabel, "24-in-int32")
        XCTAssertEqual(HopWidth.int16in32.cardLabel, "16-in-int32")
        XCTAssertEqual(HopWidth.int24.cardLabel, "int24")
        XCTAssertNotEqual(HopWidth.int24.cardLabel, HopWidth.int24in32.cardLabel)
        XCTAssertEqual(HopWidth.float32.cardLabel, "float32")
        XCTAssertEqual(HopWidth.int16.significantBitsLabel, "int16")
        XCTAssertEqual(HopWidth.int16in24.significantBitsLabel, "int16")
        XCTAssertEqual(HopWidth.int16in32.significantBitsLabel, "int16")
        XCTAssertEqual(HopWidth.int24.significantBitsLabel, "int24")
        XCTAssertEqual(HopWidth.int24in32.significantBitsLabel, "int24")
        XCTAssertEqual(HopWidth.int32.significantBitsLabel, "int32")
        XCTAssertEqual(HopWidth.float32.significantBitsLabel, "float32")
        XCTAssertEqual(HopWidth.float64.significantBitsLabel, "float64")
        XCTAssertEqual(HopWidth.unknown.significantBitsLabel, "—")
        XCTAssertEqual(HopWidth.physical(DACIntegerFill.floatClient(rate: StreamFormat.cdRate)), .float32)
        XCTAssertEqual(StreamFormat.rateLabel(for: StreamFormat.cdRate), "44.1 kHz")
        XCTAssertEqual(StreamFormat.rateLabel(for: 176_400), "176.4 kHz")
        XCTAssertTrue(PackedPipe.handoffWidened(nativeBits: 16, handoffBits: 24, lock24: true))
        XCTAssertFalse(PackedPipe.handoffWidened(nativeBits: 24, handoffBits: 24, lock24: true))
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: false, rendererMax: 24).label, "16-in-int32")
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 24).label, "16-in-int32")
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: true, lock24: false, rendererMax: 24).label, "int24")
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: true, lock24: true, rendererMax: 24).label, "int24")
        XCTAssertEqual(PackedPipe.packedNativeBits(musicBits: 24, tapBits: 16), 16)
        XCTAssertEqual(DSPHop.idle.output.label, "—")
        XCTAssertEqual(DSPHop.idle.process.label, "—")
        let tapGiven = TapHandoff.int16.asGiven(nativeBits: 16, lock24: true, rendererMax: 24, rate: "44.1 kHz")
        let live = DSPHop.live(ingest: tapGiven, playRate: "176.4 kHz")
        XCTAssertEqual(live.input, tapGiven.width)
        XCTAssertEqual(live.input, .int16in32)
        XCTAssertEqual(live.given.width, .int24)
        XCTAssertEqual(StageHandoff.catap().width, .float32)
        XCTAssertEqual(StageHandoff.catap().help, "Source In is float32.")
        XCTAssertFalse(StageHandoff.catap().help.contains("CATap"))
        XCTAssertFalse(StageHandoff.catap().help.contains("TAP"))
        XCTAssertEqual(
            PipelineHandoff.fromProcess(
                dspOn: true, tap: .int16, nativeBits: 16, lock24: true, rendererMax: 24
            ),
            live.given.width
        )
        XCTAssertEqual(
            PipelineHandoff.fromProcess(
                dspOn: false, tap: .int16, nativeBits: 16, lock24: true, rendererMax: 24
            ),
            .int16in32
        )
        XCTAssertEqual(
            PipelineHandoff.fromProcess(
                dspOn: true, tap: .int16, nativeBits: 16, lock24: true, rendererMax: 24
            ),
            PackedPipe.packedHopWidth(nativeBits: 16, dspOn: true, lock24: true, rendererMax: 24)
        )
        XCTAssertEqual(PipelineHandoff.fromProcess(dspOn: true, tap: .int16, nativeBits: 16, lock24: true, rendererMax: 16), .int16)
        XCTAssertNotEqual(live.given.width, .int16)
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: true, lock24: false, rendererMax: 16).label, "int16")
        XCTAssertEqual(DSPTapGrid.int16.hopWidth, .int16)
        XCTAssertEqual(DSPTapGrid.int24.hopWidth, .int24)
        XCTAssertEqual(DSPTapGrid.float.hopWidth, .float32)
        XCTAssertEqual(TapHandoff.int16.givenToNext(nativeBits: 16, lock24: true, rendererMax: 24), .int16in32)
        XCTAssertEqual(TapHandoff.int16.givenToNext(nativeBits: 16, lock24: false, rendererMax: 24), .int16in32)
        XCTAssertEqual(TapHandoff.int16.asGiven(nativeBits: 16, lock24: true, rendererMax: 24, rate: nil).width, .int16in32)
        XCTAssertEqual(
            TapHandoff.int16.asGiven(
                nativeBits: 16, lock24: true, rendererMax: 24, rate: nil
            ).width,
            live.input,
            "DSP In is TAP’s packed handoff (16-in-int32; Always-24 widens at sink)"
        )
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 24), .int16in32)
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: false, rendererMax: 24), .int16in32)
        XCTAssertEqual(live.process, .float64)
        XCTAssertEqual(live.output, .int24)
        XCTAssertNotEqual(live.output, .int16in24)
    }

    func testInt32ContainerPolicyWhenRendererAllows() {
        XCTAssertEqual(PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: false, rendererMax: 24), 32)
        XCTAssertEqual(PackedPipe.packedContentDepth(musicBits: 16, dspOn: false, always24: false, rendererMax: 24), 16)
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: false, rendererMax: 24), .int16in32)
    }

    func testAlways24WidensSinkNotMidPipe() {
        XCTAssertEqual(PackedPipe.packedDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24), 32)
        // Mid-pipe content stays classified 16; Always-24 widens only at sink.
        XCTAssertEqual(PackedPipe.packedContentDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24), 16)
        XCTAssertEqual(PackedPipe.sinkContentDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24), 24)
        XCTAssertEqual(PackedPipe.packedHopWidth(nativeBits: 16, dspOn: false, lock24: true, rendererMax: 24), .int16in32)
    }

    func testAlways32WidensSinkWhenFanoutAllows() {
        XCTAssertEqual(PackedPipe.packedContentDepth(musicBits: 16, dspOn: false, always24: false, rendererMax: 32), 16)
        XCTAssertEqual(PackedPipe.sinkContentDepth(musicBits: 16, dspOn: false, always24: false, rendererMax: 32, always32: true), 32)
        XCTAssertEqual(PackedPipe.sinkContentDepth(musicBits: 24, dspOn: false, always24: false, rendererMax: 32, always32: true), 32)
        // Lowest fanout denom 24 → Always-32 gated off; Always-24 still widens.
        XCTAssertEqual(PackedPipe.sinkContentDepth(musicBits: 16, dspOn: false, always24: true, rendererMax: 24, always32: true), 24)
        XCTAssertEqual(PackedPipe.sinkContentDepth(musicBits: 16, dspOn: false, always24: false, rendererMax: 24, always32: true), 16)
        XCTAssertFalse(PackedPipe.always32Allowed(rendererMax: 24))
        XCTAssertTrue(PackedPipe.always32Allowed(rendererMax: 32))
    }
}

// Test-only views on C door exports; production calls the doors directly.

extension HopWidth {
    static func packedContainer(nativeBits: Int, handoffBits: Int) -> HopWidth {
        fromNative(quantap_hop_width_packed_container(pipeInt(nativeBits), pipeInt(handoffBits))) ?? .int24
    }

    static func dacClient(_ kind: DACHALClientKind) -> HopWidth {
        if let layout = kind.integerLayout {
            let pipe = layout.payloadBits >= 16 ? layout.payloadBits : layout.bits
            return USBPhysicalMatrix.auhal(pipe: pipe, device: layout.bits)
        }
        if kind.isIdle { return .unknown }
        return .float32
    }
}

extension StreamFormat {
    static func isSubFloorClock(_ rate: Double) -> Bool {
        rate.isFinite && rate > 0 && rate < minRate
    }

    static func dspFloat32(sampleRate: Double) -> StreamFormat {
        StreamFormat(sampleRate: sampleRate, bitDepth: 32, channels: 2, isFloat: true)
    }

    static func capRate(_ source: Double, to available: [Double]) -> Double {
        available.withUnsafeBufferPointer {
            quantap_stream_cap_rate(source, $0.baseAddress, Int32(clamping: $0.count))
        }
    }

    static func capDepth(_ source: Int, to available: [Int]) -> Int {
        let depths = available.map(pipeInt)
        return depths.withUnsafeBufferPointer {
            Int(quantap_stream_cap_depth(pipeInt(source), $0.baseAddress, Int32(clamping: $0.count)))
        }
    }

    var contentDepthLabel: String {
        "\(bitDepth)-bit content"
    }
}

extension PackedPipe {
    static func heldSameRateContainer(live: StreamFormat, next: StreamFormat, streaming: Bool) -> StreamFormat {
        if quantap_held_same_rate_keep_live(live.sampleRate, next.sampleRate, streaming ? 1 : 0) != 0 {
            return live
        }
        return next
    }

    static func handoffWidened(nativeBits: Int, handoffBits: Int, lock24: Bool) -> Bool {
        quantap_packed_handoff_widened(pipeInt(nativeBits), pipeInt(handoffBits), lock24 ? 1 : 0) != 0
    }

    static func playRateMatchesCapture(pipe: Double, mix: Double, tap: Double, dspL: Int) -> Bool {
        quantap_packed_play_rate_matches_capture(pipe, mix, tap, pipeInt(dspL)) != 0
    }

    static func mixHALWritesLocalDAC(loopbackPresent: Bool, musicSharesLocalDAC: Bool) -> Bool {
        quantap_packed_mix_hal_writes_local_dac(loopbackPresent ? 1 : 0, musicSharesLocalDAC ? 1 : 0) != 0
    }

    static func always24Log(on: Bool, dspOn: Bool) -> String {
        HostPipePerformSwiftPolicy.always24LogFormat(on: on, dspOn: dspOn)
            ?? "\(always24Name)"
    }

    static func always24Rebuilds(dspOn: Bool) -> Bool {
        quantap_packed_always24_rebuilds(dspOn ? 1 : 0) != 0
    }
}
