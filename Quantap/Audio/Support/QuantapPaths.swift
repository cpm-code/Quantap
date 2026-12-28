import Foundation

enum QuantapPaths {
    static var appSupportName: String {
        QuantapCString.fill(24) { quantap_paths_app_support_name($0, $1) }
    }

    static func applicationSupportDirectory() -> URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent(appSupportName, isDirectory: true)
    }

    static func isOwnVirtualDevice(_ name: String) -> Bool {
        name.withCString { quantap_paths_is_own_virtual_device($0) != 0 }
    }

    static func ensureDirectory(_ url: URL) throws {
        try FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
    }

    static func writeAtomically(_ data: Data, to url: URL) throws {
        try ensureDirectory(url.deletingLastPathComponent())
        try data.write(to: url, options: .atomic)
    }
}
