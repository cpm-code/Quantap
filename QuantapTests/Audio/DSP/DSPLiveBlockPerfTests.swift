import CoreAudio
import Darwin
@testable import Quantap
import XCTest

/// One live block: lift + PEQ + FIR + limit + pack. Identity is the goldens.
/// Output rate is tap × L. Slack is 2× the ingress budget (trial).
final class DSPLiveBlockPerfTests: XCTestCase {
    private struct Row {
        let tapHz: Double
        let multiplier: Int
        var outHz: Double {
            tapHz * Double(multiplier)
        }
    }

    /// Common output rates 44.1–768 kHz, derived from the 44.1/48 family and L = 1, 2, 4, 8.
    /// 705.6 and 768 use default L = 4 on 176.4/192 so the budget is the tighter high-rate window.
    private let rows: [Row] = [
        Row(tapHz: StreamFormat.cdRate, multiplier: 1),
        Row(tapHz: StreamFormat.dvdRate, multiplier: 1),
        Row(tapHz: StreamFormat.cdRate, multiplier: 2),
        Row(tapHz: StreamFormat.dvdRate, multiplier: 2),
        Row(tapHz: StreamFormat.cdRate, multiplier: DSPLive.defaultMultiplier),
        Row(tapHz: StreamFormat.dvdRate, multiplier: DSPLive.defaultMultiplier),
        Row(tapHz: StreamFormat.cdRate, multiplier: 8),
        Row(tapHz: StreamFormat.dvdRate, multiplier: 8),
        Row(tapHz: StreamFormat.cdTimes4, multiplier: DSPLive.defaultMultiplier),
        Row(tapHz: StreamFormat.dvdTimes4, multiplier: DSPLive.defaultMultiplier),
    ]

    private let slack = 2.0

    func testLiveBlockEmitsAndFitsLooseBudget() {
        XCTAssertEqual(rows.map(\.outHz), [
            StreamFormat.cdRate,
            StreamFormat.dvdRate,
            StreamFormat.cdTimes2,
            StreamFormat.dvdTimes2,
            StreamFormat.cdTimes4,
            StreamFormat.dvdTimes4,
            StreamFormat.cdTimes8,
            StreamFormat.dvdTimes8,
            StreamFormat.cdTimes16,
            StreamFormat.dvdTimes16,
        ])
        for row in rows {
            measureRow(row)
        }
    }

    private func measureRow(_ row: Row) {
        guard let pipe = DSPLivePipeline(
            phase: .minimum,
            filterLength: DSPSincKernel.TapLength.k16,
            multiplier: row.multiplier,
            sampleRate: row.tapHz
        ) else {
            return XCTFail("live pipeline alloc out=\(row.outHz)")
        }
        var interleaved = [Float](repeating: 0, count: DSPLive.blockFrames * 2)
        var packed = [UInt8](repeating: 0, count: pipe.packedBytes)
        for i in 0..<DSPLive.blockFrames {
            let s = Float(0.2 * sin(2.0 * Double.pi * 440.0 * Double(i) / row.tapHz))
            interleaved[i * 2] = s
            interleaved[i * 2 + 1] = s
        }
        let words = DSPLiveWordFixtures.words(fromFloat: interleaved, frames: DSPLive.blockFrames)
        // Discard one block so the measured pass is steady-state, not first-block setup.
        _ = words.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!)
            }
        }
        var nanos = DSPBlockNanos()
        let peaks = words.withUnsafeBufferPointer { src in
            packed.withUnsafeMutableBufferPointer { dest in
                pipe.processWords(src.baseAddress!, packed24: dest.baseAddress!, nanos: &nanos)
            }
        }
        let used = Double(nanos.widen + nanos.peq + nanos.render + nanos.limit + nanos.pack)
        let budget = DSPLive.blockBudgetNs(tapRate: row.tapHz)
        let ratio = budget > 0 ? used / budget : .infinity
        let label =
            "cpu-headroom out=\(Int(row.outHz)) tap=\(Int(row.tapHz)) L=\(row.multiplier) " +
            "used_ns=\(Int(used)) budget_ns=\(Int(budget)) ratio=\(String(format: "%.4f", ratio)) slack=\(Int(slack))"
        print(label)
        XCTAssertTrue(packed.contains { $0 != 0 }, label)
        XCTAssertTrue(peaks.peakL.isFinite && peaks.peakR.isFinite, label)
        // At 1x with no interpolator the render stage is a buffer swap, which
        // can complete in the same clock tick and report 0 ns.
        if row.multiplier > 1 {
            XCTAssertGreaterThan(nanos.render, 0, label)
        }
        XCTAssertGreaterThan(nanos.pack, 0, label)
        XCTAssertLessThan(used, budget * slack, label)
    }

    /// One integer callback at 768 kHz must finish inside twice its period.
    func testLocalDACFillFitsOneHighRateCallback() {
        let frames = 512
        let rate = StreamFormat.dvdTimes16
        XCTAssertEqual(rate, 768_000)
        let periodNs = 1_000_000_000.0 * Double(frames) / rate
        var packed = [UInt8](repeating: 0, count: frames * 8)
        for index in stride(from: 0, to: packed.count, by: 8) {
            packed[index] = UInt8((index / 8) & 0xFF)
            packed[index + 1] = 0x10
        }
        let dest = UnsafeMutablePointer<UInt8>.allocate(capacity: packed.count)
        dest.initialize(repeating: 0, count: packed.count)
        defer { dest.deallocate() }
        var abl = AudioBufferList(
            mNumberBuffers: 1,
            mBuffers: AudioBuffer(
                mNumberChannels: 2,
                mDataByteSize: UInt32(packed.count),
                mData: dest
            )
        )
        var dither: UInt32 = 1
        var prevL = 0.0
        var prevR = 0.0
        func fillOnce() {
            packed.withUnsafeBufferPointer { src in
                withUnsafeMutablePointer(to: &abl) { list in
                    _ = quantap_dac_fill_integer(
                        list,
                        src.baseAddress,
                        Int32(frames),
                        Int32(frames),
                        4,
                        4,
                        32,
                        1,
                        1,
                        1,
                        &dither,
                        &prevL,
                        &prevR
                    )
                }
            }
        }
        for _ in 0..<4 {
            fillOnce()
        }
        let passes = 16
        let started = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
        for _ in 0..<passes {
            fillOnce()
        }
        let used = Double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - started) / Double(passes)
        XCTAssertLessThan(used, periodNs * slack, "integer fill \(Int(used)) ns, period \(Int(periodNs)) ns")
    }
}
