import Foundation
import Synchronization

final class UPnPAVTransportHandle: Sendable {
    private let rawHandle: SendableOpaquePointer?

    var raw: OpaquePointer? {
        rawHandle?.pointer
    }

    init() {
        rawHandle = quantap_av_transport_create().map(SendableOpaquePointer.init)
    }

    deinit {
        quantap_av_transport_destroy(raw)
    }

    func note(
        controlURL: String,
        streamURL: String,
        rate: Double,
        bits: Int32,
        channels: Int32,
        wavBody: Int32
    ) {
        controlURL.withCString { controlC in
            streamURL.withCString { streamC in
                quantap_av_transport_note(raw, controlC, streamC, rate, bits, channels, wavBody)
            }
        }
    }
}

final class HostPipeCommitScratch: Sendable {
    let upnpAV = UPnPAVTransportHandle()
    let rebuild = HostPipeCommitRebuildPending()
    private let flowFrames = Mutex<[HostFlowState]>([HostFlowState()])
    let cancel = HostCancelFlag()
    private let activeFlowCancel = Mutex<HostCancelFlag?>(nil)

    var isCurrentCancelSet: Bool {
        (activeFlowCancel.withLock { $0 } ?? cancel).isCancelled
    }

    func swapActiveFlowCancel(_ next: HostCancelFlag?) -> HostCancelFlag? {
        activeFlowCancel.withLock { current in
            let previous = current
            current = next
            return previous
        }
    }

    var flow: HostFlowState {
        flowFrames.withLock { $0[$0.count - 1] }
    }

    var flowFrameCount: Int {
        flowFrames.withLock { $0.count }
    }

    var rebuildReason: String {
        rebuild.reason
    }

    func setRebuildReason(_ text: String) {
        rebuild.reason = text
    }

    func pushFlowFrame() {
        flowFrames.withLock { frames in
            frames.append(frames[frames.count - 1].makingChild())
        }
    }

    func popFlowFrame() {
        flowFrames.withLock { frames in
            guard frames.count > 1 else { return }
            let child = frames.removeLast()
            frames[frames.count - 1].absorb(child)
        }
    }

    func adoptMultiplierMusic(_ music: StreamFormat, reconfigure: Int32) {
        let scratch = flow
        scratch.multiplierMusic = music
        scratch.multiplierReconfigure = reconfigure
    }
}

final class HostPipeCommitRebuildPending: Sendable {
    private struct State: Sendable {
        var reason = ""
        var target = StreamFormat.fallback
    }

    private let state = Mutex(State())

    var reason: String {
        get { state.withLock { $0.reason } }
        set { state.withLock { $0.reason = newValue } }
    }

    var target: StreamFormat {
        get { state.withLock { $0.target } }
        set { state.withLock { $0.target = newValue } }
    }
}

extension StreamSession {
    nonisolated func hostPipeCommitCtx() -> UnsafeMutableRawPointer {
        CBridgeTokenRegistry.rawContext(hostPipeToken)
    }

    func registerHostPipeCommitCallbacksIfNeeded() {
        QuantapHostCallbacksInstall.registerIfNeeded()
    }

    func hostTaskCancelled() -> Bool {
        hostPipeCommitScratch.isCurrentCancelSet
    }

    func runHostPipeCommitFlow(_ body: @escaping @Sendable () -> Void) async {
        registerHostPipeCommitCallbacksIfNeeded()
        publishHostPipeOffMainFacts()
        // Per-invocation flag so a new caller cannot reset a queued flow's cancellation state.
        let cancel = HostCancelFlag()
        if Task.isCancelled {
            cancel.mark(true)
        }
        let scratch = hostPipeCommitScratch
        await withTaskCancellationHandler {
            await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
                hostPipeCommitFlowQueue.async {
                    let previous = scratch.swapActiveFlowCancel(cancel)
                    defer { _ = scratch.swapActiveFlowCancel(previous) }
                    body()
                    cont.resume()
                }
            }
        } onCancel: {
            cancel.mark(true)
        }
        applyPendingHostPipePerforms()
    }

    func applyPendingHostPipePerforms() {
        quantap_host_pipe_drain_pending_performs()
        publishHostPipeOffMainFacts()
    }

    func hostPrefsWrite(key: String, intValue: Int32) {
        let defaults = AppSettingsStore.defaults
        if key == StreamSession.isUpsamplingEnabledKey
            || key == StreamSession.dspAllowImagingKey
            || key == StreamSession.always24BitPipeKey
            || key == StreamSession.always32BitPipeKey {
            defaults.set(intValue != 0, forKey: key)
            return
        }
        defaults.set(Int(intValue), forKey: key)
    }

    nonisolated func hostPipeCommitHandleSetText(slot: Int32, text: String) {
        if slot == Int32(quantapHostTextRebuildReason) {
            hostPipeCommitScratch.setRebuildReason(text)
        }
    }

    nonisolated func hostPipeCommitPushFlowFrame() {
        hostPipeCommitScratch.pushFlowFrame()
    }

    nonisolated func hostPipeCommitPopFlowFrame() {
        hostPipeCommitScratch.popFlowFrame()
        adoptPublishedDSPMultiplierMusic()
    }
}

private enum HostPipeCommitTrampolines {
    static let prefsWrite:
        @convention(c) (
            UnsafeMutableRawPointer,
            UnsafePointer<CChar>,
            Int32,
            UnsafePointer<QuantapPrefsValue>
        ) -> Void = { ctx, key, _, value in
            let decodedKey = QuantapCString.decode(key)
            let intValue = value.pointee.intValue
            hostPipeOnMainSessionAsync(ctx) { session in
                session.hostPrefsWrite(key: decodedKey, intValue: intValue)
            }
        }

    static let sample:
        @convention(c) (UnsafeMutableRawPointer, Int32, UnsafeMutableRawPointer) -> Void = { ctx, kind, facts in
            HostPipeSwiftDispatch.dispatchSample(ctx: ctx, kind: kind, facts: facts)
        }

    static let perform:
        @convention(c) (UnsafeMutableRawPointer, Int32) -> Void = { ctx, action in
            HostPipeSwiftDispatch.dispatchPerform(ctx: ctx, action: action)
        }

    static let setText:
        @convention(c) (UnsafeMutableRawPointer, Int32, UnsafePointer<CChar>) -> Void = { ctx, slot, text in
            let decoded = QuantapCString.decode(text)
            CBridgeTokenRegistry.lookup(ctx, as: StreamSession.self)?
                .hostPipeCommitHandleSetText(slot: slot, text: decoded)
        }

    static let flowPush: @convention(c) (UnsafeMutableRawPointer) -> Void = { ctx in
        CBridgeTokenRegistry.lookup(ctx, as: StreamSession.self)?.hostPipeCommitPushFlowFrame()
    }

    static let flowPop: @convention(c) (UnsafeMutableRawPointer) -> Void = { ctx in
        CBridgeTokenRegistry.lookup(ctx, as: StreamSession.self)?.hostPipeCommitPopFlowFrame()
    }
}

enum QuantapHostCallbacksInstall {
    private static let registered = Atomic<Bool>(false)

    static func registerIfNeeded() {
        if registered.exchange(true, ordering: .acquiringAndReleasing) { return }
        var callbacks = QuantapHostPipeCommitCallbacks()
        callbacks.prefsWrite = HostPipeCommitTrampolines.prefsWrite
        callbacks.sample = HostPipeCommitTrampolines.sample
        callbacks.perform = HostPipeCommitTrampolines.perform
        callbacks.setText = HostPipeCommitTrampolines.setText
        callbacks.flowPush = HostPipeCommitTrampolines.flowPush
        callbacks.flowPop = HostPipeCommitTrampolines.flowPop
        callbacks.sessionHostBound = 1
        callbacks.postLock = hostPostLockMakeTable()
        quantap_host_pipe_commit_callbacks_register(&callbacks)
    }
}
