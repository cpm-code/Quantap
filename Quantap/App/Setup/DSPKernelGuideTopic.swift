import AppKit
import Foundation
import IOKit
import IOKit.hid
import SwiftUI

enum DSPKernelGuideTopic: Hashable, Identifiable {
    case phase(DSPPhase)
    case soloDelta
    case controlQuality
    case controlPassband
    case controlImaging
    case controlMultiplier
    case controlDither
    case controlPrototype
    case controlPhaseMath
    case controlHybridSplit
    case controlConvolve
    case namedConfigs

    var id: String {
        switch self {
        case .phase(let p): p.persistName
        case .soloDelta: "soloDelta"
        case .controlQuality: "controlQuality"
        case .controlPassband: "controlPassband"
        case .controlImaging: "controlImaging"
        case .controlMultiplier: "controlMultiplier"
        case .controlDither: "controlDither"
        case .controlPrototype: "controlPrototype"
        case .controlPhaseMath: "controlPhaseMath"
        case .controlHybridSplit: "controlHybridSplit"
        case .controlConvolve: "controlConvolve"
        case .namedConfigs: "namedConfigs"
        }
    }

    static var all: [DSPKernelGuideTopic] {
        DSPPhase.allCases.map { .phase($0) }
            + [
                .soloDelta,
                .controlQuality,
                .controlPassband,
                .controlImaging,
                .controlMultiplier,
                .controlDither,
                .controlPrototype,
                .controlPhaseMath,
                .controlHybridSplit,
                .controlConvolve,
                .namedConfigs,
            ]
    }

    var title: String {
        switch self {
        case .phase(let p): p.pickerLabel
        case .soloDelta: "Solo delta"
        case .controlQuality: "Taps"
        case .controlPassband: "Passband"
        case .controlImaging: "Allow imaging"
        case .controlMultiplier: "Multiplier (target rate)"
        case .controlDither: "Dither"
        case .controlPrototype: "Prototype"
        case .controlPhaseMath: "Phase math"
        case .controlHybridSplit: "Hybrid split"
        case .controlConvolve: "Structure"
        case .namedConfigs: "Presets"
        }
    }

    var familyLabel: String {
        page.familyLabel
    }

    var isDefault: Bool {
        if case .phase(.minimum) = self { return true }
        return false
    }

    var phase: DSPPhase? {
        if case .phase(let p) = self { return p }
        return nil
    }

    func matchesLive(
        isUpsampling: Bool,
        phase: DSPPhase,
        soloDelta: Bool,
        passband: DSPPassband,
        allowImaging: Bool,
        prototype: DSPPrototype = .hann,
        phaseMath: DSPPhaseMath = .soxLerp,
        hybridSplit: DSPHybridSplit = .complementary,
        convolve: DSPConvolve = .polyphase,
        multiplier: Int = 4
    ) -> Bool {
        let L = max(multiplier, 1)
        let bandwidth = convolve.appliesBandwidthMix(phase: phase, multiplier: L)
        let sincLive = phase.usesPassband || bandwidth
        switch self {
        case .phase(let p):
            return phase == p && !soloDelta && !bandwidth
        case .soloDelta:
            return soloDelta && convolve.showsSoloDelta(phase: phase, multiplier: L)
        case .controlPassband:
            return isUpsampling && sincLive && passband != .brickWall
        case .controlImaging:
            return isUpsampling && sincLive && allowImaging
        case .controlPrototype:
            return isUpsampling && sincLive && prototype != .hann
        case .controlPhaseMath:
            return isUpsampling && phase == .intermediate && phaseMath != .soxLerp && !bandwidth
        case .controlHybridSplit:
            return isUpsampling && convolve.showsSoloDelta(phase: phase, multiplier: L)
                && hybridSplit != .complementary
        case .controlConvolve:
            if convolve.appliesSpectralMix(phase: phase) { return isUpsampling }
            if convolve.appliesHalfband(phase: phase, multiplier: L) { return isUpsampling }
            if bandwidth { return isUpsampling }
            return false
        default:
            return false
        }
    }

    var traces: [DSPKernelGuideTrace] {
        let n = 129
        let m = 4
        let lin = DSPSincKernel.make(length: n, multiplier: m)
        switch self {
        case .phase(.linear):
            return [Self.trace(lin, .blue, "Linear-phase")]
        case .phase(.passbandLinear):
            return [Self.trace(DSPSincKernel.makePassbandLinear(length: n, multiplier: m), .blue, "Passband-linear")]
        case .phase(.intermediate):
            return [Self.trace(DSPSincKernel.makeIntermediate(length: n, multiplier: m), .blue, "Intermediate-phase")]
        case .phase(.minimum):
            return [Self.trace(DSPSincKernel.makeLive(length: n, multiplier: m), .purple, "Min-phase")]
        case .phase(.maximum):
            return [Self.trace(DSPSincKernel.makeMaximum(length: n, multiplier: m), .blue, "Max-phase")]
        case .phase(.apodizing):
            return [Self.trace(DSPSincKernel.makeApodizing(length: n, multiplier: m), .blue, "Apodizing")]
        case .phase(.mainLobe):
            return [Self.trace(DSPSincKernel.makeMainLobe(length: n, multiplier: m), .blue, "Main lobe")]
        case .phase(.gaussian):
            return [Self.trace(DSPSincKernel.makeGaussian(length: n, multiplier: m), .blue, "Gaussian")]
        case .phase(.hybridBands), .phase(.hybridTransient):
            let minp = DSPSincKernel.makeLive(length: n, multiplier: m)
            let aligned = Self.align(minp, to: lin)
            let combined = DSPSincKernel.clickCombined(linear: lin, alignedMin: aligned)
            return [
                Self.trace(lin, .blue, "Linear-phase", 1.3),
                Self.trace(aligned, .purple, "Min-phase", 1.3),
                Self.trace(combined, .primary, "Combined (this click)", 2.3),
            ]
        case .soloDelta:
            let minp = DSPSincKernel.makeLive(length: n, multiplier: m)
            let aligned = Self.align(minp, to: lin)
            let delta = zip(lin, aligned).map { $0 - $1 }
            return [Self.trace(delta, .pink, "Linear minus min-phase")]
        case .controlPassband:
            let sox = DSPSincKernel.make(length: n, multiplier: m, passband: .sox)
            return [
                Self.trace(lin, .blue, "Brick-wall"),
                Self.trace(sox, .orange, "95% cutoff"),
            ]
        case .controlImaging:
            let sox = DSPSincKernel.make(length: n, multiplier: m, passband: .sox)
            let img = DSPSincKernel.make(length: n, multiplier: m, passband: .sox, allowImaging: true)
            return [
                Self.trace(sox, .blue, "95% no imaging"),
                Self.trace(img, .orange, "95% + imaging"),
            ]
        case .controlPrototype:
            let kaiser = DSPSincKernel.make(length: n, multiplier: m, phase: .linear, prototype: .kaiser)
            return [
                Self.trace(lin, .blue, "Hann"),
                Self.trace(kaiser, .orange, "Kaiser"),
            ]
        case .controlPhaseMath:
            let sox = DSPSincKernel.makeIntermediate(length: n, multiplier: m, phaseMath: .soxLerp)
            let cep = DSPSincKernel.makeIntermediate(length: n, multiplier: m, phaseMath: .cepstral)
            return [
                Self.trace(sox, .blue, "SoX lerp"),
                Self.trace(cep, .orange, "Cepstral α=0.5"),
            ]
        case .controlConvolve:
            let pair = DSPSincKernel.makeBandwidthMixPair(length: n, multiplier: m)
            return [
                Self.trace(guideHalfband(length: n, prototype: .hann), .blue, "Halfband 2×"),
                Self.trace(pair.brick, .orange, "Min-phase brick"),
                Self.trace(pair.wide, .pink, "Min-phase 90%"),
            ]
        case .controlQuality, .controlMultiplier, .controlDither, .controlHybridSplit, .namedConfigs:
            return []
        @unknown default:
            return []
        }
    }
}

extension DSPKernelGuideTopic {
    var page: DSPKernelGuidePage {
        switch self {
        case .phase(let phase):
            DSPKernelGuidePages.phase[phase] ?? DSPKernelGuidePages.fallback
        case .namedConfigs:
            DSPKernelGuidePages.namedConfigsPage()
        default:
            DSPKernelGuidePages.control[self] ?? DSPKernelGuidePages.fallback
        }
    }

    static func trace(
        _ samples: [Double],
        _ color: Color,
        _ label: String,
        _ lineWidth: CGFloat = 1.6
    ) -> DSPKernelGuideTrace {
        let peak = DSPSincKernel.peakIndex(samples)
        let frac = samples.isEmpty ? 0 : CGFloat(peak) / CGFloat(max(samples.count - 1, 1))
        return DSPKernelGuideTrace(samples: samples, color: color, peakFraction: frac, label: label, lineWidth: lineWidth)
    }

    static func align(_ minPhase: [Double], to linear: [Double]) -> [Double] {
        let d = max(0, DSPSincKernel.peakIndex(linear) - DSPSincKernel.peakIndex(minPhase))
        var out = [Double](repeating: 0, count: linear.count)
        for i in 0..<minPhase.count {
            let dest = i + d
            if dest < out.count {
                out[dest] = minPhase[i]
            }
        }
        return out
    }
}

private func guideHalfband(length: Int, prototype: DSPPrototype) -> [Double] {
    let odd = max(length, 3) | 1
    var h = [Double](repeating: 0, count: odd)
    h.withUnsafeMutableBufferPointer { buf in
        guard let base = buf.baseAddress else { return }
        quantap_halfband_design(base, Int32(length), prototype.designCode)
    }
    return h
}

struct AudioCaptureSource: Identifiable, Hashable, Sendable {
    enum Kind: Hashable, Sendable {
        case application(bundleID: String, pid: pid_t)
    }

    var kind: Kind
    // periphery:ignore - part of Hashable AudioCaptureSource
    var name: String

    var id: String {
        switch kind {
        case .application(let bundleID, _): "app:\(bundleID)"
        }
    }

    var isMusic: Bool {
        guard case .application(let bundleID, _) = kind else { return false }
        return AppleMusicBundle.matches(bundleID)
    }

    func resolvedPID() -> pid_t? {
        guard case .application(let bundleID, let pid) = kind else { return nil }
        if let live = NSRunningApplication.runningApplications(withBundleIdentifier: bundleID).first?.processIdentifier {
            return live
        }
        return pid > 0 ? pid : nil
    }

    static let music = AudioCaptureSource(kind: .application(bundleID: AppleMusicBundle.music.rawValue, pid: 0), name: "Music")

    static func available() -> [AudioCaptureSource] {
        for app in NSWorkspace.shared.runningApplications {
            guard let bundleID = app.bundleIdentifier,
                  AppleMusicBundle.matches(bundleID: bundleID, localizedName: app.localizedName)
            else { continue }
            return [
                AudioCaptureSource(kind: .application(bundleID: bundleID, pid: app.processIdentifier), name: app.localizedName ?? "Music"),
            ]
        }
        return [.music]
    }
}
