import Foundation
@testable import Quantap
import Testing

@MainActor
@Suite("DSD DoP Persistence & Eligibility")
struct DSDDoPTests {
    private func makeSession(
        dacUID: String = "usb-dac-1",
        dacID: UInt32 = 77,
        rates: [Double] = [44_100, 88_200, 176_400, 192_000, 352_800, 705_600],
        bitDepths: [Int] = [24, 32]
    ) -> StreamSession {
        let session = StreamSession(liveRuntimeWithoutHAL: true)
        session.lan.setOutputModeState(.localDAC)
        let dev = HALAudioDevice(id: dacID, name: "Test DAC", uid: dacUID, inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices = [dev]
        session.devices.setSelectedMonitorID(dacID)
        session.devices.dacCaps = RendererCapabilities(rates: rates, bitDepths: bitDepths, channels: 2)
        session.setUpsamplingEnabled(false, persist: false)
        return session
    }

    @Test("Per-DAC UID persistence stores and restores DoP opt-in")
    func perDACPersistence() throws {
        let suite = "com.quantap.tests.dop.\(UUID().uuidString)"
        let defaults = try #require(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }

        let session = makeSession(dacUID: "dac-a", dacID: 1)
        #expect(!session.isCurrentDACDoPEnabled)

        session.setCurrentDACDoPEnabled(true, defaults: defaults)
        #expect(session.isCurrentDACDoPEnabled)

        let devB = HALAudioDevice(id: 2, name: "DAC B", uid: "dac-b", inputChannels: 0, outputChannels: 2)
        session.devices.monitorDevices.append(devB)
        session.devices.setSelectedMonitorID(2)
        #expect(!session.isCurrentDACDoPEnabled)

        let raw = try #require(defaults.data(forKey: StreamSession.dacDoPEnabledByUIDKey))
        let decoded = try JSONDecoder().decode([String: Bool].self, from: raw)
        #expect(decoded == ["dac-a": true])

        let restored = makeSession(dacUID: "dac-a", dacID: 1)
        restored.devices.setDoPEnabledByDACUID(decoded)
        #expect(restored.isCurrentDACDoPEnabled)
    }

    @Test("resolveFilePlaybackConfig enables DoP for DSD64, DSD128, DSD256 when eligible")
    func enablesDoPForSupportedDSD() {
        let session = makeSession()
        session.devices.setDoPEnabledByDACUID(["usb-dac-1": true])

        for (codec, rate) in [("DSD64", 176_400.0), ("DSD128", 352_800.0), ("DSD256", 705_600.0)] {
            #expect(LocalAudioFileInfo.dopCarrierRate(forCodec: codec) == rate)
            let cfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: rate, codec: codec)
            #expect(cfg.dopEnabled)
        }
    }

    @Test("resolveFilePlaybackConfig falls back when ineligible")
    func fallbackWhenIneligible() {
        let session = makeSession()

        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 176_400, codec: "DSD64").dopEnabled)

        session.devices.setDoPEnabledByDACUID(["usb-dac-1": true])

        session.setUpsamplingEnabled(true, persist: false)
        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 176_400, codec: "DSD64").dopEnabled)
        session.setUpsamplingEnabled(false, persist: false)

        session.lan.setOutputModeState(.remoteRenderer)
        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 176_400, codec: "DSD64").dopEnabled)
        session.lan.setOutputModeState(.localDAC)

        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 176_400, codec: "FLAC").dopEnabled)
        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 1_411_200, codec: "DSD512").dopEnabled)

        session.devices.dacCaps = RendererCapabilities(rates: [44_100, 88_200, 96_000, 192_000], bitDepths: [24], channels: 2)
        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 176_400, codec: "DSD64").dopEnabled)
        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 352_800, codec: "DSD128").dopEnabled)
    }

    @Test("resolvedPipeFormat uses DoP carrier rate and 24/32-bit width")
    func resolvedPipeFormatForDoP() {
        let lib = LocalLibraryController()
        let info = LocalAudioFileInfo(sampleRate: 176_400, bitsPerSample: 24, channels: 2, totalFrames: 176_400, codec: "DSD64")
        #expect(info.isDSD)

        let cfg24 = DownstreamPlaybackConfig(outputDevice: 1, endpointBits: 24, dspOn: false, multiplier: 1, dopEnabled: true)
        let fmt24 = lib.resolvedPipeFormat(for: info, config: cfg24)
        #expect(fmt24.sampleRate == 176_400)
        #expect(fmt24.bitDepth == 24)

        let cfg32 = DownstreamPlaybackConfig(outputDevice: 1, endpointBits: 32, always32BitPipe: true, dspOn: false, multiplier: 1, dopEnabled: true)
        let fmt32 = lib.resolvedPipeFormat(for: info, config: cfg32)
        #expect(fmt32.sampleRate == 176_400)
        #expect(fmt32.bitDepth == 32)
    }

    @Test("48k-family DSD uses 192/384/768 kHz DoP carrier rates")
    func carrierRatesFor48kFamily() {
        let session = makeSession(rates: [48_000, 96_000, 192_000, 384_000, 768_000], bitDepths: [24])
        session.devices.setDoPEnabledByDACUID(["usb-dac-1": true])

        for (codec, rate) in [("DSD64", 192_000.0), ("DSD128", 384_000.0), ("DSD256", 768_000.0)] {
            #expect(LocalAudioFileInfo.dopCarrierRate(forCodec: codec, sampleRate: rate) == rate)
            let info = LocalAudioFileInfo(sampleRate: rate, bitsPerSample: 24, channels: 2, totalFrames: 192_000, codec: codec)
            #expect(info.dopCarrierRate == rate)
            let cfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: rate, codec: codec)
            #expect(cfg.dopEnabled)
        }
        #expect(LocalAudioFileInfo.dopCarrierRate(forCodec: "DSD64", sampleRate: 176_400) == 176_400)
    }

    @Test("16-bit-only DAC falls back instead of enabling DoP")
    func sixteenBitOnlyDACFallsBack() {
        let session = makeSession(rates: [176_400, 352_800, 705_600], bitDepths: [16])
        session.devices.setDoPEnabledByDACUID(["usb-dac-1": true])
        session.dsp.always24BitPipe = true
        let cfg = session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 176_400, codec: "DSD64")
        #expect(!cfg.dopEnabled)
    }

    @Test("Software volume controls are locked to binary mute during DoP")
    func softwareVolumeLockedDuringDoP() {
        let session = makeSession()
        session.volume.hardwareVolumeAvailable = false
        session.volume.outputVolumeMode = .software
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.setOutputVolume(0.75, snapToPercent: false, persist: false)
        session.localLibrary.isDoPActive = true

        session.volume.setOutputVolume(0.35, snapToPercent: false, persist: false)
        #expect(abs(session.volume.outputVolume - 0.75) < 1e-6)
        #expect(!session.volume.outputMuted)

        session.volume.nudgeOutputVolume(-2)
        #expect(abs(session.volume.outputVolume - 0.75) < 1e-6)

        session.volume.setOutputVolume(0.0, snapToPercent: false, persist: false)
        #expect(session.volume.outputMuted)
        #expect(abs(session.volume.outputVolume - 0.75) < 1e-6)

        session.volume.setOutputVolume(1.0, snapToPercent: false, persist: false)
        #expect(!session.volume.outputMuted)
        #expect(abs(session.volume.outputVolume - 0.75) < 1e-6)
    }

    @Test("dacVolumeRequest preserves real pcmGain during DoP and blocks switching to software mode")
    func dacVolumeRequestPreservesGainAndBlocksSoftwareModeDuringDoP() {
        let session = makeSession()
        session.volume.hardwareVolumeAvailable = true
        session.volume.outputVolumeMode = .hardware
        session.volume.outputVolumeSafetyPercent = 100
        session.volume.outputVolume = 0.5
        session.volume.outputMuted = false
        session.localLibrary.isDoPActive = true

        let req = session.volume.dacVolumeRequest(allowClientRestart: false)
        let expected = session.volume.localDACHoldGain
        #expect(abs(req.pcmGain - expected) < 1e-6)
        #expect(req.pcmGain < 0.99)

        session.volume.setOutputVolumeMode(.software)
        #expect(session.volume.outputVolumeMode == .hardware)
    }

    @Test("Per-rate maxBitDepth rejects DoP when carrier rate only supports 16-bit")
    func perRateBitDepthRejectsDoP() {
        let modes = [
            StreamFormat(sampleRate: 44_100, bitDepth: 24, channels: 2),
            StreamFormat(sampleRate: 176_400, bitDepth: 16, channels: 2),
            StreamFormat(sampleRate: 352_800, bitDepth: 24, channels: 2),
        ]
        let session = makeSession(rates: [44_100, 176_400, 352_800], bitDepths: [16, 24])
        session.devices.dacCaps = RendererCapabilities(rates: [44_100, 176_400, 352_800], bitDepths: [16, 24], channels: 2, modes: modes)
        session.devices.setDoPEnabledByDACUID(["usb-dac-1": true])

        #expect(!session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 176_400, codec: "DSD64").dopEnabled)
        #expect(session.playbackEngine.resolveFilePlaybackConfig(forSampleRate: 352_800, codec: "DSD128").dopEnabled)
    }
}
