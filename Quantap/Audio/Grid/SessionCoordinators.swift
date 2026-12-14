import Foundation

enum SessionCoordinatorKind: String, Equatable, Sendable, CaseIterable {
    case pipe
    case hunt
    case egress
    case fanout

    var logName: String {
        rawValue
    }
}

enum EgressCoordinatorSurface {
    static let requestAPI = "requestEgress"
    static let clockOnlyAPI = "requestEgressClockOnly"
    static let writerFiles: Set<String> = EgressClock.sessionAllowList
    static let requestCallers: Set<String> = EgressClock.requestEgressCallers
}

enum FanoutCoordinator {
    static let barrierAPI = "wipePlayPathWithBarrier"
    static let resetBarrierAPI = "resetPlayPathWithBarrier"
    static let attachAPI = "attachOutputRings"
    static let offTailBarrierBeforeStopPolicy = "quantap_fanout_off_tail_barrier_before_stop"
    static let livePackWipeBarrierPolicy = "quantap_fanout_live_pack_wipe_requires_barrier"
    static let livePackWipeBarrierCheckScript = "scripts/check-fanout-live-pack-wipe-barrier.py"

    static let writerFiles: Set<String> = [
        "SessionOutputControllerRings.swift",
        "PCMRingBuffer.swift",
    ]

    static let barrierCallers: Set<String> = [
        "StreamSessionPostLock.swift",
    ]

    static let resetBarrierCallers: Set<String> = [
        "SessionOutputControllerRings.swift",
    ]

    static let attachCallers: Set<String> = [
        "StreamSessionSourceToSinkBridge.swift",
        "SessionOutputControllerRings.swift",
        "SessionOutputControllerRenderer.swift",
        "StreamSessionPostLock.swift",
    ]

    static let adoptFormatCallers: Set<String> = [
        "SessionDeviceControllerRefresh.swift",
        "SessionExecutionControlLoop.swift",
        "StreamSessionPostLock.swift",
        "PipeCoordinatorHop.swift",
    ]

    static let playPackResetAPI = "resetPackedRings"

    static let dlnaForbiddenDACClockTokens: Set<String> = [
        "requestEgress(",
        "requestEgressClockOnly(",
        "playAndWait(",
        "writeDACOutputClock(",
        "restampOutputClockGated(",
        "stampRingFormatForDSPOff(",
        "setOutputSampleRate(",
        "kAudioDevicePropertyNominalSampleRate",
    ]
}

enum PipeCeilingOwners: String, Equatable, CaseIterable, Sendable {
    case unknown
    case dac
    case remote
    case dacAndRemote
    case none

    var persistName: String {
        rawValue
    }
}

struct PipeCeiling: Equatable, Sendable {
    var caps: RendererCapabilities
    var owners: PipeCeilingOwners
    var ownerLabel: String
    var generation: UInt64

    static let unknown = PipeCeiling(
        caps: RendererCapabilities(
            rates: [],
            bitDepths: [],
            channels: 2,
            modes: [],
            pcmRateOpen: false,
            userCeiling: false,
            noSharedModes: false
        ),
        owners: .unknown,
        ownerLabel: "\u{2014}",
        generation: 0
    )

    private static func isPackUnknown(_ caps: RendererCapabilities) -> Bool {
        !caps.noSharedModes && caps.rates.isEmpty && caps.bitDepths.isEmpty && caps.modes.isEmpty
    }

    private static func emptyCaps(noSharedModes: Bool) -> RendererCapabilities {
        RendererCapabilities(
            rates: [],
            bitDepths: [],
            channels: 2,
            modes: [],
            pcmRateOpen: false,
            userCeiling: false,
            noSharedModes: noSharedModes
        )
    }

    private static func normalizedCaps(_ caps: RendererCapabilities) -> RendererCapabilities {
        var copy = caps
        if copy.channels == 0 { copy.channels = 2 }
        return copy
    }

    private static func intersect(_ a: RendererCapabilities, _ b: RendererCapabilities) -> RendererCapabilities? {
        let rateCap = 32
        let depthCap = 16
        let modeCap = 256
        return RendererCapabilities.fromBridged(rateCap: rateCap, depthCap: depthCap, modeCap: modeCap) {
            rPtr, rCap, rCount, dPtr, dCap, dCount, mPtr, mCap, mCount, channels, _ in
            a.formatArrays { aRatesPtr, aRateCount, aMRPtr, aMDPtr, aModeCount, aDepthsPtr, aDepthCount in
                b.formatArrays { bRatesPtr, bRateCount, bMRPtr, bMDPtr, bModeCount, bDepthsPtr, bDepthCount in
                    quantap_renderer_intersect(
                        isPackUnknown(a) ? 1 : 0,
                        a.noSharedModes ? 1 : 0,
                        a.pcmRateOpen ? 1 : 0,
                        Int32(a.channels),
                        aRatesPtr,
                        min(aRateCount, rCap),
                        aDepthsPtr,
                        min(aDepthCount, dCap),
                        aMRPtr,
                        aMDPtr,
                        min(aModeCount, mCap),
                        isPackUnknown(b) ? 1 : 0,
                        b.noSharedModes ? 1 : 0,
                        b.pcmRateOpen ? 1 : 0,
                        Int32(b.channels),
                        bRatesPtr,
                        min(bRateCount, rCap),
                        bDepthsPtr,
                        min(bDepthCount, dCap),
                        bMRPtr,
                        bMDPtr,
                        min(bModeCount, mCap),
                        &channels,
                        rPtr,
                        rCap,
                        &rCount,
                        dPtr,
                        dCap,
                        &dCount,
                        mPtr,
                        mCap,
                        &mCount
                    ) != 0
                }
            }
        }
    }

    static func publish(
        remote: RendererCapabilities,
        dac: RendererCapabilities,
        remoteArmed: Bool,
        localDACArmed: Bool,
        remoteName: String?,
        dacName: String?,
        previousGeneration: UInt64
    ) -> PipeCeiling {
        let generation = previousGeneration + 1
        let trimmedDAC = dacName?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let dacLabel = (trimmedDAC.isEmpty || trimmedDAC == "\u{2014}") ? "Local DAC" : trimmedDAC
        let trimmedRemote = remoteName?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        let remoteLabel = trimmedRemote.isEmpty ? "Remote renderer" : trimmedRemote

        if remoteArmed, localDACArmed {
            guard let inter = intersect(dac, remote), !inter.noSharedModes else {
                return PipeCeiling(
                    caps: emptyCaps(noSharedModes: true),
                    owners: .none,
                    ownerLabel: "\(dacLabel) \u{2229} \(remoteLabel) \u{2014} no shared mode",
                    generation: generation
                )
            }
            return PipeCeiling(
                caps: inter,
                owners: .dacAndRemote,
                ownerLabel: "\(dacLabel) \u{2229} \(remoteLabel)",
                generation: generation
            )
        }
        if remoteArmed {
            let norm = normalizedCaps(remote)
            return PipeCeiling(
                caps: norm,
                owners: isPackUnknown(remote) ? .unknown : .remote,
                ownerLabel: remoteLabel,
                generation: generation
            )
        }
        if localDACArmed {
            let norm = normalizedCaps(dac)
            return PipeCeiling(
                caps: norm,
                owners: isPackUnknown(dac) ? .unknown : .dac,
                ownerLabel: dacLabel,
                generation: generation
            )
        }
        return PipeCeiling(
            caps: emptyCaps(noSharedModes: false),
            owners: .unknown,
            ownerLabel: "\u{2014}",
            generation: generation
        )
    }

    func dspAllowed(nativeRate: Double, allowed: [Int] = DSPLive.allowedMultipliers) -> Bool {
        !caps.dspPointless(nativeRate: nativeRate, allowed: allowed)
    }

    func maxL(
        mode: DSPMultiplierMode,
        nativeRate: Double,
        allowed: [Int] = DSPLive.allowedMultipliers
    ) -> Int {
        caps.resolvedMultiplier(mode: mode, nativeRate: nativeRate, allowed: allowed)
    }

    var detailLabel: String {
        caps.detailLabel
    }

    var publishLine: String {
        "PipeCeiling gen=\(generation) \(ownerLabel) · \(caps.detailLabel) owners=\(owners.persistName)"
    }
}
