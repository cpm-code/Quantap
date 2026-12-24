import SwiftUI

struct LocalFileTransportBar: View {
    var library: LocalLibraryController
    @State private var isScrubbing = false
    @State private var scrubSeconds: Double = 0

    var body: some View {
        VStack(alignment: .leading, spacing: 3) {
            HStack(spacing: 10) {
                Button {
                    library.playPrevious()
                } label: {
                    Image(systemName: "backward.fill")
                }
                .buttonStyle(.plain)
                .disabled(!library.canPlayPrevious)
                .accessibilityLabel("Previous track")

                Button {
                    library.togglePlayPause()
                } label: {
                    Image(systemName: library.isPlaying && !library.isPaused ? "pause.fill" : "play.fill")
                }
                .buttonStyle(.plain)
                .disabled(library.queue.isEmpty)
                .accessibilityLabel(library.isPlaying && !library.isPaused ? "Pause" : "Play")

                Button {
                    library.playNext()
                } label: {
                    Image(systemName: "forward.fill")
                }
                .buttonStyle(.plain)
                .disabled(!library.canPlayNext)
                .accessibilityLabel("Next track")

                Spacer(minLength: 4)

                Text(
                    "\(LocalLibraryTimeFormat.mmss(isScrubbing ? scrubSeconds : library.currentSeconds)) / \(LocalLibraryTimeFormat.mmss(library.durationSeconds))"
                )
                .font(.caption2.monospacedDigit())
                .foregroundStyle(.secondary)
            }
            Slider(
                value: Binding(
                    get: { isScrubbing ? scrubSeconds : library.currentSeconds },
                    set: { scrubSeconds = $0 }
                ),
                in: 0...max(1, library.durationSeconds),
                onEditingChanged: { editing in
                    isScrubbing = editing
                    if !editing {
                        library.seek(toSeconds: scrubSeconds)
                    }
                }
            )
            .controlSize(.mini)
            .disabled(!library.isPlaying || library.durationSeconds <= 0)
        }
        .padding(.top, 2)
    }
}

struct LocalLibraryPlayerBar: View {
    var library: LocalLibraryController
    @State private var isScrubbing = false
    @State private var scrubSeconds: Double = 0

    var body: some View {
        VStack(spacing: 0) {
            Divider()
            HStack(spacing: 14) {
                HStack(spacing: 12) {
                    Button {
                        library.playPrevious()
                    } label: {
                        Image(systemName: "backward.fill")
                            .font(.system(size: 13))
                    }
                    .buttonStyle(.plain)
                    .disabled(!library.canPlayPrevious)
                    .accessibilityLabel("Previous track")

                    Button {
                        library.togglePlayPause()
                    } label: {
                        Image(systemName: library.isPlaying && !library.isPaused ? "pause.fill" : "play.fill")
                            .font(.system(size: 16))
                    }
                    .buttonStyle(.plain)
                    .disabled(library.queue.isEmpty)
                    .accessibilityLabel(library.isPlaying && !library.isPaused ? "Pause" : "Play")

                    Button {
                        library.playNext()
                    } label: {
                        Image(systemName: "forward.fill")
                            .font(.system(size: 13))
                    }
                    .buttonStyle(.plain)
                    .disabled(!library.canPlayNext)
                    .accessibilityLabel("Next track")

                    Button {
                        library.toggleShuffle()
                    } label: {
                        Image(systemName: "shuffle")
                            .font(.system(size: 12))
                            .foregroundStyle(library.shuffleEnabled ? Color.accentColor : Color.secondary)
                    }
                    .buttonStyle(.plain)
                    .help(library.shuffleEnabled ? "Shuffle On" : "Shuffle Off")
                    .accessibilityLabel(library.shuffleEnabled ? "Shuffle On" : "Shuffle Off")

                    Button {
                        library.cycleRepeatMode()
                    } label: {
                        Image(systemName: library.repeatMode.symbolName)
                            .font(.system(size: 12))
                            .foregroundStyle(library.repeatMode == .off ? Color.secondary : Color.accentColor)
                    }
                    .buttonStyle(.plain)
                    .help(library.repeatMode.label)
                    .accessibilityLabel(library.repeatMode.label)
                }

                Divider()
                    .frame(height: 28)

                HStack(spacing: 10) {
                    artworkThumbnail
                    VStack(alignment: .leading, spacing: 2) {
                        HStack(spacing: 6) {
                            Text(library.currentTrack?.displayTitle ?? "Not Playing")
                                .font(.caption.weight(.semibold))
                                .lineLimit(1)
                            if let subtitle = nowPlayingSubtitle, !subtitle.isEmpty {
                                Text("— \(subtitle)")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                                    .lineLimit(1)
                            }
                            Spacer(minLength: 8)
                            Text(
                                "\(LocalLibraryTimeFormat.mmss(isScrubbing ? scrubSeconds : library.currentSeconds)) / \(LocalLibraryTimeFormat.mmss(library.durationSeconds))"
                            )
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(.secondary)
                        }
                        Slider(
                            value: Binding(
                                get: { isScrubbing ? scrubSeconds : library.currentSeconds },
                                set: { scrubSeconds = $0 }
                            ),
                            in: 0...max(1, library.durationSeconds),
                            onEditingChanged: { editing in
                                isScrubbing = editing
                                if !editing {
                                    library.seek(toSeconds: scrubSeconds)
                                }
                            }
                        )
                        .controlSize(.mini)
                        .disabled(!library.isPlaying || library.durationSeconds <= 0)
                    }
                }
                .frame(maxWidth: .infinity)

                if let format = library.currentTrack?.formatSummary, !format.isEmpty {
                    Text(format)
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(.secondary)
                        .lineLimit(1)
                }
            }
            .padding(.horizontal, 14)
            .padding(.vertical, 8)
            .background(.bar)
        }
    }

    private var nowPlayingSubtitle: String? {
        guard let track = library.currentTrack else { return nil }
        let parts = [track.displayArtist, track.displayAlbum].filter { !$0.isEmpty }
        return parts.isEmpty ? nil : parts.joined(separator: " · ")
    }

    @ViewBuilder
    private var artworkThumbnail: some View {
        if let cover = library.currentCoverImage {
            Image(nsImage: cover)
                .resizable()
                .scaledToFill()
                .frame(width: 34, height: 34)
                .clipShape(RoundedRectangle(cornerRadius: 5, style: .continuous))
        } else {
            RoundedRectangle(cornerRadius: 5, style: .continuous)
                .fill(.quaternary)
                .frame(width: 34, height: 34)
                .overlay {
                    Image(systemName: "music.note")
                        .font(.caption)
                        .foregroundStyle(.tertiary)
                }
        }
    }
}
