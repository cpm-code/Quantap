@testable import Quantap
import SwiftUI
import Testing

extension DashboardStabilityTests {
    @Test func statusBadgeHidesRoutineLinesAndShowsWaitsAndFailures() {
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
            #expect(DashboardStatusBadge.label(status) == nil, "\(status)")
            #expect(!(DashboardStatusBadge.isFailure(status)), "\(status)")
        }
        let waits = [
            "Waiting for Media Renderer or DAC…",
            "Waiting for an output sink",
            TapLifecycleStartChrome.waitSheet,
            TapLifecycleStartChrome.tapMissingPreMint,
            TapLifecycleStartChrome.tapMissingPostMint,
            TapLifecycleStartChrome.preMintNativeLog,
            TapLifecycleStartChrome.postMintArmIO,
        ]
        for status in waits {
            #expect(DashboardStatusBadge.label(status) == status)
            #expect(!(DashboardStatusBadge.isFailure(status)), "\(status)")
        }
        let failures = [
            "Start failed: no device",
            "Local DAC failed on FiiO KA3 — check Local DAC",
        ]
        for status in failures {
            #expect(DashboardStatusBadge.label(status) == status)
            #expect(DashboardStatusBadge.isFailure(status), "\(status)")
        }
        #expect(DashboardStatusBadge.label("  Waiting for an output sink  ") == "Waiting for an output sink")
        #expect(DashboardStatusBadge.label("Something else") == "Something else")
        #expect(!(DashboardStatusBadge.isFailure("Something else")))
    }

    @Test func tapLifecycleStartChromeMintGateEveryBranch() {
        #expect(TapLifecycleStartChrome.BlockReason.allCases == [.waitSheet, .tapMissing, .ioUnarmed])
        for minted in [false, true] {
            #expect(TapLifecycleStartChrome.blockedStatus(reason: .waitSheet, tccMinted: minted) == TapLifecycleStartChrome.waitSheet, "minted=\(minted)")
        }
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .tapMissing, tccMinted: false) == TapLifecycleStartChrome.tapMissingPreMint)
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .tapMissing, tccMinted: true) == TapLifecycleStartChrome.tapMissingPostMint)
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .ioUnarmed, tccMinted: false) == TapLifecycleStartChrome.preMintNativeLog)
        #expect(TapLifecycleStartChrome.blockedStatus(reason: .ioUnarmed, tccMinted: true) == TapLifecycleStartChrome.postMintArmIO)
        #expect(TapLifecycleStartChrome.preMintNativeLog.contains("mint System Audio Recording"))
        #expect(TapLifecycleStartChrome.preMintNativeLog.hasPrefix("Start "))
        #expect(!(TapLifecycleStartChrome.preMintNativeLog.contains("Play Music")))
        #expect(!(TapLifecycleStartChrome.postMintArmIO.contains("mint System Audio")))
        #expect(TapLifecycleStartChrome.postMintArmIO.contains("arm Source IO"))
        #expect(TapLifecycleStartChrome.postMintArmIO.hasPrefix("Start "))
        #expect(!(TapLifecycleStartChrome.postMintArmIO.contains("Play Music")))

        for line in [
            TapLifecycleStartChrome.preMintNativeLog,
            TapLifecycleStartChrome.postMintArmIO,
            TapLifecycleStartChrome.waitSheet,
            TapLifecycleStartChrome.tapMissingPreMint,
            TapLifecycleStartChrome.tapMissingPostMint,
            "  \(TapLifecycleStartChrome.preMintNativeLog)  ",
        ] {
            #expect(TapLifecycleStartChrome.isStartBlockedWait(line), "\(line)")
        }
        for line in [
            "",
            "Monitoring Music — Start streams to Local DAC",
            "Streaming — Music → Local DAC",
            "Idle — start Music and pick a renderer",
        ] {
            #expect(!(TapLifecycleStartChrome.isStartBlockedWait(line)), "\(line)")
        }

        // Pre-mint wait stays put until mint/arm.
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, minted: false, renderer: "Local DAC") == nil)
        // Minted but still unarmed → drop the mint wording.
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, renderer: "Local DAC") == TapLifecycleStartChrome.postMintArmIO)
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.postMintArmIO, renderer: "Local DAC") == nil)
        // Armed after mint → monitoring (ingest still needs Start).
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, armed: true, renderer: "Local DAC") == "Monitoring Music — Start streams to Local DAC")
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.waitSheet, armed: true, canStart: false, renderer: "Local DAC") == "Waiting for an output sink")
        // Already monitoring-shaped after arm — no rewrite loop.
        #expect(TapLifecycleStartChrome.mintStatus("Monitoring Music — Start streams to Local DAC", armed: true, renderer: "Local DAC") == nil)
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.preMintNativeLog, armed: true, streaming: true, renderer: "Local DAC") == nil)
        // Sheet / missing-tap waits clear the same way once armed.
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.tapMissingPreMint, minted: false, armed: true, renderer: "KA3") == "Monitoring Music — Start streams to KA3")
        #expect(TapLifecycleStartChrome.mintStatus(TapLifecycleStartChrome.tapMissingPreMint, renderer: "KA3") == TapLifecycleStartChrome.postMintArmIO)
    }

    @Test func waitingForOutputClearsWhenCanStartBecomesTrue() {
        for waitStatus in ["Waiting for Media Renderer or DAC…", "Waiting for an output sink"] {
            #expect(TapLifecycleStartChrome.mintStatus(waitStatus, canStart: false, renderer: "Local DAC") == nil)
            let cleared = TapLifecycleStartChrome.mintStatus(waitStatus, canStart: true, renderer: "Local DAC")
            #expect(cleared == "Monitoring Music — Start streams to Local DAC")
            #expect(DashboardStatusBadge.label(cleared ?? "") == nil)
        }
    }

    @Test func macSpeakerCaptionIsBitPerfectOnlyWhenInteger() {
        let speakers = HALHardwareVolumeKind.builtin
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: speakers,
            client: .integer(DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)),
            integerDeclined: false
        ) == "Integer AUHAL · Mac speaker codec/amp")
        for client in [DACHALClientKind.float32, .idle] {
            let line = OutputVolumePathCaption.line(usesHardwareVolume: true, kind: speakers, client: client, integerDeclined: false)
            #expect(line == "Float AUHAL · Mac speaker codec/amp")
            #expect(!(line.contains("bit-perfect")), "\(client)")
        }
        let declined = OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: speakers,
            client: .float32Declined,
            integerDeclined: true
        )
        #expect(declined == "Float AUHAL · Mac speaker codec/amp — integer declined")
        #expect(!(declined.contains("bit-perfect")))
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: false,
            kind: speakers,
            client: .float32,
            integerDeclined: false
        ) == "Quantap PCM gain · built-in codec held at full scale")
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: .usbDAC,
            client: .float32,
            integerDeclined: false
        ) == "PCM bit-perfect · USB DAC chip")
        #expect(OutputVolumePathCaption.line(
            usesHardwareVolume: true,
            kind: .device,
            client: .float32,
            integerDeclined: false
        ) == "Float AUHAL · device HAL volume")
    }

    @Test func dACClientBadgeIsGreenForIntegerAndOrangeForFloat() {
        let integer = DACClientBadgeTone.tone(
            client: .integer(DACIntegerLayout.make(container: 3, bits: 24, alignedHigh: false)),
            integerDeclined: false
        )
        #expect(integer == .integer)
        #expect(DACClientBadgeTone.tone(client: .float32, integerDeclined: false) == .float)
        #expect(DACClientBadgeTone.tone(client: .float32Declined, integerDeclined: true) == .float)
        #expect(DACClientBadgeTone.tone(client: .idle, integerDeclined: true) == .float)
        #expect(DACClientBadgeTone.tone(client: .idle, integerDeclined: false) == .idle)
        #expect(integer.color == Color.green)
        #expect(DACClientBadgeTone.float.color == Color.orange)
    }

    @Test func hopWordsAreGreenForIntegerAndOrangeForFloat() {
        let integers: [HopWidth] = [.int16, .int24, .int16in24, .int16in32, .int24in32, .int32]
        for width in integers {
            #expect(width.isIntegerWord, "\(width.label)")
            #expect(!(width.isFloat), "\(width.label)")
            #expect(HopWordChrome.color(width) == Color.green, "\(width.label)")
        }
        for width in [HopWidth.float32, .float64] {
            #expect(width.isFloat, "\(width.label)")
            #expect(!(width.isIntegerWord), "\(width.label)")
            #expect(HopWordChrome.color(width) == Color.orange, "\(width.label)")
        }
        #expect(HopWordChrome.color(.unknown) == Color.primary)
    }
}
