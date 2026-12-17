import AppKit
import SwiftUI

struct OPRABrowserView: View {
    var store: OPRACatalogStore
    var onApply: (DSPToneUserConfig) -> Void
    @Environment(\.dismiss) private var dismiss

    @State private var query = ""
    @State private var selectedProduct: OPRACatalog.Product?
    @State private var selectedVendor: OPRACatalog.Vendor?
    @State private var applyError: String?
    @State private var filteredRows: [(product: OPRACatalog.Product, vendor: OPRACatalog.Vendor?)] = []
    @State private var refreshNonce = 0

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            attributionHeader
            statusRow
            HStack {
                TextField("Search headphones…", text: $query)
                    .textFieldStyle(.roundedBorder)
                    .textEntryFocusGate("opraSearch")
                Button("Refresh now") {
                    refreshNonce += 1
                }
                .disabled(store.isRefreshing)
            }
            HStack(alignment: .top, spacing: 12) {
                productList
                    .frame(minWidth: 220, maxWidth: 280)
                eqList
                    .frame(maxWidth: .infinity)
            }
            .onAppear { refreshFilteredRows() }
            .onChange(of: query) { _, _ in refreshFilteredRows() }
            .onChange(of: store.snapshot?.fetchedAt) { _, _ in refreshFilteredRows() }
            .frame(minHeight: 360)
            if let applyError {
                Text(applyError)
                    .font(.caption)
                    .foregroundStyle(.red)
            }
            HStack {
                Spacer()
                Button("Close") { dismiss() }
                    .keyboardShortcut(.cancelAction)
            }
        }
        .padding(16)
        .frame(minWidth: 720, minHeight: 520)
        .task { await store.ensureCatalog() }
        .task(id: refreshNonce) {
            guard refreshNonce > 0 else { return }
            await store.refresh()
        }
    }

    private var attributionHeader: some View {
        HStack(alignment: .top, spacing: 12) {
            if let nsImage = NSImage(named: "OPRALogo") {
                Image(nsImage: nsImage)
                    .resizable()
                    .aspectRatio(contentMode: .fit)
                    .frame(width: 72, height: 36)
            } else {
                Text("OPRA")
                    .font(.title2.weight(.bold))
            }
            VStack(alignment: .leading, spacing: 4) {
                Text(OPRACatalog.blurb)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true)
                Link("github.com/opra-project/OPRA", destination: OPRACatalog.repoURL)
                    .font(.caption)
            }
            Spacer()
        }
        .accessibilityElement(children: .combine)
        .accessibilityLabel("OPRA catalog. \(OPRACatalog.blurb)")
    }

    private var statusRow: some View {
        HStack(spacing: 8) {
            if store.isRefreshing {
                ProgressView().controlSize(.small)
                Text("Updating catalog…")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else if store.isOfflineUsingCache {
                Text(store.isStale ? "Offline · catalog may be out of date" : "Offline · using last catalog")
                    .font(.caption)
                    .foregroundStyle(.orange)
            } else if store.isStale {
                Text("Catalog may be out of date")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            } else if let snap = store.snapshot {
                Text("\(snap.headphones.count) headphones · \(snap.eqs.count) profiles")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            if let err = store.lastError, store.snapshot == nil {
                Text(err)
                    .font(.caption)
                    .foregroundStyle(.red)
            }
            Spacer()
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
            VStack(alignment: .leading, spacing: 8) {
                Text(product.name)
                    .font(.headline)
                if let blurb = product.blurb {
                    Text(blurb)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
                List {
                    ForEach(eqs) { eq in
                        HStack(alignment: .top) {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(eq.author)
                                    .font(.body.weight(.semibold))
                                if let details = eq.details {
                                    Text(details)
                                        .font(.caption)
                                        .foregroundStyle(.secondary)
                                }
                                Text(String(format: "Trim %+.1f dB · %d bands · via OPRA", eq.gainDb, eq.bands.count))
                                    .font(.caption2)
                                    .foregroundStyle(.secondary)
                            }
                            Spacer()
                            Button("Apply") {
                                apply(eq, product: product, vendor: selectedVendor)
                            }
                            .buttonStyle(.borderedProminent)
                            .controlSize(.small)
                        }
                        .padding(.vertical, 2)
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
            onApply(config)
            dismiss()
        }
    }
}
