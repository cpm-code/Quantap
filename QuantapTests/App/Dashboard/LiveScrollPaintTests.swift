import AppKit
import os
@testable import Quantap
import SwiftUI
import XCTest

@MainActor
final class LiveScrollPaintTests: XCTestCase {
    func testAudioEventsDoNotLayoutTheWindow() {
        let health = OSAllocatedUnfairLock(initialState: 0)
        let dsp = OSAllocatedUnfairLock(initialState: 0)
        let diag = OSAllocatedUnfairLock(initialState: 0)
        QuantapLog.onHealthMessage = { _ in health.withLock { $0 += 1 } }
        QuantapLog.onDSPMessage = { _ in dsp.withLock { $0 += 1 } }
        TapProbeLog.shared.onDiagLine = { _, _ in diag.withLock { $0 += 1 } }
        defer {
            QuantapLog.onHealthMessage = nil
            QuantapLog.onDSPMessage = nil
            TapProbeLog.shared.onDiagLine = nil
        }
        let session = StreamSession(preview: .idle)
        defer {
            session.http.stop()
            session.isStreaming = false
        }
        QuantapLog.onHealthMessage?("health")
        QuantapLog.onDSPMessage?("dsp")
        TapProbeLog.shared.onDiagLine?("file", "ui")
        XCTAssertEqual(health.withLock { $0 }, 1)
        XCTAssertEqual(dsp.withLock { $0 }, 1)
        XCTAssertEqual(diag.withLock { $0 }, 1)

        XCTAssertTrue(LiveScroll.allowsPaint)
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 120, height: 40),
            styleMask: [.borderless],
            backing: .buffered,
            defer: false
        )
        let tick = LiveTickTextNSView(frame: NSRect(x: 0, y: 0, width: 120, height: 40))
        tick.lines = 2
        let height = tick.intrinsicContentSize.height
        tick.text = { "44.1 kHz" }
        window.contentView = tick
        tick.paint()
        XCTAssertEqual(tick.intrinsicContentSize.height, height)
        let field = tick.subviews.compactMap { $0 as? NSTextField }.first
        XCTAssertEqual(field?.stringValue, "44.1 kHz")
        tick.text = { "96 kHz long enough to want a new height if the string drove layout" }
        tick.paint()
        XCTAssertEqual(tick.intrinsicContentSize.height, height)
        XCTAssertEqual(field?.stringValue, "96 kHz long enough to want a new height if the string drove layout")
        let offscreen = LiveTickTextNSView(frame: .zero)
        offscreen.text = { "hidden" }
        offscreen.paint()
        XCTAssertNotEqual(offscreen.subviews.compactMap { $0 as? NSTextField }.first?.stringValue, "hidden")

        let host = NSHostingView(rootView: Text("Quantap"))
        host.sizingOptions = [.minSize, .maxSize, .intrinsicContentSize]
        host.dropMinMaxSizing()
        XCTAssertFalse(host.sizingOptions.contains(.minSize))
        XCTAssertFalse(host.sizingOptions.contains(.maxSize))
        XCTAssertTrue(host.sizingOptions.contains(.intrinsicContentSize))
    }
}
