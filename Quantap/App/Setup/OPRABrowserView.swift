import AppKit
import SwiftUI

struct CatalogAttributionHeader: View {
    let logoName: String
    let fallbackTitle: String
    let blurb: String
    let linkLabel: String
    let repoURL: URL
    let accessibilityPrefix: String

    var body: some View {
        HStack(alignment: .top, spacing: 12) {
            if let nsImage = NSImage(named: logoName) {
                Image(nsImage: nsImage)
                    .renderingMode(.template)
                    .resizable()
                    .aspectRatio(contentMode: .fit)
                    .frame(width: 72, height: 36)
                    .foregroundStyle(.primary)
            } else {
                Text(fallbackTitle)
                    .font(.title2.weight(.bold))
                    .frame(minWidth: 72, alignment: .leading)
            }
            VStack(alignment: .leading, spacing: 4) {
                Text(blurb)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Link(linkLabel, destination: repoURL)
                    .font(.caption)
            }
            Spacer()
        }
        .accessibilityElement(children: .combine)
        .accessibilityLabel(loc("\(accessibilityPrefix) catalogue. \(blurb)"))
    }
}

struct CatalogStatusRow: View {
    let isRefreshing: Bool
    let isLoadingCache: Bool
    let isOfflineUsingCache: Bool
    let isStale: Bool
    let hasSnapshot: Bool
    let countText: String?
    let lastError: String?

    var body: some View {
        HStack(spacing: 8) {
            if isRefreshing || isLoadingCache {
                ProgressView().controlSize(.small)
                Text(isRefreshing ? "Updating catalogue…" : "Loading catalogue…")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else if isOfflineUsingCache {
                Text(isStale ? "Offline · catalogue may be out of date" : "Offline · using last catalogue")
                    .font(.caption)
                    .foregroundStyle(.orange)
            } else if isStale {
                Text("Catalogue may be out of date")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else if let countText {
                Text(countText)
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
            if let err = lastError, !hasSnapshot {
                Text(err)
                    .font(.caption)
                    .foregroundStyle(.red)
            }
            Spacer()
        }
    }
}

struct CatalogSearchBar: View {
    @Binding var query: String
    let focusGateID: String
    let isRefreshing: Bool
    let searchFocused: FocusState<Bool>.Binding
    let onRefresh: () -> Void

    var body: some View {
        HStack {
            HStack(spacing: 4) {
                TextField("Search headphones…", text: $query)
                    .textFieldStyle(.roundedBorder)
                    .focused(searchFocused)
                    .textEntryFocusGate(focusGateID)
                if !query.isEmpty {
                    Button {
                        query = ""
                        searchFocused.wrappedValue = true
                    } label: {
                        Image(systemName: "xmark.circle.fill")
                            .foregroundStyle(.secondary)
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel("Clear search")
                }
            }
            Button("Refresh now", action: onRefresh)
                .disabled(isRefreshing)
        }
    }
}

struct OPRABrowserView: View {
    var store: OPRACatalogStore
    var autoEQStore: AutoEQCatalogStore = .shared
    var sampleRate: Double = 48_000
    var nyquist: Double = 24_000
    var onApply: (DSPToneUserConfig) -> Void
    var onRevert: (() -> Void)?
    @Environment(\.dismiss) private var dismiss

    enum CatalogTab: String, CaseIterable {
        case opra = "OPRA · PEQ"
        case autoEQ = "AutoEq · GEQ"
    }

    @State private var activeTab: CatalogTab = .opra
    @State private var query = ""
    @State private var selectedProduct: OPRACatalog.Product?
    @State private var selectedVendor: OPRACatalog.Vendor?
    @State private var selectedEQID: String?
    @State private var appliedEQID: String?
    @State private var appliedAutoEQID: String?
    @State private var appliedCount = 0
    @State private var applyError: String?
    @State private var filteredRows: [(product: OPRACatalog.Product, vendor: OPRACatalog.Vendor?)] = []
    @State private var refreshNonce = 0
    @FocusState private var searchFocused: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Picker("", selection: $activeTab) {
                ForEach(CatalogTab.allCases, id: \.self) { tab in
                    Text(tab.rawValue).tag(tab)
                }
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .frame(maxWidth: 280)

            if activeTab == .opra {
                opraContent
            } else {
                AutoEQBrowserTabView(
                    store: autoEQStore,
                    sampleRate: sampleRate,
                    nyquist: nyquist,
                    appliedEntryID: $appliedAutoEQID,
                    onApply: { config in
                        appliedEQID = nil
                        appliedCount += 1
                        onApply(config)
                    }
                )
            }
            HStack {
                Spacer()
                Button("Cancel") {
                    if appliedCount > 0 {
                        onRevert?()
                    }
                    dismiss()
                }
                .keyboardShortcut(.cancelAction)
                Button("Done") { dismiss() }
                    .buttonStyle(.borderedProminent)
                    .keyboardShortcut(.defaultAction)
            }
        }
        .padding(16)
        .frame(minWidth: 720, minHeight: 540)
        .task { await store.ensureCatalog() }
        .task(id: refreshNonce) {
            guard refreshNonce > 0 else { return }
            await store.refresh()
        }
    }

    private var opraContent: some View {
        VStack(alignment: .leading, spacing: 12) {
            CatalogAttributionHeader(
                logoName: "OPRALogo",
                fallbackTitle: "OPRA",
                blurb: OPRACatalog.blurb,
                linkLabel: "github.com/opra-project/OPRA",
                repoURL: OPRACatalog.repoURL,
                accessibilityPrefix: "OPRA"
            )
            CatalogStatusRow(
                isRefreshing: store.isRefreshing,
                isLoadingCache: store.isLoadingCache,
                isOfflineUsingCache: store.isOfflineUsingCache,
                isStale: store.isStale,
                hasSnapshot: store.snapshot != nil,
                countText: store.snapshot.map { snap in
                    OPRASearchText.normalized(query).isEmpty
                        ? loc("\(snap.headphones.count) headphones · \(snap.eqs.count) profiles")
                        : loc("\(filteredRows.count) of \(snap.headphones.count) headphones")
                },
                lastError: store.lastError
            )
            CatalogSearchBar(
                query: $query,
                focusGateID: "opraSearch",
                isRefreshing: store.isRefreshing,
                searchFocused: $searchFocused,
                onRefresh: { refreshNonce += 1 }
            )
            HStack(alignment: .top, spacing: 12) {
                productList
                    .frame(minWidth: 220, maxWidth: 280)
                eqList
                    .frame(maxWidth: .infinity)
            }
            .onAppear {
                refreshFilteredRows()
                searchFocused = true
            }
            .onChange(of: query) { _, _ in refreshFilteredRows() }
            .onChange(of: store.snapshot?.fetchedAt) { _, _ in refreshFilteredRows() }
            .frame(minHeight: 360)
            if let applyError {
                Text(applyError)
                    .font(.caption)
                    .foregroundStyle(.red)
            }
        }
    }

    private var productList: some View {
        let rows = filteredRows
        return List(selection: Binding(
            get: { selectedProduct?.id },
            set: { id in
                if let id, let row = rows.first(where: { $0.product.id == id }) {
                    selectedProduct = row.product
                    selectedVendor = row.vendor
                    selectedEQID = store.eqs(forProductID: row.product.id).first?.id
                }
            }
        )) {
            ForEach(rows, id: \.product.id) { row in
                VStack(alignment: .leading, spacing: 2) {
                    Text(row.product.name)
                        .font(.body)
                    Text(row.vendor?.name ?? row.product.vendorID)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                .tag(row.product.id)
            }
        }
        .listStyle(.inset)
        .overlay {
            if rows.isEmpty, !OPRASearchText.normalized(query).isEmpty {
                Text(OPRABrowserChrome.noMatches)
                    .font(.callout)
                    .foregroundStyle(.secondary)
            }
        }
    }

    @ViewBuilder
    private var eqList: some View {
        if let product = selectedProduct {
            let eqs = store.eqs(forProductID: product.id)
            let previewEQ = eqs.first(where: { $0.id == selectedEQID }) ?? eqs.first
            VStack(alignment: .leading, spacing: 8) {
                Text(product.name)
                    .font(.headline)
                if let blurb = product.blurb {
                    Text(blurb)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                if let previewEQ,
                   case .applied(let previewConfig) = OPRAApply.userConfig(profile: previewEQ, product: product, vendor: selectedVendor) {
                    DSPToneMagnitudeSketch(
                        curve: previewConfig.curve,
                        sampleRate: sampleRate,
                        nyquist: nyquist,
                        selectedBand: -1,
                        onSelectBand: { _ in },
                        onDragBand: nil
                    )
                    .frame(height: 112)
                }
                List(selection: $selectedEQID) {
                    ForEach(eqs) { eq in
                        let isApplied = appliedEQID == eq.id
                        HStack(alignment: .top) {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(eq.author)
                                    .font(.body.weight(.semibold))
                                if let details = eq.details {
                                    Text(details)
                                        .font(.caption)
                                        .foregroundStyle(.secondary)
                                }
                                Text(loc("Trim \(String(format: "%+.1f", eq.gainDb)) dB · \(eq.bands.count) bands · via OPRA"))
                                    .font(.caption2.monospacedDigit())
                                    .foregroundStyle(.secondary)
                            }
                            Spacer()
                            Button(isApplied ? "Applied ✓" : "Apply") {
                                selectedEQID = eq.id
                                apply(eq, product: product, vendor: selectedVendor)
                            }
                            .buttonStyle(.borderedProminent)
                            .tint(isApplied ? .green : .accentColor)
                            .controlSize(.small)
                        }
                        .padding(.vertical, 2)
                        .tag(eq.id)
                    }
                }
                .listStyle(.inset)
            }
        } else {
            Text("Select a headphone to see EQ profiles.")
                .foregroundStyle(.secondary)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
    }

    private func refreshFilteredRows() {
        filteredRows = store.search(query: query)
        let ids = filteredRows.map(\.product.id)
        guard OPRABrowserChrome.keptSelection(selectedID: selectedProduct?.id, visibleIDs: ids) == nil else { return }
        selectedProduct = nil
        selectedVendor = nil
        selectedEQID = nil
    }

    private func apply(
        _ eq: OPRACatalog.EQProfile,
        product: OPRACatalog.Product,
        vendor: OPRACatalog.Vendor?
    ) {
        switch OPRAApply.userConfig(profile: eq, product: product, vendor: vendor) {
        case .failed(let msg):
            applyError = msg
        case .applied(let config):
            applyError = nil
            appliedEQID = eq.id
            appliedAutoEQID = nil
            appliedCount += 1
            onApply(config)
        }
    }
}
