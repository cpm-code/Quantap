import Foundation

public enum QuantapCorePanelOrder {
    public static func resolve(_ stored: [String]?, known: [String]) -> [String] {
        guard let stored, !stored.isEmpty else { return known }
        let knownSet = Set(known)
        var seen = Set<String>()
        var ordered: [String] = []
        ordered.reserveCapacity(known.count)
        for raw in stored where knownSet.contains(raw) && seen.insert(raw).inserted {
            ordered.append(raw)
        }
        for id in known where !seen.contains(id) {
            ordered.append(id)
        }
        return ordered
    }

    public static func moved(_ order: [String], from: Int, to: Int, known: [String]) -> [String] {
        let current = resolve(order, known: known)
        guard current.indices.contains(from), to >= 0, to <= current.count, from != to else {
            return current
        }
        var next = current
        let item = next.remove(at: from)
        next.insert(item, at: min(max(to, 0), next.count))
        return next
    }

    public static func dropped(
        _ order: [String],
        sourceRaw: String?,
        onto target: String,
        known: [String]
    ) -> [String] {
        let current = resolve(order, known: known)
        guard let sourceRaw,
              let from = current.firstIndex(of: sourceRaw),
              let to = current.firstIndex(of: target)
        else { return current }
        return moved(current, from: from, to: to, known: known)
    }
}
