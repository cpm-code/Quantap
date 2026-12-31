import AppKit
import SwiftUI

struct AutoEQBrowserTabView: View {
    private struct PendingApply: Equatable {
        let nonce: UInt64
        let entry: AutoEQCatalog.Entry
    }

    var store: AutoEQCatalogStore
    var sampleRate: Double = 48_000
    var nyquist: Double = 24_000
    @Binding var appliedEntryID: String?
    var onApply: (DSPToneUserConfig) -> Void

    @State private var query = ""
    @State private var selectedGroup: AutoEQCatalog.HeadphoneGroup?
    @State private var selectedEntryID: String?
    @State private var pendingApply: PendingApply?
    @State private var applyNonce: UInt64 = 0
    @State private var previewConfig: DSPToneUserConfig?
    @State private var isLoadingCurve = false
    @State private var applyError: String?
    @State private var filteredGroups: [AutoEQCatalog.HeadphoneGroup] = []
    @State private var refreshNonce = 0
    @FocusState private var searchFocused: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            CatalogAttributionHeader(
                logoName: "AutoEQLogo",
                fallbackTitle: "AutoEq",
                blurb: AutoEQCatalog.blurb,
                linkLabel: "github.com/jaakkopasanen/AutoEq",
                repoURL: AutoEQCatalog.repoURL,
                accessibilityPrefix: "AutoEq"
            )
            CatalogStatusRow(
                isRefreshing: store.isRefreshing,
                isLoadingCache: store.isLoadingCache,
                isOfflineUsingCache: store.isOfflineUsingCache,
                isStale: store.isStale,
                hasSnapshot: store.snapshot != nil,
                countText: store.snapshot.map { snap in
                    OPRASearchText.normalized(query).isEmpty
                        ? loc("\(snap.groups.count) headphones · \(snap.totalEntries) curves")
                        : loc("\(filteredGroups.count) of \(snap.groups.count) headphones")
                },
                lastError: store.lastError
            )
            CatalogSearchBar(
                query: $query,
                focusGateID: "autoEqSearch",
                isRefreshing: store.isRefreshing,
                searchFocused: $searchFocused,
                onRefresh: { refreshNonce += 1 }
            )
            HStack(alignment: .top, spacing: 12) {
                groupList
                    .frame(minWidth: 220, maxWidth: 280)
                entryList
                    .frame(maxWidth: .infinity)
            }
            .frame(minHeight: 360)
            if let applyError {
                Text(applyError)
                    .font(.caption)
                    .foregroundStyle(.red)
            }
        }
        .onAppear {
            refreshFilteredGroups()
            searchFocused = true
        }
        .onChange(of: query) { _, _ in refreshFilteredGroups() }
        .onChange(of: store.snapshot?.fetchedAt) { _, _ in refreshFilteredGroups() }
        .task { await store.ensureCatalog() }
        .task(id: refreshNonce) {
            guard refreshNonce > 0 else { return }
            await store.refresh()
        }
        .task(id: selectedEntryID) {
            await loadPreview()
        }
        .task(id: pendingApply) {
            guard let request = pendingApply else { return }
            await apply(request.entry, nonce: request.nonce)
        }
    }

    private var groupList: some View {
        let groups = filteredGroups
        return List(selection: Binding(
            get: { selectedGroup?.id },
            set: { id in
                if let id, let group = groups.first(where: { $0.id == id }) {
                    selectedGroup = group
                    selectedEntryID = group.entries.first?.id
                    applyError = nil
                }
            }
        )) {
            ForEach(groups) { group in
                VStack(alignment: .leading, spacing: 2) {
                    Text(group.name)
                        .font(.body)
                    Text(group.entries.count == 1 ? "1 source" : "\(group.entries.count) sources")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                .tag(group.id)
            }
        }
        .listStyle(.inset)
        .overlay {
            if groups.isEmpty, !OPRASearchText.normalized(query).isEmpty {
                Text(OPRABrowserChrome.noMatches)
                    .font(.callout)
                    .foregroundStyle(.secondary)
            }
        }
    }

    @ViewBuilder
    private var entryList: some View {
        if let group = selectedGroup {
            VStack(alignment: .leading, spacing: 8) {
                Text(group.name)
                    .font(.headline)
                ZStack {
                    if let previewConfig {
                        DSPToneMagnitudeSketch(
                            curve: previewConfig.curve,
                            sampleRate: sampleRate,
                            nyquist: nyquist,
                            selectedBand: -1,
                            onSelectBand: { _ in },
                            onDragBand: nil
                        )
                    } else if isLoadingCurve {
                        RoundedRectangle(cornerRadius: 10)
                            .fill(Color(nsColor: .controlBackgroundColor))
                            .overlay {
                                ProgressView().controlSize(.small)
                            }
                    } else {
                        RoundedRectangle(cornerRadius: 10)
                            .fill(Color(nsColor: .controlBackgroundColor))
                    }
                }
                .frame(height: 112)
                List(selection: $selectedEntryID) {
                    ForEach(group.entries) { entry in
                        let isApplied = appliedEntryID == entry.id
                        HStack(alignment: .top) {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(entry.source)
                                    .font(.body.weight(.semibold))
                                let detail = entry.formFactor.isEmpty
                                    ? loc("127-point GEQ · via AutoEq")
                                    : loc("\(entry.formFactor) · 127-point GEQ · via AutoEq")
                                Text(detail)
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                            }
                            Spacer()
                            Button(isApplied ? "Applied ✓" : "Apply") {
                                selectedEntryID = entry.id
                                applyNonce &+= 1
                                pendingApply = PendingApply(nonce: applyNonce, entry: entry)
                            }
                            .buttonStyle(.borderedProminent)
                            .tint(isApplied ? .green : .accentColor)
                            .controlSize(.small)
                        }
                        .padding(.vertical, 2)
                        .tag(entry.id)
                    }
                }
                .listStyle(.inset)
            }
        } else {
            Text("Select a headphone to see Graphic EQ curves.")
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }

    private func refreshFilteredGroups() {
        filteredGroups = store.search(query: query)
        let ids = filteredGroups.map(\.id)
        guard OPRABrowserChrome.keptSelection(selectedID: selectedGroup?.id, visibleIDs: ids) == nil else { return }
        selectedGroup = nil
        selectedEntryID = nil
        previewConfig = nil
    }

    private func loadPreview() async {
        guard let group = selectedGroup,
              let entry = group.entries.first(where: { $0.id == selectedEntryID }) else {
            previewConfig = nil
            isLoadingCurve = false
            return
        }
        isLoadingCurve = true
        defer { isLoadingCurve = false }
        do {
            let raw = try await store.fetchGraphicEQ(for: entry)
            guard !Task.isCancelled, selectedEntryID == entry.id else { return }
            switch AutoEQCatalog.userConfig(entry: entry, rawGraphicEQ: raw) {
            case .success(let config):
                previewConfig = config
                applyError = nil
            case .failure:
                previewConfig = nil
                applyError = loc("Could not parse Graphic EQ curve.")
            }
        } catch {
            guard !Task.isCancelled, selectedEntryID == entry.id else { return }
            previewConfig = nil
            applyError = loc("Could not load Graphic EQ curve.")
        }
    }

    private func apply(_ entry: AutoEQCatalog.Entry, nonce: UInt64) async {
        do {
            let raw = try await store.fetchGraphicEQ(for: entry)
            guard !Task.isCancelled, pendingApply?.nonce == nonce else { return }
            switch AutoEQCatalog.userConfig(entry: entry, rawGraphicEQ: raw) {
            case .failure:
                applyError = loc("Could not parse Graphic EQ curve.")
            case .success(let config):
                applyError = nil
                previewConfig = config
                appliedEntryID = entry.id
                onApply(config)
            }
        } catch {
            guard !Task.isCancelled, pendingApply?.nonce == nonce else { return }
            applyError = loc("Could not load Graphic EQ curve.")
        }
    }
}
