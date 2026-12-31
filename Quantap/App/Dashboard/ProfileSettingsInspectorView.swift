import AppKit
import SwiftUI

struct ProfileSettingsInspectorView: View {
    var session: StreamSession
    var profile: OutputProfile?
    @Environment(\.dismiss) private var dismiss

    @State private var searchText = ""
    @State private var onlyDifferences = false
    @State private var copied = false

    private var routingLocked: Bool {
        BitExactChrome.locksInteractiveSettings(session.diagnostics.bitExactDiagnosticActive)
    }

    private var headerTitle: String {
        guard let profile else { return loc("Live Settings") }
        return OutputProfileDisplay.displayName(for: profile, session: session)
    }

    private var allRows: [ProfileSettingDisplayRow] {
        ProfileSettingsRegistry.displayRows(for: profile, session: session)
    }

    private var diffCount: Int {
        allRows.count(where: \.differsFromLive)
    }

    private var filteredRows: [ProfileSettingDisplayRow] {
        let needle = searchText.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        return allRows.filter { row in
            if onlyDifferences, !row.differsFromLive { return false }
            guard !needle.isEmpty else { return true }
            return row.label.lowercased().contains(needle)
                || row.area.title.lowercased().contains(needle)
                || row.subArea.lowercased().contains(needle)
                || row.valueText.lowercased().contains(needle)
        }
    }

    private var groupedByArea: [(area: ProfileSettingArea, subAreas: [(name: String, rows: [ProfileSettingDisplayRow])])] {
        var result: [(ProfileSettingArea, [(String, [ProfileSettingDisplayRow])])] = []
        for area in ProfileSettingArea.allCases {
            let areaRows = filteredRows.filter { $0.area == area }
            guard !areaRows.isEmpty else { continue }
            var seen: [String] = []
            var bySub: [String: [ProfileSettingDisplayRow]] = [:]
            for row in areaRows {
                if bySub[row.subArea] == nil {
                    seen.append(row.subArea)
                }
                bySub[row.subArea, default: []].append(row)
            }
            let groups = seen.map { ($0, bySub[$0] ?? []) }
            result.append((area, groups))
        }
        return result
    }

    var body: some View {
        VStack(spacing: 0) {
            header
            Divider()
            filterBar
            Divider()
            contentList
            Divider()
            footer
        }
        .frame(minWidth: 520, idealWidth: 580, minHeight: 500, idealHeight: 600)
    }

    private var header: some View {
        HStack(alignment: .center, spacing: 10) {
            Image(systemName: DashboardSymbol.profiles)
                .font(.title3.weight(.semibold))
                .foregroundStyle(.secondary)
            VStack(alignment: .leading, spacing: 2) {
                Text(headerTitle)
                    .font(.headline)
                    .lineLimit(1)
                Text("\(allRows.count) settings across \(ProfileSettingArea.allCases.count) areas")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            Spacer(minLength: 8)
            if let profile {
                DashboardCapsuleBadge(
                    text: profile.endpointKey == nil ? loc("Shared") : loc("Bound"),
                    color: .secondary,
                    fillOpacity: 0.14
                )
                if diffCount > 0 {
                    DashboardCapsuleBadge(
                        text: diffCount == 1
                            ? loc("1 differs")
                            : loc("\(diffCount) differ"),
                        color: .orange,
                        fillOpacity: 0.18
                    )
                } else {
                    DashboardCapsuleBadge(
                        text: loc("Matches live"),
                        color: .green,
                        fillOpacity: 0.16
                    )
                }
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 12)
    }

    private var filterBar: some View {
        HStack(spacing: 10) {
            TextField("Filter settings…", text: $searchText)
                .textFieldStyle(.roundedBorder)
            if profile != nil {
                Toggle("Differs from live", isOn: $onlyDifferences)
                    .toggleStyle(.checkbox)
                    .font(.caption)
                    .fixedSize()
            }
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 8)
    }

    private var contentList: some View {
        ScrollView {
            LazyVStack(alignment: .leading, spacing: 14) {
                if groupedByArea.isEmpty {
                    Text("No matching settings.")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .frame(maxWidth: .infinity, alignment: .center)
                        .padding(.vertical, 32)
                } else {
                    ForEach(groupedByArea, id: \.area) { areaGroup in
                        VStack(alignment: .leading, spacing: 8) {
                            Label(areaGroup.area.title, systemImage: areaGroup.area.systemImage)
                                .font(.subheadline.weight(.semibold))
                                .foregroundStyle(.secondary)
                            ForEach(areaGroup.subAreas, id: \.name) { sub in
                                VStack(alignment: .leading, spacing: 0) {
                                    Text(sub.name)
                                        .font(.caption.weight(.semibold))
                                        .foregroundStyle(.tertiary)
                                        .padding(.horizontal, 12)
                                        .padding(.top, 8)
                                        .padding(.bottom, 4)
                                    ForEach(Array(sub.rows.enumerated()), id: \.element.id) { index, row in
                                        if index > 0 {
                                            Divider()
                                                .padding(.leading, 12)
                                        }
                                        settingRow(row)
                                    }
                                }
                                .padding(.bottom, 4)
                                .background(
                                    RoundedRectangle(cornerRadius: 8, style: .continuous)
                                        .fill(.quaternary.opacity(0.25))
                                )
                                .overlay(
                                    RoundedRectangle(cornerRadius: 8, style: .continuous)
                                        .strokeBorder(.separator, lineWidth: 1)
                                )
                            }
                        }
                    }
                }
            }
            .padding(16)
        }
    }

    private func settingRow(_ row: ProfileSettingDisplayRow) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: 12) {
            HStack(spacing: 6) {
                if row.differsFromLive {
                    Circle()
                        .fill(Color.orange)
                        .frame(width: 6, height: 6)
                }
                Text(row.label)
                    .font(.callout)
            }
            Spacer(minLength: 12)
            VStack(alignment: .trailing, spacing: 1) {
                Text(row.valueText)
                    .font(.callout.monospacedDigit())
                    .foregroundStyle(row.differsFromLive ? Color.primary : Color.secondary)
                    .lineLimit(1)
                    .truncationMode(.tail)
                if let live = row.liveValueText {
                    Text("Live: \(live)")
                        .font(.caption2.monospacedDigit())
                        .foregroundStyle(.orange)
                        .lineLimit(1)
                }
            }
        }
        .padding(.horizontal, 12)
        .padding(.vertical, 6)
    }

    private var footer: some View {
        HStack(spacing: 10) {
            Button(copied ? "Copied ✓" : "Copy Summary") {
                let text = ProfileSettingsRegistry.markdownSummary(for: profile, session: session)
                NSPasteboard.general.clearContents()
                NSPasteboard.general.setString(text, forType: .string)
                copied = true
            }
            Spacer()
            if let profile, session.activeOutputEndpointKey != nil {
                Button("Apply Profile") {
                    session.selectOutputProfile(profile)
                    dismiss()
                }
                .disabled(routingLocked)
            }
            Button("Done") {
                dismiss()
            }
            .keyboardShortcut(.defaultAction)
        }
        .padding(.horizontal, 16)
        .padding(.vertical, 10)
    }
}
