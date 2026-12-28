import Darwin

public struct FileStatStamp: Hashable, Sendable {
    // periphery:ignore - FileStatStamp cache key via synthesized Hashable/Equatable
    public var dev: dev_t
    // periphery:ignore - FileStatStamp cache key via synthesized Hashable/Equatable
    public var ino: ino64_t
    // periphery:ignore - FileStatStamp cache key via synthesized Hashable/Equatable
    public var sec: Int
    // periphery:ignore - FileStatStamp cache key via synthesized Hashable/Equatable
    public var nsec: Int
    public var size: off_t

    public static func read(path: String) -> FileStatStamp? {
        var info = stat()
        guard stat(path, &info) == 0 else { return nil }
        return FileStatStamp(
            dev: info.st_dev,
            ino: info.st_ino,
            sec: info.st_mtimespec.tv_sec,
            nsec: info.st_mtimespec.tv_nsec,
            size: info.st_size
        )
    }
}
