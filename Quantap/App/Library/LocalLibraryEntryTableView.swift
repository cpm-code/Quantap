import SwiftUI

struct LocalLibraryEntryTableView: View {
    let library: LocalLibraryController
    let rows: [LocalLibraryEntry]
    @Binding var sortOrder: [KeyPathComparator<LocalLibraryEntry>]
    // periphery:ignore - bound to Table selection
    @State private var selectedEntryID: String?

    var body: some View {
        Table(rows, selection: $selectedEntryID, sortOrder: $sortOrder) {
            TableColumn("#", value: \.sortTrackNumber) { (entry: LocalLibraryEntry) in
                Text(entry.displayTrackNumber)
            }
            .width(min: 28, ideal: 34, max: 44)

            TableColumn("Title", value: \.displayTitle) { (entry: LocalLibraryEntry) in
                let unsupported = entry.info?.unsupportedReason
                HStack(spacing: 6) {
                    Image(systemName: entry.isDirectory ? "folder.fill" : (unsupported != nil ? "exclamationmark.triangle" : "waveform"))
                        .foregroundStyle(entry.isDirectory ? Color.accentColor : (unsupported != nil ? Color.orange : Color.secondary))
                    Text(entry.displayTitle)
                        .lineLimit(1)
                        .foregroundStyle(unsupported != nil ? .secondary : .primary)
                }
                .infoHover(unsupported ?? "")
            }
            .width(min: 160, ideal: 240)

            TableColumn("Artist", value: \.displayArtist)
                .width(min: 100, ideal: 140)

            TableColumn("Album", value: \.displayAlbum)
                .width(min: 100, ideal: 140)

            TableColumn("Format", value: \.displayFormat)
                .width(min: 110, ideal: 145)

            TableColumn("Duration", value: \.sortDurationSeconds) { (entry: LocalLibraryEntry) in
                Text(entry.displayDuration)
            }
            .width(min: 52, ideal: 60, max: 72)
        }
        .contextMenu(forSelectionType: String.self) { ids in
            if let first = ids.first,
               let entry = rows.first(where: { $0.id == first }) {
                if entry.isDirectory {
                    Button("Open Folder") { library.openDirectory(entry.url) }
                } else {
                    Button("Play Now") { library.playTrackFromDisplayedList(entry, orderedEntries: rows) }
                    Button("Play Next") { library.enqueueNext(entry) }
                    Button("Add to Queue") { library.appendToQueue(entry) }
                    if !library.playlists.isEmpty {
                        Menu("Add to Playlist") {
                            ForEach(library.playlists) { playlist in
                                Button(playlist.name) {
                                    library.addToPlaylist(entry, playlistID: playlist.id)
                                }
                            }
                        }
                    }
                    if let pid = library.selectedPlaylistID,
                       !library.isSearching,
                       let idx = library.playlistEntries.firstIndex(where: { $0.id == entry.id }) {
                        Divider()
                        Button("Remove from Playlist", role: .destructive) {
                            library.removeFromPlaylist(at: idx, playlistID: pid)
                        }
                    }
                }
            }
        } primaryAction: { ids in
            if let first = ids.first,
               let entry = rows.first(where: { $0.id == first }) {
                library.playTrackFromDisplayedList(entry, orderedEntries: rows)
            }
        }
    }
}

struct LocalLibraryBreadcrumbBar: View {
    let library: LocalLibraryController

    var body: some View {
        ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 4) {
                ForEach(Array(library.breadcrumbs.enumerated()), id: \.offset) { idx, url in
                    if idx > 0 {
                        Image(systemName: "chevron.right")
                            .font(.caption2)
                            .foregroundStyle(.tertiary)
                    }
                    Button(url.lastPathComponent) {
                        library.openDirectory(url)
                    }
                    .buttonStyle(.plain)
                    .font(.caption.weight(idx == library.breadcrumbs.count - 1 ? .semibold : .regular))
                }
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
        }
    }
}
