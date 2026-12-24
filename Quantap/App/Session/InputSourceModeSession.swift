import Foundation

extension StreamSession {
    static let inputSourceKey = "quantap.inputSource"

    func setInputSource(_ mode: InputSourceMode) {
        playbackEngine.switchSource(to: mode)
    }
}
