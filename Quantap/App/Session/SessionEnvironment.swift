import SwiftUI

private struct AppSettingsStoreKey: EnvironmentKey {
    static let defaultValue: AppSettingsStore? = nil
}

extension EnvironmentValues {
    var appSettings: AppSettingsStore? {
        get { self[AppSettingsStoreKey.self] }
        set { self[AppSettingsStoreKey.self] = newValue }
    }
}

@MainActor
extension View {
    func quantapSessionEnvironment(
        _ session: StreamSession,
        settings: AppSettingsStore = .shared
    ) -> some View {
        _ = session
        return environment(\.appSettings, settings)
    }
}
