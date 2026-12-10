@testable import Quantap
import XCTest

final class HALMonitorPickTests: XCTestCase {
    private func device(
        _ id: UInt32,
        _ name: String,
        input: Int = 0,
        output: Int = 2
    ) -> HALAudioDevice {
        HALAudioDevice(
            previewID: id,
            name: name,
            uid: "uid-\(id)",
            inputChannels: input,
            outputChannels: output,
            availableRates: [StreamFormat.dvdRate]
        )
    }

    func testPickableMonitorsOmitDisplayAndWireless() {
        let hdmi = device(0xE50B_0001, "HDMI")
        let hdmiLower = device(0xE50B_0002, "hdmi")
        let displayPort = device(0xE50B_0003, "DisplayPort")
        let airplay = device(0xE50B_0004, "Living Room AirPlay")
        let airplayUpper = device(0xE50B_0005, "AIRPLAY")
        let bluetooth = device(0xE50B_0006, "My Bluetooth Speaker")
        let airpods = device(0xE50B_0007, "AirPods Pro")
        let virtual = device(0xE50B_0008, "Quantap Output")
        let silent = device(0xE50B_0009, "USB DAC Silent", output: 0)
        let loop = device(0xE50B_000A, "BlackHole 2ch", input: 2, output: 2)
        let dac = device(0xE50B_000B, "USB DAC")
        let speakers = device(0xE50B_000C, "MacBook Pro Speakers")
        let pool = [
            hdmi, hdmiLower, displayPort, airplay, airplayUpper, bluetooth, airpods,
            virtual, silent, loop, dac, speakers,
        ]
        for refused in [hdmi, hdmiLower, displayPort, airplay, airplayUpper, bluetooth, airpods] {
            XCTAssertFalse(HALAudioDevice.mayPickAsMonitor(refused), refused.name)
            XCTAssertTrue(HALAudioDevice.outputIsUnsafe(refused), refused.name)
        }
        XCTAssertTrue(HALAudioDevice.mayPickAsMonitor(dac))
        XCTAssertFalse(HALAudioDevice.outputIsUnsafe(dac))
        XCTAssertTrue(HALAudioDevice.mayPickAsMonitor(speakers))
        XCTAssertTrue(HALAudioDevice.outputIsUnsafe(speakers))
        XCTAssertEqual(HALAudioDevice.pickableMonitors(from: pool).map(\.id), [speakers.id, dac.id])
        XCTAssertEqual(HALAudioDevice.pickableMonitors(from: pool, excluding: speakers.id).map(\.id), [dac.id])
        XCTAssertTrue(HALAudioDevice.pickableMonitors(from: [hdmi, airplay, bluetooth]).isEmpty)
        XCTAssertTrue(HALAudioDevice.pickableMonitors(from: [dac], excluding: dac.id).isEmpty)
    }

    @MainActor
    func testSetMonitorOutputRefusesDisplayAndWirelessWithoutRetarget() {
        let session = StreamSession(preview: .idle)
        let dac = device(0xE50B_010B, "USB DAC")
        let speakers = device(0xE50B_010C, "MacBook Pro Speakers")
        let hdmi = device(0xE50B_0101, "HDMI")
        let displayPort = device(0xE50B_0103, "DisplayPort")
        let airplay = device(0xE50B_0104, "Living Room AirPlay")
        let bluetooth = device(0xE50B_0106, "Bluetooth")
        let airpods = device(0xE50B_0107, "AirPods Pro")
        let refused = [hdmi, displayPort, airplay, bluetooth, airpods]
        session.devices.monitorDevices = [dac, speakers] + refused
        session.devices.selectedMonitorID = dac.id
        session.devices.monitorOutputName = dac.displayName
        session.volume.userChoseHardware = true
        XCTAssertEqual(session.devices.listedMonitorDevices.map(\.id), [dac.id, speakers.id])

        session.devices.setMonitorOutput(0)
        session.devices.setMonitorOutput(dac.id)
        session.devices.setMonitorOutput(99)
        for device in refused {
            session.devices.setMonitorOutput(device.id)
            session.devices.applyMonitorOutputSelection(device.id)
            XCTAssertEqual(session.devices.selectedMonitorID, dac.id, device.name)
            XCTAssertEqual(session.devices.monitorOutputName, dac.displayName, device.name)
            XCTAssertTrue(session.volume.userChoseHardware, device.name)
        }

        session.devices.captureKind = .loopback
        session.devices.selectedLoopbackID = speakers.id
        session.devices.setMonitorOutput(speakers.id)
        XCTAssertEqual(session.devices.selectedMonitorID, dac.id)

        session.devices.captureKind = .processTap
        session.devices.setMonitorOutput(speakers.id)
        XCTAssertEqual(session.devices.selectedMonitorID, speakers.id)
        XCTAssertEqual(session.devices.monitorOutputName, speakers.displayName)
        XCTAssertFalse(session.volume.userChoseHardware)

        session.volume.userChoseHardware = true
        session.devices.setMonitorOutput(dac.id)
        XCTAssertEqual(session.devices.selectedMonitorID, dac.id)
        XCTAssertEqual(session.devices.monitorOutputName, dac.displayName)
        XCTAssertFalse(session.volume.userChoseHardware)
    }

    func testCachedUSBTransportResolvesWithoutLiveHALObjectID() {
        var usbDAC = HALAudioDevice(
            previewID: 999_999,
            name: "FiiO KA3",
            uid: "usb-ka3",
            inputChannels: 0,
            outputChannels: 2,
            availableRates: [44_100, 96_000]
        )
        usbDAC.cachedTransportType = kAudioDeviceTransportTypeUSB
        XCTAssertTrue(usbDAC.isUSBTransport)
        XCTAssertTrue(usbDAC.looksLikeExternalDAC)
        XCTAssertFalse(usbDAC.volumeProfile.isUnknown)
        XCTAssertTrue(HALAudioDevice.mayPickAsMonitor(usbDAC))
    }
}
