import Metal
@testable import Quantap
import XCTest

extension SpectrumPolicyTests {
    func testSixteenBitFloorMarksMinus96InsideTheDBFSScale() {
        XCTAssertEqual(SpectrumBitFloor.bits, 16)
        XCTAssertEqual(SpectrumBitFloor.levelDb16, -96.33)
        XCTAssertEqual(SpectrumBitFloor.levelDb20, -120.41)
        XCTAssertEqual(SpectrumBitFloor.levelDb24, -144.49)
        XCTAssertEqual(SpectrumBitFloor.levelDb, -96.33)
        XCTAssertEqual(SpectrumBitFloor.label, "16-bit")
        XCTAssertEqual(SpectrumBitFloor.reference16Caption, "16-bit")
        XCTAssertFalse(SpectrumBitFloor.paintsOnPlotCaption)
        XCTAssertEqual(SpectrumBitFloor.gutterMajorLabelWidth, 18)
        XCTAssertEqual(SpectrumBitFloor.gutterMajorLabelTrailingGap, 4)
        XCTAssertEqual(SpectrumBitFloor.onPlotReference16Caption, "", "left gutter owns the 16 name — no on-plot 16-bit caption")
        XCTAssertEqual(
            SpectrumBitFloor.onPlotCaption(gridBits: 24, floor: -144.49, ceiling: 0),
            "",
            "left gutter owns the 24 name — no on-plot 24-bit caption"
        )
        XCTAssertEqual(
            SpectrumBitFloor.onPlotCaption(gridBits: 16, floor: -110, ceiling: 0),
            "",
            "left gutter owns the 16 name — no on-plot 16-bit caption"
        )
        XCTAssertEqual(SpectrumBitFloor.referenceMarkAlpha, 0.34)
        XCTAssertEqual(SpectrumBitFloor.levelDb20, SpectrumBitFloor.exactLegendLevelDb(bits: 20), accuracy: 0.005)
        XCTAssertEqual(SpectrumBitFloor.exactLegendLevelDb(bits: 20), -(20.0 * log10(pow(2.0, 20))), accuracy: 1e-12)
        XCTAssertEqual(SpectrumBitFloor.scaleMarks.map(\.bits), [16, 20, 24])
        XCTAssertEqual(SpectrumBitFloor.scaleMarks.map(\.shortLabel), ["16", "20", "24"])
        XCTAssertEqual(SpectrumBitFloor.visibleScaleMarks(floor: -110, ceiling: 0).map(\.bits), [16])
        XCTAssertEqual(SpectrumBitFloor.visibleScaleMarks(floor: -144.49, ceiling: 0).map(\.bits), [16, 20, 24])
        XCTAssertEqual(SpectrumBitFloor.visibleScaleMarks(floor: -96.33, ceiling: 0).map(\.bits), [16])
        XCTAssertTrue(SpectrumBitFloor.showsReference16(floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.showsReference16(floor: -96.33, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.showsReference16(floor: -30, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.paintsSeparateReference16(gridBits: 24, floor: -144.49, ceiling: 0))
        XCTAssertFalse(
            SpectrumBitFloor.paintsSeparateReference16(gridBits: 16, floor: -110, ceiling: 0),
            "known-16 shares the stronger mark — no double-draw"
        )
        XCTAssertFalse(
            SpectrumBitFloor.paintsSeparateReference16(gridBits: 0, floor: -110, ceiling: 0),
            "idle −110 uses the 16-bit card mark"
        )
        XCTAssertFalse(
            SpectrumBitFloor.paintsSeparateReference16(gridBits: 24, floor: -96.33, ceiling: 0),
            "24-bit glued to Bit/−96.33 floor shares Y with the 16 reference"
        )
        XCTAssertTrue(SpectrumBitFloor.replacesGridLineForScaleMarks(-120, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-120.41, gridBits: 24, floor: -144.49, ceiling: 0))
        XCTAssertEqual(SpectrumCopy.plotAxisDbLabel(SpectrumBitFloor.levelDb20), "−120.41")
        XCTAssertEqual(SpectrumCopy.bitFloorSubtitle, "Bit floors · 16 · 20 · 24")
        XCTAssertEqual(SpectrumBitFloor.gutterAxisStepDb(floor: -15, ceiling: 0, plotHeight: 200), 1)
        XCTAssertEqual(
            SpectrumBitFloor.gutterAxisStepDb(floor: -30, ceiling: 0, plotHeight: 200),
            2,
            "−30…0 at 200 pt is ~6.7 pt/dB — prefer 2 dB"
        )
        XCTAssertEqual(SpectrumBitFloor.gutterAxisStepDb(floor: -144.49, ceiling: 0, plotHeight: 200), 2)
        XCTAssertEqual(
            SpectrumBitFloor.gutterAxisStepDb(floor: -30, ceiling: 0, plotHeight: 400),
            1,
            "taller plot can afford 1 dB on −30…0"
        )
        XCTAssertTrue(SpectrumBitFloor.isGutterBitMajor(levelDb: -96.33, floor: -110, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.isGutterBitMajor(levelDb: -90, floor: -110, ceiling: 0))
        let dense = SpectrumBitFloor.gutterAxisLevels(floor: -15, ceiling: 0, plotHeight: 200)
        XCTAssertEqual(dense.first, 0)
        XCTAssertEqual(dense.last, -15)
        XCTAssertTrue(dense.contains(-14))
        XCTAssertTrue(dense.contains(-1))
        let deep = SpectrumBitFloor.gutterAxisLevels(floor: -110, ceiling: 0, plotHeight: 200)
        XCTAssertEqual(SpectrumBitFloor.gutterAxisStepDb(floor: -110, ceiling: 0, plotHeight: 200), 2)
        XCTAssertTrue(deep.contains(-96) || deep.contains(-98))
        XCTAssertFalse(deep.contains(-97), "2 dB grid skips odd majors away from bit marks")
        XCTAssertEqual(SpectrumBitFloor.levelDb(bits: 16), -96.33)
        XCTAssertEqual(SpectrumBitFloor.levelDb(bits: 24), -144.49)
        XCTAssertEqual(SpectrumBitFloor.levelDb(.int16), -96.33)
        XCTAssertEqual(SpectrumBitFloor.levelDb(.int24), -144.49)
        XCTAssertEqual(SpectrumBitFloor.levelDb(gridBits: 16), -96.33)
        XCTAssertEqual(SpectrumBitFloor.levelDb(gridBits: 24), -144.49)
        XCTAssertEqual(SpectrumBitFloor.levelDb(gridBits: 0), -144.49)
        XCTAssertEqual(SpectrumBitFloor.exactLevelDb(bits: 16), -(20.0 * log10(pow(2.0, 16))), accuracy: 1e-12)
        XCTAssertEqual(SpectrumBitFloor.exactLevelDb(bits: 24), -(20.0 * log10(pow(2.0, 24))), accuracy: 1e-12)
        XCTAssertEqual(SpectrumBitFloor.levelDb16, SpectrumBitFloor.exactLevelDb(bits: 16), accuracy: 0.005)
        XCTAssertEqual(SpectrumBitFloor.levelDb24, SpectrumBitFloor.exactLevelDb(bits: 24), accuracy: 0.005)
        XCTAssertEqual(SpectrumBitFloor.dbPerBitExact, 20.0 * log10(2.0), accuracy: 1e-12)
        XCTAssertNotEqual(SpectrumBitFloor.levelDb(bits: 16), -96)
        XCTAssertNotEqual(SpectrumBitFloor.levelDb(bits: 24), -144)
        XCTAssertEqual(SpectrumBitFloor.label(bits: 24), "24-bit")
        XCTAssertEqual(SpectrumBitFloor.label(.int24), "24-bit")
        XCTAssertEqual(SpectrumBitFloor.label(gridBits: 16), "16-bit")
        XCTAssertEqual(SpectrumBitFloor.depth(gridBits: 0), .int24)
        XCTAssertEqual(SpectrumBitFloor.depth(gridBits: 16), .int16)
        XCTAssertEqual(SpectrumBitFloor.depth(gridBits: 24), .int24)
        XCTAssertEqual(SpectrumBitFloor.bits(gridBits: 16), 16)
        XCTAssertEqual(SpectrumBitFloor.bits(gridBits: 24), 24)
        XCTAssertEqual(SpectrumBitFloor.bits(gridBits: 0), 24)
        XCTAssertEqual(SpectrumBitFloor.dashOn, 2)
        XCTAssertEqual(SpectrumBitFloor.dashOff, 3)
        XCTAssertEqual(SpectrumBitFloor.markAlpha, 0.55)
        XCTAssertEqual(SpectrumBitFloor.captionPointSize, 8)
        XCTAssertEqual(SpectrumBitFloor.captionHeight, 11)
        XCTAssertEqual(SpectrumBitFloor.captionInset, 6)
        XCTAssertEqual(SpectrumBitFloor.captionWidth, 48)
        XCTAssertEqual(SpectrumBitFloor.captionGap, 1)
        XCTAssertEqual(SpectrumBitFloor.gridReplaceHalfStepDb, 3)
        for item in SpectrumMetering.allCases {
            XCTAssertTrue(SpectrumBitFloor.shows(floor: item.floorDb, ceiling: item.ceilingDb), item.pickerLabel)
            let replaced = SpectrumMetering.gridLevels(floor: item.floorDb, ceiling: item.ceilingDb).filter {
                SpectrumBitFloor.replacesGridLine($0, floor: item.floorDb, ceiling: item.ceilingDb)
            }
            if item == .dbfs {
                XCTAssertEqual(replaced, [-96], item.pickerLabel)
            } else {
                XCTAssertEqual(
                    SpectrumBitFloor.paintDb(levelDb: SpectrumBitFloor.levelDb16, floor: item.floorDb, ceiling: item.ceilingDb),
                    item.floorDb,
                    item.pickerLabel
                )
                XCTAssertEqual(replaced, [item.floorDb], item.pickerLabel)
            }
        }
        XCTAssertTrue(SpectrumBitFloor.shows(floor: SpectrumDelta.floorDb, ceiling: SpectrumDelta.ceilingDb))
        XCTAssertEqual(
            SpectrumBitFloor.paintDb(
                levelDb: SpectrumBitFloor.levelDb16,
                floor: SpectrumDelta.floorDb,
                ceiling: SpectrumDelta.ceilingDb
            ),
            SpectrumDelta.floorDb
        )
        XCTAssertTrue(
            SpectrumMetering.gridLevels(floor: SpectrumDelta.floorDb, ceiling: SpectrumDelta.ceilingDb)
                .contains(where: {
                    SpectrumBitFloor.replacesGridLine(
                        $0,
                        floor: SpectrumDelta.floorDb,
                        ceiling: SpectrumDelta.ceilingDb
                    )
                })
        )
        XCTAssertFalse(SpectrumBitFloor.shows(floor: .nan, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: -110, ceiling: .nan))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: .infinity, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: -110, ceiling: .infinity))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: -.infinity, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: -110, ceiling: -.infinity))
        XCTAssertTrue(SpectrumBitFloor.shows(floor: -96.33, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-96.33, floor: -96.33, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-96, floor: -96.33, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: -110, ceiling: -96.33))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: 0, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.shows(floor: 0, ceiling: -110))
        XCTAssertTrue(SpectrumBitFloor.shows(floor: -97, ceiling: -95))
        XCTAssertFalse(SpectrumBitFloor.replacesGridLine(-90, floor: -110, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.replacesGridLine(.nan, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-96, floor: -110, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.replacesGridLine(-102, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(bits: 24, floor: -110, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.showsInRange(levelDb: SpectrumBitFloor.levelDb24, floor: -110, ceiling: 0))
        XCTAssertEqual(SpectrumBitFloor.paintDb(levelDb: SpectrumBitFloor.levelDb24, floor: -110, ceiling: 0), -110)
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-110, bits: 24, floor: -110, ceiling: 0))
        XCTAssertFalse(SpectrumBitFloor.replacesGridLine(-144, bits: 24, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(bits: 24, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-144.49, bits: 24, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.replacesGridLine(-144, bits: 24, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 16, floor: -96.33, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 24, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 24, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 16, floor: -110, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.showsOnCard(gridBits: 16, floor: -110, ceiling: 0))
        XCTAssertEqual(SpectrumBitFloor.markDbForCard(gridBits: 16, floor: -110, ceiling: 0), -96.33)
        XCTAssertTrue(SpectrumBitFloor.shows(gridBits: 16, floor: -144.49, ceiling: 0))
        XCTAssertTrue(SpectrumBitFloor.showsOnCard(gridBits: 24, floor: -144.49, ceiling: 0))
        XCTAssertEqual(SpectrumBitFloor.markDbForCard(gridBits: 24, floor: -144.49, ceiling: 0), -144.49)
        XCTAssertTrue(SpectrumBitFloor.showsOnCard(gridBits: 24, floor: -110, ceiling: 0))
        XCTAssertEqual(
            SpectrumBitFloor.paintDb(gridBits: 24, floor: -110, ceiling: 0),
            -110,
            "24-bit glued to Floor −110 bottom — correct physics"
        )
        XCTAssertEqual(SpectrumBitFloor.markDbForCard(gridBits: 0, floor: -110, ceiling: 0), -96.33)
        XCTAssertTrue(SpectrumBitFloor.showsOnCard(gridBits: 0, floor: -110, ceiling: 0))
        XCTAssertEqual(SpectrumBitFloor.labelForCard(gridBits: 0, floor: -110, ceiling: 0), "16-bit")
        XCTAssertEqual(SpectrumBitFloor.labelForCard(gridBits: 16, floor: -110, ceiling: 0), "16-bit")
        XCTAssertEqual(SpectrumBitFloor.labelForCard(gridBits: 24, floor: -144.49, ceiling: 0), "24-bit")
        XCTAssertEqual(
            SpectrumBitFloor.labelForCard(gridBits: 24, floor: -110, ceiling: 0),
            "24-bit",
            "bit-depth naming even when paint Y clamps to Floor (gutter paints the short mark)"
        )
        XCTAssertEqual(SpectrumBitFloor.fillFloorDb(plotFloor: -110, gridBits: 16, ceiling: 0), -96.33)
        XCTAssertEqual(SpectrumBitFloor.fillFloorDb(plotFloor: -144.49, gridBits: 16, ceiling: 0), -96.33)
        XCTAssertEqual(SpectrumBitFloor.fillFloorDb(plotFloor: -144.49, gridBits: 24, ceiling: 0), -144.49)
        XCTAssertEqual(
            SpectrumBitFloor.fillFloorDb(plotFloor: -96.33, gridBits: 16, ceiling: 0),
            -96.33,
            "Auto / Bit floor == mark: fill bottom unchanged"
        )
        XCTAssertEqual(
            SpectrumBitFloor.fillFloorDb(plotFloor: -110, gridBits: 24, ceiling: 0),
            -110,
            "24-bit mark below −110: fill stays at the card floor; line clamps to the edge"
        )
        XCTAssertTrue(SpectrumBitFloor.showsOnCard(gridBits: 16, floor: -30, ceiling: 0))
        XCTAssertEqual(SpectrumBitFloor.paintDb(gridBits: 16, floor: -30, ceiling: 0), -30)
        XCTAssertEqual(SpectrumBitFloor.fillFloorDb(plotFloor: -30, gridBits: 16, ceiling: 0), -30)
        XCTAssertTrue(SpectrumBitFloor.showsOnCard(gridBits: 24, floor: -30, ceiling: 0))
        XCTAssertEqual(SpectrumBitFloor.paintDb(gridBits: 24, floor: -30, ceiling: 0), -30)
        XCTAssertEqual(SpectrumBitFloor.levelDb(bits: 1), -96.33)
        XCTAssertEqual(SpectrumBitFloor.levelDb(bits: 17), -144.49)
        XCTAssertEqual(SpectrumBitFloor.levelDb(bits: Int.max), -144.49)
        let height = SpectrumBitFloor.captionHeight
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 100, plotMinY: 10, captionHeight: height), .towardCeiling)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 10 + height, plotMinY: 10, captionHeight: height), .towardCeiling)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 10 + height - 0.1, plotMinY: 10, captionHeight: height), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionOriginY(lineY: 100, plotMinY: 10), 100 - height)
        XCTAssertEqual(
            SpectrumBitFloor.captionOriginY(lineY: 10 + height - 0.1, plotMinY: 10),
            10 + height - 0.1 + SpectrumBitFloor.captionGap
        )
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: .nan, plotMinY: 0, captionHeight: height), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 40, plotMinY: .nan, captionHeight: height), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 40, plotMinY: 0, captionHeight: .nan), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: .infinity, plotMinY: 0, captionHeight: height), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 40, plotMinY: .infinity, captionHeight: height), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 40, plotMinY: 0, captionHeight: .infinity), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: -.infinity, plotMinY: 0, captionHeight: height), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 40, plotMinY: -.infinity, captionHeight: height), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 40, plotMinY: 0, captionHeight: 0), .towardFloor)
        XCTAssertEqual(SpectrumBitFloor.captionEdge(lineY: 40, plotMinY: 0, captionHeight: -1), .towardFloor)
    }
}
