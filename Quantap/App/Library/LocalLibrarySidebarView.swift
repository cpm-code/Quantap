import SwiftUI

struct LocalLibrarySidebarView: View {
    let library: LocalLibraryController

    var body: some View {
        List {
            Section("Library") {
                sidebarSmartRow(title: "Albums", systemImage: "square.grid.2x2", section: .albums)
                sidebarSmartRow(title: "Artists", systemImage: "music.mic", section: .artists)
                sidebarSmartRow(title: "Hi-Res", systemImage: "hifispeaker.fill", section: .hiRes)
            }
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
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .contentShape(Rectangle())
                    .listRowBackground(
                        library.activeSection == .folders && library.currentRoot?.id == root.id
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
                    .frame(maxWidth: .infinity, alignment: .leading)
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

    private func sidebarSmartRow(title: LocalizedStringKey, systemImage: String, section: LocalLibrarySection) -> some View {
        HStack(spacing: 6) {
            Image(systemName: systemImage)
                .foregroundStyle(Color.accentColor)
                .frame(width: 16)
            Text(title)
                .lineLimit(1)
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .contentShape(Rectangle())
        .listRowBackground(
            library.activeSection == section
                ? Color.accentColor.opacity(0.18)
                : Color.clear
        )
        .onTapGesture {
            library.selectSection(section)
        }
    }
}
