import Foundation

final class FormatCoordinator: Sendable {
    private let handleRef: SendableOpaquePointer

    var handle: OpaquePointer {
        handleRef.pointer
    }

    init() {
        handleRef = SendableOpaquePointer(quantap_format_coordinator_create())
    }

    deinit {
        Self.destroyHandle(handle)
    }

    private static func destroyHandle(_ handle: OpaquePointer) {
        quantap_format_coordinator_destroy(handle)
    }

    func start() {
        quantap_format_coordinator_start(handle, MusicAppleScript.queue)
    }

    var isPlaying: Bool {
        quantap_format_coordinator_is_playing(handle) != 0
    }

    var notifiedPlaying: Bool? {
        let code = quantap_format_coordinator_notified_playing(handle)
        if code < 0 { return nil }
        return code != 0
    }

    func chromePlaying(tapMusicIO: Bool) -> Bool {
        quantap_format_coordinator_chrome_playing(handle, tapMusicIO ? 1 : 0) != 0
    }

    func applyPlayback(_ playing: Bool) {
        _ = quantap_format_coordinator_apply_playback(handle, playing ? 1 : 0)
    }

    func setOnPlayerInfo(_ body: @escaping @Sendable (MusicPlayerInfo) -> Void) {
        let token = CBridgeTokenRegistry.retainRegister(CBridgeValueBox(body))
        let ctx = CBridgeTokenRegistry.rawContext(token)
        quantap_format_coordinator_set_on_player_info(
            handle,
            { ctx, info in
                CBridgeTokenRegistry.lookup(ctx, as: CBridgeValueBox<@Sendable (MusicPlayerInfo) -> Void>.self)?
                    .value(info.pointee)
            },
            ctx,
            CBridgeTokenRegistry.releaseCallback
        )
    }

    func setOnPlaybackChange(_ body: @escaping @Sendable (Bool) -> Void) {
        let token = CBridgeTokenRegistry.retainRegister(CBridgeValueBox(body))
        let ctx = CBridgeTokenRegistry.rawContext(token)
        quantap_format_coordinator_set_on_playback_change(
            handle,
            { ctx, playing in
                CBridgeTokenRegistry.lookup(ctx, as: CBridgeValueBox<@Sendable (Bool) -> Void>.self)?
                    .value(playing != 0)
            },
            ctx,
            CBridgeTokenRegistry.releaseCallback
        )
    }
}
