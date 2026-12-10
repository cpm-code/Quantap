import Foundation

enum OPRASearchText {
    static func normalized(_ raw: String) -> String {
        raw.folding(options: [.caseInsensitive, .diacriticInsensitive], locale: .current)
            .lowercased()
            .split(whereSeparator: \.isWhitespace)
            .joined(separator: " ")
    }
}

enum OPRABrowserChrome {
    static let noMatches = "No headphones match."

    static func keptSelection(selectedID: String?, visibleIDs: [String]) -> String? {
        guard let selectedID, visibleIDs.contains(selectedID) else { return nil }
        return selectedID
    }
}

enum OPRACatalog {
    static let defaultDatabaseURL = URL(string: "https://raw.githubusercontent.com/opra-project/OPRA/main/dist/database_v1.jsonl")!
    static let repoURL = URL(string: "https://github.com/opra-project/OPRA")!
    static let licenseURL = URL(string: "https://creativecommons.org/licenses/by-sa/4.0/")!
    static let blurb = "OPRA is an open, community-maintained directory of headphone EQ compensation curves (CC BY-SA 4.0)."

    static var refreshInterval: TimeInterval {
        TimeInterval(quantap_opra_refresh_interval_seconds())
    }

    static var staleAfter: TimeInterval {
        TimeInterval(quantap_opra_stale_after_seconds())
    }

    struct Vendor: Equatable, Sendable, Identifiable {
        var id: String
        var name: String
    }

    struct Product: Equatable, Sendable, Identifiable {
        var id: String
        var vendorID: String
        var name: String
        var subtype: String
        var blurb: String?

        var isHeadphoneSubtype: Bool {
            subtype.withCString { quantap_opra_is_headphone_subtype($0) != 0 }
        }
    }

    struct EQProfile: Equatable, Sendable, Identifiable {
        var id: String
        var productID: String
        var author: String
        var details: String?
        var link: String?
        var gainDb: Double
        var bands: [Band]
    }

    struct Band: Equatable, Sendable {
        var type: String
        var frequency: Double
        var gainDb: Double
        var q: Double?
        var slope: Int?
    }

    struct Snapshot: Equatable, Sendable {
        var fetchedAt: Date
        var vendors: [Vendor]
        var products: [Product]
        var eqs: [EQProfile]

        var headphones: [Product] {
            products.filter(\.isHeadphoneSubtype)
        }
    }

    enum ParseError: Error, Sendable { case empty, malformed }

    static func rowKind(_ type: String) -> Int32 {
        type.withCString { quantap_opra_row_kind($0) }
    }

    static func acceptsProductType(_ productType: String?) -> Bool {
        (productType ?? "").withCString { quantap_opra_accepts_product_type($0) != 0 }
    }

    static func productSubtype(_ raw: String?) -> String {
        QuantapCString.fill(64) { buf, n in
            _ = (raw ?? "").withCString { quantap_opra_product_subtype($0, buf, n) }
        }
    }

    static func bandAccepts(type: String?, hasFrequency: Bool) -> Bool {
        (type ?? "").withCString { quantap_opra_band_accepts($0, hasFrequency ? 1 : 0) != 0 }
    }

    static func eqAccepts(author: String?, bandCount: Int) -> Bool {
        (author ?? "").withCString { quantap_opra_eq_accepts($0, Int32(bandCount)) != 0 }
    }

    static func parseJSONL(_ data: Data, fetchedAt: Date = Date()) throws -> Snapshot {
        guard !data.isEmpty else { throw ParseError.empty }
        var vendors: [Vendor] = []
        var vendorIDs: Set<String> = []
        var products: [Product] = []
        var productIDs: Set<String> = []
        var eqs: [EQProfile] = []
        var eqIDs: Set<String> = []
        let text = String(decoding: data, as: UTF8.self)
        for line in text.split(whereSeparator: \.isNewline) {
            let trimmed = line.trimmingCharacters(in: .whitespaces)
            guard !trimmed.isEmpty, let row = trimmed.data(using: .utf8),
                  let obj = try? JSONSerialization.jsonObject(with: row) as? [String: Any],
                  let type = obj["type"] as? String,
                  let id = obj["id"] as? String,
                  let dataObj = obj["data"] as? [String: Any]
            else { continue }
            switch rowKind(type) {
            case Int32(quantapOPRARowVendor):
                let name = (dataObj["name"] as? String) ?? id
                guard vendorIDs.insert(id).inserted else { continue }
                vendors.append(Vendor(id: id, name: name))
            case Int32(quantapOPRARowProduct):
                guard acceptsProductType(dataObj["type"] as? String), productIDs.insert(id).inserted else { continue }
                products.append(Product(
                    id: id,
                    vendorID: (dataObj["vendor_id"] as? String) ?? "",
                    name: (dataObj["name"] as? String) ?? id,
                    subtype: productSubtype(dataObj["subtype"] as? String),
                    blurb: dataObj["blurb"] as? String
                ))
            case Int32(quantapOPRARowEQ):
                guard let params = dataObj["parameters"] as? [String: Any],
                      let author = dataObj["author"] as? String,
                      let rawBands = params["bands"] as? [[String: Any]]
                else { continue }
                let gain = (params["gain_db"] as? NSNumber)?.doubleValue ?? 0
                let bands: [Band] = rawBands.compactMap { b in
                    let t = b["type"] as? String
                    let freq = (b["frequency"] as? NSNumber)?.doubleValue
                    guard bandAccepts(type: t, hasFrequency: freq != nil), let t, let freq else { return nil }
                    return Band(
                        type: t,
                        frequency: freq,
                        gainDb: (b["gain_db"] as? NSNumber)?.doubleValue ?? 0,
                        q: (b["q"] as? NSNumber)?.doubleValue,
                        slope: (b["slope"] as? NSNumber)?.intValue
                    )
                }
                guard eqAccepts(author: author, bandCount: bands.count), eqIDs.insert(id).inserted else { continue }
                eqs.append(EQProfile(
                    id: id,
                    productID: (dataObj["product_id"] as? String) ?? "",
                    author: author,
                    details: dataObj["details"] as? String,
                    link: dataObj["link"] as? String,
                    gainDb: gain,
                    bands: bands
                ))
            default:
                continue
            }
        }
        guard quantap_opra_snapshot_ok(Int32(vendors.count), Int32(products.count), Int32(eqs.count)) != 0 else {
            throw ParseError.malformed
        }
        return Snapshot(fetchedAt: fetchedAt, vendors: vendors, products: products, eqs: eqs)
    }

    struct IndexedHeadphone: Sendable {
        var product: Product
        var vendor: Vendor?
        var name: String
        var vendorName: String
        var productID: String
        var subtype: String
        var blurb: String
        var index: Int32
    }

    static func buildSearchIndex(_ snap: Snapshot) -> [IndexedHeadphone] {
        let vendors = Dictionary(snap.vendors.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        return snap.headphones.enumerated().map { idx, p in
            let v = vendors[p.vendorID]
            return IndexedHeadphone(
                product: p,
                vendor: v,
                name: OPRASearchText.normalized(p.name),
                vendorName: OPRASearchText.normalized(v?.name ?? ""),
                productID: OPRASearchText.normalized(p.id),
                subtype: OPRASearchText.normalized(p.subtype),
                blurb: OPRASearchText.normalized(p.blurb ?? ""),
                index: Int32(idx)
            )
        }.sorted { lhs, rhs in
            let cmp = (lhs.vendor?.name ?? "").localizedStandardCompare(rhs.vendor?.name ?? "")
            if cmp != .orderedSame { return cmp == .orderedAscending }
            return lhs.product.name.localizedStandardCompare(rhs.product.name) == .orderedAscending
        }
    }
}
