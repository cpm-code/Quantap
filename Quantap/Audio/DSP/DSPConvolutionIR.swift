import AudioToolbox
import AVFoundation
import CoreAudio
import Darwin
import Foundation
import os
import QuantapCore

struct DSPToneConvolution: Equatable, Codable, Hashable, Sendable {
    var id: UUID
    var name: String
    var fileName: String
    var fileSampleRate: Double
    var channelCount: Int
    // periphery:ignore - part of Codable/Equatable/Hashable IR metadata
    var tapCountAtFileRate: Int

    var channelLabel: String {
        channelCount >= 2 ? "Stereo" : "Mono"
    }

    var chipCaption: String {
        "Convolution · \(rateLabel) · \(channelLabel)"
    }

    private var rateLabel: String {
        StreamFormat.rateLabel(for: fileSampleRate)
    }

    func chipSubtitle(sourceRate: Double) -> String {
        if LocalDACClock.rateMatches(sourceRate, fileSampleRate) {
            return name
        }
        return "\(name) · resampled from \(rateLabel)"
    }
}

enum DSPConvolutionStore {
    static let folderName = "convolution-ir"
    static let maxTaps = 65_536

    private struct RawEntry: Sendable {
        var stamp: FileStatStamp
        var sampleRate: Double
        var left: [Double]
        var right: [Double]?
    }

    private static let rawCache = LockedBoundedCache<UUID, RawEntry>(capacity: 8)

    fileprivate static func diskStamp(for path: String) -> FileStatStamp? {
        FileStatStamp.read(path: path)
    }

    static func directory() -> URL {
        QuantapPaths.applicationSupportDirectory()
            .appendingPathComponent(folderName, isDirectory: true)
    }

    static func url(for id: UUID) -> URL {
        directory().appendingPathComponent("\(id.uuidString).qir", isDirectory: false)
    }

    static func save(id: UUID, sampleRate: Double, left: [Double], right: [Double]?) throws {
        let taps = left.count
        guard taps > 0, taps <= maxTaps else {
            throw DSPConvolutionImport.Failure.tooLong
        }
        let channels = right == nil ? 1 : 2
        if let right, right.count != taps {
            throw DSPConvolutionImport.Failure.channelMismatch
        }
        var data = Data()
        data.append(contentsOf: [UInt8]("QIR1".utf8))
        var version: Int32 = 1
        var ch = Int32(channels)
        var tapCount = Int32(taps)
        var sr = sampleRate
        withUnsafeBytes(of: &version) { data.append(contentsOf: $0) }
        withUnsafeBytes(of: &ch) { data.append(contentsOf: $0) }
        withUnsafeBytes(of: &tapCount) { data.append(contentsOf: $0) }
        withUnsafeBytes(of: &sr) { data.append(contentsOf: $0) }
        left.withUnsafeBytes { data.append(contentsOf: $0) }
        if let right {
            right.withUnsafeBytes { data.append(contentsOf: $0) }
        }
        let dest = url(for: id)
        try QuantapPaths.writeAtomically(data, to: dest)
        DSPConvolutionImport.invalidateCache(id: id)
        DSPParametricEQ.clearTraceCache()
        if let stamp = diskStamp(for: dest.path) {
            rawCache.store(RawEntry(stamp: stamp, sampleRate: sampleRate, left: left, right: right), for: id)
        }
    }

    static func load(id: UUID) -> (sampleRate: Double, left: [Double], right: [Double]?)? {
        let path = url(for: id)
        guard let stamp = diskStamp(for: path.path) else {
            rawCache.remove(id)
            DSPConvolutionImport.invalidateCache(id: id)
            return nil
        }
        if let hit = rawCache.value(for: id), hit.stamp == stamp {
            return (hit.sampleRate, hit.left, hit.right)
        }
        let maxBytes = 24 + maxTaps * 8 * 2
        guard let attrs = try? FileManager.default.attributesOfItem(atPath: path.path),
              let fileSize = attrs[.size] as? Int,
              fileSize > 24, fileSize <= maxBytes,
              let data = try? Data(contentsOf: path), data.count > 24 else { return nil }
        let magic = String(bytes: data.prefix(4), encoding: .utf8) ?? ""
        guard magic == "QIR1" else { return nil }
        // Copy bytes into locals because Data.load(as:) can trap on unaligned storage.
        guard let version = readInt32(data, at: 4), version == 1, let channels = readInt32(data, at: 8), let taps = readInt32(data, at: 12), let sr = readDouble(data, at: 16), taps > 0, taps <= maxTaps, channels == 1 || channels == 2 else { return nil }
        let tapN = Int(taps)
        let bodyStart = 24
        let need = tapN * 8 * Int(channels)
        guard data.count >= bodyStart + need else { return nil }
        func doubles(atOffset offset: Int) -> [Double]? {
            readDoubles(data, at: bodyStart + offset, count: tapN)
        }
        guard let left = doubles(atOffset: 0), left.allSatisfy(\.isFinite) else { return nil }
        let right: [Double]?
        if channels == 2 {
            guard let r = doubles(atOffset: tapN * 8), r.allSatisfy(\.isFinite) else { return nil }
            right = r
        } else {
            right = nil
        }
        rawCache.store(RawEntry(stamp: stamp, sampleRate: sr, left: left, right: right), for: id)
        return (sr, left, right)
    }

    static func remove(id: UUID) {
        try? FileManager.default.removeItem(at: url(for: id))
        rawCache.remove(id)
        DSPConvolutionImport.invalidateCache(id: id)
        DSPParametricEQ.clearTraceCache()
    }

    static func referencedIDs(live: DSPToneCurve, presets: [DSPToneUserConfig]) -> Set<UUID> {
        var ids = Set<UUID>()
        if let id = live.convolution?.id {
            ids.insert(id)
        }
        for preset in presets {
            if let id = preset.curve.convolution?.id {
                ids.insert(id)
            }
        }
        return ids
    }

    static func removeUnlessReferenced(id: UUID, by referenced: Set<UUID>) {
        if referenced.contains(id) { return }
        remove(id: id)
    }

    private static func readInt32(_ data: Data, at offset: Int) -> Int32? {
        guard data.count >= offset + MemoryLayout<Int32>.size else { return nil }
        var value: Int32 = 0
        let wrote = withUnsafeMutableBytes(of: &value) { dest in
            data.copyBytes(to: dest, from: offset..<(offset + MemoryLayout<Int32>.size))
        }
        guard wrote == MemoryLayout<Int32>.size else { return nil }
        return value
    }

    private static func readDouble(_ data: Data, at offset: Int) -> Double? {
        guard data.count >= offset + MemoryLayout<Double>.size else { return nil }
        var value: Double = 0
        let wrote = withUnsafeMutableBytes(of: &value) { dest in
            data.copyBytes(to: dest, from: offset..<(offset + MemoryLayout<Double>.size))
        }
        guard wrote == MemoryLayout<Double>.size else { return nil }
        return value
    }

    private static func readDoubles(_ data: Data, at offset: Int, count: Int) -> [Double]? {
        guard count >= 0 else { return nil }
        let bytes = count * MemoryLayout<Double>.size
        guard data.count >= offset + bytes else { return nil }
        if count == 0 { return [] }
        var out = [Double](repeating: 0, count: count)
        let wrote = out.withUnsafeMutableBytes { dest in
            data.copyBytes(to: dest, from: offset..<(offset + bytes))
        }
        guard wrote == bytes else { return nil }
        return out
    }
}

enum DSPConvolutionImport {
    enum Failure: Error, Equatable {
        case unreadable
        case empty
        case tooLong
        case channelMismatch
        case unsupportedRate
    }

    struct Result: Equatable, Sendable {
        var meta: DSPToneConvolution
        var caption: String
        var truncated: Bool
        var autoTrimDb: Double = 0
    }

    static func channelPeakDb(_ ir: [Double], sampleRate: Double) -> Double {
        guard !ir.isEmpty, sampleRate.isFinite, sampleRate > DSPToneBand.minHz * 2 else { return 0 }
        let placeholder = DSPToneConvolution(
            id: UUID(),
            name: "",
            fileName: "",
            fileSampleRate: sampleRate,
            channelCount: 1,
            tapCountAtFileRate: ir.count
        )
        let design = DSPToneDesign(
            curve: DSPToneCurve(on: true, trimDb: 0, bands: [], graphicNodes: [], convolution: placeholder),
            sampleRate: sampleRate,
            sections: [],
            sosCoeffs: [],
            graphicIR: ir,
            graphicIRR: [],
            trimGain: 1.0,
            bypass: false,
            kindLabel: "convolution"
        )
        let db = design.peakMagnitude(
            minHz: DSPToneBand.minHz,
            maxHz: max(DSPToneBand.minHz + 1, sampleRate * 0.5),
            count: 512
        ).db
        return db.isFinite ? db : 0
    }

    static func recommendedAutoTrimDb(left: [Double], right: [Double]?, sampleRate: Double) -> Double {
        var peakDb = channelPeakDb(left, sampleRate: sampleRate)
        if let right {
            peakDb = max(peakDb, channelPeakDb(right, sampleRate: sampleRate))
        }
        guard peakDb.isFinite, peakDb >= 0.05 else { return 0 }
        let rounded = -ceil(peakDb * 10.0) / 10.0
        return DSPToneCurve.clampTrimDb(rounded)
    }

    static func importFile(at url: URL) -> Swift.Result<Result, Failure> {
        let scoped = url.startAccessingSecurityScopedResource()
        defer {
            if scoped { url.stopAccessingSecurityScopedResource() }
        }
        do {
            let file = try AVAudioFile(forReading: url)
            let format = file.processingFormat
            let sr = format.sampleRate
            guard sr >= StreamFormat.minRate, sr <= StreamFormat.dvdTimes8 else { return .failure(.unsupportedRate) }
            let frames = Int(file.length)
            guard frames > 0 else { return .failure(.empty) }
            let truncated = frames > DSPConvolutionStore.maxTaps
            let take = min(frames, DSPConvolutionStore.maxTaps)
            guard let buffer = AVAudioPCMBuffer(
                pcmFormat: format,
                frameCapacity: AVAudioFrameCount(take)
            ) else { return .failure(.unreadable) }
            file.framePosition = 0
            try file.read(into: buffer, frameCount: AVAudioFrameCount(take))
            let n = Int(buffer.frameLength)
            guard n > 0, let chans = buffer.floatChannelData else {
                return .failure(.empty)
            }
            let channelCount = Int(format.channelCount)
            guard channelCount >= 1 else { return .failure(.unreadable) }
            var left = [Double](repeating: 0, count: n)
            left.withUnsafeMutableBufferPointer { dst in
                quantap_ir_copy_float(chans[0], dst.baseAddress, Int32(n))
            }
            var right: [Double]? = nil
            if channelCount >= 2 {
                var copied = [Double](repeating: 0, count: n)
                copied.withUnsafeMutableBufferPointer { dst in
                    quantap_ir_copy_float(chans[1], dst.baseAddress, Int32(n))
                }
                right = copied
            }
            let id = UUID()
            try DSPConvolutionStore.save(id: id, sampleRate: sr, left: left, right: right)
            let name = url.deletingPathExtension().lastPathComponent
            let meta = DSPToneConvolution(
                id: id,
                name: name,
                fileName: url.lastPathComponent,
                fileSampleRate: sr,
                channelCount: right == nil ? 1 : 2,
                tapCountAtFileRate: n
            )
            let autoTrimDb = recommendedAutoTrimDb(left: left, right: right, sampleRate: sr)
            var caption = "Imported IR · \(name) · \(meta.channelLabel) · \(n) taps"
            if autoTrimDb < 0 {
                caption += String(format: " · auto trim %.1f dB", autoTrimDb)
            }
            if truncated {
                caption += " (trimmed to \(DSPConvolutionStore.maxTaps))"
            }
            return .success(Result(meta: meta, caption: caption, truncated: truncated, autoTrimDb: autoTrimDb))
        } catch let e as Failure {
            return .failure(e)
        } catch {
            return .failure(.unreadable)
        }
    }

    static func resample(_ ir: [Double], from fromRate: Double, to toRate: Double) -> [Double] {
        guard !ir.isEmpty else { return ir }
        guard fromRate.isFinite, toRate.isFinite, fromRate > 0, toRate > 0 else { return [] }
        if abs(fromRate - toRate) < 0.5 { return ir }
        let ratio = toRate / fromRate
        let outCount = min(max(1, Int((Double(ir.count) * ratio).rounded())), DSPConvolutionStore.maxTaps)
        var out = [Double](repeating: 0, count: outCount)
        let written = ir.withUnsafeBufferPointer { src in
            out.withUnsafeMutableBufferPointer { dst in
                quantap_ir_resample(src.baseAddress, Int32(src.count), fromRate, toRate, dst.baseAddress, Int32(outCount))
            }
        }
        return written == Int32(outCount) ? out : []
    }

    private struct ResampledKey: Equatable, Hashable, Sendable {
        var id: UUID
        // periphery:ignore - cache key field read by synthesized Equatable/Hashable
        var stamp: FileStatStamp
        // periphery:ignore - cache key field read by synthesized Equatable/Hashable
        var rateBits: UInt64
    }

    private struct ResampledPair: Sendable {
        var left: [Double]
        var right: [Double]?
    }

    private static let resampledCache = LockedBoundedCache<ResampledKey, ResampledPair>(capacity: 12)

    static func invalidateCache(id: UUID) {
        resampledCache.remove { $0.id == id }
    }

    static func sourceRateIR(
        _ meta: DSPToneConvolution,
        sourceRate: Double
    ) -> (left: [Double], right: [Double]?)? {
        let path = DSPConvolutionStore.url(for: meta.id).path
        let stamp = DSPConvolutionStore.diskStamp(for: path)
        if let stamp {
            let key = ResampledKey(id: meta.id, stamp: stamp, rateBits: sourceRate.bitPattern)
            if let hit = resampledCache.value(for: key) {
                return (hit.left, hit.right)
            }
        }
        guard let loaded = DSPConvolutionStore.load(id: meta.id) else { return nil }
        let left = resample(loaded.left, from: loaded.sampleRate, to: sourceRate)
        if left.isEmpty { return nil }
        let right = loaded.right.map { resample($0, from: loaded.sampleRate, to: sourceRate) }
        if let right, right.isEmpty { return nil }
        if let stamp {
            let key = ResampledKey(id: meta.id, stamp: stamp, rateBits: sourceRate.bitPattern)
            resampledCache.store(ResampledPair(left: left, right: right), for: key)
        }
        return (left, right)
    }
}
