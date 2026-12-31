import AppKit
import SwiftUI

struct LocalLibraryAlbumGridView: View {
    let albums: [LocalLibraryAlbumSummary]
    var artworkReloadToken: UInt64 = 0
    let onOpen: (LocalLibraryAlbumSummary) -> Void
    let onPlay: (LocalLibraryAlbumSummary) -> Void

    private let columns = [
        GridItem(.adaptive(minimum: 148, maximum: 180), spacing: 14),
    ]

    var body: some View {
        ScrollView {
            LazyVGrid(columns: columns, spacing: 16) {
                ForEach(albums) { album in
                    LocalLibraryAlbumCard(
                        album: album,
                        artworkReloadToken: artworkReloadToken,
                        onOpen: { onOpen(album) },
                        onPlay: { onPlay(album) }
                    )
                }
            }
            .padding(14)
        }
    }
}

private struct LocalLibraryAlbumCard: View {
    let album: LocalLibraryAlbumSummary
    let artworkReloadToken: UInt64
    let onOpen: () -> Void
    let onPlay: () -> Void
    @State private var isHovered = false
    @State private var artwork: NSImage?

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            ZStack(alignment: .bottomTrailing) {
                RoundedRectangle(cornerRadius: 8, style: .continuous)
                    .fill(Color.secondary.opacity(0.14))
                    .aspectRatio(1, contentMode: .fit)
                    .overlay {
                        if let artwork {
                            Image(nsImage: artwork)
                                .resizable()
                                .aspectRatio(contentMode: .fill)
                        } else {
                            Image(systemName: "opticaldisc")
                                .font(.system(size: 34, weight: .light))
                                .foregroundStyle(.secondary.opacity(0.7))
                        }
                    }
                    .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
                    .overlay(
                        RoundedRectangle(cornerRadius: 8, style: .continuous)
                            .strokeBorder(Color.primary.opacity(0.06), lineWidth: 1)
                    )

                Button(action: onPlay) {
                    Image(systemName: "play.fill")
                        .font(.system(size: 12, weight: .semibold))
                        .foregroundStyle(.primary)
                        .frame(width: 28, height: 28)
                        .background(.ultraThinMaterial, in: Circle())
                        .overlay(
                            Circle()
                                .strokeBorder(Color.primary.opacity(0.12), lineWidth: 0.5)
                        )
                }
                .buttonStyle(.plain)
                .padding(8)
                .opacity(isHovered ? 1 : 0.85)
                .help("Play album")
            }

            VStack(alignment: .leading, spacing: 2) {
                Text(album.album)
                    .font(.callout.weight(.medium))
                    .lineLimit(1)
                if !album.artist.isEmpty || !album.year.isEmpty {
                    let subtitle = [album.artist, album.year].filter { !$0.isEmpty }.joined(separator: " · ")
                    Text(subtitle)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
                HStack(spacing: 6) {
                    if !album.formatBadge.isEmpty {
                        Text(album.formatBadge)
                            .font(.caption2.monospacedDigit().weight(.medium))
                            .foregroundStyle(.secondary)
                            .padding(.horizontal, 5)
                            .padding(.vertical, 1)
                            .background(Color.secondary.opacity(0.12), in: Capsule())
                    }
                    if album.trackCount > 0 {
                        Text(
                            album.trackCount == 1
                                ? loc("1 track")
                                : loc("\(album.trackCount) tracks")
                        )
                        .font(.caption2)
                        .foregroundStyle(.tertiary)
                    }
                }
                .padding(.top, 1)
            }
        }
        .contentShape(Rectangle())
        .onHover { isHovered = $0 }
        .onTapGesture(perform: onOpen)
        .task(id: "\(album.representativePath)#\(artworkReloadToken)") {
            let path = album.representativePath
            guard !path.isEmpty else {
                artwork = nil
                return
            }
            if let cached = LocalLibraryAlbumArtCache.cachedThumbnail(forPath: path) {
                artwork = cached
                return
            }
            artwork = nil
            guard !LocalLibraryAlbumArtCache.isKnownMiss(forPath: path) else { return }
            let cgImage = await LocalLibraryAlbumArtCache.loadThumbnail(forPath: path)
            guard !Task.isCancelled else { return }
            if let cgImage {
                let image = NSImage(cgImage: cgImage, size: NSSize(width: cgImage.width, height: cgImage.height))
                LocalLibraryAlbumArtCache.store(image, forPath: path)
                artwork = image
            } else {
                LocalLibraryAlbumArtCache.storeMiss(forPath: path)
                artwork = nil
            }
        }
    }
}

struct LocalLibraryArtistListView: View {
    let artists: [LocalLibraryArtistSummary]
    let onOpen: (LocalLibraryArtistSummary) -> Void

    var body: some View {
        List(artists) { artist in
            HStack(spacing: 10) {
                Image(systemName: "music.mic")
                    .font(.body)
                    .foregroundStyle(Color.accentColor)
                    .frame(width: 24)
                VStack(alignment: .leading, spacing: 2) {
                    Text(artist.artist)
                        .font(.body.weight(.medium))
                        .lineLimit(1)
                    let albumText = artist.albumCount == 1
                        ? loc("1 album")
                        : loc("\(artist.albumCount) albums")
                    let trackText = artist.trackCount == 1
                        ? loc("1 track")
                        : loc("\(artist.trackCount) tracks")
                    Text("\(albumText) · \(trackText)")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                Spacer()
                Image(systemName: "chevron.right")
                    .font(.caption2)
                    .foregroundStyle(.tertiary)
            }
            .padding(.vertical, 2)
            .contentShape(Rectangle())
            .onTapGesture {
                onOpen(artist)
            }
        }
    }
}

struct LocalLibraryHiResHeaderView: View {
    static let codecs = ["FLAC", "ALAC", "WAV", "AIFF", "DSD"]

    let selectedCodec: String?
    let trackCount: Int
    let onSelectCodec: (String?) -> Void
    let onPlayAll: () -> Void

    var body: some View {
        HStack(spacing: 8) {
            Image(systemName: "hifispeaker.fill")
                .foregroundStyle(Color.accentColor)
            Text("Hi-Res")
                .font(.caption.weight(.semibold))
            HStack(spacing: 4) {
                filterButton(label: loc("All"), codec: nil)
                ForEach(Self.codecs, id: \.self) { codec in
                    filterButton(label: codec, codec: codec)
                }
            }
            .padding(.leading, 4)
            Spacer()
            Text("\(trackCount) tracks")
                .font(.caption)
                .foregroundStyle(.secondary)
            Button("Play All", action: onPlayAll)
                .buttonStyle(.borderless)
                .font(.caption.weight(.medium))
                .disabled(trackCount == 0)
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 6)
    }

    private func filterButton(label: String, codec: String?) -> some View {
        let isSelected = selectedCodec?.caseInsensitiveCompare(codec ?? "") == .orderedSame
            || (selectedCodec == nil && codec == nil)
        return Button(label) {
            onSelectCodec(codec)
        }
        .buttonStyle(.plain)
        .font(.caption2.weight(isSelected ? .semibold : .regular))
        .foregroundStyle(isSelected ? Color.accentColor : .secondary)
        .padding(.horizontal, 7)
        .padding(.vertical, 2)
        .background(
            isSelected ? Color.accentColor.opacity(0.16) : Color.secondary.opacity(0.08),
            in: Capsule()
        )
    }
}

struct LocalLibrarySectionHeaderView: View {
    let title: String
    let subtitle: String?
    let trackCount: Int
    let onBack: () -> Void
    let onPlayAll: () -> Void

    var body: some View {
        HStack(spacing: 8) {
            Button(action: onBack) {
                HStack(spacing: 3) {
                    Image(systemName: "chevron.left")
                        .font(.caption2.weight(.semibold))
                    Text("Back")
                        .font(.caption)
                }
            }
            .buttonStyle(.plain)
            .foregroundStyle(Color.accentColor)

            Divider()
                .frame(height: 14)

            Text(title)
                .font(.caption.weight(.semibold))
                .lineLimit(1)
            if let subtitle, !subtitle.isEmpty {
                Text(subtitle)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }
            Spacer()
            Text("\(trackCount) tracks")
                .font(.caption)
                .foregroundStyle(.secondary)
            Button("Play All", action: onPlayAll)
                .buttonStyle(.borderless)
                .font(.caption.weight(.medium))
                .disabled(trackCount == 0)
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 6)
    }
}
