import Foundation

enum SpectrumBitFloor {
    static let levelDb16: Double = -96.33
    static let levelDb20: Double = -120.41
    static let levelDb24: Double = -144.49
    static var dbPerBitExact: Double {
        quantap_spectrum_bit_floor_db_per_bit()
    }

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
    static let gutterMinLabelSpacingPt = 10.0
    static let gutterLabelBudgetMax = 72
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
    static func exactLegendLevelDb(bits: Int) -> Double {
        quantap_spectrum_bit_floor_legend_level_db(Int32(bits))
    }

    static func depth(gridBits: Int) -> SpectrumSourceOut {
        gridBits > 0 ? SpectrumSourceOut.clamped(gridBits) : .default
    }

    static func bits(gridBits: Int) -> Int {
        depth(gridBits: gridBits).bits
    }

    static func exactLevelDb(bits: Int) -> Double {
        quantap_spectrum_bit_floor_exact_level_db(Int32(bits))
    }

    static func levelDb(bits: Int) -> Double {
        quantap_spectrum_bit_floor_card_level_db(Int32(clamping: bits))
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
        quantap_spectrum_bit_floor_shows(mark, floor, ceiling) != 0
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
        quantap_spectrum_bit_floor_shows_in_range(mark, floor, ceiling) != 0
    }

    static func showsReference16(floor: Double, ceiling: Double) -> Bool {
        showsInRange(levelDb: levelDb16, floor: floor, ceiling: ceiling)
    }

    static func paintsSeparateReference16(gridBits: Int, floor: Double, ceiling: Double) -> Bool {
        quantap_spectrum_bit_floor_paints_separate_reference_16(Int32(gridBits), floor, ceiling) != 0
    }

    static func paintDb(levelDb mark: Double, floor: Double, ceiling: Double) -> Double? {
        var out = 0.0
        guard quantap_spectrum_bit_floor_paint_db(mark, floor, ceiling, &out) != 0 else { return nil }
        return out
    }

    static func paintDb(gridBits: Int, floor: Double, ceiling: Double) -> Double? {
        var out = 0.0
        guard quantap_spectrum_bit_floor_paint_card_db(Int32(gridBits), floor, ceiling, &out) != 0 else {
            return nil
        }
        return out
    }

    static func markDbForCard(gridBits: Int, floor: Double, ceiling: Double) -> Double {
        quantap_spectrum_bit_floor_mark_db(Int32(gridBits), floor, ceiling)
    }

    static func showsOnCard(gridBits: Int, floor: Double, ceiling: Double) -> Bool {
        quantap_spectrum_bit_floor_shows_on_card(Int32(gridBits), floor, ceiling) != 0
    }

    static func fillFloorDb(plotFloor: Double, gridBits: Int, ceiling: Double) -> Double {
        quantap_spectrum_bit_floor_fill_floor_db(plotFloor, Int32(clamping: gridBits), ceiling)
    }

    static func labelForCard(gridBits: Int, floor: Double, ceiling: Double) -> String {
        QuantapCString.fill(16) {
            quantap_spectrum_bit_floor_card_label(Int32(clamping: gridBits), floor, ceiling, $0, $1)
        }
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
        quantap_spectrum_bit_floor_replaces_grid_line(db, mark, floor, ceiling) != 0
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
        quantap_spectrum_bit_floor_replaces_grid_line_for_card(db, Int32(gridBits), floor, ceiling) != 0
    }

    static func replacesGridLineForScaleMarks(
        _ db: Double,
        floor: Double,
        ceiling: Double
    ) -> Bool {
        quantap_spectrum_bit_floor_replaces_grid_line_for_scale_marks(db, floor, ceiling) != 0
    }

    static func visibleScaleMarks(floor: Double, ceiling: Double) -> [ScaleMark] {
        var bits = [Int32](repeating: 0, count: scaleMarks.count)
        let n = bits.withUnsafeMutableBufferPointer { buf in
            quantap_spectrum_bit_floor_visible_scale_bits(floor, ceiling, buf.baseAddress, Int32(buf.count))
        }
        return (0..<Int(n)).compactMap { index in
            scaleMarks.first { $0.bits == Int(bits[index]) }
        }
    }

    static func replacesGridLine(_ db: Double, floor: Double, ceiling: Double) -> Bool {
        replacesGridLine(db, bits: bits, floor: floor, ceiling: ceiling)
    }

    static func gutterAxisStepDb(floor: Double, ceiling: Double, plotHeight: Double) -> Double {
        quantap_spectrum_bit_floor_gutter_axis_step_db(floor, ceiling, plotHeight)
    }

    static func gutterAxisLevels(floor: Double, ceiling: Double, plotHeight: Double) -> [Double] {
        let step = gutterAxisStepDb(floor: floor, ceiling: ceiling, plotHeight: plotHeight)
        return SpectrumMetering.gridLevels(floor: floor, ceiling: ceiling, step: step)
    }

    static func isGutterBitMajor(levelDb: Double, floor: Double, ceiling: Double) -> Bool {
        quantap_spectrum_bit_floor_is_gutter_bit_major(levelDb, floor, ceiling) != 0
    }

    static func captionEdge(lineY: Double, plotMinY: Double, captionHeight: Double) -> CaptionEdge {
        quantap_spectrum_bit_floor_caption_toward_ceiling(lineY, plotMinY, captionHeight) != 0
            ? .towardCeiling
            : .towardFloor
    }

    static func captionOriginY(
        lineY: Double,
        plotMinY: Double,
        captionHeight: Double = SpectrumBitFloor.captionHeight,
        captionGap: Double = SpectrumBitFloor.captionGap
    ) -> Double {
        quantap_spectrum_bit_floor_caption_origin_y(lineY, plotMinY, captionHeight, captionGap)
    }
}
