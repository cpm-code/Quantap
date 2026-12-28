import AudioToolbox
import CoreAudio
import Foundation

extension DSPLivePipeline {
    convenience init?(cloning other: DSPLivePipeline, limitCeilingDb: Double? = nil) {
        self.init(
            phase: other.phase,
            filterLength: other.filterLength,
            multiplier: other.multiplier,
            sampleRate: other.sampleRate,
            soloDelta: other.soloDelta,
            passband: other.passband,
            allowImaging: other.allowImaging,
            dither: other.dither,
            blockFrames: other.blockFrames,
            parameters: other.parameters,
            truePeakLimit: other.truePeakLimit,
            limitCeilingDb: limitCeilingDb ?? other.limitCeilingDb
        )
    }
}

extension DSPLivePipeline {
    @discardableResult
    func packHoldInterleavedFloat32(
        _ src: UnsafePointer<Float>,
        packed24: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        if DSPLive.packHoldBits(outputBits) >= 32 {
            return Self.packHold32(interleavedTap: src, tapFrames: blockFrames, multiplier: multiplier, packed: packed24)
        }
        return Self.packHold24(interleavedTap: src, tapFrames: blockFrames, multiplier: multiplier, packed24: packed24)
    }

    static func packHold(
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        bits: Int32,
        packed: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        var peakL: Float = 0
        var peakR: Float = 0
        quantap_dsp_pack_hold(interleavedTap, Int32(tapFrames), Int32(multiplier), bits, packed, &peakL, &peakR)
        return (peakL, peakR)
    }

    static func packHold24(
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        packed24: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        packHold(interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 24, packed: packed24)
    }

    /// Uses the 2^23 scale (not 2^23 - 1) to match TAP int24 recovery.
    static func floatToInt24(_ x: Float) -> Int32 {
        AudioFormatAnalyzer.recoveredInt24(x)
    }

    static func packHold32(
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        packed: UnsafeMutablePointer<UInt8>
    ) -> (peakL: Float, peakR: Float) {
        packHold(interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 32, packed: packed)
    }

    private static func packedMaxAbsDeltaC(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int,
        bits: Int32
    ) -> Float {
        quantap_dsp_packed_max_abs_delta(fir, hold, Int32(frames), bits)
    }

    static func packed24MaxAbsDelta(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int
    ) -> Float {
        packedMaxAbsDeltaC(fir, hold, frames: frames, bits: 24)
    }

    static func packedHoldTapDelta(
        _ packedHold: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        bits: Int32
    ) -> Float {
        quantap_dsp_packed_hold_tap_delta(packedHold, interleavedTap, Int32(tapFrames), Int32(multiplier), bits)
    }

    static func packed24HoldTapDelta(
        _ packedHold: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int
    ) -> Float {
        packedHoldTapDelta(packedHold, interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 24)
    }

    private static func packedFIRTapDeltaC(
        _ packedFIR: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        tapPhase: Int,
        bits: Int32
    ) -> Float {
        quantap_dsp_packed_fir_tap_delta(packedFIR, interleavedTap, Int32(tapFrames), Int32(multiplier), Int32(tapPhase), bits)
    }

    /// `tapPhase` is `peakIndex % multiplier`.
    static func packed24FIRTapDelta(
        _ packedFIR: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int,
        tapPhase: Int
    ) -> Float {
        packedFIRTapDeltaC(
            packedFIR,
            interleavedTap: interleavedTap,
            tapFrames: tapFrames,
            multiplier: multiplier,
            tapPhase: tapPhase,
            bits: 24
        )
    }

    static func packed32MaxAbsDelta(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int
    ) -> Float {
        packedMaxAbsDeltaC(fir, hold, frames: frames, bits: 32)
    }

    static func packed32HoldTapDelta(
        _ packedHold: UnsafePointer<UInt8>,
        interleavedTap: UnsafePointer<Float>,
        tapFrames: Int,
        multiplier: Int
    ) -> Float {
        packedHoldTapDelta(packedHold, interleavedTap: interleavedTap, tapFrames: tapFrames, multiplier: multiplier, bits: 32)
    }

    static func packedMaxAbsDelta(
        _ fir: UnsafePointer<UInt8>,
        _ hold: UnsafePointer<UInt8>,
        frames: Int,
        outputBits: Int
    ) -> Float {
        if DSPLive.packHoldBits(outputBits) >= 32 {
            return packed32MaxAbsDelta(fir, hold, frames: frames)
        }
        return packed24MaxAbsDelta(fir, hold, frames: frames)
    }
}

extension QuantapLivePipelineKernelSnap {
    static func phase(_ code: Int32) -> DSPPhase {
        DSPPhase(rawValue: DSPPhase.RawValue(code)) ?? .linear
    }

    static func passband(_ code: Int32) -> DSPPassband {
        switch Int(code) {
        case 1: .steep
        case 2: .sox
        case 3: .relaxed
        default: .brickWall
        }
    }

    static func prototype(_ code: Int32) -> DSPPrototype {
        switch Int(code) {
        case 1: .kaiser
        case 2: .remez
        default: .hann
        }
    }

    static func phaseMath(_ code: Int32) -> DSPPhaseMath {
        DSPPhaseMath(rawValue: DSPPhaseMath.RawValue(code)) ?? .soxLerp
    }

    static func hybridSplit(_ code: Int32) -> DSPHybridSplit {
        DSPHybridSplit(rawValue: DSPHybridSplit.RawValue(code)) ?? .complementary
    }

    static func parameters(_ snap: QuantapLivePipelineKernelSnap) -> DSPAdvancedParameters {
        DSPAdvancedParameters(
            prototype: prototype(snap.prototype),
            phaseMath: phaseMath(snap.phaseMath),
            hybridSplit: hybridSplit(snap.hybridSplit),
            convolve: DSPConvolve.fromBridgeCode(snap.convolve) ?? .polyphase
        )
    }
}
