import AppKit
@testable import Quantap
import SwiftUI
import Testing

@Suite(.serialized)
@MainActor
struct DashboardHostedUISmokeTests {
    private func withHostedView<V: View>(
        _ view: V,
        size: CGSize,
        _ verify: (NSHostingView<V>) throws -> Void
    ) throws {
        let host = NSHostingView(rootView: view)
        host.sizingOptions = []
        host.frame = NSRect(origin: .zero, size: size)
        let window = NSWindow(
            contentRect: NSRect(x: -20_000, y: -20_000, width: size.width, height: size.height),
            styleMask: [.borderless],
            backing: .buffered,
            defer: false
        )
        window.isReleasedWhenClosed = false
        window.contentView = host
        window.orderBack(nil)
        defer { window.close() }
        host.layoutSubtreeIfNeeded()
        RunLoop.main.run(until: Date().addingTimeInterval(0.02))
        host.frame = NSRect(origin: .zero, size: size)
        window.setContentSize(size)
        host.layoutSubtreeIfNeeded()
        #expect(host.bounds.width == size.width && host.bounds.height == size.height)
        if let rep = host.bitmapImageRepForCachingDisplay(in: host.bounds) {
            host.cacheDisplay(in: host.bounds, to: rep)
        }
        try verify(host)
    }

    private func hasNonFlatBitmap(in host: NSView) -> Bool {
        guard let rep = host.bitmapImageRepForCachingDisplay(in: host.bounds) else { return false }
        host.cacheDisplay(in: host.bounds, to: rep)
        guard let data = rep.bitmapData else { return false }
        let bpp = rep.bitsPerPixel / 8
        let width = rep.pixelsWide
        let height = rep.pixelsHigh
        guard bpp >= 3, width > 0, height > 0 else { return false }
        let r0 = data[0]
        let g0 = data[1]
        let b0 = data[2]
        let a0 = bpp >= 4 ? data[3] : 255
        for y in 0..<height {
            let row = y * rep.bytesPerRow
            for x in 0..<width {
                let offset = row + x * bpp
                if data[offset] != r0 || data[offset + 1] != g0 || data[offset + 2] != b0 {
                    return true
                }
                if bpp >= 4, data[offset + 3] != a0 {
                    return true
                }
            }
        }
        return false
    }

    @Test func dashboardRendersAcrossPreviewLayoutsAndSizes() throws {
        for layout in [StreamSession.PreviewLayout.idle, .streaming] {
            for size in [CGSize(width: 800, height: 600), CGSize(width: 1_280, height: 860)] {
                let session = StreamSession(preview: layout)
                try withHostedView(DashboardView(session: session), size: size) { host in
                    #expect(hasNonFlatBitmap(in: host))
                }
            }
        }
    }

    private func hostedBitmapData<V: View>(_ view: V, size: CGSize) throws -> Data {
        var pngData: Data?
        try withHostedView(view, size: size) { host in
            let rep = try #require(host.bitmapImageRepForCachingDisplay(in: host.bounds))
            host.cacheDisplay(in: host.bounds, to: rep)
            pngData = rep.representation(using: .png, properties: [:])
        }
        return try #require(pngData)
    }

    @Test func dashboardHeaderListenButtonReflectsSessionState() throws {
        let headerSize = CGSize(width: 1_100, height: 80)

        let idleReady = StreamSession(preview: .idle)
        #expect(idleReady.output.canStartTap)
        #expect(ListenButtonTitle.title(streaming: idleReady.isStreaming) == "Start")
        let readyPixels = try hostedBitmapData(DashboardHeader(session: idleReady), size: headerSize)

        let idleNoOutput = StreamSession(preview: .idle)
        idleNoOutput.devices.selectedMonitorID = 0
        #expect(!idleNoOutput.output.canStartTap)
        #expect(ListenButtonTitle.title(streaming: idleNoOutput.isStreaming) == "Start")
        let disabledPixels = try hostedBitmapData(DashboardHeader(session: idleNoOutput), size: headerSize)
        #expect(readyPixels != disabledPixels)

        let streaming = StreamSession(preview: .streaming)
        #expect(streaming.isStreaming)
        #expect(ListenButtonTitle.title(streaming: streaming.isStreaming) == "Stop")
        let streamingPixels = try hostedBitmapData(DashboardHeader(session: streaming), size: headerSize)
        #expect(streamingPixels != readyPixels)
    }

    @Test func dspSetupAndToneViewsRenderWithPsychoacousticAndAB() throws {
        let offSession = StreamSession(preview: .idle)
        offSession.dsp.isUpsamplingEnabled = false
        try withHostedView(DSPSetupView(session: offSession), size: CGSize(width: 780, height: 420)) { host in
            #expect(hasNonFlatBitmap(in: host))
        }
        try withHostedView(DSPToneSetupView(session: offSession), size: CGSize(width: 780, height: 420)) { host in
            #expect(hasNonFlatBitmap(in: host))
        }

        let onSession = StreamSession(preview: .streaming)
        onSession.dsp.isUpsamplingEnabled = true
        onSession.dsp.dspDither = .psychoacoustic
        onSession.dspAB.abArmed = true
        onSession.dspAB.dspABInterpSlot = .bypass
        try withHostedView(DSPSetupView(session: onSession), size: CGSize(width: 780, height: 520)) { host in
            #expect(hasNonFlatBitmap(in: host))
        }
        try withHostedView(DSPToneSetupView(session: onSession), size: CGSize(width: 780, height: 520)) { host in
            #expect(hasNonFlatBitmap(in: host))
        }
    }

    @Test func diagnosticsPanelRendersAcrossStates() throws {
        for layout in [StreamSession.PreviewLayout.idle, .streaming] {
            let session = StreamSession(preview: layout)
            try withHostedView(DiagnosticsPanel(session: session), size: CGSize(width: 780, height: 520)) { host in
                #expect(hasNonFlatBitmap(in: host))
            }
        }
    }

    struct MenuBarHostCase: Sendable, CustomTestStringConvertible {
        var label: String
        var layout: StreamSession.PreviewLayout
        var remote: Bool
        var monitor: Bool
        var localRenderer: Bool

        var testDescription: String {
            label
        }
    }

    private nonisolated static let menuBarHostCases: [MenuBarHostCase] = [
        MenuBarHostCase(label: "idle local DAC", layout: .idle, remote: false, monitor: true, localRenderer: false),
        MenuBarHostCase(label: "streaming local DAC", layout: .streaming, remote: false, monitor: true, localRenderer: false),
        MenuBarHostCase(label: "idle local renderer", layout: .idle, remote: false, monitor: true, localRenderer: true),
        MenuBarHostCase(label: "idle renderer only", layout: .idle, remote: true, monitor: false, localRenderer: false),
        MenuBarHostCase(label: "streaming renderer only", layout: .streaming, remote: true, monitor: false, localRenderer: false),
        MenuBarHostCase(label: "idle renderer and monitor", layout: .idle, remote: true, monitor: true, localRenderer: false),
        MenuBarHostCase(label: "streaming renderer and monitor", layout: .streaming, remote: true, monitor: true, localRenderer: false),
    ]

    @Test(arguments: menuBarHostCases)
    func menuBarPopoverRendersEachOutputTopology(_ topology: MenuBarHostCase) throws {
        let session = StreamSession(preview: topology.layout)
        if topology.localRenderer {
            session.lan.outputMode = .localRenderer
            session.lan.selectedRenderer = .localRenderer
        } else if topology.remote {
            session.lan.outputMode = .remoteRenderer
            session.lan.lanMonitorEnabled = topology.monitor
            if topology.monitor {
                session.devices.selectedMonitorID = 42
                session.devices.monitorOutputName = "KA3"
            } else {
                session.devices.selectedMonitorID = 0
            }
        }
        try withHostedView(
            MenuBarPopoverView(session: session, onOpenMainWindow: {}),
            size: CGSize(width: 348, height: 280)
        ) { host in
            #expect(hasNonFlatBitmap(in: host), "\(topology.label)")
        }
    }

    @Test func setupViewRendersAllTabs() throws {
        for tab in SetupSettingsTab.allCases {
            for size in [CGSize(width: 520, height: 520), CGSize(width: 720, height: 680)] {
                let session = StreamSession(preview: .idle)
                try withHostedView(SetupView(session: session, initialTab: tab), size: size) { host in
                    #expect(hasNonFlatBitmap(in: host))
                }
            }
        }
    }
}
