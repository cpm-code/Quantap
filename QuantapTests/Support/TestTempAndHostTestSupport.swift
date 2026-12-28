import AppKit
import Foundation
import SwiftUI
import Testing

func withTempDirectory<T>(
    prefix: String = "quantap-test-",
    _ body: (URL) throws -> T
) throws -> T {
    let dir = FileManager.default.temporaryDirectory
        .appendingPathComponent("\(prefix)\(UUID().uuidString)", isDirectory: true)
    try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
    defer { try? FileManager.default.removeItem(at: dir) }
    return try body(dir)
}

@MainActor
func withHostedView<V: View>(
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
