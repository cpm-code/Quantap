import Foundation
import Synchronization

final class UPnPAVTransportHandle {
    let raw: OpaquePointer?

    init() {
        raw = quantap_av_transport_create()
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

final class HostPipeCommitScratch {
    let upnpAV = UPnPAVTransportHandle()
    var rebuild = HostPipeCommitRebuildPending()
    private var flowFrames: [HostFlowScratch] = [HostFlowScratch()]
    let cancel = HostCancelFlag()

    var flow: HostFlowScratch {
        flowFrames[flowFrames.count - 1]
    }

    func pushFlowFrame() {
        flowFrames.append(flow.makingChild())
    }

    func popFlowFrame() {
        guard flowFrames.count > 1 else { return }
        let child = flowFrames.removeLast()
        flowFrames[flowFrames.count - 1].absorb(child)
    }
}

final class HostPipeCommitRebuildPending {
    var reason = ""
    var target = StreamFormat.fallback
}

extension StreamSession {
    nonisolated func hostPipeCommitCtx() -> UnsafeMutableRawPointer {
        CBridgeTokenRegistry.rawContext(hostPipeToken)
    }

    func registerHostPipeCommitCallbacksIfNeeded() {
        QuantapHostCallbacksInstall.registerIfNeeded()
    }

    func hostTaskCancelled() -> Bool {
        hostPipeCommitScratch.cancel.isCancelled
    }

    func runHostPipeCommitFlow(_ body: @escaping () -> Void) async {
        registerHostPipeCommitCallbacksIfNeeded()
        publishHostPipeOffMainFacts()
        let cancel = hostPipeCommitScratch.cancel
        cancel.reset()
        if Task.isCancelled {
            cancel.mark(true)
        }
        let queued = HostQueuedBody(body)
        await withTaskCancellationHandler {
            await withCheckedContinuation { (cont: CheckedContinuation<Void, Never>) in
                hostPipeCommitFlowQueue.async {
                    queued.body()
                    cont.resume()
                }
            }
        } onCancel: {
            cancel.mark(true)
        }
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

    func hostPipeCommitHandleSetText(slot: Int32, text: String) {
        if slot == Int32(quantapHostTextRebuildReason) {
            hostPipeCommitScratch.rebuild.reason = text
        }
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
            hostPipeOnMainSession(ctx) { session in
                session.hostPipeCommitHandleSetText(slot: slot, text: decoded)
            }
        }

    static let flowPush: @convention(c) (UnsafeMutableRawPointer) -> Void = { ctx in
        hostPipeOnMainSession(ctx) { session in
            session.hostPipeCommitScratch.pushFlowFrame()
        }
    }

    static let flowPop: @convention(c) (UnsafeMutableRawPointer) -> Void = { ctx in
        hostPipeOnMainSession(ctx) { session in
            session.hostPipeCommitScratch.popFlowFrame()
            session.adoptPublishedDSPMultiplierMusic()
        }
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
