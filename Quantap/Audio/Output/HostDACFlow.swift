import AudioToolbox
import CoreAudio
import Foundation
import os

enum DACIOPhase: String, Equatable, Sendable, CaseIterable {
    case ready
    case reopening
    case settling
}

enum EgressClockReason: String, Equatable, Sendable, CaseIterable {
    case pipeReadyOff
    case pipeReadyOn
    case volumeWire
    case readyOutput
    case huntPlay
    case coldStart

    var staysSilent: Bool {
        quantap_egress_clock_stays_silent(policyCode(self)) != 0
    }

    var clockOnly: Bool {
        quantap_egress_clock_clock_only(policyCode(self)) != 0
    }

    var logName: String {
        rawValue
    }
}

struct DACIOSnapshot: Equatable, Sendable {
    var phase: DACIOPhase = .ready
    var targetHz: Double = 0
}

enum EgressClock {
    private static func unpackResolved(
        want: StreamFormat,
        _ call: (
            UnsafeMutablePointer<Double>,
            UnsafeMutablePointer<Int32>,
            UnsafeMutablePointer<Int32>,
            UnsafeMutablePointer<Int32>
        ) -> Void
    ) -> (format: StreamFormat, snapped: Bool) {
        var outHz = want.sampleRate
        var outBits = Int32(want.bitDepth)
        var outCh = Int32(want.channels)
        var snapped: Int32 = 0
        call(&outHz, &outBits, &outCh, &snapped)
        return (
            StreamFormat(sampleRate: outHz, bitDepth: Int(outBits), channels: Int(outCh)),
            snapped != 0
        )
    }

    static func resolve(
        want: StreamFormat,
        mixHz: Double,
        dspOn: Bool,
        multiplier: Int = 1
    ) -> (format: StreamFormat, snapped: Bool) {
        unpackResolved(want: want) { outHz, outBits, outCh, snapped in
            quantap_egress_resolve(
                want.sampleRate,
                Int32(want.bitDepth),
                Int32(want.channels),
                mixHz,
                dspOn ? 1 : 0,
                Int32(multiplier),
                outHz,
                outBits,
                outCh,
                snapped
            )
        }
    }

    static func resolveReady(
        want: StreamFormat,
        readyR: Double,
        mixHz: Double,
        dspOn: Bool,
        pipeReady: Bool,
        multiplier: Int = 1
    ) -> (format: StreamFormat, snapped: Bool) {
        unpackResolved(want: want) { outHz, outBits, outCh, snapped in
            quantap_egress_resolve_ready(
                want.sampleRate,
                Int32(want.bitDepth),
                Int32(want.channels),
                readyR,
                mixHz,
                dspOn ? 1 : 0,
                pipeReady ? 1 : 0,
                Int32(multiplier),
                outHz,
                outBits,
                outCh,
                snapped
            )
        }
    }

    static func listenStartRenderingFormat(
        sessionPlay: StreamFormat,
        mixHz: Double,
        dspOn: Bool,
        multiplier: Int = 1
    ) -> StreamFormat {
        resolve(want: sessionPlay, mixHz: mixHz, dspOn: dspOn, multiplier: max(multiplier, 1)).format
    }

    static func snapLine(want: StreamFormat, wrote: StreamFormat, reason: EgressClockReason) -> String {
        QuantapCString.fill(256) { base, n in
            quantap_egress_format_snap_line(
                want.sampleRate, Int32(want.bitDepth), Int32(want.channels),
                wrote.sampleRate, Int32(wrote.bitDepth), Int32(wrote.channels),
                policyCode(reason), base, n
            )
        }
    }

    enum ReadyOutputAction: Equatable, Sendable {
        case idleHint
        case play(force: Bool)

        static func fromCode(_ code: Int32) -> ReadyOutputAction {
            switch Int(code) {
            case quantapReadyOutputIdleHint: .idleHint
            case quantapReadyOutputPlayForce: .play(force: true)
            default: .play(force: false)
            }
        }
    }

    static func readyOutputAction(
        isLocalDACMode: Bool,
        ioLive: Bool,
        isExclusive: Bool
    ) -> ReadyOutputAction {
        ReadyOutputAction.fromCode(quantap_egress_ready_output_action(isLocalDACMode ? 1 : 0, ioLive ? 1 : 0, isExclusive ? 1 : 0))
    }

    static func wantAlreadyMatchesResolve(
        wantHz: Double,
        mixHz: Double,
        dspOn: Bool,
        multiplier: Int = 1,
        followed: Bool,
        gatedRate: Double,
        gatedBlocked: Bool,
        decision: DACIOPhaseMachine.ClockDecision
    ) -> Bool {
        quantap_egress_want_already_matches_resolve(
            wantHz,
            mixHz,
            dspOn ? 1 : 0,
            Int32(multiplier),
            followed ? 1 : 0,
            gatedRate,
            gatedBlocked ? 1 : 0,
            policyCode(decision)
        ) != 0
    }

    static func debugAssertWantAlreadyResolved(
        wantHz: Double,
        mixHz: Double,
        dspOn: Bool,
        multiplier: Int = 1,
        followed: Bool,
        gatedRate: Double,
        gatedBlocked: Bool,
        decision: DACIOPhaseMachine.ClockDecision
    ) {
        let ok = wantAlreadyMatchesResolve(
            wantHz: wantHz,
            mixHz: mixHz,
            dspOn: dspOn,
            multiplier: multiplier,
            followed: followed,
            gatedRate: gatedRate,
            gatedBlocked: gatedBlocked,
            decision: decision
        )
        guard !ok else { return }
        QuantapLog.mixClock(
            .general,
            String(
                format: "P0-b assert-only want=%.0f gated=%.0f dspOn=%d follow=%d block=%d decision=%@",
                wantHz,
                gatedRate,
                dspOn ? 1 : 0,
                followed ? 1 : 0,
                gatedBlocked ? 1 : 0,
                String(describing: decision)
            ),
            component: .dac
        )
        #if DEBUG
        assertionFailure("writeDACOutputClock want must already match EgressClock.resolve + clockDecision")
        #endif
    }

    static func mustForbidColdStart(
        ownsLockRate: Bool,
        finalEgressHz: Double,
        playHz: Double
    ) -> Bool {
        quantap_egress_must_forbid_cold_start(ownsLockRate ? 1 : 0, finalEgressHz, playHz) != 0
    }

    enum SessionPlayDecision: Equatable, Sendable {
        case playAndWait(forcedAfterDeny: ForceReason?)
        case coalesceSkip(pendingOS: Bool)

        enum ForceReason: Equatable, Sendable {
            case clientCleared
            case notRendering
            case physicalMiss
        }
    }

    static func sessionPlayOrCoalesce(
        ringAtWant: Bool,
        phase: DACIOPhase,
        targetHz: Double,
        wantHz: Double,
        clockMatched: Bool,
        clientRateMatched: Bool,
        downstream: DACIOPhaseMachine.Downstream,
        mixHz: Double,
        finalHz: Double,
        clientOK: Bool,
        renderingOK: Bool,
        physicalOK: Bool
    ) -> SessionPlayDecision {
        var shouldPlay: Int32 = 0
        var pendingOS: Int32 = 0
        var forceCode: Int32 = 0
        quantap_egress_session_play_or_coalesce(
            ringAtWant ? 1 : 0,
            policyCode(phase),
            targetHz,
            wantHz,
            clockMatched ? 1 : 0,
            clientRateMatched ? 1 : 0,
            policyCode(downstream),
            mixHz,
            finalHz,
            clientOK ? 1 : 0,
            renderingOK ? 1 : 0,
            physicalOK ? 1 : 0,
            &shouldPlay,
            &pendingOS,
            &forceCode
        )
        if shouldPlay != 0 {
            let forced: SessionPlayDecision.ForceReason? = switch Int(forceCode) {
            case Int(quantapEgressForceReasonClient): .clientCleared
            case Int(quantapEgressForceReasonRendering): .notRendering
            case Int(quantapEgressForceReasonPhysical): .physicalMiss
            default: nil
            }
            return .playAndWait(forcedAfterDeny: forced)
        }
        return .coalesceSkip(pendingOS: pendingOS != 0)
    }

    static let sessionAllowList: Set<String> = [
        "StreamSessionEgressClock.swift",
    ]

    static let requestEgressCallers: Set<String> = [
        "StreamSessionEgressClock.swift",
        "SessionOutputControllerMonitor.swift",
        "StreamSessionPipeMode.swift",
    ]
}
