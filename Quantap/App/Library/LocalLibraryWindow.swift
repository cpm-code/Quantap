import AppKit
import SwiftUI
import UniformTypeIdentifiers

enum LocalLibraryWindow {
    static let id = "local-library"
    static let title = "Library"
}

struct LocalLibraryView: View {
    private static let headerHeight: CGFloat = 34

    var session: StreamSession
    @State private var selectedEntryID: String?
    @State private var showsQueue = true
    @State private var isDropTargeted = false
    @State private var sortOrder: [KeyPathComparator<LocalLibraryEntry>] = []

    private var library: LocalLibraryController {
        session.localLibrary
    }

    private var sortedDisplayedEntries: [LocalLibraryEntry] {
        let base = library.displayedEntries
        guard !sortOrder.isEmpty else { return base }
        let dirs = base.filter(\.isDirectory)
        let files = base.filter { !$0.isDirectory }.sorted(using: sortOrder)
        return dirs + files
    }

    var body: some View {
        NavigationSplitView {
            sidebar
                .navigationSplitViewColumnWidth(min: 200, ideal: 220, max: 280)
        } detail: {
            HSplitView {
                browserPane
                    .frame(minWidth: 340, maxWidth: .infinity, maxHeight: .infinity)
                if showsQueue {
                    queuePane
                        .frame(minWidth: 200, maxWidth: 300, maxHeight: .infinity)
                }
            }
            .safeAreaInset(edge: .bottom, spacing: 0) {
                LocalLibraryPlayerBar(library: library)
            }
        }
        .searchable(
            text: Binding(
                get: { library.searchQuery },
                set: { library.updateSearch(query: $0) }
            ),
            prompt: "Search library…"
        )
        .toolbar {
            ToolbarItem(placement: .navigation) {
                Button {
                    library.addFolderViaPanel()
                } label: {
                    Label("Add Folder…", systemImage: "folder.badge.plus")
                }
            }
            ToolbarItem(placement: .automatic) {
                Button {
                    library.reindexReachableRoots()
                } label: {
                    if library.isIndexing {
                        ProgressView()
                            .controlSize(.small)
                    } else {
                        Label("Rescan", systemImage: "arrow.clockwise")
                    }
                }
                .help("Rescan reachable folders into library index (\(library.indexedTrackCount) indexed)")
                .disabled(library.isIndexing || library.roots.isEmpty)
            }
            ToolbarItem(placement: .automatic) {
                Toggle(isOn: $showsQueue) {
                    Label("Up Next", systemImage: "list.bullet")
                }
                .help("Show or hide the Up Next queue")
            }
        }
        .onDrop(of: [.fileURL], isTargeted: $isDropTargeted) { providers in
            handleDrop(providers)
        }
        .overlay {
            if isDropTargeted {
                RoundedRectangle(cornerRadius: 8)
                    .strokeBorder(Color.accentColor, lineWidth: 2)
                    .padding(6)
                    .allowsHitTesting(false)
            }
        }
        .onKeyPress(.space) {
            guard !TextEntryFocus.shared.isTyping,
                  !(NSApp.keyWindow?.firstResponder is NSTextView),
                  !library.queue.isEmpty
            else { return .ignored }
            library.togglePlayPause()
            return .handled
        }
        .frame(minWidth: 780, minHeight: 500)
    }

    private var sidebar: some View {
        List {
            Section("Folders & Volumes") {
                if library.roots.isEmpty {
                    Text("No folders added")
                        .foregroundStyle(.secondary)
                        .font(.caption)
                }
                ForEach(library.roots) { root in
                    HStack(spacing: 6) {
                        Image(systemName: root.isReachable ? "folder.fill" : "externaldrive.badge.xmark")
                            .foregroundStyle(root.isReachable ? Color.accentColor : Color.secondary)
                        Text(root.name)
                            .lineLimit(1)
                            .foregroundStyle(root.isReachable ? .primary : .secondary)
                    }
                    .contentShape(Rectangle())
                    .listRowBackground(
                        library.selectedPlaylistID == nil && library.currentRoot?.id == root.id
                            ? Color.accentColor.opacity(0.18)
                            : Color.clear
                    )
                    .onTapGesture {
                        library.selectRoot(root)
                    }
                    .contextMenu {
                        Button("Remove", role: .destructive) {
                            library.removeRoot(root)
                        }
                    }
                }
            }
            Section("Playlists") {
                if library.playlists.isEmpty {
                    Text("No playlists")
                        .foregroundStyle(.secondary)
                        .font(.caption)
                }
                ForEach(library.playlists) { playlist in
                    HStack(spacing: 6) {
                        Image(systemName: "music.note.list")
                            .foregroundStyle(Color.accentColor)
                        Text(playlist.name)
                            .lineLimit(1)
                    }
                    .contentShape(Rectangle())
                    .listRowBackground(
                        library.selectedPlaylistID == playlist.id
                            ? Color.accentColor.opacity(0.18)
                            : Color.clear
                    )
                    .onTapGesture {
                        library.selectPlaylist(playlist.id)
                    }
                    .contextMenu {
                        Button("Play") {
                            library.playPlaylist(id: playlist.id)
                        }
                        Button("Delete", role: .destructive) {
                            library.deletePlaylist(id: playlist.id)
                        }
                    }
                }
            }
        }
        .listStyle(.sidebar)
        .safeAreaInset(edge: .bottom) {
            HStack {
                Button {
                    library.addFolderViaPanel()
                } label: {
                    Label("Add", systemImage: "plus")
                }
                .buttonStyle(.borderless)
                Spacer()
                Button {
                    library.createPlaylist()
                } label: {
                    Label("Playlist", systemImage: "music.note.list")
                }
                .buttonStyle(.borderless)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
            .background(.bar)
        }
    }

    private var browserPane: some View {
        VStack(spacing: 0) {
            headerBar
                .frame(maxWidth: .infinity, minHeight: Self.headerHeight, maxHeight: Self.headerHeight, alignment: .leading)
            Divider()
            if library.displayedEntries.isEmpty {
                emptyBrowserState
            } else {
                entryTable
            }
            if let err = library.lastError {
                Divider()
                HStack {
                    Image(systemName: "exclamationmark.triangle.fill")
                        .foregroundStyle(.orange)
                    Text(err)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    Spacer()
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 6)
            }
        }
    }

    @ViewBuilder
    private var headerBar: some View {
        if library.isSearching {
            HStack {
                Text("Search results")
                    .font(.caption.weight(.semibold))
                Spacer()
                Text("\(library.searchResults.count) tracks")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
        } else if let pid = library.selectedPlaylistID,
                  let playlist = library.playlists.first(where: { $0.id == pid }) {
            HStack {
                Image(systemName: "music.note.list")
                    .foregroundStyle(Color.accentColor)
                Text(playlist.name)
                    .font(.caption.weight(.semibold))
                Spacer()
                Text("\(library.playlistEntries.count) tracks")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 8)
        } else {
            breadcrumbBar
        }
    }

    private var entryTable: some View {
        let rows = sortedDisplayedEntries
        return Table(rows, selection: $selectedEntryID, sortOrder: $sortOrder) {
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
                .help(unsupported ?? "")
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

    private var breadcrumbBar: some View {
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

    private var emptyBrowserState: some View {
        VStack(spacing: 10) {
            Spacer()
            Image(systemName: library.roots.isEmpty ? "folder.badge.plus" : "music.note.list")
                .font(.system(size: 32))
                .foregroundStyle(.tertiary)
            Text(emptyMessage)
                .foregroundStyle(.secondary)
            if library.roots.isEmpty {
                Button("Add Folder…") { library.addFolderViaPanel() }
            }
            Spacer()
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private var emptyMessage: String {
        if library.isSearching { return "No matching tracks" }
        if library.selectedPlaylistID != nil { return "Playlist is empty" }
        if library.roots.isEmpty { return "Add a folder or drag FLAC, ALAC, WAV, or AIFF files here" }
        return "No FLAC, ALAC, WAV, or AIFF files in this folder"
    }

    private var queuePane: some View {
        VStack(spacing: 0) {
            HStack {
                Text("Up Next")
                    .font(.caption.weight(.semibold))
                Spacer()
                if !library.queue.isEmpty {
                    Button("Clear") { library.clearQueue() }
                        .buttonStyle(.borderless)
                        .font(.caption)
                }
            }
            .padding(.horizontal, 12)
            .frame(maxWidth: .infinity, minHeight: Self.headerHeight, maxHeight: Self.headerHeight)
            Divider()
            if library.queue.isEmpty {
                VStack {
                    Spacer()
                    Text("Queue is empty")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                    Spacer()
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                List {
                    ForEach(library.queue) { item in
                        let isCurrent = library.currentTrack?.id == item.id
                        HStack(spacing: 6) {
                            Image(systemName: isCurrent ? "speaker.wave.2.fill" : "music.note")
                                .font(.caption)
                                .foregroundStyle(isCurrent ? Color.accentColor : Color.secondary)
                            VStack(alignment: .leading, spacing: 2) {
                                Text(item.displayTitle)
                                    .font(.caption.weight(isCurrent ? .semibold : .regular))
                                    .lineLimit(1)
                                if !item.displayArtist.isEmpty {
                                    Text(item.displayArtist)
                                        .font(.caption2)
                                        .foregroundStyle(.secondary)
                                        .lineLimit(1)
                                }
                            }
                            Spacer()
                            Button {
                                if let idx = library.queue.firstIndex(where: { $0.id == item.id }) {
                                    library.removeFromQueue(at: idx)
                                }
                            } label: {
                                Image(systemName: "xmark")
                                    .font(.caption2)
                                    .foregroundStyle(.tertiary)
                            }
                            .buttonStyle(.borderless)
                        }
                        .contentShape(Rectangle())
                        .onTapGesture(count: 2) {
                            if let idx = library.queue.firstIndex(where: { $0.id == item.id }) {
                                library.playQueueItem(at: idx)
                            }
                        }
                    }
                    .onMove { source, destination in
                        library.moveQueueItems(fromOffsets: source, toOffset: destination)
                    }
                }
            }
        }
    }

    private func handleDrop(_ providers: [NSItemProvider]) -> Bool {
        var accepted = false
        for provider in providers where provider.hasItemConformingToTypeIdentifier(UTType.fileURL.identifier) {
            accepted = true
            provider.loadItem(forTypeIdentifier: UTType.fileURL.identifier, options: nil) { item, _ in
                guard let data = item as? Data,
                      let url = URL(dataRepresentation: data, relativeTo: nil)
                else { return }
                Task { @MainActor in
                    library.addDroppedURLs([url])
                }
            }
        }
        return accepted
    }
}
