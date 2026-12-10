#!/usr/bin/env swift
// Composes a DMG volume icon: the system Removable disk with a smaller Quantap badge on top.
import AppKit
import Foundation

guard CommandLine.arguments.count == 3 else {
    fputs("usage: compose-release-volume-icon.swift badge.(icns|png) out.icns\n", stderr)
    exit(1)
}

let badgePath = CommandLine.arguments[1]
let outPath = CommandLine.arguments[2]

let diskCandidates = [
    "/System/Library/Extensions/IOStorageFamily.kext/Contents/Resources/Removable.icns",
    "/System/Library/CoreServices/CoreTypes.bundle/Contents/Resources/SidebarRemovableDisk.icns",
]
guard let diskPath = diskCandidates.first(where: { FileManager.default.fileExists(atPath: $0) }) else {
    fputs("missing system Removable disk icon\n", stderr)
    exit(2)
}

guard let diskImage = NSImage(contentsOfFile: diskPath),
      let badgeImage = NSImage(contentsOfFile: badgePath)
else {
    fputs("could not load disk or badge icon\n", stderr)
    exit(2)
}

let sizes: [(name: String, pixels: Int)] = [
    ("icon_16x16.png", 16),
    ("icon_16x16@2x.png", 32),
    ("icon_32x32.png", 32),
    ("icon_32x32@2x.png", 64),
    ("icon_128x128.png", 128),
    ("icon_128x128@2x.png", 256),
    ("icon_256x256.png", 256),
    ("icon_256x256@2x.png", 512),
    ("icon_512x512.png", 512),
    ("icon_512x512@2x.png", 1024),
]

let work = URL(fileURLWithPath: NSTemporaryDirectory())
    .appendingPathComponent("QuantapVolumeIcon-\(UUID().uuidString)", isDirectory: true)
let iconset = work.appendingPathComponent("Volume.iconset", isDirectory: true)
defer { try? FileManager.default.removeItem(at: work) }

do {
    try FileManager.default.createDirectory(at: iconset, withIntermediateDirectories: true)
} catch {
    fputs("could not create iconset: \(error)\n", stderr)
    exit(2)
}

func bitmap(_ pixels: Int) -> NSBitmapImageRep? {
    NSBitmapImageRep(
        bitmapDataPlanes: nil,
        pixelsWide: pixels,
        pixelsHigh: pixels,
        bitsPerSample: 8,
        samplesPerPixel: 4,
        hasAlpha: true,
        isPlanar: false,
        colorSpaceName: .deviceRGB,
        bytesPerRow: 0,
        bitsPerPixel: 0
    )
}

for entry in sizes {
    let pixels = entry.pixels
    guard let canvas = bitmap(pixels) else {
        fputs("failed to allocate \(entry.name)\n", stderr)
        exit(2)
    }
    canvas.size = NSSize(width: pixels, height: pixels)
    NSGraphicsContext.saveGraphicsState()
    guard let ctx = NSGraphicsContext(bitmapImageRep: canvas) else {
        NSGraphicsContext.restoreGraphicsState()
        fputs("failed to draw \(entry.name)\n", stderr)
        exit(2)
    }
    ctx.imageInterpolation = .high
    NSGraphicsContext.current = ctx

    NSColor.clear.setFill()
    NSRect(x: 0, y: 0, width: pixels, height: pixels).fill()

    diskImage.draw(
        in: NSRect(x: 0, y: 0, width: pixels, height: pixels),
        from: .zero,
        operation: .sourceOver,
        fraction: 1.0,
        respectFlipped: false,
        hints: [.interpolation: NSNumber(value: NSImageInterpolation.high.rawValue)]
    )

    let badgeSide = CGFloat(max(1, Int((Double(pixels) * 0.34).rounded())))
    let badgeX = (CGFloat(pixels) - badgeSide) / 2
    // AppKit y=0 is bottom; place badge on the silver face above the bezel light.
    let badgeY = CGFloat((Double(pixels) * 0.36).rounded())
    let badgeRect = NSRect(x: badgeX, y: badgeY, width: badgeSide, height: badgeSide)

    if pixels >= 64 {
        let shadow = NSShadow()
        shadow.shadowOffset = NSSize(width: max(1, pixels / 64), height: -max(1, pixels / 64))
        shadow.shadowBlurRadius = CGFloat(max(2, pixels / 32))
        shadow.shadowColor = NSColor(calibratedWhite: 0, alpha: 0.35)
        shadow.set()
    }

    badgeImage.draw(
        in: badgeRect,
        from: .zero,
        operation: .sourceOver,
        fraction: 1.0,
        respectFlipped: false,
        hints: [.interpolation: NSNumber(value: NSImageInterpolation.high.rawValue)]
    )

    NSGraphicsContext.restoreGraphicsState()

    guard let data = canvas.representation(using: .png, properties: [:]) else {
        fputs("failed to encode \(entry.name)\n", stderr)
        exit(2)
    }
    do {
        try data.write(to: iconset.appendingPathComponent(entry.name))
    } catch {
        fputs("failed to write \(entry.name): \(error)\n", stderr)
        exit(2)
    }
}

let outURL = URL(fileURLWithPath: outPath)
try? FileManager.default.removeItem(at: outURL)
let iconutil = Process()
iconutil.executableURL = URL(fileURLWithPath: "/usr/bin/iconutil")
iconutil.arguments = ["-c", "icns", iconset.path, "-o", outPath]
do {
    try iconutil.run()
    iconutil.waitUntilExit()
} catch {
    fputs("iconutil failed: \(error)\n", stderr)
    exit(2)
}
guard iconutil.terminationStatus == 0, FileManager.default.fileExists(atPath: outPath) else {
    fputs("iconutil did not write \(outPath)\n", stderr)
    exit(2)
}
