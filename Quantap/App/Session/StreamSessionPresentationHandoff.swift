import AppKit
import CoreAudio
import Foundation
import Network
import Observation

extension StreamSession {
    var processHandoff: StageHandoff {
        let width = PipelineHandoff.fromProcess(
            dspOn: signalPathDSPOn,
            tap: captureModel.tapHandoff,
            nativeBits: packedSourceBits,
            lock24: dsp.always24BitPipe,
            rendererMax: rendererMaxBitDepth,
            dspOutputBits: liveDSPOutputBits
        )
        if signalPathDSPOn {
            let rate = dspOutputFormat.rateLabel
            if width == .int24 || width == .int32 {
                return .dspQuantized(rate: rate, bits: width == .int32 ? 32 : 24)
            }
            return StageHandoff(width: width, rate: rate, help: "DSP made int24; this 16-bit sink packs \(width.label).")
        }
        return tapPackedHandoff
    }

    var tapIdentifiedWidth: HopWidth {
        captureChrome.identifiedWidth
    }

    var packedWidth: HopWidth {
        processHandoff.width
    }

    var dspHop: DSPHop {
        guard signalPathDSPOn else { return .idle }
        return .live(ingest: tapPackedHandoff, playRate: dspOutputFormat.rateLabel, outputBits: liveDSPOutputBits)
    }

    var dacAUHALWidth: HopWidth {
        if devices.dacIntegerClientDeclined { return .float32 }
        return USBPhysicalMatrix.packed(packedPipeBits)
    }

    var dacAUHALHopHelp: String {
        if devices.dacIntegerClientDeclined {
            return "Core Audio client. float32 because integer was declined — not Source native, not a mismatch."
        }
        return "AUHAL plays the packed egress Quantap sends (\(dacAUHALWidth.cardLabel)) — what the DAC gets."
    }

    var dacPackedSampleRate: Double {
        LocalDACClock.packedSampleRate(
            dspOn: signalPathDSPOn,
            dspOutputHz: dspOutputFormat.sampleRate,
            sourceHz: (lan.dlnaFormat ?? format).sampleRate
        )
    }

    var dacAUHALSampleRate: Double {
        dacPackedSampleRate
    }

    var dacDeviceSampleRate: Double {
        StreamFormat.dacHeroHz(physicalHz: devices.dacPhysicalSampleRate) ?? 0
    }

    var dacCardFormat: StreamFormat? {
        let packed = lan.dlnaFormat ?? format
        guard let hz = StreamFormat.dacHeroHz(physicalHz: devices.dacPhysicalSampleRate) else { return nil }
        let bits = packedPipeBits >= 16 ? packedPipeBits : packed.bitDepth
        return StreamFormat(sampleRate: hz, bitDepth: bits, channels: packed.channels)
    }

    var showsHandoff24Badge: Bool {
        guard dsp.always24BitPipe else { return false }
        switch tapPackedHandoff.width {
        case .int16in24, .int16in32: return true
        default: return false
        }
    }

    var showsHandoff32Badge: Bool {
        guard dsp.always32BitPipe else { return false }
        switch tapPackedHandoff.width {
        case .int16in32, .int24in32: return true
        default: return false
        }
    }

    var alwaysWidenBadgeName: String? {
        if showsHandoff24Badge { return PackedPipe.always24Name }
        if showsHandoff32Badge { return PackedPipe.always32Name }
        return nil
    }

    var alwaysWidenBadgeHelp: String? {
        if showsHandoff24Badge {
            return "\(PackedPipe.always24Name): Source is still 16. Downstream is 24 so a 16/24 skip does not rebuild."
        }
        if showsHandoff32Badge {
            let still = tapPackedHandoff.width == .int24in32 ? "24" : "16"
            return "\(PackedPipe.always32Name): Source is still \(still). Downstream is 32 so same-rate depth flips do not rebuild."
        }
        return nil
    }

    var outputRouter: OutputRouter {
        OutputPolicy.router(
            mode: lan.outputMode,
            lanMonitorEnabled: lan.lanMonitorEnabled,
            remoteSelected: lan.selectedRenderer?.isRemoteRenderer == true
        )
    }

    var remoteRenderers: [DLNARenderer] {
        lan.renderers.filter(\.isRemoteRenderer)
    }

    var lanAdapterPickerItems: [LANIPv4Interface] {
        var seen = Set<String>()
        return lan.lanAdapters.filter { seen.insert($0.name).inserted }
    }

    var isLANAdapterMissing: Bool {
        !lan.selectedLANAdapterName.isEmpty
            && !lan.lanAdapters.contains(where: { $0.name == lan.selectedLANAdapterName })
    }

    static let lanAdapterPickerHelp =
        "SSDP and the stream URL use this network. All attached networks searches every NIC."

    var isLocalDACMode: Bool {
        outputRouter.isLocalDACMode
    }

    var usesLocalRenderer: Bool {
        outputRouter.usesLocalRenderer
    }

    var usesLocalDAC: Bool {
        outputRouter.usesLocalDAC
    }

    var usesRemoteHTTP: Bool {
        outputRouter.usesRemoteHTTP
    }

    var usesHTTPOut: Bool {
        outputRouter.usesHTTPOut
    }

    var showsHTTPIn: Bool {
        usesLocalRenderer
    }

    var showsHTTPOut: Bool {
        usesHTTPOut || lan.outputMode == .remoteRenderer
    }

    var showsDAC: Bool {
        usesLocalDAC
    }

    var showsRemoteRendererVolume: Bool {
        RemoteRendererVolumeChrome.showsRow(
            remoteSelected: lan.outputMode == .remoteRenderer && lan.selectedRenderer?.isRemoteRenderer == true,
            renderingControlURL: lan.selectedRenderer?.renderingControlURL
        )
    }

    var showsVolumeControls: Bool {
        showsDAC || showsRemoteRendererVolume
    }

    var httpTxRateLabel: String {
        SessionAnalyserModel.byteRateLabel(telemetry.httpTxRate)
    }

    var httpRxRateLabel: String {
        SessionAnalyserModel.byteRateLabel(telemetry.httpRxRate)
    }

    var usesLoopback: Bool {
        devices.captureKind == .loopback
    }

    var outputSinkFacts: OutputSinkChrome.Facts {
        OutputSinkChrome.Facts(
            usesLocalDAC: usesLocalDAC,
            usesLocalRenderer: usesLocalRenderer,
            remoteMode: lan.outputMode == .remoteRenderer,
            remoteSelected: lan.selectedRenderer?.isRemoteRenderer == true,
            rendererName: lan.selectedRenderer?.name ?? "",
            monitorName: devices.monitorOutputName,
            monitorArmed: devices.selectedMonitorID != 0
        )
    }
}

enum USBPhysicalMatrix {
    static func packed(_ pipe: Int) -> HopWidth {
        HopWidth.fromNative(quantap_usb_matrix_packed(pipeInt(pipe))) ?? .int16
    }

    static func deviceWidth(pipe: Int, advertised: [Int]) -> Int {
        let raw = advertised.map { pipeInt($0) }
        return raw.withUnsafeBufferPointer { buf in
            Int(quantap_usb_device_width(pipeInt(pipe), buf.baseAddress, Int32(buf.count)))
        }
    }

    static func auhal(pipe: Int, device: Int) -> HopWidth {
        HopWidth.fromNative(quantap_usb_matrix_auhal(pipeInt(pipe), pipeInt(device))) ?? .int24
    }

    static func deviceHop(_ device: Int) -> HopWidth {
        HopWidth.fromNative(quantap_usb_matrix_device_hop(pipeInt(device))) ?? .int16
    }
}

/// Raw values are the `quantapHopWidth*` codes in RendererCapabilitiesDoor.h.
enum HopWidth: Int32, CaseIterable, Sendable {
    case unknown = 0, int16, int24, int16in24, int16in32, int24in32, int32, float32, float64

    var label: String {
        switch self {
        case .unknown: "—"
        case .int16: "int16"
        case .int24: "int24"
        case .int16in24: "16-in-int24"
        case .int16in32: "16-in-int32"
        case .int24in32: "24-in-int32"
        case .int32: "int32"
        case .float32: "float32"
        case .float64: "float64"
        }
    }

    var isFloat: Bool {
        self == .float32 || self == .float64
    }

    var isIntegerWord: Bool {
        self != .unknown && !isFloat
    }

    var significantBitsLabel: String {
        switch self {
        case .int16in24, .int16in32: HopWidth.int16.label
        case .int24in32: HopWidth.int24.label
        default: label
        }
    }

    var cardLabel: String {
        label
    }

    static func native(_ bits: Int) -> HopWidth {
        fromNative(quantap_hop_width_native(pipeInt(bits))) ?? .int16
    }

    static func tapIdentified(modified: Bool, nativeBits: Int) -> HopWidth {
        fromNative(quantap_hop_width_tap_identified(modified ? 1 : 0, pipeInt(nativeBits))) ?? .unknown
    }

    static func fromNative(_ code: Int32) -> HopWidth? {
        HopWidth(rawValue: code)
    }

    var doorCode: Int32 {
        rawValue
    }

    static func physical(_ asbd: AudioStreamBasicDescription) -> HopWidth {
        physical(asbd, softwareVolume: false)
    }

    static func physical(_ asbd: AudioStreamBasicDescription, softwareVolume: Bool) -> HopWidth {
        let code = quantap_hop_width_physical(
            asbd.mFormatFlags & kAudioFormatFlagIsFloat != 0 ? 1 : 0,
            asbd.mFormatFlags & kAudioFormatFlagIsNonInterleaved != 0 ? 1 : 0,
            Int32(asbd.mChannelsPerFrame), Int32(asbd.mBytesPerFrame),
            Int32(asbd.mBitsPerChannel), softwareVolume ? 1 : 0
        )
        if code >= 0 { return fromNative(code) ?? .unknown }
        let device = HALDeviceVolume.integerPCMBitDepth(asbd)
            ?? DACIntegerFill.layout(from: asbd).map(\.bits)
            ?? 0
        guard device >= 16 else { return .unknown }
        return USBPhysicalMatrix.deviceHop(device)
    }
}

struct StageHandoff: Equatable, Sendable {
    var width: HopWidth
    var rate: String?
    var help: String

    static let none = StageHandoff(width: .unknown, rate: nil, help: "Not in the path.")

    static func catap(rate: String? = nil) -> StageHandoff {
        StageHandoff(width: .float32, rate: rate, help: "Source In is float32.")
    }

    static func dspQuantized(rate: String?, bits: Int = 24) -> StageHandoff {
        let width = bits >= 32 ? HopWidth.int32 : HopWidth.int24
        let label = width.label
        return StageHandoff(width: width, rate: rate, help: "Quantised \(label) at Source×L.")
    }
}

enum PipelineHandoff {
    static func fromProcess(dspOn: Bool, tap: TapHandoff, nativeBits: Int, lock24: Bool, rendererMax: Int, dspOutputBits: Int = DSPOutputDepth.default) -> HopWidth {
        if dspOn {
            return PackedPipe.packedHopWidth(nativeBits: nativeBits, dspOn: true, lock24: lock24, rendererMax: rendererMax, dspOutputBits: dspOutputBits)
        }
        return tap.givenToNext(nativeBits: nativeBits, lock24: lock24, rendererMax: rendererMax)
    }
}
