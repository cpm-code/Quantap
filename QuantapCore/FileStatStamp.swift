import Darwin

public struct FileStatStamp: Hashable, Sendable {
    public var dev: dev_t
    public var ino: ino64_t
    public var sec: Int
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
