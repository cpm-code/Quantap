import Foundation

enum InputSourceMode: String, CaseIterable, Identifiable, Sendable {
    case appleMusic
    case localFiles

    var id: String {
        rawValue
    }

    var label: String {
        switch self {
        case .appleMusic: loc("Music")
        case .localFiles: loc("Library")
        }
    }

    var systemImage: String {
        switch self {
        case .appleMusic: "music.note"
        case .localFiles: "music.note.list"
        }
    }

    func isEnabled(musicAppRunning: Bool) -> Bool {
        self == .localFiles || musicAppRunning
    }
}
