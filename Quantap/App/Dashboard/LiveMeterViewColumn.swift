import AppKit
import QuartzCore

final class MeterValueLabel: CATextLayer {
    private var lastBucket: Int?
    private var lastText = ""
    private var isHot = false
    private var lastScale: CGFloat = 0
    private var lastDarkAppearance: Bool?

    var stringValue: String {
        get { (string as? String) ?? "" }
        set {
            if lastText != newValue {
                lastText = newValue
                string = newValue
            }
        }
    }

    override init() {
        super.init()
        configure()
    }

    override init(layer: Any) {
        super.init(layer: layer)
        if let other = layer as? MeterValueLabel {
            lastBucket = other.lastBucket
            lastText = other.lastText
            isHot = other.isHot
            lastScale = other.lastScale
            lastDarkAppearance = other.lastDarkAppearance
        }
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        configure()
    }

    private func configure() {
        actions = [
            "contents": NSNull(),
            "string": NSNull(),
            "foregroundColor": NSNull(),
            "bounds": NSNull(),
            "position": NSNull(),
        ]
        font = NSFont.monospacedSystemFont(ofSize: 10, weight: .regular)
        fontSize = 10
        alignmentMode = .right
        isWrapped = false
        truncationMode = .none
        string = "−∞"
        lastBucket = VUMeterGPUMesh.meterLabelBucket(-.infinity)
        lastText = "−∞"
        applyAppearance(scale: 2, appearance: nil)
    }

    func applyAppearance(scale: CGFloat, appearance: NSAppearance?) {
        let resolvedScale = scale > 0 ? scale : 2
        let isDark = appearance?.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua
        let scaleChanged = resolvedScale != lastScale
        let appearanceChanged = lastDarkAppearance != isDark
        guard scaleChanged || appearanceChanged else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        if scaleChanged {
            lastScale = resolvedScale
            contentsScale = resolvedScale
        }
        if appearanceChanged {
            lastDarkAppearance = isDark
            foregroundColor = resolvedColor(hot: isHot, appearance: appearance)
        }
        CATransaction.commit()
    }

    private func resolvedColor(hot: Bool, appearance: NSAppearance?) -> CGColor {
        let color: NSColor = hot ? .systemRed : .secondaryLabelColor
        guard let appearance else { return color.cgColor }
        var resolved = color.cgColor
        appearance.performAsCurrentDrawingAppearance {
            resolved = color.cgColor
        }
        return resolved
    }

    func setLevel(_ level: Float, appearance: NSAppearance? = nil) {
        let db = LevelMeterScale.db(from: level)
        let bucket = VUMeterGPUMesh.meterLabelBucket(db)
        guard bucket != lastBucket else { return }
        lastBucket = bucket
        let text = LevelMeterScale.label(db)
        let hot = db > -1 && db.isFinite
        let textChanged = text != lastText
        let hotChanged = hot != isHot
        guard textChanged || hotChanged else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        if textChanged {
            lastText = text
            string = text
        }
        if hotChanged {
            isHot = hot
            foregroundColor = resolvedColor(hot: hot, appearance: appearance)
        }
        CATransaction.commit()
    }
}

final class MeterColumnView: NSView {
    let chrome = MeterChromeView()
    private var trackL = CGRect.zero
    private var trackR = CGRect.zero
    let valueL = MeterValueLabel()
    let valueR = MeterValueLabel()
    private let bars = VUMeterMetalPresenter()
    private let barHost = MetalLayerHostView()
    private var paintedLeft: Float = -1
    private var paintedRight: Float = -1
    private var paintedHoldLeft: Float = -1
    private var paintedHoldRight: Float = -1
    private var lastLayoutBounds = CGSize.zero
    private var lastLayoutScale: CGFloat = 0
    private var lastShowsTitle = true
    private var lastCompact = false
    var showsTitle = true {
        didSet {
            guard showsTitle != oldValue else { return }
            chrome.showsTitle = showsTitle
            needsLayout = true
        }
    }

    var compact = false {
        didSet {
            guard compact != oldValue else { return }
            chrome.compact = compact
            needsLayout = true
        }
    }

    override var isFlipped: Bool {
        true
    }

    init(title: String) {
        super.init(frame: .zero)
        chrome.title = title
        chrome.showsTitle = showsTitle
        chrome.compact = compact
        wantsLayer = true
        addSubview(chrome)
        NotificationCenter.default.addObserver(
            self,
            selector: #selector(meterZoomDidChange),
            name: LevelMeterZoom.didChange,
            object: nil
        )
        NotificationCenter.default.addObserver(
            self,
            selector: #selector(meterZoomDidChange),
            name: LevelMeterPresetChoice.didChange,
            object: nil
        )
        chrome.toolTip = LevelMeterPresetChoice.preset.help + " Click the scale name to change. 12 and 24 zoom the loud end."
        addSubview(barHost)
        layer?.addSublayer(valueL)
        layer?.addSublayer(valueR)
    }

    required init?(coder: NSCoder) {
        nil
    }

    deinit {
        NotificationCenter.default.removeObserver(self)
    }

    @objc private func meterZoomDidChange() {
        chrome.toolTip = LevelMeterPresetChoice.preset.help + " Click the scale name to change. 12 and 24 zoom the loud end."
        chrome.needsDisplay = true
        guard paintedLeft >= 0 else { return }
        setLevels(left: paintedLeft, right: paintedRight, holdLeft: paintedHoldLeft, holdRight: paintedHoldRight)
    }

    override func layout() {
        super.layout()
        let scale = barHost.resolvedBackingScale
        let geometryChanged = bounds.size != lastLayoutBounds
            || scale != lastLayoutScale
            || showsTitle != lastShowsTitle
            || compact != lastCompact
        lastLayoutBounds = bounds.size
        lastLayoutScale = scale
        lastShowsTitle = showsTitle
        lastCompact = compact
        let labelWidth = LevelMeterScale.labelWidth
        let valueWidth = compact ? LevelMeterScale.compactValueWidth : LevelMeterScale.valueWidth
        let spacing = compact ? LevelMeterScale.compactSpacing : LevelMeterScale.spacing
        chrome.frame = bounds
        chrome.barLeft = max(labelWidth + spacing, LevelMeterScale.zoomLead)
        chrome.barWidth = max(8, bounds.width - chrome.barLeft - valueWidth - spacing)
        let yL: CGFloat = showsTitle ? 34 : 18
        let rightX = chrome.barLeft + chrome.barWidth + spacing
        trackL = CGRect(x: chrome.barLeft, y: yL + 1, width: chrome.barWidth, height: 8)
        let yR = yL + 14
        trackR = CGRect(x: chrome.barLeft, y: yR + 1, width: chrome.barWidth, height: 8)
        barHost.frame = bounds
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        valueL.frame = CGRect(x: rightX, y: yL - 1, width: valueWidth, height: 12)
        valueR.frame = CGRect(x: rightX, y: yR - 1, width: valueWidth, height: 12)
        CATransaction.commit()
        if geometryChanged {
            valueL.applyAppearance(scale: scale, appearance: effectiveAppearance)
            valueR.applyAppearance(scale: scale, appearance: effectiveAppearance)
        }
        let drawableChanged = barHost.syncDrawableAndBindIfNeeded(force: geometryChanged) { bars.bind($0) }
        if geometryChanged || drawableChanged {
            chrome.needsDisplay = true
            if paintedLeft >= 0 {
                presentBars(scale: scale)
            }
        }
    }

    override func viewDidChangeEffectiveAppearance() {
        super.viewDidChangeEffectiveAppearance()
        let scale = barHost.resolvedBackingScale
        valueL.applyAppearance(scale: scale, appearance: effectiveAppearance)
        valueR.applyAppearance(scale: scale, appearance: effectiveAppearance)
    }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        let scale = barHost.resolvedBackingScale
        valueL.applyAppearance(scale: scale, appearance: effectiveAppearance)
        valueR.applyAppearance(scale: scale, appearance: effectiveAppearance)
        barHost.syncDrawableAndBindIfNeeded(force: true) { bars.bind($0) }
        if paintedLeft >= 0 {
            presentBars(scale: scale)
        }
    }

    func setLevels(left: Float, right: Float, holdLeft: Float, holdRight: Float) {
        paintedLeft = left
        paintedRight = right
        paintedHoldLeft = holdLeft
        paintedHoldRight = holdRight
        valueL.setLevel(holdLeft, appearance: effectiveAppearance)
        valueR.setLevel(holdRight, appearance: effectiveAppearance)
        let scale = window?.backingScaleFactor ?? barHost.metalLayer.contentsScale
        presentBars(scale: scale)
    }

    private func presentBars(scale: CGFloat) {
        let resolved = scale > 0 ? scale : 2
        bars.schedule(
            VUMeterGPUPresent(
                left: paintedLeft,
                right: paintedRight,
                holdLeft: paintedHoldLeft,
                holdRight: paintedHoldRight,
                trackL: track(trackL),
                trackR: track(trackR),
                scale: Double(resolved),
                floorDB: LevelMeterZoom.window.floor,
                ceilingDB: LevelMeterZoom.window.ceiling
            )
        )
    }

    func detachBars() {
        bars.detach()
        lastLayoutBounds = .zero
        lastLayoutScale = 0
    }

    private func track(_ frame: CGRect) -> VUMeterGPUMesh.Track {
        VUMeterGPUMesh.Track(x: Double(frame.minX), y: Double(frame.minY), width: Double(frame.width), height: Double(frame.height))
    }
}
