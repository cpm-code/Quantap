import Foundation

enum AlbumBadgeHuntHint {
    static func apply(_ hint: AlbumBadgeHint) {
        quantap_grid_hunt_set_album_badge_hint(Int32(hint.rawValue))
    }

    static func clear() {
        apply(.none)
    }

    static var current: AlbumBadgeHint {
        AlbumBadgeHint(rawValue: Int(quantap_grid_hunt_album_badge_hint())) ?? .none
    }

    static var parkHz: Double? {
        let hz = quantap_grid_hunt_album_badge_hint_park_hz()
        return hz >= StreamFormat.minRate ? hz : nil
    }
}
