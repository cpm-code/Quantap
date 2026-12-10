import CoreAudio
import Foundation
import Synchronization

struct HALHealth: Equatable {
    var tapOverloads = 0
    var outputOverloads = 0
    var renderUnderruns = 0
    var abnormalStops = 0
    var droppedIngests = 0
    var ioCycleUsage: Double = 0
    var ioCyclePeak: Double = 0
    var ioBufferFrames: UInt32 = 0
    var probeUs: Double = 0
    var residualUs: Double = 0
    var lsbUs: Double = 0
    var missUs: Double = 0
    var absorbUs: Double = 0
    var packUs: Double = 0
    var convertUs: Double = 0
    var stereoPackUs: Double = 0
    var writeUs: Double = 0
    var gridUs: Double = 0
    var huntUs: Double = 0
    var ioCallbacks: UInt64 = 0
    var ingestOn = false
    var lastEvent: String?
    var lastEventAt: Date?

    var totalOverloads: Int {
        tapOverloads + outputOverloads
    }

    var hasIssue: Bool {
        abnormalStops > 0 || renderUnderruns > 0 || outputOverloads > 0 || droppedIngests > 0 || pressure
    }

    var healthSummaryLabel: String {
        if totalOverloads == 0, renderUnderruns == 0, droppedIngests == 0, abnormalStops == 0 {
            return "Healthy — 0 overloads · 0 drops"
        }
        return overloadLabel
    }

    var pressure: Bool {
        HALPressure.isPressed(
            usage: ioCycleUsage,
            callbacks: ioCallbacks,
            tapOverloads: tapOverloads,
            lastEventAge: lastEventAt.map { Date().timeIntervalSince($0) }
        )
    }

    var nowPercentText: String {
        "\(Int((ioCycleUsage * 100).rounded()))%"
    }

    var peakPercentText: String {
        "\(Int((ioCyclePeak * 100).rounded()))%"
    }

    var framesText: String {
        ioBufferFrames > 0 ? "\(ioBufferFrames) fr" : "—"
    }

    var loadLabel: String {
        let frames = ioBufferFrames > 0 ? "\(ioBufferFrames) frames" : "— frames"
        return "\(nowPercentText) now · \(peakPercentText) peak · \(frames)"
    }

    func sameShownCapture(as other: HALHealth) -> Bool {
        Int((ioCycleUsage * 100).rounded()) == Int((other.ioCycleUsage * 100).rounded())
            && Int((ioCyclePeak * 100).rounded()) == Int((other.ioCyclePeak * 100).rounded())
            && pressure == other.pressure
            && ioBufferFrames == other.ioBufferFrames
            && ingestOn == other.ingestOn
            && totalOverloads == other.totalOverloads
            && renderUnderruns == other.renderUnderruns
            && droppedIngests == other.droppedIngests
            && abnormalStops == other.abnormalStops
            && ioCallbacks / 400 == other.ioCallbacks / 400
    }
}

extension HALHealth {
    private static let timeFormatterLock = Mutex({
        let f = DateFormatter()
        f.dateFormat = "HH:mm:ss"
        return f
    }())

    static func formatTime(_ date: Date) -> String {
        timeFormatterLock.withLock { $0.string(from: date) }
    }

    private var probeFacts: QuantapHALProbeFacts {
        var facts = QuantapHALProbeFacts()
        facts.ingestOn = ingestOn ? 1 : 0
        facts.ioCallbacks = ioCallbacks
        facts.ioBufferFrames = ioBufferFrames
        facts.probeUs = probeUs
        facts.residualUs = residualUs
        facts.lsbUs = lsbUs
        facts.missUs = missUs
        facts.absorbUs = absorbUs
        facts.packUs = packUs
        facts.convertUs = convertUs
        facts.stereoPackUs = stereoPackUs
        facts.writeUs = writeUs
        facts.gridUs = gridUs
        facts.huntUs = huntUs
        return facts
    }

    var probeChipLabel: String {
        var facts = probeFacts
        return QuantapCString.fill(64) { dst, cap in
            quantap_hal_probe_chip_label(&facts, dst, cap)
        }
    }

    var overloadLabel: String {
        var facts = QuantapHALOverloadFacts()
        facts.tapOverloads = Int32(tapOverloads)
        facts.outputOverloads = Int32(outputOverloads)
        facts.droppedIngests = Int32(droppedIngests)
        facts.abnormalStops = Int32(abnormalStops)
        if let lastEventAt {
            facts.hasLastEvent = 1
            quantapBridgedCopyFixedCString(&facts.lastEvent, Self.formatTime(lastEventAt), maxLen: 24)
        }
        return QuantapCString.fill(192) { dst, cap in
            quantap_hal_overload_label(&facts, dst, cap)
        }
    }
}

typealias FiiOHIDKind = QuantapFiiOHIDKind

enum FiiOHID {
    static var vendorID: Int {
        Int(quantap_fiio_hid_vendor_id())
    }

    typealias Kind = FiiOHIDKind

    struct Snapshot: Equatable, Sendable {
        var vendorID: Int
        var productID: Int
        var product: String
        var usagePage: Int
        var usage: Int
        var maxInput: Int
        var maxOutput: Int
        var maxFeature: Int
        var reportDescriptor: Data
        var outputStatus: [UInt8]
        var kind: Kind

        var statusHex: String {
            outputStatus.map { String(format: "%02x", $0) }.joined(separator: " ")
        }

        var summary: String {
            let hex = statusHex
            return QuantapCString.fill(160) { buf, n in
                hex.withCString { quantap_fiio_hid_summary(Int32(kind.rawValue), $0, outputStatus.isEmpty ? 1 : 0, buf, n) }
            }
        }
    }

    static func classify(usagePage: Int, usage: Int, descriptor: Data = Data()) -> Kind {
        let code = descriptor.withUnsafeBytes { raw in
            quantap_fiio_hid_classify(
                Int32(usagePage),
                Int32(usage),
                raw.bindMemory(to: UInt8.self).baseAddress,
                Int32(descriptor.count)
            )
        }
        return Kind(rawValue: Kind.RawValue(code)) ?? .none
    }

    static func probe(matchingProduct: String = "") -> Snapshot? {
        var snap = QuantapFiiOHIDSnapshot()
        let ok = matchingProduct.withCString { quantap_fiio_hid_probe($0, &snap) }
        guard ok != 0 else { return nil }
        let desc = withUnsafeBytes(of: &snap.descriptor) { Data($0.prefix(Int(snap.descriptorLen))) }
        let status = withUnsafeBytes(of: &snap.outputStatus) { Array($0.prefix(Int(snap.outputStatusLen))) }
        return Snapshot(
            vendorID: Int(snap.vendorID),
            productID: Int(snap.productID),
            product: quantapBridgedFixedCString(snap.product),
            usagePage: Int(snap.usagePage),
            usage: Int(snap.usage),
            maxInput: Int(snap.maxInput),
            maxOutput: Int(snap.maxOutput),
            maxFeature: Int(snap.maxFeature),
            reportDescriptor: desc,
            outputStatus: status,
            kind: Kind(rawValue: Kind.RawValue(snap.kind)) ?? .none
        )
    }
}

extension HALAudioDevice {
    init(previewID id: AudioObjectID, name: String, uid: String, inputChannels: Int, outputChannels: Int, availableRates: [Double]) {
        self.id = id
        self.name = name
        self.uid = uid
        self.inputChannels = inputChannels
        self.outputChannels = outputChannels
        self.availableRates = availableRates
    }

    init?(objectID: AudioObjectID) {
        var inCh: Int32 = 0, outCh: Int32 = 0, rateCount: Int32 = 0
        var rates = [Double](repeating: 0, count: 96)
        var ok: Int32 = 0
        let (parsedName, parsedUID) = QuantapCString.fillPair(256, 256) { nBuf, nn, uBuf, un in
            ok = quantap_hal_audio_device_probe(
                objectID, nBuf, UInt32(nn), uBuf, UInt32(un), &inCh, &outCh, &rates, 96, &rateCount
            )
        }
        guard ok != 0 else { return nil }
        id = objectID
        name = parsedName
        uid = parsedUID
        inputChannels = Int(inCh)
        outputChannels = Int(outCh)
        availableRates = Array(rates.prefix(max(0, Int(rateCount))))
        cachedTransportType = Self.transportType(objectID)
    }

    static func channelCount(_ device: AudioObjectID, scope: AudioObjectPropertyScope) -> Int {
        var total: Int32 = 0
        guard quantap_hal_device_stream_channel_count(device, scope, &total) == noErr else {
            return 0
        }
        return Int(total)
    }
}

extension HALAudioDevice {
    static func safeFallbackID(from devices: [HALAudioDevice]) -> AudioObjectID {
        let measured = devices.first(where: { if case .measured = $0.volumeProfile { return true }; return false })?.id ?? 0
        let builtin = devices.first(where: { $0.looksLikeBuiltinSpeakers })?.id ?? 0
        let known = devices.first(where: { !$0.volumeProfile.isUnknown })?.id ?? 0
        return quantap_hal_monitor_safe_fallback_id(measured, builtin, known)
    }

    /// Same pick as a device-list refresh: an unsafe fallback is no device, and the
    /// first id is the first safe monitor.
    static func resolvedMonitorID(
        previous: UInt32,
        devices: [HALAudioDevice],
        preferredUID: String?
    ) -> UInt32 {
        let fallbackCandidate = safeFallbackID(from: devices)
        let fallback = devices.first(where: { $0.id == fallbackCandidate }).map {
            outputIsUnsafe($0) ? 0 : fallbackCandidate
        } ?? 0
        let firstSafe = devices.first(where: { !outputIsUnsafe($0) })?.id ?? 0
        let previousDevice = devices.first(where: { $0.id == previous })
        let keptPrevious = previousDevice.map { outputIsUnsafe($0) ? 0 : previous } ?? 0
        return HALMonitorList.resolveID(
            previous: keptPrevious,
            devices: devices.map { ($0.id, $0.uid) },
            preferredUID: preferredUID,
            fallback: fallback,
            firstID: firstSafe
        )
    }

    static func usablePreferredUID(stored: String?, in devices: [HALAudioDevice]) -> String? {
        guard let uid = stored, !uid.isEmpty,
              let device = devices.first(where: { $0.uid == uid }),
              !outputIsUnsafe(device) else { return nil }
        return uid
    }

    static func nominalRates(_ device: AudioObjectID) -> [Double] {
        var rates = [Double](repeating: 0, count: 96)
        var count: Int32 = 0
        quantap_hal_device_nominal_rates(device, &rates, 96, &count)
        return Array(rates.prefix(max(0, Int(count))))
    }

    static func currentNominalRate(_ device: AudioObjectID) -> Double? {
        let (status, rate) = mixHALGetNominalSampleRate(device)
        guard status == noErr, rate >= StreamFormat.minRate else { return nil }
        return rate
    }

    static func mixHALGetTransportType(_ device: AudioObjectID) -> (OSStatus, UInt32) {
        var value: UInt32 = 0
        let status = quantap_mix_hal_get_transport_type(device, &value)
        return (status, value)
    }

    static func capabilities(of device: AudioObjectID) -> RendererCapabilities {
        var raw = [QuantapHALOutputMode](repeating: QuantapHALOutputMode(), count: 512)
        var count: Int32 = 0
        var channels: Int32 = 2
        let wrote = quantap_hal_device_output_modes(device, &raw, Int32(raw.count), &count, &channels)
        let take = min(max(Int(wrote), 0), raw.count)
        var seen = Set<StreamFormat>()
        var modes: [StreamFormat] = []
        let ch = Int(channels)
        for index in 0..<take {
            let mode = StreamFormat.live(sampleRate: raw[index].sampleRate, bitDepth: Int(raw[index].bitDepth), channels: ch)
            if seen.insert(mode).inserted { modes.append(mode) }
        }
        modes.sort { a, b in
            if !LocalDACClock.rateMatches(a.sampleRate, b.sampleRate) { return a.sampleRate < b.sampleRate }
            return a.bitDepth < b.bitDepth
        }
        return RendererCapabilities(
            rates: Set(modes.map(\.sampleRate)).sorted(),
            bitDepths: Set(modes.map(\.bitDepth)).sorted(),
            channels: ch,
            modes: modes
        )
    }

    static func isUSB(_ device: AudioObjectID) -> Bool {
        transportType(device) == kAudioDeviceTransportTypeUSB
    }

    static func transportType(_ device: AudioObjectID) -> UInt32 {
        let (status, value) = mixHALGetTransportType(device)
        guard status == noErr else { return 0 }
        return value
    }
}
