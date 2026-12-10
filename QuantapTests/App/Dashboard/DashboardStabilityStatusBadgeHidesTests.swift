@testable import Quantap
import SwiftUI
import XCTest

extension DashboardStabilityTests {
    func testStatusBadgeHidesRoutineLinesAndShowsWaitsAndFailures() {
        let hidden = [
            "",
            "   ",
            "Idle — start Music and pick a renderer",
            "Monitoring Music — Start streams to Local DAC",
            "Streaming — Music → BlackHole → Local DAC Speakers",
            "Streaming 24-bit/44.1 kHz → MacBook Pro Speakers",
            "Local DAC exclusive. Streaming 24-bit 44.1 kHz.",
            "Local DAC connected · exclusive. Start opens ingest.",
            "Starting MediaServer and outputs…",
            "Preview streaming — no HAL",
            "Preview idle — no HAL",
        ]
        for status in hidden {
            XCTAssertNil(DashboardStatusBadge.label(status), status)
            XCTAssertFalse(DashboardStatusBadge.isFailure(status), status)
        }
        let waits = [
            "Waiting for MediaServer or DAC…",
            "Waiting for an output sink",
            TapLifecycleStartChrome.waitSheet,
            TapLifecycleStartChrome.tapMissingPreMint,
            TapLifecycleStartChrome.tapMissingPostMint,
            TapLifecycleStartChrome.preMintNativeLog,
            TapLifecycleStartChrome.postMintArmIO,
        ]
        for status in waits {
            XCTAssertEqual(DashboardStatusBadge.label(status), status)
            XCTAssertFalse(DashboardStatusBadge.isFailure(status), status)
        }
        let failures = [
            "Start failed: no device",
            "Local DAC failed on FiiO KA3 — check Local DAC",
        ]
        for status in failures {
            XCTAssertEqual(DashboardStatusBadge.label(status), status)
            XCTAssertTrue(DashboardStatusBadge.isFailure(status), status)
        }
        XCTAssertEqual(DashboardStatusBadge.label("  Waiting for an output sink  "), "Waiting for an output sink")
        XCTAssertEqual(DashboardStatusBadge.label("Something else"), "Something else")
        XCTAssertFalse(DashboardStatusBadge.isFailure("Something else"))
    }

    func testTapLifecycleStartChromeMintGateEveryBranch() {
        XCTAssertEqual(TapLifecycleStartChrome.BlockReason.allCases, [.waitSheet, .tapMissing, .ioUnarmed])
        for minted in [false, true] {
            XCTAssertEqual(
                TapLifecycleStartChrome.blockedStatus(reason: .waitSheet, tccMinted: minted),
                TapLifecycleStartChrome.waitSheet,
                "minted=\(minted)"
            )
        }
        XCTAssertEqual(
            TapLifecycleStartChrome.blockedStatus(reason: .tapMissing, tccMinted: false),
            TapLifecycleStartChrome.tapMissingPreMint
        )
        XCTAssertEqual(
            TapLifecycleStartChrome.blockedStatus(reason: .tapMissing, tccMinted: true),
            TapLifecycleStartChrome.tapMissingPostMint
        )
        XCTAssertEqual(
            TapLifecycleStartChrome.blockedStatus(reason: .ioUnarmed, tccMinted: false),
            TapLifecycleStartChrome.preMintNativeLog
        )
        XCTAssertEqual(
            TapLifecycleStartChrome.blockedStatus(reason: .ioUnarmed, tccMinted: true),
            TapLifecycleStartChrome.postMintArmIO
        )
        XCTAssertTrue(TapLifecycleStartChrome.preMintNativeLog.contains("mint System Audio Recording"))
        XCTAssertTrue(TapLifecycleStartChrome.preMintNativeLog.hasPrefix("Start "))
        XCTAssertFalse(TapLifecycleStartChrome.preMintNativeLog.contains("Play Music"))
        XCTAssertFalse(TapLifecycleStartChrome.postMintArmIO.contains("mint System Audio"))
        XCTAssertTrue(TapLifecycleStartChrome.postMintArmIO.contains("arm Source IO"))
        XCTAssertTrue(TapLifecycleStartChrome.postMintArmIO.hasPrefix("Start "))
        XCTAssertFalse(TapLifecycleStartChrome.postMintArmIO.contains("Play Music"))

        for line in [
            TapLifecycleStartChrome.preMintNativeLog,
            TapLifecycleStartChrome.postMintArmIO,
            TapLifecycleStartChrome.waitSheet,
            TapLifecycleStartChrome.tapMissingPreMint,
            TapLifecycleStartChrome.tapMissingPostMint,
            "  \(TapLifecycleStartChrome.preMintNativeLog)  ",
        ] {
            XCTAssertTrue(TapLifecycleStartChrome.isStartBlockedWait(line), line)
        }
        for line in [
            "",
            "Monitoring Music — Start streams to Local DAC",
            "Streaming — Music → Local DAC",
            "Idle — start Music and pick a renderer",
        ] {
            XCTAssertFalse(TapLifecycleStartChrome.isStartBlockedWait(line), line)
        }

        // Pre-mint wait stays put until mint/arm.
        XCTAssertNil(
            TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, minted: false, renderer: "Local DAC")
        )
        // Minted but still unarmed → drop the mint wording.
        XCTAssertEqual(
            TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, renderer: "Local DAC"),
            TapLifecycleStartChrome.postMintArmIO
        )
        XCTAssertNil(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.postMintArmIO, renderer: "Local DAC"))
        // Armed after mint → monitoring (ingest still needs Start).
        XCTAssertEqual(
            TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, armed: true, renderer: "Local DAC"),
            "Monitoring Music — Start streams to Local DAC"
        )
        XCTAssertEqual(
            TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.waitSheet, armed: true, canStart: false, renderer: "Local DAC"),
            "Waiting for an output sink"
        )
        // Already monitoring-shaped after arm — no rewrite loop.
        XCTAssertNil(
            TapLifecycleStartChrome.mintStatus("Monitoring Music — Start streams to Local DAC", armed: true, renderer: "Local DAC")
        )
        XCTAssertNil(
            TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, armed: true, streaming: true, renderer: "Local DAC")
        )
        // Sheet / missing-tap waits clear the same way once armed.
        XCTAssertEqual(
            TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.tapMissingPreMint, minted: false, armed: true, renderer: "KA3"),
            "Monitoring Music — Start streams to KA3"
        )
        XCTAssertEqual(
            TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.tapMissingPreMint, renderer: "KA3"),
            TapLifecycleStartChrome.postMintArmIO
        )
    }

    func testMacSpeakerCaptionIsBitPerfectOnlyWhenInteger() {
        let speakers = HALHardwareVolumeKind.builtin
        XCTAssertEqual(
            OutputVolumePathCaption.line(
                usesHardwareVolume: true,
                kind: speakers,
                client: .integer(DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)),
                integerDeclined: false
            ),
            "Integer AUHAL · Mac speaker codec/amp"
        )
        for client in [DACHALClientKind.float32, .idle] {
            let line = OutputVolumePathCaption.line(usesHardwareVolume: true, kind: speakers, client: client, integerDeclined: false)
            XCTAssertEqual(line, "Float AUHAL · Mac speaker codec/amp")
            XCTAssertFalse(line.contains("bit-perfect"), "\(client)")
        }
        let declined = OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: speakers,
            client: .float32Declined,
            integerDeclined: true
        )
        XCTAssertEqual(declined, "Float AUHAL · Mac speaker codec/amp — integer declined")
        XCTAssertFalse(declined.contains("bit-perfect"))
        XCTAssertEqual(
            OutputVolumePathCaption.line(
                usesHardwareVolume: false,
                kind: speakers,
                client: .float32,
                integerDeclined: false
            ),
            "Quantap PCM gain · built-in codec held at full scale"
        )
        XCTAssertEqual(
            OutputVolumePathCaption.line(
                usesHardwareVolume: true,
                kind: .usbDAC,
                client: .float32,
                integerDeclined: false
            ),
            "PCM bit-perfect · USB DAC chip"
        )
        XCTAssertEqual(
            OutputVolumePathCaption.line(
                usesHardwareVolume: true,
                kind: .device,
                client: .float32,
                integerDeclined: false
            ),
            "Float AUHAL · device HAL volume"
        )
    }

    func testDACClientBadgeIsGreenForIntegerAndOrangeForFloat() {
        let integer = DACClientBadgeTone.tone(
            client: .integer(DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)),
            integerDeclined: false
        )
        XCTAssertEqual(integer, .integer)
        XCTAssertEqual(DACClientBadgeTone.tone(client: .float32, integerDeclined: false), .float)
        XCTAssertEqual(DACClientBadgeTone.tone(client: .float32Declined, integerDeclined: true), .float)
        XCTAssertEqual(DACClientBadgeTone.tone(client: .idle, integerDeclined: true), .float)
        XCTAssertEqual(DACClientBadgeTone.tone(client: .idle, integerDeclined: false), .idle)
        XCTAssertEqual(integer.color, Color.green)
        XCTAssertEqual(DACClientBadgeTone.float.color, Color.orange)
    }

    func testHopWordsAreGreenForIntegerAndOrangeForFloat() {
        let integers: [HopWidth] = [.int16, .int24, .int16in24, .int16in32, .int24in32, .int32]
        for width in integers {
            XCTAssertTrue(width.isIntegerWord, width.label)
            XCTAssertFalse(width.isFloat, width.label)
            XCTAssertEqual(HopWordChrome.color(width), Color.green, width.label)
        }
        for width in [HopWidth.float32, .float64] {
            XCTAssertTrue(width.isFloat, width.label)
            XCTAssertFalse(width.isIntegerWord, width.label)
            XCTAssertEqual(HopWordChrome.color(width), Color.orange, width.label)
        }
        XCTAssertEqual(HopWordChrome.color(.unknown), Color.primary)
    }
}
