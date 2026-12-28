import SwiftUI

struct LocalLibraryQueuePaneView: View {
    let library: LocalLibraryController
    let headerHeight: CGFloat

    var body: some View {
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
            .frame(maxWidth: .infinity, minHeight: headerHeight, maxHeight: headerHeight)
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
}
