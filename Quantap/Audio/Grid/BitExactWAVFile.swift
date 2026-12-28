import Foundation

struct BitExactWAVFile: Equatable, Sendable {
    let format: StreamFormat
    let pcm: Data

    var durationSeconds: TimeInterval {
        let bpf = max(format.bytesPerFrame, 1)
        let frames = pcm.count / bpf
        return Double(frames) / max(format.sampleRate, 1)
    }

    enum LoadError: LocalizedError {
        case unreadable
        case notWAV
        case notIntegerPCM
        case notStereo(Int)
        case unsupportedDepth(Int)
        case empty

        var errorDescription: String? {
            switch self {
            case .unreadable: "Could not read the WAV file."
            case .notWAV: "Not a RIFF/WAVE file."
            case .notIntegerPCM: "WAV must be integer PCM (not float)."
            case .notStereo(let c): "WAV must be stereo (got \(c) channel(s))."
            case .unsupportedDepth(let d):
                "\(d)-bit WAV: Quantap’s float Source path is bit-perfect for 16 and 24 only. Use RME’s 16- or 24-bit Bit Test file."
            case .empty: "WAV has no PCM samples."
            }
        }

        static func fromBridge(_ code: Int32, detail: Int32) -> LoadError {
            switch Int(code) {
            case Int(quantapBitExactWAVNotIntegerPCM): .notIntegerPCM
            case Int(quantapBitExactWAVNotStereo): .notStereo(Int(detail))
            case Int(quantapBitExactWAVUnsupportedDepth): .unsupportedDepth(Int(detail))
            case Int(quantapBitExactWAVEmpty): .empty
            default: .notWAV
            }
        }
    }

    static func load(url: URL) throws -> BitExactWAVFile {
        let data: Data = try url.withUnsafeFileSystemRepresentation { path in
            guard let path else { throw LoadError.unreadable }
            var n: Int64 = 0
            guard quantap_bitexact_file_load(path, nil, 0, &n) == 0,
                  n > 0,
                  n <= Int64(Int.max) else {
                throw LoadError.unreadable
            }
            var buf = Data(count: Int(n))
            let rc = buf.withUnsafeMutableBytes { raw -> Int32 in
                guard let base = raw.bindMemory(to: UInt8.self).baseAddress else {
                    return -1
                }
                var got: Int64 = 0
                return quantap_bitexact_file_load(path, base, n, &got)
            }
            guard rc == 0 else { throw LoadError.unreadable }
            return buf
        }
        return try load(data: data)
    }

    static func load(data: Data) throws -> BitExactWAVFile {
        var fmt = QuantapBitExactWAVFmt()
        let code = data.withUnsafeBytes { raw -> Int32 in
            guard let base = raw.bindMemory(to: UInt8.self).baseAddress else {
                return Int32(quantapBitExactWAVNotWAV)
            }
            return quantap_bitexact_wav_parse(base, Int32(raw.count), &fmt)
        }
        guard code == quantapBitExactWAVOk else {
            throw LoadError.fromBridge(code, detail: fmt.detail)
        }
        let offset = Int(fmt.dataOffset)
        let byteCount = Int(fmt.dataByteCount)
        guard offset >= 0, byteCount > 0, offset + byteCount <= data.count else {
            throw LoadError.notWAV
        }
        var pcm = Data(data.dropFirst(offset).prefix(byteCount))
        pcm = try packedIntegerPCM(
            pcm,
            channels: Int(fmt.channels),
            containerBytes: max(Int(fmt.containerBytes), (Int(fmt.validBits) + 7) / 8),
            validBits: Int(fmt.validBits)
        )
        let format = StreamFormat.live(sampleRate: fmt.sampleRate, bitDepth: Int(fmt.validBits), channels: Int(fmt.channels))
        let bpf = format.bytesPerFrame
        let aligned = (pcm.count / bpf) * bpf
        guard aligned > 0 else { throw LoadError.empty }
        if aligned < pcm.count {
            pcm = Data(pcm.prefix(aligned))
        }
        return BitExactWAVFile(format: format, pcm: pcm)
    }

    func encoded() -> Data {
        Self.encode(format: format, pcm: pcm)
    }

    static func encode(format: StreamFormat, pcm: Data) -> Data {
        let dataSize = UInt32(truncatingIfNeeded: pcm.count)
        var header = [UInt8](repeating: 0, count: 44)
        let written = header.withUnsafeMutableBufferPointer { buf -> Int32 in
            guard let base = buf.baseAddress else { return 0 }
            return quantap_bitexact_wav_encode_header(
                base,
                Int32(buf.count),
                Int32(format.channels),
                Int32(format.framesPerSecond),
                Int32(format.bytesPerFrame),
                Int32(format.bitDepth),
                dataSize
            )
        }
        var d = Data(header.prefix(Int(written)))
        d.append(pcm)
        return d
    }

    static func quantapPattern(
        depth: SyntheticBitDepth,
        sampleRate: Double,
        stereo: SyntheticStereoMode,
        seconds: TimeInterval
    ) -> BitExactWAVFile {
        var decide = QuantapBitExactPatternDecide()
        quantap_bitexact_pattern_decide(
            Int32(depth.rawValue),
            sampleRate,
            seconds,
            EngineDiagnosticModeController.quantapWAVExportSeconds,
            &decide
        )
        let bits = SyntheticBitDepth(rawValue: SyntheticBitDepth.RawValue(decide.depthBits)) ?? .int24
        let hz = decide.sampleRate
        var generator = SyntheticTestPatternGenerator(depth: bits, sampleRate: hz, stereo: stereo)
        return BitExactWAVFile(
            format: StreamFormat.live(sampleRate: hz, bitDepth: Int(bits.rawValue), channels: 2),
            pcm: generator.nextPackedFrames(Int(decide.frames))
        )
    }

    static func packedIntegerPCM(
        _ pcm: Data,
        channels: Int,
        containerBytes: Int,
        validBits: Int
    ) throws -> Data {
        let packedBytes = (validBits + 7) / 8
        let container = max(containerBytes, packedBytes)
        if container == packedBytes { return pcm }
        var outCount: Int32 = 0
        let needEstimate = (pcm.count / max(container, 1)) * packedBytes
        var out = [UInt8](repeating: 0, count: max(needEstimate, 1))
        let code = pcm.withUnsafeBytes { raw -> Int32 in
            guard let base = raw.bindMemory(to: UInt8.self).baseAddress else {
                return Int32(quantapBitExactWAVEmpty)
            }
            return out.withUnsafeMutableBufferPointer { buf -> Int32 in
                guard let dest = buf.baseAddress else { return Int32(quantapBitExactWAVEmpty) }
                return quantap_bitexact_wav_pack_integer_pcm(
                    base,
                    Int32(raw.count),
                    Int32(channels),
                    Int32(containerBytes),
                    Int32(validBits),
                    dest,
                    Int32(buf.count),
                    &outCount
                )
            }
        }
        guard code == quantapBitExactWAVOk else {
            if code == quantapBitExactWAVUnsupportedDepth {
                throw LoadError.unsupportedDepth(container * 8)
            }
            throw LoadError.fromBridge(code, detail: 0)
        }
        return Data(out.prefix(Int(outCount)))
    }
}
