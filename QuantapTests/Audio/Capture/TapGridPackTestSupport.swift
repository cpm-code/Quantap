import AppKit
import AudioToolbox
import AVFoundation
import CoreAudio
import CoreGraphics
import Darwin
import Foundation
@testable import Quantap
import simd

/// Finest integer grid for one Source block (Float32 never returns `.int32`).
enum TapBlockGrid: CaseIterable, Equatable, Sendable {
    case int16
    case int24
    case int32
    case offUnitDyadic

    var bits: Int {
        switch self {
        case .int16: 16
        case .int24: 24
        case .int32: 32
        case .offUnitDyadic: .max
        }
    }

    func isExact(inPipeBits pipeBits: Int) -> Bool {
        bits <= pipeBits
    }

    var code: Int32 {
        switch self {
        case .int16: Int32(quantapGridInt16)
        case .int24: Int32(quantapGridInt24)
        case .int32: Int32(quantapGridInt32)
        case .offUnitDyadic: Int32(quantapGridOffUnitDyadic)
        }
    }

    static func of(code: Int32) -> TapBlockGrid {
        switch code {
        case Int32(quantapGridInt16): .int16
        case Int32(quantapGridInt24): .int24
        case Int32(quantapGridInt32): .int32
        default: .offUnitDyadic
        }
    }

    static func join(_ a: TapBlockGrid, _ b: TapBlockGrid) -> TapBlockGrid {
        of(code: quantap_grid_join(a.code, b.code))
    }

    static let scale16 = 32_768.0
    static let scale24 = 8_388_608.0
    static let scale32 = 2_147_483_648.0

    @inline(__always)
    static func of(_ x: Double) -> TapBlockGrid {
        of(code: quantap_grid_of_double(x))
    }

    @inline(__always)
    static func ofSourceFloat(_ x: Float) -> TapBlockGrid {
        of(code: quantap_grid_of_source_float(x))
    }

    static func classify(_ source: UnsafePointer<Float>, stride: Int, count: Int) -> TapBlockGrid {
        of(code: quantap_grid_classify_float(source, Int32(clamping: stride), Int32(clamping: count)))
    }

    static func classify(
        left: UnsafePointer<Float>,
        leftStride: Int,
        right: UnsafePointer<Float>,
        rightStride: Int,
        frames: Int
    ) -> TapBlockGrid {
        of(code: quantap_grid_classify_stereo(
            left,
            Int32(clamping: leftStride),
            right,
            Int32(clamping: rightStride),
            Int32(clamping: frames)
        ))
    }
}

extension QuantapSRCGrid {
    var bits: Int {
        Int(bytes) * 8
    }
}

enum TapGridPack {
    @inline(__always)
    static func word(
        _ x: Double,
        block: TapBlockGrid,
        pipe: QuantapSRCGrid,
        dither: inout HPTPDFDither,
        channel: Int
    ) -> Int32 {
        dither.gridWord(x, block: block.code, pipeBytes: pipe.bytes, channel: Int32(channel))
    }
}

/// Exact double on full scale 1 for generic (non-Float32) pack without Float truncation.
struct TapGenericSample: Equatable, Sendable {
    var isFloat: Bool
    var isNonInterleaved: Bool
    var containerBytes: Int
    var bitsPerChannel: Int
    var alignedHigh: Bool
    var channels: Int

    var cFormat: QuantapTapSourceFormat {
        QuantapTapSourceFormat(
            isFloat: isFloat ? 1 : 0,
            isNonInterleaved: isNonInterleaved ? 1 : 0,
            containerBytes: Int32(clamping: containerBytes),
            bitsPerChannel: Int32(clamping: bitsPerChannel),
            alignedHigh: alignedHigh ? 1 : 0,
            channels: Int32(clamping: channels)
        )
    }

    var sourceBits: Int {
        var format = cFormat
        return Int(quantap_tap_source_bits(&format))
    }

    func read(
        left: UnsafeRawPointer?,
        right: UnsafeRawPointer?,
        interleaved: UnsafeRawPointer?,
        frame: Int,
        channel: Int
    ) -> Double {
        var format = cFormat
        return quantap_tap_source_read(&format, left, right, interleaved, Int32(clamping: frame), Int32(clamping: channel))
    }
}

enum TapGridSkip {
    static func line(measuredHz: Double, packHz: Double, lost: Bool) -> String {
        if lost {
            return String(format: "grid-skip cadence-lost tap=%.0f pack=%.0f", measuredHz, packHz)
        }
        if measuredHz < StreamFormat.minRate {
            return String(format: "grid-skip unmeasured pack=%.0f", packHz)
        }
        return String(format: "grid-skip cadence tap=%.0f pack=%.0f", measuredHz, packHz)
    }

    static func uiLine(measuredHz: Double, packHz: Double, lost: Bool) -> String {
        if lost {
            return String(format: "Source grid skip · cadence lost (was %.0f Hz)", measuredHz)
        }
        if measuredHz < StreamFormat.minRate {
            return String(format: "Source grid skip · waiting for cadence (pack %.0f Hz)", packHz)
        }
        return String(format: "Source grid skip · %.0f Hz callbacks vs %.0f Hz pack", measuredHz, packHz)
    }

    static func resumeLine(measuredHz: Double, packHz: Double) -> String {
        String(format: "grid-vote resume tap=%.0f pack=%.0f", measuredHz, packHz)
    }

    static func resumeUILine(measuredHz: Double, packHz: Double) -> String {
        String(format: "Source grid vote · %.0f Hz callbacks match %.0f Hz pack", measuredHz, packHz)
    }
}
