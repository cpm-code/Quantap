import AppKit
import QuartzCore
import SwiftUI

final class MeterChromeView: NSView {
    var title = "Source"
    var barLeft: CGFloat = 0
    var barWidth: CGFloat = 0
    var showsTitle = true
    var compact = false

    override var isFlipped: Bool {
        true
    }

    override var isOpaque: Bool {
        false
    }

    override func draw(_ dirtyRect: NSRect) {
        let labelWidth = LevelMeterScale.labelWidth
        if showsTitle {
            drawText(title, in: CGRect(x: 0, y: 0, width: bounds.width, height: 14), size: 11, weight: .semibold, color: .secondaryLabelColor)
        }
        let scaleY: CGFloat = showsTitle ? 18 : 2
        let scaleRect = CGRect(x: barLeft, y: scaleY, width: barWidth, height: 14)
        drawScale(in: scaleRect)
        drawZoomChoices()
        drawText(
            "\(LevelMeterPresetChoice.preset.caption) ▾",
            in: scaleCaptionRect,
            size: compact ? 9 : 10,
            weight: .semibold,
            color: .secondaryLabelColor,
            align: .right
        )
        var y: CGFloat = showsTitle ? 34 : 18
        let labelX = max(0, barLeft - labelWidth - (compact ? LevelMeterScale.compactSpacing : LevelMeterScale.spacing))
        drawText("L", in: CGRect(x: labelX, y: y - 1, width: labelWidth, height: 12), size: 11, weight: .regular, color: .labelColor)
        drawTrack(CGRect(x: barLeft, y: y + 1, width: barWidth, height: 8))
        y += 14
        drawText("R", in: CGRect(x: labelX, y: y - 1, width: labelWidth, height: 12), size: 11, weight: .regular, color: .labelColor)
        drawTrack(CGRect(x: barLeft, y: y + 1, width: barWidth, height: 8))
    }

    private func drawTrack(_ rect: CGRect) {
        let path = NSBezierPath(roundedRect: rect, xRadius: 4, yRadius: 4)
        NSColor.labelColor.withAlphaComponent(0.08).setFill()
        path.fill()
        NSGraphicsContext.current?.cgContext.saveGState()
        path.addClip()
        let window = LevelMeterZoom.window
        for mark in window.marks {
            let x = rect.minX + LevelMeterScale.x(
                db: mark,
                width: rect.width,
                floor: window.floor,
                ceiling: window.ceiling
            )
            let tick = mark == -96
                ? NSColor.systemCyan.withAlphaComponent(0.85)
                : NSColor.labelColor.withAlphaComponent(mark == window.ceiling ? 0.28 : 0.12)
            tick.setFill()
            NSBezierPath(rect: CGRect(x: x, y: rect.minY, width: 1, height: rect.height)).fill()
        }
        NSGraphicsContext.current?.restoreGraphicsState()
    }

    private func zoomButtonRect(_ span: LevelMeterZoomSpan) -> CGRect {
        let index = CGFloat(LevelMeterZoomSpan.choices.firstIndex(of: span) ?? 0)
        let width = LevelMeterScale.zoomChoiceWidth
        return CGRect(x: index * width, y: showsTitle ? 18 : 2, width: width, height: 14)
    }

    private var scaleCaptionRect: CGRect {
        let valueWidth = compact ? LevelMeterScale.compactValueWidth : LevelMeterScale.valueWidth
        let spacing = compact ? LevelMeterScale.compactSpacing : LevelMeterScale.spacing
        let scaleY: CGFloat = showsTitle ? 18 : 2
        return CGRect(x: barLeft + barWidth + spacing, y: scaleY, width: valueWidth, height: 14)
    }

    override func resetCursorRects() {
        super.resetCursorRects()
        for span in LevelMeterZoomSpan.choices {
            addCursorRect(zoomButtonRect(span), cursor: .pointingHand)
        }
        addCursorRect(scaleCaptionRect, cursor: .pointingHand)
    }

    override func mouseDown(with event: NSEvent) {
        let point = convert(event.locationInWindow, from: nil)
        for span in LevelMeterZoomSpan.choices where zoomButtonRect(span).contains(point) {
            LevelMeterZoom.select(span)
            return
        }
        if scaleCaptionRect.contains(point) {
            presentScaleMenu(with: event)
            return
        }
        super.mouseDown(with: event)
    }

    private func presentScaleMenu(with event: NSEvent) {
        let menu = NSMenu()
        let header = NSMenuItem(title: "True peak on this scale", action: nil, keyEquivalent: "")
        header.isEnabled = false
        menu.addItem(header)
        menu.addItem(.separator())
        for preset in MeterScalePreset.allCases {
            let item = NSMenuItem(title: preset.menuTitle, action: #selector(pickScale(_:)), keyEquivalent: "")
            item.target = self
            item.state = preset == LevelMeterPresetChoice.preset ? .on : .off
            item.representedObject = NSNumber(value: preset.rawValue)
            menu.addItem(item)
        }
        NSMenu.popUpContextMenu(menu, with: event, for: self)
    }

    @objc private func pickScale(_ sender: NSMenuItem) {
        guard let raw = (sender.representedObject as? NSNumber)?.int32Value,
              let preset = MeterScalePreset(rawValue: raw)
        else { return }
        LevelMeterPresetChoice.select(preset)
    }

    private func drawZoomChoices() {
        for span in LevelMeterZoomSpan.choices {
            let rect = zoomButtonRect(span)
            let active = LevelMeterZoom.span == span
            if active {
                NSColor.controlAccentColor.withAlphaComponent(0.14).setFill()
                NSBezierPath(roundedRect: rect.insetBy(dx: 1, dy: 1), xRadius: 3, yRadius: 3).fill()
            }
            drawText(
                span.label,
                in: rect,
                size: 9,
                weight: .semibold,
                color: active ? .controlAccentColor : .labelColor,
                align: .center
            )
        }
    }

    private func drawScale(in rect: CGRect) {
        guard let context = NSGraphicsContext.current?.cgContext else { return }
        let resolved = LevelMeterZoom.resolved
        let window = resolved.window
        let labelled = resolved.sortedLabeled
        var placed: [CGRect] = []
        for mark in window.marks {
            let x = rect.minX + LevelMeterScale.x(
                db: mark,
                width: rect.width,
                floor: window.floor,
                ceiling: window.ceiling
            )
            let showsLabel = window.labelled.contains(mark)
            let stroke = mark == -96
                ? NSColor.systemCyan.withAlphaComponent(0.9)
                : NSColor.labelColor.withAlphaComponent(mark == window.ceiling ? 0.35 : 0.18)
            context.setStrokeColor(stroke.cgColor)
            context.setLineWidth(1)
            context.move(to: CGPoint(x: x, y: rect.minY + (showsLabel ? 0 : 6)))
            context.addLine(to: CGPoint(x: x, y: rect.maxY))
            context.strokePath()
        }
        for mark in resolved.drawOrder {
            let x = rect.minX + LevelMeterScale.x(
                db: mark,
                width: rect.width,
                floor: window.floor,
                ceiling: window.ceiling
            )
            let width = resolved.tickWidths[mark] ?? 16
            guard let slot = tickSlot(mark, boxWidth: width, tickX: x, in: rect, labelled: labelled, placed: placed) else { continue }
            placed.append(slot)
            drawText(LevelMeterScale.tickLabel(mark), in: slot, size: 9, weight: .medium, color: .secondaryLabelColor, align: .center)
        }
    }

    private func tickSlot(
        _ mark: Double,
        boxWidth box: CGFloat,
        tickX: CGFloat,
        in rect: CGRect,
        labelled: [Double],
        placed: [CGRect]
    ) -> CGRect? {
        guard box <= rect.width else { return nil }
        let lx: CGFloat
        if mark == labelled.first {
            lx = rect.minX
        } else if mark == labelled.last {
            lx = rect.maxX - box
        } else {
            let centered = tickX - box / 2
            guard centered >= rect.minX, centered + box <= rect.maxX else { return nil }
            lx = centered
        }
        let slot = CGRect(x: lx, y: rect.minY, width: box, height: 12)
        if placed.contains(where: { $0.maxX + 2 > slot.minX && slot.maxX + 2 > $0.minX }) {
            return nil
        }
        return slot
    }

    private func drawText(
        _ text: String,
        in rect: CGRect,
        size: CGFloat,
        weight: NSFont.Weight,
        color: NSColor,
        align: NSTextAlignment = .left
    ) {
        PlotNSLabel.draw(text, in: rect, size: size, weight: weight, color: color, align: align)
    }
}
