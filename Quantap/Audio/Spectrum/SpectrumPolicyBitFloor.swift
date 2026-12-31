import Foundation

enum SpectrumBitFloor {
    static let levelDb16: Double = -96.33
    static let levelDb20: Double = -120.41
    static let levelDb24: Double = -144.49
    static let dbPerBitExact: Double = 20.0 * log10(2.0)

    static let gridReplaceHalfStepDb: Double = 3.0
    static let dashOn = 2.0
    static let dashOff = 3.0
    static let markAlpha = 0.55
    static let referenceMarkAlpha = 0.34
    static let captionPointSize = 8.0
    static let captionHeight = 11.0
    static let captionInset = 6.0
    static let captionWidth = 48.0
    static let captionGap = 1.0
    static let gutterMajorLabelWidth = 18.0
    static let gutterMajorLabelTrailingGap = 4.0
    static let paintsOnPlotCaption = false
    static let gutterMinorTickLength = 3.0
    static let gutterMajorLabelPointSize = 8.0
    static let gutterMajorTickLength = 5.0
    static let gutterMajorLabelAlpha = 0.55
    static let gutterActiveMajorLabelAlpha = 0.72
    static let gutterActiveMajorTickLength = 6.0
    private static let gutterMinLabelSpacingPt = 10.0
    private static let gutterLabelBudgetMax = 72
    struct ScaleMark: Equatable, Sendable {
        var bits: Int
        var levelDb: Double
        var shortLabel: String
    }

    static let scaleMarks: [ScaleMark] = [
        ScaleMark(bits: 16, levelDb: levelDb16, shortLabel: "16"),
        ScaleMark(bits: 20, levelDb: levelDb20, shortLabel: "20"),
        ScaleMark(bits: 24, levelDb: levelDb24, shortLabel: "24"),
    ]

    private static func finiteOrdered(_ floor: Double, _ ceiling: Double) -> Bool {
        floor.isFinite && ceiling.isFinite && ceiling > floor
    }

    static func exactLegendLevelDb(bits: Int) -> Double {
        -dbPerBitExact * Double(bits > 0 ? bits : 1)
    }

    static func depth(gridBits: Int) -> SpectrumSourceOut {
        gridBits > 0 ? SpectrumSourceOut.clamped(gridBits) : .default
    }

    static func bits(gridBits: Int) -> Int {
        depth(gridBits: gridBits).bits
    }

    static func exactLevelDb(bits: Int) -> Double {
        let clamped = SpectrumSourceOut.clampedBits(bits > 0 ? bits : 1)
        return -dbPerBitExact * Double(clamped)
    }

    static func levelDb(bits: Int) -> Double {
        SpectrumSourceOut.clampedBits(bits > 0 ? bits : 1) <= 16 ? levelDb16 : levelDb24
    }

    static func levelDb(_ depth: SpectrumSourceOut) -> Double {
        levelDb(bits: depth.bits)
    }

    static func levelDb(gridBits: Int) -> Double {
        levelDb(depth(gridBits: gridBits))
    }

    static func label(bits: Int) -> String {
        "\(SpectrumSourceOut.clampedBits(max(bits, 1)))-bit"
    }

    static func label(_ depth: SpectrumSourceOut) -> String {
        "\(depth.bits)-bit"
    }

    static func label(gridBits: Int) -> String {
        label(depth(gridBits: gridBits))
    }

    static let bits = 16
    static var levelDb: Double {
        levelDb(bits: bits)
    }

    static var label: String {
        label(bits: bits)
    }

    enum CaptionEdge: Equatable, Sendable {
        case towardCeiling
        case towardFloor
    }

    static func shows(levelDb mark: Double, floor: Double, ceiling: Double) -> Bool {
        mark.isFinite && finiteOrdered(floor, ceiling) && mark < ceiling
    }

    static func shows(bits: Int, floor: Double, ceiling: Double) -> Bool {
        shows(levelDb: levelDb(bits: bits), floor: floor, ceiling: ceiling)
    }

    static func shows(gridBits: Int, floor: Double, ceiling: Double) -> Bool {
        shows(bits: bits(gridBits: gridBits), floor: floor, ceiling: ceiling)
    }

    static func shows(floor: Double, ceiling: Double) -> Bool {
        shows(bits: bits, floor: floor, ceiling: ceiling)
    }

    static func showsInRange(levelDb mark: Double, floor: Double, ceiling: Double) -> Bool {
        shows(levelDb: mark, floor: floor, ceiling: ceiling) && mark >= floor
    }

    static func showsReference16(floor: Double, ceiling: Double) -> Bool {
        showsInRange(levelDb: levelDb16, floor: floor, ceiling: ceiling)
    }

    static func paintsSeparateReference16(gridBits: Int, floor: Double, ceiling: Double) -> Bool {
        guard showsInRange(levelDb: levelDb16, floor: floor, ceiling: ceiling) else { return false }
        let mark = markDbForCard(gridBits: gridBits, floor: floor, ceiling: ceiling)
        guard let paint = paintDb(levelDb: mark, floor: floor, ceiling: ceiling) else { return true }
        return abs(paint - levelDb16) >= 0.01
    }

    static func paintDb(levelDb mark: Double, floor: Double, ceiling: Double) -> Double? {
        guard shows(levelDb: mark, floor: floor, ceiling: ceiling) else { return nil }
        return mark < floor ? floor : mark
    }

    static func paintDb(gridBits: Int, floor: Double, ceiling: Double) -> Double? {
        paintDb(levelDb: markDbForCard(gridBits: gridBits, floor: floor, ceiling: ceiling), floor: floor, ceiling: ceiling)
    }

    static func markDbForCard(gridBits: Int, floor: Double, ceiling: Double) -> Double {
        if gridBits > 0 { return levelDb(bits: gridBits) }
        if abs(floor - levelDb24) < 0.01, shows(levelDb: levelDb24, floor: floor, ceiling: ceiling) {
            return levelDb24
        }
        if shows(levelDb: levelDb16, floor: floor, ceiling: ceiling) { return levelDb16 }
        return levelDb(bits: 24)
    }

    static func showsOnCard(gridBits: Int, floor: Double, ceiling: Double) -> Bool {
        shows(levelDb: markDbForCard(gridBits: gridBits, floor: floor, ceiling: ceiling), floor: floor, ceiling: ceiling)
    }

    static func fillFloorDb(plotFloor: Double, gridBits: Int, ceiling: Double) -> Double {
        let mark = markDbForCard(gridBits: gridBits, floor: plotFloor, ceiling: ceiling)
        return paintDb(levelDb: mark, floor: plotFloor, ceiling: ceiling) ?? plotFloor
    }

    static func labelForCard(gridBits: Int, floor: Double, ceiling: Double) -> String {
        let mark = markDbForCard(gridBits: gridBits, floor: floor, ceiling: ceiling)
        if abs(mark - levelDb16) < 0.01 { return "16-bit" }
        if abs(mark - levelDb24) < 0.01 { return "24-bit" }
        let bits = gridBits > 0 ? SpectrumSourceOut.clampedBits(gridBits) : 24
        return "\(bits)-bit"
    }

    static let reference16Caption = "16-bit"
    static func onPlotCaption(gridBits: Int, floor: Double, ceiling: Double) -> String {
        paintsOnPlotCaption ? labelForCard(gridBits: gridBits, floor: floor, ceiling: ceiling) : ""
    }

    static var onPlotReference16Caption: String {
        paintsOnPlotCaption ? reference16Caption : ""
    }

    static func replacesGridLine(
        _ db: Double,
        levelDb mark: Double,
        floor: Double,
        ceiling: Double
    ) -> Bool {
        guard let paint = paintDb(levelDb: mark, floor: floor, ceiling: ceiling), db.isFinite else {
            return false
        }
        if db == mark || db == paint { return true }
        guard showsInRange(levelDb: mark, floor: floor, ceiling: ceiling) else { return false }
        return abs(db - mark) < gridReplaceHalfStepDb
    }

    static func replacesGridLine(
        _ db: Double,
        bits: Int,
        floor: Double,
        ceiling: Double
    ) -> Bool {
        replacesGridLine(db, levelDb: levelDb(bits: bits), floor: floor, ceiling: ceiling)
    }

    static func replacesGridLine(
        _ db: Double,
        gridBits: Int,
        floor: Double,
        ceiling: Double
    ) -> Bool {
        let mark = markDbForCard(gridBits: gridBits, floor: floor, ceiling: ceiling)
        return replacesGridLine(db, levelDb: mark, floor: floor, ceiling: ceiling)
            || replacesGridLineForScaleMarks(db, floor: floor, ceiling: ceiling)
    }

    static func replacesGridLineForScaleMarks(
        _ db: Double,
        floor: Double,
        ceiling: Double
    ) -> Bool {
        guard db.isFinite, finiteOrdered(floor, ceiling) else { return false }
        return scaleMarks.contains { mark in
            showsInRange(levelDb: mark.levelDb, floor: floor, ceiling: ceiling)
                && (db == mark.levelDb || abs(db - mark.levelDb) < gridReplaceHalfStepDb)
        }
    }

    static func visibleScaleMarks(floor: Double, ceiling: Double) -> [ScaleMark] {
        scaleMarks.filter { showsInRange(levelDb: $0.levelDb, floor: floor, ceiling: ceiling) }
    }

    static func replacesGridLine(_ db: Double, floor: Double, ceiling: Double) -> Bool {
        replacesGridLine(db, bits: bits, floor: floor, ceiling: ceiling)
    }

    static func gutterAxisStepDb(floor: Double, ceiling: Double, plotHeight: Double) -> Double {
        guard finiteOrdered(floor, ceiling), plotHeight.isFinite, plotHeight > 0 else { return 2.0 }
        let span = ceiling - floor
        guard span.isFinite else { return 2.0 }
        let oneSpacing = plotHeight / max(span, 1.0)
        return (oneSpacing >= gutterMinLabelSpacingPt && ceil(span) <= Double(gutterLabelBudgetMax - 1)) ? 1.0 : 2.0
    }

    static func gutterAxisLevels(floor: Double, ceiling: Double, plotHeight: Double) -> [Double] {
        let step = gutterAxisStepDb(floor: floor, ceiling: ceiling, plotHeight: plotHeight)
        return SpectrumMetering.gridLevels(floor: floor, ceiling: ceiling, step: step)
    }

    static func isGutterBitMajor(levelDb: Double, floor: Double, ceiling: Double) -> Bool {
        guard levelDb.isFinite else { return false }
        return scaleMarks.contains { mark in
            showsInRange(levelDb: mark.levelDb, floor: floor, ceiling: ceiling)
                && abs(mark.levelDb - levelDb) < 0.01
        }
    }

    static func captionEdge(lineY: Double, plotMinY: Double, captionHeight: Double) -> CaptionEdge {
        let fitsAbove = lineY.isFinite && plotMinY.isFinite && captionHeight.isFinite
            && captionHeight > 0 && lineY - captionHeight >= plotMinY
        return fitsAbove ? .towardCeiling : .towardFloor
    }

    static func captionOriginY(
        lineY: Double,
        plotMinY: Double,
        captionHeight: Double = SpectrumBitFloor.captionHeight,
        captionGap: Double = SpectrumBitFloor.captionGap
    ) -> Double {
        captionEdge(lineY: lineY, plotMinY: plotMinY, captionHeight: captionHeight) == .towardCeiling
            ? (lineY - captionHeight)
            : (lineY + captionGap)
    }
}
