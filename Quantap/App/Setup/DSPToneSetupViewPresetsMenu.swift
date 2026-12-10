import AppKit
import Foundation
import SwiftUI
import UniformTypeIdentifiers

extension DSPToneSetupView {
    var presetsMenu: some View {
        Menu {
            ForEach(DSPToneUserConfig.factory) { config in
                Button {
                    session.applyDSPToneUserConfig(config)
                    selectedBand = config.curve.bands.firstIndex(where: \.shapes) ?? 0
                } label: {
                    if session.dsp.matchedDSPToneUserConfig?.id == config.id {
                        Label(config.name, systemImage: "checkmark")
                    } else {
                        Text(config.name)
                    }
                }
            }
            if !session.dsp.dspToneUserConfigs.isEmpty {
                Divider()
                ForEach(session.dsp.dspToneUserConfigs) { config in
                    Button {
                        session.applyDSPToneUserConfig(config)
                        selectedBand = config.curve.bands.firstIndex(where: \.shapes) ?? 0
                    } label: {
                        if session.dsp.matchedDSPToneUserConfig?.id == config.id {
                            Label(config.name, systemImage: "checkmark")
                        } else {
                            Text(config.name)
                        }
                    }
                }
            }
            Divider()
            Button("Import file…") {
                importToneFile()
            }
            Button("Import IR…") {
                importIRFile()
            }
            Button("Paste") {
                pasteTone()
            }
            Button("Export Equalizer APO…") {
                exportToneFile()
            }
            Button("Copy Equalizer APO") {
                copyToneAPO()
            }
            Divider()
            Button("Save current as…") {
                if let matched = session.dsp.matchedDSPToneUserConfig,
                   !DSPToneUserConfig.isFactoryName(matched.name) {
                    saveName = matched.name
                } else {
                    saveName = ""
                }
                showSave = true
            }
            if !session.dsp.dspToneUserConfigs.isEmpty {
                Menu("Delete") {
                    ForEach(session.dsp.dspToneUserConfigs) { config in
                        Button("Delete “\(config.name)”", role: .destructive) {
                            session.deleteDSPToneUserConfig(config)
                        }
                    }
                }
            }
        } label: {
            Text(session.dsp.matchedDSPToneUserConfig?.name ?? "Curves")
        }
        .buttonStyle(.bordered)
        .infoHover("Shipped grids, your saves, and AutoEq / REW / Equalizer APO import. A name is a curve snapshot, not a quality ranking.", title: "Curves")
    }

    var bandsPeakCaption: String? {
        var bandsOnly = session.dsp.dspTone
        bandsOnly.trimDb = 0
        guard bandsOnly.isShaping else { return nil }
        let peak = DSPParametricEQ.peakMagnitude(
            bandsOnly,
            sampleRate: session.dsp.toneSampleRate,
            minHz: DSPToneBand.minHz,
            maxHz: max(DSPToneBand.minHz + 1, session.dsp.toneNyquist)
        )
        guard abs(peak.db) >= 0.15 else { return nil }
        if session.dsp.dspTone.usesConvolution {
            return String(format: "IR %+.1f dB", peak.db)
        }
        if session.dsp.dspTone.usesGraphicEQ {
            return String(format: "curve %+.1f dB", peak.db)
        }
        return String(format: "bands %+.1f dB", peak.db)
    }

    var flattenHelp: String {
        if session.dsp.dspTone.usesConvolution {
            return "Clears the imported IR and returns to the default PEQ grid."
        }
        if session.dsp.dspTone.usesGraphicEQ {
            return "Zero gains and unused cuts. GraphicEQ restores the 10-band grid."
        }
        return "Zero gains and unused cuts. GraphicEQ restores the 10-band grid."
    }

    func applyImportedTone(_ text: String?) {
        guard let text else {
            importFailMessage = "Nothing to import."
            importFailed = true
            return
        }
        switch session.applyImportedTone(text) {
        case .applied(let caption, let note):
            selectedBand = session.dsp.dspTone.usesGraphicEQ
                ? 0
                : (session.dsp.dspTone.bands.firstIndex(where: \.shapes) ?? 0)
            if note {
                importNoteMessage = caption
                importNote = true
            }
        case .failed(let message):
            importFailMessage = message
            importFailed = true
        }
    }

    func importToneFile() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        panel.allowedContentTypes = [
            .plainText,
            .utf8PlainText,
            .json,
            UTType(filenameExtension: "req") ?? .plainText,
        ]
        panel.message = "AutoEq ParametricEQ.txt or FixedBandEQ.txt, GraphicEQ.txt, REW filter text, .req, or Quantap JSON."
        panel.begin { response in
            guard response == .OK, let url = panel.url else { return }
            applyImportedTone(try? String(contentsOf: url, encoding: .utf8))
        }
    }

    func importIRFile() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        panel.allowedContentTypes = [.wav, .aiff, UTType(filenameExtension: "flac") ?? .audio]
        panel.message = "Impulse response WAV, AIFF, or FLAC. Replaces the Live Curve (exclusive with PEQ / OPRA / GraphicEQ)."
        panel.begin { response in
            guard response == .OK, let url = panel.url else { return }
            switch session.applyImportedIR(at: url) {
            case .applied(let caption, let note):
                selectedBand = 0
                if note {
                    importNoteMessage = caption
                    importNote = true
                }
            case .failed(let message):
                importFailMessage = message
                importFailed = true
            }
        }
    }

    func pasteTone() {
        applyImportedTone(NSPasteboard.general.string(forType: .string))
    }

    func copyToneAPO() {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(session.exportToneAPO(), forType: .string)
    }

    func exportToneFile() {
        let panel = NSSavePanel()
        panel.allowedContentTypes = [.plainText, .json]
        panel.nameFieldStringValue = "ParametricEQ.txt"
        panel.begin { response in
            guard response == .OK, let url = panel.url else { return }
            do {
                if url.pathExtension.lowercased() == "json" {
                    guard let data = DSPToneUserConfig.encodeCurve(session.dsp.dspTone) else {
                        throw CocoaError(.fileWriteUnknown)
                    }
                    try data.write(to: url, options: .atomic)
                } else {
                    try session.exportToneAPO().write(to: url, atomically: true, encoding: .utf8)
                }
            } catch {
                exportFailMessage = DSPToneSetupCopy.exportWriteFailed(fileName: url.lastPathComponent)
                exportFailed = true
            }
        }
    }
}

/// Local DMR, MediaServer, and AVTransport match on this token instead of string equality.
enum UPnPSOAPAction: Equatable, Hashable, Sendable {
    case none
    case getProtocolInfo
    case getCurrentConnectionIDs
    case getCurrentConnectionInfo
    case browse
    case search
    case getSearchCapabilities
    case getSortCapabilities
    case getSystemUpdateID
    case setAVTransportURI
    case play
    case pause
    case stop
    case getTransportInfo
    case getPositionInfo
    case getDeviceCapabilities
    case getTransportSettings
    case getMediaInfo
    case seek
    case next
    case previous
    case setVolume
    case getVolume
    case setMute
    case getMute
    case other(String)

    /// Spec tokens. `none` / `other` are parse-only.
    static let soapCases: [UPnPSOAPAction] = [
        .getProtocolInfo, .getCurrentConnectionIDs, .getCurrentConnectionInfo,
        .browse, .search, .getSearchCapabilities, .getSortCapabilities, .getSystemUpdateID,
        .setAVTransportURI, .play, .pause, .stop,
        .getTransportInfo, .getPositionInfo,
        .getDeviceCapabilities, .getTransportSettings, .getMediaInfo,
        .seek, .next, .previous,
        .setVolume, .getVolume, .setMute, .getMute,
    ]

    var wireName: String? {
        guard let cstr = quantap_soap_action_wire(policyCode) else { return nil }
        return QuantapCString.decode(cstr)
    }

    var soap: String {
        switch self {
        case .none: ""
        case .other(let raw): raw
        default: wireName ?? ""
        }
    }

    static func parse(_ raw: String) -> UPnPSOAPAction {
        let code = raw.withCString { quantap_soap_action_parse($0) }
        if code == Int32(quantapSOAPActionOther) { return .other(raw) }
        return fromPolicy(code)
    }

    var policyCode: Int32 {
        switch self {
        case .none: Int32(quantapSOAPActionNone)
        case .getProtocolInfo: Int32(quantapSOAPActionGetProtocolInfo)
        case .getCurrentConnectionIDs: Int32(quantapSOAPActionGetCurrentConnectionIDs)
        case .getCurrentConnectionInfo: Int32(quantapSOAPActionGetCurrentConnectionInfo)
        case .browse: Int32(quantapSOAPActionBrowse)
        case .search: Int32(quantapSOAPActionSearch)
        case .getSearchCapabilities: Int32(quantapSOAPActionGetSearchCapabilities)
        case .getSortCapabilities: Int32(quantapSOAPActionGetSortCapabilities)
        case .getSystemUpdateID: Int32(quantapSOAPActionGetSystemUpdateID)
        case .setAVTransportURI: Int32(quantapSOAPActionSetAVTransportURI)
        case .play: Int32(quantapSOAPActionPlay)
        case .pause: Int32(quantapSOAPActionPause)
        case .stop: Int32(quantapSOAPActionStop)
        case .getTransportInfo: Int32(quantapSOAPActionGetTransportInfo)
        case .getPositionInfo: Int32(quantapSOAPActionGetPositionInfo)
        case .getDeviceCapabilities: Int32(quantapSOAPActionGetDeviceCapabilities)
        case .getTransportSettings: Int32(quantapSOAPActionGetTransportSettings)
        case .getMediaInfo: Int32(quantapSOAPActionGetMediaInfo)
        case .seek: Int32(quantapSOAPActionSeek)
        case .next: Int32(quantapSOAPActionNext)
        case .previous: Int32(quantapSOAPActionPrevious)
        case .setVolume: Int32(quantapSOAPActionSetVolume)
        case .getVolume: Int32(quantapSOAPActionGetVolume)
        case .setMute: Int32(quantapSOAPActionSetMute)
        case .getMute: Int32(quantapSOAPActionGetMute)
        case .other: Int32(quantapSOAPActionOther)
        }
    }

    fileprivate static func fromPolicy(_ code: Int32) -> UPnPSOAPAction {
        switch code {
        case Int32(quantapSOAPActionNone): .none
        case Int32(quantapSOAPActionGetProtocolInfo): .getProtocolInfo
        case Int32(quantapSOAPActionGetCurrentConnectionIDs): .getCurrentConnectionIDs
        case Int32(quantapSOAPActionGetCurrentConnectionInfo): .getCurrentConnectionInfo
        case Int32(quantapSOAPActionBrowse): .browse
        case Int32(quantapSOAPActionSearch): .search
        case Int32(quantapSOAPActionGetSearchCapabilities): .getSearchCapabilities
        case Int32(quantapSOAPActionGetSortCapabilities): .getSortCapabilities
        case Int32(quantapSOAPActionGetSystemUpdateID): .getSystemUpdateID
        case Int32(quantapSOAPActionSetAVTransportURI): .setAVTransportURI
        case Int32(quantapSOAPActionPlay): .play
        case Int32(quantapSOAPActionPause): .pause
        case Int32(quantapSOAPActionStop): .stop
        case Int32(quantapSOAPActionGetTransportInfo): .getTransportInfo
        case Int32(quantapSOAPActionGetPositionInfo): .getPositionInfo
        case Int32(quantapSOAPActionGetDeviceCapabilities): .getDeviceCapabilities
        case Int32(quantapSOAPActionGetTransportSettings): .getTransportSettings
        case Int32(quantapSOAPActionGetMediaInfo): .getMediaInfo
        case Int32(quantapSOAPActionSeek): .seek
        case Int32(quantapSOAPActionNext): .next
        case Int32(quantapSOAPActionPrevious): .previous
        case Int32(quantapSOAPActionSetVolume): .setVolume
        case Int32(quantapSOAPActionGetVolume): .getVolume
        case Int32(quantapSOAPActionSetMute): .setMute
        case Int32(quantapSOAPActionGetMute): .getMute
        default: .none
        }
    }
}
