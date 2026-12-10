import AudioToolbox
import CoreAudio
@testable import Quantap
import XCTest

extension HALDeviceVolumeTests {
    func testSoftwareWantsIntegerClientUnlessDeclined() {
        XCTAssertTrue(wantIntegerClient(usbOwned: false, declined: false, pcmGain: 0.1))
        XCTAssertTrue(wantIntegerClient(usbOwned: false, declined: false, pcmGain: 1))
        XCTAssertFalse(wantIntegerClient(usbOwned: false, declined: true, pcmGain: 0.1))
        XCTAssertTrue(wantIntegerClient(usbOwned: true, declined: false, pcmGain: 1))
        XCTAssertTrue(
            wantIntegerClient(usbOwned: true, declined: false, pcmGain: 0.1),
            "USB asks for integer even when PCM hold is not unity — Feature Unit owns level"
        )
        XCTAssertTrue(
            wantIntegerClient(
                usbOwned: true,
                declined: true,
                analogMuted: true,
                analogScalar: 0,
                pcmGain: 0
            ),
            "USB + declined + mute still asks for integer; skip restart keeps a refused pin float"
        )
        XCTAssertTrue(DACAUHALPolicy.skipsDeclinedUSBRestart(
            analogOwned: true,
            declined: true,
            haveInteger: false,
            physicalNeedsRestamp: false
        ))
        XCTAssertFalse(DACAUHALPolicy.skipsDeclinedUSBRestart(
            analogOwned: true,
            declined: true,
            haveInteger: false,
            physicalNeedsRestamp: true
        ))
        XCTAssertTrue(DACAUHALPolicy.clearsIntegerDecline(wasOwned: false, nowOwned: true))
        XCTAssertTrue(DACAUHALPolicy.clearsIntegerDecline(wasOwned: true, nowOwned: false))
        XCTAssertFalse(DACAUHALPolicy.clearsIntegerDecline(wasOwned: true, nowOwned: true))
        XCTAssertTrue(DACAUHALPolicy.clearsIntegerDeclineOnReadyCommit())
        XCTAssertFalse(
            DACAUHALPolicy.forceIntegerRetryOnReady(declined: true, haveInteger: false),
            "unread egress R is below the PCM floor — no Stop/Start"
        )
        XCTAssertTrue(DACAUHALPolicy.forceIntegerRetryOnReady(declined: true, haveInteger: false, currentRateHz: StreamFormat.cdRate))
        XCTAssertTrue(DACAUHALPolicy.forceIntegerRetryOnReady(declined: false, haveInteger: false, currentRateHz: StreamFormat.cdRate))
        XCTAssertFalse(DACAUHALPolicy.forceIntegerRetryOnReady(declined: false, haveInteger: true))
        // Matched float/declined at R: no AUHAL Stop/Start reconfig.
        XCTAssertFalse(
            DACAUHALPolicy.forceIntegerRetryOnReady(
                declined: true,
                haveInteger: false,
                clockMatched: true,
                clientRateMatched: true,
                declineRateHz: StreamFormat.cdRate,
                currentRateHz: StreamFormat.cdRate
            )
        )
        XCTAssertFalse(
            DACAUHALPolicy.forceIntegerRetryOnReady(
                declined: false,
                haveInteger: false,
                clockMatched: true,
                clientRateMatched: true
            )
        )
        XCTAssertEqual(
            DACAUHALPolicy.integerDeclineChromeReason(status: -10_875, rateHz: 705_600),
            "integer AUHAL declined at 705600 Hz (HAL -10875)"
        )
        XCTAssertEqual(
            DACAUHALPolicy.integerDeclineChromeReason(status: noErr, rateHz: StreamFormat.cdRate),
            "integer AUHAL declined at 44100 Hz"
        )
        XCTAssertEqual(DACAUHALPolicy.volumeModeSwitch(wantInteger: true, haveInteger: true, unitLive: true), .none)
        XCTAssertEqual(DACAUHALPolicy.volumeModeSwitch(wantInteger: true, haveInteger: false, unitLive: true), .adoptInPlace)
    }

    func testIntegerRetryPlanMatchesForceAndAlign() {
        let refuse = DACAUHALPolicy.integerRetryPlan(
            declined: true,
            haveInteger: true,
            clockMatched: false,
            clientRateMatched: false,
            declineRateHz: 0,
            currentRateHz: StreamFormat.cdRate,
            phase: .ready,
            phaseTargetHz: StreamFormat.cdRate,
            ringRate: StreamFormat.cdRate,
            wantRate: StreamFormat.cdRate
        )
        XCTAssertFalse(refuse.forceRestart)
        XCTAssertFalse(refuse.clearDecline)
        XCTAssertFalse(refuse.alignRing)

        let force = DACAUHALPolicy.integerRetryPlan(
            declined: true,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: false,
            declineRateHz: 0,
            currentRateHz: StreamFormat.cdRate,
            phase: .ready,
            phaseTargetHz: StreamFormat.cdRate,
            ringRate: StreamFormat.cdRate,
            wantRate: StreamFormat.cdRate
        )
        XCTAssertTrue(force.forceRestart)
        XCTAssertTrue(force.clearDecline)
        XCTAssertFalse(force.alignRing)

        let align = DACAUHALPolicy.integerRetryPlan(
            declined: true,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: false,
            declineRateHz: 0,
            currentRateHz: StreamFormat.dvdRate,
            phase: .ready,
            phaseTargetHz: StreamFormat.dvdRate,
            ringRate: StreamFormat.cdRate,
            wantRate: StreamFormat.dvdRate
        )
        XCTAssertTrue(align.forceRestart)
        XCTAssertTrue(align.alignRing)
    }
}

/// Calls the C++ integer-client decide; only USB ownership and decline feed it.
private func wantIntegerClient(
    usbOwned: Bool,
    declined: Bool,
    analogMuted _: Bool = false,
    analogScalar _: Float = 1,
    pcmGain _: Float = 1
) -> Bool {
    quantap_dac_auhal_want_integer_client(usbOwned ? 1 : 0, declined ? 1 : 0) != 0
}

extension HALDeviceVolumeTests {
    func testBalanceMapsToCenteredHALPanScalar() {
        XCTAssertEqual(HALDeviceVolume.clampBalance(-80), -50)
        XCTAssertEqual(HALDeviceVolume.clampBalance(80), 50)
        XCTAssertEqual(HALDeviceVolume.panScalar(balance: 0), 0.5, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.panScalar(balance: -50), 0, accuracy: 0.0001)
        XCTAssertEqual(HALDeviceVolume.panScalar(balance: 50), 1, accuracy: 0.0001)
    }

    func testBalanceCommitCoalescesADragIntoOnePanWrite() {
        XCTAssertEqual(quantap_dac_balance_coalesce_seconds(), 0.08, accuracy: 1e-9)
        XCTAssertGreaterThan(quantap_dac_balance_coalesce_seconds(), 0.03, "a 60 Hz drag must not commit per frame")
        XCTAssertLessThan(quantap_dac_balance_coalesce_seconds(), 0.2, "must still feel immediate")
        XCTAssertTrue(quantap_dac_balance_needs_commit(0, 10) != 0)
        XCTAssertFalse(quantap_dac_balance_needs_commit(10, 10) != 0)
        XCTAssertFalse(quantap_dac_balance_needs_commit(50, 80) != 0, "clamped 80 → 50 is the published value")
        XCTAssertTrue(quantap_dac_balance_needs_commit(-50, 80) != 0)
    }

    func testFiiOKAFamilyDetectionAndHALExtrasSummary() {
        XCTAssertTrue(HALDeviceVolume.looksLikeFiiOKAFamily(name: "FiiO KA3"))
        XCTAssertTrue(HALDeviceVolume.looksLikeFiiOKAFamily(name: "KA3", uid: "AppleUSBAudioEngine:FiiO"))
        XCTAssertFalse(HALDeviceVolume.looksLikeFiiOKAFamily(name: "MacBook Pro Speakers"))
        var extras = HALDeviceExtras(hasVolume: true, hasMute: true, hasStereoPan: true, clockSourceCount: 1, fiioKAFamily: true)
        XCTAssertEqual(extras.halSummary, "vol · mute · pan")
        XCTAssertTrue(extras.fiioHIDSummary.contains("plug the KA"))
        extras.fiioKAFamily = false
        extras.fiioHID = nil
        XCTAssertEqual(extras.fiioHIDSummary, "")
        XCTAssertEqual(DACVolumeProfile.resolve(hasHardwareVolumeMap: true), .measured(analogStages: 1))
        XCTAssertEqual(DACVolumeProfile.resolve(looksLikeBuiltin: true), .builtin)
        XCTAssertEqual(DACVolumeProfile.resolve(looksLikeBuiltin: true, hasHardwareVolumeMap: true), .builtin)
        XCTAssertTrue(DACVolumeProfile.resolve().isUnknown)
        XCTAssertEqual(DACVolumeProfile.resolve(hasHardwareVolumeMap: true).analogStages, 1)
        XCTAssertFalse(DACVolumeProfile.allowsAutoSelect(profile: .unknown))
        XCTAssertTrue(DACVolumeProfile.allowsAutoSelect(profile: .measured(analogStages: 2)))
        XCTAssertTrue(DACVolumeProfile.allowsAutoSelect(profile: .builtin))

        XCTAssertEqual(FiiOHID.classify(usagePage: 0x0C, usage: 1, descriptor: FiiOHID.ka3ReportDescriptor), .consumerRemote)
        XCTAssertEqual(FiiOHID.ka3ReportDescriptor.count, 43)
        XCTAssertFalse(FiiOHID.looksLikeFiiOVendorDescriptor(FiiOHID.ka3ReportDescriptor))
        let live = FiiOHID.Snapshot(
            vendorID: 0x2972,
            productID: 0x53,
            product: "FiiO KA3",
            usagePage: 12,
            usage: 1,
            maxInput: 8,
            maxOutput: 7,
            maxFeature: 0,
            reportDescriptor: FiiOHID.ka3ReportDescriptor,
            outputStatus: [0x02, 0x1F, 0x00, 0x00, 0x00, 0x84, 0x41],
            kind: .consumerRemote
        )
        XCTAssertTrue(live.summary.contains("Consumer Control"))
        XCTAssertTrue(live.summary.contains("02 1f 00 00 00 84 41"))
        extras.fiioHID = live
        extras.fiioKAFamily = true
        XCTAssertEqual(extras.fiioHIDSummary, live.summary)
    }
}
