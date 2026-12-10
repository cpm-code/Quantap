import Foundation

public enum QuantapCoreWAV {
    public static let headerBytes = 44
    public static let unknownLengthSize: UInt32 = 0xFFFF_FFFF
    public static let finiteDataSize: UInt32 = 0x7FFF_FFF0

    public static func fourCC(_ tag: String) -> UInt32 {
        tag.utf8.reduce(0) { ($0 << 8) | UInt32($1) }
    }
}
