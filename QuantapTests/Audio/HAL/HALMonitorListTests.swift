@testable import Quantap
import XCTest

final class HALMonitorListTests: XCTestCase {
    func testKeepsPreviousWhenStillListed() {
        let devices: [(id: UInt32, uid: String)] = [
            (11, "usb-fiio"),
            (22, "builtin"),
        ]
        XCTAssertEqual(HALMonitorList.resolveID(previous: 11, devices: devices, preferredUID: "builtin"), 11)
    }

    func testFallsBackToStoredUIDAfterUnplug() {
        let afterUnplug: [(id: UInt32, uid: String)] = [
            (22, "builtin"),
        ]
        XCTAssertEqual(HALMonitorList.resolveID(previous: 11, devices: afterUnplug, preferredUID: "usb-fiio"), 22)
        let afterReplug: [(id: UInt32, uid: String)] = [
            (33, "usb-fiio"),
            (22, "builtin"),
        ]
        XCTAssertEqual(HALMonitorList.resolveID(previous: 11, devices: afterReplug, preferredUID: "usb-fiio"), 33)
    }

    func testMissingDeviceIsNotSelected() {
        let devices: [(id: UInt32, uid: String)] = [(22, "builtin")]
        XCTAssertFalse(HALMonitorList.contains(11, devices: devices))
        XCTAssertTrue(HALMonitorList.contains(22, devices: devices))
        XCTAssertEqual(HALMonitorList.resolveID(previous: 11, devices: devices, fallback: 22), 22)
        XCTAssertEqual(HALMonitorList.resolveID(previous: 11, devices: [], preferredUID: "usb-fiio"), 0)
    }

    func testStoredPreferredUnsafeOutputIsNotUsable() {
        let hdmi = HALAudioDevice(
            previewID: 1,
            name: "HDMI",
            uid: "hdmi",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.dvdRate]
        )
        let airplay = HALAudioDevice(
            previewID: 3,
            name: "Living Room AirPlay",
            uid: "airplay",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.cdRate]
        )
        let dac = HALAudioDevice(
            previewID: 2,
            name: "USB DAC",
            uid: "usb-dac",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.cdRate, 96_000]
        )
        XCTAssertNil(HALAudioDevice.usablePreferredUID(stored: "hdmi", in: [hdmi, dac]))
        XCTAssertNil(HALAudioDevice.usablePreferredUID(stored: "airplay", in: [airplay, dac]))
        XCTAssertEqual(HALAudioDevice.usablePreferredUID(stored: "usb-dac", in: [hdmi, dac]), "usb-dac")
        XCTAssertEqual(
            HALAudioDevice.resolvedMonitorID(
                previous: 0,
                devices: [hdmi, dac],
                preferredUID: HALAudioDevice.usablePreferredUID(stored: "hdmi", in: [hdmi, dac])
            ),
            dac.id
        )
    }

    func testResolvedMonitorSkipsAnUnsafeFirstDevice() {
        let hdmi = HALAudioDevice(
            previewID: 1,
            name: "HDMI",
            uid: "hdmi",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.dvdRate]
        )
        let airplay = HALAudioDevice(
            previewID: 3,
            name: "AirPlay",
            uid: "airplay",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.cdRate]
        )
        let dac = HALAudioDevice(
            previewID: 2,
            name: "USB DAC",
            uid: "usb-dac",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [StreamFormat.cdRate, 96_000]
        )
        XCTAssertTrue(HALAudioDevice.outputIsUnsafe(hdmi))
        XCTAssertTrue(HALAudioDevice.outputIsUnsafe(airplay))
        XCTAssertFalse(HALAudioDevice.outputIsUnsafe(dac))
        XCTAssertEqual(HALAudioDevice.resolvedMonitorID(previous: 0, devices: [hdmi, dac], preferredUID: nil), dac.id)
        XCTAssertEqual(HALAudioDevice.resolvedMonitorID(previous: hdmi.id, devices: [hdmi, dac], preferredUID: nil), dac.id)
        XCTAssertEqual(HALAudioDevice.resolvedMonitorID(previous: airplay.id, devices: [airplay, dac], preferredUID: nil), dac.id)
        XCTAssertEqual(HALAudioDevice.resolvedMonitorID(previous: dac.id, devices: [hdmi, dac], preferredUID: nil), dac.id)
        XCTAssertEqual(HALAudioDevice.resolvedMonitorID(previous: 0, devices: [hdmi], preferredUID: nil), 0)
    }

    func testNewDeviceAppearsAsFirstWhenNothingPreferred() {
        let devices: [(id: UInt32, uid: String)] = [
            (44, "usb-new"),
            (22, "builtin"),
        ]
        XCTAssertEqual(HALMonitorList.resolveID(previous: 0, devices: devices), 44)
    }

    func testAlertRouteCaptionNamesSystemOutput() {
        XCTAssertEqual(HALMonitorList.alertRouteCaption(deviceName: "—"), "Alerts on System Output")
        XCTAssertEqual(
            HALMonitorList.alertRouteCaption(deviceName: "MacBook Pro Speakers"),
            "Alerts on System Output (MacBook Pro Speakers)"
        )
    }

    func testCaptureKindProcessTapIsMusicOnly() {
        XCTAssertEqual(CaptureKind.processTap.menuLabel, "Apple Music only")
        XCTAssertEqual(CaptureKind.processTap.id, CaptureKind.processTap.persistName)
        // `.loopback` remains for Mix HAL AUHAL, not as a capture-source picker.
        XCTAssertEqual(CaptureKind.allCases, [.processTap, .loopback])
        XCTAssertEqual(CaptureKind.loopback.id, CaptureKind.loopback.persistName)
    }

    func testCaptureSourcesAvailableMusicOnly() {
        let sources = AudioCaptureSource.available()
        XCTAssertFalse(sources.isEmpty)
        XCTAssertTrue(sources.allSatisfy(\.isMusic), "product capture lists Music only, not other apps or loopbacks")
        XCTAssertEqual(sources.count, 1)
        XCTAssertEqual(AudioCaptureSource.music.id, "app:\(AppleMusicBundle.music.rawValue)")
        XCTAssertTrue(AudioCaptureSource.music.isMusic)
    }

    func testDACRetargetJobKindAllCases() {
        XCTAssertEqual(DACRetargetJobKind.allCases, [.deviceList, .dacPick, .pipeRetarget])
    }

    func testDACRetargetGenerationBumpAdvancesAndWraps() {
        var gen: UInt64 = 0
        XCTAssertEqual(DACRetargetGeneration.bump(&gen), 1)
        XCTAssertEqual(gen, 1)
        XCTAssertEqual(DACRetargetGeneration.bump(&gen), 2)
        XCTAssertEqual(gen, 2)
        gen = .max
        XCTAssertEqual(DACRetargetGeneration.bump(&gen), 0)
        XCTAssertEqual(gen, 0)
    }

    func testDACRetargetGenerationShouldAbortEveryBranch() {
        let gens: [UInt64] = [0, 1, 2, .max]
        for cancelled in [false, true] {
            for job in gens {
                for current in gens {
                    XCTAssertEqual(
                        DACRetargetGeneration.shouldAbort(
                            jobGeneration: job,
                            currentGeneration: current,
                            cancelled: cancelled
                        ),
                        cancelled || job != current,
                        "job=\(job) current=\(current) cancelled=\(cancelled)"
                    )
                }
            }
        }
    }

    func testDACRetargetGenerationSupersedesEveryPair() {
        for incoming in DACRetargetJobKind.allCases {
            for running in DACRetargetJobKind.allCases {
                let want: Bool = switch incoming {
                case .deviceList:
                    running == .deviceList
                case .dacPick:
                    true
                case .pipeRetarget:
                    running != .deviceList
                }
                XCTAssertEqual(
                    DACRetargetGeneration.supersedes(incoming: incoming, running: running),
                    want,
                    "incoming=\(incoming) running=\(running)"
                )
            }
        }
    }

    func testMonitorDeviceRefreshActionEveryBranch() {
        for action in MonitorDeviceRefreshAction.allCases {
            XCTAssertEqual(MonitorDeviceRefreshAction(cCode: policyCode(action)), action)
        }
        func refreshAction(
            previousGone: Bool,
            uidReappeared: Bool,
            usesLocalDAC: Bool,
            previousUID: String,
            newUID: String
        ) -> MonitorDeviceRefreshAction {
            MonitorDeviceRefreshAction(
                cCode: quantap_hal_monitor_refresh_action(
                    previousGone ? 1 : 0,
                    uidReappeared ? 1 : 0,
                    usesLocalDAC ? 1 : 0,
                    previousUID != newUID ? 1 : 0,
                    newUID.isEmpty ? 0 : 1
                )
            )
        }
        XCTAssertEqual(
            refreshAction(
                previousGone: true,
                uidReappeared: false,
                usesLocalDAC: false,
                previousUID: "a",
                newUID: "b"
            ),
            .unplug
        )
        XCTAssertEqual(
            refreshAction(
                previousGone: true,
                uidReappeared: true,
                usesLocalDAC: false,
                previousUID: "a",
                newUID: "b"
            ),
            .replug
        )
        XCTAssertEqual(
            refreshAction(
                previousGone: false,
                uidReappeared: false,
                usesLocalDAC: true,
                previousUID: "builtin",
                newUID: "usb-fiio"
            ),
            .preferredAppearHandshake
        )
        XCTAssertEqual(
            refreshAction(
                previousGone: false,
                uidReappeared: false,
                usesLocalDAC: true,
                previousUID: "usb-fiio",
                newUID: "usb-fiio"
            ),
            .none
        )
    }
}
