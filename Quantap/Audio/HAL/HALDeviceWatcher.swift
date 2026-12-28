import CoreAudio
import Foundation
import Synchronization

final class HALDeviceWatcher: Sendable {
    private struct State: Sendable {
        var watch: SendableOpaquePointer?
        var token: UInt = 0
        var generation: UInt64 = 0
        var onChange: (@Sendable () -> Void)?
    }

    private let state = Mutex(State())

    var onChange: (@Sendable () -> Void)? {
        get { state.withLock { $0.onChange } }
        set { state.withLock { $0.onChange = newValue } }
    }

    func start() {
        let captured = state.withLock { s -> (UInt, UInt64)? in
            guard s.watch == nil else { return nil }
            return (CBridgeTokenRegistry.register(self), s.generation)
        }
        guard let (id, gen) = captured else { return }
        var out: OpaquePointer?
        let status = quantap_device_watch_start(quantapDeviceWatchTrampoline, CBridgeTokenRegistry.rawContext(id), &out)
        if status == noErr {
            let outHandle = out.map(SendableOpaquePointer.init)
            let keep = state.withLock { s -> Bool in
                guard s.generation == gen, s.watch == nil, let outHandle else { return false }
                s.token = id
                s.watch = outHandle
                return true
            }
            if !keep {
                CBridgeTokenRegistry.unregister(id)
                if let out { Self.stopWatch(out) }
            }
        } else {
            CBridgeTokenRegistry.unregister(id)
        }
    }

    private static func stopWatch(_ watch: OpaquePointer) {
        _ = quantap_device_watch_stop(watch)
    }

    func stop() {
        let (activeToken, activeWatch) = state.withLock { s -> (UInt, SendableOpaquePointer?) in
            // Invalidate any in-flight start() that has not yet stored its watch handle.
            s.generation &+= 1
            let t = s.token
            let w = s.watch
            s.token = 0
            s.watch = nil
            return (t, w)
        }
        if activeToken != 0 {
            CBridgeTokenRegistry.unregister(activeToken)
        }
        if let activeWatch {
            Self.stopWatch(activeWatch.pointer)
        }
    }

    fileprivate static func dispatchChange(_ ctx: UnsafeMutableRawPointer?) {
        CBridgeTokenRegistry.lookup(ctx, as: HALDeviceWatcher.self)?.onChange?()
    }

    deinit { stop() }
}

private func quantapDeviceWatchTrampoline(_ context: UnsafeMutableRawPointer?) {
    HALDeviceWatcher.dispatchChange(context)
}

enum HALMonitorList {
    static func resolveID(
        previous: UInt32,
        devices: [(id: UInt32, uid: String)],
        preferredUID: String? = nil,
        fallback: UInt32 = 0,
        firstID: UInt32? = nil
    ) -> UInt32 {
        let previousListed = previous != 0 && devices.contains(where: { $0.id == previous })
        var preferredMatch: UInt32 = 0
        if let uid = preferredUID, !uid.isEmpty,
           let match = devices.first(where: { $0.uid == uid }) {
            preferredMatch = match.id
        }
        let fallbackListed = fallback != 0 && devices.contains(where: { $0.id == fallback })
        let first = firstID ?? devices.first?.id ?? 0
        return quantap_hal_monitor_resolve_id(previous, previousListed ? 1 : 0, preferredMatch, fallback, fallbackListed ? 1 : 0, first)
    }

    static func contains(_ id: UInt32, devices: [(id: UInt32, uid: String)]) -> Bool {
        quantap_hal_monitor_contains(id, devices.contains(where: { $0.id == id }) ? 1 : 0) != 0
    }

    static func alertRouteCaption(deviceName: String) -> String {
        let name = deviceName.trimmingCharacters(in: .whitespacesAndNewlines)
        if name.isEmpty || name == "—" {
            return "Alerts on System Output"
        }
        return "Alerts on System Output (\(name))"
    }
}

enum DACRetargetJobKind: Equatable, CaseIterable, Sendable { case deviceList; case dacPick; case pipeRetarget }

enum DACRetargetGeneration {
    static func bump(_ generation: inout UInt64) -> UInt64 {
        generation &+= 1
        return generation
    }

    static func shouldAbort(jobGeneration: UInt64, currentGeneration: UInt64, cancelled: Bool) -> Bool {
        quantap_dac_retarget_should_abort(jobGeneration, currentGeneration, cancelled ? Int32(1) : Int32(0)) != 0
    }

    static func supersedes(incoming: DACRetargetJobKind, running: DACRetargetJobKind) -> Bool {
        quantap_dac_retarget_supersedes(policyCode(incoming), policyCode(running)) != 0
    }
}
