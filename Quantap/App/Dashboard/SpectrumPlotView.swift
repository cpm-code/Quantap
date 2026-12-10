import AppKit
import SwiftUI

struct SpectrumPlotView: NSViewRepresentable {
    var store: SpectrumStore
    var mode: SpectrumMode
    var tall: Bool
    var role: SpectrumPlotRole = .spectrum
    var kernel: SpectrumKernelChrome = .off
    var onLockRange: ((Double, Double) -> Void)?
    var onResetZoom: (() -> Void)?
    @Environment(\.dashboardPanelExpanded) private var panelExpanded

    func makeNSView(context: Context) -> SpectrumPlotNSView {
        let view = SpectrumPlotNSView()
        view.store = store
        view.mode = mode
        view.tall = tall
        view.role = role
        view.kernel = kernel
        view.onLockRange = onLockRange
        view.onResetZoom = onResetZoom
        view.panelExpanded = panelExpanded
        return view
    }

    func updateNSView(_ view: SpectrumPlotNSView, context: Context) {
        let chromeChanged =
            view.mode != mode || view.tall != tall || view.role != role || view.kernel != kernel
        view.store = store
        view.mode = mode
        view.tall = tall
        view.role = role
        view.kernel = kernel
        view.onLockRange = onLockRange
        view.onResetZoom = onResetZoom
        view.panelExpanded = panelExpanded
        if chromeChanged {
            view.needsDisplay = true
            view.invalidateIntrinsicContentSize()
            view.refreshBitFloorOverlay(gridBits: view.frameSnapshotBits)
            view.scheduleMetalTrace(force: true)
        }
    }
}

enum SpectrumPlotRole: Equatable {
    case spectrum
    case delta
}
