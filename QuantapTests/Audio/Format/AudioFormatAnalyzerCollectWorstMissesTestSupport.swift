import Foundation
import os
import OSLog
@testable import Quantap

extension AudioFormatAnalyzer {
    func collectWorstMisses(
        floats: UnsafePointer<Float>,
        stride: Int,
        count: Int,
        planar: Bool,
        channel: Int,
        channels: Int,
        bestF: inout [Float],
        bestW: inout [Int32],
        bestE: inout [Double],
        bestFr: inout [Int],
        bestCh: inout [Int]
    ) {
        let slots = bestE.count
        guard stride > 0, slots > 0 else { return }
        withScratchRead { _, _, residual, fixed, _, lastProbeCount in
            let n = min(count, lastProbeCount)
            guard n > 0 else { return }
            residual.withUnsafeBufferPointer { resBuf in
                fixed.withUnsafeBufferPointer { fixBuf in
                    guard let res = resBuf.baseAddress, let fix = fixBuf.baseAddress else { return }
                    Self.collectWorstMisses(
                        residual: res,
                        fixed: fix,
                        floats: floats,
                        stride: stride,
                        count: n,
                        planar: planar,
                        channel: channel,
                        channels: channels,
                        bestF: &bestF,
                        bestW: &bestW,
                        bestE: &bestE,
                        bestFr: &bestFr,
                        bestCh: &bestCh
                    )
                }
            }
        }
    }

    /// Live PCM-trace insertion. `quantap_tap_collect_worst_misses`.
    static func collectWorstMisses(
        residual: UnsafePointer<Float>,
        fixed: UnsafePointer<Int32>,
        floats: UnsafePointer<Float>,
        stride: Int,
        count: Int,
        planar: Bool,
        channel: Int,
        channels: Int,
        bestF: inout [Float],
        bestW: inout [Int32],
        bestE: inout [Double],
        bestFr: inout [Int],
        bestCh: inout [Int]
    ) {
        let slots = bestE.count
        guard count > 0, stride > 0, slots > 0 else { return }
        bestF.withUnsafeMutableBufferPointer { fBuf in
            bestW.withUnsafeMutableBufferPointer { wBuf in
                bestE.withUnsafeMutableBufferPointer { eBuf in
                    bestFr.withUnsafeMutableBufferPointer { frBuf in
                        bestCh.withUnsafeMutableBufferPointer { chBuf in
                            guard let f = fBuf.baseAddress, let w = wBuf.baseAddress,
                                  let e = eBuf.baseAddress, let fr = frBuf.baseAddress,
                                  let ch = chBuf.baseAddress else { return }
                            quantap_tap_collect_worst_misses(
                                residual,
                                fixed,
                                floats,
                                Int32(stride),
                                Int32(count),
                                planar ? 1 : 0,
                                Int32(channel),
                                Int32(channels),
                                f,
                                w,
                                e,
                                fr,
                                ch,
                                Int32(slots)
                            )
                        }
                    }
                }
            }
        }
    }

    /// Live modified-24 dump. `quantap_tap_collect_worst_material_lsb`.
    static func collectWorstMaterialLSB(
        fixed: UnsafePointer<Int32>,
        floats: UnsafePointer<Float>,
        stride: Int,
        count: Int,
        planar: Bool,
        channel: Int,
        channels: Int,
        bestF: inout [Float],
        bestW: inout [Int32],
        bestE: inout [Double],
        bestFr: inout [Int],
        bestCh: inout [Int],
        bestLSB: inout [Int]
    ) {
        let slots = bestLSB.count
        guard count > 0, stride > 0, slots > 0 else { return }
        bestF.withUnsafeMutableBufferPointer { fBuf in
            bestW.withUnsafeMutableBufferPointer { wBuf in
                bestE.withUnsafeMutableBufferPointer { eBuf in
                    bestFr.withUnsafeMutableBufferPointer { frBuf in
                        bestCh.withUnsafeMutableBufferPointer { chBuf in
                            bestLSB.withUnsafeMutableBufferPointer { lsbBuf in
                                guard let f = fBuf.baseAddress, let w = wBuf.baseAddress,
                                      let e = eBuf.baseAddress, let fr = frBuf.baseAddress,
                                      let ch = chBuf.baseAddress, let lsb = lsbBuf.baseAddress else { return }
                                quantap_tap_collect_worst_material_lsb(
                                    fixed,
                                    floats,
                                    Int32(stride),
                                    Int32(count),
                                    planar ? 1 : 0,
                                    Int32(channel),
                                    Int32(channels),
                                    f,
                                    w,
                                    e,
                                    fr,
                                    ch,
                                    lsb,
                                    Int32(slots)
                                )
                            }
                        }
                    }
                }
            }
        }
    }

    /// Last-probe LSBytes (interleaved `probe()` already filled `fixed`).
    func collectWorstMaterialLSBFromLastProbe(
        floats: UnsafePointer<Float>,
        stride: Int,
        count: Int,
        planar: Bool,
        channel: Int,
        channels: Int,
        bestF: inout [Float],
        bestW: inout [Int32],
        bestE: inout [Double],
        bestFr: inout [Int],
        bestCh: inout [Int],
        bestLSB: inout [Int]
    ) {
        withScratchRead { _, _, _, fixed, _, lastProbeCount in
            let n = min(count, lastProbeCount)
            guard n > 0 else { return }
            fixed.withUnsafeBufferPointer { fixBuf in
                guard let fix = fixBuf.baseAddress else { return }
                Self.collectWorstMaterialLSB(
                    fixed: fix,
                    floats: floats,
                    stride: stride,
                    count: n,
                    planar: planar,
                    channel: channel,
                    channels: channels,
                    bestF: &bestF,
                    bestW: &bestW,
                    bestE: &bestE,
                    bestFr: &bestFr,
                    bestCh: &bestCh,
                    bestLSB: &bestLSB
                )
            }
        }
    }
}
