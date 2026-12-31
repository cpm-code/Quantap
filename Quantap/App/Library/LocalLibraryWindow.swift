import SwiftUI
import UniformTypeIdentifiers

enum LocalLibraryWindow {
    static let id = "local-library"
    static let title = loc("Library")
}

struct LocalLibraryView: View {
    private static let headerHeight: CGFloat = 34

    var session: StreamSession
    @State private var showsQueue = true
    @State private var showPlaybackOptions = false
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
            LocalLibrarySidebarView(library: library)
                .navigationSplitViewColumnWidth(min: 200, ideal: 220, max: 280)
        } detail: {
            HSplitView {
                browserPane
                    .frame(minWidth: 340, maxWidth: .infinity, maxHeight: .infinity)
                if showsQueue {
                    LocalLibraryQueuePaneView(library: library, headerHeight: Self.headerHeight)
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
                .infoHover(
                    loc("Rescan reachable folders into library index (\(library.indexedTrackCount) indexed)"),
                    title: loc("Rescan")
                )
                .disabled(library.isIndexing || library.roots.isEmpty)
            }
            ToolbarItem(placement: .automatic) {
                playbackOptionsToolbarButton
            }
            ToolbarItem(placement: .automatic) {
                Toggle(isOn: $showsQueue) {
                    Label("Up Next", systemImage: "list.bullet")
                }
                .infoHover(loc("Show or hide the Up Next queue"), title: loc("Up Next"))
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
                  !library.queue.isEmpty
            else { return .ignored }
            library.togglePlayPause()
            return .handled
        }
        .quantapChromeRoot()
        .frame(minWidth: 780, minHeight: 500)
    }

    private var browserPane: some View {
        VStack(spacing: 0) {
            headerBar
                .frame(maxWidth: .infinity, minHeight: Self.headerHeight, maxHeight: Self.headerHeight, alignment: .leading)
            Divider()
            browserContent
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
    private var browserContent: some View {
        if !library.isSearching, library.activeSection == .albums, library.selectedAlbum == nil {
            if library.albums.isEmpty {
                emptyBrowserState
            } else {
                LocalLibraryAlbumGridView(
                    albums: library.albums,
                    artworkReloadToken: library.artworkReloadToken,
                    onOpen: { library.openAlbum($0) },
                    onPlay: { library.playAlbum($0) }
                )
            }
        } else if !library.isSearching, library.activeSection == .artists, library.selectedArtist == nil {
            if library.artists.isEmpty {
                emptyBrowserState
            } else {
                LocalLibraryArtistListView(
                    artists: library.artists,
                    onOpen: { library.openArtist($0) }
                )
            }
        } else if library.displayedEntries.isEmpty {
            emptyBrowserState
        } else {
            LocalLibraryEntryTableView(
                library: library,
                rows: sortedDisplayedEntries,
                sortOrder: $sortOrder
            )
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
        } else if library.activeSection == .albums {
            if let album = library.selectedAlbum {
                LocalLibrarySectionHeaderView(
                    title: album.album,
                    subtitle: album.artist,
                    trackCount: library.sectionEntries.count,
                    onBack: { library.clearSectionDetail() },
                    onPlayAll: { playDisplayedEntries() }
                )
            } else {
                HStack {
                    Image(systemName: "square.grid.2x2")
                        .foregroundStyle(Color.accentColor)
                    Text("Albums")
                        .font(.caption.weight(.semibold))
                    Spacer()
                    Text("\(library.albums.count) albums")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 8)
            }
        } else if library.activeSection == .artists {
            if let artist = library.selectedArtist {
                LocalLibrarySectionHeaderView(
                    title: artist.artist,
                    subtitle: nil,
                    trackCount: library.sectionEntries.count,
                    onBack: { library.clearSectionDetail() },
                    onPlayAll: { playDisplayedEntries() }
                )
            } else {
                HStack {
                    Image(systemName: "music.mic")
                        .foregroundStyle(Color.accentColor)
                    Text("Artists")
                        .font(.caption.weight(.semibold))
                    Spacer()
                    Text("\(library.artists.count) artists")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                .padding(.horizontal, 12)
                .padding(.vertical, 8)
            }
        } else if library.activeSection == .hiRes {
            LocalLibraryHiResHeaderView(
                selectedCodec: library.hiResCodecFilter,
                trackCount: library.sectionEntries.count,
                onSelectCodec: { library.setHiResCodecFilter($0) },
                onPlayAll: { playDisplayedEntries() }
            )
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
            LocalLibraryBreadcrumbBar(library: library)
        }
    }

    private func playDisplayedEntries() {
        let rows = sortedDisplayedEntries.filter { !$0.isDirectory }
        guard let first = rows.first else { return }
        library.playTrackFromDisplayedList(first, orderedEntries: rows)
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
        if library.isSearching { return loc("No matching tracks") }
        switch library.activeSection {
        case .albums:
            return library.selectedAlbum == nil
                ? loc("No albums indexed yet")
                : loc("No tracks in this album")
        case .artists:
            return library.selectedArtist == nil
                ? loc("No artists indexed yet")
                : loc("No tracks for this artist")
        case .hiRes:
            if let codec = library.hiResCodecFilter {
                return loc("No hi-res \(codec) tracks indexed")
            }
            return loc("No hi-res tracks indexed yet (24-bit+ or 88.2 kHz+)")
        case .playlist:
            return loc("Playlist is empty")
        case .folders:
            if library.roots.isEmpty {
                return loc("Add a folder or drag FLAC, ALAC, WAV, AIFF, DSD (.dsf/.dff), or .cue files here")
            }
            return loc("No FLAC, ALAC, WAV, AIFF, DSD, or .cue files in this folder")
        }
    }

    private var replayGainStatusSummary: String {
        session.dsp.replayGainMode.shortLabel
    }

    private var playbackOptionsHoverText: String {
        var lines = [loc("ReplayGain: \(replayGainStatusSummary)")]
        if let badge = ReplayGainMath.badgeText(appliedDb: session.dsp.activeReplayGainDb) {
            lines.append(loc("Applied: \(badge)"))
        } else if session.dsp.replayGainMode != .off, !session.dsp.isUpsamplingEnabled {
            lines.append(loc("Bypassed while DSP is off"))
        }
        return lines.joined(separator: "\n")
    }

    private var playbackOptionsToolbarButton: some View {
        Button {
            showPlaybackOptions.toggle()
        } label: {
            Label("ReplayGain", systemImage: "slider.horizontal.3")
        }
        .infoHover(playbackOptionsHoverText, title: loc("ReplayGain"))
        .popover(isPresented: $showPlaybackOptions, arrowEdge: .bottom) {
            playbackOptionsPopover
        }
    }

    private var playbackOptionsPopover: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(alignment: .firstTextBaseline) {
                Text("ReplayGain")
                    .font(.headline)
                Spacer()
                if let badge = ReplayGainMath.badgeText(appliedDb: session.dsp.activeReplayGainDb) {
                    DashboardCapsuleBadge(text: badge, color: .accentColor, fillOpacity: 0.14)
                } else if session.dsp.replayGainMode != .off, !session.dsp.isUpsamplingEnabled {
                    Text("Bypassed · DSP off")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                } else if session.dsp.replayGainMode == .off {
                    Text("Bit-perfect")
                        .font(.caption2)
                        .foregroundStyle(.secondary)
                }
            }
            Picker(
                "ReplayGain",
                selection: Binding(
                    get: { session.dsp.replayGainMode },
                    set: { session.setReplayGainMode($0) }
                )
            ) {
                ForEach(ReplayGainMode.allCases) { mode in
                    Text(mode.shortLabel).tag(mode)
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            Toggle(
                "Prevent clipping",
                isOn: Binding(
                    get: { session.dsp.replayGainPreventClipping },
                    set: { session.setReplayGainPreventClipping($0) }
                )
            )
            .toggleStyle(.checkbox)
            .controlSize(.small)
            .disabled(session.dsp.replayGainMode == .off)
        }
        .padding(14)
        .frame(width: 280)
    }

    private func handleDrop(_ providers: [NSItemProvider]) -> Bool {
        let typeID = UTType.fileURL.identifier
        guard providers.contains(where: { $0.hasItemConformingToTypeIdentifier(typeID) }) else {
            return false
        }
        let lib = library
        LocalLibraryDropDecoder.collectFileURLs(from: providers) { urls in
            lib.addDroppedURLs(urls)
        }
        return true
    }
}
