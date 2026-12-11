import AudioToolbox
import CoreAudio
@testable import Quantap
import Testing

extension HALDeviceVolumeTests {
    @Test func softwareWantsIntegerClientUnlessDeclined() {
        #expect(wantIntegerClient(usbOwned: false, declined: false, pcmGain: 0.1))
        #expect(wantIntegerClient(usbOwned: false, declined: false, pcmGain: 1))
        #expect(!wantIntegerClient(usbOwned: false, declined: true, pcmGain: 0.1))
        #expect(wantIntegerClient(usbOwned: true, declined: false, pcmGain: 1))
        #expect(wantIntegerClient(usbOwned: true, declined: false, pcmGain: 0.1), "USB asks for integer even when PCM hold is not unity — Feature Unit owns level")
        #expect(wantIntegerClient(
            usbOwned: true,
            declined: true,
            analogMuted: true,
            analogScalar: 0,
            pcmGain: 0
        ), "USB + declined + mute still asks for integer; skip restart keeps a refused pin float")
        #expect(DACAUHALPolicy.skipsDeclinedUSBRestart(
            analogOwned: true,
            declined: true,
            haveInteger: false,
            physicalNeedsRestamp: false
        ))
        #expect(!(DACAUHALPolicy.skipsDeclinedUSBRestart(
            analogOwned: true,
            declined: true,
            haveInteger: false,
            physicalNeedsRestamp: true
        )))
        #expect(DACAUHALPolicy.clearsIntegerDecline(wasOwned: false, nowOwned: true))
        #expect(DACAUHALPolicy.clearsIntegerDecline(wasOwned: true, nowOwned: false))
        #expect(!(DACAUHALPolicy.clearsIntegerDecline(wasOwned: true, nowOwned: true)))
        #expect(DACAUHALPolicy.clearsIntegerDeclineOnReadyCommit())
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(declined: true, haveInteger: false)), "unread egress R is below the PCM floor — no Stop/Start")
        #expect(DACAUHALPolicy.forceIntegerRetryOnReady(declined: true, haveInteger: false, currentRateHz: StreamFormat.cdRate))
        #expect(DACAUHALPolicy.forceIntegerRetryOnReady(declined: false, haveInteger: false, currentRateHz: StreamFormat.cdRate))
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(declined: false, haveInteger: true)))
        // Matched float/declined at R: no AUHAL Stop/Start reconfig.
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: true,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: true,
            declineRateHz: StreamFormat.cdRate,
            currentRateHz: StreamFormat.cdRate
        )))
        #expect(!(DACAUHALPolicy.forceIntegerRetryOnReady(
            declined: false,
            haveInteger: false,
            clockMatched: true,
            clientRateMatched: true
        )))
        #expect(DACAUHALPolicy.integerDeclineChromeReason(status: -10_875, rateHz: 705_600) == "integer AUHAL declined at 705600 Hz (HAL -10875)")
        #expect(DACAUHALPolicy.integerDeclineChromeReason(status: noErr, rateHz: StreamFormat.cdRate) == "integer AUHAL declined at 44100 Hz")
        #expect(DACAUHALPolicy.volumeModeSwitch(wantInteger: true, haveInteger: true, unitLive: true) == .none)
        #expect(DACAUHALPolicy.volumeModeSwitch(wantInteger: true, haveInteger: false, unitLive: true) == .adoptInPlace)
    }

    @Test func integerRetryPlanMatchesForceAndAlign() {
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
        #expect(!(refuse.forceRestart))
        #expect(!(refuse.clearDecline))
        #expect(!(refuse.alignRing))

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
        #expect(force.forceRestart)
        #expect(force.clearDecline)
        #expect(!(force.alignRing))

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
        #expect(align.forceRestart)
        #expect(align.alignRing)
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
    @Test func balanceMapsToCenteredHALPanScalar() {
        #expect(HALDeviceVolume.clampBalance(-80) == -50)
        #expect(HALDeviceVolume.clampBalance(80) == 50)
        #expect(abs((HALDeviceVolume.panScalar(balance: 0)) - 0.5) <= 0.0001)
        #expect(abs((HALDeviceVolume.panScalar(balance: -50)) - 0) <= 0.0001)
        #expect(abs((HALDeviceVolume.panScalar(balance: 50)) - 1) <= 0.0001)
    }

    @Test func balanceCommitCoalescesADragIntoOnePanWrite() {
        #expect(abs(quantap_dac_balance_coalesce_seconds() - 0.08) <= 1e-9)
        #expect(quantap_dac_balance_coalesce_seconds() > 0.03, "a 60 Hz drag must not commit per frame")
        #expect(quantap_dac_balance_coalesce_seconds() < 0.2, "must still feel immediate")
        #expect(quantap_dac_balance_needs_commit(0, 10) != 0)
        #expect(!(quantap_dac_balance_needs_commit(10, 10) != 0))
        #expect(!(quantap_dac_balance_needs_commit(50, 80) != 0), "clamped 80 → 50 is the published value")
        #expect(quantap_dac_balance_needs_commit(-50, 80) != 0)
    }

    @Test func fiiOKAFamilyDetectionAndHALExtrasSummary() {
        #expect(HALDeviceVolume.looksLikeFiiOKAFamily(name: "FiiO KA3"))
        #expect(HALDeviceVolume.looksLikeFiiOKAFamily(name: "KA3", uid: "AppleUSBAudioEngine:FiiO"))
        #expect(!(HALDeviceVolume.looksLikeFiiOKAFamily(name: "MacBook Pro Speakers")))
        var extras = HALDeviceExtras(hasVolume: true, hasMute: true, hasStereoPan: true, clockSourceCount: 1, fiioKAFamily: true)
        #expect(extras.halSummary == "vol · mute · pan")
        #expect(extras.fiioHIDSummary.contains("plug the KA"))
        extras.fiioKAFamily = false
        extras.fiioHID = nil
        #expect(extras.fiioHIDSummary == "")
        #expect(DACVolumeProfile.resolve(hasHardwareVolumeMap: true) == .measured(analogStages: 1))
        #expect(DACVolumeProfile.resolve(looksLikeBuiltin: true) == .builtin)
        #expect(DACVolumeProfile.resolve(looksLikeBuiltin: true, hasHardwareVolumeMap: true) == .builtin)
        #expect(DACVolumeProfile.resolve().isUnknown)
        #expect(DACVolumeProfile.resolve(hasHardwareVolumeMap: true).analogStages == 1)
        #expect(!(DACVolumeProfile.allowsAutoSelect(profile: .unknown)))
        #expect(DACVolumeProfile.allowsAutoSelect(profile: .measured(analogStages: 2)))
        #expect(DACVolumeProfile.allowsAutoSelect(profile: .builtin))

        #expect(FiiOHID.classify(usagePage: 0x0C, usage: 1, descriptor: FiiOHID.ka3ReportDescriptor) == .consumerRemote)
        #expect(FiiOHID.ka3ReportDescriptor.count == 43)
        #expect(!(FiiOHID.looksLikeFiiOVendorDescriptor(FiiOHID.ka3ReportDescriptor)))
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
        #expect(live.summary.contains("Consumer Control"))
        #expect(live.summary.contains("02 1f 00 00 00 84 41"))
        extras.fiioHID = live
        extras.fiioKAFamily = true
        #expect(extras.fiioHIDSummary == live.summary)
    }
}
