import AppKit
import SwiftUI

final class InfoHoverPanel: NSPanel {
    private let chrome = NSVisualEffectView()
    private let titleField = NSTextField(labelWithString: "")
    private let bodyField = NSTextField(wrappingLabelWithString: "")

    override var canBecomeKey: Bool {
        false
    }

    override var canBecomeMain: Bool {
        false
    }

    init() {
        super.init(
            contentRect: NSRect(x: 0, y: 0, width: 160, height: 40),
            styleMask: [.borderless, .nonactivatingPanel],
            backing: .buffered,
            defer: true
        )
        isOpaque = false
        backgroundColor = .clear
        hasShadow = true
        level = .floating
        isFloatingPanel = true
        becomesKeyOnlyIfNeeded = false
        hidesOnDeactivate = true
        ignoresMouseEvents = true
        animationBehavior = .none
        collectionBehavior = [.transient, .ignoresCycle, .fullScreenAuxiliary]

        chrome.material = .popover
        chrome.state = .active
        chrome.blendingMode = .behindWindow
        chrome.wantsLayer = true
        chrome.layer?.cornerRadius = 8
        chrome.layer?.masksToBounds = true
        chrome.layer?.borderWidth = 1
        chrome.layer?.borderColor = NSColor.separatorColor.withAlphaComponent(0.5).cgColor
        contentView = chrome

        configure(titleField, font: .systemFont(ofSize: 11, weight: .semibold), color: .secondaryLabelColor)
        configure(bodyField, font: .systemFont(ofSize: 12, weight: .regular), color: .labelColor)
        titleField.maximumNumberOfLines = 2
        bodyField.maximumNumberOfLines = 0
        chrome.addSubview(titleField)
        chrome.addSubview(bodyField)
    }

    func apply(title: String?, text: String) {
        let nextTitle = title ?? ""
        let maxText = InfoHover.maxWidth - 24
        let body = InfoHoverText.balance(text, width: maxText, font: bodyField.font ?? .systemFont(ofSize: 12))
        if nextTitle == titleField.stringValue, body == bodyField.stringValue, isVisible {
            return
        }
        let hasTitle = !nextTitle.isEmpty
        titleField.stringValue = nextTitle
        titleField.isHidden = !hasTitle
        bodyField.stringValue = body
        titleField.preferredMaxLayoutWidth = maxText
        bodyField.preferredMaxLayoutWidth = maxText
        let titleSize = hasTitle
            ? titleField.sizeThatFits(NSSize(width: maxText, height: 80))
            : .zero
        let bodySize = bodyField.sizeThatFits(NSSize(width: maxText, height: 2_000))
        let innerW = min(maxText, max(titleSize.width, bodySize.width, 96))
        let gap: CGFloat = hasTitle ? 3 : 0
        let width = innerW + 24
        let height = 10 + titleSize.height + gap + bodySize.height + 10
        bodyField.frame = NSRect(x: 12, y: 10, width: innerW, height: bodySize.height)
        if hasTitle {
            titleField.frame = NSRect(
                x: 12,
                y: 10 + bodySize.height + gap,
                width: innerW,
                height: titleSize.height
            )
        }
        chrome.frame = NSRect(x: 0, y: 0, width: width, height: height)
        setContentSize(NSSize(width: width, height: height))
        chrome.layer?.borderColor = NSColor.separatorColor.withAlphaComponent(0.5).cgColor
    }

    func place(from view: NSView) {
        guard let window = view.window else { return }
        level = NSWindow.Level(rawValue: max(NSWindow.Level.floating.rawValue, window.level.rawValue + 1))
        window.effectiveAppearance.performAsCurrentDrawingAppearance {
            chrome.layer?.borderColor = NSColor.separatorColor.withAlphaComponent(0.5).cgColor
        }
        let viewRect = window.convertToScreen(view.convert(view.bounds, to: nil))
        let size = frame.size
        let screen = window.screen?.visibleFrame ?? NSScreen.main?.visibleFrame ?? viewRect
        let anchorX: CGFloat = if viewRect.width > size.width {
            min(max(NSEvent.mouseLocation.x - size.width * 0.25, viewRect.minX), viewRect.maxX - size.width)
        } else {
            viewRect.minX
        }
        var origin = NSPoint(x: anchorX, y: viewRect.minY - size.height - 6)
        if origin.y < screen.minY {
            origin.y = viewRect.maxY + 6
        }
        origin.x = min(max(origin.x, screen.minX + 4), screen.maxX - size.width - 4)
        origin.y = min(max(origin.y, screen.minY + 4), screen.maxY - size.height - 4)
        setFrameOrigin(origin)
    }

    private func configure(_ field: NSTextField, font: NSFont, color: NSColor) {
        field.font = font
        field.textColor = color
        field.drawsBackground = false
        field.isBezeled = false
        field.isEditable = false
        field.isSelectable = false
        field.lineBreakMode = .byWordWrapping
        field.usesSingleLineMode = false
    }
}

enum InfoHoverText {
    /// Remainder shorter than this is “near the end” of the line.
    static let orphanRemainder: CGFloat = 72

    static func balance(_ text: String, width: CGFloat, font: NSFont) -> String {
        guard width > 1 else { return text }
        return text
            .components(separatedBy: "\n")
            .map { balanceParagraph($0, width: width, font: font) }
            .joined(separator: "\n")
    }

    private static func balanceParagraph(_ paragraph: String, width: CGFloat, font: NSFont) -> String {
        let parts = sentences(in: paragraph)
        guard parts.count > 1 else { return paragraph }
        var lines: [String] = []
        var line = ""
        for sentence in parts {
            if line.isEmpty {
                line = place(sentence, onto: &lines, width: width, font: font)
                continue
            }
            let gap = width - measure(line + " ", font: font)
            let leading = prefixWidth(of: sentence, limit: max(0, gap), font: font)
            let whole = measure(sentence, font: font)
            if whole <= gap {
                line += " " + sentence
            } else if leading < orphanRemainder {
                lines.append(line)
                line = place(sentence, onto: &lines, width: width, font: font)
            } else {
                line = place(sentence, onto: &lines, width: width, font: font, continuing: line)
            }
        }
        if !line.isEmpty { lines.append(line) }
        return lines.joined(separator: "\n")
    }

    private static func place(
        _ sentence: String,
        onto lines: inout [String],
        width: CGFloat,
        font: NSFont,
        continuing: String = ""
    ) -> String {
        var line = continuing
        for word in sentence.split(separator: " ", omittingEmptySubsequences: true).map(String.init) {
            let next = line.isEmpty ? word : line + " " + word
            if measure(next, font: font) <= width || line.isEmpty {
                line = next
            } else {
                lines.append(line)
                line = word
            }
        }
        return line
    }

    private static func prefixWidth(of sentence: String, limit: CGFloat, font: NSFont) -> CGFloat {
        var fitted = ""
        var used: CGFloat = 0
        for word in sentence.split(separator: " ", omittingEmptySubsequences: true) {
            let next = fitted.isEmpty ? String(word) : fitted + " " + word
            let width = measure(next, font: font)
            if width > limit { break }
            fitted = next
            used = width
        }
        return used
    }

    private static func sentences(in paragraph: String) -> [String] {
        var parts: [String] = []
        var current = ""
        let chars = Array(paragraph)
        var index = 0
        while index < chars.count {
            let ch = chars[index]
            current.append(ch)
            if ".!?".contains(ch), !isAbbreviation(current) {
                let next = index + 1
                if next < chars.count, chars[next] == " " {
                    let after = next + 1 < chars.count ? chars[next + 1] : " "
                    if after.isUppercase || after.isNumber {
                        parts.append(current.trimmingCharacters(in: .whitespaces))
                        current = ""
                        index = next + 1
                        continue
                    }
                }
            }
            index += 1
        }
        let tail = current.trimmingCharacters(in: .whitespaces)
        if !tail.isEmpty { parts.append(tail) }
        return parts
    }

    private static func isAbbreviation(_ sentence: String) -> Bool {
        let word = sentence.split(separator: " ").last.map(String.init) ?? sentence
        let stem = word.trimmingCharacters(in: CharacterSet(charactersIn: ".!?"))
        let lower = stem.lowercased()
        if ["e.g", "i.e", "vs", "mr", "mrs", "dr"].contains(lower) { return true }
        return stem.count == 1
    }

    private static func measure(_ text: String, font: NSFont) -> CGFloat {
        (text as NSString).size(withAttributes: [.font: font]).width
    }
}
