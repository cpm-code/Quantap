import AppKit
import Foundation
import SwiftUI
import UniformTypeIdentifiers

extension DSPToneSetupView {
    var presetsMenu: some View {
        Menu {
            QuantapPresetMenuItems(
                factory: DSPToneUserConfig.factory,
                user: session.dsp.dspToneUserConfigs,
                matchedID: session.dsp.matchedDSPToneUserConfig?.id,
                onSelect: { config in
                    session.applyDSPToneUserConfig(config)
                    selectedBand = config.curve.bands.firstIndex(where: \.shapes) ?? 0
                },
                onSave: {
                    if let matched = session.dsp.matchedDSPToneUserConfig,
                       !DSPToneUserConfig.isFactoryName(matched.name) {
                        saveName = matched.name
                    } else {
                        saveName = ""
                    }
                    showSave = true
                },
                onDelete: { session.deleteDSPToneUserConfig($0) },
                extraItems: {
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
                }
            )
        } label: {
            Text(session.dsp.matchedDSPToneUserConfig?.menuDisplayLabel ?? loc("Curves"))
        }
        .buttonStyle(.bordered)
        .disabled(!BitExactChrome.dspControlsLive(
            dspOn: session.dsp.isUpsamplingEnabled,
            diagnosticHold: session.diagnostics.bitExactDiagnosticActive
        ))
        .infoHover(
            loc("Built-in curves, your saved presets, and AutoEq / REW / Equalizer APO imports."),
            title: loc("Curves")
        )
    }

    @MainActor
    private enum ToneBandsPeakCache {
        private static var curve: DSPToneCurve?
        private static var sampleRate: Double = 0
        private static var minHz: Double = 0
        private static var maxHz: Double = 0
        private static var peakDb: Double = 0

        static func peak(curve: DSPToneCurve, sampleRate: Double, minHz: Double, maxHz: Double) -> Double {
            if self.curve == curve, self.sampleRate == sampleRate, self.minHz == minHz, self.maxHz == maxHz {
                return peakDb
            }
            let db = DSPToneResponse.peakMagnitude(curve, sampleRate: sampleRate, minHz: minHz, maxHz: maxHz).db
            self.curve = curve
            self.sampleRate = sampleRate
            self.minHz = minHz
            self.maxHz = maxHz
            peakDb = db
            return db
        }
    }

    var bandsPeakCaption: String? {
        var bandsOnly = session.dsp.dspTone
        bandsOnly.trimDb = 0
        guard bandsOnly.isShaping else { return nil }
        let peakDb = ToneBandsPeakCache.peak(
            curve: bandsOnly,
            sampleRate: session.dsp.toneSampleRate,
            minHz: DSPToneBand.minHz,
            maxHz: max(DSPToneBand.minHz + 1, session.dsp.toneNyquist)
        )
        guard abs(peakDb) >= 0.15 else { return nil }
        if session.dsp.dspTone.usesConvolution {
            return String(format: "IR %+.1f dB", peakDb)
        }
        if session.dsp.dspTone.usesGraphicEQ {
            return String(format: "curve %+.1f dB", peakDb)
        }
        return String(format: "bands %+.1f dB", peakDb)
    }

    var flattenHelp: String {
        if session.dsp.dspTone.usesConvolution {
            return loc("Clears the imported IR and returns to the default PEQ grid.")
        }
        return loc("Resets all band gains to 0 dB (and switches Graphic EQ back to the 10-band parametric editor).")
    }

    func handleToneImportResult(_ result: SessionDSPModel.ToneImportOutcome, defaultBand: Int) {
        switch result {
        case .applied(let caption, let note):
            selectedBand = defaultBand
            if note {
                importNoteMessage = caption
                importNote = true
            }
        case .failed(let message):
            importFailMessage = message
            importFailed = true
        }
    }

    func applyImportedTone(_ text: String?) {
        guard let text else {
            importFailMessage = loc("Nothing to import.")
            importFailed = true
            return
        }
        let result = session.applyImportedTone(text)
        let defaultBand = session.dsp.dspTone.usesGraphicEQ
            ? 0
            : (session.dsp.dspTone.bands.firstIndex(where: \.shapes) ?? 0)
        handleToneImportResult(result, defaultBand: defaultBand)
    }

    func importToneFile() {
        QuantapFilePanel.openFile(
            allowedContentTypes: [
                .plainText,
                .utf8PlainText,
                .json,
                UTType(filenameExtension: "req") ?? .plainText,
            ],
            message: loc("AutoEq ParametricEQ.txt or FixedBandEQ.txt, GraphicEQ.txt, REW filter text, .req, or Quantap JSON.")
        ) { url in
            session.teardownBag.replaceDetachedTask(
                forKey: "importTone",
                work: { try? String(contentsOf: url, encoding: .utf8) },
                onComplete: { text in applyImportedTone(text) }
            )
        }
    }

    func importIRFile() {
        QuantapFilePanel.openFile(
            allowedContentTypes: [.wav, .aiff, UTType(filenameExtension: "flac") ?? .audio],
            message: loc("Impulse response WAV, AIFF, or FLAC. Replaces the Live Curve (exclusive with PEQ / OPRA / GraphicEQ).")
        ) { url in
            session.teardownBag.replaceDetachedTask(
                forKey: "importIR",
                work: { DSPConvolutionImport.importFile(at: url) },
                onCancelled: { imported in
                    if case .success(let result) = imported {
                        session.releaseConvolutionIfOrphaned(id: result.meta.id)
                    }
                },
                onComplete: { imported in
                    handleToneImportResult(session.applyImportedIRResult(imported), defaultBand: 0)
                }
            )
        }
    }

    func pasteTone() {
        applyImportedTone(NSPasteboard.general.string(forType: .string))
    }

    func copyToneAPO() {
        QuantapPasteboard.copy(session.exportToneAPO())
    }

    func exportToneFile() {
        QuantapFilePanel.saveFile(
            name: "ParametricEQ.txt",
            allowedContentTypes: [.plainText, .json]
        ) { url in
            let curve = session.dsp.dspTone
            let apo = session.exportToneAPO()
            let isJSON = url.pathExtension.lowercased() == "json"
            Task { @MainActor in
                let wrote = await runDetachedCancellable(priority: .userInitiated) {
                    if isJSON {
                        guard let data = DSPToneUserConfig.encodeCurve(curve) else { return false }
                        do {
                            try data.write(to: url, options: .atomic)
                            return true
                        } catch {
                            return false
                        }
                    }
                    do {
                        try apo.write(to: url, atomically: true, encoding: .utf8)
                        return true
                    } catch {
                        return false
                    }
                }
                if !wrote {
                    exportFailMessage = DSPToneSetupCopy.exportWriteFailed(fileName: url.lastPathComponent)
                    exportFailed = true
                }
            }
        }
    }
}
