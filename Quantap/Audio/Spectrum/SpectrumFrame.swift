import CoreAudio
import Foundation

struct SpectrumFrame: Sendable, Equatable {
    var tap: SpectrumLane
    var dsp: SpectrumLane
    var underlay: SpectrumLane
    var delta: SpectrumLane
    var bypassHold: SpectrumLane
    var tone: SpectrumLane
    var soloDelta: SpectrumLane
    /// Anti-aliased Mix-rate FFT of packed quantizer output.
    var shaped: SpectrumLane
    /// Undecimated Source×L FFT of packed quantizer output for ultrasonic images and noise shaping.
    var shapedPipe: SpectrumLane
    var meters: SpectrumMeters
    var hold: Bool
    var dspLive: Bool
    /// Retains the Source×L pipe rate even when `dsp` is rebinned onto the Source clock.
    var dspPipeSampleRate: Double
    var abLive: Bool
    var holdLive: Bool
    var deltaKind: SpectrumDeltaKind
    var deltaTitle: String
    var combKind: SpectrumCombKind
    var lastStage: SpectrumLastStageView
    var hopSeq: UInt64
    var sourceOutBits: Int
    var recordingFloorDb: Double

    var overlayNyquist: Double {
        let pipeN = StreamFormat.isLiveRate(dspPipeSampleRate) ? dspPipeSampleRate / 2 : 0
        let dspSide = max(pipeN, dsp.nyquist, shaped.nyquist, shapedPipe.nyquist, delta.nyquist, bypassHold.nyquist, soloDelta.nyquist)
        return dspSide > 0 ? dspSide : tap.nyquist
    }

    func lane(_ trace: SpectrumOverlayTrace) -> SpectrumLane {
        switch trace {
        case .tap: tap
        case .dsp: dsp
        case .shaped: shaped
        case .bypassHold: bypassHold
        case .tone: tone
        case .soloDelta: soloDelta
        }
    }

    static let silent = SpectrumFrame(
        tap: .silent,
        dsp: .silent,
        underlay: .silent,
        delta: .silent,
        bypassHold: .silent,
        tone: .silent,
        soloDelta: .silent,
        shaped: .silent,
        shapedPipe: .silent,
        meters: .silent,
        hold: false,
        dspLive: false,
        dspPipeSampleRate: 0,
        abLive: false,
        holdLive: false,
        deltaKind: .off,
        deltaTitle: "",
        combKind: .none,
        lastStage: .off,
        hopSeq: 0,
        sourceOutBits: 0,
        recordingFloorDb: -.infinity
    )
}

struct SpectrumMeters: Sendable, Equatable {
    var rmsDb: Double
    var truePeakDb: Double
    var lufsIntegrated: Double
    var crestDb: Double
    var clipCount: Int
    var truePeakClipCount: Int

    static let silent = SpectrumMeters(
        rmsDb: -.infinity,
        truePeakDb: -.infinity,
        lufsIntegrated: -.infinity,
        crestDb: 0,
        clipCount: 0,
        truePeakClipCount: 0
    )

    var policy: QuantapSpectrumMeters {
        quantapPolicy
    }

    var quantapPolicy: QuantapSpectrumMeters {
        QuantapSpectrumMeters(
            rmsDb: rmsDb,
            truePeakDb: truePeakDb,
            lufsIntegrated: lufsIntegrated,
            crestDb: crestDb,
            clipCount: Int32(clipCount),
            truePeakClipCount: Int32(truePeakClipCount)
        )
    }
}

extension SpectrumMeters {
    init(_ m: QuantapSpectrumMeters) {
        self.init(
            rmsDb: m.rmsDb,
            truePeakDb: m.truePeakDb,
            lufsIntegrated: m.lufsIntegrated,
            crestDb: m.crestDb,
            clipCount: Int(m.clipCount),
            truePeakClipCount: Int(m.truePeakClipCount)
        )
    }
}

struct SpectrumChrome: Equatable, Sendable {
    var hopSeq: UInt64 = 0
    var tapSampleRate: Double = 0
    var tapNyquist: Double = 0
    var overlayNyquist: Double = 0
    var dspLive = false
    var dspPipeSampleRate: Double = 0
    var abLive = false
    var holdLive = false
    var hold = false
    var deltaKind = SpectrumDeltaKind.off
    var deltaTitle = ""
    var combKind = SpectrumCombKind.none
    var lastStage = SpectrumLastStageView.off
    var tapLive = false
    var dspTraceLive = false
    var bypassHoldLive = false
    var toneLive = false
    var soloLive = false
    var shapedLive = false
    var meters = SpectrumMeters.silent
    var sourceOutBits = 0
    var recordingFloorDb = -Double.infinity

    static let silent = SpectrumChrome()

    static func from(_ frame: SpectrumFrame) -> SpectrumChrome {
        SpectrumChrome(
            hopSeq: frame.hopSeq,
            tapSampleRate: frame.tap.sampleRate,
            tapNyquist: frame.tap.nyquist,
            overlayNyquist: frame.overlayNyquist,
            dspLive: frame.dspLive,
            dspPipeSampleRate: frame.dspPipeSampleRate,
            abLive: frame.abLive,
            holdLive: frame.holdLive,
            hold: frame.hold,
            deltaKind: frame.deltaKind,
            deltaTitle: frame.deltaTitle,
            combKind: frame.combKind,
            lastStage: frame.lastStage,
            tapLive: !frame.tap.db.isEmpty,
            dspTraceLive: frame.dspLive || !frame.dsp.db.isEmpty,
            bypassHoldLive: !frame.bypassHold.db.isEmpty,
            toneLive: !frame.tone.db.isEmpty,
            soloLive: !frame.soloDelta.db.isEmpty,
            shapedLive: !frame.shaped.db.isEmpty || !frame.shapedPipe.db.isEmpty,
            meters: frame.meters,
            sourceOutBits: frame.sourceOutBits,
            recordingFloorDb: frame.recordingFloorDb
        )
    }
}

struct HALAudioDevice: Identifiable, Hashable, Equatable, Sendable {
    var id: AudioObjectID

    var name: String

    var uid: String

    var inputChannels: Int

    var outputChannels: Int

    var availableRates: [Double] = []

    var cachedTransportType: UInt32?

    var resolvedTransportType: UInt32 {
        cachedTransportType ?? Self.transportType(id)
    }

    var isUSBTransport: Bool {
        resolvedTransportType == kAudioDeviceTransportTypeUSB
    }

    var isLoopback: Bool {
        inputChannels > 0 && outputChannels > 0
    }

    var isExcludedLoopback: Bool {
        name.withCString { cName in
            quantap_hal_name_excluded_loopback(cName, QuantapPaths.isOwnVirtualDevice(name) ? 1 : 0) != 0
        }
    }

    var looksLikeExternalDAC: Bool {
        if isLoopback || looksLikeBuiltinSpeakers || isWireless { return false }
        return isUSBTransport
    }

    var volumeProfile: DACVolumeProfile {
        DACVolumeProfile.resolve(looksLikeBuiltin: looksLikeBuiltinSpeakers, hasHardwareVolumeMap: isUSBTransport)
    }

    var displayName: String {
        name
    }

    static func deviceIsBuiltin(name: String, transport: UInt32) -> Bool {
        name.withCString { quantap_hal_device_is_builtin($0, transport) != 0 }
    }

    static func outputIsUnsafe(_ device: HALAudioDevice) -> Bool {
        device.name.withCString {
            quantap_hal_monitor_output_is_unsafe($0, device.resolvedTransportType) != 0
        }
    }

    /// Local DAC menu and `setMonitorOutput`. Display and wireless outputs are omitted.
    static func mayPickAsMonitor(_ device: HALAudioDevice) -> Bool {
        device.name.withCString {
            quantap_hal_monitor_may_pick($0, device.resolvedTransportType) != 0
        }
    }

    static func nameLooksBuiltin(_ name: String) -> Bool {
        deviceIsBuiltin(name: name, transport: 0)
    }

    var looksLikeBuiltinSpeakers: Bool {
        Self.deviceIsBuiltin(name: name, transport: resolvedTransportType)
    }

    var isWireless: Bool {
        name.withCString { cName in
            quantap_hal_device_is_wireless(cName, resolvedTransportType) != 0
        }
    }

    func canRun(_ rate: Double) -> Bool {
        let want = StreamFormat.sanitizedRate(rate)
        let rates = availableRates.isEmpty ? Self.nominalRates(id) : availableRates
        guard !rates.isEmpty else { return false }
        return rates.contains { LocalDACClock.rateMatches($0, want) }
    }

    var isLoopbackDriver: Bool {
        name.withCString { cName in
            uid.withCString { cUID in
                quantap_hal_name_is_loopback_driver(cName, cUID) != 0
            }
        }
    }

    var isPreferredLoopback: Bool {
        name.withCString { cName in
            uid.withCString { cUID in
                quantap_hal_loopback_is_preferred(cName, cUID, Int32(inputChannels), Int32(outputChannels)) != 0
            }
        }
    }

    var pickerLabel: String {
        guard let ceiling = availableRates.max(), ceiling > 0 else { return displayName }
        let cap = StreamFormat.rateLabel(for: ceiling)
        return "\(displayName) · up to \(cap)"
    }

    static func all() -> [HALAudioDevice] {
        mixHALCopyDeviceIDs().compactMap { HALAudioDevice(objectID: $0) }
    }

    static func loopbacks() -> [HALAudioDevice] {
        loopbacks(from: all())
    }

    static func loopbacks(from devices: [HALAudioDevice]) -> [HALAudioDevice] {
        devices.filter { $0.isLoopback && !$0.isExcludedLoopback }.sorted { a, b in
            let ra = quantap_hal_loopback_sort_rank(a.isPreferredLoopback ? 1 : 0, a.isLoopbackDriver ? 1 : 0)
            let rb = quantap_hal_loopback_sort_rank(b.isPreferredLoopback ? 1 : 0, b.isLoopbackDriver ? 1 : 0)
            if ra != rb { return ra < rb }
            let aMax = a.availableRates.max() ?? 0
            let bMax = b.availableRates.max() ?? 0
            if !LocalDACClock.rateMatches(aMax, bMax) { return aMax > bMax }
            return a.name.localizedCaseInsensitiveCompare(b.name) == .orderedAscending
        }
    }

    static func pickLoopback(from devices: [HALAudioDevice], rate: Double? = nil) -> HALAudioDevice? {
        let pool: [HALAudioDevice] = if let rate {
            devices.filter { $0.canRun(rate) }
        } else {
            devices
        }
        let preferred = pool.first(where: { $0.isPreferredLoopback })?.id ?? 0
        let driver = pool.first(where: { $0.isLoopbackDriver })?.id ?? 0
        let first = pool.first?.id ?? 0
        let pick = quantap_hal_loopback_pick_id(preferred, driver, first)
        guard pick != 0 else { return nil }
        return pool.first(where: { $0.id == pick })
    }

    static func preferredLoopback() -> HALAudioDevice? {
        pickLoopback(from: loopbacks())
    }

    static func monitors(excluding loopback: AudioObjectID? = nil) -> [HALAudioDevice] {
        pickableMonitors(from: all(), excluding: loopback)
    }

    /// Outputs the Local DAC picker may show. Drops loopbacks, this app's virtual device,
    /// and display or wireless outputs (HDMI, DisplayPort, AirPlay, Bluetooth).
    static func pickableMonitors(
        from devices: [HALAudioDevice],
        excluding loopback: AudioObjectID? = nil
    ) -> [HALAudioDevice] {
        devices.filter { device in
            guard device.outputChannels > 0, device.id != loopback else { return false }
            if device.isLoopback { return false }
            if QuantapPaths.isOwnVirtualDevice(device.name) { return false }
            return mayPickAsMonitor(device)
        }
        .sorted { a, b in
            func rank(_ d: HALAudioDevice) -> Int {
                Int(quantap_hal_monitor_sort_rank(d.looksLikeExternalDAC ? 1 : 0, d.volumeProfile.isUnknown ? 1 : 0, d.looksLikeBuiltinSpeakers ? 1 : 0))
            }
            let ra = rank(a)
            let rb = rank(b)
            if ra != rb { return ra < rb }
            return a.name.localizedCaseInsensitiveCompare(b.name) == .orderedAscending
        }
    }
}
