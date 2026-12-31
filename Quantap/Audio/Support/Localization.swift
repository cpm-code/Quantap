import Foundation

@inlinable
func loc(_ text: LocalizedStringResource) -> String {
    String(localized: text)
}
