import AppKit
import QuartzCore
import SwiftUI

final class LiveHopMeterNSView: NSView {
    var store: VUMeterStore?
    var hop: LiveMeterHop = .tap {
        didSet {
            guard hop != oldValue else { return }
            column.chrome.title = hop.title
            column.needsDisplay = true
            setAccessibilityLabel("\(hop.title) level meter")
        }
    }

    var compact: Bool = true {
        didSet {
            guard compact != oldValue else { return }
            column.showsTitle = !compact
            column.compact = compact
            invalidateIntrinsicContentSize()
            needsLayout = true
        }
    }

    var dotOnly = false {
        didSet {
            guard dotOnly != oldValue else { return }
            column.isHidden = dotOnly
            dot.isHidden = !dotOnly
            invalidateIntrinsicContentSize()
            needsLayout = true
        }
    }

    let column = MeterColumnView(title: "Source")
    private let dot = VUHiddenDotLayer()
    private var lastPainted = SIMD4<Float>(repeating: -1)
    private var chL = QuantapLiveMeterChannel()
    private var chR = QuantapLiveMeterChannel()
    private var hoverInside = false

    private static let hoverText =
        "Peak hold 1.7 s, 3 s past −1 dBFS. DAC is the digital send; software vs USB volume does not change it."

    override var isFlipped: Bool {
        true
    }

    override var isOpaque: Bool {
        false
    }

    override var intrinsicContentSize: NSSize {
        if dotOnly { return NSSize(width: VUHiddenDot.diameter, height: VUHiddenDot.diameter) }
        return NSSize(width: NSView.noIntrinsicMetric, height: compact ? LiveHopMeterView.compactHeight : 68)
    }

    override func hitTest(_ point: NSPoint) -> NSView? {
        dotOnly ? nil : super.hitTest(point)
    }

    override func accessibilityValue() -> Any? {
        guard VUMeterGPUMesh.meterIsAudible(chL.level) || VUMeterGPUMesh.meterIsAudible(chR.level) else {
            return "Silent"
        }
        let leftDb = LevelMeterScale.label(LevelMeterScale.db(from: chL.level))
        let rightDb = LevelMeterScale.label(LevelMeterScale.db(from: chR.level))
        return "Left \(leftDb) dBFS, right \(rightDb) dBFS"
    }

    override init(frame frameRect: NSRect) {
        super.init(frame: frameRect)
        configure()
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder)
        configure()
    }

    private func configure() {
        wantsLayer = true
        setAccessibilityElement(true)
        setAccessibilityRole(.levelIndicator)
        setAccessibilityLabel("\(hop.title) level meter")
        column.showsTitle = !compact
        column.compact = compact
        addSubview(column)
        dot.isHidden = true
        layer?.addSublayer(dot)
    }

    deinit {
        NotificationCenter.default.removeObserver(self)
    }

    override func updateTrackingAreas() {
        super.updateTrackingAreas()
        installBoundsTrackingArea(options: [.mouseEnteredAndExited, .activeAlways, .inVisibleRect])
    }

    override func mouseEntered(with event: NSEvent) {
        guard !dotOnly else { return }
        hoverInside = true
        publishHover()
    }

    override func mouseExited(with event: NSEvent) {
        hoverInside = false
        InfoHover.hide(from: self)
    }

    override func layout() {
        super.layout()
        column.frame = bounds
        let side = min(bounds.width, bounds.height, VUHiddenDot.diameter)
        dot.frame = CGRect(x: bounds.midX - side / 2, y: bounds.midY - side / 2, width: side, height: side)
    }

    override func viewWillMove(toWindow newWindow: NSWindow?) {
        if newWindow == nil {
            LiveMeterClock.remove(self)
            column.detachBars()
        }
        super.viewWillMove(toWindow: newWindow)
    }

    override func viewDidMoveToWindow() {
        super.viewDidMoveToWindow()
        NotificationCenter.default.removeObserver(self, name: LiveScroll.didChange, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(liveScrollDidChange), name: LiveScroll.didChange, object: nil)
        guard window != nil else {
            hoverInside = false
            InfoHover.hide(from: self)
            return
        }
        applyBackingScale()
        LiveMeterClock.add(self)
        let now = CACurrentMediaTime()
        let dac = hop == .dac && store?.dacIsLive == true ? store?.peekDAC() : nil
        applyMeterFrame(store?.snapshot() ?? .silent, dacLive: dac, dt: 1, now: now)
    }

    @objc private func liveScrollDidChange(_ notification: Notification) {
        MainActor.assumeIsolated { publishHover() }
    }

    private func publishHover() {
        guard LiveScroll.allowsPaint, hoverInside, window != nil else {
            if !hoverInside { InfoHover.hide(from: self) }
            return
        }
        InfoHover.schedule(title: hop.title, text: Self.hoverText, from: self)
    }

    override func viewDidChangeBackingProperties() {
        super.viewDidChangeBackingProperties()
        applyBackingScale()
    }

    private func applyBackingScale() {
        let scale = window?.backingScaleFactor ?? 2
        if layer?.contentsScale != scale {
            layer?.contentsScale = scale
        }
        if dot.contentsScale != scale {
            dot.contentsScale = scale
        }
    }

    @discardableResult
    func applyMeterFrame(
        _ frame: VUMeterFrame,
        dacLive: (l: Float, r: Float)?,
        dt: Double,
        now: CFTimeInterval
    ) -> Bool {
        let instantL: Float
        let instantR: Float
        if hop == .dac, let live = dacLive {
            instantL = live.l
            instantR = live.r
        } else {
            let lane = hop.lane(in: frame)
            instantL = lane.l
            instantR = lane.r
            if lane.holdL > chL.hold { chL.hold = lane.holdL }
            if lane.holdR > chR.hold { chR.hold = lane.holdR }
        }
        if VUMeterGPUMesh.maySkipMeterFrame(
            instantL: instantL,
            instantR: instantR,
            left: chL.level,
            right: chR.level,
            holdL: chL.hold,
            holdR: chR.hold
        ) {
            return false
        }
        VUMeterGPUMesh.ballisticsStep(&chL, instant: instantL, dt: dt, now: now)
        VUMeterGPUMesh.ballisticsStep(&chR, instant: instantR, dt: dt, now: now)
        if dotOnly {
            dot.apply(VUHiddenDot.tone(left: chL.level, right: chR.level))
            return false
        }
        let painted = SIMD4<Float>(
            VUMeterGPUMesh.meterPaintKey(chL.level),
            VUMeterGPUMesh.meterPaintKey(chR.level),
            VUMeterGPUMesh.meterPaintKey(chL.hold),
            VUMeterGPUMesh.meterPaintKey(chR.hold)
        )
        guard painted != lastPainted else { return false }
        lastPainted = painted
        column.setLevels(left: chL.level, right: chR.level, holdLeft: chL.hold, holdRight: chR.hold)
        return true
    }
}

enum LiveMeterHop: String, Equatable, Hashable {
    case tap
    case dsp
    case httpTx
    case httpRx
    case dac

    var title: String {
        switch self {
        case .tap: "Source"
        case .dsp: "DSP"
        case .httpTx: "HTTP→"
        case .httpRx: "HTTP←"
        case .dac: "DAC"
        }
    }

    func lane(in frame: VUMeterFrame) -> VUMeterLane {
        switch self {
        case .tap: frame.tap
        case .dsp: frame.dsp
        case .httpTx: frame.httpTx
        case .httpRx: frame.httpRx
        case .dac: frame.dac
        }
    }
}

struct LiveHopMeterView: NSViewRepresentable {
    static let compactHeight: CGFloat = 44

    var store: VUMeterStore
    var hop: LiveMeterHop
    var compact: Bool = true

    func makeNSView(context: Context) -> LiveHopMeterNSView {
        let view = LiveHopMeterNSView()
        view.store = store
        view.hop = hop
        view.compact = compact
        return view
    }

    func updateNSView(_ view: LiveHopMeterNSView, context: Context) {
        view.store = store
        view.hop = hop
        view.compact = compact
    }
}

enum VUHiddenDot {
    static let diameter: CGFloat = 5
    static let litOpacity: Float = 0.9
    enum Tone: Equatable {
        case off
        case lit(VUMeterGPUTone)
    }

    static func tone(left: Float, right: Float) -> Tone {
        let l = left.isFinite ? max(left, 0) : 0
        let r = right.isFinite ? max(right, 0) : 0
        let peak = max(l, r)
        guard VUMeterGPUMesh.meterIsAudible(peak) else { return .off }
        return .lit(VUMeterGPUTone.tone(db: LevelMeterScale.db(from: peak)))
    }
}

extension VUMeterGPUTone {
    var systemColor: NSColor {
        switch self {
        case .green: .systemGreen
        case .orange: .systemOrange
        case .red: .systemRed
        @unknown default: .systemGreen
        }
    }
}

final class VUHiddenDotLayer: CALayer {
    private(set) var shown: VUHiddenDot.Tone = .off
    override init() {
        super.init(); configure()
    }

    override init(layer: Any) {
        super.init(layer: layer)
        if let other = layer as? VUHiddenDotLayer { shown = other.shown }
    }

    required init?(coder: NSCoder) {
        super.init(coder: coder); configure()
    }

    private func configure() {
        actions = [
            "backgroundColor": NSNull(), "opacity": NSNull(),
            "bounds": NSNull(), "position": NSNull(), "hidden": NSNull(),
        ]
        opacity = 0
    }

    override func layoutSublayers() {
        super.layoutSublayers()
        cornerRadius = min(bounds.width, bounds.height) / 2
    }

    func apply(_ tone: VUHiddenDot.Tone) {
        guard tone != shown else { return }
        shown = tone
        switch tone {
        case .off: opacity = 0
        case .lit(let level):
            backgroundColor = level.systemColor.cgColor
            opacity = VUHiddenDot.litOpacity
        }
    }
}

struct LiveHopMeterDotView: NSViewRepresentable {
    var store: VUMeterStore
    var hop: LiveMeterHop
    func makeNSView(context: Context) -> LiveHopMeterNSView {
        let view = LiveHopMeterNSView()
        view.dotOnly = true
        view.store = store
        view.hop = hop
        return view
    }

    func updateNSView(_ view: LiveHopMeterNSView, context: Context) {
        view.store = store
        view.hop = hop
    }
}
