import AppKit
import AudioToolbox
import CoreAudio
import Foundation

enum QuantapMaturity: String, CaseIterable, Sendable {
    case alpha
    case beta
    case gold

    var mark: String {
        switch self {
        case .alpha: "α"
        case .beta: "β"
        case .gold: "gold"
        }
    }

    /// Plain sentence for About and the release notes, so the mark is not the only clue.
    var expectation: String {
        switch self {
        case .alpha: "α Alpha. Early. Expect breakage and change."
        case .beta: "β Beta. Usable. Fixes still land on this release."
        case .gold: "Gold. This is the release to keep."
        }
    }

    var policyCode: Int32 {
        switch self {
        case .alpha: 0
        case .beta: 1
        case .gold: 2
        }
    }

    init?(policyCode: Int32) {
        switch policyCode {
        case 0: self = .alpha
        case 1: self = .beta
        case 2: self = .gold
        default: return nil
        }
    }
}

enum QuantapVersionLog {
    static let amount = QuantapLogAmount.quiet

    static func line(_ version: QuantapVersion?) -> String {
        QuantapCString.fill(160) { buf, n in
            quantap_version_log_line(version != nil ? 1 : 0, version ?? QuantapVersion(), buf, n)
        }
    }
}

extension QuantapVersion {
    static let componentMax = 999_999_999
    static let unstampedToken = "unstamped"
    static let unknownCommitToken = "unknown"

    init(major: Int, minor: Int, revision: Int, built: String? = nil, gitCommit: String? = nil, maturity: QuantapMaturity = .alpha) {
        var version = QuantapVersion()
        quantap_version_make(Int32(major), Int32(minor), Int32(revision), built, gitCommit, maturity.policyCode, &version)
        self = version
    }

    private func fillString(_ cap: Int, _ body: (UnsafeMutablePointer<CChar>, Int32) -> Void) -> String {
        QuantapCString.fill(cap, body)
    }

    private func fillOptionalString(_ cap: Int, _ body: (UnsafeMutablePointer<CChar>, Int32) -> Void) -> String? {
        let text = fillString(cap, body)
        return text.isEmpty ? nil : text
    }

    var built: String? {
        fillOptionalString(40) { quantap_version_built(self, $0, $1) }
    }

    var gitCommit: String? {
        fillOptionalString(48) { quantap_version_git_commit(self, $0, $1) }
    }

    var maturity: QuantapMaturity {
        QuantapMaturity(policyCode: maturityCode) ?? .alpha
    }

    var shortVersion: String {
        fillString(48) { quantap_version_short(self, $0, $1) }
    }

    var buildNumber: String {
        fillString(24) { quantap_version_build_number(self, $0, $1) }
    }

    var markedVersion: String {
        fillString(80) { quantap_version_marked(self, $0, $1) }
    }

    var display: String {
        fillString(128) { quantap_version_display(self, $0, $1) }
    }

    var gitTag: String {
        fillString(56) { quantap_version_git_tag(self, $0, $1) }
    }

    var semver: String {
        fillString(80) { quantap_version_semver(self, $0, $1) }
    }

    var aboutBuildLine: String {
        Self.aboutCommitLine(gitCommit)
    }

    static func aboutCommitLine(_ raw: String?) -> String {
        QuantapCString.fill(48) { quantap_version_about_commit_line(raw, $0, $1) }
    }

    static func current(bundle: Bundle = .main) -> QuantapVersion? {
        decode(bundle.infoDictionary)
    }

    static func decode(_ info: [String: Any]?) -> QuantapVersion? {
        guard let info, let short = info["CFBundleShortVersionString"] as? String,
              let build = info["CFBundleVersion"] as? String,
              let rawMaturity = info["QuantapMaturity"] as? String else { return nil }
        let rawBuilt: String?
        if info.keys.contains("QuantapBuildDate") {
            guard let stamp = info["QuantapBuildDate"] as? String else { return nil }
            rawBuilt = stamp
        } else {
            rawBuilt = nil
        }
        let rawCommit: String?
        if info.keys.contains("QuantapGitCommit") {
            guard let commit = info["QuantapGitCommit"] as? String else { return nil }
            rawCommit = commit
        } else {
            rawCommit = nil
        }
        return parse(short: short, build: build, built: rawBuilt, maturity: rawMaturity, gitCommit: rawCommit)
    }

    static func parse(
        short: String,
        build: String,
        built rawBuilt: String?,
        maturity rawMaturity: String,
        gitCommit: String? = nil
    ) -> QuantapVersion? {
        var version = QuantapVersion()
        let ok = short.withCString { shortC in
            build.withCString { buildC in
                rawMaturity.withCString { matC in
                    rawBuilt.withOptionalCString { builtC in
                        gitCommit.withOptionalCString { commitC in
                            quantap_version_parse(shortC, buildC, builtC, matC, commitC, &version)
                        }
                    }
                }
            }
        }
        return ok != 0 ? version : nil
    }

    func bumped(_ kind: QuantapVersionBump) -> QuantapVersion? {
        var next = QuantapVersion()
        return quantap_version_bumped(self, Int32(kind.rawValue), &next) != 0 ? next : nil
    }

    static func component(_ raw: String) -> Int? {
        let value = raw.withCString { quantap_version_component($0) }
        return value >= 0 ? Int(value) : nil
    }

    static func parseBuilt(_ raw: String) -> String? {
        QuantapCString.fillIf(40) { buf, n in
            raw.withCString { quantap_version_parse_built($0, buf, n) != 0 }
        }
    }

    static func semverMetadata(from built: String) -> String? {
        QuantapCString.fillIf(40) { buf, n in
            built.withCString { quantap_version_semver_metadata($0, buf, n) != 0 }
        }
    }
}

extension RendererCapabilities {
    static func usbGrid(maxRate: Double, maxDepth: Int) -> RendererCapabilities {
        var rates = [Double](repeating: 0, count: 16)
        var depths = [Int32](repeating: 0, count: 8)
        var modes = [QuantapStreamMode](repeating: QuantapStreamMode(), count: 128)
        var rateCount: Int32 = 0
        var depthCount: Int32 = 0
        var modeCount: Int32 = 0
        _ = rates.withUnsafeMutableBufferPointer { rateBuf in
            depths.withUnsafeMutableBufferPointer { depthBuf in
                modes.withUnsafeMutableBufferPointer { modeBuf in
                    quantap_renderer_usb_grid(maxRate, pipeInt(maxDepth), rateBuf.baseAddress, Int32(rateBuf.count), &rateCount, depthBuf.baseAddress, Int32(depthBuf.count), &depthCount, modeBuf.baseAddress, Int32(modeBuf.count), &modeCount)
                }
            }
        }
        return RendererCapabilities(rates: (0..<Int(rateCount)).map { rates[$0] }, bitDepths: (0..<Int(depthCount)).map { Int(depths[$0]) }, channels: 2, modes: (0..<Int(modeCount)).map { StreamFormat.live(sampleRate: modes[$0].sampleRate, bitDepth: Int(modes[$0].bitDepth), channels: Int(modes[$0].channels)) }, userCeiling: true)
    }

    static func endpoint(remote: RendererCapabilities, dac: RendererCapabilities, remoteArmed: Bool) -> RendererCapabilities {
        remoteArmed ? remote : dac
    }

    func maxBitDepth(at rate: Double) -> Int? {
        formatArrays { _, _, modeRates, modeDepths, modeCount, depths, depthCount in
            let bits = quantap_renderer_max_bit_depth(rate, modeRates, modeDepths, modeCount, depths, depthCount)
            return bits < 0 ? nil : Int(bits)
        }
    }

    func cap(_ source: StreamFormat) -> StreamFormat {
        var outRate: Double = source.sampleRate
        var outDepth: Int32 = 0
        var outChannels: Int32 = 0
        formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            quantap_renderer_cap(source.sampleRate, pipeInt(source.bitDepth), pipeInt(source.channels), pcmRateOpen ? 1 : 0, pipeInt(channels), ratesPtr, rateCount, depths, depthCount, modeRates, modeDepths, modeCount, &outRate, &outDepth, &outChannels)
        }
        return StreamFormat.live(sampleRate: outRate, bitDepth: Int(outDepth), channels: Int(outChannels))
    }

    func containsRate(_ rate: Double) -> Bool {
        formatArrays { ratesPtr, rateCount, modeRates, _, modeCount, _, depthCount in
            quantap_format_contains_rate(rate, isUnknown ? 1 : 0, pcmRateOpen ? 1 : 0, noSharedModes ? 1 : 0, ratesPtr, rateCount, modeRates, modeCount, depthCount) != 0
        }
    }

    func accepts(_ format: StreamFormat) -> Bool {
        formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            quantap_renderer_accepts(format.sampleRate, pipeInt(format.bitDepth), pipeInt(format.channels), format.isFloat ? 1 : 0, isUnknown ? 1 : 0, pcmRateOpen ? 1 : 0, noSharedModes ? 1 : 0, ratesPtr, rateCount, depths, depthCount, modeRates, modeDepths, modeCount) != 0
        }
    }

    func accepts24(at rate: Double) -> Bool {
        formatArrays { ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount in
            quantap_format_accepts24(rate, isUnknown ? 1 : 0, pcmRateOpen ? 1 : 0, noSharedModes ? 1 : 0, ratesPtr, rateCount, modeRates, modeDepths, modeCount, depths, depthCount) != 0
        }
    }
}

extension UnitVolumeDACBump {
    static func scalar(slider: Double, bumpDb: Double, range: ClosedRange<Float>, ceilingDb: Float) -> Double {
        quantap_unit_volume_bump_scalar(slider, bumpDb, range.lowerBound, range.upperBound, ceilingDb)
    }

    static func capPinsDecibels(slider: Double, lowersDb: Double, range: ClosedRange<Float>, ceilingDb: Float) -> Bool {
        quantap_volume_peq_cap_pins_db(slider, lowersDb, range.lowerBound, range.upperBound, ceilingDb) != 0
    }

    static func capMarkPercent(lowersDb: Double, range: ClosedRange<Float>, ceilingDb: Float, safetyPercent: Int) -> Int? {
        let percent = quantap_volume_peq_cap_mark_percent(
            lowersDb, range.lowerBound, range.upperBound, ceilingDb, Int32(safetyPercent)
        )
        return percent < 0 ? nil : Int(percent)
    }
}
