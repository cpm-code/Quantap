import Foundation
@testable import Quantap
import XCTest

@MainActor
final class DSPRestoreHostNestTests: XCTestCase {
    func testRestoreDSPAdoptsStoredSettingsThroughTheNestedFlow() {
        let defaults = UserDefaults.standard
        let keys = [
            StreamSession.isUpsamplingEnabledKey,
            StreamSession.upsampleFilterLengthKey,
            StreamSession.upsampleMultiplierModeKey,
            StreamSession.dspDitherKey,
            StreamSession.dspConvolveKey,
            StreamSession.dspSoloDeltaKey,
            StreamSession.dspLimitCeilingDbKey,
        ]
        let saved = keys.map { defaults.object(forKey: $0) }
        defer {
            for pair in zip(keys, saved) {
                if let value = pair.1 {
                    defaults.set(value, forKey: pair.0)
                } else {
                    defaults.removeObject(forKey: pair.0)
                }
            }
        }
        defaults.set(true, forKey: StreamSession.isUpsamplingEnabledKey)
        defaults.set(DSPSincKernel.TapLength.k64, forKey: StreamSession.upsampleFilterLengthKey)
        let session = StreamSession(preview: .idle)
        // restoreDSP turns DSP on in the app-wide Control slot; switch it back off
        // so later tests that read the shared Source→Sink DSP chrome start clean.
        defer { session.setUpsamplingEnabled(false, persist: false) }
        session.dsp.isUpsamplingEnabled = false
        session.dsp.upsampleFilterLength = DSPSincKernel.TapLength.default
        session.restoreDSP()
        XCTAssertTrue(session.dsp.isUpsamplingEnabled)
        XCTAssertEqual(session.dsp.upsampleFilterLength, DSPSincKernel.TapLength.k64)
        XCTAssertTrue(session.dspSettings.isUpsamplingEnabled)
        XCTAssertEqual(session.dspSettings.upsampleFilterLength, DSPSincKernel.TapLength.k64)
        session.restoreDSP()
        XCTAssertTrue(session.dsp.isUpsamplingEnabled)
        XCTAssertEqual(session.dsp.upsampleFilterLength, DSPSincKernel.TapLength.k64)
    }
}
