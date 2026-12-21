import Foundation

enum AlbumBadgeParse {
    static func hint(fromPage data: Data) -> AlbumBadgeHint {
        guard let root = AppleMusicPageScript.jsonRoot(from: data) else { return .none }
        return hint(fromJSON: root)
    }

    static func hint(fromJSON root: Any) -> AlbumBadgeHint {
        var sawLossless = false
        var sawHiRes = false
        AppleMusicJSONWalk.walkObjects(root) { object in
            guard let badges = object["audioBadges"] as? [String: Any] else { return }
            if flag(badges["hiResLossless"]) { sawHiRes = true }
            if flag(badges["lossless"]) { sawLossless = true }
        }
        if sawHiRes { return .hiResLossless }
        if sawLossless { return .lossless }
        return .none
    }

    private static func flag(_ value: Any?) -> Bool {
        switch value {
        case let flag as Bool:
            return flag
        case let number as NSNumber:
            return number.boolValue
        case let text as String:
            let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
            return trimmed == "true" || trimmed == "1"
        default:
            return false
        }
    }
}
