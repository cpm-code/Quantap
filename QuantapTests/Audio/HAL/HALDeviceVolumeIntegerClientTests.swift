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
        #expect(DACAUHALPolicy.integerDeclineChromeReason(status: -10_875, rateHz: 705_600) == "integer AUHAL declined at 705600 Hz (HAL -10875)")
        #expect(DACAUHALPolicy.integerDeclineChromeReason(status: noErr, rateHz: StreamFormat.cdRate) == "integer AUHAL declined at 44100 Hz")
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

    @Test func halExtrasSummaryAndDACVolumeProfile() {
        let extras = HALDeviceExtras(hasVolume: true, hasMute: true, hasStereoPan: true, clockSourceCount: 1)
        #expect(extras.halSummary == "vol · mute · pan")
        #expect(DACVolumeProfile.resolve(hasHardwareVolumeMap: true) == .measured(analogStages: 1))
        #expect(DACVolumeProfile.resolve(looksLikeBuiltin: true) == .builtin)
        #expect(DACVolumeProfile.resolve(looksLikeBuiltin: true, hasHardwareVolumeMap: true) == .builtin)
        #expect(DACVolumeProfile.resolve().isUnknown)
        #expect(DACVolumeProfile.resolve(hasHardwareVolumeMap: true).analogStages == 1)
    }
}
