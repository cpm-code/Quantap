import Foundation

private extension SpectrumDeltaKind {
    var policyCode: Int32 {
        switch self {
        case .off: 0
        case .dspMinusTap: 1
        case .shapedMinusTap: 2
        case .shapedMinusDSP: 3
        case .holdMinusTap: 4
        case .shapedMinusHold: 5
        case .compare: 6
        case .hold: 7
        }
    }

    static func from(policy code: Int32) -> SpectrumDeltaKind {
        switch code {
        case 1: .dspMinusTap
        case 2: .shapedMinusTap
        case 3: .shapedMinusDSP
        case 4: .holdMinusTap
        case 5: .shapedMinusHold
        case 6: .compare
        case 7: .hold
        default: .off
        }
    }
}

private extension SpectrumCombKind {
    var policyCode: Int32 {
        switch self {
        case .none: 0
        case .comb: 1
        @unknown default:
            0
        }
    }

    static func from(policy code: Int32) -> SpectrumCombKind {
        code == 1 ? .comb : .none
    }
}

private extension SpectrumLastStageView {
    var policyCode: Int32 {
        switch self {
        case .off: 0
        case .hpTPDF: 1
        case .hpTPDFShaped: 2
        @unknown default:
            0
        }
    }

    static func from(policy code: Int32) -> SpectrumLastStageView {
        switch code {
        case 1: .hpTPDF
        case 2: .hpTPDFShaped
        default: .off
        }
    }
}

extension SpectrumFrame {
    /// Moves the nine lanes' bin arrays out (lane index order) so the frame no longer holds them.
    mutating func takeBins() -> (db: [[Float]], sec: [[Float]]) {
        var db: [[Float]] = []
        var sec: [[Float]] = []
        db.reserveCapacity(Int(quantapSpectrumLaneCount))
        sec.reserveCapacity(Int(quantapSpectrumLaneCount))
        func take(_ lane: inout SpectrumLane) {
            db.append(lane.db)
            sec.append(lane.dbSecondary)
            lane.db = []
            lane.dbSecondary = []
        }
        take(&tap)
        take(&dsp)
        take(&underlay)
        take(&delta)
        take(&bypassHold)
        take(&tone)
        take(&soloDelta)
        take(&shaped)
        take(&shapedPipe)
        return (db, sec)
    }

    static func silentPolicyScalars() -> QuantapSpectrumFrameScalars {
        quantap_spectrum_frame_scalars_silent()
    }

    var policyScalars: QuantapSpectrumFrameScalars {
        var s = Self.silentPolicyScalars()
        s.hold = hold ? 1 : 0
        s.dspLive = dspLive ? 1 : 0
        s.dspPipeSampleRate = dspPipeSampleRate
        s.abLive = abLive ? 1 : 0
        s.holdLive = holdLive ? 1 : 0
        s.deltaKind = deltaKind.policyCode
        quantapBridgedCopyFixedCString(&s.deltaTitle, deltaTitle)
        s.combKind = combKind.policyCode
        s.lastStage = lastStage.policyCode
        s.hopSeq = hopSeq
        s.sourceOutBits = Int32(sourceOutBits)
        s.recordingFloorDb = recordingFloorDb
        s.meters = meters.policy
        return s
    }

    var publishScalarsIn: QuantapSpectrumPublishScalarsIn {
        // Typedef alias of QuantapSpectrumFrameScalars — one Swift→C fill path.
        policyScalars
    }

    init(
        lanes: UnsafeMutableBufferPointer<QuantapSpectrumLaneOut>,
        scalars: QuantapSpectrumFrameScalars,
        dbArrays: [[Float]],
        secArrays: [[Float]]
    ) {
        func lane(_ i: Int) -> SpectrumLane {
            let o = lanes[i]
            return SpectrumLane(db: dbArrays[i], dbSecondary: secArrays[i], sampleRate: o.sampleRate, fftSize: Int(o.fftSize))
        }
        self.init(
            tap: lane(Int(quantapSpectrumLaneTap)),
            dsp: lane(Int(quantapSpectrumLaneDSP)),
            underlay: lane(Int(quantapSpectrumLaneUnderlay)),
            delta: lane(Int(quantapSpectrumLaneDelta)),
            bypassHold: lane(Int(quantapSpectrumLaneBypassHold)),
            tone: lane(Int(quantapSpectrumLaneTone)),
            soloDelta: lane(Int(quantapSpectrumLaneSoloDelta)),
            shaped: lane(Int(quantapSpectrumLaneShaped)),
            shapedPipe: lane(Int(quantapSpectrumLaneShapedPipe)),
            meters: SpectrumMeters(scalars.meters),
            hold: scalars.hold != 0,
            dspLive: scalars.dspLive != 0,
            dspPipeSampleRate: scalars.dspPipeSampleRate,
            abLive: scalars.abLive != 0,
            holdLive: scalars.holdLive != 0,
            deltaKind: SpectrumDeltaKind.from(policy: scalars.deltaKind),
            deltaTitle: quantapBridgedFixedCString(scalars.deltaTitle),
            combKind: SpectrumCombKind.from(policy: scalars.combKind),
            lastStage: SpectrumLastStageView.from(policy: scalars.lastStage),
            hopSeq: scalars.hopSeq,
            sourceOutBits: Int(scalars.sourceOutBits),
            recordingFloorDb: scalars.recordingFloorDb
        )
    }
}

extension SpectrumChrome {
    init(_ c: QuantapSpectrumChrome) {
        self.init(
            hopSeq: c.hopSeq,
            tapSampleRate: c.tapSampleRate,
            tapNyquist: c.tapNyquist,
            overlayNyquist: c.overlayNyquist,
            dspLive: c.dspLive != 0,
            dspPipeSampleRate: c.dspPipeSampleRate,
            abLive: c.abLive != 0,
            holdLive: c.holdLive != 0,
            hold: c.hold != 0,
            deltaKind: SpectrumDeltaKind.from(policy: c.deltaKind),
            deltaTitle: quantapBridgedFixedCString(c.deltaTitle),
            combKind: SpectrumCombKind.from(policy: c.combKind),
            lastStage: SpectrumLastStageView.from(policy: c.lastStage),
            tapLive: c.tapLive != 0,
            dspTraceLive: c.dspTraceLive != 0,
            bypassHoldLive: c.bypassHoldLive != 0,
            toneLive: c.toneLive != 0,
            soloLive: c.soloLive != 0,
            shapedLive: c.shapedLive != 0,
            meters: SpectrumMeters(c.meters),
            sourceOutBits: Int(c.sourceOutBits),
            recordingFloorDb: c.recordingFloorDb
        )
    }
}
