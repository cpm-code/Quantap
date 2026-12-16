import Foundation

protocol FormatFollowDepthPick: RawRepresentable, CaseIterable, Equatable, Hashable, Codable, Sendable
    where RawValue == Int {
    static var followPick: Self { get }
}

extension FormatFollowDepthPick {
    var isFollow: Bool {
        self == Self.followPick
    }

    var storedInt: Int {
        rawValue
    }
}

enum FormatTapPolicyPaint {
    static func decodeField<T>(_ field: T) -> String {
        quantapBridgedFixedCString(field)
    }

    static func depthPaint(_ code: Int32) -> QuantapTapDepthPaint {
        var out = QuantapTapDepthPaint()
        quantap_tap_depth_paint(code, &out)
        return out
    }
}

struct TapProbeWindowStats {
    var meanBest24: Float
    var padZeros: Int
    var padConsidered: Int
    var padMaterialStrays: Int
    var hitRate: Float
    var quarterRate: Float
    var unitDyadic25Rate: Float
    var messyRate: Float
    var halfRate: Float
}

struct TapProbeSample {
    var frame: Int
    var channel: Int
    var float: Float
    var int24: Int32
    var err: Double
    var lsb: Int

    static let silent = TapProbeSample(frame: 0, channel: 0, float: 0, int24: 0, err: 0, lsb: 0)
}

struct TapDumpData {
    var count: Int
    var s0, s1, s2, s3, s4: TapProbeSample

    static let empty = TapDumpData(
        count: 0,
        s0: .silent,
        s1: .silent,
        s2: .silent,
        s3: .silent,
        s4: .silent
    )

    mutating func setSlot(_ i: Int, _ sample: TapProbeSample) {
        switch i {
        case 0: s0 = sample
        case 1: s1 = sample
        case 2: s2 = sample
        case 3: s3 = sample
        case 4: s4 = sample
        default: break
        }
    }

    var array: [TapProbeSample] {
        var arr = [TapProbeSample]()
        if count > 0 { arr.append(s0) }
        if count > 1 { arr.append(s1) }
        if count > 2 { arr.append(s2) }
        if count > 3 { arr.append(s3) }
        if count > 4 { arr.append(s4) }
        return arr
    }
}

func tapGridWindowVoterAbsorb(
    _ voter: inout QuantapTapGridWindowVoter,
    probe: TapGridProbe
) -> AudioFormatAnalyzer.WindowCommit? {
    var probeVerdict = quantapGridVerdict(from: probe)
    var outWindow = QuantapGridVerdict()
    var outPadZeros: Int32 = 0
    var outPadConsidered: Int32 = 0
    var outDepth: Int32 = 0
    let committed = quantap_tap_grid_window_voter_absorb(
        &voter,
        &probeVerdict,
        Int32(AudioFormatAnalyzer.windowFrames),
        AudioFormatAnalyzer.minPadRateForScaled16,
        &outWindow,
        &outPadZeros,
        &outPadConsidered,
        &outDepth
    )
    guard committed != 0 else { return nil }
    return AudioFormatAnalyzer.WindowCommit(
        window: TapGridProbe(grid: outWindow),
        padZeros: Int(outPadZeros),
        padConsidered: Int(outPadConsidered),
        depthKind: tapGridWindowDepthKind(outDepth)
    )
}

func tapGridWindowDepthKind(_ code: Int32) -> TapDepthKind {
    switch TapDepthKind(rawValue: QuantapTapDepthKind.RawValue(code)) {
    case .perfect16: .perfect16
    case .perfect24: .perfect24
    case .modified24: .modified24
    case .none: .modified24
    @unknown default: .modified24
    }
}

func tapGridWindowLastDepth(_ voter: QuantapTapGridWindowVoter) -> TapDepthKind? {
    guard voter.hasLastDepth != 0 else { return nil }
    return tapGridWindowDepthKind(voter.lastDepth)
}

typealias TapDepthKind = QuantapTapDepthKind

extension QuantapTapDepthKind: Equatable, CaseIterable {
    public static var allCases: [QuantapTapDepthKind] {
        [.perfect16, .perfect24, .modified24]
    }

    private var depthPainted: QuantapTapDepthPaint {
        FormatTapPolicyPaint.depthPaint(Int32(rawValue))
    }

    var confirmToken: String {
        FormatTapPolicyPaint.decodeField(depthPainted.confirmTokenBuf)
    }

    var windowName: String {
        FormatTapPolicyPaint.decodeField(depthPainted.windowNameBuf)
    }

    var isBitPerfect: Bool {
        depthPainted.isBitPerfect != 0
    }

    static func parseConfirm(_ name: String) -> TapDepthKind {
        let code = quantap_tap_depth_parse_confirm(name)
        return TapDepthKind(rawValue: QuantapTapDepthKind.RawValue(code)) ?? .perfect24
    }
}

enum TapPayloadKind: Equatable, Sendable, CaseIterable {
    case unknown
    case float32
    case int16
    case int24
    case float24
    case modified24

    fileprivate func paint() -> QuantapTapPayloadPaint {
        quantap_tap_payload_paint(doorCode)
    }

    var badge: String {
        FormatTapPolicyPaint.decodeField(paint().badge)
    }

    var isInt16: Bool {
        paint().isInt16 != 0
    }

    var cleanHopWord: String {
        FormatTapPolicyPaint.decodeField(paint().cleanHopWord)
    }

    var saveCaseBitDepth: Int? {
        let bits = paint().saveCaseBitDepth
        return bits < 0 ? nil : Int(bits)
    }

    func nativeBitDepth(fallback: Int) -> Int {
        Int(quantap_tap_payload_native_bit_depth(doorCode, Int32(pipeInt(fallback))))
    }

    func hopNativeBits(confirmed: Bool, modified: Bool, musicBits: Int) -> Int {
        Int(quantap_packed_hop_native_bits(doorCode, confirmed ? 1 : 0, modified ? 1 : 0, pipeInt(musicBits)))
    }

    init(doorCode: Int32) {
        self = policyFromCode(doorCode) ?? .unknown
    }

    var doorCode: Int32 {
        policyCode(self)
    }

    init(badge: String?) {
        let code = badge?.withCString { quantap_tap_payload_from_badge($0) }
            ?? quantap_tap_payload_from_badge(nil)
        self.init(doorCode: code)
    }
}

enum TapPayloadChrome {
    static func qualityIsInt16(_ kind: TapPayloadKind) -> Bool {
        kind.isInt16
    }

    static func saveCaseBits(_ kind: TapPayloadKind, fallback: Int) -> Int {
        kind.saveCaseBitDepth ?? StreamFormat.tapWidth(fallback)
    }
}

struct TapProbeFileSink {
    let url: URL
    let maxBytes: UInt64
    private var writeHandle: FileHandle?
    private var writtenBytes: UInt64 = 0

    init(url: URL, maxBytes: UInt64) {
        self.url = url
        self.maxBytes = maxBytes
    }

    mutating func append(_ data: Data) {
        if writeHandle == nil {
            openHandle()
        }
        if writtenBytes >= maxBytes {
            rotateIfNeeded()
            if writeHandle == nil {
                openHandle()
            }
        }
        guard let handle = writeHandle else { return }
        do {
            try handle.write(contentsOf: data)
            writtenBytes += UInt64(data.count)
        } catch {
            close()
            return
        }
        if writtenBytes > maxBytes {
            rotateIfNeeded()
        }
    }

    mutating func close() {
        try? writeHandle?.close()
        writeHandle = nil
        writtenBytes = 0
    }

    mutating func rotateIfNeeded() {
        let fileSize = (try? FileManager.default.attributesOfItem(atPath: url.path)[.size] as? UInt64) ?? 0
        guard max(fileSize, writtenBytes) > maxBytes else { return }
        close()
        let backup = url.deletingPathExtension().appendingPathExtension("log.1")
        try? FileManager.default.removeItem(at: backup)
        try? FileManager.default.moveItem(at: url, to: backup)
    }

    private mutating func openHandle() {
        if !FileManager.default.fileExists(atPath: url.path) {
            FileManager.default.createFile(atPath: url.path, contents: nil)
        }
        guard let handle = try? FileHandle(forWritingTo: url) else { return }
        writtenBytes = (try? handle.seekToEnd()) ?? 0
        writeHandle = handle
    }
}

extension TapProbeLog {
    func append(_ text: String) {
        guard let data = text.data(using: .utf8) else { return }
        fileSink.append(data)
    }

    func appendSamples(_ samples: [TapProbeSample]) {
        guard pcmTraceEnabled, !samples.isEmpty else { return }
        for (i, s) in samples.enumerated() {
            append(String(
                format: "  %d fr=%4d ch=%d float=% .8f i24=%8d hex=%06X err=%11.8f lsb=%02X\n",
                i,
                s.frame,
                s.channel,
                s.float,
                s.int24,
                UInt32(bitPattern: s.int24) & 0x00FF_FFFF,
                s.err,
                s.lsb
            ))
        }
    }

    func rotateIfNeeded() {
        fileSink.rotateIfNeeded()
    }

    static func formatUTCStamp(_ wall: timespec) -> String {
        var sec = wall.tv_sec
        var tmVal = tm()
        gmtime_r(&sec, &tmVal)
        let usec = max(0, min(999_999, wall.tv_nsec / 1_000))
        return String(
            format: "%04d-%02d-%02dT%02d:%02d:%02d.%06dZ",
            tmVal.tm_year + 1_900,
            tmVal.tm_mon + 1,
            tmVal.tm_mday,
            tmVal.tm_hour,
            tmVal.tm_min,
            tmVal.tm_sec,
            usec
        )
    }

    static func stamp(uptimeNs: UInt64 = 0) -> String {
        var wall = timespec()
        clock_gettime(CLOCK_REALTIME, &wall)
        if uptimeNs > 0 {
            let nowUptimeNs = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
            if uptimeNs < nowUptimeNs {
                let deltaNs = nowUptimeNs - uptimeNs
                let deltaSec = Int(deltaNs / 1_000_000_000)
                let deltaSubNs = Int(deltaNs % 1_000_000_000)
                wall.tv_sec -= deltaSec
                wall.tv_nsec -= deltaSubNs
                if wall.tv_nsec < 0 {
                    wall.tv_sec -= 1
                    wall.tv_nsec += 1_000_000_000
                }
            }
        }
        return formatUTCStamp(wall)
    }

    static func residualHist(_ probe: TapGridProbe) -> String {
        String(
            format: "24m=%.4f z=%.2f q=%.2f d=%.2f m=%.2f h=%.2f unit-dyadic=%.2f vote=%@",
            probe.meanBest,
            probe.hitRate,
            probe.quarterRate,
            probe.unitDyadic25Rate,
            probe.messyRate,
            probe.halfRate,
            probe.unitDyadicMass,
            AudioFormatAnalyzer.useShapeGridVote ? "shape" : "caps"
        )
    }

    static func residualHist(_ commit: TapProbeWindowStats) -> String {
        String(
            format: "24m=%.4f z=%.2f q=%.2f d=%.2f m=%.2f h=%.2f unit-dyadic=%.2f vote=%@",
            commit.meanBest24,
            commit.hitRate,
            commit.quarterRate,
            commit.unitDyadic25Rate,
            commit.messyRate,
            commit.halfRate,
            commit.hitRate + commit.quarterRate + commit.unitDyadic25Rate + commit.halfRate,
            AudioFormatAnalyzer.useShapeGridVote ? "shape" : "caps"
        )
    }

    static func offGridLine(probe: TapGridProbe, gridConfirm: Int, uptimeNs: UInt64 = 0) -> String {
        let why = AudioFormatAnalyzer.offGridWhy(probe: probe)
        return String(
            format: "%@ off unit-dyadic grid=%d/%d %@ why=%@",
            stamp(uptimeNs: uptimeNs),
            gridConfirm,
            Self.gridConfirmDenom,
            residualHist(probe),
            why
        )
    }

    static func windowLine(kind: String, commit: TapProbeWindowStats, gridConfirm: Int, uptimeNs: UInt64 = 0) -> String {
        let pct = commit.padConsidered > 0
            ? Double(commit.padZeros) / Double(commit.padConsidered) * 100
            : 0
        let ulp = commit.padConsidered - commit.padZeros
        return String(
            format: "%@ %@ grid=%d/%d lsb=%.2f%%(%d/%d) mat=%d ulp=%d %@",
            stamp(uptimeNs: uptimeNs),
            kind,
            gridConfirm,
            Self.gridConfirmDenom,
            pct,
            commit.padZeros,
            commit.padConsidered,
            commit.padMaterialStrays,
            ulp,
            residualHist(commit)
        )
    }
}
