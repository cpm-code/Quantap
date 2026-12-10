import SwiftUI

private struct AppSettingsStoreKey: EnvironmentKey {
    static let defaultValue: AppSettingsStore? = nil
}

private struct CaptureChromeModelKey: EnvironmentKey {
    static let defaultValue: SessionCaptureChromeModel? = nil
}

private struct OutputControllerKey: EnvironmentKey {
    static let defaultValue: SessionOutputController? = nil
}

private struct VolumeControllerKey: EnvironmentKey {
    static let defaultValue: SessionVolumeController? = nil
}

private struct DeviceControllerKey: EnvironmentKey {
    static let defaultValue: SessionDeviceController? = nil
}

private struct DSPModelKey: EnvironmentKey {
    static let defaultValue: SessionDSPModel? = nil
}

private struct AnalyserModelKey: EnvironmentKey {
    static let defaultValue: SessionAnalyserModel? = nil
}

private struct DiagnosticsModelKey: EnvironmentKey {
    static let defaultValue: SessionDiagnosticsModel? = nil
}

private struct HopCardModelKey: EnvironmentKey {
    static let defaultValue: SessionHopCardModel? = nil
}

private struct MusicControllerKey: EnvironmentKey {
    static let defaultValue: SessionMusicController? = nil
}

private struct LANControllerKey: EnvironmentKey {
    static let defaultValue: SessionLANController? = nil
}

extension EnvironmentValues {
    var appSettings: AppSettingsStore? {
        get { self[AppSettingsStoreKey.self] }
        set { self[AppSettingsStoreKey.self] = newValue }
    }

    var captureChromeModel: SessionCaptureChromeModel? {
        get { self[CaptureChromeModelKey.self] }
        set { self[CaptureChromeModelKey.self] = newValue }
    }

    var outputController: SessionOutputController? {
        get { self[OutputControllerKey.self] }
        set { self[OutputControllerKey.self] = newValue }
    }

    var volumeController: SessionVolumeController? {
        get { self[VolumeControllerKey.self] }
        set { self[VolumeControllerKey.self] = newValue }
    }

    var deviceController: SessionDeviceController? {
        get { self[DeviceControllerKey.self] }
        set { self[DeviceControllerKey.self] = newValue }
    }

    var dspModel: SessionDSPModel? {
        get { self[DSPModelKey.self] }
        set { self[DSPModelKey.self] = newValue }
    }

    var analyserModel: SessionAnalyserModel? {
        get { self[AnalyserModelKey.self] }
        set { self[AnalyserModelKey.self] = newValue }
    }

    var diagnosticsModel: SessionDiagnosticsModel? {
        get { self[DiagnosticsModelKey.self] }
        set { self[DiagnosticsModelKey.self] = newValue }
    }

    var hopCardModel: SessionHopCardModel? {
        get { self[HopCardModelKey.self] }
        set { self[HopCardModelKey.self] = newValue }
    }

    var musicController: SessionMusicController? {
        get { self[MusicControllerKey.self] }
        set { self[MusicControllerKey.self] = newValue }
    }

    var lanController: SessionLANController? {
        get { self[LANControllerKey.self] }
        set { self[LANControllerKey.self] = newValue }
    }
}

@MainActor
extension View {
    func quantapSessionEnvironment(
        _ session: StreamSession,
        settings: AppSettingsStore = .shared
    ) -> some View {
        environment(\.appSettings, settings)
            .environment(\.captureChromeModel, session.captureModel)
            .environment(\.outputController, session.output)
            .environment(\.volumeController, session.volume)
            .environment(\.deviceController, session.devices)
            .environment(\.dspModel, session.dsp)
            .environment(\.analyserModel, session.analyser)
            .environment(\.diagnosticsModel, session.diagnostics)
            .environment(\.hopCardModel, session.hopCards)
            .environment(\.musicController, session.music)
            .environment(\.lanController, session.lan)
    }
}
