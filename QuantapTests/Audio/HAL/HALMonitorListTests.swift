@testable import Quantap
import Testing

struct HALMonitorListTests {
    @Test func keepsPreviousWhenStillListed() {
        let devices: [(id: UInt32, uid: String)] = [
            (11, "usb-fiio"),
            (22, "builtin"),
        ]
        #expect(HALMonitorList.resolveID(previous: 11, devices: devices, preferredUID: "builtin") == 11)
    }

    @Test func fallsBackToStoredUIDAfterUnplug() {
        let afterUnplug: [(id: UInt32, uid: String)] = [
            (22, "builtin"),
        ]
        #expect(HALMonitorList.resolveID(previous: 11, devices: afterUnplug, preferredUID: "usb-fiio") == 22)
        let afterReplug: [(id: UInt32, uid: String)] = [
            (33, "usb-fiio"),
            (22, "builtin"),
        ]
        #expect(HALMonitorList.resolveID(previous: 11, devices: afterReplug, preferredUID: "usb-fiio") == 33)
    }

    @Test func missingDeviceIsNotSelected() {
        let devices: [(id: UInt32, uid: String)] = [(22, "builtin")]
        #expect(!(HALMonitorList.contains(11, devices: devices)))
        #expect(HALMonitorList.contains(22, devices: devices))
        #expect(HALMonitorList.resolveID(previous: 11, devices: devices, fallback: 22) == 22)
        #expect(HALMonitorList.resolveID(previous: 11, devices: [], preferredUID: "usb-fiio") == 0)
    }

    @Test func storedPreferredUnsafeOutputIsNotUsable() {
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
        #expect(HALAudioDevice.usablePreferredUID(stored: "hdmi", in: [hdmi, dac]) == nil)
        #expect(HALAudioDevice.usablePreferredUID(stored: "airplay", in: [airplay, dac]) == nil)
        #expect(HALAudioDevice.usablePreferredUID(stored: "usb-dac", in: [hdmi, dac]) == "usb-dac")
        #expect(HALAudioDevice.resolvedMonitorID(
            previous: 0,
            devices: [hdmi, dac],
            preferredUID: HALAudioDevice.usablePreferredUID(stored: "hdmi", in: [hdmi, dac])
        ) == dac.id)
    }

    @Test func resolvedMonitorSkipsAnUnsafeFirstDevice() {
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
        #expect(HALAudioDevice.outputIsUnsafe(hdmi))
        #expect(HALAudioDevice.outputIsUnsafe(airplay))
        #expect(!(HALAudioDevice.outputIsUnsafe(dac)))
        #expect(HALAudioDevice.resolvedMonitorID(previous: 0, devices: [hdmi, dac], preferredUID: nil) == dac.id)
        #expect(HALAudioDevice.resolvedMonitorID(previous: hdmi.id, devices: [hdmi, dac], preferredUID: nil) == dac.id)
        #expect(HALAudioDevice.resolvedMonitorID(previous: airplay.id, devices: [airplay, dac], preferredUID: nil) == dac.id)
        #expect(HALAudioDevice.resolvedMonitorID(previous: dac.id, devices: [hdmi, dac], preferredUID: nil) == dac.id)
        #expect(HALAudioDevice.resolvedMonitorID(previous: 0, devices: [hdmi], preferredUID: nil) == 0)
    }

    @Test func newDeviceAppearsAsFirstWhenNothingPreferred() {
        let devices: [(id: UInt32, uid: String)] = [
            (44, "usb-new"),
            (22, "builtin"),
        ]
        #expect(HALMonitorList.resolveID(previous: 0, devices: devices) == 44)
    }

    @Test func alertRouteCaptionNamesSystemOutput() {
        #expect(HALMonitorList.alertRouteCaption(deviceName: "—") == "Alerts on System Output")
        #expect(HALMonitorList.alertRouteCaption(deviceName: "MacBook Pro Speakers") == "Alerts on System Output (MacBook Pro Speakers)")
    }

    @Test func captureKindProcessTapIsMusicOnly() {
        #expect(CaptureKind.processTap.menuLabel == "Apple Music only")
        #expect(CaptureKind.processTap.id == CaptureKind.processTap.persistName)
        // `.loopback` remains for Mix HAL AUHAL, not as a capture-source picker.
        #expect(CaptureKind.allCases == [.processTap, .loopback])
        #expect(CaptureKind.loopback.id == CaptureKind.loopback.persistName)
    }

    @Test func captureSourcesAvailableMusicOnly() {
        let sources = AudioCaptureSource.available()
        #expect(!(sources.isEmpty))
        let allSatisfyKeyPath1 = sources.allSatisfy(\.isMusic)
        #expect(allSatisfyKeyPath1, "product capture lists Music only, not other apps or loopbacks")
        #expect(sources.count == 1)
        #expect(AudioCaptureSource.music.id == "app:\(AppleMusicBundle.music.rawValue)")
        #expect(AudioCaptureSource.music.isMusic)
    }

    @Test func dACRetargetJobKindAllCases() {
        #expect(DACRetargetJobKind.allCases == [.deviceList, .dacPick, .pipeRetarget])
    }

    @Test func dACRetargetGenerationBumpAdvancesAndWraps() {
        var gen: UInt64 = 0
        #expect(DACRetargetGeneration.bump(&gen) == 1)
        #expect(gen == 1)
        #expect(DACRetargetGeneration.bump(&gen) == 2)
        #expect(gen == 2)
        gen = .max
        #expect(DACRetargetGeneration.bump(&gen) == 0)
        #expect(gen == 0)
    }

    @Test func dACRetargetGenerationShouldAbortEveryBranch() {
        let gens: [UInt64] = [0, 1, 2, .max]
        for cancelled in [false, true] {
            for job in gens {
                for current in gens {
                    #expect(DACRetargetGeneration.shouldAbort(
                        jobGeneration: job,
                        currentGeneration: current,
                        cancelled: cancelled
                    ) == (cancelled || job != current), "job=\(job) current=\(current) cancelled=\(cancelled)")
                }
            }
        }
    }

    @Test func dACRetargetGenerationSupersedesEveryPair() {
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
                #expect(DACRetargetGeneration.supersedes(incoming: incoming, running: running) == want, "incoming=\(incoming) running=\(running)")
            }
        }
    }

    @Test func monitorDeviceRefreshActionEveryBranch() {
        for action in MonitorDeviceRefreshAction.allCases {
            #expect(MonitorDeviceRefreshAction(cCode: policyCode(action)) == action)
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
        #expect(refreshAction(
            previousGone: true,
            uidReappeared: false,
            usesLocalDAC: false,
            previousUID: "a",
            newUID: "b"
        ) == .unplug)
        #expect(refreshAction(
            previousGone: true,
            uidReappeared: true,
            usesLocalDAC: false,
            previousUID: "a",
            newUID: "b"
        ) == .replug)
        #expect(refreshAction(
            previousGone: false,
            uidReappeared: false,
            usesLocalDAC: true,
            previousUID: "builtin",
            newUID: "usb-fiio"
        ) == .preferredAppearHandshake)
        #expect(refreshAction(
            previousGone: false,
            uidReappeared: false,
            usesLocalDAC: true,
            previousUID: "usb-fiio",
            newUID: "usb-fiio"
        ) == .none)
    }
}
