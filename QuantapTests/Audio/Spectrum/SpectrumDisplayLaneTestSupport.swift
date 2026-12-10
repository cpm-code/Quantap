import Foundation
@testable import Quantap

/// Swift display-lane prep the analyser used before the native trace build. Kept as the reference
/// for the native build and the existing alignment tests.
extension SpectrumLane {
    func hzAligned(onto reference: SpectrumLane) -> SpectrumLane {
        let n = max(reference.fftSize / 2 + 1, 0)
        var out = [Float](repeating: -.infinity, count: n)
        var outSec = [Float](repeating: -.infinity, count: n)
        var outCount: Int32 = 0
        var outSecCount: Int32 = 0
        let code: Int32 = db.withUnsafeBufferPointer { srcBuf in
            dbSecondary.withUnsafeBufferPointer { secBuf in
                out.withUnsafeMutableBufferPointer { outBuf in
                    outSec.withUnsafeMutableBufferPointer { secOut in
                        quantap_spectrum_hz_align(
                            srcBuf.baseAddress,
                            Int32(srcBuf.count),
                            secBuf.baseAddress,
                            Int32(secBuf.count),
                            sampleRate,
                            Int32(fftSize),
                            Int32(reference.db.count),
                            reference.sampleRate,
                            Int32(reference.fftSize),
                            outBuf.baseAddress,
                            Int32(outBuf.count),
                            secOut.baseAddress,
                            Int32(secOut.count),
                            &outCount,
                            &outSecCount
                        )
                    }
                }
            }
        }
        switch code {
        case 1:
            return SpectrumLane(db: db, dbSecondary: dbSecondary, sampleRate: reference.sampleRate, fftSize: reference.fftSize)
        case 2:
            let count = Int(outCount)
            let secCount = Int(outSecCount)
            return SpectrumLane(
                db: Array(out.prefix(count)),
                dbSecondary: secCount > 0 ? Array(outSec.prefix(secCount)) : [],
                sampleRate: reference.sampleRate,
                fftSize: reference.fftSize
            )
        default:
            return self
        }
    }

    /// Replaces bins below `mix`'s Nyquist with `mix`'s anti-aliased passband while keeping ultrasonic bins.
    func passbandMixShared(onto mix: SpectrumLane) -> SpectrumLane {
        var out = db
        var outSec = dbSecondary
        let wrote: Int32 = out.withUnsafeMutableBufferPointer { lane in
            outSec.withUnsafeMutableBufferPointer { sec in
                mix.db.withUnsafeBufferPointer { mixDb in
                    mix.dbSecondary.withUnsafeBufferPointer { mixSec in
                        quantap_spectrum_passband_mix_shared(
                            lane.baseAddress,
                            Int32(lane.count),
                            sec.baseAddress,
                            Int32(sec.count),
                            sampleRate,
                            Int32(fftSize),
                            mixDb.baseAddress,
                            Int32(mixDb.count),
                            mixSec.baseAddress,
                            Int32(mixSec.count),
                            mix.sampleRate,
                            Int32(mix.fftSize)
                        )
                    }
                }
            }
        }
        if wrote == 0 { return self }
        return SpectrumLane(db: out, dbSecondary: outSec, sampleRate: sampleRate, fftSize: fftSize)
    }
}

enum SpectrumDisplayBinning {
    static func mixBinHz(sampleRate: Double, fftSize: Int) -> Double {
        guard fftSize > 0, sampleRate.isFinite, sampleRate > 0 else { return .infinity }
        return sampleRate / Double(fftSize)
    }

    static func hzPerPixel(fMin: Double, fMax: Double, pixels: Int) -> Double {
        let n = max(pixels, 1)
        let lo = fMin.isFinite && fMin > 0 ? fMin : SpectrumMode.minDisplayHz
        let hi = fMax.isFinite && fMax > lo ? fMax : lo * 2
        let dt = 1.0 / Double(n)
        let a = SpectrumAxis.hz(t: max(0, 1.0 - dt), fMin: lo, fMax: hi)
        let b = SpectrumAxis.hz(t: 1.0, fMin: lo, fMax: hi)
        return max(b - a, 0)
    }

    static func shouldCollapseToMix(
        hzPerPixel: Double,
        mixBinHz: Double,
        mixNyquist: Double,
        fMax: Double
    ) -> Bool {
        quantap_spectrum_display_should_collapse_to_mix(hzPerPixel, mixBinHz, mixNyquist, fMax) != 0
    }

    static func shouldShareMixPassband(
        hzPerPixel: Double,
        mixBinHz: Double,
        mixNyquist: Double,
        fMin: Double,
        fMax: Double
    ) -> Bool {
        quantap_spectrum_display_should_share_mix_passband(hzPerPixel, mixBinHz, mixNyquist, fMin, fMax) != 0
    }

    static func displayLane(
        pipe: SpectrumLane,
        mix: SpectrumLane,
        fMin: Double,
        fMax: Double,
        pixels: Int
    ) -> SpectrumLane {
        guard !pipe.db.isEmpty else { return pipe }
        let mixHz = mixBinHz(sampleRate: mix.sampleRate, fftSize: mix.fftSize)
        let hpp = hzPerPixel(fMin: fMin, fMax: fMax, pixels: pixels)
        let mixN = mix.nyquist
        if shouldCollapseToMix(
            hzPerPixel: hpp,
            mixBinHz: mixHz,
            mixNyquist: mixN,
            fMax: fMax
        ) {
            return pipe.hzAligned(onto: mix)
        }
        if shouldShareMixPassband(
            hzPerPixel: hpp,
            mixBinHz: mixHz,
            mixNyquist: mixN,
            fMin: fMin,
            fMax: fMax
        ) {
            return pipe.passbandMixShared(onto: mix)
        }
        return pipe
    }

    static func shapedDisplayLane(
        shaped: SpectrumLane,
        shapedPipe: SpectrumLane,
        mix: SpectrumLane,
        fMin: Double,
        fMax: Double,
        pixels: Int
    ) -> SpectrumLane {
        if !shapedPipe.db.isEmpty {
            let mixRef = shaped.db.isEmpty ? mix : shaped
            return displayLane(pipe: shapedPipe, mix: mixRef, fMin: fMin, fMax: fMax, pixels: pixels)
        }
        return shaped
    }
}
