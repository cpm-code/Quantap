import Foundation

extension StreamSession {
    func makeSessionExecutionPlayBindings() -> QuantapSessionExecutionPlayBindings {
        let upsampling = dsp.isUpsamplingEnabled
        let ready = format
        let tap = analyser.nativeFormat(for: analyser.tapClockFormat())
        var facts = QuantapReadyOutputFacts(
            readyHz: ready.sampleRate,
            readyBits: Int32(ready.bitDepth),
            readyChannels: Int32(ready.channels),
            tapHz: tap.sampleRate,
            tapBits: Int32(tap.bitDepth),
            tapChannels: Int32(tap.channels),
            upsampling: upsampling ? 1 : 0,
            pipeReady: pipeMode.isReady ? 1 : 0,
            playbackLive: (output.sourceToSinkLive || output.monitorLive) ? 1 : 0,
            huntPhase: gridHuntState.trackRatePhaseCode,
            streaming: enginePlaying ? 1 : 0
        )
        let bindings = QuantapHardLeaveCommitBindings(
            deadline: output.sourceToSinkDeadline(),
            fanout: fanout.rawFanoutHandle(),
            packRing: buffer.cRing,
            httpRing: httpRing.cRing,
            dspUpsampling: upsampling ? 1 : 0,
            sessionHuntPhase: TrackRateRace.sessionPhase(gridHuntState),
            isStreaming: enginePlaying ? 1 : 0,
            captureRunning: (enginePlaying || captureModel.tapIOStartArmed) ? 1 : 0,
            egressAccepting: output.sourceToSinkEgressAccepting ? 1 : 0,
            ingestEnabled: reclock.isIngestEnabled ? 1 : 0,
            holdMixHuntWait: mixLocalDACHoldCause == .mixHuntWait ? 1 : 0,
            holdKeepProve: mixLocalDACHoldCause == .keepProve ? 1 : 0,
            lockedHz: gridLockedHz,
            gridProveStateCode: gridProveState,
            gridProveKindCode: gridProveKind,
            ctx: nil,
            disableIngest: nil,
            engineCtx: hostPipeCommitCtx(),
            publishHuntSensors: quantap_hunt_pack_publish_engine_sensors,
            control: output.sourceToSinkControlLoop().map { UnsafeMutableRawPointer($0) },
            reclockBox: UnsafeMutableRawPointer(reclock.box),
            rendererRing: localRenderer.playRing.rawRingPointer(),
            dmrRenderer: UnsafeMutableRawPointer(localRenderer.raw),
            hostSession: hostPipeCommitCtx()
        )
        var published = bindings
        publishPostLockMode()
        quantap_play_path_publish_ready_facts(&published, &facts)
        return bindings
    }
}

extension StreamSession {
    func withSessionExecutionRun(
        playBindings: Bool = false,
        jobEpoch: UInt64 = 0,
        taskCancelled: Bool = false,
        context: ((inout QuantapSessionExecutionRunContext) -> Void)? = nil,
        _ body: (SessionExecutionRun) async -> Void
    ) async {
        let run = borrowSessionExecutionRun()
        defer { recycleSessionExecutionRun(run) }
        if playBindings {
            run.playBindings = makeSessionExecutionPlayBindings()
        }
        let cancel = taskCancelled || Task.isCancelled
        run.shared.pointee.context = makeSessionExecutionRunContext(jobEpoch: jobEpoch, taskCancelled: cancel)
        context?(&run.shared.pointee.context)
        publishSessionExecutionLiveRunContext(run)
        defer { clearSessionExecutionLiveRunContext(run) }
        await body(run)
    }

    func publishSessionExecutionLiveRunContext(_ run: SessionExecutionRun) {
        withUnsafeMutablePointer(to: &run.shared.pointee.context) { ctxPtr in
            quantap_session_execution_run_context_publish_live(ctxPtr)
        }
    }

    func clearSessionExecutionLiveRunContext(_ run: SessionExecutionRun) {
        withUnsafeMutablePointer(to: &run.shared.pointee.context) { ctxPtr in
            quantap_session_execution_run_context_clear_live(ctxPtr)
        }
    }
}

enum QuantapCString {
    private static let stackCap = 4_096

    private static func withBuffer<R>(_ capacity: Int, _ body: (UnsafeMutablePointer<CChar>, Int32) -> R) -> R {
        let cap = max(1, capacity)
        if cap <= stackCap {
            return withUnsafeTemporaryAllocation(of: CChar.self, capacity: cap) { raw in
                let base = raw.baseAddress!
                base.initialize(repeating: 0, count: cap)
                return body(base, Int32(cap))
            }
        }
        var storage = [CChar](repeating: 0, count: cap)
        return storage.withUnsafeMutableBufferPointer { body($0.baseAddress!, Int32(cap)) }
    }

    private static func slice(_ ptr: UnsafeMutablePointer<CChar>, _ cap: Int) -> String {
        ptr[cap - 1] = 0
        return decode(ptr)
    }

    static func decode(_ ptr: UnsafePointer<CChar>?) -> String {
        guard let ptr else { return "" }
        let len = strlen(ptr)
        guard len > 0 else { return "" }
        let bytes = UnsafeRawPointer(ptr).assumingMemoryBound(to: UInt8.self)
        return String(decoding: UnsafeBufferPointer(start: bytes, count: len), as: UTF8.self)
    }

    static func decode<T: Collection>(_ buf: T) -> String where T.Element == CChar {
        if let result = buf.withContiguousStorageIfAvailable({ storage -> String in
            guard let base = storage.baseAddress, !storage.isEmpty else { return "" }
            let count = storage.firstIndex(of: 0) ?? storage.count
            guard count > 0 else { return "" }
            let bytes = UnsafeRawPointer(base).assumingMemoryBound(to: UInt8.self)
            return String(decoding: UnsafeBufferPointer(start: bytes, count: count), as: UTF8.self)
        }) {
            return result
        }
        return String(decoding: buf.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }, as: UTF8.self)
    }

    static func decode(_ ptr: UnsafePointer<CChar>?, maxLength: Int) -> String {
        guard let ptr, maxLength > 0 else { return "" }
        let len = strnlen(ptr, maxLength)
        guard len > 0 else { return "" }
        let bytes = UnsafeRawPointer(ptr).assumingMemoryBound(to: UInt8.self)
        return String(decoding: UnsafeBufferPointer(start: bytes, count: len), as: UTF8.self)
    }

    static func decodeRows(_ tuple: some Any, count: Int, stride: Int) -> [String] {
        guard count > 0, stride > 0 else { return [] }
        return withUnsafeBytes(of: tuple) { raw in
            guard count * stride <= raw.count,
                  let base = raw.baseAddress?.assumingMemoryBound(to: CChar.self)
            else { return [] }
            return (0..<count).map { decode(base + $0 * stride, maxLength: stride) }
        }
    }

    static func fill(_ capacity: Int, _ body: (UnsafeMutablePointer<CChar>, Int32) -> Void) -> String {
        let cap = max(1, capacity)
        return withBuffer(cap) { base, n in
            body(base, n)
            return slice(base, cap)
        }
    }

    static func fillNonEmpty(_ capacity: Int, _ body: (UnsafeMutablePointer<CChar>, Int32) -> Void) -> String? {
        let text = fill(capacity, body)
        return text.isEmpty ? nil : text
    }

    static func fillIf(_ capacity: Int, _ body: (UnsafeMutablePointer<CChar>, Int32) -> Bool) -> String? {
        let cap = max(1, capacity)
        return withBuffer(cap) { base, n in
            body(base, n) ? slice(base, cap) : nil
        }
    }

    static func fillPair(
        _ capA: Int,
        _ capB: Int,
        _ body: (UnsafeMutablePointer<CChar>, Int32, UnsafeMutablePointer<CChar>, Int32) -> Void
    ) -> (String, String) {
        let a = max(1, capA), b = max(1, capB)
        return withBuffer(a + b) { base, _ in
            body(base, Int32(a), base + a, Int32(b))
            return (slice(base, a), slice(base + a, b))
        }
    }

    static func fillTriple(
        _ capA: Int,
        _ capB: Int,
        _ capC: Int,
        _ body: (
            UnsafeMutablePointer<CChar>, Int32,
            UnsafeMutablePointer<CChar>, Int32,
            UnsafeMutablePointer<CChar>, Int32
        ) -> Void
    ) -> (String, String, String) {
        let a = max(1, capA), b = max(1, capB), c = max(1, capC)
        return withBuffer(a + b + c) { base, _ in
            let pB = base + a, pC = base + a + b
            body(base, Int32(a), pB, Int32(b), pC, Int32(c))
            return (slice(base, a), slice(pB, b), slice(pC, c))
        }
    }

    @inlinable
    static func withCStrings<R>(
        _ a: String,
        _ b: String,
        _ body: (UnsafePointer<CChar>, UnsafePointer<CChar>) -> R
    ) -> R {
        a.withCString { pa in b.withCString { pb in body(pa, pb) } }
    }

    @inlinable
    static func withCStrings<R>(
        _ a: String,
        _ b: String,
        _ c: String,
        _ body: (UnsafePointer<CChar>, UnsafePointer<CChar>, UnsafePointer<CChar>) -> R
    ) -> R {
        a.withCString { pa in b.withCString { pb in c.withCString { pc in body(pa, pb, pc) } } }
    }

    @inlinable
    static func withCStrings<R>(
        _ a: String,
        _ b: String,
        _ c: String,
        _ d: String,
        _ body: (UnsafePointer<CChar>, UnsafePointer<CChar>, UnsafePointer<CChar>, UnsafePointer<CChar>) -> R
    ) -> R {
        a.withCString { pa in
            b.withCString { pb in c.withCString { pc in d.withCString { pd in body(pa, pb, pc, pd) } } }
        }
    }
}

enum QuantapCBuffer {
    static func fill<T>(
        _ capacity: Int,
        default value: T,
        _ body: (UnsafeMutablePointer<T>, Int32) -> Int32
    ) -> [T] {
        let cap = max(1, capacity)
        var out = [T](repeating: value, count: cap)
        let count = out.withUnsafeMutableBufferPointer { buf in
            body(buf.baseAddress!, Int32(cap))
        }
        return Array(out.prefix(max(0, min(cap, Int(count)))))
    }
}

extension String? {
    func withOptionalCString<R>(_ body: (UnsafePointer<CChar>?) -> R) -> R {
        guard let value = self else { return body(nil) }
        return value.withCString(body)
    }
}

func quantapBridgedFixedCString<T>(_ buffer: T) -> String {
    let cap = MemoryLayout<T>.size
    guard cap > 0 else { return "" }
    return withUnsafePointer(to: buffer) { ptr in
        ptr.withMemoryRebound(to: CChar.self, capacity: cap) { cBuf in
            QuantapCString.decode(cBuf, maxLength: cap)
        }
    }
}

func quantapBridgedCopyFixedCString<T>(_ buffer: inout T, _ text: String, maxLen: Int = MemoryLayout<T>.size) {
    let cap = max(1, maxLen)
    withUnsafeMutablePointer(to: &buffer) { ptr in
        ptr.withMemoryRebound(to: CChar.self, capacity: cap) { cBuf in
            text.withCString { cText in
                strncpy(cBuf, cText, cap - 1)
                cBuf[cap - 1] = 0
            }
        }
    }
}

extension StreamSession {
    func makeSessionExecutionRunContext(
        jobEpoch: UInt64,
        taskCancelled: Bool
    ) -> QuantapSessionExecutionRunContext {
        var ctx = QuantapSessionExecutionRunContext()
        var scalars = QuantapSessionExecutionRunContextSessionScalars()
        scalars.parkEpoch = gridHuntParkEpoch
        scalars.jobEpoch = jobEpoch
        scalars.taskCancelled = taskCancelled ? 1 : 0
        scalars.mixDumpDevice = UInt32(devices.selectedLoopbackID)
        scalars.loopbackRate = devices.loopbackSampleRate
        scalars.isStreaming = enginePlaying ? 1 : 0
        scalars.tapIOArmed = captureModel.tapIOStartArmed ? 1 : 0
        scalars.dspUpsampling = dsp.isUpsamplingEnabled ? 1 : 0
        scalars.lockOwnsEgress = GridSession.ownsLockRate(gridHuntState) ? 1 : 0
        scalars.dspLoopLive = captureModel.signalPathDSPLiveAttached ? 1 : 0
        scalars.gridHuntParkJobInFlight = gridHuntParkJobInFlight ? 1 : 0
        quantap_session_execution_run_context_bind_host_session(&ctx, &scalars, "", "", "")
        return ctx
    }
}

extension StreamSession {
    func fillRestoreFacts(_ out: UnsafeMutablePointer<QuantapRestoreFacts>) {
        out.pointee.huntPhase = TrackRateRace.sessionPhase(gridHuntState)
        out.pointee.streaming = enginePlaying ? 1 : 0
        out.pointee.gain = Float(volume.localDACGain)
        out.pointee.volume = volume.dacVolumeRequest(allowClientRestart: false)
        volume.applyPanAndPublishDecibels()
    }
}

extension StreamSession {
    var sourceToSinkDSPOffMixHz: Double {
        quantap_dac_clock_intent_mix(output.sourceToSinkClockIntentCtx(), 0, 0)
    }

    func sourceToSinkClockMatchesLockedRate(_ format: StreamFormat) -> Bool {
        let chrome = output.currentSourceToSinkDACChrome()
        return LocalDACClock.rateMatches(chrome.physicalHz, format.sampleRate)
    }

    func sourceToSinkClientMatchesPlayRate(_ format: StreamFormat) -> Bool {
        let chrome = output.currentSourceToSinkDACChrome()
        return LocalDACClock.rateMatches(chrome.clientHz, format.sampleRate)
    }

    func sourceToSinkRingMatchesPlayFormat(_ format: StreamFormat) -> Bool {
        let ring = buffer.format
        return quantap_local_dac_ring_matches_play_format(
            output.sourceToSinkLive ? 1 : 0,
            ring.sampleRate,
            Int32(LocalDACClock.pipeBitDepth(ring.bitDepth)),
            Int32(LocalDACClock.ringChannels(ring.channels)),
            ring.isFloat ? 1 : 0,
            format.sampleRate,
            Int32(LocalDACClock.pipeBitDepth(format.bitDepth)),
            Int32(LocalDACClock.ringChannels(format.channels)),
            format.isFloat ? 1 : 0
        ) != 0
    }

    func snapshotSourceToSinkIOPhase() -> DACIOSnapshot {
        var phase: Int32 = 0
        var hz = 0.0
        if let deadline = output.sourceToSinkDeadline() {
            quantap_dac_deadline_io_phase_read(deadline, &phase, &hz)
        }
        let mapped: DACIOPhase = switch phase {
        case Int32(quantapDACIOPhaseReopening): .reopening
        case Int32(quantapDACIOPhaseSettling): .settling
        default: .ready
        }
        return DACIOSnapshot(phase: mapped, targetHz: hz)
    }

    func noteSourceToSinkFinalEgressHz(_ hz: Double) {
        var next = 0.0
        let changed = quantap_dac_clock_intent_note(output.sourceToSinkClockIntentCtx(), hz, &next) != 0
        guard changed else { return }
        QuantapLog.mixClock(.general, String(format: "DACIOPhase finalEgress=%.0f", next), component: .mixClock)
    }

    func allowOversampledClockForDSPOn() {
        quantap_dac_clock_intent_arm_on(output.sourceToSinkClockIntentCtx())
        QuantapLog.mixClock(.general, "localDAC-clock DSP-on Mix×L armed", component: .mixClock)
    }

    @discardableResult
    func armDSPOffOversampleGate(mixHz: Double) -> UInt64 {
        var cleared: Int32 = 0
        let epoch = quantap_dac_clock_intent_arm_off(output.sourceToSinkClockIntentCtx(), mixHz, &cleared)
        if cleared != 0 {
            QuantapLog.mixClock(.general, "DACIOPhase finalEgress=0 (DSP-off arm)", component: .mixClock)
        }
        return epoch
    }
}
